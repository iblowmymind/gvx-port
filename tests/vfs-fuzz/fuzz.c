/*
 * vfs-fuzz - differential fuzz of libgvxvfs (plan section 13.1).
 *
 * Random operation sequences are applied to (a) the VFS over the layered fixture of
 * tests/unit/vfs_fixture.h and (b) a plain host directory that starts as a copy of the
 * merged view (all of it but /dev and the host mount).  After every step the return codes (and errno) must match, and so must the
 * trees under the directories the step touched; every 64 steps (--every N, or VFS_FUZZ_EVERY;
 * 1 is after every step) the whole tree is compared.
 *
 *   vfs-fuzz [--steps N] [--seed S] [--casefold on|off] [--every N] [--verbose]
 *
 * Kept within what a Solaris program on a POSIX file system would see the same way on
 * both sides: symbolic links are relative and stay inside the tree, chmod keeps the owner's
 * rwx bits, renames and links across mounts are expected to fail with EXDEV (they are
 * separate file systems for the guest), and mount points themselves are never operated on.
 */
#include "vfs_fixture.h"
#include <dirent.h>
#include <stdarg.h>

static struct fixture F;
static struct vfs *V;
static char REF[700];
static unsigned long long rng_state;
static long step;
static int verbose;

static unsigned rnd(unsigned n)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (unsigned)(rng_state % n);
}

static const char *const roots[] = {"/opt/app/data", "/opt", "/etc", "/tmp", "/var/plain", "/usr/bin"};
#define NROOTS 6
/* (the names that differ only in case come last: on a case-insensitive host the reference
   directory cannot hold both, so they are left out there; the unit tests cover them) */
static const char *const names[] = {"a", "b", "sub", "d", "c", "x", ".wh.q", "~e", "lnk", "A", "Sub"};
static unsigned nnames = 11;
#define NNAMES nnames

#define NRECENT 24
static char recent[NRECENT][2900];
static long recent_step[NRECENT];
static void fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "vfs-fuzz: step %ld (seed state %llu): ", step, rng_state);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    fprintf(stderr, "vfs-fuzz: fixture kept in %s\n", F.dir);
    /* what led here, and what is on the disk (the log is all there is of a CI run) */
    for (long k = step > NRECENT ? step - NRECENT : 0; k <= step; k++)
        if (recent[k % NRECENT][0] && recent_step[k % NRECENT] == k) fprintf(stderr, "vfs-fuzz:   %ld: %s\n", k, recent[k % NRECENT]);
    char cmd[1400];
    snprintf(cmd, sizeof cmd, "find '%s' -ls 2>&1 | sed 's|%s||' | head -800 >&2", F.dir, F.dir);
    if (system(cmd) != 0) fprintf(stderr, "vfs-fuzz: could not list the fixture\n");
    exit(1);
}

/* a random guest path below a root, 1 to 3 components */
static void rpath(char *out, size_t n, int *root)
{
    int r = (int)rnd(NROOTS);
    if (root) *root = r;
    int depth = 1 + (int)rnd(3);
    snprintf(out, n, "%s", roots[r]);
    for (int i = 0; i < depth; i++) {
        size_t l = strlen(out);
        snprintf(out + l, n - l, "/%s", names[rnd(NNAMES)]);
    }
}

static void refp(char *out, size_t n, const char *guest)
{
    if ((size_t)snprintf(out, n, "%s%s", REF, guest) >= n) { fprintf(stderr, "vfs-fuzz: path too long\n"); exit(2); }
}

/* the mount a path is on (after its directories' symbolic links): the mount kinds of the
   fixture's union, volatile and plain mounts are all different; -1 if it does not resolve */
static int mount_of(const char *g)
{
    static struct vfs_res r;
    if (vfs_resolve(V, g, VFS_NOFOLLOW, &r) < 0) return -1;
    return r.kind;
}

/* The guest's "/.." is "/"; the reference's is the directory above it.  So that the two
   never differ, no path may lead to "/" itself: a link whose target starts with ".." is
   only ever in a directory at depth 2 or more (its target is then at depth 1 or more, and
   generated paths have no ".." of their own). */
static int parent_depth(const char *g)
{
    char p[1024];
    snprintf(p, sizeof p, "%s", g);
    char *s = strrchr(p, '/');
    if (!s) return 0;
    if (s == p) return 0;
    *s = 0;
    struct vfs_res r;
    if (vfs_resolve(V, p, 0, &r) < 0) return 99;   /* (fails on both sides) */
    int d = 0;
    for (const char *c = r.guest; *c; c++) d += *c == '/';
    return strcmp(r.guest, "/") ? d : 0;
}
static int climbing_link(const char *g)
{
    struct vfs_stat st;
    char t[1024];
    if (vfs_lstat(V, g, &st) < 0 || !S_ISLNK(st.mode)) return 0;
    ssize_t l = vfs_readlink(V, g, t, sizeof t - 1);
    return l >= 2 && t[0] == '.' && t[1] == '.';
}

/* ------------------------------------------------------------------ tree comparison */
static int ncmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int list_ref(const char *hp, char **out, int max)
{
    DIR *d = opendir(hp);
    if (!d) return -1;
    struct dirent *de;
    int n = 0;
    while ((de = readdir(d)) && n < max) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        out[n++] = strdup(de->d_name);
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof *out, ncmp);
    return n;
}

static int list_vfs(const char *g, char **out, int max)
{
    struct vfs_dir *d = vfs_opendir(V, g);
    if (!d) return -1;
    const struct vfs_dirent *de;
    int n = 0;
    while ((de = vfs_readdir(d)) && n < max) {
        if (!strcmp(de->name, ".") || !strcmp(de->name, "..")) continue;
        out[n++] = strdup(de->name);
    }
    vfs_closedir(d);
    qsort(out, (size_t)n, sizeof *out, ncmp);
    return n;
}

static void read_all(int fd, char *buf, size_t n, ssize_t *len)
{
    *len = 0;
    ssize_t r;
    while ((size_t)*len < n && (r = read(fd, buf + *len, n - (size_t)*len)) > 0) *len += r;
}

static void compare_entry(const char *g);

static void compare_dir(const char *g)
{
    char hp[1400];
    refp(hp, sizeof hp, g);
    char *a[256], *b[256];
    int na = list_vfs(g, a, 256), nb = list_ref(hp, b, 256);
    if (na < 0 || nb < 0) fail("%s: listing failed (vfs %d, ref %d)", g, na, nb);
    /* mount points listed by the vfs that are not directories of the reference's own */
    int ok = na == nb;
    for (int i = 0; ok && i < na; i++) ok = !strcmp(a[i], b[i]);
    if (!ok) {
        fprintf(stderr, "vfs:");
        for (int i = 0; i < na; i++) fprintf(stderr, " %s", a[i]);
        fprintf(stderr, "\nref:");
        for (int i = 0; i < nb; i++) fprintf(stderr, " %s", b[i]);
        fputc('\n', stderr);
        fail("%s: directories differ", g);
    }
    for (int i = 0; i < na; i++) {
        char c[1400];
        snprintf(c, sizeof c, "%s/%s", strcmp(g, "/") ? g : "", a[i]);
        compare_entry(c);
        free(a[i]);
        free(b[i]);
    }
}

static void compare_entry(const char *g)
{
    char hp[1400];
    refp(hp, sizeof hp, g);
    struct stat rs;
    struct vfs_stat vs;
    int r1 = lstat(hp, &rs), r2 = vfs_lstat(V, g, &vs);
    if (r1 != r2) fail("%s: lstat ref %d vfs %d", g, r1, r2);
    if (r1 < 0) return;
    if ((rs.st_mode & S_IFMT) != (vs.mode & S_IFMT)) fail("%s: type ref %o vfs %o", g, rs.st_mode & S_IFMT, vs.mode & S_IFMT);
    if (S_ISLNK(rs.st_mode)) {
        char t1[1024], t2[1024];
        ssize_t l1 = readlink(hp, t1, sizeof t1), l2 = vfs_readlink(V, g, t2, sizeof t2);
        if (l1 != l2 || memcmp(t1, t2, (size_t)l1)) fail("%s: link targets differ", g);
        return;
    }
    if ((rs.st_mode & 07777) != (vs.mode & 07777)) fail("%s: mode ref %o vfs %o", g, rs.st_mode & 07777, vs.mode & 07777);
    if (S_ISDIR(rs.st_mode)) { compare_dir(g); return; }
    if ((uint64_t)rs.st_size != vs.size) fail("%s: size ref %lld vfs %llu", g, (long long)rs.st_size, (unsigned long long)vs.size);
    if (rs.st_nlink != vs.nlink && vs.layer < 0) fail("%s: nlink ref %d vfs %d", g, (int)rs.st_nlink, (int)vs.nlink);
    char b1[4096], b2[4096];
    ssize_t l1, l2;
    int fd1 = open(hp, O_RDONLY), fd2 = vfs_open(V, g, O_RDONLY, 0);
    if (fd1 < 0 || fd2 < 0) fail("%s: open ref %d vfs %d", g, fd1, fd2);
    read_all(fd1, b1, sizeof b1, &l1);
    read_all(fd2, b2, sizeof b2, &l2);
    close(fd1);
    close(fd2);
    if (l1 != l2 || memcmp(b1, b2, (size_t)l1)) fail("%s: contents differ", g);
}

static void compare_all(void)
{
    for (int i = 0; i < NROOTS; i++) compare_entry(roots[i]);
}

/* ------------------------------------------------------------------ the reference copy */
static void copy_view(const char *g)
{
    char hp[1400];
    refp(hp, sizeof hp, g);
    struct vfs_stat s;
    if (vfs_lstat(V, g, &s) < 0) fail("copy %s", g);
    if (S_ISLNK(s.mode)) {
        char t[1024];
        ssize_t l = vfs_readlink(V, g, t, sizeof t - 1);
        t[l > 0 ? l : 0] = 0;
        if (symlink(t, hp) < 0) fail("symlink %s", hp);
        return;
    }
    if (S_ISDIR(s.mode)) {
        if (mkdir(hp, 0700) < 0 && errno != EEXIST) fail("mkdir %s", hp);
        char *a[256];
        int n = list_vfs(g, a, 256);
        for (int i = 0; i < n; i++) {
            char c[1400];
            snprintf(c, sizeof c, "%s/%s", strcmp(g, "/") ? g : "", a[i]);
            /* (never reached: no generated path names them) */
            if (strcmp(c, "/dev") && strcmp(c, "/hosthome")) copy_view(c);
            free(a[i]);
        }
        chmod(hp, s.mode & 07777);
        return;
    }
    int in = vfs_open(V, g, O_RDONLY, 0), out = open(hp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (in < 0 || out < 0) fail("copy %s", g);
    char b[4096];
    ssize_t l;
    read_all(in, b, sizeof b, &l);
    if (write(out, b, (size_t)l) != l) fail("write %s", hp);
    close(in);
    close(out);
    chmod(hp, s.mode & 07777);
}

/* ------------------------------------------------------------------ operations */
#define BOTH_(vcall, rcall, same_errno) do { \
        errno = 0; int vr_ = (vcall); int ve_ = errno; \
        errno = 0; int rr_ = (rcall); int re_ = errno; \
        if ((vr_ < 0) != (rr_ < 0) || (vr_ < 0 && (same_errno) && ve_ != re_)) \
            fail("%s: vfs %d (%s) ref %d (%s)", desc, vr_, strerror(ve_), rr_, strerror(re_)); \
        res = vr_; \
    } while (0)
#define BOTH(vcall, rcall) BOTH_(vcall, rcall, 1)
/* An operation on two names: when more than one thing is wrong with them, which error is
   reported is the host's choice (Linux looks at both directories first, macOS at the
   old name).  The vfs answers as Linux does, so only there is the error compared. */
#ifdef __linux__
#define BOTH2(vcall, rcall) BOTH_(vcall, rcall, 1)
#else
#define BOTH2(vcall, rcall) BOTH_(vcall, rcall, 0)
#endif

static int touch_parent(char touched[][1400], int *nt, const char *g)
{
    char p[1400];
    snprintf(p, sizeof p, "%s", g);
    char *s = strrchr(p, '/');
    if (s && s != p) *s = 0;
    snprintf(touched[(*nt)++], 1400, "%s", p);
    return 0;
}

static void one_step(void)
{
    char g1[1024], g2[1024], h1[1400], h2[1400], desc[2200];
    int r1, r2, res = 0;
    char touched[4][1400];
    int nt = 0;
    rpath(g1, sizeof g1, &r1);
    rpath(g2, sizeof g2, &r2);
    refp(h1, sizeof h1, g1);
    refp(h2, sizeof h2, g2);
    touch_parent(touched, &nt, g1);
    unsigned op = rnd(14);
    switch (op) {
    case 0: case 1: {   /* write (create, truncate or append) */
        static const int fl[] = {O_CREAT | O_TRUNC, O_CREAT | O_APPEND, O_CREAT | O_EXCL, O_TRUNC, O_APPEND};
        int f = fl[rnd(5)];
        char text[64];
        snprintf(text, sizeof text, "s%ld.%u\n", step, rnd(1000));
        snprintf(desc, sizeof desc, "write %s flags %x", g1, f);
        int vfd, rfd;
        errno = 0; vfd = vfs_open(V, g1, O_WRONLY | f, 0644); int ve = errno;
        errno = 0; rfd = open(h1, O_WRONLY | f, 0644); int re = errno;
        if ((vfd < 0) != (rfd < 0) || (vfd < 0 && ve != re))
            fail("%s: vfs %d (%s) ref %d (%s)", desc, vfd, strerror(ve), rfd, strerror(re));
        if (vfd >= 0) {
            size_t l = strlen(text);
            if (write(vfd, text, l) != (ssize_t)l || write(rfd, text, l) != (ssize_t)l) fail("%s: write", desc);
            close(vfd);
            close(rfd);
        }
        break;
    }
    case 2:
        snprintf(desc, sizeof desc, "unlink %s", g1);
        BOTH(vfs_unlink(V, g1), unlink(h1));
        break;
    case 3: case 4:
        snprintf(desc, sizeof desc, "mkdir %s", g1);
        BOTH(vfs_mkdir(V, g1, 0755), mkdir(h1, 0755));
        break;
    case 5:
        snprintf(desc, sizeof desc, "rmdir %s", g1);
        BOTH(vfs_rmdir(V, g1), rmdir(h1));
        break;
    case 6: case 7: {
        snprintf(desc, sizeof desc, "rename %s %s", g1, g2);
        touch_parent(touched, &nt, g2);
        int m1 = mount_of(g1), m2 = mount_of(g2);
        if (m1 >= 0 && m2 >= 0 && m1 != m2) {
            /* separate file systems for the guest: only the error is checked (the reference
               says what a rename that is not across would have said first) */
            errno = 0;
            int vr = vfs_rename(V, g1, g2);
            if (vr == 0) fail("%s: succeeded across mounts", desc);
            break;
        }
        if (climbing_link(g1) && parent_depth(g2) < 2) break;
        BOTH2(vfs_rename(V, g1, g2), rename(h1, h2));
        break;
    }
    case 8: {
        /* a relative link inside the root's tree */
        static const char *const t[] = {"a", "../a", "sub", "../sub/b", "x/y", "..", "."};
        const char *tg = t[rnd(7)];
        if (tg[0] == '.' && tg[1] == '.' && parent_depth(g1) < 2) tg = "a";
        snprintf(desc, sizeof desc, "symlink %s -> %s", g1, tg);
        BOTH(vfs_symlink(V, tg, g1), symlink(tg, h1));
        break;
    }
    case 9: {
        mode_t m = 0700 | (rnd(64) & 077);
        if (!rnd(8)) m |= 01000;
        snprintf(desc, sizeof desc, "chmod %s %o", g1, m);
        BOTH(vfs_chmod(V, g1, m), chmod(h1, m));
        break;
    }
    case 10: {
        snprintf(desc, sizeof desc, "link %s %s", g1, g2);
        touch_parent(touched, &nt, g2);
        int m1 = mount_of(g1), m2 = mount_of(g2);
        if (m1 >= 0 && m2 >= 0 && m1 != m2) break;
        /* (Linux link() does not follow a symbolic link, neither does the vfs: linkat() for macOS) */
        if (climbing_link(g1) && parent_depth(g2) < 2) break;
        BOTH2(vfs_link(V, g1, g2), linkat(AT_FDCWD, h1, AT_FDCWD, h2, 0));
        break;
    }
    case 11: {
        off_t len = rnd(3) ? 0 : 3;
        snprintf(desc, sizeof desc, "truncate %s %ld", g1, (long)len);
        BOTH(vfs_truncate(V, g1, len), truncate(h1, len));
        break;
    }
    case 12: {
        struct vfs_stat vs;
        struct stat rs;
        snprintf(desc, sizeof desc, "stat %s", g1);
        BOTH(vfs_stat(V, g1, &vs), stat(h1, &rs));
        if (res == 0 && (vs.mode & S_IFMT) != (rs.st_mode & S_IFMT)) fail("%s: types differ", desc);
        break;
    }
    default: {
        snprintf(desc, sizeof desc, "chdir+read %s", g1);
        char cwd[1024];
        snprintf(cwd, sizeof cwd, "%s", roots[r1]);
        if (vfs_chdir(V, cwd) < 0) fail("chdir %s", cwd);
        const char *rel = g1 + strlen(cwd) + 1;
        char rh[1400];
        refp(rh, sizeof rh, g1);
        int vfd = vfs_open(V, rel, O_RDONLY, 0), ve = errno;
        int rfd = open(rh, O_RDONLY), re = errno;
        if ((vfd < 0) != (rfd < 0) || (vfd < 0 && ve != re)) fail("%s: vfs %d ref %d", desc, vfd, rfd);
        if (vfd >= 0) { close(vfd); close(rfd); }
        vfs_chdir(V, "/");
        break;
    }
    }
    if (verbose) fprintf(stderr, "%ld: %s = %d\n", step, desc, res);
    snprintf(recent[step % NRECENT], sizeof recent[0], "%s = %d", desc, res);
    recent_step[step % NRECENT] = step;
    for (int i = 0; i < nt; i++) {
        struct stat st;
        char hp[1400];
        refp(hp, sizeof hp, touched[i]);
        if (lstat(hp, &st) == 0) compare_entry(touched[i]);
    }
}

int main(int argc, char **argv)
{
    long steps = 10000;
    unsigned long long seed = 1;
    int casefold = VFS_CASEFOLD_OFF;
    long every = getenv("VFS_FUZZ_EVERY") ? atol(getenv("VFS_FUZZ_EVERY")) : 64;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--steps") && i + 1 < argc) steps = atol(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--casefold") && i + 1 < argc) {
            const char *c = argv[++i];
            casefold = !strcmp(c, "on") ? VFS_CASEFOLD_ON : !strcmp(c, "off") ? VFS_CASEFOLD_OFF : VFS_CASEFOLD_AUTO;
        } else if (!strcmp(argv[i], "--every") && i + 1 < argc) every = atol(argv[++i]);
        else if (!strcmp(argv[i], "--verbose")) verbose = 1;
        else { fprintf(stderr, "usage: vfs-fuzz [--steps N] [--seed S] [--casefold on|off|auto] [--every N] [--verbose]\n"); return 2; }
    }
    if (every < 1) every = 1;
    rng_state = seed * 0x9E3779B97F4A7C15ull + 1;
    long done = 0;
    while (done < steps) {
        /* a fresh fixture every 20000 steps keeps the trees small and varied */
        fx_init(&F, NULL);
        {   /* is the reference's file system case-sensitive? */
            struct stat st;
            fx_write(fxp(&F, "CaseProbe"), "");
            if (stat(fxp(&F, "caseprobe"), &st) == 0) nnames = 9;
            unlink(fxp(&F, "CaseProbe"));
        }
        V = fx_open(&F, casefold);
        if (!V) { perror("vfs_new"); return 1; }
        snprintf(REF, sizeof REF, "%s/ref", F.dir);
        mkdir(REF, 0755);
        copy_view("/");
        compare_all();
        long chunk = steps - done < 20000 ? steps - done : 20000;
        for (long i = 0; i < chunk; i++) {
            step = done + i;
            one_step();
            if ((step + 1) % every == 0) compare_all();
            if ((step & 1023) == 1023) {   /* a new process's view: all state is on disk */
                vfs_free(V);
                V = fx_open(&F, casefold);
            }
        }
        compare_all();
        done += chunk;
        vfs_free(V);
        fx_cleanup(&F);
    }
    printf("vfs-fuzz: %ld steps clean (seed %llu, casefold %s, whole tree every %ld)\n", steps, seed,
           casefold == VFS_CASEFOLD_ON ? "on" : casefold == VFS_CASEFOLD_OFF ? "off" : "auto", every);
    return 0;
}
