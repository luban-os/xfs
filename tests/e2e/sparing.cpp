// luban.xfs: a copy made before anybody asks for it, which the next branch begins with. What such a branch holds cannot be
// told from a copy made when it was asked for, whatever became of the spare one in between.
import std;
import luban.xfs;
import luban.xfs.test.support;
import mcpplibs.mtest;
import openkal.fs;

using namespace mcpplibs::mtest;
using namespace support;
namespace xfs = luban::xfs;
using xfs::Hidden, xfs::Way;

namespace {

struct World {
    Dir store_at = scratch("store");
    Dir project  = scratch("project");
    xfs::Store store = must(xfs::Store::open(store_at.get()));

    xfs::Scope scope(const xfs::Filter& filter = {}) { return must(store.scope("project", {}, filter)); }
    void reopen() {
        store = xfs::Store{};
        store = must(xfs::Store::open(store_at.get()));
    }
    xfs::Version record() { return must(scope().record(project.get(), "v")).version; }
    std::uint64_t placed() const { return store.work().placed; }
    std::string spare() const { return "spare/project"; }
    std::uint64_t spares() { return must(store.usage()).spare.count; }
};

// All of a directory with the times of its files, which a build tool goes by.
Shape held_in(kal_dir at) {
    auto out = shape(at);
    for (auto& [path, what] : out)
        if (!what.starts_with("d") && !what.starts_with("l")) what += std::format(" @{}", node(at, path).modified);
    return out;
}

void fill(kal_dir at, int count) {
    for (int i = 0; i < count; ++i) write(at, std::format("d{}/f{}", i / 10, i % 10), std::format("file {}\n", i));
}

constexpr auto kCopy = std::optional{Way::copy};

}  // namespace

// What differs is all that is written for the branch, whatever differs.
E2E Xfs__ABranchBeginsWithTheSpare{"Xfs.ABranchBeginsWithTheSpare", tag{"spare"}, clause{"XFS-SPARE"}, [] {
    World w;
    fill(w.project.get(), 200);
    expect(must(w.scope().prepare(w.record())));
    expect(eq(w.placed(), 200u));
    // It is made once for a version.
    expect(must(w.scope().prepare(w.record())));
    expect(eq(w.placed(), 200u));

    write(w.project.get(), "d1/f1", "other");
    write(w.project.get(), "new/one", "one");
    remove(w.project.get(), "d2");
    write(w.project.get(), "d2", "a file now");
    remove(w.project.get(), "d3/f3");
    make_dirs(w.project.get(), "d3/f3");
    remove(w.project.get(), "d4");
    set_time(w.project.get(), "d5/f5", 1'000'000'000'000'000'000);
    w.reopen();
    const auto version = w.record();
    auto work = must(w.scope().derive(version, "one", {}, std::nullopt, kCopy));
    expect(eq(w.placed(), 4u)) << "the files that differ";
    expect(held_in(work.directory()) == held_in(w.project.get()));
    expect(must(work.changes()).changes.empty());
    write(work.directory(), "d6/f6", "changed");
    expect(eq(must(work.commit("done")).changes.size(), std::size_t{1}));

    // It was one copy, and the branch has it.
    expect(eq(w.spares(), 1u)) << "its lock is left, and nothing of a directory's";
    auto next = must(w.scope().derive(version, "two", {}, std::nullopt, kCopy));
    expect(held_in(next.directory()) == held_in(w.project.get()));
    expect(gt(w.placed(), 150u));
}};

// What became of it meanwhile is not in the branch.
E2E Xfs__ASpareIsLookedAtBeforeItIsUsed{"Xfs.ASpareIsLookedAtBeforeItIsUsed", tag{"spare"}, clause{"XFS-SPARE"}, [] {
    World w;
    fill(w.project.get(), 40);
    const auto version = w.record();
    const auto as_it_is = held_in(w.project.get());
    const auto begun = [&](std::string_view branch) { return held_in(must(w.scope().derive(version, branch, {}, std::nullopt, kCopy)).directory()); };

    expect(must(w.scope().prepare(version)));
    {
        const auto files = open(w.store_at.get(), w.spare() + "/files");
        remove(files.get(), "d0/f1");
        write(files.get(), "d0/f2", "of another length than it was");
        write(files.get(), "d9/f9", "nobody's");
    }
    expect(begun("one") == as_it_is);

    // A loss of power may leave a file of its size and time with other bytes. Nothing tells that but when the system began.
    expect(must(w.scope().prepare(version)));
    const auto at = w.spare() + "/files/d1/f1";
    const auto was = node(w.store_at.get(), at);
    write(w.store_at.get(), at, std::string(was.size, '\0'));
    set_time(w.store_at.get(), at, was.modified);
    auto index = xfs::decode_cache(read(w.store_at.get(), w.spare() + "/index"));
    if (const auto noted = index.find("d1/f1"); noted != index.end()) {
        const auto now = must(xfs::look(w.store_at.get(), at));
        noted->second.changed_ns = now.changed_ns, noted->second.modified_ns = now.modified_ns;
    }
    write(w.store_at.get(), w.spare() + "/index", xfs::encode_cache(index));
    auto state = read(w.store_at.get(), w.spare() + "/state");
    const auto made = state.find("made "), running = state.find(' ', made + 5), end = state.find('\n', running);
    state.replace(running, end - running, " 9000000000000000000");    // that clock begins anew with the system
    write(w.store_at.get(), w.spare() + "/state", state);
    expect(begun("two") == as_it_is);

    // One that was not finished, and a state that does not read, are none.
    expect(must(w.scope().prepare(version)));
    write(w.store_at.get(), w.spare() + "/state", "luban-xfs-spare 1\nmade ");
    remove(w.store_at.get(), w.spare() + "/files/d2");
    expect(begun("three") == as_it_is);
    expect(must(w.scope().prepare(version)));
    expect(begun("four") == as_it_is);
    expect(must(w.scope().prepare(version)));
    remove(w.store_at.get(), w.spare() + "/index");
    expect(begun("five") == as_it_is);
}};

// Nothing a branch is not to see is in it, whoever the spare copy was made for.
E2E Xfs__WhatOneBranchSawIsNotInTheNext{"Xfs.WhatOneBranchSawIsNotInTheNext", tag{"spare"}, clause{"XFS-SPARE"}, [] {
    World w;
    fill(w.project.get(), 20);
    write(w.project.get(), "secrets/key", "k");
    write(w.project.get(), "a.env", "WORD=one\n");
    const auto version = w.record();
    const auto given = [](std::string mark) {
        return xfs::Filter{.named = [](std::string_view path) { return path.ends_with(".env"); },
                           .give = [mark](std::string_view, std::string_view) { return std::optional{mark}; },
                           .take_back = [](std::string_view, std::string_view, std::string_view, std::string_view from) { return std::string{from}; }};
    };
    expect(must(w.scope(given("<one>")).prepare(version)));
    const auto work = must(w.scope(given("<two>")).derive(version, "one", Hidden{.unseen = {"secrets"}}, std::nullopt, kCopy));
    expect(!there(work.directory(), "secrets") && there(work.directory(), "d1/f9"));
    expect(eq(read(work.directory(), "a.env"), std::string{"<two>"}));

    // And the other way: what is shown to the second is there.
    expect(must(w.scope().prepare(version, Hidden{.unseen = {"secrets", "a.env"}})));
    expect(!there(w.store_at.get(), w.spare() + "/files/secrets") && !there(w.store_at.get(), w.spare() + "/files/a.env"));
    const auto all = must(w.scope().derive(version, "two", {}, std::nullopt, kCopy));
    expect(held_in(all.directory()) == held_in(w.project.get()));
}};

// A branch does not wait for a spare copy that is being made, and one that is given up leaves nothing behind.
E2E Xfs__NobodyWaitsForASpare{"Xfs.NobodyWaitsForASpare", tag{"spare"}, clause{"XFS-SPARE"}, [] {
    World w;
    fill(w.project.get(), 300);
    const auto version = w.record();
    const auto as_it_is = held_in(w.project.get());
    std::stop_source asked;
    asked.request_stop();
    expect(!must(w.scope().prepare(version, {}, asked.get_token())));
    expect(!there(w.store_at.get(), w.spare() + "/files") && !there(w.store_at.get(), w.spare() + "/state"));

    for (int round = 0; round < 12; ++round) {
        write(w.project.get(), "d1/f1", std::format("round {}", round));
        const auto now = w.record();
        const auto holds = held_in(w.project.get());
        std::stop_source stop;
        std::jthread making {[&] { static_cast<void>(must(w.scope().prepare(now, {}, stop.get_token()))); }};
        if (round % 3 == 1) std::this_thread::sleep_for(std::chrono::milliseconds{round});
        if (round % 4 == 3) stop.request_stop();
        const auto work = must(w.scope().derive(now, std::format("r{}", round), {}, std::nullopt, kCopy));
        expect(held_in(work.directory()) == holds) << "round " << round;
    }
}};

// It takes room, so it stays only as long as the caller says.
E2E Xfs__ASpareStaysAsTheCallerSays{"Xfs.ASpareStaysAsTheCallerSays", tag{"spare"}, clause{"XFS-SPARE"}, [] {
    World w;
    fill(w.project.get(), 40);
    const auto version = w.record();
    const auto stays = [&](const xfs::Keeping& keeping) {
        const auto all = must(w.store.laid_out(keeping));
        const auto one = std::ranges::find(all, true, &xfs::LaidOut::spare);
        expect(fatal(one != all.end() && one->scope == "project" && one->bytes == 40 * 4096u));
        return one->stays;
    };
    const xfs::Keeping week {.age = std::chrono::days{7}, .bytes = std::uint64_t{10} << 30, .of_free_percent = 0, .spares = true};
    expect(must(w.scope().prepare(version)));
    expect(stays(week) && !stays({}));
    auto other = week;
    other.spares = false;
    expect(!stays(other));
    other = week, other.bytes = 39 * 4096;
    expect(!stays(other));
    other = week, other.age = std::chrono::nanoseconds{1};
    expect(!stays(other));

    static_cast<void>(must(w.store.collect(week)));
    const auto before = w.placed();
    static_cast<void>(must(w.scope().derive(version, "one", {}, std::nullopt, kCopy)));
    expect(eq(w.placed(), before));
    expect(must(w.scope().prepare(version)));
    static_cast<void>(must(w.store.collect()));
    expect(!there(w.store_at.get(), w.spare()));
}};

// Nobody asked for the room it takes, so none is written that would not stay; and it goes with what it is of.
E2E Xfs__ASpareTakesNoMoreThanItMayAndGoesWithItsScope{"Xfs.ASpareTakesNoMoreThanItMayAndGoesWithItsScope", tag{"spare"}, clause{"XFS-SPARE"}, [] {
    World w;
    fill(w.project.get(), 40);
    const auto version = w.record();
    const xfs::Keeping little {.age = std::chrono::days{7}, .bytes = 39 * 4096, .of_free_percent = 0, .spares = true};
    expect(!must(w.scope().prepare(version, {}, {}, little)));
    expect(eq(w.placed(), 0u) && !there(w.store_at.get(), w.spare() + "/files"));
    auto enough = little;
    enough.bytes = 40 * 4096;
    expect(must(w.scope().prepare(version, {}, {}, enough)));
    write(w.project.get(), "more", "more");
    expect(!must(w.scope().prepare(w.record(), {}, {}, enough)) && !there(w.store_at.get(), w.spare() + "/files")) << "nor does the one before stay";

    expect(must(w.scope().prepare(version)));
    const auto state = read(w.store_at.get(), w.spare() + "/state");
    expect(must(w.store.forget("project")));
    expect(!there(w.store_at.get(), w.spare()));
    // One that somebody had in hand then, and finished.
    make_dirs(w.store_at.get(), w.spare() + "/files");
    write(w.store_at.get(), w.spare() + "/files/f", "file");
    write(w.store_at.get(), w.spare() + "/state", state);
    enough.bytes = std::uint64_t{10} << 30;
    static_cast<void>(must(w.store.collect(enough)));
    expect(!there(w.store_at.get(), w.spare()));
}};

// Of random trees, one after the other: the branch that began with the spare copy of an earlier one holds what one made
// at once holds, and nothing in it is taken for changed.
E2E Xfs__ABranchOfASpareHoldsWhatACopyHolds{"Xfs.ABranchOfASpareHoldsWhatACopyHolds", tag{"spare"}, clause{"XFS-SPARE"}, [] {
    for (unsigned seed = 1; seed <= 4; ++seed) {
        std::mt19937 random {seed};
        const auto below = [&](unsigned n) { return static_cast<unsigned>(random() % n); };
        World w;
        const bool links = can_link(w.project.get());
        const std::array<const char*, 5> names {"a", "b", "c.d", "e", "B"};
        const auto some_path = [&] {
            std::string path = names[below(5)];
            for (unsigned depth = below(3); depth > 0; --depth) path += std::string{"/"} + names[below(5)];
            return path;
        };
        const auto act = [&] {
            const auto at = w.project.get();
            const auto path = some_path();
            for (auto end = path.find('/'); end != path.npos; end = path.find('/', end + 1))
                if (const auto parent = path.substr(0, end); there(at, parent) && !is_directory(at, parent)) remove(at, parent);
            if (is_directory(at, path) || below(4) == 0) remove(at, path);
            else if (links && below(5) == 0) remove(at, path), make_link(at, path, "a");
            else if (below(5) == 0) remove(at, path), make_dirs(at, path);
            else {
                if (node(at, path).kind == kal_node_link) remove(at, path);
                write(at, path, std::format("{}", below(50)));
                if (below(3) == 0) set_time(at, path, 1'000'000'000'000'000'000 + below(3) * std::int64_t{1'000'000'000});
            }
        };
        for (int round = 0; round < 15; ++round) {
            for (unsigned i = 0, n = 1 + below(8); i < n; ++i) act();
            const auto before = w.record();
            const Hidden hidden {.unseen = below(3) == 0 ? std::vector<std::string>{names[below(5)]} : std::vector<std::string>{}};
            static_cast<void>(must(w.scope().prepare(before, hidden)));
            for (unsigned i = 0, n = below(8); i < n; ++i) act();
            if (below(4) == 0) w.reopen();
            const auto version = w.record();
            const Hidden other {.unseen = below(3) == 0 ? std::vector<std::string>{names[below(5)]} : std::vector<std::string>{}};
            auto one = must(w.scope().derive(version, std::format("s{}", round), other, std::nullopt, kCopy));
            auto two = must(w.scope().derive(version, std::format("c{}", round), other, std::nullopt, kCopy));
            expect(fatal(held_in(one.directory()) == held_in(two.directory()))) << "seed " << seed << " round " << round << "\n" << said(held_in(one.directory())) << "--\n" << said(held_in(two.directory()));
            expect(fatal(one.unplaced() == two.unplaced()));
            expect(fatal(must(one.changes()).changes.empty() && must(one.changes()).refused.empty())) << "seed " << seed << " round " << round;
        }
    }
}};
