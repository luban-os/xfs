// luban.xfs.rules: which paths of a directory are recorded, seen or written. A list of paths, whoever
// it is for.
export module luban.xfs.rules;

import std;

export namespace luban::xfs {

// Patterns over paths with `/` between the parts. `*` stands for any run of bytes within one part and
// `?` for one. A pattern of one part names it at any depth (`*.log`, `.env`); one with a `/` is read
// from the top (`build/cache`, `/target`), and so is every pattern of a list of what alone is taken.
// What a matched directory holds is matched with it. One that begins with `!` takes out what it names, wherever in the
// list it stands (`.env`, `!deploy`: each `.env` but those beneath `deploy`).
class Patterns {
public:
    Patterns() = default;
    explicit Patterns(const std::vector<std::string>& patterns, bool fold = false, bool from_top = false);
    bool empty() const { return patterns_.empty(); }
    bool match(std::string_view path) const;               // the path, or a directory above it
    bool may_match_beneath(std::string_view directory) const;

private:
    struct Pattern {
        std::vector<std::string> parts;
        bool                     anywhere;                 // one part, at any depth
    };
    bool matches(const Pattern& pattern, const std::vector<std::string_view>& path) const;
    std::vector<Pattern> patterns_, but_;
    bool                 fold_ { false };                 // capitals are not told apart
};

// A path as a volume that does not tell capitals apart has it.
std::string folded(std::string_view path);

// What a directory with a history of its own records.
struct Rules {
    std::vector<std::string> skip;      // not recorded, and not in a branch: caches, logs
    std::vector<std::string> carry;     // in a branch, not in the history: keys, `.env`
    std::vector<std::string> only;      // when given, nothing else is recorded
    // How many versions of each line to keep when collecting, the newest first: of a branch, of the records, and
    // of what the directory held before it was written; 0: all.
    std::size_t              keep { 0 };
};

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

std::string folded(std::string_view path) {
    std::string out {path};
    for (auto& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

namespace {

std::vector<std::string_view> parts_of(std::string_view path) {
    std::vector<std::string_view> out;
    for (const auto part : std::views::split(path, '/'))
        if (!part.empty()) out.emplace_back(part.begin(), part.end());
    return out;
}

bool glob(std::string_view pattern, std::string_view text, bool fold) {
    const auto lower = [fold](char c) { return fold && c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    std::size_t p = 0, t = 0, star = pattern.npos, resume = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            resume = t;
        } else if (p < pattern.size() && (pattern[p] == '?' || lower(pattern[p]) == lower(text[t]))) {
            ++p, ++t;
        } else if (star != pattern.npos) {
            p = star + 1;
            t = ++resume;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

// Whether the first parts of both agree, as far as the shorter goes.
bool agree(const std::vector<std::string>& pattern, const std::vector<std::string_view>& path, bool fold) {
    return std::ranges::all_of(std::views::zip(pattern, path), [fold](const auto& both) {
        return glob(std::get<0>(both), std::get<1>(both), fold);
    });
}

}  // namespace

Patterns::Patterns(const std::vector<std::string>& patterns, bool fold, bool from_top) : fold_(fold) {
    for (std::string_view text : patterns) {
        auto& into = text.starts_with('!') ? but_ : patterns_;
        if (&into == &but_) text.remove_prefix(1);
        Pattern pattern {parts_of(text) | std::ranges::to<std::vector<std::string>>(), false};
        pattern.anywhere = !from_top && pattern.parts.size() == 1 && !text.starts_with('/');
        if (!pattern.parts.empty()) into.push_back(std::move(pattern));
    }
}

bool Patterns::matches(const Pattern& pattern, const std::vector<std::string_view>& path) const {
    if (pattern.anywhere)
        return std::ranges::any_of(path, [&](std::string_view part) { return glob(pattern.parts[0], part, fold_); });
    return path.size() >= pattern.parts.size() && agree(pattern.parts, path, fold_);
}

bool Patterns::match(std::string_view path) const {
    // Asked of every name of a directory, and mostly with nothing to match.
    if (patterns_.empty()) return false;
    const auto parts = parts_of(path);
    const auto one   = [&](const Pattern& pattern) { return matches(pattern, parts); };
    return std::ranges::any_of(patterns_, one) && std::ranges::none_of(but_, one);
}

bool Patterns::may_match_beneath(std::string_view directory) const {
    const auto parts = parts_of(directory);
    return std::ranges::any_of(patterns_, [&](const Pattern& pattern) {
        return pattern.anywhere || (parts.size() < pattern.parts.size() && agree(pattern.parts, parts, fold_));
    });
}

}  // namespace luban::xfs
