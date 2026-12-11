/*
 * gvxtranslate - the SPARC to native translator of the port: the build uses it for every
 * program, module and driver, and the runtime uses it as the fallback for code the release
 * does not have native.
 *
 *   gvxtranslate c [--object] [--max-per-file N] [--hook ADDR:FN]... ELF OUTDIR
 *       the C code of one ELF image (sparc2c.h)
 *   gvxtranslate program ELF OUT [--work DIR] [--jobs N] [--opt -O2] [--cc CC] [--max-per-file N]
 *       a SPARC executable translated, compiled with the runtime and linked into OUT
 *   gvxtranslate module FILE OFFSET SIZE OUT.so
 *       the relocatable (PCR loadable module, STREAMS driver) at OFFSET in FILE into OUT.so
 *   gvxtranslate modules --cache DIR [--jobs N] PATH...
 *       every relocatable found in the files or directories, into DIR/<key>.so
 *   gvxtranslate ns ROOT --cache DIR [--jobs N] [--which APPLICATION]
 *       the SPARC programs inside GlobalView's applications (and its NS volume), into
 *       DIR/<sha1>; with --which, the cache name of the one program inside APPLICATION
 *   gvxtranslate port --root TREE --native DIR --build DIR [--only NAME...] [--list]
 *       every SPARC executable of a tree (not the NS volume) into DIR/<path>
 *   gvxtranslate xnskernel --root ROOT --out PATH --cache DIR [--work DIR]
 *       the XNS STREAMS host and the Solaris drivers it loads
 *   gvxtranslate flags x11|xau          compiler and linker flags for X11 / libXau
 *   gvxtranslate images PATH...         the SPARC relocatables in files: path, offset, size, key
 *   gvxtranslate nsls FILE              the entries of an NS file container (0x17ee)
 *
 * The runtime's sources (runtime/, vfs/, xnskernel/) are found under --runtime DIR or
 * GVX_RUNTIME, by default the directory above the one this program is in (a release's
 * port-services).  When a runtime source is not there, its prebuilt object in the shared
 * object directory (GVX_RTOBJ, or DIR/rtobj) is used.  The compiler is $CC (default clang),
 * behind $GVX_CC_LAUNCHER (e.g. ccache) when that is installed.
 *
 * Module cache key (also computed by runtime/rt_modules.c): FNV-1a 64 of the ELF image's
 * bytes and their length, "<16 hex>-<hex length>.so".
 */
#include "sparc2c.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#ifndef GVXT_ID
#define GVXT_ID "dev"
#endif

void gvx_sha1(const void *data, size_t n, unsigned char out[20]);

static const char *RT_SRC[] = {"rt_core.c", "rt_signals.c", "sol_syscall.c", "rt_imports.c", "rt_libc.c", "rt_modules.c",
                               "rt_debug.c", "rt_xnsdev.c", "rt_tli.c", "rt_fs.c", "rt_shm.c", NULL};
/* libgvxvfs: the guest's view of the file system, linked into every program */
static const char *VFS_SRC[] = {"vfs.c", "vfs_index.c", "vfs_disk.c", "sha256.c", "sha1.c", "layout.c", "exec.c", "pidreg.c",
                                "accounts.c", NULL};
static const char *DRIVERS[] = {"courmux", "xr", "pexti", "pextim_xpe", "xpe_xr", "xs_xr", "xecho_xr", "nulls", NULL};

static char RUNTIME[PATH_MAX];  /* holds runtime/ and vfs/ */
static int MACOS;

/* ------------------------------------------------------------------ helpers */
static void die(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
static void die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("gvxtranslate: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}
static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) die("out of memory"); return p; }
static char *xstrdup(const char *s) { char *p = strdup(s); if (!p) die("out of memory"); return p; }
static char *fmt(const char *f, ...) __attribute__((format(printf, 1, 2)));
static char *fmt(const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    char *s;
    if (vasprintf(&s, f, ap) < 0) die("out of memory");
    va_end(ap);
    return s;
}

typedef struct { char **v; int n, cap; } strv;
static void sv_add(strv *a, const char *s)
{
    if (a->n + 2 > a->cap) { a->cap = a->cap ? a->cap * 2 : 16; a->v = realloc(a->v, (size_t)a->cap * sizeof *a->v); if (!a->v) die("out of memory"); }
    a->v[a->n++] = xstrdup(s);
    a->v[a->n] = NULL;
}
static void sv_addv(strv *a, const strv *b) { for (int i = 0; i < b->n; i++) sv_add(a, b->v[i]); }
/* whitespace-separated words */
static void sv_words(strv *a, const char *s)
{
    if (!s) return;
    char *c = xstrdup(s);
    for (char *w = strtok(c, " \t\n"); w; w = strtok(NULL, " \t\n")) sv_add(a, w);
    free(c);
}
static void sv_free(strv *a) { for (int i = 0; i < a->n; i++) free(a->v[i]); free(a->v); memset(a, 0, sizeof *a); }
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int exists(const char *p) { struct stat st; return stat(p, &st) == 0; }
static int is_file(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode); }
static double mtime(const char *p)
{
    struct stat st;
    if (stat(p, &st)) return -1;
#ifdef __APPLE__
    return st.st_mtimespec.tv_sec + st.st_mtimespec.tv_nsec / 1e9;
#else
    return st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9;
#endif
}
static void mkdirs(const char *p)
{
    char *d = xstrdup(p);
    for (char *q = d + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(d, 0777); *q = '/'; }
    if (mkdir(d, 0777) && errno != EEXIST) die("%s: %s", d, strerror(errno));
    free(d);
}
static int rm_one(const char *p, const struct stat *st, int flag, struct FTW *f)
{
    (void)st; (void)flag; (void)f;
    remove(p);
    return 0;
}
static void rmrf(const char *p) { nftw(p, rm_one, 16, FTW_DEPTH | FTW_PHYS); }
static char *dirname_of(const char *p)
{
    char *d = xstrdup(p), *s = strrchr(d, '/');
    if (!s) { free(d); return xstrdup("."); }
    if (s == d) s[1] = 0; else *s = 0;
    return d;
}
static const char *base_of(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }

static uint8_t *read_file(const char *p, size_t *n)
{
    int fd = open(p, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st)) { close(fd); return NULL; }
    uint8_t *d = xmalloc((size_t)st.st_size);
    size_t got = 0;
    ssize_t k;
    while (got < (size_t)st.st_size && (k = read(fd, d + got, (size_t)st.st_size - got)) > 0) got += (size_t)k;
    close(fd);
    *n = got;
    return d;
}
static void write_file(const char *p, const void *d, size_t n)
{
    FILE *f = fopen(p, "wb");
    if (!f || fwrite(d, 1, n, f) != n || fclose(f)) die("%s: %s", p, strerror(errno));
}
static void write_if_changed(const char *p, const char *s)
{
    size_t n;
    uint8_t *old = read_file(p, &n);
    int same = old && n == strlen(s) && !memcmp(old, s, n);
    free(old);
    if (!same) write_file(p, s, strlen(s));
}
static void sha1hex(const void *d, size_t n, char out[41])
{
    unsigned char h[20];
    gvx_sha1(d, n, h);
    for (int i = 0; i < 20; i++) snprintf(out + 2 * i, 3, "%02x", h[i]);
}

static int ncpu(void) { long n = sysconf(_SC_NPROCESSORS_ONLN); return n > 0 ? (int)n : 2; }

static int on_path(const char *name)
{
    if (strchr(name, '/')) return access(name, X_OK) == 0;
    const char *path = getenv("PATH");
    if (!path) path = "/usr/bin:/bin";
    char *c = xstrdup(path);
    int found = 0;
    for (char *d = strtok(c, ":"); d && !found; d = strtok(NULL, ":")) {
        char *p = fmt("%s/%s", *d ? d : ".", name);
        found = access(p, X_OK) == 0 && is_file(p);
        free(p);
    }
    free(c);
    return found;
}

/* ------------------------------------------------------------------ processes */
/* run argv with its output into *out (when out); exit status, -1 when it could not run */
static int run(char *const argv[], char **out)
{
    int pfd[2];
    if (out && pipe(pfd)) return -1;
    fflush(NULL);
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        if (out) { dup2(pfd[1], 1); dup2(pfd[1], 2); close(pfd[0]); close(pfd[1]); }
        execvp(argv[0], argv);
        fprintf(stderr, "%s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    size_t n = 0, cap = 0;
    char *b = NULL;
    if (out) {
        close(pfd[1]);
        char tmp[8192];
        ssize_t k;
        while ((k = read(pfd[0], tmp, sizeof tmp)) > 0 || (k < 0 && errno == EINTR)) {
            if (k <= 0) continue;
            if (n + (size_t)k + 1 > cap) { cap = (n + (size_t)k + 1) * 2; b = realloc(b, cap); if (!b) die("out of memory"); }
            memcpy(b + n, tmp, (size_t)k);
            n += (size_t)k;
        }
        close(pfd[0]);
        if (!b) b = xstrdup("");
        else b[n] = 0;
        *out = b;
    }
    int st;
    while (waitpid(p, &st, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
}

/* parallel jobs: each job is a function run in a child process; at most `par` at once.
   Returns the number of jobs that failed.  done(i, ok) is called in the parent. */
typedef int (*job_fn)(int i, void *ctx);
static int pool(int n, int par, job_fn fn, void *ctx, void (*done)(int i, int ok, void *ctx))
{
    pid_t *pids = xmalloc((size_t)(n + 1) * sizeof *pids);
    int next = 0, running = 0, fails = 0;
    if (par < 1) par = 1;
    while (next < n || running) {
        while (running < par && next < n) {
            fflush(NULL);
            pid_t p = fork();
            if (p < 0) die("fork: %s", strerror(errno));
            if (p == 0) _exit(fn(next, ctx) ? 1 : 0);
            pids[next++] = p;
            running++;
        }
        int st;
        pid_t p = wait(&st);
        if (p < 0) { if (errno == EINTR) continue; break; }
        for (int i = 0; i < next; i++)
            if (pids[i] == p) {
                int ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
                fails += !ok;
                running--;
                pids[i] = 0;
                if (done) done(i, ok, ctx);
                break;
            }
    }
    free(pids);
    return fails;
}

/* ------------------------------------------------------------------ the host compiler */
static int on_path(const char *name);
/* $CC, else clang, else cc */
static const char *cc_name(void)
{
    const char *c = getenv("CC");
    if (c && *c) return c;
    return on_path("clang") || !on_path("cc") ? "clang" : "cc";
}

/* a compiler cache for the compile steps ($GVX_CC_LAUNCHER, e.g. ccache), if installed */
static void launcher(strv *a)
{
    strv l = {0};
    sv_words(&l, getenv("GVX_CC_LAUNCHER"));
    if (l.n && on_path(l.v[0])) sv_addv(a, &l);
    sv_free(&l);
}

/* pkg-config ARGS PKG: its words, or 0 when there is no pkg-config or no such package */
static int pkg(const char *a1, const char *a2, const char *pkgname, strv *out)
{
    if (!on_path("pkg-config")) return 0;
    char *argv[] = {"pkg-config", (char *)a1, (char *)a2, (char *)pkgname, NULL};
    if (!a2) { argv[2] = (char *)pkgname; argv[3] = NULL; }
    char *o = NULL;
    int rc = run(argv, &o);
    if (rc == 0) sv_words(out, o);
    free(o);
    return rc == 0;
}

static const char *XDIRS[] = {"/opt/X11", "/opt/homebrew", "/usr/local", NULL};

static void x11_cflags(strv *a)
{
    if (pkg("--cflags", NULL, "x11", a)) return;
    for (int i = 0; XDIRS[i]; i++) {
        char *h = fmt("%s/include/X11/Xlib.h", XDIRS[i]);
        int e = exists(h);
        free(h);
        if (e) { sv_add(a, "-I"); char *d = fmt("%s/include", XDIRS[i]); sv_add(a, d); free(d); return; }
    }
}
static void x11_libs(strv *a)
{
    if (pkg("--libs", NULL, "x11", a)) return;
    for (int i = 0; XDIRS[i]; i++) {
        char *p1 = fmt("%s/lib/libX11.dylib", XDIRS[i]), *p2 = fmt("%s/lib/libX11.so", XDIRS[i]);
        int e = exists(p1) || exists(p2);
        free(p1); free(p2);
        if (e) { sv_add(a, "-L"); char *d = fmt("%s/lib", XDIRS[i]); sv_add(a, d); free(d); sv_add(a, "-lX11"); return; }
    }
    sv_add(a, "-lX11");
}
/* compile and link flags for libXau (x8proxy reads X authority files with it) */
static void xau_flags(strv *a)
{
    if (pkg("--cflags", "--libs", "xau", a)) return;
    static const char *d[] = {"/opt/X11", "/opt/homebrew/opt/libxau", "/opt/homebrew", "/usr/local/opt/libxau", "/usr/local", NULL};
    for (int i = 0; d[i]; i++) {
        char *h = fmt("%s/include/X11/Xauth.h", d[i]);
        int e = exists(h);
        free(h);
        if (e) {
            char *inc = fmt("%s/include", d[i]), *lib = fmt("%s/lib", d[i]);
            sv_add(a, "-I"); sv_add(a, inc); sv_add(a, "-L"); sv_add(a, lib); sv_add(a, "-lXau");
            free(inc); free(lib);
            return;
        }
    }
    sv_add(a, "-lXau");
}

/* link flags for a translated executable (modules resolve runtime symbols from it) */
static void exe_ldflags(strv *a)
{
    if (MACOS) { sv_add(a, "-Wl,-export_dynamic"); sv_add(a, "-lm"); x11_libs(a); return; }
    sv_add(a, "-rdynamic");
    sv_add(a, "-lm");
    x11_libs(a);
    struct utsname u;
    if (!uname(&u) && (!strcmp(u.machine, "x86_64") || !strcmp(u.machine, "AMD64"))) {
        /* linked in, when the static library is there: a prebuilt release must not need
           libquadmath on the user's machine */
        char *q = xstrdup("-lquadmath");
        const char *ccs[] = {getenv("CC"), "cc", "gcc", "clang"};
        for (int i = 0; i < 4; i++) {
            if (!ccs[i] || !*ccs[i] || !on_path(ccs[i])) continue;
            char *argv[] = {(char *)ccs[i], "-print-file-name=libquadmath.a", NULL};
            char *o = NULL;
            int rc = run(argv, &o);
            if (o) { char *e = o + strlen(o); while (e > o && (e[-1] == '\n' || e[-1] == ' ')) *--e = 0; }
            if (rc == 0 && o && o[0] == '/' && exists(o)) { free(q); q = o; break; }
            free(o);
        }
        sv_add(a, q);
        free(q);
    }
    sv_add(a, "-ldl");
}
/* link flags for a loadable module whose undefined symbols are the runtime's */
static void module_ldflags(strv *a)
{
    if (MACOS) { sv_add(a, "-bundle"); sv_add(a, "-undefined"); sv_add(a, "dynamic_lookup"); }
    else sv_add(a, "-shared");
}
/* assembly embedding the original SPARC ELF as rt_image .. rt_image_end */
static char *image_asm(const char *elf)
{
    char p[PATH_MAX];
    if (!realpath(elf, p)) die("%s: %s", elf, strerror(errno));
    if (MACOS)
        return fmt(".section __TEXT,__const\n.p2align 6\n.globl _rt_image\n.globl _rt_image_end\n_rt_image:\n"
                   ".incbin \"%s\"\n_rt_image_end:\n", p);
    return fmt(".section .rodata\n.balign 64\n.globl rt_image\n.globl rt_image_end\nrt_image:\n"
               ".incbin \"%s\"\nrt_image_end:\n.section .note.GNU-stack,\"\",@progbits\n", p);
}

/* ------------------------------------------------------------------ ELF images in files */
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

/* the length of the ELF image at d (its section headers and section contents), 0 if none */
static size_t elf_extent(const uint8_t *d, size_t len)
{
    if (len < 52 || memcmp(d, "\177ELF", 4)) return 0;
    uint64_t shoff = be32(d + 32), shentsize = be16(d + 46), shnum = be16(d + 48);
    uint64_t end = shoff + shentsize * shnum;
    if (end > len) return 0;
    for (uint64_t i = 0; i < shnum; i++) {
        uint64_t o = shoff + i * shentsize;
        if (o + 24 > len) break;
        if (be32(d + o + 4) == 8) continue;
        uint64_t off = be32(d + o + 16), sz = be32(d + o + 20);
        if (end < off + sz && off + sz <= len) end = off + sz;
    }
    return (size_t)end;
}

static const uint8_t ELFMAGIC[7] = {0x7f, 'E', 'L', 'F', 1, 2, 1};

/* the next embedded ELF image of type etype (1 relocatable, 2 executable) at or after *i */
static int next_image(const uint8_t *d, size_t n, size_t *i, int etype, size_t *off, size_t *len)
{
    while (*i < n) {
        const uint8_t *p = memmem(d + *i, n - *i, ELFMAGIC, sizeof ELFMAGIC);
        if (!p) { *i = n; return 0; }
        size_t at = (size_t)(p - d);
        if (n - at >= 52 && be16(p + 16) == etype && be16(p + 18) == 2) {
            size_t e = elf_extent(p, n - at);
            if (e) { *off = at; *len = e; *i = at + e; return 1; }
        }
        *i = at + 4;
    }
    return 0;
}

static uint64_t fnv64(const uint8_t *p, size_t n)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 0x100000001b3ull; }
    return h;
}
static void key_of(const uint8_t *p, size_t n, char *k, size_t kl) { snprintf(k, kl, "%016llx-%zx", (unsigned long long)fnv64(p, n), n); }

/* every regular file under path (or path itself), symbolic links skipped, sorted */
static void walk_files(const char *path, strv *out, const char *skip_ns)
{
    struct stat st;
    if (lstat(path, &st)) return;
    if (S_ISLNK(st.st_mode)) return;
    if (S_ISREG(st.st_mode)) { sv_add(out, path); return; }
    if (!S_ISDIR(st.st_mode)) return;
    DIR *dp = opendir(path);
    if (!dp) return;
    strv names = {0};
    struct dirent *e;
    while ((e = readdir(dp))) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) sv_add(&names, e->d_name);
    closedir(dp);
    if (names.n) qsort(names.v, (size_t)names.n, sizeof *names.v, cmp_str);
    for (int i = 0; i < names.n; i++) {
        /* the NS volume (system/ns) is not part of a tree's programs */
        if (skip_ns && !strcmp(names.v[i], "ns") && !strcmp(base_of(path), "system")) continue;
        char *p = fmt("%s/%s", path, names.v[i]);
        walk_files(p, out, skip_ns);
        free(p);
    }
    sv_free(&names);
}

/* ------------------------------------------------------------------ c */
static int cmd_c(int argc, char **argv)
{
    struct s2c_opts o = {0};
    o.max_per_file = 40000;
    o.log = stdout;
    struct s2c_hook hooks[64];
    const char *pos[2];
    int np = 0;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--object")) o.object = 1;
        else if (!strcmp(argv[i], "--max-per-file") && i + 1 < argc) o.max_per_file = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--hook") && i + 1 < argc) {
            char *s = argv[++i], *c = strchr(s, ':');
            if (!c || o.nhooks == 64) die("--hook ADDR:FUNCTION");
            *c = 0;
            hooks[o.nhooks].addr = (uint32_t)strtoul(s, NULL, 16);
            hooks[o.nhooks++].fn = c + 1;
        } else if (np < 2 && argv[i][0] != '-') pos[np++] = argv[i];
        else die("c: unknown argument %s", argv[i]);
    }
    if (np != 2) die("usage: gvxtranslate c [--object] [--max-per-file N] [--hook ADDR:FN] ELF OUTDIR");
    o.hooks = hooks;
    char err[1024];
    if (sparc2c(pos[0], NULL, 0, pos[1], &o, err, sizeof err)) die("%s", err);
    return 0;
}

/* ------------------------------------------------------------------ program */
typedef struct {
    const char *src, *obj;
    strv cmd;
} cjob;
typedef struct { cjob *j; int n; } cjobs;

static int compile_job(int i, void *ctx)
{
    cjob *j = &((cjobs *)ctx)->j[i];
    char *out = NULL;
    int rc = run(j->cmd.v, &out);
    if (rc) {
        for (int k = 0; k < j->cmd.n; k++) fprintf(stderr, "%s%s", k ? " " : "", j->cmd.v[k]);
        fprintf(stderr, "\n%s", out ? out : "");
        return 1;
    }
    free(out);
    return 0;
}

static int newer_than_all(const char *o, strv *deps)
{
    double t = mtime(o);
    if (t < 0) return 0;
    for (int i = 0; i < deps->n; i++) { double d = mtime(deps->v[i]); if (d < 0 || d >= t) return 0; }
    return 1;
}

static void headers_in(const char *dir, strv *out)
{
    DIR *dp = opendir(dir);
    if (!dp) return;
    struct dirent *e;
    while ((e = readdir(dp))) {
        size_t l = strlen(e->d_name);
        if (l > 2 && !strcmp(e->d_name + l - 2, ".h")) { char *p = fmt("%s/%s", dir, e->d_name); sv_add(out, p); free(p); }
    }
    closedir(dp);
}

/* the shared directory of the runtime's objects: GVX_RTOBJ, or RUNTIME/rtobj when it is there */
static const char *rtobj_dir(void)
{
    static char d[PATH_MAX + 8];
    const char *e = getenv("GVX_RTOBJ");
    if (e && *e) { mkdirs(e); return e; }
    snprintf(d, sizeof d, "%s/rtobj", RUNTIME);
    return exists(d) ? d : NULL;
}

/* compile the sources (generated or the runtime's) to objects and link them into out;
   extra: more sources compiled like the runtime's (xnskernel) */
static int build_and_link(strv *srcs, const char *gen, const char *objdir, const char *opt, const char *cc, int jobs,
                          const char *out, int xnsk)
{
    char *RT = fmt("%s/runtime", RUNTIME), *VFS = fmt("%s/vfs", RUNTIME), *XK = fmt("%s/xnskernel", RUNTIME);
    strv cflags = {0}, libh = {0}, objs = {0};
    sv_add(&cflags, opt); sv_add(&cflags, xnsk ? "-g" : "-g0");
    sv_add(&cflags, "-fno-strict-aliasing"); sv_add(&cflags, "-fwrapv"); sv_add(&cflags, "-w");
    sv_add(&cflags, "-I"); sv_add(&cflags, RT); sv_add(&cflags, "-I"); sv_add(&cflags, VFS);
    if (gen) { sv_add(&cflags, "-I"); sv_add(&cflags, gen); }
    if (xnsk) { sv_add(&cflags, "-I"); sv_add(&cflags, XK); }
    sv_add(&cflags, "-fno-stack-protector");
    if (!xnsk) sv_add(&cflags, "-fomit-frame-pointer");
    x11_cflags(&cflags);
    sv_words(&cflags, getenv("GVX_CFLAGS"));
    if (xnsk && !MACOS) sv_add(&cflags, "-D_GNU_SOURCE");
    headers_in(RT, &libh);
    headers_in(VFS, &libh);
    /* the runtime's and libgvxvfs's objects are the same for every program: with GVX_RTOBJ
       (or a release's rtobj) they are compiled once there and shared */
    const char *shared = xnsk ? NULL : rtobj_dir();
    cjobs J = {xmalloc((size_t)(srcs->n + 1) * sizeof(cjob)), 0};
    for (int i = 0; i < srcs->n; i++) {
        const char *src = srcs->v[i];
        size_t rl = strlen(RT), vl = strlen(VFS);
        int isvfs = !strncmp(src, VFS, vl) && src[vl] == '/';
        int lib = (!strncmp(src, RT, rl) && src[rl] == '/') || isvfs;
        const char *odir = lib && shared ? shared : objdir;
        char *o = fmt("%s/%s%s.o", odir, isvfs ? "vfs_" : "", base_of(src));
        sv_add(&objs, o);
        strv deps = {0};
        if (!exists(src)) {
            /* a release ships the runtime's objects, not its sources */
            if (lib && exists(o)) { sv_free(&deps); free(o); continue; }
            die("%s: no such source (and no object %s)", src, o);
        }
        sv_add(&deps, src);
        if (lib) sv_addv(&deps, &libh);
        else {
            char *c = fmt("%s/cpu.h", RT); sv_add(&deps, c); free(c);
            if (gen) { char *d = fmt("%s/decls.h", gen); if (exists(d)) sv_add(&deps, d); free(d); }
        }
        /* xnskernel's own sources include its headers: always compiled */
        int fresh = !xnsk && newer_than_all(o, &deps);
        sv_free(&deps);
        if (fresh) { free(o); continue; }
        cjob *j = &J.j[J.n++];
        memset(j, 0, sizeof *j);
        j->src = src;
        j->obj = o;
        launcher(&j->cmd);
        sv_add(&j->cmd, cc);
        for (int k = 0; k < cflags.n; k++) {
            /* the runtime itself is always optimized, and warns */
            if (lib && !xnsk && !strcmp(cflags.v[k], opt)) sv_add(&j->cmd, "-O2");
            else sv_add(&j->cmd, cflags.v[k]);
        }
        if (lib && !xnsk) { sv_add(&j->cmd, "-Wall"); sv_add(&j->cmd, "-Wno-unused"); }
        if (isvfs && !MACOS && !xnsk) sv_add(&j->cmd, "-D_GNU_SOURCE");
        sv_add(&j->cmd, "-c"); sv_add(&j->cmd, src); sv_add(&j->cmd, "-o");
        char *tmp = fmt("%s.%d.tmp", o, (int)getpid());
        sv_add(&j->cmd, tmp);
        free(tmp);
    }
    int fails = pool(J.n, jobs, compile_job, &J, NULL);
    for (int i = 0; i < J.n; i++) {
        const char *tmp = J.j[i].cmd.v[J.j[i].cmd.n - 1];
        if (!fails && rename(tmp, J.j[i].obj)) die("%s: %s", J.j[i].obj, strerror(errno));
        if (fails) unlink(tmp);
        sv_free(&J.j[i].cmd);
        free((void *)J.j[i].obj);
    }
    free(J.j);
    if (fails) return -1;
    strv l = {0};
    sv_add(&l, cc); sv_add(&l, "-o"); sv_add(&l, out);
    sv_addv(&l, &objs);
    exe_ldflags(&l);
    char *o = NULL;
    int rc = run(l.v, &o);
    if (rc) { for (int k = 0; k < l.n; k++) fprintf(stderr, "%s%s", k ? " " : "", l.v[k]); fprintf(stderr, "\n%s", o ? o : ""); }
    free(o);
    sv_free(&l); sv_free(&objs); sv_free(&cflags); sv_free(&libh);
    free(RT); free(VFS); free(XK);
    return rc ? -1 : 0;
}

static int build_program(const char *elf, const char *out, const char *work_arg, int jobs, const char *opt, const char *cc, int mpf, int quiet)
{
    char *work = work_arg ? xstrdup(work_arg) : fmt("%s.build", out);
    char *gen = fmt("%s/gen", work), *obj = fmt("%s/obj", work);
    mkdirs(obj);
    mkdirs(gen);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    size_t n;
    uint8_t *d = read_file(elf, &n);
    if (!d) die("%s: %s", elf, strerror(errno));
    /* what the generated C depends on: the program and the translator */
    char h[41];
    sha1hex(d, n, h);
    char *stamp = fmt("%s %s %d", h, GVXT_ID, mpf);
    char *stampf = fmt("%s/.stamp", gen);
    size_t sl;
    uint8_t *old = read_file(stampf, &sl);
    if (old && sl == strlen(stamp) && !memcmp(old, stamp, sl)) {
        if (!quiet) printf("translation up to date\n");
    } else {
        unlink(stampf);
        struct s2c_opts o = {0};
        o.max_per_file = mpf;
        o.log = quiet ? NULL : stdout;
        char err[1024];
        if (sparc2c(elf, d, n, gen, &o, err, sizeof err)) { fprintf(stderr, "gvxtranslate: %s\n", err); return -1; }
        write_file(stampf, stamp, strlen(stamp));
        clock_gettime(CLOCK_MONOTONIC, &t1);
        if (!quiet) printf("translated in %.1fs\n", (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9);
    }
    free(old);
    free(d);
    char *asmf = fmt("%s/image.S", gen), *asms = image_asm(elf);
    write_if_changed(asmf, asms);
    free(asms); free(asmf);
    strv srcs = {0};
    DIR *dp = opendir(gen);
    struct dirent *e;
    while (dp && (e = readdir(dp))) {
        size_t l = strlen(e->d_name);
        if (l > 2 && (!strcmp(e->d_name + l - 2, ".c") || !strcmp(e->d_name + l - 2, ".S"))) { char *p = fmt("%s/%s", gen, e->d_name); sv_add(&srcs, p); free(p); }
    }
    if (dp) closedir(dp);
    if (srcs.n) qsort(srcs.v, (size_t)srcs.n, sizeof *srcs.v, cmp_str);
    for (int i = 0; RT_SRC[i]; i++) { char *p = fmt("%s/runtime/%s", RUNTIME, RT_SRC[i]); sv_add(&srcs, p); free(p); }
    for (int i = 0; VFS_SRC[i]; i++) { char *p = fmt("%s/vfs/%s", RUNTIME, VFS_SRC[i]); sv_add(&srcs, p); free(p); }
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int rc = build_and_link(&srcs, gen, obj, opt, cc, jobs, out, 0);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (!rc && !quiet) {
        printf("compiled %d files in %.1fs\n", srcs.n, (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9);
        printf("linked %s\n", out);
    }
    sv_free(&srcs);
    free(stamp); free(stampf); free(gen); free(obj); free(work);
    return rc;
}

static int cmd_program(int argc, char **argv)
{
    const char *pos[2], *work = NULL, *opt = "-O2", *cc = cc_name();
    int np = 0, jobs = ncpu(), mpf = 20000;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--work") && i + 1 < argc) work = argv[++i];
        else if (!strcmp(argv[i], "--jobs") && i + 1 < argc) jobs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--opt") && i + 1 < argc) opt = argv[++i];
        else if (!strcmp(argv[i], "--cc") && i + 1 < argc) cc = argv[++i];
        else if (!strcmp(argv[i], "--max-per-file") && i + 1 < argc) mpf = atoi(argv[++i]);
        else if (np < 2 && argv[i][0] != '-') pos[np++] = argv[i];
        else die("program: unknown argument %s", argv[i]);
    }
    if (np != 2) die("usage: gvxtranslate program ELF OUT [--work DIR] [--jobs N] [--opt -O2] [--cc CC] [--max-per-file N]");
    return build_program(pos[0], pos[1], work, jobs, opt, cc, mpf, 0) ? 1 : 0;
}

/* ------------------------------------------------------------------ modules */
/* translate one relocatable image and link out (atomically) */
static int build_module(const uint8_t *img, size_t n, const char *out, const char *name, char *msg, size_t msglen)
{
    char key[64];
    key_of(img, n, key, sizeof key);
    /* a work directory named after the image, next to the output: the same compile
       commands every time (a compiler cache keys on them); one already in use (the same
       module translated concurrently, or left by a crash) gives way to a private one */
    char *od = dirname_of(out);
    char *work = fmt("%s/.build-%s", od, key);
    if (mkdir(work, 0777)) {
        free(work);
        work = fmt("%s/.build-XXXXXX", od);
        if (!mkdtemp(work)) { snprintf(msg, msglen, "%s: %s", work, strerror(errno)); free(work); free(od); return -1; }
    }
    free(od);
    int rc = -1;
    const char *bn = base_of(name);
    char *elf = fmt("%s/%s", work, *bn ? bn : "module.o");
    char *gen = fmt("%s/gen", work), *RT = fmt("%s/runtime", RUNTIME);
    strv objs = {0};
    write_file(elf, img, n);
    struct s2c_opts o = {0};
    o.object = 1;
    o.max_per_file = 20000;
    if (sparc2c(elf, img, n, gen, &o, msg, msglen)) goto out;
    DIR *dp = opendir(gen);
    strv cs = {0};
    struct dirent *e;
    while (dp && (e = readdir(dp))) {
        size_t l = strlen(e->d_name);
        if (l > 2 && !strcmp(e->d_name + l - 2, ".c")) sv_add(&cs, e->d_name);
    }
    if (dp) closedir(dp);
    if (cs.n) qsort(cs.v, (size_t)cs.n, sizeof *cs.v, cmp_str);
    for (int i = 0; i < cs.n; i++) {
        char *src = fmt("%s/%s", gen, cs.v[i]);
        char *ob = fmt("%s/%.*s.o", work, (int)strlen(cs.v[i]) - 2, cs.v[i]);
        strv c = {0};
        launcher(&c);
        const char *fl[] = {cc_name(), "-O2", "-g0", "-fPIC", "-fvisibility=hidden", "-fno-strict-aliasing", "-fwrapv", "-w",
                            "-fno-stack-protector", "-fomit-frame-pointer", "-I", RT, "-I", gen, "-c", src, "-o", ob, NULL};
        for (int k = 0; fl[k]; k++) sv_add(&c, fl[k]);
        char *outp = NULL;
        int r = run(c.v, &outp);
        if (r) snprintf(msg, msglen, "%s", outp ? outp : "compiler failed");
        free(outp);
        sv_free(&c);
        sv_add(&objs, ob);
        free(src); free(ob);
        if (r) { sv_free(&cs); goto out; }
    }
    sv_free(&cs);
    {
        char *tmp = fmt("%s.tmp%d", out, (int)getpid());
        strv l = {0};
        sv_add(&l, cc_name());
        module_ldflags(&l);
        sv_add(&l, "-o"); sv_add(&l, tmp);
        sv_addv(&l, &objs);
        char *outp = NULL;
        int r = run(l.v, &outp);
        sv_free(&l);
        if (r) { snprintf(msg, msglen, "%s", outp ? outp : "linker failed"); free(outp); unlink(tmp); free(tmp); goto out; }
        free(outp);
        chmod(tmp, 0755);
        if (rename(tmp, out)) { snprintf(msg, msglen, "%s: %s", out, strerror(errno)); free(tmp); goto out; }
        free(tmp);
    }
    rc = 0;
out:
    sv_free(&objs);
    rmrf(work);
    free(work); free(elf); free(gen); free(RT);
    return rc;
}

static int cmd_module(int argc, char **argv)
{
    if (argc != 4) die("usage: gvxtranslate module FILE OFFSET SIZE OUT.so");
    size_t fl;
    uint8_t *d = read_file(argv[0], &fl);
    if (!d) die("%s: %s", argv[0], strerror(errno));
    size_t off = (size_t)strtoull(argv[1], NULL, 10), size = (size_t)strtoull(argv[2], NULL, 10);
    if (off > fl) off = fl;
    if (size > fl - off) size = fl - off;
    size_t n = elf_extent(d + off, size);
    char *od = dirname_of(argv[3]);
    mkdirs(od);
    free(od);
    char msg[8192];
    if (build_module(d + off, n, argv[3], argv[0], msg, sizeof msg)) { fprintf(stderr, "%s\n", msg); return 1; }
    free(d);
    return 0;
}

typedef struct { char key[64]; char *path; size_t off, len; uint8_t *img; } mitem;
typedef struct { mitem *m; int n; const char *cache; } mset;

static int cmp_mitem_size(const void *a, const void *b)
{
    const mitem *x = a, *y = b;
    if (x->len != y->len) return x->len > y->len ? -1 : 1;
    return strcmp(x->key, y->key);
}

static int module_job(int i, void *ctx)
{
    mset *s = ctx;
    mitem *m = &s->m[i];
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    char *out = fmt("%s/%s.so", s->cache, m->key);
    char msg[8192];
    if (build_module(m->img, m->len, out, base_of(m->path), msg, sizeof msg)) {
        printf("!! %s %s@%#zx: %.2000s\n", m->key, m->path, m->off, msg);
        return 1;
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("  %s %s@%#zx (%zu bytes) %.1fs\n", m->key, base_of(m->path), m->off, m->len,
           (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9);
    return 0;
}

/* the distinct relocatables in the paths (first occurrence of each key) */
static void collect_modules(strv *paths, mset *s, int all)
{
    strv files = {0};
    for (int i = 0; i < paths->n; i++) walk_files(paths->v[i], &files, NULL);
    int cap = 0;
    char **seen = NULL;
    int nseen = 0;
    for (int f = 0; f < files.n; f++) {
        struct stat st;
        if (stat(files.v[f], &st) || st.st_size < 64) continue;
        size_t n;
        uint8_t *d = read_file(files.v[f], &n);
        if (!d) continue;
        size_t i = 0, off, len;
        int used = 0;
        while (next_image(d, n, &i, 1, &off, &len)) {
            char key[64];
            key_of(d + off, len, key, sizeof key);
            int dup = 0;
            for (int k = 0; k < nseen && !all; k++) if (!strcmp(seen[k], key)) { dup = 1; break; }
            if (dup) continue;
            seen = realloc(seen, (size_t)(nseen + 1) * sizeof *seen);
            seen[nseen++] = xstrdup(key);
            if (s->n == cap) { cap = cap ? cap * 2 : 64; s->m = realloc(s->m, (size_t)cap * sizeof *s->m); if (!s->m) die("out of memory"); }
            mitem *m = &s->m[s->n++];
            snprintf(m->key, sizeof m->key, "%s", key);
            m->path = xstrdup(files.v[f]);
            m->off = off;
            m->len = len;
            m->img = d + off;
            used = 1;
        }
        if (!used) free(d);
    }
    for (int k = 0; k < nseen; k++) free(seen[k]);
    free(seen);
    sv_free(&files);
}

static int scan_modules(const char *cache, strv *paths, int jobs)
{
    mkdirs(cache);
    mset all = {0}, need = {0};
    collect_modules(paths, &all, 0);
    need.m = xmalloc((size_t)(all.n + 1) * sizeof *need.m);
    for (int i = 0; i < all.n; i++) {
        char *so = fmt("%s/%s.so", cache, all.m[i].key);
        if (!exists(so)) need.m[need.n++] = all.m[i];
        free(so);
    }
    need.cache = cache;
    printf("%d distinct modules, %d to translate into %s\n", all.n, need.n, cache);
    fflush(stdout);
    qsort(need.m, (size_t)need.n, sizeof *need.m, cmp_mitem_size);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int fails = pool(need.n, jobs, module_job, &need, NULL);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("done in %.0fs, %d failures\n", (double)(t1.tv_sec - t0.tv_sec), fails);
    return fails ? 1 : 0;
}

static int cmd_modules(int argc, char **argv)
{
    const char *cache = NULL;
    int jobs = ncpu() / 2 > 0 ? ncpu() / 2 : 1;
    strv paths = {0};
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--cache") && i + 1 < argc) cache = argv[++i];
        else if (!strcmp(argv[i], "--jobs") && i + 1 < argc) jobs = atoi(argv[++i]);
        else sv_add(&paths, argv[i]);
    }
    if (!cache) die("usage: gvxtranslate modules --cache DIR [--jobs N] PATH...");
    return scan_modules(cache, &paths, jobs);
}

/* ------------------------------------------------------------------ ns */
typedef struct { char sha[41]; uint8_t *img; size_t len; } nitem;
typedef struct { nitem *m; int n; const char *cache; } nset;

static int ns_job(int i, void *ctx)
{
    nset *s = ctx;
    nitem *m = &s->m[i];
    char *exe = fmt("%s/%s", s->cache, m->sha), *work = fmt("%s/build-%s", s->cache, m->sha);
    char *src = fmt("%s/program", work), *tmp = fmt("%s.tmp", exe);
    mkdirs(work);
    write_file(src, m->img, m->len);
    int rc = build_program(src, tmp, work, 2, "-O2", cc_name(), 20000, 1);
    rmrf(work);
    if (rc) { printf("!! %s: translation failed\n", m->sha); return 1; }
    chmod(tmp, 0755);
    if (rename(tmp, exe)) { printf("!! %s: %s\n", m->sha, strerror(errno)); return 1; }
    printf("   %s (%zu bytes)\n", m->sha, m->len);
    return 0;
}

/* the SPARC executables in a file: the file itself, or programs inside an application */
static void embedded_execs(const char *p, nset *s, int *cap, const char *cache)
{
    size_t n;
    uint8_t *d = read_file(p, &n);
    if (!d) return;
    size_t i = 0, off, len;
    int used = 0;
    while (next_image(d, n, &i, 2, &off, &len)) {
        char h[41];
        sha1hex(d + off, len, h);
        if (cache) {
            char *e = fmt("%s/%s", cache, h);
            int have = exists(e);
            free(e);
            if (have) continue;
        }
        int dup = 0;
        for (int k = 0; k < s->n; k++) if (!strcmp(s->m[k].sha, h)) { dup = 1; break; }
        if (dup) continue;
        if (s->n == *cap) { *cap = *cap ? *cap * 2 : 16; s->m = realloc(s->m, (size_t)*cap * sizeof *s->m); if (!s->m) die("out of memory"); }
        nitem *m = &s->m[s->n++];
        memcpy(m->sha, h, sizeof h);
        m->img = d + off;
        m->len = len;
        used = 1;
    }
    if (!used) free(d);
}

static int cmp_nitem(const void *a, const void *b) { return strcmp(((const nitem *)a)->sha, ((const nitem *)b)->sha); }

static int cmd_ns(int argc, char **argv)
{
    const char *root = NULL, *cache = NULL, *which = NULL;
    int jobs = ncpu() / 2 > 0 ? ncpu() / 2 : 1;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--cache") && i + 1 < argc) cache = argv[++i];
        else if (!strcmp(argv[i], "--jobs") && i + 1 < argc) jobs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--which") && i + 1 < argc) which = argv[++i];
        else if (!root && argv[i][0] != '-') root = argv[i];
        else die("ns: unknown argument %s", argv[i]);
    }
    if (!root || !cache) die("usage: gvxtranslate ns ROOT --cache DIR [--jobs N] [--which APPLICATION]");
    nset s = {0};
    int cap = 0;
    if (which) {
        char *p = fmt("%s/opt/XSoft/GVX/newAppls/%s", root, which);
        embedded_execs(p, &s, &cap, NULL);
        if (s.n != 1) die("%s: %d programs inside, expected one", which, s.n);
        printf("%s\n", s.m[0].sha);
        return 0;
    }
    mkdirs(cache);
    const char *tops[] = {"system/ns", "newAppls", NULL};
    for (int t = 0; tops[t]; t++) {
        char *top = fmt("%s/opt/XSoft/GVX/%s", root, tops[t]);
        strv files = {0};
        walk_files(top, &files, NULL);
        for (int f = 0; f < files.n; f++) embedded_execs(files.v[f], &s, &cap, cache);
        sv_free(&files);
        free(top);
    }
    printf("%d SPARC programs for the NS volume to translate\n", s.n);
    fflush(stdout);
    qsort(s.m, (size_t)s.n, sizeof *s.m, cmp_nitem);
    s.cache = cache;
    return pool(s.n, jobs, ns_job, &s, NULL) ? 1 : 0;
}

/* ------------------------------------------------------------------ port */
static int is_sparc_exec(const char *p)
{
    unsigned char h[20];
    int fd = open(p, O_RDONLY);
    if (fd < 0) return 0;
    ssize_t k = read(fd, h, sizeof h);
    close(fd);
    return k == 20 && !memcmp(h, "\177ELF", 4) && h[4] == 1 && h[5] == 2 && h[16] == 0 && h[17] == 2 && h[18] == 0 && h[19] == 2;
}

static int copy_file(const char *from, const char *to)
{
    size_t n;
    uint8_t *d = read_file(from, &n);
    if (!d) return -1;
    write_file(to, d, n);
    free(d);
    return 0;
}

static int cmd_port(int argc, char **argv)
{
    const char *root = NULL, *native = NULL, *build = NULL;
    int list = 0;
    strv only = {0};
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--root") && i + 1 < argc) root = argv[++i];
        else if (!strcmp(argv[i], "--native") && i + 1 < argc) native = argv[++i];
        else if (!strcmp(argv[i], "--build") && i + 1 < argc) build = argv[++i];
        else if (!strcmp(argv[i], "--list")) list = 1;
        else if (!strcmp(argv[i], "--only")) { while (i + 1 < argc && argv[i + 1][0] != '-') sv_add(&only, argv[++i]); }
        else die("port: unknown argument %s", argv[i]);
    }
    if (!root || !native || !build) die("usage: gvxtranslate port --root TREE --native DIR --build DIR [--only NAME...] [--list]");
    char rr[PATH_MAX], rn[PATH_MAX], rb[PATH_MAX];
    if (!realpath(root, rr)) die("%s: %s", root, strerror(errno));
    mkdirs(native);
    mkdirs(build);
    if (!realpath(native, rn) || !realpath(build, rb)) die("%s: %s", native, strerror(errno));
    char *rtobj = fmt("%s/.rtobj", rb);
    setenv("GVX_RTOBJ", rtobj, 1);
    free(rtobj);
    strv files = {0};
    walk_files(rr, &files, "skip");
    int failed = 0;
    size_t rl = strlen(rr);
    for (int i = 0; i < files.n; i++) {
        if (!is_sparc_exec(files.v[i])) continue;
        const char *rel = files.v[i] + rl + 1;
        if (only.n) {
            int hit = 0;
            for (int k = 0; k < only.n; k++) if (!strcmp(only.v[k], rel) || !strcmp(only.v[k], base_of(rel))) hit = 1;
            if (!hit) continue;
        }
        if (list) { printf("%s\n", rel); continue; }
        char *out = fmt("%s/%s", rb, rel), *wk = fmt("%s.build", out), *od = dirname_of(out);
        mkdirs(od);
        printf("== %s\n", rel);
        fflush(stdout);
        if (build_program(files.v[i], out, wk, ncpu(), "-O2", cc_name(), 20000, 1)) {
            printf("!! failed to port %s\n", rel);
            failed++;
        } else {
            char *dst = fmt("%s/%s", rn, rel), *dd = dirname_of(dst), *nw = fmt("%s.new", dst);
            mkdirs(dd);
            if (copy_file(out, nw)) die("%s: %s", out, strerror(errno));
            chmod(nw, 0755);
            if (rename(nw, dst)) die("%s: %s", dst, strerror(errno));
            free(dst); free(dd); free(nw);
        }
        free(out); free(wk); free(od);
    }
    sv_free(&files);
    if (failed) { printf("gvxtranslate port: %d program(s) failed\n", failed); return 1; }
    return 0;
}

/* ------------------------------------------------------------------ xnskernel */
static int cmd_xnskernel(int argc, char **argv)
{
    const char *root = NULL, *out = NULL, *cache = NULL, *work = NULL;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--root") && i + 1 < argc) root = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--cache") && i + 1 < argc) cache = argv[++i];
        else if (!strcmp(argv[i], "--work") && i + 1 < argc) work = argv[++i];
        else die("xnskernel: unknown argument %s", argv[i]);
    }
    if (!root || !out || !cache) die("usage: gvxtranslate xnskernel --root ROOT --out PATH --cache DIR [--work DIR]");
    char *od = dirname_of(out);
    char *wk = work ? xstrdup(work) : fmt("%s/xnskernel.build", od);
    mkdirs(wk);
    mkdirs(od);
    strv srcs = {0};
    for (int i = 0; RT_SRC[i]; i++) { char *p = fmt("%s/runtime/%s", RUNTIME, RT_SRC[i]); sv_add(&srcs, p); free(p); }
    for (int i = 0; VFS_SRC[i]; i++) { char *p = fmt("%s/vfs/%s", RUNTIME, VFS_SRC[i]); sv_add(&srcs, p); free(p); }
    char *xk = fmt("%s/xnskernel", RUNTIME);
    DIR *dp = opendir(xk);
    if (!dp) die("%s: %s", xk, strerror(errno));
    strv xs = {0};
    struct dirent *e;
    while ((e = readdir(dp))) {
        size_t l = strlen(e->d_name);
        if (l > 2 && !strcmp(e->d_name + l - 2, ".c")) { char *p = fmt("%s/%s", xk, e->d_name); sv_add(&xs, p); free(p); }
    }
    closedir(dp);
    if (xs.n) qsort(xs.v, (size_t)xs.n, sizeof *xs.v, cmp_str);
    sv_addv(&srcs, &xs);
    if (build_and_link(&srcs, NULL, wk, "-O2", cc_name(), ncpu(), out, 1)) return 1;
    printf("built %s\n", out);
    /* the driver modules, into the runtime's module cache */
    strv drv = {0};
    for (int i = 0; DRIVERS[i]; i++) { char *p = fmt("%s/kernel/drv/%s", root, DRIVERS[i]); sv_add(&drv, p); free(p); }
    int rc = scan_modules(cache, &drv, ncpu() / 2 > 0 ? ncpu() / 2 : 1);
    sv_free(&drv); sv_free(&srcs); sv_free(&xs);
    free(xk); free(od); free(wk);
    return rc;
}

/* ------------------------------------------------------------------ small commands */
static int cmd_flags(int argc, char **argv)
{
    strv a = {0};
    if (argc >= 1 && !strcmp(argv[0], "xau")) xau_flags(&a);
    else if (argc == 0 || !strcmp(argv[0], "x11")) { x11_cflags(&a); x11_libs(&a); }
    else die("usage: gvxtranslate flags x11|xau");
    for (int i = 0; i < a.n; i++) printf("%s%s", i ? " " : "", a.v[i]);
    printf("\n");
    sv_free(&a);
    return 0;
}

static int cmd_images(int argc, char **argv)
{
    strv paths = {0};
    for (int i = 0; i < argc; i++) sv_add(&paths, argv[i]);
    mset s = {0};
    collect_modules(&paths, &s, 1);
    for (int i = 0; i < s.n; i++) printf("%s\t%#zx\t%zu\t%s\n", s.m[i].path, s.m[i].off, s.m[i].len, s.m[i].key);
    return 0;
}

static unsigned long octal(const uint8_t *p, size_t n)
{
    unsigned long v = 0;
    for (size_t i = 0; i < n && p[i]; i++) if (p[i] >= '0' && p[i] <= '7') v = v * 8 + (p[i] - '0');
    return v;
}

/* GlobalView's serialized NS file containers: a 512-byte NS header (magic 0x17ee), a tar
   header, the contents in 512-byte blocks */
static int cmd_nsls(int argc, char **argv)
{
    if (argc != 1) die("usage: gvxtranslate nsls FILE");
    size_t n;
    uint8_t *d = read_file(argv[0], &n);
    if (!d) die("%s: %s", argv[0], strerror(errno));
    size_t off = 0;
    while (off + 1024 <= n) {
        const uint8_t *ns = d + off, *th = d + off + 512;
        if (ns[0] != 0x17 || ns[1] != 0xee) { printf("stop at %#zx\n", off); break; }
        char name[101];
        memcpy(name, th, 100);
        name[100] = 0;
        unsigned long size = octal(th + 124, 12);
        printf("%#09zx type=%c size=%8lu nslen=%8u %s\n", off, th[156] ? th[156] : '0', size, be32(ns + 8), name);
        off += 1024 + (size + 511) / 512 * 512;
    }
    free(d);
    return 0;
}

static void find_runtime(const char *argv0)
{
    const char *e = getenv("GVX_RUNTIME");
    if (e && *e) { snprintf(RUNTIME, sizeof RUNTIME, "%s", e); return; }
    char self[PATH_MAX] = "";
#ifdef __APPLE__
    uint32_t sz = sizeof self;
    char raw[PATH_MAX];
    if (_NSGetExecutablePath(raw, &sz) || !realpath(raw, self)) self[0] = 0;
#else
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    self[k > 0 ? k : 0] = 0;
#endif
    if (!self[0] && !realpath(argv0, self)) snprintf(self, sizeof self, "%s", argv0);
    char *d = dirname_of(self), *dd = dirname_of(d);
    snprintf(RUNTIME, sizeof RUNTIME, "%s", dd);
    free(d); free(dd);
}

int main(int argc, char **argv)
{
#ifdef __APPLE__
    MACOS = 1;
#endif
    setvbuf(stdout, NULL, _IOLBF, 0);
    find_runtime(argv[0]);
    int a = 1;
    while (a + 1 < argc && !strcmp(argv[a], "--runtime")) { snprintf(RUNTIME, sizeof RUNTIME, "%s", argv[a + 1]); a += 2; }
    if (a >= argc) {
        fprintf(stderr, "usage: gvxtranslate [--runtime DIR] c|program|module|modules|ns|port|xnskernel|flags|images|nsls ...\n");
        return 2;
    }
    const char *c = argv[a];
    int n = argc - a - 1;
    char **v = argv + a + 1;
    if (!strcmp(c, "c")) return cmd_c(n, v);
    if (!strcmp(c, "program")) return cmd_program(n, v);
    if (!strcmp(c, "module")) return cmd_module(n, v);
    if (!strcmp(c, "modules")) return cmd_modules(n, v);
    if (!strcmp(c, "ns")) return cmd_ns(n, v);
    if (!strcmp(c, "port")) return cmd_port(n, v);
    if (!strcmp(c, "xnskernel")) return cmd_xnskernel(n, v);
    if (!strcmp(c, "flags")) return cmd_flags(n, v);
    if (!strcmp(c, "images")) return cmd_images(n, v);
    if (!strcmp(c, "nsls")) return cmd_nsls(n, v);
    die("unknown command %s", c);
}
