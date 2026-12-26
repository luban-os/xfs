// luban.xfs: a version little apart from the last one laid out is one layer over it, which costs what differs; and what
// reads or is started in such a branch cannot tell it from a directory laid out in full.
import std;
import luban.xfs;
import luban.xfs.test.support;
import mcpplibs.mtest;
import mcpplibs.os.fs;
import openkal.conn;
import openkal.fs;
import openkal.process;
import openkal.types;

using namespace mcpplibs::mtest;
using namespace support;
namespace xfs = luban::xfs;
using xfs::Way;

namespace {

struct World {
    Dir store_at = scratch("store");
    Dir project  = scratch("project");
    xfs::Store     store    = must(xfs::Store::open(store_at.get()));

    xfs::Scope scope() { return must(store.scope("project")); }
    void reopen() {
        store = xfs::Store{};
        store = must(xfs::Store::open(store_at.get()));
    }
    std::uint64_t placed() const { return store.work().placed; }
    xfs::Version  record(const char* label = "v") { return must(scope().record(project.get(), label)).version; }
    xfs::WorkingDirectory derive(const xfs::Version& version, std::string_view branch) {
        return must(scope().derive(version, branch, {}, std::nullopt, Way::apart));
    }
};

bool keeps_apart() {
    static const bool found = [] {
        World w;
        write(w.project.get(), "a", "a");
        return w.derive(w.record(), "probe").way() == Way::apart;
    }();
    return found;
}

// The directory as a program has it that was given it, by a message here: held apart from the one it was given from, and as
// firmly. One opened beneath it is not on every system.
Dir given(kal_dir directory) {
    kal_conn mine {}, theirs {};
    expect(fatal(eq(kal_conn_pair(kal::conn::messages_with_handles.bits, &mine, &theirs), kal_ok)));
    std::byte         byte {};
    kal_handle        out {kal::kind::dir, directory.h}, in {};
    const kal_message sends {sizeof(kal_message), &byte, 1, &out, 1};
    kal_message       receives {sizeof(kal_message), &byte, 1, &in, 1};
    kal_uintptr       sent = 0;
    const bool        done = kal_conn_send(mine, &sends, &sent) == kal_ok && kal_conn_recv(theirs, &receives) == kal_ok && receives.count == 1;
    kal::conn::close(mine), kal::conn::close(theirs);
    expect(fatal(done && in.kind == kal::kind::dir));
    return Dir {kal_dir {in.h}};
}

// Whether a branch shows what it was made of where that lies, so that whoever has the branch's directory holds both. Where the
// system gives it a copy that shares what does not change, a clone, it holds the copy alone, and what that was made of is free.
bool shows_through() {
    const Dir made_of = scratch("made-of"), keeps = scratch("keeps");
    write(made_of.get(), "a", "one");
    kal_dir apart {};
    expect(fatal(eq(kal_fs_dir_apart(made_of.get(), keeps.get(), &apart), kal_ok)));
    const Dir branch {apart};
    write(made_of.get(), "a", "two");
    return read(branch.get(), "a") == "two";
}

// `count` files in directories of ten.
void fill(kal_dir at, int count) {
    for (int i = 0; i < count; ++i) write(at, std::format("d{}/f{}", i / 10, i % 10), std::format("file {}\n", i));
}

// The laid out versions a store has: those that are all of one, and the layers.
struct Laid {
    std::vector<std::string> full, layers;
};
Laid laid(const World& w) {
    Laid out;
    if (!there(w.store_at.get(), "frozen")) return out;
    const auto frozen = open(w.store_at.get(), "frozen");
    for (const auto& [name, _] : names(frozen.get()))
        (name.contains('+') ? out.layers : out.full).push_back(name);
    return out;
}
// Of a layer's name, the full one it stands on.
std::string base_in(const std::string& layer) {
    const auto first = layer.find('+');
    return layer.substr(first + 1, layer.find('+', first + 1) - first - 1);
}

std::string held_in(kal_dir at) { return said(shape(at)); }

}  // namespace

E2E Xfs__AVersionLittleApartIsOneLayerOverTheLast{"Xfs.AVersionLittleApartIsOneLayerOverTheLast", tag{"layer"},
                                                  clause{"XFS-LAYER"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    fill(w.project.get(), 60);
    const auto first = w.record();
    const auto one = w.derive(first, "one");
    const auto as_first = held_in(w.project.get());
    expect(eq(w.placed(), 60u));
    expect(laid(w).full.size() == 1 && laid(w).layers.empty());

    write(w.project.get(), "d3/f3", "another");
    const auto second = w.record();
    const auto two = w.derive(second, "two");
    // One file was written, in one layer over the one there was.
    expect(eq(w.placed(), 61u));
    expect(laid(w).full.size() == 1 && laid(w).layers.size() == 1);
    expect(eq(held_in(two.directory()), held_in(w.project.get())));
    expect(eq(held_in(one.directory()), as_first));
    expect(must(w.store.usage()).frozen.count > 60u);
    auto scope = w.scope();
    const auto frozen = must(scope.freeze(second));
    expect(eq(held_in(frozen.get()), held_in(w.project.get())));
    static_cast<void>(w.derive(second, "again"));
    expect(eq(w.placed(), 61u));

    // A layer stands on the full one, never on a layer: the next one holds what differs from the full one.
    write(w.project.get(), "d4/f4", "another");
    const auto third = w.record();
    const auto three = w.derive(third, "three");
    expect(eq(w.placed(), 63u));
    const auto now = laid(w);
    expect(fatal(now.full.size() == 1 && now.layers.size() == 2));
    expect(base_in(now.layers[0]) == now.full[0] && base_in(now.layers[1]) == now.full[0]);
    expect(eq(held_in(three.directory()), held_in(w.project.get())));
}};

E2E Xfs__ALayerHoldsEveryKindOfChange{"Xfs.ALayerHoldsEveryKindOfChange", tag{"layer"}, clause{"XFS-LAYER"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    const auto at = w.project.get();
    fill(at, 300);
    write(at, "to-change", "one");
    write(at, "to-remove", "gone soon");
    write(at, "gone/deep/er", "gone soon");
    write(at, "becomes-directory", "a file");
    write(at, "becomes-file/inside", "a directory");
    write(at, "moves/a", "a");
    write(at, "run", "true\n");
    write(at, "stops-running", "true\n");
    const bool links = can_link(at), rights = volume_has(at, kal::fs::executable);
    if (links) {
        make_link(at, "points", "to-change");
        make_link(at, "becomes-a-file", "to-change");
        write(at, "becomes-a-link", "a file");
    }
    if (rights) set_executable(at, "stops-running");
    const auto first = w.record();
    const auto one = w.derive(first, "one");
    const auto as_first = held_in(at);
    const auto placed = w.placed();

    write(at, "to-change", "two");
    remove(at, "to-remove");
    remove(at, "gone");
    write(at, "new/deep/er", "added");
    make_dirs(at, "new/empty");
    remove(at, "becomes-directory");
    write(at, "becomes-directory/inside", "in it");
    remove(at, "becomes-file");
    write(at, "becomes-file", "now a file");
    remove(at, "moves");
    write(at, "moved/a", "a");
    if (rights) set_executable(at, "run");
    remove(at, "stops-running");
    write(at, "stops-running", "true\n");
    if (links) {
        remove(at, "points");
        make_link(at, "points", "to-remove");
        remove(at, "becomes-a-file");
        write(at, "becomes-a-file", "a file now");
        remove(at, "becomes-a-link");
        make_link(at, "becomes-a-link", "to-change");
    }
    const auto second = w.record();
    const auto two = w.derive(second, "two");
    expect(laid(w).full.size() == 1 && laid(w).layers.size() == 1);
    // to-change, new/deep/er, becomes-directory/inside, becomes-file, moved/a, run, stops-running, becomes-a-file.
    expect(w.placed() - placed <= 8u) << w.placed() - placed;
    expect(eq(held_in(two.directory()), held_in(at)));
    expect(eq(held_in(one.directory()), as_first));
    auto scope = w.scope();
    const auto frozen = must(scope.freeze(second));
    expect(eq(held_in(frozen.get()), held_in(at)));
}};

// What a branch is not shown is not in its layer either.
E2E Xfs__ALayerShowsWhatItsBranchDoes{"Xfs.ALayerShowsWhatItsBranchDoes", tag{"layer"}, clause{"XFS-LAYER"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    fill(w.project.get(), 60);
    write(w.project.get(), "secrets/key", "one");
    const xfs::Hidden hidden {{"secrets", "d5"}, {}, {}};
    auto scope = w.scope();
    static_cast<void>(must(scope.derive(w.record(), "one", hidden, std::nullopt, Way::apart)));
    write(w.project.get(), "secrets/key", "two");
    write(w.project.get(), "secrets/other", "new");
    write(w.project.get(), "d5/f0", "another");
    write(w.project.get(), "d1/f1", "another");
    const auto two = must(scope.derive(w.record(), "two", hidden, std::nullopt, Way::apart));
    expect(laid(w).full.size() == 1 && laid(w).layers.size() == 1);
    expect(eq(w.placed(), 51u));    // the fifty files shown, and the one of them that changed
    expect(!there(two.directory(), "secrets") && !there(two.directory(), "d5"));
    expect(eq(read(two.directory(), "d1/f1"), std::string{"another"}));
}};

// One that leaves nothing out is laid out once for all who ask, whatever they would leave out; and so is what comes after it a
// layer for each of them.
E2E Xfs__OneLaidOutIsTheBaseForAllWhoAsk{"Xfs.OneLaidOutIsTheBaseForAllWhoAsk", tag{"layer"}, clause{"XFS-LAYER"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    fill(w.project.get(), 50);
    const xfs::Hidden hides {{"secret"}, {}, {}};
    const auto asks = [&](std::string_view branch) {
        const auto version = w.record();
        static_cast<void>(must(w.scope().freeze(version)));
        const auto work = must(w.scope().derive(version, branch, hides, std::nullopt, Way::apart));
        expect(eq(held_in(work.directory()), held_in(w.project.get())));
    };
    asks("one");
    expect(eq(w.placed(), 50u));
    write(w.project.get(), "d3/f3", "changed");
    asks("two");
    expect(eq(w.placed(), 52u));
    w.reopen();
    write(w.project.get(), "d3/f3", "changed once more");
    asks("three");
    expect(eq(w.placed(), 2u));
}};

E2E Xfs__WhatDiffersTooMuchIsLaidOutInFull{"Xfs.WhatDiffersTooMuchIsLaidOutInFull", tag{"layer"}, clause{"XFS-LAYER"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    fill(w.project.get(), 40);    // with their directories 44 names
    static_cast<void>(w.derive(w.record(), "one"));
    for (int i = 0; i < 4; ++i) write(w.project.get(), std::format("d0/f{}", i), "another");
    static_cast<void>(w.derive(w.record(), "two"));
    expect(laid(w).full.size() == 1 && laid(w).layers.size() == 1 && eq(w.placed(), 44u));
    // A fifth: more than a tenth of all the names.
    write(w.project.get(), "d0/f4", "another");
    const auto three = w.derive(w.record(), "three");
    expect(laid(w).full.size() == 2 && laid(w).layers.size() == 1 && eq(w.placed(), 84u));
    expect(eq(held_in(three.directory()), held_in(w.project.get())));
    // The next one stands on the one laid out last.
    write(w.project.get(), "d0/f5", "another");
    static_cast<void>(w.derive(w.record(), "four"));
    expect(laid(w).full.size() == 2 && laid(w).layers.size() == 2 && eq(w.placed(), 85u));
}};

E2E Xfs__MoreNamesThanALayerTakes{"Xfs.MoreNamesThanALayerTakes", tag{"layer"}, clause{"XFS-LAYER"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    const auto files = static_cast<int>(xfs::kLayerNames);
    for (int i = 0; i < files * 11; ++i) write(w.project.get(), std::format("d{}/f{}", i / 500, i % 500), "as it was\n");
    auto scope = w.scope();
    static_cast<void>(must(scope.freeze(w.record())));
    for (int i = 0; i <= files; ++i) write(w.project.get(), std::format("d{}/f{}", i / 500, i % 500), "another\n");
    static_cast<void>(must(scope.freeze(w.record())));
    expect(laid(w).full.size() == 2 && laid(w).layers.empty());
}};

E2E Xfs__ALayerServesAgainAfterTheStoreWasClosed{"Xfs.ALayerServesAgainAfterTheStoreWasClosed", tag{"layer"},
                                                 clause{"XFS-LAYER-HELD"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    fill(w.project.get(), 60);
    static_cast<void>(w.derive(w.record(), "one"));
    write(w.project.get(), "d1/f1", "another");
    const auto second = w.record();
    auto two = w.derive(second, "two");
    write(two.directory(), "d2/f2", "of two");
    remove(two.directory(), "d2/f3");
    auto three = w.derive(second, "three");
    write(three.directory(), "d2/f2", "of three");
    two = {};
    three = {};

    w.reopen();
    const auto before = laid(w).layers;
    two = must(w.scope().working("two"));
    // Nothing was written: the layer there was is the one it reads.
    expect(eq(w.placed(), 0u));
    expect(laid(w).layers == before);
    expect(eq(read(two.directory(), "d2/f2"), std::string{"of two"}) && !there(two.directory(), "d2/f3"));

    // Somebody still has the directory of one branch, as a program started before a restart does: the layer is theirs, where
    // they read through it.
    const unsigned more = shows_through() ? 1 : 0;
    Dir theirs = given(two.directory());
    two = {};
    w.reopen();
    auto four = w.derive(second, "four");
    expect(eq(w.placed(), more));
    expect(eq(laid(w).layers.size(), before.size() + more));
    expect(eq(held_in(four.directory()), held_in(w.project.get())));
    // And a branch that stood on that layer is opened over one that holds the same.
    four = {};
    w.reopen();
    three = must(w.scope().working("three"));
    expect(eq(read(three.directory(), "d2/f2"), std::string{"of three"}));
    expect(eq(read(three.directory(), "d1/f1"), std::string{"another"}));
    auto changes = must(three.changes()).changes;
    expect(eq(changes.size(), 1u));
    // Theirs goes on as it was.
    expect(eq(read(theirs.get(), "d2/f2"), std::string{"of two"}) && eq(read(theirs.get(), "d1/f1"), std::string{"another"}));
    const auto busy = w.scope().working("two");
    expect(!busy && busy.error().cause == xfs::Cause::busy);
    theirs = Dir{};
    two = must(w.scope().working("two"));
    expect(eq(read(two.directory(), "d2/f2"), std::string{"of two"}) && eq(must(two.changes()).changes.size(), 2u));
}};

namespace {

// Runs a shell with `work` as its directory and answers its status; nothing where no shell can be started here.
std::optional<int> run_shell(kal_dir work, const std::string& script) {
    const auto found = mcpplibs::os::fs::locate("/bin/sh");
    if (!found) return std::nullopt;
    const kal_dir base {static_cast<kal_uintptr>(found->directory)};
    if (!there(base, found->relative)) return std::nullopt;
    const std::array<std::string, 3> words {"sh", "-c", script};
    const std::string path = "PATH=/usr/bin:/bin";
    std::array<const char*, 3> argv {words[0].data(), words[1].data(), words[2].data()};
    std::array<kal_uintptr, 3> lengths {words[0].size(), words[1].size(), words[2].size()};
    const char* envp = path.data();
    const kal_uintptr envp_length = path.size();
    const kal_spawn how {base, work, nullptr, nullptr, 0, 0};
    const kal_spawn_streams streams {};
    kal_process process {};
    if (kal_process_spawn(&how, found->relative.data(), found->relative.size(), argv.data(), lengths.data(), argv.size(),
                          &envp, &envp_length, 1, &streams, &process) != kal_ok)
        return std::nullopt;
    int status = -1, terminated = 0;
    must_ok(kal_process_wait(process, &status, &terminated), "waiting for the shell");
    kal::process::close(process);
    return terminated != 0 ? 128 + terminated : status;
}

}  // namespace

// What a program sees that is started in the branch, with no handle of this one's but that of its directory.
E2E Xfs__AProgramStartedInABranchOverALayerWorksThere{"Xfs.AProgramStartedInABranchOverALayerWorksThere", tag{"layer"},
                                                      clause{"XFS-LAYER-PROGRAM"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    const auto at = w.project.get();
    if (!volume_has(at, kal::fs::executable)) skip("this volume keeps no right to execute");
    fill(at, 100);
    write(at, "tool", "#!/bin/sh\necho first\n");
    set_executable(at, "tool");
    write(at, "dir/kept", "of the full one\n");
    write(at, "dir/changed", "as it was\n");
    write(at, "dir/removed", "as it was\n");
    static_cast<void>(w.derive(w.record(), "one"));
    write(at, "dir/changed", "in the layer\n");
    write(at, "dir/added", "in the layer\n");
    remove(at, "dir/removed");
    write(at, "tool", "#!/bin/sh\necho second\n");
    set_executable(at, "tool");
    const auto second = w.record();
    auto work = w.derive(second, "two");
    expect(fatal(laid(w).layers.size() == 1));

    const std::string script = R"sh(set -e
test "$(cat dir/kept)" = "of the full one"
test "$(cat dir/changed)" = "in the layer"
test "$(cat dir/added)" = "in the layer"
test ! -e dir/removed
test "$(./tool)" = second
echo written > dir/kept
echo appended >> dir/changed
rm dir/added d1/f1
rm -r d2
mkdir d2
echo new > d2/new
rm -r d3
echo file > d3
echo '#!/bin/sh
echo made here' > made
chmod +x made
test "$(./made)" = "made here"
chmod -x tool
mv d4 moved
test "$(cat moved/f4)" = "file 44"
)sh";
    const auto status = run_shell(work.directory(), script);
    if (!status) skip("no shell can be started here");
    expect(eq(*status, 0));
    const auto in = work.directory();
    expect(eq(read(in, "dir/kept"), std::string{"written\n"}));
    expect(eq(read(in, "dir/changed"), std::string{"in the layer\nappended\n"}));
    expect(!there(in, "dir/added") && !there(in, "d1/f1") && !there(in, "d4") && there(in, "moved/f4"));
    expect(eq(read(in, "d2/new"), std::string{"new\n"}) && !there(in, "d2/f0") && eq(read(in, "d3"), std::string{"file\n"}));
    expect(node(in, "made").executable && !node(in, "tool").executable);
    const auto changes = must(work.changes()).changes;
    // Ten files of d2, of d3 and of d4 each gone or moved, and what was made.
    expect(std::ranges::any_of(changes, [](const xfs::Change& c) { return c.path == "moved/f4"; }));
    expect(std::ranges::none_of(changes, [](const xfs::Change& c) { return c.path == "d5/f0"; }));
    static_cast<void>(must(work.commit("by the program")));
    expect(must(work.changes()).changes.empty());
    // The layer and the full one are as they were.
    auto scope = w.scope();
    const auto frozen = must(scope.freeze(second));
    expect(eq(held_in(frozen.get()), held_in(at)));
}};

E2E Xfs__ALayerKeepsTheFullOneItStandsOn{"Xfs.ALayerKeepsTheFullOneItStandsOn", tag{"layer"}, clause{"XFS-LAYER-HELD"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    fill(w.project.get(), 60);
    const auto first = w.record();
    auto one = w.derive(first, "one");
    write(w.project.get(), "d1/f1", "another");
    const auto second = w.record();
    auto two = w.derive(second, "two");
    must(one.discard());
    one = {};
    static_cast<void>(must(w.store.collect()));
    expect(laid(w).full.size() == 1 && laid(w).layers.size() == 1);
    expect(eq(held_in(two.directory()), held_in(w.project.get())));
    // A program that outlives its branch still reads through the layer: it stays. A copy went with its branch.
    Dir theirs = given(two.directory());
    must(two.discard());
    two = {};
    static_cast<void>(must(w.store.collect()));
    if (shows_through()) {
        expect(laid(w).full.size() == 1 && laid(w).layers.size() == 1);
        expect(eq(read(theirs.get(), "d1/f1"), std::string{"another"}) && eq(read(theirs.get(), "d2/f2"), std::string{"file 22\n"}));
    }
    theirs = Dir{};
    static_cast<void>(must(w.store.collect()));
    expect(laid(w).full.empty() && laid(w).layers.empty());
}};

// A layer says that it is whole; one that does not is never read, and goes.
E2E Xfs__ALayerCutShortIsNotUsed{"Xfs.ALayerCutShortIsNotUsed", tag{"layer"}, clause{"XFS-LAYER-HELD"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    fill(w.project.get(), 60);
    static_cast<void>(w.derive(w.record(), "one"));
    write(w.project.get(), "d1/f1", "another");
    const auto second = w.record();
    static_cast<void>(w.derive(second, "two"));
    const auto made = laid(w).layers;
    expect(fatal(made.size() == 1));
    // An end before the last step: what is in it is not to be told from half of what should be.
    const auto layer = "frozen/" + made[0];
    w.store = xfs::Store{};
    remove(w.store_at.get(), layer + "/ready");
    write(w.store_at.get(), layer + "/kept/changes/d1/f1", "half");
    w.store = must(xfs::Store::open(w.store_at.get()));
    auto scope = w.scope();
    const auto frozen = must(scope.freeze(second));
    expect(eq(held_in(frozen.get()), held_in(w.project.get())));
    expect(eq(laid(w).layers.size(), 2u));
    static_cast<void>(must(w.store.collect()));
    // Two is a branch on the one that was cut short, which stays only as long as a branch names it.
    auto two = must(scope.working("two"));
    expect(eq(held_in(two.directory()), held_in(w.project.get())));
    static_cast<void>(must(w.store.collect()));
    expect(!std::ranges::contains(laid(w).layers, made[0]));
    // A full one cut short is under a name of its own until it is whole.
    write(w.store_at.get(), "frozen/" + std::string(64, 'a') + ".new/x", "half");
    static_cast<void>(must(w.store.collect()));
    expect(std::ranges::all_of(laid(w).full, [](const std::string& name) { return !name.ends_with(".new"); }));
}};

namespace {

// A store whose contents can stop being given, as when the program ends in the middle of laying out.
class Ending final : public xfs::Storage {
public:
    explicit Ending(std::shared_ptr<xfs::Storage> real) : real_(std::move(real)) {}
    std::atomic<int> left { -1 };    // contents it still gives; below nought: all

    xfs::Result<xfs::Stored> put(xfs::Shelf s, xfs::Source& from, const xfs::Meta& meta) override {
        return real_->put(s, from, meta);
    }
    xfs::Result<std::optional<std::uint64_t>> size(xfs::Shelf s, const xfs::ContentId& id) override { return real_->size(s, id); }
    xfs::Result<std::unique_ptr<xfs::Source>> get(xfs::Shelf s, const xfs::ContentId& id) override {
        if (s == xfs::Shelf::contents && left >= 0 && left-- <= 0)
            return std::unexpected(xfs::Error{xfs::Cause::io, "no more is given"});
        return real_->get(s, id);
    }
    xfs::Result<std::vector<xfs::ContentId>> list(xfs::Shelf s) override { return real_->list(s); }
    xfs::Result<void> remove(xfs::Shelf s, const xfs::ContentId& id) override { return real_->remove(s, id); }
    xfs::Result<std::optional<std::string>> read(std::string_view name) override { return real_->read(name); }
    xfs::Result<void> write(std::string_view name, std::string_view value) override { return real_->write(name, value); }
    xfs::Result<void> erase(std::string_view name) override { return real_->erase(name); }
    xfs::Result<std::vector<std::string>> names(std::string_view under) override { return real_->names(under); }

private:
    std::shared_ptr<xfs::Storage> real_;
};

}  // namespace

E2E Xfs__AnEndWhileLayingOutLeavesNothingThatIsUsed{"Xfs.AnEndWhileLayingOutLeavesNothingThatIsUsed", tag{"layer"},
                                                    clause{"XFS-LAYER-HELD"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    const Dir area = scratch("area"), project = scratch("project");
    const auto storage = std::make_shared<Ending>(xfs::memory_storage());
    auto store = must(xfs::Store::with(storage, area.get()));
    auto scope = must(store.scope("project"));
    fill(project.get(), 100);
    const auto first = must(scope.record(project.get(), "1")).version;
    // In the middle of a full one.
    storage->left = 40;
    expect(!scope.freeze(first));
    storage->left = -1;
    {
        const auto frozen = must(scope.freeze(first));
        expect(eq(held_in(frozen.get()), held_in(project.get())));
    }
    // In the middle of a layer.
    for (int i = 0; i < 5; ++i) write(project.get(), std::format("d2/f{}", i), std::format("another {}", i));
    const auto second = must(scope.record(project.get(), "2")).version;
    storage->left = 2;
    expect(!scope.freeze(second));
    storage->left = -1;
    const auto frozen = must(scope.freeze(second));
    expect(eq(held_in(frozen.get()), held_in(project.get())));
}};

namespace {

bool rename(kal_dir base, const std::string& from, const std::string& to) {
    const auto a = support::at(base, from);
    const auto b = support::at(base, to, true);
    return a && b
        && kal_fs_rename(a->dir.get(), a->name.data(), a->name.size(), b->dir.get(), b->name.data(), b->name.size()) == kal_ok;
}

// One change of any kind to what is under `hot/`.
void change(kal_dir at, std::mt19937& chance, bool links, bool rights, int round) {
    const auto draw = [&](std::size_t of) { return static_cast<std::size_t>(chance() % of); };
    if (!there(at, "hot")) make_dirs(at, "hot");
    const auto hot = open(at, "hot");
    std::vector<std::string> files, directories, all;
    for (const auto& [path, what] : shape(hot.get())) {
        all.push_back("hot/" + path);
        if (what == "d") directories.push_back("hot/" + path);
        else if (!what.starts_with("l ")) files.push_back("hot/" + path);
    }
    const auto one = [&](const std::vector<std::string>& of) { return of[draw(of.size())]; };
    const auto fresh = [&] {
        const std::string under = !directories.empty() && draw(2) == 0 ? one(directories) : "hot";
        return std::format("{}/n{}", under, round);
    };
    const auto kind = draw(9);
    if (all.size() > 30 || (kind == 0 && !all.empty())) remove(at, one(all));
    else if (kind == 1 && !files.empty()) write(at, one(files), std::format("changed {}", draw(4)));
    else if (kind == 2 && !all.empty()) static_cast<void>(rename(at, one(all), std::format("hot/r{}", round)));
    else if (kind == 3 && !directories.empty()) {
        const auto name = one(directories);
        remove(at, name);
        write(at, name, "where a directory was");
    } else if (kind == 4 && !files.empty()) {
        const auto name = one(files);
        remove(at, name);
        write(at, name + "/inside", "where a file was");
    } else if (kind == 5 && rights && !files.empty()) {
        const auto name = one(files);
        const bool was = node(at, name).executable;
        const auto bytes = read(at, name);
        remove(at, name);
        write(at, name, bytes);
        if (!was) set_executable(at, name);
    } else if (kind == 6 && links) {
        const auto name = fresh();
        if (!there(at, name)) make_link(at, name, std::format("target-{}", draw(3)));
    } else if (kind == 7) {
        make_dirs(at, fresh());
    } else {
        const auto name = fresh();
        if (!there(at, name)) write(at, name, std::format("new {}", draw(5)));
    }
}

}  // namespace

// Whatever follows whatever, a version laid out as a layer holds what one laid out in full holds.
E2E Xfs__LayersHoldWhatFullOnesDo{"Xfs.LayersHoldWhatFullOnesDo", tag{"layer"}, clause{"XFS-LAYER"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    const auto at = w.project.get();
    fill(at, 120);
    const bool links = can_link(at), rights = volume_has(at, kal::fs::executable);
    std::mt19937 chance {20'261'226};
    std::size_t layered = 0;
    for (int round = 0; round < 1000; ++round) {
        if (round % 211 == 210) w.reopen();    // while nothing of the store is held
        for (std::size_t i = chance() % 3; i + 1 != 0; --i) change(at, chance, links, rights, round * 4 + static_cast<int>(i));
        const auto version = w.record();
        auto scope = w.scope();
        const auto before = laid(w).layers.size();
        {
            auto work = w.derive(version, "agent");
            const auto expected = held_in(at);
            const auto found = held_in(work.directory());
            expect(fatal(found == expected)) << "round " << round << "\n" << found << "expected\n" << expected;
            if (round % 101 == 100) expect(must(work.changes()).changes.empty()) << "round " << round;
        }
        must(scope.drop("agent"));
        layered += laid(w).layers.size() > before ? 1 : 0;
        if (round % 97 == 96) {
            // The same version laid out by a store that has nothing laid out.
            World other;
            auto elsewhere = other.scope();
            const auto same = must(elsewhere.record(at, "v")).version;
            const auto full = must(elsewhere.freeze(same));
            expect(laid(other).layers.empty());
            const auto frozen = must(scope.freeze(version));
            expect(fatal(eq(held_in(frozen.get()), held_in(full.get())))) << "round " << round;
        }
        if (round % 151 == 150) static_cast<void>(must(w.store.collect()));
    }
    // Most of them were layers, or nothing was tried.
    expect(layered > 500u) << layered;
}};

namespace {

// What a caller that keeps the last ones for a week passes.
const xfs::Keeping kWeek {std::chrono::days{7}, std::uint64_t{10} << 30, 0};

// How many are in use, stay without that, and go.
std::string said(const std::vector<xfs::LaidOut>& all) {
    std::size_t used = 0, kept = 0, gone = 0;
    for (const auto& one : all) ++(one.in_use ? used : one.stays ? kept : gone);
    return std::format("{} in use, {} kept, {} going", used, kept, gone);
}

}  // namespace

E2E Xfs__TheLastOneStaysForTheNext{"Xfs.TheLastOneStaysForTheNext", tag{"keep"}, clause{"XFS-KEEP"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    fill(w.project.get(), 100);
    static_cast<void>(w.derive(w.record(), "one"));
    write(w.project.get(), "d1/f1", "second");
    static_cast<void>(w.derive(w.record(), "two"));
    write(w.project.get(), "d2/f2", "third");
    {
        const auto three = w.derive(w.record(), "three");
        // What a branch reads is in use, and so is what that stands on; of the rest the layer used last would stay.
        must(w.scope().drop("one"));
        must(w.scope().drop("two"));
        expect(eq(said(must(w.store.laid_out(kWeek))), std::string{"2 in use, 0 kept, 1 going"}));
        expect(eq(said(must(w.store.laid_out())), std::string{"2 in use, 0 kept, 1 going"}));
    }
    must(w.scope().drop("three"));
    const auto asked = must(w.store.laid_out(kWeek));
    expect(eq(said(asked), std::string{"0 in use, 2 kept, 1 going"}));
    expect(std::ranges::all_of(asked, [](const xfs::LaidOut& one) { return one.scope == "project" && one.bytes != 0; }));
    // Asking removes nothing.
    expect(laid(w).full.size() == 1 && laid(w).layers.size() == 2);
    static_cast<void>(must(w.store.collect(kWeek)));
    expect(laid(w).full.size() == 1 && laid(w).layers.size() == 1);
    // The next one is a layer over what stayed, after the store was closed too.
    w.reopen();
    write(w.project.get(), "d3/f3", "fourth");
    const auto four = w.derive(w.record(), "four");
    expect(eq(w.placed(), 3u));    // the three that differ from the full one
    expect(eq(held_in(four.directory()), held_in(w.project.get())));
}};

E2E Xfs__WhatIsKeptIsWithinTheCallersLimits{"Xfs.WhatIsKeptIsWithinTheCallersLimits", tag{"keep"}, clause{"XFS-KEEP"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    World w;
    const Dir other = scratch("other");
    fill(w.project.get(), 40);
    fill(other.get(), 50);
    auto first = w.scope();
    auto second = must(w.store.scope("second"));
    const auto a = w.record();
    const auto b = must(second.record(other.get(), "b")).version;
    static_cast<void>(must(first.freeze(a)));
    static_cast<void>(must(second.freeze(b)));
    static_cast<void>(must(first.freeze(a)));    // used again: the second is now the one unused longest

    const auto all = must(w.store.laid_out(kWeek));
    expect(fatal(eq(said(all), std::string{"0 in use, 2 kept, 0 going"})));
    const auto of = [&](const std::string& scope) {
        return std::ranges::find(all, scope, &xfs::LaidOut::scope)->bytes;
    };
    expect(eq(of("project"), 40 * 4096u) && eq(of("second"), 50 * 4096u));

    const auto stays = [&](const xfs::Keeping& keeping) {
        std::set<std::string> of;
        for (const auto& one : must(w.store.laid_out(keeping)))
            if (one.stays) of.insert(one.scope + " ");
        return of | std::views::join | std::ranges::to<std::string>();
    };
    auto limit = kWeek;
    limit.bytes = 89 * 4096;    // one byte short of both, whichever way it is counted
    expect(eq(stays(limit), std::string{"project "}));
    limit.bytes = 39 * 4096;
    expect(eq(stays(limit), std::string{}));
    limit = kWeek;
    limit.age = std::chrono::nanoseconds{1};
    expect(eq(stays(limit), std::string{}));
    limit = kWeek;
    limit.of_free_percent = 1;    // of what is free, however full the volume is: both are far less
    expect(eq(stays(limit), std::string{"project second "}));
    expect(eq(stays({}), std::string{}));

    limit = kWeek;
    limit.bytes = 89 * 4096;
    static_cast<void>(must(w.store.collect(limit)));
    expect(eq(laid(w).full.size(), 1u));
    // A scope that is forgotten keeps nothing.
    expect(must(w.store.forget("project")));
    static_cast<void>(must(w.store.collect(kWeek)));
    expect(laid(w).full.empty() && laid(w).layers.empty());
}};

// What a kept one was made from is what the next is told from: it stays though the history no longer needs it. In
// memory, where what is removed is gone at once.
E2E Xfs__WhatIsKeptCanStillBeToldApart{"Xfs.WhatIsKeptCanStillBeToldApart", tag{"keep"}, clause{"XFS-KEEP"}, [] {
    if (!keeps_apart()) skip("changes are not kept apart here: no version is laid out to be read");
    const Dir area = scratch("area"), project = scratch("project");
    auto store = must(xfs::Store::with(xfs::memory_storage(), area.get()));
    xfs::Rules rules;
    rules.keep = 1;    // of the records only the last
    auto scope = must(store.scope("short", rules));
    fill(project.get(), 100);
    static_cast<void>(must(scope.freeze(must(scope.record(project.get(), "1")).version)));
    write(project.get(), "d1/f1", "second");
    const auto second = must(scope.record(project.get(), "2")).version;
    expect(must(store.collect(kWeek)).versions.count != 0u);
    const auto frozen = must(scope.freeze(second));
    expect(eq(store.work().placed, 101u));
    expect(eq(held_in(frozen.get()), held_in(project.get())));
}};
