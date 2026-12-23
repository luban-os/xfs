// luban.xfs: the two storages, one set of tests; the order of writing, by ending at every step; what is
// opened and what is refused.
import std;
import luban.xfs;
import luban.xfs.test.support;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
using namespace support;
namespace xfs = luban::xfs;
using xfs::ContentId, xfs::Shelf;

namespace {

std::string all_of(xfs::Source& source) {
    std::string out;
    std::array<std::byte, 777> piece;
    while (true) {
        const auto n = must(source.read(piece));
        if (n == 0) return out;
        out.append(reinterpret_cast<const char*>(piece.data()), n);
    }
}

ContentId put(xfs::Storage& storage, std::string_view bytes, Shelf shelf = Shelf::contents) {
    xfs::BytesSource source {bytes};
    return must(storage.put(shelf, source)).id;
}

// Every storage does this.
void storage_behaves(xfs::Storage& storage) {
    const std::string big(3'000'000, 'x');
    for (const auto& bytes : {std::string{}, std::string{"one"}, std::string{"\0two\n", 5}, big}) {
        const auto id = put(storage, bytes);
        expect(id == ContentId::of(bytes) && put(storage, bytes) == id);
        expect(must(storage.size(Shelf::contents, id)) == std::optional<std::uint64_t>{bytes.size()});
        expect(all_of(*must(storage.get(Shelf::contents, id))) == bytes);
        expect(!must(storage.size(Shelf::trees, id)).has_value()) << "the shelves are apart";
    }
    expect(eq(must(storage.list(Shelf::contents)).size(), std::size_t{4}));
    must(storage.remove(Shelf::contents, ContentId::of("one")));
    must(storage.remove(Shelf::contents, ContentId::of("one")));
    expect(!must(storage.size(Shelf::contents, ContentId::of("one"))).has_value());
    expect(!storage.get(Shelf::contents, ContentId::of("one")).has_value());
    expect(eq(must(storage.list(Shelf::contents)).size(), std::size_t{3}));

    expect(!must(storage.read("scopes/p/b")).has_value());
    must(storage.write("scopes/p/b", "first"));
    must(storage.write("scopes/p/b", "second\nline"));
    must(storage.write("scopes/p/c", ""));
    must(storage.write("scopes/q/b", "q"));
    must(storage.write("cache/p", big));
    expect(must(storage.read("scopes/p/b")) == std::optional<std::string>{"second\nline"});
    expect(must(storage.read("scopes/p/c")) == std::optional<std::string>{""});
    expect(must(storage.read("cache/p")) == std::optional<std::string>{big});
    expect(must(storage.names("scopes")) == Lines{"scopes/p/b", "scopes/p/c", "scopes/q/b"});
    expect(must(storage.names("scopes/p")) == Lines{"scopes/p/b", "scopes/p/c"});
    expect(must(storage.names("kept")).empty());
    must(storage.erase("scopes/p/b"));
    must(storage.erase("scopes/p/b"));
    expect(!must(storage.read("scopes/p/b")).has_value());

    // Branches move only from where they are said to be.
    xfs::History history {std::shared_ptr<xfs::Storage>(&storage, [](auto*) {})};
    const auto tree = must(history.put_listing({{"d", xfs::directory_entry()},
                                                {"d/f", xfs::file_entry(ContentId::of("two"), 3, 5, false)}}));
    expect(must(history.listing(tree)).size() == 2);
    const auto a = must(history.put_version(tree, {}, "a"));
    const auto b = must(history.put_version(tree, {a.id}, "b"));
    expect(must(history.version(b.id)) == b);
    must(history.move("scopes/p/x", std::nullopt, a.id));
    expect(!history.move("scopes/p/x", std::nullopt, b.id).has_value());
    expect(!history.move("scopes/p/x", b.id, b.id).has_value());
    const auto refused = history.move("scopes/p/x", a.id, ContentId::of("nothing"));
    expect(!refused.has_value() && refused.error().cause == xfs::Cause::not_found);
    must(history.move("scopes/p/x", a.id, b.id));
    expect(must(history.head("scopes/p/x")) == std::optional{b.id});
    must(history.move("scopes/p/x", b.id, std::nullopt));
    expect(!must(history.head("scopes/p/x")).has_value());
}

// Counts what changes a storage and, after `left` of them, does no more: the program ended there.
class Cut final : public xfs::Storage {
public:
    Cut(std::shared_ptr<xfs::Storage> real, std::shared_ptr<std::atomic<int>> left)
        : real_(std::move(real)), left_(std::move(left)) {}

    xfs::Result<xfs::Stored> put(Shelf shelf, xfs::Source& source, const xfs::Meta& meta) override {
        if (ended()) return end();
        return real_->put(shelf, source, meta);
    }
    xfs::Result<std::optional<std::uint64_t>> size(Shelf shelf, const ContentId& id) override { return real_->size(shelf, id); }
    xfs::Result<std::unique_ptr<xfs::Source>> get(Shelf shelf, const ContentId& id) override { return real_->get(shelf, id); }
    xfs::Result<std::vector<ContentId>> list(Shelf shelf) override { return real_->list(shelf); }
    xfs::Result<void> remove(Shelf shelf, const ContentId& id) override {
        if (ended()) return end();
        return real_->remove(shelf, id);
    }
    xfs::Result<std::optional<std::string>> read(std::string_view name) override { return real_->read(name); }
    xfs::Result<void> write(std::string_view name, std::string_view value) override {
        if (ended()) return end();
        return real_->write(name, value);
    }
    xfs::Result<void> erase(std::string_view name) override {
        if (ended()) return end();
        return real_->erase(name);
    }
    xfs::Result<std::vector<std::string>> names(std::string_view under) override { return real_->names(under); }
    xfs::Result<void> settle() override {
        if (ended()) return end();
        return real_->settle();
    }
    xfs::Result<void> compact() override {
        if (ended()) return end();
        return real_->compact();
    }

private:
    bool ended() { return left_->fetch_sub(1) <= 0; }
    static std::unexpected<xfs::Error> end() { return xfs::fail(xfs::Cause::io, "ended here"); }

    std::shared_ptr<xfs::Storage>     real_;
    std::shared_ptr<std::atomic<int>> left_;
};

// Every branch and record there is names a version that is there whole.
void every_name_is_whole(const std::shared_ptr<xfs::Storage>& storage) {
    xfs::History history {storage};
    for (const auto* root : {"scopes", "recorded", "before", "kept"}) {
        for (const auto& name : must(storage->names(root))) {
            const auto head = must(history.head(name));
            if (!head) continue;
            const auto version = must(history.version(*head));
            for (const auto& [path, entry] : must(history.listing(version.tree)))
                if (entry.kind != xfs::Kind::directory)
                    expect(eq(must(history.content_bytes(entry.content)).size(), entry.size)) << name << " " << path;
        }
    }
}

// Records, branches, works, commits and merges; stops at the first failure. True when nothing failed.
bool work_through(xfs::Store& store, kal_dir project) {
    auto scope = store.scope("p");
    if (!scope) return false;
    const auto first = scope->record(project, "first");
    if (!first) return false;
    auto one = scope->derive(first->version, "one");
    if (!one) return false;
    write(one->directory(), "d/a", "changed by one\n");
    write(one->directory(), "new", "new\n");
    remove(one->directory(), "gone");
    const auto committed = one->commit("one");
    if (!committed) return false;
    write(project, "d/b", "changed outside\n");
    const auto second = scope->record(project, "second");
    if (!second) return false;
    const auto merged = scope->merge(first->version, committed->version, second->version, "merged");
    if (!merged) return false;
    return scope->move("main", std::nullopt, merged->version).has_value();
}

void fill(kal_dir project) {
    write(project, "d/a", "a\n");
    write(project, "d/b", "b\n");
    write(project, "gone", "g\n");
    set_time(project, "d/a", 1'000'000'000'000'000'000);
    set_time(project, "d/b", 1'000'000'000'000'000'000);
}

}  // namespace

E2E Xfs__TheStorageInMemory{"Xfs.TheStorageInMemory", tag{"store"}, clause{"XFS-STORE-TWO"}, [] {
    storage_behaves(*xfs::memory_storage());
}};

E2E Xfs__TheStorageInADirectory{"Xfs.TheStorageInADirectory", tag{"store"}, clause{"XFS-STORE-TWO"}, [] {
    const Dir at = scratch("store");
    storage_behaves(*must(xfs::directory_storage(at.get())));
    // And the same after it is opened again.
    const auto again = must(xfs::directory_storage(at.get()));
    expect(must(again->read("scopes/q/b")) == std::optional<std::string>{"q"});
}};

// Ends the program after every number of steps there are, over both storages, and looks at what is left.
E2E Xfs__AnEndAtAnyStepLeavesWholeVersions{"Xfs.AnEndAtAnyStepLeavesWholeVersions", tag{"store"}, clause{"XFS-STORE-ORDER"},
                                           timeout{std::chrono::minutes{5}}, [] {
    for (const bool on_disk : {false, true}) {
        int ended = 0;
        for (int steps = 0;; ++steps) {
            const Dir project = scratch("project"), at = scratch("store");
            fill(project.get());
            const auto memory = xfs::memory_storage();
            const auto left = std::make_shared<std::atomic<int>>(1 << 30);
            bool whole = false;
            {
                const auto real = on_disk ? must(xfs::directory_storage(at.get())) : memory;
                auto store = must(xfs::Store::with(std::make_shared<Cut>(real, left), at.get()));
                left->store(steps);
                whole = work_through(store, project.get());
            }
            const auto again = on_disk ? must(xfs::directory_storage(at.get())) : memory;
            every_name_is_whole(again);
            // And work goes on from there.
            auto store = must(xfs::Store::with(again, at.get()));
            auto scope = must(store.scope("p"));
            if (must(scope.head("one"))) {
                const auto open = scope.working("one");
                if (open) {
                    xfs::WorkingDirectory work = std::move(const_cast<xfs::Result<xfs::WorkingDirectory>&>(open).value());
                    const auto had = read(work.directory(), "d/a");
                    const auto committed = must(work.commit("again"));
                    expect(committed.version == must(scope.head("one")).value());
                    expect(eq(read(work.directory(), "d/a"), had));
                    expect(must(work.changes()).changes.empty());
                }
            } else {
                const auto recorded = must(scope.record(project.get(), "after"));
                auto work = must(scope.derive(recorded.version, "one"));
                expect(must(work.changes()).changes.empty());
            }
            every_name_is_whole(again);
            if (whole) break;
            ++ended;
            expect(fatal(steps < 200)) << "it never got to its end";
        }
        expect(gt(ended, 15)) << "too few steps were cut to say anything";
    }
}};

E2E Xfs__AStoreIsRefusedWhenNewerOrNotOne{"Xfs.AStoreIsRefusedWhenNewerOrNotOne", tag{"store"}, clause{"XFS-STORE-FORMAT"}, [] {
    const Dir at = scratch("store");
    static_cast<void>(must(xfs::Store::open(at.get())));
    expect(eq(read(at.get(), "format"), std::string{"luban-xfs-store 2\n"}));
    // One of the format before holds no packs, and is said to be of this one before it gets any.
    write(at.get(), "format", "luban-xfs-store 1\n");
    static_cast<void>(must(xfs::Store::open(at.get())));
    expect(eq(read(at.get(), "format"), std::string{"luban-xfs-store 2\n"}));
    write(at.get(), "format", "luban-xfs-store 7\n");
    write(at.get(), "tmp/left", "from the later version");
    const auto newer = xfs::Store::open(at.get());
    expect(!newer.has_value() && newer.error().cause == xfs::Cause::newer);
    expect(!newer && newer.error().what.find("upgrade luban xfs") != std::string::npos);
    expect(there(at.get(), "tmp/left")) << "a store of a later format is not touched";
    write(at.get(), "format", "something else\n");
    const auto damaged = xfs::Store::open(at.get());
    expect(!damaged.has_value() && damaged.error().cause == xfs::Cause::damaged);

    const Dir mine = scratch("mine");
    write(mine.get(), "letter", "dear");
    const auto refused = xfs::Store::open(mine.get());
    expect(!refused.has_value());
    expect(shape(mine.get()) == Shape{{"letter", "f dear"}}) << said(shape(mine.get()));

    // A making that ended before the format was said is finished.
    const Dir half = scratch("half");
    make_dirs(half.get(), "objects");
    write(half.get(), "format.new", "luban-x");
    static_cast<void>(must(xfs::Store::open(half.get())));
}};

E2E Xfs__AStoreTakesOneWriter{"Xfs.AStoreTakesOneWriter", tag{"store"}, clause{"XFS-STORE-ONE-WRITER"}, [] {
    const Dir at = scratch("store");
    if (!volume_has(at.get(), kal::fs::locks)) skip("this volume locks no files");
    {
        const auto first = must(xfs::Store::open(at.get()));
        const auto second = xfs::Store::open(at.get());
        expect(!second.has_value() && second.error().cause == xfs::Cause::busy);
    }
    static_cast<void>(must(xfs::Store::open(at.get())));
}};

E2E Xfs__WhatIsDamagedIsSaid{"Xfs.WhatIsDamagedIsSaid", tag{"store"}, clause{"XFS-STORE-ORDER"}, [] {
    const Dir at = scratch("store"), project = scratch("project");
    write(project.get(), "f", "the contents\n");
    auto store = must(xfs::Store::open(at.get()));
    auto scope = must(store.scope("p"));
    const auto version = must(scope.record(project.get(), "v")).version;
    must(scope.move("main", std::nullopt, version));
    // A move that ended after writing the new value and before naming it: the old one holds.
    write(at.get(), "scopes/p/main.new", "4\nsha");
    expect(must(scope.head("main")) == std::optional{version});

    // Other bytes where the pack holds these.
    const auto packs = open(at.get(), "packs");
    expect(fatal(eq(names(packs.get()).size(), std::size_t{1})));
    const auto pack = names(packs.get()).begin()->first;
    auto bytes = read(packs.get(), pack);
    const auto found = bytes.find("the contents\n");
    expect(fatal(found != std::string::npos));
    bytes.replace(found, 3, "THE");
    write(packs.get(), pack, bytes);
    const auto work = scope.derive(version, "agent");
    expect(!work.has_value() && work.error().cause == xfs::Cause::damaged) << "what is not as written is not handed on";
    // Recording again puts it right.
    set_time(project.get(), "f", 1);
    expect(must(scope.record(project.get(), "v")).version.tree != version.tree);
    static_cast<void>(must(scope.derive(version, "agent")));
}};

namespace {

// The bytes the packs of a store take, and how many there are.
xfs::Packing packing(xfs::Storage& storage) { return must(storage.packing()); }

std::vector<ContentId> put_many(xfs::Storage& storage, int count) {
    std::vector<ContentId> ids;
    for (int i = 0; i < count; ++i) ids.push_back(put(storage, std::format("{:04}", i) + std::string(996, 'o')));
    must(storage.settle());
    return ids;
}

void all_there(xfs::Storage& storage, std::span<const ContentId> ids) {
    for (const auto& id : ids)
        expect(ContentId::of(all_of(*must(storage.get(Shelf::contents, id)))) == id) << id.text();
}

}  // namespace

E2E Xfs__SmallObjectsShareAFile{"Xfs.SmallObjectsShareAFile", tag{"store"}, clause{"XFS-STORE-PACKS"}, [] {
    const Dir at = scratch("store");
    std::vector<ContentId> ids;
    ContentId large;
    {
        const auto storage = must(xfs::directory_storage(at.get()));
        for (int i = 0; i < 200; ++i) ids.push_back(put(*storage, std::format("content {}", i)));
        expect(all_of(*must(storage->get(Shelf::contents, ids[7]))) == std::string{"content 7"}) << "read before it is settled";
        large = put(*storage, std::string(70'000, 'L'));
        must(storage->settle());
        expect(eq(packing(*storage).files, std::uint64_t{1}));
        expect(eq(must(storage->list(Shelf::contents)).size(), std::size_t{201}));
    }
    expect(there(at.get(), std::format("objects/sha256/{}/{}", large.text().substr(7, 2), large.text().substr(9))))
        << "a larger object is a file of its own";
    expect(eq(names(open(at.get(), "objects/sha256").get()).size(), std::size_t{1}));
    const auto again = must(xfs::directory_storage(at.get()));
    all_there(*again, ids);
    expect(must(again->size(Shelf::contents, ids[199])) == std::optional<std::uint64_t>{11});
}};

E2E Xfs__APackThatIsNotWholeHoldsNothing{"Xfs.APackThatIsNotWholeHoldsNothing", tag{"store"}, clause{"XFS-STORE-PACKS"}, [] {
    const Dir at = scratch("store");
    std::vector<ContentId> ids;
    {
        const auto storage = must(xfs::directory_storage(at.get()));
        ids = put_many(*storage, 20);
        put(*storage, "never settled");
    }
    const auto packs = open(at.get(), "packs");
    expect(fatal(eq(names(packs.get()).size(), std::size_t{1})));
    const auto pack = names(packs.get()).begin()->first;
    const auto whole = read(packs.get(), pack);
    {
        const auto storage = must(xfs::directory_storage(at.get()));
        expect(names(open(at.get(), "tmp").get()).empty()) << "a pack that was being written goes at the next opening";
        expect(eq(must(storage->list(Shelf::contents)).size(), std::size_t{20}));
    }
    // Cut short anywhere, it is none: at the end, inside its index, inside its objects.
    for (const auto keep : {whole.size() - 1, whole.size() - 200, std::size_t{100}, std::size_t{3}}) {
        write(packs.get(), pack, std::string_view{whole}.substr(0, keep));
        const auto storage = must(xfs::directory_storage(at.get()));
        expect(must(storage->list(Shelf::contents)).empty()) << keep;
        expect(eq(packing(*storage).files, std::uint64_t{1}));
    }
    const auto storage = must(xfs::directory_storage(at.get()));
    must(storage->compact());
    expect(names(packs.get()).empty());
    expect(eq(packing(*storage).files, std::uint64_t{0}));
}};

E2E Xfs__APackOfALaterFormIsRefused{"Xfs.APackOfALaterFormIsRefused", tag{"store"}, clause{"XFS-STORE-FORMAT"}, [] {
    const Dir at = scratch("store");
    static_cast<void>(must(xfs::directory_storage(at.get())));
    write(at.get(), "packs/1.pack", "luban-xfs-pack 9\n" + std::string(200, 'z'));
    const auto refused = xfs::directory_storage(at.get());
    expect(!refused.has_value() && refused.error().cause == xfs::Cause::newer);
    expect(there(at.get(), "packs/1.pack"));
}};

// Less than half of a pack wanted: what is wanted is written anew; not while somebody reads it.
E2E Xfs__APackLittleWantedIsWrittenAnew{"Xfs.APackLittleWantedIsWrittenAnew", tag{"store"}, clause{"XFS-STORE-PACKS"}, [] {
    const Dir at = scratch("store");
    auto storage = must(xfs::directory_storage(at.get()));
    const auto ids = put_many(*storage, 100);
    const auto full = packing(*storage).bytes;
    for (int i = 0; i < 50; ++i) must(storage->remove(Shelf::contents, ids[static_cast<std::size_t>(i)]));
    must(storage->compact());
    expect(eq(packing(*storage).bytes, full)) << "half of it is wanted: it stays";
    must(storage->remove(Shelf::contents, ids[50]));
    must(storage->compact());
    const auto less = packing(*storage);
    expect(eq(less.files, std::uint64_t{1}));
    expect(lt(less.bytes, full * 6 / 10));
    all_there(*storage, std::span{ids}.subspan(51));

    auto reading = must(storage->get(Shelf::contents, ids[99]));
    for (int i = 51; i < 99; ++i) must(storage->remove(Shelf::contents, ids[static_cast<std::size_t>(i)]));
    must(storage->compact());
    expect(eq(packing(*storage).bytes, less.bytes)) << "it is read from: it stays";
    expect(ContentId::of(all_of(*reading)) == ids[99]);
    reading.reset();
    must(storage->compact());
    expect(lt(packing(*storage).bytes, std::uint64_t{2000}));
    all_there(*storage, std::span{ids}.subspan(99));

    // And it is found again as it was left.
    storage.reset();
    const auto again = must(xfs::directory_storage(at.get()));
    all_there(*again, std::span{ids}.subspan(99));
    expect(eq(must(again->list(Shelf::contents)).size(), std::size_t{1}));
}};
