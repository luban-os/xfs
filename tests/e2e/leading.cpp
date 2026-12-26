// luban.xfs with somebody else at work in the same directory, who puts links where directories and files were: nothing outside
// of it is read, written or removed, whenever they do.
import std;
import luban.xfs;
import luban.xfs.names;
import luban.xfs.test.support;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
using namespace support;
using namespace std::chrono_literals;
namespace xfs   = luban::xfs;
namespace names = luban::xfs::names;
namespace open_ = kal::fs::open;

namespace {

constexpr std::string_view kInside = "inside", kOutside = "what is outside";
constexpr int              kMany   = 40;

// A directory with others beside it: `out` is what nobody was given, and `in/way` a link that leads there.
struct Two {
    Dir all = scratch("two");
    Dir in, out;
    Two() {
        write(all.get(), "in/d/file", kInside);
        write(all.get(), "out/file", kOutside);
        in  = open(all.get(), "in");
        out = open(all.get(), "out");
    }
    // Links are not made everywhere: then nothing can lead out.
    bool links() const {
        if (!can_link(in.get())) return false;
        make_link(in.get(), "way", "../out");
        return true;
    }
    void nothing_happened_outside() const {
        const auto now = shape(out.get());
        expect(now == Shape{{"file", "f " + std::string{kOutside}}}) << said(now);
    }
};

// While somebody swaps, for a while.
void for_a_while(const std::function<void()>& once) {
    const auto until = std::chrono::steady_clock::now() + 1000ms;
    while (std::chrono::steady_clock::now() < until) once();
}

}  // namespace

UTest Xfs__ALinkIsNoWayAndNoFile{"Xfs.ALinkIsNoWayAndNoFile", tag{"names"}, clause{"XFS-NO-WAY-OUT"}, [] {
    const Two two;
    const auto at = two.in.get();
    kal_dir   directory {};
    kal_file  file {};
    expect(eq(names::open_beneath(at, "", &directory), kal_ok));
    kal::fs::close(directory);
    expect(eq(names::open_beneath(at, "d/file", &directory), kal_err_not_directory));
    expect(eq(names::open_beneath(at, "none/deeper", &directory), kal_err_not_found));
    // A file is made where nothing is, and cut where that is asked for.
    expect(eq(names::open_file(at, "made", open_::write, &file), kal_err_not_found));
    for (const auto flags : {open_::write | open_::create, open_::write | open_::create | open_::truncate, open_::read | open_::write}) {
        expect(eq(names::open_file(at, "made", flags, &file), kal_ok));
        kal::fs::close(file);
    }
    expect(eq(names::open_file(at, "made", open_::write | open_::create | open_::exclusive, &file), kal_err_exists));
    write(at, "made", "some bytes");
    expect(eq(names::open_file(at, "made", open_::write | open_::create, &file), kal_ok) && eq(node(at, "made").size, std::uint64_t{10}));
    kal::fs::close(file);
    expect(eq(names::open_file(at, "made", open_::write | open_::truncate, &file), kal_ok) && eq(node(at, "made").size, std::uint64_t{0}));
    kal::fs::close(file);
    expect(eq(names::open_file(at, "d", open_::read, &file), kal_err_is_directory));

    if (!two.links()) return;
    expect(eq(names::open_directory(at, "way", &directory), kal_err_not_directory));
    expect(eq(names::open_beneath(at, "way", &directory), kal_err_not_directory));
    make_link(at, "one", "../out/file");
    make_link(at, "none", "../out/none");
    for (const auto* name : {"one", "none"})
        for (const auto flags : {open_::read, open_::write | open_::create, open_::write | open_::create | open_::truncate, open_::write | open_::create | open_::exclusive})
            expect(eq(names::open_file(at, name, flags, &file), kal_err_exists)) << name;
    // What xfs reads and writes by a path takes the same way.
    for (const auto* path : {"way/file", "one"}) expect(!xfs::read_text(at, path) && !xfs::write_text(at, path, "x", false));
    expect(must(xfs::look(at, "way/file")).node == xfs::Node::absent && !xfs::list(at, "way") && !xfs::remove_name(at, "way/file"));
    expect(!xfs::rename_name(at, "made", at, "way/made") && !xfs::make_directory(at, "way/made") && !xfs::make_directories(at, "way/made/deeper"));
    expect(xfs::read_text(xfs::trusted(at), "way/file").value_or("") == kOutside) << "a name somebody says is read as the system reads it";
    two.nothing_happened_outside();
}};

E2E Xfs__WhoeverPutsALinkInTheWayIsNotReadThrough{"Xfs.WhoeverPutsALinkInTheWayIsNotReadThrough", tag{"names"}, clause{"XFS-NO-WAY-OUT"}, [] {
    const Two two;
    if (!two.links()) return;
    const auto store_at = scratch("store");
    auto store = must(xfs::Store::with(xfs::memory_storage(), store_at.get()));
    auto scope = must(store.scope("p"));
    const auto theirs = xfs::ContentId::of(kOutside);
    int looks = 0;
    {
        const Swapping other {two.in.get(), "d", "way"};
        for_a_while([&] {
            ++looks;
            const auto text = xfs::read_text(two.in.get(), "d/file");
            expect(!text || *text == kInside);
            // A directory that never holds still is said to be changing; what was recorded of it is its own.
            const auto version = scope.record(two.in.get(), "now");
            if (!version) return;
            for (const auto& change : must(scope.compare(xfs::Version{}, version->version)))
                expect(change.after->content != theirs) << change.path;
        });
    }
    expect(gt(looks, 2));    // how often depends on the machine alone
    two.nothing_happened_outside();
}};

E2E Xfs__WhoeverPutsALinkInTheWayIsNotShownWhatItLeadsTo{"Xfs.WhoeverPutsALinkInTheWayIsNotShownWhatItLeadsTo", tag{"names"}, clause{"XFS-NO-WAY-OUT"}, [] {
    const Two two;
    if (!two.links()) return;
    make_dirs(two.all.get(), "store");
    const auto store_at = open(two.all.get(), "store");
    auto store = must(xfs::Store::with(xfs::memory_storage(), store_at.get()));
    auto scope = must(store.scope("p"));
    auto work  = must(scope.derive(must(scope.record(two.in.get(), "first")).version, "b", {}, std::nullopt, xfs::Way::copy));
    write(work.directory(), "d/file", "changed");
    // The branch is work/p/b/files of the store.
    remove(work.directory(), "way");
    make_link(work.directory(), "way", "../../../../../out");
    expect(fatal(xfs::read_text(xfs::trusted(work.directory()), "way/file").value_or("") == kOutside));
    const auto theirs = xfs::ContentId::of(kOutside);
    const Swapping other {work.directory(), "d", "way"};
    for_a_while([&] {
        const auto now = work.changes();
        if (!now) return;
        for (const auto& change : now->changes) expect(!change.after || change.after->content != theirs) << change.path;
    });
}};

E2E Xfs__WhoeverPutsALinkInTheWayIsNotWrittenThrough{"Xfs.WhoeverPutsALinkInTheWayIsNotWrittenThrough", tag{"names"}, clause{"XFS-NO-WAY-OUT"}, [] {
    const Two two;
    if (!two.links()) return;
    const auto store_at = scratch("store");
    auto store = must(xfs::Store::with(xfs::memory_storage(), store_at.get()));
    auto scope = must(store.scope("p"));
    const auto from = scratch("from");
    write(from.get(), "d/file", kInside);
    const auto before = must(scope.record(from.get(), "before")).version;
    for (int i = 0; i < kMany; ++i) write(from.get(), std::format("d/new{}", i), "comes");
    const auto after = must(scope.record(from.get(), "after")).version;
    // With the first that comes the directory is another's: the others were to go there as well.
    for (int round = 0; round < 5; ++round) {
        const auto at = std::format("in/{}", round);
        write(two.all.get(), at + "/d/file", kInside);
        make_link(two.all.get(), at + "/way", "../../out");
        const auto to = open(two.all.get(), at);
        const Swapping other {to.get(), "d", "way", [&] { return there(to.get(), "d/new0"); }};
        static_cast<void>(scope.write_back(after, to.get(), before));
    }
    two.nothing_happened_outside();
}};

E2E Xfs__WhoeverPutsALinkInTheWayHasNothingRemovedThere{"Xfs.WhoeverPutsALinkInTheWayHasNothingRemovedThere", tag{"names"}, clause{"XFS-NO-WAY-OUT"}, [] {
    const Two two;
    if (!two.links()) return;
    // Enough that it takes a while.
    constexpr int kThere = 1000;
    for (int i = 0; i < kThere; ++i) write(two.out.get(), std::format("f{}", i), kOutside);
    const auto was = shape(two.out.get());
    // With the first that goes the directory is another's.
    for (int round = 0; round < 5; ++round) {
        const auto at = std::format("in/{}", round);
        for (int i = 0; i < kThere; ++i) write(two.all.get(), std::format("{}/d/f{}", at, i), kInside);
        make_link(two.all.get(), at + "/a", "../../out");    // which goes after `d`
        const auto to = open(two.all.get(), at), beneath = open(to.get(), "d");
        const Swapping other {to.get(), "d", "a", [&] { return !there(beneath.get(), "f1") || !there(beneath.get(), "f999"); }};
        static_cast<void>(xfs::remove_all(two.all.get(), at));
    }
    const auto now = shape(two.out.get());
    expect(now == was) << now.size() << " of " << was.size();
}};
