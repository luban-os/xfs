// luban.xfs.apart where no name can be left open at a link: the operation is not asked for (named.cppm).
export module luban.xfs.apart;

import openkal.fs;
import openkal.types;

export namespace luban::xfs::apart {

using Begin = int (*)(kal_dir, const char*, kal_uintptr, kal_uintptr*);
using Next  = int (*)(kal_dir, kal_uintptr*, char*, kal_uintptr, kal_uintptr*, int*);
Begin begin() { return nullptr; }
Next  next() { return nullptr; }

}  // namespace luban::xfs::apart
