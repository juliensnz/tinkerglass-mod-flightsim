// SPDX-License-Identifier: AGPL-3.0-or-later
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "elrs.h"

#define POLL_MS 50
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

struct elrs {
    elrs_cfg_t cfg;
    int udp;
    pthread_t thread;
    atomic_int stop;
    pthread_mutex_t mu;
    elrs_state_t st;
    /* the thread's own */
    struct in_addr peer;        /* 0: none known */
    long long heard, asked;     /* the last frame; the last ask, 0: ask now */
    int refused;                /* asks in a row that failed */
};

static long long now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

__attribute__((format(printf, 3, 4))) static void say(elrs_t *e, char level, const char *fmt, ...) {
    char line[200];
    va_list ap;
    if (!e->cfg.log) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    e->cfg.log(level, line);
}

int elrs_frame(const uint8_t *b, size_t n, uint16_t ch[ELRS_CHANNELS]) {
    if (n < 2 || b[0] != 1 || b[1] < 1 || b[1] > ELRS_CHANNELS || n != 2 + 2 * (size_t)b[1]) return 0;
    for (int i = 0; i < b[1]; i++) {
        const uint16_t v = (uint16_t)(b[2 + 2 * i] | b[3 + 2 * i] << 8);
        ch[i] = v > 0x7fff ? 0x7fff : v;
    }
    return b[1];
}

int elrs_announcement(const uint8_t *b, size_t n, char name[ELRS_NAME]) {
    if (n < 8 || memcmp(b, "ELRS", 4) || b[4] != 1 || n < 8 + (size_t)b[7]) return 0;
    size_t k = 0;
    for (; k < b[7] && k < ELRS_NAME - 1; k++) name[k] = b[8 + k] >= 0x20 && b[8 + k] < 0x7f ? (char)b[8 + k] : '?';
    name[k] = 0;
    return 1;
}

static int ready(int fd, short what, long long until) {
    struct pollfd p = { fd, what, 0 };
    for (;;) {
        const long long left = until - now_ms();
        const int r = poll(&p, 1, left > 0 ? (int)left : 0);
        if (r > 0) return 1;
        if (!r) { errno = ETIMEDOUT; return 0; }
        if (errno != EINTR) return 0;
    }
}

/* POST /udpcontrol?<query>: 0 when the module says 200, else -1 and why in err */
static int ask(elrs_t *e, const char *query, char *err, size_t errn) {
    char at[16], buf[256];
    inet_ntop(AF_INET, &e->peer, at, sizeof at);
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { snprintf(err, errn, "%s", strerror(errno)); return -1; }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons((uint16_t)e->cfg.http_port), .sin_addr = e->peer };
    int bad = 0;
    socklen_t bl = sizeof bad;
    size_t got = 0;
    long long until = now_ms() + e->cfg.http_ms;
    if (connect(fd, (struct sockaddr *)&to, sizeof to) < 0 && errno != EINPROGRESS) goto fail;
    if (!ready(fd, POLLOUT, until)) goto fail;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &bad, &bl) < 0) goto fail;
    if (bad) { errno = bad; goto fail; }
    const int n = snprintf(buf, sizeof buf, "POST /udpcontrol?%s HTTP/1.1\r\nHost: %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", query, at);
    if (send(fd, buf, (size_t)n, MSG_NOSIGNAL) != n) goto fail;
    until = now_ms() + e->cfg.http_ms;
    while (got < 12) {                                  /* "HTTP/1.1 200" */
        if (!ready(fd, POLLIN, until)) goto fail;
        const ssize_t k = recv(fd, buf + got, sizeof buf - 1 - got, 0);
        if (k < 0) { if (errno == EAGAIN || errno == EINTR) continue; goto fail; }
        if (!k) break;
        got += (size_t)k;
    }
    close(fd);
    buf[got] = 0;
    if (got >= 12 && !strncmp(buf, "HTTP/1.", 7) && !strncmp(buf + 8, " 200", 4)) return 0;
    snprintf(err, errn, "it answered %.12s", got ? buf : "nothing");
    return -1;
fail:
    snprintf(err, errn, "%s", strerror(errno));
    close(fd);
    return -1;
}

static void set_link(elrs_t *e, elrs_link_t link) {
    char at[16] = "";
    if (e->peer.s_addr) inet_ntop(AF_INET, &e->peer, at, sizeof at);
    pthread_mutex_lock(&e->mu);
    e->st.link = link;
    memcpy(e->st.address, at, sizeof at);
    pthread_mutex_unlock(&e->mu);
}

static void take(elrs_t *e, const uint8_t *b, size_t n, struct in_addr from) {
    uint16_t ch[ELRS_CHANNELS];
    char name[ELRS_NAME];
    const long long now = now_ms();
    const int linked = e->st.link == ELRS_LINKED;       /* only this thread writes it */
    const int count = elrs_frame(b, n, ch);
    if (linked && from.s_addr != e->peer.s_addr) return;
    if (count) {
        /* also from a module nobody asked in this run: it still sends to a sim that ended without a word, and
         * announces itself no more */
        if (e->cfg.address[0] && from.s_addr != e->peer.s_addr) return;
        e->peer = from;
        e->heard = now;
        e->refused = 0;
        pthread_mutex_lock(&e->mu);
        memcpy(e->st.ch, ch, sizeof ch);
        e->st.channels = count;
        e->st.frames++;
        pthread_mutex_unlock(&e->mu);
        if (!linked) {
            set_link(e, ELRS_LINKED);
            say(e, 'I', "channels from %s", e->st.address);
        }
    } else if (elrs_announcement(b, n, name)) {
        if (linked || (e->cfg.address[0] && from.s_addr != e->peer.s_addr)) return;
        const int news = e->peer.s_addr != from.s_addr;
        e->peer = from;
        e->heard = now;
        pthread_mutex_lock(&e->mu);
        memcpy(e->st.name, name, sizeof name);
        pthread_mutex_unlock(&e->mu);
        set_link(e, ELRS_ASKING);
        if (news) { e->asked = 0; say(e, 'I', "found %s at %s", name, e->st.address); }
    }
}

static void *run(void *arg) {
    elrs_t *e = arg;
    char query[80], why[96];
    while (!atomic_load(&e->stop)) {
        struct pollfd p = { e->udp, POLLIN, 0 };
        if (poll(&p, 1, POLL_MS) > 0) {
            uint8_t b[300];
            struct sockaddr_in from;
            for (;;) {
                socklen_t fl = sizeof from;
                const ssize_t n = recvfrom(e->udp, b, sizeof b, 0, (struct sockaddr *)&from, &fl);
                if (n < 0) break;
                take(e, b, (size_t)n, from.sin_addr);
            }
        }
        const long long now = now_ms();
        if (e->st.link == ELRS_LINKED) {
            if (now - e->heard < e->cfg.lost_ms) continue;
            say(e, 'W', "no channels for %d ms", e->cfg.lost_ms);
            e->asked = 0;
            set_link(e, ELRS_ASKING);
        }
        if (!e->peer.s_addr) continue;
        if (!e->cfg.address[0] && now - e->heard > e->cfg.forget_ms) {
            say(e, 'W', "%s is gone, searching again", e->st.address);
            e->peer.s_addr = 0;
            set_link(e, ELRS_SEARCHING);
            continue;
        }
        if (e->asked && now - e->asked < e->cfg.begin_ms) continue;
        snprintf(query, sizeof query, "action=joystick_begin&interval=%d&channels=%d", e->cfg.interval_us, e->cfg.channels);
        if (ask(e, query, why, sizeof why)) {
            if (!e->refused++) say(e, 'W', "%s does not begin: %s", e->st.address, why);
        } else if (!e->asked) say(e, 'I', "%s begins", e->st.address);
        e->asked = now_ms();
    }
    if (e->peer.s_addr && (e->st.link == ELRS_LINKED || (e->asked && !e->refused)) &&
        ask(e, "action=joystick_end", why, sizeof why))
        say(e, 'W', "%s does not end: %s", e->st.address, why);
    return NULL;
}

elrs_t *elrs_start(const elrs_cfg_t *cfg) {
    elrs_t *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->cfg = *cfg;
    pthread_mutex_init(&e->mu, NULL);
    if (cfg->address[0] && inet_pton(AF_INET, cfg->address, &e->peer) != 1) {
        say(e, 'W', "\"%s\" is no address: listening for the module instead", cfg->address);
        e->cfg.address[0] = 0;
        e->peer.s_addr = 0;
    }
    set_link(e, e->peer.s_addr ? ELRS_ASKING : ELRS_SEARCHING);
    e->udp = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in any = { .sin_family = AF_INET, .sin_port = htons((uint16_t)cfg->udp_port), .sin_addr.s_addr = htonl(INADDR_ANY) };
    const int yes = 1;
    if (e->udp >= 0) {
        fcntl(e->udp, F_SETFD, FD_CLOEXEC);
        fcntl(e->udp, F_SETFL, O_NONBLOCK);
        setsockopt(e->udp, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    }
    if (e->udp < 0 || bind(e->udp, (struct sockaddr *)&any, sizeof any) < 0) {
        say(e, 'E', "UDP port %d: %s", cfg->udp_port, strerror(errno));
        set_link(e, ELRS_FAILED);
    } else if (!pthread_create(&e->thread, NULL, run, e)) return e;
    else set_link(e, ELRS_FAILED);
    if (e->udp >= 0) close(e->udp);
    e->udp = -1;
    return e;
}

elrs_state_t elrs_get(elrs_t *e) {
    pthread_mutex_lock(&e->mu);
    const elrs_state_t s = e->st;
    pthread_mutex_unlock(&e->mu);
    return s;
}

void elrs_stop(elrs_t *e) {
    if (!e) return;
    if (e->udp >= 0) {
        atomic_store(&e->stop, 1);
        pthread_join(e->thread, NULL);
        close(e->udp);
    }
    pthread_mutex_destroy(&e->mu);
    free(e);
}
