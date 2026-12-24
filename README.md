# xfs

The versions of a directory: record what it holds, branch it, see what changed, merge it back.

A part of [Luban OS](https://github.com/luban-os/luban), where every agent works on a branch of its own and
your directory stays as it is until you take the changes. C++23 module libraries over
[openkal](https://github.com/openkal-org/openkal): one image runs on Linux, macOS and Windows.

> **Status: in development.** Interfaces may change.

```cpp
auto store = luban::xfs::Store::open(store_directory);          // import luban.xfs;
auto scope = store->scope("project");
auto first = scope->record(project_directory, "before");
auto work  = scope->derive(first->version, "task-1");          // write in work->directory()
auto done  = work->commit("the task");
scope->write_back(done->version, project_directory, first->version);
```

| Package | What it does |
|---|---|
| `luban.xfs` | records a directory, also one in use; branches it, a large one without a copy where the environment keeps changes apart; lists, commits and merges changes; writes a version back; collects what nothing needs |
| `luban.xfs-serve` (`modules/serve`) | answers FUSE requests about a directory, as bytes |
| `luban.xfs-names` (`modules/names`) | opens what has a name in a directory others write into, and never through a link |

Every failure is a `std::expected` that says what happened and where. The format of the store is in
[docs/store.md](docs/store.md), measured costs in [docs/measurements.md](docs/measurements.md).

## What it is not

- Not a file system on a disk: it sees no read or write, it compares before and after.
- Not a judge: who may see what, and when to record, is decided by whoever uses it.
- Not a replacement of git (git works in a branch and notices nothing), and not Linux's XFS.

## What it does not hold

Owners, permissions but the right to execute, extended attributes, sockets, pipes and hard-link relations. Where a
volume tells no time of its own of a change, a rewrite that keeps a file's size and restores its time is not seen.

## Build and test

```bash
xlings install                          # the tools of .xlings.json
mcpp test                               # natively
mcpp test --target x86_64-openkal       # the same tests as an ok image
```

## License

Apache-2.0.
