# xfs-merging

The interface of whoever joins the files it knows, described by [openidl](https://github.com/openlifa/openidl). By line is
how [xfs](../README.md) makes one of two versions of a file; a list of packages has more sense than its lines.

```cpp
struct Merging {
    virtual std::vector<std::string> names() const = 0;    // of the files it knows
    virtual Made join(const Sides& sides) = 0;             // three versions of one: joined, a clash, or unknown
};
```

A plugin that has it is one image for every system ([plugins/data](../plugins/data/)). It is given bytes and gives bytes: no
file, no network. Whoever runs it falls back to the lines where it says `unknown`, ends, or takes too long.
