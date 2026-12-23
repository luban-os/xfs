// luban.xfs.disk: a history in a directory (docs/store.md). One writer at a time.
export module luban.xfs.disk;

import std;
import openkal.types;
export import luban.xfs.storage;

export namespace luban::xfs {

// The format written here. A store of a later one is refused.
inline constexpr std::uint32_t kStoreFormat = 1;

// Opens the store in `at`, or makes one in a directory that is empty. Refused while another has it
// open: in this program or another.
Result<std::shared_ptr<Storage>> directory_storage(kal_dir at);

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

constexpr std::string_view kMagic = "luban-xfs-store ";
constexpr std::array<std::string_view, 3> kShelves {"objects", "trees", "versions"};
// What a store may hold at its top: a directory with anything else is somebody's own.
constexpr std::array<std::string_view, 14> kTop {"lock",  "format", "format.new", "objects", "trees", "versions", "scopes",
                                                 "kept",  "before", "cache",      "rules",   "tmp",   "work",  "recorded"};
constexpr std::string_view kFrozen = "frozen";
constexpr std::string_view kNew    = ".new";

std::string path_of(Shelf shelf, const ContentId& id) {
    const std::string_view digest = std::string_view{id.text()}.substr(id.text().find(':') + 1);
    return std::format("{}/sha256/{}/{}", kShelves[static_cast<std::size_t>(shelf)], digest.substr(0, 2),
                       digest.substr(2));
}

// A value as it is written: how long it is, then itself. One cut short is not a value.
std::optional<std::string> value_of(std::string_view written) {
    const auto end = written.find('\n');
    std::size_t length = 0;
    if (end == written.npos) return std::nullopt;
    const auto [last, problem] = std::from_chars(written.data(), written.data() + end, length);
    if (problem != std::errc{} || last != written.data() + end || written.size() - end - 1 != length)
        return std::nullopt;
    return std::string{written.substr(end + 1)};
}

class Disk final : public Storage {
public:
    Disk(Directory root, File lock) : root_(std::move(root)), lock_(std::move(lock)) {}

    Result<Stored> put(Shelf shelf, Source& source, const Meta& meta) override {
        const auto temporary = "tmp/" + random_name();
        auto stored = write_temporary(temporary, source, meta);
        if (stored) {
            if (auto placed = place(temporary, shelf, *stored); !placed) stored = std::unexpected(placed.error());
        }
        // Gone already where it was renamed into place.
        static_cast<void>(remove_name(root_.get(), temporary));
        return stored;
    }

    Result<std::optional<std::uint64_t>> size(Shelf shelf, const ContentId& id) override {
        const auto info = look(root_.get(), path_of(shelf, id));
        if (!info) return std::unexpected(info.error());
        if (info->node != Node::file) return std::nullopt;
        return std::optional<std::uint64_t>{info->size};
    }

    Result<std::unique_ptr<Source>> get(Shelf shelf, const ContentId& id) override {
        auto file = File::open(root_.get(), path_of(shelf, id), kal::fs::open::read);
        if (!file) return std::unexpected(file.error());
        return std::make_unique<File>(std::move(*file));
    }

    Result<std::vector<ContentId>> list(Shelf shelf) override {
        const auto top = std::format("{}/sha256", kShelves[static_cast<std::size_t>(shelf)]);
        const auto groups = xfs::list(root_.get(), top);
        if (!groups) return std::unexpected(groups.error());
        std::vector<ContentId> out;
        for (const auto& [group, _] : *groups) {
            const auto names = xfs::list(root_.get(), top + "/" + group);
            if (!names) return std::unexpected(names.error());
            for (const auto& [name, unused] : *names)
                if (const auto id = ContentId::parse("sha256:" + group + name)) out.push_back(*id);
        }
        return out;
    }

    Result<void> remove(Shelf shelf, const ContentId& id) override {
        const auto removed = remove_name(root_.get(), path_of(shelf, id));
        if (!removed && removed.error().cause != Cause::not_found) return removed;
        return {};
    }

    Result<std::optional<std::string>> read(std::string_view name) override {
        const std::lock_guard guard {values_};
        // A move that ended between writing the new value and naming it leaves it beside.
        for (const auto& path : {std::string{name}, std::string{name} + std::string{kNew}}) {
            const auto info = look(root_.get(), path);
            if (!info) return std::unexpected(info.error());
            if (info->node != Node::file) continue;
            const auto written = read_text(root_.get(), path);
            if (!written) return std::unexpected(written.error());
            if (auto value = value_of(*written)) return value;
            if (path == name) return fail(Cause::damaged, std::format("the store's {} is not whole", name));
        }
        return std::nullopt;
    }

    Result<void> write(std::string_view name, std::string_view value) override {
        const std::lock_guard guard {values_};
        const auto slash = name.rfind('/');
        if (slash != name.npos) {
            if (auto made = make_directories(root_.get(), name.substr(0, slash)); !made)
                return std::unexpected(made.error());
        }
        const auto beside = std::string{name} + std::string{kNew};
        const auto text   = std::format("{}\n{}", value.size(), value);
        if (auto written = write_text(root_.get(), beside, text, true); !written) return written;
        return rename_name(root_.get(), beside, root_.get(), name);
    }

    Result<void> erase(std::string_view name) override {
        const std::lock_guard guard {values_};
        for (const auto& path : {std::string{name} + std::string{kNew}, std::string{name}}) {
            const auto removed = remove_name(root_.get(), path);
            if (!removed && removed.error().cause != Cause::not_found) return removed;
        }
        return {};
    }

    Result<std::vector<std::string>> names(std::string_view under) override {
        const std::lock_guard guard {values_};
        std::set<std::string> out;
        std::vector<std::string> todo {std::string{under}};
        while (!todo.empty()) {
            const auto at = std::move(todo.back());
            todo.pop_back();
            const auto info = look(root_.get(), at);
            if (!info) return std::unexpected(info.error());
            if (info->node != Node::directory) continue;
            const auto entries = xfs::list(root_.get(), at);
            if (!entries) return std::unexpected(entries.error());
            for (const auto& [entry, what] : *entries) {
                auto path = at + "/" + entry;
                if (what.node == Node::directory) todo.push_back(std::move(path));
                else out.insert(path.ends_with(kNew) ? path.substr(0, path.size() - kNew.size()) : path);
            }
        }
        return out | std::ranges::to<std::vector>();
    }

    Result<bool> link(const ContentId& id, kal_dir into, std::string_view name, std::int64_t modified_ns,
                      bool executable) override {
        if (!volume_has(into, kal::fs::hard_links)) return false;
        const auto path = path_of(Shelf::contents, id);
        const auto info = look(root_.get(), path);
        if (!info) return std::unexpected(info.error());
        if (info->node != Node::file || info->modified_ns != modified_ns
            || (info->records_run && info->executable != executable))
            return false;
        return make_hard_link(root_.get(), path, into, name);
    }

private:
    Result<Stored> write_temporary(const std::string& temporary, Source& source, const Meta& meta) {
        auto file = File::open(root_.get(), temporary,
                               kal::fs::open::write | kal::fs::open::create | kal::fs::open::exclusive);
        if (!file) return std::unexpected(file.error());
        ContentHash hash;
        std::vector<std::byte> piece(1 << 17);
        while (true) {
            const auto n = source.read(piece);
            if (!n) return std::unexpected(n.error());
            if (*n == 0) break;
            const auto bytes = std::span{piece}.first(*n);
            hash.update(bytes);
            if (auto written = file->write(bytes); !written) return std::unexpected(written.error());
        }
        if (meta.executable && volume_has(root_.get(), kal::fs::executable)) {
            if (auto marked = set_executable(root_.get(), temporary, true); !marked)
                return std::unexpected(marked.error());
        }
        if (meta.modified_ns && volume_has(root_.get(), kal::fs::modified_time)) {
            if (auto timed = file->set_modified(*meta.modified_ns); !timed) return std::unexpected(timed.error());
        }
        if (auto flushed = file->flush(); !flushed) return std::unexpected(flushed.error());
        return Stored{hash.finish(), hash.length()};
    }

    Result<void> place(const std::string& temporary, Shelf shelf, const Stored& stored) {
        const auto path = path_of(shelf, stored.id);
        const auto there = size(shelf, stored.id);
        if (!there) return std::unexpected(there.error());
        if (*there && **there == stored.size) return {};
        const auto directory = path.substr(0, path.rfind('/'));
        if (auto made = make_directories(root_.get(), directory); !made) return std::unexpected(made.error());
        return rename_name(root_.get(), temporary, root_.get(), path);
    }

    Directory  root_;
    File       lock_;      // held for as long as the store is open
    std::mutex values_;
};

Result<void> check_format(kal_dir at) {
    const auto written = read_text(at, "format");
    if (!written) return std::unexpected(written.error());
    std::uint32_t version = 0;
    const std::string_view text {*written};
    const auto* first = text.data() + std::min(kMagic.size(), text.size());
    const auto [last, problem] = std::from_chars(first, text.data() + text.size(), version);
    if (!text.starts_with(kMagic) || problem != std::errc{} || version == 0)
        return fail(Cause::damaged, "the file `format` does not say this is a store of luban xfs");
    if (version > kStoreFormat)
        return fail(Cause::newer, std::format("the store is of format {}, and this luban xfs reads up to {}: upgrade "
                                              "luban xfs to open it", version, kStoreFormat));
    return {};
}

Result<bool> has_format(kal_dir at) {
    const auto info = look(at, "format");
    if (!info) return std::unexpected(info.error());
    if (info->node == Node::file) return true;
    const auto names = list(at, "");
    if (!names) return std::unexpected(names.error());
    for (const auto& [name, _] : *names)
        if (name != kFrozen && !std::ranges::contains(kTop, std::string_view{name}))
            return fail(Cause::exists, "the directory is not empty and is not a store of luban xfs");
    return false;
}

}  // namespace

Result<std::shared_ptr<Storage>> directory_storage(kal_dir at) {
    auto root = open_directory(at, "");
    if (!root) return std::unexpected(root.error());
    const auto made = has_format(root->get());
    if (!made) return std::unexpected(made.error());
    // A later format is said before anything in it is touched.
    if (*made) {
        if (auto known = check_format(root->get()); !known) return std::unexpected(known.error());
    }
    if (!volume_has(root->get(), kal::fs::locks))
        return fail(Cause::unsupported, "the volume cannot keep a second writer out of a store: put it on one that "
                                        "locks files");
    auto lock = File::open(root->get(), "lock", kal::fs::open::read | kal::fs::open::write | kal::fs::open::create);
    if (!lock) return std::unexpected(lock.error());
    if (const int e = kal::fs::lock_range(lock->get(), 0, 0, kal::fs::lock::exclusive)) {
        if (e == kal_err_again) return fail(Cause::busy, "the store is open already: it takes one writer at a time");
        return fail_of(e, "locking", "lock");
    }
    // What a writer that ended left half written: nothing names it.
    if (auto cleared = remove_all(root->get(), "tmp"); !cleared) return std::unexpected(cleared.error());
    for (const auto shelf : kShelves) {
        if (auto there = make_directories(root->get(), std::format("{}/sha256", shelf)); !there)
            return std::unexpected(there.error());
    }
    if (auto there = make_directories(root->get(), "tmp"); !there) return std::unexpected(there.error());
    if (!*made) {
        const auto text = std::format("{}{}\n", kMagic, kStoreFormat);
        if (auto written = write_text(root->get(), "format.new", text, true); !written)
            return std::unexpected(written.error());
        if (auto named = rename_name(root->get(), "format.new", root->get(), "format"); !named)
            return std::unexpected(named.error());
    }
    return std::make_shared<Disk>(std::move(*root), std::move(*lock));
}

}  // namespace luban::xfs
