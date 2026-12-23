# xfs

The versions of a directory: record what it holds, branch it, see what changed, merge it back.

A part of [Luban OS](https://github.com/luban-os/luban), where every agent works on a branch of its own:
your directory stays as it is until you take the changes. C++23, on
[openkal](https://github.com/openkal-org/openkal).

> **Status: being designed.** There is no code yet.

## What it does

| | |
|---|---|
| record | a directory becomes a version: names, contents, the right to execute, and the times build tools go by |
| branch | a version becomes a directory that can be written; the version does not change |
| list | what is new, changed or gone in a branch, at any time |
| merge | three ways, file by file and line by line; a conflict is a result, never a lost file |
| hide | leave out of a branch what this program is not to see |
| clean up | drop what no branch and no kept version needs |

## What it does not

- It is not a file system on a disk, and it does not see each read and write: it compares before and after.
- It does not decide who may see what, or when to record. Whoever uses it does.
- It does not replace git. Git works in a branch as anywhere and notices nothing.

## Its parts

| Part | What it is |
|---|---|
| `luban.xfs` | the library: contents, trees, versions, branches, merging |
| `luban-overlay` | a small Linux program that makes a branch in two milliseconds; without it a copy does the same, slower |
| `luban.xfs-serve` | the file service: gives a directory or a version to a virtual machine |

## Where it stands

```
luban ──> xfs ──> openkal
```

It knows nothing of [subos](https://github.com/luban-os/subos) (environments),
[mvm](https://github.com/luban-os/mvm) (machines) or [ohal](https://github.com/luban-os/ohal) (devices);
Luban puts them together.

## The name

This is not Linux's XFS. It installs no command that begins with `xfs_`, and its mounts are shown as
`luban-xfs`.

## License

Apache-2.0.
