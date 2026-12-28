// luban.xfs.data.json: two versions of a JSON text made one by its members and items. What comes of it is ours, letter by
// letter, but for what theirs changed.
export module luban.xfs.data.json;

import std;
export import luban.xfs.data.rows;

export namespace luban::xfs::data {

// Nothing: one of the three is no JSON (RFC 8259), or has a name twice. Throws `Clash`.
std::optional<std::string> join_json(std::string_view base, std::string_view ours, std::string_view theirs, Prefer prefer);
bool                       is_json(std::string_view text);

}  // namespace luban::xfs::data

module :private;

namespace luban::xfs::data {

namespace {

constexpr int kDeep = 200;

struct Node;
struct Member {
    std::string       name;    // as it is written, with its quotes; an item has none
    std::string_view  lead;    // the space before it
    std::string_view  text;    // all of it
    std::unique_ptr<Node> value;
};
struct Node {
    enum class What : std::uint8_t { scalar, object, list };
    What                what { What::scalar };
    std::string_view    text;
    std::vector<Member> members;
    std::string_view    tail;    // the space before it closes
    std::string         is;      // without space: two that say the same are the same
};

class Reader {
public:
    explicit Reader(std::string_view text) : text_(text) {}

    // The root, and what is around it. Nothing: it is none.
    std::optional<Node> all(std::string_view& before, std::string_view& after) {
        before = space();
        auto out = value(0);
        after = space();
        if (!out || at_ != text_.size()) return std::nullopt;
        return out;
    }

private:
    std::string_view space() {
        const auto from = at_;
        while (at_ < text_.size() && std::string_view{" \t\r\n"}.contains(text_[at_])) ++at_;
        return text_.substr(from, at_ - from);
    }
    bool takes(char c) { return at_ < text_.size() && text_[at_] == c && ++at_; }

    bool string() {
        if (!takes('"')) return false;
        while (at_ < text_.size()) {
            const auto c = static_cast<unsigned char>(text_[at_++]);
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c != '\\') continue;
            if (at_ == text_.size()) return false;
            const char e = text_[at_++];
            if (e == 'u') {
                for (int i = 0; i < 4; ++i, ++at_)
                    if (at_ == text_.size() || !std::isxdigit(static_cast<unsigned char>(text_[at_]))) return false;
            } else if (!std::string_view{"\"\\/bfnrt"}.contains(e)) {
                return false;
            }
        }
        return false;
    }
    bool digits() {
        const auto from = at_;
        while (at_ < text_.size() && text_[at_] >= '0' && text_[at_] <= '9') ++at_;
        return at_ > from;
    }
    bool number() {
        takes('-');
        if (!takes('0') && !digits()) return false;
        if (takes('.') && !digits()) return false;
        if (takes('e') || takes('E')) {
            if (!takes('+')) takes('-');
            return digits();
        }
        return true;
    }
    bool scalar() {
        for (const std::string_view word : {"true", "false", "null"})
            if (text_.substr(at_).starts_with(word)) return at_ += word.size(), true;
        return at_ < text_.size() && text_[at_] == '"' ? string() : number();
    }

    std::optional<Node> value(int depth) {
        if (depth > kDeep) return std::nullopt;
        Node       out;
        const auto from = at_;
        if (at_ < text_.size() && (text_[at_] == '{' || text_[at_] == '[')) {
            const bool object = text_[at_++] == '{';
            const char close  = object ? '}' : ']';
            out.what = object ? Node::What::object : Node::What::list;
            out.is   = object ? "{" : "[";
            std::set<std::string, std::less<>> names;
            for (auto lead = space(); !takes(close);) {
                if (!out.members.empty()) {
                    if (!takes(',')) return std::nullopt;
                    lead = space();
                }
                Member     one;
                const auto at = at_;
                if (object) {
                    if (!string()) return std::nullopt;
                    one.name = text_.substr(at, at_ - at);
                    if (!names.insert(one.name).second) return std::nullopt;
                    space();
                    if (!takes(':')) return std::nullopt;
                    space();
                }
                auto of = value(depth + 1);
                if (!of) return std::nullopt;
                one.lead  = lead;
                one.text  = text_.substr(at, at_ - at);
                out.is += (out.members.empty() ? "" : ",") + one.name + (object ? ":" : "") + of->is;
                one.value = std::make_unique<Node>(std::move(*of));
                out.members.push_back(std::move(one));
                lead = out.tail = space();
            }
            out.is += close;
        } else if (!scalar()) {
            return std::nullopt;
        }
        out.text = text_.substr(from, at_ - from);
        if (out.what == Node::What::scalar) out.is = out.text;
        return out;
    }

    std::string_view text_;
    std::size_t      at_ { 0 };
};

struct Joining {
    Prefer prefer;

    static std::vector<Thing> things(const Node& of) {
        std::vector<Thing> out;
        for (const auto& m : of.members) out.push_back({m.name, m.value->is});
        return out;
    }
    static const Member& named(const Node& of, std::string_view name) { return *std::ranges::find(of.members, name, &Member::name); }

    // What comes between two of a row as ours has it; where ours has none, as theirs.
    struct Spaces {
        std::string_view first, next, tail;
        Spaces(const Node& ours, const Node& theirs) {
            const auto& by = ours.members.empty() ? theirs : ours;
            first = by.members.empty() ? std::string_view{} : by.members[0].lead;
            next  = by.members.size() > 1 ? by.members[1].lead : first.contains('\n') ? first : std::string_view{" "};
            tail  = by.tail;
        }
    };
    static std::string row(char opens, char closes, const Spaces& spaces, const Node& ours, const std::vector<std::pair<const Member*, std::string>>& all) {
        std::string out {opens};
        for (std::size_t i = 0; i < all.size(); ++i) {
            // One of ours that is where it was, has the space it had.
            const auto* own = all[i].first;
            const bool  is_first = own && !ours.members.empty() && own == &ours.members.front();
            if (i > 0) out += ',';
            out += own && is_first == (i == 0) ? own->lead : i == 0 ? spaces.first : spaces.next;
            out += all[i].second;
        }
        if (!all.empty()) out += spaces.tail;
        return out + closes;
    }

    // Whether an item of a list is what this one was, changed: what comes first in it, which is what names it as a rule, says the
    // same, or half of all.
    static bool is_still(const Node& was, const Node& now) {
        if (was.what != Node::What::object || now.what != Node::What::object || was.members.empty() || now.members.empty()) return was.what == now.what;
        const auto in_both = [&](const Member& one) { return std::ranges::any_of(was.members, [&](const Member& other) { return other.name == one.name && other.value->is == one.value->is; }); };
        return in_both(now.members.front()) || std::cmp_greater_equal(2 * std::ranges::count_if(now.members, in_both), std::max(was.members.size(), now.members.size()));
    }

    // Two that both changed: what comes of them, or nothing where they are of no kind that is made of both.
    std::optional<std::string> both(const Node* base, const Node& ours, const Node& theirs) {
        static const Node none_of_either {.what = Node::What::object, .text = "{}", .members = {}, .tail = {}, .is = "{}"};
        if (ours.what != theirs.what || ours.what == Node::What::scalar) return std::nullopt;
        if (base && base->what != ours.what) return std::nullopt;
        std::vector<std::pair<const Member*, std::string>> all;
        if (ours.what == Node::What::object) {
            const Node& was = base ? *base : none_of_either;
            std::map<std::string, std::string> made;
            const auto kept = joined(things(was), things(ours), things(theirs), prefer, [&](const std::string& name) {
                const auto in = std::ranges::find(was.members, name, &Member::name);
                const auto& mine = named(ours, name);
                auto value = both(in == was.members.end() ? nullptr : in->value.get(), *mine.value, *named(theirs, name).value);
                if (!value) return false;
                // The name, the colon and the space after it are ours.
                made[name] = std::string{mine.text.substr(0, mine.text.size() - mine.value->text.size())} + *value;
                return true;
            });
            for (const auto& one : kept) {
                if (one.of == Of::theirs) {
                    const auto  own = std::ranges::find(ours.members, one.name, &Member::name);
                    const auto& its = named(theirs, one.name);
                    if (own == ours.members.end()) all.emplace_back(nullptr, its.text);
                    else all.emplace_back(&*own, std::string{own->text.substr(0, own->text.size() - own->value->text.size())} + std::string{its.value->text});
                } else {
                    const auto& own = named(ours, one.name);
                    all.emplace_back(&own, one.of == Of::both ? made[one.name] : std::string{own.text});
                }
            }
            return row('{', '}', Spaces{ours, theirs}, ours, all);
        }
        if (!base) return std::nullopt;    // two lists of which nobody knows what they were
        const auto items = [](const Node& of) {
            std::vector<std::string> out;
            for (const auto& m : of.members) out.push_back(m.value->is);
            return out;
        };
        const auto b = items(*base), o = items(ours), t = items(theirs);
        for (const auto& one : joined_items(b, o, t, prefer, [&](std::size_t i, std::size_t j, std::size_t k) {
                 const auto &was = *base->members[i].value, &mine = *ours.members[j].value, &other = *theirs.members[k].value;
                 return is_still(was, mine) && is_still(was, other) ? both(&was, mine, other) : std::nullopt;
             }))
            all.emplace_back(one.of == Of::theirs ? nullptr : &ours.members[one.at], one.of == Of::both ? one.made : std::string{one.of == Of::ours ? ours.members[one.at].text : theirs.members[one.at].text});
        return row('[', ']', Spaces{ours, theirs}, ours, all);
    }
};

}  // namespace

bool is_json(std::string_view text) {
    std::string_view before, after;
    return Reader{text}.all(before, after).has_value();
}

std::optional<std::string> join_json(std::string_view base, std::string_view ours, std::string_view theirs, Prefer prefer) {
    std::string_view before, after, unused;
    const auto b = Reader{base}.all(unused, unused), t = Reader{theirs}.all(unused, unused), o = Reader{ours}.all(before, after);
    if (!b || !o || !t) return std::nullopt;
    if (o->is == t->is || t->is == b->is) return std::string{ours};
    if (ours == base) return std::string{theirs};
    auto made = Joining{prefer}.both(&*b, *o, *t);
    if (!made) {
        if (o->is == b->is) return std::string{theirs};
        if (prefer == Prefer::neither) throw Clash{};
        return std::string{prefer == Prefer::ours ? ours : theirs};
    }
    auto out = std::string{before} + *made + std::string{after};
    if (!is_json(out)) throw Clash{};
    return out;
}

}  // namespace luban::xfs::data
