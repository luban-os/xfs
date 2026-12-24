// luban.xfs.storage: where a history is kept. The rest of xfs knows only this interface.
export module luban.xfs.storage;

import std;
export import luban.xfs.content;
export import luban.xfs.files;

export namespace luban::xfs {

// What is named by what it holds is kept on one of three shelves.
enum class Shelf : std::uint8_t { contents, trees, versions };

struct Stored {
    ContentId     id;
    std::uint64_t size { 0 };
};

// The files that hold many objects each, and their bytes, whether still wanted or not.
struct Packing {
    std::uint64_t files { 0 };
    std::uint64_t bytes { 0 };
};

// What a file holding some contents should say, where the store keeps files: the time and the right
// to execute it was first seen with, so that it can be given a second name instead of a copy.
struct Meta {
    std::optional<std::int64_t> modified_ns;
    bool                        executable { false };
};

// Every operation may be asked from several threads at once.
class Storage {
public:
    virtual ~Storage() = default;

    // Keeps what the source gives under what it is called; what is there already is kept once. It can
    // be read at once, and is on the disk when settle() returns: what names it may be written then.
    virtual Result<Stored> put(Shelf shelf, Source& source, const Meta& meta = {}) = 0;
    virtual Result<std::optional<std::uint64_t>> size(Shelf shelf, const ContentId& id) = 0;    // nothing: not there
    virtual Result<std::unique_ptr<Source>> get(Shelf shelf, const ContentId& id) = 0;
    virtual Result<std::vector<ContentId>> list(Shelf shelf) = 0;
    virtual Result<void> remove(Shelf shelf, const ContentId& id) = 0;
    // What was read of these was not what their name says: putting them again keeps them anew.
    virtual void distrust(Shelf shelf, const ContentId& id);
    virtual Result<void> settle();     // what was put is on the disk when this returns
    virtual Result<void> compact();    // gives back the room of what was removed, where objects share a file
    virtual Result<Packing> packing();

    // Small values under names of parts joined by `/`: branches, and what else moves. A value is
    // replaced as a whole and is on the disk when write() returns.
    virtual Result<std::optional<std::string>> read(std::string_view name) = 0;
    virtual Result<void> write(std::string_view name, std::string_view value) = 0;
    // A value that is only a saving: replaced as a whole, and not waited for.
    virtual Result<void> note(std::string_view name, std::string_view value);
    virtual Result<void> erase(std::string_view name) = 0;                                      // absent: no error
    virtual Result<std::vector<std::string>> names(std::string_view under) = 0;

    // Gives contents a name in a directory without copying them. False when this store cannot, or
    // what it keeps does not say that time and right to execute.
    virtual Result<bool> link(const ContentId& id, const Base& into, std::string_view name, std::int64_t modified_ns,
                              bool executable);
};

// A history in memory: it ends with the object.
std::shared_ptr<Storage> memory_storage();

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

class Kept final : public Source {
public:
    explicit Kept(std::shared_ptr<const std::string> bytes) : bytes_(std::move(bytes)), source_(*bytes_) {}
    Result<std::size_t> read(std::span<std::byte> into) override { return source_.read(into); }

private:
    std::shared_ptr<const std::string> bytes_;
    BytesSource                        source_;
};

class Memory final : public Storage {
public:
    Result<Stored> put(Shelf shelf, Source& source, const Meta&) override {
        auto bytes = std::make_shared<std::string>();
        std::vector<std::byte> piece(1 << 16);
        while (true) {
            const auto n = source.read(piece);
            if (!n) return std::unexpected(n.error());
            if (*n == 0) break;
            bytes->append(reinterpret_cast<const char*>(piece.data()), *n);
        }
        const Stored stored {ContentId::of(*bytes), bytes->size()};
        const std::lock_guard guard {lock_};
        shelf_of(shelf).try_emplace(stored.id, std::move(bytes));
        return stored;
    }
    Result<std::optional<std::uint64_t>> size(Shelf shelf, const ContentId& id) override {
        const std::lock_guard guard {lock_};
        const auto at = shelf_of(shelf).find(id);
        if (at == shelf_of(shelf).end()) return std::nullopt;
        return std::optional<std::uint64_t>{at->second->size()};
    }
    Result<std::unique_ptr<Source>> get(Shelf shelf, const ContentId& id) override {
        const std::lock_guard guard {lock_};
        const auto at = shelf_of(shelf).find(id);
        if (at == shelf_of(shelf).end()) return fail(Cause::not_found, "the store does not hold " + id.text());
        return std::make_unique<Kept>(at->second);
    }
    Result<std::vector<ContentId>> list(Shelf shelf) override {
        const std::lock_guard guard {lock_};
        return shelf_of(shelf) | std::views::keys | std::ranges::to<std::vector>();
    }
    Result<void> remove(Shelf shelf, const ContentId& id) override {
        const std::lock_guard guard {lock_};
        shelf_of(shelf).erase(id);
        return {};
    }
    Result<std::optional<std::string>> read(std::string_view name) override {
        const std::lock_guard guard {lock_};
        const auto at = values_.find(name);
        if (at == values_.end()) return std::nullopt;
        return std::optional<std::string>{at->second};
    }
    Result<void> write(std::string_view name, std::string_view value) override {
        const std::lock_guard guard {lock_};
        values_.insert_or_assign(std::string{name}, std::string{value});
        return {};
    }
    Result<void> erase(std::string_view name) override {
        const std::lock_guard guard {lock_};
        values_.erase(std::string{name});
        return {};
    }
    Result<std::vector<std::string>> names(std::string_view under) override {
        const std::lock_guard guard {lock_};
        std::vector<std::string> out;
        for (const auto& [name, _] : values_)
            if (name.size() > under.size() && name.starts_with(under) && name[under.size()] == '/') out.push_back(name);
        return out;
    }

private:
    std::map<ContentId, std::shared_ptr<const std::string>>& shelf_of(Shelf shelf) {
        return shelves_[static_cast<std::size_t>(shelf)];
    }

    std::mutex                                                              lock_;
    std::array<std::map<ContentId, std::shared_ptr<const std::string>>, 3> shelves_;
    std::map<std::string, std::string, std::less<>>                         values_;
};

}  // namespace

Result<bool> Storage::link(const ContentId&, const Base&, std::string_view, std::int64_t, bool) { return false; }
void Storage::distrust(Shelf, const ContentId&) {}
Result<void> Storage::settle() { return {}; }
Result<void> Storage::compact() { return {}; }
Result<Packing> Storage::packing() { return Packing{}; }
Result<void> Storage::note(std::string_view name, std::string_view value) { return write(name, value); }

std::shared_ptr<Storage> memory_storage() { return std::make_shared<Memory>(); }

}  // namespace luban::xfs
