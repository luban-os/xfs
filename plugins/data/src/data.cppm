// luban.xfs.data: which files this plugin knows, and what each is.
export module luban.xfs.data;

import std;
export import luban.xfs.merging;

export namespace luban::xfs::data {

class Data final : public merging::Merging {
public:
    std::string              about() const override;
    std::vector<std::string> names() const override;
    merging::Sides           sample() const override;
    merging::Made            join(const merging::Sides& sides) override;
};

}  // namespace luban::xfs::data

module :private;

import luban.xfs.data.json;
import luban.xfs.data.toml;

namespace luban::xfs::data {

namespace {

using merging::How;
using Bytes = std::vector<std::uint8_t>;

constexpr std::string_view kPackages[] = {"Cargo.lock", "xlings.lock", "poetry.lock", "uv.lock"};    // lists of `[[package]]`
constexpr std::string_view kToml[] = {"mcpp.lock"}, kJson[] = {"package-lock.json"};

std::string_view text_of(const Bytes& bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }
Bytes            bytes_of(std::string_view text) { return {text.begin(), text.end()}; }

using Joins = std::optional<std::string> (*)(std::string_view, std::string_view, std::string_view, Prefer);

Joins of(std::string_view path) {
    const auto name = path.substr(path.rfind('/') + 1);
    if (std::ranges::contains(kPackages, name)) return [](auto b, auto o, auto t, Prefer p) { return join_toml(b, o, t, p, Lists::packages); };
    if (std::ranges::contains(kToml, name) || name.ends_with(".toml")) return [](auto b, auto o, auto t, Prefer p) { return join_toml(b, o, t, p, Lists::ordered); };
    if (std::ranges::contains(kJson, name) || name.ends_with(".json")) return [](auto b, auto o, auto t, Prefer p) { return join_json(b, o, t, p); };
    return nullptr;
}

}  // namespace

std::string Data::about() const { return "JSON and TOML by what they say, and lists of packages (Cargo.lock, package-lock.json, xlings.lock, …)"; }

std::vector<std::string> Data::names() const {
    std::vector<std::string> out {"*.json", "*.toml"};
    out.append_range(kPackages | std::views::transform([](auto n) { return std::string{n}; }));
    out.append_range(kToml | std::views::transform([](auto n) { return std::string{n}; }));
    return out;
}

merging::Sides Data::sample() const {
    return {.path = "a.json", .base = bytes_of("{\"a\": 1}\n"), .ours = bytes_of("{\"a\": 1, \"b\": 2}\n"), .theirs = bytes_of("{\"a\": 3}\n")};
}

merging::Made Data::join(const merging::Sides& s) {
    const auto by = of(s.path);
    if (!by) return {};
    try {
        const auto made = by(text_of(s.base), text_of(s.ours), text_of(s.theirs), s.prefer);
        return made ? merging::Made{.how = How::joined, .text = bytes_of(*made)} : merging::Made{};
    } catch (const Clash&) {
        return {.how = How::clash, .text = {}};
    }
}

}  // namespace luban::xfs::data
