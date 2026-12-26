// luban.xfs.optional: the operations of openkal 0.27.6 that xfs uses where there are such. An image, and a program for Linux, imports
// them weakly: one is null where the loader or the implementation has none. Once the group of openkal this is built for has them,
// the calls are made by their names and this file goes, and the other one beside it.
export module luban.xfs.optional;

import openkal.fs;
import openkal.types;

extern "C" {
[[gnu::weak]] int kal_fs_apart_begin(kal_dir kept, const char* at, kal_uintptr length, kal_uintptr* iterator);
[[gnu::weak]] int kal_fs_apart_next(kal_dir kept, kal_uintptr* iterator, char* name, kal_uintptr capacity, kal_uintptr* length, int* what);
[[gnu::weak]] int kal_fs_set_writable_at(kal_dir base, const char* name, kal_uintptr length, int writable);
}

export namespace luban::xfs::optional {

// Which names of a directory whose changes are kept apart were changed.
using ApartBegin = int (*)(kal_dir, const char*, kal_uintptr, kal_uintptr*);
using ApartNext  = int (*)(kal_dir, kal_uintptr*, char*, kal_uintptr, kal_uintptr*, int*);
ApartBegin apart_begin() { return &kal_fs_apart_begin; }
ApartNext  apart_next() { return &kal_fs_apart_next; }

// Whether a node may be written, recorded.
using SetWritable = int (*)(kal_dir, const char*, kal_uintptr, int);
SetWritable set_writable() { return &kal_fs_set_writable_at; }

}  // namespace luban::xfs::optional
