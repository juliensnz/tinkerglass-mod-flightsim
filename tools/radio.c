// SPDX-License-Identifier: AGPL-3.0-or-later
/* A radio's ExpressLRS module, played on the goggles themselves for so many seconds: it arms, takes off and turns
 * about, without looking where it flies. For tools/fps.sh --radio. */
#include <arpa/inet.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { HZ = 250 };

int main(int argc, char **argv) {
    const int secs = argc > 1 ? atoi(argv[1]) : 10, one = 1;
    struct sockaddr_in web = { .sin_family = AF_INET, .sin_port = htons(80), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) }, sim = web;
    sim.sin_port = htons(11000);
    const int door = socket(AF_INET, SOCK_STREAM, 0), udp = socket(AF_INET, SOCK_DGRAM, 0);
    setsockopt(door, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(door, (struct sockaddr *)&web, sizeof web) || listen(door, 4)) { perror("port 80"); return 1; }
    int sends = 0;
    float t = 0;
    for (int i = 0; i < secs * HZ; i++) {
        struct pollfd p = { door, POLLIN, 0 };
        if (poll(&p, 1, 0) > 0) {
            char ask[500];
            const char *ok = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
            const int c = accept(door, NULL, NULL);
            const ssize_t n = read(c, ask, sizeof ask - 1);
            if (n > 0) {
                ask[n] = 0;
                sends = !strstr(ask, "joystick_end");
                if (write(c, ok, strlen(ok)) < 0) perror("answer");
            }
            close(c);
        }
        if (!sends && i % (HZ / 2) == 0) {
            const unsigned char here[] = { 'E', 'L', 'R', 'S', 1, 11000 >> 8, 11000 & 255, 4, 't', 'e', 's', 't' };
            sendto(udp, here, sizeof here, 0, (struct sockaddr *)&sim, sizeof sim);
        }
        if (sends) {
            t += 1.0f / HZ;
            const int flies = t > 1.6f;
            const float throttle = t < 1 ? 0 : flies ? 0.24f : 0.42f;
            const float ch[8] = { flies ? 0.25f * sinf(2 * t) : 0, flies ? 0.2f * cosf(1.5f * t) : 0, 2 * throttle - 1, flies ? 0.3f : 0, t > 0.4f ? 1 : -1, -1, -1, -1 };
            unsigned char m[18] = { 1, 8 };
            for (int k = 0; k < 8; k++) { const int v = (int)((ch[k] + 1) * 16383.5f); m[2 + 2 * k] = (unsigned char)v; m[3 + 2 * k] = (unsigned char)(v >> 8); }
            sendto(udp, m, sizeof m, 0, (struct sockaddr *)&sim, sizeof sim);
        }
        nanosleep(&(struct timespec){ .tv_nsec = 1000000000 / HZ }, NULL);
    }
    return 0;
}
