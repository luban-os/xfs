// luban.xfs.record: what a directory holds, taken while others may be writing into it: it is looked
// through, what differs from the last time is copied, and it is looked through again, until two looks
// agree. Contents are told by size, times and identity; only what differs in those is read.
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

struct Snapshot {
    Listing                  listing;
    std::vector<std::string> present;                  // the paths that were only noticed
    std::vector<std::string> closed;                   // ... and those that are there and may not be read, which are noted as well
    std::vector<Note>        notes;
    Cache                    cache;
};

struct Effort {
    bool keep { true };        // keep the contents in the store, or only name them
    // How often to look again while the directory moves. One: a look at a directory in use, in which a
    // file that goes while it is read is simply not there.
    int  passes { 8 };
    // Whether the directory is known to have been so at one moment, as it was when it was last recorded:
    // then it is not looked at again.
    std::function<bool(const Listing&)> known {};
    std::function<void()> between {};    // called after the first copy of each pass (tests)
};

Result<Snapshot> snapshot(History& history, kal_dir directory, const Classify& classify, const Cache& prior,
                          const Effort& effort = {});

// Whether a time is too near to `now` for two writes within it to be told apart by it.
bool recent(std::int64_t modified_ns, std::int64_t now);

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

constexpr std::string_view kUnreadable = "may not be read: not recorded";

struct Seen {
    Info        info;
    std::string target;           // of a link
    bool        aside { false };
};
using Scanned = std::map<std::string, Seen, std::less<>>;

struct Look {
    Scanned                  found;
    std::vector<std::string> closed;    // directories that may not be read
    std::vector<Note>        notes;
    bool              moved { false };    // something went while it was being looked at
};

// Whether what could not be read is gone, or something else by now. A directory that was removed while it is open refuses,
// on some systems, whatever is asked of it: then it has no name any more.
bool is_gone(kal_dir top, std::string_view path, const Error& why) {
    if (why.cause != Cause::not_allowed) return why.cause == Cause::not_found || why.cause == Cause::exists;
    const auto now = look(top, path);
    return now && now->node == Node::absent;
}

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
    if (take == Take::record && info.node == Node::link) {
        auto target = read_link(in.get(), name);
        if (!target) return std::unexpected(target.error());
        seen.target = std::move(*target);
    }
    if (take == Take::record && info.node == Node::directory) below.push_back(path);
    look_.found.emplace(std::move(path), std::move(seen));
    return {};
}

Result<Look> scan(kal_dir directory, const Classify& classify) {
    Look out;
    std::vector<std::string> todo {""};
    while (!todo.empty()) {
        const auto at = std::move(todo.back());
        todo.pop_back();
        const auto in    = open_directory(directory, at);
        const auto names = in ? list(*in, at) : Result<Names>{std::unexpected(in.error())};
        // Gone since it was listed above, or something else by now: another pass will see.
        if (!names && !at.empty() && names.error().cause == Cause::not_allowed && !is_gone(directory, at, names.error())) {
            out.closed.push_back(at);
            continue;
        }
        if (!names && (at.empty() || !is_gone(directory, at, names.error()))) return std::unexpected(names.error());
        if (!names) {
            out.moved = true;
            continue;
        }
        for (const auto& [name, info] : *names) {
            const auto path = at.empty() ? name : at + "/" + name;
            const auto seen = look_at(out, *in, name, path, info, classify, todo);
            if (!seen && !is_gone(directory, path, seen.error())) return std::unexpected(seen.error());
            if (!seen) out.moved = true;
        }
    }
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
    // A file of it, by its whole path.
    Result<File> file(std::string_view path) {
        if (!opened_) {
            auto opened = open_directory(top_, directory_);
            if (!opened) return std::unexpected(opened.error());
            opened_ = std::move(*opened);
        }
        return File::open(opened_.get(), path.substr(directory_.empty() ? 0 : directory_.size() + 1), kal::fs::open::read);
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

Result<Copied> copy(History& history, In& in, const std::string& path, const Info& info,
                    const Cache& prior, bool keep) {
    const auto known = prior.find(path);
    if (known != prior.end() && unchanged(known->second, info)) {
        if (!keep) return Copied{known->second};
        const auto there = history.storage().size(Shelf::contents, known->second.content);
        if (!there) return std::unexpected(there.error());
        if (*there && **there == known->second.size) return Copied{known->second};
    }
    const auto now = now_ns();
    const bool newly = recent(info.modified_ns, now) || (info.changed_ns != 0 && recent(info.changed_ns, now));
    const bool right = info.records_run ? info.executable : known != prior.end() && known->second.executable;
    Info stated = info;
    stated.executable = right;
    const auto stored = take(history, in, path, stated, keep);
    if (!stored) {
        if (in.gone(path, stored.error())) return Copied{{}, true};
        // It is the file that may not be read, and not the store that may not be written.
        if (const auto again = in.file(path); !again && again.error().cause == Cause::not_allowed) return Copied{.cached = {}, .closed = true};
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
    for (const auto& [path, seen] : look_.found) {
        if (seen.aside) out.present.push_back(path);
        else if (seen.info.node == Node::file) files.emplace_back(&path, &seen);
        else if (seen.info.node == Node::directory) out.listing.emplace(path, directory_entry());
        else {
            if (keep) {
                if (auto kept = history.put_bytes(Shelf::contents, seen.target); !kept)
                    return std::unexpected(kept.error());
            }
            out.listing.emplace(path, link_entry(seen.target));
        }
    }
    std::vector<Copied> copied(files.size());
    const auto batches = in_batches(files | std::views::transform([](const auto& f) -> const std::string& { return *f.first; }));
    const auto all = in_parallel(batches.size(), [&](std::size_t n) -> Result<void> {
        In in {directory, batches[n].directory};
        for (const auto i : batches[n].files) {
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
    bool steady = true;
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto& path = *files[i].first;
        const auto& one  = copied[i];
        steady = steady && !one.gone && !one.moved;
        if (one.closed) out.closed.push_back(path);
        if (one.gone || one.closed) continue;
        out.listing.emplace(path, file_entry(one.cached.content, one.cached.size, one.cached.stated_ns,
                                             one.cached.executable));
        if (one.recent) newly.push_back(path);
        else out.cache.emplace(path, one.cached);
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
            const auto again = take(history, in, path, look_.found.at(path).info, false);
            if (!again && !in.gone(path, again.error())) return std::unexpected(again.error());
            if (!again || again->id != listing.at(path).content) steady = false;
        }
        return {};
    });
    if (!all) return std::unexpected(all.error());
    return steady.load();
}

void note_shared(const Scanned& found, std::vector<Note>& notes) {
    std::map<std::array<std::uint64_t, 2>, std::string_view> first;
    std::optional<Note> one;    // for all of them: a directory of built files has thousands
    std::size_t         more = 0;
    for (const auto& [path, seen] : found) {
        if (seen.aside || seen.info.node != Node::file || !seen.info.identified) continue;
        const auto [at, added] = first.try_emplace(seen.info.identity, path);
        if (added) continue;
        if (one) ++more;
        else one = Note{path, std::format("another name of {}", at->second)};
    }
    if (!one) return;
    if (more) one->what += std::format(", and {} more like it", more);
    one->what += ": that they are one file is not recorded";
    notes.push_back(std::move(*one));
}

}  // namespace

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
    auto first = scan(directory, classify);
    if (!first) return std::unexpected(first.error());
    Cache known = prior;
    for (int pass = 0; pass < effort.passes; ++pass) {
        Snapshot out;
        std::vector<std::string> newly;
        const auto copied = copy_all(history, directory, *first, known, effort.keep, out, newly);
        if (!copied) return std::unexpected(copied.error());
        if (effort.between) effort.between();
        out.closed.append_range(first->closed);
        out.notes.insert(out.notes.begin(), first->notes.begin(), first->notes.end());
        for (const auto& path : out.closed) out.notes.push_back({path, std::string{kUnreadable}});
        note_shared(first->found, out.notes);
        if (effort.passes == 1 || (effort.known && effort.known(out.listing))) return out;
        auto second = scan(directory, classify);
        if (!second) return std::unexpected(second.error());
        if (*copied && !first->moved && !second->moved && same(first->found, second->found)) {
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
