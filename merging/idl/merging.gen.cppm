// The interface of whoever joins the files it knows: three versions of one are given to it, and it says what comes of them.
export module luban.xfs.merging;
import std;
import openidl;
#line 3 "idl/merging.cppm"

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

// openidl-gen 0.2.1: what follows is generated from the declarations above; do not edit.
#line 42 "idl/merging.gen.cppm"
namespace luban::xfs::merging::openidl_generated {
struct Merging_proxy final : ::luban::xfs::merging::Merging {
    ::openidl::Reference openidl_ref_;
    Merging_proxy(::openidl::Side& side, std::uint32_t object) : openidl_ref_(side, object) {}
    Merging_proxy(std::shared_ptr<::openidl::Side> side, std::uint32_t object) : openidl_ref_(std::move(side), object) {}
    using openidl_f1 = void();
    using openidl_r1 = decltype(std::declval<const ::luban::xfs::merging::Merging&>().about());
    auto about() const -> openidl_r1 override;
    using openidl_f2 = void();
    using openidl_r2 = decltype(std::declval<const ::luban::xfs::merging::Merging&>().names());
    auto names() const -> openidl_r2 override;
    using openidl_f3 = void();
    using openidl_r3 = decltype(std::declval<const ::luban::xfs::merging::Merging&>().sample());
    auto sample() const -> openidl_r3 override;
    using openidl_f4 = void(const Sides& sides);
    using openidl_r4 = decltype(std::declval<::luban::xfs::merging::Merging&>().join(::openidl::argument<openidl_f4, 0>()));
    auto join(const Sides& sides) -> openidl_r4 override;
};
}
namespace luban::xfs::merging::openidl_generated {
template <class Openidl_to> struct Merging_root : ::luban::xfs::merging::Merging {
    using earlier = Openidl_to;
    std::shared_ptr<Openidl_to> openidl_to;
    explicit Merging_root(std::shared_ptr<Openidl_to> to) : openidl_to(std::move(to)) {}
};
using Merging_f1 = void();
using Merging_r1 = decltype(std::declval<const ::luban::xfs::merging::Merging&>().about());
struct Merging_probe1 { int about; };
template <class T> struct Merging_lacks1 : T, Merging_probe1 {};
template <class Openidl_to> inline constexpr int Merging_kind1 =
    requires(Openidl_to& openidl_o) { ::openidl::relay<Merging_r1>(&Openidl_to::about, openidl_o); } ? 1
    : requires { &Merging_lacks1<Openidl_to>::about; } ? 0 : 2;
template <class Openidl_base, int> struct Merging_from1 : Openidl_base { using Openidl_base::Openidl_base; };
template <class Openidl_base> struct Merging_from1<Openidl_base, 1> : Openidl_base {
    using Openidl_base::Openidl_base;
    auto about() const -> Merging_r1 override {
        return ::openidl::relay_as<Merging_r1, decltype(&Openidl_base::earlier::about)>(
            [this](auto&&... openidl_a) -> decltype(auto) {
                return this->openidl_to->about(std::forward<decltype(openidl_a)>(openidl_a)...); });
    }
};
template <class Openidl_base> struct Merging_from1<Openidl_base, 2> : Openidl_base {
    using Openidl_base::Openidl_base;
    auto about() const -> Merging_r1 override = 0;
};
using Merging_f2 = void();
using Merging_r2 = decltype(std::declval<const ::luban::xfs::merging::Merging&>().names());
struct Merging_probe2 { int names; };
template <class T> struct Merging_lacks2 : T, Merging_probe2 {};
template <class Openidl_to> inline constexpr int Merging_kind2 =
    requires(Openidl_to& openidl_o) { ::openidl::relay<Merging_r2>(&Openidl_to::names, openidl_o); } ? 1
    : requires { &Merging_lacks2<Openidl_to>::names; } ? 0 : 2;
template <class Openidl_base, int> struct Merging_from2 : Openidl_base { using Openidl_base::Openidl_base; };
template <class Openidl_base> struct Merging_from2<Openidl_base, 1> : Openidl_base {
    using Openidl_base::Openidl_base;
    auto names() const -> Merging_r2 override {
        return ::openidl::relay_as<Merging_r2, decltype(&Openidl_base::earlier::names)>(
            [this](auto&&... openidl_a) -> decltype(auto) {
                return this->openidl_to->names(std::forward<decltype(openidl_a)>(openidl_a)...); });
    }
};
template <class Openidl_base> struct Merging_from2<Openidl_base, 2> : Openidl_base {
    using Openidl_base::Openidl_base;
    auto names() const -> Merging_r2 override = 0;
};
using Merging_f3 = void();
using Merging_r3 = decltype(std::declval<const ::luban::xfs::merging::Merging&>().sample());
struct Merging_probe3 { int sample; };
template <class T> struct Merging_lacks3 : T, Merging_probe3 {};
template <class Openidl_to> inline constexpr int Merging_kind3 =
    requires(Openidl_to& openidl_o) { ::openidl::relay<Merging_r3>(&Openidl_to::sample, openidl_o); } ? 1
    : requires { &Merging_lacks3<Openidl_to>::sample; } ? 0 : 2;
template <class Openidl_base, int> struct Merging_from3 : Openidl_base { using Openidl_base::Openidl_base; };
template <class Openidl_base> struct Merging_from3<Openidl_base, 1> : Openidl_base {
    using Openidl_base::Openidl_base;
    auto sample() const -> Merging_r3 override {
        return ::openidl::relay_as<Merging_r3, decltype(&Openidl_base::earlier::sample)>(
            [this](auto&&... openidl_a) -> decltype(auto) {
                return this->openidl_to->sample(std::forward<decltype(openidl_a)>(openidl_a)...); });
    }
};
template <class Openidl_base> struct Merging_from3<Openidl_base, 2> : Openidl_base {
    using Openidl_base::Openidl_base;
    auto sample() const -> Merging_r3 override = 0;
};
using Merging_f4 = void(const Sides& sides);
using Merging_r4 = decltype(std::declval<::luban::xfs::merging::Merging&>().join(::openidl::argument<Merging_f4, 0>()));
struct Merging_probe4 { int join; };
template <class T> struct Merging_lacks4 : T, Merging_probe4 {};
template <class Openidl_to> inline constexpr int Merging_kind4 =
    requires(Openidl_to& openidl_o) { ::openidl::relay<Merging_r4>(&Openidl_to::join, openidl_o, ::openidl::argument<Merging_f4, 0>()); } ? 1
    : requires { &Merging_lacks4<Openidl_to>::join; } ? 0 : 2;
template <class Openidl_base, int> struct Merging_from4 : Openidl_base { using Openidl_base::Openidl_base; };
template <class Openidl_base> struct Merging_from4<Openidl_base, 1> : Openidl_base {
    using Openidl_base::Openidl_base;
    auto join(const Sides& sides) -> Merging_r4 override {
        return ::openidl::relay_as<Merging_r4, decltype(&Openidl_base::earlier::join)>(
            [this](auto&&... openidl_a) -> decltype(auto) {
                return this->openidl_to->join(std::forward<decltype(openidl_a)>(openidl_a)...); }, sides);
    }
};
template <class Openidl_base> struct Merging_from4<Openidl_base, 2> : Openidl_base {
    using Openidl_base::Openidl_base;
    auto join(const Sides& sides) -> Merging_r4 override = 0;
};
template <class Openidl_to> using Merging_from = Merging_from4<Merging_from3<Merging_from2<Merging_from1<Merging_root<Openidl_to>, Merging_kind1<Openidl_to>>, Merging_kind2<Openidl_to>>, Merging_kind3<Openidl_to>>, Merging_kind4<Openidl_to>>;
}
template <> struct openidl::Enumeration<::luban::xfs::merging::Prefer> {
    static constexpr std::string_view name = "luban::xfs::merging::Prefer";
    static constexpr std::array<::luban::xfs::merging::Prefer, 3> values{ ::luban::xfs::merging::Prefer::neither, ::luban::xfs::merging::Prefer::ours, ::luban::xfs::merging::Prefer::theirs };
    static constexpr std::array<std::string_view, 3> names{ "neither", "ours", "theirs" };
};
template <> struct openidl::Value<::luban::xfs::merging::Sides> {
    static constexpr std::string_view name = "luban::xfs::merging::Sides";
    static constexpr auto fields = std::tuple{ &::luban::xfs::merging::Sides::path, &::luban::xfs::merging::Sides::base, &::luban::xfs::merging::Sides::ours, &::luban::xfs::merging::Sides::theirs, &::luban::xfs::merging::Sides::prefer };
    static constexpr std::array<std::string_view, 5> names{ "path", "base", "ours", "theirs", "prefer" };
};
template <> struct openidl::Enumeration<::luban::xfs::merging::How> {
    static constexpr std::string_view name = "luban::xfs::merging::How";
    static constexpr std::array<::luban::xfs::merging::How, 3> values{ ::luban::xfs::merging::How::unknown, ::luban::xfs::merging::How::joined, ::luban::xfs::merging::How::clash };
    static constexpr std::array<std::string_view, 3> names{ "unknown", "joined", "clash" };
};
template <> struct openidl::Value<::luban::xfs::merging::Made> {
    static constexpr std::string_view name = "luban::xfs::merging::Made";
    static constexpr auto fields = std::tuple{ &::luban::xfs::merging::Made::how, &::luban::xfs::merging::Made::text };
    static constexpr std::array<std::string_view, 2> names{ "how", "text" };
};
template <> struct openidl::Functions<::luban::xfs::merging::Merging> {
    using Proxy_ = ::luban::xfs::merging::openidl_generated::Merging_proxy;
    static constexpr std::string_view name = "luban::xfs::merging::Merging";
    static constexpr auto list = std::tuple{
        ::openidl::Function<Proxy_::openidl_r1, Proxy_::openidl_f1>{ "about", true, false },
        ::openidl::Function<Proxy_::openidl_r2, Proxy_::openidl_f2>{ "names", true, false },
        ::openidl::Function<Proxy_::openidl_r3, Proxy_::openidl_f3>{ "sample", true, false },
        ::openidl::Function<Proxy_::openidl_r4, Proxy_::openidl_f4>{ "join", false, false },
    };
};
template <> struct openidl::Interface<::luban::xfs::merging::Merging> {
    using Proxy = ::luban::xfs::merging::openidl_generated::Merging_proxy;
    static constexpr const char* name = "luban::xfs::merging::Merging";
    template <class Openidl_to> using From = ::luban::xfs::merging::openidl_generated::Merging_from<Openidl_to>;
    static constexpr bool forwards = true;
    static constexpr const char* description = ::openidl::description<::luban::xfs::merging::Merging, ::luban::xfs::merging::How, ::luban::xfs::merging::Prefer, ::luban::xfs::merging::Made, ::luban::xfs::merging::Sides>.data();
    static constexpr std::array<std::string_view, 5> blocks{ "luban::xfs::merging::Merging", "luban::xfs::merging::How", "luban::xfs::merging::Prefer", "luban::xfs::merging::Made", "luban::xfs::merging::Sides" };
    static constexpr std::uint32_t layout[] = {
        0u,
        static_cast<std::uint32_t>(sizeof(::luban::xfs::merging::Made)), static_cast<std::uint32_t>(alignof(::luban::xfs::merging::Made)),
        static_cast<std::uint32_t>(__builtin_offsetof(::luban::xfs::merging::Made, how)),
        static_cast<std::uint32_t>(__builtin_offsetof(::luban::xfs::merging::Made, text)),
        static_cast<std::uint32_t>(sizeof(::luban::xfs::merging::Sides)), static_cast<std::uint32_t>(alignof(::luban::xfs::merging::Sides)),
        static_cast<std::uint32_t>(__builtin_offsetof(::luban::xfs::merging::Sides, path)),
        static_cast<std::uint32_t>(__builtin_offsetof(::luban::xfs::merging::Sides, base)),
        static_cast<std::uint32_t>(__builtin_offsetof(::luban::xfs::merging::Sides, ours)),
        static_cast<std::uint32_t>(__builtin_offsetof(::luban::xfs::merging::Sides, theirs)),
        static_cast<std::uint32_t>(__builtin_offsetof(::luban::xfs::merging::Sides, prefer)),
    };
    static void dispatch(void* object, ::openidl::Side& side, std::uint32_t function, ::openidl::Reader& in,
                         ::openidl::Writer& out);
};
auto ::luban::xfs::merging::openidl_generated::Merging_proxy::about() const -> openidl_r1 {
    return ::openidl::invoke<openidl_r1, openidl_f1>(openidl_ref_, 1);
}
auto ::luban::xfs::merging::openidl_generated::Merging_proxy::names() const -> openidl_r2 {
    return ::openidl::invoke<openidl_r2, openidl_f2>(openidl_ref_, 2);
}
auto ::luban::xfs::merging::openidl_generated::Merging_proxy::sample() const -> openidl_r3 {
    return ::openidl::invoke<openidl_r3, openidl_f3>(openidl_ref_, 3);
}
auto ::luban::xfs::merging::openidl_generated::Merging_proxy::join(const Sides& sides) -> openidl_r4 {
    return ::openidl::invoke<openidl_r4, openidl_f4>(openidl_ref_, 4, sides);
}
void openidl::Interface<::luban::xfs::merging::Merging>::dispatch(void* object, ::openidl::Side& side, std::uint32_t function,
                                     ::openidl::Reader& in, ::openidl::Writer& out) {
    [[maybe_unused]] auto& openidl_object = *static_cast<::luban::xfs::merging::Merging*>(object);
    switch (function) {
    case 1: ::openidl::serve<Proxy::openidl_r1, Proxy::openidl_f1>(side, in, out, [&](auto&&... a) -> decltype(auto) {
        return openidl_object.about(static_cast<decltype(a)&&>(a)...); }); return;
    case 2: ::openidl::serve<Proxy::openidl_r2, Proxy::openidl_f2>(side, in, out, [&](auto&&... a) -> decltype(auto) {
        return openidl_object.names(static_cast<decltype(a)&&>(a)...); }); return;
    case 3: ::openidl::serve<Proxy::openidl_r3, Proxy::openidl_f3>(side, in, out, [&](auto&&... a) -> decltype(auto) {
        return openidl_object.sample(static_cast<decltype(a)&&>(a)...); }); return;
    case 4: ::openidl::serve<Proxy::openidl_r4, Proxy::openidl_f4>(side, in, out, [&](auto&&... a) -> decltype(auto) {
        return openidl_object.join(static_cast<decltype(a)&&>(a)...); }); return;
    default: ::openidl::no_function("luban::xfs::merging::Merging", function);
    }
}
