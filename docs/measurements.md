# What it costs

## What was measured

50,000 files of 1 KiB in 500 directories, each file of its own contents, recorded and branched; as the code is, and as
it was at commit `3eb2a2a`, where a record that changed nothing still asked the store about every file and every
version was laid out in full.

On an Intel i9-13900K (32 threads), 64 GB, an NVMe drive with ext4, Linux 6.8, an optimised build, not pinned, while
other work kept the machine's load average between 19 and 33. The two builds ran the same cases one after the other,
twice. Each time is the median of 5 calls, given for both runs; the machine was not otherwise idle, and two runs differ
by up to two and a half times.

| Operation | at `3eb2a2a`, ms | now, ms | Flushes now |
|---|---|---|---|
| first record: every content is new to the store | 613, 656 | 543, 580 | 2 |
| record, nothing changed | 370, 205 | 33, 33 | 0 |
| record, nothing changed, the store newly opened | 286, 195 | 46, 47 | |
| record, one file changed | 352, 259 | 127, 122 | 2 |
| derive, a copy | 396, 374 | 325, 369 | 2 |
| derive, kept apart, over a version already laid out | 11, 3 | 8, 3 | 2 |
| lay out a version one file apart from the last | 417, 277 | 1.9, 1.8 | 0 |
| derive, kept apart, of a version one file apart | 560, 350 | 18, 25 | 2 |
| derive, kept apart, over one laid out, the store newly opened | | 62 | 2 |
| changes, none, of a branch kept apart | 217, 177 | 60, 68 | 0 |
| commit, one file changed | 929, 371 | 196, 171 | 4 |

Flushes are the calls of the system that flush, counted from outside (`strace`) while one operation runs, on a tree of
200 files.

**Where the system says which names were changed** (`kal_fs_apart_begin`, openkal 0.27.6), a branch kept apart is looked at
there alone. The same image and the same 50,000 files on the same computer, load average between 13 and 21, under a loader
without the operation (okrun 0.10.0) and under one with it, one after the other, twice; medians of 5 calls.

| Operation | without it, ms | with it, ms |
|---|---|---|
| changes, none, of a branch kept apart | 56, 57 | 2.8, 3.1 |
| commit, one file changed | 199, 164 | 10.6, 10.9 |

**Where a copy was made beforehand** (`Scope::prepare`), 2,000 files of 1 KiB on GitHub's machines of four systems, as an image; medians of
5 calls, ms. The time to make the spare copy is that of a copy, and nobody waits for it.

| Operation | Linux x86_64 | Linux aarch64 | macOS | Windows |
|---|---|---|---|---|
| derive, a copy | 78 | 113 | 280 | 1,048 |
| derive, a copy, with a spare one there | 36 | 83 | 90 | 142 |
| derive, kept apart, over a version already laid out | 2 | 3 | 28 | a copy |

What still costs what the project holds, and not what changed: every record of a directory that is not a branch kept apart,
and `changes` and commit of one where the system does not say what was changed, look at every directory and file; a
record or commit that finds a change looks until two looks agree and writes the note of the whole directory again; the
first version of a scope is laid out in full; and once after a store is opened, the laid out version under the next
layer is looked at file by file, on several threads (the row of the store newly opened, measured later on the same computer).

## Merges people made

The merges in the histories of cargo, helix, rustup, tauri, npm, babel, poetry, bat, html5ever and mdBook in which both sides
changed the same JSON, TOML or lock file: 1,842 files. Each was joined by its lines (`git merge-file`) and by what it says
([plugins/data](../plugins/data/)), and what came of it compared with what was committed, as the format reads it.

| Files | by line: the same, another, not readable, asks | by what they say: the same, another, not readable, asks |
|---|---|---|
| `*.json` | 342, 1, 0, 499 | 401, 13, 0, 428 |
| `*.toml` | 430, 2, 2, 272 | 477, 14, 0, 215 |
| `Cargo.lock` | 223, 2, 0, 57 | 225, 5, 0, 52 |
| `package-lock.json`, `poetry.lock` | 3, 0, 0, 8 | 3, 0, 0, 8 |

"Another" is where people took what neither side had, or what one of the two had changed: so in all 27 of the JSON and TOML
files, as a second program tells that reads the three as data, and in the five package lists, which were read one by one. The
comparison is what found three defects of the plugin that cases made by hand and by chance had not: a table that went to
another item, a package whose version is part of its name, and a dependency kept twice.

## How to repeat it

```bash
mcpp test --profile release bench --message-format json    # each case states its metrics
```

The cases are in `tests/bench/bench.cpp`, with 2,000 files so that they end in a few seconds with every run of
the tests; `kFiles` there is the number of files.

Of merges: a directory with one for each (`base`, `ours`, `theirs`, `result`, `git`, `about`), and the image of
`plugins/data/tests/test_merges.cpp` started with `XFS_MERGES=<directory>`.

## Large files

Every content is named by its SHA-256, by the processor's own instructions since January 2027. Recording into a new store on Linux (i9-13900K, an NVMe disk),
medians:

| | Before | Since |
|---|---|---|
| a build's output, 4,174 files of 662 MB together | 1.93 s, 3.06 s of processor | 1.62 s, 1.29 s of processor |
| four files of 200 MB | 3.49 s | 1.87 s |

An image on AArch64 cannot ask which instructions its processor has, and takes the rounds written out.
