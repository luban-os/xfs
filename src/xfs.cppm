// luban.xfs: the versions of a directory (README.md). `import luban.xfs;` brings every module below.
export module luban.xfs;

export import luban.xfs.content;      // what bytes are called
export import luban.xfs.tree;         // a directory as data
export import luban.xfs.compare;      // what differs between two directories
export import luban.xfs.error;        // what a failure says
export import luban.xfs.files;        // directories and files over openkal
export import luban.xfs.rules;        // which paths are recorded, seen or written
export import luban.xfs.storage;      // where a history is kept, and the one in memory
export import luban.xfs.pack;         // small objects, many to a file
export import luban.xfs.disk;         // a history in a directory
export import luban.xfs.history;      // versions and branches
export import luban.xfs.record;       // a directory taken as data
export import luban.xfs.laid;         // a version laid out to be read
export import luban.xfs.work;         // a branch being worked on
export import luban.xfs.merge;        // two versions made one
export import luban.xfs.writeback;    // a version written into a directory
export import luban.xfs.bundle;       // versions as one row of bytes
export import luban.xfs.store;        // a store and its scopes
