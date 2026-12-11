# a stat or lstat chosen as a function pointer is the host's: call them by name (vfs/redirect.h)
s/(i == 12 ? stat : lstat)(args\[0\], &st1)/(i == 12 ? stat(args[0], \&st1) : lstat(args[0], \&st1))/
s/(i == 12 ? stat : lstat)(args\[2\], &st2)/(i == 12 ? stat(args[2], \&st2) : lstat(args[2], \&st2))/
s/((i<2) ? lstat : stat)(args\[1\], &st)/((i<2) ? lstat(args[1], \&st) : stat(args[1], \&st))/
