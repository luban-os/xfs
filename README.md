# xfs

The versions of a directory: record what it holds, branch it, see what changed, merge it back.

A part of [Luban OS](https://github.com/luban-os/luban), where an agent works on a branch and your directory stays as it
is until you take the changes. C++23 modules over [openkal](https://github.com/openkal-org/openkal): one image runs on
Linux, macOS and Windows.

> **Status: in development.** Interfaces may change.

```cpp
auto store = luban::xfs::Store::open(store_directory);          // import luban.xfs;
auto scope = store->scope("project");
auto first = scope->record(project_directory, "before");
auto work  = scope->derive(first->version, "task-1");          // write in work->directory()
auto done  = work->commit("the task");
scope->write_back(done->version, project_directory, first->version);
```

| Package | What it holds |
|---|---|
| `luban.xfs` | recording, branches, changes, merging, writing back, and collecting what nothing needs |
| `luban.xfs-serve` (`modules/serve`) | answers to FUSE requests about a directory, as bytes |
| `luban.xfs-names` (`modules/names`) | opening what has a name in a directory others write into, never through a link |

## What it is not

- Not a file system on a disk: it sees no read or write, it compares before and after. It is not Linux's XFS.
- Not a judge: who may see what, and when to record, is decided by whoever uses it.
- Not a replacement of git, which works in a branch and notices nothing.
- Not a backup: owners, permissions but the right to execute, extended attributes, sockets, pipes and hard-link
  relations are not held.

## Documents

[Architecture](docs/architecture.md) | [the store's format](docs/store.md) | [measured costs](docs/measurements.md)

## Build and test

```bash
xlings install                          # the tools of .xlings.json
mcpp test                               # natively
mcpp test --target x86_64-openkal       # the same tests as an ok image
```

## License

Apache-2.0.
