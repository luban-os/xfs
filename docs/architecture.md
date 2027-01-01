# Architecture

xfs answers which versions of a directory there are, how they differ and how they merge, for a program that lets
others work on a directory which stays as it is until their changes are taken. The one idea: a version is data, a
branch is a directory made from one, and what changed is found by comparing the two, never by intercepting writes.

## The problem

- A directory in use must give a version of one moment, without the writer's help, or say that there is none.
- Changes are found without having seen a write, and without reading every file every time.
- A branch of a large tree must not cost a copy of it, and must still be a directory to every program.
- Others may put a link where a directory was, and the process may end at any step.

## The model

| Term | Definition |
|---|---|
| store | a directory that holds every object once, under the SHA-256 of its bytes, and the names of versions |
| scope | the history of one directory in a store, with `Rules`: what is skipped, carried, or alone recorded |
| version | a tree, at most two parents, a time and a label (`Version`) |
| tree | one directory as data: names, kinds, sizes, times, the right to execute and the ids of what is in them |
| branch | a name that holds a version, and moves only from the value its writer states |
| working directory | the writable directory of a branch: a copy, or kept apart from a version laid out to be read |

## Parts

Each line uses only lines below it. `import luban.xfs;` brings all but `names` and `serve`, which are used without a
history and are imported by their names.

```
store
work, merge, disk
spare
laid, writeback, pack, bundle
record
history, compare
storage, tree, rules
content, files            serve
error                     names
openkal
```

| Part (`luban.xfs.*`, in `src/`) | What it answers | Uses |
|---|---|---|
| `store` | what a caller opens and asks: `Store`, `Scope`, `collect` | work, merge, writeback, disk |
| `work` | a branch being worked on: derive, commit, discard; `freeze` | laid, writeback, record, compare, rules |
| `laid` | a version laid out to be read: all of it, or one layer over the last full one | record, history, compare |
| `merge`, `writeback` | two versions made one; a version written into a directory | record, history, rules |
| `record` | what a directory holds now (`snapshot`) | history |
| `history`, `compare`, `rules` | versions and names that move; what differs; which paths count | storage, tree |
| `bundle` | versions with all they hold as one row of bytes, written and taken | history |
| `storage`, `disk`, `pack` | where objects are kept: the interface and memory; a directory; packs | files, content |
| `files`, `tree`, `content`, `error` | names beneath a directory; the data; failures | names, openkal |
| `names` | opening by name from directory to directory, never through a link | openkal |
| `serve` | a directory, or several by name, presented over FUSE as bytes: to a VM's device, say | names, openkal |

## How it goes

1. `Scope::record` takes the directory as a version, the next after the last record of the scope.
2. `Scope::derive` makes a branch at a version and its directory; the worker writes in `directory()`.
3. `WorkingDirectory::commit` records what changed and moves the branch; `changes()` only lists it.
4. `Scope::merge` (`merge_trees`) joins two versions over their base, by file, and by line (`merge_lines`) in text
   files of at most 8 MiB. Conflicts are listed with all three sides, and the merged tree has ours. A side that is
   preferred decides the lines and files both changed, and no others. A caller may give a function that is asked first
   (`Settled::join`): it makes the file of the three, says that it does not join, or that it does not know it, and then the
   lines decide. [`merging`](../merging/) describes that function as an interface for plugins, and
   [`plugins/data`](../plugins/data/) is one; xfs itself opens no plugin.
5. `Scope::write_back` records what the target holds, then refuses, changing nothing, if a path that has to change
   is not as expected. New files are staged inside the directory and renamed into place. Which files are moved out of
   the way for that is written down first, and `put_right` gives them their names back where the writing was ended
   between the two: before a directory is recorded, and before it is written again. It is the store that says so
   (`writing/<scope>/<name>`), never the directory: a repository may come with one of such a name, which is any other.
6. `Store::collect` removes what no name and no working directory needs; `Store::forget` lets go of a directory. A
   laid out version that no branch or program reads goes too, unless the caller has it kept (`Keeping`): for each
   scope and each selection of names, the full one laid out last and the layer on it used last, while they are no
   older than `age`, take no more than `bytes` together, nor than `of_free_percent` of what the volume has free without
   them, the least lately used going first. xfs has no limits of its own: without them nothing is kept. `Store::laid_out` says what there is
   and what would stay, removing nothing.
7. `Scope::bundle` writes versions, the ones before them and all they hold as one row of bytes, without what the other
   store is said to have; where they are to go `alone`, without the ones before them. `Scope::unbundle` takes at most so many bytes, checks every object against its name and that
   nothing it names is missing, and only then gives a version a name. Whoever carries the bytes is not xfs's matter.

A file that whoever records may not read is left out of the version, and noted.

A `serve::Server` answers about one directory, or (`Server::several`) about those a caller adds and removes by name while
it serves. The top of several is nothing on a volume: nothing is made or renamed there, and nothing is moved or linked
from one directory into another. `remove` waits for the requests that are walking directories, so that the caller may
close what it gave; what was open in it answers "not there" from then on.

How a change is noticed: `snapshot` (`record.cppm`) lists every directory, on several threads, and reads only the files
whose size, times, identity or right to execute differ from what was noted when they were last read (`Cache`). A file
modified within the last moments is noted nowhere and read again (`recent`, `still`). `record` and `commit` look again
until two looks agree, at most 8 times, then fail with `Cause::changing`. `changes()`, and `record` or `commit` of a
directory as it last was, look once.

In a branch kept apart only some names are looked at, where the system says which were changed (`touched`,
`src/optional/`): those, and those at which the version that was laid out and the branch's present base differ, since of a
name that was made, committed and removed again the system keeps nothing. All the rest is as the base has it. The operation is
taken weakly: under a loader that is older than it everything is looked at, with the same result.

What a change costs: a `record` that finds what the last one recorded (`Known`) returns its version; no file is read,
nothing is asked of the store about contents, no tree is made and nothing is written. Where something differs, only the
directories on the way to it are made into trees again (`trees_anew`), in `record` and in `commit`. An open `Store`
keeps the last record of each scope in memory, and uses it only while the store still names that version as the last
and nothing it holds has turned out damaged. `Store::work()` counts what was done.

How a branch is made (`WorkingDirectory::derive`): a version of at most `kCopiedFiles` files and `kCopiedBytes`
bytes is copied into `files/`. A larger one is laid out under `frozen/` to be read, and `kal_fs_dir_apart` gives a
directory over that whose changes stay in `kept/`; where that is not offered, it is copied. A caller may ask for
either `Way`.

A copy can be made beforehand (`Scope::prepare`, `spare.cppm`): one for a scope, which the next branch that is to be a copy
takes by a rename. It is looked through first, and what is not as the branch is to have it is removed or written, so that the
branch holds what a copy from the store would. [Its form](store.md#a-spare-copy).

How a version is laid out (`lay_shown`, `laid.cppm`): the first time all of it. A later one, where at most
`kLayerNames` (2,000) names and at most a tenth of all differ from the last one of the scope that was laid out in full,
is one layer over that: a directory of its own made with the same `kal_fs_dir_apart`, into which only what differs is
written. A layer stands on a full one, never on a layer, because Linux's overlay stacks two at most and the branch
itself is the second. Where the system takes no layer (the store lies on an overlay, say), the version is laid out in
full. A layer says by a mark that it is whole, and one without is not read. The store holds the last layers it used
open; a program that still reads through one, started before the store was opened, keeps it to itself, and a branch
that needs the same is given another of the same contents.

## Decisions

| Decision | Because | Instead of |
|---|---|---|
| Compare a directory with its version | it holds however the directory was made and whatever wrote it | hooks |
| The system's account says where to look, never what changed | what is there is read and compared as ever; a mark that is not understood means a look at everything | taking the account for the changes |
| Copy a small version even where apart is offered | in a copy no rename fails, `git mv` neither | always apart |
| A spare copy only where a caller asks for one | it takes the room of the directory once more, and only a volume that is slow to make files repays that | always, or never |
| A layer over the last full version | laying out costs what changed, and a branch over it is as any other | layers on layers |
| Contents, trees, version, then the name | an end at any step leaves every name at a whole version | repair |
| A conflict is a value beside a whole tree | every side can still be had | markers in files |
| What a file says is judged by a function the caller gives | a list of packages has more sense than its lines, and formats come and go; the function has bytes and gives bytes | formats known to xfs |
| The caller gives other contents for files (`Filter`) | the originals are nowhere the branch reaches | hiding reads |
| What is removed is opened up for its owner first where that is refused | a language closes its cache of what it fetched, and a run's directory could never be removed | leaving it, and saying so |
| A server lets a client keep a directory's name for a second, and nothing else of what may change | a path is walked name by name, and each would be a request; what has the name then is what answers | keeping nothing, or files' names too |
| Ask what the volume does, never which system | one image runs on every system | `#ifdef` |

The store's format and the order of writing are in [store.md](store.md), costs in [measurements.md](measurements.md).

## What holds it

The CI gate (`mtest gate`) fails when a requirement of `tests/ledgers/requirements.txt` has no passing case.

| Guarantee | Requirement, or check, and where |
|---|---|
| A record is of one moment, or says the directory is changing | `XFS-RECORD`, `tests/e2e/recording.cpp` |
| A commit records exactly what changed | `XFS-CHANGES`, `tests/e2e/deriving.cpp`, with work at random (`XFS_RANDOM_SEEDS=<first>-<last>`) |
| An end at any step leaves every name at a whole version | `XFS-STORE-ORDER`, `tests/e2e/storing.cpp` |
| Only what is as expected is written over, and it can be had again | `XFS-WRITE-BACK`, `tests/e2e/joining.cpp` |
| An end at any point of a writing leaves every file its name | `XFS-WRITE-BACK-ENDED`, `tests/e2e/joining.cpp` |
| A layer holds what a full one would | `XFS-LAYER`, `XFS-LAYER-HELD`, `tests/e2e/layering.cpp` |
| What the caller has kept stays within its limits, and nothing in use goes | `XFS-KEEP`, `tests/e2e/layering.cpp` |
| A program works in a branch over a layer | `XFS-LAYER-PROGRAM`, `tests/e2e/layering.cpp` |
| A link put in the way leads nowhere outside | `XFS-NO-WAY-OUT`, `tests/e2e/leading.cpp` |
| What came in a bundle is what was sent, or nothing has a name | `XFS-BUNDLE`, `tests/e2e/bundling.cpp` |
| Whoever knows a file joins it, and lines decide where nobody does | `XFS-MERGE-JOIN`, `tests/e2e/joining.cpp`; the plugin's own cases, `plugins/data/tests/` |
| Collecting removes nothing that is needed | `XFS-COLLECT`, `tests/e2e/joining.cpp` |
| Layers, dependencies, no platform code | `tools/lint.py` |

## Limits

- Not held: owners, permissions but the right to execute, extended attributes, sockets, pipes, hard-link relations.
  A file that `write_back` or a commit puts in the place of another is given that one's owner and permissions, where the
  system can do so (`KAL_RENAME_KEEP_ACCESS`, openkal 0.27.6); elsewhere it has those of a new file.
- Where a volume tells no time of its own of a change, a rewrite that keeps size and modification time is not seen.
- `write_back` is not atomic over files (ask again to finish one). A store takes one writer and needs file locks.
- What is not flushed, and the two things done by name alone, where a link can slip in: [store.md](store.md).
- Kept apart: an overlay on Linux (some volumes), a clone on macOS (APFS); Windows copies every branch. There a caller can have
  a copy made beforehand (`Scope::prepare`), at the price of its room; a branch then costs a look through it and what differs.
- A program started with a branch kept apart as its directory cannot ask for that directory's path on Linux
  (`getcwd` fails): the handle has no name there.
- What a client of a server makes for its owner alone (`0600`, `0700`), or says to be so, is told back to it as that for as
  long as the server is there: `ssh`, `gpg` and databases look. On the volume it has the rights of any new file, and
  no other permission is kept.
- Of several served directories, a symbolic link is answered as it is: a client resolves a relative one in its own
  tree, where another of them lies beside. What a client has cached of a removed one stays in its cache.
- On Windows the volume records no right to execute: a file keeps the one xfs last knew.
- A branch leaves out, and reports (`unplaced`), names a volume cannot hold, such as two differing only in capitals.
