// SPDX-License-Identifier: AGPL-3.0-or-later
/* The sticks from an ExpressLRS TX module in Wi-Fi mode: its "Wi-Fi joystick" (ExpressLRS's
 * src/lib/WIFI/wifiJoystick.h). The module says where it is by UDP broadcast, is asked over HTTP to begin, and then
 * sends the channels by UDP. */
#ifndef FS_ELRS_H
#define FS_ELRS_H
#include <stddef.h>
#include <stdint.h>

#define ELRS_CHANNELS 16
#define ELRS_NAME 40

typedef enum { ELRS_SEARCHING, ELRS_ASKING, ELRS_LINKED, ELRS_FAILED } elrs_link_t;

typedef struct {
    int udp_port, http_port, interval_us, channels, begin_ms, lost_ms, forget_ms, http_ms;
    char address[16];           /* of the module; empty: listen for its broadcast */
    void (*log)(char level, const char *line);
} elrs_cfg_t;

typedef struct {
    elrs_link_t link;           /* FAILED: the UDP port cannot be had */
    char name[ELRS_NAME], address[16];
    uint16_t ch[ELRS_CHANNELS]; /* 0..0x7fff, as they came */
    int channels;
    unsigned frames;            /* since the start */
} elrs_state_t;

typedef struct elrs elrs_t;
elrs_t *elrs_start(const elrs_cfg_t *cfg);
elrs_state_t elrs_get(elrs_t *e);
void elrs_stop(elrs_t *e);      /* asks the module to end too; takes up to two http_ms */

/* A channel frame: how many channels, 0 when it is none. An announcement: 1 and the module's name */
int elrs_frame(const uint8_t *b, size_t n, uint16_t ch[ELRS_CHANNELS]);
int elrs_announcement(const uint8_t *b, size_t n, char name[ELRS_NAME]);
#endif
