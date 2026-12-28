# xfs-data

Two versions of a file made one by what they say, and not by their lines ([the interface](../../merging/)): JSON by its
members and items, TOML by its tables and keys, and lists of packages (`Cargo.lock`, `poetry.lock`, `uv.lock`, `xlings.lock`)
as the sets they are; `package-lock.json` and `mcpp.lock` are the first two.

- What only one side changed is taken from it; where both changed the same, it is a clash, or the side that is preferred has it.
- What is made is ours, letter by letter, but for what theirs changed: comments, order and spaces stay.
- It is read again before it is given. What cannot be told from the file alone is a clash: two sides that put another item in the
  same place of a list, a package that each took to another version, one that is needed and was removed.
- A file that does not read, or has a name twice, is `unknown`: whoever asked goes by the lines.

A plugin (`openkal.plugin`): `mcpp build --target x86_64-openkal` writes `libxfs-data.okso`, the same file for Linux, macOS and
Windows. How it does beside git on merges people made: [docs/measurements.md](../../docs/measurements.md).
