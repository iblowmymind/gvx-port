/* probe.h - is the program on a TCP port a NetHub?
 *
 * The NetHub protocol has no handshake, so this is a guess from what the peer does with an
 * empty frame (a length of 0, which a hub skips): a hub keeps the connection and either says
 * nothing or sends frames (a length of 1 to 1514 first); a program that closes the
 * connection, or sends anything else first (a banner, an error text: two printable
 * characters are a length above 1514), is not a hub.
 *
 * nethub_probe(host, port, ms): 1 a hub (or a peer that keeps quiet for ms), 0 not a hub,
 * -1 nothing to connect to. */
#ifndef GVX_NETHUB_PROBE_H
#define GVX_NETHUB_PROBE_H

#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static inline int nethub_probe(const char *host, int port, int ms)
{
    char ps[16];
    snprintf(ps, sizeof ps, "%d", port);
    struct addrinfo hints, *ai = NULL, *a;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, ps, &hints, &ai) != 0) return -1;
    int fd = -1;
    for (a = ai; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(ai);
    if (fd < 0) return -1;
    static const unsigned char empty[2] = {0, 0};
#ifdef MSG_NOSIGNAL
    int hub = send(fd, empty, sizeof empty, MSG_NOSIGNAL) == (ssize_t)sizeof empty;
#else
    int hub = send(fd, empty, sizeof empty, 0) == (ssize_t)sizeof empty;
#endif
    struct pollfd p = {fd, POLLIN, 0};
    if (hub && poll(&p, 1, ms) == 1) {
        unsigned char h[2];
        ssize_t n = 0;
        if (p.revents & POLLIN) {
            /* wait (briefly) for both bytes of a length */
            for (int i = 0; i < 20; i++) {
                n = recv(fd, h, sizeof h, MSG_PEEK);
                if (n != 1) break;
                usleep(10000);
            }
        }
        unsigned len = n == 2 ? (unsigned)(h[0] << 8 | h[1]) : 0;
        hub = n == 2 && len >= 1 && len <= 1514;
    }
    close(fd);
    return hub;
}

#endif
