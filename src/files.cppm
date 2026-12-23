// luban.xfs.files: what xfs asks of openkal -- directories and files it owns, names looked at without
// following them, and names too long to be given in one piece.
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

class File final : public Source {
public:
    File() = default;
    File(File&& other) noexcept : file_(std::exchange(other.file_, kal_file{})), path_(std::move(other.path_)) {}
    File& operator=(File&& other) noexcept;
    ~File() override;

    static Result<File> open(kal_dir base, std::string_view path, kal::fs::open_flags flags);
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

// Every name below is relative to `base`, with `/` between its parts, of any length: one longer than
// openkal takes is opened a piece at a time.
Result<Info> look(kal_dir base, std::string_view path);
Result<Directory> open_directory(kal_dir base, std::string_view path);    // "" is base itself
Result<Directory> make_directories(kal_dir base, std::string_view path);  // and those above it
Result<void> make_directory(kal_dir base, std::string_view path);
Result<void> remove_name(kal_dir base, std::string_view path);            // a file, a link, an empty directory
Result<void> remove_all(kal_dir base, std::string_view path);             // and all beneath; absent is no error
Result<void> rename_name(kal_dir from, std::string_view a, kal_dir to, std::string_view b);
Result<std::string> read_link(kal_dir base, std::string_view path);
Result<void> make_link(kal_dir base, std::string_view path, std::string_view target);
Result<bool> make_hard_link(kal_dir from, std::string_view a, kal_dir to, std::string_view b);    // false: cannot here
Result<void> set_executable(kal_dir base, std::string_view path, bool executable);
// The names of a directory, in the order of their bytes.
Result<std::vector<std::pair<std::string, Info>>> list(kal_dir directory, std::string_view path);
Result<std::string> read_text(kal_dir base, std::string_view path);       // for what is known to be small
Result<void> write_text(kal_dir base, std::string_view path, std::string_view bytes, bool durable);

bool volume_has(kal_dir directory, kal::fs::props property);
std::string random_name();
std::int64_t now_ns();

// Runs body(0) ... body(count - 1) on several threads; the first failure is the result and stops the rest.
Result<void> in_parallel(std::size_t count, const std::function<Result<void>(std::size_t)>& body);

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

constexpr std::size_t kPiece = 960;    // bytes of a name given to openkal at once
constexpr std::size_t kName  = 4096;   // bytes of one name of a listing

std::size_t piece_limit() { return std::min<std::size_t>(kPiece, kal_fs_max_name()); }

// A directory and a name openkal takes, standing for a name of any length beneath `base`.
struct Place {
    Directory        opened;
    kal_dir          dir {};
    std::string_view name;
};

Result<Place> place(kal_dir base, std::string_view path) {
    Place at {{}, base, path};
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

Result<File> File::open(kal_dir base, std::string_view path, kal::fs::open_flags flags) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    File file;
    file.path_ = path;
    if (const int e = kal::fs::open_file(at->dir, at->name.data(), at->name.size(), flags, &file.file_))
        return fail_of(e, "opening", path);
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

Result<Info> look(kal_dir base, std::string_view path) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    auto raw = kal::fs::info_for_caller();
    const int e = kal_fs_info(at->dir, at->name.data(), at->name.size(), kal::fs::no_resolve, kAsked, &raw);
    if (e == kal_err_not_found || e == kal_err_not_directory) return Info{};
    if (e) return fail_of(e, "looking at", path);
    return info_of(raw);
}

Result<Directory> open_directory(kal_dir base, std::string_view path) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    kal_dir out {};
    if (const int e = kal_fs_open_dir(at->dir, at->name.data(), at->name.size(), &out))
        return fail_of(e, "opening the directory", path);
    return Directory{out};
}

Result<void> make_directory(kal_dir base, std::string_view path) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    return done(kal_fs_mkdir(at->dir, at->name.data(), at->name.size()), "making the directory", path);
}

Result<Directory> make_directories(kal_dir base, std::string_view path) {
    for (std::size_t end = 0; !path.empty() && end != path.npos;) {
        end = path.find('/', end + 1);
        const auto made = make_directory(base, path.substr(0, end));
        if (!made && made.error().cause != Cause::exists) return std::unexpected(made.error());
    }
    return open_directory(base, path);
}

Result<void> remove_name(kal_dir base, std::string_view path) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    return done(kal_fs_remove(at->dir, at->name.data(), at->name.size()), "removing", path);
}

Result<void> remove_all(kal_dir base, std::string_view path) {
    // What is still to go, the deepest last; a directory is removed when it is met again, emptied.
    std::vector<std::pair<std::string, bool>> todo {{std::string{path}, false}};
    while (!todo.empty()) {
        auto [name, emptied] = std::move(todo.back());
        todo.pop_back();
        const auto info = look(base, name);
        if (!info) return std::unexpected(info.error());
        if (info->node == Node::absent) continue;
        if (info->node != Node::directory || emptied) {
            if (auto removed = remove_name(base, name); !removed) return removed;
            continue;
        }
        const auto names = list(base, name);
        if (!names) return std::unexpected(names.error());
        todo.emplace_back(name, true);
        for (const auto& [child, _] : *names) todo.emplace_back(name + "/" + child, false);
    }
    return {};
}

Result<void> rename_name(kal_dir from, std::string_view a, kal_dir to, std::string_view b) {
    auto x = place(from, a);
    auto y = place(to, b);
    if (!x) return std::unexpected(x.error());
    if (!y) return std::unexpected(y.error());
    return done(kal_fs_rename(x->dir, x->name.data(), x->name.size(), y->dir, y->name.data(), y->name.size()),
                "renaming to", b);
}

Result<std::string> read_link(kal_dir base, std::string_view path) {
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

Result<void> make_link(kal_dir base, std::string_view path, std::string_view target) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    return done(kal_fs_link_create(at->dir, at->name.data(), at->name.size(), target.data(), target.size(), 0),
                "making the link", path);
}

Result<bool> make_hard_link(kal_dir from, std::string_view a, kal_dir to, std::string_view b) {
    auto x = place(from, a);
    auto y = place(to, b);
    if (!x) return std::unexpected(x.error());
    if (!y) return std::unexpected(y.error());
    const int e = kal_fs_hard_link(x->dir, x->name.data(), x->name.size(), y->dir, y->name.data(), y->name.size());
    if (e == kal_ok) return true;
    if (e == kal_err_not_supported) return false;
    return fail_of(e, "giving a second name", b);
}

Result<void> set_executable(kal_dir base, std::string_view path, bool executable) {
    auto at = place(base, path);
    if (!at) return std::unexpected(at.error());
    return done(kal_fs_set_executable_at(at->dir, at->name.data(), at->name.size(), executable ? 1 : 0),
                "setting the right to execute of", path);
}

Result<std::vector<std::pair<std::string, Info>>> list(kal_dir directory, std::string_view path) {
    auto opened = open_directory(directory, path);
    if (!opened) return std::unexpected(opened.error());
    const kal_dir dir = opened->get();
    kal_uintptr iter = 0;
    if (const int e = kal_fs_list_begin(dir, &iter)) return fail_of(e, "listing", path);
    std::vector<std::pair<std::string, Info>> out;
    std::array<char, kName> name;
    while (iter != 0) {
        kal_uintptr length = 0;
        auto raw = kal::fs::info_for_caller();
        if (const int e = kal_fs_list_next_info(dir, &iter, name.data(), name.size(), &length, kAsked, &raw)) {
            // A name that went while the directory was being read is not one of its names.
            if (e == kal_err_not_found) continue;
            return fail_of(e, "listing", path);
        }
        if (length == 0) continue;
        if (length > name.size()) return fail(Cause::invalid, std::format("a name too long in {}", path));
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

Result<std::string> read_text(kal_dir base, std::string_view path) {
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

Result<void> write_text(kal_dir base, std::string_view path, std::string_view bytes, bool durable) {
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
