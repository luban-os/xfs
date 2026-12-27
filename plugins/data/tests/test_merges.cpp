// Merges people made: what the plugin makes of the same three versions, beside what git does (docs/measurements.md). XFS_MERGES
// names a directory with one for each: `base`, `ours`, `theirs`, `result`, `git` (what `git merge-file -p` wrote), and `about`;
// what the plugin makes of it lies there as `own` afterwards.
import std;
import luban.xfs.data;
import nlohmann.json;
import tomlplusplus;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
using namespace luban::xfs::merging;
namespace fs = std::filesystem;

namespace {

std::string read(const fs::path& file) {
    std::ifstream in {file, std::ios::binary};
    return {std::istreambuf_iterator<char>(in), {}};
}

// What a text says, however it is written: nothing where it says nothing.
std::optional<std::string> meaning(std::string_view path, const std::string& text) {
    if (path.ends_with(".json")) {
        const auto is = nlohmann::json::parse(text, nullptr, false);
        return is.is_discarded() ? std::nullopt : std::optional{is.dump()};
    }
    try {
        std::ostringstream out;
        const auto is = toml::parse(text);
        // Of a list of packages the order says nothing.
        if (const auto* packages = is["package"].as_array(); packages && !path.ends_with(".toml")) {
            std::multiset<std::string> all;
            for (const auto& one : *packages) { std::ostringstream it; it << toml::json_formatter{*one.as_table()}; all.insert(it.str()); }
            for (const auto& one : all) out << one;
            return out.str();
        }
        out << toml::json_formatter{is};
        return out.str();
    } catch (const toml::parse_error&) {
        return std::nullopt;
    }
}

struct Did {
    int right { 0 }, other { 0 }, broken { 0 }, asks { 0 };
};

}  // namespace

UTest Data__MergesPeopleMade{"Data.MergesPeopleMade", [] {
    const char* at = std::getenv("XFS_MERGES");
    if (!at) skip("XFS_MERGES names no directory of merges");
    std::map<std::string, std::array<Did, 2>> kinds;
    std::vector<std::string> odd;
    luban::xfs::data::Data it;
    int unknown = 0;
    for (const auto& one : fs::directory_iterator{at}) {
        const auto about = nlohmann::json::parse(read(one.path() / "about"));
        const auto path  = about["path"].get<std::string>();
        const auto bytes = [&](const char* name) { const auto text = read(one.path() / name); return std::vector<std::uint8_t>{text.begin(), text.end()}; };
        const auto should = meaning(path, read(one.path() / "result"));
        if (!should) continue;    // committed with the conflict in it
        const auto name = path.substr(path.rfind('/') + 1);
        auto& [git, own] = kinds[name.ends_with(".lock") ? name : name.ends_with(".toml") ? "*.toml" : name == "package-lock.json" ? name : "*.json"];
        const auto count = [&](Did& did, bool asks, const std::string& text) {
            if (asks) return ++did.asks, 0;
            const auto is = meaning(path, text);
            ++(!is ? did.broken : *is == *should ? did.right : did.other);
            return !is ? 2 : *is == *should ? 0 : 1;
        };
        const auto by_git = count(git, about["git"] != 0, read(one.path() / "git"));
        const auto made   = it.join({.path = path, .base = bytes("base"), .ours = bytes("ours"), .theirs = bytes("theirs")});
        unknown += made.how == How::unknown;
        std::ofstream{one.path() / "own", std::ios::binary}.write(reinterpret_cast<const char*>(made.text.data()), static_cast<std::streamsize>(made.text.size()));
        // Where it says it does not know, the lines decide.
        const auto by_own = made.how == How::unknown ? count(own, about["git"] != 0, read(one.path() / "git")) : count(own, made.how == How::clash, {made.text.begin(), made.text.end()});
        if (by_own && !(by_git && about["git"] == 0)) odd.push_back(std::format("{} {} {} {}", one.path().filename().string(), about["repo"].get<std::string>(), path, about["merge"].get<std::string>().substr(0, 10)));
    }
    std::println("{:<18} {:>26} {:>34}", "", "git: right other broken asks", "by what it says: right other broken asks");
    for (const auto& [kind, both] : kinds) std::println("{:<18} {:>9} {:>5} {:>6} {:>4} {:>21} {:>5} {:>6} {:>4}", kind, both[0].right, both[0].other, both[0].broken, both[0].asks, both[1].right, both[1].other, both[1].broken, both[1].asks);
    std::println("not known: {}", unknown);
    for (const auto& one : odd) std::println("  another than was committed: {}", one);
    for (const auto& both : kinds | std::views::values) expect(eq(both[1].broken, 0));
}};
