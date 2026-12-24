// luban.xfs: names of contents, a directory as data, and what differs between two directories.
import std;
import luban.xfs;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
namespace xfs = luban::xfs;
using xfs::ContentId, xfs::Entry, xfs::Kind, xfs::Tree, xfs::What;

namespace {

// Trees by what they are called, and how often one was asked for.
struct Shelf {
    std::map<ContentId, std::shared_ptr<const Tree>> trees;
    int asked { 0 };

    ContentId put(Tree t) {
        auto id = t.id();
        trees[id] = std::make_shared<const Tree>(std::move(t));
        return id;
    }
    xfs::TreeSource source() {
        return [this](const ContentId& id) {
            ++asked;
            const auto at = trees.find(id);
            return at == trees.end() ? nullptr : at->second;
        };
    }
};

Entry file(std::string_view bytes, std::int64_t time = 1, bool run = false) {
    return {Kind::file, ContentId::of(bytes), bytes.size(), time, run};
}
Entry link(std::string_view target) { return {Kind::link, ContentId::of(target), target.size(), 1, false}; }
Entry directory(ContentId tree) { return {Kind::directory, std::move(tree), 0, 1, false}; }

Tree tree(std::vector<std::pair<std::string, Entry>> names) {
    Tree t;
    for (auto& [name, entry] : names) expect(t.add(std::move(name), std::move(entry)));
    return t;
}

std::vector<std::string> said(const std::vector<xfs::Change>& changes) {
    std::vector<std::string> out;
    for (const auto& c : changes) out.push_back(std::format("{} {}", xfs::name_of(c.what), c.path));
    return out;
}

}  // namespace

UTest Xfs__ContentsAreCalledByTheirDigest{"Xfs.ContentsAreCalledByTheirDigest", tag{"xfs"}, clause{"XFS-CONTENT-NAMES"}, [] {
    // FIPS 180-4's examples, and lengths around the end of a block.
    const std::vector<std::pair<std::string, std::string>> known {
        {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
         "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
        {std::string(1'000'000, 'a'), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"}};
    for (const auto& [bytes, digest] : known) expect(eq(ContentId::of(bytes).text(), "sha256:" + digest));

    std::set<ContentId> names;
    for (std::size_t n = 50; n < 140; ++n) names.insert(ContentId::of(std::string(n, 'x')));
    expect(eq(names.size(), std::size_t{90}));
}};

UTest Xfs__ANameOfContentsIsReadStrictly{"Xfs.ANameOfContentsIsReadStrictly", tag{"xfs"}, clause{"XFS-CONTENT-NAMES"}, [] {
    const auto id = ContentId::of("abc");
    expect(ContentId::parse(id.text()) == id);
    expect(ContentId{}.empty());
    for (const auto& wrong : {std::string{}, std::string{"sha256:"}, "sha512:" + id.text().substr(7), id.text() + "0",
                              id.text().substr(0, 70), "sha256:" + std::string(64, 'A'), " " + id.text().substr(1)})
        expect(!ContentId::parse(wrong).has_value()) << wrong;
}};

UTest Xfs__ADirectoryIsWrittenOneWay{"Xfs.ADirectoryIsWrittenOneWay", tag{"xfs"}, clause{"XFS-TREE-ONE-WAY"}, [] {
    const auto t = tree({{"b", file("two")}, {"a", file("one", -5, true)}, {"with a\nline's end", link("../else where")},
                         {"名字", file("")}, {"src", directory(Tree{}.id())}});
    const auto bytes = t.encode();
    const auto back  = Tree::decode(bytes);
    expect(back.has_value() && *back == t && back->id() == t.id());
    expect(eq(tree({{"a", file("one", -5, true)}, {"b", file("two")}}).id(),
              tree({{"b", file("two")}, {"a", file("one", -5, true)}}).id()));
    expect(Tree::decode(Tree{}.encode()) == Tree{});

    // Every other way to write it is refused: cut anywhere, a byte changed anywhere, lines exchanged,
    // a number with a zero before it.
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        const auto cut = Tree::decode(bytes.substr(0, n));
        expect(!cut || cut->encode() == bytes.substr(0, n)) << n;
        auto other = bytes;
        other[n] = static_cast<char>(other[n] ^ 1);
        const auto read = Tree::decode(other);
        expect(!read || (read->encode() == other && !(*read == t))) << n;
    }
    const auto one = tree({{"a", file("1")}}).encode(), two = tree({{"b", file("2")}}).encode();
    const auto head = Tree{}.encode();
    expect(Tree::decode(one + two.substr(head.size())).has_value());
    expect(!Tree::decode(two + one.substr(head.size())).has_value());
    expect(!Tree::decode(one + one.substr(head.size())).has_value());
    expect(!Tree::decode(head + "f - 01 1 " + ContentId::of("1").text() + " 1 a\n").has_value());
    expect(!Tree::decode(head + "f ? 1 1 " + ContentId::of("1").text() + " 1 a\n").has_value());
    expect(!Tree::decode("luban-xfs-tree 2\n").has_value());
}};

UTest Xfs__ANameADirectoryCannotHoldIsRefused{"Xfs.ANameADirectoryCannotHoldIsRefused", tag{"xfs"}, clause{"XFS-TREE-ONE-WAY"}, [] {
    Tree t;
    for (const auto& name : {std::string{}, std::string{"."}, std::string{".."}, std::string{"a/b"}, std::string{"/"},
                             std::string{"a\0b", 3}})
        expect(!t.add(name, file("x"))) << name;
    expect(t.add("...", file("x")) && !t.add("...", file("y")));
    expect(!t.add("no contents", Entry{}));
    expect(!t.add("a link to run", Entry{Kind::link, ContentId::of("x"), 1, 1, true}));
    expect(!t.add("a directory with a size", Entry{Kind::directory, ContentId::of("x"), 1, 1, false}));
    expect(eq(t.entries().size(), std::size_t{1}));
    expect(t.find("...") != nullptr && t.find("other") == nullptr);
}};

UTest Xfs__TheTimeIsPartOfAVersion{"Xfs.TheTimeIsPartOfAVersion", tag{"xfs"}, clause{"XFS-TREE-TIMES"}, [] {
    Shelf shelf;
    const auto was = shelf.put(tree({{"a.cpp", file("int a;", 1000)}, {"run.sh", file("true", 1)}}));
    const auto is  = shelf.put(tree({{"a.cpp", file("int a;", 2000)}, {"run.sh", file("true", 1, true)}}));
    expect(!(was == is));
    const auto changes = xfs::compare(shelf.source(), was, is);
    expect(changes.has_value() && said(*changes) == std::vector<std::string>{"attributes a.cpp", "attributes run.sh"});
    expect((*changes)[0].before->modified_ns == 1000 && (*changes)[0].after->modified_ns == 2000);
    expect(!(*changes)[1].before->executable && (*changes)[1].after->executable);
}};

UTest Xfs__EveryKindOfChangeIsListed{"Xfs.EveryKindOfChangeIsListed", tag{"xfs"}, clause{"XFS-COMPARE"}, [] {
    Shelf shelf;
    const auto deep = shelf.put(tree({{"x", file("x")}, {"y", file("y")}}));
    const auto was  = shelf.put(tree({{"changed", file("1")}, {"gone", directory(deep)}, {"kept", directory(deep)},
                                      {"link", link("here")}, {"now a file", directory(deep)}, {"src", directory(deep)}}));
    const auto in_src = shelf.put(tree({{"x", file("X")}, {"y", file("y")}, {"z", file("z")}}));
    const auto is   = shelf.put(tree({{"changed", file("2")}, {"kept", directory(deep)}, {"link", link("there")},
                                      {"new", file("n")}, {"now a file", file("f")}, {"src", directory(in_src)}}));
    const auto changes = xfs::compare(shelf.source(), was, is);
    expect(changes.has_value());
    expect(said(*changes) == std::vector<std::string>{
        "changed changed", "removed gone", "removed gone/x", "removed gone/y", "changed link", "added new",
        "replaced now a file", "removed now a file/x", "removed now a file/y", "changed src/x", "added src/z"});
    // From nothing, and to nothing, everything is listed.
    expect(eq(xfs::compare(shelf.source(), {}, deep)->size(), std::size_t{2}));
    expect(eq(xfs::compare(shelf.source(), was, {})->size(), std::size_t{14}));
}};

UTest Xfs__DirectoriesThatHoldTheSameAreNotRead{"Xfs.DirectoriesThatHoldTheSameAreNotRead", tag{"xfs"}, clause{"XFS-COMPARE"}, [] {
    Shelf shelf;
    std::vector<std::pair<std::string, Entry>> names;
    for (int i = 0; i < 200; ++i)
        names.emplace_back(std::format("d{}", i), directory(shelf.put(tree({{"f", file(std::to_string(i))}}))));
    const auto was = shelf.put(tree(names));
    names[7].second = directory(shelf.put(tree({{"f", file("other")}})));
    const auto is = shelf.put(tree(names));

    expect(xfs::compare(shelf.source(), was, was)->empty() && shelf.asked == 0);
    expect(said(*xfs::compare(shelf.source(), was, is)) == std::vector<std::string>{"changed d7/f"});
    expect(eq(shelf.asked, 4));    // both roots and both of d7

    // A tree that is not there is named, not passed over.
    const auto lost = names[7].second.content;
    shelf.trees.erase(lost);
    const auto without = xfs::compare(shelf.source(), was, is);
    expect(!without.has_value() && without.error() == lost);
}};

// Two random directories against the plain answer: every path of both, looked up on both sides.
UTest Xfs__AWalkFindsWhatALookAtEveryPathFinds{"Xfs.AWalkFindsWhatALookAtEveryPathFinds", tag{"xfs"}, clause{"XFS-COMPARE"}, [] {
    using Path = std::vector<std::string>;
    using All  = std::map<Path, Entry>;
    std::mt19937 random {20261223};
    const auto below = [&](unsigned n) { return static_cast<int>(random() % n); };
    Shelf shelf;
    const std::function<ContentId(All&, const Path&, int)> make = [&](All& all, const Path& at, int depth) {
        Tree t;
        for (const auto name : {"a", "a-b", "a.b", "b", "c"}) {
            const int pick = below(depth > 0 ? 6 : 4);
            if (pick == 0) continue;
            auto path = at;
            path.emplace_back(name);
            auto e = pick == 1 ? link(std::to_string(below(2))) : file(std::to_string(below(2)), below(2), below(2) == 0);
            if (pick >= 4) e = directory(make(all, path, depth - 1));
            all[path] = e;
            expect(t.add(name, e));
        }
        return shelf.put(std::move(t));
    };

    int seen = 0;
    for (int round = 0; round < 400; ++round) {
        All was, is;
        const auto before = make(was, {}, 3), after = make(is, {}, 3);
        auto every = was;
        every.insert(is.begin(), is.end());
        std::vector<xfs::Change> expected;
        for (const auto& [path, _] : every) {
            const auto a = was.find(path), b = is.find(path);
            const auto text = path | std::views::join_with('/') | std::ranges::to<std::string>();
            if (a == was.end()) expected.push_back({text, What::added, std::nullopt, b->second});
            else if (b == is.end()) expected.push_back({text, What::removed, a->second, std::nullopt});
            else if (a->second.kind != b->second.kind) expected.push_back({text, What::replaced, a->second, b->second});
            else if (a->second.kind != Kind::directory && a->second != b->second)
                expected.push_back({text, a->second.content == b->second.content ? What::attributes : What::changed,
                                    a->second, b->second});
        }
        const auto found = xfs::compare(shelf.source(), before, after);
        expect(found.has_value() && *found == expected) << round;
        seen += static_cast<int>(expected.size());
    }
    expect(gt(seen, 10'000));    // the rounds were not about nothing
}};
