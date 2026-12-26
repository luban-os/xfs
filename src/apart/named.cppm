// luban.xfs.apart: the operation that says which names of a directory whose changes are kept apart were changed (openkal 0.27.6). An
// image, and a program for Linux, imports it weakly: it is null where the loader or the implementation has none. Once the group
// of openkal this is built for has it, the call is made by its name and this file goes, and the other one beside it.
export module luban.xfs.apart;

import openkal.fs;
import openkal.types;

extern "C" {
[[gnu::weak]] int kal_fs_apart_begin(kal_dir kept, const char* at, kal_uintptr length, kal_uintptr* iterator);
[[gnu::weak]] int kal_fs_apart_next(kal_dir kept, kal_uintptr* iterator, char* name, kal_uintptr capacity, kal_uintptr* length, int* what);
}

export namespace luban::xfs::apart {

using Begin = int (*)(kal_dir, const char*, kal_uintptr, kal_uintptr*);
using Next  = int (*)(kal_dir, kal_uintptr*, char*, kal_uintptr, kal_uintptr*, int*);
Begin begin() { return &kal_fs_apart_begin; }
Next  next() { return &kal_fs_apart_next; }

}  // namespace luban::xfs::apart
