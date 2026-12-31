// luban.xfs.bundle: versions as one row of bytes, from one store to another (docs/store.md). Whoever takes it checks
// every object against its name, and that what it names is there, before anything names it.
export module luban.xfs.bundle;

import std;
export import luban.xfs.history;

export namespace luban::xfs {

struct Bundled {
    std::uint64_t objects { 0 };
    std::uint64_t bytes { 0 };    // of the bundle, all of it
    bool operator==(const Bundled&) const = default;
};
using Sink = std::function<Result<void>(std::span<const std::byte>)>;

// These versions with all they hold, and those before them as far as the store has them. What `has` names, whoever takes it
// has already: neither those nor what they hold is written, and a name this store does not know is passed over.
// `alone`: of those before them nothing is said; the versions stand there without them, as where a store has collected them.
Result<Bundled> write_bundle(History& history, std::span<const ContentId> holds, std::span<const ContentId> has, const Sink& out, bool alone = false);

struct Unbundled {
    std::vector<Version> holds;    // in the order they were written; no branch holds them yet
    Bundled              came;
};
// At most so many bytes, and nothing after its end. One that is not whole or not what it says leaves what came of it to
// the next collect().
Result<Unbundled> read_bundle(History& history, Source& from, std::uint64_t most);

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

constexpr std::string_view kBundle = "luban-xfs-bundle 1";
constexpr std::string_view kShelves = "otv";    // by Shelf, as in a pack
constexpr std::size_t      kLine = 200;

struct Writing {
    History&            history;
    const Sink&         out;
    std::set<ContentId> there;    // sent, or not to be
    Bundled             done;

    Result<void> put(std::span<const std::byte> bytes) {
        done.bytes += bytes.size();
        return out(bytes);
    }
    Result<void> put(std::string_view text) { return put(std::as_bytes(std::span{text})); }

    Result<void> object(Shelf shelf, const ContentId& id, std::uint64_t size, Source& from) {
        if (auto put_ = put(std::format("{} {} {}\n", kShelves[std::to_underlying(shelf)], id.text(), size)); !put_) return put_;
        std::vector<std::byte> piece(1 << 16);
        for (auto left = size;;) {
            const auto n = from.read(piece);
            if (!n) return std::unexpected(n.error());
            if (*n > left) return fail(Cause::damaged, "the store holds more than it says of " + id.text());
            if (*n == 0) {
                if (left > 0) return fail(Cause::damaged, "the store holds less than it says of " + id.text());
                break;
            }
            left -= *n;
            if (auto put_ = put(std::span{piece}.first(*n)); !put_) return put_;
        }
        ++done.objects;
        return {};
    }

    // What a directory holds, then the directory: whoever reads it finds what it names.
    Result<void> tree(const ContentId& id, bool sends) {
        if (id.empty() || !there.insert(id).second) return {};
        const auto held = history.tree(id);
        if (!held) return std::unexpected(held.error());
        for (const auto& entry : (*held)->entries() | std::views::values) {
            if (entry.kind == Kind::directory) {
                if (auto beneath = tree(entry.content, sends); !beneath) return beneath;
            } else if (there.insert(entry.content).second && sends) {
                auto from = history.content(entry.content);
                if (!from) return std::unexpected(from.error());
                if (auto sent = object(Shelf::contents, entry.content, entry.size, **from); !sent) return sent;
            }
        }
        if (!sends) return {};
        const auto  bytes = (*held)->encode();
        BytesSource from {bytes};
        return object(Shelf::trees, id, bytes.size(), from);
    }
};

// A row of bytes taken by lines and by counted ones.
class Reading {
public:
    Reading(Source& from, std::uint64_t most) : from_(from), most_(most) {}

    Result<std::string> line() {
        for (;;) {
            const auto from = held_.begin() + static_cast<std::ptrdiff_t>(at_), end = std::find(from, held_.end(), std::byte{'\n'});
            if (end != held_.end() && end - from <= std::ptrdiff_t{kLine}) {
                std::string out(reinterpret_cast<const char*>(held_.data()) + at_, static_cast<std::size_t>(end - from));
                at_ += out.size() + 1;
                return out;
            }
            if (held_.size() - at_ > kLine) return fail(Cause::damaged, "the bundle has a line that is none of its");
            const auto more = fill();
            if (!more) return std::unexpected(more.error());
            if (!*more) return fail(Cause::damaged, "the bundle ends in the middle");
        }
    }
    // The next bytes, at most `into`; 0: there are none.
    Result<std::size_t> some(std::span<std::byte> into) {
        if (at_ == held_.size()) {
            const auto more = fill();
            if (!more) return std::unexpected(more.error());
            if (!*more) return 0;
        }
        const auto n = std::min(into.size(), held_.size() - at_);
        std::ranges::copy_n(held_.begin() + static_cast<std::ptrdiff_t>(at_), static_cast<std::ptrdiff_t>(n), into.begin());
        at_ += n;
        return n;
    }
    std::uint64_t came() const { return came_; }

private:
    Result<bool> fill() {
        // What was taken goes; what is left of a line stays.
        held_.erase(held_.begin(), held_.begin() + static_cast<std::ptrdiff_t>(at_));
        at_ = 0;
        const auto had = held_.size();
        held_.resize(had + (1 << 16));
        const auto n = from_.read(std::span{held_}.subspan(had));
        held_.resize(had + n.value_or(0));
        if (!n) return std::unexpected(n.error());
        came_ += *n;
        if (came_ > most_) return fail(Cause::no_space, std::format("the bundle is larger than the {} bytes that are taken", most_));
        return *n > 0;
    }

    Source&                from_;
    std::uint64_t          most_, came_ { 0 };
    std::vector<std::byte> held_;
    std::size_t            at_ { 0 };
};

// So many bytes of one, as a source of their own.
class Part final : public Source {
public:
    Part(Reading& of, std::uint64_t size) : of_(of), left_(size) {}
    Result<std::size_t> read(std::span<std::byte> into) override {
        if (left_ == 0) return 0;
        const auto n = of_.some(into.first(static_cast<std::size_t>(std::min<std::uint64_t>(into.size(), left_))));
        if (!n) return n;
        if (*n == 0) return fail(Cause::damaged, "the bundle ends in the middle");
        left_ -= *n;
        return n;
    }

private:
    Reading&      of_;
    std::uint64_t left_;
};

template <class T>
std::optional<T> number(std::string_view text) {
    T out {};
    const auto [end, bad] = std::from_chars(text.data(), text.data() + text.size(), out);
    return bad == std::errc{} && end == text.data() + text.size() ? std::optional{out} : std::nullopt;
}

// Whether all that an object names is there: whoever writes a bundle has written it before.
Result<void> stands(History& history, Shelf shelf, const ContentId& id) {
    Storage& storage = history.storage();
    if (shelf == Shelf::contents) return {};
    if (shelf == Shelf::versions) {
        const auto version = history.version(id);
        if (!version) return std::unexpected(version.error());
        const auto tree = version->tree.empty() ? std::optional<std::uint64_t>{0} : storage.size(Shelf::trees, version->tree).value_or(std::nullopt);
        return tree ? Result<void>{} : fail(Cause::damaged, "the bundle does not have the directory of " + id.text());
    }
    const auto tree = history.tree(id);
    if (!tree) return std::unexpected(tree.error());
    for (const auto& [name, entry] : (*tree)->entries()) {
        const auto there = storage.size(entry.kind == Kind::directory ? Shelf::trees : Shelf::contents, entry.content);
        if (!there) return std::unexpected(there.error());
        if (!*there || (entry.kind != Kind::directory && **there != entry.size)) return fail(Cause::damaged, std::format("the bundle does not have `{}`, which is in one of its directories", name));
    }
    return {};
}

}  // namespace

Result<Bundled> write_bundle(History& history, std::span<const ContentId> holds, std::span<const ContentId> has, const Sink& out, bool alone) {
    Writing w {history, out, {}, {}};
    std::set<ContentId> known;
    for (const auto& id : has) {
        const auto there = history.storage().size(Shelf::versions, id);
        if (!there) return std::unexpected(there.error());
        if (!*there) continue;
        known.insert(id);
        const auto version = history.version(id);
        if (!version) return std::unexpected(version.error());
        if (auto marked = w.tree(version->tree, false); !marked) return std::unexpected(marked.error());
    }
    // Those before a version go before it: from each, back to what is known or was collected, and written from the end.
    std::vector<Version> all;
    std::set<ContentId>  met;
    std::vector<std::pair<ContentId, bool>> todo;
    for (const auto& id : std::views::reverse(holds)) todo.emplace_back(id, false);
    std::map<ContentId, Version> open;
    while (!todo.empty()) {
        const auto [id, after] = todo.back();
        todo.pop_back();
        if (after) {
            all.push_back(std::move(open.extract(id).mapped()));
            continue;
        }
        if (known.contains(id) || !met.insert(id).second) continue;
        const auto there = history.storage().size(Shelf::versions, id);
        if (!there) return std::unexpected(there.error());
        if (!*there && !std::ranges::contains(holds, id)) continue;
        auto version = history.version(id);
        if (!version) return std::unexpected(version.error());
        todo.emplace_back(id, true);
        for (const auto& parent : std::views::reverse(version->parents))
            if (!alone || std::ranges::contains(holds, parent)) todo.emplace_back(parent, false);
        open.emplace(id, std::move(*version));
    }
    std::string head = std::format("{}\n", kBundle);
    for (const auto& id : holds) head += std::format("holds {}\n", id.text());
    if (auto put = w.put(head); !put) return std::unexpected(put.error());
    for (const auto& version : all) {
        if (auto put = w.tree(version.tree, true); !put) return std::unexpected(put.error());
        auto       from = history.storage().get(Shelf::versions, version.id);
        const auto size = history.storage().size(Shelf::versions, version.id);
        if (!from) return std::unexpected(from.error());
        if (!size) return std::unexpected(size.error());
        if (auto put = w.object(Shelf::versions, version.id, size->value_or(0), **from); !put) return std::unexpected(put.error());
    }
    if (auto put = w.put(std::format("end {}\n", w.done.objects)); !put) return std::unexpected(put.error());
    return w.done;
}

Result<Unbundled> read_bundle(History& history, Source& from, std::uint64_t most) {
    Reading                r {from, most};
    Unbundled              out;
    std::vector<ContentId> holds;
    const auto first = r.line();
    if (!first) return std::unexpected(first.error());
    if (*first != kBundle) return first->starts_with("luban-xfs-bundle ") ? fail(Cause::newer, "the bundle is of a later version: upgrade") : fail(Cause::invalid, "it is no bundle");
    for (;;) {
        const auto line = r.line();
        if (!line) return std::unexpected(line.error());
        const std::string_view text = *line;
        if (text.starts_with("holds ") && out.came.objects == 0) {
            const auto id = ContentId::parse(text.substr(6));
            if (!id) return fail(Cause::damaged, "the bundle names no version");
            holds.push_back(*id);
            continue;
        }
        if (text.starts_with("end ")) {
            if (number<std::uint64_t>(text.substr(4)) != out.came.objects) return fail(Cause::damaged, "the bundle does not hold as many things as it says");
            break;
        }
        const auto cut  = text.rfind(' ');
        const auto id   = text.size() > 2 && text[1] == ' ' && cut != text.npos && cut > 2 ? ContentId::parse(text.substr(2, cut - 2)) : std::nullopt;
        const auto kind = kShelves.find(text.empty() ? ' ' : text.front());
        const auto size = id ? number<std::uint64_t>(text.substr(cut + 1)) : std::nullopt;
        if (!size || kind == kShelves.npos) return fail(Cause::damaged, "the bundle has a line that is none of its");
        const auto shelf = static_cast<Shelf>(kind);
        Part       part {r, *size};
        const auto stored = history.storage().put(shelf, part);
        if (!stored) return std::unexpected(stored.error());
        if (stored->id != *id || stored->size != *size) return fail(Cause::damaged, "the bundle holds something else as " + id->text());
        if (auto whole = stands(history, shelf, *id); !whole) return std::unexpected(whole.error());
        ++out.came.objects;
    }
    std::array<std::byte, 1> more;
    if (const auto n = r.some(more); !n || *n > 0) return n ? fail(Cause::damaged, "there is something after the end of the bundle") : std::unexpected(n.error());
    for (const auto& id : holds) {
        auto version = history.version(id);
        if (!version) return fail(Cause::damaged, "the bundle does not hold " + id.text());
        out.holds.push_back(std::move(*version));
    }
    if (auto settled = history.storage().settle(); !settled) return std::unexpected(settled.error());
    out.came.bytes = r.came();
    return out;
}

}  // namespace luban::xfs
