// luban.xfs.record: what a directory holds, taken while others may be writing into it: it is looked
// through, what differs from the last time is copied, and it is looked through again, until two looks
// agree. Contents are told by size, times and identity; only what differs in those is read. Where the
// look is what was remembered of the directory, that is the answer and nothing else is done.
export module luban.xfs.record;

import std;
export import luban.xfs.history;

export namespace luban::xfs {

// Something a version does not hold as the directory does: a file that whoever records may not read, among others. Said, never
// passed over.
struct Note {
    std::string path;
    std::string what;
    bool operator==(const Note&) const = default;
};

// What becomes of a path: recorded, only noticed to be there (and not looked into), or nothing.
enum class Take : std::uint8_t { record, present, ignore };
// Asked from several threads at once.
using Classify = std::function<Take(std::string_view path, Node node)>;
Classify everything();

// What a file was when its contents were last read.
struct Cached {
    std::uint64_t                size { 0 };
    std::int64_t                 modified_ns { 0 };    // as the volume said it
    std::int64_t                 changed_ns { 0 };     // the volume's own time of a change; 0: not told
    std::array<std::uint64_t, 2> identity {};
    std::int64_t                 stated_ns { 0 };      // what a version says for this file while it is so
    bool                         executable { false };  // the same, where the volume keeps no such right
    ContentId                    content;
    bool operator==(const Cached&) const = default;
};
using Cache = std::map<std::string, Cached, std::less<>>;
std::string encode_cache(const Cache& cache);
Cache decode_cache(std::string_view bytes);            // what does not read is left out: it is only a saving

// What is remembered of a directory as it was recorded: enough to tell that it still is so.
struct Known {
    std::size_t                    entries { 0 };    // how many names the record holds
    std::shared_ptr<const Listing> names;            // of them the directories and links, at least
    Cache                          cache;            // its files, those told by what was noted of them
};

struct Snapshot {
    // Nothing differs from Effort::before: of what follows only the notes are filled.
    bool                     unchanged { false };
    Listing                  listing;
    std::vector<std::string> present;                  // the paths that were only noticed
    std::vector<std::string> closed;                   // ... and those that are there and may not be read, which are noted as well
    std::vector<Note>        notes;
    Cache                    cache;
    // What was looked at, where it is not all of the directory: these names, each with all beneath it. The rest is as it was.
    std::optional<std::vector<std::string>> only;
};

struct Effort {
    bool keep { true };        // keep the contents in the store, or only name them
    // How often to look again while the directory moves. One: a look at a directory in use, in which a
    // file that goes while it is read is simply not there.
    int  passes { 8 };
    // Whether the directory is known to have been so at one moment, as it was when it was last recorded:
    // then it is not looked at again.
    std::function<bool(const Listing&)> known {};
    // Where the directory is as this says, nothing is read, asked of the store or made. A file noted only by its
    // size and times is in there only where they tell it (`recent`); one that is not is looked at as ever.
    const Known* before { nullptr };
    // Which names may be other than they were, where somebody keeps an account of that: nothing else is looked at then.
    std::function<std::optional<std::vector<std::string>>()> touched {};
    std::function<void()> between {};    // called after the first copy of each pass (tests)
};

Result<Snapshot> snapshot(History& history, kal_dir directory, const Classify& classify, const Cache& prior,
                          const Effort& effort = {});

// Whether what could not be read is gone, or something else by now. A directory that was removed while it is open refuses,
// on some systems, whatever is asked of it, and a file is held by whoever removes it: then it has no name any more.
bool is_gone(kal_dir top, std::string_view path, const Error& why);

// Whether a time is too near to `now` for two writes within it to be told apart by it.
bool recent(std::int64_t modified_ns, std::int64_t now);

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

constexpr std::string_view kUnreadable = "may not be read: not recorded";

// Whether a name that is there is kept from this program: it may not be read, or another program holds it for itself, which only some
// systems have.
bool is_kept_from_us(const Error& why) { return why.cause == Cause::not_allowed || why.cause == Cause::busy; }

// How many threads look through the directories of one directory.
constexpr std::size_t kLookers = 16;

// How deep a version holds directories. The shortest names of more levels are longer than the 4,096 bytes a system takes at once.
constexpr auto kDeepest = 1024;

struct Seen {
    Info        info;
    std::string target;           // of a link
    bool        aside { false };
};
using Scanned = std::vector<std::pair<std::string, Seen>>;    // in the order of the paths, once the look is done

struct Look {
    Scanned                  found;
    std::vector<std::string> closed;    // directories that may not be read
    std::vector<Note>        notes;
    bool              moved { false };    // something went while it was being looked at
    std::optional<std::vector<std::string>> only;    // Snapshot::only
};

// A name of a directory that is open.
Result<void> look_at(Look& look_, const Directory& in, const std::string& name, std::string path, const Info& info,
                     const Classify& classify, std::vector<std::string>& below) {
    const auto take = classify(path, info.node);
    if (take == Take::ignore) return {};
    Seen seen {info, {}, take == Take::present};
    if (take == Take::record && info.node == Node::other) {
        look_.notes.push_back({std::move(path), "a socket, a pipe or a device: not recorded"});
        return {};
    }
    // No program reaches it by its whole name, and looking at each level from the top takes the longer the deeper it lies.
    if (take == Take::record && info.node == Node::directory && std::ranges::count(path, '/') >= kDeepest) {
        look_.notes.push_back({std::move(path), std::format("a directory more than {} levels deep: not recorded, nor what it holds", kDeepest)});
        return {};
    }
    if (take == Take::record && info.node == Node::link) {
        auto target = read_link(in.get(), name);
        if (!target) return std::unexpected(target.error());
        seen.target = std::move(*target);
    }
    if (take == Take::record && info.node == Node::directory) below.push_back(path);
    look_.found.emplace_back(std::move(path), std::move(seen));
    return {};
}

// The names of one directory of a look; the directories in it are to be looked through in their turn.
Result<void> look_into(kal_dir directory, const std::string& at, const Classify& classify, Look& out,
                       std::vector<std::string>& below) {
    const auto in    = open_directory(directory, at);
    const auto names = in ? list(*in, at) : Result<Names>{std::unexpected(in.error())};
    // Gone since it was listed above, or something else by now: another pass will see.
    if (!names && !at.empty() && is_kept_from_us(names.error()) && !is_gone(directory, at, names.error())) {
        out.closed.push_back(at);
        return {};
    }
    if (!names && (at.empty() || !is_gone(directory, at, names.error()))) return std::unexpected(names.error());
    if (!names) {
        out.moved = true;
        return {};
    }
    for (const auto& [name, info] : *names) {
        const auto path = at.empty() ? name : at + "/" + name;
        const auto seen = look_at(out, *in, name, path, info, classify, below);
        if (!seen && !is_gone(directory, path, seen.error())) return std::unexpected(seen.error());
        if (!seen) out.moved = true;
    }
    return {};
}

// The directories still to be looked through, taken by several threads; what one finds beneath is taken by any.
class Looking {
public:
    Looking(kal_dir directory, const Classify& classify, std::vector<std::string> todo)
        : directory_(directory), classify_(classify), todo_(std::move(todo)) {}

    void work(Look& into) {
        std::unique_lock held {guard_};
        while (true) {
            more_.wait(held, [this] { return !todo_.empty() || busy_ == 0 || failed_; });
            if (failed_ || todo_.empty()) return;
            const auto at = std::move(todo_.back());
            todo_.pop_back();
            ++busy_;
            held.unlock();
            std::vector<std::string> below;
            auto done = look_into(directory_, at, classify_, into, below);
            held.lock();
            --busy_;
            if (!done && !failed_) failed_ = std::move(done.error());
            const bool news = !below.empty() || failed_ || (busy_ == 0 && todo_.empty());
            todo_.append_range(std::move(below));
            if (news) more_.notify_all();
        }
    }
    const std::optional<Error>& failed() const { return failed_; }

private:
    kal_dir                  directory_;
    const Classify&          classify_;
    std::mutex               guard_;
    std::condition_variable  more_;
    std::vector<std::string> todo_;
    std::size_t              busy_ { 0 };
    std::optional<Error>     failed_;
};

// These names, as a look at everything finds them: what lies beneath one that is not looked into is that one.
Result<void> look_at_these(kal_dir directory, const std::vector<std::string>& names, const Classify& classify, Look& out,
                           std::vector<std::string>& below) {
    std::vector<std::string> those;
    for (const auto& name : names) {
        auto end = name.find('/');
        while (end != name.npos && classify(std::string_view{name}.substr(0, end), Node::directory) == Take::record) end = name.find('/', end + 1);
        those.push_back(name.substr(0, end));
    }
    std::ranges::sort(those);
    those.erase(std::ranges::unique(those).begin(), those.end());
    std::string above = "/";    // no name
    Directory   in;
    for (const auto& path : those) {
        const auto slash = path.rfind('/');
        const auto parent = path.substr(0, slash == path.npos ? 0 : slash);
        if (parent != above) {
            auto opened = open_directory(directory, parent);
            // With what it was in, a name has gone as well.
            if (!opened && !parent.empty() && is_gone(directory, parent, opened.error())) continue;
            if (!opened) return std::unexpected(opened.error());
            in = std::move(*opened), above = parent;
        }
        const auto name = path.substr(slash == path.npos ? 0 : slash + 1);
        const auto info = look(in.get(), name);
        if (!info) return std::unexpected(info.error());
        if (info->node == Node::absent) continue;
        const auto seen = look_at(out, in, name, path, *info, classify, below);
        if (!seen && !is_gone(directory, path, seen.error())) return std::unexpected(seen.error());
        if (!seen) out.moved = true;
    }
    out.only = std::move(those);
    return {};
}

Result<Look> scan(kal_dir directory, const Classify& classify, const Effort& effort) {
    Look out;
    std::vector<std::string> below;
    const auto these = effort.touched ? effort.touched() : std::nullopt;
    if (auto top = these ? look_at_these(directory, *these, classify, out, below) : look_into(directory, "", classify, out, below); !top) return std::unexpected(top.error());
    if (!below.empty()) {
        Looking looking {directory, classify, std::move(below)};
        std::vector<Look> parts(kLookers);
        {
            std::vector<std::jthread> others;
            for (std::size_t i = 1; i < parts.size(); ++i) others.emplace_back([&looking, &part = parts[i]] { looking.work(part); });
            looking.work(parts[0]);
        }
        if (looking.failed()) return std::unexpected(*looking.failed());
        for (auto& part : parts) {
            std::ranges::move(part.found, std::back_inserter(out.found));
            std::ranges::move(part.closed, std::back_inserter(out.closed));
            std::ranges::move(part.notes, std::back_inserter(out.notes));
            out.moved = out.moved || part.moved;
        }
    }
    std::ranges::sort(out.found, {}, &Scanned::value_type::first);
    std::ranges::sort(out.closed);
    std::ranges::sort(out.notes, {}, &Note::path);
    return out;
}

bool same(const Seen& a, const Seen& b) {
    if (a.info.node != b.info.node || a.aside != b.aside || a.target != b.target) return false;
    if (a.info.node != Node::file) return true;
    return a.info.size == b.info.size && a.info.modified_ns == b.info.modified_ns
        && a.info.changed_ns == b.info.changed_ns && a.info.identity == b.info.identity
        && a.info.executable == b.info.executable;
}

bool same(const Scanned& a, const Scanned& b) {
    return a.size() == b.size() && std::ranges::equal(a, b, [](const auto& x, const auto& y) {
        return x.first == y.first && same(x.second, y.second);
    });
}

// A program sets a file's time of modification, and giving the right to execute changes neither that nor
// the size: the volume's time of a change, where it is told, is what no program sets.
bool unchanged(const Cached& was, const Info& is) {
    // No identity in what was: it was not seen, only said, and its time of a change is the latest it may have.
    const bool unseen = was.identity == decltype(was.identity){};
    if (is.identified && !unseen && was.identity != is.identity) return false;
    if (was.changed_ns != 0 && is.changed_ns != 0
        && (unseen ? is.changed_ns >= was.changed_ns : is.changed_ns != was.changed_ns))
        return false;
    return was.size == is.size && was.modified_ns == is.modified_ns
        && (!is.records_run || was.executable == is.executable);
}

// The directory the files that are read are in, opened with the first of them.
class In {
public:
    In(kal_dir top, std::string_view directory) : top_(top), directory_(directory) {}
    bool gone(std::string_view path, const Error& why) const { return is_gone(top_, path, why); }
    // A file of it, by its whole path. What is being removed, or looked through as it was just written, is held by another for a
    // moment on some systems: it is asked for again.
    Result<File> file(std::string_view path) {
        if (!opened_) {
            auto opened = open_directory(top_, directory_);
            if (!opened) return std::unexpected(opened.error());
            opened_ = std::move(*opened);
        }
        for (int asked = 1;; ++asked) {
            auto opened = File::open(opened_.get(), path.substr(directory_.empty() ? 0 : directory_.size() + 1), kal::fs::open::read);
            if (opened || opened.error().cause != Cause::busy || asked == 20) return opened;
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
    }
    // Whether it is the file that is kept from this program: read through once more, and nothing done with it.
    bool is_kept(std::string_view path) {
        auto opened = file(path);
        if (!opened) return is_kept_from_us(opened.error());
        std::vector<std::byte> piece(1 << 17);
        while (true)
            if (const auto n = opened->read(piece); !n || *n == 0) return !n && is_kept_from_us(n.error());
    }

private:
    kal_dir          top_;
    std::string_view directory_;
    Directory        opened_;
};

// The contents of one file: named, and kept when asked. The size is the number of bytes there were.
Result<Stored> take(History& history, In& in, const std::string& path, const Info& info, bool keep) {
    auto file = in.file(path);
    if (!file) return std::unexpected(file.error());
    ++history.work().read;
    if (keep) return history.storage().put(Shelf::contents, *file, {info.modified_ns, info.executable});
    ContentHash hash;
    std::vector<std::byte> piece(1 << 17);
    while (true) {
        const auto n = file->read(piece);
        if (!n) return std::unexpected(n.error());
        if (*n == 0) return Stored{hash.finish(), hash.length()};
        hash.update(std::span{piece}.first(*n));
    }
}

struct Copied {
    Cached cached;
    bool   gone { false };      // not there, or not a file any more
    bool   closed { false };    // there, and not to be read
    bool   moved { false };     // another length than it was said to have
    bool   recent { false };    // too new to be trusted by its time alone
};

// What a file is by what was noted of it, where that still tells and the store holds it: without reading it.
Result<std::optional<Cached>> noted(History& history, const std::string& path, const Info& info, const Cache& prior,
                                    bool keep) {
    const auto known = prior.find(path);
    if (known == prior.end() || !unchanged(known->second, info)) return std::nullopt;
    if (!keep) return std::optional{known->second};
    ++history.work().asked;
    const auto there = history.storage().size(Shelf::contents, known->second.content);
    if (!there) return std::unexpected(there.error());
    if (*there && **there == known->second.size) return std::optional{known->second};
    return std::nullopt;
}

Result<Copied> copy(History& history, In& in, const std::string& path, const Info& info,
                    const Cache& prior, bool keep) {
    const auto known = prior.find(path);
    const auto now = now_ns();
    const bool newly = recent(info.modified_ns, now) || (info.changed_ns != 0 && recent(info.changed_ns, now));
    const bool right = info.records_run ? info.executable : known != prior.end() && known->second.executable;
    Info stated = info;
    stated.executable = right;
    const auto stored = take(history, in, path, stated, keep);
    if (!stored) {
        if (in.gone(path, stored.error())) return Copied{{}, true};
        // It is the file that may not be read, and not the store that may not be written.
        if (is_kept_from_us(stored.error()) && in.is_kept(path)) return Copied{.cached = {}, .closed = true};
        return std::unexpected(stored.error());
    }
    Copied out {{stored->size, info.modified_ns, info.changed_ns, info.identity, info.modified_ns, right, stored->id}};
    out.moved  = stored->size != info.size;
    out.recent = newly;
    return out;
}

// Files by the directory they are in, no more than some of it together, so that several threads have something to do.
struct Batch {
    std::string_view         directory;
    std::vector<std::size_t> files;
};
std::vector<Batch> in_batches(const std::ranges::random_access_range auto& paths) {
    constexpr std::size_t kMost = 32;
    std::vector<Batch>                      out;
    std::map<std::string_view, std::size_t> filling;    // of each directory the batch that has room
    for (std::size_t i = 0; i < std::ranges::size(paths); ++i) {
        const std::string_view path      = paths[i];
        const auto             slash     = path.rfind('/');
        const auto             directory = path.substr(0, slash == path.npos ? 0 : slash);
        const auto [at, added] = filling.try_emplace(directory, out.size());
        if (added || out[at->second].files.size() == kMost) {
            at->second = out.size();
            out.push_back({directory, {}});
        }
        out[at->second].files.push_back(i);
    }
    return out;
}

// One pass over the files of a look. False when what was read does not agree with what was seen.
Result<bool> copy_all(History& history, kal_dir directory, const Look& look_, const Cache& prior, bool keep,
                      Snapshot& out, std::vector<std::string>& newly) {
    std::vector<std::pair<const std::string*, const Seen*>> files;
    for (const auto& [path, seen] : look_.found)
        if (!seen.aside && seen.info.node == Node::file) files.emplace_back(&path, &seen);
    // What was noted and still holds needs no thread; the others are read by several.
    std::vector<Copied>      copied(files.size());
    std::vector<std::size_t> unread;
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto was = noted(history, *files[i].first, files[i].second->info, prior, keep);
        if (!was) return std::unexpected(was.error());
        if (*was) copied[i] = {**was};
        else unread.push_back(i);
    }
    const auto batches = in_batches(unread | std::views::transform([&](std::size_t i) -> const std::string& { return *files[i].first; }));
    const auto all = in_parallel(batches.size(), [&](std::size_t n) -> Result<void> {
        In in {directory, batches[n].directory};
        for (const auto i : batches[n].files | std::views::transform([&](std::size_t of) { return unread[of]; })) {
            auto one = copy(history, in, *files[i].first, files[i].second->info, prior, keep);
            if (!one) return std::unexpected(one.error());
            copied[i] = std::move(*one);
        }
        return {};
    });
    if (!all) return std::unexpected(all.error());
    // Where a file has no permission of its own that would say so, somebody has it open and lets nobody read: a scanner that looks at
    // what was just written, which is done in a moment.
    if (!volume_has(directory, kal::fs::executable))
        for (int tries = 0; tries < 40 && std::ranges::any_of(copied, &Copied::closed); ++tries) {
            std::this_thread::sleep_for(std::chrono::milliseconds{50});
            for (std::size_t i = 0; i < files.size(); ++i) {
                if (!copied[i].closed) continue;
                const auto& path = *files[i].first;
                In   in {directory, std::string_view{path}.substr(0, path.contains('/') ? path.rfind('/') : 0)};
                auto one = copy(history, in, path, files[i].second->info, prior, keep);
                if (!one) return std::unexpected(one.error());
                copied[i] = std::move(*one);
            }
        }
    // In the order of the paths, so that each is added after the last.
    bool        steady = true;
    std::size_t next   = 0;
    for (const auto& [path, seen] : look_.found) {
        if (seen.aside) {
            out.present.push_back(path);
        } else if (seen.info.node == Node::directory) {
            out.listing.emplace_hint(out.listing.end(), path, directory_entry());
        } else if (seen.info.node != Node::file) {
            if (keep) {
                if (auto kept = history.put_bytes(Shelf::contents, seen.target); !kept)
                    return std::unexpected(kept.error());
            }
            out.listing.emplace_hint(out.listing.end(), path, link_entry(seen.target));
        } else {
            const auto& one = copied[next++];
            steady = steady && !one.gone && !one.moved;
            if (one.closed) out.closed.push_back(path);
            if (one.gone || one.closed) continue;
            out.listing.emplace_hint(out.listing.end(), path,
                                     file_entry(one.cached.content, one.cached.size, one.cached.stated_ns,
                                                one.cached.executable));
            if (one.recent) newly.push_back(path);
            else out.cache.emplace_hint(out.cache.end(), path, one.cached);
        }
    }
    return steady;
}

// Reads again what was too new to be trusted by its time: it is what was kept, or the pass is not done.
Result<bool> still(History& history, kal_dir directory, const Look& look_, const Listing& listing,
                   const std::vector<std::string>& newly) {
    std::atomic<bool> steady {true};
    const auto batches = in_batches(newly);
    const auto all = in_parallel(batches.size(), [&](std::size_t n) -> Result<void> {
        In in {directory, batches[n].directory};
        for (const auto& path : batches[n].files | std::views::transform([&](std::size_t i) -> const std::string& { return newly[i]; })) {
            const auto& seen = std::ranges::lower_bound(look_.found, path, {}, &Scanned::value_type::first)->second;
            const auto again = take(history, in, path, seen.info, false);
            if (!again && !in.gone(path, again.error())) return std::unexpected(again.error());
            if (!again || again->id != listing.at(path).content) steady = false;
        }
        return {};
    });
    if (!all) return std::unexpected(all.error());
    return steady.load();
}

void note_shared(const Scanned& found, std::vector<Note>& notes) {
    std::vector<std::pair<std::array<std::uint64_t, 2>, std::size_t>> files;
    files.reserve(found.size());
    for (std::size_t i = 0; i < found.size(); ++i) {
        const auto& seen = found[i].second;
        if (!seen.aside && seen.info.node == Node::file && seen.info.identified) files.emplace_back(seen.info.identity, i);
    }
    std::ranges::sort(files);
    // For all of them one note, of the first path that names a file named before: a directory of built files has thousands.
    std::size_t at = found.size(), of = 0, others = 0, first = 0;
    for (std::size_t i = 1; i < files.size(); ++i) {
        if (files[i].first != files[first].first) {
            first = i;
            continue;
        }
        ++others;
        if (files[i].second < at) at = files[i].second, of = files[first].second;
    }
    if (others == 0) return;
    Note one {found[at].first, std::format("another name of {}", found[of].first)};
    if (others > 1) one.what += std::format(", and {} more like it", others - 1);
    one.what += ": that they are one file is not recorded";
    notes.push_back(std::move(one));
}

// What a look says beyond the names: what is not recorded, and why.
void notes_of(const Look& look_, std::span<const std::string> closed, std::vector<Note>& notes) {
    notes.insert(notes.begin(), look_.notes.begin(), look_.notes.end());
    for (const auto& path : closed) notes.push_back({path, std::string{kUnreadable}});
    note_shared(look_.found, notes);
}

// Whether a look found the names that were remembered, each as it was, and no other.
bool as_remembered(const Look& look_, const Known& before) {
    if (look_.moved || !before.names) return false;
    std::size_t names = 0;
    for (const auto& [path, seen] : look_.found) {
        if (seen.aside) continue;
        ++names;
        if (seen.info.node == Node::file) {
            const auto was = before.cache.find(path);
            if (was == before.cache.end() || !unchanged(was->second, seen.info)) return false;
            continue;
        }
        const auto was = before.names->find(path);
        if (was == before.names->end()) return false;
        if (seen.info.node == Node::directory ? was->second.kind != Kind::directory
                                              : was->second != link_entry(seen.target))
            return false;
    }
    return names == before.entries;
}

}  // namespace

bool is_gone(kal_dir top, std::string_view path, const Error& why) {
    if (!is_kept_from_us(why)) return why.cause == Cause::not_found || why.cause == Cause::exists;
    const auto now = look(top, path);
    return now && now->node == Node::absent;
}

Classify everything() {
    return [](std::string_view, Node) { return Take::record; };
}

bool recent(std::int64_t modified_ns, std::int64_t now) {
    // A time without a part below a millisecond is from a volume that counts coarsely.
    const std::int64_t window = modified_ns % 1'000'000 == 0 ? 2'100'000'000 : 20'000'000;
    return modified_ns > now - window && modified_ns < now + window;
}

std::string encode_cache(const Cache& cache) {
    std::string out;
    for (const auto& [path, c] : cache)
        out += std::format("{} {} {} {} {} {} {} {} {} {}\n", c.size, c.modified_ns, c.changed_ns, c.identity[0],
                           c.identity[1], c.stated_ns, c.executable ? 1 : 0, c.content.text(), path.size(), path);
    return out;
}

Cache decode_cache(std::string_view bytes) {
    Cache out;
    const auto word = [&bytes] {
        const auto end = std::min(bytes.find(' '), bytes.size());
        const auto taken = bytes.substr(0, end);
        bytes.remove_prefix(std::min(end + 1, bytes.size()));
        return taken;
    };
    const auto number = [&word](auto& into) {
        const auto text = word();
        const auto [last, problem] = std::from_chars(text.data(), text.data() + text.size(), into);
        return problem == std::errc{} && last == text.data() + text.size();
    };
    while (!bytes.empty()) {
        Cached c;
        int run = 0;
        std::size_t length = 0;
        if (!number(c.size) || !number(c.modified_ns) || !number(c.changed_ns) || !number(c.identity[0])
            || !number(c.identity[1]) || !number(c.stated_ns) || !number(run))
            break;
        const auto id = ContentId::parse(word());
        if (!id || !number(length) || bytes.size() <= length) break;
        c.executable = run == 1;
        c.content    = *id;
        out.emplace(std::string{bytes.substr(0, length)}, std::move(c));
        bytes.remove_prefix(length + 1);
    }
    return out;
}

Result<Snapshot> snapshot(History& history, kal_dir directory, const Classify& classify, const Cache& prior,
                          const Effort& effort) {
    auto first = scan(directory, classify, effort);
    if (!first) return std::unexpected(first.error());
    if (effort.before && as_remembered(*first, *effort.before)) {
        Snapshot out;
        out.unchanged = true;
        notes_of(*first, first->closed, out.notes);
        return out;
    }
    Cache known = prior;
    for (int pass = 0; pass < effort.passes; ++pass) {
        Snapshot out;
        std::vector<std::string> newly;
        const auto copied = copy_all(history, directory, *first, known, effort.keep, out, newly);
        if (!copied) return std::unexpected(copied.error());
        if (effort.between) effort.between();
        out.closed.append_range(first->closed);
        notes_of(*first, out.closed, out.notes);
        out.only = first->only;
        if (effort.passes == 1 || (!out.only && effort.known && effort.known(out.listing))) return out;
        auto second = scan(directory, classify, effort);
        if (!second) return std::unexpected(second.error());
        if (*copied && !first->moved && !second->moved && first->only == second->only && same(first->found, second->found)) {
            const auto steady = still(history, directory, *first, out.listing, newly);
            if (!steady) return std::unexpected(steady.error());
            if (*steady) return out;
        }
        // What was read stays good for the files that did not move since.
        for (auto& [path, cached] : out.cache) known.insert_or_assign(path, std::move(cached));
        first = std::move(second);
    }
    return fail(Cause::changing, std::format("the directory changed during each of {} looks through it: it is being "
                                             "changed; stop or pause what writes into it and record again",
                                             effort.passes));
}

}  // namespace luban::xfs
