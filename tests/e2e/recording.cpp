// luban.xfs: a directory recorded, also while it is being changed; what is not recorded is said.
import std;
import luban.xfs;
import luban.xfs.test.support;
import openkal.time;
import mcpplibs.os.fs;
import mcpplibs.os.process;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
using namespace support;
namespace xfs = luban::xfs;

namespace {

Lines paths(const xfs::Listing& listing) { return listing | std::views::keys | std::ranges::to<Lines>(); }

}  // namespace

E2E Xfs__ARecordIsTheDirectory{"Xfs.ARecordIsTheDirectory", tag{"record"}, clause{"XFS-RECORD"}, [] {
    const Dir project = scratch("project");
    write(project.get(), "a", "a");
    write(project.get(), "d/b", "bb");
    make_dirs(project.get(), "d/empty");
    set_time(project.get(), "a", 123'000'000'000);
    // Only what was last changed a while ago is remembered by its times.
    const Dir beside = scratch("beside");
    await_change_time(project.get(), "a", beside.get());
    xfs::History history {xfs::memory_storage()};
    const auto first = must(xfs::snapshot(history, project.get(), xfs::everything(), {}));
    expect(paths(first.listing) == Lines{"a", "d", "d/b", "d/empty"});
    expect(first.listing.at("a") == xfs::file_entry(xfs::ContentId::of("a"), 1, 123'000'000'000, false));
    expect(first.notes.empty());
    // What did not change is not read again: the cache says what it is.
    auto told = first.cache;
    expect(fatal(told.contains("a")));
    told["a"].content = xfs::ContentId::of("not read");
    told["a"].size    = 1;
    const auto second = must(xfs::snapshot(history, project.get(), xfs::everything(), told, {.keep = false, .passes = 1}));
    expect(second.listing.at("a").content == xfs::ContentId::of("not read"));
    expect(xfs::decode_cache(xfs::encode_cache(first.cache)) == first.cache);
    expect(xfs::decode_cache("3 nonsense").empty());
}};

// Rewritten to the same length and given the time it had: only the volume's own time of a change tells.
E2E Xfs__AFileGivenItsFormerTimeIsReadAgain{"Xfs.AFileGivenItsFormerTimeIsReadAgain", tag{"record"},
                                            clause{"XFS-CHANGE-TIME"}, [] {
    const Dir project = scratch("project"), store = scratch("store"), beside = scratch("beside");
    write(project.get(), "a", "one");
    if (changed(project.get(), "a") == 0) skip("this volume tells no time of a change");
    set_time(project.get(), "a", 1'000'000'000'000'000'000);
    auto opened = must(xfs::Store::open(store.get()));
    auto scope = must(opened.scope("p"));
    // Long enough after the last change for the record to remember the file by its times.
    await_change_time(project.get(), "a", beside.get());
    const auto first = must(scope.record(project.get(), "first")).version;
    write(project.get(), "a", "two");
    set_time(project.get(), "a", 1'000'000'000'000'000'000);
    const auto second = must(scope.record(project.get(), "second")).version;
    expect(second.tree != first.tree);
    expect(eq(said(shape(must(scope.freeze(second)).get())), std::string{"a = f two\n"}));
}};

// The directory is changed between the copying and the second look: the version is of after.
E2E Xfs__WhatChangesWhileItIsReadIsReadAgain{"Xfs.WhatChangesWhileItIsReadIsReadAgain", tag{"record"},
                                             clause{"XFS-RECORD"}, [] {
    const Dir project = scratch("project");
    for (int i = 0; i < 30; ++i) write(project.get(), std::format("f{:02}", i), "old");
    write(project.get(), "goes", "soon");
    xfs::History history {xfs::memory_storage()};
    int times = 0;
    const auto between = [&] {
        if (++times > 1) return;
        write(project.get(), "f07", "new!!");
        write(project.get(), "comes", "late");
        remove(project.get(), "goes");
    };
    const auto taken = must(xfs::snapshot(history, project.get(), xfs::everything(), {}, {.between = between}));
    expect(ge(times, 2));
    expect(!taken.listing.contains("goes") && taken.listing.contains("comes"));
    expect(taken.listing.at("f07").content == xfs::ContentId::of("new!!"));
    for (const auto& [path, entry] : taken.listing) static_cast<void>(must(history.content_bytes(entry.content)));

    // It never holds still: it says so and makes nothing.
    int n = 0;
    const auto restless = xfs::snapshot(history, project.get(), xfs::everything(), {},
                                        {.passes = 4, .between = [&] { write(project.get(), "f01", std::string(++n, 'x')); }});
    expect(!restless.has_value() && restless.error().cause == xfs::Cause::changing);
    expect(eq(n, 4));
}};

// What the directory was when it was last recorded, it was at one moment: a second look would tell nothing more.
E2E Xfs__AnUnchangedDirectoryIsLookedAtOnce{"Xfs.AnUnchangedDirectoryIsLookedAtOnce", tag{"record"},
                                            clause{"XFS-RECORD"}, [] {
    const Dir project = scratch("project");
    write(project.get(), "a", "one");
    make_dirs(project.get(), "empty");
    xfs::History history {xfs::memory_storage()};
    int looks = 0;
    const auto count = [&] { ++looks; };
    const auto first = must(xfs::snapshot(history, project.get(), xfs::everything(), {},
                                          {.known = [](const auto&) { return false; }, .between = count}));
    expect(eq(looks, 1));
    looks = 0;
    const auto known = [&](const xfs::Listing& listing) { return listing == first.listing; };
    const auto taken = xfs::snapshot(history, project.get(), xfs::everything(), first.cache,
                                     {.known = known, .between = [&] {
                                         ++looks;
                                         write(project.get(), "b", "after the look");
                                     }});
    expect(must(taken).listing == first.listing);
    expect(eq(looks, 1));
    // It differs now: it is looked at until it holds still.
    expect(must(xfs::snapshot(history, project.get(), xfs::everything(), first.cache, {.known = known})).listing.contains("b"));
}};

// Written by another task all the while, with the same length and in quick succession.
E2E Xfs__ARecordOfADirectoryInUseIsOfOneMoment{"Xfs.ARecordOfADirectoryInUseIsOfOneMoment", tag{"record"},
                                               clause{"XFS-RECORD"}, [] {
    const Dir project = scratch("project");
    // The writer keeps two files equal: it writes one, then the other, then rests.
    write(project.get(), "left", "000000");
    write(project.get(), "right", "000000");
    for (int i = 0; i < 200; ++i) write(project.get(), std::format("pad/{}", i), "p");
    Dir store = scratch("store");
    auto opened = must(xfs::Store::open(store.get()));
    auto scope = must(opened.scope("p"));
    std::atomic<bool> stop {false};
    std::jthread writer {[&] {
        for (int i = 1; !stop; ++i) {
            const auto text = std::format("{:06}", i % 1'000'000);
            static_cast<void>(try_write(project.get(), "left", text));
            static_cast<void>(try_write(project.get(), "right", text));
            std::this_thread::sleep_for(std::chrono::milliseconds{150});
        }
    }};
    int whole = 0;
    for (int i = 0; i < 15; ++i) {
        const auto record = scope.record(project.get(), "r");
        if (!record) {
            expect(record.error().cause == xfs::Cause::changing) << record.error().what;
            continue;
        }
        auto work = must(scope.derive(record->version, std::format("b{}", i)));
        expect(eq(read(work.directory(), "left"), read(work.directory(), "right"))) << "record " << i;
        must(work.discard());
        ++whole;
    }
    stop = true;
    expect(gt(whole, 0));
}};

E2E Xfs__WhatIsNotRecordedIsSaid{"Xfs.WhatIsNotRecordedIsSaid", tag{"record"}, clause{"XFS-RECORD-REPORTS"}, [] {
    const Dir project = scratch("project"), store = scratch("store");
    write(project.get(), "one", "shared");
    if (!volume_has(project.get(), kal::fs::hard_links)) skip("this volume gives a file no second name");
    must_ok(kal_fs_hard_link(project.get(), "one", 3, project.get(), "two", 3), "a second name");
    auto opened = must(xfs::Store::open(store.get()));
    auto scope = must(opened.scope("p"));
    const auto record = must(scope.record(project.get(), "r"));
    expect(fatal(record.notes.size() == 1));
    expect(eq(record.notes[0].path, std::string{"two"}));
    expect(record.notes[0].what.find("another name of one") != std::string::npos);
    // One line for all of them, however many there are.
    must_ok(kal_fs_hard_link(project.get(), "one", 3, project.get(), "zwei", 4), "a third name");
    const auto more = must(scope.record(project.get(), "again"));
    expect(eq(more.notes.size(), 1uz) && more.notes[0].what.contains("1 more like it")) << more.notes[0].what;
}};

E2E Xfs__RulesSayWhatIsRecorded{"Xfs.RulesSayWhatIsRecorded", tag{"record"}, clause{"XFS-RECORD-RULES"}, [] {
    const Dir project = scratch("project"), store = scratch("store");
    for (const auto* path : {"src/a.cpp", "src/a.log", "build/out", "sub/build/kept", "target/x", ".env", "docs/d"})
        write(project.get(), path, path);
    auto opened = must(xfs::Store::open(store.get()));
    const auto recorded = [&](const std::string& name, const xfs::Rules& rules) {
        auto scope = must(opened.scope(name, rules));
        auto work = must(scope.derive(must(scope.record(project.get(), "r")).version, "b", {}, project.get()));
        Lines out;
        for (const auto& [path, what] : shape(work.directory()))
            if (what != "d") out.push_back(path);
        return out;
    };
    expect(recorded("skip", {{"*.log", "/build", "target"}, {}, {}, 0})
           == Lines{".env", "docs/d", "src/a.cpp", "sub/build/kept"});
    expect(recorded("only", {{}, {}, {"src", "docs/d"}, 0}) == Lines{"docs/d", "src/a.cpp", "src/a.log"});
    // Carried: in the branch, not in the version.
    auto scope = must(opened.scope("carry", {{}, {".env"}, {}, 0}));
    const auto version = must(scope.record(project.get(), "r")).version;
    auto work = must(scope.derive(version, "b", {}, project.get()));
    expect(there(work.directory(), ".env"));
    auto plain = must(opened.scope("carry"));
    auto other = must(plain.derive(version, "plain"));
    expect(!there(other.directory(), ".env"));
    // But for what is taken out of a list, wherever in it that stands: it is recorded like any other.
    write(project.get(), "src/.env", "key");
    const auto but = must(must(opened.scope("but", {{}, {"!/src", ".env"}, {}, 0})).record(project.get(), "r")).version;
    auto       all = must(must(opened.scope("but")).derive(but, "plain"));
    expect(there(all.directory(), "src/.env") && !there(all.directory(), ".env"));
}};

E2E Xfs__ARecordGrowsOnlyWhenSomethingChanged{"Xfs.ARecordGrowsOnlyWhenSomethingChanged", tag{"record"},
                                              clause{"XFS-RECORD"}, [] {
    const Dir project = scratch("project"), store = scratch("store");
    write(project.get(), "a", "a");
    auto opened = must(xfs::Store::open(store.get()));
    auto scope = must(opened.scope("p"));
    expect(!must(scope.recorded()).has_value());
    const auto first = must(scope.record(project.get(), "one")).version;
    expect(must(scope.record(project.get(), "again")).version == first);
    write(project.get(), "a", "b");
    const auto second = must(scope.record(project.get(), "two")).version;
    expect(second.parents == std::vector{first.id} && must(scope.recorded()) == std::optional{second});
}};

// Read a piece at a time: longer than any piece, and the same after every way through.
E2E Xfs__ALargeFileGoesThroughInPieces{"Xfs.ALargeFileGoesThroughInPieces", tag{"record"}, clause{"XFS-RECORD"}, [] {
    const Dir project = scratch("project"), store = scratch("store");
    std::string large(20'000'000, ' ');
    std::mt19937 random {7};
    for (auto& c : large) c = static_cast<char>(random());
    write(project.get(), "large", large);
    auto opened = must(xfs::Store::open(store.get()));
    auto scope = must(opened.scope("p"));
    auto work = must(scope.derive(must(scope.record(project.get(), "r")).version, "b"));
    expect(read(work.directory(), "large") == large);
    large[19'999'999] ^= 1;
    write(work.directory(), "large", large);
    const auto committed = must(work.commit("x"));
    expect(eq(committed.changes.size(), std::size_t{1}));
    expect(committed.changes[0].after->content == xfs::ContentId::of(large));
}};

namespace {

// A storage that does `meanwhile` when the first contents arrive: the files are being copied then.
class Vanishing final : public xfs::Storage {
public:
    std::shared_ptr<xfs::Storage> real = xfs::memory_storage();
    std::function<void()>         meanwhile;
    std::once_flag                once;

    xfs::Result<xfs::Stored> put(xfs::Shelf shelf, xfs::Source& source, const xfs::Meta& meta) override {
        if (shelf == xfs::Shelf::contents) std::call_once(once, meanwhile);
        return real->put(shelf, source, meta);
    }
    using Size = xfs::Result<std::optional<std::uint64_t>>;
    Size size(xfs::Shelf shelf, const xfs::ContentId& id) override { return real->size(shelf, id); }
    xfs::Result<std::unique_ptr<xfs::Source>> get(xfs::Shelf shelf, const xfs::ContentId& id) override { return real->get(shelf, id); }
    xfs::Result<std::vector<xfs::ContentId>> list(xfs::Shelf shelf) override { return real->list(shelf); }
    xfs::Result<void> remove(xfs::Shelf shelf, const xfs::ContentId& id) override { return real->remove(shelf, id); }
    xfs::Result<std::optional<std::string>> read(std::string_view name) override { return real->read(name); }
    xfs::Result<void> write(std::string_view name, std::string_view value) override { return real->write(name, value); }
    xfs::Result<void> erase(std::string_view name) override { return real->erase(name); }
    xfs::Result<std::vector<std::string>> names(std::string_view under) override { return real->names(under); }
};

}  // namespace

E2E Xfs__AFileThatGoesWhileItIsReadIsNotInTheRecord{"Xfs.AFileThatGoesWhileItIsReadIsNotInTheRecord", tag{"record"},
                                                    clause{"XFS-RECORD"}, [] {
    const Dir project = scratch("project");
    if (!volume_has(project.get(), kal::fs::remove_open)) skip("this volume removes no file that is open");
    const auto name = [](int i) { return std::format("d{}/f{:03}", i % 4, i); };
    for (int i = 0; i < 200; ++i) write(project.get(), name(i), std::format("content {}", i));
    const auto storage = std::make_shared<Vanishing>();
    storage->meanwhile = [&] {
        for (int i = 0; i < 200; i += 2) remove(project.get(), name(i));
        remove(project.get(), "d3");
    };
    xfs::History history {storage};
    const auto taken = must(xfs::snapshot(history, project.get(), xfs::everything(), {}));
    std::size_t files = 0;
    for (const auto& [path, entry] : taken.listing) {
        if (!path.contains('/')) continue;
        ++files;
        expect(there(project.get(), path)) << path;
        expect(must(history.content_bytes(entry.content)) == read(project.get(), path)) << path;
    }
    expect(eq(files, std::size_t{50})) << files;
    expect(!taken.listing.contains("d3"));
}};

// Another program has a file open for itself, as an editor has its database, which Windows lets it: the rest is recorded, and what is
// left out is said.
E2E Xfs__WhatAnotherHoldsIsLeftOutAndSaid{"Xfs.WhatAnotherHoldsIsLeftOutAndSaid", tag{"record"}, clause{"XFS-RECORD-REPORTS"}, [] {
    const Dir project = scratch("project"), kept = scratch("store");
    auto store = must(xfs::Store::open(kept.get()));
    auto scope = must(store.scope("p"));
    write(project.get(), "a", "a");
    write(project.get(), "out/held", "of another program");
    // What went while it was held is gone, and what is there is not.
    const xfs::Error why {xfs::Cause::busy, "somebody else holds it"};
    expect(xfs::is_gone(project.get(), "out/never", why) && !xfs::is_gone(project.get(), "out/held", why));

    const std::filesystem::path shell {"C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe"};
    if (!std::filesystem::exists(shell)) skip("only Windows gives a program a file for itself");
    const auto file = [] {
        for (const auto& one : std::filesystem::recursive_directory_iterator{temp_dir()})
            if (one.path().filename() == "held") return one.path();
        return std::filesystem::path{};
    }();
    namespace os = mcpplibs::os;
    auto other = os::process::process::spawn({.program = shell, .args = {"-NoProfile", "-Command", std::format(
        "$f = [IO.File]::Open('{}', 'Open', 'ReadWrite', 'None'); [Console]::Out.WriteLine('has it'); [void][Console]::In.ReadLine()", os::fs::native(file))},
        .in = os::process::stdio::pipe, .out = os::process::stdio::pipe, .err = os::process::stdio::output});
    expect(fatal(other.has_value()));
    const auto said = other->read_output();
    expect(fatal(said && said->starts_with("has it"))) << said.value_or("");
    const auto recorded = must(scope.record(project.get(), "r"));
    other->kill();
    expect(other->wait().has_value());
    expect(eq(recorded.notes.size(), std::size_t{1}) && recorded.notes.front().path == "out/held");
    const auto work = must(scope.derive(recorded.version, "agent"));
    expect(there(work.directory(), "a") && !there(work.directory(), "out/held"));
    // Once nobody has it, it is recorded.
    expect(must(scope.record(project.get(), "r")).notes.empty());
}};

// Built by somebody else, or kept from whoever is here: the rest is recorded, and what is left out is said.
E2E Xfs__WhatMayNotBeReadIsLeftOutAndSaid{"Xfs.WhatMayNotBeReadIsLeftOutAndSaid", tag{"record"}, clause{"XFS-RECORD-REPORTS"}, [] {
    namespace stdfs = std::filesystem;
    const Dir project = scratch("project"), kept = scratch("store");
    auto store = must(xfs::Store::open(kept.get()));
    auto scope = must(store.scope("p"));
    const auto at = project.get();
    write(at, "a", "a");
    write(at, "out/closed", "of somebody else");
    write(at, "shut/in", "in a directory of somebody else");
    // The directory by the name the system has for it: the permission of a file is nothing openkal speaks of.
    const auto top = [&] {
        for (const auto& one : stdfs::directory_iterator{temp_dir()})
            if (stdfs::exists(one.path() / "shut/in")) return one.path();
        return stdfs::path{};
    }();
    std::error_code why;
    const auto permit = [&](const char* name, stdfs::perms p) { stdfs::permissions(top / name, p, why); };
    permit("out/closed", stdfs::perms::none);
    permit("shut", stdfs::perms::none);
    if (why || top.empty() || std::ifstream{top / "out/closed"}.good()) {
        permit("shut", stdfs::perms::owner_all);
        skip("a file cannot be kept from this program here");
    }
    const auto recorded = must(scope.record(at, "r"));
    const auto text = recorded.notes | std::views::transform([](const auto& n) { return n.path + ": " + n.what; }) | std::ranges::to<Lines>();
    expect(text == Lines{"out/closed: may not be read: not recorded", "shut: may not be read: not recorded"} || text == Lines{"shut: may not be read: not recorded", "out/closed: may not be read: not recorded"})
        << (text | std::views::join_with('\n') | std::ranges::to<std::string>());
    // A branch is made without them, and what it changes is written where they stay.
    auto work = must(scope.derive(recorded.version, "agent"));
    expect(there(work.directory(), "a") && !there(work.directory(), "out/closed"));
    write(work.directory(), "a", "changed");
    const auto next = must(work.commit("run")).version;
    must(scope.write_back(next, at, recorded.version));
    expect(eq(read(at, "a"), std::string{"changed"}));
    permit("shut", stdfs::perms::owner_all);
    permit("out/closed", stdfs::perms::owner_all);
    expect(eq(read(at, "out/closed"), std::string{"of somebody else"}) && eq(read(at, "shut/in"), std::string{"in a directory of somebody else"}));

    // What a program closes in a branch was not removed by it: it is as the version has it, and is told of.
    const auto all = must(scope.record(at, "r")).version;
    auto closes = must(scope.derive(all, "closes", {}, std::nullopt, xfs::Way::copy));
    write(closes.directory(), "made", "of the program");
    write(closes.directory(), "a", "changed again");
    const auto in_store = [&] {
        for (const auto& one : stdfs::recursive_directory_iterator{temp_dir(), stdfs::directory_options::skip_permission_denied})
            if (one.path().filename() == "made") return one.path().parent_path();
        return stdfs::path{};
    }();
    for (const auto* name : {"out/closed", "shut", "made"}) stdfs::permissions(in_store / name, stdfs::perms::none, why);
    const auto done = must(closes.commit("closes"));
    for (const auto* name : {"out/closed", "shut", "made"}) stdfs::permissions(in_store / name, stdfs::perms::owner_all, why);
    expect(eq(done.changes.size(), 1uz) && eq(done.changes.front().path, std::string{"a"}));
    expect(done.refused == std::vector<xfs::Refused>{{"made", xfs::Why::unreadable}, {"out/closed", xfs::Why::unreadable}, {"shut", xfs::Why::unreadable}});
}};

namespace {

xfs::Work since(const xfs::Store& store, const xfs::Work& before) {
    const auto now = store.work();
    return {now.read - before.read, now.asked - before.asked, now.trees - before.trees, now.records - before.records,
            now.placed - before.placed};
}

std::string said(const xfs::Work& work) {
    return std::format("read {} asked {} trees {} records {} placed {}", work.read, work.asked, work.trees, work.records,
                       work.placed);
}

// The same directory recorded by a store that knows nothing of it.
xfs::ContentId recorded_anew(kal_dir project) {
    const Dir at = scratch("anew");
    auto store = must(xfs::Store::open(at.get()));
    auto scope = must(store.scope("p"));
    return must(scope.record(project, "anew")).version.tree;
}

// Thirty files in three directories, one of them in another, and a link where the volume has them.
void fill_tree(kal_dir at, kal_dir beside) {
    for (int i = 0; i < 30; ++i) write(at, std::format("d{}/f{:02}", i % 3, i), std::format("content {}", i));
    write(at, "d0/deep/er/file", "deep");
    make_dirs(at, "empty");
    if (can_link(at)) make_link(at, "link", "d0/f00");
    await_change_time(at, "d0/deep/er/file", beside);
}

}  // namespace

E2E Xfs__ADirectoryAsItWasIsAnsweredByLookingAlone{"Xfs.ADirectoryAsItWasIsAnsweredByLookingAlone", tag{"record"},
                                                   clause{"XFS-RECORD-UNCHANGED"}, [] {
    const Dir project = scratch("project"), beside = scratch("beside"), at = scratch("store");
    fill_tree(project.get(), beside.get());
    auto store = must(xfs::Store::open(at.get()));
    const auto first = must(store.scope("p").and_then([&](xfs::Scope scope) { return scope.record(project.get(), "first"); }));
    expect(eq(said(since(store, {})), std::string{"read 31 asked 0 trees 7 records 1 placed 0"}));

    // By the same handle of the store, and by one that is given out later.
    for (int i = 0; i < 2; ++i) {
        auto scope = must(store.scope("p"));
        const auto before = store.work();
        const auto again = must(scope.record(project.get(), "again"));
        expect(again.version == first.version);
        expect(eq(said(since(store, before)), std::string{"read 0 asked 0 trees 0 records 0 placed 0"}));
    }
    // By a store that was opened after: what was written of the record says it.
    store = xfs::Store{};
    store = must(xfs::Store::open(at.get()));
    auto scope = must(store.scope("p"));
    expect(must(scope.record(project.get(), "opened anew")).version == first.version);
    expect(eq(said(since(store, {})), std::string{"read 0 asked 0 trees 0 records 0 placed 0"}));

    // One file, deep down: it is read, and only the directories on the way to it are made again.
    write(project.get(), "d0/deep/er/file", "other");
    await_change_time(project.get(), "d0/deep/er/file", beside.get());
    auto before = store.work();
    const auto second = must(scope.record(project.get(), "second")).version;
    auto done = since(store, before);
    expect(eq(done.read, std::uint64_t{1}) && eq(done.trees, std::uint64_t{4}) && eq(done.records, std::uint64_t{1})) << said(done);
    expect(second.tree != first.version.tree && second.tree == recorded_anew(project.get()));

    // Names that come and go, and one kind in the place of another.
    remove(project.get(), "d1");
    write(project.get(), "d1", "a file now");
    remove(project.get(), "d2/f02");
    make_dirs(project.get(), "d2/f02/within");
    write(project.get(), "new/name", "n");
    await_change_time(project.get(), "new/name", beside.get());
    before = store.work();
    const auto third = must(scope.record(project.get(), "third")).version;
    done = since(store, before);
    expect(eq(done.read, std::uint64_t{2})) << said(done);
    expect(third.tree == recorded_anew(project.get()));
    before = store.work();
    expect(must(scope.record(project.get(), "third again")).version == third);
    expect(eq(said(since(store, before)), std::string{"read 0 asked 0 trees 0 records 0 placed 0"}));
}};

// Two writes within the clock's step leave the same size and times: a file that was changed that lately is read again,
// however the directory looks.
E2E Xfs__AFileChangedALittleWhileAgoIsReadAgain{"Xfs.AFileChangedALittleWhileAgoIsReadAgain", tag{"record"},
                                                clause{"XFS-RECORD-UNCHANGED"}, clause{"XFS-CHANGE-TIME"}, [] {
    const Dir project = scratch("project"), at = scratch("store");
    auto store = must(xfs::Store::open(at.get()));
    auto scope = must(store.scope("p"));
    write(project.get(), "a", "one");
    // A time without a part below a millisecond is taken to be of a coarse clock: two seconds are not told apart.
    const auto coarse = static_cast<std::int64_t>(kal_time_wall()) / 1'000'000 * 1'000'000;
    set_time(project.get(), "a", coarse);
    const auto first = must(scope.record(project.get(), "first")).version;
    auto before = store.work();
    expect(must(scope.record(project.get(), "again")).version == first);
    expect(eq(since(store, before).read, std::uint64_t{1})) << said(since(store, before));
    write(project.get(), "a", "two");
    set_time(project.get(), "a", coarse);
    expect(must(scope.record(project.get(), "other")).version.tree != first.tree);
}};

// What is remembered is only as good as the store's word that it is of the last record.
E2E Xfs__ARecordThatAnotherReplacedIsNotAnsweredFrom{"Xfs.ARecordThatAnotherReplacedIsNotAnsweredFrom", tag{"record"},
                                                     clause{"XFS-RECORD-UNCHANGED"}, [] {
    const Dir project = scratch("project"), beside = scratch("beside"), area = scratch("area");
    write(project.get(), "a", "a");
    write(project.get(), "b", "b");
    await_change_time(project.get(), "b", beside.get());
    const auto storage = xfs::memory_storage();
    auto one = must(xfs::Store::with(storage, area.get()));
    auto other = must(xfs::Store::with(storage, area.get()));
    auto mine = must(one.scope("p"));
    const auto first = must(mine.record(project.get(), "first")).version;
    // The directory is as it was, and the other records less of it under the same name.
    auto theirs = must(other.scope("p", {{"b"}, {}, {}, 0}));
    const auto second = must(theirs.record(project.get(), "second")).version;
    expect(second.tree != first.tree);
    const auto third = must(mine.record(project.get(), "third")).version;
    expect(third.id != first.id && third.tree == first.tree) << "the last record is not the first one any more";
    expect(third.parents == std::vector{second.id});
    expect(must(mine.recorded()) == std::optional{third});
    // And the other way about, by what each has kept in memory.
    const auto fourth = must(theirs.record(project.get(), "fourth")).version;
    expect(fourth.tree == second.tree && fourth.parents == std::vector{third.id});
}};

// The store lost what it was said to hold: what is remembered of the directory does not keep it from being put again.
E2E Xfs__WhatTheStoreLostIsPutAgainByARecord{"Xfs.WhatTheStoreLostIsPutAgainByARecord", tag{"record"},
                                             clause{"XFS-RECORD-UNCHANGED"}, [] {
    const Dir project = scratch("project"), beside = scratch("beside"), at = scratch("store");
    write(project.get(), "f", "the contents\n");
    await_change_time(project.get(), "f", beside.get());
    auto store = must(xfs::Store::open(at.get()));
    auto scope = must(store.scope("p"));
    const auto version = must(scope.record(project.get(), "v")).version;
    const auto packs = open(at.get(), "packs");
    const auto pack = names(packs.get()).begin()->first;
    auto bytes = read(packs.get(), pack);
    const auto found = bytes.find("the contents\n");
    expect(fatal(found != std::string::npos));
    bytes.replace(found, 3, "THE");
    write(packs.get(), pack, bytes);
    expect(!scope.derive(version, "agent").has_value());
    expect(must(scope.record(project.get(), "v")).version == version);
    static_cast<void>(must(scope.derive(version, "agent")));
}};

// Deeper than a name the system takes at once: what lies there is said, and all of it is removed in a time that grows with the names
// and not with their square.
E2E Xfs__ADeepDirectoryIsSaidAndRemoved{"Xfs.ADeepDirectoryIsSaidAndRemoved", tag{"record"}, clause{"XFS-RECORD"}, clause{"XFS-DEEP"}, [] {
    constexpr int kLevels = 10'000;
    const Dir top = scratch("deep");
    make_dirs(top.get(), "tree");
    write(top.get(), "tree/beside", "b");
    auto in = must(xfs::open_directory(top.get(), "tree"));
    for (int i = 0; i < kLevels; ++i) {
        must(xfs::make_directory(in.get(), "d"));
        in = must(xfs::open_directory(in.get(), "d"));
    }
    write(in.get(), "last", "l");
    in = {};
    xfs::History history {xfs::memory_storage()};
    const auto seen = must(xfs::snapshot(history, top.get(), xfs::everything(), {}));
    expect(fatal(eq(seen.notes.size(), 1u))) << "what is not recorded is said";
    expect(seen.notes[0].what.contains("levels deep: not recorded") && seen.notes[0].path.starts_with("tree/d/d/")) << seen.notes[0].what;
    expect(seen.listing.contains("tree/beside") && seen.listing.contains("tree/d/d") && !seen.listing.contains(seen.notes[0].path));
    const auto from = std::chrono::steady_clock::now();
    must(xfs::remove_all(top.get(), "tree"));
    const auto took = std::chrono::steady_clock::now() - from;
    expect(must(xfs::list(top.get(), "")).empty());
    std::println("{} levels were removed in {}", kLevels, std::chrono::duration_cast<std::chrono::milliseconds>(took));
}};
