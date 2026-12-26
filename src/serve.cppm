// luban.xfs.serve: a directory answered to as the FUSE protocol asks. Requests and replies are bytes:
// whoever carries them -- a device of a virtual machine, a kernel's own connection -- is not known here.
//
// Or several directories at once, each under a name at the top of what is served: they come and go while it is served.
//
// What is sent is not trusted: every length is checked, a name is one part of a path, and nothing is
// opened through a link, so that nothing outside the directory given is reached. Nor is who else writes in
// the directory: a directory is opened from the one above it (luban.xfs.names).
export module luban.xfs.serve;

import std;
export import openkal.fs;
import openkal.stream;

export namespace luban::xfs::serve {

struct Options {
    // Nothing beneath changes while this serves it: whoever asks may keep every answer for good, the
    // answer that a name is absent too. It is then only read.
    bool          unchanging { false };
    bool          read_only { false };
    std::uint32_t user { 0 };            // whom every file is said to belong to
    std::uint32_t group { 0 };
    std::size_t   open_files { 256 };    // files held open between requests, and a fourth as many directories
    std::uint32_t largest_write { 1 << 17 };
};

class Server {
public:
    // `directory` stays the caller's and must outlive the server.
    explicit Server(kal_dir directory, const Options& options = {});

    // A server of several directories: its top holds those added to it, by their names, and nothing else, and nothing
    // is made, removed or renamed there. Nothing is moved or linked from one into another. What `unchanging` says is
    // said of what each holds, not of the top.
    static Server several(const Options& options = {});
    // `name`: one part of a path that nothing added has. `directory` stays the caller's, until it is removed. False,
    // and nothing is added, otherwise, or where the server is of one directory.
    bool add(std::string_view name, kal_dir directory);
    // What was open in it answers an error from then on, the rest goes on. When this returns the server no longer
    // reaches into the directory by any name, and the caller may close it; a read or write under way ends by itself.
    // False where nothing has the name. What a client has cached of it is the client's.
    bool remove(std::string_view name);

    // Answers one request given as the pieces it arrived in, into the pieces there is room in.
    // Returns the length of the reply; zero when the request has none. Callable from several threads
    // at once.
    std::size_t answer(std::span<const std::span<const std::byte>> request,
                       std::span<const std::span<std::byte>> reply);

    std::size_t files_open() const;    // held between requests, for what watches

private:
    Server() = default;
    struct State;
    std::shared_ptr<State> state_;
};

}  // namespace luban::xfs::serve

module :private;

import luban.xfs.names;

namespace luban::xfs::serve {

namespace {

// --- The protocol (FUSE 7.31): its numbers, which are the protocol's and no system's. -----------

enum Op : std::uint32_t {
    lookup = 1, forget = 2, getattr = 3, setattr = 4, readlink = 5, symlink = 6, mknod = 8, mkdir = 9, unlink = 10,
    rmdir = 11, rename = 12, link = 13, open = 14, read = 15, write = 16, statfs = 17, release = 18, fsync = 20,
    flush = 25, init = 26, opendir = 27, readdir = 28, releasedir = 29, fsyncdir = 30, create = 35, interrupt = 36,
    destroy = 38, ioctl = 39, batch_forget = 42, rename2 = 45
};

enum Errno : int {
    e_perm = 1, e_noent = 2, e_io = 5, e_badf = 9, e_again = 11, e_nomem = 12, e_acces = 13, e_busy = 16,
    e_exist = 17, e_xdev = 18, e_notdir = 20, e_isdir = 21, e_inval = 22, e_nfile = 23, e_notty = 25, e_nospc = 28, e_rofs = 30,
    e_nametoolong = 36, e_nosys = 38, e_notempty = 39, e_loop = 40, e_proto = 71, e_opnotsupp = 95, e_stale = 116
};

struct InHeader {
    std::uint32_t length, opcode;
    std::uint64_t unique, node;
    std::uint32_t uid, gid, pid;
    std::uint16_t extensions, padding;
};
struct OutHeader {
    std::uint32_t length;
    std::int32_t  error;
    std::uint64_t unique;
};
struct Attr {
    std::uint64_t ino, size, blocks, atime, mtime, ctime;
    std::uint32_t atimensec, mtimensec, ctimensec, mode, nlink, uid, gid, rdev, blksize, flags;
};
struct EntryOut {
    std::uint64_t node, generation, entry_valid, attr_valid;
    std::uint32_t entry_valid_nsec, attr_valid_nsec;
    Attr          attr;
};
struct AttrOut {
    std::uint64_t valid;
    std::uint32_t valid_nsec, dummy;
    Attr          attr;
};
struct OpenOut {
    std::uint64_t handle;
    std::uint32_t flags;
    std::int32_t  backing;
};
struct CreateOut {
    EntryOut entry;
    OpenOut  open;
};
struct WriteOut {
    std::uint32_t size, padding;
};
struct StatfsOut {
    std::uint64_t blocks, bfree, bavail, files, ffree;
    std::uint32_t bsize, namelen, frsize, padding, spare[6];
};
struct InitIn {
    std::uint32_t major, minor, readahead, flags;
};
struct InitOut {
    std::uint32_t major, minor, readahead, flags;
    std::uint16_t background, congestion;
    std::uint32_t largest_write, time_gran;
    std::uint16_t pages, alignment;
    std::uint32_t flags2, stack, unused[6];
};
struct GetattrIn {
    std::uint32_t flags, dummy;
    std::uint64_t handle;
};
struct SetattrIn {
    std::uint32_t valid, padding;
    std::uint64_t handle, size, lock_owner, atime, mtime, ctime;
    std::uint32_t atimensec, mtimensec, ctimensec, mode, unused4, uid, gid, unused5;
};
struct OpenIn {
    std::uint32_t flags, open_flags;
};
struct CreateIn {
    std::uint32_t flags, mode, umask, open_flags;
};
struct MknodIn {
    std::uint32_t mode, rdev, umask, padding;
};
struct MkdirIn {
    std::uint32_t mode, umask;
};
struct RenameIn {
    std::uint64_t directory;
};
struct Rename2In {
    std::uint64_t directory;
    std::uint32_t flags, padding;
};
struct LinkIn {
    std::uint64_t node;
};
struct ReadIn {
    std::uint64_t handle, offset;
    std::uint32_t size, read_flags;
    std::uint64_t lock_owner;
    std::uint32_t flags, padding;
};
struct WriteIn {
    std::uint64_t handle, offset;
    std::uint32_t size, write_flags;
    std::uint64_t lock_owner;
    std::uint32_t flags, padding;
};
struct ReleaseIn {
    std::uint64_t handle;
    std::uint32_t flags, release_flags;
    std::uint64_t lock_owner;
};
struct FsyncIn {
    std::uint64_t handle;
    std::uint32_t flags, padding;
};
struct ForgetIn {
    std::uint64_t lookups;
};
struct BatchForgetIn {
    std::uint32_t count, dummy;
};
struct ForgetOne {
    std::uint64_t node, lookups;
};
struct Dirent {
    std::uint64_t ino, offset;
    std::uint32_t namelen, type;
};

static_assert(sizeof(InHeader) == 40 && sizeof(OutHeader) == 16 && sizeof(Attr) == 88 && sizeof(EntryOut) == 128);
static_assert(sizeof(AttrOut) == 104 && sizeof(OpenOut) == 16 && sizeof(SetattrIn) == 88 && sizeof(ReadIn) == 40);
static_assert(sizeof(WriteIn) == 40 && sizeof(StatfsOut) == 80 && sizeof(InitOut) == 64 && sizeof(Dirent) == 24);

constexpr std::uint32_t kSetMode = 1, kSetUid = 2, kSetGid = 4, kSetSize = 8, kSetMtime = 32, kSetHandle = 64,
                        kSetMtimeNow = 256;
constexpr std::uint32_t kKeepCache = 2, kCacheDirectory = 8;
constexpr std::uint32_t kAsyncRead = 1, kBigWrites = 32, kAutoInvalidate = 1u << 12,
                        kParallelDirectories = 1u << 18, kMaxPages = 1u << 22, kCacheLinks = 1u << 23;
// The client goes on without a handle when an opening is answered "not done here".
constexpr std::uint32_t kNoOpenSupport = 1u << 17, kNoOpendirSupport = 1u << 24;
constexpr std::uint32_t kForGood = 1'000'000'000;    // seconds an unchanging answer holds
// And the name of a directory in one that changes. A path is walked by the client name by name, and each would be a request. What a
// directory's node is said to be is asked each time, and answered of what has the name then: a client that has not heard yet that another
// directory is there, or none, is told by what it asks of it.
constexpr std::uint32_t kAWhile = 1;
constexpr std::uint64_t kRoot = 1;
constexpr std::size_t kNameLimit = 255;
constexpr std::size_t kHandles = 1 << 20;            // open handles, and files kept for names that went
constexpr std::size_t kPinned = 4096;
constexpr std::size_t kListings = 64;                // listings kept of directories read without a handle

// --- Bytes in pieces ------------------------------------------------------------------------------

// What a request says, read from front to back across its pieces.
class In {
public:
    explicit In(std::span<const std::span<const std::byte>> pieces) : pieces_(pieces) {
        for (const auto& piece : pieces_) left_ += piece.size();
    }
    std::size_t left() const { return left_; }

    // The next bytes where they lie, at most `most` of them.
    std::span<const std::byte> next(std::size_t most) {
        while (at_ < pieces_.size() && used_ == pieces_[at_].size()) ++at_, used_ = 0;
        if (at_ == pieces_.size()) return {};
        const auto n = std::min(most, pieces_[at_].size() - used_);
        const auto out = pieces_[at_].subspan(used_, n);
        used_ += n;
        left_ -= n;
        return out;
    }

    template <class T>
    bool take(T& into) {
        if (left_ < sizeof(T)) return false;
        std::array<std::byte, sizeof(T)> bytes;
        for (std::size_t done = 0; done < sizeof(T);) {
            const auto piece = next(sizeof(T) - done);
            std::ranges::copy(piece, bytes.begin() + static_cast<std::ptrdiff_t>(done));
            done += piece.size();
        }
        into = std::bit_cast<T>(bytes);
        return true;
    }

    // A name ended by a zero byte; nothing when there is none.
    std::optional<std::string> text(std::size_t most) {
        std::string out;
        while (left_ > 0 && out.size() <= most) {
            const auto byte = next(1);
            if (byte[0] == std::byte{0}) return out;
            out += static_cast<char>(byte[0]);
        }
        return std::nullopt;
    }

private:
    std::span<const std::span<const std::byte>> pieces_;
    std::size_t at_ { 0 }, used_ { 0 }, left_ { 0 };
};

// Where a reply goes.
class Out {
public:
    explicit Out(std::span<const std::span<std::byte>> pieces) : pieces_(pieces) {
        for (const auto& piece : pieces_) room_ += piece.size();
    }
    std::size_t room() const { return room_; }

    // Room at `from`, where it lies.
    std::span<std::byte> at(std::size_t from, std::size_t most) const {
        for (const auto& piece : pieces_) {
            if (from < piece.size()) return piece.subspan(from, std::min(most, piece.size() - from));
            from -= piece.size();
        }
        return {};
    }

    void put(std::size_t from, std::span<const std::byte> bytes) const {
        while (!bytes.empty()) {
            const auto to = at(from, bytes.size());
            if (to.empty()) return;
            std::ranges::copy(bytes.first(to.size()), to.begin());
            from += to.size();
            bytes = bytes.subspan(to.size());
        }
    }

private:
    std::span<const std::span<std::byte>> pieces_;
    std::size_t room_ { 0 };
};

// What a request is answered with: an error, or bytes after the header -- or bytes already in place.
struct Reply {
    int         error { 0 };
    std::string body {};
    std::size_t placed { 0 };    // bytes written into the reply where they belong
    bool        none { false };  // the request has no answer
};

Reply fault(int error) { return {error}; }

template <class T>
Reply with(const T& value) {
    Reply out;
    out.body.assign(reinterpret_cast<const char*>(&value), sizeof value);
    return out;
}

int errno_of(int condition) {
    switch (condition) {
        case kal_ok:                return 0;
        case kal_err_not_found:     return e_noent;
        case kal_err_exists:        return e_exist;
        case kal_err_no_space:      return e_nospc;
        case kal_err_permission:    return e_acces;
        case kal_err_not_supported: return e_opnotsupp;
        case kal_err_invalid:       return e_inval;
        case kal_err_not_empty:     return e_notempty;
        case kal_err_is_directory:  return e_isdir;
        case kal_err_not_directory: return e_notdir;
        case kal_err_again:         return e_again;
        case kal_err_no_memory:     return e_nomem;
        default:                    return e_io;
    }
}

// --- The directory --------------------------------------------------------------------------------

// What a name of a directory is: itself, and not what a link leads to.
int look(kal_dir in, std::string_view name, kal_node_info& info) {
    info = kal::fs::info_for_caller();
    const int e = kal_fs_info(in, name.data(), name.size(), kal::fs::no_resolve, kal::fs::field::all, &info);
    if (e == kal_ok && info.kind == kal_node_absent) return kal_err_not_found;
    return e;
}

struct Opened {
    kal_file file {};
    bool     writable { false };
    Opened(kal_file f, bool w) : file(f), writable(w) {}
    Opened(const Opened&) = delete;
    ~Opened() { kal::fs::close(file); }
};
using Held = std::shared_ptr<Opened>;

using Identity = std::array<kal_u64, 2>;

struct Node {
    std::uint64_t parent { 0 };
    std::string   name;
    std::uint64_t lookups { 0 };
    int           kind { kal_node_directory };
    Identity      identity {};      // zero where the volume tells none
    std::uint32_t below { 0 };      // nodes known beneath it
    std::uint32_t opens { 0 };      // handles open on it
    bool          gone { false };   // its name was removed or taken by another
    Held          pinned;           // kept open for the handles on it after its name went
};

Identity identity_of(const kal_node_info& info) {
    if (!(info.present & kal::fs::field::identity)) return {};
    return {info.identity[0], info.identity[1]};
}

// A directory that is open; the one that is served is the caller's.
struct OpenedDirectory {
    kal_dir  dir {};
    Identity identity {};
    bool     lent { false };
    OpenedDirectory(kal_dir d, Identity i, bool l) : dir(d), identity(i), lent(l) {}
    OpenedDirectory(const OpenedDirectory&) = delete;
    ~OpenedDirectory() {
        if (!lent) kal::fs::close(dir);
    }
};
using HeldDirectory = std::shared_ptr<const OpenedDirectory>;

// The last used of some that are open, by their nodes.
template <class Held>
class Recent {
public:
    Held find(std::uint64_t id) {
        const auto at = by_node_.find(id);
        if (at == by_node_.end()) return {};
        order_.splice(order_.begin(), order_, at->second);
        return at->second->second;
    }
    void keep(std::uint64_t id, Held held, std::size_t most) {
        forget(id);
        if (most == 0) return;
        order_.emplace_front(id, std::move(held));
        by_node_[id] = order_.begin();
        while (order_.size() > most) {
            by_node_.erase(order_.back().first);
            order_.pop_back();
        }
    }
    void forget(std::uint64_t id) {
        const auto at = by_node_.find(id);
        if (at == by_node_.end()) return;
        order_.erase(at->second);
        by_node_.erase(at);
    }
    void clear() { order_.clear(), by_node_.clear(); }
    std::size_t size() const { return order_.size(); }

private:
    std::list<std::pair<std::uint64_t, Held>>                            order_;
    std::unordered_map<std::uint64_t, typename decltype(order_)::iterator> by_node_;
};

struct Listed {
    std::string   name;
    std::uint64_t ino;
    std::uint32_t type;
};

// What was made, or said since, to be for its owner alone. No volume is asked for that through openkal, and programs that keep keys or
// data look whether it is so: it is told back to them for as long as the directory is served.
class Private {
public:
    void said(const kal_node_info& info, std::uint32_t mode) {
        const auto one = identity_of(info);
        if (one == Identity{}) return;
        const std::lock_guard guard {lock_};
        if ((mode & 077) != 0) all_.erase(one);
        else if (all_.size() < kPrivate) all_.insert(one);
    }
    bool is(const kal_node_info& info) const {
        const std::lock_guard guard {lock_};
        return !all_.empty() && all_.contains(identity_of(info));
    }

private:
    static constexpr std::size_t kPrivate = 1 << 16;
    mutable std::mutex lock_;
    std::set<Identity> all_;
};

struct Handle {
    std::uint64_t       node { 0 };
    bool                writable { false };
    bool                directory { false };
    std::vector<Listed> listing {};    // taken when reading begins
};

}  // namespace

struct Server::State {
    kal_dir       root {};
    HeldDirectory top;
    Options       options;

    // Names are made, moved and removed by one request at a time, and not while one is being walked.
    std::shared_mutex names;
    mutable std::mutex table;    // the five below
    std::unordered_map<std::uint64_t, Node>                       nodes;
    std::map<std::pair<std::uint64_t, std::string>, std::uint64_t> children;
    std::unordered_map<std::uint64_t, Handle>                     handles;
    Recent<Held>                                                  open_files;
    Recent<HeldDirectory>                                         open_directories;
    Private       owners;
    std::uint64_t next_node { kRoot + 1 };
    std::uint64_t next_handle { 1 };
    std::size_t   pinned { 0 };
    // Of an unchanging directory, where the client offered it: files, and directories, are read by node.
    std::atomic<bool> without_open { false };
    std::atomic<bool> without_opendir { false };
    using Names = std::shared_ptr<const std::vector<Listed>>;
    std::list<std::pair<std::uint64_t, Names>> listings;    // under `table`, the last used first
    // Of a server of several directories: what its top holds, and when that last changed. Changed only while `names`
    // and `table` are both held.
    bool                                              several { false };
    std::map<std::string, HeldDirectory, std::less<>> shares;
    std::uint64_t                                     shares_changed { 0 };

    // The top of several directories is no directory of any volume.
    bool made_up(std::uint64_t id) const { return several && id == kRoot; }

    // The node at the top that a node is under, or the node itself; `kRoot` for the root. Under `table`.
    std::uint64_t top_of(std::uint64_t id) const {
        for (std::size_t steps = 0; id != kRoot && steps <= 4096; ++steps) {
            const auto node = nodes.find(id);
            if (node == nodes.end()) return kRoot;
            if (node->second.parent == kRoot) return id;
            id = node->second.parent;
        }
        return kRoot;
    }

    // The directory given that a node is under: of its volume is asked what it can.
    kal_dir volume_of(std::uint64_t id) {
        if (!several) return root;
        const std::lock_guard guard {table};
        const auto node = nodes.find(top_of(id));
        const auto share = node == nodes.end() ? shares.begin() : shares.find(node->second.name);
        return share == shares.end() ? kal_dir{} : share->second->dir;
    }

    bool apart(std::uint64_t a, std::uint64_t b) {
        const std::lock_guard guard {table};
        return several && top_of(a) != top_of(b);
    }

    bool add(std::string_view name, kal_dir directory) {
        const bool one_part = !name.empty() && name != "." && name != ".." && name.size() <= kNameLimit
                           && name.find('/') == name.npos && name.find('\\') == name.npos && name.find('\0') == name.npos;
        if (!several || !one_part) return false;
        kal_node_info info = kal::fs::info_for_caller();
        const bool known = kal_fs_info(directory, ".", 1, 0, kal::fs::field::identity, &info) == kal_ok;
        const std::unique_lock walking {names};
        const std::lock_guard guard {table};
        const bool added = shares.emplace(std::string{name}, std::make_shared<const OpenedDirectory>(
                                              directory, known ? identity_of(info) : Identity{}, true)).second;
        if (added) shares_changed = now();
        return added;
    }

    bool remove(std::string_view name) {
        const std::unique_lock walking {names};    // nothing is on its way through a directory meanwhile
        const std::lock_guard guard {table};
        const auto share = shares.find(name);
        if (share == shares.end()) return false;
        shares.erase(share);
        shares_changed = now();
        const auto known = children.find({kRoot, std::string{name}});
        if (known == children.end()) return true;
        const auto top_node = known->second;
        std::set<std::uint64_t> under;
        for (const auto& [id, _] : nodes)
            if (top_of(id) == top_node) under.insert(id);
        for (const auto id : under) {
            auto& node = nodes.at(id);
            node.gone = true;
            if (node.pinned) node.pinned.reset(), --pinned;
            open_files.forget(id), open_directories.forget(id);
            const auto named_ = children.find({node.parent, node.name});
            if (named_ != children.end() && named_->second == id) children.erase(named_);
        }
        listings.remove_if([&](const auto& held) { return under.contains(held.first); });
        for (auto& [_, open] : handles)
            if (under.contains(open.node)) open.listing.clear();
        return true;
    }

    static std::uint64_t now() {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                              std::chrono::system_clock::now().time_since_epoch()).count());
    }

    void reset() {
        const std::lock_guard guard {table};
        nodes.clear(), children.clear(), handles.clear(), open_files.clear(), open_directories.clear(), listings.clear();
        nodes.emplace(kRoot, Node{0, "", 1});
        pinned = 0;
        without_open = without_opendir = false;
    }

    bool writable_allowed() const { return !options.unchanging && !options.read_only; }

    // --- names ------------------------------------------------------------------------------------

    // The names on the way to a node, from its own up, and their nodes. Nothing for one that is not there.
    std::optional<std::vector<std::pair<std::uint64_t, std::string>>> way_to(std::uint64_t id) {
        std::vector<std::pair<std::uint64_t, std::string>> out;
        const std::lock_guard guard {table};
        while (id != kRoot) {
            const auto node = nodes.find(id);
            if (node == nodes.end() || node->second.gone || out.size() > 4096) return std::nullopt;
            out.emplace_back(id, node->second.name);
            id = node->second.parent;
        }
        return out;
    }

    HeldDirectory kept_open(std::uint64_t id) {
        const std::lock_guard guard {table};
        return open_directories.find(id);
    }

    // The directory a node is, from the one above it: the one that has its name there, whoever put what there
    // meanwhile. One that is kept open is taken where it still has the name; of an unchanging tree it has.
    std::pair<int, HeldDirectory> directory_of(std::uint64_t id) {
        const auto way = way_to(id);
        if (!way) return {e_noent, {}};
        auto here = top;
        auto left = way->size();
        if (several) {
            // The last step of the way is a directory that was added: it is walked from.
            if (way->empty()) return {e_perm, {}};
            const std::lock_guard guard {table};
            const auto share = shares.find(way->back().second);
            if (share == shares.end()) return {e_noent, {}};
            here = share->second, --left;
        }
        for (std::size_t i = 0; options.unchanging && i < left; ++i)
            if (auto kept = kept_open((*way)[i].first)) {
                here = std::move(kept), left = i;
                break;
            }
        for (const auto& [node, name] : std::views::reverse(*way | std::views::take(left))) {
            kal_node_info info;
            const int e = look(here->dir, name, info);
            if (e != kal_ok) return {errno_of(e), {}};
            if (info.kind != kal_node_directory) return {info.kind == kal_node_link ? e_loop : e_notdir, {}};
            const auto identity = identity_of(info);
            if (auto kept = kept_open(node); kept && identity != Identity{} && kept->identity == identity) {
                here = std::move(kept);
                continue;
            }
            kal_dir opened {};
            if (const int wrong = names::open_directory(here->dir, name, &opened)) return {errno_of(wrong), {}};
            info = kal::fs::info_for_caller();
            const bool known = kal_fs_info(opened, ".", 1, 0, kal::fs::field::identity, &info) == kal_ok;
            here = std::make_shared<const OpenedDirectory>(opened, known ? identity_of(info) : Identity{}, false);
            const std::lock_guard guard {table};
            if (nodes.contains(node)) open_directories.keep(node, here, options.open_files / 4);
        }
        return {0, here};
    }

    struct Found {
        int           error { 0 };
        HeldDirectory in {};
        std::string   name {};
        kal_node_info info {};
    };

    // A node and what it is now, by the name it has in the directory it is in.
    Found node_now(std::uint64_t id) {
        Found out {0, top, "."};
        if (made_up(id)) return {e_perm};
        bool shared = false;    // a directory that was added: it is looked at from itself
        if (several) {
            const std::lock_guard guard {table};
            const auto node = nodes.find(id);
            if (node == nodes.end() || node->second.gone) return {e_noent};
            shared = node->second.parent == kRoot;
        }
        if (shared) {
            std::tie(out.error, out.in) = directory_of(id);
            if (out.error) return out;
        } else if (id != kRoot) {
            std::uint64_t parent = 0;
            {
                const std::lock_guard guard {table};
                const auto node = nodes.find(id);
                if (node == nodes.end() || node->second.gone) return {e_noent};
                parent = node->second.parent, out.name = node->second.name;
            }
            std::tie(out.error, out.in) = directory_of(parent);
            if (out.error) return out;
        }
        if (const int e = look(out.in->dir, out.name, out.info)) out.error = errno_of(e);
        return out;
    }

    // A name in a directory, whether anything has it or not; it is one part of a path.
    Found child(std::uint64_t parent, const std::optional<std::string>& name) {
        if (!name) return {e_inval};
        if (name->size() > kNameLimit) return {e_nametoolong};
        if (name->empty() || *name == "." || *name == ".." || name->find('/') != name->npos) return {e_inval};
        if (made_up(parent)) return {e_perm};    // what is at the top is the caller's to say
        auto [error, in] = directory_of(parent);
        if (error) return {error == e_loop ? e_notdir : error};
        if ((error = leads_elsewhere(*in, *name)) != 0) return {error};
        return {0, std::move(in), *name};
    }

    // A volume may take a backslash for a separator besides `/`, and a name with one in it is then a path,
    // walked through whatever stands at its first part, a link included. Such a name is taken when the
    // directory lists it whole, which a volume that reads it as a path never does, or when nothing is there
    // to walk through.
    int leads_elsewhere(const OpenedDirectory& in, std::string_view name) {
        const auto cut = name.find('\\');
        if (cut == name.npos) return 0;
        std::vector<Listed> listed;
        if (const int error = names_in(in.dir, listed)) return error;
        if (std::ranges::contains(listed, name, &Listed::name)) return 0;
        const auto first = name.substr(0, cut);
        if (first.empty() || first == "." || first == "..") return e_inval;
        kal_node_info info;
        return look(in.dir, first, info) == kal_err_not_found ? 0 : e_inval;
    }

    // --- what is said of a node -------------------------------------------------------------------

    Attr attr_of(const kal_node_info& info, std::uint64_t id) const {
        Attr out {};
        out.ino = (info.present & kal::fs::field::identity) ? info.identity[1] : id;
        out.size = (info.present & kal::fs::field::size) && info.kind != kal_node_directory ? info.size : 0;
        out.blocks = (out.size + 511) / 512;
        const auto ns = (info.present & kal::fs::field::modified) ? info.modified_ns : 0;
        out.atime = out.mtime = out.ctime = ns / 1'000'000'000;
        out.atimensec = out.mtimensec = out.ctimensec = static_cast<std::uint32_t>(ns % 1'000'000'000);
        // A volume that says nothing of a right to execute has none to refuse: its own system starts any file.
        const bool run = !(info.present & kal::fs::field::executable) || info.executable;
        out.mode = info.kind == kal_node_directory ? 040755u
                 : info.kind == kal_node_link      ? 0120777u
                                                   : (run ? 0100755u : 0100644u);
        if (owners.is(info)) out.mode &= ~077u;
        out.nlink = info.kind == kal_node_directory ? 2 : 1;
        out.uid = options.user, out.gid = options.group, out.blksize = 4096;
        return out;
    }

    // Counts one more lookup of a name and says what it is.
    Reply entry_of(std::uint64_t parent, const std::string& name, const kal_node_info& info) {
        std::uint64_t id = 0;
        {
            const std::lock_guard guard {table};
            const auto above = nodes.find(parent);
            if (above == nodes.end()) return fault(e_noent);    // forgotten while it was asked about
            const auto known = children.find({parent, name});
            if (known != children.end()) {
                // The same name may by now be another file: that is another node.
                const auto& node = nodes.at(known->second);
                if (node.kind == info.kind && node.identity == identity_of(info)) id = known->second;
                else nodes.at(known->second).gone = true;
            }
            if (id == 0) {
                id = next_node++;
                children[{parent, name}] = id;
                ++above->second.below;    // a parent stays as long as a child is known
                nodes.emplace(id, Node{parent, name, 0, info.kind, identity_of(info)});
            }
            ++nodes.at(id).lookups;
        }
        // What is at the top of several directories may go at any time: it is asked about again.
        const std::uint64_t valid = options.unchanging && !made_up(parent) ? kForGood : 0;
        const std::uint64_t named = valid == 0 && info.kind == kal_node_directory && !made_up(parent) ? kAWhile : valid;
        return with(EntryOut{id, 0, named, valid, 0, 0, attr_of(info, id)});
    }

    // --- forgetting ---------------------------------------------------------------------------------

    // Removes a node nobody refers to any more, and then its parents that were kept for it.
    void drop_if_unused(std::uint64_t id) {
        while (id != kRoot) {
            const auto at = nodes.find(id);
            if (at == nodes.end() || at->second.lookups != 0 || at->second.below != 0 || at->second.opens != 0) return;
            const auto parent = at->second.parent;
            const auto known = children.find({parent, at->second.name});
            if (known != children.end() && known->second == id) children.erase(known);
            open_files.forget(id), open_directories.forget(id);
            listings.remove_if([id](const auto& held) { return held.first == id; });
            nodes.erase(at);
            const auto above = nodes.find(parent);
            if (above == nodes.end()) return;
            --above->second.below;
            id = parent;
        }
    }

    void forget_node(std::uint64_t id, std::uint64_t lookups) {
        const std::lock_guard guard {table};
        const auto at = nodes.find(id);
        if (at == nodes.end() || id == kRoot) return;
        at->second.lookups -= std::min(lookups, at->second.lookups);
        drop_if_unused(id);
    }

    // --- open files ---------------------------------------------------------------------------------

    // The open file of a node: the one kept for it, or one opened now.
    std::pair<int, Held> file_of(std::uint64_t id, bool writing) {
        {
            const std::lock_guard guard {table};
            const auto node = nodes.find(id);
            if (node == nodes.end()) return {e_noent, {}};
            if (node->second.pinned && (!writing || node->second.pinned->writable)) return {0, node->second.pinned};
            if (auto held = open_files.find(id); held && (!writing || held->writable)) return {0, held};
        }
        const auto now = node_now(id);
        if (now.error) return {now.error, {}};
        if (now.info.kind != kal_node_file)
            return {now.info.kind == kal_node_directory ? e_isdir : now.info.kind == kal_node_link ? e_loop : e_perm, {}};
        auto flags = kal::fs::open::read;
        if (writing) flags = flags | kal::fs::open::write;
        kal_file file {};
        const int e = options.unchanging ? kal::fs::open_file(now.in->dir, now.name.data(), now.name.size(), flags, &file)
                                         : names::open_file(now.in->dir, now.name, flags, &file);
        if (e != kal_ok) return {errno_of(e), {}};
        auto held = std::make_shared<Opened>(file, writing);
        const std::lock_guard guard {table};
        open_files.keep(id, held, options.open_files);
        return {0, held};
    }

    // Before the name of a node goes: what is open on it stays readable through a file kept open.
    int keep_open(std::uint64_t parent, const std::string& name) {
        const auto volume = volume_of(parent);
        std::uint64_t id = 0;
        {
            const std::lock_guard guard {table};
            // Where what is open keeps its name from going, nothing is held over a removal.
            if (!kal::fs::has(volume, kal::fs::remove_open)) {
                open_files.clear(), open_directories.clear();
                return 0;
            }
            const auto known = children.find({parent, name});
            if (known == children.end()) return 0;
            const auto& node = nodes.at(known->second);
            if (node.kind != kal_node_file || node.pinned || node.opens == 0) return 0;
            if (pinned >= kPinned) return e_busy;
            id = known->second;
        }
        auto [error, held] = file_of(id, writable_allowed());
        if (error == e_acces) std::tie(error, held) = file_of(id, false);
        if (error) return error;
        const std::lock_guard guard {table};
        open_files.forget(id);
        const auto node = nodes.find(id);
        if (node == nodes.end() || node->second.opens == 0) return 0;
        node->second.pinned = std::move(held);
        ++pinned;
        return 0;
    }

    void name_went(std::uint64_t parent, const std::string& name) {    // under `table`
        const auto known = children.find({parent, name});
        if (known == children.end()) return;
        const auto id = known->second;
        children.erase(known);
        nodes.at(id).gone = true;
        open_files.forget(id), open_directories.forget(id);
    }

    std::uint64_t new_handle(std::uint64_t id, bool writable, bool directory) {
        const std::lock_guard guard {table};
        if (handles.size() >= kHandles) return 0;
        const auto node = nodes.find(id);
        if (node == nodes.end()) return 0;
        ++node->second.opens;
        const auto handle = next_handle++;
        handles.emplace(handle, Handle{id, writable, directory});
        return handle;
    }

    std::optional<std::pair<std::uint64_t, bool>> handle_of(std::uint64_t handle, bool directory) {
        const std::lock_guard guard {table};
        const auto at = handles.find(handle);
        if (at == handles.end() || at->second.directory != directory) return std::nullopt;
        return std::pair{at->second.node, at->second.writable};
    }

    // --- the requests -------------------------------------------------------------------------------

    Reply do_init(In& in) {
        InitIn asked;
        if (!in.take(asked)) return fault(e_inval);
        if (asked.major < 7) return fault(e_proto);
        reset();
        InitOut out {};
        out.major = 7, out.minor = 31;
        if (asked.major > 7) return with(out);    // asked again, in this version
        out.minor = std::min(asked.minor, 31u);
        without_open    = options.unchanging && (asked.flags & kNoOpenSupport) != 0;
        // A client that opens no directory keeps every listing, the top's of several too, which changes.
        without_opendir = options.unchanging && !several && (asked.flags & kNoOpendirSupport) != 0;
        out.readahead = asked.readahead;
        out.flags = asked.flags
                  & (kAsyncRead | kBigWrites | kParallelDirectories | kMaxPages
                     | (options.unchanging ? kCacheLinks : kAutoInvalidate));
        out.background = 16, out.congestion = 12;
        out.largest_write = options.largest_write;
        out.time_gran = 1;
        out.pages = static_cast<std::uint16_t>((options.largest_write + 4095) / 4096);
        auto reply = with(out);
        if (out.minor < 23) reply.body.resize(24);
        return reply;
    }

    Reply do_lookup(const InHeader& header, In& in) {
        const std::shared_lock guard {names};
        const auto name = in.text(4096);
        if (made_up(header.node)) return lookup_share(name);
        const auto at = child(header.node, name);
        if (at.error) return fault(at.error);
        kal_node_info info;
        const int e = look(at.in->dir, at.name, info);
        // Not there, for good: kept like any other answer about an unchanging directory.
        if (e == kal_err_not_found && options.unchanging) return with(EntryOut{0, 0, kForGood, 0, 0, 0, {}});
        if (e) return fault(errno_of(e));
        if (info.kind == kal_node_other) return fault(e_perm);
        return entry_of(header.node, *name, info);
    }

    Reply lookup_share(const std::optional<std::string>& name) {    // under `names`
        if (!name) return fault(e_inval);
        HeldDirectory share;
        {
            const std::lock_guard held {table};
            if (const auto at = shares.find(*name); at != shares.end()) share = at->second;
        }
        // Said of no name that it is absent for good: it may be added.
        if (!share) return fault(e_noent);
        kal_node_info info;
        if (const int e = look(share->dir, ".", info)) return fault(errno_of(e));
        return entry_of(kRoot, *name, info);
    }

    // The top of several directories: read and entered, and nothing is made there.
    Attr top_attr() {
        kal_node_info info = kal::fs::info_for_caller();
        info.kind = kal_node_directory;
        info.present = kal::fs::field::modified;
        {
            const std::lock_guard held {table};
            info.modified_ns = shares_changed;
        }
        auto out = attr_of(info, kRoot);
        out.mode = 040555u;
        return out;
    }

    Reply do_getattr(const InHeader& header, In& in) {
        GetattrIn asked {};
        in.take(asked);
        const std::shared_lock guard {names};
        if (made_up(header.node)) return with(AttrOut{0, 0, 0, top_attr()});
        kal_node_info info = kal::fs::info_for_caller();
        const auto handle = (asked.flags & 1) ? handle_of(asked.handle, false) : std::nullopt;
        bool removed = false;    // and still open: asked of the file that is held
        {
            const std::lock_guard held {table};
            const auto node = nodes.find(header.node);
            removed = node != nodes.end() && node->second.pinned != nullptr;
        }
        if (removed || (handle && handle->first == header.node)) {
            const auto [error, file] = file_of(header.node, false);
            if (error) return fault(error);
            if (const int e = kal_fs_file_info(file->file, kal::fs::field::all, &info)) return fault(errno_of(e));
        } else {
            const auto now = node_now(header.node);
            if (now.error) return fault(now.error);
            info = now.info;
            // Something of another kind has the name by now: the client is to ask for the name again.
            const std::lock_guard held {table};
            if (const auto node = nodes.find(header.node); header.node != kRoot && node != nodes.end() && node->second.kind != info.kind) return fault(e_stale);
        }
        bool shared = false;
        if (several) {
            const std::lock_guard held {table};
            const auto node = nodes.find(header.node);
            shared = node != nodes.end() && node->second.parent == kRoot;
        }
        const std::uint64_t valid = options.unchanging && !shared ? kForGood : 0;
        return with(AttrOut{valid, 0, 0, attr_of(info, header.node)});
    }

    Reply do_setattr(const InHeader& header, In& in) {
        SetattrIn asked;
        if (!in.take(asked)) return fault(e_inval);
        if (!writable_allowed()) return fault(e_rofs);
        const std::shared_lock guard {names};
        if (made_up(header.node)) return fault(e_perm);
        if (((asked.valid & kSetUid) && asked.uid != options.user) || ((asked.valid & kSetGid) && asked.gid != options.group))
            return fault(e_perm);
        if (asked.valid & kSetSize) {
            const auto [error, file] = file_of(header.node, true);
            if (error) return fault(error);
            if (const int e = kal_fs_truncate(file->file, asked.size)) return fault(errno_of(e));
        }
        const auto now = node_now(header.node);
        if (now.error && !(asked.valid & kSetHandle)) return fault(now.error);
        const bool is_link = !now.error && now.info.kind == kal_node_link;
        if ((asked.valid & kSetMode) && !now.error && now.info.kind == kal_node_file && kal::fs::has(now.in->dir, kal::fs::executable)) {
            const int run = (asked.mode & 0111) ? 1 : 0;
            if (const int e = kal_fs_set_executable_at(now.in->dir, now.name.data(), now.name.size(), run)) return fault(errno_of(e));
        }
        if ((asked.valid & kSetMode) && !now.error) owners.said(now.info, asked.mode);
        if ((asked.valid & (kSetMtime | kSetMtimeNow)) && !is_link) {
            const auto ns = (asked.valid & kSetMtimeNow) ? static_cast<std::uint64_t>(std::chrono::duration_cast<
                                std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count())
                                                         : asked.mtime * 1'000'000'000 + asked.mtimensec;
            if (now.error) return fault(now.error);
            if (const int error = set_modified(header.node, now, ns)) return fault(error);
        }
        kal_node_info info = kal::fs::info_for_caller();
        if (now.error) {
            const auto [error, file] = file_of(header.node, false);
            if (error) return fault(error);
            if (const int e = kal_fs_file_info(file->file, kal::fs::field::all, &info)) return fault(errno_of(e));
        } else if (const int e = look(now.in->dir, now.name, info)) {
            return fault(errno_of(e));
        }
        return with(AttrOut{0, 0, 0, attr_of(info, header.node)});
    }

    // A time is given to what is open where that is a way: a name may be a link by now.
    int set_modified(std::uint64_t id, const Found& now, std::uint64_t ns) {
        if (now.info.kind == kal_node_directory) {
            const auto [error, held] = directory_of(id);
            return error ? error : errno_of(kal_fs_set_modified_at(held->dir, ".", 1, ns));
        }
        const auto [error, file] = file_of(id, false);
        if (!error && kal_fs_set_modified(file->file, ns) == kal_ok) return 0;
        return errno_of(kal_fs_set_modified_at(now.in->dir, now.name.data(), now.name.size(), ns));
    }

    Reply do_readlink(const InHeader& header) {
        const std::shared_lock guard {names};
        const auto now = node_now(header.node);
        if (now.error) return fault(now.error);
        if (now.info.kind != kal_node_link) return fault(e_inval);
        Reply out;
        out.body.resize(4096);
        const auto n = kal_fs_link_read(now.in->dir, now.name.data(), now.name.size(), out.body.data(), out.body.size());
        if (n < 0) return fault(errno_of(static_cast<int>(-n)));
        if (static_cast<std::size_t>(n) > out.body.size()) return fault(e_nametoolong);
        out.body.resize(static_cast<std::size_t>(n));
        return out;
    }

    Reply do_open(const InHeader& header, In& in) {
        OpenIn asked;
        if (!in.take(asked)) return fault(e_inval);
        const bool writing = (asked.flags & 3) != 0;
        if (writing && !writable_allowed()) return fault(e_rofs);
        // Taken for success and not asked again: reading then says the node alone.
        if (without_open) return fault(e_nosys);
        const std::shared_lock guard {names};
        const auto [error, file] = file_of(header.node, writing);
        if (error) return fault(error);
        const auto handle = new_handle(header.node, writing, false);
        if (handle == 0) return fault(e_nfile);
        return with(OpenOut{handle, options.unchanging ? kKeepCache : 0, 0});
    }

    // Makes a name that is not there: a file, a directory or a link. `mode`: whom a new one is for.
    Reply made(const InHeader& header, const std::optional<std::string>& name, std::optional<std::uint32_t> mode,
               const std::function<int(kal_dir in, const std::string& name)>& make) {
        if (!writable_allowed()) return fault(e_rofs);
        const auto at = child(header.node, name);
        if (at.error) return fault(at.error);
        if (const int e = make(at.in->dir, at.name)) return fault(errno_of(e));
        kal_node_info info;
        if (const int e = look(at.in->dir, at.name, info)) return fault(errno_of(e));
        if (mode) owners.said(info, *mode);
        return entry_of(header.node, *name, info);
    }

    int create_file(kal_dir in, const std::string& name, std::uint32_t mode, bool exclusive) {
        kal_node_info info;
        const int there = look(in, name, info);
        if (there != kal_ok && there != kal_err_not_found) return there;
        // A link of that name is none to write through.
        if (there == kal_ok && info.kind != kal_node_file) return kal_err_exists;
        auto flags = kal::fs::open::write | kal::fs::open::create;
        if (exclusive) flags = flags | kal::fs::open::exclusive;
        kal_file file {};
        if (const int e = names::open_file(in, name, flags, &file)) return e;
        kal::fs::close(file);
        if (there != kal_ok && (mode & 0111) && kal::fs::has(in, kal::fs::executable))
            return kal_fs_set_executable_at(in, name.data(), name.size(), 1);
        return kal_ok;
    }

    Reply do_create(const InHeader& header, In& in) {
        CreateIn asked;
        if (!in.take(asked)) return fault(e_inval);
        const std::unique_lock guard {names};
        const auto name = in.text(kNameLimit + 1);
        auto reply = made(header, name, asked.mode, [&](kal_dir in, const std::string& one) {
            return create_file(in, one, asked.mode, (asked.flags & 0200) != 0);    // O_EXCL
        });
        if (reply.error) return reply;
        EntryOut entry;
        std::memcpy(&entry, reply.body.data(), sizeof entry);
        const bool writing = (asked.flags & 3) != 0;
        const auto [error, file] = file_of(entry.node, writing);
        const auto handle = error ? 0 : new_handle(entry.node, writing, false);
        if (handle == 0) {
            forget_node(entry.node, 1);
            return fault(error ? error : e_nfile);
        }
        return with(CreateOut{entry, {handle, 0, 0}});
    }

    Reply do_make(const InHeader& header, In& in) {
        const std::unique_lock guard {names};
        if (header.opcode == Op::mkdir) {
            MkdirIn asked;
            if (!in.take(asked)) return fault(e_inval);
            return made(header, in.text(kNameLimit + 1), asked.mode,
                        [](kal_dir to, const std::string& name) { return kal_fs_mkdir(to, name.data(), name.size()); });
        }
        if (header.opcode == Op::mknod) {
            MknodIn asked;
            if (!in.take(asked)) return fault(e_inval);
            if ((asked.mode & 0170000) != 0100000 && (asked.mode & 0170000) != 0) return fault(e_perm);
            return made(header, in.text(kNameLimit + 1), asked.mode,
                        [&](kal_dir to, const std::string& name) { return create_file(to, name, asked.mode, true); });
        }
        const auto name = in.text(kNameLimit + 1);
        const auto target = in.text(4096);
        if (!target || target->empty()) return fault(e_inval);
        if (!kal::fs::has(volume_of(header.node), kal::fs::make_links)) return fault(e_perm);
        return made(header, name, std::nullopt, [&](kal_dir to, const std::string& one) {
            return kal_fs_link_create(to, one.data(), one.size(), target->data(), target->size(), 0);
        });
    }

    Reply do_link(const InHeader& header, In& in) {
        LinkIn asked;
        if (!in.take(asked)) return fault(e_inval);
        const std::unique_lock guard {names};
        const auto name = in.text(kNameLimit + 1);
        if (apart(asked.node, header.node)) return fault(e_xdev);
        const auto from = node_now(asked.node);
        if (from.error) return fault(from.error);
        if (!kal::fs::has(volume_of(header.node), kal::fs::hard_links)) return fault(e_perm);
        return made(header, name, std::nullopt, [&](kal_dir to, const std::string& one) {
            return kal_fs_hard_link(from.in->dir, from.name.data(), from.name.size(), to, one.data(), one.size());
        });
    }

    Reply do_remove(const InHeader& header, In& in) {
        if (!writable_allowed()) return fault(e_rofs);
        const std::unique_lock guard {names};
        const auto name = in.text(kNameLimit + 1);
        const auto at = child(header.node, name);
        if (at.error) return fault(at.error);
        kal_node_info info;
        if (const int e = look(at.in->dir, at.name, info)) return fault(errno_of(e));
        const bool directory = info.kind == kal_node_directory;
        if (header.opcode == Op::rmdir && !directory) return fault(e_notdir);
        if (header.opcode == Op::unlink && directory) return fault(e_isdir);
        if (const int error = keep_open(header.node, *name)) return fault(error);
        if (const int e = kal_fs_remove(at.in->dir, at.name.data(), at.name.size())) return fault(errno_of(e));
        const std::lock_guard held {table};
        name_went(header.node, *name);
        return {};
    }

    Reply do_rename(const InHeader& header, In& in) {
        Rename2In asked {};
        if (header.opcode == Op::rename2) {
            if (!in.take(asked)) return fault(e_inval);
        } else {
            RenameIn plain;
            if (!in.take(plain)) return fault(e_inval);
            asked.directory = plain.directory;
        }
        if (!writable_allowed()) return fault(e_rofs);
        if (asked.flags & ~1u) return fault(e_inval);    // only "do not replace"
        const std::unique_lock guard {names};
        const auto a = in.text(kNameLimit + 1);
        const auto b = in.text(kNameLimit + 1);
        const auto from = child(header.node, a), to = child(asked.directory, b);
        if (from.error) return fault(from.error);
        if (to.error) return fault(to.error);
        if (apart(header.node, asked.directory)) return fault(e_xdev);
        kal_node_info info;
        if (const int e = look(from.in->dir, from.name, info)) return fault(errno_of(e));
        kal_node_info other;
        const bool taken = look(to.in->dir, to.name, other) == kal_ok;
        // This server's own requests that make names wait: the look holds unless somebody else writes here too.
        if (taken && (asked.flags & 1)) return fault(e_exist);
        if (header.node == asked.directory && *a == *b) return {};
        if (const int error = keep_open(asked.directory, *b)) return fault(error);
        const auto move = [&] { return kal_fs_rename(from.in->dir, from.name.data(), from.name.size(), to.in->dir, to.name.data(), to.name.size()); };
        int e = move();
        if (e != kal_ok && info.kind == kal_node_directory) {
            // Some systems keep the name of a directory while anything beneath it is open. What is kept for later is opened again
            // where it lies then.
            {
                const std::lock_guard held {table};
                open_files.clear(), open_directories.clear();
            }
            e = move();
        }
        if (e != kal_ok) return fault(errno_of(e));
        const std::lock_guard held {table};
        name_went(asked.directory, *b);
        const auto known = children.find({header.node, *a});
        const auto above = nodes.find(asked.directory);
        if (known != children.end() && above != nodes.end()) {
            const auto id = known->second;
            children.erase(known);
            auto& node = nodes.at(id);
            const auto old_parent = node.parent;
            node.parent = asked.directory, node.name = *b;
            children[{asked.directory, *b}] = id;
            ++above->second.below;
            --nodes.at(old_parent).below;
            drop_if_unused(old_parent);
        }
        return {};
    }

    Reply do_read(const InHeader& header, In& in, const Out& out) {
        ReadIn asked;
        if (!in.take(asked)) return fault(e_inval);
        if (!without_open) {
            const auto handle = handle_of(asked.handle, false);
            if (!handle || handle->first != header.node) return fault(e_badf);
        }
        std::pair<int, Held> file;
        {
            const std::shared_lock guard {names};
            file = file_of(header.node, false);
        }
        if (file.first) return fault(file.first);
        const std::size_t room = out.room() - sizeof(OutHeader);
        const std::size_t wanted = std::min<std::size_t>(asked.size, room);
        std::size_t done = 0;
        while (done < wanted) {
            const auto to = out.at(sizeof(OutHeader) + done, wanted - done);
            const auto n = kal_fs_read_at(file.second->file, to.data(), to.size(), asked.offset + done);
            if (n < 0) return fault(errno_of(static_cast<int>(-n)));
            if (n == 0) break;
            done += static_cast<std::size_t>(n);
        }
        Reply reply;
        reply.placed = done;
        return reply;
    }

    Reply do_write(const InHeader& header, In& in) {
        WriteIn asked;
        if (!in.take(asked)) return fault(e_inval);
        // With no handle to have been refused one, this is where writing is.
        if (!writable_allowed()) return fault(e_rofs);
        if (asked.size > in.left() || asked.size > options.largest_write) return fault(e_inval);
        const auto handle = handle_of(asked.handle, false);
        if (!handle || handle->first != header.node || !handle->second) return fault(e_badf);
        std::pair<int, Held> file;
        {
            const std::shared_lock guard {names};
            file = file_of(header.node, true);
        }
        if (file.first) return fault(file.first);
        std::uint32_t done = 0;
        while (done < asked.size) {
            const auto piece = in.next(asked.size - done);
            const auto n = kal_fs_write_at(file.second->file, piece.data(), piece.size(), asked.offset + done);
            if (n < 0) return fault(errno_of(static_cast<int>(-n)));
            done += static_cast<std::uint32_t>(n);
            if (static_cast<std::size_t>(n) != piece.size()) break;
        }
        return with(WriteOut{done, 0});
    }

    Reply do_release(In& in) {
        ReleaseIn asked;
        if (!in.take(asked)) return fault(e_inval);
        const std::lock_guard guard {table};
        const auto at = handles.find(asked.handle);
        if (at == handles.end()) return fault(e_badf);
        const auto id = at->second.node;
        handles.erase(at);
        const auto node = nodes.find(id);
        if (node == nodes.end()) return {};
        if (--node->second.opens == 0 && node->second.pinned) {
            node->second.pinned.reset();
            --pinned;
        }
        drop_if_unused(id);
        return {};
    }

    Reply do_fsync(In& in) {
        FsyncIn asked;
        if (!in.take(asked)) return fault(e_inval);
        if (without_open) return {};    // only ever read
        const auto handle = handle_of(asked.handle, false);
        if (!handle) return fault(e_badf);
        if (!handle->second) return {};
        std::pair<int, Held> file;
        {
            const std::shared_lock guard {names};
            file = file_of(handle->first, true);
        }
        if (file.first) return fault(file.first);
        if (const int e = kal_stream_flush(kal::fs::stream_of(file.second->file))) return fault(errno_of(e));
        return {};
    }

    Reply do_opendir(const InHeader& header) {
        if (without_opendir) return fault(e_nosys);
        const std::shared_lock guard {names};
        if (!made_up(header.node)) {
            const auto now = node_now(header.node);
            if (now.error) return fault(now.error);
            if (now.info.kind != kal_node_directory) return fault(e_notdir);
        }
        const auto handle = new_handle(header.node, false, true);
        if (handle == 0) return fault(e_nfile);
        const bool keep = options.unchanging && !made_up(header.node);
        return with(OpenOut{handle, keep ? kCacheDirectory | kKeepCache : 0, 0});
    }

    int listing_of(std::uint64_t id, std::vector<Listed>& out) {
        if (made_up(id)) {
            out = {{".", id, 4}, {"..", id, 4}};
            const std::lock_guard guard {table};
            for (const auto& [name, share] : shares)
                out.push_back({name, share->identity == Identity{} ? ~std::uint64_t{0} : share->identity[1], 4});
            return 0;
        }
        const auto [error, held] = directory_of(id);
        if (error) return error == e_loop ? e_notdir : error;
        out = {{".", id, 4}, {"..", id, 4}};
        return names_in(held->dir, out);
    }

    // The names of a directory that is open, after what is in `out`.
    static int names_in(kal_dir dir, std::vector<Listed>& out) {
        kal_uintptr iter = 0;
        int error = kal_fs_list_begin(dir, &iter);
        std::array<char, 4096> name;
        while (error == kal_ok && iter != 0) {
            kal_uintptr length = 0;
            auto info = kal::fs::info_for_caller();
            error = kal_fs_list_next_info(dir, &iter, name.data(), name.size(), &length, kal::fs::field::identity, &info);
            if (error != kal_ok || length == 0 || length > kNameLimit) continue;
            const std::string_view text {name.data(), length};
            if (text == "." || text == "..") continue;
            const std::uint32_t type = info.kind == kal_node_directory ? 4
                                     : info.kind == kal_node_file      ? 8
                                     : info.kind == kal_node_link      ? 10
                                                                       : 0;
            const auto ino = (info.present & kal::fs::field::identity) ? info.identity[1] : ~std::uint64_t{0};
            if (type != 0) out.push_back({std::string{text}, ino, type});
        }
        return error == kal_ok ? 0 : errno_of(error);
    }

    // What a listing says from `offset` on, as much of it as there is room for.
    static Reply entries(const std::vector<Listed>& listing, std::uint64_t offset, std::size_t room) {
        Reply reply;
        for (auto i = offset; i < listing.size(); ++i) {
            const auto& entry = listing[i];
            const Dirent dirent {entry.ino, i + 1, static_cast<std::uint32_t>(entry.name.size()), entry.type};
            const auto whole = (sizeof dirent + entry.name.size() + 7) / 8 * 8;
            if (reply.body.size() + whole > room) break;
            const auto end = reply.body.size() + whole;
            reply.body.append(reinterpret_cast<const char*>(&dirent), sizeof dirent);
            reply.body += entry.name;
            reply.body.resize(end, '\0');
        }
        return reply;
    }

    // The listing of a directory that never changes, in an order that is the same each time it is taken: an
    // offset into it stays good when the one kept was let go.
    std::pair<int, Names> listing_by_node(std::uint64_t id) {
        {
            const std::lock_guard held {table};
            const auto at = std::ranges::find(listings, id, &std::pair<std::uint64_t, Names>::first);
            if (at != listings.end()) {
                listings.splice(listings.begin(), listings, at);
                return {0, listings.front().second};
            }
        }
        std::vector<Listed> listed;
        if (const int error = listing_of(id, listed)) return {error, {}};
        std::ranges::sort(listed.begin() + 2, listed.end(), {}, &Listed::name);    // after `.` and `..`
        auto names_ = std::make_shared<const std::vector<Listed>>(std::move(listed));
        const std::lock_guard held {table};
        listings.emplace_front(id, names_);
        while (listings.size() > kListings) listings.pop_back();
        return {0, names_};
    }

    Reply do_readdir(const InHeader& header, In& in, const Out& out) {
        ReadIn asked;
        if (!in.take(asked)) return fault(e_inval);
        const std::size_t room = std::min<std::size_t>(asked.size, out.room() - sizeof(OutHeader));
        const std::shared_lock guard {names};
        if (without_opendir) {
            const auto [error, listing] = listing_by_node(header.node);
            if (error) return fault(error);
            return entries(*listing, asked.offset, room);
        }
        const auto handle = handle_of(asked.handle, true);
        if (!handle || handle->first != header.node) return fault(e_badf);
        bool begin = asked.offset == 0;
        {
            const std::lock_guard held {table};
            const auto at = handles.find(asked.handle);
            if (at == handles.end()) return fault(e_badf);
            begin = begin || at->second.listing.empty();
        }
        if (begin) {
            std::vector<Listed> listing;
            if (const int error = listing_of(header.node, listing)) return fault(error);
            const std::lock_guard held {table};
            const auto at = handles.find(asked.handle);
            if (at == handles.end()) return fault(e_badf);
            at->second.listing = std::move(listing);
        }
        const std::lock_guard held {table};
        const auto at = handles.find(asked.handle);
        if (at == handles.end()) return fault(e_badf);
        return entries(at->second.listing, asked.offset, room);
    }

    Reply do_statfs(const InHeader& header) {
        StatfsOut out {};
        out.bsize = out.frsize = 4096;
        out.namelen = kNameLimit;
        kal_u64 total = 0, available = 0;
        const std::shared_lock guard {names};
        const auto volume = volume_of(header.node);    // at the top, of the first there is
        if ((!several || volume.h != 0) && kal_fs_capacity(volume, &total, &available) == kal_ok) {
            out.blocks = total / 4096;
            out.bfree = out.bavail = available / 4096;
        }
        return with(out);
    }

    Reply handle(const InHeader& header, In& in, const Out& out) {
        switch (header.opcode) {
            case Op::init:       return do_init(in);
            case Op::destroy:    reset(); return {};
            case Op::lookup:     return do_lookup(header, in);
            case Op::getattr:    return do_getattr(header, in);
            case Op::setattr:    return do_setattr(header, in);
            case Op::readlink:   return do_readlink(header);
            case Op::open:       return do_open(header, in);
            case Op::create:     return do_create(header, in);
            case Op::mkdir:
            case Op::mknod:
            case Op::symlink:    return do_make(header, in);
            case Op::link:       return do_link(header, in);
            case Op::unlink:
            case Op::rmdir:      return do_remove(header, in);
            case Op::rename:
            case Op::rename2:    return do_rename(header, in);
            case Op::read:       return do_read(header, in, out);
            case Op::write:      return do_write(header, in);
            case Op::release:
            case Op::releasedir: return do_release(in);
            case Op::fsync:      return do_fsync(in);
            case Op::fsyncdir:   return {};    // nothing is held back here
            // Nor is there anything to do when a handle is closed: told so once, the client asks no more.
            case Op::flush:      return fault(e_nosys);
            case Op::opendir:    return do_opendir(header);
            case Op::readdir:    return do_readdir(header, in, out);
            case Op::statfs:     return do_statfs(header);
            case Op::ioctl:      return fault(e_notty);
            case Op::forget: {
                ForgetIn asked;
                if (in.take(asked)) forget_node(header.node, asked.lookups);
                return {0, {}, 0, true};
            }
            case Op::batch_forget: {
                BatchForgetIn asked;
                ForgetOne one;
                if (in.take(asked))
                    for (std::uint32_t i = 0; i < asked.count && in.take(one); ++i) forget_node(one.node, one.lookups);
                return {0, {}, 0, true};
            }
            case Op::interrupt:  return {0, {}, 0, true};
            // The rest is not done here, which the other side is told once and remembers.
            default:             return fault(e_nosys);
        }
    }
};

Server::Server(kal_dir directory, const Options& options) : state_(std::make_shared<State>()) {
    state_->root    = directory;
    state_->top     = std::make_shared<const OpenedDirectory>(directory, Identity{}, true);
    state_->options = options;
    state_->reset();
}

Server Server::several(const Options& options) {
    Server out;
    out.state_ = std::make_shared<State>();
    out.state_->options = options;
    out.state_->several = true;
    out.state_->reset();
    return out;
}

bool Server::add(std::string_view name, kal_dir directory) { return state_->add(name, directory); }

bool Server::remove(std::string_view name) { return state_->remove(name); }

std::size_t Server::files_open() const {
    const std::lock_guard guard {state_->table};
    return state_->open_files.size() + state_->pinned;
}

std::size_t Server::answer(std::span<const std::span<const std::byte>> request,
                           std::span<const std::span<std::byte>> reply) {
    In in {request};
    const Out out {reply};
    const auto length = in.left();
    InHeader header;
    if (!in.take(header)) return 0;    // without a whole header there is nobody to answer
    // Without room for an answer nothing is done, but forgetting, which has none.
    if (out.room() < sizeof(OutHeader) && header.opcode != Op::forget && header.opcode != Op::batch_forget) return 0;
    Reply said;
    if (header.length != length) said = fault(e_inval);
    else said = state_->handle(header, in, out);
    if (said.none || out.room() < sizeof(OutHeader)) return 0;
    if (said.body.size() > out.room() - sizeof(OutHeader)) said = fault(e_io);
    const auto size = said.error ? sizeof(OutHeader) : sizeof(OutHeader) + said.body.size() + said.placed;
    const OutHeader head {static_cast<std::uint32_t>(size), -said.error, header.unique};
    out.put(0, std::as_bytes(std::span{&head, 1}));
    if (!said.error) out.put(sizeof head, std::as_bytes(std::span{said.body}));
    return size;
}

}  // namespace luban::xfs::serve
