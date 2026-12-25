// SPDX-License-Identifier: AGPL-3.0-or-later
/* The radio's side against a module played by this program on 127.0.0.1, which does as ExpressLRS's wifiJoystick.cpp
 * and devWIFI.cpp do. */
#include <assert.h>

#include "../src/elrs.c"

static int free_port(int type) {
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t n = sizeof a;
    const int fd = socket(AF_INET, type, 0);
    assert(fd >= 0 && !bind(fd, (struct sockaddr *)&a, n) && !getsockname(fd, (struct sockaddr *)&a, &n));
    close(fd);
    return ntohs(a.sin_port);
}

static void send_to(int fd, int port, const void *b, size_t n) {
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    assert(sendto(fd, b, n, 0, (struct sockaddr *)&a, sizeof a) == (ssize_t)n);
}

static void answer(int listener, const char *want, const char *status) {
    char b[512] = "";
    assert(ready(listener, POLLIN, now_ms() + 3000));
    const int c = accept(listener, NULL, NULL);
    assert(c >= 0);
    size_t n = 0;
    while (!strstr(b, "\r\n\r\n")) {
        const ssize_t k = recv(c, b + n, sizeof b - 1 - n, 0);
        assert(k > 0);
        n += (size_t)k;
        b[n] = 0;
    }
    assert(!strncmp(b, want, strlen(want)));
    char r[128];
    const int k = snprintf(r, sizeof r, "HTTP/1.1 %s\r\nContent-Length: 2\r\n\r\nok", status);
    assert(send(c, r, (size_t)k, 0) == k);
    close(c);
}

static elrs_state_t until(elrs_t *e, elrs_link_t link) {
    elrs_state_t s = elrs_get(e);
    for (int i = 0; i < 300 && s.link != link; i++) { usleep(10000); s = elrs_get(e); }
    assert(s.link == link);
    return s;
}

#define BEGIN "POST /udpcontrol?action=joystick_begin&interval=4000&channels=8 HTTP/1.1\r\n"
#define END "POST /udpcontrol?action=joystick_end HTTP/1.1\r\n"

static void *stop(void *e) { elrs_stop(e); return NULL; }

int main(void) {
    uint16_t ch[ELRS_CHANNELS];
    char name[ELRS_NAME];
    static const uint8_t frame[] = { 1, 8, 0, 0, 0xff, 0x7f, 0xff, 0x3f, 1, 2, 0xff, 0xff, 0, 0, 0, 0, 0, 0 };
    assert(elrs_frame(frame, sizeof frame, ch) == 8 && ch[0] == 0 && ch[1] == 0x7fff && ch[2] == 0x3fff && ch[3] == 0x201 && ch[4] == 0x7fff);
    assert(!elrs_frame(frame, sizeof frame - 1, ch) && !elrs_frame(frame, 1, ch) && !elrs_frame((const uint8_t *)"\1\21", 36, ch));
    static const uint8_t hello[] = { 'E', 'L', 'R', 'S', 1, 0xf8, 0x2a, 5, 'N', 'o', 'm', 'a', 7 };
    assert(elrs_announcement(hello, sizeof hello, name) && !strcmp(name, "Noma?"));
    assert(!elrs_announcement(hello, sizeof hello - 1, name) && !elrs_announcement(hello, 7, name));

    const int udp = free_port(SOCK_DGRAM), http = free_port(SOCK_STREAM), yes = 1;
    const int from = socket(AF_INET, SOCK_DGRAM, 0), listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)http), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    assert(!bind(listener, (struct sockaddr *)&a, sizeof a) && !listen(listener, 4));
    elrs_cfg_t cfg = { .udp_port = udp, .http_port = http, .interval_us = 4000, .channels = 8, .begin_ms = 200, .lost_ms = 200,
                       .forget_ms = 1000, .http_ms = 500 };

    /* found, asked, refused, asked again, linked */
    elrs_t *e = elrs_start(&cfg);
    assert(e && elrs_get(e).link == ELRS_SEARCHING);
    send_to(from, udp, "rubbish", 7);
    send_to(from, udp, hello, sizeof hello);
    answer(listener, BEGIN, "503 Busy");
    answer(listener, BEGIN, "200 OK");
    send_to(from, udp, frame, sizeof frame);
    elrs_state_t s = until(e, ELRS_LINKED);
    assert(s.channels == 8 && s.ch[1] == 0x7fff && !strcmp(s.name, "Noma?") && !strcmp(s.address, "127.0.0.1"));
    /* silence: lost, asked again, and in the end forgotten */
    until(e, ELRS_ASKING);
    answer(listener, BEGIN, "200 OK");
    until(e, ELRS_SEARCHING);
    /* a module that still sends from an earlier run needs no asking; it is told to end */
    close(listener);
    const int again = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(again, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    assert(!bind(again, (struct sockaddr *)&a, sizeof a) && !listen(again, 4));
    send_to(from, udp, frame, sizeof frame);
    until(e, ELRS_LINKED);
    pthread_t t;
    assert(!pthread_create(&t, NULL, stop, e));
    answer(again, END, "200 OK");
    pthread_join(t, NULL);

    /* with an address: asked at once, and others are not listened to */
    snprintf(cfg.address, sizeof cfg.address, "127.0.0.1");
    e = elrs_start(&cfg);
    answer(again, BEGIN, "200 OK");
    send_to(from, udp, frame, sizeof frame);
    until(e, ELRS_LINKED);
    assert(!pthread_create(&t, NULL, stop, e));
    answer(again, END, "200 OK");
    pthread_join(t, NULL);
    snprintf(cfg.address, sizeof cfg.address, "127.0.0.9");
    cfg.http_ms = 50;
    e = elrs_start(&cfg);
    send_to(from, udp, frame, sizeof frame);
    usleep(200000);
    assert(elrs_get(e).link == ELRS_ASKING && !elrs_get(e).frames);
    elrs_stop(e);
    close(from);
    close(again);
    return 0;
}
