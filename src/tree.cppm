// luban.xfs.tree: a directory as data -- its names, what each file contained, whether it may be executed,
// and when it was last modified. The time is kept because a build tool decides by it what to compile again:
// without it a branch would compile everything, or fail to compile what needs it.
export module luban.xfs.tree;

import std;
export import luban.xfs.content;

export namespace luban::xfs {

enum class Kind : std::uint8_t { file, directory, link };

// What a directory says of one name.
struct Entry {
    Kind          kind { Kind::file };
    ContentId     content;               // of a file's bytes, a link's target, a directory's tree
    std::uint64_t size { 0 };            // a file's and a link's, in bytes; a directory's is 0
    std::int64_t  modified_ns { 0 };     // nanoseconds since 1970
    bool          executable { false };  // a file's
    bool operator==(const Entry&) const = default;
};

// A directory: its names, in the order of their bytes.
class Tree {
public:
    // False, and nothing is added, when the name is there already or cannot be one in a directory
    // (empty, `.`, `..`, or with a `/` or a zero byte in it), and when the entry says what its kind
    // cannot be: contents without a name, a directory with a size, anything but a file to execute.
    bool add(std::string name, Entry entry);
    const Entry* find(std::string_view name) const;                  // null when it is not there
    const std::map<std::string, Entry, std::less<>>& entries() const { return entries_; }

    // The directory as bytes. There is one way to write a directory: decode() accepts exactly what
    // encode() writes, so equal directories have equal names. The error is the first problem.
    std::string encode() const;
    static std::expected<Tree, std::string> decode(std::string_view bytes);
    ContentId id() const;                                            // of encode()
    bool operator==(const Tree&) const = default;

private:
    std::map<std::string, Entry, std::less<>> entries_;
};

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

constexpr std::string_view kFormat = "luban-xfs-tree 1\n";
constexpr std::string_view kKinds  = "fdl";    // by Kind's values

// One name a line: its kind, whether it may be executed, its size, its time, what its contents are
// called, how long the name is, and the name -- which may hold a line's end, hence the length.
std::string line_of(const std::string& name, const Entry& e) {
    return std::format("{} {} {} {} {} {} {}\n", kKinds[static_cast<std::size_t>(e.kind)], e.executable ? 'x' : '-',
                       e.size, e.modified_ns, e.content.text(), name.size(), name);
}

// The next word of a line, and the rest after its space.
std::string_view word(std::string_view& rest) {
    const auto end = std::min(rest.find(' '), rest.size());
    const auto w = rest.substr(0, end);
    rest.remove_prefix(std::min(end + 1, rest.size()));
    return w;
}

template <class Number>
bool number(std::string_view text, Number& out) {
    const auto [end, problem] = std::from_chars(text.data(), text.data() + text.size(), out);
    return problem == std::errc{} && end == text.data() + text.size();
}

// Whether a directory can say this of a name: what does not apply to its kind is not stated.
bool sound(const Entry& e) {
    if (e.content.empty()) return false;
    if (e.kind != Kind::file && e.executable) return false;
    return e.kind != Kind::directory || e.size == 0;
}

}  // namespace

bool Tree::add(std::string name, Entry entry) {
    if (name.empty() || name == "." || name == ".." || name.find('/') != name.npos || name.find('\0') != name.npos)
        return false;
    return sound(entry) && entries_.try_emplace(std::move(name), std::move(entry)).second;
}

const Entry* Tree::find(std::string_view name) const {
    const auto at = entries_.find(name);
    return at == entries_.end() ? nullptr : &at->second;
}

std::string Tree::encode() const {
    std::string out {kFormat};
    for (const auto& [name, entry] : entries_) out += line_of(name, entry);
    return out;
}

std::expected<Tree, std::string> Tree::decode(std::string_view bytes) {
    if (!bytes.starts_with(kFormat)) return std::unexpected("not a tree of a format known here");
    Tree tree;
    for (auto rest = bytes.substr(kFormat.size()); !rest.empty();) {
        const auto wrong = [&](std::string_view what) {
            return std::unexpected(std::format("name {}: {}", tree.entries_.size() + 1, what));
        };
        Entry e;
        const auto kind = word(rest), run = word(rest);
        const auto k = kind.size() == 1 ? kKinds.find(kind[0]) : kKinds.npos;
        if (k == kKinds.npos) return wrong("no such kind");
        e.kind       = static_cast<Kind>(k);
        e.executable = run == "x";
        std::size_t length = 0;
        if (!number(word(rest), e.size) || !number(word(rest), e.modified_ns)) return wrong("a number is not one");
        const auto id = ContentId::parse(word(rest));
        if (!id) return wrong("its contents are not named");
        e.content = *id;
        if (!number(word(rest), length) || rest.size() < length || rest.substr(length, 1) != "\n")
            return wrong("the name is cut short");
        if (!tree.add(std::string{rest.substr(0, length)}, std::move(e))) return wrong("not a name a directory can hold");
        rest.remove_prefix(length + 1);
    }
    // Everything else that encode() would not write: another order, a number written another way.
    if (tree.encode() != bytes) return std::unexpected("not written the one way a tree is written");
    return tree;
}

ContentId Tree::id() const { return ContentId::of(encode()); }

}  // namespace luban::xfs
