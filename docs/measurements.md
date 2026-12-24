# What it costs

## What was measured

10,000 files of 1 KiB in 100 directories, each file of its own contents, recorded and branched.

On an Intel i9-13900K (32 threads), 64 GB, an NVMe drive with ext4, Linux 6.8, an optimised build pinned to
8 threads, while other work kept the machine's load near 30. Each time is the median of 5 calls, given for two
runs; the machine was not otherwise idle, and the two differ by up to half.

| Operation | ms | Flushes | What it is |
|---|---|---|---|
| first record | 165, 238 | 2 | every content is new to the store: one pack, and the name that holds it |
| record again | 63, 97 | 0 | nothing changed |
| derive, a copy | 100, 130 | 2 | a new branch: its record and its state; no file of it is flushed |
| derive, kept apart | 10, 11 | 2 | a new branch over a version already laid out |
| lay a version out | 77, 95 | 0 | once for a version, before its first branch kept apart |
| changes, none | 57, 93 | 0 | |
| commit, one file changed | 128, 186 | 4 | looks through the directory until two looks agree |

One flush of 200 bytes takes 4 ms on this drive: the two that a derive waits for are most of what one kept
apart costs.

## How to repeat it

```bash
mcpp test --profile release bench --message-format json    # each case states its metrics
```

The cases are in `tests/bench/bench.cpp`, with 2,000 files so that they end in a few seconds with every run of
the tests; `kFiles` there is the number of files. Flushes are counted from outside, as the calls of the system
that the built program makes while one operation runs.
