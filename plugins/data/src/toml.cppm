// luban.xfs.data.toml: two versions of a TOML text made one by its tables and keys; and of a list of packages, whose
// `[[package]]` are called by name and version and are in no order that says anything. What comes of it is ours, line by
// line, but for what theirs changed.
export module luban.xfs.data.toml;

import std;
export import luban.xfs.data.rows;

export namespace luban::xfs::data {

enum class Lists : std::uint8_t {
    ordered,     // where an item stands may say something
    packages     // a lock file: items have names, and lists are sets
};
// Nothing: one of the three is no TOML. Throws `Clash`.
std::optional<std::string> join_toml(std::string_view base, std::string_view ours, std::string_view theirs, Prefer prefer, Lists lists);
bool                       is_toml(std::string_view text);

}  // namespace luban::xfs::data

module :private;

import tomlplusplus;

namespace luban::xfs::data {

namespace {

constexpr char kDot = '\x1f';    // between the parts of a name: in no key

struct Entry {
    std::string name, lead, text;    // the comments before it; all of its lines
    std::string before, after;       // of the value: what comes before it in the text, and after it
    std::string value, is;           // as it is written, and without space and comments
};
struct Block {
    std::string        lead, header;    // no header: the one a text begins with
    std::string        name;            // of the table
    bool               item { false };  // `[[…]]`
    std::vector<Entry> entries;

    std::string text() const {
        auto out = lead + header;
        for (const auto& e : entries) out += e.lead + e.text;
        return out;
    }
    std::string is() const {
        std::string out = name;
        for (const auto& e : entries) out += "\n" + e.name + "=" + e.is;
        return out;
    }
    std::string value(std::string_view key) const {
        const auto it = std::ranges::find(entries, key, &Entry::name);
        return it == entries.end() ? std::string{} : it->is;
    }
};
struct Text {
    std::vector<Block> blocks;
    std::string        tail;
};

class Reader {
public:
    explicit Reader(std::string_view text) : text_(text) {}

    std::optional<Text> all() {
        Text out;
        out.blocks.emplace_back();
        while (true) {
            auto lead = comments();
            if (at_ == text_.size()) {
                out.tail = std::move(lead);
                return out;
            }
            const auto from = at_;
            space();
            if (peek() == '[') {
                Block block {.lead = std::move(lead)};
                ++at_;
                block.item = takes('[');
                space();
                if (!key(block.name)) return std::nullopt;
                if (!takes(']') || (block.item && !takes(']')) || !end_of_line()) return std::nullopt;
                block.header = line(from);
                out.blocks.push_back(std::move(block));
                continue;
            }
            Entry one {.lead = std::move(lead)};
            if (!key(one.name) || !takes('=')) return std::nullopt;
            space();
            const auto value = at_;
            if (!skip_value(one.is)) return std::nullopt;
            one.before = text_.substr(from, value - from);
            one.value  = text_.substr(value, at_ - value);
            const auto after = at_;
            if (!end_of_line()) return std::nullopt;
            one.after = line(after);
            one.text  = one.before + one.value + one.after;
            out.blocks.back().entries.push_back(std::move(one));
        }
    }

    // The items of a list, each with the space and the comments before it, and what is before it closes.
    struct Row {
        std::vector<std::string> leads, items, is;
        std::string              tail;
        bool                     comma { false };    // after the last as well
    };
    std::optional<Row> row() {
        Row out;
        if (!takes('[')) return std::nullopt;
        while (true) {
            auto lead = comments();
            const auto from = at_;
            space();
            lead += text_.substr(from, at_ - from);
            if (takes(']')) {
                out.tail = std::move(lead);
                return at_ == text_.size() ? std::optional{std::move(out)} : std::nullopt;
            }
            if (!out.items.empty() && !out.comma) return std::nullopt;
            const auto value = at_;
            std::string is;
            if (!skip_value(is)) return std::nullopt;
            out.leads.push_back(std::move(lead));
            out.items.emplace_back(text_.substr(value, at_ - value));
            out.is.push_back(std::move(is));
            const auto rest = at_;
            static_cast<void>(comments());
            space();
            out.comma = takes(',');
            if (!out.comma) at_ = rest;
        }
    }

private:
    char peek() const { return at_ < text_.size() ? text_[at_] : '\0'; }
    bool takes(char c) { return peek() == c && at_ < text_.size() && ++at_; }
    void space() {
        while (peek() == ' ' || peek() == '\t') ++at_;
    }
    // Lines that say nothing. What is before the first that does stays.
    std::string comments() {
        const auto from = at_;
        for (;;) {
            const auto line = at_;
            space();
            if (peek() == '#')
                while (at_ < text_.size() && peek() != '\n') ++at_;
            if (peek() == '\r') ++at_;
            if (!takes('\n')) {
                if (at_ < text_.size()) at_ = line;
                return std::string{text_.substr(from, at_ - from)};
            }
        }
    }
    bool end_of_line() {
        space();
        if (peek() == '#')
            while (at_ < text_.size() && peek() != '\n') ++at_;
        if (peek() == '\r') ++at_;
        return at_ == text_.size() || takes('\n');
    }
    // With its end, also where the text has none.
    std::string line(std::size_t from) const {
        auto out = std::string{text_.substr(from, at_ - from)};
        if (!out.ends_with('\n')) out += '\n';
        return out;
    }
    bool quoted() {
        const char  quote = peek();
        const auto  three = std::string(3, quote);
        const auto  rest  = text_.substr(at_);
        if (rest.starts_with(three)) {
            at_ += 3;
            while (at_ < text_.size()) {
                if (quote == '"' && peek() == '\\') at_ += 2;
                else if (text_.substr(at_).starts_with(three)) {
                    at_ += 3;
                    while (peek() == quote) ++at_;    // one or two of them may be its last characters
                    return true;
                } else ++at_;
            }
            return false;
        }
        for (++at_; at_ < text_.size() && peek() != '\n'; ++at_) {
            if (quote == '"' && peek() == '\\') ++at_;
            else if (peek() == quote) return ++at_, true;
        }
        return false;
    }
    bool key(std::string& name) {
        for (;;) {
            space();
            const auto from = at_;
            if (peek() == '"' || peek() == '\'') {
                if (!quoted()) return false;
                const auto text = text_.substr(from, at_ - from);
                name += text.contains('\\') ? text : text.substr(1, text.size() - 2);
            } else {
                while (std::isalnum(static_cast<unsigned char>(peek())) || peek() == '_' || peek() == '-') ++at_;
                if (at_ == from) return false;
                name += text_.substr(from, at_ - from);
            }
            space();
            if (!takes('.')) return true;
            name += kDot;
        }
    }
    // To where it ends: a line, but within brackets and long strings; `is`: without what says nothing.
    bool skip_value(std::string& is) {
        std::string open;
        const auto  from = at_;
        while (at_ < text_.size()) {
            const char c = peek();
            if (c == '"' || c == '\'') {
                const auto at = at_;
                if (!quoted()) return false;
                is += text_.substr(at, at_ - at);
                continue;
            }
            if (open.empty() && (c == '\n' || c == '\r' || c == '#' || c == ',' || c == ']' || c == '}')) break;
            if (c == '[' || c == '{') open += c == '[' ? ']' : '}';
            else if (!open.empty() && c == open.back()) {
                open.pop_back();
                if (is.ends_with(',')) is.pop_back();
            } else if (c == ']' || c == '}') return false;
            else if (c == '#') {
                while (at_ < text_.size() && peek() != '\n') ++at_;
                continue;
            }
            if (!std::isspace(static_cast<unsigned char>(c))) is += c;
            ++at_;
        }
        // The space after it is of the line.
        while (at_ > from && (text_[at_ - 1] == ' ' || text_[at_ - 1] == '\t')) --at_;
        return open.empty() && at_ > from;
    }

    std::string_view text_;
    std::size_t      at_ { 0 };
};

// ── a table, or an item of a list with every table beneath it ─────────

struct Unit {
    std::string            id;         // no two alike in a row
    std::span<const Block> blocks;     // of an item the first is its own
    bool                   anew { false };    // of an item: the base has it not

    const Block& own() const { return blocks.front(); }
    std::string  text() const { return blocks | std::views::transform(&Block::text) | std::views::join | std::ranges::to<std::string>(); }
    std::string  is() const {
        std::string out;
        for (const auto& block : blocks) out += block.is() + "\n";
        return out;
    }
};

std::vector<Unit> units(std::span<const Block> blocks) {
    std::vector<Unit> out;
    for (std::size_t i = 0; i < blocks.size();) {
        auto end = i + 1;
        if (blocks[i].item)
            while (end < blocks.size() && blocks[end].name.starts_with(blocks[i].name + kDot)) ++end;
        out.push_back({.id = blocks[i].name, .blocks = blocks.subspan(i, end - i)});
        i = end;
    }
    return out;
}

const Unit* named(const std::vector<Unit>& of, const std::string& id) {
    const auto it = std::ranges::find(of, id, &Unit::id);
    return it == of.end() ? nullptr : &*it;
}

// Which item of the base each is: the same one; else the one whose first key says the same, which is what names it as a rule;
// else, where as many stand between two of those as did, the one in its place, if it is much like it.
std::vector<std::optional<std::size_t>> origins(const std::vector<const Unit*>& before, const std::vector<const Unit*>& now) {
    std::vector<std::optional<std::size_t>> out(now.size());
    const auto pass = [&](const auto& says) {
        const auto texts = [&](const std::vector<const Unit*>& of, std::size_t from, std::size_t to) {
            std::vector<std::string> all;
            for (auto i = from; i < to; ++i) all.push_back(says(*of[i]));
            return all;
        };
        std::size_t from = 0, to = 0;
        for (std::size_t end = 0; end <= now.size(); ++end) {
            if (end < now.size() && !out[end]) continue;
            const auto until = end < now.size() ? *out[end] : before.size();
            const auto was = texts(before, from, until), is = texts(now, to, end);
            const auto in = matching(is, was);
            for (std::size_t i = 0; i < in.size(); ++i)
                if (in[i] && std::ranges::count(was, is[i]) == 1 && std::ranges::count(is, is[i]) == 1) out[to + i] = from + *in[i];
            from = until + 1, to = end + 1;
        }
    };
    const auto whole = matching(now | std::views::transform(&Unit::is) | std::ranges::to<std::vector>(), before | std::views::transform(&Unit::is) | std::ranges::to<std::vector>());
    std::ranges::copy(whole, out.begin());
    pass([](const Unit& of) { return of.own().entries.empty() ? std::string{} : of.own().entries.front().name + "=" + of.own().entries.front().is; });
    std::size_t from = 0, to = 0;
    for (std::size_t end = 0; end <= now.size(); ++end) {
        if (end < now.size() && !out[end]) continue;
        const auto until = end < now.size() ? *out[end] : before.size();
        if (until - from == end - to)
            for (auto i = to; i < end; ++i) {
                const auto &was = before[from + i - to]->own().entries, &is = now[i]->own().entries;
                const auto same = std::ranges::count_if(is, [&](const Entry& e) { return std::ranges::any_of(was, [&](const Entry& other) { return other.name == e.name && other.is == e.is; }); });
                if (std::cmp_greater_equal(2 * same, std::max(was.size(), is.size()))) out[i] = from + i - to;
            }
        from = until + 1, to = end + 1;
    }
    return out;
}

// Items have no names: each is called by which it is in the base, and one that is new by what it says.
void name_items(std::vector<Unit>& own, const std::vector<Unit>* base) {
    std::map<std::string, std::vector<Unit*>> lists;
    for (auto& unit : own)
        if (unit.own().item) lists[unit.own().name].push_back(&unit);
    for (auto& [header, items] : lists) {
        if (!base) {
            for (std::size_t i = 0; i < items.size(); ++i) items[i]->id = std::format("{}#{}", header, i);
            continue;
        }
        std::vector<const Unit*> before;
        for (const auto& unit : *base)
            if (unit.own().item && unit.own().name == header) before.push_back(&unit);
        const auto from = origins(before, {items.begin(), items.end()});
        std::map<std::string, std::size_t> met;
        for (std::size_t i = 0; i < items.size(); ++i) {
            items[i]->anew = !from[i];
            const auto is  = from[i] ? std::string{} : items[i]->is();
            items[i]->id   = from[i] ? std::format("{}#{}", header, *from[i]) : std::format("{}+{}#{}", header, met[is]++, is);
        }
    }
}

// A package is called by its name; where one of the three has several of that name, by which of them it is as well.
struct Package {
    std::string name, which;

    explicit Package(const Block& block)
        : name(std::format("{}@{}", block.value("name").empty() ? block.value("id") : block.value("name"), block.value("platform"))),
          which(std::format("{}@{}", block.value("version"), block.value("source"))) {
        if (name == "@") throw Clash{};    // none
    }
};
using Packages = std::map<std::string, std::set<std::string>>;    // which there are of each name

Packages packages(const std::vector<Unit>& of) {
    Packages out;
    for (const auto& unit : of)
        if (unit.own().item)
            if (const Package it {unit.own()}; !out[it.name].insert(it.which).second) throw Clash{};    // twice the same
    return out;
}

std::string pick(const std::string& base, const std::string& ours, const std::string& theirs, Prefer prefer) {
    if (ours == theirs || theirs == base) return ours;
    if (ours == base) return theirs;
    if (prefer == Prefer::neither) throw Clash{};
    return prefer == Prefer::ours ? ours : theirs;
}

struct Joining {
    Prefer prefer;
    Lists  lists;

    std::string row(const std::string& base, const std::string& ours, const std::string& theirs) const {
        const auto b = Reader{base}.row(), o = Reader{ours}.row(), t = Reader{theirs}.row();
        if (!b || !o || !t) throw Clash{};
        std::vector<std::pair<Of, std::size_t>> all;
        if (lists == Lists::packages) {
            // What a package needs, by its name: `name`, `name version`; by all of it where one of the three needs several of it.
            const auto first = [](const std::string& is) { return is.substr(0, is.find(' ')); };
            std::set<std::string> several;
            for (const auto* of : {&*b, &*o, &*t}) {
                std::set<std::string> met;
                for (const auto& is : of->is)
                    if (!met.insert(first(is)).second) several.insert(first(is));
            }
            const auto things = [&](const Reader::Row& of) {
                std::vector<Thing> out;
                for (const auto& is : of.is) out.push_back({several.contains(first(is)) || !is.contains(' ') ? is : first(is) + "\"", is});
                return out;
            };
            const auto mine = things(*o), other = things(*t);
            for (const auto& one : joined(things(*b), mine, other, prefer, [](const std::string&) { return false; })) {
                const auto& of = one.of == Of::ours ? mine : other;
                all.emplace_back(one.of, static_cast<std::size_t>(std::ranges::find(of, one.name, &Thing::name) - of.begin()));
            }
        } else {
            for (const auto& one : joined_items(b->is, o->is, t->is, prefer, [](auto, auto, auto) { return std::nullopt; })) all.emplace_back(one.of, one.at);
        }
        const auto& by = o->items.empty() ? *t : *o;
        // The space before one that is put in; a comment is of its item alone.
        const auto space = [](const std::string& lead) { return lead.find_first_not_of(" \t\r\n") == std::string::npos ? lead : lead.substr(lead.rfind('\n')); };
        const auto first = by.leads.empty() ? std::string{} : space(by.leads[0]), next = by.leads.size() > 1 ? space(by.leads[1]) : first.contains('\n') ? first : std::string{" "};
        std::string out = "[";
        for (std::size_t i = 0; i < all.size(); ++i) {
            const auto& of    = all[i].first == Of::ours ? *o : *t;
            const auto  at    = all[i].second;
            const bool  plain = of.leads[at].find_first_not_of(" \t\r\n") == std::string::npos;    // no comment
            if (i > 0) out += ',';
            out += !plain || (all[i].first == Of::ours && (at == 0) == (i == 0)) ? of.leads[at] : i == 0 ? first : next;
            out += of.items[at];
        }
        if (all.empty()) return "[]";
        return out + (by.comma ? "," : "") + by.tail + "]";
    }

    std::string entry(const Entry* base, const Entry& ours, const Entry& theirs) const {
        auto lead = pick(base ? base->lead : ours.lead, ours.lead, base ? theirs.lead : ours.lead, prefer);
        if (ours.is == theirs.is || (base && theirs.is == base->is)) {
            // Only what is written around the value may differ on their side.
            const bool said = base && ours.after == base->after && theirs.after != base->after;
            return lead + (said ? ours.before + ours.value + theirs.after : ours.text);
        }
        if (base && ours.is == base->is) return lead + theirs.text;
        if (base && ours.is.starts_with('[') && theirs.is.starts_with('[') && base->is.starts_with('['))
            return lead + ours.before + row(base->value, ours.value, theirs.value) + pick(base->after, ours.after, theirs.after, prefer);
        if (prefer == Prefer::neither) throw Clash{};
        return lead + (prefer == Prefer::ours ? ours.text : theirs.text);
    }

    std::string block(const Block* base, const Block& ours, const Block& theirs) const {
        const auto things = [](const Block& of) {
            std::vector<Thing> out;
            for (const auto& e : of.entries) out.push_back({e.name, e.lead + e.text});
            return out;
        };
        const auto entry_of = [](const Block& of, const std::string& name) { return &*std::ranges::find(of.entries, name, &Entry::name); };
        std::map<std::string, std::string> made;
        const auto kept = joined(base ? things(*base) : std::vector<Thing>{}, things(ours), things(theirs), prefer, [&](const std::string& name) {
            const auto in = base ? std::ranges::find(base->entries, name, &Entry::name) : ours.entries.end();
            made[name] = entry(base && in != base->entries.end() ? &*in : nullptr, *entry_of(ours, name), *entry_of(theirs, name));
            return true;
        });
        std::string out = pick(base ? base->lead : ours.lead, ours.lead, base ? theirs.lead : ours.lead, prefer) + ours.header;
        for (const auto& one : kept) {
            if (one.of == Of::both) out += made[one.name];
            else if (const auto* e = entry_of(one.of == Of::ours ? ours : theirs, one.name)) out += e->lead + e->text;
        }
        return out;
    }

    // A row of tables: of a text, or of what is beneath one item.
    std::string tables(std::vector<Unit> base, std::vector<Unit> ours, std::vector<Unit> theirs, bool are_packages) const {
        if (are_packages) {
            name_packages(base, ours, theirs);
        } else {
            name_items(base, nullptr), name_items(ours, &base), name_items(theirs, &base);
            if (prefer == Prefer::neither) one_order(ours, theirs);
        }
        const auto things = [](const std::vector<Unit>& of) {
            std::vector<Thing> out;
            for (const auto& unit : of) out.push_back({unit.id, unit.text()});
            return out;
        };
        std::map<std::string, std::string> made;
        const auto kept = joined(things(base), things(ours), things(theirs), prefer, [&](const std::string& id) {
            const auto *was = named(base, id), *mine = named(ours, id), *other = named(theirs, id);
            if (mine->own().item && (!was || (are_packages && all_differ(was->own(), mine->own(), other->own())))) return false;
            const auto beneath = [](const Unit* of) { return of ? units(of->blocks.subspan(1)) : std::vector<Unit>{}; };
            made[id] = block(was ? &was->own() : nullptr, mine->own(), other->own()) + tables(beneath(was), beneath(mine), beneath(other), false);
            return true;
        });
        std::string out;
        for (const auto& one : kept) out += one.of == Of::both ? made[one.name] : named(one.of == Of::ours ? ours : theirs, one.name)->text();
        return out;
    }

    // Each has put another one into the same list: in which order, nobody can say.
    static void one_order(const std::vector<Unit>& ours, const std::vector<Unit>& theirs) {
        const auto anew = [](const std::vector<Unit>& of) {
            std::map<std::string, std::vector<std::string>> out;
            for (const auto& unit : of)
                if (unit.anew) out[unit.own().name].push_back(unit.id);
            return out;
        };
        const auto mine = anew(ours), other = anew(theirs);
        for (const auto& [name, ids] : mine)
            if (const auto it = other.find(name); it != other.end() && it->second != ids) throw Clash{};
    }

    // Two versions of a package neither of which was there: each may be right with something else in the file, nobody can say.
    static bool all_differ(const Block& base, const Block& ours, const Block& theirs) {
        const auto b = Package{base}.which, o = Package{ours}.which, t = Package{theirs}.which;
        return o != t && o != b && t != b;
    }
    void name_packages(std::vector<Unit>& base, std::vector<Unit>& ours, std::vector<Unit>& theirs) const {
        const auto b = packages(base), o = packages(ours), t = packages(theirs);
        const auto of = [](const Packages& all, const std::string& name) {
            const auto it = all.find(name);
            return it == all.end() ? std::set<std::string>{} : it->second;
        };
        for (auto* all : {&base, &ours, &theirs})
            for (auto& unit : *all) {
                if (!unit.own().item) continue;
                const Package it {unit.own()};
                const auto was = of(b, it.name), mine = of(o, it.name), other = of(t, it.name);
                if (prefer == Prefer::neither && mine != other && mine != was && other != was) throw Clash{};
                unit.id = std::format("{}#{}", unit.own().name, it.name);
                if (std::max({was.size(), mine.size(), other.size()}) > 1) unit.id += "@" + it.which;
            }
    }
};

// What is depended on is in the list still: one side may have removed what the other has come to need, and one that is called
// by its name alone is the only one of it.
void all_are_there(const Text& text) {
    std::map<std::string, std::set<std::string>> versions;
    const auto plain = [](const std::string& is) { return is.size() > 1 && is.starts_with('"') ? is.substr(1, is.size() - 2) : is; };
    for (const auto& block : text.blocks)
        if (block.item) versions[plain(block.value("name"))].insert(plain(block.value("version")));
    for (const auto& block : text.blocks)
        for (const auto& e : block.entries) {
            if (!block.item || e.name != "dependencies") continue;
            const auto items = Reader{e.value}.row();
            if (!items) continue;    // of another form
            for (const auto& is : items->is) {
                if (!is.starts_with('"')) break;
                // `name`, `name version` or `name version (source)`.
                const auto words = plain(is) | std::views::split(' ') | std::ranges::to<std::vector<std::string>>();
                const auto it    = versions.find(words[0]);
                if (it == versions.end() || (words.size() > 1 ? !it->second.contains(words[1]) : it->second.size() > 1)) throw Clash{};
            }
        }
}

}  // namespace

bool is_toml(std::string_view text) {
    try {
        static_cast<void>(toml::parse(text));
        return true;
    } catch (const toml::parse_error&) {
        return false;
    }
}

std::optional<std::string> join_toml(std::string_view base, std::string_view ours, std::string_view theirs, Prefer prefer, Lists lists) {
    for (const auto text : {base, ours, theirs})
        if (!is_toml(text)) return std::nullopt;
    const auto b = Reader{base}.all(), o = Reader{ours}.all(), t = Reader{theirs}.all();
    if (!b || !o || !t) return std::nullopt;
    const Joining joining {prefer, lists};
    auto out = joining.tables(units(b->blocks), units(o->blocks), units(t->blocks), lists == Lists::packages);
    out += pick(b->tail, o->tail, t->tail, prefer);
    if (!ours.ends_with('\n') && !ours.empty() && out.ends_with('\n')) out.pop_back();
    if (!is_toml(out)) throw Clash{};
    if (lists == Lists::packages) {
        const auto again = Reader{out}.all();
        if (!again) throw Clash{};
        all_are_there(*again);
    }
    return out;
}

}  // namespace luban::xfs::data
