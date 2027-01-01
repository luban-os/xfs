// luban.xfs.laid: versions laid out as directories under `frozen/`, to be read: all of a version, or one layer of what
// differs from it over one that is all of another. A layer stands on a full one and never on a layer: a branch is one
// more, and Linux stacks two at most.
export module luban.xfs.laid;

import std;
export import luban.xfs.compare;
export import luban.xfs.history;
export import luban.xfs.record;

export namespace luban::xfs {

// What of a version is shown.
using Wanted = std::function<bool(const std::string& path, Kind kind)>;

// A layer is made where at most this many names differ from the full one, and at most one in so many of all.
inline constexpr std::size_t kLayerNames = 2000, kLayerShare = 10;

struct Placed {
    Cache                    index;
    std::vector<std::string> unplaced;
};
// What a directory holds already, and what was noted of its files.
struct Found {
    Listing listing;
    Cache   index;
};
// Lays out what `wanted` takes of a listing in an empty directory that nobody else has yet. A name the volume cannot
// hold beside another is left out and said. `linked`: a file may be a second name of what the store holds. `there`: the
// directory is not empty but holds this, of which clear_others() left what stays; two names of it that the volume takes
// for one are refused then. Whoever asks for `stop` is answered by a failure.
Result<Placed> lay_out(History& history, const Listing& listing, const Base& into, const Wanted& wanted, bool linked,
                       const Found* there = nullptr, std::stop_token stop = {});
// Removes what is there and not as the listing has it.
Result<void> clear_others(const Base& into, const Found& there, const Listing& listing, const Wanted& wanted);

// What a file takes of a volume, roughly: whole blocks.
std::uint64_t room_of(std::uint64_t size);

// For whom a version is laid out, and what of it: `what` tells `wanted` from any other that may be asked of a tree.
struct Showing {
    std::string scope;    // encoded
    std::string what;
    Wanted      wanted;
};

// A version laid out: its name beneath the area and, where it is a layer, the directory it is read by.
struct Shown {
    std::string                      name;
    std::shared_ptr<const Directory> layer;
};

// The version of a tree laid out: one there is already, else a layer over the last full one of this scope, else all of
// it. Fails as unsupported where the volume cannot hold all of it.
Result<Shown> lay_shown(History& history, const Base& area, const Showing& showing, const ContentId& tree);
// The one of that name, which a branch reads: whole again if a loss of power cut it short. In place of a layer that
// another program reads through, or that never became whole, comes one of another name that holds the same: the branch
// reads that one from then on.
Result<Shown> shown_by(History& history, const Base& area, const Showing& showing, const std::string& name);

// Of the name of a layer, the full one it stands on; nothing for the name of a full one.
std::optional<std::string> base_of(std::string_view name);
// The tree a laid out version of that name was made from.
std::optional<ContentId> tree_of_laid(std::string_view name);

bool can_keep_apart(kal_dir kept);
// The directory that reads `base` and keeps changes in `at`/kept. Refused as busy while somebody holds one over the same.
Result<Directory> apart_over(kal_dir base, const Base& area, const std::string& at);

// How much is kept of the laid out versions that nothing reads, so that the next laying out has something to be a layer
// over. The limits are the caller's; as it stands nothing is kept. A full volume keeps little of them, however large it is.
struct Keeping {
    std::chrono::nanoseconds age { 0 };               // what was not used for longer goes; nought: nothing is kept
    std::uint64_t            bytes { 0 };             // what is kept takes no more than this
    std::uint32_t            of_free_percent { 0 };   // nor more than this much of what the volume has free without it; nought: that is not asked
    bool                     spares { false };        // the spare copies as well (luban.xfs.spare); else they go
};

struct LaidOut {
    std::string   scope;             // who used it last; empty where nothing is noted of it
    std::string   name;              // beneath the area
    ContentId     tree;
    std::uint64_t bytes { 0 };       // about what it takes of the volume
    std::int64_t  used_ns { 0 };     // since 1970
    bool          layer { false };
    bool          spare { false };   // not laid out to be read: the copy the next branch begins with
    bool          in_use { false };  // a branch reads it, or a program, or a layer that is in use stands on it
    bool          stays { false };   // what is in use, and what `Keeping` leaves
};

// Every laid out version there is and what becomes of it: of each scope, and of each selection of names it shows, the
// full one laid out last and the layer on it used last stay, within the limits; the least lately used goes first. `read`:
// those the branches read. `spares`: the spare copies, which are held to the same limits. Nothing is removed. The scopes
// are encoded.
Result<std::vector<LaidOut>> laid_out(History& history, const Base& area, const std::set<std::string>& read,
                                      const Keeping& keeping, std::vector<LaidOut> spares = {});
// Removes those of `all` that do not stay, and what was noted of them.
Result<void> clear_laid(History& history, const Base& area, const std::vector<LaidOut>& all);

// How much `Keeping` leaves of what is kept on a volume, of which `ours` is held or about to go.
std::uint64_t most_of(const Keeping& keeping, kal_dir volume, std::uint64_t ours);

}  // namespace luban::xfs

module :private;

import openkal.fs;        // the free room of a volume
import luban.xfs.pack;    // kPackedMost: what of a full one takes room of its own
import luban.xfs.rules;   // folded

// openkal 0.27.4. Named weakly (openkal, clause 12.2): an image is also run by loaders that predate it, which
// bind nothing to the name.
extern "C" [[gnu::weak]] int kal_fs_dir_apart(struct kal_dir base, struct kal_dir kept, struct kal_dir* out);

namespace luban::xfs {

namespace {

constexpr std::string_view kFrozen = "frozen/";
constexpr std::string_view kReady  = "/ready";    // of a layer: all that differs is in it
constexpr std::size_t      kHeld   = 16;          // layers held open at most: each is a mount

// A file of a version written into a directory, or given a second name there. It is not waited for: what
// is laid out can be laid again from what the store holds.
Result<std::optional<Cached>> place_file(History& history, const Base& into, const std::string& path, const Entry& entry,
                                         bool linked) {
    ++history.work().placed;
    if (linked) {
        const auto named = history.storage().link(entry.content, into, path, entry.modified_ns, entry.executable);
        if (!named) return std::unexpected(named.error());
        if (*named) return std::nullopt;
    }
    auto source = history.content(entry.content);
    if (!source) return std::unexpected(source.error());
    auto file = File::open(into, path, kal::fs::open::write | kal::fs::open::create | kal::fs::open::exclusive);
    if (!file) return std::unexpected(file.error());
    std::vector<std::byte> piece(std::min<std::uint64_t>(entry.size + 1, 1 << 17));
    while (true) {
        const auto n = (*source)->read(piece);
        if (!n) return std::unexpected(n.error());
        if (*n == 0) break;
        if (auto written = file->write(std::span{piece}.first(*n)); !written) return std::unexpected(written.error());
    }
    if (volume_has(into.directory, kal::fs::modified_time)) {
        if (auto timed = file->set_modified(entry.modified_ns); !timed) return std::unexpected(timed.error());
    }
    if (entry.executable && volume_has(into.directory, kal::fs::executable)) {
        if (auto marked = set_executable(into, path, true); !marked) return std::unexpected(marked.error());
    }
    const auto info = file->info();
    if (!info) return std::unexpected(info.error());
    return Cached{info->size,        info->modified_ns, info->changed_ns, info->identity,
                  entry.modified_ns, entry.executable,  entry.content};
}

bool not_held(const Error& error) { return error.cause == Cause::exists || error.cause == Cause::invalid; }

// A directory or a link of a version.
Result<void> place_name(History& history, const Base& into, const std::string& path, const Entry& entry) {
    if (entry.kind == Kind::directory) return make_directory(into, path);
    const auto target = history.content_bytes(entry.content);
    if (!target) return std::unexpected(target.error());
    return make_link(into, path, *target);
}

// A tree laid out before the store was last opened was never waited for: what a loss of power cut short or
// lost is laid again.
Result<void> make_right(History& history, const Base& into, const std::string& path, const Entry& entry) {
    const auto info = look(into, path);
    if (!info) return std::unexpected(info.error());
    const auto node = entry.kind == Kind::directory ? Node::directory
                    : entry.kind == Kind::link      ? Node::link
                                                    : Node::file;
    if (info->node == node && (node != Node::file || info->size == entry.size)) return {};
    if (info->node != Node::absent)
        if (auto removed = remove_all(into, path); !removed) return removed;
    if (entry.kind != Kind::file) return place_name(history, into, path, entry);
    if (auto placed = place_file(history, into, path, entry, false); !placed) return std::unexpected(placed.error());
    return {};
}

Result<void> make_whole(History& history, const Listing& listing, const Base& into) {
    std::vector<const Listing::value_type*> files;
    for (const auto& one : listing) {
        if (one.second.kind == Kind::file) files.push_back(&one);
        else if (auto right = make_right(history, into, one.first, one.second); !right) return right;
    }
    return in_parallel(files.size(), [&](std::size_t i) { return make_right(history, into, files[i]->first, files[i]->second); });
}

std::string hex_of(const ContentId& id) { return id.text().substr(id.text().find(':') + 1); }

// All of what `wanted` takes of a tree, under frozen/. Whole or not there; one laid out before the store was opened is
// made whole first.
struct Full {
    std::string   name;
    std::uint64_t names { 0 };
    std::uint64_t bytes { 0 };
};

Result<Full> lay_full(History& history, const Base& area, const ContentId& tree, const Wanted& wanted) {
    auto listing = history.listing(tree);
    if (!listing) return std::unexpected(listing.error());
    std::string left;
    std::erase_if(*listing, [&](const auto& entry) {
        if (wanted(entry.first, entry.second.kind)) return false;
        left += entry.first + '\0';
        return true;
    });
    Full out {std::string{kFrozen} + hex_of(tree), listing->size(), 0};
    if (!left.empty()) out.name += "-" + hex_of(ContentId::of(left)).substr(0, 16);
    // Files of more than this are objects of their own, and a second name of one takes no room.
    std::set<ContentId> named;
    for (const auto& [_, entry] : *listing)
        if (entry.kind == Kind::file && (entry.size <= kPackedMost || !named.insert(entry.content).second))
            out.bytes += room_of(entry.size);
    const auto info = look(area, out.name);
    if (!info) return std::unexpected(info.error());
    if (info->node == Node::directory) {
        if (history.laid().contains(out.name)) return out;
        const auto held = open_directory(area, out.name);
        if (!held) return std::unexpected(held.error());
        if (auto whole = make_whole(history, *listing, trusted(held->get())); !whole) return std::unexpected(whole.error());
    } else {
        const auto making = out.name + ".new";
        if (auto cleared = remove_all(area, making); !cleared) return std::unexpected(cleared.error());
        {
            auto into = make_directories(area, making);
            if (!into) return std::unexpected(into.error());
            // A second name writes into what the store holds: only where the tree can be given out to be read.
            const auto placed = lay_out(history, *listing, trusted(into->get()), [](const std::string&, Kind) { return true; },
                                        volume_has(into->get(), kal::fs::attenuate));
            if (!placed) return std::unexpected(placed.error());
            if (!placed->unplaced.empty())
                return fail(Cause::unsupported, std::format("this volume cannot hold {} as the version has it",
                                                            placed->unplaced.front()));
        }
        // Renamed with no handle left on it.
        if (auto named_ = rename_name(area, making, area, out.name); !named_) return std::unexpected(named_.error());
    }
    history.laid().insert(out.name);
    return out;
}

// The full one of that name, whole. Its listing is read only the first time since the store was opened.
Result<void> whole_full(History& history, const Base& area, const std::string& name, const Wanted& wanted) {
    const auto info = look(area, name);
    if (!info) return std::unexpected(info.error());
    const auto tree = tree_of_laid(name);
    if (info->node != Node::directory || !tree) return fail(Cause::damaged, "the laid out version that is read is gone: " + name);
    if (history.laid().contains(name)) return {};
    const auto full = lay_full(history, area, *tree, wanted);
    if (!full) return std::unexpected(full.error());
    return {};
}

// What differs between two trees of what is shown; nothing where one of them cannot be had.
std::optional<std::vector<Change>> differences(History& history, const ContentId& before, const ContentId& after,
                                               const Wanted& wanted) {
    const TreeSource source = [&history](const ContentId& id) -> std::shared_ptr<const Tree> {
        const auto tree = history.tree(id);
        return tree ? *tree : nullptr;
    };
    auto changes = compare(source, before, after);
    if (!changes) return std::nullopt;
    for (auto& change : *changes) {
        if (change.before && !wanted(change.path, change.before->kind)) change.before.reset();
        if (change.after && !wanted(change.path, change.after->kind)) change.after.reset();
    }
    std::erase_if(*changes, [](const Change& c) { return !c.before && !c.after; });
    return std::move(*changes);
}

// The names that differ, made so in the directory of a layer. A new layer holds what the full one does.
Result<void> write_layer(History& history, const Base& into, std::vector<Change> changes) {
    std::ranges::sort(changes, {}, &Change::path);
    // What was there goes, each directory after what it holds.
    for (const auto& change : std::views::reverse(changes)) {
        if (!change.before) continue;
        const auto removed = remove_name(into, change.path);
        if (!removed && removed.error().cause != Cause::not_found) return removed;
    }
    std::vector<const Change*> files;
    for (const auto& change : changes) {
        if (!change.after) continue;
        if (change.after->kind == Kind::file) files.push_back(&change);
        else if (auto made = place_name(history, into, change.path, *change.after); !made) return made;
    }
    return in_parallel(files.size(), [&](std::size_t i) -> Result<void> {
        const auto placed = place_file(history, into, files[i]->path, *files[i]->after, false);
        if (!placed) return std::unexpected(placed.error());
        return {};
    });
}

// A layer laid out before the store was opened: each name that differs is looked at.
Result<void> mend_layer(History& history, const Base& into, std::vector<Change> changes) {
    std::ranges::sort(changes, {}, &Change::path);
    for (const auto& change : std::views::reverse(changes)) {
        if (change.after) continue;
        if (auto removed = remove_all(into, change.path); !removed) return removed;
    }
    for (const auto& change : changes) {
        if (!change.after) continue;
        if (auto right = make_right(history, into, change.path, *change.after); !right) return right;
    }
    return {};
}

void hold(History& history, const std::string& name, std::shared_ptr<const Directory> handle) {
    history.layers().emplace_front(name, std::move(handle));
    while (history.layers().size() > kHeld) history.layers().pop_back();
}

// The layer of that name, held. Nothing where it cannot be had: another program reads through it, or it is not whole,
// as one a loss of power took the end of.
Result<std::optional<Shown>> hold_layer(History& history, const Base& area, const std::string& name,
                                        const Wanted& wanted) {
    auto& held = history.layers();
    if (const auto at = std::ranges::find(held, name, &std::pair<std::string, std::shared_ptr<const Directory>>::first);
        at != held.end()) {
        held.splice(held.begin(), held, at);
        return std::optional{Shown{name, held.front().second}};
    }
    const auto ready = look(area, name + std::string{kReady});
    if (!ready) return std::unexpected(ready.error());
    const auto base = base_of(name);
    const auto tree = tree_of_laid(name), under = base ? tree_of_laid(*base) : std::nullopt;
    if (!tree || !under) return fail(Cause::damaged, "a working directory names a laid out tree that is none: " + name);
    if (ready->node != Node::file) return std::nullopt;
    if (auto whole = whole_full(history, area, *base, wanted); !whole) return std::unexpected(whole.error());
    const auto below = open_directory(area, *base);
    if (!below) return std::unexpected(below.error());
    auto handle = apart_over(below->get(), area, name);
    if (!handle && handle.error().cause == Cause::busy) return std::nullopt;
    if (!handle) return std::unexpected(handle.error());
    if (!history.laid().contains(name)) {
        auto changes = differences(history, *under, *tree, wanted);
        if (!changes) return fail(Cause::damaged, "the store lacks a tree of a layer: " + name);
        if (auto mended = mend_layer(history, trusted(handle->get()), std::move(*changes)); !mended)
            return std::unexpected(mended.error());
        history.laid().insert(name);
    }
    const auto shared = std::make_shared<const Directory>(std::move(*handle));
    hold(history, name, shared);
    return std::optional{Shown{name, shared}};
}

// What is noted of a laid out version, under `laid/<scope>/<selection>/<name>`: only what collecting and the next laying out go by.
struct Noted {
    std::string   name;    // beneath the area
    std::string   what;
    ContentId     tree;
    std::uint64_t names { 0 }, bytes { 0 };
    std::int64_t  made { 0 }, used { 0 };
};

// Each selection has its own: a full one that leaves nothing out is that of several.
std::string noted_at(const std::string& scope, const std::string& what, std::string_view name) {
    return std::format("laid/{}/{}/{}", scope, what, name.substr(kFrozen.size()));
}

std::string encode_noted(const Noted& n) {
    return std::format("{} {} {} {} {} {}", n.what, n.tree.text(), n.names, n.bytes, n.made, n.used);
}

std::optional<Noted> decode_noted(std::string_view name, std::string_view value) {
    Noted out;
    out.name = std::string{kFrozen} + std::string{name};
    std::vector<std::string_view> words;
    for (const auto word : std::views::split(value, ' ')) words.emplace_back(word.begin(), word.end());
    const auto number = [](std::string_view text, auto& into) {
        const auto [last, problem] = std::from_chars(text.data(), text.data() + text.size(), into);
        return problem == std::errc{} && last == text.data() + text.size();
    };
    if (words.size() != 6) return std::nullopt;
    const auto tree = ContentId::parse(words[1]);
    if (!tree || !number(words[2], out.names) || !number(words[3], out.bytes) || !number(words[4], out.made)
        || !number(words[5], out.used))
        return std::nullopt;
    out.what = words[0];
    out.tree = *tree;
    return out;
}

// Of the full ones only: laying out goes by no other, and a scope may have many layers.
Result<std::vector<Noted>> fulls_noted(History& history, const std::string& scope) {
    const auto under = "laid/" + scope;
    const auto names = history.storage().names(under);
    if (!names) return std::unexpected(names.error());
    std::vector<Noted> out;
    for (const auto& name : *names) {
        const auto last = std::string_view{name}.substr(name.rfind('/') + 1);
        if (last.contains('+')) continue;
        const auto value = history.storage().read(name);
        if (!value) return std::unexpected(value.error());
        if (!*value) continue;
        if (auto one = decode_noted(last, **value)) out.push_back(std::move(*one));
    }
    return out;
}

// A laid out version was used: what is noted of it says when, and of a layer also of the full one beneath.
Result<void> note_used(History& history, const Showing& showing, const std::string& name, const std::string& what,
                       const ContentId& tree, std::uint64_t names, std::uint64_t bytes) {
    const auto at = noted_at(showing.scope, what, name);
    const auto value = history.storage().read(at);
    if (!value) return std::unexpected(value.error());
    const auto now = now_ns();
    auto noted = *value ? decode_noted(std::string_view{name}.substr(kFrozen.size()), **value) : std::nullopt;
    if (!noted) noted = Noted{name, what, tree, names, bytes, now, now};
    noted->used = now;
    return history.storage().note(at, encode_noted(*noted));
}

Result<void> note_base_used(History& history, const Showing& showing, const std::string& layer, const std::string& what) {
    const auto base = base_of(layer);
    if (!base) return {};
    const auto at = noted_at(showing.scope, what, *base);
    const auto value = history.storage().read(at);
    if (!value) return std::unexpected(value.error());
    auto noted = *value ? decode_noted(std::string_view{*base}.substr(kFrozen.size()), **value) : std::nullopt;
    if (!noted) return {};
    noted->used = now_ns();
    return history.storage().note(at, encode_noted(*noted));
}

// A layer over the full one `under` for a tree, where little enough differs and the system takes it. Nothing otherwise.
struct Layered {
    Shown         shown;
    std::uint64_t names { 0 }, bytes { 0 };
};
Result<std::optional<Layered>> lay_layer(History& history, const Base& area, const Showing& showing,
                                         const std::string& what, const Noted& under, const ContentId& tree) {
    auto changes = differences(history, under.tree, tree, showing.wanted);
    if (!changes) return std::nullopt;
    std::uint64_t names = under.names, bytes = 0;
    for (const auto& change : *changes) {
        names += change.after ? 1 : 0;
        names -= change.before ? std::min<std::uint64_t>(names, 1) : 0;
        if (change.after && change.after->kind == Kind::file) bytes += room_of(change.after->size);
    }
    if (changes->size() > kLayerNames || changes->size() * kLayerShare > names) return std::nullopt;
    // What is shown of the two is the same: the full one is it.
    if (changes->empty()) {
        if (auto whole = whole_full(history, area, under.name, showing.wanted); !whole) return std::unexpected(whole.error());
        return std::optional{Layered{{under.name, {}}, under.names, under.bytes}};
    }
    if (history.layers_refused()) return std::nullopt;
    if (auto whole = whole_full(history, area, under.name, showing.wanted); !whole) return std::unexpected(whole.error());
    const auto name = std::format("{}{}+{}+{}-{}", kFrozen, hex_of(tree), under.name.substr(kFrozen.size()), what,
                                  random_name().substr(0, 8));
    if (auto made = make_directories(area, name + "/kept"); !made) return std::unexpected(made.error());
    const auto below = open_directory(area, under.name);
    if (!below) return std::unexpected(below.error());
    auto handle = apart_over(below->get(), area, name);
    if (!handle) {
        // Where the system takes none, because the directory lies on a layer of its own already, say, none is tried
        // again. Whatever else keeps it from making one now, all of the version can still be laid out.
        if (handle.error().cause == Cause::unsupported) history.layers_refused() = true;
        static_cast<void>(remove_all(area, name));
        return std::nullopt;
    }
    std::optional<Error> wrong;
    if (auto written = write_layer(history, trusted(handle->get()), std::move(*changes)); !written) wrong = written.error();
    if (!wrong) {
        if (auto marked = write_text(area, name + std::string{kReady}, "", false); !marked) wrong = marked.error();
    }
    if (wrong) {
        *handle = Directory{};
        static_cast<void>(remove_all(area, name));
        if (wrong->cause == Cause::unsupported || not_held(*wrong)) return std::nullopt;
        return std::unexpected(std::move(*wrong));
    }
    history.laid().insert(name);
    const auto shared = std::make_shared<const Directory>(std::move(*handle));
    hold(history, name, shared);
    return std::optional{Layered{{name, shared}, names, bytes}};
}

// Whether somebody reads through the layer of that name: then no other directory can be made over it.
bool stands_on(const Base& area, const std::string& name) {
    const auto base = base_of(name);
    if (!base) return false;
    const auto below = open_directory(area, *base);
    if (!below) return false;
    const auto handle = apart_over(below->get(), area, name);
    return !handle && handle.error().cause == Cause::busy;
}

// What is noted of the laid out versions, each with its scope.
struct Record {
    std::string scope;
    Noted       noted;
};
Result<std::vector<Record>> all_noted(History& history) {
    const auto names = history.storage().names("laid");
    if (!names) return std::unexpected(names.error());
    std::vector<Record> out;
    for (const auto& name : *names) {
        const auto value = history.storage().read(name);
        if (!value) return std::unexpected(value.error());
        const auto first = std::string_view{"laid/"}.size(), slash = name.find('/', first);
        if (!*value || slash == name.npos) continue;
        if (auto one = decode_noted(std::string_view{name}.substr(name.rfind('/') + 1), **value))
            out.push_back({name.substr(first, slash - first), std::move(*one)});
    }
    return out;
}

// The names that are worth keeping: of each scope and selection the full one laid out last, and the whole layer on it
// that was used last.
Result<std::set<std::string>> last_of(const Base& area, const std::vector<Record>& records,
                                      const std::map<std::string, LaidOut>& there) {
    using Line = std::pair<std::string, std::string>;
    std::map<Line, const Record*> fulls, layers;
    for (const auto& r : records) {
        if (base_of(r.noted.name) || !there.contains(r.noted.name)) continue;
        auto& last = fulls[{r.scope, r.noted.what}];
        if (!last || r.noted.made > last->noted.made) last = &r;
    }
    for (const auto& r : records) {
        const auto base = base_of(r.noted.name);
        if (!base || !there.contains(r.noted.name)) continue;
        const auto full = fulls.find({r.scope, r.noted.what});
        if (full == fulls.end() || full->second->noted.name != *base) continue;
        const auto ready = look(area, r.noted.name + std::string{kReady});
        if (!ready) return std::unexpected(ready.error());
        if (ready->node != Node::file) continue;
        auto& last = layers[{r.scope, r.noted.what}];
        if (!last || r.noted.used > last->noted.used) last = &r;
    }
    std::set<std::string> out;
    for (const auto* chosen : {&fulls, &layers})
        for (const auto& [_, record] : *chosen) out.insert(record->noted.name);
    return out;
}

// What of those that stay for later goes after all: what is too old, then the least lately used while they are too much. A
// layer goes with what it stands on.
void bound(std::map<std::string, LaidOut>& all, const Keeping& keeping, kal_dir volume) {
    std::vector<LaidOut*> kept;
    std::uint64_t total = 0, freed = 0;
    for (auto& [_, one] : all) {
        if (!one.stays) freed += one.bytes;
        else if (!one.in_use) kept.push_back(&one), total += one.bytes;
    }
    // A layer is used no later than what it stands on, and comes before it.
    std::ranges::sort(kept, [](const LaidOut* a, const LaidOut* b) {
        return std::tuple{a->used_ns, !a->layer, std::string_view{a->name}}
             < std::tuple{b->used_ns, !b->layer, std::string_view{b->name}};
    });
    const auto most = most_of(keeping, volume, freed + total);
    const auto old = now_ns() - keeping.age.count();
    const auto leave = [&](LaidOut& one) {
        if (!one.stays || one.in_use) return;
        one.stays = false;
        total -= one.bytes;
    };
    const auto goes = [&](LaidOut& one) {
        leave(one);
        if (one.layer) return;
        for (auto* other : kept)
            if (other->layer && base_of(other->name) == one.name) leave(*other);
    };
    for (auto* one : kept)
        if (one->used_ns < old) goes(*one);
    for (auto* one : kept)
        if (total > most) goes(*one);
}

}  // namespace

std::optional<std::string> base_of(std::string_view name) {
    const auto first = name.find('+');
    if (first == name.npos) return std::nullopt;
    const auto second = name.find('+', first + 1);
    if (second == name.npos) return std::nullopt;
    return std::string{kFrozen} + std::string{name.substr(first + 1, second - first - 1)};
}

std::optional<ContentId> tree_of_laid(std::string_view name) {
    if (!name.starts_with(kFrozen) || name.size() < kFrozen.size() + 64) return std::nullopt;
    return ContentId::parse("sha256:" + std::string{name.substr(kFrozen.size(), 64)});
}

bool can_keep_apart(kal_dir kept) { return volume_has(kept, kal::fs::apart) && kal_fs_dir_apart != nullptr; }

Result<Directory> apart_over(kal_dir base, const Base& area, const std::string& at) {
    const auto kept = open_directory(area, at + "/kept");
    if (!kept) return std::unexpected(kept.error());
    if (kal_fs_dir_apart == nullptr)
        return fail(Cause::unsupported, "the branch was made apart, which cannot be done here any more");
    kal_dir out {};
    const int e = kal_fs_dir_apart(base, kept->get(), &out);
    if (e == kal_err_again) return fail(Cause::busy, "somebody still holds the branch's directory");
    if (e != kal_ok) return fail_of(e, "keeping changes apart for", at);
    return Directory{out};
}

std::uint64_t room_of(std::uint64_t size) { return (size + 4095) / 4096 * 4096; }

std::uint64_t most_of(const Keeping& keeping, kal_dir volume, std::uint64_t ours) {
    std::uint64_t whole = 0, available = 0;
    if (kal_fs_capacity(volume, &whole, &available) != kal_ok) return keeping.bytes;
    const auto free = available + ours;
    return std::min(keeping.bytes, keeping.of_free_percent == 0 ? free : free / 100 * std::min<std::uint64_t>(keeping.of_free_percent, 100));
}

namespace {

bool stays(const Found* there, const std::string& path, const Entry& entry) {
    if (!there) return false;
    const auto at = there->listing.find(path);
    return at != there->listing.end() && at->second == entry;
}

}  // namespace

Result<void> clear_others(const Base& into, const Found& there, const Listing& listing, const Wanted& wanted) {
    // Each directory after what it holds.
    std::vector<const std::string*> files, directories;
    for (const auto& [path, entry] : there.listing) {
        const auto at = listing.find(path);
        if (at != listing.end() && at->second == entry && wanted(path, entry.kind)) continue;
        (entry.kind == Kind::directory ? directories : files).push_back(&path);
    }
    if (auto gone = in_parallel(files.size(), [&](std::size_t i) { return remove_name(into, *files[i]); }); !gone) return gone;
    for (const auto* path : std::views::reverse(directories))
        if (auto gone = remove_name(into, *path); !gone) return gone;
    return {};
}

Result<Placed> lay_out(History& history, const Listing& listing, const Base& into, const Wanted& wanted, bool linked,
                       const Found* there, std::stop_token stop) {
    Placed out;
    const bool fold  = !volume_has(into.directory, kal::fs::case_sensitive);
    const bool links = volume_has(into.directory, kal::fs::make_links);
    std::set<std::string> names, missing;
    std::vector<std::pair<const std::string*, const Entry*>> files;
    const auto noted = [&](const std::string& path) {
        if (const auto at = there->index.find(path); at != there->index.end()) out.index.insert(*at);
    };
    for (const auto& [path, entry] : listing) {
        const auto slash = path.rfind('/');
        if (slash != path.npos && missing.contains(path.substr(0, slash))) {
            missing.insert(path);
            continue;
        }
        if (!wanted(path, entry.kind)) continue;
        Result<void> made {};
        if (fold && !names.insert(folded(path)).second) made = fail(Cause::exists, path);
        else if (stays(there, path, entry)) noted(path);
        else if (entry.kind == Kind::file) files.emplace_back(&path, &entry);
        else if (entry.kind == Kind::link && !links) made = fail(Cause::invalid, "no links here");
        else made = place_name(history, into, path, entry);
        if (made) continue;
        // A volume that holds links may refuse to make them for this program.
        const bool refused_link = entry.kind == Kind::link && made.error().cause == Cause::not_allowed;
        if ((!not_held(made.error()) && !refused_link) || (there && made.error().cause == Cause::exists)) return std::unexpected(made.error());
        missing.insert(path);
        out.unplaced.push_back(path);
    }
    // Of two files with the same contents only one is a second name of the store's: two names of one file
    // would be written together in a branch that keeps its changes apart over this tree.
    std::set<ContentId> named;
    std::vector<char> link(files.size(), 0);
    for (std::size_t i = 0; linked && i < files.size(); ++i) link[i] = named.insert(files[i].second->content).second;
    std::vector<std::optional<Cached>> placed(files.size());
    std::vector<char> refused(files.size(), 0);
    const auto all = in_parallel(files.size(), [&](std::size_t i) -> Result<void> {
        if (stop.stop_requested()) return fail(Cause::busy, "it was asked to stop");
        auto one = place_file(history, into, *files[i].first, *files[i].second, link[i] != 0);
        if (!one) {
            if (!not_held(one.error()) || (there && one.error().cause == Cause::exists)) return std::unexpected(one.error());
            refused[i] = 1;
        } else {
            placed[i] = std::move(*one);
        }
        return {};
    });
    if (!all) return std::unexpected(all.error());
    const auto now = now_ns();
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (refused[i]) out.unplaced.push_back(*files[i].first);
        else if (placed[i] && !recent(placed[i]->stated_ns, now)) out.index.emplace(*files[i].first, *placed[i]);
    }
    return out;
}

Result<Shown> lay_shown(History& history, const Base& area, const Showing& showing, const ContentId& tree) {
    const std::lock_guard one {history.laying_out()};
    const auto what = hex_of(ContentId::of(showing.what)).substr(0, 16);
    const auto asked = tree.text() + showing.what;
    const auto found = [&](Shown shown, std::uint64_t names, std::uint64_t bytes) -> Result<Shown> {
        history.laid_as()[asked] = shown.name;
        const auto is = tree_of_laid(shown.name);
        if (auto noted = note_used(history, showing, shown.name, what, is.value_or(tree), names, bytes); !noted)
            return std::unexpected(noted.error());
        if (auto noted = note_base_used(history, showing, shown.name, what); !noted) return std::unexpected(noted.error());
        return shown;
    };
    const auto there = [&](const std::string& name) -> Result<bool> {
        const auto info = look(area, name);
        if (!info) return std::unexpected(info.error());
        return info->node == Node::directory;
    };

    // What was found for this before, since the store was opened.
    if (const auto known = history.laid_as().find(asked); known != history.laid_as().end()) {
        const auto name = known->second;
        const auto is = there(name);
        if (!is) return std::unexpected(is.error());
        if (*is && history.laid().contains(name) && !base_of(name)) return found({name, {}}, 0, 0);
        if (*is && base_of(name)) {
            const auto held = hold_layer(history, area, name, showing.wanted);
            if (held && *held) return found(std::move(**held), 0, 0);
        }
    }
    const auto noted = fulls_noted(history, showing.scope);
    if (!noted) return std::unexpected(noted.error());
    for (const auto& n : *noted) {
        if (n.tree != tree || n.what != what) continue;
        const auto is = there(n.name);
        if (!is) return std::unexpected(is.error());
        if (!*is) continue;
        const auto full = lay_full(history, area, tree, showing.wanted);
        if (!full) return std::unexpected(full.error());
        return found({full->name, {}}, full->names, full->bytes);
    }
    // A layer for this that nobody else reads through. One that another does stays for them, and another is made.
    const auto frozen = look(area, "frozen");
    if (!frozen) return std::unexpected(frozen.error());
    if (frozen->node == Node::directory && !history.layers_refused()) {
        const auto names = list(area, "frozen");
        if (!names) return std::unexpected(names.error());
        for (const auto& [file, _] : *names) {
            if (!file.starts_with(hex_of(tree) + "+") || !file.contains("+" + what + "-")) continue;
            // One that cannot be had is passed over, whatever the reason: another is made.
            const auto held = hold_layer(history, area, std::string{kFrozen} + file, showing.wanted);
            if (held && *held) return found(std::move(**held), 0, 0);
        }
    }
    const Noted* last = nullptr;
    for (const auto& n : *noted) {
        if (n.what != what || (last && n.made <= last->made)) continue;
        const auto is = there(n.name);
        if (!is) return std::unexpected(is.error());
        if (*is) last = &n;
    }
    if (last) {
        auto layered = lay_layer(history, area, showing, what, *last, tree);
        if (!layered) return std::unexpected(layered.error());
        if (*layered) return found(std::move((*layered)->shown), (*layered)->names, (*layered)->bytes);
    }
    const auto full = lay_full(history, area, tree, showing.wanted);
    if (!full) return std::unexpected(full.error());
    return found({full->name, {}}, full->names, full->bytes);
}

Result<Shown> shown_by(History& history, const Base& area, const Showing& showing, const std::string& name) {
    const auto tree = tree_of_laid(name);
    if (!tree) return fail(Cause::damaged, "a working directory names a laid out tree that is none: " + name);
    {
        const std::lock_guard one {history.laying_out()};
        if (!base_of(name)) {
            if (auto whole = whole_full(history, area, name, showing.wanted); !whole) return std::unexpected(whole.error());
            return Shown{name, {}};
        }
        auto held = hold_layer(history, area, name, showing.wanted);
        if (!held) return std::unexpected(held.error());
        if (*held) return std::move(**held);
    }
    // What a branch keeps apart is by names, so any directory that reads the same serves.
    return lay_shown(history, area, showing, *tree);
}

Result<std::vector<LaidOut>> laid_out(History& history, const Base& area, const std::set<std::string>& read,
                                      const Keeping& keeping, std::vector<LaidOut> spares) {
    const std::lock_guard one {history.laying_out()};
    const auto frozen = look(area, "frozen");
    if (!frozen) return std::unexpected(frozen.error());
    const auto names = frozen->node == Node::directory ? list(area, "frozen") : Result<Names>{};
    if (!names) return std::unexpected(names.error());
    // What this store holds open is not in use for that.
    history.layers().clear();
    std::map<std::string, LaidOut> all;
    for (auto& spare : spares) all.emplace(spare.name, std::move(spare));
    for (const auto& [file, _] : *names) {
        const auto name = std::string{kFrozen} + file;
        LaidOut entry {{}, name, tree_of_laid(name).value_or(ContentId{})};
        entry.layer  = base_of(name).has_value();
        entry.in_use = read.contains(name);
        all.emplace(name, std::move(entry));
    }
    const auto records = all_noted(history);
    if (!records) return std::unexpected(records.error());
    for (const auto& r : *records) {
        const auto at = all.find(r.noted.name);
        if (at == all.end() || r.noted.used < at->second.used_ns) continue;
        at->second.scope   = r.scope;
        at->second.bytes   = r.noted.bytes;
        at->second.used_ns = r.noted.used;
    }
    for (auto& [name, entry] : all)
        if (entry.layer && !entry.in_use) entry.in_use = stands_on(area, name);
    // What a layer in use stands on is in use.
    for (const auto& [name, entry] : all) {
        if (!entry.layer || !entry.in_use) continue;
        if (const auto under = all.find(*base_of(name)); under != all.end()) under->second.in_use = true;
    }
    for (auto& [_, entry] : all) entry.stays = entry.in_use;
    if (keeping.age > keeping.age.zero()) {
        const auto last = last_of(area, *records, all);
        if (!last) return std::unexpected(last.error());
        for (const auto& name : *last) all.at(name).stays = true;
        for (auto& [_, entry] : all)
            if (entry.spare) entry.stays = keeping.spares;
        bound(all, keeping, area.directory);
    }
    return all | std::views::values | std::ranges::to<std::vector>();
}

Result<void> clear_laid(History& history, const Base& area, const std::vector<LaidOut>& all) {
    const std::lock_guard one {history.laying_out()};
    history.layers().clear();
    history.laid_as().clear();
    std::set<std::string> stay;
    for (const auto& entry : all)
        if (entry.stays) stay.insert(entry.name);
    // Layers first: an end here leaves no layer without what it stands on.
    for (const bool layers : {true, false}) {
        for (const auto& entry : all) {
            if (entry.stays || entry.layer != layers) continue;
            history.laid().erase(entry.name);
            if (auto removed = remove_all(area, entry.name); !removed) return removed;
        }
    }
    const auto noted = history.storage().names("laid");
    if (!noted) return std::unexpected(noted.error());
    for (const auto& name : *noted) {
        if (stay.contains(std::string{kFrozen} + name.substr(name.rfind('/') + 1))) continue;
        if (auto erased = history.storage().erase(name); !erased) return erased;
    }
    return {};
}

}  // namespace luban::xfs
