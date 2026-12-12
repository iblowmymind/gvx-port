/* test_shm.c - the guest's System V shared memory as files (runtime/rt_shm.c), compiled
 * alone over a small guest window, with the runtime's memory bookkeeping stubbed.
 *
 * The sequence is PCR's start: its data segment is filled through a temporary
 * attachment, attached over the data, and the temporary one is detached; the next
 * segment then lands at the temporary address.  That must not overwrite the data
 * segment (it did when the data segment kept its arena offset at the old address). */
#include "harness.h"
#include "cpu.h"
#include "rt.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define WINDOW (16u << 20)            /* guest addresses used: below 16 MB */
static uint8_t gmap[WINDOW >> 12], gprot[WINDOW >> 12];
static char tmpdir[256];

uint32_t rt_hps = 4096, rt_gps = 8192;
uint32_t rt_lockmap[1u << 21];      /* cpu.h: the lock bitmap the guest-memory stores consult on arm64 */
unsigned rt_trace;
void rt_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (getenv("TEST_VERBOSE")) { vfprintf(stderr, fmt, ap); fputc('\n', stderr); }
    va_end(ap);
}
const char *rt_run_path(const char *rel, const char *fallback, char *buf, size_t n)
{
    (void)fallback;
    snprintf(buf, n, "%s/%s", tmpdir, rel);
    return buf;
}
void rt_mark(uint32_t a, uint32_t len, int v)
{
    for (uint32_t p = a >> 12; p < (a + len + 4095) >> 12 && p < (WINDOW >> 12); p++) {
        gmap[p] = (uint8_t)v;
        gprot[p] = v ? PROT_READ | PROT_WRITE : 0;
    }
}
int rt_is_mapped(uint32_t a, uint32_t len)
{
    for (uint32_t p = a >> 12; p < (a + len + 4095) >> 12 && p < (WINDOW >> 12); p++)
        if (gmap[p]) return 1;
    return 0;
}
int rt_prot_of(uint32_t a) { return gprot[a >> 12]; }
int rt_protect(uint32_t a, uint32_t len, int prot)
{
    uint32_t m = rt_hps - 1, lo = a & ~m, hi = (a + len + m) & ~m;       /* (whole host pages) */
    for (uint32_t p = a >> 12; p < (a + len + 4095) >> 12 && p < (WINDOW >> 12); p++) gprot[p] = (uint8_t)prot;
    return mprotect(G2H(lo), hi - lo, prot & (PROT_READ | PROT_WRITE));
}
void rt_force_writable(uint32_t ga) { mprotect(G2H(ga & ~(rt_hps - 1)), rt_hps, PROT_READ | PROT_WRITE); }
int rt_unmap(uint32_t a, uint32_t len)
{
    uint32_t m = rt_hps - 1, lo = (a + m) & ~m, hi = (a + len) & ~m;   /* (whole host pages) */
    rt_mark(a, len, 0);
    if (lo >= hi) return 0;
    return mmap(G2H(lo), hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED ? -1 : 0;
}
uint32_t rt_find_free(uint32_t len, uint32_t below, uint32_t align)
{
    (void)len; (void)below; (void)align;
    return 0;
}

/* shmsys operations, as Solaris numbers them */
static long shmget_(uint32_t size) { return rt_shmsys(3, 0, size, 01600); }
static long shmat_(long id, uint32_t addr) { return rt_shmsys(0, (uint32_t)id, addr, 0); }
static long shmdt_(uint32_t addr) { return rt_shmsys(2, addr, 0, 0); }
static long rmid_(long id) { return rt_shmsys(1, (uint32_t)id, 10, 0); }

static void fill(uint32_t a, uint32_t len, uint8_t seed)
{
    for (uint32_t k = 0; k < len; k++) G2H(a)[k] = (uint8_t)(seed + k * 7);
}
static int same(uint32_t a, uint32_t len, uint8_t seed)
{
    for (uint32_t k = 0; k < len; k++) if (G2H(a)[k] != (uint8_t)(seed + k * 7)) return 0;
    return 1;
}
static int zero(uint32_t a, uint32_t len)
{
    for (uint32_t k = 0; k < len; k++) if (G2H(a)[k]) return 0;
    return 1;
}

TEST(pcr_data_segment_survives_the_next_segment)
{
    /* PCR's own addresses; where the host's pages are larger than the guest's (16K on
     * macOS arm64) the data segment starts on a host page, as the loader would have it */
    const uint32_t big = rt_hps > 0x2000, pg = big ? rt_hps : 0x2000;
    const uint32_t data = big ? 0xb28000 : 0xb2a000, tmp = 0xd08000, dlen = tmp - data, heap = 0x80000;
    /* the data segment, as the program has it */
    REQUIRE(mmap(G2H(data), dlen, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED);
    rt_mark(data, dlen, 1);
    fill(data, dlen, 3);
    /* a segment of its size, attached after the program's memory, filled with the data */
    long id1 = shmget_(dlen);
    REQUIRE(id1 > 0);
    CHECK_EQ(shmat_(id1, tmp), (long)tmp);
    memcpy(G2H(tmp), G2H(data), dlen);
    /* attached over the data; the temporary attachment goes, and so does the id */
    rt_unmap(data, dlen);
    CHECK_EQ(shmat_(id1, data), (long)data);
    CHECK(same(data, dlen, 3));
    rt_protect(data + pg, pg, PROT_READ);                 /* (a page the guest protected) */
    CHECK_EQ(shmdt_(tmp), 0);
    CHECK_EQ(rmid_(id1), 0);
    CHECK(same(data, dlen, 3));
    CHECK_EQ(rt_prot_of(data + pg), PROT_READ);
    CHECK_EQ(rt_prot_of(data), PROT_READ | PROT_WRITE);
    /* the heap's first segment, at the address the temporary attachment had */
    long id2 = shmget_(heap);
    REQUIRE(id2 > 0);
    CHECK_EQ(shmat_(id2, tmp), (long)tmp);
    CHECK(zero(tmp, heap));
    CHECK(same(data, dlen, 3));
    /* each is its own memory */
    memset(G2H(tmp), 0x5a, heap);
    CHECK(same(data, dlen, 3));
    rt_protect(data + pg, pg, PROT_READ | PROT_WRITE);
    fill(data, dlen, 9);
    CHECK_EQ(G2H(tmp)[0], 0x5a);
    CHECK_EQ(G2H(tmp)[heap - 1], 0x5a);
}

TEST(one_segment_attached_twice_is_one_memory)
{
    const uint32_t a = 0x400000, b = 0x600000, len = 0x20000;
    long id = shmget_(len);
    REQUIRE(id > 0);
    CHECK_EQ(shmat_(id, a), (long)a);
    CHECK_EQ(shmat_(id, b), (long)b);
    fill(a, len, 1);
    CHECK(same(b, len, 1));
    fill(b, len, 2);
    CHECK(same(a, len, 2));
    CHECK_EQ(shmdt_(b), 0);
    CHECK_EQ(shmdt_(a), 0);
    CHECK_EQ(rmid_(id), 0);
}

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE MAP_FIXED
#endif

int main(void)
{
    const char *t = getenv("TMPDIR");
    snprintf(tmpdir, sizeof tmpdir, "%s/gvxshm.XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(tmpdir)) { perror("mkdtemp"); return 2; }
    char d[300];
    snprintf(d, sizeof d, "%s/shm", tmpdir);
    if (mkdir(d, 0700) < 0) { perror(d); return 2; }
    unsetenv("GVX_SHM_ARENA");
    long ps = sysconf(_SC_PAGESIZE);
    rt_hps = ps > 4096 ? (uint32_t)ps : 4096;
    /* the guest window: only what the tests use */
    if (mmap(G2H(0), WINDOW, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == MAP_FAILED) {
        perror("guest window");
        return 2;
    }
    RUN(pcr_data_segment_survives_the_next_segment);
    RUN(one_segment_attached_twice_is_one_memory);
    int r = harness_done();
    if (!getenv("TEST_KEEP")) {
        char cmd[400];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", tmpdir);
        if (system(cmd) != 0) fprintf(stderr, "could not remove %s\n", tmpdir);
    }
    return r;
}
