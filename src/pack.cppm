// luban.xfs.pack: small objects of a store kept many to a file (docs/store.md). What one operation adds
// is appended to one file, which is waited for once, when the operation is done; nothing may name an
// object before that.
export module luban.xfs.pack;

import std;
export import luban.xfs.storage;

export namespace luban::xfs {

inline constexpr std::size_t kPackedMost = 64 * 1024;    // an object of more bytes is a file of its own
inline constexpr std::uint64_t kPackFull = 64u << 20;    // a pack that holds this much is closed

// The packs of one store. Every operation may be asked from several threads at once.
class Packs {
public:
    // Those in `packs/` beneath `root`, which stays the caller's and must outlive this; new ones are
    // made by way of `tmp/`. A file that is not a whole pack holds nothing, until compact() removes it.
    static Result<std::unique_ptr<Packs>> load(const Base& root);
    ~Packs();

    // Appends an object to the pack being written, if it is not held. It can be read at once.
    Result<void> add(Shelf shelf, const ContentId& id, std::span<const std::byte> bytes);
    std::optional<std::uint64_t> size(Shelf shelf, const ContentId& id) const;
    Result<std::unique_ptr<Source>> get(Shelf shelf, const ContentId& id);    // null: no pack holds it
    std::vector<ContentId> list(Shelf shelf) const;
    void forget(Shelf shelf, const ContentId& id);    // its room is given back by compact()

    // What was added is on the disk when this returns.
    Result<void> settle();
    // Removes the packs that hold nothing wanted, and writes anew what is wanted of those of which less
    // than half is. A pack somebody is reading stays as it is.
    Result<void> compact();
    Packing packing() const;

private:
    struct Impl;
    explicit Packs(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

constexpr std::string_view kHeader = "luban-xfs-pack 1\n";
constexpr std::string_view kMagic  = "luban-xfs-pack ";
constexpr std::string_view kEnd    = "luban-xfs-pack-end ";
constexpr std::size_t kDigits  = 20;
constexpr std::size_t kTrailer = kEnd.size() + kDigits + 1 + 71 + 1;    // where the index is, what it is called
constexpr std::size_t kReadOpen = 16;                                   // packs kept open between reads
constexpr std::string_view kShelfLetters = "otv";

struct Pack {
    std::string           name;             // beneath the store
    std::uint64_t         objects { 0 };    // bytes of the objects in it
    std::uint64_t         length { 0 };     // of the file
    std::shared_ptr<File> file;             // open while it is among the last read
    std::atomic<int>      readers { 0 };
};

struct Where {
    std::shared_ptr<Pack> pack;
    std::uint64_t         offset { 0 };
    std::uint64_t         length { 0 };
};

// One object of a pack, read where it lies.
class Slice final : public Source {
public:
    Slice(std::shared_ptr<Pack> pack, std::shared_ptr<File> file, std::uint64_t at, std::uint64_t length)
        : pack_(std::move(pack)), file_(std::move(file)), at_(at), left_(length) {
        ++pack_->readers;
    }
    ~Slice() override { --pack_->readers; }

    Result<std::size_t> read(std::span<std::byte> into) override {
        const auto wanted = static_cast<std::size_t>(std::min<std::uint64_t>(left_, into.size()));
        if (wanted == 0) return 0;
        const auto got = file_->read_at(into.first(wanted), at_);
        if (!got) return got;
        if (*got == 0) return fail(Cause::damaged, "a pack is cut short: " + pack_->name);
        at_ += *got;
        left_ -= *got;
        return got;
    }

private:
    std::shared_ptr<Pack> pack_;
    std::shared_ptr<File> file_;
    std::uint64_t         at_, left_;
};

Result<void> fill(const File& file, std::span<std::byte> into, std::uint64_t at) {
    while (!into.empty()) {
        const auto got = file.read_at(into, at);
        if (!got) return std::unexpected(got.error());
        if (*got == 0) return fail(Cause::damaged, "a file is shorter than it was said to be");
        into = into.subspan(*got);
        at += *got;
    }
    return {};
}

Result<std::string> bytes_at(const File& file, std::uint64_t at, std::uint64_t length) {
    std::string out(static_cast<std::size_t>(length), '\0');
    if (auto read = fill(file, std::as_writable_bytes(std::span{out}), at); !read) return std::unexpected(read.error());
    return out;
}

struct Line {
    Shelf         shelf;
    ContentId     id;
    std::uint64_t offset, length;
};

std::string line_of(Shelf shelf, const ContentId& id, std::uint64_t offset, std::uint64_t length) {
    return std::format("{} {} {} {}\n", kShelfLetters[static_cast<std::size_t>(shelf)], id.text(), offset, length);
}

// The lines of an index; nothing when one of them is not one, or names bytes the pack does not have.
std::optional<std::vector<Line>> lines_of(std::string_view index, std::uint64_t end) {
    std::vector<Line> out;
    const auto word = [&index](char until) {
        const auto at = std::min(index.find(until), index.size());
        const auto taken = index.substr(0, at);
        index.remove_prefix(std::min(at + 1, index.size()));
        return taken;
    };
    const auto number = [&word](std::uint64_t& into, char until) {
        const auto text = word(until);
        const auto [last, problem] = std::from_chars(text.data(), text.data() + text.size(), into);
        return problem == std::errc{} && last == text.data() + text.size() && !text.empty();
    };
    while (!index.empty()) {
        const auto letter = word(' ');
        const auto shelf = letter.size() == 1 ? kShelfLetters.find(letter[0]) : kShelfLetters.npos;
        const auto id = ContentId::parse(word(' '));
        Line line {static_cast<Shelf>(shelf), id.value_or(ContentId{}), 0, 0};
        if (shelf == kShelfLetters.npos || !id || !number(line.offset, ' ') || !number(line.length, '\n'))
            return std::nullopt;
        if (line.offset < kHeader.size() || line.offset > end || line.length > end - line.offset) return std::nullopt;
        out.push_back(std::move(line));
    }
    return out;
}

struct Read {
    std::uint64_t     length { 0 };
    std::vector<Line> lines;
};

// What a pack's end says it holds. Nothing when the file is not a whole pack; a failure when it could not
// be read, or is of a later form, so that nothing is taken for absent that may be there.
Result<std::optional<Read>> read_pack(const File& file, const std::string& name) {
    const auto info = file.info();
    if (!info) return std::unexpected(info.error());
    if (info->size < kHeader.size() + kTrailer) return std::nullopt;
    const auto head = bytes_at(file, 0, kHeader.size());
    if (!head) return std::unexpected(head.error());
    if (*head != kHeader) {
        std::uint32_t form = 0;
        const bool numbered = head->starts_with(kMagic)
                           && std::from_chars(head->data() + kMagic.size(), head->data() + head->size(), form).ec
                                  == std::errc{};
        if (numbered && form > 1) return fail(Cause::newer, name + " is of a later form: upgrade luban xfs");
        return std::nullopt;
    }
    const auto trailer = bytes_at(file, info->size - kTrailer, kTrailer);
    if (!trailer) return std::unexpected(trailer.error());
    const std::string_view end {*trailer};
    std::uint64_t at = 0;
    const auto digits = end.substr(std::min(kEnd.size(), end.size()), kDigits);
    if (!end.starts_with(kEnd) || std::from_chars(digits.data(), digits.data() + digits.size(), at).ec != std::errc{}
        || at < kHeader.size() || at > info->size - kTrailer)
        return std::nullopt;
    const auto index = bytes_at(file, at, info->size - kTrailer - at);
    if (!index) return std::unexpected(index.error());
    if (ContentId::of(*index).text() != end.substr(kEnd.size() + kDigits + 1, 71)) return std::nullopt;
    auto lines = lines_of(*index, at);
    if (!lines) return std::nullopt;
    return std::optional{Read{info->size, std::move(*lines)}};
}

}  // namespace

struct Packs::Impl {
    Base root {kal_dir{}};
    mutable std::mutex lock;    // everything below
    std::array<std::map<ContentId, Where>, 3> at;
    std::vector<std::shared_ptr<Pack>> packs;      // whole and named
    std::vector<std::pair<std::string, std::uint64_t>> broken;    // not whole: its name and size
    std::shared_ptr<Pack> pending;    // being written
    std::uint64_t         end { 0 };  // where its next object goes
    std::string           index;
    std::list<std::shared_ptr<Pack>> open;    // those of `packs` whose file is open, the last read first
    bool failed { false };    // a flush failed: what is said to be written may not be

    std::map<ContentId, Where>& shelf_of(Shelf shelf) { return at[static_cast<std::size_t>(shelf)]; }
    const std::map<ContentId, Where>& shelf_of(Shelf shelf) const { return at[static_cast<std::size_t>(shelf)]; }

    Result<void> usable() const {
        if (failed) return fail(Cause::io, "the store could not be flushed: nothing more is added until it is opened again");
        return {};
    }

    void unread(const std::shared_ptr<Pack>& pack) {
        open.remove(pack);
        pack->file.reset();
    }

    Result<std::shared_ptr<File>> file_of(const std::shared_ptr<Pack>& pack) {
        const bool writing = pack == pending;
        if (pack->file) {
            if (!writing) open.remove(pack), open.push_front(pack);
            return pack->file;
        }
        auto flags = kal::fs::open::read;
        if (writing) flags = flags | kal::fs::open::write;
        auto file = File::open(root, pack->name, flags);
        if (!file) return std::unexpected(file.error());
        pack->file = std::make_shared<File>(std::move(*file));
        if (!writing) {
            open.push_front(pack);
            while (open.size() > kReadOpen) {
                open.back()->file.reset();
                open.pop_back();
            }
        }
        return pack->file;
    }

    Result<void> start() {
        auto pack = std::make_shared<Pack>();
        pack->name = "tmp/" + random_name();
        auto file = File::open(root, pack->name,
                               kal::fs::open::read | kal::fs::open::write | kal::fs::open::create | kal::fs::open::exclusive);
        if (!file) return std::unexpected(file.error());
        if (auto written = file->write_at(std::as_bytes(std::span{kHeader}), 0); !written) return written;
        pack->file = std::make_shared<File>(std::move(*file));
        pending = std::move(pack);
        end = kHeader.size();
        index.clear();
        return {};
    }

    Result<void> add(Shelf shelf, const ContentId& id, std::span<const std::byte> bytes) {
        if (shelf_of(shelf).contains(id)) return {};
        if (auto ok = usable(); !ok) return ok;
        if (!pending)
            if (auto started = start(); !started) return started;
        const auto file = file_of(pending);
        if (!file) return std::unexpected(file.error());
        if (auto written = (*file)->write_at(bytes, end); !written) return written;
        index += line_of(shelf, id, end, bytes.size());
        shelf_of(shelf).emplace(id, Where{pending, end, bytes.size()});
        end += bytes.size();
        pending->objects += bytes.size();
        return pending->objects >= kPackFull ? settle() : Result<void>{};
    }

    // Index, end, flush, name: a pack is found only once all of it is on the disk.
    Result<void> settle() {
        if (auto ok = usable(); !ok) return ok;
        if (!pending) return {};
        const auto file = file_of(pending);
        if (!file) return std::unexpected(file.error());
        const auto trailer = std::format("{}{:020} {}\n", kEnd, end, ContentId::of(index).text());
        if (auto written = (*file)->write_at(std::as_bytes(std::span{index}), end); !written) return written;
        if (auto written = (*file)->write_at(std::as_bytes(std::span{trailer}), end + index.size()); !written)
            return written;
        const auto length = end + index.size() + trailer.size();
        if (auto cut = (*file)->truncate(length); !cut) return cut;
        if (auto flushed = (*file)->flush(); !flushed) {
            failed = true;
            return flushed;
        }
        pending->file.reset();    // closed before it is renamed; who reads it holds it
        // Named by when it was closed: of two copies of an object, the later is the one read.
        auto name = std::format("packs/{:020}-{}.pack", now_ns(), pending->name.substr(pending->name.find('/') + 1));
        if (auto named = rename_name(root, pending->name, root, name); !named) return named;
        pending->name   = std::move(name);
        pending->length = length;
        packs.push_back(std::move(pending));
        pending = nullptr;
        return {};
    }

    // Copies what is wanted of these packs into new ones; each entry says where it was.
    Result<void> move(const std::vector<std::tuple<Shelf, ContentId, Where>>& wanted) {
        for (const auto& [shelf, id, from] : wanted) {
            const auto file = file_of(from.pack);
            if (!file) return std::unexpected(file.error());
            const auto bytes = bytes_at(**file, from.offset, from.length);
            if (!bytes) return std::unexpected(bytes.error());
            if (ContentId::of(*bytes) != id) return fail(Cause::damaged, "a pack does not hold what was written as " + id.text());
            shelf_of(shelf).erase(id);
            if (auto added = add(shelf, id, std::as_bytes(std::span{*bytes})); !added) return added;
        }
        return settle();
    }

    Result<void> compact() {
        if (auto settled = settle(); !settled) return settled;
        std::map<const Pack*, std::uint64_t> live;    // bytes still wanted, of the packs that hold any
        for (const auto& shelf : at)
            for (const auto& [_, where] : shelf) live[where.pack.get()] += where.length;
        std::set<const Pack*> going;
        for (const auto& pack : packs) {
            const auto held = live.find(pack.get());
            if (pack->readers == 0 && (held == live.end() || held->second * 2 < pack->objects)) going.insert(pack.get());
        }
        std::vector<std::tuple<Shelf, ContentId, Where>> wanted;
        for (std::size_t shelf = 0; shelf < at.size(); ++shelf)
            for (const auto& [id, where] : at[shelf])
                if (going.contains(where.pack.get())) wanted.emplace_back(static_cast<Shelf>(shelf), id, where);
        if (auto moved = move(wanted); !moved) {
            // The old packs are all still there: what was to move is where it was.
            for (const auto& [shelf, id, from] : wanted) shelf_of(shelf).insert_or_assign(id, from);
            return moved;
        }
        std::vector<std::shared_ptr<Pack>> staying;
        for (auto& pack : packs) {
            if (!going.contains(pack.get())) {
                staying.push_back(std::move(pack));
                continue;
            }
            unread(pack);
            if (auto removed = remove_name(root, pack->name); !removed && removed.error().cause != Cause::not_found)
                return removed;
        }
        std::erase(staying, nullptr);
        packs = std::move(staying);
        for (const auto& [name, _] : broken)
            if (auto removed = remove_name(root, name); !removed && removed.error().cause != Cause::not_found)
                return removed;
        broken.clear();
        return {};
    }

    // Takes in one file of `packs/`.
    Result<void> take(const std::string& name, std::uint64_t size) {
        auto file = File::open(root, name, kal::fs::open::read);
        if (!file) return std::unexpected(file.error());
        const auto read = read_pack(*file, name);
        if (!read) return std::unexpected(read.error());
        if (!*read) {
            broken.emplace_back(name, size);
            return {};
        }
        auto pack = std::make_shared<Pack>();
        pack->name   = name;
        pack->length = (*read)->length;
        for (const auto& line : (*read)->lines) {
            pack->objects += line.length;
            shelf_of(line.shelf).insert_or_assign(line.id, Where{pack, line.offset, line.length});
        }
        packs.push_back(std::move(pack));
        return {};
    }
};

Packs::Packs(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Packs::~Packs() = default;

Result<std::unique_ptr<Packs>> Packs::load(const Base& root) {
    auto impl = std::make_unique<Impl>();
    impl->root = root;
    if (auto made = make_directories(root, "packs"); !made) return std::unexpected(made.error());
    const auto names = xfs::list(root, "packs");
    if (!names) return std::unexpected(names.error());
    for (const auto& [name, info] : *names) {
        if (info.node != Node::file || !name.ends_with(".pack")) continue;
        if (auto taken = impl->take("packs/" + name, info.size); !taken) return std::unexpected(taken.error());
    }
    return std::unique_ptr<Packs>{new Packs{std::move(impl)}};
}

Result<void> Packs::add(Shelf shelf, const ContentId& id, std::span<const std::byte> bytes) {
    const std::lock_guard guard {impl_->lock};
    return impl_->add(shelf, id, bytes);
}

std::optional<std::uint64_t> Packs::size(Shelf shelf, const ContentId& id) const {
    const std::lock_guard guard {impl_->lock};
    const auto& held = impl_->shelf_of(shelf);
    const auto found = held.find(id);
    if (found == held.end()) return std::nullopt;
    return found->second.length;
}

Result<std::unique_ptr<Source>> Packs::get(Shelf shelf, const ContentId& id) {
    const std::lock_guard guard {impl_->lock};
    const auto& held = impl_->shelf_of(shelf);
    const auto found = held.find(id);
    if (found == held.end()) return std::unique_ptr<Source>{};
    const auto file = impl_->file_of(found->second.pack);
    if (!file) return std::unexpected(file.error());
    return std::make_unique<Slice>(found->second.pack, *file, found->second.offset, found->second.length);
}

std::vector<ContentId> Packs::list(Shelf shelf) const {
    const std::lock_guard guard {impl_->lock};
    return impl_->shelf_of(shelf) | std::views::keys | std::ranges::to<std::vector>();
}

void Packs::forget(Shelf shelf, const ContentId& id) {
    const std::lock_guard guard {impl_->lock};
    impl_->shelf_of(shelf).erase(id);
}

Result<void> Packs::settle() {
    const std::lock_guard guard {impl_->lock};
    return impl_->settle();
}

Result<void> Packs::compact() {
    const std::lock_guard guard {impl_->lock};
    return impl_->compact();
}

Packing Packs::packing() const {
    const std::lock_guard guard {impl_->lock};
    Packing out;
    for (const auto& pack : impl_->packs) ++out.files, out.bytes += pack->length;
    for (const auto& [_, size] : impl_->broken) ++out.files, out.bytes += size;
    if (impl_->pending) ++out.files, out.bytes += impl_->end;
    return out;
}

}  // namespace luban::xfs
