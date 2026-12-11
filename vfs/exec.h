/*
 * exec.h - what running a guest program means (the reorganization plan, section 5).
 *
 * One decision function, used by the runtime's exec* calls, gvxctl and gvsh:
 *   1. the path is resolved through the VFS (in a session; else it is the host's);
 *      a path the view does not have is ENOENT: no host program stands in;
 *   2. pinned, or a host-native executable: run it; gvsh (GVX_GVSH, which the view's
 *      /bin/sh and Solaris command paths link to) gets the name it was run by in argv[0];
 *   3. a SPARC executable: its native twin in port-root (the release's file at its path,
 *      or a copy whose origin is a release file with a twin, or a copy with the bytes of a
 *      release program with a twin, apart from fixval's "#VCS/" stamp at its end), else
 *      the native cache by the sha1 of the content (the release's, then the install's own), else a translation
 *      into the install's cache;
 *   4. a script ("#!", or no magic at all: /bin/sh): its interpreter, itself resolved
 *      through the VFS, with the script's guest path.
 */
#ifndef GVX_EXEC_H
#define GVX_EXEC_H
#include "vfs.h"
#include "layout.h"

enum gvx_exec_kind {
    GVX_EXEC_FILE = 1,      /* execve(path, argv) */
    GVX_EXEC_TRANSLATE,     /* a SPARC program with no native code yet: src -> path */
    GVX_EXEC_SCRIPT,        /* path is the interpreter's program; the script is guest */
};
enum { GVX_VIA_NONE, GVX_VIA_LOWER, GVX_VIA_ORIGIN, GVX_VIA_CONTENT, GVX_VIA_STAMPED, GVX_VIA_CACHE, GVX_VIA_LOCALCACHE };
/* gvsh's guest path */
#define GVX_GVSH "/opt/XSoft/port/bin/gvsh"

struct gvx_exec {
    int kind;
    int via;                        /* SPARC programs: how the native code was found */
    char guest[VFS_PATH_MAX];       /* the program's canonical guest path */
    char path[VFS_PATH_MAX];        /* host file to execute (translate: the output) */
    char src[VFS_PATH_MAX];         /* translate: the host file with the SPARC program */
    char sha1[41];
    char applet[256];               /* gvsh: the command (the last component of the path run) */
    char interp[VFS_PATH_MAX];      /* a script's interpreter (guest path, as "#!" names it) */
    char interp_arg[256];           /* a script's "#!" argument ("-f") */
};

/* Decide.  Returns 0, or -1 with errno (ENOENT, EACCES, ENOEXEC, ...).  v and L may be NULL
   (no session: host paths). */
int gvx_exec_resolve(struct vfs *v, const struct gvx_layout *L, const char *path, struct gvx_exec *x);
/* The argument vector for the new program: argv as given, but argv[0] the command's name
   for gvsh when argv[0] names another; scripts get [interp, (interp_arg), script guest
   path, argv[1..]].  out has room for max entries including the NULL; strings point into
   argv or x.  Returns the number of arguments, or -1 (E2BIG). */
int gvx_exec_argv(const struct gvx_exec *x, char *const argv[], char **out, int max);
/* Execute a guest program as execve(2) does (returns only on failure, with errno):
   resolve; on a cache miss translate into the install's cache (the release's
   port-services/bin/gvxtranslate; GVX_CACHE_STRICT=1 makes a miss ENOEXEC); the environment gets
   the session's settings and GVX_CWD, and loses LD_PRELOAD.  log may be NULL. */
int gvx_exec_run(struct vfs *v, const struct gvx_layout *L, const char *path, char *const argv[], char *const envp[],
                 void (*log)(const char *));
/* classify a file's first bytes: 'n' host-native executable, 's' SPARC executable,
   'x' script ("#!"), 'e' other ELF or binary, 't' text without "#!" */
int gvx_exec_magic(const unsigned char *h, size_t n);
/* sha1 of a file (hex into out[41]); sha1 of a buffer */
int gvx_sha1_file(const char *path, char out[41]);
void gvx_sha1(const void *data, size_t n, unsigned char out[20]);
#endif
