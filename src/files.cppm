// luban.xfs.files: what xfs asks of openkal -- directories and files it owns, names looked at without
// following them, names in directories others write into, and names too long to be given in one piece.
export module luban.xfs.files;

import std;
export import openkal.fs;
import openkal.stream;
import openkal.random;
import openkal.time;
export import luban.xfs.error;

export namespace luban::xfs {

// A directory handle of xfs's own, released with it. get() may be given out as often as wanted.
class Directory {
public:
    Directory() = default;
    explicit Directory(kal_dir owned) : dir_(owned) {}
    Directory(Directory&& other) noexcept : dir_(std::exchange(other.dir_, kal_dir{})) {}
    Directory& operator=(Directory&& other) noexcept;
    ~Directory();
    kal_dir get() const { return dir_; }
    explicit operator bool() const { return dir_.h != 0; }

private:
    kal_dir dir_ {};
};

// Where bytes come from, a piece at a time. Zero at the end.
class Source {
public:
    virtual ~Source() = default;
    virtual Result<std::size_t> read(std::span<std::byte> into) = 0;
};

class BytesSource final : public Source {
public:
    explicit BytesSource(std::string_view bytes) : rest_(bytes) {}
    Result<std::size_t> read(std::span<std::byte> into) override;

private:
    std::string_view rest_;
};

enum class Node : std::uint8_t { absent, file, directory, link, other };

// What is known of a name. A link is told as itself, never as what it leads to.
struct Info {
    Node                         node { Node::absent };
    std::uint64_t                size { 0 };
    std::int64_t                 modified_ns { 0 };
    std::int64_t                 changed_ns { 0 };         // the volume's own time of a change; 0: not told
    std::array<std::uint64_t, 2> identity {};
    bool                         identified { false };     // the volume tells nodes apart
    bool                         executable { false };
    bool                         records_run { false };    // the volume records the right to execute
};

// What a name is beneath. Others may be writing there while it is read or written: each directory on the way to a name is
// opened from the one above it, and a link is no way and no file (luban.xfs.names).
struct Base {
    kal_dir directory {};
    bool    trusted { false };
    Base(kal_dir others) : directory(others) {}
};
// One that nobody else writes into, or a name somebody says: read as the system reads it, in one step and through links.
Base trusted(kal_dir directory);

class File final : public Source {
public:
    File() = default;
    File(File&& other) noexcept : file_(std::exchange(other.file_, kal_file{})), path_(std::move(other.path_)) {}
    File& operator=(File&& other) noexcept;
    ~File() override;

    static Result<File> open(const Base& base, std::string_view path, kal::fs::open_flags flags);
    Result<std::size_t> read(std::span<std::byte> into) override;
    Result<void> write(std::span<const std::byte> bytes);
    // At a place of the file, which leaves where the two above are: several threads may read at once.
    Result<std::size_t> read_at(std::span<std::byte> into, std::uint64_t offset) const;
    Result<void> write_at(std::span<const std::byte> bytes, std::uint64_t offset);
    Result<void> truncate(std::uint64_t length);
    Result<void> flush();
    Result<void> set_modified(std::int64_t ns);
    Result<Info> info() const;
    kal_file get() const { return file_; }

private:
    kal_file    file_ {};
    std::string path_;
};

// What an openkal condition means, said of what was being done to what.
std::unexpected<Error> fail_of(int condition, std::string_view doing, std::string_view path);

// Every name below is relative to `base`, with `/` between its parts, of any length.
Result<Info> look(const Base& base, std::string_view path);
Result<Directory> open_directory(const Base& base, std::string_view path);    // "" is base itself
Result<Directory> make_directories(const Base& base, std::string_view path);  // and those above it
Result<void> make_directory(const Base& base, std::string_view path);
Result<void> remove_name(const Base& base, std::string_view path);            // a file, a link, an empty directory
// And all beneath, for its owner: a directory a program closed behind it is opened up where the system has a way to. Absent is no error.
Result<void> remove_all(const Base& base, std::string_view path);
Result<void> rename_name(const Base& from, std::string_view a, const Base& to, std::string_view b);
Result<std::string> read_link(const Base& base, std::string_view path);
Result<void> make_link(const Base& base, std::string_view path, std::string_view target);
Result<bool> make_hard_link(const Base& from, std::string_view a, const Base& to, std::string_view b);    // false: not here, by the volume or by who may
Result<void> set_executable(const Base& base, std::string_view path, bool executable);
// The names of a directory, in the order of their bytes.
using Names = std::vector<std::pair<std::string, Info>>;
Result<Names> list(const Base& base, std::string_view path);
Result<Names> list(const Directory& directory, std::string_view called);    // opened; `called` in what is said of it
Result<std::string> read_text(const Base& base, std::string_view path);       // for what is known to be small
Result<void> write_text(const Base& base, std::string_view path, std::string_view bytes, bool durable);

bool volume_has(kal_dir directory, kal::fs::props property);

// The names that may be other than they were in a directory whose changes are kept apart, as what they are `kept` in has them written
// down: each itself and all beneath it, and one may be gone. No change is left out. Nothing where there is no such account, or where it
// cannot be read now.
std::optional<std::vector<std::string>> touched(kal_dir kept);
std::string random_name();
std::int64_t now_ns();

// Runs body(0) ... body(count - 1) on several threads; the first failure is the result and stops the rest.
Result<void> in_parallel(std::size_t count, const std::function<Result<void>(std::size_t)>& body);

}  // namespace luban::xfs

module :private;

import luban.xfs.optional;
import luban.xfs.names;

namespace luban::xfs {

namespace {

constexpr std::size_t kPiece = 960;    // bytes of a name given to openkal at once
constexpr std::size_t kName  = 4096;   // bytes of one name of a listing
constexpr auto        kDeep  = 64;     // levels beneath what is removed, from which on a directory is moved up first

std::size_t piece_limit() { return std::min<std::size_t>(kPiece, kal_fs_max_name()); }

// A directory and a name openkal takes, standing for a name of any length beneath `base`.
struct Place {
    Directory        opened;
    kal_dir          dir {};
    std::string_view name;
};

Result<Place> place(const Base& base, std::string_view path) {
    Place at {{}, base.directory, path};
    if (const auto slash = path.rfind('/'); !base.trusted && slash != path.npos) {
        if (const int e = names::open_beneath(base.directory, path.substr(0, slash), &at.dir))
            return fail_of(e, "opening a directory on the way to", path);
        at.opened = Directory{at.dir};
        at.name.remove_prefix(slash + 1);
    }
    while (at.name.size() > piece_limit()) {
        const auto cut = at.name.rfind('/', piece_limit());
        if (cut == at.name.npos || cut == 0) return fail(Cause::invalid, std::format("a name too long: {}", path));
        kal_dir next {};
        if (const int e = kal_fs_open_dir(at.dir, at.name.data(), cut, &next))
            return fail_of(e, "opening a directory on the way to", path);
        at.opened = Directory{next};
        at.dir    = next;
        at.name.remove_prefix(cut + 1);
    }
    if (at.name.empty()) at.name = ".";
    return at;
}

// What is asked of a node; the time of a change is not among all of it.
constexpr auto kAsked = kal::fs::field::all | kal::fs::field::changed;

Info info_of(const kal_node_info& from) {
    Info out;
    out.node = from.kind == kal_node_absent      ? Node::absent
             : from.kind == kal_node_file        ? Node::file
             : from.kind == kal_node_directory   ? Node::directory
             : from.kind == kal_node_link        ? Node::link
                                                 : Node::other;
    if (from.present & kal::fs::field::size) out.size = from.size;
    if (from.present & kal::fs::field::modified) out.modified_ns = static_cast<std::int64_t>(from.modified_ns);
    if (from.present & kal::fs::field::changed) out.changed_ns = static_cast<std::int64_t>(from.changed_ns);
    if (from.present & kal::fs::field::identity) out.identified = true, out.identity = {from.identity[0], from.identity[1]};
    if (from.present & kal::fs::field::executable) out.records_run = true, out.executable = from.executable != 0;
    return out;
}

Result<void> done(int condition, std::string_view doing, std::string_view path) {
    if (condition == kal_ok) return {};
    return fail_of(condition, doing, path);
}

}  // namespace

Base trusted(kal_dir directory) {
    Base out {directory};
    out.trusted = true;
    return out;
}

std::unexpected<Error> fail_of(int condition, std::string_view doing, std::string_view path) {
    Cause cause = Cause::io;
    std::string_view said = "the device reported a failure";
    switch (condition) {
        case kal_err_no_space:      cause = Cause::no_space;    said = "no space is left on the volume"; break;
        case kal_err_not_found:     cause = Cause::not_found;   said = "it is not there"; break;
        case kal_err_exists:        cause = Cause::exists;      said = "the name is taken"; break;
        case kal_err_permission:    cause = Cause::not_allowed; said = "it is not allowed"; break;
        case kal_err_not_supported: cause = Cause::unsupported; said = "this volume does not do it"; break;
        case kal_err_invalid:       cause = Cause::invalid;     said = "not a name this volume takes"; break;
        case kal_err_again:         cause = Cause::busy;        said = "somebody else holds it"; break;
        case kal_err_not_empty:     cause = Cause::exists;      said = "the directory is not empty"; break;
        case kal_err_is_directory:  cause = Cause::exists;      said = "it is a directory"; break;
        case kal_err_not_directory: cause = Cause::exists;      said = "it is not a directory"; break;
        default: break;
    }
    return fail(cause, std::format("{} {}: {}", doing, path.empty() ? "." : path, said));
}

Directory& Directory::operator=(Directory&& other) noexcept {
    if (this != &other) {
        if (dir_.h) kal::fs::close(dir_);
        dir_ = std::exchange(other.dir_, kal_dir{});
    }
    return *this;
}

Directory::~Directory() {
    if (dir_.h) kal::fs::close(dir_);
}

Result<std::size_t> BytesSource::read(std::span<std::byte> into) {
    const auto n = std::min(into.size(), rest_.size());
    std::ranges::copy(std::as_bytes(std::span{rest_.substr(0, n)}), into.begin());
    rest_.remove_prefix(n);
    return n;
}

File& File::operator=(File&& other) noexcept {
    if (this != &other) {
        if (file_.h) kal::fs::close(file_);
        file_ = std::exchange(other.file_, kal_file{});
        path_ = std::move(other.path_);
    }
    return *this;
}

File::~File() {
    if (file_.h) kal::fs::close(file_);
}

Result<File> File::open(const Base& base, std::string_view path, kal::fs::open_flags flags) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    File file;
    file.path_ = path;
    const int e = base.trusted ? kal::fs::open_file(at->dir, at->name.data(), at->name.size(), flags, &file.file_)
                               : names::open_file(at->dir, at->name, flags, &file.file_);
    if (e != kal_ok) return fail_of(e, "opening", path);
    return file;
}

Result<std::size_t> File::read(std::span<std::byte> into) {
    const auto n = kal_stream_read(kal::fs::stream_of(file_), into.data(), into.size());
    if (n < 0) return fail_of(static_cast<int>(-n), "reading", path_);
    return static_cast<std::size_t>(n);
}

Result<void> File::write(std::span<const std::byte> bytes) {
    if (bytes.empty()) return {};
    const auto n = kal_stream_write(kal::fs::stream_of(file_), bytes.data(), bytes.size());
    if (n < 0) return fail_of(static_cast<int>(-n), "writing", path_);
    if (static_cast<std::size_t>(n) != bytes.size()) return fail_of(kal_err_no_space, "writing", path_);
    return {};
}

Result<void> File::flush() { return done(kal_stream_flush(kal::fs::stream_of(file_)), "flushing", path_); }

Result<std::size_t> File::read_at(std::span<std::byte> into, std::uint64_t offset) const {
    const auto n = kal_fs_read_at(file_, into.data(), into.size(), offset);
    if (n < 0) return fail_of(static_cast<int>(-n), "reading", path_);
    return static_cast<std::size_t>(n);
}

Result<void> File::write_at(std::span<const std::byte> bytes, std::uint64_t offset) {
    while (!bytes.empty()) {
        const auto n = kal_fs_write_at(file_, bytes.data(), bytes.size(), offset);
        if (n < 0) return fail_of(static_cast<int>(-n), "writing", path_);
        if (n == 0) return fail_of(kal_err_no_space, "writing", path_);
        bytes = bytes.subspan(static_cast<std::size_t>(n));
        offset += static_cast<std::uint64_t>(n);
    }
    return {};
}

Result<void> File::truncate(std::uint64_t length) { return done(kal_fs_truncate(file_, length), "cutting", path_); }

Result<void> File::set_modified(std::int64_t ns) {
    return done(kal_fs_set_modified(file_, static_cast<kal_u64>(ns)), "setting the time of", path_);
}

Result<Info> File::info() const {
    auto raw = kal::fs::info_for_caller();
    if (const int e = kal_fs_file_info(file_, kAsked, &raw)) return fail_of(e, "looking at", path_);
    return info_of(raw);
}

Result<Info> look(const Base& base, std::string_view path) {
    auto at = place(base, path);
    // A name beneath what is no directory is not there.
    if (!at && (at.error().cause == Cause::not_found || at.error().cause == Cause::exists)) return Info{};
    if (!at) return std::unexpected(at.error());
    auto raw = kal::fs::info_for_caller();
    const int e = kal_fs_info(at->dir, at->name.data(), at->name.size(), kal::fs::no_resolve, kAsked, &raw);
    if (e == kal_err_not_found || e == kal_err_not_directory) return Info{};
    if (e) return fail_of(e, "looking at", path);
    return info_of(raw);
}

Result<Directory> open_directory(const Base& base, std::string_view path) {
    kal_dir out {};
    int     e = kal_ok;
    if (base.trusted) {
        auto at = place(base, path);
        if (!at) return std::unexpected(at.error());
        e = kal_fs_open_dir(at->dir, at->name.data(), at->name.size(), &out);
    } else {
        e = names::open_beneath(base.directory, path == "." ? "" : path, &out);
    }
    if (e != kal_ok) return fail_of(e, "opening the directory", path);
    return Directory{out};
}

Result<void> make_directory(const Base& base, std::string_view path) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    return done(kal_fs_mkdir(at->dir, at->name.data(), at->name.size()), "making the directory", path);
}

Result<Directory> make_directories(const Base& base, std::string_view path) {
    for (std::size_t end = 0; !path.empty() && end != path.npos;) {
        end = path.find('/', end + 1);
        const auto made = make_directory(base, path.substr(0, end));
        if (!made && made.error().cause != Cause::exists) return std::unexpected(made.error());
    }
    return open_directory(base, path);
}

Result<void> remove_name(const Base& base, std::string_view path) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    return done(kal_fs_remove(at->dir, at->name.data(), at->name.size()), "removing", path);
}

Result<void> remove_all(const Base& base, std::string_view path) {
    const auto info = look(base, path);
    if (!info) return std::unexpected(info.error());
    if (info->node == Node::absent) return {};
    if (info->node != Node::directory) return remove_name(base, path);
    // What a directory refuses is asked of it once more when its owner may change it: a language closes its cache of what it
    // fetched, and a program any directory of its own.
    const auto in = [&](std::string_view directory, const auto& act) {
        auto done = act();
        if (done || done.error().cause != Cause::not_allowed) return done;
        const auto at = place(base, directory);
        return at && names::open_up(at->dir, at->name) == kal_ok ? act() : std::move(done);
    };
    // Directories that are still to go, the deepest last; one is removed when it is met again, emptied.
    std::vector<std::pair<std::string, bool>> todo {{std::string{path}, false}};
    const auto  aside = random_name();
    std::size_t moved = 0;
    while (!todo.empty()) {
        auto [name, emptied] = std::move(todo.back());
        todo.pop_back();
        if (emptied) {
            const auto remove = [&] { return remove_name(base, name); };
            if (auto removed = name.size() == path.size() ? remove() : in(std::string_view{name}.substr(0, name.rfind('/')), remove); !removed) return removed;
            continue;
        }
        const auto directory = in(name, [&] { return open_directory(base, name); });
        if (!directory) return std::unexpected(directory.error());
        const auto listed = in(name, [&] { return list(*directory, name); });
        if (!listed) return std::unexpected(listed.error());
        todo.emplace_back(name, true);
        // Every name is reached from the top. What lies deep is therefore moved up there first, and what it takes grows with
        // the names alone; where that is not allowed it is removed where it is.
        const bool deep = std::ranges::count(std::string_view{name}.substr(path.size()), '/') >= kDeep;
        const auto below = [&](const std::string& child) {
            auto at = name + "/" + child;
            if (!deep) return at;
            const auto up = std::format("{}/{}-{}", path, aside, ++moved);
            const auto move = [&] { return rename_name(base, at, base, up); };
            if (in(name, move) || in(at, move)) return up;
            return at;
        };
        for (const auto& [child, what] : *listed) {
            if (what.node == Node::directory) todo.emplace_back(below(child), false);
            else if (auto removed = in(name, [&] { return remove_name(directory->get(), child); }); !removed) return removed;
        }
    }
    return {};
}

Result<void> rename_name(const Base& from, std::string_view a, const Base& to, std::string_view b) {
    auto x = place(from, a);
    auto y = place(to, b);
    if (!x) return std::unexpected(x.error());
    if (!y) return std::unexpected(y.error());
    return done(kal_fs_rename(x->dir, x->name.data(), x->name.size(), y->dir, y->name.data(), y->name.size()),
                "renaming to", b);
}

Result<std::string> read_link(const Base& base, std::string_view path) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    std::string target(256, '\0');
    while (true) {
        const auto n = kal_fs_link_read(at->dir, at->name.data(), at->name.size(), target.data(), target.size());
        if (n < 0) return fail_of(static_cast<int>(-n), "reading the link", path);
        const bool whole = static_cast<std::size_t>(n) < target.size();
        target.resize(whole ? static_cast<std::size_t>(n) : target.size() * 2);
        if (whole) return target;
    }
}

Result<void> make_link(const Base& base, std::string_view path, std::string_view target) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    return done(kal_fs_link_create(at->dir, at->name.data(), at->name.size(), target.data(), target.size(), 0),
                "making the link", path);
}

Result<bool> make_hard_link(const Base& from, std::string_view a, const Base& to, std::string_view b) {
    auto x = place(from, a);
    auto y = place(to, b);
    if (!x) return std::unexpected(x.error());
    if (!y) return std::unexpected(y.error());
    const int e = kal_fs_hard_link(x->dir, x->name.data(), x->name.size(), y->dir, y->name.data(), y->name.size());
    if (e == kal_ok) return true;
    // A system may let nobody give a file a second name, or not this one, on a volume that has them: Android in the place of an app, Linux where
    // the file is somebody else's. Whoever asked copies it, and is told where that is refused as well.
    if (e == kal_err_not_supported || e == kal_err_permission) return false;
    return fail_of(e, "giving a second name", b);
}

Result<void> set_executable(const Base& base, std::string_view path, bool executable) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    // openkal gives the right by a name alone, through links.
    if (!base.trusted) {
        const auto info = look(at->dir, at->name);
        if (!info) return std::unexpected(info.error());
        if (info->node != Node::file) return fail_of(info->node == Node::absent ? kal_err_not_found : kal_err_exists, "setting the right to execute of", path);
    }
    return done(kal_fs_set_executable_at(at->dir, at->name.data(), at->name.size(), executable ? 1 : 0),
                "setting the right to execute of", path);
}

Result<Names> list(const Base& base, std::string_view path) {
    const auto opened = open_directory(base, path);
    if (!opened) return std::unexpected(opened.error());
    return list(*opened, path);
}

std::optional<std::vector<std::string>> touched(kal_dir kept) {
    const auto begin = optional::apart_begin();
    const auto next  = optional::apart_next();
    if (begin == nullptr || next == nullptr) return std::nullopt;
    enum : int { written = 1, removed = 2, beneath = 3, replaced = 4 };
    std::vector<std::string>    out, todo {""};
    std::array<char, kName> name;
    while (!todo.empty()) {
        const auto at = std::move(todo.back());
        todo.pop_back();
        kal_uintptr iterator = 0;
        if (const int e = begin(kept, at.data(), at.size(), &iterator); e == kal_err_not_found) continue;    // nothing beneath it
        else if (e != kal_ok) return std::nullopt;
        while (iterator != 0) {
            kal_uintptr length = 0;
            int         what   = 0;
            if (next(kept, &iterator, name.data(), name.size(), &length, &what) != kal_ok || length > name.size()) return std::nullopt;
            if (length == 0) continue;
            auto path = at.empty() ? std::string{name.data(), length} : std::format("{}/{}", at, std::string_view{name.data(), length});
            if (what == beneath) todo.push_back(std::move(path));
            else if (what == written || what == removed || what == replaced) out.push_back(std::move(path));
            else return std::nullopt;
        }
    }
    std::ranges::sort(out);
    return out;
}

Result<Names> list(const Directory& directory, std::string_view called) {
    const kal_dir dir = directory.get();
    kal_uintptr iter = 0;
    if (const int e = kal_fs_list_begin(dir, &iter)) return fail_of(e, "listing", called);
    Names out;
    std::array<char, kName> name;
    while (iter != 0) {
        kal_uintptr length = 0;
        auto raw = kal::fs::info_for_caller();
        if (const int e = kal_fs_list_next_info(dir, &iter, name.data(), name.size(), &length, kAsked, &raw)) {
            // A name that went while the directory was being read is not one of its names.
            if (e == kal_err_not_found) continue;
            return fail_of(e, "listing", called);
        }
        if (length == 0) continue;
        if (length > name.size()) return fail(Cause::invalid, std::format("a name too long in {}", called));
        const std::string_view text {name.data(), length};
        if (text == "." || text == "..") continue;
        Info info = info_of(raw);
        constexpr auto needed = kal::fs::field::size | kal::fs::field::modified | kal::fs::field::identity;
        const bool told = info.node == Node::directory || ((raw.present & needed) == needed && info.node != Node::file)
                       || ((raw.present & (needed | kal::fs::field::executable)) == (needed | kal::fs::field::executable));
        if (!told) {
            const auto asked = look(dir, text);
            if (!asked) return std::unexpected(asked.error());
            if (asked->node == Node::absent) continue;
            info = *asked;
        }
        out.emplace_back(std::string{text}, info);
    }
    std::ranges::sort(out, {}, [](const auto& entry) -> const std::string& { return entry.first; });
    return out;
}

Result<std::string> read_text(const Base& base, std::string_view path) {
    auto file = File::open(base, path, kal::fs::open::read);
    if (!file) return std::unexpected(file.error());
    std::string out;
    std::array<std::byte, 16384> piece;
    while (true) {
        const auto n = file->read(piece);
        if (!n) return std::unexpected(n.error());
        if (*n == 0) return out;
        out.append(reinterpret_cast<const char*>(piece.data()), *n);
    }
}

Result<void> write_text(const Base& base, std::string_view path, std::string_view bytes, bool durable) {
    auto file = File::open(base, path, kal::fs::open::write | kal::fs::open::create | kal::fs::open::truncate);
    if (!file) return std::unexpected(file.error());
    if (auto written = file->write(std::as_bytes(std::span{bytes})); !written) return written;
    return durable ? file->flush() : Result<void>{};
}

bool volume_has(kal_dir directory, kal::fs::props property) { return kal::fs::has(directory, property); }

std::string random_name() {
    static std::atomic<std::uint64_t> next {0};
    std::uint64_t bits = 0;
    if (kal_random_fill(&bits, sizeof bits) != kal_ok) bits = static_cast<std::uint64_t>(kal_time_monotonic());
    return std::format("{:016x}-{}", bits, next.fetch_add(1));
}

std::int64_t now_ns() { return static_cast<std::int64_t>(kal_time_wall()); }

Result<void> in_parallel(std::size_t count, const std::function<Result<void>(std::size_t)>& body) {
    const auto threads = std::min<std::size_t>(count, 64);    // most of them wait for the volume, not for a processor
    std::atomic<std::size_t> next {0};
    std::atomic<bool> stop {false};
    std::mutex lock;
    std::optional<Error> first;
    const auto work = [&] {
        for (std::size_t i = next.fetch_add(1); i < count && !stop; i = next.fetch_add(1)) {
            auto result = body(i);
            if (result) continue;
            const std::lock_guard guard {lock};
            if (!first) first = std::move(result.error());
            stop = true;
        }
    };
    if (threads <= 1) {
        work();
    } else {
        std::vector<std::jthread> workers;
        for (std::size_t i = 0; i < threads; ++i) workers.emplace_back(work);
    }
    if (first) return std::unexpected(std::move(*first));
    return {};
}

}  // namespace luban::xfs
