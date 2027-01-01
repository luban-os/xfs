// luban.xfs.spare: a copy of a version made before anybody asks for it, one for a scope. Where a volume keeps no changes
// apart a branch is a copy of every file, and most of its time is the volume making files. A spare is made while nobody
// waits; a branch takes it by giving it another name, and only what differs is written then. It can be removed at any time.
export module luban.xfs.spare;

import std;
export import luban.xfs.laid;

export namespace luban::xfs {

struct Spare {
    std::string   scope;             // encoded
    std::string   name;              // beneath the area
    ContentId     tree;
    std::uint64_t bytes { 0 };       // about what it takes of the volume
    std::int64_t  made_ns { 0 };     // since 1970
};

// The spare of a scope holds what `showing` takes of a tree: one that is there is brought to it, else it is made. False
// where there is none afterwards: somebody else has it in hand, this volume cannot hold all of it, it would take more than
// `keeping` leaves, or `stop` was asked for.
Result<bool> make_spare(History& history, const Base& area, const Showing& showing, const ContentId& tree, const Keeping& keeping,
                        std::stop_token stop);

// The spare of a scope as the directory `to`, which is not there yet, holding what `showing` takes of a tree. Nothing
// where there is no spare that can be had: then nothing is at `to`, and a copy is made as ever.
Result<std::optional<Placed>> take_spare(History& history, const Base& area, const Showing& showing, const ContentId& tree,
                                         const std::string& to);

// The spares there are. What is left of one that was not finished is among them, of no time.
Result<std::vector<Spare>> spares(const Base& area);

// The spare of a scope that is forgotten goes with it. One that somebody has in hand goes when it is collected.
Result<void> forget_spare(const Base& area, const std::string& scope);

}  // namespace luban::xfs

module :private;

import openkal.fs;
import openkal.time;

namespace luban::xfs {

namespace {

constexpr std::string_view kSpares = "spare";
constexpr std::string_view kSpare  = "luban-xfs-spare 1\n";

std::string home_of(const std::string& scope) { return std::format("{}/{}", kSpares, scope); }

// The time by two clocks. One of them begins anew when the system starts, and then the two differ by something else.
struct Moment {
    std::int64_t wall { 0 }, running { 0 };
    static Moment now() { return {now_ns(), static_cast<std::int64_t>(kal_time_monotonic())}; }
};

// Whether the system may have started anew since. The clocks drift apart too, and one may stand still while the system
// sleeps: then it is taken to have, and the files are read.
bool started_since(const Moment& then) {
    constexpr std::int64_t kDrift = 5'000'000'000;
    const auto now = Moment::now();
    return now.running < then.running || std::abs((now.wall - then.wall) - (now.running - then.running)) > kDrift;
}

struct State {
    Moment        made;
    ContentId     tree;
    std::string   what;     // the selection it shows, as a digest
    std::uint64_t bytes { 0 };
};

std::string encode(const State& s) {
    return std::format("{}made {} {}\ntree {}\nwhat {}\nbytes {}\n", kSpare, s.made.wall, s.made.running, s.tree.text(), s.what, s.bytes);
}

std::optional<State> decode(std::string_view bytes) {
    if (!bytes.starts_with(kSpare)) return std::nullopt;
    bytes.remove_prefix(kSpare.size());
    const auto word = [&bytes](std::string_view before, char end) -> std::optional<std::string_view> {
        const auto at = bytes.find(end, before.size());
        if (!bytes.starts_with(before) || at == bytes.npos) return std::nullopt;
        const auto found = bytes.substr(before.size(), at - before.size());
        bytes.remove_prefix(at + 1);
        return found;
    };
    const auto number = [](std::optional<std::string_view> text, auto& into) {
        if (!text) return false;
        const auto [last, problem] = std::from_chars(text->data(), text->data() + text->size(), into);
        return problem == std::errc{} && last == text->data() + text->size();
    };
    State out;
    if (!number(word("made ", ' '), out.made.wall) || !number(word("", '\n'), out.made.running)) return std::nullopt;
    const auto tree = word("tree ", '\n');
    const auto id   = tree ? ContentId::parse(*tree) : std::nullopt;
    const auto what = word("what ", '\n');
    if (!id || !what || !number(word("bytes ", '\n'), out.bytes)) return std::nullopt;
    out.tree = *id;
    out.what = *what;
    return out;
}

// Nothing where it was not finished, or is in hand.
Result<std::optional<State>> state_of(const Base& area, const std::string& home) {
    const auto at   = home + "/state";
    const auto info = look(area, at);
    if (!info) return std::unexpected(info.error());
    if (info->node != Node::file) return std::nullopt;
    const auto bytes = read_text(area, at);
    if (!bytes) return std::unexpected(bytes.error());
    return decode(*bytes);
}

// It is one program's at a time. Nothing where another has it: nobody waits for a spare.
Result<std::optional<File>> in_hand(const Base& area, const std::string& home) {
    auto lock = File::open(area, home + "/lock", kal::fs::open::read | kal::fs::open::write | kal::fs::open::create);
    if (!lock) return std::unexpected(lock.error());
    if (volume_has(area.directory, kal::fs::locks) && kal::fs::lock_range(lock->get(), 0, 0, kal::fs::lock::exclusive) != kal_ok) return std::nullopt;
    return std::optional{std::move(*lock)};
}

// What is in the files of a spare, told by what was noted of them, as a working directory is. Where the system may have
// started anew since they were written, a loss of power may have left one of the right size and time and of other
// contents: then each is read.
Result<Found> found_in(History& history, const Base& area, const std::string& home, const std::string& files, bool read) {
    auto at = open_directory(area, files);
    if (!at) return std::unexpected(at.error());
    const auto noted = read_text(area, home + "/index");
    if (!noted) return std::unexpected(noted.error());
    auto seen = snapshot(history, at->get(), everything(), decode_cache(*noted), {.keep = false, .passes = 1});
    if (!seen) return std::unexpected(seen.error());
    if (!seen->notes.empty()) return fail(Cause::damaged, "the spare holds what cannot be read: " + seen->notes.front().path);
    Found out {std::move(seen->listing), std::move(seen->cache)};
    if (!read) return out;
    std::vector<Listing::value_type*> all;
    for (auto& one : out.listing)
        if (one.second.kind == Kind::file) all.push_back(&one);
    const auto into = trusted(at->get());
    const auto done = in_parallel(all.size(), [&](std::size_t i) -> Result<void> {
        auto file = File::open(into, all[i]->first, kal::fs::open::read);
        if (!file) return std::unexpected(file.error());
        ContentHash            hash;
        std::vector<std::byte> piece(std::min<std::uint64_t>(all[i]->second.size + 1, 1 << 17));
        while (true) {
            const auto n = file->read(piece);
            if (!n) return std::unexpected(n.error());
            if (*n == 0) break;
            hash.update(std::span{piece}.first(*n));
        }
        all[i]->second.content = hash.finish();
        return {};
    });
    if (!done) return std::unexpected(done.error());
    return out;
}

// The files there are made to hold what is asked.
Result<Placed> brought_to(History& history, const Base& area, const Showing& showing, const Listing& listing, const std::string& files,
                          const Found& there, std::stop_token stop) {
    auto at = open_directory(area, files);
    if (!at) return std::unexpected(at.error());
    const auto into = trusted(at->get());
    if (auto gone = clear_others(into, there, listing, showing.wanted); !gone) return std::unexpected(gone.error());
    return lay_out(history, listing, into, showing.wanted, false, &there, stop);
}

Result<void> cleared(const Base& area, const std::string& home) {
    // The state first: without it nothing else is read.
    for (const auto* left : {"/state", "/state.new", "/files", "/index"})
        if (auto removed = remove_all(area, home + left); !removed) return removed;
    return {};
}

std::string digest_of(const std::string& what) { return what.empty() ? "-" : ContentId::of(what).text().substr(7, 16); }

}  // namespace

Result<bool> make_spare(History& history, const Base& area, const Showing& showing, const ContentId& tree, const Keeping& keeping,
                        std::stop_token stop) {
    const auto home = home_of(showing.scope);
    if (auto made = make_directories(area, home); !made) return std::unexpected(made.error());
    const auto held = in_hand(area, home);
    if (!held) return std::unexpected(held.error());
    if (!*held) return false;
    const auto was = state_of(area, home);
    if (!was) return std::unexpected(was.error());
    const auto what = digest_of(showing.what);
    if (*was && (*was)->tree == tree && (*was)->what == what) return true;
    const auto listing = history.listing(tree);
    if (!listing) return std::unexpected(listing.error());

    State state {{}, tree, what, 0};
    for (const auto& [path, entry] : *listing)
        if (entry.kind == Kind::file && showing.wanted(path, entry.kind)) state.bytes += room_of(entry.size);
    // Nobody asked for the room it takes: it is known before a file is written.
    const bool fits = state.bytes <= most_of(keeping, area.directory, *was ? (*was)->bytes : 0);

    const auto files = home + "/files";
    std::optional<Placed> placed;
    if (*was && fits) {
        if (auto gone = remove_name(area, home + "/state"); !gone) return std::unexpected(gone.error());
        const auto there = found_in(history, area, home, files, started_since((*was)->made));
        auto now = there ? brought_to(history, area, showing, *listing, files, *there, stop) : Result<Placed>{std::unexpected(there.error())};
        if (now) placed = std::move(*now);
    }
    if (!placed && fits && !stop.stop_requested()) {
        if (auto gone = cleared(area, home); !gone) return std::unexpected(gone.error());
        auto into = make_directories(area, files);
        if (!into) return std::unexpected(into.error());
        auto now = lay_out(history, *listing, trusted(into->get()), showing.wanted, false, nullptr, stop);
        if (now) placed = std::move(*now);
        else if (!stop.stop_requested()) {
            static_cast<void>(cleared(area, home));
            return std::unexpected(now.error());
        }
    }
    if (!placed) {
        if (auto gone = cleared(area, home); !gone) return std::unexpected(gone.error());
        return false;
    }
    state.made = Moment::now();
    if (auto written = write_text(area, home + "/index", encode_cache(placed->index), false); !written) return std::unexpected(written.error());
    if (auto written = write_text(area, home + "/state.new", encode(state), false); !written) return std::unexpected(written.error());
    if (auto named = rename_name(area, home + "/state.new", area, home + "/state"); !named) return std::unexpected(named.error());
    return true;
}

Result<std::optional<Placed>> take_spare(History& history, const Base& area, const Showing& showing, const ContentId& tree,
                                         const std::string& to) {
    // Whatever is the matter with a spare is no matter of the branch's: it is a copy as ever then.
    const auto home = home_of(showing.scope);
    const auto was  = state_of(area, home);
    if (!was || !*was) return std::nullopt;
    const auto held = in_hand(area, home);
    if (!held || !*held) return std::nullopt;
    // Again, now that nobody else has it.
    const auto state = state_of(area, home);
    if (!state || !*state) return std::nullopt;
    const auto listing = history.listing(tree);
    if (!listing) return std::unexpected(listing.error());
    if (!remove_name(area, home + "/state")) return std::nullopt;
    // Somebody may have a file of it open, as what looks for harmful programs does: some systems give its directory no other name then.
    if (auto named = rename_name(area, home + "/files", area, to); !named) return std::nullopt;
    const auto there = found_in(history, area, home, to, started_since((*state)->made));
    static_cast<void>(remove_name(area, home + "/index"));    // without a state it says nothing
    if (there)
        if (auto placed = brought_to(history, area, showing, *listing, to, *there, {})) return std::optional{std::move(*placed)};
    if (auto gone = remove_all(area, to); !gone) return std::unexpected(gone.error());
    return std::nullopt;
}

Result<void> forget_spare(const Base& area, const std::string& scope) {
    const auto home = home_of(scope);
    const auto info = look(area, home);
    if (!info) return std::unexpected(info.error());
    if (info->node == Node::absent) return {};
    {
        const auto held = in_hand(area, home);
        if (!held) return std::unexpected(held.error());
        if (!*held) return {};
        if (auto gone = cleared(area, home); !gone) return gone;
    }
    return remove_all(area, home);
}

Result<std::vector<Spare>> spares(const Base& area) {
    std::vector<Spare> out;
    const auto top = look(area, kSpares);
    if (!top) return std::unexpected(top.error());
    if (top->node != Node::directory) return out;
    const auto scopes = list(area, kSpares);
    if (!scopes) return std::unexpected(scopes.error());
    for (const auto& [scope, _] : *scopes) {
        const auto home  = home_of(scope);
        const auto state = state_of(area, home);
        if (!state) return std::unexpected(state.error());
        Spare one {.scope = scope, .name = home};
        if (*state) one.tree = (*state)->tree, one.bytes = (*state)->bytes, one.made_ns = (*state)->made.wall;
        out.push_back(std::move(one));
    }
    return out;
}

}  // namespace luban::xfs
