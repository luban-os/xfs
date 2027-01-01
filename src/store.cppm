// luban.xfs.store: one history of many directories -- what the caller opens, and what it asks.
export module luban.xfs.store;

import std;
export import luban.xfs.merge;
export import luban.xfs.work;
export import luban.xfs.writeback;
export import luban.xfs.disk;
export import luban.xfs.bundle;

export namespace luban::xfs {

struct Recorded {
    Version           version;    // the one there was, when nothing changed
    std::vector<Note> notes;
};

struct Merged {
    Version               version;    // with `ours` where there is a conflict; no branch holds it yet
    std::vector<Conflict> conflicts;
};

struct Amount {
    std::uint64_t count { 0 };
    std::uint64_t bytes { 0 };
    bool operator==(const Amount&) const = default;
};

struct Usage {
    Amount contents, trees, versions;    // what the histories hold, each thing once
    Amount packs;     // the files that hold many of those, with what in them is no longer wanted
    Amount frozen;                       // files of the laid out versions (second names counted again)
    Amount spare;                        // files of the copies that are there for the next branches
    std::vector<std::pair<std::string, Amount>> working;    // by scope/branch
};

struct Collected {
    Amount contents, trees, versions;    // what was removed
};

// What a store remembers of the directories it has recorded, so that one that is as it was is answered at once.
struct Memo;

// A directory with a history of its own. It is a handle on the store: copy it as wanted.
class Scope {
public:
    // What `from` holds now, as a version after the last one recorded. Others may be writing: the
    // version is of one moment, or the call says the directory is being changed. Where nothing differs from
    // the last record it is that record's version: the directory is looked through and nothing else is done. The
    // store keeps the record in memory while it is open, for every scope it gave out.
    Result<Recorded> record(kal_dir from, std::string label);
    // A branch at a version, and its writable directory. `carry_from`: the directory the carried
    // names of the rules are copied from. `way`: how it is made, where that matters to the caller.
    Result<WorkingDirectory> derive(const Version& version, std::string_view branch, const Hidden& hidden = {},
                                    std::optional<kal_dir> carry_from = std::nullopt, std::optional<Way> way = {});
    // Makes a copy of this version while nobody waits, or brings the one there is to it: the next branch that is to be a copy
    // begins with that, and only what differs is written then. For a volume that is slow to make files. It takes the room of
    // the directory once more, and stays as collect() is told; `keeping`, as that is told, so that none is made which would not
    // stay. False: there is none now, as where a branch of it would be kept apart, or `stop` was asked for. Collecting waits
    // for it, and whoever derives meanwhile waits for that: `stop` is asked for first.
    Result<bool> prepare(const Version& version, const Hidden& hidden = {}, std::stop_token stop = {},
                         const Keeping& keeping = {.bytes = std::numeric_limits<std::uint64_t>::max()});
    // The one a branch has. `held`: its directory, from whoever still has it in use (WorkingDirectory::open).
    Result<WorkingDirectory> working(std::string_view branch, Directory held = {});
    Result<std::vector<Change>> compare(const Version& before, const Version& after);
    Result<Merged> merge(const Version& base, const Version& ours, const Version& theirs, std::string label,
                         const Settled& settled = {});
    Result<WrittenBack> write_back(const Version& version, kal_dir to, const Version& expected, Time time = Time::of_the_version);
    // Into a branch's working directory, where what was given to it counts as what it was given from.
    Result<WrittenBack> write_back(const Version& version, WorkingDirectory& into, const Version& expected,
                                   Time time = Time::of_the_version);
    Result<Directory> freeze(const Version& version);

    Result<Version> version(const ContentId& id);
    Result<std::optional<Version>> recorded();    // the last record()
    Result<std::optional<Version>> head(std::string_view branch);
    Result<std::vector<std::string>> branches();
    // Fails when the branch is not at `from`; nothing for `from`: the branch is new.
    Result<void> move(std::string_view branch, const std::optional<Version>& from, const Version& to);
    Result<void> drop(std::string_view branch);    // the branch and its working directory
    // A version under a name of its own, which collect() leaves until it is released.
    Result<void> keep(std::string_view name, const Version& version);
    Result<std::optional<Version>> kept(std::string_view name);
    Result<void> release(std::string_view name);
    Result<std::vector<std::string>> keeps();    // the names versions are kept by
    // Versions with all they hold as one row of bytes, for another store; what `has` names is there already. And one that came:
    // its versions, which no branch holds yet, at most so many bytes. `alone`: without the versions before them.
    Result<Bundled> bundle(std::span<const ContentId> holds, std::span<const ContentId> has, const Sink& out, bool alone = false);
    Result<Unbundled> unbundle(Source& from, std::uint64_t most);
    // The bytes of the contents an entry names, a piece at a time.
    Result<std::unique_ptr<Source>> content(const ContentId& id);

private:
    friend class Store;
    Place       place_;
    std::string name_;    // encoded
    Rules       rules_;
    Filter      filter_;
    std::shared_ptr<Memo> memo_;
    std::string under(std::string_view kind, std::string_view name) const;
    Cache       known() const;    // of the last record()
};

class Store {
public:
    // The store in `at`, or a new one in an empty directory. One writer at a time.
    static Result<Store> open(kal_dir at);
    // A store over a storage of the caller's; working directories and laid out versions go in `area`.
    static Result<Store> with(std::shared_ptr<Storage> storage, kal_dir area);

    // `filter`: what the branches of this scope are given in place of some files (luban.xfs.work).
    Result<Scope> scope(std::string_view name, const Rules& rules = {}, Filter filter = {});
    // The scopes there is something of.
    Result<std::vector<std::string>> scopes();
    // All that is known of a scope that has no branch, for a directory that is gone; what it held goes with the next collect().
    // False, and nothing has changed, where it has one.
    Result<bool> forget(std::string_view scope);
    // Removes what no branch, kept version or working directory needs. Of the laid out versions that no branch reads,
    // those `keeping` names stay, with what they were made from, for the next laying out; and of the spare copies.
    Result<Collected> collect(const Keeping& keeping = {});
    // The laid out versions and the spare copies there are, what they take and which of them collect(keeping) would leave. Nothing is
    // removed.
    Result<std::vector<LaidOut>> laid_out(const Keeping& keeping = {});
    Result<Usage> usage();
    // What recording, committing and laying out have done since this store was opened: what costs, counted.
    Work work() const;

private:
    Place                 place_;
    std::shared_ptr<Memo> memo_;
};

}  // namespace luban::xfs

module :private;

import luban.xfs.spare;

namespace luban::xfs {

namespace {

// What keeps versions: branches, kept versions, what directories held before they were written, and
// the records of directories.
constexpr std::array<std::string_view, 4> kRoots {"scopes", "kept", "before", "recorded"};

// What a directory was when it was recorded.
struct Remembered {
    Version       version;
    std::uint64_t doubts { 0 };    // History::doubts when it was made
    Known         known;
    Directories   trees;           // none: `known.names` are the directories and links alone
};

// The record of a directory as it is written under `cache/<scope>`: only a saving.
constexpr std::string_view kRecord = "luban-xfs-record 1\n";

struct Saved {
    ContentId   version;
    std::size_t entries { 0 };
    Listing     names;    // the directories and links
    Cache       cache;
};

std::string encode_record(const ContentId& version, const Listing& names, const Cache& cache) {
    std::string out = std::format("{}version {}\nentries {}\n", kRecord, version.text(), names.size());
    for (const auto& [path, entry] : names) {
        if (entry.kind == Kind::directory) out += std::format("d {} {}\n", path.size(), path);
        if (entry.kind == Kind::link)
            out += std::format("l {} {} {} {}\n", entry.content.text(), entry.size, path.size(), path);
    }
    return out + "files\n" + encode_cache(cache);
}

// Nothing for what is not written so.
std::optional<Saved> decode_record(std::string_view bytes) {
    if (!bytes.starts_with(kRecord)) return std::nullopt;
    bytes.remove_prefix(kRecord.size());
    const auto word = [&bytes](char end) {
        const auto at = std::min(bytes.find(end), bytes.size());
        const auto taken = bytes.substr(0, at);
        bytes.remove_prefix(std::min(at + 1, bytes.size()));
        return taken;
    };
    const auto number = [&word](auto& into, char end) {
        const auto text = word(end);
        const auto [last, problem] = std::from_chars(text.data(), text.data() + text.size(), into);
        return problem == std::errc{} && last == text.data() + text.size();
    };
    Saved out;
    if (word(' ') != "version") return std::nullopt;
    const auto version = ContentId::parse(word('\n'));
    if (!version || word(' ') != "entries" || !number(out.entries, '\n')) return std::nullopt;
    out.version = *version;
    while (bytes.starts_with("d ") || bytes.starts_with("l ")) {
        const bool link = word(' ') == "l";
        Entry entry = directory_entry();
        if (link) {
            const auto target = ContentId::parse(word(' '));
            if (!target) return std::nullopt;
            entry = {Kind::link, *target, 0, 0, false};
            if (!number(entry.size, ' ')) return std::nullopt;
        }
        std::size_t length = 0;
        if (!number(length, ' ') || bytes.size() <= length) return std::nullopt;
        out.names.emplace_hint(out.names.end(), std::string{bytes.substr(0, length)}, std::move(entry));
        bytes.remove_prefix(length + 1);
    }
    if (word('\n') != "files") return std::nullopt;
    out.cache = decode_cache(bytes);
    return out;
}

Result<std::string> encoded(std::string_view name) {
    auto out = encode_name(name);
    if (out.empty() || out.size() > 200)
        return fail(Cause::invalid, std::format("`{}` cannot name a scope or a branch: empty or too long", name));
    return out;
}

struct Marks {
    std::set<ContentId> versions, trees, contents;
};

Result<void> mark_tree(History& history, const ContentId& root, Marks& marks) {
    std::vector<ContentId> todo {root};
    while (!todo.empty()) {
        const auto id = std::move(todo.back());
        todo.pop_back();
        if (!marks.trees.insert(id).second) continue;
        const auto tree = history.tree(id);
        if (!tree) return std::unexpected(tree.error());
        for (const auto& [_, entry] : (*tree)->entries()) {
            if (entry.kind == Kind::directory) todo.push_back(entry.content);
            else marks.contents.insert(entry.content);
        }
    }
    return {};
}

// A version and those before it, `keep` of them along each line; 0: all there are.
Result<void> mark(History& history, const ContentId& head, std::size_t keep, Marks& marks,
                  std::map<ContentId, std::size_t>& nearest) {
    std::vector<std::pair<ContentId, std::size_t>> todo {{head, 1}};
    while (!todo.empty()) {
        const auto [id, depth] = std::move(todo.back());
        todo.pop_back();
        const auto [at, added] = nearest.try_emplace(id, depth);
        if (!added && at->second <= depth) continue;
        at->second = depth;
        const auto there = history.storage().size(Shelf::versions, id);
        if (!there) return std::unexpected(there.error());
        // A parent that was collected is where the history ends. A head that is not there is damage.
        if (!*there && depth > 1) continue;
        const auto version = history.version(id);
        if (!version) return std::unexpected(version.error());
        marks.versions.insert(id);
        if (auto marked = mark_tree(history, version->tree, marks); !marked) return marked;
        if (keep != 0 && depth >= keep) continue;
        for (const auto& parent : version->parents) todo.emplace_back(parent, depth + 1);
    }
    return {};
}

Result<Marks> marks_of(const Place& place) {
    History& history = *place.history;
    Marks marks;
    // By how many to keep: what is marked deeper for one line must not stop a shallower one.
    std::map<std::size_t, std::map<ContentId, std::size_t>> nearest;
    for (const auto root : kRoots) {
        const auto names = history.storage().names(root);
        if (!names) return std::unexpected(names.error());
        for (const auto& name : *names) {
            const auto head = history.head(name);
            if (!head) return std::unexpected(head.error());
            if (!*head) continue;
            const auto from = root.size() + 1;
            const auto scope = name.substr(from, name.find('/', from) - from);
            std::size_t keep = 0;
            const auto rule = history.storage().read("rules/" + scope);
            if (!rule) return std::unexpected(rule.error());
            if (*rule && root != "kept")
                std::from_chars((*rule)->data(), (*rule)->data() + (*rule)->size(), keep);
            if (auto marked = mark(history, **head, keep, marks, nearest[keep]); !marked)
                return std::unexpected(marked.error());
        }
    }
    // What a laid out tree that is being read was made from can be laid again.
    const auto laid = working_laid(place);
    if (!laid) return std::unexpected(laid.error());
    for (const auto& one : *laid)
        if (auto marked = mark_tree(history, one.tree, marks); !marked) return std::unexpected(marked.error());
    const auto given = working_given(place);
    if (!given) return std::unexpected(given.error());
    marks.contents.insert(given->begin(), given->end());
    const auto bases = working_bases(place);
    if (!bases) return std::unexpected(bases.error());
    for (const auto& base : *bases)
        if (auto marked = mark(history, base, 1, marks, nearest[1]); !marked) return std::unexpected(marked.error());
    return marks;
}

Result<Amount> sweep(Storage& storage, Shelf shelf, const std::set<ContentId>& kept) {
    const auto all = storage.list(shelf);
    if (!all) return std::unexpected(all.error());
    Amount gone;
    for (const auto& id : *all) {
        if (kept.contains(id)) continue;
        const auto size = storage.size(shelf, id);
        if (!size) return std::unexpected(size.error());
        if (auto removed = storage.remove(shelf, id); !removed) return std::unexpected(removed.error());
        ++gone.count;
        gone.bytes += size->value_or(0);
    }
    return gone;
}

Result<Amount> held(Storage& storage, Shelf shelf) {
    const auto all = storage.list(shelf);
    if (!all) return std::unexpected(all.error());
    Amount out;
    for (const auto& id : *all) {
        const auto size = storage.size(shelf, id);
        if (!size) return std::unexpected(size.error());
        ++out.count;
        out.bytes += size->value_or(0);
    }
    return out;
}

// The files beneath a directory, if it is there.
Result<Amount> files_beneath(kal_dir base, const std::string& at) {
    Amount out;
    const auto info = look(base, at);
    if (!info) return std::unexpected(info.error());
    if (info->node != Node::directory) return out;
    std::vector<std::string> todo {at};
    while (!todo.empty()) {
        const auto directory = std::move(todo.back());
        todo.pop_back();
        const auto names = list(base, directory);
        // What a program is removing while this counts it, and what the environment keeps to itself, is
        // not counted.
        if (!names && (names.error().cause == Cause::not_found || names.error().cause == Cause::not_allowed)) continue;
        if (!names) return std::unexpected(names.error());
        for (const auto& [name, what] : *names) {
            if (what.node == Node::directory) todo.push_back(directory + "/" + name);
            else if (what.node == Node::file) ++out.count, out.bytes += what.size;
        }
    }
    return out;
}

}  // namespace

struct Memo {
    std::mutex                                                        guard;
    std::map<std::string, std::shared_ptr<const Remembered>, std::less<>> scopes;

    std::shared_ptr<const Remembered> find(const std::string& scope) {
        const std::lock_guard held {guard};
        const auto at = scopes.find(scope);
        return at == scopes.end() ? nullptr : at->second;
    }
    void keep(const std::string& scope, std::shared_ptr<const Remembered> record) {
        const std::lock_guard held {guard};
        scopes.insert_or_assign(scope, std::move(record));
    }
    void forget(const std::string& scope) {
        const std::lock_guard held {guard};
        scopes.erase(scope);
    }
};

std::string Scope::under(std::string_view kind, std::string_view name) const {
    return std::format("{}/{}/{}", kind, name_, encode_name(name));
}

// Only a saving: one that cannot be read is made again.
Cache Scope::known() const {
    const auto kept = place_.history->storage().read("cache/" + name_);
    if (!kept || !*kept) return {};
    auto saved = decode_record(**kept);
    return saved ? std::move(saved->cache) : Cache{};
}

Result<Recorded> Scope::record(kal_dir from, std::string label) {
    const std::shared_lock adding {place_.history->adding()};
    History& history = *place_.history;
    const Patterns skip {rules_.skip, !volume_has(from, kal::fs::case_sensitive)};
    const Patterns carry {rules_.carry, !volume_has(from, kal::fs::case_sensitive)};
    const Patterns only {rules_.only, false, true};
    const auto writing = "writing/" + name_;
    if (const auto right = put_right(history, writing, from); !right) return std::unexpected(right.error());
    const auto writings = Writings::of(history, writing);
    if (!writings) return std::unexpected(writings.error());
    const Classify choose = [&](std::string_view path, Node node) {
        // Never read into the store, and no version says they are there.
        if (skip.match(path) || carry.match(path) || writings->has(path)) return Take::ignore;
        if (only.empty() || only.match(path) || (node == Node::directory && only.may_match_beneath(path)))
            return Take::record;
        return Take::ignore;
    };

    // What is remembered is of the last record only while the store names that one: another may have recorded since.
    const auto ref  = "recorded/" + name_;
    const auto last = history.head(ref);
    if (!last) return std::unexpected(last.error());
    const auto doubts = history.doubts();
    auto was = memo_->find(name_);
    if (was && (!*last || was->version.id != **last || was->doubts != doubts)) was.reset();
    Cache earlier;    // of a record that is not the last: it only saves reading
    if (!was) {
        const auto kept = history.storage().read("cache/" + name_);
        auto saved = kept && *kept ? decode_record(**kept) : std::optional<Saved>{};
        if (saved && *last && saved->version == **last) {
            auto version = history.version(**last);
            if (!version) return std::unexpected(version.error());
            was = std::make_shared<const Remembered>(Remembered{
                std::move(*version), doubts,
                {saved->entries, std::make_shared<const Listing>(std::move(saved->names)), std::move(saved->cache)}, {}});
        } else if (saved) {
            earlier = std::move(saved->cache);
        }
    }
    std::optional<Version> before;
    if (was) {
        before = was->version;
    } else if (*last) {
        auto version = history.version(**last);
        if (!version) return std::unexpected(version.error());
        before = std::move(*version);
    }
    // The names of the last version and the trees of its directories: wanted only where something differs.
    std::shared_ptr<const Listing> names;
    Directories trees;
    const auto previous = [&]() -> Result<const Listing*> {
        if (names || !before) return names.get();
        if (was && !was->trees.empty()) {
            names = was->known.names;
            trees = was->trees;
            return names.get();
        }
        auto listing = history.listing(before->tree, &trees);
        if (!listing) return std::unexpected(listing.error());
        names = std::make_shared<const Listing>(std::move(*listing));
        return names.get();
    };
    const auto as_before = [&](const Listing& listing) {
        const auto had = previous();
        return had && *had && listing == **had;
    };
    auto taken = snapshot(history, from, choose, was ? was->known.cache : earlier,
                          {.known = as_before, .before = was ? &was->known : nullptr});
    if (!taken) return std::unexpected(taken.error());
    if (taken->unchanged) {
        Recorded out {was->version, std::move(taken->notes)};
        memo_->keep(name_, std::move(was));
        return out;
    }

    const auto had = previous();
    if (!had) return std::unexpected(had.error());
    const Listing none;
    const auto changed = differing(*had ? **had : none, taken->listing);
    std::optional<Version> version;
    if (before && changed.empty()) {
        version = before;
    } else {
        const auto tree = trees_anew(taken->listing, trees, changed, [&history](const Tree& made) {
            ++history.work().trees;
            return history.put_tree(made);
        });
        if (!tree) return std::unexpected(tree.error());
        if (before && before->tree == *tree) version = before;
        if (!version) {
            auto made = history.put_version(*tree, *last ? std::vector{**last} : std::vector<ContentId>{}, std::move(label));
            if (!made) return std::unexpected(made.error());
            if (auto moved = history.move(ref, *last, made->id); !moved) return std::unexpected(moved.error());
            version = std::move(*made);
        }
    }
    if (auto settled = history.storage().settle(); !settled) return std::unexpected(settled.error());
    const auto listing = std::make_shared<const Listing>(std::move(taken->listing));
    if (!was || was->version.id != version->id || !changed.empty() || was->known.cache != taken->cache) {
        ++history.work().records;
        if (auto saved = history.storage().note("cache/" + name_, encode_record(version->id, *listing, taken->cache)); !saved)
            return std::unexpected(saved.error());
    }
    memo_->keep(name_, std::make_shared<const Remembered>(Remembered{
                           *version, doubts, {listing->size(), listing, std::move(taken->cache)}, std::move(trees)}));
    return Recorded{std::move(*version), std::move(taken->notes)};
}

Result<WorkingDirectory> Scope::derive(const Version& version, std::string_view branch, const Hidden& hidden,
                                       std::optional<kal_dir> carry_from, std::optional<Way> way) {
    const auto name = encoded(branch);
    if (!name) return std::unexpected(name.error());
    const std::shared_lock adding {place_.history->adding()};
    return WorkingDirectory::derive(place_, {name_, *name, version, rules_, hidden, carry_from, way, filter_});
}

Result<bool> Scope::prepare(const Version& version, const Hidden& hidden, std::stop_token stop, const Keeping& keeping) {
    const std::shared_lock adding {place_.history->adding()};
    return WorkingDirectory::prepare(place_, {name_, {}, version, rules_, hidden, {}, {}, filter_}, keeping, std::move(stop));
}

Result<WorkingDirectory> Scope::working(std::string_view branch, Directory held) {
    const auto name = encoded(branch);
    if (!name) return std::unexpected(name.error());
    return WorkingDirectory::open(place_, name_, *name, std::move(held), filter_);
}

Result<std::vector<Change>> Scope::compare(const Version& before, const Version& after) {
    std::optional<Error> failed;
    const TreeSource source = [&](const ContentId& id) -> std::shared_ptr<const Tree> {
        auto tree = place_.history->tree(id);
        if (tree) return *tree;
        failed = tree.error();
        return nullptr;
    };
    auto changes = xfs::compare(source, before.tree, after.tree);
    if (!changes) return std::unexpected(failed.value_or(Error{Cause::damaged, "a tree is missing"}));
    return std::move(*changes);
}

Result<Merged> Scope::merge(const Version& base, const Version& ours, const Version& theirs, std::string label,
                            const Settled& settled) {
    const std::shared_lock adding {place_.history->adding()};
    auto merged = merge_trees(*place_.history, base.tree, ours.tree, theirs.tree, settled);
    if (!merged) return std::unexpected(merged.error());
    auto version = place_.history->put_version(merged->tree, {ours.id, theirs.id}, std::move(label));
    if (!version) return std::unexpected(version.error());
    if (auto settled = place_.history->storage().settle(); !settled) return std::unexpected(settled.error());
    return Merged{std::move(*version), std::move(merged->conflicts)};
}

Result<WrittenBack> Scope::write_back(const Version& version, kal_dir to, const Version& expected, Time time) {
    const std::shared_lock adding {place_.history->adding()};
    return xfs::write_back(*place_.history, to, {version, expected, rules_, "before/" + name_, "writing/" + name_, known(), time});
}

Result<WrittenBack> Scope::write_back(const Version& version, WorkingDirectory& into, const Version& expected,
                                      Time time) {
    return into.write_back({version, expected, rules_, "before/" + name_, "writing/" + name_, known(), time});
}

Result<Directory> Scope::freeze(const Version& version) {
    const std::shared_lock adding {place_.history->adding()};
    return xfs::freeze(place_, name_, version, filter_);
}

Result<Version> Scope::version(const ContentId& id) { return place_.history->version(id); }

Result<std::optional<Version>> Scope::recorded() {
    const auto head = place_.history->head("recorded/" + name_);
    if (!head) return std::unexpected(head.error());
    if (!*head) return std::nullopt;
    auto version = place_.history->version(**head);
    if (!version) return std::unexpected(version.error());
    return std::optional{std::move(*version)};
}

Result<std::optional<Version>> Scope::head(std::string_view branch) {
    const auto id = place_.history->head(under("scopes", branch));
    if (!id) return std::unexpected(id.error());
    if (!*id) return std::nullopt;
    auto version = place_.history->version(**id);
    if (!version) return std::unexpected(version.error());
    return std::optional{std::move(*version)};
}

namespace {

Result<std::vector<std::string>> names_in(Storage& storage, const std::string& under) {
    const auto names = storage.names(under);
    if (!names) return std::unexpected(names.error());
    std::vector<std::string> out;
    for (const auto& name : *names) out.push_back(decode_name(name.substr(under.size() + 1)));
    std::ranges::sort(out);
    return out;
}

}  // namespace

Result<std::vector<std::string>> Scope::branches() { return names_in(place_.history->storage(), "scopes/" + name_); }
Result<std::vector<std::string>> Scope::keeps() { return names_in(place_.history->storage(), "kept/" + name_); }

Result<void> Scope::move(std::string_view branch, const std::optional<Version>& from, const Version& to) {
    const auto name = encoded(branch);
    if (!name) return std::unexpected(name.error());
    const std::shared_lock adding {place_.history->adding()};
    return place_.history->move(under("scopes", branch), from ? std::optional{from->id} : std::nullopt, to.id);
}

Result<void> Scope::drop(std::string_view branch) {
    const auto name = encoded(branch);
    if (!name) return std::unexpected(name.error());
    const auto at = "work/" + name_ + "/" + *name;
    const auto info = look(place_.at(), at);
    if (!info) return std::unexpected(info.error());
    if (info->node == Node::directory) {
        // Refused while it is open: opening takes its lock.
        std::optional<File> held;
        if (volume_has(place_.area->get(), kal::fs::locks)) {
            auto lock = File::open(place_.at(), at + "/lock",
                                   kal::fs::open::read | kal::fs::open::write | kal::fs::open::create);
            if (!lock) return std::unexpected(lock.error());
            if (kal::fs::lock_range(lock->get(), 0, 0, kal::fs::lock::exclusive) != kal_ok)
                return fail(Cause::busy, "the branch's working directory is open");
            held = std::move(*lock);
        }
        // Where a file that is open is not removed, the lock goes first.
        if (!volume_has(place_.area->get(), kal::fs::remove_open)) held.reset();
        if (auto removed = remove_all(place_.area->get(), at); !removed) return removed;
    }
    return place_.history->storage().erase(under("scopes", branch));
}

Result<void> Scope::keep(std::string_view name, const Version& version) {
    if (auto ok = encoded(name); !ok) return std::unexpected(ok.error());
    const std::shared_lock adding {place_.history->adding()};
    // Only what is still there can be kept.
    if (auto there = place_.history->version(version.id); !there) return std::unexpected(there.error());
    return place_.history->storage().write(under("kept", name), version.id.text());
}

Result<std::optional<Version>> Scope::kept(std::string_view name) {
    const auto id = place_.history->head(under("kept", name));
    if (!id) return std::unexpected(id.error());
    if (!*id) return std::nullopt;
    auto version = place_.history->version(**id);
    if (!version) return std::unexpected(version.error());
    return std::optional{std::move(*version)};
}

Result<void> Scope::release(std::string_view name) { return place_.history->storage().erase(under("kept", name)); }

Result<Bundled> Scope::bundle(std::span<const ContentId> holds, std::span<const ContentId> has, const Sink& out, bool alone) {
    const std::shared_lock adding {place_.history->adding()};    // nothing of it is collected on the way
    return write_bundle(*place_.history, holds, has, out, alone);
}

Result<Unbundled> Scope::unbundle(Source& from, std::uint64_t most) {
    const std::shared_lock adding {place_.history->adding()};
    return read_bundle(*place_.history, from, most);
}

Result<std::unique_ptr<Source>> Scope::content(const ContentId& id) { return place_.history->content(id); }

Result<Store> Store::open(kal_dir at) {
    auto storage = directory_storage(at);
    if (!storage) return std::unexpected(storage.error());
    return with(std::move(*storage), at);
}

Result<Store> Store::with(std::shared_ptr<Storage> storage, kal_dir area) {
    auto held = open_directory(area, "");
    if (!held) return std::unexpected(held.error());
    Store store;
    store.place_ = {std::make_shared<History>(std::move(storage)), std::make_shared<const Directory>(std::move(*held))};
    store.memo_ = std::make_shared<Memo>();
    return store;
}

Result<Scope> Store::scope(std::string_view name, const Rules& rules, Filter filter) {
    const auto part = encoded(name);
    if (!part) return std::unexpected(part.error());
    Scope scope;
    scope.place_ = place_;
    scope.name_  = *part;
    scope.rules_  = rules;
    scope.filter_ = std::move(filter);
    scope.memo_   = memo_;
    // How much to keep is wanted when nobody has the scope in hand.
    const auto keep = std::to_string(rules.keep);
    const auto kept = place_.history->storage().read("rules/" + *part);
    if (!kept) return std::unexpected(kept.error());
    if (*kept != keep) {
        if (auto written = place_.history->storage().write("rules/" + *part, keep); !written)
            return std::unexpected(written.error());
    }
    return scope;
}

namespace {

// The scope a name of one of the roots is of, encoded.
std::string_view scope_in(std::string_view root, std::string_view name) {
    name.remove_prefix(root.size() + 1);
    return name.substr(0, name.find('/'));
}

}  // namespace

Result<std::vector<std::string>> Store::scopes() {
    std::set<std::string> out;
    for (const auto root : kRoots) {
        const auto names = place_.history->storage().names(root);
        if (!names) return std::unexpected(names.error());
        for (const auto& name : *names) out.insert(decode_name(scope_in(root, name)));
    }
    return out | std::ranges::to<std::vector>();
}

Result<bool> Store::forget(std::string_view scope) {
    const auto part = encoded(scope);
    if (!part) return std::unexpected(part.error());
    Storage& storage = place_.history->storage();
    std::vector<std::string> going {"cache/" + *part, "rules/" + *part};
    for (const auto* kind : {"writing/", "laid/"}) {
        auto names = storage.names(kind + *part);
        if (!names) return std::unexpected(names.error());
        going.append_range(std::move(*names));
    }
    for (const auto root : kRoots) {
        const auto names = storage.names(root);
        if (!names) return std::unexpected(names.error());
        for (const auto& name : *names) {
            if (scope_in(root, name) != *part) continue;
            if (root == "scopes") return false;
            going.push_back(name);
        }
    }
    for (const auto& name : going)
        if (auto gone = storage.erase(name); !gone) return std::unexpected(gone.error());
    if (auto gone = forget_spare(place_.at(), *part); !gone) return std::unexpected(gone.error());
    memo_->forget(*part);
    return true;
}

namespace {

// The laid out versions of a store's, with what becomes of them.
Result<std::vector<LaidOut>> stock(const Place& place, const Keeping& keeping) {
    const auto laid = working_laid(place);
    if (!laid) return std::unexpected(laid.error());
    const auto read = *laid | std::views::transform(&Laid::name) | std::ranges::to<std::set<std::string>>();
    const auto made = spares(place.at());
    if (!made) return std::unexpected(made.error());
    std::set<std::string, std::less<>> known;
    for (const auto root : kRoots) {
        const auto names = place.history->storage().names(root);
        if (!names) return std::unexpected(names.error());
        for (const auto& name : *names) known.emplace(scope_in(root, name));
    }
    // That of a scope which was forgotten while somebody had it in hand is of no time, as one that was not finished.
    auto also = *made | std::views::transform([&known](const Spare& s) {
        return LaidOut{.scope = s.scope, .name = s.name, .tree = s.tree, .bytes = s.bytes, .used_ns = known.contains(s.scope) ? s.made_ns : 0, .spare = true};
    }) | std::ranges::to<std::vector>();
    return laid_out(*place.history, place.at(), read, keeping, std::move(also));
}

// What the laid out versions that stay were made from, so that the next one can be told from them. One whose history
// is not all there does not stay, nor what stands on it.
void mark_kept(History& history, std::vector<LaidOut>& all, Marks& marks) {
    std::set<std::string> lost;
    for (auto& entry : all) {
        // A spare is told from the next version by what is in it, and needs nothing of the store for that.
        if (!entry.stays || entry.in_use || entry.spare) continue;
        Marks one;
        if (!mark_tree(history, entry.tree, one)) {
            entry.stays = false;
            lost.insert(entry.name);
            continue;
        }
        marks.trees.merge(one.trees);
        marks.contents.merge(one.contents);
    }
    for (auto& entry : all) {
        const auto base = base_of(entry.name);
        if (base && !entry.in_use && lost.contains(*base)) entry.stays = false;
    }
}

}  // namespace

Result<std::vector<LaidOut>> Store::laid_out(const Keeping& keeping) {
    const std::unique_lock alone {place_.history->adding()};
    auto all = stock(place_, keeping);
    if (!all) return std::unexpected(all.error());
    for (auto& entry : *all) entry.scope = decode_name(entry.scope);
    return all;
}

Result<Collected> Store::collect(const Keeping& keeping) {
    const std::unique_lock alone {place_.history->adding()};
    // Everything is marked before anything goes, from what the storage holds and nothing remembered: a
    // history that cannot be read loses nothing.
    place_.history->forget();
    auto marks = marks_of(place_);
    if (!marks) return std::unexpected(marks.error());
    // What is wanted and missing is damage, and damage is said before anything goes.
    for (const auto& id : marks->contents) {
        const auto there = place_.history->storage().size(Shelf::contents, id);
        if (!there) return std::unexpected(there.error());
        if (!*there) return fail(Cause::damaged, "the store lacks " + id.text() + ": nothing was removed");
    }
    // Laid out trees are made again when asked for, and their second names hold contents. Those a branch reads stay,
    // and those the caller has kept.
    auto laid = stock(place_, keeping);
    if (!laid) return std::unexpected(laid.error());
    mark_kept(*place_.history, *laid, *marks);
    if (auto cleared = clear_laid(*place_.history, place_.at(), *laid); !cleared) return std::unexpected(cleared.error());
    Storage& storage = place_.history->storage();
    Collected out;
    // What names goes before what is named.
    for (const auto& [shelf, kept, amount] : {std::tuple{Shelf::versions, &marks->versions, &out.versions},
                                              std::tuple{Shelf::trees, &marks->trees, &out.trees},
                                              std::tuple{Shelf::contents, &marks->contents, &out.contents}}) {
        const auto gone = sweep(storage, shelf, *kept);
        if (!gone) return std::unexpected(gone.error());
        *amount = *gone;
        place_.history->forget();
    }
    if (auto compacted = storage.compact(); !compacted) return std::unexpected(compacted.error());
    return out;
}

Work Store::work() const {
    const Counted& done = place_.history->work();
    return {done.read, done.asked, done.trees, done.records, done.placed};
}

Result<Usage> Store::usage() {
    const std::shared_lock adding {place_.history->adding()};
    Storage& storage = place_.history->storage();
    Usage out;
    for (const auto& [shelf, amount] : {std::pair{Shelf::contents, &out.contents}, std::pair{Shelf::trees, &out.trees},
                                        std::pair{Shelf::versions, &out.versions}}) {
        const auto one = held(storage, shelf);
        if (!one) return std::unexpected(one.error());
        *amount = *one;
    }
    const auto packing = storage.packing();
    if (!packing) return std::unexpected(packing.error());
    out.packs = {packing->files, packing->bytes};
    // Whoever works in a branch may be writing while its files are counted.
    const kal_dir area = place_.area->get();
    const auto frozen = files_beneath(area, "frozen");
    if (!frozen) return std::unexpected(frozen.error());
    out.frozen = *frozen;
    const auto spare = files_beneath(area, "spare");
    if (!spare) return std::unexpected(spare.error());
    out.spare = *spare;
    const auto working = working_directories(place_.at());
    if (!working) return std::unexpected(working.error());
    for (const auto& [scope, branch] : *working) {
        // Of a copy the files; of a branch kept apart all that the environment keeps for it, however it
        // arranges that. What it shares with the version is counted too where it cannot be told.
        const auto at = "work/" + scope + "/" + branch;
        auto amount = files_beneath(area, at + "/files");
        const auto kept = files_beneath(area, at + "/kept");
        if (!amount) return std::unexpected(amount.error());
        if (!kept) return std::unexpected(kept.error());
        amount->count += kept->count, amount->bytes += kept->bytes;
        out.working.emplace_back(decode_name(scope) + "/" + decode_name(branch), *amount);
    }
    return out;
}

}  // namespace luban::xfs
