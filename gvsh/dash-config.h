/* dash-config.h - what dash's configure would find, for the hosts gvsh is built on (Linux with
 * glibc, macOS).  Included before every dash source file (-include), after vfs/redirect.h. */
#define PACKAGE "dash"
#define PACKAGE_NAME "dash"
#define PACKAGE_VERSION "0.5.12"
#define PACKAGE_STRING "dash 0.5.12"
#define VERSION "0.5.12"
#define SMALL 1                 /* no line editing (libedit) */
#define WITH_LINENO 1
#define STDC_HEADERS 1
#define HAVE_ALLOCA_H 1
#define HAVE_BSEARCH 1
#define HAVE_DECL_ISBLANK 1
#define HAVE_FACCESSAT 1
#define HAVE_FNMATCH 1
#define HAVE_GETPWNAM 1
#define HAVE_GETRLIMIT 1
#define HAVE_INTTYPES_H 1
#define HAVE_ISALPHA 1
#define HAVE_KILLPG 1
#define HAVE_PATHS_H 1
#define HAVE_SIGSETMASK 1
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STPCPY 1
#define HAVE_STRINGS_H 1
#define HAVE_STRING_H 1
#define HAVE_STRSIGNAL 1
#define HAVE_STRTOD 1
#define HAVE_STRTOIMAX 1
#define HAVE_STRTOUMAX 1
#define HAVE_SYSCONF 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_UNISTD_H 1
#define SIZEOF_INTMAX_T 8
#define SIZEOF_LONG_LONG_INT 8
#ifdef __linux__
#define HAVE_ALIAS_ATTRIBUTE 1
#define HAVE_MEMPCPY 1
#define HAVE_STRCHRNUL 1
#define HAVE_ST_MTIM 1
#endif
/* 64-bit hosts: the 64-bit file interfaces are the plain ones */
#define stat64 stat
#define lstat64 lstat
#define fstat64 fstat
#define open64 open
#define dirent64 dirent
#define readdir64 readdir
