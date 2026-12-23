# The store, and what is in it

## The directory

| Path | What it holds |
|---|---|
| `format` | `luban-xfs-store 1` and a line's end. A higher number is refused, and the message says to upgrade |
| `lock` | locked for as long as the store is open: one writer at a time |
| `objects/sha256/<2>/<62>` | contents, each once, under the SHA-256 of its bytes |
| `trees/sha256/<2>/<62>` | directories, as below |
| `versions/sha256/<2>/<62>` | versions, as below |
| `scopes/<scope>/<branch>` | the version a branch holds |
| `recorded/<scope>` | the version of the last record |
| `before/<scope>` | what a directory held before a version was written into it |
| `kept/<scope>/<name>` | a version kept by name |
| `cache/<scope>` | what files looked like when last read. It only saves reading, and may be removed |
| `rules/<scope>` | how many of the last versions of a chain are kept; absent: all |
| `work/<scope>/<branch>/` | a working directory and its state |
| `frozen/<tree>/` | a version laid out to be read. It may be removed and is made again |
| `tmp/` | what is being written. It is emptied when the store is opened |

A store is made in an empty directory; a directory that holds something else is refused.

`<scope>`, `<branch>` and `<name>` are written with `a`-`z`, `0`-`9`, `-` and `_` as they are and every other
byte as `%xx`, so that two names differ on a volume that ignores case.

The files under `scopes`, `recorded`, `before`, `kept`, `cache` and `rules` hold `<length>`, a line's end and
`<length>` bytes; a version is named by `sha256:<64 hex digits>`. Such a file is written as `<name>.new`,
flushed and renamed. When `<name>` is absent, a whole `<name>.new` is read in its place.

## The order of writing

Contents, then trees, then the version, and the name that holds it last. Each file is flushed before anything
names it. A name moves only from the value its writer states. What is added holds off collecting until it is
named. An end at any step leaves every name at a whole version; what nothing names is removed by collecting.

openkal has no flush of a directory: that a new name outlasts a loss of power is the volume's part.

## A tree

A tree is one directory, as text:

```
luban-xfs-tree 1
<kind> <run> <size> <time> <contents> <length> <name>
```

- `kind`: `f` a file, `d` a directory, `l` a link.
- `run`: `x` for a file that may be executed, otherwise `-`.
- `size`: bytes of a file or of a link's target; 0 for a directory.
- `time`: when a file was last modified, in nanoseconds since 1970; 0 for a directory and a link.
- `contents`: of a file the name of its bytes, of a link the name of its target, of a directory of its tree.
- `length`, `name`: the name's length and its bytes, which may be any but `/` and zero.

The names are in the order of their bytes. There is one way to write a directory, so equal directories have
equal names.

## A version

```
luban-xfs-version 1
tree <tree>
parent <version>          (none, one or two lines)
time <nanoseconds since 1970>
label <length> <label>
```

## A working directory

`work/<scope>/<branch>/` holds `files/`, which is the directory given to who works in it; `lock`; `index`,
what each file looked like when it was placed, which only saves reading; and `state`:

```
luban-xfs-work 1
ready <0|1>                  0 while it is being made or removed
base <version>               what it is compared with
pending <version|->          what a commit was about to move the branch to
<list> <length> <item>       one line for each item
```

`<list>` says which list an item is of: `s` names not recorded, `c` carried and not recorded, `o` the only
names recorded, `u` hidden, `r` read-only, `O` the only names shown, `x` names of the version that this volume
could not hold.
