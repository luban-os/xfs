// luban.xfs.work: a branch and the writable directory it is being changed in. Its state is on the disk:
// it survives the end of the program at any point. What changed is found by comparing the directory
// with the version it came from, however the directory was made.
export module luban.xfs.work;

import std;
export import luban.xfs.compare;
export import luban.xfs.history;
export import luban.xfs.record;
export import luban.xfs.rules;
export import luban.xfs.writeback;

export namespace luban::xfs {

// What a branch does not show, and what it shows and does not take changes of.
struct Hidden {
    std::vector<std::string> unseen;       // not there
    std::vector<std::string> read_only;    // there; a change of it is refused when changes are collected
    std::vector<std::string> only;         // when given, nothing else is there
};

// How a working directory was made. A copy is a directory like any other in every respect, and is what is
// made where the environment cannot keep changes apart. Apart, the version laid out once is read and what
// is changed is kept beside it, so that nothing is copied for a branch, however large; but a directory of
// the version may not be renamed everywhere, and a program that does not copy then (`git mv`) fails.
enum class Way : std::uint8_t { copy, apart };

// A version of no more than this is copied where nothing is asked for: it takes some tenths of a second, as
// laying the version out for its first branch does. A larger one is branched apart.
inline constexpr std::size_t   kCopiedFiles = 20'000;
inline constexpr std::uint64_t kCopiedBytes = 256u << 20;

enum class Why : std::uint8_t {
    hidden,       // made under a name that is not shown: the real one stays
    read_only,    // changed, although it is only to be read
    carried,      // changed or made, but carried names are not recorded
    unplaced,     // made under a name this volume could not hold beside another
    unreadable    // there, and may not be read: it counts as unchanged
};
std::string_view name_of(Why why);

struct Refused {
    std::string path;
    Why         why { Why::hidden };
    bool operator==(const Refused&) const = default;
};

struct Changes {
    std::vector<Change>  changes;    // what a commit would record
    std::vector<Refused> refused;    // what it would leave out; it stays in the working directory
    std::vector<Note>    notes;
};

struct Committed {
    Version              version;    // the branch's, after
    std::vector<Change>  changes;
    std::vector<Refused> refused;
    std::vector<Note>    notes;
};

// Other contents in a branch for some files of its version. A branch begins with what `give` answers for a file
// that `named` says yes to, and what it records or shows as changed of such a file is what `take_back` answers,
// told what the branch was given for it and `from` what: both as they were, however `give` answers now. Of a file that
// was given contents more than once it is told of those the file holds as they were given, else of the last.
// take_back(path, g, g, x) must be x for the g that was given for x: what was not touched since is no change. No other file is read for it, and carried files stay as they are.
struct Filter {
    std::function<bool(std::string_view path)> named;
    std::function<std::optional<std::string>(std::string_view path, std::string_view contents)> give;    // nothing: as it is
    std::function<std::string(std::string_view path, std::string_view contents, std::string_view given, std::string_view from)> take_back;
    explicit operator bool() const { return named && give && take_back; }
};

// A file that was given other contents than its version has: those, and what it was given from. The two are the same
// where one that was given others before was then given what its version has.
struct GivenFile {
    std::string path;
    ContentId   from, as;
    bool operator==(const GivenFile&) const = default;
};

// Where the histories and the working directories are.
struct Place {
    std::shared_ptr<History>         history;
    std::shared_ptr<const Directory> area;    // `work/` and `frozen/` are made here
    // Nobody else writes in it. Whoever works in a branch does so beneath a directory of it, which is opened by its handle.
    Base at() const { return trusted(area->get()); }
};

// What a working directory is made from.
struct Origin {
    std::string            scope;      // encoded
    std::string            branch;
    Version                version;
    Rules                  rules;
    Hidden                 hidden;
    std::optional<kal_dir> carry_from;    // the directory carried names are copied from
    std::optional<Way>     way;           // asked for; nothing: as large as the version is
    Filter                 filter {};
};

class WorkingDirectory {
public:
    // Makes the branch and its directory. The branch is new, or holds `version` and is not open.
    static Result<WorkingDirectory> derive(const Place& place, const Origin& origin);
    // The one a branch has already. `held`: the branch's directory from whoever it was given to, where that is
    // still in use: a branch made apart cannot be made again then. A branch that was given other contents is
    // opened with what takes them back.
    static Result<WorkingDirectory> open(const Place& place, const std::string& scope, const std::string& branch,
                                         Directory held = {}, Filter filter = {});

    // A directory like any other: write in it, or grant it to a program that is started. Of a branch made
    // apart the handle is all there is: it has no name in the store, and is made again when the branch is
    // opened. While somebody still holds a directory of it that is refused as busy, or gives the one they hold:
    // there is never a second beside it.
    kal_dir directory() const;
    const Version& base() const;    // what it is compared with
    Way way() const;
    // Names of the version this volume could not hold: they are not there, and count as unchanged.
    const std::vector<std::string>& unplaced() const;
    // The files that were given other contents than their version has, by their paths, and of each all that it was ever
    // given here, the last at the end: whoever works here has seen it, whatever has become of it since.
    std::vector<GivenFile> given() const;

    // At any time, without disturbing what runs in it. `since`: compared with that version, not with base().
    Result<Changes> changes(const std::optional<Version>& since = std::nullopt);
    // Records what changed as a version and moves the branch to it. What writes into the directory
    // should be paused; one that does not hold still is said to be changing.
    Result<Committed> commit(std::string label);
    // A version written into this directory, as xfs::write_back into an ordinary one, in this directory's terms:
    // what was given here is compared as what it was given from, and what comes is given as at the start.
    Result<WrittenBack> write_back(WriteBack what);
    // Removes the directory and what was not committed. The branch keeps its versions.
    Result<void> discard();

private:
    struct State;
    std::shared_ptr<State> state_;
};

// The directories of the store's working directories, as `scope/branch`, encoded.
Result<std::vector<std::pair<std::string, std::string>>> working_directories(const Base& area);
// The versions they stand on, for what collects.
Result<std::vector<ContentId>> working_bases(const Place& place);

// The contents working directories were given and from what, by which they are taken back, for what collects.
Result<std::vector<ContentId>> working_given(const Place& place);

// A laid out tree a branch made apart reads: its name beneath `area`, and the tree it was laid from.
struct Laid {
    std::string name;
    ContentId   tree;
};
Result<std::vector<Laid>> working_laid(const Place& place);

// A version laid out as a directory, to be read and never written: files are second names of what the
// store holds where that says the same, copies otherwise. It can be removed and made again at any time.
// With a filter: as a branch of the version begins.
Result<Directory> freeze(const Place& place, const Version& version, const Filter& filter = {});

}  // namespace luban::xfs

module :private;

// openkal 0.27.4. Named weakly (openkal, clause 12.2): an image is also run by loaders that predate it, which
// bind nothing to the name.
extern "C" [[gnu::weak]] int kal_fs_dir_apart(struct kal_dir base, struct kal_dir kept, struct kal_dir* out);

namespace luban::xfs {

namespace {

constexpr std::string_view kState = "luban-xfs-work 1\n";
constexpr std::string_view kLaid  = "frozen/";

// Of each file that was given other contents, those, and what it was given from: all it was given, in that order.
struct Other {
    ContentId from, as;
    bool operator==(const Other&) const = default;
};
using Given = std::map<std::string, std::vector<Other>, std::less<>>;

void add(std::vector<Other>& all, const Other& one) {
    std::erase(all, one);
    all.push_back(one);
}
// What a file that holds `held` stands on: what it was given and holds as it was, else the last it was given.
const Other& stands_on(const std::vector<Other>& all, const ContentId& held) {
    const auto same = std::ranges::find_last(all, held, &Other::as);
    return same.empty() ? all.back() : same.front();
}

// The six lists a state holds, by the letter it writes before each of their items.
struct Lists {
    Rules                    rules;
    Hidden                   hidden;
    std::vector<std::string> unplaced;

    std::array<std::pair<char, std::vector<std::string>*>, 7> all() {
        return {{{'s', &rules.skip}, {'c', &rules.carry}, {'o', &rules.only}, {'u', &hidden.unseen},
                 {'r', &hidden.read_only}, {'O', &hidden.only}, {'x', &unplaced}}};
    }
};

// Where a branch made apart reads from, and when it was made.
struct Apart {
    std::string  laid;    // empty: the branch is a copy
    std::int64_t made { 0 };
};

struct Stored_ {
    ContentId base;
    ContentId pending;    // the version a commit was about to move the branch to
    bool      ready { false };
    Lists     lists;
    Apart     apart {};
    Given     given {};
};

std::string encode_state(Stored_ state) {
    std::string out = std::format("{}ready {}\nbase {}\npending {}\n", kState, state.ready ? 1 : 0, state.base.text(),
                                  state.pending.empty() ? "-" : state.pending.text());
    if (!state.apart.laid.empty()) out += std::format("apart {} {}\n", state.apart.made, state.apart.laid);
    for (const auto& [path, all] : state.given)
        for (const auto& other : all) out += std::format("g {} {} {} {}\n", other.from.text(), other.as.text(), path.size(), path);
    for (const auto& [letter, list] : state.lists.all())
        for (const auto& item : *list) out += std::format("{} {} {}\n", letter, item.size(), item);
    return out;
}

std::optional<Stored_> decode_state(std::string_view bytes) {
    if (!bytes.starts_with(kState)) return std::nullopt;
    bytes.remove_prefix(kState.size());
    const auto line = [&bytes](std::string_view word) -> std::optional<std::string_view> {
        const auto end = bytes.find('\n');
        if (!bytes.starts_with(word) || end == bytes.npos) return std::nullopt;
        const auto value = bytes.substr(word.size(), end - word.size());
        bytes.remove_prefix(end + 1);
        return value;
    };
    Stored_ out;
    const auto ready = line("ready "), base = line("base "), pending = line("pending ");
    const auto id = base ? ContentId::parse(*base) : std::nullopt;
    if (!ready || !id || !pending) return std::nullopt;
    out.ready = *ready == "1";
    out.base  = *id;
    if (const auto next = ContentId::parse(*pending)) out.pending = *next;
    if (const auto apart = line("apart ")) {
        const auto space = apart->find(' ');
        if (space == apart->npos
            || std::from_chars(apart->data(), apart->data() + space, out.apart.made).ec != std::errc{})
            return std::nullopt;
        out.apart.laid = apart->substr(space + 1);
    }
    while (bytes.starts_with("g ")) {
        const auto first = bytes.find(' ', 2);
        const auto space = first == bytes.npos ? bytes.npos : bytes.find(' ', first + 1);
        const auto next  = space == bytes.npos ? bytes.npos : bytes.find(' ', space + 1);
        if (next == bytes.npos) return std::nullopt;
        const auto from = ContentId::parse(bytes.substr(2, first - 2)), as = ContentId::parse(bytes.substr(first + 1, space - first - 1));
        std::size_t length = 0;
        if (!from || !as || std::from_chars(bytes.data() + space + 1, bytes.data() + next, length).ec != std::errc{}
            || bytes.size() < next + length + 2)
            return std::nullopt;
        out.given[std::string{bytes.substr(next + 1, length)}].push_back({*from, *as});
        bytes.remove_prefix(next + length + 2);
    }
    auto lists = out.lists.all();
    while (!bytes.empty()) {
        const auto at = std::ranges::find(lists, bytes[0], [](const auto& l) { return l.first; });
        std::size_t length = 0;
        const auto space = bytes.find(' ', 2);
        if (at == lists.end() || space == bytes.npos
            || std::from_chars(bytes.data() + 2, bytes.data() + space, length).ec != std::errc{}
            || bytes.size() < space + length + 2)
            return std::nullopt;
        at->second->emplace_back(bytes.substr(space + 1, length));
        bytes.remove_prefix(space + length + 2);
    }
    return out;
}

enum class Standing : std::uint8_t { plain, skipped, unseen, unplaced, carried, read_only };

// What each path of a working directory is, by the lists of its state.
struct View {
    Patterns                           skip, carry, recorded, unseen, read_only, shown;
    std::set<std::string, std::less<>> unplaced;

    View(const Lists& lists, bool fold)
        : skip(lists.rules.skip, fold), carry(lists.rules.carry, fold), recorded(lists.rules.only, false, true),
          unseen(lists.hidden.unseen, fold), read_only(lists.hidden.read_only, fold), shown(lists.hidden.only, false, true),
          unplaced(lists.unplaced.begin(), lists.unplaced.end()) {}

    Standing of(std::string_view path, bool directory) const {
        for (std::size_t end = 0; end != path.npos && !unplaced.empty();) {
            end = path.find('/', end + 1);
            if (unplaced.contains(path.substr(0, end))) return Standing::unplaced;
        }
        const auto outside = [&](const Patterns& list) {
            return !list.empty() && !list.match(path) && !(directory && list.may_match_beneath(path));
        };
        if (skip.match(path) || outside(recorded)) return Standing::skipped;
        if (unseen.match(path) || outside(shown)) return Standing::unseen;
        if (carry.match(path)) return Standing::carried;
        return read_only.match(path) ? Standing::read_only : Standing::plain;
    }
};

struct Placed {
    Cache                    index;
    std::vector<std::string> unplaced;
};

// A file of a version written into a directory, or given a second name there. It is not waited for: what
// is laid out can be laid again from what the store holds.
Result<std::optional<Cached>> place_file(History& history, const Base& into, const std::string& path, const Entry& entry,
                                         bool linked) {
    ++history.work().placed;
    if (linked) {
        const auto named = history.storage().link(entry.content, into, path, entry.modified_ns, entry.executable);
        if (!named) return std::unexpected(named.error());
        if (*named) return std::nullopt;
    }
    auto source = history.content(entry.content);
    if (!source) return std::unexpected(source.error());
    auto file = File::open(into, path, kal::fs::open::write | kal::fs::open::create | kal::fs::open::exclusive);
    if (!file) return std::unexpected(file.error());
    std::vector<std::byte> piece(std::min<std::uint64_t>(entry.size + 1, 1 << 17));
    while (true) {
        const auto n = (*source)->read(piece);
        if (!n) return std::unexpected(n.error());
        if (*n == 0) break;
        if (auto written = file->write(std::span{piece}.first(*n)); !written) return std::unexpected(written.error());
    }
    if (volume_has(into.directory, kal::fs::modified_time)) {
        if (auto timed = file->set_modified(entry.modified_ns); !timed) return std::unexpected(timed.error());
    }
    if (entry.executable && volume_has(into.directory, kal::fs::executable)) {
        if (auto marked = set_executable(into, path, true); !marked) return std::unexpected(marked.error());
    }
    const auto info = file->info();
    if (!info) return std::unexpected(info.error());
    return Cached{info->size,        info->modified_ns, info->changed_ns, info->identity,
                  entry.modified_ns, entry.executable,  entry.content};
}

bool not_held(const Error& error) { return error.cause == Cause::exists || error.cause == Cause::invalid; }

// Lays out what `wanted` takes of a listing in an empty directory that nobody else has yet. A name the volume
// cannot hold beside another is left out and said.
Result<Placed> lay_out(History& history, const Listing& listing, const Base& into,
                       const std::function<bool(const std::string&, Kind)>& wanted, bool linked) {
    Placed out;
    const bool fold  = !volume_has(into.directory, kal::fs::case_sensitive);
    const bool links = volume_has(into.directory, kal::fs::make_links);
    std::set<std::string> names, missing;
    std::vector<std::pair<const std::string*, const Entry*>> files;
    for (const auto& [path, entry] : listing) {
        const auto slash = path.rfind('/');
        if (slash != path.npos && missing.contains(path.substr(0, slash))) {
            missing.insert(path);
            continue;
        }
        if (!wanted(path, entry.kind)) continue;
        Result<void> made {};
        if (fold && !names.insert(folded(path)).second) made = fail(Cause::exists, path);
        else if (entry.kind == Kind::directory) made = make_directory(into, path);
        else if (entry.kind == Kind::link) {
            const auto target = history.content_bytes(entry.content);
            if (!target) return std::unexpected(target.error());
            made = links ? make_link(into, path, *target) : fail(Cause::invalid, "no links here");
        } else {
            files.emplace_back(&path, &entry);
        }
        if (made) continue;
        // A volume that holds links may refuse to make them for this program.
        const bool refused_link = entry.kind == Kind::link && made.error().cause == Cause::not_allowed;
        if (!not_held(made.error()) && !refused_link) return std::unexpected(made.error());
        missing.insert(path);
        out.unplaced.push_back(path);
    }
    // Of two files with the same contents only one is a second name of the store's: two names of one file
    // would be written together in a branch that keeps its changes apart over this tree.
    std::set<ContentId> named;
    std::vector<char> link(files.size(), 0);
    for (std::size_t i = 0; linked && i < files.size(); ++i) link[i] = named.insert(files[i].second->content).second;
    std::vector<std::optional<Cached>> placed(files.size());
    std::vector<char> refused(files.size(), 0);
    const auto all = in_parallel(files.size(), [&](std::size_t i) -> Result<void> {
        auto one = place_file(history, into, *files[i].first, *files[i].second, link[i] != 0);
        if (!one) {
            if (!not_held(one.error())) return std::unexpected(one.error());
            refused[i] = 1;
        } else {
            placed[i] = std::move(*one);
        }
        return {};
    });
    if (!all) return std::unexpected(all.error());
    const auto now = now_ns();
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (refused[i]) out.unplaced.push_back(*files[i].first);
        else if (placed[i] && !recent(placed[i]->stated_ns, now)) out.index.emplace(*files[i].first, *placed[i]);
    }
    return out;
}

// A tree laid out before the store was last opened was never waited for: what a loss of power cut short or
// lost is laid again.
Result<void> make_whole(History& history, const Listing& listing, const Base& into) {
    for (const auto& [path, entry] : listing) {
        const auto info = look(into, path);
        if (!info) return std::unexpected(info.error());
        const auto node = entry.kind == Kind::directory ? Node::directory
                        : entry.kind == Kind::link      ? Node::link
                                                        : Node::file;
        if (info->node == node && (node != Node::file || info->size == entry.size)) continue;
        if (info->node != Node::absent)
            if (auto removed = remove_all(into, path); !removed) return removed;
        if (entry.kind == Kind::directory) {
            if (auto made = make_directory(into, path); !made) return made;
        } else if (entry.kind == Kind::link) {
            const auto target = history.content_bytes(entry.content);
            if (!target) return std::unexpected(target.error());
            if (auto made = make_link(into, path, *target); !made) return made;
        } else if (auto placed = place_file(history, into, path, entry, false); !placed) {
            return std::unexpected(placed.error());
        }
    }
    return {};
}

// The carried names of a directory, copied into another that nobody else has yet. They go past the store: it never holds them.
Result<void> carry_over(kal_dir from, const Base& into, const View& view, Cache& index) {
    const Classify choose = [&](std::string_view path, Node node) {
        const auto standing = view.of(path, node == Node::directory);
        if (standing == Standing::skipped || standing == Standing::unseen) return Take::ignore;
        return Take::record;
    };
    std::vector<std::string> todo {""};
    while (!todo.empty()) {
        const auto at = std::move(todo.back());
        todo.pop_back();
        const auto in    = open_directory(from, at);
        const auto names = in ? list(*in, at) : Result<Names>{std::unexpected(in.error())};
        if (!names) return std::unexpected(names.error());
        for (const auto& [name, info] : *names) {
            const auto path = at.empty() ? name : at + "/" + name;
            if (choose(path, info.node) == Take::ignore) continue;
            if (info.node == Node::directory) {
                todo.push_back(path);
                continue;
            }
            if (info.node != Node::file || view.of(path, false) != Standing::carried) continue;
            const auto slash = path.rfind('/');
            if (slash != path.npos) {
                if (auto made = make_directories(into, path.substr(0, slash)); !made) return std::unexpected(made.error());
            }
            auto source = File::open(in->get(), name, kal::fs::open::read);
            if (!source) return std::unexpected(source.error());
            auto target = File::open(into, path, kal::fs::open::write | kal::fs::open::create | kal::fs::open::truncate);
            if (!target) return std::unexpected(target.error());
            ContentHash hash;
            std::vector<std::byte> piece(1 << 16);
            while (true) {
                const auto n = source->read(piece);
                if (!n) return std::unexpected(n.error());
                if (*n == 0) break;
                hash.update(std::span{piece}.first(*n));
                if (auto written = target->write(std::span{piece}.first(*n)); !written) return written;
            }
            if (volume_has(into.directory, kal::fs::modified_time)) {
                if (auto timed = target->set_modified(info.modified_ns); !timed) return timed;
            }
            if (info.executable && volume_has(into.directory, kal::fs::executable)) {
                if (auto marked = set_executable(into, path, true); !marked) return marked;
            }
            const auto written = target->info();
            if (!written) return std::unexpected(written.error());
            index.insert_or_assign(path, Cached{written->size, written->modified_ns, written->changed_ns,
                                                written->identity, info.modified_ns, info.executable, hash.finish()});
        }
    }
    return {};
}

std::string home(const std::string& scope, const std::string& branch) { return "work/" + scope + "/" + branch; }

std::string branch_name(const std::string& scope, const std::string& branch) {
    return "scopes/" + scope + "/" + branch;
}

Result<std::optional<Stored_>> read_state(const Base& area, const std::string& at) {
    for (const auto* file : {"/state", "/state.new"}) {
        const auto info = look(area, at + file);
        if (!info) return std::unexpected(info.error());
        if (info->node != Node::file) continue;
        const auto bytes = read_text(area, at + file);
        if (!bytes) return std::unexpected(bytes.error());
        if (auto state = decode_state(*bytes)) return state;
    }
    return std::nullopt;
}

// `durable` false only for the word that a directory is being made: one lost or cut short reads as none.
Result<void> write_state(const Base& area, const std::string& at, const Stored_& state, bool durable = true) {
    if (auto written = write_text(area, at + "/state.new", encode_state(state), durable); !written) return written;
    return rename_name(area, at + "/state.new", area, at + "/state");
}

Result<File> hold(const Base& area, const std::string& at) {
    auto lock = File::open(area, at + "/lock", kal::fs::open::read | kal::fs::open::write | kal::fs::open::create);
    if (!lock) return lock;
    if (volume_has(area.directory, kal::fs::locks)
        && kal::fs::lock_range(lock->get(), 0, 0, kal::fs::lock::exclusive) != kal_ok)
        return fail(Cause::busy, "the branch's working directory is open already");
    return lock;
}

}  // namespace

namespace {

using Wanted = std::function<bool(const std::string&, Kind)>;

// Contents as an entry names them: put into the store where `keep`, else only named.
Result<ContentId> named_as(History& history, std::string_view bytes, bool keep) {
    if (!keep) return ContentId::of(bytes);
    const auto stored = history.put_bytes(Shelf::contents, bytes);
    if (!stored) return std::unexpected(stored.error());
    return stored->id;
}

// The entry of a file, given what the filter answers for it. False: it stays as it is.
Result<bool> give_one(History& history, const Filter& filter, std::string_view path, Entry& entry) {
    const auto bytes = history.content_bytes(entry.content);
    if (!bytes) return std::unexpected(bytes.error());
    const auto other = filter.give(path, *bytes);
    if (!other || *other == *bytes) return false;
    const auto id = named_as(history, *other, true);
    if (!id) return std::unexpected(id.error());
    entry.content = *id;
    entry.size    = other->size();
    return true;
}

// A tree with what the filter gives in it, and of each file given what it was.
struct GivenTree {
    ContentId tree;
    Given     from;
};

Result<GivenTree> give(History& history, const ContentId& tree, const Filter& filter, const Wanted& wanted) {
    GivenTree out {tree, {}};
    if (!filter) return out;
    auto listing = history.listing(tree);
    if (!listing) return std::unexpected(listing.error());
    for (auto& [path, entry] : *listing) {
        if (entry.kind != Kind::file || !filter.named(path) || !wanted(path, entry.kind)) continue;
        const auto from  = entry.content;
        const auto given = give_one(history, filter, path, entry);
        if (!given) return std::unexpected(given.error());
        if (*given) out.from[path].push_back({from, entry.content});
    }
    if (out.from.empty()) return out;
    const auto made = history.put_listing(*listing);
    if (!made) return std::unexpected(made.error());
    // What is laid out from it can be laid again.
    if (auto settled = history.storage().settle(); !settled) return std::unexpected(settled.error());
    out.tree = *made;
    return out;
}

}  // namespace

struct WorkingDirectory::State {
    Place       place;
    std::string scope, branch;
    Version     base;
    Lists       lists;
    Apart       apart;
    Given       given;
    Filter      filter;
    Directory   files;
    File        lock;
    std::mutex  guard;
    // The names of the base and the trees of its directories, once they were wanted.
    std::shared_ptr<const Listing> names;
    Directories                    trees;
    ContentId                      names_of;

    std::string at() const { return home(scope, branch); }
    std::string writing() const { return "writing/" + scope; }

    Result<void> save(const ContentId& pending = {}) {
        return write_state(place.at(), at(), {base.id, pending, true, lists, apart, given});
    }

    Result<Cache> index() const {
        const auto info = look(place.at(), at() + "/index");
        if (!info) return std::unexpected(info.error());
        if (info->node != Node::file) return Cache{};
        const auto bytes = read_text(place.at(), at() + "/index");
        if (!bytes) return std::unexpected(bytes.error());
        auto cache = decode_cache(*bytes);
        if (apart.laid.empty()) return cache;
        // A handle made anew counts as another device: the number that stays is the node's.
        const auto here = look(files.get(), ".");
        if (!here) return std::unexpected(here.error());
        for (auto& [_, cached] : cache)
            if (cached.identity != decltype(cached.identity){}) cached.identity[0] = here->identity[0];
        return cache;
    }

    // What the directory holds now, with what was not shown or may not be changed as the version has it.
    struct Collected {
        std::shared_ptr<const Listing> before;
        Listing              after;
        std::vector<Refused> refused;
        std::vector<Note>    notes;
        Cache                cache;
    };
    Result<bool>  derive_apart(const ContentId& tree);
    Result<Cache> derive_copy(const ContentId& tree);
    Result<Collected> collect(bool keep);
    Result<void> take_back(Listing& after, const Listing& before, bool keep);
    Result<void> in_its_terms(WriteBack& what);
    // The files of a branch made apart have no record of their own: what the version says of them stands
    // in for one, but for those too new when the branch was made to be told by their time.
    void expect(const Listing& version, const View& view, Cache& known) const;
    Result<void> carried(const View& view, const std::vector<std::string>& present, const Cache& index,
                         std::vector<Refused>& refused);
    Result<std::shared_ptr<const Listing>> base_names();
    Result<std::vector<Change>> differences(const ContentId& before, const Listing& after);
};

void WorkingDirectory::State::expect(const Listing& version, const View& view, Cache& known) const {
    for (const auto& [path, entry] : version) {
        if (entry.kind != Kind::file || recent(entry.modified_ns, apart.made)) continue;
        if (view.of(path, false) == Standing::carried || given.contains(path)) continue;
        known.try_emplace(path, Cached{entry.size, entry.modified_ns, apart.made, {}, entry.modified_ns,
                                       entry.executable, entry.content});
    }
}

// What was made or changed under the carried names: said, and never read into the store.
Result<void> WorkingDirectory::State::carried(const View& view, const std::vector<std::string>& present,
                                              const Cache& index, std::vector<Refused>& refused) {
    std::set<std::string_view> seen;
    for (const auto& path : present) {
        if (view.of(path, false) != Standing::carried) continue;
        seen.insert(path);
        const auto was = index.find(path);
        if (was == index.end()) {
            refused.push_back({path, Why::carried});
            continue;
        }
        const auto info = look(files.get(), path);
        if (!info) return std::unexpected(info.error());
        if (info->size == was->second.size && info->modified_ns == was->second.modified_ns
            && (info->changed_ns == 0 || was->second.changed_ns == 0 || info->changed_ns == was->second.changed_ns))
            continue;
        if (info->node != Node::file) {
            refused.push_back({path, Why::carried});
            continue;
        }
        auto file = File::open(files.get(), path, kal::fs::open::read);
        if (!file && (file.error().cause == Cause::not_found || file.error().cause == Cause::exists)) {
            refused.push_back({path, Why::carried});    // no file any more
            continue;
        }
        if (!file) return std::unexpected(file.error());
        ContentHash hash;
        std::vector<std::byte> piece(1 << 16);
        while (true) {
            const auto n = file->read(piece);
            if (!n) return std::unexpected(n.error());
            if (*n == 0) break;
            hash.update(std::span{piece}.first(*n));
        }
        if (hash.finish() != was->second.content) refused.push_back({path, Why::carried});
    }
    for (const auto& [path, _] : index)
        if (view.of(path, false) == Standing::carried && !seen.contains(path)) refused.push_back({path, Why::carried});
    return {};
}

Result<WorkingDirectory::State::Collected> WorkingDirectory::State::collect(bool keep) {
    History& history = *place.history;
    const View view {lists, !volume_has(files.get(), kal::fs::case_sensitive)};
    auto known = index();
    if (!known) return std::unexpected(known.error());
    const auto held = base_names();
    if (!held) return std::unexpected(held.error());
    const Listing& before = **held;
    if (!apart.laid.empty()) expect(before, view, *known);
    if (keep)
        if (const auto right = put_right(history, writing(), files.get()); !right) return std::unexpected(right.error());
    const auto writings = Writings::of(history, writing());
    if (!writings) return std::unexpected(writings.error());
    const Classify choose = [&](std::string_view path, Node node) {
        if (writings->has(path)) return Take::ignore;
        const bool directory = node == Node::directory;
        const auto standing = view.of(path, directory);
        if (standing == Standing::plain || standing == Standing::read_only) return Take::record;
        return standing == Standing::carried && directory ? Take::record : Take::present;
    };
    // A directory in which nothing differs from its base was so at one moment: a second look would tell nothing more.
    const auto as_base = [&before](const Listing& listing) { return listing == before; };
    auto now = snapshot(history, files.get(), choose, *known, {.keep = keep, .passes = keep ? 8 : 1, .known = as_base});
    if (!now) return std::unexpected(now.error());

    Collected out {*held, std::move(now->listing), {}, std::move(now->notes), std::move(now->cache)};
    std::erase_if(out.after, [&](const auto& e) {
        return view.of(e.first, e.second.kind == Kind::directory) == Standing::carried;
    });
    // What is there and may not be read was not removed: it is as the version has it, with all beneath it, and that is said.
    for (const auto& path : now->closed) {
        out.refused.push_back({path, Why::unreadable});
        std::erase_if(out.notes, [&](const Note& n) { return n.path == path; });
        if (const auto was = before.find(path); was != before.end()) out.after.insert_or_assign(path, was->second);
        for (auto it = before.lower_bound(path + "/"); it != before.end() && it->first.starts_with(path + "/"); ++it) out.after.insert_or_assign(it->first, it->second);
    }
    if (auto back = take_back(out.after, before, keep); !back) return std::unexpected(back.error());
    std::vector<std::string> noticed;
    for (const auto& path : now->present) {
        const auto info = look(files.get(), path);
        if (!info) return std::unexpected(info.error());
        const auto standing = view.of(path, info->node == Node::directory);
        if (standing == Standing::unseen) out.refused.push_back({path, Why::hidden});
        else if (standing == Standing::unplaced) out.refused.push_back({path, Why::unplaced});
        else if (standing == Standing::carried) noticed.push_back(path);
        else out.notes.push_back({path, "not recorded by the rules of its scope"});
    }
    if (auto checked = carried(view, noticed, *known, out.refused); !checked) return std::unexpected(checked.error());

    // What is not shown is as the version has it.
    for (const auto& [path, entry] : before) {
        const auto standing = view.of(path, entry.kind == Kind::directory);
        if (standing == Standing::plain || standing == Standing::read_only) continue;
        out.after.insert_or_assign(path, entry);
    }
    // So is what is only to be read, and a change of it is said.
    std::set<std::string> touched;
    for (const Listing* side : {&before, static_cast<const Listing*>(&out.after)})
        for (const auto& [path, entry] : *side)
            if (view.of(path, entry.kind == Kind::directory) == Standing::read_only) touched.insert(path);
    for (const auto& path : touched) {
        const auto was = before.find(path);
        const auto is  = out.after.find(path);
        const bool there = was != before.end();
        if (there && is != out.after.end() && was->second == is->second) continue;
        out.refused.push_back({path, Why::read_only});
        if (there) out.after.insert_or_assign(path, was->second);
        else out.after.erase(path);
    }
    // What is beneath must be beneath a directory: where a file took one's place above what stays,
    // the directory stays.
    std::vector<std::string> above;
    for (const auto& [path, _] : out.after)
        for (auto end = path.find('/'); end != path.npos; end = path.find('/', end + 1)) {
            const auto parent = std::string_view{path}.substr(0, end);
            const auto at = out.after.find(parent);
            if (at == out.after.end() || at->second.kind != Kind::directory) above.emplace_back(parent);
        }
    for (const auto& path : above) {
        const auto at = out.after.find(path);
        if (at != out.after.end() && at->second.kind != Kind::directory) out.refused.push_back({path, Why::hidden});
        out.after.insert_or_assign(path, directory_entry());
    }
    std::ranges::sort(out.refused, {}, &Refused::path);
    return out;
}

// What was given is turned back: a file of which nothing else was made is as the version has it.
Result<void> WorkingDirectory::State::take_back(Listing& after, const Listing& before, bool keep) {
    History& history = *place.history;
    for (const auto& [path, all] : given) {
        const auto is = after.find(path);
        if (is == after.end() || is->second.kind != Kind::file) continue;
        const auto& other = stands_on(all, is->second.content);
        const auto held = keep ? history.content_bytes(is->second.content) : read_text(files.get(), path);
        if (!held) {
            if (held.error().cause == Cause::not_found || held.error().cause == Cause::exists) continue;    // gone since it was looked at
            return std::unexpected(held.error());
        }
        const auto was_given = history.content_bytes(other.as), began = history.content_bytes(other.from);
        if (!was_given) return std::unexpected(was_given.error());
        if (!began) return std::unexpected(began.error());
        const auto back = filter.take_back(path, *held, *was_given, *began);
        const auto id = named_as(history, back, keep);
        if (!id) return std::unexpected(id.error());
        const auto was = before.find(path);
        if (was != before.end() && was->second.kind == Kind::file && was->second.content == *id
            && was->second.executable == is->second.executable)
            is->second = was->second;
        else
            is->second = file_entry(*id, back.size(), is->second.modified_ns, is->second.executable);
    }
    return {};
}

// The two versions of a writing as this directory would hold them. Of a named file that differs between them: where
// the directory's, turned back, is as expected, that is what is expected, and what comes is given; where it is what
// comes, it is there already. Anything else is left for the writing to refuse.
Result<void> WorkingDirectory::State::in_its_terms(WriteBack& what) {
    if (!filter) return {};
    History& history = *place.history;
    auto expected = history.listing(what.expected.tree);
    if (!expected) return std::unexpected(expected.error());
    auto target = history.listing(what.target.tree);
    if (!target) return std::unexpected(target.error());
    std::set<std::string> paths;
    for (const auto* side : {&*expected, &*target})
        for (const auto& [path, entry] : *side)
            if (entry.kind == Kind::file && (given.contains(path) || filter.named(path))) paths.insert(path);
    for (const auto& path : paths) {
        const auto was = expected->find(path);
        const auto comes = target->find(path);
        const bool there = was != expected->end() && was->second.kind == Kind::file;
        const bool coming = comes != target->end() && comes->second.kind == Kind::file;
        if (there && coming && was->second.content == comes->second.content
            && was->second.executable == comes->second.executable)
            continue;
        const auto info = look(files.get(), path);
        if (!info) return std::unexpected(info.error());
        if (info->node == Node::file) {
            const auto held = read_text(files.get(), path);
            if (!held) return std::unexpected(held.error());
            auto real = *held;
            if (const auto all = given.find(path); all != given.end()) {
                const auto& other = stands_on(all->second, ContentId::of(*held));
                const auto was_given = history.content_bytes(other.as), began = history.content_bytes(other.from);
                if (!was_given) return std::unexpected(was_given.error());
                if (!began) return std::unexpected(began.error());
                real = filter.take_back(path, *held, *was_given, *began);
            }
            const auto id = ContentId::of(real);
            const auto here = named_as(history, *held, true);
            if (!here) return std::unexpected(here.error());
            if (coming && comes->second.content == id) {
                add(given[path], {id, *here});
                comes->second.content = *here;
                comes->second.size    = held->size();
                continue;
            }
            if (!there || was->second.content != id) continue;
            was->second.content = *here;
            was->second.size    = held->size();
        }
        if (!coming) continue;
        const auto from = comes->second.content;
        const auto other = give_one(history, filter, path, comes->second);
        if (!other) return std::unexpected(other.error());
        if (*other || given.contains(path)) add(given[path], {from, comes->second.content});
    }
    const auto expects = history.put_listing(*expected);
    if (!expects) return std::unexpected(expects.error());
    const auto brings = history.put_listing(*target);
    if (!brings) return std::unexpected(brings.error());
    what.expected.tree = *expects;
    what.target.tree   = *brings;
    return history.storage().settle();
}

Result<std::shared_ptr<const Listing>> WorkingDirectory::State::base_names() {
    if (names && names_of == base.id) return names;
    auto listing = place.history->listing(base.tree, &trees);
    if (!listing) return std::unexpected(listing.error());
    names    = std::make_shared<const Listing>(std::move(*listing));
    names_of = base.id;
    return names;
}

Result<std::vector<Change>> WorkingDirectory::State::differences(const ContentId& before, const Listing& after) {
    History& history = *place.history;
    const auto held = base_names();
    if (!held) return std::unexpected(held.error());
    const auto changed = differing(**held, after);
    if (changed.empty() && before == base.tree) return std::vector<Change>{};
    std::map<ContentId, std::shared_ptr<const Tree>> made;
    Directories anew = trees;
    const auto root = changed.empty() ? Result<ContentId>{base.tree}
                                      : trees_anew(after, anew, changed, [&made](const Tree& tree) -> Result<ContentId> {
                                            const auto id = tree.id();
                                            made.try_emplace(id, std::make_shared<const Tree>(tree));
                                            return id;
                                        });
    if (!root) return std::unexpected(root.error());
    std::optional<Error> failed;
    const TreeSource source = [&](const ContentId& id) -> std::shared_ptr<const Tree> {
        if (const auto at = made.find(id); at != made.end()) return at->second;
        auto held = history.tree(id);
        if (held) return *held;
        failed = held.error();
        return nullptr;
    };
    auto changes = compare(source, before, *root);
    if (!changes) return std::unexpected(failed.value_or(Error{Cause::damaged, "a tree is missing"}));
    return std::move(*changes);
}

std::string_view name_of(Why why) {
    constexpr std::array<std::string_view, 5> names {"hidden", "read-only", "carried", "unplaced", "unreadable"};
    return names[static_cast<std::size_t>(why)];
}

namespace {

// The name beneath `area` of a tree laid out under frozen/: all of it, or what `wanted` takes, which `what`
// tells from anything else that may be wanted of a tree. Whole or not there; one laid out before the store
// was opened is made whole first. Fails as unsupported where the volume cannot hold all of it.
Result<std::string> lay_frozen(History& history, const Base& area, const ContentId& tree, const Wanted& wanted,
                               const std::string& what = {}) {
    const std::lock_guard one {history.laying_out()};
    const auto asked = tree.text() + what;
    if (const auto known = history.laid_as().find(asked);
        known != history.laid_as().end() && history.laid().contains(known->second)) {
        const auto there = look(area, known->second);
        if (!there) return std::unexpected(there.error());
        if (there->node == Node::directory) return known->second;    // else it was removed, and is laid again
    }
    auto listing = history.listing(tree);
    if (!listing) return std::unexpected(listing.error());
    std::string left;
    std::erase_if(*listing, [&](const auto& entry) {
        if (wanted(entry.first, entry.second.kind)) return false;
        left += entry.first + '\0';
        return true;
    });
    auto at = std::string{kLaid} + tree.text().substr(tree.text().find(':') + 1);
    if (!left.empty()) at += "-" + ContentId::of(left).text().substr(7, 16);
    const auto info = look(area, at);
    if (!info) return std::unexpected(info.error());
    if (info->node == Node::directory) {
        if (history.laid().contains(at)) {
            history.laid_as()[asked] = at;
            return at;
        }
        const auto held = open_directory(area, at);
        if (!held) return std::unexpected(held.error());
        if (auto whole = make_whole(history, *listing, trusted(held->get())); !whole) return std::unexpected(whole.error());
    } else {
        const auto making = at + ".new";
        if (auto cleared = remove_all(area, making); !cleared) return std::unexpected(cleared.error());
        {
            auto into = make_directories(area, making);
            if (!into) return std::unexpected(into.error());
            // A second name writes into what the store holds: only where the tree can be given out to be read.
            const auto placed = lay_out(history, *listing, trusted(into->get()), [](const std::string&, Kind) { return true; },
                                        volume_has(into->get(), kal::fs::attenuate));
            if (!placed) return std::unexpected(placed.error());
            if (!placed->unplaced.empty())
                return fail(Cause::unsupported, std::format("this volume cannot hold {} as the version has it",
                                                            placed->unplaced.front()));
        }
        // Renamed with no handle left on it.
        if (auto named = rename_name(area, making, area, at); !named) return std::unexpected(named.error());
    }
    history.laid().insert(at);
    history.laid_as()[asked] = at;
    return at;
}

// Whether a version is within what is copied unasked. It is looked at no further than that.
Result<bool> copied_in_a_moment(History& history, const ContentId& tree) {
    std::vector<ContentId> todo {tree};
    std::size_t files = 0;
    std::uint64_t bytes = 0;
    while (!todo.empty() && files <= kCopiedFiles && bytes <= kCopiedBytes) {
        const auto held = history.tree(todo.back());
        if (!held) return std::unexpected(held.error());
        todo.pop_back();
        for (const auto& [_, entry] : (*held)->entries()) {
            if (entry.kind == Kind::directory) todo.push_back(entry.content);
            else ++files;
            bytes += entry.size;
        }
    }
    return files <= kCopiedFiles && bytes <= kCopiedBytes;
}

// What a branch made apart is shown of its version.
Wanted shown(const View& view) {
    return [&view](const std::string& path, Kind kind) {
        const auto standing = view.of(path, kind == Kind::directory);
        return standing == Standing::plain || standing == Standing::read_only || standing == Standing::carried;
    };
}

// What `shown` takes is decided by these.
std::string asked_of(Lists lists, bool fold) {
    std::string out = fold ? "f" : "s";
    for (const auto& [letter, list] : lists.all()) {
        out += '\0';
        out += letter;
        for (const auto& item : *list) out += '\0' + item;
    }
    return out;
}

// The handle that reads the laid out tree `laid` and keeps changes in `at`/kept.
Result<Directory> apart_over(const Base& area, const std::string& laid, const std::string& at) {
    const auto base = open_directory(area, laid);
    if (!base) return std::unexpected(base.error());
    const auto kept = open_directory(area, at + "/kept");
    if (!kept) return std::unexpected(kept.error());
    if (kal_fs_dir_apart == nullptr)
        return fail(Cause::unsupported, "the branch was made apart, which cannot be done here any more");
    kal_dir out {};
    const int e = kal_fs_dir_apart(base->get(), kept->get(), &out);
    if (e == kal_err_again) return fail(Cause::busy, "somebody still holds the branch's directory");
    if (e != kal_ok) return fail_of(e, "keeping changes apart for", at);
    return Directory{out};
}

// What the volume says the time is, on the clock that says when a file was changed: of a directory made now.
Result<std::int64_t> volume_time(const Base& area, const std::string& at) {
    if (auto made = make_directory(area, at); !made) return std::unexpected(made.error());
    const auto there = look(area, at);
    if (!there) return std::unexpected(there.error());
    if (auto removed = remove_name(area, at); !removed) return std::unexpected(removed.error());
    return there->changed_ns != 0 ? there->changed_ns : now_ns();
}

}  // namespace

// Makes the directory of a branch apart. False where that cannot be done here, and nothing is left.
Result<bool> WorkingDirectory::State::derive_apart(const ContentId& tree) {
    const Base area = place.at();
    const auto kept = make_directories(area, at() + "/kept");
    if (!kept) return std::unexpected(kept.error());
    if (volume_has(kept->get(), kal::fs::apart) && kal_fs_dir_apart != nullptr) {
        const bool fold = !volume_has(area.directory, kal::fs::case_sensitive);
        const View view {lists, fold};
        const auto laid = lay_frozen(*place.history, area, tree, shown(view), asked_of(lists, fold));
        if (!laid && laid.error().cause != Cause::unsupported) return std::unexpected(laid.error());
        if (laid) {
            auto out = apart_over(area, *laid, at());
            if (out) {
                // Taken now, when the handle is made and nobody else has it: all that was laid, or copied by
                // the environment to keep changes apart, was changed before.
                const auto made = volume_time(area, at() + "/made");
                if (!made) return std::unexpected(made.error());
                files = std::move(*out);
                apart = {*laid, *made};
                return true;
            }
            if (out.error().cause != Cause::unsupported) return std::unexpected(out.error());
        }
    }
    if (auto removed = remove_all(area, at() + "/kept"); !removed) return std::unexpected(removed.error());
    return false;
}

// The copy: every file of the tree that is shown, written into files/.
Result<Cache> WorkingDirectory::State::derive_copy(const ContentId& tree) {
    auto made = make_directories(place.at(), at() + "/files");
    if (!made) return std::unexpected(made.error());
    files = std::move(*made);
    const View view {lists, !volume_has(files.get(), kal::fs::case_sensitive)};
    const auto listing = place.history->listing(tree);
    if (!listing) return std::unexpected(listing.error());
    auto placed = lay_out(*place.history, *listing, trusted(files.get()), shown(view), false);
    if (!placed) return std::unexpected(placed.error());
    lists.unplaced = std::move(placed->unplaced);
    return std::move(placed->index);
}

Result<WorkingDirectory> WorkingDirectory::derive(const Place& place, const Origin& origin) {
    History& history = *place.history;
    const Base area = place.at();
    const auto ref = branch_name(origin.scope, origin.branch);
    const auto head = history.head(ref);
    if (!head) return std::unexpected(head.error());
    if (*head && **head != origin.version.id)
        return fail(Cause::exists, "the branch is there and holds another version: derive from what it holds, or "
                                   "take another name");
    if (!origin.rules.carry.empty() && !origin.carry_from)
        return fail(Cause::invalid, "the rules carry names into a branch and no directory was given to copy them from");

    auto state = std::make_shared<State>();
    state->place  = place;
    state->scope  = origin.scope;
    state->branch = origin.branch;
    state->base   = origin.version;
    state->lists  = {origin.rules, origin.hidden, {}};
    state->filter = origin.filter;
    const auto at = state->at();
    const auto there = read_state(area, at);
    if (!there) return std::unexpected(there.error());
    if (*there && (*there)->ready)
        return fail(Cause::exists, "the branch has a working directory already: open it, or discard it");
    if (auto made = make_directories(area, at); !made) return std::unexpected(made.error());
    auto lock = hold(area, at);
    if (!lock) return std::unexpected(lock.error());
    state->lock = std::move(*lock);
    // What a derivation that did not finish left.
    for (const auto* left : {"/files", "/kept", "/made", "/index", "/state", "/state.new"})
        if (auto cleared = remove_all(area, at + left); !cleared) return std::unexpected(cleared.error());
    if (auto written = write_state(area, at, {state->base.id, {}, false, state->lists}, false); !written)
        return std::unexpected(written.error());

    Cache index;
    auto way = origin.way;
    if (!way) {
        const auto small = copied_in_a_moment(history, state->base.tree);
        if (!small) return std::unexpected(small.error());
        way = *small ? Way::copy : Way::apart;
    }
    // What is given is in what is laid out: what it was given from is nowhere the branch reaches.
    const View seen {state->lists, !volume_has(area.directory, kal::fs::case_sensitive)};
    auto given = give(history, state->base.tree, state->filter, shown(seen));
    if (!given) return std::unexpected(given.error());
    state->given = std::move(given->from);
    bool apart = false;
    if (way == Way::apart) {
        const auto made = state->derive_apart(given->tree);
        if (!made) return std::unexpected(made.error());
        apart = *made;
    }
    if (!apart) {
        auto copied = state->derive_copy(given->tree);
        if (!copied) return std::unexpected(copied.error());
        index = std::move(*copied);
    }
    if (origin.carry_from) {
        const View view {state->lists, !volume_has(state->files.get(), kal::fs::case_sensitive)};
        if (auto carried = carry_over(*origin.carry_from, trusted(state->files.get()), view, index); !carried)
            return std::unexpected(carried.error());
    }
    if (auto written = write_text(area, at + "/index", encode_cache(index), false); !written)
        return std::unexpected(written.error());
    // The branch before the word that all is ready: an end between the two is a derivation not finished,
    // which the next one makes again.
    if (!*head) {
        if (auto moved = history.move(ref, std::nullopt, origin.version.id); !moved)
            return std::unexpected(moved.error());
    }
    if (auto saved = state->save(); !saved) return std::unexpected(saved.error());
    WorkingDirectory out;
    out.state_ = std::move(state);
    return out;
}

Result<WorkingDirectory> WorkingDirectory::open(const Place& place, const std::string& scope,
                                                const std::string& branch, Directory held, Filter filter) {
    const Base area = place.at();
    auto state = std::make_shared<State>();
    state->place  = place;
    state->scope  = scope;
    state->branch = branch;
    const auto at = state->at();
    auto found = read_state(area, at);
    if (!found) return std::unexpected(found.error());
    if (!*found) return fail(Cause::not_found, "the branch has no working directory");
    if (!(*found)->ready)
        return fail(Cause::damaged, "the working directory was never finished: discard it or derive it again");
    auto lock = hold(area, at);
    if (!lock) return std::unexpected(lock.error());
    state->lock = std::move(*lock);
    // Read again, now that nobody else writes it.
    found = read_state(area, at);
    if (!found) return std::unexpected(found.error());
    if (!*found) return fail(Cause::not_found, "the branch has no working directory");
    state->lists  = std::move((*found)->lists);
    state->apart  = std::move((*found)->apart);
    state->given  = std::move((*found)->given);
    state->filter = std::move(filter);
    if (!state->given.empty() && !state->filter)
        return fail(Cause::invalid, "the branch was given other contents: it is opened with what takes them back");
    ContentId base = (*found)->base;
    // A commit that ended after it moved the branch and before it said so.
    if (!(*found)->pending.empty()) {
        const auto head = place.history->head(branch_name(scope, branch));
        if (!head) return std::unexpected(head.error());
        if (*head && **head == (*found)->pending) base = (*found)->pending;
    }
    auto version = place.history->version(base);
    if (!version) return std::unexpected(version.error());
    state->base = std::move(*version);
    if (held) {
        state->files = std::move(held);
    } else if (state->apart.laid.empty()) {
        auto files = open_directory(area, at + "/files");
        if (!files) return std::unexpected(files.error());
        state->files = std::move(*files);
    } else {
        // The same laid out tree again, made whole if a loss of power cut it short.
        const auto info = look(area, state->apart.laid);
        if (!info) return std::unexpected(info.error());
        const auto tree = ContentId::parse("sha256:" + state->apart.laid.substr(kLaid.size(), 64));
        if (info->node != Node::directory || !tree)
            return fail(Cause::damaged, "the laid out version the branch reads is gone: " + state->apart.laid);
        {
            const bool fold = !volume_has(area.directory, kal::fs::case_sensitive);
            const View view {state->lists, fold};
            const auto laid = lay_frozen(*place.history, area, *tree, shown(view), asked_of(state->lists, fold));
            if (!laid) return std::unexpected(laid.error());
        }
        auto files = apart_over(area, state->apart.laid, at);
        if (!files) return std::unexpected(files.error());
        state->files = std::move(*files);
    }
    WorkingDirectory out;
    out.state_ = std::move(state);
    return out;
}

kal_dir WorkingDirectory::directory() const { return state_ ? state_->files.get() : kal_dir{}; }
const Version& WorkingDirectory::base() const { return state_->base; }
Way WorkingDirectory::way() const { return state_->apart.laid.empty() ? Way::copy : Way::apart; }
std::vector<GivenFile> WorkingDirectory::given() const {
    const std::scoped_lock held {state_->guard};
    std::vector<GivenFile> out;
    for (const auto& [path, all] : state_->given)
        for (const auto& other : all) out.emplace_back(path, other.from, other.as);
    return out;
}

const std::vector<std::string>& WorkingDirectory::unplaced() const { return state_->lists.unplaced; }

Result<Changes> WorkingDirectory::changes(const std::optional<Version>& since) {
    if (!state_) return fail(Cause::invalid, "the working directory was discarded");
    const std::lock_guard guard {state_->guard};
    auto collected = state_->collect(false);
    if (!collected) return std::unexpected(collected.error());
    auto changes = state_->differences(since ? since->tree : state_->base.tree, collected->after);
    if (!changes) return std::unexpected(changes.error());
    return Changes{std::move(*changes), std::move(collected->refused), std::move(collected->notes)};
}

Result<Committed> WorkingDirectory::commit(std::string label) {
    if (!state_) return fail(Cause::invalid, "the working directory was discarded");
    const std::lock_guard guard {state_->guard};
    History& history = *state_->place.history;
    const std::shared_lock adding {history.adding()};
    const auto ref = branch_name(state_->scope, state_->branch);
    const auto head = history.head(ref);
    if (!head) return std::unexpected(head.error());
    if (!*head || **head != state_->base.id)
        return fail(Cause::moved, "the branch moved since this working directory last stood on it: what is in the "
                                  "directory is kept; record it on another branch and merge");
    auto collected = state_->collect(true);
    if (!collected) return std::unexpected(collected.error());
    auto changes = state_->differences(state_->base.tree, collected->after);
    if (!changes) return std::unexpected(changes.error());
    Committed out {state_->base, std::move(*changes), std::move(collected->refused), std::move(collected->notes)};
    if (!out.changes.empty()) {
        // Only the directories on the way to what changed: `differences` has had the names of the base read.
        Directories anew = state_->trees;
        const auto tree = trees_anew(collected->after, anew, differing(*collected->before, collected->after),
                                     [&history](const Tree& made) {
                                         ++history.work().trees;
                                         return history.put_tree(made);
                                     });
        if (!tree) return std::unexpected(tree.error());
        auto version = history.put_version(*tree, {state_->base.id}, std::move(label));
        if (!version) return std::unexpected(version.error());
        // The state names the version before the branch does.
        if (auto settled = history.storage().settle(); !settled) return std::unexpected(settled.error());
        if (auto saved = state_->save(version->id); !saved) return std::unexpected(saved.error());
        if (auto moved = history.move(ref, state_->base.id, version->id); !moved) return std::unexpected(moved.error());
        state_->base     = *version;
        state_->names    = std::make_shared<const Listing>(std::move(collected->after));
        state_->trees    = std::move(anew);
        state_->names_of = version->id;
        out.version  = std::move(*version);
        if (auto saved = state_->save(); !saved) return std::unexpected(saved.error());
    }
    // The index is a saving: what was read now, and what was carried as it came.
    const auto old = state_->index();
    if (!old) return std::unexpected(old.error());
    const View view {state_->lists, !volume_has(state_->files.get(), kal::fs::case_sensitive)};
    for (const auto& [path, cached] : *old)
        if (view.of(path, false) == Standing::carried) collected->cache.insert_or_assign(path, cached);
    if (auto written = write_text(state_->place.at(), state_->at() + "/index",
                                  encode_cache(collected->cache), false);
        !written)
        return std::unexpected(written.error());
    return out;
}

Result<WrittenBack> WorkingDirectory::write_back(WriteBack what) {
    if (!state_) return fail(Cause::invalid, "the working directory was discarded");
    const std::lock_guard guard {state_->guard};
    const std::shared_lock adding {state_->place.history->adding()};
    const auto before = state_->given;
    if (auto turned = state_->in_its_terms(what); !turned) return std::unexpected(turned.error());
    // Said before anything is written: after an end in the middle, what has come is still taken back.
    if (state_->given != before)
        if (auto saved = state_->save(); !saved) return std::unexpected(saved.error());
    auto written = xfs::write_back(*state_->place.history, state_->files.get(), what);
    if (!written && state_->given != before) {
        // Some of it may have come, and is known by what it is. The rest stands on what it did.
        for (const auto& [path, all] : before)
            for (const auto& other : all) add(state_->given[path], other);
        if (auto saved = state_->save(); !saved) return std::unexpected(saved.error());
    }
    return written;
}

Result<void> WorkingDirectory::discard() {
    if (!state_) return {};
    const auto place = state_->place;
    const auto at = state_->at();
    // Said to be unfinished first: what is left by an end here is not taken for a whole directory.
    if (auto marked = write_state(place.at(), at, {state_->base.id, {}, false, state_->lists, state_->apart, state_->given});
        !marked)
        return marked;
    state_->files = Directory{};
    state_->lock  = File{};
    state_.reset();
    // What still runs may be writing in it.
    return remove_all(place.area->get(), at);
}

Result<std::vector<std::pair<std::string, std::string>>> working_directories(const Base& area) {
    std::vector<std::pair<std::string, std::string>> out;
    const auto top = look(area, "work");
    if (!top) return std::unexpected(top.error());
    if (top->node != Node::directory) return out;
    const auto scopes = list(area, "work");
    if (!scopes) return std::unexpected(scopes.error());
    for (const auto& [scope, _] : *scopes) {
        const auto branches = list(area, "work/" + scope);
        if (!branches) return std::unexpected(branches.error());
        for (const auto& [branch, unused] : *branches) out.emplace_back(scope, branch);
    }
    return out;
}

Result<std::vector<ContentId>> working_bases(const Place& place) {
    const auto all = working_directories(place.at());
    if (!all) return std::unexpected(all.error());
    std::vector<ContentId> out;
    for (const auto& [scope, branch] : *all) {
        const auto state = read_state(place.at(), home(scope, branch));
        if (!state) return std::unexpected(state.error());
        if (!*state) continue;
        out.push_back((*state)->base);
        if (!(*state)->pending.empty()) out.push_back((*state)->pending);
    }
    return out;
}

Result<std::vector<ContentId>> working_given(const Place& place) {
    const auto all = working_directories(place.at());
    if (!all) return std::unexpected(all.error());
    std::vector<ContentId> out;
    for (const auto& [scope, branch] : *all) {
        const auto state = read_state(place.at(), home(scope, branch));
        if (!state) return std::unexpected(state.error());
        if (!*state) continue;
        for (const auto& all : (*state)->given | std::views::values)
            for (const auto& other : all) out.append_range(std::array{other.from, other.as});
    }
    return out;
}

Result<std::vector<Laid>> working_laid(const Place& place) {
    const auto all = working_directories(place.at());
    if (!all) return std::unexpected(all.error());
    std::vector<Laid> out;
    for (const auto& [scope, branch] : *all) {
        const auto state = read_state(place.at(), home(scope, branch));
        if (!state) return std::unexpected(state.error());
        if (!*state || (*state)->apart.laid.empty()) continue;
        const auto& name = (*state)->apart.laid;
        const auto tree = ContentId::parse("sha256:" + name.substr(kLaid.size(), 64));
        if (!tree) return fail(Cause::damaged, "a working directory names a laid out tree that is none: " + name);
        out.push_back({name, *tree});
    }
    return out;
}

Result<Directory> freeze(const Place& place, const Version& version, const Filter& filter) {
    const Base area = place.at();
    const Wanted all = [](const std::string&, Kind) { return true; };
    const auto given = give(*place.history, version.tree, filter, all);
    if (!given) return std::unexpected(given.error());
    const auto at = lay_frozen(*place.history, area, given->tree, all);
    if (!at) return std::unexpected(at.error());
    auto frozen = open_directory(area, *at);
    if (!frozen || !volume_has(frozen->get(), kal::fs::attenuate)) return frozen;
    const kal_dir_rights rights {sizeof(kal_dir_rights), 0,
                                 (kal::fs::dir_read_only | kal::fs::dir_unchanging).bits, {}};
    kal_dir less {};
    if (const int e = kal_fs_dir_attenuate(frozen->get(), &rights, &less)) return fail_of(e, "making read-only", *at);
    return Directory{less};
}

}  // namespace luban::xfs
