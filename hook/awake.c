/* SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * DJI's UI, behind Flight Sim, counts the time without a key: it warns, shows its screensaver, and the goggles go to
 * sleep. A connected aircraft stops that count, and so does this, as the analog mod does it, while the sim says that
 * somebody flies: it holds a lock on a file in the run folder then (src/main.c), which goes with it whatever ends it.
 *
 * Only the state, no reason of our own (EnterBusy): the UI takes a reason it does not know for a liveview. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/file.h>
#include <unistd.h>

#include "../gen/tg_flightsim_contract.h"
#include "tg.h"

TG_MOD("flightsim");

enum { ACTIVE = 0, SCREENSAVER = 1, BUSY = 3, AWAY = 4 };       /* MxPowerManagement::IdleManager's states */

static const tg_host *H;
static const tg_display_api *g_display;
static char g_file[200];
static struct {
    void *(*object)(void *, void *);
    void *idle, *idle_class;
    int (*state)(void *), (*reason)(void *);
    void (*become)(void *), (*leave)(void *);
} U;

/* On the UI's thread. Again and again while on: a key or a menu of the UI's own ends it */
static void stay(void *arg) {
    static int held, ours;      /* ours: it is busy because of this, not of something else, such as a cable */
    const int on = (intptr_t)arg != 0;
    void *idle = on || held ? U.object(U.idle, U.idle_class) : NULL;
    if (!idle) return;
    const int state = U.state(idle);
    if (on && (state == ACTIVE || state == SCREENSAVER || state == AWAY)) { U.become(idle); ours = 1; }
    if (on && !held) TG_LOG(H, TG_INFO, "somebody flies: the goggles stay awake (idle state %d, now %d)", state, U.state(idle));
    if (!on && ours) {
        ours = 0;
        if (state == BUSY && !(U.reason(idle) & 0xff)) U.leave(idle);
        TG_LOG(H, TG_INFO, "the goggles may sleep again");
    }
    held = on;
}

static int flown(void) {
    const int fd = open(g_file, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    const int taken = flock(fd, LOCK_SH | LOCK_NB) < 0 && errno == EWOULDBLOCK;
    close(fd);
    return taken;
}

static void *watch(void *arg) {
    (void)arg;
    for (int was = 0;; sleep(1)) {
        const int on = flown();
        if ((on || was) && g_display->ui_post(stay, (void *)(intptr_t)on) < 0) continue;        /* once more */
        was = on;
    }
    return NULL;
}

/* Without what it needs the sim still flies: no reason to fail the start */
__attribute__((visibility("default"))) int tg_mod_init(const tg_host *host) {
    H = host;
    char dir[160];
    g_display = host->service_get(TG_SERVICE_DISPLAY, 2);
    *(void **)&U.object = dlsym(RTLD_DEFAULT, "EwGetAutoObject");
    U.idle = dlsym(RTLD_DEFAULT, "DuPowerManagementgIdleManager");
    U.idle_class = dlsym(RTLD_DEFAULT, "__vmt_DuPowerManagementIdleManager");
    *(void **)&U.state = dlsym(RTLD_DEFAULT, "MxPowerManagementIdleManager_OnGetState");
    *(void **)&U.reason = dlsym(RTLD_DEFAULT, "MxPowerManagementIdleManager_Busy");
    *(void **)&U.become = dlsym(RTLD_DEFAULT, "MxPowerManagementIdleManager_onBecomeBusy");
    *(void **)&U.leave = dlsym(RTLD_DEFAULT, "MxPowerManagementIdleManager_onLeaveBusy");
    pthread_t t;
    if (!g_display || !U.object || !U.idle || !U.idle_class || !U.state || !U.reason || !U.become || !U.leave ||
        host->path(TG_PATH_KIND_RUN, NULL, dir, sizeof dir) < 0) {
        TG_LOG(H, TG_WARN, "this firmware's idle timer is unknown: the goggles may go to sleep in flight");
        return 0;
    }
    snprintf(g_file, sizeof g_file, "%s/" TG_FLIGHTSIM_AWAKE_FILE, dir);
    if (pthread_create(&t, NULL, watch, NULL) == 0) pthread_detach(t);
    return 0;
}
