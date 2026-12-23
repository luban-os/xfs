# xfs

The versions of a directory: record what it holds, branch it, see what changed, merge it back.

A part of [Luban OS](https://github.com/luban-os/luban), where every agent works on a branch of its own and
your directory stays as it is until you take the changes. A C++23 module library over
[openkal](https://github.com/openkal-org/openkal): one image runs on Linux, macOS and Windows.

> **Status: in development.** Implemented and tested so far: the modules below. Recording, branching and
> merging are being built on them.

| Module | What it holds |
|---|---|
| `luban.xfs.content` | what bytes are called: SHA-256, with the algorithm in the name |
| `luban.xfs.tree` | a directory as data: names, contents, times, the right to execute; written one way only |
| `luban.xfs.compare` | what differs between two directories, by a walk that skips what is the same |

`import luban.xfs;` brings them all.

## What it is not

- Not a file system on a disk: it sees no read or write, it compares before and after.
- Not a judge: who may see what, and when to record, is decided by whoever uses it.
- Not a replacement of git: git works in a branch as anywhere and notices nothing.
- Not Linux's XFS. It installs no command that begins with `xfs_`.

It knows nothing of [subos](https://github.com/luban-os/subos) (environments),
[mvm](https://github.com/luban-os/mvm) (machines) or [ohal](https://github.com/luban-os/ohal) (devices);
Luban puts them together.

## Build and test

```bash
xlings install                          # the tools of .xlings.json
mcpp test                               # natively
mcpp test --target x86_64-openkal       # the same tests as an ok image
```

## License

Apache-2.0.
