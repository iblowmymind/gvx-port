/*
 * release.c - releases, backups, doctor and licence of an install (the reorganization plan,
 * section 11).
 *
 *   gvxctl release list
 *   gvxctl release add PACKAGE.tar.gz|DIR [--prefix DIR] [--sds yes|no] [--standalone yes|no]
 *                      [--license FILE | --no-license] [--path yes|no] [--yes] [--force]
 *   gvxctl release use ID
 *   gvxctl release remove ID
 *   gvxctl backup create [NAME] | list | restore NAME
 *   gvxctl doctor
 *   gvxctl license FILE
 *
 * A release is a directory releases/<id> that nothing writes to after it was added: it is
 * copied to releases/<id>.partial, verified (verify_release: the indexes against the
 * manifest, every file of the layers against its hash in the indexes, every other file
 * against release.sha256, no file that is in neither), made read-only and renamed into
 * place.  The first release added to a directory makes the install: config/gvx-port.toml
 * (with the answers to the questions), data/, run/, logs/, backups/, bin/gvxctl and
 * bin/startgvx, and becomes the current one.  "use" points releases/current at another
 * release (a new link renamed over the old one) and changes nothing else: what the user
 * and GlobalView wrote stays in data/, and the stale-shadow rule of the VFS (section 4.5)
 * lets a newer release's programs win over copies made under the older one.  "use",
 * "remove", "backup create" and "backup restore" hold the session lock: they refuse while
 * a session runs, and no session starts while they work.
 *
 * Backups: backups/<UTC time>-<release id>[-NAME].tar.gz with config/ and data/, written
 * by the host's tar with extended attributes (the VFS keeps owners, modes and origins in
 * them); create checks that tar kept them by reading one back.  restore moves the present
 * config/ and data/ to backups/pre-restore-<time>/ and unpacks the backup.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
#include "gvxctl.h"
#include "layout.h"
#include "sha256.h"
#include "vfs.h"
#include "vfs_internal.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PMAX VFS_PATH_MAX

static void msg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void msg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("gvxctl: ");
    vprintf(fmt, ap);
    putchar('\n');
    fflush(stdout);
    va_end(ap);
}
static int err(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int err(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fflush(stdout);
    fprintf(stderr, "gvxctl: ");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    return 1;
}

/* ------------------------------------------------------------------ small helpers */
static int is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static int exists(const char *p) { struct stat st; return lstat(p, &st) == 0; }

static void mkdirs(const char *p, mode_t m)
{
    char d[PMAX];
    snprintf(d, sizeof d, "%s", p);
    for (char *s = d + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(d, 0755); *s = '/'; }
    mkdir(d, m);
}

/* remove a tree (also one made read-only) */
static int rm_tree(const char *p)
{
    struct stat st;
    if (lstat(p, &st) < 0) return errno == ENOENT ? 0 : -1;
    if (S_ISDIR(st.st_mode)) {
        chmod(p, 0700);
        DIR *d = opendir(p);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char c[PMAX];
            snprintf(c, sizeof c, "%s/%s", p, e->d_name);
            rm_tree(c);
        }
        if (d) closedir(d);
        return rmdir(p);
    }
    return unlink(p);
}

/* the tree's files and directories made read-only (the release), or writable again */
static void set_writable(const char *p, int w)
{
    struct stat st;
    if (lstat(p, &st) < 0 || S_ISLNK(st.st_mode)) return;
    mode_t m = st.st_mode & 07777;
    if (S_ISDIR(st.st_mode)) {
        if (w) chmod(p, m | 0700);
        DIR *d = opendir(p);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char c[PMAX];
            snprintf(c, sizeof c, "%s/%s", p, e->d_name);
            set_writable(c, w);
        }
        if (d) closedir(d);
    }
    chmod(p, w ? m | 0200 : m & ~0222);
}

/* copy a tree: directories, regular files (mode without setuid/setgid, mtime kept),
   symbolic links; anything else is an error */
static int copy_tree(const char *src, const char *dst)
{
    struct stat st;
    if (lstat(src, &st) < 0) return err("%s: %s", src, strerror(errno)), -1;
    if (S_ISLNK(st.st_mode)) {
        char t[PMAX];
        ssize_t l = readlink(src, t, sizeof t - 1);
        if (l < 0) return err("%s: %s", src, strerror(errno)), -1;
        t[l] = 0;
        if (symlink(t, dst) < 0) return err("%s: %s", dst, strerror(errno)), -1;
        /* the link's own time too: nothing of a release is newer than the release */
        struct timeval lt[2] = {{st.st_atime, 0}, {st.st_mtime, 0}};
        lutimes(dst, lt);
        return 0;
    }
    if (S_ISDIR(st.st_mode)) {
        if (mkdir(dst, 0700) < 0 && errno != EEXIST) return err("%s: %s", dst, strerror(errno)), -1;
        DIR *d = opendir(src);
        if (!d) return err("%s: %s", src, strerror(errno)), -1;
        struct dirent *e;
        int rc = 0;
        while (rc == 0 && (e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char a[PMAX], b[PMAX];
            snprintf(a, sizeof a, "%s/%s", src, e->d_name);
            snprintf(b, sizeof b, "%s/%s", dst, e->d_name);
            rc = copy_tree(a, b);
        }
        closedir(d);
        chmod(dst, (st.st_mode & 0777) | 0700);
        struct timeval tv[2] = {{st.st_atime, 0}, {st.st_mtime, 0}};
        utimes(dst, tv);
        return rc;
    }
    if (!S_ISREG(st.st_mode)) return err("%s: not a file, directory or symbolic link", src), -1;
    int in = open(src, O_RDONLY);
    if (in < 0) return err("%s: %s", src, strerror(errno)), -1;
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (out < 0) { close(in); return err("%s: %s", dst, strerror(errno)), -1; }
    static char buf[1 << 16];
    ssize_t r;
    int rc = 0;
    while ((r = read(in, buf, sizeof buf)) > 0)
        if (write(out, buf, (size_t)r) != r) { rc = (err("%s: %s", dst, strerror(errno)), -1); break; }
    if (r < 0) rc = (err("%s: %s", src, strerror(errno)), -1);
    close(in);
    if (close(out) < 0 && !rc) rc = (err("%s: %s", dst, strerror(errno)), -1);
    chmod(dst, (st.st_mode & 0777) | 0600);
    struct timeval tv[2] = {{st.st_atime, 0}, {st.st_mtime, 0}};
    utimes(dst, tv);
    return rc;
}

static char *slurp(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    size_t cap = 1 << 16, l = 0, r;
    char *b = malloc(cap + 1);
    while (b && (r = fread(b + l, 1, cap - l, f)) > 0)
        if ((l += r) == cap) b = realloc(b, (cap *= 2) + 1);
    fclose(f);
    if (!b) return NULL;
    b[l] = 0;
    if (n) *n = l;
    return b;
}

/* a "key": "string" field of a JSON text (the manifest's head) */
static int json_str(const char *j, const char *key, char *out, size_t n)
{
    char k[128];
    snprintf(k, sizeof k, "\"%s\":", key);
    const char *p = strstr(j, k);
    if (!p) return -1;
    p += strlen(k);
    while (*p == ' ') p++;
    if (*p++ != '"') return -1;
    size_t l = strcspn(p, "\"");
    if (l >= n) return -1;
    memcpy(out, p, l);
    out[l] = 0;
    return 0;
}

/* this computer's platform as release ids and manifests name it */
const char *gvx_host_platform(void)
{
#if defined(__APPLE__) && defined(__aarch64__)
    return "macos-arm64";
#elif defined(__APPLE__) && defined(__x86_64__)
    return "macos-x86_64";
#elif defined(__linux__) && defined(__aarch64__)
    return "linux-arm64";
#elif defined(__linux__) && defined(__x86_64__)
    return "linux-x86_64";
#else
    return "unknown";
#endif
}

/* run a host program (argv), stdout/stderr as they are or to /dev/null: exit status */
static int run(char *const argv[], int quiet)
{
    fflush(NULL);
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        if (quiet) {
            int nul = open("/dev/null", O_WRONLY);
            if (nul >= 0) { dup2(nul, 1); dup2(nul, 2); }
        }
        execvp(argv[0], argv);
        fprintf(stderr, "gvxctl: %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    int st;
    while (waitpid(p, &st, 0) < 0)
        if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

static int on_path(const char *prog)
{
    const char *path = getenv("PATH");
    char b[PMAX];
    for (const char *d = path ? path : ""; *d;) {
        size_t l = strcspn(d, ":");
        snprintf(b, sizeof b, "%.*s/%s", (int)l, d, prog);
        if (access(b, X_OK) == 0) return 1;
        d += l + (d[l] == ':');
    }
    return 0;
}

static void utc_stamp(char *out, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(out, n, "%Y%m%dT%H%M%SZ", &tm);
}

/* ------------------------------------------------------------------ the session lock */
/* take run/session.lock without waiting long: 0 with *fd held (no session runs, and none
   starts until it is closed), -1 with errno EWOULDBLOCK while a session runs */
static int session_lock(const char *home, int *fd)
{
    char p[PMAX];
    snprintf(p, sizeof p, "%s/run", home);
    mkdirs(p, 0755);
    snprintf(p, sizeof p, "%s/run/session.lock", home);
    *fd = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (*fd < 0) return -1;
    for (int i = 0; i < 10; i++) {
        if (flock(*fd, LOCK_EX | LOCK_NB) == 0) return 0;
        if (errno != EWOULDBLOCK) break;
        usleep(100000);
    }
    close(*fd);
    *fd = -1;
    errno = EWOULDBLOCK;
    return -1;
}

static int current_id(const char *home, char *id, size_t n)
{
    char p[PMAX], t[PMAX];
    snprintf(p, sizeof p, "%s/releases/current", home);
    ssize_t l = readlink(p, t, sizeof t - 1);
    if (l <= 0) return -1;
    t[l] = 0;
    const char *b = strrchr(t, '/');
    snprintf(id, n, "%s", b ? b + 1 : t);
    return 0;
}

/* an id names a release directory: no slashes, no dot files, not "current" */
static int valid_id(const char *id)
{
    return *id && id[0] != '.' && !strchr(id, '/') && strcmp(id, "current") && !strstr(id, ".partial");
}

/* ------------------------------------------------------------------ verification */
struct sums { char **path; uint8_t (*h)[32]; size_t n; };
static int sums_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* release.sha256: "<sha256 hex>  <path>" lines, as sha256sum writes them */
static int sums_load(const char *file, struct sums *s)
{
    size_t len;
    char *t = slurp(file, &len);
    if (!t) return -1;
    size_t lines = 0;
    for (size_t i = 0; i < len; i++) lines += t[i] == '\n';
    s->path = calloc(lines + 1, sizeof *s->path);
    s->h = calloc(lines + 1, sizeof *s->h);
    s->n = 0;
    char *save = NULL;
    for (char *l = strtok_r(t, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        if (strlen(l) < 67 || l[64] != ' ' || l[65] != ' ') continue;
        for (int i = 0; i < 32; i++) {
            unsigned v;
            if (sscanf(l + 2 * i, "%2x", &v) != 1) v = 0;
            s->h[s->n][i] = (uint8_t)v;
        }
        s->path[s->n] = strdup(l + 66);
        s->n++;
    }
    free(t);
    /* sorted by path, with the hashes alongside */
    char **ps = malloc((s->n + 1) * sizeof *ps);
    for (size_t i = 0; i < s->n; i++) {
        ps[i] = malloc(strlen(s->path[i]) + 1 + 32);
        strcpy(ps[i], s->path[i]);
        memcpy(ps[i] + strlen(s->path[i]) + 1, s->h[i], 32);
        free(s->path[i]);
    }
    qsort(ps, s->n, sizeof *ps, sums_cmp);
    for (size_t i = 0; i < s->n; i++) {
        s->path[i] = ps[i];
        memcpy(s->h[i], ps[i] + strlen(ps[i]) + 1, 32);
    }
    free(ps);
    return 0;
}
static long sums_find(const struct sums *s, const char *path)
{
    size_t lo = 0, hi = s->n;
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        int c = strcmp(s->path[m], path);
        if (!c) return (long)m;
        if (c < 0) lo = m + 1;
        else hi = m;
    }
    return -1;
}
static void sums_free(struct sums *s)
{
    for (size_t i = 0; i < s->n; i++) free(s->path[i]);
    free(s->path);
    free(s->h);
    memset(s, 0, sizeof *s);
}

struct verify { const char *dir; int problems, quiet; long files; struct sums sums; uint8_t *seen; };
static void problem(struct verify *v, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void problem(struct verify *v, const char *fmt, ...)
{
    v->problems++;
    if (v->problems > 50) { if (v->problems == 51) printf("  ... (more)\n"); return; }
    va_list ap;
    va_start(ap, fmt);
    printf("  ");
    vprintf(fmt, ap);
    putchar('\n');
    va_end(ap);
}

/* every regular file of the release must be in release.sha256 with its hash (the layer
   files too: they are also checked against the indexes) */
static void walk_release(struct verify *v, const char *rel)
{
    char p[PMAX];
    snprintf(p, sizeof p, "%s%s%s", v->dir, *rel ? "/" : "", rel);
    DIR *d = opendir(p);
    if (!d) { problem(v, "%s: %s", *rel ? rel : ".", strerror(errno)); return; }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char r[PMAX], h[PMAX];
        snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
        snprintf(h, sizeof h, "%s/%s", v->dir, r);
        struct stat st;
        if (lstat(h, &st) < 0) continue;
        if (S_ISDIR(st.st_mode)) { walk_release(v, r); continue; }
        if (!S_ISREG(st.st_mode)) continue;
        if (!*rel && !strcmp(e->d_name, "release.sha256")) continue;
        long k = sums_find(&v->sums, r);
        if (k < 0) { problem(v, "%s: not part of the release (not in release.sha256)", r); continue; }
        v->seen[k] = 1;
        uint8_t got[32];
        if (vfs_sha256_file(h, got) < 0) problem(v, "%s: %s", r, strerror(errno));
        else if (memcmp(got, v->sums.h[k], 32)) problem(v, "%s: changed (its checksum does not match the one in release.sha256)", r);
        v->files++;
    }
    closedir(d);
}

/* the index's entries against the files of its layers */
static void check_index(struct verify *v, const char *name)
{
    char p[PMAX];
    snprintf(p, sizeof p, "%s/%s", v->dir, name);
    struct vfs_idx *ix = vfs_idx_open(p);
    if (!ix) { problem(v, "%s: %s", name, strerror(errno)); return; }
    for (uint32_t i = 0; i < vfs_idx_count(ix); i++) {
        const struct vfs_ientry *e = vfs_idx_entry(ix, i);
        char g[PMAX], h[PMAX];
        vfs_idx_path(ix, e, g, sizeof g);
        const char *disk = e->disk ? vfs_idx_str(ix, e->disk) : g + 1;
        if (*disk) snprintf(h, sizeof h, "%s/%s/%s", v->dir, vfs_idx_layer(ix, e->layer), disk);
        else snprintf(h, sizeof h, "%s/%s", v->dir, vfs_idx_layer(ix, e->layer));
        struct stat st;
        if (lstat(h, &st) < 0) { problem(v, "%s: %s is missing (%s)", name, g, strerror(errno)); continue; }
        if (e->type == VFS_T_DIR && !S_ISDIR(st.st_mode)) problem(v, "%s: %s is not a directory", name, g);
        if (e->type == VFS_T_LINK) {
            char t[PMAX];
            ssize_t l = S_ISLNK(st.st_mode) ? readlink(h, t, sizeof t - 1) : -1;
            if (l < 0) { problem(v, "%s: %s is not a symbolic link", name, g); continue; }
            t[l] = 0;
            if (strcmp(t, vfs_idx_str(ix, e->link))) problem(v, "%s: %s points elsewhere", name, g);
        }
        if (e->type == VFS_T_FILE) {
            if (!S_ISREG(st.st_mode) || (uint64_t)st.st_size != e->size) { problem(v, "%s: %s changed size", name, g); continue; }
            /* (hashed with release.sha256 too; here the index's own hash) */
            uint8_t got[32];
            if (vfs_sha256_file(h, got) < 0 || memcmp(got, e->sha256, 32)) problem(v, "%s: %s does not match its sha256", name, g);
            if (e->native) {
                char t[PMAX];
                snprintf(t, sizeof t, "%s/port-root/%s", v->dir, vfs_idx_str(ix, e->native));
                if (access(t, X_OK) < 0) problem(v, "%s: the native twin of %s is missing", name, g);
            }
        }
    }
    vfs_idx_close(ix);
}

/* the manifest is what gvxidx makes of vfs-sds.idx (with the manifest's own head) */
static void check_manifest(struct verify *v, const char *scratch, char *id, size_t idn, char *platform, size_t pn)
{
    char mp[PMAX], ip[PMAX];
    snprintf(mp, sizeof mp, "%s/manifest.json", v->dir);
    size_t ml;
    char *m = slurp(mp, &ml);
    if (!m) { problem(v, "manifest.json: %s", strerror(errno)); return; }
    if (json_str(m, "release", id, idn) < 0 || json_str(m, "platform", platform, pn) < 0)
        problem(v, "manifest.json names no release and platform");
    char *schema = strstr(m, "\n  \"schema\":");
    snprintf(ip, sizeof ip, "%s/vfs-sds.idx", v->dir);
    struct vfs_idx *ix = vfs_idx_open(ip);
    if (!ix) snprintf(ip, sizeof ip, "%s/vfs-nosds.idx", v->dir), ix = vfs_idx_open(ip);
    if (!schema || !ix) {
        problem(v, "manifest.json: %s", ix ? "no schema line" : "no index to compare it with");
        if (ix) vfs_idx_close(ix);
        free(m);
        return;
    }
    schema[1] = 0;   /* the head: the lines before "schema" (gvxidx adds them back) */
    char head[4096];
    snprintf(head, sizeof head, "%s", strchr(m, '\n') ? strchr(m, '\n') + 1 : "");
    schema[1] = ' ';
    if (vfs_idx_manifest(ix, scratch, head) < 0) problem(v, "%s: %s", scratch, strerror(errno));
    else {
        size_t gl;
        char *g = slurp(scratch, &gl);
        if (!g || gl != ml || memcmp(g, m, ml)) problem(v, "manifest.json does not describe %s", strrchr(ip, '/') + 1);
        free(g);
    }
    unlink(scratch);
    vfs_idx_close(ix);
    free(m);
}

/* the whole check of a release directory; scratch: a file name it may write and remove.
   Returns the number of problems (printed). */
int gvx_release_verify(const char *dir, const char *scratch, char *id, size_t idn, char *platform, size_t pn)
{
    struct verify v = {.dir = dir};
    char p[PMAX];
    id[0] = platform[0] = 0;
    check_manifest(&v, scratch, id, idn, platform, pn);
    snprintf(p, sizeof p, "%s/vfs-nosds.idx", dir);
    if (exists(p)) check_index(&v, "vfs-nosds.idx");
    else problem(&v, "vfs-nosds.idx is missing");
    snprintf(p, sizeof p, "%s/variants/sds", dir);
    if (is_dir(p)) check_index(&v, "vfs-sds.idx");
    snprintf(p, sizeof p, "%s/release.sha256", dir);
    if (sums_load(p, &v.sums) < 0) problem(&v, "release.sha256: %s", strerror(errno));
    else {
        v.seen = calloc(v.sums.n + 1, 1);
        walk_release(&v, "");
        for (size_t i = 0; i < v.sums.n; i++)
            if (!v.seen[i]) problem(&v, "%s is missing", v.sums.path[i]);
        free(v.seen);
        sums_free(&v.sums);
    }
    return v.problems;
}

/* ------------------------------------------------------------------ release add */
struct addopts { const char *prefix, *license; int sds, standalone, nolicense, yes, force, path; };

static int ask_yesno(const char *q, int def, int yes)
{
    if (yes || !isatty(0)) return def;
    printf("%s (yes/no) [%s]: ", q, def ? "yes" : "no");
    fflush(stdout);
    char b[64];
    if (!fgets(b, sizeof b, stdin)) return def;
    return b[0] == '\n' ? def : (b[0] == 'y' || b[0] == 'Y');
}
static int parse_yesno(const char *s)
{
    if (!strcmp(s, "yes") || !strcmp(s, "true") || !strcmp(s, "on") || !strcmp(s, "1")) return 1;
    if (!strcmp(s, "no") || !strcmp(s, "false") || !strcmp(s, "off") || !strcmp(s, "0")) return 0;
    return -1;
}

/* SRC: a package (.tar.gz: install.sh and release/<id>), a distribution directory (the
   same, unpacked; build.sh's build/) or a release directory (with manifest.json).  The
   release directory into rel. */
static int find_release_dir(const char *src, char *rel, size_t n)
{
    char p[PMAX];
    snprintf(p, sizeof p, "%s/manifest.json", src);
    if (exists(p)) { snprintf(rel, n, "%s", src); return 0; }
    /* <src>/release/<id>, or <src>/<package dir>/release/<id> (an unpacked package) */
    for (int depth = 0; depth < 2; depth++) {
        DIR *d = opendir(src);
        struct dirent *e;
        int found = 0;
        while (d && (e = readdir(d)) && !found) {
            if (e->d_name[0] == '.') continue;
            char c[PMAX];
            snprintf(c, sizeof c, "%s/%s", src, e->d_name);
            if (depth == 0 && strcmp(e->d_name, "release")) continue;
            if (depth == 1) snprintf(c, sizeof c, "%s/%s/release", src, e->d_name);
            DIR *r = opendir(c);
            struct dirent *f;
            while (r && (f = readdir(r)) && !found) {
                if (f->d_name[0] == '.') continue;
                snprintf(p, sizeof p, "%s/%s/manifest.json", c, f->d_name);
                if (exists(p)) { snprintf(rel, n, "%s/%s", c, f->d_name); found = 1; }
            }
            if (r) closedir(r);
        }
        if (d) closedir(d);
        if (found) return 0;
    }
    return -1;
}

static int write_file(const char *path, const char *text, mode_t mode)
{
    char t[PMAX];
    snprintf(t, sizeof t, "%s.tmp%d", path, (int)getpid());
    FILE *f = fopen(t, "w");
    if (!f) return -1;
    fputs(text, f);
    if (fclose(f) != 0) { unlink(t); return -1; }
    chmod(t, mode);
    return rename(t, path);
}

static int set_current(const char *home, const char *id)
{
    char n[PMAX], c[PMAX];
    snprintf(n, sizeof n, "%s/releases/.current.%d", home, (int)getpid());
    snprintf(c, sizeof c, "%s/releases/current", home);
    unlink(n);
    if (symlink(id, n) < 0) return -1;
    if (rename(n, c) < 0) { int e = errno; unlink(n); errno = e; return -1; }
    return 0;
}

static int install_license(const char *home, const char *file)
{
    size_t n;
    char *t = slurp(file, &n);
    if (!t) return err("%s: %s", file, strerror(errno));
    char p[PMAX];
    snprintf(p, sizeof p, "%s/data/license.dat", home);
    mkdirs(strcat(strcpy((char[PMAX]){0}, home), "/data"), 0755);
    FILE *f = fopen(p, "wb");
    int rc = !f || fwrite(t, 1, n, f) != n;
    if (f && fclose(f)) rc = 1;
    free(t);
    if (rc) return err("%s: %s", p, strerror(errno));
    chmod(p, 0644);
    msg("license installed: %s", p);
    return 0;
}

/* the install's directories, configuration, commands (a first install) */
static int make_install(const char *home, const struct addopts *o, const char *id)
{
    static const char *const dirs[] = {"config", "data", "run", "logs", "backups", "bin"};
    char p[PMAX];
    for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++) {
        snprintf(p, sizeof p, "%s/%s", home, dirs[i]);
        mkdirs(p, 0755);
        if (!is_dir(p)) return err("%s: %s", p, strerror(errno));
    }
    int sds = o->sds >= 0 ? o->sds : ask_yesno("Shared Document Services (Clearinghouse, mail, print and file services)?", 0, o->yes);
    int sa = o->standalone >= 0 ? o->standalone : ask_yesno("A standalone workstation without an XNS network?", 0, o->yes);
    /* the defaults with the two answers */
    size_t n = strlen(gvx_cfg_default_text);
    char *t = malloc(n + 64);
    strcpy(t, gvx_cfg_default_text);
    char *s = strstr(t, "\nsds = false");
    if (s && sds) memcpy(s + 7, "true ", 5);
    s = strstr(t, "\nstandalone = false");
    if (s && sa) memcpy(s + 14, "true ", 5);
    snprintf(p, sizeof p, "%s/config/gvx-port.toml", home);
    if (write_file(p, t, 0644) < 0) { free(t); return err("%s: %s", p, strerror(errno)); }
    free(t);
    msg("settings: %s (sds = %s, standalone = %s)", p, sds ? "true" : "false", sa ? "true" : "false");
    snprintf(p, sizeof p, "%s/bin/gvxctl", home);
    unlink(p);
    if (symlink("../releases/current/port-services/bin/gvxctl", p) < 0) return err("%s: %s", p, strerror(errno));
    snprintf(p, sizeof p, "%s/bin/startgvx", home);
    unlink(p);
    if (symlink("gvxctl", p) < 0) return err("%s: %s", p, strerror(errno));
    (void)id;
    return 0;
}

/* The file the user's login shell reads at login, where PATH is set: zsh's .zprofile in
   $ZDOTDIR (asked of zsh itself, which may set it in .zshenv) or the home directory; for
   bash the first of .bash_profile, .bash_login and .profile that exists; .profile for the
   other Bourne shells.  0 for a shell with another syntax (fish, csh): its user is told the
   line and adds it. */
static int login_profile(const char *h, char *out, size_t n)
{
    const char *sh = getenv("SHELL");
    const char *b = sh && *sh ? (strrchr(sh, '/') ? strrchr(sh, '/') + 1 : sh) : "";
    if (!h || !*h) h = ".";
#ifdef __APPLE__
    if (!*b) b = "zsh";
#endif
    if (!strcmp(b, "zsh")) {
        char dir[PMAX] = "";
        const char *z = getenv("ZDOTDIR");
        if (z && *z) snprintf(dir, sizeof dir, "%s", z);
        else if (sh && *sh == '/' && !strchr(sh, '\'')) {
            char cmd[PMAX + 80];
            snprintf(cmd, sizeof cmd, "'%s' -c 'print -r -- \"${ZDOTDIR:-}\"' 2>/dev/null </dev/null", sh);
            FILE *f = popen(cmd, "r");
            if (f) {
                if (!fgets(dir, sizeof dir, f)) dir[0] = 0;
                pclose(f);
                dir[strcspn(dir, "\n")] = 0;
            }
        }
        snprintf(out, n, "%s/.zprofile", dir[0] == '/' ? dir : h);
        return 1;
    }
    if (!strcmp(b, "bash")) {
        static const char *const cand[] = {".bash_profile", ".bash_login", ".profile"};
        for (int i = 0; i < 3; i++) {
            snprintf(out, n, "%s/%s", h, cand[i]);
            if (exists(out)) return 1;
        }
        return 1;
    }
    snprintf(out, n, "%s/.profile", h);
    return !*b || !strcmp(b, "sh") || !strcmp(b, "dash") || !strcmp(b, "ksh") || !strcmp(b, "ash") || !strcmp(b, "mksh");
}

static void offer_path(const char *home, const struct addopts *o)
{
    char bin[PMAX];
    snprintf(bin, sizeof bin, "%s/bin", home);
    const char *path = getenv("PATH");
    char look[PMAX + 2];
    snprintf(look, sizeof look, ":%s:", bin);
    char cur[8192];
    snprintf(cur, sizeof cur, ":%s:", path ? path : "");
    if (strstr(cur, look)) { msg("start GlobalView with: startgvx"); return; }
    const char *h = getenv("HOME");
    char line[PMAX + 64], rc[PMAX];
    snprintf(line, sizeof line, "export PATH=\"%s:$PATH\"", bin);
    int known = login_profile(h, rc, sizeof rc);
    const char *prof = rc;
    int add = o->path >= 0 ? o->path : ask_yesno("Add the GlobalView commands to PATH in your profile?", 1, o->yes) && !o->yes && isatty(0);
    if (add && h && known) {
        size_t n = 0;
        char *t = slurp(rc, &n);
        int there = t && strstr(t, line);
        free(t);
        FILE *f = there ? NULL : fopen(rc, "a");
        if (f) { fprintf(f, "%s\n", line); fclose(f); }
        msg("%s %s; in a new terminal start GlobalView with: startgvx", there ? "PATH is set in" : "added the PATH line to", rc);
    } else
        msg("start GlobalView with %s/startgvx, or put this line in your %s:\n  %s", bin, known ? prof : "shell's startup file (in its own syntax)", line);
}

static int release_add(int argc, char **argv, const char *own_home)
{
    struct addopts o = {.sds = -1, .standalone = -1, .path = -1};
    const char *src = NULL;
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        int yn;
        if (!strcmp(a, "--prefix") && i + 1 < argc) o.prefix = argv[++i];
        else if (!strcmp(a, "--license") && i + 1 < argc) o.license = argv[++i];
        else if (!strcmp(a, "--no-license")) o.nolicense = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) o.yes = 1;
        else if (!strcmp(a, "--force")) o.force = 1;
        else if ((!strcmp(a, "--sds") || !strcmp(a, "--standalone") || !strcmp(a, "--path")) && i + 1 < argc) {
            if ((yn = parse_yesno(argv[i + 1])) < 0) return err("%s %s: yes or no", a, argv[i + 1]);
            if (!strcmp(a, "--sds")) o.sds = yn;
            else if (!strcmp(a, "--standalone")) o.standalone = yn;
            else o.path = yn;
            i++;
        } else if (a[0] == '-') return err("release add: unknown option %s", a);
        else if (!src) src = a;
        else return err("release add: one package or directory");
    }
    if (!src) return err("usage: gvxctl release add PACKAGE.tar.gz|DIR [--prefix DIR] [options]");
    char home[PMAX];
    const char *gh = getenv("GVX_HOME"), *uh = getenv("HOME");
    if (o.prefix) snprintf(home, sizeof home, "%s", o.prefix);
    else if (gh && *gh) snprintf(home, sizeof home, "%s", gh);
    else if (own_home) snprintf(home, sizeof home, "%s", own_home);
    else if (uh && *uh) snprintf(home, sizeof home, "%s/GlobalView", uh);
    else return err("no install directory (--prefix DIR)");
    mkdirs(home, 0755);
    char rh[PMAX];
    if (!realpath(home, rh)) return err("%s: %s", home, strerror(errno));
    snprintf(home, sizeof home, "%s", rh);
    if (o.license && access(o.license, R_OK) < 0) return err("%s: %s", o.license, strerror(errno));
    char p[PMAX], rels[PMAX];
    snprintf(rels, sizeof rels, "%s/releases", home);
    mkdirs(rels, 0755);
    snprintf(p, sizeof p, "%s/config/gvx-port.toml", home);
    int first = !exists(p);
    /* a package is unpacked next to the releases first */
    char unpack[PMAX] = "", srcdir[PMAX], rel[PMAX];
    struct stat st;
    if (stat(src, &st) < 0) return err("%s: %s", src, strerror(errno));
    if (S_ISREG(st.st_mode)) {
        snprintf(unpack, sizeof unpack, "%s/.unpack.%d", rels, (int)getpid());
        rm_tree(unpack);
        mkdirs(unpack, 0700);
        char *av[] = {"tar", "-xzf", (char *)src, "-C", unpack, NULL};
        msg("unpacking %s", src);
        if (run(av, 0) != 0) { rm_tree(unpack); return err("%s: tar could not unpack it", src); }
        snprintf(srcdir, sizeof srcdir, "%s", unpack);
    } else
        snprintf(srcdir, sizeof srcdir, "%s", src);
    if (find_release_dir(srcdir, rel, sizeof rel) < 0) {
        if (*unpack) rm_tree(unpack);
        return err("%s holds no release (a directory with manifest.json)", src);
    }
    char id[256], platform[64];
    {
        size_t n;
        snprintf(p, sizeof p, "%s/manifest.json", rel);
        char *m = slurp(p, &n);
        int ok = m && json_str(m, "release", id, sizeof id) == 0 && json_str(m, "platform", platform, sizeof platform) == 0;
        free(m);
        if (!ok || !valid_id(id)) { if (*unpack) rm_tree(unpack); return err("%s: the manifest names no release", p); }
    }
    if (strcmp(platform, gvx_host_platform())) {
        if (*unpack) rm_tree(unpack);
        return err("release %s is for %s, this computer is %s", id, platform, gvx_host_platform());
    }
    char dst[PMAX], partial[PMAX];
    snprintf(dst, sizeof dst, "%s/%s", rels, id);
    snprintf(partial, sizeof partial, "%s/%s.partial", rels, id);
    char cur[256] = "";
    current_id(home, cur, sizeof cur);
    int lockfd = -1;
    if (exists(dst)) {
        if (!o.force) {
            if (*unpack) rm_tree(unpack);
            msg("release %s is installed already", id);
            if (first) return err("%s has no configuration: not an install", home);
            return 0;
        }
        if (!strcmp(cur, id) && session_lock(home, &lockfd) < 0) {
            if (*unpack) rm_tree(unpack);
            return err("a session of release %s is running: stop it first", id);
        }
    }
    rm_tree(partial);
    msg("adding release %s to %s", id, home);
    if (*unpack) {
        chmod(rel, 0755);
        if (rename(rel, partial) < 0) { rm_tree(unpack); return err("%s: %s", partial, strerror(errno)); }
        rm_tree(unpack);
    } else if (copy_tree(rel, partial) < 0) {
        rm_tree(partial);
        return err("copying %s failed", rel);
    }
    /* verified as it will be used */
    char scratch[PMAX], vid[256], vplat[64];
    snprintf(scratch, sizeof scratch, "%s/.verify.%d.json", rels, (int)getpid());
    int bad = gvx_release_verify(partial, scratch, vid, sizeof vid, vplat, sizeof vplat);
    if (bad || strcmp(vid, id)) {
        rm_tree(partial);
        return err("release %s failed check (%d problems): not added", id, bad);
    }
    char old[PMAX];
    snprintf(old, sizeof old, "%s/%s.old.%d", rels, id, (int)getpid());
    /* (a release is read-only, and macOS does not move a directory its owner cannot write) */
    if (exists(dst) && (chmod(dst, 0755), rename(dst, old)) < 0) {
        int e = errno;
        chmod(dst, 0555);
        rm_tree(partial);
        return err("%s: %s", dst, strerror(e));
    }
    if (rename(partial, dst) < 0) {
        int e = errno;
        if (exists(old) && rename(old, dst) == 0) chmod(dst, 0555);
        rm_tree(partial);
        return err("%s: %s", dst, strerror(e));
    }
    rm_tree(old);
    set_writable(dst, 0);
    if (lockfd >= 0) close(lockfd);
    msg("release %s added (verified)", id);
    if (first) {
        if (make_install(home, &o, id) != 0) return 1;
        if (set_current(home, id) < 0) return err("releases/current: %s", strerror(errno));
        msg("release %s is the current release", id);
        if (o.license) { if (install_license(home, o.license)) return 1; }
        else if (!o.nolicense && !o.yes && isatty(0)) {
            printf("Your GlobalView license file (license.dat), leave blank for 6-day grace period: ");
            fflush(stdout);
            char b[PMAX];
            if (fgets(b, sizeof b, stdin)) {
                b[strcspn(b, "\n")] = 0;
                if (*b && install_license(home, b)) return 1;
            }
        }
        snprintf(p, sizeof p, "%s/data/license.dat", home);
        if (!exists(p)) msg("no license installed, GlobalView will run on a 6-day grace period (use gvxctl license FILE later to install it)");
        static const char *const need[] = {"xdpyinfo", "xprop", "xmodmap", NULL};
        for (int i = 0; need[i]; i++)
            if (!on_path(need[i])) msg("warning: %s is not installed! use gvxctl doctor", need[i]);
        offer_path(home, &o);
    } else {
        if (o.license && install_license(home, o.license)) return 1;
        if (strcmp(cur, id)) msg("the current release is still %s (gvxctl release use %s switches)", *cur ? cur : "none", id);
    }
    return 0;
}

/* ------------------------------------------------------------------ list, use, remove */
static int release_list(const char *home)
{
    char rels[PMAX], cur[256] = "";
    snprintf(rels, sizeof rels, "%s/releases", home);
    current_id(home, cur, sizeof cur);
    DIR *d = opendir(rels);
    if (!d) return err("%s: %s", rels, strerror(errno));
    struct dirent *e;
    char *names[256];
    int n = 0;
    while ((e = readdir(d)) && n < 256)
        if (valid_id(e->d_name)) names[n++] = strdup(e->d_name);
    closedir(d);
    qsort(names, (size_t)n, sizeof *names, sums_cmp);
    for (int i = 0; i < n; i++) {
        char p[PMAX], ver[64] = "?";
        snprintf(p, sizeof p, "%s/%s/manifest.json", rels, names[i]);
        char *m = slurp(p, NULL);
        if (m) json_str(m, "version", ver, sizeof ver);
        free(m);
        printf("%c %s (version %s)\n", strcmp(names[i], cur) ? ' ' : '*', names[i], ver);
        free(names[i]);
    }
    return 0;
}

static int release_use(const char *home, const char *id)
{
    if (!valid_id(id)) return err("%s: not a release name", id);
    char p[PMAX], cur[256] = "";
    snprintf(p, sizeof p, "%s/releases/%s/manifest.json", home, id);
    size_t n;
    char *m = slurp(p, &n);
    char platform[64] = "";
    if (!m) return err("no release %s in %s/releases", id, home);
    json_str(m, "platform", platform, sizeof platform);
    free(m);
    if (strcmp(platform, gvx_host_platform())) return err("release %s is for %s, not %s", id, platform, gvx_host_platform());
    int fd;
    if (session_lock(home, &fd) < 0) {
        if (errno == EWOULDBLOCK) return err("a session is running, stop it first");
        return err("%s/run/session.lock: %s", home, strerror(errno));
    }
    current_id(home, cur, sizeof cur);
    if (!strcmp(cur, id)) { close(fd); msg("release %s is the current release already", id); return 0; }
    if (set_current(home, id) < 0) { close(fd); return err("releases/current: %s", strerror(errno)); }
    close(fd);
    msg("release %s is now the current release (was %s)", id, *cur ? cur : "none");
    return 0;
}

static int release_remove(const char *home, const char *id)
{
    if (!valid_id(id)) return err("%s: not a release name", id);
    char p[PMAX], cur[256] = "";
    snprintf(p, sizeof p, "%s/releases/%s", home, id);
    if (!is_dir(p)) return err("no release %s in %s/releases", id, home);
    int fd;
    if (session_lock(home, &fd) < 0) {
        if (errno == EWOULDBLOCK) return err("a session is running, stop it first");
        return err("%s/run/session.lock: %s", home, strerror(errno));
    }
    current_id(home, cur, sizeof cur);
    if (!strcmp(cur, id)) { close(fd); return err("release %s is the current release, cannot remove", id); }
    /* renamed out of the way first, so a half-removed release is never taken for one */
    char gone[PMAX];
    snprintf(gone, sizeof gone, "%s/releases/.removing.%s.%d", home, id, (int)getpid());
    chmod(p, 0755);                 /* (read-only; macOS does not move such a directory) */
    if (rename(p, gone) < 0) { int e = errno; chmod(p, 0555); close(fd); return err("%s: %s", p, strerror(e)); }
    int rc = rm_tree(gone);
    close(fd);
    if (rc < 0) return err("%s: %s", gone, strerror(errno));
    msg("release %s removed", id);
    return 0;
}

int gvx_cmd_release(int argc, char **argv, const char *home)
{
    if (argc >= 1 && !strcmp(argv[0], "add")) return release_add(argc - 1, argv + 1, home);
    if (!home) return err("not inside an install (GVX_HOME)");
    if (argc == 1 && !strcmp(argv[0], "list")) return release_list(home);
    if (argc == 2 && !strcmp(argv[0], "use")) return release_use(home, argv[1]);
    if (argc == 2 && !strcmp(argv[0], "remove")) return release_remove(home, argv[1]);
    return err("usage: gvxctl release list | use ID | add PACKAGE|DIR [options] | remove ID");
}

/* ------------------------------------------------------------------ license */
int gvx_cmd_license(int argc, char **argv, const char *home)
{
    if (argc != 1) return err("usage: gvxctl license FILE");
    return install_license(home, argv[0]);
}

/* ------------------------------------------------------------------ backups */
static int tar_is_gnu(void)
{
    FILE *f = popen("tar --version 2>/dev/null", "r");
    if (!f) return 0;
    char b[256] = "";
    if (!fgets(b, sizeof b, f)) b[0] = 0;
    pclose(f);
    return strstr(b, "GNU tar") != NULL;
}

/* a file below dir that has the VFS's extended attribute (relative path into out) */
static int find_meta(const char *dir, const char *rel, char *out, size_t n, int depth)
{
    char p[PMAX];
    snprintf(p, sizeof p, "%s%s%s", dir, *rel ? "/" : "", rel);
    DIR *d = opendir(p);
    if (!d) return 0;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char r[PMAX], h[PMAX];
        snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
        snprintf(h, sizeof h, "%s/%s", dir, r);
        struct stat st;
        if (lstat(h, &st) < 0) continue;
        struct vfs_meta m;
        if (S_ISREG(st.st_mode) && vfs_meta_get(h, &m) && m.have) { snprintf(out, n, "%s", r); found = 1; }
        else if (S_ISDIR(st.st_mode) && depth < 12) found = find_meta(dir, r, out, n, depth + 1);
    }
    closedir(d);
    return found;
}

static int locked(const char *home, int *fd)
{
    if (session_lock(home, fd) == 0) return 0;
    if (errno == EWOULDBLOCK) err("a session is running, stop it first");
    else err("%s/run/session.lock: %s", home, strerror(errno));
    return -1;
}

/* files and directories in a tree whose owner cannot read (or enter) them: the
   VFS keeps a guest file's mode bits on the host file, so data/ can hold such
   files.  tar runs as the owner, so they are opened up for it and put back. */
struct opened { char *path; mode_t mode; };
static void open_up(const char *p, struct opened **v, int *n, int *cap)
{
    struct stat st;
    if (lstat(p, &st) < 0 || S_ISLNK(st.st_mode)) return;
    mode_t m = st.st_mode & 07777, need = S_ISDIR(st.st_mode) ? 0500 : S_ISREG(st.st_mode) ? 0400 : 0;
    if ((m & need) != need) {
        if (*n == *cap) {
            *cap = *cap ? *cap * 2 : 16;
            *v = realloc(*v, *cap * sizeof **v);
            if (!*v) { perror("gvxctl"); exit(1); }
        }
        (*v)[*n].path = strdup(p);
        (*v)[*n].mode = m;
        (*n)++;
        chmod(p, m | need);
    }
    if (!S_ISDIR(st.st_mode)) return;
    DIR *d = opendir(p);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char c[PMAX];
        snprintf(c, sizeof c, "%s/%s", p, e->d_name);
        open_up(c, v, n, cap);
    }
    if (d) closedir(d);
}

/* the modes put back on restore: a member of its own beside config/ and data/,
   "MODE\0PATH\0" per entry, PATH relative to the install */
#define BACKUP_MODES ".gvx-backup-modes"
static int write_modes(const char *file, const char *home, const struct opened *v, int n)
{
    FILE *f = fopen(file, "w");
    if (!f) return -1;
    size_t hl = strlen(home);
    for (int i = 0; i < n; i++) fprintf(f, "%04o%c%s%c", (unsigned)v[i].mode, 0, v[i].path + hl + 1, 0);
    return fclose(f);
}

/* put the modes back on an unpacked backup (in DIR), children before their directories */
static int apply_modes(const char *dir)
{
    char file[PMAX];
    snprintf(file, sizeof file, "%s/%s", dir, BACKUP_MODES);
    FILE *f = fopen(file, "r");
    if (!f) return 0;
    char *buf = NULL;
    size_t cap = 0, len = 0;
    int ch;
    while ((ch = getc(f)) != EOF) {
        if (len + 1 >= cap) {
            cap = cap ? cap * 2 : 4096;
            buf = realloc(buf, cap);
            if (!buf) { perror("gvxctl"); exit(1); }
        }
        buf[len++] = (char)ch;
    }
    fclose(f);
    int bad = 0, nf = 0;
    char **ent = NULL;
    for (size_t i = 0; i < len;) {
        size_t a = strnlen(buf + i, len - i);
        if (i + a >= len) { bad = 1; break; }
        ent = realloc(ent, (nf + 1) * sizeof *ent);
        if (!ent) { perror("gvxctl"); exit(1); }
        ent[nf++] = buf + i;
        i += a + 1;
    }
    if (nf % 2) bad = 1;
    for (int i = nf - 2; !bad && i >= 0; i -= 2) {
        char *end, p[PMAX];
        unsigned long m = strtoul(ent[i], &end, 8);
        if (*end || m > 07777 || strstr(ent[i + 1], "..") ||
            (strncmp(ent[i + 1], "config", 6) && strncmp(ent[i + 1], "data", 4))) { bad = 1; break; }
        snprintf(p, sizeof p, "%s/%s", dir, ent[i + 1]);
        struct stat st;
        if (lstat(p, &st) == 0 && !S_ISLNK(st.st_mode)) chmod(p, (mode_t)m);
    }
    free(ent);
    free(buf);
    unlink(file);
    return bad ? -1 : 0;
}

static void close_up(struct opened *v, int n)
{
    while (n-- > 0) {
        chmod(v[n].path, v[n].mode);
        free(v[n].path);
    }
    free(v);
}

static int backup_create(const char *home, const char *name, const char *release_id)
{
    if (name && (!*name || strchr(name, '/') || name[0] == '.' || name[0] == '-')) return err("%s: not a backup name", name);
    int fd;
    if (locked(home, &fd) < 0) return 1;
    char b[PMAX], t[64], file[PMAX], part[PMAX];
    snprintf(b, sizeof b, "%s/backups", home);
    mkdirs(b, 0755);
    utc_stamp(t, sizeof t);
    snprintf(file, sizeof file, "%s/%s-%s%s%s.tar.gz", b, t, release_id, name ? "-" : "", name ? name : "");
    snprintf(part, sizeof part, "%s.partial", file);
    int gnu = tar_is_gnu();
    msg("writing %s", file);
    struct opened *ov = NULL;
    int on = 0, ocap = 0;
    char sub[PMAX], mdir[PMAX], mfile[PMAX];
    snprintf(sub, sizeof sub, "%s/config", home);
    open_up(sub, &ov, &on, &ocap);
    snprintf(sub, sizeof sub, "%s/data", home);
    open_up(sub, &ov, &on, &ocap);
    snprintf(mdir, sizeof mdir, "%s/.modes.%d", b, (int)getpid());
    snprintf(mfile, sizeof mfile, "%s/%s", mdir, BACKUP_MODES);
    rm_tree(mdir);
    mkdirs(mdir, 0700);
    char *av[20];
    int k = 0;
    av[k++] = "tar";
    if (gnu) { av[k++] = "--xattrs"; av[k++] = "--xattrs-include=user.*"; }
    else av[k++] = "--xattrs";
    av[k++] = "-czf"; av[k++] = part; av[k++] = "-C"; av[k++] = (char *)home; av[k++] = "config"; av[k++] = "data";
    if (on) { av[k++] = "-C"; av[k++] = mdir; av[k++] = BACKUP_MODES; }
    av[k] = NULL;
    int trc = on && write_modes(mfile, home, ov, on) != 0 ? -1 : run(av, 0);
    close_up(ov, on);
    rm_tree(mdir);
    if (trc != 0) { unlink(part); close(fd); return err("tar failed: no backup"); }
    /* did tar keep the extended attributes: one file that has them, read back */
    char rel[PMAX], data[PMAX];
    snprintf(data, sizeof data, "%s/data", home);
    if (find_meta(data, "", rel, sizeof rel, 0)) {
        char chk[PMAX], member[PMAX], orig[PMAX], copy[PMAX];
        snprintf(chk, sizeof chk, "%s/.check.%d", b, (int)getpid());
        rm_tree(chk);
        mkdirs(chk, 0700);
        snprintf(member, sizeof member, "data/%s", rel);
        k = 0;
        av[k++] = "tar";
        if (gnu) { av[k++] = "--xattrs"; av[k++] = "--xattrs-include=user.*"; }
        else av[k++] = "--xattrs";
        av[k++] = "-xzf"; av[k++] = part; av[k++] = "-C"; av[k++] = chk; av[k++] = member;
        av[k] = NULL;
        int rc = run(av, 1);
        struct vfs_meta a, c;
        snprintf(orig, sizeof orig, "%s/%s", home, member);
        snprintf(copy, sizeof copy, "%s/%s", chk, member);
        int ok = rc == 0 && vfs_meta_get(orig, &a) && vfs_meta_get(copy, &c) && a.uid == c.uid && a.gid == c.gid &&
                 a.mode == c.mode && a.have_origin == c.have_origin && !memcmp(a.origin_sha, c.origin_sha, 32);
        rm_tree(chk);
        if (!ok) {
            unlink(part);
            close(fd);
            return err("this tar does not keep extended attributes (checked with %s), no backup", member);
        }
        msg("extended attributes kept (checked with %s)", member);
    } else
        msg("no file in data/ has extended attributes yet: nothing to check");
    if (rename(part, file) < 0) { unlink(part); close(fd); return err("%s: %s", file, strerror(errno)); }
    close(fd);
    msg("backup %s", strrchr(file, '/') + 1);
    return 0;
}

static int backup_list(const char *home)
{
    char b[PMAX];
    snprintf(b, sizeof b, "%s/backups", home);
    DIR *d = opendir(b);
    if (!d) return 0;
    struct dirent *e;
    char *names[1024];
    int n = 0;
    while ((e = readdir(d)) && n < 1024) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] != '.' && l > 7 && !strcmp(e->d_name + l - 7, ".tar.gz")) names[n++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof *names, sums_cmp);
    for (int i = 0; i < n; i++) {
        char p[PMAX];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", b, names[i]);
        printf("%s  %lld bytes\n", names[i], stat(p, &st) == 0 ? (long long)st.st_size : -1LL);
        free(names[i]);
    }
    return 0;
}

static int backup_restore(const char *home, const char *name)
{
    char file[PMAX];
    if (strchr(name, '/')) snprintf(file, sizeof file, "%s", name);
    else {
        size_t l = strlen(name);
        snprintf(file, sizeof file, "%s/backups/%s%s", home, name, l > 7 && !strcmp(name + l - 7, ".tar.gz") ? "" : ".tar.gz");
    }
    if (access(file, R_OK) < 0) return err("%s: %s (gvxctl backup list)", file, strerror(errno));
    int fd;
    if (locked(home, &fd) < 0) return 1;
    /* unpacked beside the install first: a damaged backup changes nothing */
    char tmp[PMAX], t[64], keep[PMAX];
    snprintf(tmp, sizeof tmp, "%s/backups/.restore.%d", home, (int)getpid());
    rm_tree(tmp);
    mkdirs(tmp, 0700);
    int gnu = tar_is_gnu();
    char *av[12];
    int k = 0;
    av[k++] = "tar";
    if (gnu) { av[k++] = "--xattrs"; av[k++] = "--xattrs-include=user.*"; }
    else av[k++] = "--xattrs";
    av[k++] = "-xzpf"; av[k++] = file; av[k++] = "-C"; av[k++] = tmp;
    av[k] = NULL;
    msg("unpacking %s", file);
    char c[PMAX], d[PMAX];
    snprintf(c, sizeof c, "%s/config", tmp);
    snprintf(d, sizeof d, "%s/data", tmp);
    if (run(av, 0) != 0 || !is_dir(c) || !is_dir(d) || apply_modes(tmp) != 0) {
        rm_tree(tmp);
        close(fd);
        return err("%s is not a backup of config/ and data/: nothing changed", file);
    }
    utc_stamp(t, sizeof t);
    snprintf(keep, sizeof keep, "%s/backups/pre-restore-%s", home, t);
    mkdirs(keep, 0755);
    static const char *const parts[] = {"config", "data"};
    for (int i = 0; i < 2; i++) {
        char from[PMAX], to[PMAX], nw[PMAX];
        snprintf(from, sizeof from, "%s/%s", home, parts[i]);
        snprintf(to, sizeof to, "%s/%s", keep, parts[i]);
        snprintf(nw, sizeof nw, "%s/%s", tmp, parts[i]);
        if (exists(from) && rename(from, to) < 0) { close(fd); return err("%s: %s", from, strerror(errno)); }
        if (rename(nw, from) < 0) { close(fd); return err("%s: %s", from, strerror(errno)); }
    }
    rm_tree(tmp);
    close(fd);
    msg("restored %s, files before restore are in %s", strrchr(file, '/') + 1, keep);
    return 0;
}

int gvx_cmd_backup(int argc, char **argv, const char *home, const char *release_id)
{
    if (argc >= 1 && argc <= 2 && !strcmp(argv[0], "create")) return backup_create(home, argc == 2 ? argv[1] : NULL, release_id);
    if (argc == 1 && !strcmp(argv[0], "list")) return backup_list(home);
    if (argc == 2 && !strcmp(argv[0], "restore")) return backup_restore(home, argv[1]);
    return err("usage: gvxctl backup create [NAME] | list | restore NAME");
}

/* ------------------------------------------------------------------ doctor */
/* processes whose program is below the install (Linux: /proc; elsewhere not checked) */
static int install_processes(const char *home, pid_t self)
{
    int n = 0;
#ifdef __linux__
    DIR *d = opendir("/proc");
    struct dirent *e;
    size_t hl = strlen(home);
    while (d && (e = readdir(d))) {
        char *end;
        long pid = strtol(e->d_name, &end, 10);
        if (*end || pid <= 0 || pid == self) continue;
        char p[64], t[PMAX];
        snprintf(p, sizeof p, "/proc/%ld/exe", pid);
        ssize_t l = readlink(p, t, sizeof t - 1);
        if (l <= 0) continue;
        t[l] = 0;
        if (!strncmp(t, home, hl) && t[hl] == '/') { printf("  process %ld runs %s\n", pid, t); n++; }
    }
    if (d) closedir(d);
#else
    (void)home; (void)self;
#endif
    return n;
}

int gvx_cmd_doctor(int argc, char **argv, const char *home)
{
    (void)argv;
    if (argc) return err("usage: gvxctl doctor");
    int problems = 0, fd;
    char p[PMAX], cur[256] = "", err_[512];
    printf("install %s\n", home);
    /* the configuration */
    struct gvx_cfg c;
    snprintf(p, sizeof p, "%s/config/gvx-port.toml", home);
    if (gvx_cfg_load(&c, p, err_, sizeof err_) < 0) { printf("  configuration: %s\n", err_); problems++; }
    else printf("configuration: ok\n");
    /* the current release, verified; the others listed */
    if (current_id(home, cur, sizeof cur) < 0) { printf("  no current release\n"); problems++; }
    else {
        char dir[PMAX], scratch[PMAX], id[256], plat[64];
        snprintf(dir, sizeof dir, "%s/releases/%s", home, cur);
        snprintf(scratch, sizeof scratch, "%s/run/.doctor.%d.json", home, (int)getpid());
        mkdirs(strcat(strcpy((char[PMAX]){0}, home), "/run"), 0755);
        printf("release %s:\n", cur);
        int b = gvx_release_verify(dir, scratch, id, sizeof id, plat, sizeof plat);
        if (!b && strcmp(id, cur)) { printf("  the manifest names release %s\n", id); b++; }
        if (!b && strcmp(plat, gvx_host_platform())) { printf("  for %s, this computer is %s\n", plat, gvx_host_platform()); b++; }
        printf(b ? "release %s: %d problems\n" : "release %s: ok\n", cur, b);
        problems += b;
        if (!b && c.sds) {
            snprintf(p, sizeof p, "%s/variants/sds", dir);
            if (!is_dir(p)) { printf("  sds = true, but the release has no variants/sds\n"); problems++; }
        }
    }
    {
        char rels[PMAX];
        snprintf(rels, sizeof rels, "%s/releases", home);
        DIR *d = opendir(rels);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (strstr(e->d_name, ".partial") || !strncmp(e->d_name, ".unpack.", 8) || !strncmp(e->d_name, ".removing.", 10)) {
                printf("  leftover of an interrupted release command: releases/%s\n", e->d_name);
                problems++;
            }
        }
        if (d) closedir(d);
    }
    /* data/ must hold extended attributes; socket paths in run/ must fit */
    snprintf(p, sizeof p, "%s/data", home);
    if (is_dir(p) && !vfs_xattr_probe(p)) { printf("  %s: the file system has no extended attributes\n", p); problems++; }
    struct sockaddr_un sa;
    if (strlen(home) + strlen("/run/") + 40 >= sizeof sa.sun_path) {
        printf("  the install directory's path is too long for the session's sockets (%zu bytes)\n", strlen(home));
        problems++;
    }
    /* leftovers: with no session running, run/ is empty and no program of the install runs */
    if (session_lock(home, &fd) == 0) {
        snprintf(p, sizeof p, "%s/run", home);
        DIR *d = opendir(p);
        struct dirent *e;
        int left = 0;
        while (d && (e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || !strcmp(e->d_name, "session.lock")) continue;
            char q[PMAX];
            snprintf(q, sizeof q, "%s/%s", p, e->d_name);
            DIR *s = opendir(q);
            struct dirent *f;
            int empty = s != NULL;
            while (s && (f = readdir(s))) if (strcmp(f->d_name, ".") && strcmp(f->d_name, "..")) empty = 0;
            if (s) closedir(s);
            if (!empty) { printf("  run/%s: left dirty by a previous session, use gvxctl stop to clean up\n", e->d_name); left++; }
        }
        if (d) closedir(d);
        int procs = install_processes(home, getpid());
        if (procs) printf("  %d processes of the install run without a session\n", procs);
        problems += left + procs;
        close(fd);
        printf("session: none running%s\n", left + procs ? ", leftovers above" : ", nothing left behind");
    } else
        printf("session: running (leftovers not checked)\n");
    /* the host's programs gvxctl uses */
    static const char *const need[] = {"xdpyinfo", "xprop", "xmodmap", "tar", NULL};
    for (int i = 0; need[i]; i++)
        if (!on_path(need[i])) { printf("  %s is not installed\n", need[i]); problems++; }
    printf(problems ? "doctor: %d problems\n" : "doctor: ok\n", problems);
    return problems ? 1 : 0;
}
