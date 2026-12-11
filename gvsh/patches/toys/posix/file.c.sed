# a stat or lstat chosen as a function pointer is the host's: call them by name (vfs/redirect.h)
s/(FLAG(L) ? stat : lstat)(name, &sb)/(FLAG(L) ? stat(name, \&sb) : lstat(name, \&sb))/
