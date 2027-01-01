# The store, and what is in it

## The directory

| Path | What it holds |
|---|---|
| `format` | `luban-xfs-store 2` and a line's end. A higher number is refused, and the message says to upgrade |
| `lock` | locked for as long as the store is open: one writer at a time |
| `packs/<closed>-<random>.pack` | the objects of at most 64 KiB, many to a file, as below |
| `objects/sha256/<2>/<62>` | contents of more than 64 KiB, under the SHA-256 of their bytes |
| `trees/sha256/<2>/<62>` | directories of more than 64 KiB, as below |
| `versions/sha256/<2>/<62>` | versions of more than 64 KiB, as below |
| `scopes/<scope>/<branch>` | the version a branch holds |
| `recorded/<scope>` | the version of the last record |
| `before/<scope>` | what a directory held before a version was written into it |
| `kept/<scope>/<name>` | a version kept by name |
| `cache/<scope>` | the last record of a directory as it was looked at. It only saves work, and may be removed |
| `rules/<scope>` | how many of the last versions of a chain are kept; absent: all |
| `work/<scope>/<branch>/` | a working directory and its state |
| `frozen/<tree>/`, `frozen/<tree>-<part>/` | a version laid out to be read, all of it or what a branch is shown |
| `frozen/<tree>+<full>+<what>-<random>/` | a version as one layer over the laid out `frozen/<full>` |
| `laid/<scope>/<what>/<name>` | what is noted of `frozen/<name>`: what it holds and when it was last used |
| `tmp/` | what is being written. It is emptied when the store is opened |

A store is made in an empty directory; a directory that holds something else is refused. A store of format 1,
which has no packs, is opened as it is and said to be of format 2 before anything is added.

`<scope>`, `<branch>` and `<name>` are written with `a`-`z`, `0`-`9`, `-` and `_` as they are and every other
byte as `%xx`, so that two names differ on a volume that ignores case.

The files under `scopes`, `recorded`, `before`, `kept`, `cache`, `rules` and `laid` hold `<length>`, a line's end and
`<length>` bytes; a version is named by `sha256:<64 hex digits>`. Such a file is written as `<name>.new`,
flushed and renamed. When `<name>` is absent, a whole `<name>.new` is read in its place.

## Packs

Contents, trees and versions are objects, each kept once and called by the SHA-256 of its bytes. A pack is

```
luban-xfs-pack 1
<the bytes of each object, one after another>
<shelf> sha256:<64 hex digits> <offset> <length>        (one line for each object)
luban-xfs-pack-end <offset of those lines, 20 digits> sha256:<64 hex digits of those lines>
```

with `<shelf>` `o` for contents, `t` for a tree and `v` for a version. What one operation adds is appended to a
file in `tmp/`; its lines and its end are written, it is flushed once and renamed into `packs/`. A pack that
holds 64 MiB of objects is closed in the same way and another begun. When a store is opened the ends of all
packs are read; of two copies of an object, the one in the later pack is read.

A file in `packs/` whose end does not agree with its lines is not whole and holds nothing; collecting removes
it. A pack whose first line states a higher number is refused like a store of a later format.

Collecting writes anew, into new packs, what is still wanted of each pack of which less than half of the
bytes are wanted, and removes the old one once the new one is on the disk. A pack that is being read stays.

## The order of writing

Contents, then trees, then the version, and the name that holds it last. What an operation adds is on the disk
before anything names it: a pack or a larger object is flushed, then a name is written and flushed. A name
moves only from the value its writer states. What is added holds off collecting until it is named. An end at
any step leaves every name at a whole version; what nothing names is removed by collecting.

`cache/<scope>` is

```
luban-xfs-record 1
version <version>                  the record it is of; it is used whole only where that is still the last
entries <n>                        how many names the version holds
d <length> <path>                  a directory
l <target> <size> <length> <path>  a link
files
<one line for each file whose size and times tell it, as in a working directory's index>
```

It is written when the record or what it notes of a file changes, and removed when something the store holds is found
damaged, so that the next record reads every file again.

`cache/` and `index` are not flushed: they only save reading. A file is taken for unchanged when its size,
its time of modification, its identity and, where the volume tells it, the volume's own time of its last
change are what they were; what was changed within the last moments is read again. A directory in which nothing
differs from what was last recorded is looked at once; any other, until two looks agree.

## What is not flushed

The files of a working directory that is a copy, and of a laid out version, are not flushed: they are made
from what the store holds. After a loss of power a working directory made shortly before may hold files that
are short or empty, which a commit would record as changes; discarding it and deriving again restores them.
In one kept apart, what was written in the last seconds may be short or empty after a loss of power, also where a program
flushed it: the environment does not state that a flush there reaches the device (`KAL_FS_PROP_DURABLE_FLUSH`). A
commit flushes what it takes, and what it took outlasts a loss of power.
A laid out version made before the store was opened is checked against the version before it is used again,
and what is short or missing is laid again.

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

`work/<scope>/<branch>/` holds `lock`; `state`; `index`, what each file looked like when it was placed, which
only saves reading; and the directory that is worked in, in one of two forms:

- a copy: `files/`, which is the directory given to who works in it;
- kept apart: `kept/`, what the environment keeps of the changes (openkal's `kal_fs_dir_apart`), over a laid
  out version that is only read. The directory given to who works is a handle, which has no name in the
  store and is made again from the two when the branch is opened. Of files that share their contents in a
  laid out version, one at most shares them with the store, so that writing one does not write another.

A copy is a directory like any other. In a branch kept apart an environment may refuse to rename a directory
of the version, as between two volumes: `mv` copies then, `git mv` fails. So a version of at most 20,000 files
and 256 MiB is copied, which takes some tenths of a second, and a larger one is branched apart where the
volume states that it keeps changes apart. Who makes the branch may ask for either.

```
luban-xfs-work 1
ready <0|1>                  0 while it is being made or removed
base <version>               what it is compared with
pending <version|->          what a commit was about to move the branch to
apart <time> <laid>          only of a branch kept apart: when it was made, and `frozen/<...>` it reads
g <from> <as> <length> <path>   a file that was given other contents: what it was given from, and those;
                                one for each time, the last at the end
<list> <length> <item>       one line for each item
```

A caller may give a branch other contents for files it names (`Store::scope`, with a filter). The branch is laid
out with what the caller answers, so what a file was given from is nowhere the branch reaches, and before a change
of such a file is compared or recorded the caller turns it back. Collecting keeps both.

While somebody has the handle of a branch kept apart, the branch cannot be made again from the two. Who opens it
then gives the handle back (`Scope::working`).

`<list>` says which list an item is of: `s` names not recorded, `c` carried and not recorded, `o` the only
names recorded, `u` hidden, `r` read-only, `O` the only names shown, `x` names of the version that this volume
could not hold. An item that begins with `!` takes what it names out of its list.

The name of a laid out version is its tree, followed where not all of it is shown by `-` and 16 hex digits
of the SHA-256 of the names left out. Collecting removes those that no branch or program reads, but for what the
caller has kept for the next laying out, whose trees stay with them; they are made again when asked for.

A layer's directory holds `kept/`, what the environment keeps of its changes, and the empty file `ready`, which is
made after the last name that differs: without it the layer is not read. Its name says the tree it shows, the full one
it stands on, and in `<what>` which selection of names it is of. A branch names the layer it reads in `apart`; when
that one is held by another program or is not whole, opening the branch names another of the same contents there.
What a layer stands on is collected no sooner than the layer, and a layer that a program still reads through stays.

`laid/<scope>/<what>/<name>` is one line, `<what> <tree> <names> <bytes> <made> <used>`: the selection, the tree, how many
names are shown, about how many bytes it takes, and two times in nanoseconds since 1970. It only saves work.

## A spare copy

`spare/<scope>/` holds a copy of a version made before anybody asked for it (`Scope::prepare`): `lock`, `files/`, `index`
as a working directory has it, and `state`:

```
luban-xfs-spare 1
made <wall> <running>        when it was finished, by the clock of the day and by the one that begins anew with the system
tree <tree>                  what it shows, as a branch is given it
what <digest|->              which selection of names it is of
bytes <n>                    about what it takes
```

Without `state` it is not finished, and nothing of it is used. The next branch that is to be a copy takes it: `state` is
removed, `files/` becomes the branch's under that name, is looked through as a working directory is, and each name that is not
as the branch is to have it is removed or written. So it may be of an earlier version, of another selection of names, or have
been changed by somebody: the branch holds the same as one copied from the store. Where the two times say that the system may
have started anew since it was finished, its files are read as well: nothing of it was waited for, and a loss of power can leave
a file of the right size and time with other bytes.

Nobody waits for one. Where it is being made, where the system refuses it another name because somebody has a file of it
open, or where anything of it is wrong, the branch is copied from the store.

How much it takes is known before a file of it is written: one that would be more than the caller keeps (`Keeping`), or than the
volume has free, is not made, and the one before it goes. It is removed with its scope (`Store::forget`), and `collect` removes one
whose scope is not there any more.

## Directories others write into

A directory that is recorded or written into, and a working directory, may be changed by others at any time, who may
put a link where a directory or a file was. Each directory on the way to a name is opened from the one above it and is
the one that has its name there; a file is opened the same way, by the system in one step where it can
(`KAL_DIR_NO_RESOLVE`, openkal 0.27.6). What a link leads to is not read, written or removed.

Two things are done by a name alone, between a look at it and a look after: the right to execute is given so everywhere,
and on Windows a new file is made so, also where a link leads to nothing. Whoever puts a link there in between has a file
elsewhere that may be executed, or an empty one, and nothing written into it.

## A bundle

Versions on their way from one store to another: text lines, and after each line of an object its bytes.

```
luban-xfs-bundle 1
holds <version>              one line for each version that was asked for
<o|t|v> <id> <length>        a content, a tree or a version, and its bytes; what something names comes before it
end <objects>
```

Whoever writes it leaves out what the other store is said to have: those versions, the ones before them, and what they hold.
It may leave out the ones before those it holds as well: a version stands without them, as it does where a store has collected them.
Whoever takes it says how many bytes it may have at most, computes every id again, and refuses a bundle in which an object
is not what its name says, something named is neither in it nor in the store, or anything comes after the end. The objects
that came before that was seen stay without a name, and the next `collect` removes them.
