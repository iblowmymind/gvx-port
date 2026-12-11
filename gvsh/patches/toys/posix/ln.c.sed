# a stat or lstat chosen as a function pointer is the host's: call them by name (vfs/redirect.h)
s/((FLAG(n)||FLAG(T)) ? lstat : stat)(dest, &buf)/((FLAG(n)||FLAG(T)) ? lstat(dest, \&buf) : stat(dest, \&buf))/
