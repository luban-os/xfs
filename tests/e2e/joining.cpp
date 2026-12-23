// luban.xfs: two versions made one, a version written back into a directory, and what is collected.
import std;
import luban.xfs;
import luban.xfs.test.support;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
using namespace support;
namespace xfs = luban::xfs;
using xfs::Clash, xfs::Shelf;

namespace {

struct World {
    Dir          store_at = scratch("store");
    Dir          project  = scratch("project");
    xfs::Store   store    = must(xfs::Store::open(store_at.get()));
    xfs::Scope   scope    = must(store.scope("p"));

    xfs::Version record(std::string label = "r") { return must(scope.record(project.get(), std::move(label))).version; }
};

Lines said(const std::vector<xfs::Conflict>& conflicts) {
    Lines out;
    for (const auto& c : conflicts) out.push_back(std::format("{}: {}", xfs::name_of(c.clash), c.path));
    return out;
}

}  // namespace

UTest Xfs__LinesAreMergedByWhatEachSideChanged{"Xfs.LinesAreMergedByWhatEachSideChanged", tag{"merge"}, clause{"XFS-MERGE"}, [] {
    const std::string base = "one\ntwo\nthree\nfour\nfive\n";
    const auto merged = [&](std::string_view ours, std::string_view theirs) { return xfs::merge_lines(base, ours, theirs); };
    expect(merged(base, base).text == base);
    expect(merged("ONE\ntwo\nthree\nfour\nfive\n", "one\ntwo\nthree\nfour\nFIVE\n").text == "ONE\ntwo\nthree\nfour\nFIVE\n");
    expect(merged("one\nthree\nfour\nfive\n", "one\ntwo\nthree\nfour\nfive\nsix\n").text == "one\nthree\nfour\nfive\nsix\n");
    expect(eq(merged("one\n2\nthree\nfour\nfive\n", "one\n2\nthree\nfour\nfive\n").conflicts, std::size_t{0}));
    const auto clash = merged("one\nmine\nthree\nfour\nfive\n", "one\ntheirs\nthree\nfour\nfive\n");
    expect(eq(clash.conflicts, std::size_t{1}) && clash.text == std::string{"one\nmine\nthree\nfour\nfive\n"});
    // The last line without its end is its own line.
    expect(xfs::merge_lines("a\nk\nb", "A\nk\nb", "a\nk\nb\n").text == "A\nk\nb\n");
    expect(eq(xfs::merge_lines("a\nb", "A\nb", "a\nb\n").conflicts, std::size_t{1})) << "lines side by side are one change";
    expect(xfs::merge_lines("", "", "new\n").text == "new\n");
}};

// Edits of the two sides in parts of a file that do not touch: the merge is both, whatever they are.
UTest Xfs__EditsThatDoNotTouchAreBothTaken{"Xfs.EditsThatDoNotTouchAreBothTaken", tag{"merge"}, clause{"XFS-MERGE"}, [] {
    for (unsigned seed = 1; seed <= 300; ++seed) {
        std::mt19937 random {seed};
        const auto below = [&](unsigned n) { return random() % n; };
        // Blocks that may be edited, each closed by a line of its own that neither side touches.
        std::string base, ours, theirs, both;
        const unsigned blocks = 1 + below(8);
        for (unsigned block = 0; block < blocks; ++block) {
            std::string was;
            for (unsigned i = 0, n = below(5); i < n; ++i) was += std::format("x{}\n", below(4));
            std::string is = was;
            const unsigned edit = below(4);
            if (edit == 1) is = "";
            if (edit == 2) is = was + std::format("y{}\n", below(100));
            if (edit == 3) is = std::format("z{}\n", below(100)) + was;
            const bool mine = below(2) == 0;
            const auto mark = std::format("== {} ==\n", block);
            base += was + mark;
            ours += (mine ? is : was) + mark;
            theirs += (mine ? was : is) + mark;
            both += is + mark;
        }
        const auto merged = xfs::merge_lines(base, ours, theirs);
        expect(fatal(merged.conflicts == 0 && merged.text == both)) << "seed " << seed << "\n" << base << "--\n" << ours
                                                                   << "--\n" << theirs << "--\n" << merged.text;
        expect(fatal(xfs::merge_lines(base, ours, base).text == ours)) << seed;
        expect(fatal(xfs::merge_lines(base, base, theirs).text == theirs)) << seed;
        expect(fatal(xfs::merge_lines(base, theirs, theirs).text == theirs)) << seed;
    }
}};

E2E Xfs__VersionsAreMergedAndNothingIsLost{"Xfs.VersionsAreMergedAndNothingIsLost", tag{"merge"}, clause{"XFS-MERGE"}, [] {
    World w;
    const auto at = w.project.get();
    write(at, "lines", "one\ntwo\nthree\nfour\nfive\n");
    write(at, "both", "a\n");
    write(at, "binary", std::string{"\0base", 5});
    write(at, "removed-changed", "v1");
    write(at, "gone/x", "x");
    write(at, "grows/x", "x");
    write(at, "kind", "file");
    const auto base = w.record("base");

    auto one = must(w.scope.derive(base, "one"));
    auto two = must(w.scope.derive(base, "two"));
    write(one.directory(), "lines", "ONE\ntwo\nthree\nfour\nfive\n");
    write(two.directory(), "lines", "one\ntwo\nthree\nfour\nFIVE\n");
    write(one.directory(), "both", "mine\n");
    write(two.directory(), "both", "theirs\n");
    write(one.directory(), "binary", std::string{"\0one", 4});
    write(two.directory(), "binary", std::string{"\0two", 4});
    remove(one.directory(), "removed-changed");
    write(two.directory(), "removed-changed", "v2");
    remove(one.directory(), "gone");
    remove(one.directory(), "grows");
    write(two.directory(), "grows/y", "y");
    remove(one.directory(), "kind");
    make_dirs(one.directory(), "kind");
    write(one.directory(), "kind/in", "in");
    write(two.directory(), "kind", "another file");
    write(two.directory(), "new-theirs", "n");

    const auto ours = must(one.commit("one")).version;
    const auto theirs = must(two.commit("two")).version;
    const auto merged = must(w.scope.merge(base, ours, theirs, "merged"));
    expect(merged.version.parents == std::vector{ours.id, theirs.id});
    expect(said(merged.conflicts) == Lines{"contents: binary", "contents: both", "removed and changed: grows",
                                           "kinds: kind", "removed and changed: removed-changed"});
    auto result = must(w.scope.derive(merged.version, "result"));
    const auto got = shape(result.directory());
    const Shape expected {{"binary", std::string{"f \0one", 6}}, {"both", "f mine\n"}, {"grows", "d"}, {"grows/y", "f y"},
                          {"kind", "d"}, {"kind/in", "f in"}, {"lines", "f ONE\ntwo\nthree\nfour\nFIVE\n"},
                          {"new-theirs", "f n"}, {"removed-changed", "f v2"}};
    expect(got == expected) << said(got);
    // Every side of a conflict can still be had.
    for (const auto& conflict : merged.conflicts)
        for (const auto& side : {conflict.base, conflict.ours, conflict.theirs})
            if (side && side->kind == xfs::Kind::file) static_cast<void>(must(w.scope.content(side->content)));
    // The merged text is newer than either, so what was built from them is built again.
    expect(gt(node(result.directory(), "lines").modified, node(one.directory(), "lines").modified));
}};

E2E Xfs__AVersionIsWrittenBackOnlyOverWhatIsExpected{"Xfs.AVersionIsWrittenBackOnlyOverWhatIsExpected", tag{"write-back"},
                                                     clause{"XFS-WRITE-BACK"}, [] {
    World w;
    const auto at = w.project.get();
    write(at, "keep", "k");
    write(at, "change", "old");
    write(at, "remove", "r");
    write(at, "to-dir", "file");
    write(at, "to-file/a", "a");
    write(at, "gone/deep/x", "x");
    if (volume_has(at, kal::fs::make_links)) make_link(at, "link", "keep");
    set_time(at, "keep", 5'000'000'000);
    const auto before = w.record();
    const auto was = shape(at);

    auto work = must(w.scope.derive(before, "agent"));
    const auto in = work.directory();
    write(in, "change", "new");
    remove(in, "remove");
    remove(in, "to-dir");
    write(in, "to-dir/inside", "i");
    remove(in, "to-file");
    write(in, "to-file", "now a file");
    remove(in, "gone");
    write(in, "added/deep", "d");
    if (volume_has(at, kal::fs::make_links)) {
        remove(in, "link");
        make_link(in, "link", "change");
    }
    const auto next = must(work.commit("run")).version;

    // Changed meanwhile: refused, and what is there is a version that can be had.
    write(at, "change", "the user's own");
    const auto refused = w.scope.write_back(next, at, before);
    expect(fatal(!refused.has_value() && refused.error().cause == xfs::Cause::moved));
    expect(refused.error().what.find("change") != std::string::npos);
    expect(eq(read(at, "change"), std::string{"the user's own"}) && there(at, "remove"));
    write(at, "change", "old");

    const auto written = must(w.scope.write_back(next, at, before));
    expect(shape(at) == shape(in)) << said(shape(at)) << "--\n" << said(shape(in));
    expect(eq(node(at, "keep").modified, std::int64_t{5'000'000'000}));
    expect(written.removed == Lines{"remove", "gone/deep/x", "to-file/a", "gone/deep", "gone"}
           || std::ranges::contains(written.removed, std::string{"remove"}));
    // What was there before can always be had again: by writing it back.
    must(w.scope.write_back(written.before, at, next));
    expect(shape(at) == was) << said(shape(at));
}};

// Taking one name of a file away changes what the volume says of its other names: they are not taken for
// changed by another.
E2E Xfs__AWritingTakesAwayBothNamesOfAFile{"Xfs.AWritingTakesAwayBothNamesOfAFile", tag{"write-back"},
                                           clause{"XFS-WRITE-BACK"}, [] {
    World w;
    const auto at = w.project.get();
    const auto empty = w.record();
    write(at, "one", "the same file");
    if (!try_second_name(at, "one", "two")) skip("this volume gives a file no second name");
    const auto beside = scratch("beside");
    set_time(at, "one", 5'000'000'000);
    await_change_time(at, "one", beside.get());
    const auto both = w.record();
    must(w.scope.write_back(empty, at, both));
    expect(shape(at) == Shape{}) << said(shape(at));
}};

E2E Xfs__AWritingThatStoppedHalfWayIsFinished{"Xfs.AWritingThatStoppedHalfWayIsFinished", tag{"write-back"},
                                              clause{"XFS-WRITE-BACK"}, [] {
    World w;
    const auto at = w.project.get();
    write(at, "a", "1");
    write(at, "b", "1");
    write(at, "c", "1");
    const auto before = w.record();
    auto work = must(w.scope.derive(before, "agent"));
    write(work.directory(), "a", "2");
    write(work.directory(), "b", "2");
    remove(work.directory(), "c");
    const auto next = must(work.commit("run")).version;
    // As an end in the middle leaves it: some of it written, and a file staged.
    write(at, "a", "2");
    remove(at, "c");
    write(at, ".xfs-writing-old/new-1", "2");
    const auto written = must(w.scope.write_back(next, at, before));
    // `b` is written; `a`, written already, is given the time the version says.
    expect(std::ranges::contains(written.written, std::string{"b"}) && written.removed.empty());
    expect(eq(node(at, "a").modified, node(work.directory(), "a").modified));
    expect(eq(read(at, "b"), std::string{"2"}));
    expect(there(at, ".xfs-writing-old/new-1")) << "what an unfinished writing left is said, not removed";
    expect(std::ranges::any_of(written.notes, [](const auto& n) { return n.path == ".xfs-writing-old"; }));
}};

E2E Xfs__AWritingNeverTakesWhatNoVersionHolds{"Xfs.AWritingNeverTakesWhatNoVersionHolds", tag{"write-back"},
                                              clause{"XFS-WRITE-BACK"}, [] {
    World w;
    auto scope = must(w.store.scope("rules", {{"*.log"}, {".env"}, {}, 0}));
    const auto at = w.project.get();
    write(at, "d/f", "f");
    write(at, "d/trace.log", "log");
    write(at, "e/.env", "secret");
    write(at, "e/g", "g");
    write(at, "plain", "p");
    const auto before = must(scope.record(at, "r")).version;
    auto work = must(scope.derive(before, "agent", {}, at));
    remove(work.directory(), "d");
    remove(work.directory(), "e/g");
    write(work.directory(), "plain", "changed");
    const auto next = must(work.commit("run")).version;
    const auto was = shape(at);
    // `d` would go, and holds a log no version has: nothing is written.
    const auto refused = scope.write_back(next, at, before);
    expect(!refused.has_value() && refused.error().cause == xfs::Cause::not_allowed);
    expect(shape(at) == was);
    remove(at, "d/trace.log");
    must(scope.write_back(next, at, before));
    expect(shape(at) == Shape{{"e", "d"}, {"e/.env", "f secret"}, {"plain", "f changed"}}) << said(shape(at));
}};

E2E Xfs__CollectingLeavesWhatIsNeededAndSaysWhatIsUsed{"Xfs.CollectingLeavesWhatIsNeededAndSaysWhatIsUsed",
                                                       tag{"collect"}, clause{"XFS-COLLECT"}, [] {
    World w;
    const auto at = w.project.get();
    write(at, "a", "first");
    write(at, "d/same", "same");
    const auto first = w.record("1");
    write(at, "a", "second, longer");
    const auto second = w.record("2");
    write(at, "a", "third");
    const auto third = w.record("3");

    const auto usage = must(w.store.usage());
    expect(eq(usage.versions.count, std::uint64_t{3}) && eq(usage.contents.count, std::uint64_t{4}));
    expect(eq(usage.contents.bytes, std::uint64_t{5 + 4 + 14 + 5}));
    // All of a history is kept unless the scope says otherwise.
    expect(must(w.store.collect()).versions == xfs::Amount{});

    must(w.scope.keep("release", first));
    // A copy: a branch kept apart reads a laid out tree, which stays with it.
    auto work = must(w.scope.derive(third, "agent", {}, std::nullopt, xfs::Way::copy));
    static_cast<void>(must(w.scope.freeze(second)));
    expect(gt(must(w.store.usage()).frozen.count, std::uint64_t{0}));
    expect(must(w.store.usage()).working.at(0).first == "p/agent");

    // A discarded run leaves a version nobody holds.
    auto other = must(w.scope.derive(third, "other"));
    write(other.directory(), "a", "thrown away");
    const auto thrown = must(other.commit("x")).version;
    must(other.discard());
    must(w.scope.drop("other"));

    const auto gone = must(w.store.collect());
    expect(eq(gone.versions.count, std::uint64_t{1}) && eq(gone.contents.count, std::uint64_t{1}));
    expect(!w.scope.version(thrown.id).has_value());
    for (const auto& kept : {first, second, third}) {
        const auto version = must(w.scope.version(kept.id));
        for (const auto& [name, entry] : must(w.scope.compare(xfs::Version{}, version)) | std::views::transform([](const auto& c) {
                 return std::pair{c.path, *c.after};
             }))
            if (entry.kind == xfs::Kind::file) static_cast<void>(must(w.scope.content(entry.content)));
    }
    expect(eq(must(w.store.usage()).frozen.count, std::uint64_t{0}));

    // A scope that keeps only the newest: the recorded line keeps all, its branches one each.
    auto few = must(w.store.scope("few", {{}, {}, {}, 1}));
    auto run = must(few.derive(third, "b"));
    write(run.directory(), "a", "one");
    const auto one = must(run.commit("1")).version;
    write(run.directory(), "a", "two");
    const auto two = must(run.commit("2")).version;
    static_cast<void>(must(w.store.collect()));
    expect(!few.version(one.id).has_value() && few.version(two.id).has_value());
    expect(must(run.changes()).changes.empty());

    // What cannot be read stops the collecting before anything goes: here every tree is spoilt.
    must(w.scope.release("release"));
    const auto count = must(w.store.usage()).contents.count;
    const auto packs = open(w.store_at.get(), "packs");
    for (const auto& [pack, _] : names(packs.get())) {
        auto bytes = read(packs.get(), pack);
        for (auto at = bytes.find("luban-xfs-tree 1"); at != std::string::npos; at = bytes.find("luban-xfs-tree 1", at + 1))
            bytes[at] = 'L';
        write(packs.get(), pack, bytes);
    }
    expect(!w.store.collect().has_value());
    expect(eq(must(w.store.usage()).contents.count, count));
}};

E2E Xfs__AVersionIsLaidOutToBeReadOnly{"Xfs.AVersionIsLaidOutToBeReadOnly", tag{"derive"}, clause{"XFS-FROZEN"}, [] {
    World w;
    const auto at = w.project.get();
    write(at, "a", "same");
    write(at, "d/b", "same");
    write(at, "c", "other");
    set_time(at, "a", 1'000'000'000);
    set_time(at, "d/b", 2'000'000'000);
    const auto version = w.record();
    const auto frozen = must(w.scope.freeze(version));
    expect(shape(frozen.get()) == shape(at)) << said(shape(frozen.get()));
    expect(eq(node(frozen.get(), "a").modified, std::int64_t{1'000'000'000}));
    expect(eq(node(frozen.get(), "d/b").modified, std::int64_t{2'000'000'000}));
    if (volume_has(frozen.get(), kal::fs::read_only)) expect(!try_write(frozen.get(), "a", "written through"));
    // Laid out before the store was opened, it may have been cut short by a loss of power: it is made whole.
    w.store = must(xfs::Store::with(xfs::memory_storage(), w.project.get()));    // both let the first one go
    w.scope = must(w.store.scope("p"));
    w.store = must(xfs::Store::open(w.store_at.get()));
    w.scope = must(w.store.scope("p"));
    {
        const auto laid = std::format("frozen/{}", version.tree.text().substr(7));
        write(w.store_at.get(), laid + "/c", "ot");
        remove(w.store_at.get(), laid + "/d");
    }
    expect(shape(must(w.scope.freeze(version)).get()) == shape(at));
    // Asked for again, it is the same one; removed, it is made again.
    static_cast<void>(must(w.scope.freeze(version)));
    remove(w.store_at.get(), "frozen");
    expect(shape(must(w.scope.freeze(version)).get()) == shape(at));
}};

namespace {

// A storage that starts `meanwhile` in another thread when a version is about to be put: its contents
// and trees are in the store then and nothing names them.
class Meanwhile final : public xfs::Storage {
public:
    explicit Meanwhile(std::shared_ptr<xfs::Storage> real) : real_(std::move(real)) {}
    std::function<void()> meanwhile;
    std::jthread          other;

    xfs::Result<xfs::Stored> put(Shelf shelf, xfs::Source& source, const xfs::Meta& meta) override {
        if (shelf == Shelf::versions && meanwhile) {
            other = std::jthread{std::exchange(meanwhile, nullptr)};
            std::this_thread::sleep_for(std::chrono::milliseconds{200});    // time it would need to remove them
        }
        return real_->put(shelf, source, meta);
    }
    xfs::Result<std::optional<std::uint64_t>> size(Shelf shelf, const xfs::ContentId& id) override { return real_->size(shelf, id); }
    xfs::Result<std::unique_ptr<xfs::Source>> get(Shelf shelf, const xfs::ContentId& id) override { return real_->get(shelf, id); }
    xfs::Result<std::vector<xfs::ContentId>> list(Shelf shelf) override { return real_->list(shelf); }
    xfs::Result<void> remove(Shelf shelf, const xfs::ContentId& id) override { return real_->remove(shelf, id); }
    xfs::Result<std::optional<std::string>> read(std::string_view name) override { return real_->read(name); }
    xfs::Result<void> write(std::string_view name, std::string_view value) override { return real_->write(name, value); }
    xfs::Result<void> erase(std::string_view name) override { return real_->erase(name); }
    xfs::Result<std::vector<std::string>> names(std::string_view under) override { return real_->names(under); }

private:
    std::shared_ptr<xfs::Storage> real_;
};

}  // namespace

UTest Xfs__CollectingWaitsForWhatIsBeingAdded{"Xfs.CollectingWaitsForWhatIsBeingAdded", tag{"collect"}, clause{"XFS-COLLECT"}, [] {
    const auto area    = scratch("meanwhile");
    const auto project = scratch("project");
    const auto storage = std::make_shared<Meanwhile>(xfs::memory_storage());
    auto store = must(xfs::Store::with(storage, area.get()));
    auto scope = must(store.scope("p"));
    write(project.get(), "file", "what only the version being made holds");

    std::optional<xfs::Result<xfs::Collected>> collected;
    storage->meanwhile = [&] { collected = store.collect(); };
    const auto recorded = must(scope.record(project.get(), "r")).version;
    storage->other.join();
    must(std::move(*collected));

    const auto kept = must(scope.compare(recorded, recorded));
    expect(kept.empty());
    auto directory = must(scope.freeze(recorded));
    expect(read(directory.get(), "file") == std::string{"what only the version being made holds"});
}};

namespace {

// A storage that does `reading` when contents are first asked for: a writing back reads them after it
// has looked at the directory and before it changes it.
class Reading final : public xfs::Storage {
public:
    std::shared_ptr<xfs::Storage> real = xfs::memory_storage();
    std::function<void()>         reading;
    int                           allowed { 1'000'000 };    // contents that may still be read

    xfs::Result<xfs::Stored> put(Shelf shelf, xfs::Source& source, const xfs::Meta& meta) override {
        return real->put(shelf, source, meta);
    }
    xfs::Result<std::unique_ptr<xfs::Source>> get(Shelf shelf, const xfs::ContentId& id) override {
        if (shelf == Shelf::contents) {
            if (reading) std::exchange(reading, nullptr)();
            if (allowed-- <= 0) return xfs::fail(xfs::Cause::no_space, "no room");
        }
        return real->get(shelf, id);
    }
    xfs::Result<std::optional<std::uint64_t>> size(Shelf shelf, const xfs::ContentId& id) override { return real->size(shelf, id); }
    xfs::Result<std::vector<xfs::ContentId>> list(Shelf shelf) override { return real->list(shelf); }
    xfs::Result<void> remove(Shelf shelf, const xfs::ContentId& id) override { return real->remove(shelf, id); }
    xfs::Result<std::optional<std::string>> read(std::string_view name) override { return real->read(name); }
    xfs::Result<void> write(std::string_view name, std::string_view value) override { return real->write(name, value); }
    xfs::Result<void> erase(std::string_view name) override { return real->erase(name); }
    xfs::Result<std::vector<std::string>> names(std::string_view under) override { return real->names(under); }
};

}  // namespace

UTest Xfs__AWritingThatFailsLeavesEveryName{"Xfs.AWritingThatFailsLeavesEveryName", tag{"writeback"}, clause{"XFS-WRITE-BACK"}, [] {
    const auto area    = scratch("failing-store");
    const auto project = scratch("failing");
    const auto storage = std::make_shared<Reading>();
    auto store = must(xfs::Store::with(storage, area.get()));
    auto scope = must(store.scope("p"));
    write(project.get(), "a", "a before");
    write(project.get(), "d/b", "b before");
    write(project.get(), "gone", "to be removed");
    const auto before = must(scope.record(project.get(), "before")).version;
    write(project.get(), "a", "a after, longer");
    write(project.get(), "d/b", "b after, longer");
    write(project.get(), "new", "new");
    remove(project.get(), "gone");
    const auto after = must(scope.record(project.get(), "after")).version;
    must(scope.write_back(before, project.get(), after));
    const auto was = shape(project.get());

    // The volume has no room for the second of the new contents: nothing has changed.
    storage->allowed = 1;
    const auto full = scope.write_back(after, project.get(), before);
    expect(fatal(!full.has_value()));
    expect(full.error().cause == xfs::Cause::no_space) << full.error().what;
    expect(shape(project.get()) == was) << said(shape(project.get()));

    // Somebody writes a file after it was looked at: it stays as they wrote it, and no name is missing.
    storage->allowed = 1'000'000;
    storage->reading = [&] { write(project.get(), "d/b", "written by somebody meanwhile"); };
    const auto moved = scope.write_back(after, project.get(), before);
    expect(fatal(!moved.has_value()));
    expect(moved.error().cause == xfs::Cause::moved) << moved.error().what;
    expect(read(project.get(), "d/b") == std::string{"written by somebody meanwhile"});
    expect(there(project.get(), "a"));
    for (const auto& [path, what] : shape(project.get())) expect(!path.starts_with(".xfs-writing")) << path;
}};
