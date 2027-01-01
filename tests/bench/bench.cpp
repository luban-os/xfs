// luban.xfs: what recording a directory, branching it and asking what changed cost. The numbers mean
// something in an optimised build on a machine nothing else uses (docs/measurements.md):
//   mcpp test --profile release bench
import std;
import luban.xfs;
import luban.xfs.test.support;
import mcpplibs.mtest;
import mcpplibs.mtest.bench;

using namespace mcpplibs::mtest;
using namespace support;
namespace xfs = luban::xfs;
namespace bench = mcpplibs::mtest::bench;

namespace {

// Small enough for a few seconds; raise it to measure a larger tree.
constexpr int kFiles = 2000;
constexpr int kInEach = 100;    // files of one directory
constexpr std::size_t kBytes = 1024;

// A few calls of each: one of them takes long enough to be told by the clock.
constexpr bench::each_options kFew {.least = 5, .most = 5, .time = {}, .warmup = 1};

std::string name(int i) { return std::format("d{:03}/f{:05}", i / kInEach, i); }

void fill(kal_dir at) {
    for (int i = 0; i < kFiles; ++i) {
        auto bytes = std::format("{:010}", i);
        bytes.resize(kBytes, 'x');
        write(at, name(i), bytes);
    }
}

}  // namespace

Bench Xfs__WhatARecordCosts{"Xfs.WhatARecordCosts", tag{"bench"}, [] {
    const Dir project = scratch("project");
    fill(project.get());

    // Every content is new to a new store.
    Dir store_at;
    xfs::Store store;
    xfs::Scope scope;
    bench::each("record.first", [&](bench::lap& l) {
        l.pause();
        scope = xfs::Scope{};
        store = xfs::Store{};
        store_at = scratch("store");
        store = must(xfs::Store::open(store_at.get()));
        scope = must(store.scope("p"));
        l.resume();
        static_cast<void>(must(scope.record(project.get(), "first")));
    }, kFew);

    bench::each("record.unchanged", [&] { static_cast<void>(must(scope.record(project.get(), "again"))); }, kFew);
    // As unchanged, by a store that remembers nothing yet: the last record is read from the disk first.
    bench::each("record.reopened", [&](bench::lap& l) {
        l.pause();
        scope = xfs::Scope{};
        store = xfs::Store{};
        store = must(xfs::Store::open(store_at.get()));
        scope = must(store.scope("p"));
        l.resume();
        static_cast<void>(must(scope.record(project.get(), "again")));
    }, kFew);
    int changed = 0;
    bench::each("record.one", [&](bench::lap& l) {
        l.pause();
        write(project.get(), name(0), std::format("changed {}", ++changed));
        l.resume();
        static_cast<void>(must(scope.record(project.get(), "one")));
    }, kFew);
}};

Bench Xfs__WhatABranchCosts{"Xfs.WhatABranchCosts", tag{"bench"}, [] {
    const Dir project = scratch("project");
    fill(project.get());
    const Dir store_at = scratch("store");
    auto store = must(xfs::Store::open(store_at.get()));
    auto scope = must(store.scope("p"));
    const auto version = must(scope.record(project.get(), "first")).version;

    // A branch of its own each time, as a run gets: its record is made and waited for.
    xfs::WorkingDirectory work;
    int branches = 0;
    const auto derive = [&](const char* metric, xfs::Way way) {
        std::string open;
        const auto close = [&] {
            if (open.empty()) return;
            must(work.discard());
            work = xfs::WorkingDirectory{};
            must(scope.drop(open));
            open.clear();
        };
        bench::each(metric, [&](bench::lap& l) {
            l.pause();
            close();
            const auto next = std::format("b{}", ++branches);
            l.resume();
            work = must(scope.derive(version, next, {}, std::nullopt, way));
            open = next;
        }, kFew);
        close();
    };
    derive("derive.copy", xfs::Way::copy);
    // The same where a copy was made beforehand, which nobody waited for.
    bench::each("derive.spare", [&](bench::lap& l) {
        l.pause();
        if (branches > 0) work = xfs::WorkingDirectory{}, static_cast<void>(scope.drop(std::format("b{}", branches)));
        static_cast<void>(must(scope.prepare(version)));
        const auto next = std::format("b{}", ++branches);
        l.resume();
        work = must(scope.derive(version, next, {}, std::nullopt, xfs::Way::copy));
    }, kFew);
    must(work.discard());
    work = xfs::WorkingDirectory{};
    must(scope.drop(std::format("b{}", branches)));
    // Apart where changes can be kept apart, after the version was laid out once; else a copy again.
    derive("derive.apart", xfs::Way::apart);
    // The same by a store that was opened a moment ago: what is laid out is looked at once.
    bench::each("derive.reopened", [&](bench::lap& l) {
        l.pause();
        work = xfs::WorkingDirectory{};
        if (branches > 0) static_cast<void>(scope.drop(std::format("b{}", branches)));
        scope = xfs::Scope{};
        store = xfs::Store{};
        store = must(xfs::Store::open(store_at.get()));
        scope = must(store.scope("p"));
        const auto next = std::format("b{}", ++branches);
        l.resume();
        work = must(scope.derive(version, next, {}, std::nullopt, xfs::Way::apart));
    }, kFew);
    must(work.discard());
    work = xfs::WorkingDirectory{};
    must(scope.drop(std::format("b{}", branches)));
    // A version laid out for the first time, which the first branch kept apart waits for.
    const Dir changing = scratch("changing");
    fill(changing.get());
    int made = 0;
    bench::each("lay_out.new", [&](bench::lap& l) {
        l.pause();
        write(changing.get(), name(0), std::format("laid {}", ++made));
        const auto next = must(scope.record(changing.get(), "next")).version;
        l.resume();
        static_cast<void>(must(scope.freeze(next)));
    }, kFew);

    // What a run waits for when one file changed since the last: the version is laid out and a branch of it made.
    {
        std::string open;
        const auto close = [&] {
            if (open.empty()) return;
            work = xfs::WorkingDirectory{};
            must(scope.drop(open));
            open.clear();
        };
        bench::each("derive.next", [&](bench::lap& l) {
            l.pause();
            close();
            write(changing.get(), name(0), std::format("derived {}", ++made));
            const auto next = must(scope.record(changing.get(), "next")).version;
            open = std::format("n{}", made);
            l.resume();
            work = must(scope.derive(next, open, {}, std::nullopt, xfs::Way::apart));
        }, kFew);
        close();
    }

    work = must(scope.derive(version, "c"));
    bench::each("changes.none", [&] { expect(must(work.changes()).changes.empty()); }, kFew);
    int turn = 0;
    bench::each("commit.one", [&](bench::lap& l) {
        l.pause();
        write(work.directory(), name(0), std::format("turn {}", ++turn));
        l.resume();
        static_cast<void>(must(work.commit("one")));
    }, kFew);
    must(work.discard());
}};
