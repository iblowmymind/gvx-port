/*
 * exec.h - what running a guest program means (the reorganization plan, section 5).
 *
 * One decision function, used by the runtime's exec* calls and by the shell bridge:
 *   1. the shells and awk Xerox scripts name (/bin/sh, /bin/csh, /usr/bin/awk ...): the
 *      host's interpreter (until gvsh replaces them);
 *   2. a guest path is resolved through the VFS;
 *   3. pinned, or a host-native executable: run it;
 *   4. a SPARC executable: its native twin in port-root (the release's file at its path,
 *      or a copy whose origin is a release file with a twin), else the native cache by the
 *      sha1 of the content (the release's, then the install's own), else a translation
 *      into the install's cache;
 *   5. a script ("#!" or no magic at all): its interpreter, with the script's guest path;
 *   6. a guest path the VFS does not have below /bin, /usr/bin, /sbin, /usr/sbin, /usr/ucb:
 *      the host's command of that name (until gvsh replaces them).
 */
#ifndef GVX_EXEC_H
#define GVX_EXEC_H
#include "vfs.h"
#include "layout.h"

enum gvx_exec_kind {
    GVX_EXEC_FILE = 1,      /* execve(path, argv) with argv unchanged */
    GVX_EXEC_TRANSLATE,     /* a SPARC program with no native code yet: src -> path */
    GVX_EXEC_SCRIPT,        /* the host interpreter path; the script is guest */
    GVX_EXEC_HOSTCMD,       /* a host command (shell, awk, a Solaris command name) */
    GVX_EXEC_PWD,           /* /bin/pwd: print the virtual working directory */
};
enum { GVX_INTERP_NONE, GVX_INTERP_SH, GVX_INTERP_CSH, GVX_INTERP_AWK, GVX_INTERP_KSH };
enum { GVX_VIA_NONE, GVX_VIA_LOWER, GVX_VIA_ORIGIN, GVX_VIA_CONTENT, GVX_VIA_CACHE, GVX_VIA_LOCALCACHE };

struct gvx_exec {
    int kind;
    int bridge;                     /* the new program is a host program that needs the
                                       guest's view of the file system (the shell bridge) */
    int via;                        /* SPARC programs: how the native code was found */
    char guest[VFS_PATH_MAX];       /* the program's canonical guest path */
    char path[VFS_PATH_MAX];        /* host file to execute (translate: the output) */
    char src[VFS_PATH_MAX];         /* translate: the host file with the SPARC program */
    char sha1[41];
    int interp;                     /* GVX_INTERP_* of a script or host command */
    char interp_arg[256];           /* a script's "#!" argument ("-f") */
};

/* Decide.  Returns 0, or -1 with errno (ENOENT, EACCES, ENOEXEC, ...).  v and L may be NULL
   (no session: host paths). */
int gvx_exec_resolve(struct vfs *v, const struct gvx_layout *L, const char *path, struct gvx_exec *x);
/* The argument vector for the new program: argv[0] stays the caller's; scripts get
   [interp, (interp_arg), script guest path, argv[1..]]; "sh -c CMD" gets Solaris Bourne
   shell semantics (a failing cd ends a non-interactive shell).  out has room for max
   entries including the NULL; strings point into argv, x or static storage.
   Returns the number of arguments, or -1 (E2BIG). */
int gvx_exec_argv(const struct gvx_exec *x, char *const argv[], char **out, int max);
/* Execute a guest program as execve(2) does (returns only on failure, with errno):
   resolve; on a cache miss translate into the install's cache (python3 and the release's
   port-services/translator; GVX_CACHE_STRICT=1 makes a miss ENOEXEC); the environment gets
   the session's settings, GVX_CWD, and for host programs LD_PRELOAD with the shell bridge
   ($GVX_BRIDGE or the release's port-services/lib/gvxbridge.so), which the others lose;
   host programs start in the host directory of the guest's working directory.
   /bin/pwd prints the working directory and exits.  log may be NULL. */
int gvx_exec_run(struct vfs *v, const struct gvx_layout *L, const char *path, char *const argv[], char *const envp[],
                 void (*log)(const char *));
/* the host interpreter for GVX_INTERP_* */
const char *gvx_exec_host_interp(int interp);
/* classify a file's first bytes: 'n' host-native executable, 's' SPARC executable,
   'x' script ("#!"), 'e' other ELF or binary, 't' text without "#!" */
int gvx_exec_magic(const unsigned char *h, size_t n);
/* sha1 of a file (hex into out[41]); sha1 of a buffer */
int gvx_sha1_file(const char *path, char out[41]);
void gvx_sha1(const void *data, size_t n, unsigned char out[20]);
#endif
