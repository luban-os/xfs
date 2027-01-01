// luban.xfs: a directory recorded, a branch of it worked in, and what changed -- every way of deriving
// runs this same set.
import std;
import luban.xfs;
import luban.xfs.optional;
import luban.xfs.test.support;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
using namespace support;
namespace xfs = luban::xfs;
using xfs::Way, xfs::Hidden, xfs::Rules;

namespace {

Lines said(const std::vector<xfs::Change>& changes) {
    Lines out;
    for (const auto& c : changes) out.push_back(std::format("{} {}", xfs::name_of(c.what), c.path));
    return out;
}

Lines said(const std::vector<xfs::Refused>& refused) {
    Lines out;
    for (const auto& r : refused) out.push_back(std::format("{} {}", xfs::name_of(r.why), r.path));
    return out;
}

// A store and a project directory of the case's own.
struct World {
    Dir store_at = scratch("store");
    Dir project  = scratch("project");
    xfs::Store     store    = must(xfs::Store::open(store_at.get()));

    xfs::Scope scope(const Rules& rules = {}) { return must(store.scope("project", rules)); }
    void reopen() {
        store = xfs::Store{};
        store = must(xfs::Store::open(store_at.get()));
    }
};

// Whether a branch is made apart here, found by asking for one.
bool keeps_apart() {
    static const bool found = [] {
        World w;
        write(w.project.get(), "a", "a");
        auto scope = w.scope();
        const auto version = must(scope.record(w.project.get(), "probe")).version;
        return must(scope.derive(version, "probe", {}, std::nullopt, Way::apart)).way() == Way::apart;
    }();
    return found;
}

std::vector<Way> ways() { return keeps_apart() ? std::vector{Way::copy, Way::apart} : std::vector{Way::copy}; }

void fill(kal_dir at) {
    write(at, "README", "hello\n");
    write(at, "src/a.cpp", "int a;\n");
    write(at, "src/b.cpp", "int b;\n");
    write(at, "tests/t.cpp", "test\n");
    write(at, ".env", "KEY=secret\n");
    write(at, "secrets/key", "k\n");
    write(at, "cache/big", "cached\n");
    set_time(at, "src/a.cpp", 1'000'000'000'000'000'000);
}

}  // namespace

E2E Xfs__ABranchLooksAsTheDirectoryDid{"Xfs.ABranchLooksAsTheDirectoryDid", tag{"derive"}, clause{"XFS-DERIVE"}, [] {
    for (const auto way : ways()) {
        World w;
        fill(w.project.get());
        make_dirs(w.project.get(), "empty");
        if (can_link(w.project.get())) make_link(w.project.get(), "link", "src/a.cpp");
        if (volume_has(w.project.get(), kal::fs::executable)) {
            write(w.project.get(), "run.sh", "true\n");
            set_executable(w.project.get(), "run.sh");
        }
        auto scope = w.scope();
        const auto version = must(scope.record(w.project.get(), "first")).version;
        auto work = must(scope.derive(version, "agent", {}, std::nullopt, way));
        expect(work.way() == way);
        expect(eq(said(shape(work.directory())), said(shape(w.project.get()))));
        // A build tool decides by the time what to compile again.
        for (const auto* path : {"README", "src/a.cpp", "src/b.cpp"})
            expect(eq(node(work.directory(), path).modified, node(w.project.get(), path).modified))
                << path;
        expect(must(work.changes()).changes.empty());
        const auto committed = must(work.commit("nothing"));
        expect(committed.version == version && committed.changes.empty());
        expect(must(scope.head("agent")) == std::optional{version});
    }
}};

E2E Xfs__WhatChangedIsListedAndCommitted{"Xfs.WhatChangedIsListedAndCommitted", tag{"derive"}, clause{"XFS-CHANGES"}, [] {
    for (const auto way : ways()) {
        World w;
        fill(w.project.get());
        auto scope = w.scope();
        const auto version = must(scope.record(w.project.get(), "first")).version;
        const auto before = shape(w.project.get());
        auto work = must(scope.derive(version, "agent", {}, std::nullopt, way));
        const auto at = work.directory();
        write(at, "src/a.cpp", "int a = 1;\n");
        write(at, "src/new.cpp", "new\n");
        remove(at, "src/b.cpp");
        remove(at, "tests");
        write(at, "tests", "a file now\n");
        set_time(at, "README", 123'000'000'000);
        const Lines expected {"attributes README", "changed src/a.cpp", "removed src/b.cpp", "added src/new.cpp",
                              "replaced tests", "removed tests/t.cpp"};
        expect(said(must(work.changes()).changes) == expected);
        // Asking changes nothing.
        expect(said(must(work.changes()).changes) == expected);
        const auto committed = must(work.commit("run 1"));
        expect(said(committed.changes) == expected);
        expect(committed.version.parents == std::vector{version.id} && committed.version.label == "run 1");
        expect(said(must(scope.compare(version, committed.version))) == expected);
        expect(must(scope.head("agent")) == std::optional{committed.version});
        expect(must(work.changes()).changes.empty());
        // What was committed is a change since the version before it, with what was not.
        expect(said(must(work.changes(version)).changes) == expected);
        write(at, "src/new.cpp", "newer\n");
        write(at, "later", "l\n");
        expect(said(must(work.changes()).changes) == Lines{"added later", "changed src/new.cpp"});
        expect(eq(must(work.changes(version)).changes.size(), expected.size() + 1));
        // The directory it was recorded from is as it was.
        expect(eq(said(shape(w.project.get())), said(before)));
    }
}};

E2E Xfs__HiddenNamesAreNotThereAndNotRemoved{"Xfs.HiddenNamesAreNotThereAndNotRemoved", tag{"derive"},
                                             clause{"XFS-DERIVE-HIDDEN"}, [] {
    for (const auto way : ways()) {
        World w;
        fill(w.project.get());
        auto scope = w.scope();
        const auto version = must(scope.record(w.project.get(), "first")).version;
        auto work = must(scope.derive(version, "agent", Hidden{{".env", "secrets"}, {"tests"}, {}}, std::nullopt, way));
        const auto at = work.directory();
        expect(!there(at, ".env") && !there(at, "secrets") && there(at, "tests/t.cpp"));
        expect(must(work.changes()).changes.empty() && must(work.changes()).refused.empty());

        // Made under hidden names, and written where only reading is meant.
        write(at, ".env", "mine\n");
        write(at, "secrets/other", "x\n");
        write(at, "tests/t.cpp", "weakened\n");
        write(at, "tests/extra.cpp", "extra\n");
        write(at, "src/a.cpp", "changed\n");
        const auto changes = must(work.changes());
        expect(said(changes.changes) == Lines{"changed src/a.cpp"});
        expect(said(changes.refused) == Lines{"hidden .env", "hidden secrets", "read-only tests/extra.cpp",
                                              "read-only tests/t.cpp"});
        const auto committed = must(work.commit("run"));
        expect(said(must(scope.compare(version, committed.version))) == Lines{"changed src/a.cpp"});
        // What was left out stays where the program put it.
        expect(eq(read(at, "tests/t.cpp"), std::string{"weakened\n"}) && eq(read(at, ".env"), std::string{"mine\n"}));

        // Seen only what is listed.
        auto narrow = must(scope.derive(version, "narrow", Hidden{{}, {}, {"src/a.cpp", "tests"}}, std::nullopt, way));
        expect(eq(said(shape(narrow.directory())), std::string{"src = d\nsrc/a.cpp = f int a;\n\ntests = d\ntests/t.cpp = f test\n\n"}));
        expect(must(narrow.changes()).changes.empty());
        write(narrow.directory(), "other", "x");
        expect(said(must(narrow.changes()).refused) == Lines{"hidden other"});
        expect(must(narrow.changes()).changes.empty());

        // A directory that goes keeps what was not shown in it.
        write(w.project.get(), "mixed/kept", "k");
        write(w.project.get(), "mixed/shown", "s");
        const auto second = must(scope.record(w.project.get(), "second")).version;
        auto gone = must(scope.derive(second, "gone", Hidden{{"mixed/kept"}, {}, {}}, std::nullopt, way));
        remove(gone.directory(), "mixed");
        write(gone.directory(), "mixed", "now a file");
        const auto taken = must(gone.changes());
        expect(said(taken.changes) == Lines{"removed mixed/shown"});
        expect(said(taken.refused) == Lines{"hidden mixed"});
    }
}};

E2E Xfs__CarriedNamesAreInTheBranchAndNotInTheHistory{"Xfs.CarriedNamesAreInTheBranchAndNotInTheHistory", tag{"derive"},
                                                      clause{"XFS-RECORD-RULES"}, [] {
    for (const auto way : ways()) {
        World w;
        fill(w.project.get());
        const Rules rules {{"cache"}, {".env", "secrets"}, {}, 0};
        auto scope = w.scope(rules);
        const auto version = must(scope.record(w.project.get(), "first")).version;
        expect(!scope.derive(version, "none", {}, std::nullopt, way).has_value()) << "there is nothing to carry from";
        auto work = must(scope.derive(version, "agent", {}, w.project.get(), way));
        const auto at = work.directory();
        expect(there(at, ".env") && eq(read(at, "secrets/key"), std::string{"k\n"}) && !there(at, "cache"));
        expect(must(work.changes()).changes.empty() && must(work.changes()).refused.empty());
        write(at, ".env", "KEY=other\n");
        write(at, "secrets/new", "n");
        write(at, "cache/x", "x");
        write(at, "src/a.cpp", "changed\n");
        const auto committed = must(work.commit("run"));
        expect(said(committed.changes) == Lines{"changed src/a.cpp"});
        expect(said(committed.refused) == Lines{"carried .env", "carried secrets/new"});
        // No secret reached the store, not even the changed one.
        for (const auto* secret : {"KEY=secret\n", "KEY=other\n", "k\n", "n"}) {
            const auto source = scope.content(xfs::ContentId::of(secret));
            expect(!source.has_value()) << secret;
        }
        expect(said(must(work.changes()).refused) == said(committed.refused));
        // Opened again, what was carried is still told from what was changed.
        work = xfs::WorkingDirectory{};
        scope = xfs::Scope{};
        w.reopen();
        scope = w.scope(rules);
        auto again = must(scope.working("agent"));
        expect(said(must(again.changes()).refused) == said(committed.refused));
        expect(must(again.changes()).changes.empty());
    }
}};

E2E Xfs__AWorkingDirectorySurvivesAnEnd{"Xfs.AWorkingDirectorySurvivesAnEnd", tag{"derive"}, clause{"XFS-WORK-SURVIVES"}, [] {
    for (const auto way : ways()) {
        World w;
        fill(w.project.get());
        const Hidden hidden {{".env"}, {"tests"}, {}};
        xfs::Version version;
        {
            auto scope = w.scope();
            version = must(scope.record(w.project.get(), "first")).version;
            auto work = must(scope.derive(version, "agent", hidden, std::nullopt, way));
            write(work.directory(), "src/a.cpp", "half way\n");
            write(work.directory(), ".env", "mine");
            const auto second = scope.working("agent");
            expect(!second.has_value() && second.error().cause == xfs::Cause::busy) << "a branch is open once";
            expect(!scope.drop("agent").has_value());
        }
        w.reopen();
        auto scope = w.scope();
        const auto again = scope.derive(version, "agent", hidden, std::nullopt, way);
        expect(!again.has_value() && again.error().cause == xfs::Cause::exists);
        auto work = must(scope.working("agent"));
        expect(work.base() == version);
        expect(eq(read(work.directory(), "src/a.cpp"), std::string{"half way\n"}));
        expect(said(must(work.changes()).changes) == Lines{"changed src/a.cpp"});
        expect(said(must(work.changes()).refused) == Lines{"hidden .env"});

        // Another moved the branch: nothing is overwritten.
        write(w.project.get(), "other", "o");
        const auto elsewhere = must(scope.record(w.project.get(), "second")).version;
        must(scope.move("agent", version, elsewhere));
        const auto refused = work.commit("late");
        expect(!refused.has_value() && refused.error().cause == xfs::Cause::moved);
        expect(must(scope.head("agent")) == std::optional{elsewhere});
        must(scope.move("agent", elsewhere, version));
        must(work.commit("now"));

        must(work.discard());
        expect(!scope.working("agent").has_value());
        const auto head = must(scope.head("agent"));
        expect(head.has_value() && head->label == "now") << "the branch keeps its versions";
        must(scope.drop("agent"));
        expect(!must(scope.head("agent")).has_value() && must(scope.branches()).empty());
    }
}};

// A language closes its cache of what it fetched, and what is closed stood in the way of its branch's end for ever.
E2E Xfs__WhatAProgramClosedGoesWithItsBranch{"Xfs.WhatAProgramClosedGoesWithItsBranch", tag{"derive"}, clause{"XFS-DERIVE"}, [] {
    const auto writable = xfs::optional::set_writable();
    const auto closed = [&](kal_dir in, std::string_view name) { return writable != nullptr && writable(in, name.data(), name.size(), 0) == kal_ok; };
    for (const auto way : ways()) {
        World w;
        write(w.project.get(), "a", "a");
        auto scope = w.scope();
        const auto version = must(scope.record(w.project.get(), "first")).version;
        auto work = must(scope.derive(version, "agent", {}, std::nullopt, way));
        write(work.directory(), "cache/module/file", "fetched");
        write(work.directory(), "cache/module/beneath/file", "fetched");
        write(work.directory(), "cache/list", "one");
        for (const auto* name : {"cache/module/beneath/file", "cache/module/beneath", "cache/module", "cache"})
            if (!closed(work.directory(), name)) skip("this system has no way to say who may write (openkal 0.27.6)");
        const auto changes = said(must(work.commit("run")).changes);
        expect(std::ranges::contains(changes, "added cache/module/beneath/file") && eq(changes.size(), 6u)) << "with the three directories";
        must(work.discard());
        expect(must(w.store.usage()).working.empty()) << "nothing of it is left";
        must(scope.drop("agent"));
    }
}};

E2E Xfs__NamesAreAnyBytesAndDirectoriesAnyDepth{"Xfs.NamesAreAnyBytesAndDirectoriesAnyDepth", tag{"derive"},
                                                clause{"XFS-NAMES"}, [] {
    World w;
    // Deeper than one name openkal takes, so it is opened a piece at a time.
    std::string deep = "d";
    while (deep.size() < 5000) deep += "/" + std::string(90, 'n');
    write(w.project.get(), deep + "/leaf", "deep\n");
    write(w.project.get(), "space and 'quote'", "q");
    write(w.project.get(), "名字/ü", "u");
    // A line break and bytes that are not UTF-8, where the volume takes them.
    const bool broken = try_write(w.project.get(), "line\nend", "n");
    write(w.project.get(), "Case", "upper");
    if (volume_has(w.project.get(), kal::fs::case_sensitive)) write(w.project.get(), "case", "lower");
    const bool raw = try_write(w.project.get(), "raw-\xff\xfe", "raw");
    auto scope = must(w.store.scope("A Scope/with?odd*bytes"));
    const auto version = must(scope.record(w.project.get(), std::string{"label\n\0x", 8})).version;
    expect(eq(must(scope.version(version.id)).label.size(), std::size_t{8}));
    auto work = must(scope.derive(version, "Branch/One"));
    auto other = must(scope.derive(version, "branch/one"));
    expect(must(scope.branches()) == Lines{"Branch/One", "branch/one"});
    expect(eq(read(work.directory(), deep + "/leaf"), std::string{"deep\n"}));
    if (broken) expect(eq(read(work.directory(), "line\nend"), std::string{"n"}));
    if (raw) expect(eq(read(work.directory(), "raw-\xff\xfe"), std::string{"raw"}));
    expect(must(work.changes()).changes.empty());
    write(work.directory(), deep + "/leaf", "changed\n");
    expect(said(must(work.commit("x")).changes) == Lines{"changed " + deep + "/leaf"});
    must(work.discard());
}};

// Random work in a branch against a plain map of what should be there. XFS_RANDOM_SEEDS=<first>-<last>: how much of it.
E2E Xfs__RandomWorkIsFoundAndKept{"Xfs.RandomWorkIsFoundAndKept", tag{"derive"}, clause{"XFS-CHANGES"}, [] {
    unsigned from = 1, to = 3;
    if (const char* said = std::getenv("XFS_RANDOM_SEEDS")) {
        char* rest = nullptr;
        from = static_cast<unsigned>(std::strtoul(said, &rest, 10));
        to   = *rest == '-' ? static_cast<unsigned>(std::strtoul(rest + 1, nullptr, 10)) : from;
    }
    for (const auto way : ways()) {
        for (unsigned seed = from; seed <= to; ++seed) {
            std::mt19937 random {seed};
            const auto below = [&](unsigned n) { return random() % n; };
            World w;
            auto scope = w.scope();
            const std::array<const char*, 4> names {"a", "b", "c.d", "e"};
            const auto some_path = [&] {
                std::string path = names[below(4)];
                for (unsigned depth = below(3); depth > 0; --depth) path += std::string{"/"} + names[below(4)];
                return path;
            };
            // One random thing done to a directory.
            const auto act = [&](kal_dir at) {
                const auto path = some_path();
                for (auto end = path.find('/'); end != path.npos; end = path.find('/', end + 1))
                    if (const auto parent = path.substr(0, end); there(at, parent) && !is_directory(at, parent))
                        remove(at, parent);
                switch (below(5)) {
                    case 4:
                        // Where a system moves no directory there, nothing is moved.
                        if (const auto to = some_path(); there(at, path) && !there(at, to) && (!to.contains('/') || is_directory(at, to.substr(0, to.rfind('/')))) && !to.starts_with(path + "/"))
                            static_cast<void>(kal_fs_rename(at, path.data(), path.size(), at, to.data(), to.size()));
                        break;
                    case 0: remove(at, path); break;
                    case 1: remove(at, path); make_dirs(at, path); break;
                    default:
                        if (is_directory(at, path)) remove(at, path);
                        write(at, path, std::format("{}", below(1000)));
                }
            };
            for (int i = 0; i < 20; ++i) act(w.project.get());
            auto version = must(scope.record(w.project.get(), "first")).version;
            auto work = must(scope.derive(version, "agent", {}, std::nullopt, way));
            for (int round = 0; round < 12; ++round) {
                const auto before = shape(work.directory());
                for (unsigned i = 0, n = 1 + below(6); i < n; ++i) act(work.directory());
                const auto after = shape(work.directory());
                std::set<std::string> differ;
                for (const auto& [path, what] : before)
                    if (!after.contains(path) || after.at(path) != what) differ.insert(path);
                for (const auto& [path, what] : after)
                    if (!before.contains(path)) differ.insert(path);
                // A file rewritten with the same bytes differs in its time alone, and is listed.
                std::set<std::string> listed, content;
                const auto changes = must(work.changes()).changes;
                for (const auto& change : changes) {
                    listed.insert(change.path);
                    if (change.what != xfs::What::attributes) content.insert(change.path);
                }
                expect(fatal(content == differ)) << "seed " << seed << " round " << round << "\n" << said(before) << "--\n"
                                                 << said(after);
                const auto committed = must(work.commit("round"));
                // The version, laid out again, is the directory.
                auto check = must(scope.derive(committed.version, "check"));
                expect(fatal(shape(check.directory()) == after)) << "seed " << seed << " round " << round;
                must(check.discard());
                must(scope.drop("check"));
                // And recording the directory gives the same tree.
                expect(fatal(must(scope.record(work.directory(), "again")).version.tree == committed.version.tree))
                    << "seed " << seed << " round " << round;
            }
        }
    }
}};

// Giving a file the right to execute changes neither its size nor its time.
E2E Xfs__ARightGivenIsAChange{"Xfs.ARightGivenIsAChange", tag{"derive"}, clause{"XFS-CHANGES"}, [] {
    World w;
    if (!volume_has(w.project.get(), kal::fs::executable)) skip("this volume records no right to execute");
    fill(w.project.get());
    auto scope = w.scope();
    const auto version = must(scope.record(w.project.get(), "first")).version;
    for (const auto way : ways()) {
        auto work = must(scope.derive(version, way == Way::copy ? "copied" : "apart", {}, std::nullopt, way));
        set_executable(work.directory(), "src/a.cpp");
        expect(said(must(work.changes()).changes) == Lines{"attributes src/a.cpp"});
    }
}};

// Others work in the directory carried names are copied from, `git gc` that packs what lay in directories: what goes meanwhile
// is not there, and the branch is made.
E2E Xfs__WhatGoesWhileItIsCarriedIsNotThere{"Xfs.WhatGoesWhileItIsCarriedIsNotThere", tag{"derive"}, clause{"XFS-RECORD-RULES"}, [] {
    World w;
    write(w.project.get(), "file", "original");
    write(w.project.get(), ".env", "KEY=secret\n");
    auto scope = w.scope({{}, {".env"}, {}, 0});
    const auto version = must(scope.record(w.project.get(), "first")).version;
    std::jthread other{[&](const std::stop_token& enough) {
        while (!enough.stop_requested())
            for (int i = 0; i < 64; ++i) {
                const auto at = std::format("many/{}", i);
                static_cast<void>(xfs::make_directories(w.project.get(), at));
                static_cast<void>(xfs::write_text(w.project.get(), at + "/.env", "x", false));
                static_cast<void>(xfs::remove_all(w.project.get(), std::format("many/{}", (i + 32) % 64)));
            }
    }};
    int made = 0;
    for (const auto until = std::chrono::steady_clock::now() + std::chrono::seconds{1}; std::chrono::steady_clock::now() < until; ++made) {
        const auto name = std::format("b{}", made);
        const auto work = scope.derive(version, name, {}, w.project.get(), Way::copy);
        expect(fatal(work.has_value())) << made << ": " << (work ? "" : work.error().what);
        expect(there(work->directory(), ".env") && there(work->directory(), "file"));
    }
    expect(gt(made, 2));
}};

// A carried file takes the place of what the version holds under that name, all of it.
E2E Xfs__ACarriedFileReplacesAllOfWhatWasRecorded{"Xfs.ACarriedFileReplacesAllOfWhatWasRecorded", tag{"derive"},
                                                  clause{"XFS-RECORD-RULES"}, [] {
    for (const auto way : ways()) {
        World w;
        write(w.project.get(), ".env", "a long line that was recorded before the rules carried it\n");
        const auto version = must(w.scope().record(w.project.get(), "first")).version;
        write(w.project.get(), ".env", "short\n");
        auto carrying = w.scope({{}, {".env"}, {}, 0});
        auto work = must(carrying.derive(version, "agent", {}, w.project.get(), way));
        expect(eq(read(work.directory(), ".env"), std::string{"short\n"}));
    }
}};

E2E Xfs__AFormerTimeGivenBackInABranchHidesNothing{"Xfs.AFormerTimeGivenBackInABranchHidesNothing", tag{"derive"},
                                                   clause{"XFS-CHANGE-TIME"}, [] {
    for (const auto way : ways()) {
        World w;
        fill(w.project.get());
        if (changed(w.project.get(), "src/a.cpp") == 0) skip("this volume tells no time of a change");
        const auto beside = scratch("beside");
        auto scope = w.scope();
        const auto version = must(scope.record(w.project.get(), "first")).version;
        auto work = must(scope.derive(version, "agent", {}, std::nullopt, way));
        await_change_time(work.directory(), "src/a.cpp", beside.get());
        write(work.directory(), "src/a.cpp", "int z;\n");
        set_time(work.directory(), "src/a.cpp", 1'000'000'000'000'000'000);
        expect(said(must(work.changes()).changes) == Lines{"changed src/a.cpp"});
    }
}};

// Unasked, a branch is a directory like any other, unless copying it would keep somebody waiting.
E2E Xfs__AVersionIsCopiedUnlessItIsLarge{"Xfs.AVersionIsCopiedUnlessItIsLarge", tag{"derive"}, clause{"XFS-DERIVE"}, [] {
    World w;
    fill(w.project.get());
    auto scope = w.scope();
    const auto small = must(scope.record(w.project.get(), "small")).version;
    auto work = must(scope.derive(small, "small"));
    expect(work.way() == Way::copy);
    expect(kal_fs_rename(work.directory(), "src", 3, work.directory(), "lib", 3) == kal_ok);
    expect(said(must(work.changes()).changes)
           == Lines{"added lib", "added lib/a.cpp", "added lib/b.cpp", "removed src", "removed src/a.cpp", "removed src/b.cpp"});
    if (!keeps_apart()) skip("changes are not kept apart here: every branch is a copy");
    for (std::size_t i = 0; i <= xfs::kCopiedFiles; ++i) {
        if (i % 100 == 0) make_dirs(w.project.get(), std::format("many/{}", i / 100));
        write(w.project.get(), std::format("many/{}/{}", i / 100, i), "");
    }
    const auto large = must(scope.record(w.project.get(), "large")).version;
    expect(must(scope.derive(large, "large")).way() == Way::apart);
    // Nothing is copied for it, so nothing is copied beforehand.
    expect(must(scope.prepare(small)) && !must(scope.prepare(large)));
    expect(must(scope.derive(large, "copied", {}, std::nullopt, Way::copy)).way() == Way::copy);
}};

// Nothing is written for a branch until something is written in it.
E2E Xfs__ABranchKeptApartIsNotACopy{"Xfs.ABranchKeptApartIsNotACopy", tag{"derive"}, clause{"XFS-DERIVE-APART"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: every branch is a copy");
    World w;
    const std::string large(100 * 1024, 'x');
    write(w.project.get(), "a", large);
    write(w.project.get(), "b", large);
    write(w.project.get(), "dir/c", "c");
    write(w.project.get(), "dir/d", "d");
    auto scope = w.scope();
    const auto version = must(scope.record(w.project.get(), "first")).version;
    auto work = must(scope.derive(version, "agent", {}, std::nullopt, Way::apart));
    auto other = must(scope.derive(version, "other", {}, std::nullopt, Way::apart));
    expect(work.way() == Way::apart && other.way() == Way::apart);
    // What the environment keeps in its own directory is its own affair: no copy was made.
    expect(!there(w.store_at.get(), "work/project/agent/files") && there(w.store_at.get(), "work/project/agent/kept"));

    // Two files of the same contents are two files: the one written does not take the other with it.
    write(work.directory(), "a", "written");
    remove(work.directory(), "dir/d");
    write(work.directory(), "new", "n");
    expect(eq(read(work.directory(), "b"), large));
    expect(eq(read(other.directory(), "a"), large) && there(other.directory(), "dir/d"));
    const auto frozen = must(scope.freeze(version));
    expect(eq(said(shape(frozen.get())), said(shape(w.project.get()))));
    const Lines changed {"changed a", "removed dir/d", "added new"};
    expect(said(must(work.changes()).changes) == changed);
    expect(must(other.changes()).changes.empty());

    // While somebody still holds a directory of it, it is refused, or it is the very one they hold: there is never a
    // second beside it.
    const auto never_a_second = [&](const Dir& theirs, const std::string& at) {
        const auto again = scope.working("agent");
        if (!again) return again.error().cause == xfs::Cause::busy;
        write(again->directory(), at + "met", "m");
        const bool one = there(theirs.get(), "met");
        remove(again->directory(), at + "met");
        return one;
    };
    Dir held = open(work.directory(), "dir");
    work = xfs::WorkingDirectory{};
    expect(never_a_second(held, "dir/"));
    held = Dir{};
    work = must(scope.working("agent"));
    expect(work.way() == Way::apart && said(must(work.changes()).changes) == changed);

    // Whoever holds it can give it back: the branch is open again, and is the same for both.
    Dir whole = open(work.directory(), ".");
    work = xfs::WorkingDirectory{};
    expect(never_a_second(whole, ""));
    work = must(scope.working("agent", xfs::Directory{open(whole.get(), ".").release()}));
    write(whole.get(), "new", "seen by both");
    expect(eq(read(work.directory(), "new"), std::string{"seen by both"}) && said(must(work.changes()).changes) == changed);
    write(whole.get(), "new", "n");
    whole = Dir{};

    // What a branch reads is not collected from under it.
    static_cast<void>(must(w.store.collect()));
    expect(eq(read(other.directory(), "a"), large));
    expect(said(must(work.changes()).changes) == changed);
    const auto committed = must(work.commit("run"));
    expect(said(committed.changes) == changed);
    static_cast<void>(must(w.store.collect()));
    expect(must(work.changes()).changes.empty() && must(other.changes()).changes.empty());

    must(work.discard());
    must(other.discard());
    static_cast<void>(must(w.store.collect()));
    const auto usage = must(w.store.usage());
    expect(usage.working.empty() && usage.frozen == xfs::Amount{});
}};

namespace {

// A filter that hides each word beginning with `key-`, as a mark told by the word itself; it keeps what it
// was asked about. Files ending in `.env` are its business.
struct Hides {
    std::shared_ptr<std::set<std::string>> read = std::make_shared<std::set<std::string>>();

    static std::vector<std::pair<std::string, std::string>> words(std::string_view text) {
        std::vector<std::pair<std::string, std::string>> out;
        for (auto at = text.find("key-"); at != text.npos; at = text.find("key-", at + 4)) {
            const auto end = std::min(text.find('\n', at), text.size());
            const std::string word {text.substr(at, end - at)};
            out.emplace_back(word, std::format("<mark {}>", word.substr(4)));
        }
        return out;
    }
    static std::string replaced(std::string text, std::string_view from, std::string_view to) {
        for (auto at = text.find(from); at != text.npos; at = text.find(from, at + to.size()))
            text.replace(at, from.size(), to);
        return text;
    }
    xfs::Filter filter() const {
        return {.named = [](std::string_view path) { return path.ends_with(".env"); },
                .give = [read = read](std::string_view path, std::string_view contents) -> std::optional<std::string> {
                    read->emplace(path);
                    std::string out {contents};
                    for (const auto& [word, mark] : words(contents)) out = replaced(std::move(out), word, mark);
                    return out;
                },
                .take_back = [](std::string_view, std::string_view contents, std::string_view given, std::string_view from) {
                    std::string out {contents};
                    for (const auto& [word, mark] : words(from))
                        if (given.contains(mark)) out = replaced(std::move(out), mark, word);
                    return out;
                }};
    }
};

std::string text_of(xfs::Scope& scope, const xfs::Version& version, const std::string& path) {
    for (const auto& change : must(scope.compare(xfs::Version{}, version))) {
        if (change.path != path) continue;
        auto source = must(scope.content(change.after->content));
        std::array<std::byte, 256> piece {};
        const auto n = must(source->read(piece));
        return {reinterpret_cast<const char*>(piece.data()), n};
    }
    return "(absent)";
}

}  // namespace

E2E Xfs__ABranchIsGivenOtherContents{"Xfs.ABranchIsGivenOtherContents", tag{"derive"}, clause{"XFS-GIVEN"}, [] {
    for (const auto way : ways()) {
        World w;
        const Hides hides;
        const auto at = w.project.get();
        write(at, ".env", "A=key-one\nB=2\n");
        write(at, "sub/x.env", "no secret\n");
        write(at, "plain", "A=key-one\n");
        auto scope = must(w.store.scope("project", {}, hides.filter()));
        const auto version = must(scope.record(at, "first")).version;
        auto work = must(scope.derive(version, "agent", {}, std::nullopt, way));
        const auto in = work.directory();
        expect(eq(read(in, ".env"), std::string{"A=<mark one>\nB=2\n"}));
        expect(eq(read(in, "plain"), std::string{"A=key-one\n"})) << "a file that is not named stays";
        expect(*hides.read == std::set<std::string>{".env", "sub/x.env"}) << "no other file is read for it";
        const auto given = work.given();
        expect(eq(given.size(), std::size_t{1}) && given.front() == xfs::GivenFile{".env", xfs::ContentId::of("A=key-one\nB=2\n"), xfs::ContentId::of("A=<mark one>\nB=2\n")})
            << "and it is known which are not as their version has them, and how";

        // What was given and not touched is no change: not to look at, not to compare, not to commit.
        expect(must(work.changes()).changes.empty());
        const auto nothing = must(work.commit("nothing"));
        expect(nothing.version == version && nothing.changes.empty());

        write(in, ".env", "A=<mark one>\nB=3\n");
        write(in, "copy", "<mark one>\n");
        expect(said(must(work.changes()).changes) == Lines{"changed .env", "added copy"});
        const auto committed = must(work.commit("run"));
        expect(eq(text_of(scope, committed.version, ".env"), std::string{"A=key-one\nB=3\n"}));
        expect(eq(text_of(scope, committed.version, "copy"), std::string{"<mark one>\n"})) << "a mark elsewhere stays one";
        expect(eq(read(in, ".env"), std::string{"A=<mark one>\nB=3\n"})) << "the directory keeps what it has";
        expect(must(work.changes()).changes.empty());

        // It is opened again only with what takes back; what a collection leaves is enough for that.
        work  = xfs::WorkingDirectory{};
        scope = xfs::Scope{};
        w.reopen();
        auto bare = w.scope();
        const auto without = bare.working("agent");
        expect(!without.has_value() && without.error().cause == xfs::Cause::invalid);
        scope = must(w.store.scope("project", {}, hides.filter()));
        must(w.store.collect());
        work = must(scope.working("agent"));
        expect(must(work.changes()).changes.empty());
        expect(said(must(work.changes(version)).changes) == Lines{"changed .env", "added copy"});
        // Whatever is given from now on, what was given is taken back by what it was.
        auto now = hides.filter();
        now.named = [](std::string_view) { return false; };
        now.give  = [](std::string_view, std::string_view) { return std::nullopt; };
        work  = xfs::WorkingDirectory{};
        scope = must(w.store.scope("project", {}, now));
        work  = must(scope.working("agent"));
        expect(must(work.changes()).changes.empty() && said(must(work.changes(version)).changes) == Lines{"changed .env", "added copy"});
        scope = must(w.store.scope("project", {}, hides.filter()));
        // A file taken away and put back as it was given is still the one it was.
        remove(work.directory(), ".env");
        write(work.directory(), ".env", "A=<mark one>\nB=3\n");
        expect(must(work.changes()).changes.empty());
        // A version to be read is as a branch of it begins.
        const auto frozen = must(scope.freeze(version));
        expect(eq(read(frozen.get(), ".env"), std::string{"A=<mark one>\nB=2\n"}));
    }
}};

E2E Xfs__AVersionWrittenIntoABranchIsGivenThere{"Xfs.AVersionWrittenIntoABranchIsGivenThere", tag{"write-back"},
                                               clause{"XFS-GIVEN"}, [] {
    for (const auto way : ways()) {
        World w;
        const Hides hides;
        const auto at = w.project.get();
        write(at, ".env", "A=key-one\n");
        auto scope = must(w.store.scope("project", {}, hides.filter()));
        const auto version = must(scope.record(at, "first")).version;
        auto work = must(scope.derive(version, "agent", {}, std::nullopt, way));
        const auto in = work.directory();

        write(at, ".env", "A=key-two\n");
        write(at, "new.env", "N=key-new\n");
        const auto next = must(scope.record(at, "next")).version;
        must(scope.write_back(next, work, version));
        expect(eq(read(in, ".env"), std::string{"A=<mark two>\n"}));
        expect(eq(read(in, "new.env"), std::string{"N=<mark new>\n"}));
        expect(must(work.changes(next)).changes.empty());

        // All that was given stays known, the last at the end; what the file holds as it was given is that again.
        const auto pair = [](const char* path, std::string_view from, std::string_view as) {
            return xfs::GivenFile{path, xfs::ContentId::of(from), xfs::ContentId::of(as)};
        };
        std::vector<xfs::GivenFile> all {pair(".env", "A=key-one\n", "A=<mark one>\n"), pair(".env", "A=key-two\n", "A=<mark two>\n"),
                                         pair("new.env", "N=key-new\n", "N=<mark new>\n")};
        expect(work.given() == all);
        write(in, ".env", "A=<mark one>\n");
        expect(must(work.changes(version)).changes.size() == 1u && said(must(work.changes(version)).changes) == Lines{"added new.env"});
        write(in, ".env", "A=<mark two>\n");
        work = xfs::WorkingDirectory{};
        must(w.store.collect());
        work = must(scope.working("agent"));
        expect(work.given() == all) << "after it was closed, and with what nobody else holds collected";
        for (const auto& one : work.given()) expect(scope.content(one.from).has_value() && scope.content(one.as).has_value());

        // What the branch changed itself is not written over.
        write(work.directory(), ".env", "A=<mark two>\nMINE=1\n");
        write(at, ".env", "A=key-three\n");
        const auto last = must(scope.record(at, "last")).version;
        const auto refused = scope.write_back(last, work, next);
        expect(!refused.has_value() && refused.error().cause == xfs::Cause::moved);
        expect(eq(read(work.directory(), ".env"), std::string{"A=<mark two>\nMINE=1\n"}));
        expect(said(must(work.changes(next)).changes) == Lines{"changed .env"});
        expect(work.given() == all) << "nothing came";
    }
}};

// A file that is given nothing any more is as its version has it, and what it was given before stays known.
E2E Xfs__WhatWasGivenOnceIsKnown{"Xfs.WhatWasGivenOnceIsKnown", tag{"write-back"}, clause{"XFS-GIVEN"}, [] {
    World w;
    const Hides hides;
    const auto at = w.project.get();
    write(at, ".env", "A=key-one\nB=2\n");
    auto scope = must(w.store.scope("project", {}, hides.filter()));
    const auto version = must(scope.record(at, "first")).version;
    auto work = must(scope.derive(version, "agent", {}));
    write(at, ".env", "B=2\n");
    const auto next = must(scope.record(at, "next")).version;
    must(scope.write_back(next, work, version));
    expect(eq(read(work.directory(), ".env"), std::string{"B=2\n"}) && must(work.changes(next)).changes.empty());
    const auto given = work.given();
    expect(fatal(eq(given.size(), 2uz)));
    expect(given[0] == xfs::GivenFile{".env", xfs::ContentId::of("A=key-one\nB=2\n"), xfs::ContentId::of("A=<mark one>\nB=2\n")});
    expect(given[1] == xfs::GivenFile{".env", xfs::ContentId::of("B=2\n"), xfs::ContentId::of("B=2\n")});
    write(work.directory(), ".env", "B=3\n");
    expect(eq(text_of(scope, must(work.commit("run")).version, ".env"), std::string{"B=3\n"}));
}};

// A branch in which one file changed: listing and recording it make again only the directories on the way to it.
E2E Xfs__WhatABranchChangedCostsWhatItChanged{"Xfs.WhatABranchChangedCostsWhatItChanged", tag{"derive"},
                                              clause{"XFS-RECORD-UNCHANGED"}, clause{"XFS-CHANGES"}, [] {
    for (const auto way : ways()) {
        World w;
        for (int i = 0; i < 40; ++i) write(w.project.get(), std::format("d{}/e{}/f{:02}", i % 4, i % 2, i), "x");
        auto scope = w.scope();
        const auto version = must(scope.record(w.project.get(), "first")).version;
        auto work = must(scope.derive(version, "agent", {}, std::nullopt, way));
        auto before = w.store.work();
        expect(must(work.changes()).changes.empty());
        expect(must(work.commit("nothing")).changes.empty());
        expect(eq(w.store.work().trees, before.trees));
        write(work.directory(), "d1/e1/f01", "changed");
        before = w.store.work();
        const auto first = must(work.commit("one"));
        expect(said(first.changes) == Lines{"changed d1/e1/f01"});
        expect(eq(w.store.work().trees - before.trees, std::uint64_t{3}));
        // And again from what was just recorded.
        remove(work.directory(), "d2/e0");
        write(work.directory(), "d3/e1/g", "new");
        before = w.store.work();
        const auto second = must(work.commit("two"));
        expect(eq(w.store.work().trees - before.trees, std::uint64_t{4}));
        const Dir anew = scratch("anew");
        auto other = must(xfs::Store::open(anew.get()));
        expect(must(must(other.scope("p")).record(work.directory(), "r")).version.tree == second.version.tree);
    }
}};
