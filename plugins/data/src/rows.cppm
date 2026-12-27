// luban.xfs.data.rows: three rows of things with a name each, made one: what one side alone changed is taken from it, and
// where both changed the same it is asked for, or it is a clash. Files are such rows, of members, of tables, of packages.
export module luban.xfs.data.rows;

import std;
export import luban.xfs.merging;

export namespace luban::xfs::data {

using merging::Prefer;

// It does not join: caught where a file is joined, so that what is deep in it need not carry it out.
struct Clash {};

struct Thing {
    std::string name;    // no two alike in a row
    std::string is;      // what it says: two that say the same are the same
};

// What comes of one name: which side has it as it is to be, or that it is made of both by whoever knows how.
enum class Of : std::uint8_t { ours, theirs, both };
struct Kept {
    std::string name;
    Of          of { Of::ours };
};

// `joins`: whether a thing both sides changed can be made of both; where it cannot and nobody is preferred, `Clash` is thrown.
// The order is that of `ours`; what theirs added follows what it follows there, or, where the names of both are in their
// order, is where it belongs in that.
std::vector<Kept> joined(std::span<const Thing> base, std::span<const Thing> ours, std::span<const Thing> theirs, Prefer prefer,
                         const std::function<bool(const std::string& name)>& joins);

// The longest run of things that are the same in both, in their order: for each of `a` the one of `b`, or none.
std::vector<std::optional<std::size_t>> matching(std::span<const std::string> a, std::span<const std::string> b);

// Rows without names, as the items of a list: parts that only one side changed are taken from it. `both`: of one item that each
// side changed; where it gives nothing, and nobody is preferred, `Clash` is thrown.
struct Item {
    Of          of { Of::ours };
    std::size_t at { 0 };
    std::string made;    // of `Of::both`
};
std::vector<Item> joined_items(std::span<const std::string> base, std::span<const std::string> ours, std::span<const std::string> theirs, Prefer prefer,
                               const std::function<std::optional<std::string>(std::size_t base, std::size_t ours, std::size_t theirs)>& both);

}  // namespace luban::xfs::data

module :private;

namespace luban::xfs::data {

namespace {

using Row = std::map<std::string_view, std::string_view>;

Row row_of(std::span<const Thing> things) {
    Row out;
    for (const auto& one : things)
        if (!out.emplace(one.name, one.is).second) throw Clash{};
    return out;
}

}  // namespace

std::vector<Kept> joined(std::span<const Thing> base, std::span<const Thing> ours, std::span<const Thing> theirs, Prefer prefer,
                         const std::function<bool(const std::string& name)>& joins) {
    const auto b = row_of(base), o = row_of(ours), t = row_of(theirs);
    const auto side = [](const Row& row, std::string_view name) {
        const auto it = row.find(name);
        return it == row.end() ? std::nullopt : std::optional{it->second};
    };
    // Nothing: it goes.
    const auto decide = [&](const std::string& name) -> std::optional<Of> {
        const auto was = side(b, name), mine = side(o, name), other = side(t, name);
        if (mine == other || other == was) return mine ? std::optional{Of::ours} : std::nullopt;
        if (mine == was) return other ? std::optional{Of::theirs} : std::nullopt;
        if (mine && other && joins(name)) return Of::both;
        if (prefer == Prefer::neither) throw Clash{};
        return (prefer == Prefer::ours ? mine : other) ? std::optional{prefer == Prefer::ours ? Of::ours : Of::theirs} : std::nullopt;
    };
    std::vector<Kept> out;
    for (const auto& one : ours)
        if (const auto of = decide(one.name)) out.push_back({one.name, *of});
    const auto in_order = [](std::span<const Thing> row) { return row.size() > 1 && std::ranges::is_sorted(row, {}, &Thing::name); };
    const bool sorted   = in_order(ours) && in_order(theirs);
    std::optional<std::string_view> before;
    for (std::size_t i = 0; i < theirs.size(); ++i) {
        const auto& name = theirs[i].name;
        if (o.contains(name)) {
            if (std::ranges::contains(out, name, &Kept::name)) before = name;
            continue;
        }
        const auto of = decide(name);
        if (!of) continue;
        auto at = out.end();
        if (sorted) {
            at = std::ranges::upper_bound(out, name, {}, &Kept::name);
        } else if (before) {
            at = std::next(std::ranges::find(out, *before, &Kept::name));
        } else {
            // Nothing is before it there: it goes before the first that both have, and where there is none, after all.
            for (const auto& next : theirs.subspan(i + 1))
                if (const auto it = std::ranges::find(out, next.name, &Kept::name); it != out.end()) {
                    at = it;
                    break;
                }
        }
        out.insert(at, {name, *of});
        before = name;
    }
    return out;
}

std::vector<std::optional<std::size_t>> matching(std::span<const std::string> a, std::span<const std::string> b) {
    std::vector<std::optional<std::size_t>> out(a.size());
    std::size_t from = 0, to_a = a.size(), to_b = b.size();
    for (; from < to_a && from < to_b && a[from] == b[from]; ++from) out[from] = from;
    for (; to_a > from && to_b > from && a[to_a - 1] == b[to_b - 1]; --to_a, --to_b) out[to_a - 1] = to_b - 1;
    const auto n = to_a - from, m = to_b - from;
    if (n * m > 16'000'000) throw Clash{};    // too much to look at: not sure
    std::vector<std::uint32_t> length((n + 1) * (m + 1), 0);
    const auto at = [&](std::size_t i, std::size_t j) -> std::uint32_t& { return length[i * (m + 1) + j]; };
    for (auto i = n; i-- > 0;)
        for (auto j = m; j-- > 0;) at(i, j) = a[from + i] == b[from + j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    for (std::size_t i = 0, j = 0; i < n && j < m;) {
        if (a[from + i] == b[from + j]) out[from + i] = from + j, ++i, ++j;
        else if (at(i + 1, j) >= at(i, j + 1)) ++i;
        else ++j;
    }
    return out;
}

std::vector<Item> joined_items(std::span<const std::string> base, std::span<const std::string> ours, std::span<const std::string> theirs, Prefer prefer,
                               const std::function<std::optional<std::string>(std::size_t, std::size_t, std::size_t)>& both) {
    const auto in_o = matching(base, ours), in_t = matching(base, theirs);
    std::vector<Item> out;
    const auto take = [&](Of of, std::size_t from, std::size_t to) {
        for (auto i = from; i < to; ++i) out.push_back({of, i, {}});
    };
    std::size_t bi = 0, oi = 0, ti = 0;
    for (std::size_t k = 0; k <= base.size(); ++k) {
        const bool end = k == base.size();
        if (!end && (!in_o[k] || !in_t[k])) continue;
        const auto o_to = end ? ours.size() : *in_o[k], t_to = end ? theirs.size() : *in_t[k];
        const auto was = base.subspan(bi, k - bi), mine = ours.subspan(oi, o_to - oi), other = theirs.subspan(ti, t_to - ti);
        if (std::ranges::equal(other, was) || std::ranges::equal(mine, other)) take(Of::ours, oi, o_to);
        else if (std::ranges::equal(mine, was)) take(Of::theirs, ti, t_to);
        else {
            auto made = was.size() == 1 && mine.size() == 1 && other.size() == 1 ? both(bi, oi, ti) : std::nullopt;
            if (made) out.push_back({Of::both, oi, std::move(*made)});
            else if (prefer == Prefer::neither) throw Clash{};
            else if (prefer == Prefer::ours) take(Of::ours, oi, o_to);
            else take(Of::theirs, ti, t_to);
        }
        if (end) break;
        out.push_back({Of::ours, *in_o[k], {}});
        bi = k + 1, oi = *in_o[k] + 1, ti = *in_t[k] + 1;
    }
    return out;
}

}  // namespace luban::xfs::data
