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
    std::shared_ptr<xfs::Storage> storage = must(xfs::directory_storage(store_at.get()));
    xfs::Store   store    = must(xfs::Store::with(storage, store_at.get()));
    xfs::Scope   scope    = must(store.scope("p"));

    xfs::Version record(std::string label = "r") { return must(scope.record(project.get(), std::move(label))).version; }
    // As a writing that goes on has said which files it moves out of the way: a line for each path, `<bytes> <path>`.
    void goes_on(std::string_view name, std::string_view moves) {
        must(storage->write(std::format("writing/p/{}", name), moves));
        write(project.get(), std::format(".xfs-writing-{}/lock", name), "");
    }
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

namespace {

// What the lines of a difference make of the text it was taken from; nothing where they do not fit it.
std::optional<std::string> patched(std::string_view before, std::string_view text) {
    std::vector<std::string_view> old, lines;
    const auto split = [](std::string_view all, std::vector<std::string_view>& into) {
        while (!all.empty()) {
            const auto end = std::min(all.find('\n'), all.size() - 1) + 1;
            into.push_back(all.substr(0, end));
            all.remove_prefix(end);
        }
    };
    split(before, old);
    split(text, lines);
    std::string out;
    std::size_t at = 0;
    for (std::size_t n = 0; n < lines.size(); ++n) {
        const auto line = lines[n];
        if (line.starts_with("@@ -")) {
            std::size_t from = 0, count = 1;
            const auto end = std::from_chars(line.data() + 4, line.data() + line.size(), from).ptr;
            if (*end == ',') std::from_chars(end + 1, line.data() + line.size(), count);
            if (count != 0) --from;
            for (; at < from; ++at) out += old.at(at);
            continue;
        }
        if (line.starts_with('\\')) continue;
        auto what = line.substr(1);
        if (n + 1 < lines.size() && lines[n + 1].starts_with('\\')) what.remove_suffix(1);
        if (line[0] == '+') out += what;
        else if (at >= old.size() || old[at] != what) return std::nullopt;
        else if (++at; line[0] == ' ') out += what;
    }
    for (; at < old.size(); ++at) out += old[at];
    return out;
}

}  // namespace

UTest Xfs__ADifferenceIsWrittenAsItIsCommonlyRead{"Xfs.ADifferenceIsWrittenAsItIsCommonlyRead", tag{"merge"}, clause{"XFS-DIFFERENCE"}, [] {
    const auto text = [](std::string_view a, std::string_view b) { return xfs::difference(a, b).value_or(xfs::Difference{"none"}).text; };
    expect(eq(text("a\nb\nc\nd\ne\n", "a\nb\nC\nd\ne\n"), std::string{"@@ -1,5 +1,5 @@\n a\n b\n-c\n+C\n d\n e\n"}));
    expect(eq(text("", "a\nb\n"), std::string{"@@ -0,0 +1,2 @@\n+a\n+b\n"}));
    expect(eq(text("a\n", ""), std::string{"@@ -1 +0,0 @@\n-a\n"}));
    expect(eq(text("a", "a\n"), std::string{"@@ -1 +1 @@\n-a\n\\ No newline at end of file\n+a\n"}));
    expect(!xfs::difference("same\n", "same\n") && !xfs::difference(std::string_view{"\0a", 2}, "a"));
    for (unsigned seed = 1; seed <= 500; ++seed) {
        std::mt19937 random {seed};
        std::string before, after;
        std::size_t kept = 0, was = 0, is = 0;
        for (unsigned i = 0, n = random() % 60; i < n; ++i) {
            const auto line = std::format("{}\n", random() % 9);
            const auto what = random() % 12;
            if (what != 1) before += line, ++was;
            if (what == 2) after += "other " + line, ++is;
            else if (what != 0) after += line, ++is;
            if (what > 2) ++kept;
        }
        if (random() % 3 == 0 && !after.empty()) after.pop_back();
        if (before == after) continue;
        const auto found = xfs::difference(before, after);
        expect(fatal(found.has_value())) << seed;
        expect(fatal(patched(before, found->text) == after)) << "seed " << seed << "\n" << found->text;
        expect(fatal(found->removed <= was && found->added <= is && was - found->removed == is - found->added)) << seed;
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

// What the caller settles is taken as stated: a side's, or as it lies in a directory of the caller's.
E2E Xfs__WhatTheCallerSettledIsNotMerged{"Xfs.WhatTheCallerSettledIsNotMerged", tag{"merge"}, clause{"XFS-MERGE-SETTLED"}, [] {
    World w;
    const auto at = w.project.get();
    for (const auto* name : {"state/index", "state/deep/log", "state/deep/theirs", "one", "two", "three", "gone", "plain"}) write(at, name, "base\n");
    const auto base = w.record("base");
    auto one = must(w.scope.derive(base, "one"));
    auto two = must(w.scope.derive(base, "two"));
    for (const auto& [work, mark] : {std::pair{&one, "mine"}, std::pair{&two, "theirs"}}) {
        for (const auto* name : {"state/index", "state/deep/log", "state/deep/theirs", "one", "two", "three", "gone"})
            write(work->directory(), name, std::format("{}\n", mark));
        write(work->directory(), std::format("state/only-{}", mark), "new\n");
        write(work->directory(), std::format("only-{}", mark), "new\n");
    }
    const auto ours = must(one.commit("one")).version, theirs = must(two.commit("two")).version;
    expect(eq(must(w.scope.merge(base, ours, theirs, "m")).conflicts.size(), std::size_t{7}));

    const auto made = scratch("made");
    write(made.get(), "three", "joined elsewhere\n");
    write(made.get(), "far/below/new", "made\n");
    write(made.get(), "one", "not asked for\n");
    write(made.get(), "other/file", "not asked for\n");
    const auto merged = must(w.scope.merge(base, ours, theirs, "m",
                                           {.ours = {"state", "one"}, .theirs = {"two", "state/deep/theirs"},
                                            .made = {"three", "gone", "far"}, .in = made.get()}));
    expect(merged.conflicts.empty()) << said(merged.conflicts);
    const auto got = shape(must(w.scope.derive(merged.version, "result")).directory());
    const Shape expected {{"far", "d"}, {"far/below", "d"}, {"far/below/new", "f made\n"}, {"one", "f mine\n"},
                          {"only-mine", "f new\n"}, {"only-theirs", "f new\n"}, {"plain", "f base\n"}, {"state", "d"},
                          {"state/deep", "d"}, {"state/deep/log", "f mine\n"}, {"state/deep/theirs", "f theirs\n"},
                          {"state/index", "f mine\n"}, {"state/only-mine", "f new\n"}, {"three", "f joined elsewhere\n"},
                          {"two", "f theirs\n"}};
    expect(got == expected) << said(got);
}};

// Whoever says whose changes they want where both changed the same means those lines and those files, and not the rest of them;
// and what the side they chose never saw is not lost by it.
E2E Xfs__ASideIsPreferredWhereBothChangedTheSame{"Xfs.ASideIsPreferredWhereBothChangedTheSame", tag{"merge"}, clause{"XFS-MERGE-PREFER"}, [] {
    World w;
    const auto at = w.project.get();
    write(at, "lines", "one\ntwo\nthree\nfour\nfive\n");
    write(at, "binary", std::string{"\0base", 5});
    write(at, "away", "v1");
    write(at, "kept", "v1");
    write(at, "removed/x", "x");
    write(at, "replaced/x", "x");
    write(at, "beneath/x", "x");
    const auto base = w.record("base");
    auto one = must(w.scope.derive(base, "one"));
    auto two = must(w.scope.derive(base, "two"));
    write(one.directory(), "lines", "ONE\ntwo\nTHREE\nfour\nfive\n");
    write(two.directory(), "lines", "one\ntwo\n3\nfour\nFIVE\n");
    write(one.directory(), "binary", std::string{"\0one", 4});
    write(two.directory(), "binary", std::string{"\0two", 4});
    write(one.directory(), "away", "v2");
    remove(two.directory(), "away");
    remove(one.directory(), "kept");
    write(two.directory(), "kept", "v2");
    remove(two.directory(), "removed");
    write(one.directory(), "removed/mine", "never seen by the other");
    remove(two.directory(), "beneath");
    write(two.directory(), "beneath", "a file");
    write(one.directory(), "beneath/x", "changed");
    const auto ours = must(one.commit("one")).version, theirs = must(two.commit("two")).version;

    const auto with = [&](xfs::Prefer prefer) {
        const auto merged = must(w.scope.merge(base, ours, theirs, "m", {.prefer = prefer}));
        expect(merged.conflicts.empty()) << said(merged.conflicts);
        auto out = shape(must(w.scope.derive(merged.version, std::format("result-{}", static_cast<int>(prefer)))).directory());
        out.erase("replaced"), out.erase("replaced/x");
        return out;
    };
    const auto mine = with(xfs::Prefer::ours), other = with(xfs::Prefer::theirs);
    expect(mine == Shape{{"away", "f v2"}, {"beneath", "d"}, {"beneath/x", "f changed"}, {"binary", std::string{"f \0one", 6}},
                         {"lines", "f ONE\ntwo\nTHREE\nfour\nFIVE\n"}, {"removed", "d"}, {"removed/mine", "f never seen by the other"}}) << said(mine);
    expect(other == Shape{{"beneath", "f a file"}, {"binary", std::string{"f \0two", 6}}, {"kept", "f v2"},
                          {"lines", "f ONE\ntwo\n3\nfour\nFIVE\n"}, {"removed", "d"}, {"removed/mine", "f never seen by the other"}}) << said(other);

    // A file in the place of a directory leaves no room for what was put there meanwhile: whoever prefers the file is told.
    remove(two.directory(), "replaced");
    write(two.directory(), "replaced", "a file");
    write(one.directory(), "replaced/mine", "never seen by the other");
    const auto now = must(one.commit("one")).version, then = must(two.commit("two")).version;
    expect(must(w.scope.merge(base, now, then, "m", {.prefer = xfs::Prefer::ours})).conflicts.empty());
    const auto left = must(w.scope.merge(base, now, then, "m", {.prefer = xfs::Prefer::theirs}));
    expect(said(left.conflicts) == Lines{"kinds: replaced"}) << said(left.conflicts);
    expect(there(must(w.scope.derive(left.version, "left")).directory(), "replaced/mine"));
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
    const bool links = can_link(at);
    if (links) make_link(at, "link", "keep");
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
    if (links) {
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

// A person goes on working while they are asked: what the writing does not concern is theirs.
E2E Xfs__AWritingLeavesWhatItDoesNotConcern{"Xfs.AWritingLeavesWhatItDoesNotConcern", tag{"write-back"},
                                            clause{"XFS-WRITE-BACK"}, [] {
    World w;
    const auto at = w.project.get();
    for (const auto* name : {"changed", "mine", "away", "d/x", "d/y", "e/x"}) write(at, name, "old");
    const auto before = w.record();
    auto work = must(w.scope.derive(before, "agent"));
    write(work.directory(), "changed", "new");
    write(work.directory(), "d/new", "new");
    remove(work.directory(), "e");
    const auto next = must(work.commit("run")).version;

    write(at, "mine", "another");
    write(at, "made", "made");
    remove(at, "away");
    const auto written = must(w.scope.write_back(next, at, before));
    expect(shape(at) == Shape{{"changed", "f new"}, {"d", "d"}, {"d/new", "f new"}, {"d/x", "f old"}, {"d/y", "f old"},
                              {"made", "f made"}, {"mine", "f another"}}) << said(shape(at));
    expect(!std::ranges::contains(written.removed, std::string{"made"}));

    // It concerns the directory it writes in, and one that is to go.
    must(w.scope.write_back(written.before, at, next));
    remove(at, "d");
    const auto was = shape(at);
    const auto nowhere = w.scope.write_back(next, at, before);
    expect(!nowhere.has_value() && nowhere.error().cause == xfs::Cause::moved && shape(at) == was) << said(shape(at));
    write(at, "d/x", "old");
    write(at, "d/y", "old");
    write(at, "e/mine", "kept");
    const auto held = w.scope.write_back(next, at, before);
    expect(!held.has_value() && held.error().cause == xfs::Cause::moved);
    expect(eq(read(at, "e/mine"), std::string{"kept"}) && eq(read(at, "changed"), std::string{"old"}));
}};

// What was built there from the old contents must be older than the new: the time of the writing says so.
E2E Xfs__AWritingMaySayWhenItWasDone{"Xfs.AWritingMaySayWhenItWasDone", tag{"write-back"}, clause{"XFS-WRITE-BACK"}, [] {
    World w;
    const auto at = w.project.get();
    if (!volume_has(at, kal::fs::modified_time)) skip("this volume records no time of a change");
    write(at, "a", "old");
    write(at, "same", "same");
    set_time(at, "same", 1'000'000'000);
    const auto before = w.record();
    auto work = must(w.scope.derive(before, "agent"));
    write(work.directory(), "a", "new");
    set_time(work.directory(), "a", 2'000'000'000);
    set_time(work.directory(), "same", 2'000'000'000);
    const auto next = must(work.commit("run")).version;
    write(at, "built", "from the old");
    must(w.scope.write_back(next, at, before, xfs::Time::of_the_writing));
    expect(eq(read(at, "a"), std::string{"new"}) && ge(node(at, "a").modified, node(at, "built").modified));
    expect(eq(node(at, "same").modified, std::int64_t{1'000'000'000}));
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
    // As an end in the middle leaves it: some of it written, a file staged and one moved out of the way. Another
    // such directory holds something no version has.
    write(at, "a", "2");
    remove(at, "c");
    w.goes_on("old", "1 c\n");
    w.goes_on("kept", "");
    write(at, ".xfs-writing-old/new-1", "2");
    write(at, ".xfs-writing-kept/new-0", "2");
    write(at, ".xfs-writing-kept/more/mine", "in no version");
    const auto written = must(w.scope.write_back(next, at, before));
    // `b` is written; `a`, written already, is given the time the version says.
    expect(std::ranges::contains(written.written, std::string{"b"}) && written.removed.empty());
    expect(eq(node(at, "a").modified, node(work.directory(), "a").modified));
    expect(eq(read(at, "b"), std::string{"2"}));
    expect(!there(at, ".xfs-writing-old")) << "what the history holds all of goes";
    expect(there(at, ".xfs-writing-kept/new-0") && there(at, ".xfs-writing-kept/more/mine")) << "the rest stays, whole";
    expect(std::ranges::any_of(written.notes, [](const auto& n) { return n.path == ".xfs-writing-kept"; }));
    expect(std::ranges::none_of(written.notes, [](const auto& n) { return n.path == ".xfs-writing-old"; }));
}};

// A writing that was ended just when it had moved a file out of the way leaves the directory without it. Nobody is told that
// somebody removed it: it has its name again before the directory is looked at.
E2E Xfs__AFileAWritingMovedAwayHasItsNameAgain{"Xfs.AFileAWritingMovedAwayHasItsNameAgain", tag{"write-back"},
                                               clause{"XFS-WRITE-BACK"}, clause{"XFS-WRITE-BACK-ENDED"}, [] {
    World w;
    const auto at = w.project.get();
    for (const auto* name : {"a", "b", "deep/down/c", "goes"}) write(at, name, "1");
    const auto before = w.record();
    auto work = must(w.scope.derive(before, "agent"));
    for (const auto* name : {"a", "b", "deep/down/c"}) write(work.directory(), name, "2");
    remove(work.directory(), "goes");
    const auto next = must(work.commit("run")).version;
    const auto ended = [&] {
        write(at, "a", "2");
        remove(at, "b");
        remove(at, "deep");
        remove(at, "goes");
        w.goes_on("x", "1 a\n1 b\n11 deep/down/c\n4 goes\n");
        for (const auto& [name, bytes] : {std::pair{"old-0", "1"}, {"old-1", "1"}, {"old-2", "1"}, {"old-3", "1"}, {"new-1", "2"}, {"new-2", "2"}})
            write(at, std::string{".xfs-writing-x/"} + name, bytes);
    };
    ended();
    const auto found = w.record();
    expect(shape(at) == Shape{{"a", "f 2"}, {"b", "f 1"}, {"deep", "d"}, {"deep/down", "d"}, {"deep/down/c", "f 1"}, {"goes", "f 1"}}) << said(shape(at));
    // Merged with what it was to become nothing is in the way.
    const auto merged = must(w.scope.merge(before, found, next, "m"));
    expect(merged.conflicts.empty()) << said(merged.conflicts);

    // One that is asked again without a look between finishes as well.
    ended();
    const auto written = must(w.scope.write_back(next, at, before));
    expect(shape(at) == shape(work.directory()) && written.notes.empty()) << said(shape(at));

    // One that was ended in the middle of a file has a part of it, which no version holds: that goes with the rest.
    w.goes_on("z", "1 a\n");
    write(at, ".xfs-writing-z/new-0", "the first ha");
    static_cast<void>(w.record());
    expect(!there(at, ".xfs-writing-z"));

    // What cannot be read of the list moves nothing.
    for (const auto* text : {"", "9 a\n", "x"}) {
        w.goes_on("y", text);
        write(at, ".xfs-writing-y/old-0", "of no version");
        const auto was = shape(at);
        static_cast<void>(w.record());
        expect(shape(at) == was) << text;
        remove(at, ".xfs-writing-y");
    }
}};

// A directory that comes with a repository, or that a program in a branch makes, may have the name of a writing's. Nothing is moved by
// what is in it, and it is recorded as any other.
E2E Xfs__ADirectoryCalledAsAWritingsIsAnyOther{"Xfs.ADirectoryCalledAsAWritingsIsAnyOther", tag{"write-back"},
                                               clause{"XFS-WRITE-BACK-ENDED"}, [] {
    World w;
    const auto at = w.project.get();
    write(at, "a", "1");
    for (const auto* text : {".xfs-writing-x/names", ".xfs-writing-x/lock"}) write(at, text, "5 hooks\n");
    write(at, ".xfs-writing-x/old-0", "of somebody's");
    const auto was = shape(at);
    const auto before = w.record();
    expect(shape(at) == was) << said(shape(at));
    auto work = must(w.scope.derive(before, "agent"));
    expect(shape(work.directory()) == was) << said(shape(work.directory()));
    write(work.directory(), ".xfs-writing-z/old-0", "of the run's");
    write(work.directory(), ".xfs-writing-z/names", "1 b\n");
    const auto done = must(work.commit("run"));
    expect(std::ranges::any_of(done.changes, [](const auto& c) { return c.path == ".xfs-writing-z/old-0"; })) << "it is told of";
    must(w.scope.write_back(done.version, at, before));
    expect(shape(at) == shape(work.directory()) && !there(at, "b") && !there(at, "hooks")) << said(shape(at));
}};

// A file has come where the directory of one that was moved away was: that one has no place any more, and holds up nothing.
E2E Xfs__AFileMovedFromADirectoryThatIsAFileNow{"Xfs.AFileMovedFromADirectoryThatIsAFileNow", tag{"write-back"},
                                                clause{"XFS-WRITE-BACK-ENDED"}, [] {
    World w;
    const auto at = w.project.get();
    write(at, "d/x", "1");
    write(at, "z", "1");
    const auto before = w.record();
    auto work = must(w.scope.derive(before, "agent"));
    remove(work.directory(), "d");
    write(work.directory(), "d", "a file");
    write(work.directory(), "z", "2");
    const auto next = must(work.commit("run")).version;
    remove(at, "d");
    write(at, "d", "a file");
    w.goes_on("x", "3 d/x\n1 z\n");
    write(at, ".xfs-writing-x/old-0", "1");
    write(at, ".xfs-writing-x/new-1", "2");
    static_cast<void>(w.record());
    expect(shape(at) == Shape{{"d", "f a file"}, {"z", "f 1"}}) << said(shape(at));
    const auto written = must(w.scope.write_back(next, at, before));
    expect(shape(at) == shape(work.directory()) && written.notes.empty()) << said(shape(at));
    // All of it can be had again.
    must(w.scope.write_back(before, at, next));
    expect(shape(at) == Shape{{"d", "d"}, {"d/x", "f 1"}, {"z", "f 1"}}) << said(shape(at));
}};

E2E Xfs__AFileComesByAnotherSpellingOfItsName{"Xfs.AFileComesByAnotherSpellingOfItsName", tag{"write-back"}, clause{"XFS-WRITE-BACK"}, [] {
    World w;
    const auto at = w.project.get();
    write(at, "Readme.md", "1");
    write(at, "Docs/a", "1");
    const auto before = w.record();
    auto work = must(w.scope.derive(before, "agent"));
    for (const auto* old : {"Readme.md", "Docs"}) remove(work.directory(), old);
    write(work.directory(), "README.md", "1");
    write(work.directory(), "docs/a", "2");
    const auto next = must(work.commit("run")).version;
    must(w.scope.write_back(next, at, before));
    expect(shape(at) == Shape{{"README.md", "f 1"}, {"docs", "d"}, {"docs/a", "f 2"}}) << said(shape(at));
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
    expect(must(w.scope.kept("release")) == first && !must(w.scope.kept("another")) && must(w.scope.keeps()) == Lines{"release"});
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

    // A scope that keeps only the newest: one of each branch, and one of its records.
    auto few = must(w.store.scope("few", {{}, {}, {}, 1}));
    const auto old = must(few.record(at, "old")).version;
    write(at, "a", "for the records");
    const auto recent = must(few.record(at, "recent")).version;
    auto run = must(few.derive(third, "b"));
    write(run.directory(), "a", "one");
    const auto one = must(run.commit("1")).version;
    write(run.directory(), "a", "two");
    const auto two = must(run.commit("2")).version;
    static_cast<void>(must(w.store.collect()));
    expect(!few.version(one.id).has_value() && few.version(two.id).has_value());
    expect(!few.version(old.id).has_value() && few.version(recent.id).has_value());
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
    w.store = must(xfs::Store::with(xfs::memory_storage(), w.project.get()));    // all let the first one go
    w.storage.reset();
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

// Of a directory that is gone nothing is kept, once somebody says so; of one that has a branch all of it is.
E2E Xfs__AScopeIsForgottenWithWhatItAloneHeld{"Xfs.AScopeIsForgottenWithWhatItAloneHeld", tag{"collect"}, clause{"XFS-COLLECT"}, [] {
    World w;
    write(w.project.get(), "both", "in both");
    write(w.project.get(), "one", std::string(5000, '1'));
    const auto one = w.record();
    must(w.scope.keep("taken", one));
    const Dir other_at = scratch("other");
    write(other_at.get(), "both", "in both");
    write(other_at.get(), "two", std::string(5000, '2'));
    auto other = must(w.store.scope("o"));
    const auto two = must(other.record(other_at.get(), "r")).version;
    expect(must(w.store.scopes()) == Lines{"o", "p"});
    {
        auto work = must(other.derive(two, "agent"));
        expect(!must(w.store.forget("o"))) << "it has a branch";
    }
    expect(must(w.store.forget("p")) && must(w.store.scopes()) == Lines{"o"});
    must(w.store.collect());
    expect(!w.scope.version(one.id).has_value() && must(w.scope.recorded()) == std::nullopt);
    expect(shape(must(other.freeze(two)).get()) == Shape{{"both", "f in both"}, {"two", "f " + std::string(5000, '2')}});
    // It begins again as any new one does.
    must(w.scope.record(w.project.get(), "r"));
    must(other.drop("agent"));
    expect(must(w.store.forget("o")) && must(w.store.forget("never there")));
}};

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
    expect(full.error().cause == xfs::Cause::no_space && !full.error().in_part) << full.error().what;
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

// Whoever knows a file says what comes of it, before anybody looks at its lines.
UTest Xfs__WhoeverKnowsAFileSaysHowItIsJoined{"Xfs.WhoeverKnowsAFileSaysHowItIsJoined", tag{"merge"}, clause{"XFS-MERGE-JOIN"}, [] {
    World w;
    const auto put = [&](std::string_view list, std::string_view text, std::string_view one) {
        write(w.project.get(), "list", list), write(w.project.get(), "text", text), write(w.project.get(), "one", one);
        return w.record();
    };
    const auto base = put("a\n", "1\n2\n3\n", "x\n"), ours = put("a\nb\n", "ONE\n2\n3\n", "mine\n"), theirs = put("a\nc\n", "1\n2\nTHREE\n", "x\n");
    Lines asked;
    xfs::Settled settled;
    settled.join = [&](const xfs::Sides& s) -> xfs::Joined {
        asked.emplace_back(s.path);
        if (s.path != "list") return {};
        expect(s.base == "a\n" && s.ours == "a\nb\n" && s.theirs == "a\nc\n");
        return s.prefer == xfs::Prefer::neither ? xfs::Joined{xfs::Joins::joined, "a\nb\nc\n"} : xfs::Joined{xfs::Joins::clash, {}};
    };
    const auto text_of = [&](const xfs::Merged& merged, std::string_view path) {
        auto at = must(w.scope.derive(merged.version, "look"));
        auto text = read(at.directory(), path);
        at = xfs::WorkingDirectory{};
        must(w.scope.drop("look"));
        return text;
    };
    // By line `list` is a conflict; and what only one side changed nobody is asked about.
    expect(said(must(w.scope.merge(base, ours, theirs, "m")).conflicts) == Lines{"contents: list"});
    const auto joined = must(w.scope.merge(base, ours, theirs, "m", settled));
    expect(joined.conflicts.empty() && asked == Lines{"list", "text"});
    expect(text_of(joined, "list") == "a\nb\nc\n" && text_of(joined, "text") == "ONE\n2\nTHREE\n");
    // They do not join: a conflict, though by line they would; and with a side that is preferred, by line.
    settled.join = [](const xfs::Sides&) -> xfs::Joined { return {xfs::Joins::clash, {}}; };
    expect(said(must(w.scope.merge(base, ours, theirs, "m", settled)).conflicts) == Lines{"contents: list", "contents: text"});
    settled.prefer = xfs::Prefer::theirs;
    const auto chosen = must(w.scope.merge(base, ours, theirs, "m", settled));
    expect(chosen.conflicts.empty() && text_of(chosen, "list") == "a\nc\n" && text_of(chosen, "text") == "ONE\n2\nTHREE\n");
}};
