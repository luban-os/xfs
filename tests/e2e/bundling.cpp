// luban.xfs: versions that go from one store to another as one row of bytes.
import std;
import luban.xfs;
import luban.xfs.test.support;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
using namespace support;
namespace xfs = luban::xfs;

namespace {

struct World {
    Dir        store_at = scratch("store");
    Dir        project  = scratch("project");
    xfs::Store store    = must(xfs::Store::open(store_at.get()));
    xfs::Scope scope    = must(store.scope("p"));

    xfs::Version record(std::string label) { return must(scope.record(project.get(), std::move(label))).version; }
};

std::string bundled(xfs::Scope& scope, std::vector<xfs::ContentId> holds, std::vector<xfs::ContentId> has = {}) {
    std::string out;
    const auto done = must(scope.bundle(holds, has, [&](std::span<const std::byte> bytes) -> xfs::Result<void> {
        out.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return {};
    }));
    expect(eq(done.bytes, out.size()));
    return out;
}

// In pieces of whatever size they come.
class Pieces final : public xfs::Source {
public:
    Pieces(std::string_view bytes, unsigned seed) : rest_(bytes), random_(seed) {}
    xfs::Result<std::size_t> read(std::span<std::byte> into) override {
        const auto n = std::min({rest_.size(), into.size(), std::size_t{1} + random_() % 5000});
        std::memcpy(into.data(), rest_.data(), n);
        rest_.remove_prefix(n);
        return n;
    }

private:
    std::string_view rest_;
    std::mt19937     random_;
};

xfs::Result<xfs::Unbundled> take(xfs::Scope& scope, std::string_view bytes, std::uint64_t most = 100 << 20) {
    Pieces from {bytes, 7};
    return scope.unbundle(from, most);
}

}  // namespace

UTest Xfs__VersionsGoFromOneStoreToAnother{"Xfs.VersionsGoFromOneStoreToAnother", clause{"XFS-BUNDLE"}, [] {
    World here, there;
    write(here.project.get(), "src/a", "one\n"), write(here.project.get(), "src/deep/b", std::string(300'000, 'b')), write(here.project.get(), "empty", "");
    if (can_link(here.project.get())) make_link(here.project.get(), "to a", "src/a");
    const auto first = here.record("first");
    write(here.project.get(), "src/a", "two\n");
    const auto second = here.record("second");
    const auto before = shape(here.project.get());

    const auto all  = bundled(here.scope, {second.id});
    const auto took = must(take(there.scope, all));
    expect(eq(took.holds.size(), 1uz) && took.holds.front() == second && eq(took.came.bytes, all.size()));
    auto work = must(there.scope.derive(took.holds.front(), "work"));
    must(there.scope.keep("first", must(there.scope.version(first.id))));    // those before it came as well
    static_cast<void>(must(there.store.collect()));
    expect(shape(work.directory()) == before) << "the same directory, and it is there after what nothing names was collected";

    // Worked on there, and brought back: what is known is not sent again.
    write(work.directory(), "src/a", "three\n");
    const auto third = must(work.commit("third")).version;
    const auto back  = bundled(there.scope, {third.id}, {second.id, xfs::ContentId::of("of nobody")});
    expect(back.size() < 2000 && !back.contains(std::string(32, 'b'))) << back.size();    // fewer are in a digest by chance
    const auto came = must(take(here.scope, back));
    const auto again = must(here.scope.derive(came.holds.front(), "came"));
    expect(read(again.directory(), "src/a") == "three\n" && eq(read(again.directory(), "src/deep/b").size(), 300'000uz));
    // With nothing to send it is a row all the same.
    expect(must(take(here.scope, bundled(there.scope, {third.id}, {third.id}))).holds.front() == third);
}};

UTest Xfs__ARowThatIsNotWholeNamesNothing{"Xfs.ARowThatIsNotWholeNamesNothing", clause{"XFS-BUNDLE"}, [] {
    World here;
    for (int i = 0; i < 12; ++i) write(here.project.get(), std::format("d{}/f{}", i % 3, i), std::format("{}\n", i));
    const auto first = here.record("first");
    write(here.project.get(), "d1/f1", "changed\n");
    const auto second = here.record("second");
    const auto whole  = bundled(here.scope, {second.id}), part = bundled(here.scope, {second.id}, {first.id});

    World there;
    // What it rests on is not here.
    const auto lacks = take(there.scope, part);
    expect(!lacks && lacks.error().cause == xfs::Cause::damaged) << (lacks ? "" : lacks.error().what);
    expect(!there.scope.version(second.id));
    for (const auto n : {0uz, 5uz, whole.size() / 3, whole.size() - 1}) expect(!take(there.scope, whole.substr(0, n))) << n;
    expect(!take(there.scope, whole + "x") && !take(there.scope, whole, whole.size() - 1));
    // Any byte of it is another: it is refused, or says the same in all that counts.
    std::mt19937 random {20261227};
    int refused = 0;
    for (int i = 0; i < 400; ++i) {
        World one;
        auto  changed = whole;
        const auto at = random() % changed.size();
        changed[at]   = static_cast<char>(changed[at] ^ (1 << random() % 8));
        const auto took = take(one.scope, changed);
        refused += !took;
        expect(!took || took->holds.front() == second) << at;
    }
    expect(eq(refused, 400)) << "no byte of it can be another";
    const auto later = take(there.scope, "luban-xfs-bundle 2\n");
    expect(!later && later.error().cause == xfs::Cause::newer);
    // And nothing of what was refused is left once it is collected.
    static_cast<void>(must(there.store.collect()));
    expect(must(there.store.usage()).contents == xfs::Amount{});
    expect(take(there.scope, whole).has_value());
}};
