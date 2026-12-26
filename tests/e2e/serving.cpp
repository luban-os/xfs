// luban.xfs.serve: a directory asked about as a FUSE client asks, with the requests as bytes.
import std;
import luban.xfs.serve;
import luban.xfs.test.support;
import mcpplibs.mtest;

using namespace mcpplibs::mtest;
using namespace support;
namespace serve = luban::xfs::serve;

namespace {

// The protocol's numbers, as a client has them.
enum : std::uint32_t {
    kLookup = 1, kForget = 2, kGetattr = 3, kSetattr = 4, kReadlink = 5, kSymlink = 6, kMknod = 8, kMkdir = 9,
    kUnlink = 10, kRmdir = 11, kRename = 12, kLink = 13, kOpen = 14, kRead = 15, kWrite = 16, kStatfs = 17,
    kRelease = 18, kFsync = 20, kFlush = 25, kInit = 26, kOpendir = 27, kReaddir = 28, kReleasedir = 29,
    kCreate = 35, kBatchForget = 42, kRename2 = 45
};
constexpr int kIsDirectory = 21;
constexpr int kStale = 116, kNoEntry = 2, kBadHandle = 9, kExists = 17, kAcrossVolumes = 18, kNotDirectory = 20, kInvalid = 22, kNotEmpty = 39,
              kReadOnly = 30, kNameTooLong = 36, kLoop = 40, kNoSystem = 38, kPermission = 1;
constexpr std::uint64_t kRoot = 1;
// What a client offers in INIT: to go on without a handle for a file, and for a directory.
constexpr std::uint32_t kNoOpen = 1u << 17, kNoOpendir = 1u << 24;

void u32(std::string& to, std::uint32_t value) { to.append(reinterpret_cast<const char*>(&value), 4); }
void u64(std::string& to, std::uint64_t value) { to.append(reinterpret_cast<const char*>(&value), 8); }
std::uint32_t get32(std::string_view from, std::size_t at) {
    std::uint32_t out = 0;
    if (at + 4 <= from.size()) std::ranges::copy(from.substr(at, 4), reinterpret_cast<char*>(&out));
    return out;
}
std::uint64_t get64(std::string_view from, std::size_t at) {
    std::uint64_t out = 0;
    if (at + 8 <= from.size()) std::ranges::copy(from.substr(at, 8), reinterpret_cast<char*>(&out));
    return out;
}
std::string named(std::string_view name) { return std::string{name} + '\0'; }

struct Answer {
    int         error { 0 };
    std::string body;
    bool        none { false };
    bool        broken { false };    // a reply that is not one
};

struct Entry {
    int           error { 0 };
    std::uint64_t node { 0 };
    std::uint64_t size { 0 };
    std::uint32_t mode { 0 };
    std::uint64_t valid { 0 };
};

Entry entry_of(const Answer& answer) {
    return {answer.error, get64(answer.body, 0), get64(answer.body, 48), get32(answer.body, 100), get64(answer.body, 16)};
}

struct Listed {
    std::string   name;
    std::uint32_t type;
};

struct Guest {
    serve::Server& server;
    std::uint64_t  unique { 1 };
    std::size_t    piece { 4096 };    // requests and replies arrive in pieces of this size

    // What is sent and what comes back, in pieces.
    Answer send(std::string request, std::size_t room) {
        std::string reply(room, '\xee');
        std::vector<std::span<const std::byte>> in;
        std::vector<std::span<std::byte>> out;
        const auto bytes = std::as_bytes(std::span{request});
        const auto space = std::as_writable_bytes(std::span{reply});
        for (std::size_t at = 0; at < bytes.size(); at += piece) in.push_back(bytes.subspan(at, std::min(piece, bytes.size() - at)));
        for (std::size_t at = 0; at < space.size(); at += piece) out.push_back(space.subspan(at, std::min(piece, space.size() - at)));
        const auto n = server.answer(in, out);
        if (n == 0) return {0, {}, true};
        Answer answer;
        answer.broken = n < 16 || n > room || get32(reply, 0) != n || get64(reply, 8) != get64(request, 8);
        if (answer.broken) return answer;
        answer.error = -static_cast<std::int32_t>(get32(reply, 4));
        answer.body = reply.substr(16, n - 16);
        return answer;
    }

    Answer ask(std::uint32_t opcode, std::uint64_t node, std::string_view body = {}, std::size_t room = 70000) {
        std::string request;
        u32(request, static_cast<std::uint32_t>(40 + body.size()));
        u32(request, opcode);
        u64(request, unique++);
        u64(request, node);
        request.append(16, '\0');
        request += body;
        return send(std::move(request), room);
    }

    Answer init(std::uint32_t offered = ~0u) {
        std::string body;
        u32(body, 7), u32(body, 36), u32(body, 1 << 17), u32(body, offered);
        return ask(kInit, 0, body);
    }
    Entry lookup(std::uint64_t parent, std::string_view name) { return entry_of(ask(kLookup, parent, named(name))); }
    Answer getattr(std::uint64_t node) { return ask(kGetattr, node, std::string(16, '\0')); }
    void forget(std::uint64_t node, std::uint64_t lookups = 1) {
        std::string body;
        u64(body, lookups);
        ask(kForget, node, body, 0);
    }
    std::pair<int, std::uint64_t> open(std::uint64_t node, std::uint32_t flags = 0) {
        std::string body;
        u32(body, flags), u32(body, 0);
        const auto answer = ask(kOpen, node, body);
        return {answer.error, get64(answer.body, 0)};
    }
    Answer read(std::uint64_t node, std::uint64_t handle, std::uint64_t offset, std::uint32_t size) {
        std::string body;
        u64(body, handle), u64(body, offset), u32(body, size);
        body.append(20, '\0');
        return ask(kRead, node, body, 16 + std::size_t{size});
    }
    Answer write(std::uint64_t node, std::uint64_t handle, std::uint64_t offset, std::string_view bytes) {
        std::string body;
        u64(body, handle), u64(body, offset), u32(body, static_cast<std::uint32_t>(bytes.size()));
        body.append(20, '\0');
        body += bytes;
        return ask(kWrite, node, body);
    }
    int release(std::uint64_t node, std::uint64_t handle, std::uint32_t opcode = kRelease) {
        std::string body;
        u64(body, handle);
        body.append(16, '\0');
        return ask(opcode, node, body).error;
    }
    // The entry and the handle of a file made, or found and opened.
    std::pair<Entry, std::uint64_t> create(std::uint64_t parent, std::string_view name, std::uint32_t flags = 1,
                                           std::uint32_t mode = 0100644) {
        std::string body;
        u32(body, flags), u32(body, mode), u32(body, 0), u32(body, 0);
        body += named(name);
        const auto answer = ask(kCreate, parent, body);
        return {entry_of(answer), get64(answer.body, 128)};
    }
    Entry mkdir(std::uint64_t parent, std::string_view name, std::uint32_t mode = 0755) {
        std::string body;
        u32(body, mode), u32(body, 0);
        return entry_of(ask(kMkdir, parent, body + named(name)));
    }
    int remove(std::uint32_t opcode, std::uint64_t parent, std::string_view name) {
        return ask(opcode, parent, named(name)).error;
    }
    int rename(std::uint64_t from, std::string_view a, std::uint64_t to, std::string_view b, std::uint32_t flags = 0) {
        std::string body;
        u64(body, to), u32(body, flags), u32(body, 0);
        return ask(kRename2, from, body + named(a) + named(b)).error;
    }
    Answer setattr(std::uint64_t node, std::uint32_t valid, std::uint64_t size = 0, std::uint64_t mtime = 0,
                   std::uint32_t mode = 0) {
        std::string body;
        u32(body, valid), u32(body, 0), u64(body, 0), u64(body, size), u64(body, 0), u64(body, 0), u64(body, mtime),
            u64(body, 0), u32(body, 0), u32(body, 0), u32(body, 0), u32(body, mode);
        body.append(16, '\0');
        return ask(kSetattr, node, body);
    }
    // A directory read to its end, a few entries at a time.
    std::vector<Listed> list(std::uint64_t node, std::uint32_t at_once = 4096) {
        std::string opening;
        u64(opening, 0);
        const auto opened = ask(kOpendir, node, opening);
        std::vector<Listed> out;
        const bool without = opened.error == kNoSystem;    // a client takes this for success
        if (opened.error && !without) return out;
        const auto handle = without ? 0 : get64(opened.body, 0);
        for (std::uint64_t offset = 0;;) {
            std::string body;
            u64(body, handle), u64(body, offset), u32(body, at_once);
            body.append(20, '\0');
            const auto answer = ask(kReaddir, node, body);
            if (answer.error || answer.body.empty()) break;
            for (std::size_t at = 0; at + 24 <= answer.body.size();) {
                const auto length = get32(answer.body, at + 16);
                out.push_back({answer.body.substr(at + 24, length), get32(answer.body, at + 20)});
                offset = get64(answer.body, at + 8);
                at += (24 + length + 7) / 8 * 8;
            }
        }
        if (!without) release(node, handle, kReleasedir);
        return out;
    }
    std::string content(std::uint64_t node) {
        const auto [error, handle] = open(node);
        const bool without = error == kNoSystem;    // a client takes this for success
        if (error && !without) return std::format("error {}", error);
        std::string out;
        while (true) {
            const auto answer = read(node, without ? 0 : handle, out.size(), 5000);
            if (answer.error || answer.body.empty()) break;
            out += answer.body;
        }
        if (!without) release(node, handle);
        return out;
    }
};

std::set<std::string> names_of(const std::vector<Listed>& listed) {
    std::set<std::string> out;
    for (const auto& entry : listed) out.insert(entry.name);
    return out;
}

void rename_at(kal_dir base, std::string_view from, std::string_view to) {
    must_ok(kal_fs_rename(base, from.data(), from.size(), base, to.data(), to.size()), "renaming");
}

}  // namespace

UTest Xfs__ADirectoryIsReadAndWrittenThroughRequests{"Xfs.ADirectoryIsReadAndWrittenThroughRequests", tag{"serve"}, clause{"XFS-SERVE"}, [] {
    const auto shared = scratch("shared");
    std::string large(300'000, 'a');
    for (std::size_t i = 0; i < large.size(); ++i) large[i] = static_cast<char>(i * 31 % 251);
    write(shared.get(), "docs/large", large);
    write(shared.get(), "docs/note", "hello");
    serve::Server server {shared.get()};
    // Where the volume has a right to execute, a file without it; else no file is without it: a kernel would start none.
    const bool has   = volume_has(shared.get(), kal::fs::executable);
    const auto plain = has ? 0100644u : 0100755u;
    for (const std::size_t piece : {std::size_t{1} << 20, std::size_t{7}}) {
        Guest guest {server, 1, piece};
        const auto hello = guest.init();
        expect(eq(hello.error, 0) && eq(get32(hello.body, 0), 7u) && eq(get32(hello.body, 4), 31u));
        const auto docs = guest.lookup(kRoot, "docs");
        expect(eq(docs.error, 0) && eq(docs.mode & 0170000u, 040000u));
        const auto note = guest.lookup(docs.node, "note");
        expect(eq(note.size, std::uint64_t{5}) && eq(note.mode, plain) && eq(note.valid, std::uint64_t{0}));
        expect(guest.content(note.node) == std::string{"hello"});
        const auto big = guest.lookup(docs.node, "large");
        expect(guest.content(big.node) == large) << "read in pieces of " << piece;
        expect(names_of(guest.list(docs.node, 64)) == std::set<std::string>{".", "..", "large", "note"});
        expect(eq(guest.lookup(docs.node, "absent").error, kNoEntry));
        expect(eq(get32(guest.getattr(note.node).body, 76), plain));
        expect(eq(guest.ask(kStatfs, kRoot).body.size(), std::size_t{80}));
        expect(eq(guest.ask(999, kRoot).error, kNoSystem));
    }

    Guest guest {server};
    guest.init();
    const auto made = guest.mkdir(kRoot, "out");
    expect(eq(made.error, 0));
    expect(eq(guest.mkdir(kRoot, "out").error, kExists));
    const auto [file, handle] = guest.create(made.node, "new");
    expect(fatal(eq(file.error, 0)));
    expect(eq(get32(guest.write(file.node, handle, 0, large.substr(0, 100'000)).body, 0), 100'000u));
    guest.write(file.node, handle, 100'000, "tail");
    expect(eq(guest.ask(kFsync, file.node, [&] { std::string body; u64(body, handle), u64(body, 0); return body; }()).error, 0));
    expect(eq(guest.release(file.node, handle), 0));
    expect(eq(guest.release(file.node, handle), kBadHandle));
    expect(read(shared.get(), "out/new") == large.substr(0, 100'000) + "tail");
    expect(eq(guest.create(made.node, "new", 1 | 0200).first.error, kExists)) << "made only when not there";

    // Cut, given a time, and made something that may be run.
    expect(eq(get64(guest.setattr(file.node, 8, 3).body, 24), std::uint64_t{3}));
    expect(read(shared.get(), "out/new") == large.substr(0, 3));
    if (volume_has(shared.get(), kal::fs::modified_time)) {
        expect(eq(guest.setattr(file.node, 32, 0, 1'000'000'000).error, 0));
        expect(eq(node(shared.get(), "out/new").modified / 1'000'000'000, std::int64_t{1'000'000'000}));
    }
    expect(eq(get32(guest.setattr(file.node, 1, 0, 0, 0100755).body, 76), 0100755u));
    expect(eq(node(shared.get(), "out/new").executable, has));
    expect(eq(get32(guest.setattr(file.node, 1, 0, 0, 0100644).body, 76), plain));
    expect(eq(guest.setattr(file.node, 2).error, 0)) << "the owner it already has";

    // For its owner alone, as it was made or said: a key, a database's directory. It holds by any name and until something else is said.
    const auto key = guest.create(made.node, "key", 1, 0100600).first, home = guest.mkdir(made.node, "home", 0700);
    expect(eq(key.mode, plain & ~077u) && eq(home.mode, 040700u));
    expect(eq(guest.rename(made.node, "key", home.node, "id"), 0) && eq(guest.lookup(home.node, "id").mode, plain & ~077u));
    expect(eq(get32(guest.setattr(key.node, 1, 0, 0, 0100644).body, 76), plain));
    expect(eq(get32(guest.setattr(key.node, 1, 0, 0, 0100400).body, 76), plain & ~077u));
    expect(eq(guest.remove(kUnlink, home.node, "id"), 0) && eq(guest.remove(kRmdir, made.node, "home"), 0));

    // Names moved and removed.
    expect(eq(guest.rename(made.node, "new", kRoot, "moved"), 0));
    expect(there(shared.get(), "moved") && !there(shared.get(), "out/new"));
    expect(guest.content(file.node) == large.substr(0, 3)) << "a node is the same file after it moved";
    expect(eq(guest.rename(kRoot, "moved", kRoot, "docs", 1), kExists));
    const auto docs = guest.lookup(kRoot, "docs");
    const auto note = guest.lookup(docs.node, "note");
    expect(eq(guest.rename(kRoot, "docs", made.node, "kept"), 0));
    expect(guest.content(note.node) == std::string{"hello"}) << "beneath a directory that moved";
    expect(eq(guest.remove(kRmdir, kRoot, "out"), kNotEmpty));
    expect(eq(guest.remove(kUnlink, kRoot, "moved"), 0));
    expect(eq(guest.getattr(file.node).error, kNoEntry));
    expect(!there(shared.get(), "moved"));

    // The name of a directory holds for a second, and of nothing else: whoever is beside this client changes both.
    write(shared.get(), "beside/one", "first");
    const auto beside = guest.lookup(kRoot, "beside");
    const auto one    = guest.lookup(beside.node, "one");
    expect(eq(beside.valid, std::uint64_t{1}) && eq(one.valid, std::uint64_t{0}) && eq(get64(guest.getattr(beside.node).body, 0), std::uint64_t{0}));
    remove(shared.get(), "beside");
    expect(eq(guest.getattr(beside.node).error, kNoEntry) && eq(guest.lookup(beside.node, "one").error, kNoEntry));
    write(shared.get(), "beside/one", "of another");
    expect(guest.content(guest.lookup(beside.node, "one").node) == std::string{"of another"}) << "what has the name now";
    remove(shared.get(), "beside");
    write(shared.get(), "beside", "a file");
    expect(eq(guest.getattr(beside.node).error, kStale) && eq(guest.lookup(beside.node, "one").error, kNotDirectory));
    expect(guest.content(guest.lookup(kRoot, "beside").node) == std::string{"a file"});

    if (can_link(shared.get())) {
        const auto link = entry_of(guest.ask(kSymlink, kRoot, named("to") + named("out/kept/note")));
        expect(eq(link.error, 0) && eq(link.mode & 0170000u, 0120000u));
        expect(guest.ask(kReadlink, link.node).body == std::string{"out/kept/note"});
        expect(eq(guest.open(link.node).first, kLoop)) << "nothing is opened through a link";
    }
    if (volume_has(shared.get(), kal::fs::hard_links)) {
        std::string body;
        u64(body, note.node);
        const auto second = entry_of(guest.ask(kLink, kRoot, body + named("second")));
        expect(eq(second.error, 0));
        expect(read(shared.get(), "second") == std::string{"hello"});
    }
    // A device or a pipe is not something this makes.
    std::string pipe;
    u32(pipe, 010644), u32(pipe, 0), u32(pipe, 0), u32(pipe, 0);
    expect(eq(guest.ask(kMknod, kRoot, pipe + named("pipe")).error, kPermission));
}};

UTest Xfs__AnUnchangingDirectoryIsReadWithoutHandlesWhereThatIsOffered{
    "Xfs.AnUnchangingDirectoryIsReadWithoutHandlesWhereThatIsOffered", tag{"serve"}, clause{"XFS-SERVE-UNCHANGING"}, [] {
    const auto shared = scratch("by-node");
    write(shared.get(), "d/a", "hello");
    write(shared.get(), "d/b", "other");
    std::set<std::string> all {".", "..", "a", "b"};
    for (int i = 0; i < 40; ++i) {
        write(shared.get(), std::format("d/f{:02}", i), "");
        all.insert(std::format("f{:02}", i));
    }
    for (const bool unchanging : {true, false}) {
        for (const std::uint32_t offered : {0u, kNoOpen, kNoOpendir, kNoOpen | kNoOpendir}) {
            serve::Server server {shared.get(), {.unchanging = unchanging, .open_files = 1}};
            Guest guest {server};
            guest.init(offered);
            const bool files = unchanging && (offered & kNoOpen) != 0;
            const bool directories = unchanging && (offered & kNoOpendir) != 0;
            const auto d = guest.lookup(kRoot, "d");
            const auto a = guest.lookup(d.node, "a");
            const auto b = guest.lookup(d.node, "b");

            // A file never opened is read by its node where that was agreed, and nowhere else.
            const auto unopened = guest.read(a.node, 0, 0, 100);
            expect(files ? unopened.body == "hello" : unopened.error == kBadHandle) << offered << unchanging;
            expect(eq(guest.open(a.node).first, files ? kNoSystem : 0)) << offered;
            expect(guest.content(a.node) == std::string{"hello"} && guest.content(b.node) == std::string{"other"});
            expect(le(server.files_open(), std::size_t{1}));
            if (files) {
                expect(eq(guest.read(d.node, 0, 0, 100).error, kIsDirectory));
                expect(eq(guest.read(999'999, 0, 0, 100).error, kNoEntry));
                expect(eq(guest.ask(kFsync, a.node, std::string(16, '\0')).error, 0));
            }
            if (unchanging) {
                expect(eq(guest.open(a.node, 1).first, kReadOnly));
                expect(eq(guest.write(a.node, 0, 0, "x").error, kReadOnly));
                expect(eq(read(shared.get(), "d/a"), std::string{"hello"}));
            }

            std::string opening;
            u64(opening, 0);
            expect(eq(guest.ask(kOpendir, d.node, opening).error, directories ? kNoSystem : 0)) << offered;
            // Read a few entries at a time, the whole of it each time.
            for (int again = 0; again < 2; ++again) expect(names_of(guest.list(d.node, 96)) == all) << offered;

            // There is nothing to do when a handle is closed, and that is said.
            expect(eq(guest.ask(kFlush, a.node, std::string(24, '\0')).error, kNoSystem));
        }
    }
}};

UTest Xfs__AFileRemovedWhileOpenIsStillRead{"Xfs.AFileRemovedWhileOpenIsStillRead", tag{"serve"}, clause{"XFS-SERVE"}, [] {
    const auto shared = scratch("open");
    if (!volume_has(shared.get(), kal::fs::remove_open)) skip("this volume removes no file that is open");
    write(shared.get(), "a", "first");
    write(shared.get(), "b", "second");
    serve::Server server {shared.get(), {.open_files = 1}};
    Guest guest {server};
    guest.init();
    const auto a = guest.lookup(kRoot, "a");
    const auto b = guest.lookup(kRoot, "b");
    const auto [error, handle] = guest.open(b.node);
    expect(fatal(eq(error, 0)));
    expect(eq(guest.rename(kRoot, "a", kRoot, "b"), 0));    // b's file has no name left
    expect(guest.content(a.node) == std::string{"first"});
    expect(guest.read(b.node, handle, 0, 100).body == std::string{"second"});
    expect(eq(get64(guest.getattr(b.node).body, 24), std::uint64_t{6}));
    const auto [other, second] = guest.open(a.node);
    expect(eq(other, 0));
    expect(eq(guest.remove(kUnlink, kRoot, "b"), 0));
    expect(guest.read(a.node, second, 0, 100).body == std::string{"first"});
    guest.release(a.node, second);
    guest.release(b.node, handle);
    expect(eq(guest.read(b.node, handle, 0, 100).error, kBadHandle));
    expect(le(server.files_open(), std::size_t{1}));
}};

UTest Xfs__AnUnchangingDirectoryMayBeKeptForGood{"Xfs.AnUnchangingDirectoryMayBeKeptForGood", tag{"serve"}, clause{"XFS-SERVE-UNCHANGING"}, [] {
    const auto shared = scratch("unchanging");
    write(shared.get(), "a", "a");
    serve::Server server {shared.get(), {.unchanging = true}};
    Guest guest {server};
    guest.init();
    const auto a = guest.lookup(kRoot, "a");
    expect(gt(a.valid, std::uint64_t{1'000'000}));
    const auto absent = guest.lookup(kRoot, "absent");
    expect(eq(absent.error, 0) && eq(absent.node, std::uint64_t{0}) && gt(absent.valid, std::uint64_t{1'000'000}));
    expect(gt(get64(guest.getattr(a.node).body, 0), std::uint64_t{1'000'000}));
    expect(guest.content(a.node) == std::string{"a"});
    expect(eq(guest.open(a.node, 1).first, kReadOnly));
    expect(eq(guest.create(kRoot, "new").first.error, kReadOnly));
    expect(eq(guest.mkdir(kRoot, "new").error, kReadOnly));
    expect(eq(guest.remove(kUnlink, kRoot, "a"), kReadOnly));
    expect(eq(guest.rename(kRoot, "a", kRoot, "b"), kReadOnly));
    expect(eq(guest.setattr(a.node, 8, 0).error, kReadOnly));
    expect(shape(shared.get()) == Shape{{"a", "f a"}});
}};

UTest Xfs__WhatChangesBeneathIsSeen{"Xfs.WhatChangesBeneathIsSeen", tag{"serve"}, clause{"XFS-SERVE-UNCHANGING"}, [] {
    const auto shared = scratch("changing");
    serve::Server server {shared.get()};
    Guest guest {server};
    guest.init();
    expect(eq(guest.lookup(kRoot, "a").error, kNoEntry));
    write(shared.get(), "a", "old");
    const auto old = guest.lookup(kRoot, "a");
    expect(guest.content(old.node) == std::string{"old"});
    // Another file takes the name, as an editor that saves does.
    write(shared.get(), "next", "newer");
    rename_at(shared.get(), "next", "a");
    const auto now = guest.lookup(kRoot, "a");
    auto info = kal::fs::info_for_caller();
    must_ok(kal_fs_info(shared.get(), "a", 1, 0, kal::fs::field::identity, &info), "asking");
    if (info.present & kal::fs::field::identity) expect(ne(now.node, old.node));
    expect(guest.content(now.node) == std::string{"newer"});
    remove(shared.get(), "a");
    expect(eq(guest.lookup(kRoot, "a").error, kNoEntry));
}};

UTest Xfs__NothingOutsideTheDirectoryIsReached{"Xfs.NothingOutsideTheDirectoryIsReached", tag{"serve"}, clause{"XFS-SERVE-BOUNDS"}, [] {
    const auto outer = scratch("bounds");
    write(outer.get(), "secret", "secret");
    write(outer.get(), "served/dir/file", "file");
    const auto shared = open(outer.get(), "served");
    serve::Server server {shared.get()};
    Guest guest {server};
    guest.init();
    for (const std::string_view name : {"..", ".", "", "../secret", "dir/file", "/"})
        expect(eq(guest.lookup(kRoot, name).error, kInvalid)) << name;
    expect(eq(guest.lookup(kRoot, std::string(256, 'n')).error, kNameTooLong));
    expect(eq(guest.create(kRoot, "../made").first.error, kInvalid));
    expect(eq(guest.remove(kUnlink, kRoot, "../secret"), kInvalid));
    // A volume may read a backslash as a separator: a name with one never goes through another.
    expect(ne(guest.lookup(kRoot, "dir\\file").error, 0));
    expect(eq(guest.create(kRoot, "dir\\made").first.error, kInvalid));
    expect(!there(shared.get(), "dir/made") && !there(shared.get(), "dir\\made"));
    // One that the directory lists whole is that file.
    if (try_write(shared.get(), "odd\\name", "o")) expect(eq(guest.lookup(kRoot, "odd\\name").error, 0));
    const auto dir = guest.lookup(kRoot, "dir");
    const auto file = guest.lookup(dir.node, "file");
    expect(eq(guest.rename(dir.node, "file", kRoot, "../taken"), kInvalid));
    expect(eq(guest.lookup(file.node, "x").error, kNotDirectory));

    if (can_link(shared.get())) {
        make_link(shared.get(), "up", "..");
        const auto up = guest.lookup(kRoot, "up");
        expect(eq(guest.lookup(up.node, "secret").error, kNotDirectory));
        expect(guest.list(up.node).empty());
        // A directory the client knows becomes a link that leads out, behind its back.
        rename_at(shared.get(), "dir", "aside");
        make_link(shared.get(), "dir", "..");
        expect(ne(guest.open(file.node).first, 0));
        expect(guest.list(dir.node).empty());
        expect(eq(guest.create(dir.node, "made").first.error, kNotDirectory));
        expect(ne(guest.remove(kUnlink, dir.node, "secret"), 0));
    }

    // A request that says less or more than it holds.
    const auto whole = [&](std::uint32_t said, std::uint32_t opcode, std::string_view body) {
        std::string request;
        u32(request, said), u32(request, opcode), u64(request, 77), u64(request, kRoot);
        request.append(16, '\0');
        request += body;
        return guest.send(request, 4096);
    };
    expect(eq(whole(4000, kLookup, named("dir")).error, kInvalid));
    expect(eq(whole(40, kLookup, "").error, kInvalid));
    expect(eq(whole(43, kLookup, "dir").error, kInvalid)) << "a name with no end";
    for (const std::uint32_t opcode : {kSetattr, kSymlink, kMkdir, kRename, kLink, kOpen, kRead, kWrite, kRelease, kCreate, kRename2, kReaddir, kFsync})
        expect(eq(whole(41, opcode, "x").error, kInvalid)) << "opcode " << opcode;
    expect(guest.send("short", 4096).none);
    expect(guest.ask(kLookup, kRoot, named("dir"), 8).none) << "no room for an answer";

    // Anything at all, sent at it.
    for (unsigned seed = 1; seed <= 20; ++seed) {
        std::mt19937 random {seed};
        const auto below = [&](std::uint32_t n) { return static_cast<std::uint32_t>(random() % n); };
        const std::array<std::string, 9> names {"a", "dir", "file", "..", "up", "../secret", "", "x/y", std::string(300, 'z')};
        unsigned broken = 0;
        for (unsigned round = 0; round < 1500; ++round) {
            std::string body;
            for (unsigned i = 0, n = below(5); i < n; ++i) {
                const auto what = below(4);
                if (what == 0) u64(body, below(12));
                if (what == 1) u32(body, below(3) == 0 ? static_cast<std::uint32_t>(random()) : below(600));
                if (what == 2) body += named(names[below(names.size())]);
                if (what == 3) body.append(below(48), static_cast<char>(below(3)));
            }
            const auto opcode = below(50);
            if (opcode == 26 || opcode == 38) continue;    // starting over would forget every node
            const auto answer = guest.ask(opcode, below(8) == 0 ? random() : 1 + below(12), body, below(4) == 0 ? below(200) : 8192);
            broken += answer.broken;
        }
        expect(eq(broken, 0u)) << "seed " << seed;
    }
    expect(read(outer.get(), "secret") == std::string{"secret"});
    expect(names(outer.get()).size() == 2u) << said(shape(outer.get()));
}};

// A directory served may be served to another as well, or worked in beside: who writes there puts a link where a directory or a file
// was, at any time.
UTest Xfs__WhoeverElseWritesThereLeadsNobodyOut{"Xfs.WhoeverElseWritesThereLeadsNobodyOut", tag{"serve"}, clause{"XFS-SERVE-BOUNDS"}, clause{"XFS-NO-WAY-OUT"}, [] {
    const auto outer = scratch("beside");
    write(outer.get(), "out/file", "outside");
    write(outer.get(), "served/d/file", "inside");
    write(outer.get(), "served/one", "inside");
    const auto shared = open(outer.get(), "served"), out = open(outer.get(), "out");
    if (!can_link(shared.get())) return;
    make_link(shared.get(), "way", "../out");
    make_link(shared.get(), "to-one", "../out/file");
    for (const auto& [name, link] : {std::pair{"d", "way"}, std::pair{"one", "to-one"}}) {
        serve::Server server {shared.get(), {.open_files = 8}};
        Guest guest {server};
        guest.init();
        const Swapping other {shared.get(), name, link};
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds{700};
        for (int round = 0; std::chrono::steady_clock::now() < until; ++round) {
            const auto dir  = guest.lookup(kRoot, "d");
            const auto file = guest.lookup(dir.node, "file"), one = guest.lookup(kRoot, "one");
            for (const auto node : {file.node, one.node}) {
                const auto [error, handle] = guest.open(node, 2);
                const auto text = error ? std::string{} : guest.read(node, handle, 0, 100).body;
                expect(text != std::string{"outside"} && ne(get64(guest.getattr(node).body, 24), std::uint64_t{7})) << "its text, and its length";
                if (!error) guest.write(node, handle, 0, "inside");
                if (!error) guest.release(node, handle);
            }
            const auto [made, handle] = guest.create(dir.node, std::format("made{}", round % 10), 1);
            if (!made.error) guest.release(made.node, handle), guest.remove(kUnlink, dir.node, std::format("made{}", round % 10));
            guest.setattr(file.node, 8, 6);    // cut to what it is
            for (const auto node : {file.node, one.node, made.node, dir.node})
                if (node != 0) guest.forget(node);
        }
    }
    const auto now = shape(out.get());
    expect(now == Shape{{"file", "f outside"}}) << said(now);
}};

// What the server keeps open for later is no hindrance: a directory whose files and directories were just read takes another name,
// and goes.
UTest Xfs__ADirectoryThatWasReadIsRenamedAndRemoved{"Xfs.ADirectoryThatWasReadIsRenamedAndRemoved", tag{"serve"}, clause{"XFS-SERVE"}, [] {
    const auto shared = scratch("renamed");
    for (const auto* path : {"a/b/c/file", "a/b/other", "a/top"}) write(shared.get(), path, "text");
    serve::Server server {shared.get()};
    Guest guest {server};
    guest.init();
    const auto a = guest.lookup(kRoot, "a"), b = guest.lookup(a.node, "b"), c = guest.lookup(b.node, "c");
    const auto file = guest.lookup(c.node, "file"), other = guest.lookup(b.node, "other");
    expect(guest.content(file.node) == std::string{"text"} && guest.content(other.node) == std::string{"text"});
    expect(eq(guest.list(c.node).size(), std::size_t{3}));
    expect(eq(guest.rename(kRoot, "a", kRoot, "z"), 0));
    expect(there(shared.get(), "z/b/c/file") && !there(shared.get(), "a"));
    expect(guest.content(file.node) == std::string{"text"} && eq(guest.list(c.node).size(), std::size_t{3}));
    // The person who has the directory does the same beside it, where nothing that is open keeps its name.
    const std::string_view was = kal_fs_rename(shared.get(), "z", 1, shared.get(), "y", 1) == kal_ok ? "y" : "z";
    const auto y = guest.lookup(kRoot, was), again = guest.lookup(y.node, "b");
    expect(eq(guest.list(again.node).size(), std::size_t{4}));
    expect(eq(guest.remove(kUnlink, guest.lookup(again.node, "c").node, "file"), 0) && eq(guest.remove(kRmdir, again.node, "c"), 0));
    expect(eq(guest.remove(kUnlink, again.node, "other"), 0) && eq(guest.remove(kRmdir, y.node, "b"), 0));
    expect(!there(shared.get(), std::string{was} + "/b"));
}};

UTest Xfs__AHundredThousandFilesAreOpenedOneAfterAnother{"Xfs.AHundredThousandFilesAreOpenedOneAfterAnother", tag{"serve"}, clause{"XFS-SERVE-MANY"}, [] {
    const auto shared = scratch("many");
    constexpr int kDirectories = 100, kFiles = 1000;
    for (int d = 0; d < kDirectories; ++d) {
        const auto name = std::format("d{}", d);
        make_dirs(shared.get(), name);
        const auto inside = open(shared.get(), name);
        for (int f = 0; f < kFiles; ++f) write(inside.get(), std::format("f{}", f), f == 0 ? name : std::string{});
    }
    serve::Server server {shared.get()};
    Guest guest {server};
    guest.init();
    int errors = 0;
    std::size_t most = 0;
    for (int d = 0; d < kDirectories; ++d) {
        const auto directory = guest.lookup(kRoot, std::format("d{}", d));
        for (int f = 0; f < kFiles; ++f) {
            const auto file = guest.lookup(directory.node, std::format("f{}", f));
            // Nothing is forgotten: a client may keep every node it was told.
            const auto [error, handle] = guest.open(file.node);
            const auto answer = guest.read(file.node, handle, 0, 64);
            errors += file.error != 0 || error != 0 || answer.error != 0 || guest.release(file.node, handle) != 0;
            most = std::max(most, server.files_open());
        }
    }
    expect(eq(errors, 0));
    expect(le(most, serve::Options{}.open_files)) << most;

    // The same again with no handle: a file read by its node is opened all the same, and as few stay open.
    serve::Server unchanging {shared.get(), {.unchanging = true}};
    Guest reader {unchanging};
    reader.init();
    most = 0;
    for (int d = 0; d < kDirectories; ++d) {
        const auto directory = reader.lookup(kRoot, std::format("d{}", d));
        for (int f = 0; f < kFiles; ++f) {
            const auto file = reader.lookup(directory.node, std::format("f{}", f));
            errors += file.error != 0 || reader.read(file.node, 0, 0, 64).error != 0;
            most = std::max(most, unchanging.files_open());
        }
    }
    expect(eq(errors, 0));
    expect(le(most, serve::Options{}.open_files) && gt(most, std::size_t{0})) << most;
}};

UTest Xfs__RequestsFromSeveralThreadsAreAllAnswered{"Xfs.RequestsFromSeveralThreadsAreAllAnswered", tag{"serve"}, clause{"XFS-SERVE"}, [] {
    const auto shared = scratch("threads");
    write(shared.get(), "common/file", "common");
    serve::Server server {shared.get(), {.open_files = 4}};
    Guest {server}.init();
    constexpr int kThreads = 6, kRounds = 150;
    std::array<int, kThreads> wrong {};
    {
        std::vector<std::jthread> threads;
        for (int t = 0; t < kThreads; ++t)
            threads.emplace_back([&, t] {
                Guest guest {server, static_cast<std::uint64_t>(t) << 32};
                const auto mine = guest.mkdir(kRoot, std::format("t{}", t));
                for (int round = 0; round < kRounds; ++round) {
                    const auto name = std::format("f{}", round);
                    const auto [made, handle] = guest.create(mine.node, name, 2);
                    guest.write(made.node, handle, 0, name);
                    int bad = made.error != 0 || guest.read(made.node, handle, 0, 100).body != name;
                    const auto common = guest.lookup(kRoot, "common");
                    const auto file = guest.lookup(common.node, "file");
                    bad += guest.content(file.node) != "common";
                    bad += guest.rename(mine.node, name, mine.node, name + "-kept") != 0;
                    bad += guest.read(made.node, handle, 0, 100).body != name;
                    if (round % 2 == 0) bad += guest.remove(kUnlink, mine.node, name + "-kept") != 0;
                    bad += guest.release(made.node, handle) != 0;
                    bad += guest.list(mine.node).empty();
                    // The others look up and forget the same two names at the same time.
                    guest.forget(file.node);
                    guest.forget(common.node);
                    guest.forget(made.node);
                    wrong[static_cast<std::size_t>(t)] += bad;
                }
            });
    }
    for (int t = 0; t < kThreads; ++t) {
        expect(eq(wrong[static_cast<std::size_t>(t)], 0)) << "thread " << t;
        const auto inside = open(shared.get(), std::format("t{}", t));
        expect(eq(names(inside.get()).size(), std::size_t{kRounds / 2}));
    }
}};

// A path longer than openkal takes in one name is walked in pieces.
UTest Xfs__DirectoriesAnyDepthAreServed{"Xfs.DirectoriesAnyDepthAreServed", tag{"serve"}, clause{"XFS-SERVE"}, [] {
    const auto shared = scratch("deep");
    serve::Server server {shared.get()};
    Guest guest {server};
    guest.init();
    const std::string part(60, 'd');
    std::uint64_t at = kRoot;
    std::string path;
    for (int depth = 0; depth < 80; ++depth) {
        const auto made = guest.mkdir(at, part);
        expect(fatal(eq(made.error, 0))) << "at depth " << depth;
        at = made.node;
        path += part + "/";
    }
    const auto [file, handle] = guest.create(at, "leaf");
    expect(fatal(eq(file.error, 0)));
    guest.write(file.node, handle, 0, "deep");
    guest.release(file.node, handle);
    expect(read(shared.get(), path + "leaf") == std::string{"deep"});
    expect(guest.content(file.node) == std::string{"deep"});
    expect(eq(guest.rename(at, "leaf", kRoot, "up"), 0));
    expect(guest.content(file.node) == std::string{"deep"});
}};

E2E Xfs__SeveralDirectoriesAreServedByName{"Xfs.SeveralDirectoriesAreServedByName", tag{"serve"},
                                           clause{"XFS-SERVE-SEVERAL"}, [] {
    const auto a = scratch("a"), b = scratch("b");
    write(a.get(), "docs/one", "of a");
    write(b.get(), "docs/two", "of b");
    auto server = serve::Server::several();
    Guest guest {server};
    expect(eq(guest.init().error, 0));
    expect(names_of(guest.list(kRoot)) == std::set<std::string>{".", ".."});
    expect(server.add("a", a.get()) && server.add("b", b.get()));
    expect(!server.add("a", b.get()));
    for (const auto* name : {"", ".", "..", "c/d", "c\\d"}) expect(!server.add(name, a.get())) << name;
    expect(names_of(guest.list(kRoot)) == std::set<std::string>{".", "..", "a", "b"});
    expect(eq(guest.getattr(kRoot).error, 0) && eq(guest.ask(kStatfs, kRoot).error, 0));
    const auto in_a = guest.lookup(kRoot, "a"), in_b = guest.lookup(kRoot, "b");
    expect(eq(in_a.error, 0) && eq(in_a.mode & 0170000u, 040000u) && in_a.node != in_b.node);
    expect(eq(guest.lookup(kRoot, "docs").error, kNoEntry));
    expect(names_of(guest.list(in_a.node)) == std::set<std::string>{".", "..", "docs"});
    const auto docs_a = guest.lookup(in_a.node, "docs"), docs_b = guest.lookup(in_b.node, "docs");
    expect(guest.content(guest.lookup(docs_a.node, "one").node) == std::string{"of a"});
    expect(guest.content(guest.lookup(docs_b.node, "two").node) == std::string{"of b"});

    // What is at the top is the caller's to say.
    expect(eq(guest.create(kRoot, "new").first.error, kPermission));
    expect(eq(guest.mkdir(kRoot, "new").error, kPermission));
    expect(eq(guest.remove(kRmdir, kRoot, "a"), kPermission));
    expect(eq(guest.rename(kRoot, "a", kRoot, "c"), kPermission));
    expect(eq(guest.rename(in_a.node, "docs", kRoot, "c"), kPermission));
    expect(eq(guest.setattr(kRoot, 1, 0, 0, 0777).error, kPermission));
    expect(there(a.get(), "docs/one"));

    // Within one as in a directory alone; from one into another not at all.
    const auto [made, handle] = guest.create(docs_a.node, "made");
    expect(eq(made.error, 0) && eq(guest.write(made.node, handle, 0, "written").error, 0));
    expect(eq(guest.release(made.node, handle), 0));
    expect(eq(read(a.get(), "docs/made"), std::string{"written"}));
    expect(eq(guest.rename(docs_a.node, "made", in_a.node, "moved"), 0) && there(a.get(), "moved"));
    expect(eq(guest.rename(in_a.node, "moved", in_b.node, "moved"), kAcrossVolumes));
    std::string body;
    u64(body, guest.lookup(in_a.node, "moved").node);
    expect(eq(guest.ask(kLink, in_b.node, body + named("linked")).error, kAcrossVolumes));
    expect(there(a.get(), "moved") && !there(b.get(), "moved") && !there(b.get(), "linked"));

    // A server of one directory takes none.
    serve::Server one {a.get()};
    expect(!one.add("b", b.get()) && !one.remove("b"));
}};

E2E Xfs__ADirectoryComesAndGoesWhileServed{"Xfs.ADirectoryComesAndGoesWhileServed", tag{"serve"},
                                           clause{"XFS-SERVE-SEVERAL"}, [] {
    const auto b = scratch("b");
    write(b.get(), "kept", "of b");
    auto server = serve::Server::several();
    Guest guest {server};
    expect(eq(guest.init().error, 0));
    expect(fatal(server.add("b", b.get())));
    std::uint64_t old_node = 0, old_handle = 0;
    const auto in_b = guest.lookup(kRoot, "b");
    const auto kept = guest.lookup(in_b.node, "kept");
    const auto [error_b, of_b] = guest.open(kept.node);
    {
        const auto a = scratch("a");
        write(a.get(), "dir/file", "of a");
        write(a.get(), "dir/removed", "unlinked while open");
        expect(fatal(server.add("a", a.get())));
        const auto in_a = guest.lookup(kRoot, "a");
        const auto dir = guest.lookup(in_a.node, "dir");
        const auto file = guest.lookup(dir.node, "file");
        const auto removed = guest.lookup(dir.node, "removed");
        const auto [error, handle] = guest.open(file.node, 2);
        const auto [error_r, handle_r] = guest.open(removed.node);
        expect(eq(error, 0) && eq(error_r, 0) && eq(guest.remove(kUnlink, dir.node, "removed"), 0));
        expect(guest.read(removed.node, handle_r, 0, 100).body == std::string{"unlinked while open"});
        std::string opening;
        u64(opening, 0);
        const auto listed = get64(guest.ask(kOpendir, dir.node, opening).body, 0);
        const auto read_dir = [&](std::uint64_t offset) {
            std::string body;
            u64(body, listed), u64(body, offset), u32(body, 4096);
            body.append(20, '\0');
            return guest.ask(kReaddir, dir.node, body);
        };
        expect(eq(read_dir(0).error, 0));

        expect(server.remove("a"));
        expect(!server.remove("a"));
        for (const auto node : {in_a.node, dir.node, file.node, removed.node})
            expect(eq(guest.getattr(node).error, kNoEntry));
        expect(eq(guest.read(file.node, handle, 0, 100).error, kNoEntry));
        expect(eq(guest.read(removed.node, handle_r, 0, 100).error, kNoEntry));
        expect(eq(guest.write(file.node, handle, 0, "late").error, kNoEntry));
        expect(eq(read_dir(1).error, kNoEntry));
        expect(eq(guest.lookup(kRoot, "a").error, kNoEntry) && eq(guest.lookup(dir.node, "file").error, kNoEntry));
        expect(eq(guest.create(dir.node, "late").first.error, kNoEntry));
        expect(names_of(guest.list(kRoot)) == std::set<std::string>{".", "..", "b"});
        expect(eq(read(a.get(), "dir/file"), std::string{"of a"}) && !there(a.get(), "dir/late"));
        old_node = file.node, old_handle = handle;
        expect(eq(guest.release(removed.node, handle_r), 0));
        // The rest goes on.
        expect(guest.read(kept.node, of_b, 0, 100).body == std::string{"of b"});
    }    // the caller has closed it, and removed what was in it

    // The same name again is another directory: what was of the old one stays an error.
    const auto again = scratch("again");
    write(again.get(), "dir/file", "of another");
    expect(fatal(server.add("a", again.get())));
    const auto in_a = guest.lookup(kRoot, "a");
    const auto file = guest.lookup(guest.lookup(in_a.node, "dir").node, "file");
    expect(guest.content(file.node) == std::string{"of another"} && file.node != old_node);
    expect(eq(guest.read(old_node, old_handle, 0, 100).error, kNoEntry));
    expect(eq(guest.release(old_node, old_handle), 0));
    expect(eq(guest.release(kept.node, of_b), 0));
    expect(server.remove("a") && server.remove("b"));
    expect(eq(server.files_open(), std::size_t{0}));
}};

// What is in one of them leads out neither to another nor beside what was added.
E2E Xfs__NothingLeadsFromOneDirectoryToAnother{"Xfs.NothingLeadsFromOneDirectoryToAnother", tag{"serve"},
                                               clause{"XFS-SERVE-BOUNDS"}, [] {
    const auto both = scratch("both");
    write(both.get(), "a/own", "of a");
    write(both.get(), "b/secret", "of b");
    write(both.get(), "beside", "not served");
    const auto a = open(both.get(), "a"), b = open(both.get(), "b");
    auto server = serve::Server::several();
    Guest guest {server};
    expect(eq(guest.init().error, 0));
    expect(server.add("a", a.get()) && server.add("b", b.get()));
    const auto in_a = guest.lookup(kRoot, "a");
    for (const auto* name : {"..", "../b", "../beside", "/", "b/secret"}) {
        expect(guest.lookup(in_a.node, name).error != 0) << name;
        expect(guest.lookup(kRoot, name).error != 0) << name;
    }
    if (!can_link(a.get())) return;
    make_link(a.get(), "across", "../b");
    // The link is what it is, and nothing is reached through it: a client resolves it itself.
    const auto across = guest.lookup(in_a.node, "across");
    expect(eq(across.mode & 0170000u, 0120000u));
    expect(eq(guest.lookup(across.node, "secret").error, kNotDirectory));
    expect(eq(guest.open(across.node).first, kLoop));
}};

// Directories are added and removed while requests are answered on other threads.
E2E Xfs__DirectoriesChangeWhileRequestsAreAnswered{"Xfs.DirectoriesChangeWhileRequestsAreAnswered", tag{"serve"},
                                                   clause{"XFS-SERVE-SEVERAL"}, [] {
    const auto stays = scratch("stays"), goes = scratch("goes");
    write(stays.get(), "d/e/f", "stays");
    write(goes.get(), "d/e/f", "goes");
    auto server = serve::Server::several();
    expect(fatal(server.add("stays", stays.get()) && server.add("goes", goes.get())));
    Guest first {server};
    expect(eq(first.init().error, 0));
    std::atomic<bool> done {false};
    std::atomic<int> wrong {0}, seen {0};
    const auto reader = [&](const std::string& name, bool may_be_gone) {
        Guest guest {server, 1'000'000};
        const auto fine = [&](int error) { return error == 0 || (may_be_gone && error == kNoEntry); };
        for (int turn = 0; turn < 200 || !done; ++turn) {
            std::uint64_t node = kRoot;
            for (const auto* part : {name.c_str(), "d", "e", "f"}) {
                const auto found = guest.lookup(node, part);
                if (!fine(found.error)) ++wrong;
                if (found.error) { node = 0; break; }
                node = found.node;
            }
            if (node == 0) continue;
            const auto [error, handle] = guest.open(node);
            if (!fine(error)) ++wrong;
            if (error) continue;
            const auto answer = guest.read(node, handle, 0, 100);
            if (!fine(answer.error) || (!answer.error && answer.body != name)) ++wrong;
            ++seen;
            guest.release(node, handle);
        }
    };
    {
        std::jthread one {reader, "stays", false}, two {reader, "goes", true};
        for (int i = 0; i < 300; ++i) {
            if (!server.remove("goes")) ++wrong;
            if (!server.add("goes", goes.get())) ++wrong;
            std::this_thread::yield();
        }
        done = true;
    }
    expect(eq(wrong.load(), 0) && seen.load() > 0);
}};
