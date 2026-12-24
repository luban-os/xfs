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

}  // namespace luban::xfs::names

module :private;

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

}  // namespace

int open_directory(kal_dir in, std::string_view name, kal_dir* out) {
    for (int tries = 0; tries < kTries; ++tries) {
        kal_dir opened {};
        if (const int e = kal_fs_open_dir(in, name.data(), name.size(), &opened)) return e;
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
    const auto has = [&](fs::open_flags one) { return (flags.bits & one.bits) != 0; };
    const bool makes = has(fs::open::create), cuts = has(fs::open::truncate);
    // A file that is new is one: a link of its name is something that is there.
    if (makes && has(fs::open::exclusive)) return fs::open_file(in, name.data(), name.size(), flags, out);
    auto plain = flags;
    plain.bits &= ~(fs::open::create.bits | fs::open::truncate.bits);
    for (int tries = 0; tries < kTries; ++tries) {
        // Looked at before it is opened as well: opening a pipe waits, and opening a device may do something.
        kal_node_info there, held;
        if (const int e = look(in, name, there)) return e;
        if (there.kind == kal_node_absent) {
            if (!makes) return kal_err_not_found;
            const int e = fs::open_file(in, name.data(), name.size(), plain | fs::open::create | fs::open::exclusive, out);
            if (e == kal_err_exists) continue;    // somebody else made it
            return e;
        }
        if (there.kind != kal_node_file) return there.kind == kal_node_directory ? kal_err_is_directory : kal_err_exists;
        kal_file opened {};
        int e = fs::open_file(in, name.data(), name.size(), plain, &opened);
        if (e == kal_err_not_found) continue;    // gone since it was looked at
        if (e != kal_ok) return e;
        held = fs::info_for_caller();
        e = kal_fs_file_info(opened, fs::field::identity, &held);
        if (e == kal_ok) e = look(in, name, there);
        const bool same = e == kal_ok && is_that(there, held);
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

}  // namespace luban::xfs::names
