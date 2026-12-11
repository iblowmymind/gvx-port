/* exec.c - program execution for guests (see exec.h) */
#include "exec.h"
#include "vfs_internal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <stdarg.h>

/* the commands Xerox scripts and programs name that are the host's until gvsh */
static const struct { const char *path; int interp; int kind; } wellknown[] = {
    {"/bin/sh", GVX_INTERP_SH, GVX_EXEC_HOSTCMD}, {"/sbin/sh", GVX_INTERP_SH, GVX_EXEC_HOSTCMD},
    {"/usr/bin/sh", GVX_INTERP_SH, GVX_EXEC_HOSTCMD}, {"/bin/jsh", GVX_INTERP_SH, GVX_EXEC_HOSTCMD},
    {"/usr/bin/jsh", GVX_INTERP_SH, GVX_EXEC_HOSTCMD}, {"/usr/xpg4/bin/sh", GVX_INTERP_SH, GVX_EXEC_HOSTCMD},
    {"/bin/csh", GVX_INTERP_CSH, GVX_EXEC_HOSTCMD}, {"/usr/bin/csh", GVX_INTERP_CSH, GVX_EXEC_HOSTCMD},
    {"/bin/ksh", GVX_INTERP_KSH, GVX_EXEC_HOSTCMD}, {"/usr/bin/ksh", GVX_INTERP_KSH, GVX_EXEC_HOSTCMD},
    {"/bin/awk", GVX_INTERP_AWK, GVX_EXEC_HOSTCMD}, {"/usr/bin/awk", GVX_INTERP_AWK, GVX_EXEC_HOSTCMD},
    {"/bin/nawk", GVX_INTERP_AWK, GVX_EXEC_HOSTCMD}, {"/usr/bin/nawk", GVX_INTERP_AWK, GVX_EXEC_HOSTCMD},
    {"/bin/oawk", GVX_INTERP_AWK, GVX_EXEC_HOSTCMD}, {"/usr/bin/oawk", GVX_INTERP_AWK, GVX_EXEC_HOSTCMD},
    {"/usr/xpg4/bin/awk", GVX_INTERP_AWK, GVX_EXEC_HOSTCMD},
    {"/bin/pwd", GVX_INTERP_NONE, GVX_EXEC_PWD}, {"/usr/bin/pwd", GVX_INTERP_NONE, GVX_EXEC_PWD},
};
/* directories whose commands fall back to the host's of the same name */
static const char *const cmddirs[] = {"/bin/", "/usr/bin/", "/sbin/", "/usr/sbin/", "/usr/ucb/", "/usr/xpg4/bin/", NULL};

static int is_exec(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode) && access(p, X_OK) == 0;
}

const char *gvx_exec_host_interp(int interp)
{
    switch (interp) {
    case GVX_INTERP_SH: case GVX_INTERP_KSH:
        if (interp == GVX_INTERP_KSH && is_exec("/bin/ksh")) return "/bin/ksh";
        /* dash where there is one: closest to the Solaris Bourne shell */
        return is_exec("/bin/dash") ? "/bin/dash" : "/bin/sh";
    case GVX_INTERP_CSH:
        return is_exec("/bin/csh") ? "/bin/csh" : "/usr/bin/csh";
    case GVX_INTERP_AWK:
        return is_exec("/usr/bin/awk") ? "/usr/bin/awk" : "/bin/awk";
    }
    return NULL;
}

int gvx_exec_magic(const unsigned char *h, size_t n)
{
    if (n >= 20 && !memcmp(h, "\177ELF", 4)) {
        if (h[4] == 1 && h[5] == 2 && h[16] == 0 && h[17] == 2 && h[18] == 0 && h[19] == 2) return 's';
        if (h[4] == 2 && h[5] == 1) {
            unsigned m = h[18] | h[19] << 8;
#if defined(__x86_64__)
            if (m == 62) return 'n';
#elif defined(__aarch64__)
            if (m == 183) return 'n';
#endif
            (void)m;
        }
        return 'e';
    }
    if (n >= 4) {
        uint32_t le = h[0] | h[1] << 8 | h[2] << 16 | (uint32_t)h[3] << 24;
        uint32_t be = (uint32_t)h[0] << 24 | h[1] << 16 | h[2] << 8 | h[3];
        if (le == 0xfeedfacfu || be == 0xcafebabeu) {
#ifdef __APPLE__
            return 'n';
#else
            return 'e';
#endif
        }
    }
    if (n >= 2 && h[0] == '#' && h[1] == '!') return 'x';
    for (size_t i = 0; i < n; i++) if (!h[i]) return 'e';
    return 't';
}

static int wk_lookup(const char *p, int *interp)
{
    for (unsigned i = 0; i < sizeof wellknown / sizeof *wellknown; i++)
        if (!strcmp(p, wellknown[i].path)) { *interp = wellknown[i].interp; return wellknown[i].kind; }
    return 0;
}

/* the host's command for a Solaris command path (/usr/ucb/X and /bin/X may be /usr/bin/X) */
static int host_cmd(const char *g, char *out, size_t n)
{
    if (is_exec(g)) { snprintf(out, n, "%s", g); return 0; }
    const char *b = strrchr(g, '/');
    static const char *const dirs[] = {"/usr/bin/", "/bin/", "/usr/sbin/", "/sbin/", NULL};
    for (int i = 0; b && dirs[i]; i++) {
        snprintf(out, n, "%s%s", dirs[i], b + 1);
        if (is_exec(out)) return 0;
    }
    errno = ENOENT;
    return -1;
}

static int twin_of(const struct gvx_layout *L, struct vfs_idx *ix, const struct vfs_ientry *e, char *out, size_t n)
{
    if (!L || !ix || !e || !e->native) return 0;
    if ((size_t)snprintf(out, n, "%s/port-root/%s", L->release, vfs_idx_str(ix, e->native)) >= n) return 0;
    return is_exec(out);
}

/* a SPARC program: where its native code is */
static int sparc(struct vfs *v, const struct gvx_layout *L, const struct vfs_res *r, struct gvx_exec *x)
{
    struct vfs_idx *ix = v ? vfs_index(v) : NULL;
    x->kind = GVX_EXEC_FILE;
    /* the release's file at its own path, or a copy of it made there (fixval's stamp) */
    if (r->lower && r->lower->native && (r->ie == r->lower || (r->from_upper && !strcmp(r->origin, r->guest)))) {
        if (twin_of(L, ix, r->lower, x->path, sizeof x->path)) { x->via = GVX_VIA_LOWER; return 0; }
    }
    /* a copy that remembers which release file it came from */
    if (r->from_upper && r->origin[0] && ix) {
        const struct vfs_ientry *o = vfs_idx_lookup(ix, r->origin);
        if (twin_of(L, ix, o, x->path, sizeof x->path)) { x->via = GVX_VIA_ORIGIN; return 0; }
    }
    /* the same bytes as a release program */
    if (ix) {
        uint8_t h[32];
        if (vfs_sha256_file(r->host, h) == 0) {
            uint32_t ne = vfs_idx_count(ix);
            for (uint32_t i = 0; i < ne; i++) {
                const struct vfs_ientry *e = vfs_idx_entry(ix, i);
                if (e->type == VFS_T_FILE && e->native && !memcmp(e->sha256, h, 32) &&
                    twin_of(L, ix, e, x->path, sizeof x->path)) { x->via = GVX_VIA_CONTENT; return 0; }
            }
        }
    }
    if (gvx_sha1_file(r->host, x->sha1) < 0) return -1;
    if (L) {
        if ((size_t)snprintf(x->path, sizeof x->path, "%s/native-cache/exec/%s", L->release, x->sha1) < sizeof x->path &&
            is_exec(x->path)) { x->via = GVX_VIA_CACHE; return 0; }
        if ((size_t)snprintf(x->path, sizeof x->path, "%s/port-services/native-cache/exec/%s", L->data, x->sha1) >= sizeof x->path) {
            errno = ENAMETOOLONG;
            return -1;
        }
        if (is_exec(x->path)) { x->via = GVX_VIA_LOCALCACHE; return 0; }
    }
    x->kind = GVX_EXEC_TRANSLATE;
    snprintf(x->src, sizeof x->src, "%s", r->host);
    if (!L) x->path[0] = 0;
    return 0;
}

static int resolve(struct vfs *v, const struct gvx_layout *L, const char *path, struct gvx_exec *x, int depth);

static int script(struct vfs *v, const struct gvx_layout *L, const unsigned char *h, size_t n, struct gvx_exec *x, int depth)
{
    x->kind = GVX_EXEC_SCRIPT;
    x->bridge = 1;
    char line[512];
    size_t l = 0;
    for (size_t i = 2; i < n && h[i] != '\n' && l < sizeof line - 1; i++) line[l++] = (char)h[i];
    line[l] = 0;
    char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    char *ip = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    if (*p) *p++ = 0;
    while (*p == ' ' || *p == '\t') p++;
    char *e = p + strlen(p);
    while (e > p && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
    snprintf(x->interp_arg, sizeof x->interp_arg, "%s", p);
    if (!*ip) { errno = ENOEXEC; return -1; }
    int interp = GVX_INTERP_NONE, k = wk_lookup(ip, &interp);
    if (k == GVX_EXEC_HOSTCMD) {
        x->interp = interp;
        snprintf(x->path, sizeof x->path, "%s", gvx_exec_host_interp(interp));
        return 0;
    }
    /* another interpreter: a program of the guest's */
    if (depth > 0) { errno = ELOOP; return -1; }
    struct gvx_exec *ix = malloc(sizeof *ix);
    int rc = resolve(v, L, ip, ix, depth + 1);
    if (rc == 0 && ix->kind != GVX_EXEC_FILE) { errno = ENOEXEC; rc = -1; }
    if (rc == 0) {
        snprintf(x->path, sizeof x->path, "%s", ix->path);
        x->interp = GVX_INTERP_NONE;
        x->bridge = 0;
    }
    free(ix);
    return rc;
}

static int resolve(struct vfs *v, const struct gvx_layout *L, const char *path, struct gvx_exec *x, int depth)
{
    memset(x, 0, sizeof *x);
    char norm[VFS_PATH_MAX];
    if (path[0] == '/' && vfs_normalize(path, norm, sizeof norm) == 0) {
        int interp = 0, k = wk_lookup(norm, &interp);
        if (k) {
            x->kind = k;
            x->interp = interp;
            x->bridge = k == GVX_EXEC_HOSTCMD;
            snprintf(x->guest, sizeof x->guest, "%s", norm);
            if (interp) snprintf(x->path, sizeof x->path, "%s", gvx_exec_host_interp(interp));
            return 0;
        }
    }
    struct vfs_res *r = calloc(1, sizeof *r);
    int rc = -1;
    if (!v) {
        /* no session: the host's file system */
        snprintf(r->guest, sizeof r->guest, "%s", path);
        snprintf(r->host, sizeof r->host, "%s", path);
        r->exists = access(path, F_OK) == 0;
        r->kind = VFS_HOST;
    } else if (vfs_resolve(v, path, 0, r) < 0) {
        /* a directory on the way is missing (/bin, /usr/ucb ...): the guest path */
        if (errno != ENOENT && errno != ENOTDIR) goto out;
        if (path[0] == '/') vfs_normalize(path, r->guest, sizeof r->guest);
        else {
            char t[2 * VFS_PATH_MAX];
            snprintf(t, sizeof t, "%s/%s", vfs_getcwd(v), path);
            if (vfs_normalize(t, r->guest, sizeof r->guest) < 0) goto out;
        }
        r->exists = 0;
    }
    snprintf(x->guest, sizeof x->guest, "%s", r->guest);
    if (!r->exists) {
        for (int i = 0; v && cmddirs[i]; i++) {
            if (strncmp(r->guest, cmddirs[i], strlen(cmddirs[i]))) continue;
            if (host_cmd(r->guest, x->path, sizeof x->path) < 0) goto out;
            x->kind = GVX_EXEC_HOSTCMD;
            x->bridge = 1;
            rc = 0;
            goto out;
        }
        errno = ENOENT;
        goto out;
    }
    struct stat st;
    if (stat(r->host, &st) < 0) goto out;
    if (S_ISDIR(st.st_mode) || !S_ISREG(st.st_mode)) { errno = EACCES; goto out; }
    if (v ? vfs_access(v, r->guest, X_OK) < 0 : access(r->host, X_OK) < 0) goto out;
    if (r->pinned) {
        x->kind = GVX_EXEC_FILE;
        snprintf(x->path, sizeof x->path, "%s", r->host);
        rc = 0;
        goto out;
    }
    unsigned char h[512];
    int fd = open(r->host, O_RDONLY | O_CLOEXEC);
    if (fd < 0) goto out;
    ssize_t n = read(fd, h, sizeof h);
    close(fd);
    if (n < 0) goto out;
    switch (gvx_exec_magic(h, (size_t)n)) {
    case 'n':
        x->kind = GVX_EXEC_FILE;
        snprintf(x->path, sizeof x->path, "%s", r->host);
        rc = 0;
        break;
    case 's':
        rc = sparc(v, L, r, x);
        break;
    case 'x':
        rc = script(v, L, h, (size_t)n, x, depth);
        break;
    case 't':
        x->kind = GVX_EXEC_SCRIPT;
        x->bridge = 1;
        x->interp = GVX_INTERP_SH;
        snprintf(x->path, sizeof x->path, "%s", gvx_exec_host_interp(GVX_INTERP_SH));
        rc = 0;
        break;
    default:
        errno = ENOEXEC;
    }
out:
    free(r);
    return rc;
}

int gvx_exec_resolve(struct vfs *v, const struct gvx_layout *L, const char *path, struct gvx_exec *x)
{
    if (!path || !*path) { errno = ENOENT; return -1; }
    return resolve(v, L, path, x, 0);
}

/* "sh -c CMD": a failing special built-in such as cd ends a non-interactive Solaris
   Bourne shell; dash goes on */
static char sh_wrap[] = "cd() { command cd \"$@\" || exit 1; }; __gvx_c=$1; shift; eval \"$__gvx_c\"";

int gvx_exec_argv(const struct gvx_exec *x, char *const argv[], char **out, int max)
{
    int argc = 0, n = 0;
    while (argv && argv[argc]) argc++;
#define PUT(s) do { if (n >= max - 1) { errno = E2BIG; return -1; } out[n++] = (char *)(s); } while (0)
    switch (x->kind) {
    case GVX_EXEC_SCRIPT:
        PUT(x->interp ? x->path : (argc ? argv[0] : x->path));
        if (x->interp_arg[0]) PUT(x->interp_arg);
        PUT(x->guest);
        for (int i = 1; i < argc; i++) PUT(argv[i]);
        break;
    case GVX_EXEC_HOSTCMD:
        PUT(argc ? argv[0] : x->path);
        if (x->interp == GVX_INTERP_SH && argc == 3 && !strcmp(argv[1], "-c")) {
            PUT("-c"); PUT(sh_wrap); PUT("sh"); PUT(argv[2]);
            break;
        }
        for (int i = 1; i < argc; i++) PUT(argv[i]);
        break;
    default:
        for (int i = 0; i < argc; i++) PUT(argv[i]);
        if (!argc) PUT(x->guest);
    }
#undef PUT
    out[n] = NULL;
    return n;
}

/* ------------------------------------------------------------------ running it */
/* environment entries every program of the session gets, also when the guest builds an
   environment of its own (the File Service's 58adm starts VCSR with one) */
static const char *const session_env[] = {
    "GVX_HOME", "GVX_SESSION", "GVX_FAKEROOT", "GVX_LOG", "GVX_TRACE", "GVX_XNSK_SOCKET", "GVX_TEST_PAGESIZE",
    "GVX_SHM_ARENA", "GVX_WAKE_PIPE", "GVX_PRINTER_DEV", "GVX_CACHE_STRICT", "GVX_MODPORT", "GVX_BRIDGE",
};
#define NSESSION_ENV (sizeof session_env / sizeof *session_env)

static void say(void (*log)(const char *), const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(void (*log)(const char *), const char *fmt, ...)
{
    if (!log) return;
    char b[2 * VFS_PATH_MAX];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    log(b);
}

static int env_find(char **env, int n, const char *name)
{
    size_t l = strlen(name);
    for (int i = 0; i < n; i++) if (!strncmp(env[i], name, l) && env[i][l] == '=') return i;
    return -1;
}
static void env_set(char **env, int *n, int max, const char *name, char *kv)
{
    int i = env_find(env, *n, name);
    if (i >= 0) env[i] = kv;
    else if (*n < max - 1) { env[(*n)++] = kv; env[*n] = NULL; }
}
static void env_unset(char **env, int *n, const char *name)
{
    int i;
    while ((i = env_find(env, *n, name)) >= 0) {
        memmove(env + i, env + i + 1, (size_t)(*n - i) * sizeof *env);
        (*n)--;
    }
}

static int mkdirs_to(const char *file)
{
    char d[VFS_PATH_MAX];
    snprintf(d, sizeof d, "%s", file);
    for (char *q = d + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(d, 0755); *q = '/'; }
    return 0;
}

/* the fallback: translate a SPARC program into the install's own cache */
static int translate(const struct gvx_layout *L, const struct gvx_exec *x, void (*log)(const char *))
{
    const char *strict = getenv("GVX_CACHE_STRICT");
    if (strict && *strict == '1') {
        say(log, "exec %s: no native code (sha1 %s) and GVX_CACHE_STRICT=1", x->guest, x->sha1);
        errno = ENOEXEC;
        return -1;
    }
    char tool[VFS_PATH_MAX], out[VFS_PATH_MAX + 32], work[VFS_PATH_MAX + 16], logf[VFS_PATH_MAX];
    gvx_layout_path(L, L->release, "port-services/translator/build.py", tool, sizeof tool);
    snprintf(out, sizeof out, "%s.tmp%d", x->path, (int)getpid());
    snprintf(work, sizeof work, "%s.build", x->path);
    gvx_layout_path(L, L->logs, "translate.log", logf, sizeof logf);
    mkdirs_to(x->path);
    say(log, "exec %s: translating (sha1 %s) into %s", x->guest, x->sha1, x->path);
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        int lf = open(logf, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (lf >= 0) { dup2(lf, 1); dup2(lf, 2); }
        int nf = open("/dev/null", O_RDONLY);
        if (nf >= 0) dup2(nf, 0);
        unsetenv("GVX_SESSION");
        unsetenv("LD_PRELOAD");
        execlp("python3", "python3", "-I", tool, x->src, out, "--work", work, (char *)NULL);
        _exit(127);
    }
    int st;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR) ;
    if (!WIFEXITED(st) || WEXITSTATUS(st) || rename(out, x->path) < 0) {
        unlink(out);
        say(log, "exec %s: translation failed (see %s)", x->guest, logf);
        errno = ENOEXEC;
        return -1;
    }
    return 0;
}

int gvx_exec_run(struct vfs *v, const struct gvx_layout *L, const char *path, char *const argv[], char *const envp[],
                 void (*log)(const char *))
{
    struct gvx_exec *x = malloc(sizeof *x);
    if (!x) { errno = ENOMEM; return -1; }
    if (gvx_exec_resolve(v, L, path, x) < 0) { int e = errno; free(x); errno = e; return -1; }
    if (x->kind == GVX_EXEC_PWD) {
        /* the program would print the working directory and exit */
        printf("%s\n", vfs_getcwd(v));
        fflush(NULL);
        _exit(0);
    }
    if (x->kind == GVX_EXEC_TRANSLATE && translate(L, x, log) < 0) { int e = errno; free(x); errno = e; return -1; }
    /* the environment: the caller's, the session's settings, the working directory, and for
       host programs the shell bridge */
    static char *env[1024];
    static char kv[NSESSION_ENV][2048], cwdkv[VFS_PATH_MAX + 16], prekv[VFS_PATH_MAX + 16];
    int n = 0;
    while (envp && envp[n] && n < 980) { env[n] = envp[n]; n++; }
    env[n] = NULL;
    for (unsigned k = 0; k < NSESSION_ENV; k++) {
        const char *val = getenv(session_env[k]);
        if (!val || env_find(env, n, session_env[k]) >= 0) continue;
        snprintf(kv[k], sizeof kv[k], "%s=%s", session_env[k], val);
        env_set(env, &n, 1024, session_env[k], kv[k]);
    }
    snprintf(cwdkv, sizeof cwdkv, "GVX_CWD=%s", vfs_getcwd(v));
    env_set(env, &n, 1024, "GVX_CWD", cwdkv);
    char *const *nargv = argv;
    static char *av[1024];
    if (x->kind == GVX_EXEC_SCRIPT || x->kind == GVX_EXEC_HOSTCMD) {
        if (gvx_exec_argv(x, argv, av, 1024) < 0) { free(x); errno = E2BIG; return -1; }
        nargv = av;
    }
    if (x->bridge) {
        char lib[VFS_PATH_MAX];
        const char *b = getenv("GVX_BRIDGE");
        if (!b || !*b) b = gvx_layout_path(L, L->release, "port-services/lib/gvxbridge.so", lib, sizeof lib);
        snprintf(prekv, sizeof prekv, "LD_PRELOAD=%s", b);
        env_set(env, &n, 1024, "LD_PRELOAD", prekv);
        /* the host program's own working directory: the guest's, where the host has it */
        struct vfs_res *res = malloc(sizeof *res);
        if (res && vfs_resolve(v, ".", 0, res) == 0 && res->host[0] && chdir(res->host) == 0) { }
        else if (chdir("/") < 0) { /* nothing better */ }
        free(res);
    } else
        env_unset(env, &n, "LD_PRELOAD");
    if (log && getenv("GVX_TRACE") && *getenv("GVX_TRACE")) {
        char ab[2048];
        int o = 0;
        for (int k = 0; nargv[k] && o < 2000; k++) o += snprintf(ab + o, sizeof ab - o, " '%s'", nargv[k]);
        say(log, "execve(\"%s\") -> %s%s", path, x->path, ab);
    }
    fflush(NULL);
    execve(x->path, nargv, env);
    int e = errno;
    say(log, "execve(\"%s\") -> %s: %s", path, x->path, strerror(e));
    free(x);
    errno = e;
    return -1;
}
