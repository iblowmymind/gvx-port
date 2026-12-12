/*
 * gvxprintd - the virtual LaserJet behind GlobalView's Local Printing, and UNIX
 * Printing's lp.
 *
 *   gvxprintd serve --dev FIFO --out DIR
 *   gvxprintd render IN.pcl OUT.pdf [--paper NAME]
 *   gvxprintd lp [-d DEST] [-n COPIES] [-t TITLE] [-o OPTION] ... [FILE ...]
 *
 * serve (started by gvxctl for the session): GlobalView's HP LaserJet III print manager
 * writes PCL to /dev/bpp0, the Sun parallel port; the runtime opens the FIFO instead and
 * answers the port's ioctls as a ready printer.  The daemon cuts the stream into jobs (a
 * job ends when the print manager closes the port, or after 4 s without data), renders
 * each to a PDF in DIR (data/port-services/print-jobs) at the paper size the job selected,
 * and acts on it as [printing] action says (GVX_PRINT_ACTION, set by gvxctl):
 *
 *   open    (Linux default) hand the PDF to the desktop's viewer: xdg-open, macOS open
 *   dialog  (macOS default) the standard print dialog (PDFKit through osascript); on Linux,
 *           which has no dialog of the port's own, the same as open
 *   save    move the PDF to the Desktop (XDG desktop directory, else ~/Desktop)
 *   lp      print it with the host's lp, to GVX_PRINTER (default: the host's default)
 *   none    leave it in DIR
 *
 * Jobs the runtime spooled to spool-*.pcl beside the FIFO while no daemon was listening are
 * rendered when it starts.  UNIX Printing jobs for GlobalView_PDF arrive as files in the
 * jobs/ directory beside the FIFO (left there by gvxprintd lp) and are acted on the same way.
 *
 * render: one PCL file to a PDF (prints "OUT: N page(s), paper NAME").
 *
 * lp: /usr/bin/lp for UNIX Printing (gvsh runs it, the job on standard input).  The job's
 * PostScript gets the Xerox Type 1 fonts it uses (psfont.h, read from the guest's
 * /opt/XSoft/GVX/psfonts); then for GlobalView_PDF (or when the host has no lp) it is
 * converted to PDF (Ghostscript; macOS pstopdf or cupsfilter) and left in the jobs/
 * directory for the daemon; any other destination goes to the host's lp.  It answers as
 * Solaris lp does ("request id is DEST-N (1 file(s))") and logs to logs/lp.log.
 */
#include "pcl.h"
#include "psfont.h"
#include "layout.h"
#include "vfs.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#define PDF_DEST "GlobalView_PDF"
#define IDLE_MS 4000                    /* a job ends after this long without data */

static FILE *logf;
static const char *logtag = "gvxprintd";

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    FILE *f = logf ? logf : stderr;
    char ts[32];
    time_t t = time(NULL);
    strftime(ts, sizeof ts, logf ? "%Y-%m-%d %H:%M:%S" : "%H:%M:%S", localtime(&t));
    va_list ap;
    va_start(ap, fmt);
    fprintf(f, "%s %s: ", ts, logtag);
    vfprintf(f, fmt, ap);
    fputc('\n', f);
    fflush(f);
    va_end(ap);
}

/* ------------------------------------------------------------------ files and programs */
static uint8_t *read_all_fd(int fd, size_t *n)
{
    size_t cap = 65536, len = 0;
    uint8_t *b = malloc(cap);
    if (!b) return NULL;
    for (;;) {
        if (len == cap) {
            uint8_t *nb = realloc(b, cap *= 2);
            if (!nb) { free(b); return NULL; }
            b = nb;
        }
        ssize_t r = read(fd, b + len, cap - len);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) { free(b); return NULL; }
        if (!r) break;
        len += (size_t)r;
    }
    *n = len;
    return b;
}

static uint8_t *read_file(const char *path, size_t *n)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    uint8_t *b = read_all_fd(fd, n);
    close(fd);
    return b;
}

static int write_file(const char *path, const uint8_t *d, size_t n, mode_t mode)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return -1;
    size_t o = 0;
    while (o < n) {
        ssize_t w = write(fd, d + o, n - o);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { close(fd); return -1; }
        o += (size_t)w;
    }
    return close(fd);
}

static int mkdirs(const char *path, mode_t mode)
{
    char b[PATH_MAX];
    snprintf(b, sizeof b, "%s", path);
    for (char *s = b + 1; *s; s++)
        if (*s == '/') { *s = 0; if (mkdir(b, mode) < 0 && errno != EEXIST) return -1; *s = '/'; }
    return mkdir(b, mode) < 0 && errno != EEXIST ? -1 : 0;
}

/* a program on PATH (or an absolute path that exists) */
static int on_path(const char *prog)
{
    if (strchr(prog, '/')) return access(prog, X_OK) == 0;
    const char *path = getenv("PATH");
    char b[PATH_MAX];
    while (path && *path) {
        size_t l = strcspn(path, ":");
        snprintf(b, sizeof b, "%.*s/%s", (int)l, path, prog);
        if (l && access(b, X_OK) == 0) return 1;
        path += l + (path[l] == ':');
    }
    return 0;
}

/* run argv (output to OUT_FD if >= 0, else to the log), wait: its status or -1 */
static int run(char *const argv[], int out_fd, char *err, size_t errlen)
{
    int ep[2];
    if (err && pipe(ep) < 0) err = NULL;
    pid_t p = fork();
    if (p < 0) return -1;
    if (!p) {
        signal(SIGCHLD, SIG_DFL);
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(out_fd >= 0 ? out_fd : (logf ? fileno(logf) : 2), 1);
        if (err) { dup2(ep[1], 2); close(ep[0]); close(ep[1]); }
        else if (logf) dup2(fileno(logf), 2);
        execvp(argv[0], argv);
        fprintf(stderr, "%s: %s", argv[0], strerror(errno));
        _exit(127);
    }
    if (err) {
        close(ep[1]);
        size_t o = 0;
        ssize_t r;
        while ((r = read(ep[0], err + o, errlen - 1 - o)) > 0) o += (size_t)r;
        err[o] = 0;
        while (o && (err[o - 1] == '\n' || err[o - 1] == ' ')) err[--o] = 0;
        close(ep[0]);
    }
    int st;
    while (waitpid(p, &st, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

/* ------------------------------------------------------------------ rendering */
static int render(const uint8_t *d, size_t n, const char *pdf, const char *paper, char *what, size_t wl)
{
    struct pcl_doc doc = {0};
    int code = paper ? pcl_paper_code(paper) : 2;
    if (code < 0) code = 2;
    if (pcl_render(d, n, code, &doc) < 0) { pcl_free(&doc); return -1; }
    FILE *f = fopen(pdf, "wb");
    if (!f) { pcl_free(&doc); return -1; }
    int r = pcl_write_pdf(&doc, paper, f);
    if (fclose(f) != 0) r = -1;
    if (what) snprintf(what, wl, "%d page(s), paper %s", doc.npages, pcl_paper_name(doc.pages[0].paper));
    pcl_free(&doc);
    if (r < 0) unlink(pdf);
    return r;
}

static int cmd_render(int argc, char **argv)
{
    const char *in = NULL, *out = NULL, *paper = NULL;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--paper") && i + 1 < argc) paper = argv[++i];
        else if (!in) in = argv[i];
        else if (!out) out = argv[i];
        else in = NULL, i = argc;
    }
    if (!in || !out) { fprintf(stderr, "usage: gvxprintd render IN.pcl OUT.pdf [--paper NAME]\n"); return 2; }
    if (paper && pcl_paper_code(paper) < 0) { fprintf(stderr, "gvxprintd: unknown paper %s\n", paper); return 2; }
    size_t n;
    uint8_t *d = read_file(in, &n);
    if (!d) { fprintf(stderr, "gvxprintd: %s: %s\n", in, strerror(errno)); return 1; }
    char what[128];
    int r = render(d, n, out, paper, what, sizeof what);
    free(d);
    if (r < 0) { fprintf(stderr, "gvxprintd: %s: %s\n", out, strerror(errno)); return 1; }
    printf("%s: %s\n", out, what);
    return 0;
}

/* ------------------------------------------------------------------ what happens to a PDF */
static char outdir[PATH_MAX];

/* a new name "GlobalView <date and time>[ (n)].EXT" in DIR */
static void new_name(const char *dir, const char *ext, char *buf, size_t n)
{
    char ts[64];
    time_t t = time(NULL);
    strftime(ts, sizeof ts, "%Y-%m-%d %H.%M.%S", localtime(&t));
    snprintf(buf, n, "%s/GlobalView %s%s", dir, ts, ext);
    for (int k = 2; access(buf, F_OK) == 0; k++)    /* (two jobs in the same second) */
        snprintf(buf, n, "%s/GlobalView %s (%d)%s", dir, ts, k, ext);
}

/* the XDG desktop directory (user-dirs.dirs), else ~/Desktop */
static void desktop(char *buf, size_t n)
{
    const char *home = getenv("HOME");
    if (!home || !*home) home = ".";
    snprintf(buf, n, "%s/Desktop", home);
#ifndef __APPLE__
    char cfg[PATH_MAX], line[PATH_MAX];
    const char *xch = getenv("XDG_CONFIG_HOME");
    if (xch && *xch) snprintf(cfg, sizeof cfg, "%s/user-dirs.dirs", xch);
    else snprintf(cfg, sizeof cfg, "%s/.config/user-dirs.dirs", home);
    FILE *f = fopen(cfg, "r");
    while (f && fgets(line, sizeof line, f)) {
        if (strncmp(line, "XDG_DESKTOP_DIR=", 16)) continue;
        char *v = line + 16;
        v[strcspn(v, "\r\n")] = 0;
        size_t l = strlen(v);
        if (l >= 2 && v[0] == '"' && v[l - 1] == '"') { v[l - 1] = 0; v++; }
        if (!strncmp(v, "$HOME", 5)) snprintf(buf, n, "%s%s", home, v + 5);
        else if (!strncmp(v, "${HOME}", 7)) snprintf(buf, n, "%s%s", home, v + 7);
        else if (v[0] == '/') snprintf(buf, n, "%s", v);
        break;
    }
    if (f) fclose(f);
#endif
}

static int move_file(const char *from, const char *to)
{
    if (rename(from, to) == 0) return 0;
    if (errno != EXDEV) return -1;
    size_t n;
    uint8_t *d = read_file(from, &n);
    if (!d) return -1;
    int r = write_file(to, d, n, 0644);
    free(d);
    if (r == 0) unlink(from);
    return r;
}

static const char MAC_DIALOG[] =
    "ObjC.import('PDFKit'); ObjC.import('AppKit');\n"
    "function run(argv) {\n"
    "  var app = $.NSApplication.sharedApplication;\n"
    "  app.setActivationPolicy($.NSApplicationActivationPolicyAccessory);\n"
    "  app.activateIgnoringOtherApps(true);\n"
    "  var doc = $.PDFDocument.alloc.initWithURL($.NSURL.fileURLWithPath(argv[0]));\n"
    "  var info = $.NSPrintInfo.sharedPrintInfo;\n"
    "  var op = doc.printOperationForPrintInfoScalingModeAutoRotate(info, $.kPDFPrintPageScaleNone, true);\n"
    "  op.jobTitle = 'GlobalView';\n"
    "  op.showsPrintPanel = true;\n"
    "  op.showsProgressPanel = true;\n"
    "  return op.runOperation ? 'printed' : 'cancelled';\n"
    "}\n";

static const char *action(void)
{
    const char *a = getenv("GVX_PRINT_ACTION");
    if (a && *a && strcmp(a, "auto")) return a;
#ifdef __APPLE__
    return "dialog";
#else
    return "open";
#endif
}

/* act on FILE (a PDF, or PostScript or text from lp when there was no converter) */
static void present(const char *file)
{
    const char *a = action();
    char err[512];
    if (!strcmp(a, "none")) { say("%s: kept", file); return; }
    if (!strcmp(a, "save")) {
        char d[PATH_MAX], to[PATH_MAX + 64];
        desktop(d, sizeof d);
        const char *ext = strrchr(file, '.');
        if (mkdirs(d, 0755) < 0) { say("%s: %s; the job stays in %s", d, strerror(errno), file); return; }
        new_name(d, ext ? ext : "", to, sizeof to);
        if (move_file(file, to) < 0) { say("%s: %s", to, strerror(errno)); return; }
        say("saved %s", to);
#ifndef __APPLE__
        if (on_path("notify-send")) {
            char *av[] = {"notify-send", "GlobalView printed", to, NULL};
            run(av, -1, NULL, 0);
        }
#endif
        return;
    }
    if (!strcmp(a, "lp")) {
        const char *printer = getenv("GVX_PRINTER");
        char *av[6];
        int k = 0;
        av[k++] = "lp";
        if (printer && *printer) { av[k++] = "-d"; av[k++] = (char *)printer; }
        av[k++] = (char *)file;
        av[k] = NULL;
        if (!on_path("lp")) { say("%s: lp is not installed; the file stays there", file); return; }
        int r = run(av, -1, err, sizeof err);
        say("lp %s: %s", file, r == 0 ? "done" : *err ? err : "failed");
        return;
    }
#ifdef __APPLE__
    if (!strcmp(a, "dialog")) {
        char *av[] = {"osascript", "-l", "JavaScript", "-e", (char *)MAC_DIALOG, (char *)file, NULL};
        int p[2];
        char res[64] = "";
        if (pipe(p) == 0) {
            run(av, p[1], NULL, 0);
            close(p[1]);
            ssize_t r = read(p[0], res, sizeof res - 1);
            res[r > 0 ? r : 0] = 0;
            close(p[0]);
        }
        say("%s: %s", file, !strncmp(res, "printed", 7) ? "printed through the print dialog" : "the print dialog did not print");
        return;
    }
    char *av[] = {"open", (char *)file, NULL};
#else
    (void)MAC_DIALOG;
    char *av[] = {"xdg-open", (char *)file, NULL};
#endif
    if (!on_path(av[0])) { say("%s: %s is not installed; the file stays there", file, av[0]); return; }
    int r = run(av, -1, err, sizeof err);
    say("%s %s: %s", av[0], file, r == 0 ? "done" : *err ? err : "failed");
}

/* present in a child, so that the next job is not held up by an open dialog or viewer */
static void present_later(const char *file)
{
    pid_t p = fork();
    if (p == 0) {
        signal(SIGCHLD, SIG_DFL);           /* (the daemon ignores it; present waits) */
        present(file);
        _exit(0);
    }
    if (p < 0) present(file);
}

/* ------------------------------------------------------------------ the daemon */
static void job_done(const uint8_t *d, size_t n)
{
    size_t s = 0, e = n;
    while (s < e && strchr("\x1b" "E\r\n\f ", d[s])) s++;
    while (e > s && strchr("\x1b" "E\r\n\f ", d[e - 1])) e--;
    if (s == e) return;                         /* (only resets and form feeds) */
    char pdf[PATH_MAX + 64], what[128];
    new_name(outdir, ".pdf", pdf, sizeof pdf);
    if (render(d, n, pdf, NULL, what, sizeof what) < 0) { say("%s: %s", pdf, strerror(errno)); return; }
    say("%s: %s", pdf, what);
    present_later(pdf);
}

/* UNIX Printing jobs: gvxprintd lp leaves them in the jobs directory */
static void *watch_drop(void *arg)
{
    const char *drop = arg;
    for (;;) {
        DIR *dd = opendir(drop);
        struct dirent *e;
        char names[64][256];
        int n = 0;
        while (dd && (e = readdir(dd)) && n < 64) {
            size_t l = strlen(e->d_name);
            if (e->d_name[0] == '.' || l >= 256 || (l > 5 && !strcmp(e->d_name + l - 5, ".part"))) continue;
            snprintf(names[n++], 256, "%s", e->d_name);
        }
        if (dd) closedir(dd);
        qsort(names, (size_t)n, sizeof *names, (int (*)(const void *, const void *))strcmp);
        for (int i = 0; i < n; i++) {
            char from[PATH_MAX + 256], to[PATH_MAX + 64];
            snprintf(from, sizeof from, "%.4000s/%.255s", drop, names[i]);
            const char *ext = strrchr(names[i], '.');
            new_name(outdir, ext ? ext : "", to, sizeof to);
            if (move_file(from, to) < 0) { say("cannot take %s: %s", from, strerror(errno)); continue; }
            say("UNIX Printing job %s: %s", names[i], to);
            present_later(to);
        }
        sleep(2);
    }
    return NULL;
}

static int cmd_serve(int argc, char **argv)
{
    const char *dev = NULL, *out = NULL;
    for (int i = 0; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--dev")) dev = argv[i + 1];
        else if (!strcmp(argv[i], "--out")) out = argv[i + 1];
        else dev = NULL, out = NULL, i = argc;
    }
    if (!dev || !out || argc % 2) { fprintf(stderr, "usage: gvxprintd serve --dev FIFO --out DIR\n"); return 2; }
    snprintf(outdir, sizeof outdir, "%s", out);
    if (mkdirs(outdir, 0755) < 0) { say("%s: %s", outdir, strerror(errno)); return 1; }
    char dir[PATH_MAX], drop[PATH_MAX + 8];
    snprintf(dir, sizeof dir, "%s", dev);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0; else snprintf(dir, sizeof dir, ".");
    mkdirs(dir, 0700);
    if (mkfifo(dev, 0600) < 0 && errno != EEXIST) { say("%s: %s", dev, strerror(errno)); return 1; }
    snprintf(drop, sizeof drop, "%s/jobs", dir);
    mkdirs(drop, 0700);
    signal(SIGCHLD, SIG_IGN);                   /* (the presenting children reap themselves) */
    signal(SIGPIPE, SIG_IGN);
    pthread_t th;
    if (pthread_create(&th, NULL, watch_drop, drop) != 0) say("no UNIX Printing jobs: %s", strerror(errno));
    say("virtual LaserJet on %s, PDFs in %s", dev, outdir);
    /* jobs spooled while no daemon was listening */
    DIR *dd = opendir(dir);
    struct dirent *e;
    while (dd && (e = readdir(dd))) {
        size_t l = strlen(e->d_name);
        if (strncmp(e->d_name, "spool-", 6) || l < 10 || strcmp(e->d_name + l - 4, ".pcl")) continue;
        char p[PATH_MAX + 256];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        size_t n;
        uint8_t *d = read_file(p, &n);
        if (d) { say("spooled job %s", e->d_name); job_done(d, n); free(d); }
        unlink(p);
    }
    if (dd) closedir(dd);
    size_t cap = 1 << 20, len = 0;
    uint8_t *buf = malloc(cap);
    if (!buf) return 1;
    for (;;) {
        int fd = open(dev, O_RDONLY);           /* blocks until the print manager opens the port */
        if (fd < 0) {
            if (errno == EINTR) continue;
            say("%s: %s", dev, strerror(errno));
            return 1;
        }
        for (;;) {
            struct pollfd pf = {fd, POLLIN, 0};
            int r = poll(&pf, 1, IDLE_MS);
            if (r < 0 && errno == EINTR) continue;
            if (r == 0) {                       /* 4 s without data: the job is complete */
                if (len) { job_done(buf, len); len = 0; }
                continue;
            }
            if (len == cap) {
                uint8_t *nb = realloc(buf, cap * 2);
                if (!nb) { say("job too large: dropped"); len = 0; continue; }
                buf = nb; cap *= 2;
            }
            ssize_t got = read(fd, buf + len, cap - len);
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) break;                /* the print manager closed the port */
            len += (size_t)got;
        }
        close(fd);
        if (len) { job_done(buf, len); len = 0; }
    }
}

/* ------------------------------------------------------------------ lp */
struct fonts { struct vfs *v; char dir[64]; };

/* a font of /opt/XSoft/GVX/psfonts (the guest's view) by its FontName */
static int font_lookup(void *ctx, const char *name, uint8_t **pfa, size_t *len)
{
    struct fonts *F = ctx;
    if (!F->v) return -1;
    struct vfs_dir *d = vfs_opendir(F->v, F->dir);
    if (!d) return -1;
    char names[512][256];
    int n = 0;
    const struct vfs_dirent *e;
    while ((e = vfs_readdir(d)) && n < 512) {
        size_t l = strlen(e->name);
        if (l > 4 && l < 256 && (!strcmp(e->name + l - 4, ".pfa") || !strcmp(e->name + l - 4, ".pfb")))
            snprintf(names[n++], 256, "%s", e->name);
    }
    vfs_closedir(d);
    qsort(names, (size_t)n, sizeof *names, (int (*)(const void *, const void *))strcmp);
    for (int i = 0; i < n; i++) {
        char p[PATH_MAX], fn[256];
        snprintf(p, sizeof p, "%s/%.255s", F->dir, names[i]);
        int fd = vfs_open(F->v, p, O_RDONLY, 0);
        if (fd < 0) continue;
        size_t fl;
        uint8_t *data = read_all_fd(fd, &fl);
        close(fd);
        if (!data) continue;
        if (psfont_name(data, fl < 4000 ? fl : 4000, fn, sizeof fn) == 0 && !strcmp(fn, name)) {
            *pfa = psfont_pfa(data, fl, len);
            free(data);
            return *pfa ? 0 : -1;
        }
        free(data);
    }
    return -1;
}

static const char *host_lp(void)
{
    static const char *const c[] = {"/usr/bin/lp", "/usr/local/bin/lp", "/opt/homebrew/bin/lp", NULL};
    for (int i = 0; c[i]; i++) if (access(c[i], X_OK) == 0) return c[i];
    return NULL;
}

/* PostScript to PDF with what the host has */
static int to_pdf(const char *ps, const char *pdf)
{
    char err[1024] = "", of[PATH_MAX + 32], ps_[PATH_MAX];
    int r = -1;
    snprintf(ps_, sizeof ps_, "%s", ps);
    if (on_path("gs")) {
        /* GlobalView's "Default" paper size leaves it to the printer: US Letter, as on the
           printers it shipped for, unless [printing] paper says otherwise */
        char paper[64];
        const char *gp = getenv("GVX_PAPER");
        snprintf(paper, sizeof paper, "-sPAPERSIZE=%s", gp && *gp ? gp : "letter");
        snprintf(of, sizeof of, "-sOutputFile=%s", pdf);
        char *av[] = {"gs", "-q", "-dSAFER", "-dNOPAUSE", "-dBATCH", "-sDEVICE=pdfwrite", "-dAutoRotatePages=/None",
                      paper, of, ps_, NULL};
        r = run(av, -1, err, sizeof err);
    } else if (on_path("ps2pdf")) {
        char *av[] = {"ps2pdf", ps_, (char *)pdf, NULL};
        r = run(av, -1, err, sizeof err);
    } else if (access("/usr/bin/pstopdf", X_OK) == 0) {     /* macOS up to 13 */
        char *av[] = {"/usr/bin/pstopdf", ps_, "-o", (char *)pdf, NULL};
        r = run(av, -1, err, sizeof err);
    } else if (on_path("cupsfilter")) {
        int fd = open(pdf, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) return -1;
        char *av[] = {"cupsfilter", "-m", "application/pdf", ps_, NULL};
        r = run(av, fd, err, sizeof err);
        close(fd);
    } else return -1;
    struct stat st;
    if (r != 0) say("PDF conversion failed: %s", *err ? err : "no output");
    return r == 0 && stat(pdf, &st) == 0 && st.st_size > 0 ? 0 : -1;
}

static int cmd_lp(int argc, char **argv)
{
    struct gvx_layout L;
    int session = gvx_layout_from_env(&L) == 1;
    char lpath[VFS_PATH_MAX + 32], tmpdir[VFS_PATH_MAX + 32];
    logtag = "lp";
    if (session) logf = fopen(gvx_layout_path(&L, L.logs, "lp.log", lpath, sizeof lpath), "a");
    const char *dest = getenv("LPDEST");
    if (!dest || !*dest) dest = PDF_DEST;
    const char *title = NULL;
    long copies = 1;
    char *opts[64];
    int nopts = 0;
    const char *files[256];
    int nfiles = 0;
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-c") || !strcmp(a, "-s") || !strcmp(a, "-m") || !strcmp(a, "-w") || !strcmp(a, "-r") || !strcmp(a, "-R")) continue;
        if (a[0] == '-' && a[1] && strchr("dntoqPTyHfS", a[1])) {
            const char *v = a[2] ? a + 2 : i + 1 < argc ? argv[++i] : "";
            if (a[1] == 'd') dest = v;
            else if (a[1] == 'n') { copies = atol(v); if (copies < 1) copies = 1; }
            else if (a[1] == 't') title = v;
            else if (a[1] == 'o' && nopts < 64) opts[nopts++] = (char *)v;
            continue;
        }
        if (nfiles < 256) files[nfiles++] = a;
    }
    /* the job: the files (host paths), or standard input (gvsh passes the guest's files) */
    uint8_t *data = NULL;
    size_t n = 0;
    if (!nfiles) data = read_all_fd(0, &n);
    for (int i = 0; i < nfiles; i++) {
        size_t fl;
        uint8_t *f = read_file(files[i], &fl), *nd;
        if (!f) { fprintf(stderr, "UX:lp: ERROR: Cannot access the file %s\n", files[i]); free(data); return 1; }
        if (!(nd = realloc(data, n + fl + 1))) { free(f); free(data); return 1; }
        data = nd;
        memcpy(data + n, f, fl);
        n += fl;
        free(f);
    }
    if (!data) { fprintf(stderr, "lp: cannot read the job\n"); return 1; }
    /* GlobalView frames its PostScript with ^D (end of job on serial PostScript printers) */
    size_t s = 0, e = n;
    while (s < e && (data[s] == 4 || data[s] == '\r' || data[s] == '\n')) s++;
    while (e > s && (data[e - 1] == 4 || data[e - 1] == '\r' || data[e - 1] == '\n')) e--;
    size_t k = s;
    while (k < e && (data[k] == 4 || data[k] == ' ' || data[k] == '\t' || data[k] == '\r' || data[k] == '\n')) k++;
    int is_ps = e - k >= 2 && data[k] == '%' && data[k + 1] == '!';
    uint8_t *job = data + s;
    size_t jn = e - s;
    uint8_t *embedded = NULL;
    char used[1024] = "";
    if (is_ps) {
        size_t o = 0;
        for (size_t i = 0; i < jn; i++)
            if (!(job[i] == '\r' && i + 1 < jn && job[i + 1] == '\n')) job[o++] = job[i];
        jn = o;
        struct fonts F = {NULL, "/opt/XSoft/GVX/psfonts"};
        if (session) F.v = gvx_layout_vfs(&L, getuid(), getgid());
        size_t en;
        embedded = psfont_embed(job, jn, font_lookup, &F, &en, used, sizeof used);
        if (embedded) { job = embedded; jn = en; }
        if (F.v) vfs_free(F.v);
    }
    const char *tmp = getenv("TMPDIR");
    if (session) tmp = gvx_layout_path(&L, L.run, "tmp", tmpdir, sizeof tmpdir);
    else if (!tmp || !*tmp) tmp = P_tmpdir;
    char ps[PATH_MAX];
    snprintf(ps, sizeof ps, "%s/gvx-lp-XXXXXX", tmp);
    int fd = mkstemp(ps);
    if (fd < 0) { fprintf(stderr, "lp: %s: %s\n", tmp, strerror(errno)); return 1; }
    close(fd);
    if (write_file(ps, job, jn, 0600) < 0) { fprintf(stderr, "lp: %s: %s\n", ps, strerror(errno)); unlink(ps); return 1; }
    long id = (long)(time(NULL) % 100000);
    say("job %s-%ld: %zu bytes %s, copies %ld, fonts embedded: %s", dest, id, jn, is_ps ? "PostScript" : "text", copies,
        *used ? used : "none");
    free(embedded);
    free(data);
    const char *lp = host_lp();
    if (!strcmp(dest, PDF_DEST) || !lp) {
        char pdf[PATH_MAX + 8], out[PATH_MAX + 8];
        snprintf(pdf, sizeof pdf, "%s.pdf", ps);
        const char *ext = ".pdf";
        if (is_ps && to_pdf(ps, pdf) == 0) { unlink(ps); snprintf(out, sizeof out, "%s", pdf); }
        else {
            unlink(pdf);
            ext = is_ps ? ".ps" : ".txt";
            snprintf(out, sizeof out, "%s", ps);
            say("no PostScript to PDF converter (install Ghostscript): handing on %s", is_ps ? "PostScript" : "text");
        }
        /* the daemon acts on it; with no daemon (no session), this process does */
        const char *drop = getenv("GVX_PRINT_DROP");
        if (drop && *drop && access(drop, W_OK) == 0) {
            char dst[PATH_MAX + 64], part[PATH_MAX + 80];
            snprintf(dst, sizeof dst, "%s/%s-%ld-%d%s", drop, dest, id, (int)getpid(), ext);
            snprintf(part, sizeof part, "%s.part", dst);
            if (move_file(out, part) < 0 || rename(part, dst) < 0) say("%s: %s", dst, strerror(errno));
            else say("handed %s to gvxprintd", dst);
        } else {
            const char *hd = getenv("GVX_HOST_DISPLAY");
            if (hd && *hd) setenv("DISPLAY", hd, 1);
            if (fork() == 0) { setsid(); present(out); _exit(0); }
        }
    } else {
        char cs[32], *av[16 + 2 * 64];
        int a = 0;
        snprintf(cs, sizeof cs, "%ld", copies);
        av[a++] = (char *)lp; av[a++] = "-d"; av[a++] = (char *)dest; av[a++] = "-n"; av[a++] = cs;
        if (title) { av[a++] = "-t"; av[a++] = (char *)title; }
        for (int i = 0; i < nopts; i++) { av[a++] = "-o"; av[a++] = opts[i]; }
        av[a++] = ps;
        av[a] = NULL;
        char err[1024];
        int r = run(av, -1, err, sizeof err);
        unlink(ps);
        say("%s -d %s: status %d %s", lp, dest, r, err);
        if (r != 0) { fprintf(stderr, "%s\n", err); return 1; }
    }
    printf("request id is %s-%ld (1 file(s))\n", dest, id);
    return 0;
}

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "";
    if (!strcmp(cmd, "serve")) return cmd_serve(argc - 2, argv + 2);
    if (!strcmp(cmd, "render")) return cmd_render(argc - 2, argv + 2);
    if (!strcmp(cmd, "lp")) return cmd_lp(argc - 2, argv + 2);
    fprintf(stderr, "usage: gvxprintd serve --dev FIFO --out DIR\n"
                    "       gvxprintd render IN.pcl OUT.pdf [--paper NAME]\n"
                    "       gvxprintd lp [-d DEST] [-n COPIES] [-t TITLE] [-o OPTION] ... [FILE ...]\n");
    return 2;
}
