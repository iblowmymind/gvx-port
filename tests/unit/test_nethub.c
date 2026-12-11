/* test_nethub.c - the hub (nethub/nethub.c): framing, fan-out without echo, frames of length
 * 0 and above 1514 discarded without losing the client, split frames, clients leaving; and
 * xnskernel's side (xnskernel/nethub_frame.h): frames above max_frame are not sent; and
 * gvxctl's guess whether a taken port has a hub (nethub/probe.h). */
#include "harness.h"
#include "../../xnskernel/nethub_frame.h"
#include "../../nethub/probe.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/wait.h>

#ifndef NETHUB_BIN
#error NETHUB_BIN: the path of nethub
#endif

static pid_t hub;
static int port;

static void start_hub(void)
{
    int p[2];
    if (pipe(p) < 0) { perror("pipe"); exit(2); }
    hub = fork();
    if (hub == 0) {
        close(p[0]);
        char fd[16];
        snprintf(fd, sizeof fd, "%d", p[1]);
        if (!getenv("TEST_VERBOSE")) { int n = open("/dev/null", O_WRONLY); if (n >= 0) dup2(n, 2); }
        execl(NETHUB_BIN, "nethub", "-l", "127.0.0.1", "-p", "0", "-r", fd, (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    char b[16] = "";
    ssize_t r = read(p[0], b, sizeof b - 1);
    close(p[0]);
    port = r > 0 ? atoi(b) : 0;
    if (!port) { fprintf(stderr, "nethub did not start\n"); exit(2); }
}

static int client(void)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) { perror("connect"); exit(2); }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    usleep(50000);      /* (the hub has taken it in) */
    return fd;
}

static void put(int fd, const void *b, size_t n)
{
    const uint8_t *p = b;
    while (n) { ssize_t w = write(fd, p, n); if (w <= 0) { perror("write"); exit(2); } p += w; n -= (size_t)w; }
}

/* a frame of n bytes, byte i = (seed + i) */
static void send_frame(int fd, size_t n, int seed)
{
    static uint8_t b[2 + 70000];
    b[0] = (uint8_t)(n >> 8); b[1] = (uint8_t)n;
    for (size_t i = 0; i < n; i++) b[2 + i] = (uint8_t)(seed + (int)i);
    put(fd, b, 2 + n);
}

/* the next frame from fd within ms: its length (-1: none); checks its bytes against seed */
static int recv_frame(int fd, int ms, int seed, int *ok)
{
    uint8_t h[2], b[2000];
    struct pollfd p = {fd, POLLIN, 0};
    if (poll(&p, 1, ms) != 1) return -1;
    size_t got = 0;
    while (got < 2) { ssize_t r = read(fd, h + got, 2 - got); if (r <= 0) return -1; got += (size_t)r; }
    size_t n = (size_t)(h[0] << 8 | h[1]);
    if (n > sizeof b) return -2;
    got = 0;
    while (got < n) { ssize_t r = read(fd, b + got, n - got); if (r <= 0) return -1; got += (size_t)r; }
    *ok = 1;
    for (size_t i = 0; i < n; i++) if (b[i] != (uint8_t)(seed + (int)i)) *ok = 0;
    return (int)n;
}

TEST(fan_out_without_echo)
{
    int a = client(), b = client(), c = client(), ok = 0;
    send_frame(a, 60, 1);
    CHECK_EQ(recv_frame(b, 2000, 1, &ok), 60); CHECK(ok);
    CHECK_EQ(recv_frame(c, 2000, 1, &ok), 60); CHECK(ok);
    CHECK_EQ(recv_frame(a, 300, 1, &ok), -1);           /* no echo */
    send_frame(c, 1514, 7);                              /* the largest */
    CHECK_EQ(recv_frame(a, 2000, 7, &ok), 1514); CHECK(ok);
    CHECK_EQ(recv_frame(b, 2000, 7, &ok), 1514); CHECK(ok);
    CHECK_EQ(recv_frame(c, 300, 7, &ok), -1);
    close(a); close(b); close(c);
}

TEST(bad_lengths_discarded)
{
    int a = client(), b = client(), ok = 0;
    send_frame(a, 0, 0);
    send_frame(a, 1515, 3);
    send_frame(a, 65535, 4);
    send_frame(a, 100, 5);                               /* the client is still connected */
    CHECK_EQ(recv_frame(b, 2000, 5, &ok), 100); CHECK(ok);
    CHECK_EQ(recv_frame(b, 300, 0, &ok), -1);
    close(a); close(b);
}

TEST(split_frames_and_leaving)
{
    int a = client(), b = client(), c = client(), ok = 0;
    uint8_t f[2 + 200];
    f[0] = 0; f[1] = 200;
    for (int i = 0; i < 200; i++) f[2 + i] = (uint8_t)(9 + i);
    put(a, f, 1);                                        /* the length byte by byte, then the rest */
    usleep(50000);
    put(a, f + 1, 50);
    usleep(50000);
    put(a, f + 51, sizeof f - 51);
    CHECK_EQ(recv_frame(b, 2000, 9, &ok), 200); CHECK(ok);
    CHECK_EQ(recv_frame(c, 2000, 9, &ok), 200); CHECK(ok);
    close(c);                                            /* one leaves */
    usleep(50000);
    send_frame(b, 64, 2);
    CHECK_EQ(recv_frame(a, 2000, 2, &ok), 64); CHECK(ok);
    /* two frames in one write */
    uint8_t two[2 + 61 + 2 + 62];
    two[0] = 0; two[1] = 61; memset(two + 2, 0, 61);
    two[63] = 0; two[64] = 62; memset(two + 65, 0, 62);
    for (int i = 0; i < 61; i++) two[2 + i] = (uint8_t)(1 + i);
    for (int i = 0; i < 62; i++) two[65 + i] = (uint8_t)(1 + i);
    put(a, two, sizeof two);
    CHECK_EQ(recv_frame(b, 2000, 1, &ok), 61); CHECK(ok);
    CHECK_EQ(recv_frame(b, 2000, 1, &ok), 62); CHECK(ok);
    close(a); close(b);
}

TEST(port_taken)
{
    /* a second hub on the same port: exit status 3 (gvxctl then runs as a client only) */
    pid_t p = fork();
    if (p == 0) {
        int n = open("/dev/null", O_WRONLY); if (n >= 0) dup2(n, 2);
        char ps[16];
        snprintf(ps, sizeof ps, "%d", port);
        execl(NETHUB_BIN, "nethub", "-l", "127.0.0.1", "-p", ps, (char *)NULL);
        _exit(127);
    }
    int st;
    waitpid(p, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 3);
}

/* a listener on a free port that, for each of n connections, does what: 'b' sends a banner,
   'c' closes, 'q' keeps quiet (reads and holds the connection until the peer closes) */
static pid_t not_a_hub(char what, int n, int *lport)
{
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa = {.sin_family = AF_INET};
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t sl = sizeof sa;
    if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, 4) < 0 ||
        getsockname(s, (struct sockaddr *)&sa, &sl) < 0) { perror("listener"); exit(2); }
    *lport = ntohs(sa.sin_port);
    pid_t p = fork();
    if (p == 0) {
        for (int i = 0; i < n; i++) {
            int c = accept(s, NULL, NULL);
            if (c < 0) _exit(1);
            if (what == 'b') { static const char b[] = "SSH-2.0-Test\r\n"; (void)!write(c, b, sizeof b - 1); }
            if (what == 'q') { char x[64]; while (read(c, x, sizeof x) > 0) { } }
            if (what == 'b') usleep(300000);
            close(c);
        }
        _exit(0);
    }
    close(s);
    return p;
}

TEST(probe)
{
    /* the hub, also while another client sends it frames */
    CHECK_EQ(nethub_probe("127.0.0.1", port, 300), 1);
    int a = client();
    send_frame(a, 100, 3);
    CHECK_EQ(nethub_probe("localhost", port, 300), 1);
    close(a);
    /* a program with a banner, one that closes, one that keeps quiet (taken for a hub:
       there is no telling it apart) */
    int lp, st;
    pid_t p = not_a_hub('b', 1, &lp);
    CHECK_EQ(nethub_probe("127.0.0.1", lp, 1000), 0);
    waitpid(p, &st, 0);
    p = not_a_hub('c', 1, &lp);
    CHECK_EQ(nethub_probe("127.0.0.1", lp, 1000), 0);
    waitpid(p, &st, 0);
    p = not_a_hub('q', 1, &lp);
    CHECK_EQ(nethub_probe("127.0.0.1", lp, 200), 1);
    waitpid(p, &st, 0);
    /* nothing there (the listener has gone) */
    CHECK_EQ(nethub_probe("127.0.0.1", lp, 200), -1);
}

TEST(client_framing)
{
    /* xnskernel: max_frame 1024 (the default) drops a 1025-byte frame; the bundled hub
       forwards up to 1514 bytes when max_frame says so */
    static uint8_t f[1600], out[2 + 1514];
    for (int i = 0; i < 1600; i++) f[i] = (uint8_t)i;
    CHECK_EQ(nethub_encode(out, f, 1024, 1024), 2 + 1024);
    CHECK(out[0] == 4 && out[1] == 0 && !memcmp(out + 2, f, 1024));
    CHECK_EQ(nethub_encode(out, f, 1025, 1024), 0);
    CHECK_EQ(nethub_encode(out, f, 1514, 1514), 2 + 1514);
    CHECK_EQ(nethub_encode(out, f, 1515, 1514), 0);
    /* padded to the Ethernet minimum */
    memset(out, 0xee, sizeof out);
    CHECK_EQ(nethub_encode(out, f, 42, 1024), 2 + 60);
    CHECK(out[0] == 0 && out[1] == 60 && out[2 + 41] == 41 && out[2 + 42] == 0 && out[2 + 59] == 0);
    /* a 1514-byte frame from such a client goes through the hub whole */
    int a = client(), b = client(), ok = 0;
    for (int i = 0; i < 1514; i++) f[i] = (uint8_t)(11 + i);
    size_t n = nethub_encode(out, f, 1514, 1514);
    put(a, out, n);
    CHECK_EQ(recv_frame(b, 2000, 11, &ok), 1514); CHECK(ok);
    close(a); close(b);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    start_hub();
    RUN(fan_out_without_echo);
    RUN(bad_lengths_discarded);
    RUN(split_frames_and_leaving);
    RUN(port_taken);
    RUN(probe);
    RUN(client_framing);
    kill(hub, SIGTERM);
    int st;
    waitpid(hub, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
    return harness_done();
}
