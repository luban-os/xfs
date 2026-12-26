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

What still costs what the project holds, and not what changed: every record of a directory that is not a branch kept apart,
and `changes` and commit of one where the system does not say what was changed, look at every directory and file; a
record or commit that finds a change looks until two looks agree and writes the note of the whole directory again; the
first version of a scope is laid out in full; and once after a store is opened, the laid out version under the next
layer is looked at file by file, on several threads (the row of the store newly opened, measured later on the same computer).

## How to repeat it

```bash
mcpp test --profile release bench --message-format json    # each case states its metrics
```

The cases are in `tests/bench/bench.cpp`, with 2,000 files so that they end in a few seconds with every run of
the tests; `kFiles` there is the number of files.
