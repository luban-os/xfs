// luban.xfs.optional where no name can be left open at a link: the operations are not asked for (named.cppm).
export module luban.xfs.optional;

import openkal.fs;
import openkal.types;

export namespace luban::xfs::optional {

using ApartBegin = int (*)(kal_dir, const char*, kal_uintptr, kal_uintptr*);
using ApartNext  = int (*)(kal_dir, kal_uintptr*, char*, kal_uintptr, kal_uintptr*, int*);
ApartBegin apart_begin() { return nullptr; }
ApartNext  apart_next() { return nullptr; }

using SetWritable = int (*)(kal_dir, const char*, kal_uintptr, int);
SetWritable set_writable() { return nullptr; }

}  // namespace luban::xfs::optional
