/* gvxapplets.c - the Solaris commands of applets.h as one host program, called by the
 * command's name (the release's port-root has a copy under each name) or as
 * "gvxapplets NAME ARGS...".  The guest runs it directly: it reads nothing of the guest's
 * file system. */
#include "applets.h"
#include "layout.h"
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#include <mach/mach.h>
#endif

static char out[1 << 16];

static long read_text(const char *path, char *buf, size_t n)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t r = fread(buf, 1, n - 1, f);
    fclose(f);
    buf[r] = 0;
    return (long)r;
}

static int put(int len)
{
    if (len < 0) return 1;
    fwrite(out, 1, strlen(out), stdout);
    return 0;
}

static int cpus(void)
{
    const char *v = getenv("GVX_VPS");   /* (gvxctl: the PCR virtual processors) */
    if (v && atoi(v) > 0) return atoi(v);
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
}

static int swap_cmd(int argc, char **argv)
{
    int list = argc > 1 && !strcmp(argv[1], "-l");
#ifdef __APPLE__
    /* swap files are added on demand: "available" is the reclaimable memory (free +
       inactive + speculative pages) plus the free swap, and at least the physical memory */
    unsigned long long mem = 0;
    size_t l = sizeof mem;
    if (sysctlbyname("hw.memsize", &mem, &l, NULL, 0) < 0) mem = 1ULL << 30;
    long mt = (long)(mem / 1024), ma = 0;
    vm_statistics64_data_t vs;
    mach_msg_type_number_t cnt = HOST_VM_INFO64_COUNT;
    vm_size_t ps = 4096;
    host_page_size(mach_host_self(), &ps);
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vs, &cnt) == KERN_SUCCESS)
        ma = (long)((vs.free_count + vs.inactive_count + vs.speculative_count) * (unsigned long long)ps / 1024);
    struct xsw_usage sw = {0};
    l = sizeof sw;
    sysctlbyname("vm.swapusage", &sw, &l, NULL, 0);
    long st = (long)(sw.xsu_total / 1024), sf = (long)(sw.xsu_avail / 1024);
    if (ma > mt) ma = mt;
    if (ma + sf < mt) ma = mt - sf;
    return put(applet_swap_figures(mt, ma, st, sf, list, out, sizeof out));
#else
    static char mi[16384];
    if (read_text("/proc/meminfo", mi, sizeof mi) < 0) { perror("swap: /proc/meminfo"); return 1; }
    return put(applet_swap_linux(mi, list, out, sizeof out));
#endif
}

static const char *idname(long id, int group)
{
    if (group) { struct group *g = getgrgid((gid_t)id); return g ? g->gr_name : NULL; }
    struct passwd *p = getpwuid((uid_t)id);
    return p ? p->pw_name : NULL;
}

static int ipcs_cmd(int argc, char **argv)
{
    static char shm[1 << 16], sem[1 << 16];
    if (read_text("/proc/sysvipc/shm", shm, sizeof shm) < 0) {
        /* BSD (macOS) ipcs prints Solaris' format */
        execv("/usr/bin/ipcs", argv);
        perror("ipcs: /usr/bin/ipcs");
        return 1;
    }
    if (read_text("/proc/sysvipc/sem", sem, sizeof sem) < 0) sem[0] = 0;
    char date[64];
    time_t now = time(NULL);
    strftime(date, sizeof date, "%a %b %e %H:%M:%S %Z %Y", localtime(&now));
    (void)argc;
    return put(applet_ipcs_linux(shm, sem, idname, date, out, sizeof out));
}

/* lp: the port's LP print service (the release's port-services/tools/gvx-lp.py);
   lpstat, cancel: the host's CUPS commands when there are any */
static int lp_cmd(const char *name, int argc, char **argv)
{
    static char *av[1024];
    int k = 0;
    if (!strcmp(name, "lp")) {
        struct gvx_layout L;
        char tool[VFS_PATH_MAX];
        if (gvx_layout_from_env(&L) != 1) { fprintf(stderr, "lp: not in a GlobalView session\n"); return 1; }
        gvx_layout_path(&L, L.release, "port-services/tools/gvx-lp.py", tool, sizeof tool);
        av[k++] = "python3";
        av[k++] = "-B";                 /* no byte code written into the release */
        av[k++] = tool;
        for (int i = 1; i < argc && k < 1023; i++) av[k++] = argv[i];
        av[k] = NULL;
        execvp("python3", av);
        perror("lp: python3");
        return 1;
    }
    static const char *const dirs[] = {"/usr/bin", "/usr/local/bin", "/opt/homebrew/bin", NULL};
    for (int i = 0; dirs[i]; i++) {
        char p[256];
        snprintf(p, sizeof p, "%s/%s", dirs[i], name);
        if (access(p, X_OK) == 0) {
            av[k++] = p;
            for (int j = 1; j < argc && k < 1023; j++) av[k++] = argv[j];
            av[k] = NULL;
            execv(p, av);
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *me = strrchr(argv[0], '/');
    me = me ? me + 1 : argv[0];
    if (!strcmp(me, "gvxapplets")) {
        if (argc < 2) {
            fprintf(stderr, "usage: gvxapplets swap|psrinfo|autopush|ipcs|lp|lpstat|cancel [ARGS...]\n");
            return 2;
        }
        argc--, argv++;
        me = argv[0];
    }
    if (!strcmp(me, "swap")) return swap_cmd(argc, argv);
    if (!strcmp(me, "psrinfo")) return put(applet_psrinfo(cpus(), out, sizeof out));
    if (!strcmp(me, "autopush")) return 0;   /* xnskernel applies the autopush configuration itself */
    if (!strcmp(me, "ipcs")) return ipcs_cmd(argc, argv);
    if (!strcmp(me, "lp") || !strcmp(me, "lpstat") || !strcmp(me, "cancel")) return lp_cmd(me, argc, argv);
    fprintf(stderr, "gvxapplets: %s: not an applet\n", me);
    return 2;
}
