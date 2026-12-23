// luban.xfs.compare: what differs between two directories.
export module luban.xfs.compare;

import std;
export import luban.xfs.tree;

export namespace luban::xfs {

enum class What : std::uint8_t {
    added,
    removed,
    changed,      // other contents
    replaced,     // another kind of thing under the same name
    attributes    // the same contents; the time or the right to execute differs
};
std::string_view name_of(What what);

struct Change {
    std::string          path;              // from the directories compared, `/` between the names
    What                 what { What::changed };
    std::optional<Entry> before;            // nothing when it was not there
    std::optional<Entry> after;             // nothing when it is not there any more
    bool operator==(const Change&) const = default;
};

// A tree by what it is called; null when it cannot be had.
using TreeSource = std::function<std::shared_ptr<const Tree>(const ContentId&)>;

// What differs between two directories; a ContentId that names nothing is an empty one. The changes
// are in the order of a walk through the names, and a directory that came or went is followed by all
// that is in it. A directory whose contents changed is not itself listed. Directories of one name are
// not read, so the cost follows what changed, not how much there is. The error is the tree that could
// not be had.
std::expected<std::vector<Change>, ContentId> compare(const TreeSource& source, const ContentId& before,
                                                      const ContentId& after);

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

// Two directories walked side by side. Each step is false when a tree could not be had: `missing`
// says which, and the walk ends.
struct Walk {
    const TreeSource&   source;
    std::vector<Change> changes {};
    ContentId           missing {};

    std::shared_ptr<const Tree> tree(const ContentId& id) {
        auto t = id.empty() ? std::make_shared<const Tree>() : source(id);
        if (!t) missing = id;
        return t;
    }

    // A name on one side only, and all that is in it.
    bool one_side(const std::string& path, const Entry& e, What what) {
        const bool here = what == What::added;
        changes.push_back({path, what, here ? std::nullopt : std::optional{e}, here ? std::optional{e} : std::nullopt});
        return inside(path, e, what);
    }

    bool inside(const std::string& path, const Entry& e, What what) {
        if (e.kind != Kind::directory) return true;
        const auto t = tree(e.content);
        return t && std::ranges::all_of(t->entries(), [&](const auto& child) {
            return one_side(path + "/" + child.first, child.second, what);
        });
    }

    bool both_sides(const std::string& path, const Entry& before, const Entry& after) {
        if (before.kind != after.kind) {
            changes.push_back({path, What::replaced, before, after});
            return inside(path, before, What::removed) && inside(path, after, What::added);
        }
        if (before.kind == Kind::directory) return directories(path + "/", before.content, after.content);
        if (before != after)
            changes.push_back({path, before.content == after.content ? What::attributes : What::changed, before, after});
        return true;
    }

    bool directories(const std::string& prefix, const ContentId& before, const ContentId& after) {
        if (before == after) return true;
        const auto old_tree = tree(before);
        const auto new_tree = old_tree ? tree(after) : nullptr;
        if (!new_tree) return false;
        auto a = old_tree->entries().begin(), a_end = old_tree->entries().end();
        auto b = new_tree->entries().begin(), b_end = new_tree->entries().end();
        bool going = true;
        while (going && (a != a_end || b != b_end)) {
            if (b == b_end || (a != a_end && a->first < b->first)) {
                going = one_side(prefix + a->first, a->second, What::removed);
                ++a;
            } else if (a == a_end || b->first < a->first) {
                going = one_side(prefix + b->first, b->second, What::added);
                ++b;
            } else {
                going = both_sides(prefix + a->first, a->second, b->second);
                ++a, ++b;
            }
        }
        return going;
    }
};

}  // namespace

std::string_view name_of(What what) {
    switch (what) {
        case What::added:      return "added";
        case What::removed:    return "removed";
        case What::changed:    return "changed";
        case What::replaced:   return "replaced";
        case What::attributes: return "attributes";
    }
    return "unknown";
}

std::expected<std::vector<Change>, ContentId> compare(const TreeSource& source, const ContentId& before,
                                                      const ContentId& after) {
    Walk walk {source};
    if (!walk.directories("", before, after)) return std::unexpected(walk.missing);
    return std::move(walk.changes);
}

}  // namespace luban::xfs
