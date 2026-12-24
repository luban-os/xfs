// What the tests share. Every name is walked one part at a time, so that depth is no limit, and
// nothing here goes through luban.xfs.
export module luban.xfs.test.support;

import std;
import mcpplibs.os.fs;
export import openkal.fs;
import openkal.stream;
export import mcpplibs.mtest;

export namespace support {

using mcpplibs::mtest::expect, mcpplibs::mtest::fatal, mcpplibs::mtest::temp_dir;

// What a result holds; the case ends when there is none.
template <class T, class E>
T must(std::expected<T, E> result, std::source_location at = std::source_location::current()) {
    if (!result) expect(fatal(false)) << std::format("{}:{}: {}", at.file_name(), at.line(), result.error().what);
    return std::move(*result);
}

template <class E>
void must(std::expected<void, E> result, std::source_location at = std::source_location::current()) {
    if (!result) expect(fatal(false)) << std::format("{}:{}: {}", at.file_name(), at.line(), result.error().what);
}

void must_ok(int condition, std::string_view doing, std::source_location at = std::source_location::current()) {
    if (condition != kal_ok) expect(fatal(false)) << std::format("{}:{}: {}: {}", at.file_name(), at.line(), doing, condition);
}

// An owned directory handle.
struct Dir {
    kal_dir dir {};
    Dir() = default;
    explicit Dir(kal_dir d) : dir(d) {}
    Dir(Dir&& other) noexcept : dir(std::exchange(other.dir, kal_dir{})) {}
    Dir& operator=(Dir&& other) noexcept {
        std::swap(dir, other.dir);
        return *this;
    }
    ~Dir() {
        if (dir.h) kal::fs::close(dir);
    }
    kal_dir get() const { return dir; }
    kal_dir release() { return std::exchange(dir, kal_dir{}); }
};

// The directory a path's last part is in, and that part. Null when something on the way is not there.
struct At {
    Dir         dir;
    std::string name;
};

std::optional<At> at(kal_dir base, std::string_view path, bool make = false) {
    kal_dir here {};
    must_ok(kal_fs_open_dir(base, ".", 1, &here), "opening the directory");
    Dir held {here};
    for (auto slash = path.find('/'); slash != path.npos; slash = path.find('/')) {
        const auto part = path.substr(0, slash);
        if (make) kal_fs_mkdir(held.get(), part.data(), part.size());
        kal_dir next {};
        if (kal_fs_open_dir(held.get(), part.data(), part.size(), &next) != kal_ok) return std::nullopt;
        held = Dir{next};
        path.remove_prefix(slash + 1);
    }
    return At{std::move(held), std::string{path}};
}

struct Node {
    int           kind { kal_node_absent };
    std::uint64_t size { 0 };
    std::int64_t  modified { 0 };
    bool          executable { false };
};

Node node(kal_dir base, std::string_view path) {
    const auto where = at(base, path);
    if (!where) return {};
    auto info = kal::fs::info_for_caller();
    if (kal_fs_info(where->dir.get(), where->name.data(), where->name.size(), kal::fs::no_resolve, kal::fs::field::all,
                    &info) != kal_ok)
        return {};
    return {info.kind, info.size, static_cast<std::int64_t>(info.modified_ns),
            (info.present & kal::fs::field::executable) != 0 && info.executable != 0};
}

// The volume's own time of the last change of a node; 0 where it tells none.
std::int64_t changed(kal_dir base, std::string_view path) {
    const auto where = at(base, path);
    if (!where) return 0;
    auto info = kal::fs::info_for_caller();
    if (kal_fs_info(where->dir.get(), where->name.data(), where->name.size(), kal::fs::no_resolve,
                    kal::fs::field::changed, &info) != kal_ok)
        return 0;
    return (info.present & kal::fs::field::changed) != 0 ? static_cast<std::int64_t>(info.changed_ns) : 0;
}

bool there(kal_dir base, std::string_view path) { return node(base, path).kind != kal_node_absent; }
bool is_directory(kal_dir base, std::string_view path) { return node(base, path).kind == kal_node_directory; }

bool volume_has(kal_dir dir, kal::fs::props property) { return kal::fs::has(dir, property); }

void make_dirs(kal_dir base, std::string_view path) {
    const auto where = at(base, std::string{path} + "/x", true);
    expect(fatal(where.has_value())) << "making " << path;
}

Dir open(kal_dir base, std::string_view path) {
    const auto where = at(base, std::string{path} + "/x");
    expect(fatal(where.has_value())) << "opening " << path;
    kal_dir out {};
    must_ok(kal_fs_open_dir(where->dir.get(), ".", 1, &out), path);
    return Dir{out};
}

// False when the volume does not take the name.
bool try_write(kal_dir base, std::string_view path, std::string_view bytes) {
    const auto where = at(base, path, true);
    if (!where) return false;
    kal_file file {};
    if (kal::fs::open_file(where->dir.get(), where->name.data(), where->name.size(),
                           kal::fs::open::write | kal::fs::open::create | kal::fs::open::truncate, &file) != kal_ok)
        return false;
    const auto n = bytes.empty() ? 0 : kal_stream_write(kal::fs::stream_of(file), bytes.data(), bytes.size());
    kal::fs::close(file);
    return n == static_cast<kal_intptr>(bytes.size());
}

void write(kal_dir base, std::string_view path, std::string_view bytes) {
    expect(fatal(try_write(base, path, bytes))) << "writing " << path;
}

std::string read(kal_dir base, std::string_view path) {
    const auto where = at(base, path);
    expect(fatal(where.has_value())) << "reading " << path;
    kal_file file {};
    must_ok(kal::fs::open_file(where->dir.get(), where->name.data(), where->name.size(), kal::fs::open::read, &file), path);
    std::string out;
    std::array<char, 4096> piece;
    while (true) {
        const auto n = kal_stream_read(kal::fs::stream_of(file), piece.data(), piece.size());
        if (n <= 0) break;
        out.append(piece.data(), static_cast<std::size_t>(n));
    }
    kal::fs::close(file);
    return out;
}

// The names of a directory and their kinds, in order.
std::map<std::string, int> names(kal_dir base) {
    std::map<std::string, int> out;
    kal_uintptr iter = 0;
    must_ok(kal_fs_list_begin(base, &iter), "listing");
    std::array<char, 4096> name;
    while (iter != 0) {
        kal_uintptr length = 0;
        int kind = 0;
        must_ok(kal_fs_list_next(base, &iter, name.data(), name.size(), &length, &kind), "listing");
        const std::string text {name.data(), length};
        if (length != 0 && text != "." && text != "..") out.emplace(text, kind);
    }
    return out;
}

std::string link_target(kal_dir base, std::string_view path) {
    const auto where = at(base, path);
    std::array<char, 4096> target;
    const auto n = kal_fs_link_read(where->dir.get(), where->name.data(), where->name.size(), target.data(), target.size());
    return n < 0 ? std::string{"?"} : std::string{target.data(), static_cast<std::size_t>(n)};
}

// Whether links are made here: a volume may hold them and still refuse them to this program.
bool can_link(kal_dir dir) {
    if (!volume_has(dir, kal::fs::make_links)) return false;
    constexpr std::string_view name = "link-probe";
    if (kal_fs_link_create(dir, name.data(), name.size(), "x", 1, 0) != kal_ok) return false;
    must_ok(kal_fs_remove(dir, name.data(), name.size()), "removing the probe");
    return true;
}

void make_link(kal_dir base, std::string_view path, std::string_view target) {
    const auto where = at(base, path, true);
    must_ok(kal_fs_link_create(where->dir.get(), where->name.data(), where->name.size(), target.data(), target.size(), 0),
            path);
}

void set_executable(kal_dir base, std::string_view path) {
    const auto where = at(base, path);
    must_ok(kal_fs_set_executable_at(where->dir.get(), where->name.data(), where->name.size(), 1), path);
}

void set_time(kal_dir base, std::string_view path, std::int64_t ns) {
    const auto where = at(base, path);
    must_ok(kal_fs_set_modified_at(where->dir.get(), where->name.data(), where->name.size(), static_cast<kal_u64>(ns)), path);
}

void remove(kal_dir base, std::string_view path) {
    const auto where = at(base, path);
    if (!where || !there(base, path)) return;
    if (is_directory(base, path)) {
        const auto inside = open(base, path);
        for (const auto& [name, kind] : names(inside.get())) remove(inside.get(), name);
    }
    must_ok(kal_fs_remove(where->dir.get(), where->name.data(), where->name.size()), path);
}

// False where the volume gives a file no second name.
bool try_second_name(kal_dir base, std::string_view path, std::string_view other) {
    const auto from = at(base, path);
    const auto to   = at(base, other, true);
    return from && to
        && kal_fs_hard_link(from->dir.get(), from->name.data(), from->name.size(), to->dir.get(), to->name.data(),
                            to->name.size()) == kal_ok;
}

// A directory of the case's own, removed with the case: a new one each time.
Dir scratch(std::string_view name) {
    static std::atomic<unsigned> next {0};
    const auto found = mcpplibs::os::fs::locate(temp_dir());
    expect(fatal(found.has_value())) << "the temporary directory is beneath nothing this program was given";
    const kal_dir base {static_cast<kal_uintptr>(found->directory)};
    const auto path = std::format("{}/{}-{}", found->relative, name, next.fetch_add(1));
    make_dirs(base, path);
    return open(base, path);
}

// Somebody else at work in a directory: what has a name there changes places with a link of theirs. Again and again; or once,
// as soon as something is so, and for good.
class Swapping {
public:
    Swapping(kal_dir in, std::string name, std::string link, std::function<bool()> once_that = {})
        : in_(in), name_(std::move(name)), link_(std::move(link)), who_([this, once_that = std::move(once_that)] {
              while (once_that && !done_)
                  if (once_that()) {
                      static_cast<void>(put_link());
                      return;
                  }
              while (!done_)
                  if (put_link()) put_back();
          }) {}
    ~Swapping() {
        done_ = true;
        who_.join();
    }

private:
    bool rename(const std::string& from, const std::string& to) const {
        return kal_fs_rename(in_, from.data(), from.size(), in_, to.data(), to.size()) == kal_ok;
    }
    // One of the two may be refused where somebody has it open.
    bool put_link() const {
        if (!rename(name_, kAside)) return false;
        if (rename(link_, name_)) return true;
        put(kAside, name_);
        return false;
    }
    void put_back() const {
        put(name_, link_);
        put(kAside, name_);
    }
    void put(const std::string& from, const std::string& to) const {
        while (!rename(from, to)) std::this_thread::yield();
    }

    inline static const std::string kAside {"aside"};
    kal_dir           in_;
    std::string       name_, link_;
    std::atomic<bool> done_ { false };
    std::thread       who_;
};

// Everything in a directory: `d` for a directory, `f <bytes>` (`x` when it may be executed), `l <target>`.
using Shape = std::map<std::string, std::string>;

Shape shape(kal_dir base) {
    Shape out;
    std::vector<std::string> todo {""};
    while (!todo.empty()) {
        const auto directory = todo.back();
        todo.pop_back();
        const auto inside = directory.empty() ? Dir{} : open(base, directory);
        for (const auto& [name, kind] : names(directory.empty() ? base : inside.get())) {
            const auto path = directory.empty() ? name : directory + "/" + name;
            if (kind == kal_node_directory) {
                out[path] = "d";
                todo.push_back(path);
            } else if (kind == kal_node_link) {
                out[path] = "l " + link_target(base, path);
            } else if (kind == kal_node_file) {
                out[path] = (node(base, path).executable ? "x " : "f ") + read(base, path);
            } else {
                out[path] = "other";
            }
        }
    }
    return out;
}

std::string said(const Shape& shape) {
    std::string out;
    for (const auto& [path, what] : shape) out += std::format("{} = {}\n", path, what);
    return out;
}

using Lines = std::vector<std::string>;


// Waits until the volume's clock has moved on from the last change of `path`: a write made from then on is
// told from the one before by its time of a change. `beside` is a directory of the same volume. Nothing to
// wait for where the volume tells no such time.
void await_change_time(kal_dir base, std::string_view path, kal_dir beside) {
    const auto last = changed(base, path);
    if (last == 0) return;
    for (unsigned turn = 0; turn < 1'000'000; ++turn) {
        write(beside, "clock", ".");
        if (changed(beside, "clock") > last + 20'000'000) return;
    }
    expect(fatal(false)) << "the volume's time of a change does not move";
}

}  // namespace support
