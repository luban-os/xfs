// luban.xfs.history: versions and branches over a storage. A version is written after all it names,
// and a branch is moved only from the value the caller states.
export module luban.xfs.history;

import std;
export import luban.xfs.tree;
export import luban.xfs.storage;

export namespace luban::xfs {

// A directory at one time, and what it came from.
struct Version {
    ContentId              id;
    ContentId              tree;
    std::vector<ContentId> parents;            // none: the first; two: a merge
    std::int64_t           time_ns { 0 };      // nanoseconds since 1970
    std::string            label;              // the caller's; xfs does not read it
    bool operator==(const Version&) const = default;
};

// A directory by path: every name beneath it, `/` between the parts. A directory's entry says only
// that it is one; what it holds follows from the paths beneath it.
using Listing = std::map<std::string, Entry, std::less<>>;

Entry file_entry(ContentId content, std::uint64_t size, std::int64_t modified_ns, bool executable);
Entry link_entry(std::string_view target);
Entry directory_entry();

// A name of a scope or a branch as a part of a name in a storage: any bytes, and no two alike on a
// volume that does not tell capitals apart.
std::string encode_name(std::string_view name);
std::string decode_name(std::string_view part);

// The trees of a listing, the innermost first, each handed to `keep`; the name of the outermost.
Result<ContentId> trees_of(const Listing& listing, const std::function<Result<ContentId>(const Tree&)>& keep);

// The tree of each directory of a listing, by its path; "" is the outermost.
using Directories = std::map<std::string, ContentId, std::less<>>;

// The paths two listings say different things of, in order.
std::vector<std::string> differing(const Listing& before, const Listing& after);

// As trees_of, but `trees` holds those of an earlier listing, which differs from this one at `changed` and nowhere else:
// only the directories on the way to what changed are made again, and `trees` is of this listing afterwards.
Result<ContentId> trees_anew(const Listing& listing, Directories& trees, std::span<const std::string> changed,
                             const std::function<Result<ContentId>(const Tree&)>& keep);

// What a history has done beyond looking, since it was opened: what costs, counted where it is done.
struct Work {
    std::uint64_t read { 0 };       // files of a recorded directory whose contents were read
    std::uint64_t asked { 0 };      // times the store was asked whether it holds the contents of such a file
    std::uint64_t trees { 0 };      // trees of directories made
    std::uint64_t records { 0 };    // records of a directory written
    std::uint64_t placed { 0 };     // files written or given a second name where a version is laid out
    bool operator==(const Work&) const = default;
};

// The same, as it is counted by several threads at once.
struct Counted {
    std::atomic<std::uint64_t> read { 0 }, asked { 0 }, trees { 0 }, records { 0 }, placed { 0 };
};

class History {
public:
    explicit History(std::shared_ptr<Storage> storage) : storage_(std::move(storage)) {}
    Storage& storage() const { return *storage_; }

    Result<std::shared_ptr<const Tree>> tree(const ContentId& id);
    Result<ContentId> put_tree(const Tree& tree);
    // An id that names nothing: an empty one. `trees`: given the tree of each directory, as trees_anew takes them.
    Result<Listing> listing(const ContentId& tree, Directories* trees = nullptr);
    // Writes the trees of a listing, the innermost first, and names the outermost.
    Result<ContentId> put_listing(const Listing& listing);

    Result<Version> version(const ContentId& id);
    Result<Version> put_version(const ContentId& tree, std::vector<ContentId> parents, std::string label);

    // The bytes of some contents, checked against their name as they are read.
    Result<std::unique_ptr<Source>> content(const ContentId& id);
    Result<std::string> content_bytes(const ContentId& id);
    Result<Stored> put_bytes(Shelf shelf, std::string_view bytes);

    // `name`: what a branch or a kept version is called in the storage.
    Result<std::optional<ContentId>> head(std::string_view name);
    // Fails when `name` does not hold `from` (nothing: it is not there). `to` nothing: it is removed.
    Result<void> move(std::string_view name, const std::optional<ContentId>& from, const std::optional<ContentId>& to);
    void forget();                                          // after something was removed
    Counted& work() { return work_; }
    // Something the store was said to hold could not be had as it was written. Whatever was remembered of a directory
    // to spare asking is no longer relied on.
    void doubt();
    std::uint64_t doubts() const { return doubts_; }

    // What adds to the history holds `adding` shared, from the first thing it puts to the name that
    // keeps it; what removes holds it alone, so that nothing put and not yet named is taken for unused.
    std::shared_mutex& adding() { return adding_; }
    std::mutex&        laying_out() { return laying_out_; }    // one laid out version is made at a time
    // The laid out versions known to be whole since the store was opened; under laying_out().
    std::set<std::string>& laid() { return laid_; }
    // For a tree and what of it was asked for, the name it was laid out under: so that nothing of it has to
    // be read to find it again. Under laying_out().
    std::map<std::string, std::string>& laid_as() { return laid_as_; }
    // The layers held open, the last used first: while one is held no other program can open it. Under laying_out().
    std::list<std::pair<std::string, std::shared_ptr<const Directory>>>& layers() { return layers_; }
    bool& layers_refused() { return layers_refused_; }    // the system takes no layer here; under laying_out()

private:
    std::shared_ptr<Storage>                         storage_;
    std::mutex                                       lock_;
    std::map<ContentId, std::shared_ptr<const Tree>> trees_;
    std::mutex                                       moving_;
    std::shared_mutex                                adding_;
    std::mutex                                       laying_out_;
    std::set<std::string>                            laid_;
    std::map<std::string, std::string>               laid_as_;
    std::list<std::pair<std::string, std::shared_ptr<const Directory>>> layers_;
    bool                                             layers_refused_ { false };
    Counted                                          work_;
    std::atomic<std::uint64_t>                       doubts_ { 0 };
};

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

constexpr std::string_view kVersion = "luban-xfs-version 1\n";
constexpr std::size_t kCached = 4096;    // trees kept in memory

std::string encode_version(const Version& v) {
    std::string out = std::format("{}tree {}\n", kVersion, v.tree.text());
    for (const auto& parent : v.parents) out += std::format("parent {}\n", parent.text());
    out += std::format("time {}\nlabel {} {}\n", v.time_ns, v.label.size(), v.label);
    return out;
}

std::optional<std::string_view> line_after(std::string_view& rest, std::string_view word) {
    if (!rest.starts_with(word)) return std::nullopt;
    const auto end = rest.find('\n', word.size());
    if (end == rest.npos) return std::nullopt;
    const auto value = rest.substr(word.size(), end - word.size());
    rest.remove_prefix(end + 1);
    return value;
}

std::optional<Version> decode_version(std::string_view bytes) {
    Version v;
    if (!bytes.starts_with(kVersion)) return std::nullopt;
    auto rest = bytes.substr(kVersion.size());
    const auto tree = line_after(rest, "tree ");
    const auto root = tree ? ContentId::parse(*tree) : std::nullopt;
    if (!root) return std::nullopt;
    v.tree = *root;
    while (const auto parent = line_after(rest, "parent ")) {
        const auto id = ContentId::parse(*parent);
        if (!id) return std::nullopt;
        v.parents.push_back(*id);
    }
    const auto time = line_after(rest, "time ");
    if (!time || std::from_chars(time->data(), time->data() + time->size(), v.time_ns).ec != std::errc{})
        return std::nullopt;
    const auto space = rest.find(' ', 6);
    if (!rest.starts_with("label ") || space == rest.npos) return std::nullopt;
    std::size_t length = 0;
    if (std::from_chars(rest.data() + 6, rest.data() + space, length).ec != std::errc{}
        || rest.size() != space + length + 2 || !rest.ends_with('\n'))
        return std::nullopt;
    v.label = rest.substr(space + 1, length);
    // The one way it is written.
    if (encode_version(v) != bytes) return std::nullopt;
    return v;
}

// Passes the bytes on and, at their end, says when they are not what was asked for.
class Checked final : public Source {
public:
    // `damaged` is told when what was read is not what was asked for.
    Checked(std::unique_ptr<Source> from, Storage& storage, Shelf shelf, ContentId id, std::function<void()> damaged)
        : from_(std::move(from)), storage_(storage), shelf_(shelf), id_(std::move(id)), damaged_(std::move(damaged)) {}
    Result<std::size_t> read(std::span<std::byte> into) override {
        auto n = from_->read(into);
        if (!n) return n;
        hash_.update(into.first(*n));
        if (*n == 0 && !into.empty() && hash_.finish() != id_) {
            storage_.distrust(shelf_, id_);
            damaged_();
            return fail(Cause::damaged, "the store does not hold what was written as " + id_.text());
        }
        return n;
    }

private:
    std::unique_ptr<Source> from_;
    Storage&                storage_;
    Shelf                   shelf_;
    ContentId               id_;
    std::function<void()>   damaged_;
    ContentHash             hash_;
};

Result<std::string> all_of(Source& source) {
    std::string out;
    std::vector<std::byte> piece(1 << 16);
    while (true) {
        const auto n = source.read(piece);
        if (!n) return std::unexpected(n.error());
        if (*n == 0) return out;
        out.append(reinterpret_cast<const char*>(piece.data()), *n);
    }
}

// What a name says is there and is not is damage; any other failure to read it is what it says it is.
Error unread(const ContentId& id, const Error& why) {
    if (why.cause != Cause::not_found) return {why.cause, "reading " + id.text() + ": " + why.what};
    return {Cause::damaged, "the store lacks " + id.text() + ": " + why.what};
}

Result<std::string> record_of(Storage& storage, Shelf shelf, const ContentId& id, const std::function<void()>& damaged) {
    auto source = storage.get(shelf, id);
    if (!source) {
        const auto why = unread(id, source.error());
        if (why.cause == Cause::damaged) damaged();
        return std::unexpected(why);
    }
    Checked checked {std::move(*source), storage, shelf, id, damaged};
    return all_of(checked);
}

}  // namespace

Entry file_entry(ContentId content, std::uint64_t size, std::int64_t modified_ns, bool executable) {
    return {Kind::file, std::move(content), size, modified_ns, executable};
}
Entry link_entry(std::string_view target) { return {Kind::link, ContentId::of(target), target.size(), 0, false}; }
Entry directory_entry() { return {Kind::directory, {}, 0, 0, false}; }

std::string encode_name(std::string_view name) {
    std::string out;
    for (const unsigned char c : name) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (plain) out += static_cast<char>(c);
        else out += std::format("%{:02x}", c);
    }
    return out;
}

std::string decode_name(std::string_view part) {
    std::string out;
    for (std::size_t i = 0; i < part.size(); ++i) {
        unsigned value = 0;
        if (part[i] == '%' && i + 2 < part.size()
            && std::from_chars(part.data() + i + 1, part.data() + i + 3, value, 16).ec == std::errc{}) {
            out += static_cast<char>(value);
            i += 2;
        } else {
            out += part[i];
        }
    }
    return out;
}

Result<std::shared_ptr<const Tree>> History::tree(const ContentId& id) {
    if (id.empty()) return std::make_shared<const Tree>();
    {
        const std::lock_guard guard {lock_};
        if (const auto at = trees_.find(id); at != trees_.end()) return at->second;
    }
    const auto bytes = record_of(*storage_, Shelf::trees, id, [this] { doubt(); });
    if (!bytes) return std::unexpected(bytes.error());
    auto decoded = Tree::decode(*bytes);
    if (!decoded) return fail(Cause::damaged, std::format("the tree {}: {}", id.text(), decoded.error()));
    auto held = std::make_shared<const Tree>(std::move(*decoded));
    const std::lock_guard guard {lock_};
    if (trees_.size() >= kCached) trees_.clear();
    trees_.emplace(id, held);
    return held;
}

Result<Stored> History::put_bytes(Shelf shelf, std::string_view bytes) {
    BytesSource source {bytes};
    return storage_->put(shelf, source);
}

Result<ContentId> History::put_tree(const Tree& tree) {
    const auto bytes = tree.encode();
    const auto id    = ContentId::of(bytes);
    const auto there = storage_->size(Shelf::trees, id);
    if (!there) return std::unexpected(there.error());
    if (*there && **there == bytes.size()) return id;
    const auto stored = put_bytes(Shelf::trees, bytes);
    if (!stored) return std::unexpected(stored.error());
    return stored->id;
}

Result<Listing> History::listing(const ContentId& root, Directories* trees) {
    Listing out;
    if (trees) *trees = {{"", root}};
    std::vector<std::pair<std::string, ContentId>> todo {{"", root}};
    while (!todo.empty()) {
        const auto [prefix, id] = std::move(todo.back());
        todo.pop_back();
        const auto held = tree(id);
        if (!held) return std::unexpected(held.error());
        for (const auto& [name, entry] : (*held)->entries()) {
            auto path = prefix + name;
            if (entry.kind == Kind::directory) {
                todo.emplace_back(path + "/", entry.content);
                if (trees) trees->emplace(path, entry.content);
                out.emplace(std::move(path), directory_entry());
            } else {
                out.emplace(std::move(path), entry);
            }
        }
    }
    return out;
}

Result<ContentId> History::put_listing(const Listing& listing) {
    return trees_of(listing, [this](const Tree& tree) { return put_tree(tree); });
}

Result<ContentId> trees_of(const Listing& listing, const std::function<Result<ContentId>(const Tree&)>& keep) {
    // Each directory's names, then the directories from the deepest up: a path sorts before all that
    // is beneath it, so the reverse order meets every directory after its names.
    std::map<std::string_view, Tree> trees {{"", Tree{}}};
    for (const auto& [path, entry] : std::views::reverse(listing)) {
        const auto slash  = path.rfind('/');
        const auto parent = slash == path.npos ? std::string_view{} : std::string_view{path}.substr(0, slash);
        auto name = path.substr(slash == path.npos ? 0 : slash + 1);
        Entry named = entry;
        if (entry.kind == Kind::directory) {
            const auto id = keep(trees[path]);
            if (!id) return std::unexpected(id.error());
            trees.erase(path);
            named.content = *id;
        }
        if (!trees[parent].add(std::move(name), std::move(named)))
            return fail(Cause::invalid, "not a name a version can hold: " + path);
    }
    return keep(trees[""]);
}

std::vector<std::string> differing(const Listing& before, const Listing& after) {
    std::vector<std::string> out;
    auto a = before.begin();
    auto b = after.begin();
    while (a != before.end() || b != after.end()) {
        const int order = a == before.end() ? 1 : b == after.end() ? -1 : a->first.compare(b->first);
        if (order < 0) {
            out.push_back((a++)->first);
        } else if (order > 0) {
            out.push_back((b++)->first);
        } else {
            if (a->second != b->second) out.push_back(a->first);
            ++a, ++b;
        }
    }
    return out;
}

namespace {

// The names directly in a directory of a listing, with the trees of those that are directories.
Result<Tree> tree_of(const Listing& listing, const Directories& trees, const std::string& directory) {
    Tree out;
    const std::string prefix = directory.empty() ? std::string{} : directory + "/";
    for (auto at = listing.lower_bound(prefix); at != listing.end() && at->first.starts_with(prefix);) {
        const std::string_view rest = std::string_view{at->first}.substr(prefix.size());
        if (const auto slash = rest.find('/'); slash != rest.npos) {
            // Beneath a directory in this one: past all of it. `0` is the byte after `/`.
            at = listing.lower_bound(prefix + std::string{rest.substr(0, slash)} + "0");
            continue;
        }
        Entry named = at->second;
        if (named.kind == Kind::directory) {
            const auto made = trees.find(at->first);
            if (made == trees.end()) return fail(Cause::damaged, "a tree is missing of " + at->first);
            named.content = made->second;
        }
        if (!out.add(std::string{rest}, std::move(named)))
            return fail(Cause::invalid, "not a name a version can hold: " + at->first);
        ++at;
    }
    return out;
}

}  // namespace

Result<ContentId> trees_anew(const Listing& listing, Directories& trees, std::span<const std::string> changed,
                             const std::function<Result<ContentId>(const Tree&)>& keep) {
    const auto is_directory = [&listing](const std::string& path) {
        const auto at = listing.find(path);
        return at != listing.end() && at->second.kind == Kind::directory;
    };
    std::set<std::string> again {""};
    for (const auto& path : changed) {
        for (auto end = path.find('/'); end != path.npos; end = path.find('/', end + 1)) again.insert(path.substr(0, end));
        if (is_directory(path)) again.insert(path);
        else trees.erase(path);
    }
    // A directory is named before all beneath it: from the end, each is made after what it holds.
    for (const auto& directory : std::views::reverse(again)) {
        if (!directory.empty() && !is_directory(directory)) continue;
        const auto made = tree_of(listing, trees, directory);
        if (!made) return std::unexpected(made.error());
        const auto id = keep(*made);
        if (!id) return std::unexpected(id.error());
        trees.insert_or_assign(directory, *id);
    }
    return trees.at("");
}

Result<Version> History::version(const ContentId& id) {
    const auto bytes = record_of(*storage_, Shelf::versions, id, [this] { doubt(); });
    if (!bytes) return std::unexpected(bytes.error());
    auto decoded = decode_version(*bytes);
    if (!decoded) return fail(Cause::damaged, "not a version: " + id.text());
    decoded->id = id;
    return *decoded;
}

Result<Version> History::put_version(const ContentId& tree, std::vector<ContentId> parents, std::string label) {
    Version v {{}, tree, std::move(parents), now_ns(), std::move(label)};
    const auto stored = put_bytes(Shelf::versions, encode_version(v));
    if (!stored) return std::unexpected(stored.error());
    v.id = stored->id;
    return v;
}

Result<std::unique_ptr<Source>> History::content(const ContentId& id) {
    auto source = storage_->get(Shelf::contents, id);
    if (!source) {
        const auto why = unread(id, source.error());
        if (why.cause == Cause::damaged) doubt();
        return std::unexpected(why);
    }
    return std::make_unique<Checked>(std::move(*source), *storage_, Shelf::contents, id, [this] { doubt(); });
}

void History::doubt() {
    ++doubts_;
    // What another program that opens the store would rely on goes too: the next record reads every file.
    const auto names = storage_->names("cache");
    if (!names) return;
    for (const auto& name : *names) static_cast<void>(storage_->erase(name));
}

Result<std::string> History::content_bytes(const ContentId& id) {
    auto source = content(id);
    if (!source) return std::unexpected(source.error());
    return all_of(**source);
}

Result<std::optional<ContentId>> History::head(std::string_view name) {
    const auto value = storage_->read(name);
    if (!value) return std::unexpected(value.error());
    if (!*value) return std::nullopt;
    const auto id = ContentId::parse(**value);
    if (!id) return fail(Cause::damaged, std::format("{} does not name a version", name));
    return std::optional{*id};
}

Result<void> History::move(std::string_view name, const std::optional<ContentId>& from,
                           const std::optional<ContentId>& to) {
    const std::lock_guard guard {moving_};
    const auto now = head(name);
    if (!now) return std::unexpected(now.error());
    if (*now != from)
        return fail(Cause::moved, std::format("{} is not where it was said to be: it holds {}", name,
                                              *now ? (*now)->text() : std::string{"nothing"}));
    if (!to) return storage_->erase(name);
    const auto there = storage_->size(Shelf::versions, *to);
    if (!there) return std::unexpected(there.error());
    if (!*there) return fail(Cause::not_found, "no such version: " + to->text());
    if (auto settled = storage_->settle(); !settled) return settled;
    return storage_->write(name, to->text());
}

void History::forget() {
    const std::lock_guard guard {lock_};
    trees_.clear();
}

}  // namespace luban::xfs
