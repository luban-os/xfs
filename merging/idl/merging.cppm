// The interface of whoever joins the files it knows: three versions of one are given to it, and it says what comes of them.
export module luban.xfs.merging;

import std;

export namespace luban::xfs::merging {

enum class Prefer : std::int32_t { neither, ours, theirs };

struct Sides {
    std::string               path;    // with `/` between its parts
    std::vector<std::uint8_t> base, ours, theirs;
    Prefer                    prefer = Prefer::neither;    // whose, where both changed the same
};

// `unknown`: it does not know the file, or cannot read one of the three; `clash`: it does, and is not sure that what comes of
// them is what both meant.
enum class How : std::int32_t { unknown, joined, clash };

struct Made {
    How                       how = How::unknown;
    std::vector<std::uint8_t> text;
};

// It reads what it is given and nothing else: the same three give the same wherever it runs. What it makes can be read again
// by whatever reads such a file; and a clash is always better than a file that is wrong.
struct Merging {
    virtual ~Merging() = default;
    virtual std::string about() const = 0;                  // in a line, for a person
    virtual std::vector<std::string> names() const = 0;     // of the files it knows: `Cargo.lock`, or `*.json`
    virtual Sides sample() const = 0;                       // three that join
    virtual Made join(const Sides& sides) = 0;
};

}  // namespace luban::xfs::merging
