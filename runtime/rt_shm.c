/*
 * rt_shm.c - System V shared memory (shmsys) for the guest, as files.
 */
#include "host.h"
#include "rt.h"
#include "rt_fs.h"
#include "cpu.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

/* SysV shared memory as files, on every host.  PCR shares its heap and its data segment
   between its VP processes through SysV segments of up to 32 MB; macOS's SysV limits are a
   few MB in all, and its shmat() cannot map into the guest window; and files in the
   session's run/shm go when the session goes, where SysV segments outlive it.
   PCR attaches its segments back to back on 8 KB boundaries (the data segment at the end
   of its text, say 0xb2a000), so with 16 KB host pages one host page can hold the ends of
   two segments, or of a segment and private memory.  So the segments of a session live
   in one file, the arena, at the offsets of their guest addresses
   (run/shm/arena.<pid>, without a session $TMPDIR/.gvx-shm.<uid>; named by GVX_SHM_ARENA for the session's later
   programs): every process maps a host page of it from the same place, whatever segments
   share it.  A segment's metadata (size, address, the arena it lives in) is its own
   small file there; IPC_RMID removes it, and attached mappings (including those fork()
   copies) live on.  A segment made by another session (a key both know: the File
   Service's server and its administration programs) is mapped from that session's
   arena. */
static char shm_dir[512];
static struct { uint32_t addr, len, id; uint64_t base; } shm_att[256];   /* base: arena offset */
static int arena_fd = -1;
static uint32_t arena_pid;
struct shm_meta { uint32_t magic, size, home, arena; };   /* arena: the pid in its name, 0: unknown */
#define SHM_MAGIC 0x47534d31u
static int shm_high_fd(int fd)   /* out of the guest's descriptor range */
{
    struct rlimit rl, rl0;
    getrlimit(RLIMIT_NOFILE, &rl0);
    rl = rl0; rl.rlim_cur = rl.rlim_max;
    setrlimit(RLIMIT_NOFILE, &rl);
    int d2 = fcntl(fd, F_DUPFD, RT_RESERVED_FD + 99);
    setrlimit(RLIMIT_NOFILE, &rl0);
    if (d2 >= 0) { close(fd); fd = d2; }
    return fd;
}
/* is the arena of session pid the home of a segment with a key (one that other sessions
   can find) that still exists? */
static int arena_in_use(DIR *d, uint32_t pid)
{
    struct dirent *de;
    int used = 0;
    rewinddir(d);
    while (!used && (de = readdir(d))) {
        char p[sizeof shm_dir + 260];
        struct shm_meta m;
        if (de->d_name[0] < '0' || de->d_name[0] > '9' || !(strtoul(de->d_name, NULL, 10) & 0x40000000)) continue;
        snprintf(p, sizeof p, "%s/%s", shm_dir, de->d_name);
        int fd = open(p, O_RDONLY);
        if (fd < 0) continue;
        used = pread(fd, &m, sizeof m, 0) == (ssize_t)sizeof m && m.magic == SHM_MAGIC && m.home && m.arena == pid;
        close(fd);
    }
    return used;
}
static const char *shm_path(int id, char *b, size_t n)
{
    if (!shm_dir[0]) {
        char fb[64], b0[sizeof shm_dir];
        snprintf(fb, sizeof fb, ".gvx-shm.%u/0", (unsigned)getuid());
        rt_run_path("shm/0", fb, b0, sizeof b0);
        *strrchr(b0, '/') = 0;
        snprintf(shm_dir, sizeof shm_dir, "%s", b0);
    }
    snprintf(b, n, "%s/%d", shm_dir, id);
    return b;
}
static int shm_arena(void)
{
    if (arena_fd >= 0) return arena_fd;
    char p[700], b[600];
    shm_path(0, b, sizeof b);
    const char *e = getenv("GVX_SHM_ARENA");
    if (e && *e) snprintf(p, sizeof p, "%s", e);
    else {
        /* a new session: remove the arenas of sessions that are gone, unless a segment
           that still exists lives there */
        DIR *d = opendir(shm_dir);
        struct dirent *de;
        int gone[64], ng = 0;
        while (d && (de = readdir(d))) {
            int pid;
            if (sscanf(de->d_name, "arena.%d", &pid) == 1 && pid > 0 && kill(pid, 0) < 0 && errno == ESRCH && ng < 64)
                gone[ng++] = pid;
            if (sscanf(de->d_name, "map.%d.", &pid) == 1 && pid > 0 && kill(-pid, 0) < 0 && errno == ESRCH) {
                char mp[sizeof shm_dir + 260];
                snprintf(mp, sizeof mp, "%s/%s", shm_dir, de->d_name);
                unlink(mp);
            }
        }
        for (int k = 0; d && k < ng; k++)
            if (!arena_in_use(d, (uint32_t)gone[k])) {
                snprintf(p, sizeof p, "%s/arena.%d", shm_dir, gone[k]);
                unlink(p);
            }
        if (d) closedir(d);
        snprintf(p, sizeof p, "%s/arena.%d", shm_dir, (int)getpid());
        setenv("GVX_SHM_ARENA", p, 1);
    }
    int fd = open(p, O_RDWR | O_CREAT, 0600);
    if (fd < 0) { rt_log("shared memory arena %s: %s", p, strerror(errno)); return -1; }
    struct stat st;
    if (fstat(fd, &st) == 0 && st.st_size < (off_t)0x100000000LL && ftruncate(fd, (off_t)0x100000000LL) < 0) {
        rt_log("shared memory arena %s: %s", p, strerror(errno)); close(fd); return -1;
    }
    fd = shm_high_fd(fd);
    const char *dot = strrchr(p, '.');
    arena_pid = dot ? (uint32_t)strtoul(dot + 1, NULL, 10) : 0;
    if (rt_trace & TR_MMAP) rt_log("shared memory arena %s", p);
    return arena_fd = fd;
}
/* the arena of another session (-1: it is gone) */
static int shm_other_arena(uint32_t pid)
{
    static struct { uint32_t pid; int fd; } o[8];
    char p[700];
    int k;
    for (k = 0; k < 8 && o[k].pid; k++) if (o[k].pid == pid) return o[k].fd;
    if (k == 8) return -1;
    snprintf(p, sizeof p, "%s/arena.%u", shm_dir, pid);
    int fd = open(p, O_RDWR);
    if (fd < 0) return -1;
    o[k].pid = pid;
    if (rt_trace & TR_MMAP) rt_log("shared memory arena %s (another session's)", p);
    return o[k].fd = shm_high_fd(fd);
}
static int meta_rw(int id, struct shm_meta *m, int wr)
{
    char p[600];
    int fd = open(shm_path(id, p, sizeof p), wr ? O_RDWR : O_RDONLY);
    if (fd < 0) { errno = EINVAL; return -1; }
    ssize_t r = wr ? pwrite(fd, m, sizeof *m, 0) : pread(fd, m, sizeof *m, 0);
    close(fd);
    if (r != (ssize_t)sizeof *m || m->magic != SHM_MAGIC) { errno = EINVAL; return -1; }
    return 0;
}
/* copy n bytes of arena sfd from offset s (0: zeros) to offset d of arena fd */
static void arena_copy(int fd, uint64_t d, int sfd, uint64_t s, uint32_t n)
{
    static char buf[65536];
    for (uint32_t k = 0; k < n; k += sizeof buf) {
        uint32_t c = n - k < sizeof buf ? n - k : sizeof buf;
        if (s) { if (pread(sfd, buf, c, s + k) != (ssize_t)c) memset(buf, 0, c); }
        else if (k == 0) memset(buf, 0, sizeof buf);
        if (pwrite(fd, buf, c, d + k) != (ssize_t)c) rt_log("shared memory arena: write at %#llx: %s", (unsigned long long)(d + k), strerror(errno));
    }
}
/* The attachment at a segment's home (its arena offset) went away while the segment is
   still attached elsewhere in this process (PCR fills its data segment through a
   temporary attachment, then attaches it over the data and detaches the temporary one).
   Its home address is free now and a later segment may be put there, at the same arena
   offset: so the contents move to the offset of the address it is attached at. */
static void shm_rehome(int k0)
{
    int fd = arena_fd;
    uint64_t old = shm_att[k0].base;
    for (int k = 0; k < 256; k++) {
        if (!shm_att[k].len || shm_att[k].base != old || shm_att[k].addr == old || shm_att[k].id != shm_att[k0].id) continue;
        uint32_t addr = shm_att[k].addr, len = shm_att[k].len, hm = rt_hps - 1;
        if (fd < 0 || (addr & hm) || ((addr + len) & hm)) return;   /* (edge pages: it stays) */
        static uint8_t prot[(1u << 20)];
        for (uint32_t q = 0; q < len; q += 4096) prot[q >> 12] = (uint8_t)rt_prot_of(addr + q);
        arena_copy(fd, addr, fd, old, len);
        void *h = mmap(G2H(addr), len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, (off_t)addr);
        if (h == MAP_FAILED) { rt_log("shmdt: moving segment %u to %08x: %s", shm_att[k].id, addr, strerror(errno)); return; }
        for (uint32_t q = 0; q < len; q += 4096) rt_protect(addr + q, 4096, prot[q >> 12]);
        struct shm_meta m;
        if (meta_rw((int)shm_att[k].id, &m, 0) == 0 && m.home == old && m.arena == arena_pid) {
            m.home = addr;
            meta_rw((int)shm_att[k].id, &m, 1);
        }
        for (int j = 0; j < 256; j++)
            if (shm_att[j].len && shm_att[j].id == shm_att[k].id && shm_att[j].base == old) shm_att[j].base = addr;
        if (rt_trace & TR_MMAP) rt_log("shmdt: segment %u moved to its address %08x", shm_att[k].id, addr);
        return;
    }
}
long rt_shmsys(uint32_t op, uint32_t a1, uint32_t a2, uint32_t a3)
{
    char p[600];
    switch (op) {
    case 3: {   /* shmget(key, size, flg) */
        int key = (int)a1, flg = (int)a3, id, fd;
        shm_path(0, p, sizeof p);
        if (key != 0) {                       /* a named segment: id from the key */
            id = 0x40000000 | (key & 0x3fffffff);
            int ofl = O_RDWR | ((flg & 01000) ? O_CREAT : 0) | ((flg & 02000) ? O_EXCL : 0);
            fd = open(shm_path(id, p, sizeof p), ofl, 0600);
            if (fd < 0) return -1;
        } else {                              /* IPC_PRIVATE: a new id */
            static unsigned seq;
            for (;;) {
                id = (int)(((unsigned)getpid() & 0x7fff) << 12 | (++seq & 0xfff));
                fd = open(shm_path(id, p, sizeof p), O_RDWR | O_CREAT | O_EXCL, 0600);
                if (fd >= 0 || errno != EEXIST) break;
            }
            if (fd < 0) return -1;
        }
        struct shm_meta m;
        if (pread(fd, &m, sizeof m, 0) != (ssize_t)sizeof m || m.magic != SHM_MAGIC) {
            m.magic = SHM_MAGIC; m.size = a2; m.home = 0; m.arena = 0;
            if (pwrite(fd, &m, sizeof m, 0) != (ssize_t)sizeof m) { close(fd); return -1; }
        } else if (a2 > m.size) { close(fd); errno = EINVAL; return -1; }
        close(fd);
        if (rt_trace & TR_MMAP) rt_log("shmget(key=%#x, size=%#x) = %d (arena)", key, a2, id);
        return id;
    }
    case 0: {   /* shmat(id, addr, flg) */
        struct shm_meta m;
        if (meta_rw((int)a1, &m, 0) < 0) return -1;
        int fd = shm_arena();
        if (fd < 0) { errno = ENOMEM; return -1; }
        uint32_t hm = rt_hps - 1;
        uint32_t len = (m.size + rt_gps - 1) & ~(rt_gps - 1), addr = a2;
        if (a3 & 020000 /*SHM_RND*/) addr &= ~(uint32_t)0xffff;
        if (!addr) addr = m.home ? m.home : rt_find_free(len, 0xef000000u, 1 << 16);
        if (!addr || (addr & 0xfff)) { errno = EINVAL; return -1; }
        uint64_t lo = addr & ~hm, hi = ((uint64_t)addr + len + hm) & ~(uint64_t)hm;
        int edges = (addr & hm) || ((addr + len) & hm);
        int sfd = fd;                         /* the arena it lives in */
        if (m.home && m.arena && m.arena != arena_pid && (sfd = shm_other_arena(m.arena)) < 0) {
            m.home = 0;                       /* (that arena is gone) */
            sfd = fd;
        }
        int edge_used = 0;                    /* is anything of this process in the edge host pages */
        for (uint64_t q = lo; q < hi; q += 4096)
            if ((q < addr || q >= (uint64_t)addr + len) && rt_is_mapped((uint32_t)q, 4096)) edge_used = 1;
        uint64_t base = m.home;               /* arena offset of the segment's first byte */
        if (!m.home) {                        /* first attach: a zero-filled segment here */
            arena_copy(fd, addr, fd, 0, len);
            base = m.home = addr;
            m.arena = arena_pid;
            meta_rw((int)a1, &m, 1);
        } else if (m.home == addr && sfd != fd && !edge_used) {
            /* another session's segment at its own address: mapped from that arena as it
               is, edge pages included (nothing of this process is in them), so that both
               sessions see one memory */
        } else if ((m.home != addr || sfd != fd) && (((m.home - addr) & hm) || edges)) {
            /* attached elsewhere (PCR fills its data segment through a temporary
               attachment, then attaches it over the data): its contents move here */
            arena_copy(fd, addr, sfd, m.home, len);
            if (rt_trace & TR_MMAP || sfd != fd) rt_log("shmat(%u): contents moved from %08x to %08x", a1, m.home, addr);
            base = m.home = addr;
            m.arena = arena_pid;
            sfd = fd;
            meta_rw((int)a1, &m, 1);
        }
        fd = sfd;
        /* what else lives in the edge host pages goes into the arena too (it is shared
           from now on: so it is in a SysV system with 16 KB pages) */
        for (uint64_t q = lo; q < hi; q += 4096)
            if ((q < addr || q >= (uint64_t)addr + len) && rt_is_mapped((uint32_t)q, 4096)) {
                char tmp[4096];
                int pr = 0;
                rt_force_writable((uint32_t)q);   /* (readable, whatever the guest's protection) */
                memcpy(tmp, G2H((uint32_t)q), 4096);
                if (pwrite(fd, tmp, 4096, base + (q - addr)) != 4096) pr = -1;
                if (pr) rt_log("shmat: edge page %08x: %s", (uint32_t)q, strerror(errno));
            }
        void *h = mmap(G2H((uint32_t)lo), hi - lo, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd,
                       (off_t)(base - (addr - lo)));
        if (h == MAP_FAILED) { rt_log("shmat(%u) at %08x: %s", a1, addr, strerror(errno)); return -1; }
        rt_mark(addr, len, 1);
        rt_protect(addr, len, (a3 & 010000) ? PROT_READ : PROT_READ | PROT_WRITE);
        for (int k = 0; k < 256; k++)
            if (!shm_att[k].len) { shm_att[k].addr = addr; shm_att[k].len = len; shm_att[k].id = a1; shm_att[k].base = base; break; }
        if (rt_trace & TR_MMAP) rt_log("shmat(%u) at %08x len %#x (arena %#llx)", a1, addr, len, (unsigned long long)base);
        return addr;
    }
    case 2: {   /* shmdt(addr) */
        for (int k = 0; k < 256; k++)
            if (shm_att[k].len && shm_att[k].addr == a1) {
                rt_unmap(a1, shm_att[k].len);
                shm_att[k].len = 0;
                if (shm_att[k].base == a1) shm_rehome(k);
                return 0;
            }
        errno = EINVAL; return -1;
    }
    case 1: {   /* shmctl(id, cmd, buf) */
        int cmd = (int)a2;
        struct shm_meta m;
        if (meta_rw((int)a1, &m, 0) < 0) return -1;
        shm_path((int)a1, p, sizeof p);
        struct stat st;
        if (stat(p, &st) < 0) { errno = EINVAL; return -1; }
        if (cmd == 10) return unlink(p);                       /* IPC_RMID */
        if (cmd == 12) {                                       /* IPC_STAT */
            memset(G2H(a3), 0, 112);
            ST32(a3 + 0, st.st_uid); ST32(a3 + 4, st.st_gid); ST32(a3 + 8, st.st_uid);
            ST32(a3 + 12, st.st_gid); ST32(a3 + 16, st.st_mode & 0777); ST32(a3 + 44, m.size);
            ST32(a3 + 60, (uint32_t)getpid()); ST32(a3 + 64, 1);
            return 0;
        }
        return 0;                                              /* IPC_SET, SHM_LOCK/UNLOCK */
    }
    }
    errno = EINVAL; return -1;
}

