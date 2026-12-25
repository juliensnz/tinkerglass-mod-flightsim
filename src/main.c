// SPDX-License-Identifier: AGPL-3.0-or-later
/* The app: sticks in, the quad flown on by the time that passed, the picture and its readings out. Until a radio is
 * there the quad flies the course by itself behind the instructions. */
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>

#include "chase.h"
#include "combat.h"
#include "elrs.h"
#include "landing.h"
#include "race.h"
#include "render.h"
#include "sim.h"
#include "tg_flightsim_contract.h"
#include "tg_ui.h"
#include "tgc.h"

#define MOD "flightsim"
#define WHITE 0xfff4f7f9u
#define DIM 0xffb9c4ccu
#define ORANGE 0xffffa030u
#define RED 0xffff5a4au
#define GREEN 0xff58e07cu
#define CARD 0xb0101820u
#define GHOST_NEAR 1.5f         /* closer it would only be in the way */

typedef struct {
    tune_t tune;
    float tilt, hfov;
    int taer, always_armed, scale, ghost;
    int automatic;              /* the guns fire by themselves at what is in the sight */
    int adapt;                  /* a smaller picture when the frames come too slowly */
} settings_t;

enum { RACE, SHOOTER, LANDING, CHASE, FREE, MODES };
static const char *const MODE[MODES] = { "Race", "Shooter", "Landing", "Car chase", "Free flight" };
static const char *const SCORES[MODES] = { [SHOOTER] = "score", [LANDING] = "landing", [CHASE] = "chase" };   /* their files */

/* What is flown: n is the course. Of the games only the mode's own is made */
typedef struct { int n, mode; world_t w; race_t race; combat_t fight; landing_t land; chase_t chase; } game_t;
typedef struct { world_t quad, car; models_t foes; } looks_t;

static scores_t *scores_of(game_t *g) {
    return g->mode == SHOOTER ? &g->fight.best : g->mode == LANDING ? &g->land.best : g->mode == CHASE ? &g->chase.best : NULL;
}
/* Before the game, so that another can be chosen. The three count their states alike */
_Static_assert(COMBAT_READY == 0 && LANDING_READY == 0 && CHASE_READY == 0 && COMBAT_OVER == 2 && LANDING_OVER == 2 && CHASE_OVER == 2, "the games' states");
static int state_of(const game_t *g) { return g->mode == SHOOTER ? g->fight.state : g->mode == LANDING ? g->land.state : g->mode == CHASE ? g->chase.state : 0; }
static float over_for(const game_t *g) { return g->mode == SHOOTER ? g->fight.over_t : g->mode == LANDING ? g->land.over_t : g->chase.over_t; }

static void again(game_t *g) {
    if (g->mode == SHOOTER) combat_reset(&g->fight);
    if (g->mode == LANDING) landing_reset(&g->land);
    if (g->mode == CHASE) chase_reset(&g->chase);
}

typedef struct { int frames; double fly, hud, wait, render, present; int64_t since; float fps; } stats_t;

static int64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static void elrs_log(char level, const char *line) { tgc_log(level, MOD, "radio: %s", line); }

static int cfg_int(const char *key, int dflt) {
    char v[32];
    return tgc_cfg_get(MOD, key, v, sizeof v) > 0 ? atoi(v) : dflt;
}
static int cfg_is(const char *key, const char *value) {
    char v[32];
    return tgc_cfg_get(MOD, key, v, sizeof v) > 0 && !strcmp(v, value);
}

static settings_t settings(void) {
    const int simple = cfg_is("model", "Simple");
    return (settings_t){
        .tune = { cfg_is("mode", "Angle"), FS_RAD((float)cfg_int("max_rate", 700)), (float)cfg_int("expo", 40) / 100,
                  simple ? NULL : quad_step, simple ? NULL : quad_reset },
        .tilt = FS_RAD((float)cfg_int("camera_tilt", 25)),
        .hfov = FS_RAD((float)cfg_int("fov", 110)),
        .taer = cfg_is("order", "TAER"),
        .always_armed = cfg_is("arm", "Not needed"),
        .scale = cfg_is("detail", "Low") ? 3 : 2,
        .adapt = !cfg_is("detail", "Normal") && !cfg_is("detail", "Low"),
        .ghost = !cfg_is("ghost", "0"),
        .automatic = !cfg_is("trigger", "AUX2"),
    };
}

static float axis(uint16_t v) {
    const float a = (float)v / 16383.5f - 1;
    return fabsf(a) < 0.008f ? 0 : a;
}

static sticks_t sticks_of(const elrs_state_t *r, const settings_t *c) {
    sticks_t s = { 0 };
    if (r->link != ELRS_LINKED || r->channels < 4) return s;
    const int t = c->taer ? 0 : 2, a = c->taer ? 1 : 0, e = c->taer ? 2 : 1;
    s.throttle = (float)r->ch[t] / 32767.0f;
    s.roll = axis(r->ch[a]);
    s.pitch = axis(r->ch[e]);
    s.yaw = axis(r->ch[3]);
    s.arm = c->always_armed || (r->channels > 4 && r->ch[4] > 0x5000);
    return s;
}

static int trigger(const elrs_state_t *r) { return r->link == ELRS_LINKED && r->channels > 5 && r->ch[5] > 0x5000; }

static int network_up(void) {
    char p[TGC_PATH_MAX], text[1024];
    tgc_join(p, sizeof p, TG_PATH_RUN, TG_FLIGHTSIM_NETWORK_STATE);
    return tgc_read(p, text, sizeof text) > 0 && (!strncmp(text, "state=up\n", 9) || strstr(text, "\nstate=up\n"));
}

/* ---- the readings ---- */

typedef struct { tg_ui *ui; overlay_t over; } screen_t;

enum { LEFT, MIDDLE, RIGHT };

static void shaded(tg_ui *ui, int font, int x, int y, const char *s, uint32_t color) {
    tg_ui_text(ui, font, x + 2, y + 2, s, 0xa0000000u);
    tg_ui_text(ui, font, x, y, s, color);
}

/* A line of text on the picture; x is its left, middle or right */
static void say(screen_t *c, int font, int where, int x, int y, const char *s, uint32_t color) {
    char key[200];
    const int w = tg_ui_text_width(c->ui, font, s);
    x -= where == LEFT ? 0 : where == MIDDLE ? w / 2 : w;
    snprintf(key, sizeof key, "%d %08x %s", font, (unsigned)color, s);
    if (!overlay_want(&c->over, x - 6, y - 4, w + 14, tg_ui_line_height(c->ui, font) + 8, key)) return;
    shaded(c->ui, font, x, y, s, color);
    overlay_drawn(&c->over);
}

static void centred(screen_t *c, int font, int y, const char *s, uint32_t color) { say(c, font, MIDDLE, TG_UI_W / 2, y, s, color); }

static void in_card(tg_ui *ui, int font, int y, const char *s, uint32_t color) {
    shaded(ui, font, (TG_UI_W - tg_ui_text_width(ui, font, s)) / 2, y, s, color);
}

static void time_text(char *out, size_t n, float t) {
    const int cs = (int)(t * 100);
    snprintf(out, n, "%d:%02d.%02d", cs / 6000, cs / 100 % 60, cs % 100);
}

static const struct { const char *name; uint32_t color; } MEDAL[] = { { "Gold", 0xffffd24au }, { "Silver", 0xffd3dce4u }, { "Bronze", 0xffe39a5cu } };

/* The best medal a time earns, or -1 */
static int medal(const world_t *w, float time) {
    for (int i = 0; i < 3; i++) if (time > 0 && time <= w->medal[i]) return i;
    return -1;
}

/* The medals' times, those won in colour, and the best laps */
static void best_laps(screen_t *c, const race_t *r, const world_t *w, int y) {
    tg_ui *ui = c->ui;
    char t[32], u[16], key[200];
    const int line = tg_ui_line_height(ui, TG_FONT_BODY) + 6, x = 1430, wide = 390, won = medal(w, r->top[0]);
    int n = 0, k = snprintf(key, sizeof key, "laps %s", w->name);
    while (n < RACE_TOP && r->top[n] > 0) k += snprintf(key + k, sizeof key - (size_t)k, " %.3f", (double)r->top[n++]);
    const int high = 40 + line * (3 + (n ? n + 1 : 0));
    if (!overlay_want(&c->over, x, y, wide, high, key)) return;
    tg_ui_rect(ui, x, y, wide, high, 24, CARD);
    for (int i = 0; i < 3; i++) {
        const uint32_t color = won >= 0 && i >= won ? MEDAL[i].color : DIM;
        time_text(u, sizeof u, w->medal[i]);
        tg_ui_text(ui, TG_FONT_BODY, x + 30, y + 20 + line * i, MEDAL[i].name, color);
        tg_ui_text(ui, TG_FONT_BODY, x + wide - 30 - tg_ui_text_width(ui, TG_FONT_BODY, u), y + 20 + line * i, u, color);
    }
    if (n) {
        y += 3 * line;
        tg_ui_text(ui, TG_FONT_STRONG, x + 30, y + 18, w->sprint ? "Best runs" : "Best laps", ORANGE);
        for (int i = 0; i < n; i++) {
            snprintf(t, sizeof t, "%d", i + 1);
            tg_ui_text(ui, TG_FONT_BODY, x + 30, y + 24 + line * (i + 1), t, DIM);
            time_text(u, sizeof u, r->top[i]);
            tg_ui_text(ui, TG_FONT_BODY, x + wide - 30 - tg_ui_text_width(ui, TG_FONT_BODY, u), y + 24 + line * (i + 1), u, WHITE);
        }
    }
    overlay_drawn(&c->over);
}

/* The time at the gate just passed, and how that is against the best lap */
static void split(screen_t *c, const race_t *r, const world_t *w) {
    char t[64], u[16];
    const int m = r->lap_done ? medal(w, r->time) : -1;
    time_text(u, sizeof u, r->time);
    const char *kind = w->sprint ? "run" : "lap", *what = "";
    char named[16];
    if (r->lap_done) {
        snprintf(named, sizeof named, r->record ? "Best %s  " : "This %s  ", kind);
        what = named;
    }
    const float gap = roundf(r->gap * 100) / 100 + 0.0f;    /* + 0: no "-0.00" */
    if (r->has_gap) snprintf(t, sizeof t, "%s%s  %+.2f", what, u, (double)gap);
    else snprintf(t, sizeof t, "%s%s", what, u);
    centred(c, TG_FONT_TITLE, 150, t, !r->has_gap ? WHITE : gap <= 0 ? GREEN : RED);
    if (m >= 0) centred(c, TG_FONT_TITLE, 230, MEDAL[m].name, MEDAL[m].color);
}

/* What changes all the time is read ten times a second: nobody reads faster, and drawing text takes time */
typedef struct { int64_t at; float lap, speed, height, throttle, far; sim_t s; } reading_t;

static void read_off(reading_t *g, const world_t *w, const sim_t *s, const sticks_t *in, float far, int64_t now) {
    if (now - g->at < 100000 && s->lap >= g->lap) return;
    *g = (reading_t){ now, s->lap, len(s->v) * 3.6f, s->p.z - QUAD_R - world_ground(w, s->p.x, s->p.y), in->throttle, far, *s };
}

static void sight(screen_t *c, int locked) {
    const int x = TG_UI_W / 2, y = TG_UI_H / 2;
    if (!overlay_want(&c->over, x - 34, y - 34, 68, 68, locked ? "lock" : "cross")) return;
    tg_ui_rect(c->ui, x - 18, y - 1, 36, 3, 0, locked ? GREEN : 0xc0ffffffu);
    tg_ui_rect(c->ui, x - 1, y - 18, 3, 36, 0, locked ? GREEN : 0xc0ffffffu);
    for (int k = 0; k < 4 && locked; k++) {             /* a corner each */
        const int right = k & 1, low = k >> 1;
        tg_ui_rect(c->ui, right ? x + 14 : x - 32, low ? y + 28 : y - 32, 18, 4, 0, GREEN);
        tg_ui_rect(c->ui, right ? x + 28 : x - 32, low ? y + 14 : y - 32, 4, 18, 0, GREEN);
    }
    overlay_drawn(&c->over);
}

/* What every mode shows */
static void flight(screen_t *c, const sim_t *s, const sticks_t *in, const reading_t *g, float fps, int locked) {
    char t[64];
    const int line = tg_ui_line_height(c->ui, TG_FONT_BODY) + 10;
    snprintf(t, sizeof t, "%.0f km/h", (double)g->speed);
    say(c, TG_FONT_BODY, LEFT, 120, 980 - line, t, WHITE);
    snprintf(t, sizeof t, "%.1f m", (double)g->height);
    say(c, TG_FONT_BODY, LEFT, 120, 980, t, WHITE);
    snprintf(t, sizeof t, "Throttle %d %%", (int)(g->throttle * 100 + 0.5f));
    say(c, TG_FONT_BODY, RIGHT, 1800, 980 - line, t, WHITE);
    snprintf(t, sizeof t, "%.0f fps", (double)fps);
    say(c, TG_FONT_BODY, RIGHT, 1800, 980, t, DIM);
    sight(c, locked);
    if (s->crashed) centred(c, TG_FONT_TITLE, 640, "Crashed", RED);
    else if (!s->armed) centred(c, TG_FONT_TITLE, 640, in->arm ? "Lower the throttle to arm" : "Arm with AUX1", ORANGE);
}

static void laps(screen_t *c, const sim_t *s, const race_t *r, const world_t *w, const reading_t *g) {
    char t[64], u[16];
    const int line = tg_ui_line_height(c->ui, TG_FONT_BODY) + 10;
    snprintf(u, sizeof u, "%d:%04.1f", (int)g->lap / 60, (double)(floorf(fmodf(g->lap, 60) * 10) / 10));
    centred(c, TG_FONT_TITLE, 60, s->finished ? "Finish!" : s->running ? u : "Fly through the orange gate", WHITE);
    snprintf(t, sizeof t, "Gate %d/%d   %s %d", s->next + 1, w->gates, w->sprint ? "Run" : "Lap", s->laps + 1);
    say(c, TG_FONT_BODY, LEFT, 120, 60, t, WHITE);
    if (s->last > 0) {
        time_text(u, sizeof u, s->last);
        snprintf(t, sizeof t, "Last %s", u);
        say(c, TG_FONT_BODY, RIGHT, 1800, 60, t, WHITE);
    }
    if (r->top[0] > 0) {
        time_text(u, sizeof u, r->top[0]);
        snprintf(t, sizeof t, "Best %s", u);
        say(c, TG_FONT_BODY, RIGHT, 1800, 60 + line, t, ORANGE);
    }
}

static void game_over(screen_t *c, const scores_t *b) {
    centred(c, TG_FONT_TITLE, 210, b->place == 0 ? "Game over: your best score!" : "Game over", b->place == 0 ? GREEN : ORANGE);
    centred(c, TG_FONT_STRONG, 300, "OK or disarm: once more", WHITE);
}

/* Some of so many, as a row of bars that ends at the right margin */
static void bars(screen_t *c, int y, int some, int all, uint32_t color) {
    enum { PIP = 40, GAP = 8 };
    char key[64];
    const int wide = all * (PIP + GAP) - GAP;
    snprintf(key, sizeof key, "bars %d/%d %08x", some, all, (unsigned)color);
    if (!overlay_want(&c->over, 1800 - wide, y, wide, 16, key)) return;
    for (int i = 0; i < all; i++) tg_ui_rect(c->ui, 1800 - wide + i * (PIP + GAP), y, PIP, 16, 4, i < some ? color : 0x60ffffffu);
    overlay_drawn(&c->over);
}

/* since: when the last hit was taken, and the last target shot */
typedef struct { int hurt, won; int64_t hurt_at, won_at; } news_t;

static void battle(screen_t *c, const combat_t *f, const sim_t *s, news_t *n, int64_t now) {
    char t[64];
    tg_ui *ui = c->ui;
    const int line = tg_ui_line_height(ui, TG_FONT_BODY) + 10;
    if (f->hurt != n->hurt) { n->hurt = f->hurt; n->hurt_at = f->hurt ? now : 0; }
    if (f->won != n->won) { n->won = f->won; n->won_at = f->won ? now : 0; }
    if (f->state == COMBAT_READY) {
        if (s->armed) centred(c, TG_FONT_TITLE, 640, "Take off to begin", ORANGE);
        return;
    }
    snprintf(t, sizeof t, "%d", f->score);
    centred(c, TG_FONT_TITLE, 60, t, WHITE);
    if (f->wave) {
        snprintf(t, sizeof t, "Wave %d", f->wave);
        say(c, TG_FONT_BODY, LEFT, 120, 60, t, WHITE);
        snprintf(t, sizeof t, "Targets %d", combat_left(f));
        say(c, TG_FONT_BODY, LEFT, 120, 60 + line, t, ORANGE);
    }
    say(c, TG_FONT_BODY, RIGHT, 1800, 60, "Shield", WHITE);
    bars(c, 72 + line, f->shield, COMBAT_SHIELD, f->shield > 1 ? GREEN : RED);
    if (n->hurt_at && now - n->hurt_at < 300000)
        for (int x = 0; x < TG_UI_W; x += TG_UI_W - 36)
            if (overlay_want(&c->over, x, 0, 36, TG_UI_H, "hurt")) { tg_ui_rect(ui, x, 0, 36, TG_UI_H, 0, 0xc0ff3020u); overlay_drawn(&c->over); }
    if (f->state == COMBAT_OVER) return;
    if (f->wave && !combat_left(f)) {
        snprintf(t, sizeof t, "Wave %d done  +%d", f->wave, f->bonus);
        centred(c, TG_FONT_TITLE, 210, t, GREEN);
    } else if (f->wave && f->wave_t < 2) {
        snprintf(t, sizeof t, "Wave %d", f->wave);
        centred(c, TG_FONT_TITLE, 210, t, ORANGE);
    }
    if (n->won_at && now - n->won_at < 800000 && !s->crashed && s->armed) {
        snprintf(t, sizeof t, f->times > 1 ? "+%d  x%d" : "+%d", f->gain, f->times);
        centred(c, TG_FONT_STRONG, 640, t, f->times > 1 ? ORANGE : WHITE);
    }
}

/* From above, the nose up: where the pad is, and how high over it the quad */
static void radar(screen_t *c, const sim_t *s, const deck_t *d) {
    enum { SIZE = 230, X = 1800 - SIZE, Y = 620, MID = SIZE / 2 };
    tg_ui *ui = c->ui;
    char key[96], t[32];
    const v3 to = sub(d->c, s->p);
    const float far = hypotf(to.x, to.y), nose = hypotf(s->m.f.x, s->m.f.y) + 1e-6f, up = s->p.z - QUAD_R - d->c.z;
    const float ahead = (to.x * s->m.f.x + to.y * s->m.f.y) / nose, right = (to.x * s->m.f.y - to.y * s->m.f.x) / nose;
    /* from near it shows finer */
    const float each = far < 3.5f ? 24 : far < 8 ? 11 : 5, r = fmaxf(d->r * each, 7), room = MID - 12 - r, k = far * each > room ? room / (far * each) : 1;
    const int x = X + MID + (int)(right * each * k), y = Y + MID - (int)(ahead * each * k), ir = (int)r, over = far < d->r;
    snprintf(t, sizeof t, "%+.1f m", (double)up);
    snprintf(key, sizeof key, "radar %d %d %d %d %s", x, y, ir, over, t);
    if (!overlay_want(&c->over, X, Y, SIZE, SIZE + 46, key)) return;
    tg_ui_rect(ui, X, Y, SIZE, SIZE + 46, 24, CARD);
    tg_ui_rect(ui, x - ir, y - ir, 2 * ir, 2 * ir, ir, over ? GREEN : ORANGE);
    if (ir > 12) tg_ui_rect(ui, x - 6, y - 6, 12, 12, 6, RED);
    tg_ui_rect(ui, X + MID - 14, Y + MID - 1, 28, 3, 0, WHITE);
    tg_ui_rect(ui, X + MID - 1, Y + MID - 18, 3, 32, 0, WHITE);
    tg_ui_text(ui, TG_FONT_BODY, X + MID - tg_ui_text_width(ui, TG_FONT_BODY, t) / 2, Y + SIZE - 4, t, up < 0 ? ORANGE : WHITE);
    overlay_drawn(&c->over);
}

static void pads(screen_t *c, const landing_t *l, const sim_t *s, const sim_t *seen, news_t *n, int64_t now) {
    char t[64];
    const int line = tg_ui_line_height(c->ui, TG_FONT_BODY) + 10;
    if (l->done != n->won) { n->won = l->done; n->won_at = l->done ? now : 0; }
    if (l->state != LANDING_OVER) radar(c, seen, &l->deck[0]);
    if (l->state == LANDING_READY) {
        if (s->armed) centred(c, TG_FONT_TITLE, 640, "Take off, and land on the pads", ORANGE);
        return;
    }
    snprintf(t, sizeof t, "%d", l->score);
    centred(c, TG_FONT_TITLE, 60, t, WHITE);
    snprintf(t, sizeof t, "Pad %d/%d", l->n < LANDING_PADS ? l->n + 1 : LANDING_PADS, LANDING_PADS);
    say(c, TG_FONT_BODY, LEFT, 120, 60, t, WHITE);
    snprintf(t, sizeof t, "%d s", (int)l->pad_t);
    if (l->state == LANDING_ON) say(c, TG_FONT_BODY, LEFT, 120, 60 + line, t, l->pad_t < 45 ? ORANGE : DIM);
    say(c, TG_FONT_BODY, RIGHT, 1800, 60, "Quads", WHITE);
    bars(c, 72 + line, l->quads, LANDING_QUADS, l->quads > 1 ? GREEN : RED);
    if (n->won_at && now - n->won_at < 2500000) {
        const int y = l->state == LANDING_OVER ? 400 : 210;
        snprintf(t, sizeof t, l->exact ? "Bullseye!  +%d" : "Landed  +%d", l->gain);
        centred(c, TG_FONT_TITLE, y, t, l->exact ? GREEN : WHITE);
        snprintf(t, sizeof t, "%.2f m off the middle, down at %.1f m/s", (double)l->off, (double)l->hard);
        centred(c, TG_FONT_BODY, y + 90, t, WHITE);
    }
}

static void pursuit(screen_t *c, const chase_t *f, const sim_t *s, float far) {
    char t[64];
    const int line = tg_ui_line_height(c->ui, TG_FONT_BODY) + 10;
    if (f->state == CHASE_READY) {
        if (s->armed) centred(c, TG_FONT_TITLE, 640, "Take off, and stay behind the car", ORANGE);
        return;
    }
    snprintf(t, sizeof t, "%d", (int)f->points / 10 * 10);
    centred(c, TG_FONT_TITLE, 60, t, f->near ? GREEN : WHITE);
    snprintf(t, sizeof t, "%.0f m", (double)far);
    say(c, TG_FONT_BODY, LEFT, 120, 60, t, far < CHASE_NEAR ? GREEN : f->link < 0.4f ? RED : ORANGE);
    snprintf(t, sizeof t, "Car %.0f km/h", (double)(roundf(f->speed * 3.6f / 5) * 5));
    say(c, TG_FONT_BODY, LEFT, 120, 60 + line, t, WHITE);
    say(c, TG_FONT_BODY, RIGHT, 1800, 60, "Contact", WHITE);
    bars(c, 72 + line, (int)ceilf(f->link * 8), 8, f->link > 0.4f ? GREEN : RED);
    if (f->state == CHASE_OVER) return;
    if (f->times > 1) {
        snprintf(t, sizeof t, "x%d", f->times);
        centred(c, TG_FONT_STRONG, 145, t, ORANGE);
    }
    if (f->waits && !s->crashed) centred(c, TG_FONT_STRONG, 210, "The car waits for you", ORANGE);
    else if (f->link < 0.4f && !f->near) centred(c, TG_FONT_TITLE, 210, "Losing it!", RED);
}

static void best_scores(screen_t *c, const scores_t *f, const game_t *g, int y) {
    tg_ui *ui = c->ui;
    char t[16], key[200];
    const int line = tg_ui_line_height(ui, TG_FONT_BODY) + 6, x = 1430, wide = 390;
    int n = 0, k = snprintf(key, sizeof key, "scores %s %d", g->w.name, g->mode);
    while (n < SCORES_TOP && f->top[n] > 0) k += snprintf(key + k, sizeof key - (size_t)k, " %d", f->top[n++]);
    if (!n || !overlay_want(&c->over, x, y, wide, 40 + line * (n + 1), key)) return;
    tg_ui_rect(ui, x, y, wide, 40 + line * (n + 1), 24, CARD);
    tg_ui_text(ui, TG_FONT_STRONG, x + 30, y + 18, "Best scores", ORANGE);
    for (int i = 0; i < n; i++) {
        snprintf(t, sizeof t, "%d", i + 1);
        tg_ui_text(ui, TG_FONT_BODY, x + 30, y + 24 + line * (i + 1), t, DIM);
        snprintf(t, sizeof t, "%d", f->top[i]);
        tg_ui_text(ui, TG_FONT_BODY, x + wide - 30 - tg_ui_text_width(ui, TG_FONT_BODY, t), y + 24 + line * (i + 1), t, WHITE);
    }
    overlay_drawn(&c->over);
}

static void best_card(screen_t *c, game_t *g, int y) {
    if (g->mode == RACE) best_laps(c, &g->race, &g->w, y);
    else if (scores_of(g)) best_scores(c, scores_of(g), g, y);
}

/* What is chosen, and what the buttons choose */
static void choice(screen_t *c, const game_t *g) {
    char t[64];
    snprintf(t, sizeof t, "<   %s   >", g->w.name);
    centred(c, TG_FONT_TITLE, 760, t, WHITE);
    snprintf(t, sizeof t, g->mode == RACE ? "%s: %s" : "%s", MODE[g->mode], g->w.level);
    centred(c, TG_FONT_STRONG, 850, t, ORANGE);
    snprintf(t, sizeof t, "Up/Down: %s", MODE[(g->mode + 1) % MODES]);
    centred(c, TG_FONT_BODY, 915, t, DIM);
}

static void waiting(screen_t *c, const elrs_state_t *r, const game_t *g, int network) {
    tg_ui *ui = c->ui;
    char t[128], name[64], key[200];
    const char *first, *second;
    if (r->link == ELRS_FAILED) {
        first = "The radio's port is taken";
        second = "Another program listens on UDP port 11000";
    } else if (r->link == ELRS_ASKING) {
        snprintf(t, sizeof t, "Found %s, waiting for its sticks", r->name[0] ? r->name : r->address);
        first = t;
        second = "Is the radio switched on, with a model that uses this module?";
    } else if (!network) {
        first = "The goggles are on no network";
        second = "Set Network to join \"ExpressLRS TX\" (password expresslrs), then switch it on";
    } else {
        first = "Looking for the radio";
        second = "Start Wi-Fi on its ExpressLRS module: Lua > WiFi Connectivity > Enable WiFi";
    }
    snprintf(name, sizeof name, "<   %s   >   %s", g->w.name, MODE[g->mode]);
    snprintf(key, sizeof key, "waiting %s %s", name, first);
    if (!overlay_want(&c->over, 330, 690, 1260, 290, key)) return;
    tg_ui_rect(ui, 330, 690, 1260, 290, 28, CARD);
    in_card(ui, TG_FONT_TITLE, 715, name, WHITE);
    in_card(ui, TG_FONT_STRONG, 805, first, ORANGE);
    in_card(ui, TG_FONT_SMALL, 865, second, WHITE);
    in_card(ui, TG_FONT_SMALL, 920, "Up/Down: game    Left/Right: course    Back: leave", DIM);
    overlay_drawn(&c->over);
}

/* ---- the files of the best laps and scores ---- */

static struct {
    pthread_t thread;
    int busy;
    char path[TGC_PATH_MAX];
    uint8_t *data;
    size_t n;
} saver;

static char *data_path(char *out, size_t n, const char *name) {
    const char *dir = getenv("TG_DATA_DIR");
    if (dir && *dir) snprintf(out, n, "%s/%s", dir, name);
    else {
        char in[64];
        snprintf(in, sizeof in, MOD "/%s", name);
        tgc_join(out, n, TG_PATH_DATA, in);
    }
    return out;
}

static void load(race_t *r, const world_t *w) {
    char p[TGC_PATH_MAX];
    FILE *f = fopen(data_path(p, sizeof p, w->file), "rb");
    if (!f) return;
    uint8_t *b = malloc(RACE_FILE_MAX + 1);
    const size_t n = b ? fread(b, 1, RACE_FILE_MAX + 1, f) : 0;
    fclose(f);
    if (b && race_unpack(r, b, n)) tgc_log('W', MOD, "%s is damaged or of another course: starting without best laps", p);
    free(b);
}

static void *write_best(void *arg) {
    (void)arg;
    if (tgc_write_atomic(saver.path, saver.data, saver.n, 0644)) tgc_log('W', MOD, "cannot write %s", saver.path);
    free(saver.data);
    return NULL;
}

static void save_wait(void) {
    if (saver.busy) pthread_join(saver.thread, NULL);
    saver.busy = 0;
}

/* apart from the flight: flash can take its time. saver.data is let go when it is written */
static void save_start(const char *file) {
    data_path(saver.path, sizeof saver.path, file);
    if (pthread_create(&saver.thread, NULL, write_best, NULL)) write_best(NULL);
    else saver.busy = 1;
}

static void save(const race_t *r, const world_t *w) {
    save_wait();                                        /* the one of a lap ago: long done */
    if ((saver.n = race_pack(r, &saver.data))) save_start(w->file);
}

/* what best-towers.lap is to the races, best-towers.score, .landing and .chase are to the games */
static char *score_file(char *out, size_t n, const game_t *g) {
    snprintf(out, n, "%.*s.%s", (int)strcspn(g->w.file, "."), g->w.file, SCORES[g->mode]);
    return out;
}

static void save_scores(game_t *g) {
    char name[64];
    save_wait();
    if (!(saver.data = malloc(SCORES_TEXT))) return;
    saver.n = (size_t)scores_pack(scores_of(g), (char *)saver.data, SCORES_TEXT);
    save_start(score_file(name, sizeof name, g));
}

static void load_scores(game_t *g) {
    char p[TGC_PATH_MAX], name[64], text[SCORES_TEXT];
    if (tgc_read(data_path(p, sizeof p, score_file(name, sizeof name, g)), text, sizeof text) > 0 && scores_unpack(scores_of(g), text))
        tgc_log('W', MOD, "%s is damaged: starting without best scores", p);
}

/* ---- the races ---- */

static void game_free(game_t *g) {
    chase_free(&g->chase);
    combat_free(&g->fight);
    race_free(&g->race);
    world_free(&g->w);
}

/* g is as it was when that fails */
static int game_open(game_t *g, render_t *r, int n, int mode) {
    game_t new = { .n = n, .mode = mode };
    if ((mode == SHOOTER ? world_make_night(&new.w, n) : world_make(&new.w, n)) || race_new(&new.race, &new.w) ||
        (mode == SHOOTER && combat_new(&new.fight, &new.w, (uint32_t)now_us())) || (mode == LANDING && landing_new(&new.land, &new.w)) ||
        (mode == CHASE && chase_new(&new.chase, &new.w))) {
        game_free(&new);
        return -1;
    }
    new.w.road = new.chase.road;
    new.w.roads = new.chase.roads;
    if (render_world(r, &new.w)) {
        if (g->w.gate) render_world(r, &g->w);
        game_free(&new);
        return -1;
    }
    save_wait();                                        /* what is read now may be on its way there */
    if (scores_of(&new)) load_scores(&new);
    if (mode == RACE) load(&new.race, &new.w);
    game_free(g);
    *g = new;
    return 0;
}

/* What was flown last, by its place in the list of so many */
static int last(const char *file, int many) {
    char p[TGC_PATH_MAX];
    const long n = tgc_read_long(data_path(p, sizeof p, file), 0);
    return n > 0 && n < many ? (int)n : 0;
}

static void keep(const char *file, int n) {
    char p[TGC_PATH_MAX];
    if (tgc_write_long(data_path(p, sizeof p, file), n)) tgc_log('W', MOD, "cannot write %s", p);
}

/* ---- somebody flies ---- */

/* Holds the lock that keeps the goggles awake (hook/awake.c), or lets go of it */
static void stay_awake(int *fd, int on) {
    char dir[TGC_PATH_MAX], p[TGC_PATH_MAX];
    if (on == (*fd >= 0)) return;
    if (!on) { close(*fd); *fd = -1; return; }
    tgc_mkdirs(tgc_join(dir, sizeof dir, TG_PATH_RUN, MOD), 0755);
    tgc_join(p, sizeof p, TG_PATH_RUN, MOD "/" TG_FLIGHTSIM_AWAKE_FILE);
    *fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (*fd < 0 || flock(*fd, LOCK_EX | LOCK_NB)) tgc_log('W', MOD, "cannot lock %s: the goggles may go to sleep", p);
}

static int moved(const sticks_t *a, const sticks_t *b) {
    return a->arm != b->arm || fabsf(a->roll - b->roll) + fabsf(a->pitch - b->pitch) + fabsf(a->yaw - b->yaw) + fabsf(a->throttle - b->throttle) > 0.04f;
}

/* ---- the loop ---- */

static void stats_log(const stats_t *s, int64_t now) {
    if (!s->frames) return;
    const double n = s->frames;
    tgc_log('I', MOD, "%.1f fps; a frame: flight %.1f ms, readings %.1f ms, waiting for the display %.1f ms, picture %.1f ms, showing %.1f ms",
            n * 1e6 / (double)(now - s->since), s->fly / n / 1e3, s->hud / n / 1e3, s->wait / n / 1e3, s->render / n / 1e3, s->present / n / 1e3);
}

static void fly(screen_t *screen, render_t *r, game_t *game, const looks_t *looks, elrs_t *radio, settings_t c) {
    tg_ui *ui = screen->ui;
    const world_t *w = &game->w;
    race_t *race = &game->race;
    const world_t *quad = &looks->quad;
    combat_t *fight = &game->fight;
    landing_t *land = &game->land;
    chase_t *chase = &game->chase;
    news_t news = { 0 };
    const tune_t pilot = SIM_PILOT_TUNE;
    sim_t sim = { 0 }, demo = { 0 };
    sim.free = game->mode != RACE;
    demo.free = game->mode == LANDING || game->mode == CHASE;      /* else it flies the laps */
    sim_reset(&sim);
    sim_reset(&demo);
    int mine = 0, network = 0, fps_frames = 0, late = 0, slow = 0;          /* mine: the pilot flies, not the demo */
    int64_t then = now_us(), calm_at = then, linked_at = 0, network_at = 0, fps_at = then;
    int passed = race->passed;
    int64_t split_at = 0;
    reading_t reading = { 0 };
    sticks_t used = { 0 };                      /* where they were when they last moved, and when that or a button was */
    int64_t used_at = then;
    int awake = -1;
    const int first_scale = c.scale;
    enum { MOVERS = 16 };
    tri_t *more = malloc((3 * (size_t)quad->tris + MOVERS * WORLD_MOVER_TRIS + COMBAT_TRIS + LANDING_TRIS + CHASE_TRIS) * sizeof *more);     /* what moves */
    if (!more) return;
    stats_t st = { .since = then };
    for (;;) {
        const int64_t start = now_us();
        const elrs_state_t rx = elrs_get(radio);
        if (rx.link == ELRS_LINKED) {
            if (!mine) { mine = 1; sim_reset(&sim); again(game); }
            linked_at = start;
        } else if (mine && start - linked_at > TG_FLIGHTSIM_LOST_SHOWN_MS * 1000LL) {
            mine = 0;
            sim_reset(&demo);
            again(game);
        }
        const sticks_t in = sticks_of(&rx, &c);
        if (moved(&in, &used)) { used = in; used_at = start; }
        stay_awake(&awake, start - used_at < TG_FLIGHTSIM_AWAKE_S * 1000000LL);
        int64_t steps = (start - then) / 1000;
        then += steps * 1000;
        if (steps > 100) steps = 100;                   /* a hitch slows the sim down, it does not leap */
        const float passed_s = (float)steps * SIM_DT;
        sim_t *s = mine ? &sim : &demo;
        for (; steps > 0; steps--) {
            if (game->mode == LANDING) { landing_tick(land); s->deck = land->deck; s->decks = land->decks; }
            if (mine) {
                sim_step(s, w, &c.tune, &in);
                if (game->mode == RACE && race_watch(race, s)) save(race, w);
            }
            else { const sticks_t a = game->mode == LANDING ? landing_autopilot(land, s) : game->mode == CHASE ? chase_autopilot(chase, s) : sim_autopilot(s, w); sim_step(s, w, &pilot, &a); }
        }

        const camera_t cam = render_camera(s->p, &s->m, mine ? c.tilt : FS_RAD(game->mode == LANDING ? -35 : 15), c.hfov);
        if (game->mode == SHOOTER) {
            const gunner_t g = { s->p, s->v, cam.m, mine && trigger(&rx), !mine || c.automatic, s->armed && !s->landed, s->crashed, !mine };
            if (combat_step(fight, w, &g, passed_s) && mine) save_scores(game);
        }
        if (game->mode == LANDING && landing_step(land, s, passed_s) && mine) save_scores(game);
        if (game->mode == CHASE && chase_step(chase, s, cam.m.f, passed_s) && mine) save_scores(game);
        if (state_of(game) == COMBAT_OVER && over_for(game) > (mine ? 2 : 5) && (!mine || !s->armed)) { sim_reset(s); again(game); }
        int mores = world_shadow(quad, w->land, s->p, &s->m, more);      /* the quad's own shadow: how high it is */
        if (w->movers <= MOVERS) mores += world_movers(w, s->lap, more + mores);
        if (game->mode == SHOOTER) mores += combat_tris(fight, &looks->foes, w->land, cam.p, &cam.m, more + mores);
        if (game->mode == LANDING) mores += landing_tris(land, w->land, s->p, cam.p, &cam.m, more + mores);
        if (game->mode == CHASE) mores += chase_tris(chase, &looks->car, cam.p, &cam.m, more + mores);
        v3 at;
        m3 lies;
        if (mine && c.ghost && s->running && race_ghost(race, s->lap, &at, &lies) && len(sub(at, s->p)) > GHOST_NEAR) {
            world_place(quad, at, &lies, more + mores);
            mores += quad->tris;
            mores += world_shadow(quad, w->land, at, &lies, more + mores);
        }
        /* the text first: it goes over the picture as that is drawn */
        const int64_t began = now_us();
        overlay_begin(&screen->over);
        if (mine) {
            read_off(&reading, w, s, &in, chase->far, start);
            flight(screen, s, &in, &reading, st.fps, game->mode == SHOOTER && fight->aimed >= 0);
            if (game->mode == RACE) {
                laps(screen, s, race, w, &reading);
                if (race->passed != passed) { passed = race->passed; split_at = start; }
                if (split_at && (s->running || s->finished) && start - split_at < TG_FLIGHTSIM_SPLIT_SHOWN_MS * 1000LL) split(screen, race, w);
            } else if (game->mode == SHOOTER) battle(screen, fight, s, &news, start);
            else if (game->mode == LANDING) pads(screen, land, s, &reading.s, &news, start);
            else if (game->mode == CHASE) pursuit(screen, chase, s, reading.far);
            if (state_of(game) == COMBAT_OVER) game_over(screen, scores_of(game));
            if (!s->armed && s->landed && !s->crashed && state_of(game) == COMBAT_READY) {
                best_card(screen, game, 200);
                choice(screen, game);
            }
            if (rx.link != ELRS_LINKED) centred(screen, TG_FONT_TITLE, 400, "Radio lost", RED);
        } else {
            if (!network_at || start - network_at > 1000000) { network = network_up(); network_at = start; }
            waiting(screen, &rx, game, network);
            best_card(screen, game, 90);
        }
        overlay_end(&screen->over);
        const int64_t written = now_us();
        tg_ui_frame frame;
        const int got = tg_ui_frame_get(ui, &frame) == 0;
        const int64_t ready = now_us();
        if (got) render_frame(r, w, &cam, game->mode == RACE ? s->next : -1, more, mores, &(target_t){ frame.luma, frame.chroma, frame.stride, &screen->over }, c.scale);
        const int64_t drawn = now_us();
        if (got) tg_ui_frame_show(ui);
        const int64_t shown = now_us();
        st.frames++;
        st.fly += (double)(began - start);
        st.hud += (double)(written - began);
        st.wait += (double)(ready - written);
        st.render += (double)(drawn - ready);
        st.present += (double)(shown - drawn);
        fps_frames++;
        if (shown - fps_at >= 500000) {
            st.fps = (float)fps_frames * 1e6f / (float)(shown - fps_at);
            fps_frames = 0;
            fps_at = shown;
            slow = st.fps < TG_FLIGHTSIM_SLOW_FPS && shown - calm_at > TG_FLIGHTSIM_CALM_MS * 1000LL ? slow + 1 : 0;
            if (c.adapt && c.scale == 2 && slow == TG_FLIGHTSIM_SLOW_TIMES) {       /* and stays for this race: back and forth would show */
                c.scale = 3;
                tgc_log('I', MOD, "%.0f fps: a smaller picture from here on", (double)st.fps);
            }
        }
        if (shown - st.since >= TG_FLIGHTSIM_STATS_MS * 1000LL) {
            stats_log(&st, shown);
            st = (stats_t){ .since = shown, .fps = st.fps };
        }

        /* the rest of the frame is spent waiting for the buttons; tg_ui_key does not look at them in no time at all */
        int left = (int)((start + TG_FLIGHTSIM_FRAME_US - shown) / 1000);
        if (left < 2 && ++late % 4) continue;           /* behind: the buttons only now and then, looking takes time */
        const int key = tg_ui_key(ui, left > 2 ? left : 2);
        if (key != TG_UI_NONE) used_at = start;
        if (key == TG_UI_BACK || key == TG_UI_EXIT) break;
        const int stands = !mine || (!s->armed && s->landed && state_of(game) == COMBAT_READY);
        const int other = !stands ? 0 : key == TG_UI_DOWN ? 1 : key == TG_UI_UP ? MODES - 1 : 0;        /* games further */
        if (key == TG_UI_OK) { sim_reset(s); again(game); }
        if (other || ((key == TG_UI_LEFT || key == TG_UI_RIGHT) && stands)) {
            const int races = world_races(), by = other ? 0 : key == TG_UI_RIGHT ? 1 : races - 1;
            if (!game_open(game, r, (game->n + by) % races, (game->mode + other) % MODES)) {
                sim.free = game->mode != RACE;
                demo.free = game->mode == LANDING || game->mode == CHASE;
                sim.decks = demo.decks = 0;
                sim_reset(&sim);
                sim_reset(&demo);
                news = (news_t){ 0 };
                passed = race->passed;
                split_at = 0;
                c.scale = first_scale;                          /* another race, another load */
                slow = 0;
                fps_frames = 0;
                fps_at = calm_at = now_us();
                keep(TG_FLIGHTSIM_RACE_FILE, game->n);
                keep(TG_FLIGHTSIM_GAME_FILE, game->mode);
            }
            then = now_us();
        }
        if ((key == TG_UI_UP || key == TG_UI_DOWN) && !stands) c.tilt = clampf(c.tilt + (key == TG_UI_UP ? FS_RAD(5) : -FS_RAD(5)), -FS_RAD(60), FS_RAD(60));
        if (key != TG_UI_NONE && (left = (int)(start + TG_FLIGHTSIM_FRAME_US - now_us())) > 0)
            nanosleep(&(struct timespec){ .tv_nsec = left * 1000L }, NULL);
    }
    stats_log(&st, now_us());
    stay_awake(&awake, 0);
    free(more);
    save_wait();
}

int main(void) {
    elrs_cfg_t ec = {
        .udp_port = TG_FLIGHTSIM_ELRS_UDP_PORT, .http_port = TG_FLIGHTSIM_ELRS_HTTP_PORT,
        .interval_us = TG_FLIGHTSIM_ELRS_INTERVAL_US, .channels = TG_FLIGHTSIM_ELRS_CHANNELS,
        .begin_ms = TG_FLIGHTSIM_ELRS_BEGIN_MS, .lost_ms = TG_FLIGHTSIM_ELRS_LOST_MS,
        .forget_ms = TG_FLIGHTSIM_ELRS_FORGET_MS, .http_ms = TG_FLIGHTSIM_ELRS_HTTP_MS, .log = elrs_log,
    };
    if (tgc_cfg_get(MOD, "address", ec.address, sizeof ec.address) < 0) ec.address[0] = 0;
    looks_t looks;
    game_t game = { 0 };
    render_t *r = render_new(TG_FLIGHTSIM_THREADS);
    if (!r || world_quad(&looks.quad, WORLD_GHOST) || world_car(&looks.car) || combat_models(&looks.foes) ||
        game_open(&game, r, last(TG_FLIGHTSIM_RACE_FILE, world_races()), last(TG_FLIGHTSIM_GAME_FILE, MODES))) { tgc_log('E', MOD, "no memory"); return 1; }
    screen_t screen = { .ui = tg_ui_open(MOD) };        /* it says itself why not */
    const int seen = screen.ui && !overlay_new(&screen.over, tg_ui_pixels(screen.ui));
    elrs_t *radio = seen ? elrs_start(&ec) : NULL;
    const settings_t set = settings();
    if (set.tune.quad) quad_init(set.tune.rate_max, set.tune.expo, set.tune.angle);
    tgc_log('I', MOD, "flight model: %s", set.tune.quad ? "Betaflight" : "simple");
    if (radio) fly(&screen, r, &game, &looks, radio, set);
    tg_ui_close(screen.ui);                                    /* first: the module may take a second to answer */
    elrs_stop(radio);
    overlay_free(&screen.over);
    render_free(r);
    game_free(&game);
    combat_models_free(&looks.foes);
    world_free(&looks.car);
    world_free(&looks.quad);
    return radio ? 0 : 1;
}
