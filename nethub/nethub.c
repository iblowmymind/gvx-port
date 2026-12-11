/*
 * nethub - a virtual Ethernet segment over TCP for the XNS hosts of several installs (and
 * of other emulators that speak the same protocol).
 *
 *   nethub [-l ADDRESS] [-p PORT] [-r FD]
 *
 * The protocol is the one of the dodo project's NetHub (github.com/devhawala/dodo,
 * BSD-3-Clause), reimplemented here: a client connects over TCP and sends frames, each a
 * 2-byte big-endian length followed by that many bytes of a raw Ethernet frame; the hub
 * forwards every frame to every other client, never back to its sender.  There is no
 * handshake.  Frames of 1 to 1514 bytes are forwarded; a frame of length 0 or above 1514 is
 * read and discarded, and its sender stays connected.  A client that cannot keep up loses
 * frames (its queue is bounded), as on a real segment; it is not disconnected for that.
 *
 * -l ADDRESS  the address to listen on (default 127.0.0.1)
 * -p PORT     the port (default 3333; 0: any free one)
 * -r FD       when listening, write "PORT\n" to descriptor FD and close it (gvxctl waits for
 *             that line); a port that is taken makes nethub exit with status 3
 *
 * One process, one poll() loop; it ends on SIGTERM, SIGINT or SIGHUP.
 */
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

#define MAX_FRAME 1514
#define MAX_CLIENTS 64
#define QUEUE (64 * 1024)           /* bytes waiting to be sent to one client */

struct client {
    int fd;
    char name[64];
    uint8_t in[2 + 65535];          /* the frame being read */
    size_t have;
    uint8_t *out;                   /* frames waiting to be sent */
    size_t out_len;
    unsigned long dropped;
};

static struct client cl[MAX_CLIENTS];
static volatile sig_atomic_t stop;

static void say(const char *fmt, ...)
{
    char t[32];
    time_t now = time(NULL);
    strftime(t, sizeof t, "%H:%M:%S", localtime(&now));
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%s nethub: ", t);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static void on_signal(int s) { (void)s; stop = 1; }

static void drop(struct client *c, const char *why)
{
    say("%s left (%s)", c->name, why);
    if (c->dropped) say("%s: %lu frames not delivered (queue full)", c->name, c->dropped);
    close(c->fd);
    free(c->out);
    memset(c, 0, sizeof *c);
    c->fd = -1;
}

/* send what is queued for c, as far as the socket takes it */
static void flush(struct client *c)
{
    while (c->out_len) {
        ssize_t w = send(c->fd, c->out, c->out_len, MSG_DONTWAIT
#ifdef MSG_NOSIGNAL
                         | MSG_NOSIGNAL
#endif
        );
        if (w > 0) {
            memmove(c->out, c->out + w, c->out_len - (size_t)w);
            c->out_len -= (size_t)w;
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
        drop(c, w < 0 ? strerror(errno) : "closed");
        return;
    }
}

/* a complete frame from client `from`: to every other client */
static void forward(int from, const uint8_t *f, size_t n)
{
    for (int i = 0; i < MAX_CLIENTS; i++) {
        struct client *c = &cl[i];
        if (i == from || c->fd < 0) continue;
        if (c->out_len + 2 + n > QUEUE) { c->dropped++; continue; }
        c->out[c->out_len++] = (uint8_t)(n >> 8);
        c->out[c->out_len++] = (uint8_t)n;
        memcpy(c->out + c->out_len, f, n);
        c->out_len += n;
        flush(c);
    }
}

/* what client i sent: whole frames are forwarded, the rest waits for more */
static void receive(int i)
{
    struct client *c = &cl[i];
    for (;;) {
        size_t want = c->have < 2 ? 2 : 2 + (size_t)(c->in[0] << 8 | c->in[1]);
        ssize_t r = recv(c->fd, c->in + c->have, want - c->have, MSG_DONTWAIT);
        if (r == 0) { drop(c, "closed"); return; }
        if (r < 0) {
            if (errno == EINTR) continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK) drop(c, strerror(errno));
            return;
        }
        c->have += (size_t)r;
        if (c->have < 2) continue;
        size_t len = (size_t)(c->in[0] << 8 | c->in[1]);
        if (c->have < 2 + len) continue;
        if (len == 0 || len > MAX_FRAME) say("%s: a frame of %zu bytes discarded", c->name, len);
        else forward(i, c->in + 2, len);
        c->have = 0;
        if (cl[i].fd < 0) return;
    }
}

static int listen_on(const char *addr, const char *port)
{
    struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM, .ai_flags = AI_PASSIVE}, *res, *ai;
    int gr = getaddrinfo(addr, port, &hints, &res);
    if (gr) { say("%s: %s", addr, gai_strerror(gr)); return -1; }
    int fd = -1, inuse = 0;
    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        if (bind(fd, ai->ai_addr, ai->ai_addrlen) == 0 && listen(fd, 16) == 0) break;
        if (errno == EADDRINUSE) inuse = 1;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        say("cannot listen on %s port %s: %s", addr, port, inuse ? "the port is taken" : strerror(errno));
        return inuse ? -2 : -1;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

static void accept_client(int lfd)
{
    struct sockaddr_storage sa;
    socklen_t sl = sizeof sa;
    int fd = accept(lfd, (struct sockaddr *)&sa, &sl);
    if (fd < 0) return;
    int i;
    for (i = 0; i < MAX_CLIENTS && cl[i].fd >= 0; i++) {}
    uint8_t *out = i < MAX_CLIENTS ? malloc(QUEUE) : NULL;
    if (!out) { say("a client refused: too many clients"); close(fd); return; }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    struct client *c = &cl[i];
    memset(c, 0, sizeof *c);
    c->fd = fd;
    c->out = out;
    char h[48] = "?", p[16] = "?";
    getnameinfo((struct sockaddr *)&sa, sl, h, sizeof h, p, sizeof p, NI_NUMERICHOST | NI_NUMERICSERV);
    snprintf(c->name, sizeof c->name, "%s:%s", h, p);
    say("%s joined", c->name);
}

int main(int argc, char **argv)
{
    const char *addr = "127.0.0.1", *port = "3333";
    int ready = -1, opt;
    while ((opt = getopt(argc, argv, "l:p:r:")) != -1) {
        if (opt == 'l') addr = optarg;
        else if (opt == 'p') port = optarg;
        else if (opt == 'r') ready = atoi(optarg);
        else { fprintf(stderr, "usage: nethub [-l ADDRESS] [-p PORT] [-r FD]\n"); return 2; }
    }
    for (int i = 0; i < MAX_CLIENTS; i++) cl[i].fd = -1;
    struct sigaction sa = {.sa_handler = on_signal};
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    int lfd = listen_on(addr, port);
    if (lfd < 0) return lfd == -2 ? 3 : 1;
    struct sockaddr_storage ss;
    socklen_t sl = sizeof ss;
    char ps[16] = "?";
    if (getsockname(lfd, (struct sockaddr *)&ss, &sl) == 0)
        getnameinfo((struct sockaddr *)&ss, sl, NULL, 0, ps, sizeof ps, NI_NUMERICSERV);
    say("listening on %s port %s", addr, ps);
    if (ready >= 0) {
        dprintf(ready, "%s\n", ps);
        close(ready);
    }
    struct pollfd pf[MAX_CLIENTS + 1];
    int idx[MAX_CLIENTS + 1];
    while (!stop) {
        int n = 0;
        pf[n] = (struct pollfd){lfd, POLLIN, 0}; idx[n++] = -1;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (cl[i].fd < 0) continue;
            pf[n] = (struct pollfd){cl[i].fd, (short)(POLLIN | (cl[i].out_len ? POLLOUT : 0)), 0};
            idx[n++] = i;
        }
        if (poll(pf, (nfds_t)n, -1) < 0) {
            if (errno == EINTR) continue;
            say("poll: %s", strerror(errno));
            return 1;
        }
        for (int k = 0; k < n; k++) {
            if (!pf[k].revents) continue;
            if (idx[k] < 0) { accept_client(lfd); continue; }
            struct client *c = &cl[idx[k]];
            if (c->fd != pf[k].fd) continue;            /* (dropped meanwhile) */
            if (pf[k].revents & POLLOUT) flush(c);
            if (c->fd >= 0 && pf[k].revents & (POLLIN | POLLHUP | POLLERR)) receive(idx[k]);
        }
    }
    say("stopped");
    for (int i = 0; i < MAX_CLIENTS; i++) if (cl[i].fd >= 0) { close(cl[i].fd); free(cl[i].out); }
    close(lfd);
    return 0;
}
