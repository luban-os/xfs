// What the plugin makes of three versions of a file; and, of files made by chance, that what each side alone changed is there
// and nothing else is another, as libraries read them that the plugin has nothing of.
import std;
import luban.xfs.data;
import nlohmann.json;
import tomlplusplus;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
using namespace luban::xfs::merging;
using Json = nlohmann::ordered_json;

namespace {

std::string join(std::string_view path, std::string_view base, std::string_view ours, std::string_view theirs, Prefer prefer = Prefer::neither) {
    const auto bytes = [](std::string_view text) { return std::vector<std::uint8_t>{text.begin(), text.end()}; };
    luban::xfs::data::Data it;
    const auto made = it.join({.path = std::string{path}, .base = bytes(base), .ours = bytes(ours), .theirs = bytes(theirs), .prefer = prefer});
    if (made.how != How::joined) return made.how == How::clash ? "!clash" : "!unknown";
    return {made.text.begin(), made.text.end()};
}
std::string json(std::string_view b, std::string_view o, std::string_view t, Prefer p = Prefer::neither) { return join("a.json", b, o, t, p); }
std::string toml_(std::string_view b, std::string_view o, std::string_view t, Prefer p = Prefer::neither) { return join("a.toml", b, o, t, p); }
std::string packages(std::string_view b, std::string_view o, std::string_view t, Prefer p = Prefer::neither) { return join("x/Cargo.lock", b, o, t, p); }

}  // namespace

UTest Data__MembersOfJsonAreTakenFromBoth{"Data.MembersOfJsonAreTakenFromBoth", [] {
    // Side by side, which by line is a conflict.
    const std::string base = "{\n  \"name\": \"x\",\n  \"scripts\": {\n    \"build\": \"b\"\n  }\n}\n";
    expect(eq(json(base, "{\n  \"name\": \"x\",\n  \"scripts\": {\n    \"build\": \"b\",\n    \"test\": \"t\"\n  }\n}\n",
                   "{\n  \"name\": \"x\",\n  \"version\": \"2\",\n  \"scripts\": {\n    \"build\": \"b\",\n    \"lint\": \"l\"\n  }\n}\n"),
              std::string{"{\n  \"name\": \"x\",\n  \"version\": \"2\",\n  \"scripts\": {\n    \"build\": \"b\",\n    \"lint\": \"l\",\n    \"test\": \"t\"\n  }\n}\n"}));
    // Names in their order stay in it.
    expect(eq(json(R"({"b": 1, "d": 2})", R"({"b": 1, "c": 3, "d": 2})", R"({"a": 0, "b": 1, "d": 2, "e": 4})"), std::string{R"({"a": 0, "b": 1, "c": 3, "d": 2, "e": 4})"}));
    expect(eq(json(R"({"a": {"x": 1}, "b": 2})", R"({"a": {"x": 1}})", R"({"a": {"x": 5}, "b": 2})"), std::string{R"({"a": {"x": 5}})"}));
    expect(eq(json("{}", R"({"a": 1})", R"({"b": 2})"), std::string{R"({"a": 1, "b": 2})"}));
    // What was only written otherwise is no change.
    expect(eq(json(R"({"a":1,"b":2})", "{\n\t\"a\": 1,\n\t\"b\": 2\n}", R"({"a":1,"b":3})"), std::string{"{\n\t\"a\": 1,\n\t\"b\": 3\n}"}));
    // Lists: parts that do not touch, and one item both changed in different places.
    expect(eq(json("[1, 2, 3]", "[0, 1, 2, 3]", "[1, 2, 3, 4]"), std::string{"[0, 1, 2, 3, 4]"}));
    expect(eq(json(R"([{"id": 1, "a": 1, "b": 1}])", R"([{"id": 1, "a": 2, "b": 1}])", R"([{"id": 1, "a": 1, "b": 2}])"), std::string{R"([{"id": 1, "a": 2, "b": 2}])"}));
    // Another one in its place is not the same, changed.
    expect(eq(json(R"([{"id": 1, "a": 1, "b": 1}])", R"([{"id": 7, "a": 7, "b": 1}])", R"([{"id": 1, "a": 1, "b": 2}])"), std::string{"!clash"}));
}};

UTest Data__WhatDoesNotJoinIsAClash{"Data.WhatDoesNotJoinIsAClash", [] {
    for (const auto& [b, o, t] : {std::array{R"({"a": 1})", R"({"a": 2})", R"({"a": 3})"}, std::array{R"({"a": 1})", "{}", R"({"a": 3})"}, std::array{"{}", R"({"a": 2})", R"({"a": 3})"},
                                  std::array{"[1]", "[1, 2]", "[1, 3]"}, std::array{R"({"a": 1})", "[1]", "[2]"}, std::array{"1", "2", "3"}})
        expect(eq(json(b, o, t), std::string{"!clash"})) << b << o << t;
    // Whoever is preferred has it where both changed the same, and the rest comes from both.
    expect(eq(json(R"({"a": 1, "b": 1})", R"({"a": 2, "b": 1})", R"({"a": 3, "b": 9})", Prefer::ours), std::string{R"({"a": 2, "b": 9})"}));
    expect(eq(json(R"({"a": 1, "b": 1})", R"({"a": 2, "b": 5})", R"({"a": 3, "b": 1})", Prefer::theirs), std::string{R"({"a": 3, "b": 5})"}));
    // What is no JSON, or says a name twice, is not known here: the lines are what there is.
    for (const auto* odd : {"", "{", "{\"a\": 1,}", "// a word\n{}", "{\"a\": 1, \"a\": 2}", "{} {}", "01", "\"\\x\""}) expect(eq(json("{}", odd, "{\"b\": 1}"), std::string{"!unknown"})) << odd;
    expect(eq(join("a.cpp", "a", "b", "c"), std::string{"!unknown"}) && eq(json(std::string(100'000, '['), "[1]", "[2]"), std::string{"!unknown"}));
}};

UTest Data__TablesOfTomlAreTakenFromBoth{"Data.TablesOfTomlAreTakenFromBoth", [] {
    const std::string base = "# what it is\n[package]\nname    = \"x\"\nversion = \"0.1.0\"\n\n[dependencies]\na = \"1\"\n";
    expect(eq(toml_(base, "# what it is\n[package]\nname    = \"x\"\nversion = \"0.2.0\"\n\n[dependencies]\na = \"1\"\nb = \"2\"    # ours\n",
                    "# what it is, and more\n[package]\nname    = \"x\"\nversion = \"0.1.0\"\n\n[dependencies]\na = \"1\"\nc = { git = \"g\", rev = \"r\" }\n\n[features]\nf = []\n"),
              std::string{"# what it is, and more\n[package]\nname    = \"x\"\nversion = \"0.2.0\"\n\n[dependencies]\na = \"1\"\nb = \"2\"    # ours\nc = { git = \"g\", rev = \"r\" }\n\n[features]\nf = []\n"}));
    // Lists over several lines, with a comment in one.
    const std::string list = "sources = [\n    \"a\",\n    \"c\",\n]\nafter = 1\n";
    expect(eq(toml_(list, "sources = [\n    \"a\",\n    # why b\n    \"b\",\n    \"c\",\n]\nafter = 1\n", "sources = [\n    \"a\",\n    \"c\",\n    \"d\",\n]\nafter = 2\n"),
              std::string{"sources = [\n    \"a\",\n    # why b\n    \"b\",\n    \"c\",\n    \"d\",\n]\nafter = 2\n"}));
    // An item of a list of tables is what it was where one of its keys changed; and what is beneath it goes with it.
    const std::string bins = "[[bin]]\nname = \"a\"\n[bin.x]\nk = 1\n\n[[bin]]\nname = \"b\"\n[bin.x]\nk = 1\n";
    expect(eq(toml_(bins, "[[bin]]\nname = \"a\"\n[bin.x]\nk = 2\n\n[[bin]]\nname = \"b\"\n[bin.x]\nk = 1\n", "[[bin]]\nname = \"a\"\n[bin.x]\nk = 1\n\n[[bin]]\nname = \"B\"\n[bin.x]\nk = 1\n\n[[bin]]\nname = \"c\"\n"),
              std::string{"[[bin]]\nname = \"a\"\n[bin.x]\nk = 2\n\n[[bin]]\nname = \"B\"\n[bin.x]\nk = 1\n\n[[bin]]\nname = \"c\"\n"}));
    // One put behind an item is behind all that is beneath it, also what the other side has put there.
    const std::string alone = "[[l]]\nn = \"cpp\"\n\n[[l]]\nn = \"go\"\n";
    expect(eq(toml_(alone, "[[l]]\nn = \"cpp\"\n\n[l.debugger]\nn = \"lldb\"\n\n[[l.debugger.templates]]\nn = \"binary\"\n\n[[l]]\nn = \"go\"\n",
                    "[[l]]\nn = \"cpp\"\n\n[[l]]\nn = \"c#\"\n\n[[l]]\nn = \"go\"\n"),
              std::string{"[[l]]\nn = \"cpp\"\n\n[l.debugger]\nn = \"lldb\"\n\n[[l.debugger.templates]]\nn = \"binary\"\n\n[[l]]\nn = \"c#\"\n\n[[l]]\nn = \"go\"\n"}));
    // What is beneath an item that the other side took away goes nowhere else.
    const std::string beneath = "[[l]]\nn = \"cpp\"\n\n[[l]]\nn = \"go\"\n\n[l.debugger]\nn = \"delve\"\n", less = "[[l]]\nn = \"cpp\"\n";
    expect(eq(toml_(alone, beneath, less), std::string{"!clash"}) && eq(toml_(alone, less, beneath), std::string{"!clash"}));
    expect(eq(toml_(alone, beneath, less, Prefer::ours), beneath) && eq(toml_(alone, beneath, less, Prefer::theirs), less));
    // Lists within an item: each is what it was, wherever it now stands.
    const std::string two = "[[l]]\nn = 1\n[[l.t]]\nn = \"a\"\np = 1\n[[l.t]]\nn = \"b\"\np = 1\n";
    expect(eq(toml_(two, "[[l]]\nn = 1\n[[l.t]]\nn = \"new\"\np = 1\n[[l.t]]\nn = \"a\"\np = 1\n[[l.t]]\nn = \"b\"\np = 1\n", "[[l]]\nn = 1\n[[l.t]]\nn = \"a\"\np = 1\n[[l.t]]\nn = \"b\"\np = 2\n"),
              std::string{"[[l]]\nn = 1\n[[l.t]]\nn = \"new\"\np = 1\n[[l.t]]\nn = \"a\"\np = 1\n[[l.t]]\nn = \"b\"\np = 2\n"}));
    expect(eq(toml_(bins, bins + "\n[[bin]]\nname = \"c\"\n", bins + "\n[[bin]]\nname = \"d\"\n"), std::string{"!clash"})) << "in which order?";
    expect(eq(toml_("a = 1\n", "a = 2\n", "a = 3\n"), std::string{"!clash"}) && eq(toml_("a = 1\n", "a = 2\n", "a = 3\nb = 1\n", Prefer::ours), std::string{"a = 2\nb = 1\n"}));
    // Each is well by itself, and both together are not.
    expect(eq(toml_("x = 1\n", "x = 1\na.b = 1\n", "x = 1\n\n[a]\nc = 1\n"), std::string{"!clash"}));
    for (const auto* odd : {"a", "a = ", "a = 1 b = 2\n", "[a\n", "a = 1\na = 2\n"}) expect(eq(toml_("", odd, "b = 1\n"), std::string{"!unknown"})) << odd;
    // No line's end at the end of the file, strings that look like something else, and the ends of lines of another system.
    expect(eq(toml_("a = \"# ] = \"\nb = '''\n[x]\n'''\nc = 1", "a = \"# ] = \"\nb = '''\n[x]\n'''\nc = 2", "a = \"# ] = \"\nb = '''\n[y]\n'''\nc = 1"), std::string{"a = \"# ] = \"\nb = '''\n[y]\n'''\nc = 2"}));
    expect(eq(toml_("a = 1\r\nb = 1\r\n", "a = 2\r\nb = 1\r\n", "a = 1\r\nb = 2\r\n"), std::string{"a = 2\r\nb = 2\r\n"}));
}};

UTest Data__AListOfPackagesIsASet{"Data.AListOfPackagesIsASet", [] {
    const auto one = [](std::string_view name, std::string_view version, std::string_view needs = "") {
        return std::format("[[package]]\nname = \"{}\"\nversion = \"{}\"\n{}", name, version, needs.empty() ? std::string{} : std::format("dependencies = [\n{}]\n", needs));
    };
    const auto file = [&](std::initializer_list<std::string> all) {
        std::string out = "version = 4\n";
        for (const auto& p : all) out += "\n" + p;
        return out;
    };
    const auto base = file({one("app", "0.1.0", " \"log\",\n"), one("log", "1.0.0")});
    // Both came to need another one: the commonest conflict there is.
    const auto ours = file({one("app", "0.1.0", " \"anyhow\",\n \"log\",\n"), one("anyhow", "1.0.1"), one("log", "1.0.0")});
    const auto theirs = file({one("app", "0.1.0", " \"log\",\n \"serde\",\n"), one("log", "1.0.0"), one("serde", "1.0.9")});
    expect(eq(packages(base, ours, theirs), file({one("app", "0.1.0", " \"anyhow\",\n \"log\",\n \"serde\",\n"), one("anyhow", "1.0.1"), one("log", "1.0.0"), one("serde", "1.0.9")})));
    // One goes to another version, and one is added.
    expect(eq(packages(base, file({one("app", "0.1.0", " \"log\",\n"), one("log", "1.1.0")}), theirs), file({one("app", "0.1.0", " \"log\",\n \"serde\",\n"), one("log", "1.1.0"), one("serde", "1.0.9")})));
    // Two versions of the same: which of them the rest wants, is not in the file.
    expect(eq(packages(base, file({one("app", "0.1.0", " \"log\",\n"), one("log", "1.1.0")}), file({one("app", "0.1.0", " \"log\",\n"), one("log", "1.2.0")})), std::string{"!clash"}));
    // One goes to another version, and the other has it need another one.
    expect(eq(packages(base, file({one("app", "0.2.0", " \"log\",\n"), one("log", "1.0.0")}), theirs), file({one("app", "0.2.0", " \"log\",\n \"serde\",\n"), one("log", "1.0.0"), one("serde", "1.0.9")})));
    // There are two of one by now, and what one side has come to need does not say which.
    expect(eq(packages(base, file({one("app", "0.1.0", " \"log 1.0.0\",\n"), one("log", "1.0.0"), one("log", "2.0.0")}), file({one("app", "0.1.0", " \"log\",\n"), one("log", "1.0.0"), one("new", "1.0.0", " \"log\",\n")})), std::string{"!clash"}));
    // Each has it need another version of the same: it needs one.
    const auto three = [&](std::string_view which) { return file({one("app", "0.1.0", which), one("log", "1.0.0"), one("log", "2.0.0"), one("log", "3.0.0")}); };
    expect(eq(packages(three(" \"log 1.0.0\",\n"), three(" \"log 2.0.0\",\n"), three(" \"log 3.0.0\",\n")), std::string{"!clash"}));
    expect(eq(packages(three(" \"log 1.0.0\",\n"), three(" \"log 2.0.0\",\n"), three(" \"app\",\n \"log 1.0.0\",\n")), three(" \"app\",\n \"log 2.0.0\",\n")));
    // Whoever is preferred has their version, with what that needs.
    expect(eq(packages(base, file({one("app", "0.1.0", " \"log\",\n"), one("log", "1.1.0", " \"app\",\n")}), file({one("app", "0.1.0", " \"log\",\n"), one("log", "1.2.0")}), Prefer::theirs), file({one("app", "0.1.0", " \"log\",\n"), one("log", "1.2.0")})));
    // One removed what the other has come to need.
    expect(eq(packages(file({one("app", "0.1.0", " \"log\",\n"), one("log", "1.0.0"), one("old", "1.0.0")}), file({one("app", "0.1.0", " \"log\",\n"), one("log", "1.0.0")}),
                   file({one("app", "0.1.0", " \"log\",\n \"new\",\n"), one("log", "1.0.0"), one("new", "1.0.0", " \"old\",\n"), one("old", "1.0.0")})), std::string{"!clash"}));
}};

UTest Data__OfFilesMadeByChanceNothingIsLost{"Data.OfFilesMadeByChanceNothingIsLost", [] {
    std::mt19937 random {20261227};
    const auto below = [&](unsigned n) { return random() % n; };
    int joined = 0, clashes = 0;
    for (int round = 0; round < 1500; ++round) {
        // Tables of numbers, two deep. Each side changes, removes and adds; in a third of the rounds both may touch the same.
        const bool apart = round % 3 != 0;
        std::map<std::string, std::map<std::string, int>> was;
        for (unsigned t = 0, n = 1 + below(4); t < n; ++t)
            for (unsigned k = 0, m = 1 + below(5); k < m; ++k) was[std::format("t{}", t)][std::format("k{}", k)] = static_cast<int>(below(9));
        auto mine = was, other = was, expected = was;
        bool clash = false;
        std::map<std::pair<std::string, std::string>, std::array<int, 2>> touched;    // -1: gone
        for (int side = 0; side < 2; ++side)
            for (unsigned i = 0, n = 1 + below(4); i < n; ++i) {
                const auto table = std::format("t{}", below(5)), key = std::format("{}{}", below(3) ? "k" : side ? "z" : "a", below(6));
                if (apart && touched.contains({table, key})) continue;
                const int value = below(4) == 0 ? -1 : static_cast<int>(10 + below(5));
                auto& now = side ? other : mine;
                if (value < 0) {
                    if (!now.contains(table) || !now[table].erase(key)) continue;
                } else {
                    now[table][key] = value;
                }
                touched.try_emplace({table, key}, std::array{-2, -2}).first->second[static_cast<std::size_t>(side)] = value;
            }
        // A table is in the text also where nothing is left in it.
        for (const auto& [at, by] : touched) {
            const auto had = was.contains(at.first) && was.at(at.first).contains(at.second) ? was.at(at.first).at(at.second) : -1;
            const auto now = [&](int v) { return v == -2 ? had : v; };
            const int o = now(by[0]), t = now(by[1]), result = o == t || t == had ? o : t;
            if (o != t && o != had && t != had) clash = true;
            if (result < 0) { if (expected.contains(at.first)) expected[at.first].erase(at.second); }
            else expected[at.first][at.second] = result;
        }
        const auto as_json = [](const auto& all) {
            Json out = Json::object();
            for (const auto& [table, keys] : all) { out[table] = Json::object(); for (const auto& [k, v] : keys) out[table][k] = v; }
            return out;
        };
        const auto as_toml = [](const auto& all) {
            std::string out;
            for (const auto& [table, keys] : all) { out += std::format("[{}]\n", table); for (const auto& [k, v] : keys) out += std::format("{} = {}\n", k, v); out += "\n"; }
            return out;
        };
        const auto by_json = json(as_json(was).dump(2), as_json(mine).dump(2), as_json(other).dump(2)), by_toml = toml_(as_toml(was), as_toml(mine), as_toml(other));
        if (clash) {
            ++clashes;
            expect(eq(by_json, std::string{"!clash"}) && eq(by_toml, std::string{"!clash"})) << round;
            continue;
        }
        ++joined;
        // A table in which nothing is left is there or is not: that is no matter here.
        std::erase_if(expected, [](const auto& one) { return one.second.empty(); });
        auto read = Json::parse(by_json, nullptr, false);
        for (int t = 0; read.is_object() && t < 5; ++t)
            if (const auto table = std::format("t{}", t); read.contains(table) && read[table].empty()) read.erase(table);
        expect(!read.is_discarded() && nlohmann::json(read) == nlohmann::json(as_json(expected))) << round << "\n" << as_json(was).dump(2) << as_json(mine).dump(2) << as_json(other).dump(2) << by_json;
        expect(!by_toml.starts_with('!')) << round << as_toml(was) << "--\n" << as_toml(mine) << "--\n" << as_toml(other);
        if (by_toml.starts_with('!')) continue;
        std::map<std::string, std::map<std::string, int>> back;
        for (const auto& [table, keys] : toml::parse(by_toml))
            for (back[std::string{table.str()}]; const auto& [k, v] : *keys.as_table()) back[std::string{table.str()}][std::string{k.str()}] = static_cast<int>(*v.template value<std::int64_t>());
        std::erase_if(back, [](const auto& one) { return one.second.empty(); });
        expect(back == expected) << round << "\n" << by_toml;
    }
    expect(joined > 1000 && clashes > 20) << joined << " " << clashes;
}};

UTest Data__ItemsGoWithWhatIsBeneathThem{"Data.ItemsGoWithWhatIsBeneathThem", [] {
    struct Item {
        int                              n, p;
        std::optional<int>               sub {};
        std::vector<std::pair<int, int>> parts {};
        bool operator==(const Item&) const = default;
    };
    using Items = std::vector<Item>;
    const auto text = [](const Items& all) {
        std::string out = "first = 1\n";
        for (const auto& one : all) {
            out += std::format("\n[[l]]\nn = {}\np = {}\n", one.n, one.p);
            if (one.sub) out += std::format("\n[l.sub]\nk = {}\n", *one.sub);
            for (const auto& [n, p] : one.parts) out += std::format("\n[[l.part]]\nn = {}\np = {}\n", n, p);
        }
        return out + "\n[last]\nx = 1\n";
    };
    std::mt19937 random {20261228};
    const auto below = [&](std::size_t n) { return static_cast<std::size_t>(random() % n); };
    for (int round = 0; round < 1500; ++round) {
        Items was;
        int   next = 1;
        for (std::size_t i = 0, n = 1 + below(6); i < n; ++i) {
            was.push_back({.n = next++, .p = 0});
            if (below(2)) was.back().sub = 0;
            for (std::size_t k = 0, m = below(4); k < m; ++k) was.back().parts.emplace_back(next++, 0);
        }
        // Every item is one side's to change or to take away; one of the two puts new ones between them.
        const bool         puts = below(2);
        std::map<int, bool> of;
        for (const auto& one : was) of[one.n] = below(2);
        std::array<Items, 2> sides {was, was};
        for (std::size_t side = 0; side < 2; ++side)
            for (std::size_t i = 0; i < 4; ++i) {
                auto& now = sides[side];
                if (side == puts && below(3) == 0) {
                    now.insert(now.begin() + static_cast<std::ptrdiff_t>(below(now.size() + 1)), {.n = next, .p = 1, .sub = below(2) ? std::optional{1} : std::nullopt});
                    of[next++] = side;
                    continue;
                }
                if (now.empty()) continue;
                const auto at = below(now.size());
                auto&      it = now[at];
                if (of[it.n] != static_cast<bool>(side)) continue;
                switch (below(5)) {
                    case 0: now.erase(now.begin() + static_cast<std::ptrdiff_t>(at)); break;
                    case 1: it.p = 2; break;
                    case 2: it.sub = it.sub ? std::nullopt : std::optional{2}; break;
                    case 3: it.parts.insert(it.parts.begin() + static_cast<std::ptrdiff_t>(below(it.parts.size() + 1)), {next++, 1}); break;
                    default: if (!it.parts.empty()) it.parts[below(it.parts.size())].second = 3;
                }
            }
        // In the order of whoever put some, each as its side has it.
        Items should;
        for (const auto& one : sides[puts]) {
            const auto& by = sides[of[one.n]];
            if (const auto it = std::ranges::find(by, one.n, &Item::n); it != by.end()) should.push_back(*it);
        }
        const auto made = toml_(text(was), text(sides[0]), text(sides[1]));
        expect(eq(made, text(should))) << "round " << round << "\n--- was\n" << text(was) << "--- ours\n" << text(sides[0]) << "--- theirs\n" << text(sides[1]);
        if (made != text(should)) return;
    }
}};
