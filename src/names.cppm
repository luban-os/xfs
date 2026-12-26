// luban.xfs.names: names beneath a directory others write into. A system reads a name through the links in it, and
// whoever may write there can have one lead anywhere, also between a look and the opening. Here a directory is opened
// from the one above it and is then the one that has the name there, so that nothing outside is reached, whoever
// changes what meanwhile. What it answers are the conditions of openkal: a link is no directory, and no file.
export module luban.xfs.names;

import std;
export import openkal.fs;

export namespace luban::xfs::names {

// The directory of that name in `in`; "." is `in`. The name is one part of a path.
int open_directory(kal_dir in, std::string_view name, kal_dir* out);

// The one a path of any length leads to, each part from the one before it. "" is `top`.
int open_beneath(kal_dir top, std::string_view path, kal_dir* out);

// The file of that name in `in`. Where the flags say so it is made if nothing has the name, and cut once it is known to
// be that file.
int open_file(kal_dir in, std::string_view name, kal::fs::open_flags flags, kal_file* out);

// Has the directory of that name in `in` be one its owner may look into and change, where the system has a way to say so.
int open_up(kal_dir in, std::string_view name);

}  // namespace luban::xfs::names

module :private;

import luban.xfs.optional;

namespace luban::xfs::names {

namespace {

namespace fs = kal::fs;

// How often a name is looked at anew that is another's each time.
constexpr int kTries = 100;

int look(kal_dir in, std::string_view name, kal_node_info& out) {
    out = fs::info_for_caller();
    return kal_fs_info(in, name.data(), name.size(), fs::no_resolve, fs::field::identity, &out);
}

// Whether a name is what `held` says of something that is open: held open, it has its identity alone. A volume that
// tells none is taken at its word.
bool is_that(const kal_node_info& there, const kal_node_info& held) {
    if (there.kind != held.kind) return false;
    if (!(there.present & held.present & fs::field::identity)) return true;
    return there.identity[0] == held.identity[0] && there.identity[1] == held.identity[1];
}

// Whether a file that is open is the one that has the name.
int is_named(kal_dir in, std::string_view name, kal_file file, bool& out) {
    kal_node_info there, held = fs::info_for_caller();
    if (const int e = kal_fs_file_info(file, fs::field::identity, &held)) return e;
    const int e = look(in, name, there);
    out = e == kal_ok && is_that(there, held);
    return e;
}

// What is on its way out may be refused for a moment, before it is gone.
bool may_be_going(int condition, int tries) {
    if (condition != kal_err_permission || tries >= 10) return false;
    std::this_thread::yield();
    return true;
}

// A directory beneath which a name is what has it (KAL_DIR_NO_RESOLVE of openkal 0.27.6, by its number: this is built with an earlier one
// as well). Its handle is zero where there is none such here.
constexpr kal_uintptr kNoResolve = kal_uintptr{1} << 3;
kal_dir as_it_is(kal_dir in) {
    static std::atomic<bool> known {true};
    if (!known) return {};
    const kal_dir_rights rights {sizeof(kal_dir_rights), 0, kNoResolve, {}};
    kal_dir walked {};
    if (const int e = kal_fs_dir_attenuate(in, &rights, &walked)) {
        if (e == kal_err_invalid) known = false;    // the position is not known
        return {};
    }
    return walked;
}

std::optional<int> opened_as_it_is(kal_dir in, std::string_view name, fs::open_flags flags, kal_file* out) {
    const auto walked = as_it_is(in);
    if (walked.h == 0) return std::nullopt;
    int e = fs::open_file(walked, name.data(), name.size(), flags, out);
    fs::close(walked);
    if (e == kal_ok) {
        // A directory is opened as well where it is only read.
        auto is = fs::info_for_caller();
        e = kal_fs_file_info(*out, 0, &is);
        if (e == kal_ok && is.kind == kal_node_directory) e = kal_err_is_directory;
        if (e != kal_ok) fs::close(std::exchange(*out, kal_file{}));
    }
    // What is no file is refused as one: said as it is below.
    if (e == kal_err_permission) {
        kal_node_info there;
        if (const int why = look(in, name, there)) return why;
        if (there.kind == kal_node_directory) e = kal_err_is_directory;
        else if (there.kind != kal_node_file && there.kind != kal_node_absent) e = kal_err_exists;
    }
    return e;
}

}  // namespace

int open_directory(kal_dir in, std::string_view name, kal_dir* out) {
    for (int tries = 0; tries < kTries; ++tries) {
        kal_dir opened {};
        if (const int e = kal_fs_open_dir(in, name.data(), name.size(), &opened)) {
            if (may_be_going(e, tries)) continue;
            return e;
        }
        kal_node_info held, there;
        int e = look(opened, ".", held);
        if (e == kal_ok) e = look(in, name, there);
        if (e == kal_ok && is_that(there, held)) {
            *out = opened;
            return kal_ok;
        }
        fs::close(opened);
        if (e != kal_ok) return e;
        if (there.kind != kal_node_directory) return there.kind == kal_node_absent ? kal_err_not_found : kal_err_not_directory;
    }
    return kal_err_exists;
}

int open_beneath(kal_dir top, std::string_view path, kal_dir* out) {
    if (path.empty()) return kal_fs_open_dir(top, ".", 1, out);
    kal_dir here = top;
    for (const auto part : path | std::views::split('/')) {
        kal_dir next {};
        const int e = open_directory(here, std::string_view{part}, &next);
        if (here.h != top.h) fs::close(here);
        if (e != kal_ok) return e;
        here = next;
    }
    *out = here;
    return kal_ok;
}

int open_file(kal_dir in, std::string_view name, fs::open_flags flags, kal_file* out) {
    // By the system itself, where it walks a name that way: nothing comes between a look and the opening.
    if (const auto walked = opened_as_it_is(in, name, flags, out)) return *walked;
    const auto has = [&](fs::open_flags one) { return (flags.bits & one.bits) != 0; };
    const bool makes = has(fs::open::create), alone = makes && has(fs::open::exclusive), cuts = has(fs::open::truncate);
    auto plain = flags;
    plain.bits &= ~(fs::open::create.bits | fs::open::truncate.bits | fs::open::exclusive.bits);
    for (int tries = 0; tries < kTries; ++tries) {
        // Looked at before it is opened as well: opening a pipe waits, and opening a device may do something.
        kal_node_info there;
        if (const int e = look(in, name, there)) return e;
        const bool absent = there.kind == kal_node_absent;
        if (absent && !makes) return kal_err_not_found;
        if (!absent && alone) return kal_err_exists;
        if (!absent && there.kind != kal_node_file) return there.kind == kal_node_directory ? kal_err_is_directory : kal_err_exists;
        kal_file opened {};
        int e = fs::open_file(in, name.data(), name.size(), absent ? plain | fs::open::create | fs::open::exclusive : plain, &opened);
        // Gone since it was looked at, or made by somebody else.
        if (e == (absent ? kal_err_exists : kal_err_not_found) || may_be_going(e, tries)) continue;
        if (e != kal_ok) return e;
        // A file that is new is looked for as well: some systems make one where a link leads that leads to nothing.
        bool same = false;
        e = is_named(in, name, opened, same);
        if (same && cuts) e = kal_fs_truncate(opened, 0);
        if (same && e == kal_ok) {
            *out = opened;
            return kal_ok;
        }
        fs::close(opened);
        if (e != kal_ok) return e;
    }
    return kal_err_exists;
}

int open_up(kal_dir in, std::string_view name) {
    const auto set = optional::set_writable();
    if (set == nullptr) return kal_err_not_supported;
    const auto walked = as_it_is(in);
    if (walked.h == 0) return kal_err_not_supported;
    const int e = set(walked, name.data(), name.size(), 1);
    fs::close(walked);
    return e;
}

}  // namespace luban::xfs::names
