// luban.xfs.merge: two versions that came from a common one, made into one. By file; within a text
// file both sides changed, by line. What cannot be joined is a conflict: a result the caller decides,
// with all three sides named, so that nothing is lost.
export module luban.xfs.merge;

import std;
export import luban.xfs.history;
import luban.xfs.record;

export namespace luban::xfs {

struct MergedText {
    std::string text;           // where both changed the same lines, ours
    std::size_t conflicts { 0 };
};
// Whose lines, or whose thing, where both changed the same; what does not touch is taken from both all the same.
enum class Prefer : std::uint8_t { neither, ours, theirs };
MergedText merge_lines(std::string_view base, std::string_view ours, std::string_view theirs, Prefer prefer = Prefer::neither);

// The lines by which `after` differs from `before`, as `diff -u` writes them after the two names: nothing
// when they do not differ, or when one of them is no text.
struct Difference {
    std::string text;
    std::size_t added { 0 };
    std::size_t removed { 0 };
};
std::optional<Difference> difference(std::string_view before, std::string_view after);

enum class Clash : std::uint8_t {
    contents,           // both changed it and the changes do not join; the merged tree has ours
    removed_changed,    // one removed what the other changed or added to; the merged tree keeps it
    kinds               // a file on one side, something else on the other; a directory, if one side has it
};
std::string_view name_of(Clash clash);

struct Conflict {
    std::string          path;
    Clash                clash { Clash::contents };
    std::optional<Entry> base, ours, theirs;
};

// Another way of making one of a file both sides changed than by its lines, which mean little in a list of packages: whoever
// knows what the file is says what comes of it. It is asked first. `unknown`: it does not know the file, and it is made one by line.
// `clash`: it does, and the two do not join; where a side is preferred they are made one by line, with that one's.
struct Sides {
    std::string_view path, base, ours, theirs;
    Prefer           prefer { Prefer::neither };
};
enum class Joins : std::uint8_t { unknown, joined, clash };
struct Joined {
    Joins       how { Joins::unknown };
    std::string text;
};
using Join = std::function<Joined(const Sides&)>;

// What the caller decides by other means than a merge by file: names, each with all that is beneath it. Of two
// that hold a path the longer decides; there is no conflict in any.
struct Settled {
    std::vector<std::string> ours;      // as `ours` has them
    std::vector<std::string> theirs;    // as `theirs` has them
    std::vector<std::string> made;      // as they are in the directory `in`: what is not there is gone
    kal_dir                  in {};
    // For all the rest, where both changed the same: then that is no conflict. One is left all the same where the side that is
    // preferred has something else in the place of a directory, and the other put into that what this side never saw.
    Prefer                   prefer { Prefer::neither };
    Join                     join {};
};

struct MergedTree {
    ContentId             tree;
    std::vector<Conflict> conflicts;    // in the order of their paths
};
Result<MergedTree> merge_trees(History& history, const ContentId& base, const ContentId& ours, const ContentId& theirs,
                               const Settled& settled = {});

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

constexpr std::uint64_t kText = 8 << 20;    // a longer file is not merged by line

using Lines   = std::vector<std::string_view>;
using Matches = std::vector<std::size_t>;    // of each line of the base: the line that answers it, or kNone
constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

Lines lines_of(std::string_view text) {
    Lines out;
    while (!text.empty()) {
        const auto end = text.find('\n');
        const auto length = end == text.npos ? text.size() : end + 1;
        out.push_back(text.substr(0, length));
        text.remove_prefix(length);
    }
    return out;
}

struct Span {
    std::size_t a0, a1, b0, b1;
};

// The lines that stand once on each side of a span, the longest run of them in the same order.
std::vector<std::pair<std::size_t, std::size_t>> anchors(const Lines& a, const Lines& b, const Span& s) {
    struct Where {
        std::size_t in_a = 0, in_b = 0, a = 0, b = 0;
    };
    std::map<std::string_view, Where> once;
    for (auto i = s.a0; i < s.a1; ++i) ++once[a[i]].in_a, once[a[i]].a = i;
    for (auto j = s.b0; j < s.b1; ++j) ++once[b[j]].in_b, once[b[j]].b = j;
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    for (auto i = s.a0; i < s.a1; ++i) {
        const auto& w = once[a[i]];
        if (w.in_a == 1 && w.in_b == 1) pairs.emplace_back(i, w.b);
    }
    // The longest increasing run of the second, by patience sorting.
    std::vector<std::size_t> tops, before(pairs.size(), kNone);
    for (std::size_t n = 0; n < pairs.size(); ++n) {
        const auto at = std::ranges::lower_bound(tops, pairs[n].second, {}, [&](std::size_t t) { return pairs[t].second; });
        if (at != tops.begin()) before[n] = at[-1];
        if (at == tops.end()) tops.push_back(n);
        else *at = n;
    }
    std::vector<std::pair<std::size_t, std::size_t>> out;
    for (auto n = tops.empty() ? kNone : tops.back(); n != kNone; n = before[n]) out.push_back(pairs[n]);
    std::ranges::reverse(out);
    return out;
}

// The longest common run of two short spans, by the table of all their prefixes.
void table(const Lines& a, const Lines& b, const Span& s, Matches& out) {
    const auto n = s.a1 - s.a0, m = s.b1 - s.b0;
    std::vector<std::uint32_t> length((n + 1) * (m + 1), 0);
    const auto at = [&](std::size_t i, std::size_t j) -> std::uint32_t& { return length[i * (m + 1) + j]; };
    for (auto i = n; i-- > 0;)
        for (auto j = m; j-- > 0;)
            at(i, j) = a[s.a0 + i] == b[s.b0 + j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    for (std::size_t i = 0, j = 0; i < n && j < m;) {
        if (a[s.a0 + i] == b[s.b0 + j]) out[s.a0 + i++] = s.b0 + j++;
        else if (at(i + 1, j) >= at(i, j + 1)) ++i;
        else ++j;
    }
}

Matches match(const Lines& a, const Lines& b) {
    Matches out(a.size(), kNone);
    std::vector<Span> todo {{0, a.size(), 0, b.size()}};
    while (!todo.empty()) {
        auto s = todo.back();
        todo.pop_back();
        while (s.a0 < s.a1 && s.b0 < s.b1 && a[s.a0] == b[s.b0]) out[s.a0++] = s.b0++;
        while (s.a0 < s.a1 && s.b0 < s.b1 && a[s.a1 - 1] == b[s.b1 - 1]) out[--s.a1] = --s.b1;
        if (s.a0 == s.a1 || s.b0 == s.b1) continue;
        const auto fixed = anchors(a, b, s);
        if (fixed.empty()) {
            // A span this large with no line of its own is taken as changed throughout.
            if ((s.a1 - s.a0) * (s.b1 - s.b0) <= 4'000'000) table(a, b, s, out);
            continue;
        }
        auto a0 = s.a0, b0 = s.b0;
        for (const auto& [i, j] : fixed) {
            out[i] = j;
            todo.push_back({a0, i, b0, j});
            a0 = i + 1, b0 = j + 1;
        }
        todo.push_back({a0, s.a1, b0, s.b1});
    }
    return out;
}

bool is_text(std::string_view bytes) { return bytes.substr(0, 8000).find('\0') == bytes.npos; }

using Side = std::optional<Entry>;

Side side(const Listing& listing, std::string_view path) {
    const auto at = listing.find(path);
    if (at == listing.end()) return std::nullopt;
    return at->second;
}

// What one side changed of a file, apart from when.
bool same_thing(const Side& a, const Side& b) {
    if (!a || !b) return !a && !b;
    return a->kind == b->kind && a->content == b->content && a->executable == b->executable;
}

struct Merging {
    History&              history;
    Prefer                prefer;
    const Join&           by;
    Listing               out;
    std::vector<Conflict> conflicts;

    void conflict(const std::string& path, Clash clash, const Side& base, const Side& ours, const Side& theirs) {
        conflicts.push_back({path, clash, base, ours, theirs});
    }

    // Both changed the contents of one file differently.
    Result<std::optional<Entry>> join(const std::string& path, const Entry& base, const Entry& ours, const Entry& theirs) {
        if (base.size > kText || ours.size > kText || theirs.size > kText) return std::nullopt;
        const auto b = history.content_bytes(base.content);
        const auto o = history.content_bytes(ours.content);
        const auto t = history.content_bytes(theirs.content);
        if (!b) return std::unexpected(b.error());
        if (!o) return std::unexpected(o.error());
        if (!t) return std::unexpected(t.error());
        auto known = by ? by({path, *b, *o, *t, prefer}) : Joined{};
        if (known.how == Joins::clash && prefer == Prefer::neither) return std::nullopt;
        if (known.how != Joins::joined) {
            if (!is_text(*b) || !is_text(*o) || !is_text(*t)) return std::nullopt;
            auto merged = merge_lines(*b, *o, *t, prefer);
            if (merged.conflicts && prefer == Prefer::neither) return std::nullopt;
            known.text = std::move(merged.text);
        }
        const auto stored = history.put_bytes(Shelf::contents, known.text);
        if (!stored) return std::unexpected(stored.error());
        // Newer than both, and than what was built from either.
        return file_entry(stored->id, stored->size, now_ns(), ours.executable);
    }

    Result<void> both_changed(const std::string& path, const Side& base, const Side& ours, const Side& theirs) {
        if (!ours || !theirs) {
            const auto& kept = ours ? ours : theirs;
            // Only the time of the one that is left differs: nothing is lost with it.
            if (same_thing(kept, base)) return {};
            if (prefer != Prefer::neither) {
                if (const auto& chosen = prefer == Prefer::ours ? ours : theirs) out.emplace(path, *chosen);
                return {};
            }
            out.emplace(path, *kept);
            conflict(path, Clash::removed_changed, base, ours, theirs);
            return {};
        }
        if (ours->kind != theirs->kind && prefer != Prefer::neither) {
            out.emplace(path, prefer == Prefer::ours ? *ours : *theirs);
            return {};
        }
        if (ours->kind != theirs->kind) {
            out.emplace(path, ours->kind == Kind::directory || theirs->kind != Kind::directory ? *ours : *theirs);
            conflict(path, Clash::kinds, base, ours, theirs);
            return {};
        }
        const bool had = base && base->kind == ours->kind;
        const bool run = had && ours->executable == base->executable ? theirs->executable : ours->executable;
        std::optional<Entry> result;
        if (ours->content == theirs->content) result = *ours;
        else if (had && ours->content == base->content) result = *theirs;
        else if (had && theirs->content == base->content) result = *ours;
        else if (had && ours->kind == Kind::file) {
            auto joined = join(path, *base, *ours, *theirs);
            if (!joined) return std::unexpected(joined.error());
            result = *joined;
        }
        if (!result && prefer != Prefer::neither) result = prefer == Prefer::ours ? *ours : *theirs;
        if (!result) {
            out.emplace(path, *ours);
            conflict(path, Clash::contents, base, ours, theirs);
            return {};
        }
        result->executable = run;
        out.emplace(path, *result);
        return {};
    }

    // A name settled to be there is there whole: with the directories above it.
    void put(const std::string& path, const Entry& entry) {
        for (auto end = path.find('/'); end != path.npos; end = path.find('/', end + 1))
            out.try_emplace(path.substr(0, end), directory_entry());
        out.insert_or_assign(path, entry);
    }

    // What is beneath must be beneath a directory.
    void keep_directories(const Listing& base, const Listing& ours, const Listing& theirs) {
        std::set<std::string> missing;
        for (const auto& [path, _] : out)
            for (auto end = path.find('/'); end != path.npos; end = path.find('/', end + 1)) {
                const auto at = out.find(std::string_view{path}.substr(0, end));
                if (at == out.end() || at->second.kind != Kind::directory) missing.insert(path.substr(0, end));
            }
        for (const auto& path : missing) {
            const auto at = out.find(path);
            const auto mine = side(ours, path), other = side(theirs, path);
            // That a directory went takes nothing with it that was put there since; nor does it matter to whoever is preferred
            // where the directory is theirs.
            const auto& chosen = prefer == Prefer::ours ? mine : other;
            if (prefer == Prefer::neither || (at != out.end() && !(chosen && chosen->kind == Kind::directory)))
                conflict(path, at == out.end() ? Clash::removed_changed : Clash::kinds, side(base, path), mine, other);
            out.insert_or_assign(path, directory_entry());
        }
    }
};

enum class Whose : std::uint8_t { both, ours, theirs, made };

// Which side the caller says a path is of.
class Deciding {
public:
    explicit Deciding(const Settled& settled) {
        for (const auto& [names, whose] : {std::pair{&settled.ours, Whose::ours}, std::pair{&settled.theirs, Whose::theirs},
                                           std::pair{&settled.made, Whose::made}})
            for (const auto& name : *names) names_.insert_or_assign(name, whose);
    }
    Whose of(std::string_view path) const {
        for (; !names_.empty(); path = path.substr(0, path.rfind('/'))) {
            if (const auto at = names_.find(path); at != names_.end()) return at->second;
            if (!path.contains('/')) break;
        }
        return Whose::both;
    }

private:
    std::map<std::string, Whose, std::less<>> names_;
};

// The parts in which two texts differ: where each begins and ends on both sides, in lines.
std::vector<Span> parts_of(const Lines& a, const Lines& b) {
    const auto in_b = match(a, b);
    std::vector<Span> out;
    std::size_t i = 0, j = 0;
    for (std::size_t k = 0; k <= a.size(); ++k) {
        const bool end = k == a.size();
        if (!end && in_b[k] == kNone) continue;
        const auto to = end ? b.size() : in_b[k];
        if (i < k || j < to) out.push_back({i, k, j, to});
        i = k + 1, j = to + 1;
    }
    return out;
}

}  // namespace

std::optional<Difference> difference(std::string_view before, std::string_view after) {
    if (before == after || !is_text(before) || !is_text(after)) return std::nullopt;
    constexpr std::size_t kAround = 3;
    const auto a = lines_of(before), b = lines_of(after);
    const auto parts = parts_of(a, b);
    Difference out;
    const auto line = [&](char mark, std::string_view text) {
        out.text += mark;
        out.text += text;
        if (!text.ends_with('\n')) out.text += "\n\\ No newline at end of file\n";
    };
    const auto range = [](std::size_t from, std::size_t to) {
        // A range of no lines is named by the line before it.
        const auto n = to - from;
        return n == 1 ? std::format("{}", from + 1) : std::format("{},{}", n == 0 ? from : from + 1, n);
    };
    for (std::size_t first = 0; first < parts.size();) {
        auto last = first;
        while (last + 1 < parts.size() && parts[last + 1].a0 - parts[last].a1 <= 2 * kAround) ++last;
        const auto lead = std::min(kAround, parts[first].a0), tail = std::min(kAround, a.size() - parts[last].a1);
        out.text += std::format("@@ -{} +{} @@\n", range(parts[first].a0 - lead, parts[last].a1 + tail),
                                range(parts[first].b0 - lead, parts[last].b1 + tail));
        auto i = parts[first].a0 - lead;
        for (; first <= last; ++first) {
            const auto& p = parts[first];
            for (; i < p.a0; ++i) line(' ', a[i]);
            for (; i < p.a1; ++i, ++out.removed) line('-', a[i]);
            for (auto j = p.b0; j < p.b1; ++j, ++out.added) line('+', b[j]);
        }
        for (const auto end = i + tail; i < end; ++i) line(' ', a[i]);
    }
    return out;
}

MergedText merge_lines(std::string_view base, std::string_view ours, std::string_view theirs, Prefer prefer) {
    const auto b = lines_of(base), o = lines_of(ours), t = lines_of(theirs);
    const auto in_o = match(b, o), in_t = match(b, t);
    MergedText out;
    const auto part = [](const Lines& lines, std::size_t from, std::size_t to) {
        return std::span{lines}.subspan(from, to - from);
    };
    const auto put = [&out](std::span<const std::string_view> lines) {
        for (const auto line : lines) out.text += line;
    };
    std::size_t bi = 0, oi = 0, ti = 0;
    for (std::size_t k = 0; k <= b.size(); ++k) {
        // A line all three have, or the end: what lies before it is one change.
        const bool end = k == b.size();
        if (!end && (in_o[k] == kNone || in_t[k] == kNone)) continue;
        const auto was = part(b, bi, k);
        const auto mine = part(o, oi, end ? o.size() : in_o[k]);
        const auto other = part(t, ti, end ? t.size() : in_t[k]);
        if (std::ranges::equal(mine, was)) put(other);
        else if (std::ranges::equal(other, was) || std::ranges::equal(mine, other)) put(mine);
        else put(prefer == Prefer::theirs ? other : mine), ++out.conflicts;
        if (end) break;
        put(part(b, k, k + 1));
        bi = k + 1, oi = in_o[k] + 1, ti = in_t[k] + 1;
    }
    return out;
}

std::string_view name_of(Clash clash) {
    constexpr std::array<std::string_view, 3> names {"contents", "removed and changed", "kinds"};
    return names[static_cast<std::size_t>(clash)];
}

Result<MergedTree> merge_trees(History& history, const ContentId& base, const ContentId& ours, const ContentId& theirs,
                               const Settled& settled) {
    const auto b = history.listing(base), o = history.listing(ours), t = history.listing(theirs);
    if (!b) return std::unexpected(b.error());
    if (!o) return std::unexpected(o.error());
    if (!t) return std::unexpected(t.error());
    std::set<std::string_view> paths;
    for (const auto* listing : {&*b, &*o, &*t})
        for (const auto& [path, _] : *listing) paths.insert(path);
    Merging merging {history, settled.prefer, settled.join, {}, {}};
    const Deciding whose {settled};
    for (const auto view : paths) {
        const std::string path {view};
        const auto was = side(*b, path), mine = side(*o, path), other = side(*t, path);
        if (const auto decided = whose.of(path); decided != Whose::both) {
            if (const auto& it = decided == Whose::ours ? mine : other; it && decided != Whose::made) merging.put(path, *it);
        } else if (mine == other || other == was) {
            if (mine) merging.out.emplace(path, *mine);
        } else if (mine == was) {
            if (other) merging.out.emplace(path, *other);
        } else if (auto joined = merging.both_changed(path, was, mine, other); !joined) {
            return std::unexpected(joined.error());
        }
    }
    if (!settled.made.empty()) {
        // Nothing else of the directory is looked at: it may hold much that is not asked for.
        const auto on_the_way = [&](std::string_view path) {
            return std::ranges::any_of(settled.made, [&](const auto& name) { return name.starts_with(path) && name.size() > path.size() && name[path.size()] == '/'; });
        };
        const auto made = snapshot(history, settled.in, [&](std::string_view path, Node node) {
            return whose.of(path) == Whose::made || (node == Node::directory && on_the_way(path)) ? Take::record : Take::ignore;
        }, {});
        if (!made) return std::unexpected(made.error());
        for (const auto& [path, entry] : made->listing)
            if (whose.of(path) == Whose::made) merging.put(path, entry);
    }
    merging.keep_directories(*b, *o, *t);
    const auto tree = history.put_listing(merging.out);
    if (!tree) return std::unexpected(tree.error());
    std::ranges::stable_sort(merging.conflicts, {}, &Conflict::path);
    return MergedTree{*tree, std::move(merging.conflicts)};
}

}  // namespace luban::xfs
