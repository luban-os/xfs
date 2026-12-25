// luban.xfs.error: what a refusal or a failure says.
export module luban.xfs.error;

import std;

export namespace luban::xfs {

enum class Cause : std::uint8_t {
    io,           // the medium or the system reported a failure
    no_space,
    not_found,
    exists,       // there is one already
    not_allowed,
    invalid,      // what was asked for cannot be: a name, an argument
    unsupported,  // this volume or this system does not do it
    busy,         // somebody else has it open
    changing,     // the directory would not hold still
    moved,        // it is not what the caller said it was
    damaged,      // what the store holds is not what was written
    newer         // written by a later version
};
std::string_view name_of(Cause cause);

struct Error {
    Cause       cause { Cause::io };
    std::string what;    // what was being done, to what, and what would help
    bool        in_part { false };    // some of it is done, and stays
};

template <class T>
using Result = std::expected<T, Error>;

std::unexpected<Error> fail(Cause cause, std::string what);

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

std::string_view name_of(Cause cause) {
    constexpr std::array<std::string_view, 12> names {
        "input/output failure", "no space", "not found", "exists already", "not allowed", "invalid",
        "not supported here", "busy", "being changed", "not as expected", "damaged", "written by a newer version"};
    return names[static_cast<std::size_t>(cause)];
}

std::unexpected<Error> fail(Cause cause, std::string what) { return std::unexpected(Error{cause, std::move(what)}); }

}  // namespace luban::xfs
