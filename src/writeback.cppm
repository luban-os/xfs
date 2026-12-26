// luban.xfs.writeback: a version written into an ordinary directory -- only when the directory still
// is what the caller expects, and after what it holds has been recorded, so that it can be had again.
export module luban.xfs.writeback;

import std;
export import luban.xfs.history;
export import luban.xfs.record;
export import luban.xfs.rules;

export namespace luban::xfs {

struct WrittenBack {
    Version                  before;     // what the directory held: it can be written back in turn
    std::vector<std::string> written;    // the paths made or changed
    std::vector<std::string> removed;
    std::vector<Note>        notes;
};

// Which time a written file is given. What was built from other contents must be older than it: the version's
// own is right where nothing in the directory is newer than what comes, or all that was built comes with it.
enum class Time : std::uint8_t { of_the_version, of_the_writing };

struct WriteBack {
    Version     target;
    Version     expected;
    Rules       rules;
    std::string before_name;    // the branch that keeps what directories held
    std::string writing;        // beneath this name the store says what each writing moves out of the way
    Cache       known {};       // what is known of the directory's files: a saving
    Time        time { Time::of_the_version };
};

// Writes into `to` what differs between `expected` and `target`; what is the same in both stays as it is
// there, whoever changed it. Fails, and changes nothing, when a path that differs is neither as `expected`
// has it nor as `target` does; the error names the version what is there was recorded as. A writing that
// ended half way is finished by asking again; one that failed says whether some of it is written (`in_part`).
// What such a one left in `to` goes with the next that succeeds, where the history holds the contents of all of
// it; otherwise it stays, whole, and is noted.
Result<WrittenBack> write_back(History& history, kal_dir to, const WriteBack& what);

// The names at the top of a directory that are those of writings. The store says which: whoever else writes there may give a
// directory such a name, and that is one of theirs.
class Writings {
public:
    static Result<Writings> of(History& history, const std::string& writing);
    bool has(std::string_view path) const { return names_.contains(path.substr(0, path.find('/'))); }
    const std::set<std::string, std::less<>>& names() const { return names_; }

private:
    std::set<std::string, std::less<>> names_;
};

// A writing that was ended from outside may have moved a file out of the way and not put the next in its place: it has its
// name again after this, and what else such a one left goes where the history holds the contents of all of it. How many files
// had no name. A writing that goes on is left alone. A directory is recorded after this and not before, or those would be
// missing in it.
Result<std::size_t> put_right(History& history, const std::string& writing, kal_dir to);

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

// What a writing keeps in the directory while it goes: new files before they are put in place, and old
// ones it moved out of the way.
constexpr std::string_view kStaging = ".xfs-writing-", kNew = "new-";

// The same thing at a path, whenever it was modified.
bool holds(const Listing& a, const Listing& b, const std::string& path) {
    const auto x = a.find(path);
    const auto y = b.find(path);
    if (x == a.end() || y == b.end()) return x == a.end() && y == b.end();
    return x->second.kind == y->second.kind && x->second.content == y->second.content
        && x->second.executable == y->second.executable;
}

struct Plan {
    std::vector<std::string> remove;     // files and links, to be moved out of the way
    std::vector<std::string> emptied;    // directories that go
    std::vector<std::string> make;       // directories that come
    std::vector<std::string> place;      // files and links that come
    std::vector<std::string> time;       // files whose time alone differs
};

Plan plan(const Listing& now, const Listing& expected, const Listing& target) {
    Plan out;
    for (const auto& [path, entry] : now) {
        const auto next = target.find(path);
        const bool stays = next != target.end() && next->second.kind == entry.kind;
        if (entry.kind == Kind::directory) {
            if (!stays) out.emptied.push_back(path);
        } else if (!stays || !holds(now, target, path)) {
            out.remove.push_back(path);
        } else if (next->second.modified_ns != entry.modified_ns) {
            // Only where the writing is what changes it.
            const auto was = expected.find(path);
            if (entry.kind == Kind::file && was != expected.end() && was->second.modified_ns != next->second.modified_ns)
                out.time.push_back(path);
        }
    }
    for (const auto& [path, entry] : target) {
        const auto there = now.find(path);
        const bool stays = there != now.end() && there->second.kind == entry.kind;
        if (entry.kind == Kind::directory) {
            if (!stays) out.make.push_back(path);
        } else if (!stays || !holds(now, target, path)) {
            out.place.push_back(path);
        }
    }
    std::ranges::reverse(out.emptied);    // the innermost first
    return out;
}

// A directory can only go when all it holds goes: a name no version holds keeps it.
Result<void> nothing_else(kal_dir to, const Plan& p) {
    const std::set<std::string_view> going = [&] {
        std::set<std::string_view> all(p.remove.begin(), p.remove.end());
        all.insert(p.emptied.begin(), p.emptied.end());
        return all;
    }();
    for (const auto& directory : p.emptied) {
        const auto names = list(to, directory);
        if (!names) return std::unexpected(names.error());
        for (const auto& [name, _] : *names)
            if (!going.contains(directory + "/" + name))
                return fail(Cause::not_allowed, std::format("{}/{} is in no version: {} cannot go; nothing was "
                                                            "written", directory, name, directory));
    }
    return {};
}

// A file or a link that comes, made in the directory a writing keeps its own in.
Result<void> stage(History& history, kal_dir staging, const std::string& at, const Entry& entry, Time time) {
    if (entry.kind == Kind::link) {
        const auto target = history.content_bytes(entry.content);
        if (!target) return std::unexpected(target.error());
        return make_link(staging, at, *target);
    }
    auto source = history.content(entry.content);
    if (!source) return std::unexpected(source.error());
    auto file = File::open(staging, at, kal::fs::open::write | kal::fs::open::create | kal::fs::open::exclusive);
    if (!file) return std::unexpected(file.error());
    std::vector<std::byte> piece(1 << 17);
    while (true) {
        const auto n = (*source)->read(piece);
        if (!n) return std::unexpected(n.error());
        if (*n == 0) break;
        if (auto written = file->write(std::span{piece}.first(*n)); !written) return written;
    }
    if (time == Time::of_the_version && volume_has(staging, kal::fs::modified_time)) {
        if (auto timed = file->set_modified(entry.modified_ns); !timed) return timed;
    }
    if (entry.executable && volume_has(staging, kal::fs::executable)) {
        if (auto marked = set_executable(staging, at, true); !marked) return marked;
    }
    return file->flush();
}

// Moves a name out of the way and checks that it is still what was recorded: what somebody changed
// meanwhile goes back.
Result<void> set_aside(kal_dir to, const std::string& path, kal_dir staging, const std::string& aside, const Cache& read,
                       const Listing& now) {
    // A rename is a change too: the volume's time of the last one is asked for before.
    const auto before = look(to, path);
    if (!before) return std::unexpected(before.error());
    if (auto moved = rename_name(to, path, staging, aside); !moved) return moved;
    const auto info = look(staging, aside);
    if (!info) return std::unexpected(info.error());
    const auto& entry = now.at(path);
    bool same = false;
    const auto seen = read.find(path);
    // Said to be changed also when only another name of the file went: then its bytes decide.
    const bool untouched = seen != read.end()
        && (before->changed_ns == 0 || seen->second.changed_ns == 0 || before->changed_ns == seen->second.changed_ns);
    if (entry.kind == Kind::link) {
        const auto target = read_link(staging, aside);
        same = target && ContentId::of(*target) == entry.content;
    } else if (info->records_run && info->executable != entry.executable) {
        same = false;
    } else if (untouched) {
        same = info->size == seen->second.size && info->modified_ns == seen->second.modified_ns
            && (!info->identified || info->identity == seen->second.identity);
    } else {
        // Too new to have been remembered by its times, or changed since: read it.
        auto file = File::open(staging, aside, kal::fs::open::read);
        if (!file) return std::unexpected(file.error());
        ContentHash hash;
        std::vector<std::byte> piece(1 << 16);
        for (std::size_t n = 1; n != 0;) {
            const auto got = file->read(piece);
            if (!got) return std::unexpected(got.error());
            n = *got;
            hash.update(std::span{piece}.first(n));
        }
        same = hash.finish() == entry.content;
    }
    if (same) return {};
    if (auto back = rename_name(staging, aside, to, path); !back) return back;
    return fail(Cause::moved, path + " changed while the directory was being written: record it again and merge");
}

// Who may use a file is its system's to know and is not in a version. One that takes the place of another is made to be used by whoever
// could use that one, where the volume carries it over (openkal 0.27.6, by the numbers of its positions: this is built with an earlier one
// as well): it takes a second name of the old file, whose first stays for the way back. The name it has then in the writing's own directory.
constexpr kal_uintptr kKeepsAccess = kal_uintptr{1} << 21, kKeepAccess = kal_uintptr{1} << 1;
std::string for_the_same(kal_dir staging, const std::string& next, const std::string& old, const Entry& entry) {
    if (entry.kind != Kind::file || (kal_fs_props(staging) & kKeepsAccess) == 0) return next;
    const auto was = look(staging, old);
    if (!was || was->node != Node::file) return next;
    const auto second = next + "-kept";
    if (kal_fs_hard_link(staging, old.data(), old.size(), staging, second.data(), second.size()) != kal_ok) return next;
    if (kal_fs_rename_flags(staging, next.data(), next.size(), staging, second.data(), second.size(), kKeepAccess) != kal_ok) {
        static_cast<void>(remove_name(staging, second));
        return next;
    }
    // Whether it is started is the version's to say, and came over as well.
    if (was->executable != entry.executable && volume_has(staging, kal::fs::executable)) static_cast<void>(set_executable(staging, second, entry.executable));
    return second;
}

// The names moved out of the way so far, and which each has in the writing's own directory.
using Aside = std::vector<std::pair<std::string, std::string>>;
std::string aside_name(std::size_t n) { return std::format("old-{}", n); }

// Locked while the writing goes on.
constexpr std::string_view kLock = "lock";

// Which name each will have there, written down before the first of them moves: a line for each path, `<bytes> <path>`, in the
// order of the numbers. It is in the store and not beside them: whoever has a say of what is in the directory, as a repository
// that was cloned, would have one of what is put where in it.

std::string encode_names(const std::vector<std::string>& paths) {
    std::string out;
    for (const auto& path : paths) out += std::format("{} {}\n", path.size(), path);
    return out;
}
std::vector<std::string> decode_names(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        std::size_t length = 0;
        const auto [last, problem] = std::from_chars(text.data(), text.data() + text.size(), length);
        const auto from = static_cast<std::size_t>(last - text.data()) + 1;
        if (problem != std::errc{} || from + length >= text.size() || text[from - 1] != ' ' || text[from + length] != '\n') break;
        out.emplace_back(text.substr(from, length));
        text.remove_prefix(from + length + 1);
    }
    return out;
}

Result<void> apply(History& history, kal_dir to, kal_dir staging, const Plan& p, const Listing& now,
                   const Listing& target, const Cache& read, Time time, Aside& aside, WrittenBack& out) {
    // All new contents first: a volume that is full says so before anything has changed.
    for (std::size_t i = 0; i < p.place.size(); ++i)
        if (auto staged = stage(history, staging, std::format("{}{}", kNew, i), target.at(p.place[i]), time); !staged)
            return staged;
    std::map<std::string_view, std::size_t> replaced;
    for (std::size_t i = 0; i < p.remove.size(); ++i) replaced.emplace(p.remove[i], i);
    const auto move_aside = [&](const std::string& path) {
        const auto where = aside_name(replaced.at(path));
        auto moved = set_aside(to, path, staging, where, read, now);
        if (moved) aside.emplace_back(path, where);
        return moved;
    };
    // What goes and gets no successor first; a file that is replaced, only when its successor is put
    // there, so that its name is away for no longer than that.
    const std::set<std::string_view> placing(p.place.begin(), p.place.end());
    for (const auto& path : p.remove) {
        if (placing.contains(path)) continue;
        if (auto moved = move_aside(path); !moved) return moved;
        if (!target.contains(path)) out.removed.push_back(path);
    }
    for (const auto& path : p.emptied) {
        if (auto removed = remove_name(to, path); !removed) return removed;
        if (!target.contains(path)) out.removed.push_back(path);
    }
    for (const auto& path : p.make) {
        if (auto made = make_directory(to, path); !made) return made;
        out.written.push_back(path);
    }
    for (std::size_t i = 0; i < p.place.size(); ++i) {
        auto from = std::format("{}{}", kNew, i);
        if (const auto old = replaced.find(p.place[i]); old != replaced.end()) {
            if (auto moved = move_aside(p.place[i]); !moved) return moved;
            from = for_the_same(staging, from, aside_name(old->second), target.at(p.place[i]));
        }
        const auto there = look(to, p.place[i]);
        if (!there) return std::unexpected(there.error());
        if (there->node != Node::absent)
            return fail(Cause::moved, p.place[i] + " appeared while the directory was being written");
        if (auto put = rename_name(staging, from, to, p.place[i]); !put) return put;
        out.written.push_back(p.place[i]);
    }
    for (const auto& path : p.time) {
        if (time == Time::of_the_writing || !volume_has(to, kal::fs::modified_time)) break;
        auto file = File::open(to, path, kal::fs::open::write);
        if (!file) return std::unexpected(file.error());
        if (auto timed = file->set_modified(target.at(path).modified_ns); !timed) return timed;
        out.written.push_back(path);
    }
    return {};
}

// Whether the history holds the contents of everything at `at`: nothing is lost where that goes.
Result<bool> all_held(History& history, kal_dir to, const std::string& at) {
    std::vector<std::string> todo {at};
    while (!todo.empty()) {
        const auto directory = std::move(todo.back());
        todo.pop_back();
        const auto names = list(to, directory);
        if (!names) return std::unexpected(names.error());
        for (const auto& [name, info] : *names) {
            const auto path = directory + "/" + name;
            // What came and was not put in place yet is the store's, all of it or the half that was written.
            if (directory == at && (name == kLock || (name.starts_with(kNew) && info.node != Node::directory))) continue;
            ContentId id;
            if (info.node == Node::directory) {
                todo.push_back(path);
                continue;
            } else if (info.node == Node::link) {
                const auto target = read_link(to, path);
                if (!target) return std::unexpected(target.error());
                id = ContentId::of(*target);
            } else if (info.node == Node::file) {
                auto file = File::open(to, path, kal::fs::open::read);
                if (!file) return std::unexpected(file.error());
                ContentHash hash;
                std::vector<std::byte> piece(1 << 16);
                for (std::size_t n = 1; n != 0;) {
                    const auto got = file->read(piece);
                    if (!got) return std::unexpected(got.error());
                    n = *got;
                    hash.update(std::span{piece}.first(n));
                }
                id = hash.finish();
            } else {
                return false;
            }
            const auto held = history.storage().size(Shelf::contents, id);
            if (!held) return std::unexpected(held.error());
            if (!*held) return false;
        }
    }
    return true;
}

// What a writing that did not finish left at `at`, removed where that loses nothing. False: it stays.
bool cleared(History& history, kal_dir to, const std::string& at) {
    const auto there = look(to, at);
    if (!there || there->node != Node::directory) return false;
    const auto held = all_held(history, to, at);
    return held && *held && remove_all(to, at).has_value();
}

// Whether something has come to a path, or to one above it: a file, where its directory was.
Result<bool> has_a_successor(kal_dir to, std::string_view path) {
    for (std::size_t end = path.find('/');; end = path.find('/', end + 1)) {
        const auto there = look(to, path.substr(0, end));
        if (!there) return std::unexpected(there.error());
        if (there->node == Node::absent) return false;
        if (end == path.npos || there->node != Node::directory) return true;
    }
}

// What was moved aside by a writing that failed and has no successor goes back. The first that cannot: it is where it was put.
Result<void> put_back(kal_dir to, kal_dir staging, const Aside& aside) {
    Result<void> done;
    const auto wrong = [&](const std::string& path, const Error& why) {
        if (done) done = fail(why.cause, std::format("{} cannot be put back: {}", path, why.what));
    };
    for (const auto& [path, where] : std::views::reverse(aside)) {
        const auto there = look(staging, where);
        if (there && there->node == Node::absent) continue;    // it is back already
        const auto next = has_a_successor(to, path);
        if (!next) wrong(path, next.error());
        if (!next || *next) continue;
        const auto slash = path.rfind('/');
        if (slash != path.npos)
            if (const auto made = make_directories(to, path.substr(0, slash)); !made) {
                wrong(path, made.error());
                continue;
            }
        if (const auto put = rename_name(staging, where, to, path); !put) wrong(path, put.error());
    }
    return done;
}

}  // namespace

Result<Writings> Writings::of(History& history, const std::string& writing) {
    const auto all = history.storage().names(writing);
    if (!all) return std::unexpected(all.error());
    Writings out;
    for (const auto& name : *all) out.names_.insert(std::string{kStaging} + name.substr(writing.size() + 1));
    return out;
}

Result<std::size_t> put_right(History& history, const std::string& writing, kal_dir to) {
    const auto all = Writings::of(history, writing);
    if (!all) return std::unexpected(all.error());
    std::size_t put = 0;
    for (const auto& left : all->names()) {
        const auto there = look(to, left);
        if (!there) return std::unexpected(there.error());
        if (there->node != Node::directory) continue;    // in another directory of the same history, or somebody removed it
        auto staging = open_directory(to, left);
        if (!staging) return std::unexpected(staging.error());
        auto lock = File::open(staging->get(), kLock, kal::fs::open::read | kal::fs::open::write);
        if (!lock) continue;    // it had not begun to move any
        if (kal::fs::lock_range(lock->get(), 0, 0, kal::fs::lock::exclusive) == kal_err_again) continue;
        const auto name = std::format("{}/{}", writing, left.substr(kStaging.size()));
        const auto text = history.storage().read(name);
        if (!text) return std::unexpected(text.error());
        const auto paths = decode_names(text->value_or(""));
        Aside aside;
        for (std::size_t i = 0; i < paths.size(); ++i) {
            const auto kept = look(staging->get(), aside_name(i));
            if (!kept) return std::unexpected(kept.error());
            if (kept->node == Node::absent) continue;
            const auto next = has_a_successor(to, paths[i]);
            if (!next) return std::unexpected(next.error());
            if (!*next) aside.emplace_back(paths[i], aside_name(i));
        }
        put += aside.size();
        if (const auto done = put_back(to, staging->get(), aside); !done)
            return fail(done.error().cause, std::format("a writing was ended when it had moved files into {}: {}", left, done.error().what));
        *lock = File{}, *staging = Directory{};    // what is open is not removed everywhere
        if (cleared(history, to, left))
            if (auto gone = history.storage().erase(name); !gone) return std::unexpected(gone.error());
    }
    return put;
}

Result<WrittenBack> write_back(History& history, kal_dir to, const WriteBack& what) {
    if (const auto right = put_right(history, what.writing, to); !right) return std::unexpected(right.error());
    const auto writings = Writings::of(history, what.writing);
    if (!writings) return std::unexpected(writings.error());
    const Patterns skip {what.rules.skip}, carry {what.rules.carry}, recorded {what.rules.only, false, true};
    const auto ours = [&](std::string_view path, bool directory) {
        if (skip.match(path) || carry.match(path)) return false;
        return recorded.empty() || recorded.match(path) || (directory && recorded.may_match_beneath(path));
    };
    const Classify choose = [&](std::string_view path, Node node) {
        if (writings->has(path)) return Take::present;
        return ours(path, node == Node::directory) ? Take::record : Take::ignore;
    };
    auto now = snapshot(history, to, choose, what.known);
    if (!now) return std::unexpected(now.error());
    auto expected = history.listing(what.expected.tree);
    auto target = history.listing(what.target.tree);
    if (!expected) return std::unexpected(expected.error());
    if (!target) return std::unexpected(target.error());
    for (auto* side : {&*expected, &*target})
        std::erase_if(*side, [&](const auto& e) { return !ours(e.first, e.second.kind == Kind::directory); });

    // What is there now is a version before anything is touched.
    const auto tree = history.put_listing(now->listing);
    if (!tree) return std::unexpected(tree.error());
    const auto last = history.head(what.before_name);
    if (!last) return std::unexpected(last.error());
    WrittenBack out;
    out.notes = std::move(now->notes);
    auto before = history.put_version(*tree, *last ? std::vector{**last} : std::vector<ContentId>{}, "before writing");
    if (!before) return std::unexpected(before.error());
    if (auto kept = history.move(what.before_name, *last, before->id); !kept) return std::unexpected(kept.error());
    out.before = std::move(*before);

    const auto moved = [&](const std::string& path) {
        return fail(Cause::moved, std::format("{} is not as expected: the directory changed; nothing was written. "
                                              "What it holds is recorded as {}: merge with that",
                                              path, out.before.id.text()));
    };
    std::set<std::string> paths;
    for (const auto* side : {&now->listing, &*expected, &*target})
        for (const auto& [path, _] : *side) paths.insert(path);
    for (const auto& path : paths) {
        if (holds(now->listing, *expected, path) || holds(now->listing, *target, path)) continue;
        if (!holds(*expected, *target, path)) return moved(path);
        if (const auto at = now->listing.find(path); at != now->listing.end()) target->insert_or_assign(path, at->second);
        else target->erase(path);
    }
    // What somebody took away meanwhile may have been above what is to be written, and what they made beneath
    // what is to go.
    for (const auto& [path, _] : *target)
        if (const auto slash = path.rfind('/'); slash != path.npos) {
            const auto above = target->find(path.substr(0, slash));
            if (above == target->end() || above->second.kind != Kind::directory) return moved(path.substr(0, slash));
        }
    const auto p = plan(now->listing, *expected, *target);
    // Where capitals are not told apart what a name finds may be one that goes, by its other spelling: the same file, and not only one
    // of a name that is alike.
    const auto goes = [&](const std::string& path, const Info& found) {
        return std::ranges::any_of(p.remove, [&](const std::string& one) {
            if (folded(one) != folded(path)) return false;
            const auto there = look(to, one);
            return there && there->node == found.node && there->identity == found.identity;
        });
    };
    for (const auto& path : p.place) {
        const auto there = look(to, path);
        if (!there) return std::unexpected(there.error());
        if (there->node != Node::absent && !now->listing.contains(path) && !goes(path, *there))
            return fail(Cause::not_allowed, path + " is there and no version holds it; nothing was written");
    }
    if (auto clear = nothing_else(to, p); !clear) return std::unexpected(clear.error());
    const auto called = random_name(), staging = std::string{kStaging} + called, name = std::format("{}/{}", what.writing, called);
    if (auto written = history.storage().write(name, encode_names(p.remove)); !written) return std::unexpected(written.error());
    if (auto made = make_directory(to, staging); !made) {
        static_cast<void>(history.storage().erase(name));
        return std::unexpected(made.error());
    }
    auto own = open_directory(to, staging);
    if (!own) return std::unexpected(own.error());
    auto lock = File::open(own->get(), kLock, kal::fs::open::read | kal::fs::open::write | kal::fs::open::create | kal::fs::open::exclusive);
    if (!lock) return std::unexpected(lock.error());
    static_cast<void>(kal::fs::lock_range(lock->get(), 0, 0, kal::fs::lock::exclusive));    // where the volume can
    Aside aside;
    auto done = apply(history, to, own->get(), p, now->listing, *target, now->cache, what.time, aside, out);
    const auto back = done ? Result<void>{} : put_back(to, own->get(), aside);
    *lock = File{}, *own = Directory{};    // a directory that is open is not removed everywhere
    const auto over = [&]() -> Result<void> {
        if (auto removed = remove_all(to, staging); !removed) return removed;
        return history.storage().erase(name);
    };
    const auto in_part = [](Error error) {
        error.in_part = true;
        return std::unexpected(std::move(error));
    };
    if (!done) {
        auto error = done.error();
        error.in_part = !back || !out.written.empty() || !out.removed.empty();
        if (back) static_cast<void>(over());
        else error.what += std::format("; {}, and is in {}", back.error().what, staging);
        error.what += "; the directory as it was is the version " + out.before.id.text();
        return std::unexpected(std::move(error));
    }
    if (auto removed = over(); !removed) return in_part(removed.error());
    for (const auto& left : now->present) {
        if (!cleared(history, to, left)) out.notes.push_back({left, "left by a writing that did not finish: look before removing it"});
        else if (auto gone = history.storage().erase(std::format("{}/{}", what.writing, left.substr(kStaging.size()))); !gone) return in_part(gone.error());
    }
    return out;
}

}  // namespace luban::xfs
