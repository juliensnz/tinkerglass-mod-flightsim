// SPDX-License-Identifier: AGPL-3.0-or-later
/* The app: sticks in, the quad flown on by the time that passed, the picture and its readings out. Until a radio is
 * there the quad flies the course by itself behind the instructions. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "elrs.h"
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
    int adapt;                  /* a smaller picture when the frames come too slowly */
} settings_t;

typedef struct { int n; world_t w; race_t race; } game_t;       /* n: which race */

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
    return (settings_t){
        .tune = { cfg_is("mode", "Angle"), FS_RAD((float)cfg_int("max_rate", 700)), (float)cfg_int("expo", 40) / 100 },
        .tilt = FS_RAD((float)cfg_int("camera_tilt", 25)),
        .hfov = FS_RAD((float)cfg_int("fov", 110)),
        .taer = cfg_is("order", "TAER"),
        .always_armed = cfg_is("arm", "Not needed"),
        .scale = cfg_is("detail", "Low") ? 3 : 2,
        .adapt = !cfg_is("detail", "Normal") && !cfg_is("detail", "Low"),
        .ghost = !cfg_is("ghost", "0"),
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
typedef struct { int64_t at; float lap, speed, height, throttle; } reading_t;

static void read_off(reading_t *g, const sim_t *s, const sticks_t *in, int64_t now) {
    if (now - g->at < 100000 && s->lap >= g->lap) return;
    *g = (reading_t){ now, s->lap, len(s->v) * 3.6f, s->p.z - QUAD_R, in->throttle };
}

static void hud(screen_t *c, const sim_t *s, const race_t *r, const world_t *w, const sticks_t *in, const reading_t *g, float fps) {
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
    snprintf(t, sizeof t, "%.0f km/h", (double)g->speed);
    say(c, TG_FONT_BODY, LEFT, 120, 980 - line, t, WHITE);
    snprintf(t, sizeof t, "%.1f m", (double)g->height);
    say(c, TG_FONT_BODY, LEFT, 120, 980, t, WHITE);
    snprintf(t, sizeof t, "Throttle %d %%", (int)(g->throttle * 100 + 0.5f));
    say(c, TG_FONT_BODY, RIGHT, 1800, 980 - line, t, WHITE);
    snprintf(t, sizeof t, "%.0f fps", (double)fps);
    say(c, TG_FONT_BODY, RIGHT, 1800, 980, t, DIM);
    if (overlay_want(&c->over, TG_UI_W / 2 - 18, TG_UI_H / 2 - 18, 38, 38, "cross")) {
        tg_ui_rect(c->ui, TG_UI_W / 2 - 18, TG_UI_H / 2 - 1, 36, 3, 0, 0xc0ffffffu);
        tg_ui_rect(c->ui, TG_UI_W / 2 - 1, TG_UI_H / 2 - 18, 3, 36, 0, 0xc0ffffffu);
        overlay_drawn(&c->over);
    }
    if (s->crashed) centred(c, TG_FONT_TITLE, 640, "Crashed", RED);
    else if (!s->armed) centred(c, TG_FONT_TITLE, 640, in->arm ? "Lower the throttle to arm" : "Arm with AUX1", ORANGE);
}

static void race_name(char *out, size_t n, const world_t *w) { snprintf(out, n, "<   %s   >", w->name); }

static void waiting(screen_t *c, const elrs_state_t *r, const world_t *w, int network) {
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
    snprintf(key, sizeof key, "waiting %s %s", w->name, first);
    if (!overlay_want(&c->over, 330, 690, 1260, 290, key)) return;
    race_name(name, sizeof name, w);
    tg_ui_rect(ui, 330, 690, 1260, 290, 28, CARD);
    in_card(ui, TG_FONT_TITLE, 715, name, WHITE);
    in_card(ui, TG_FONT_STRONG, 805, first, ORANGE);
    in_card(ui, TG_FONT_SMALL, 865, second, WHITE);
    in_card(ui, TG_FONT_SMALL, 920, "Left/Right: another race    Up/Down: camera angle    Back: leave", DIM);
    overlay_drawn(&c->over);
}

/* ---- the best laps' file ---- */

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

/* apart from the flight: flash can take its time */
static void save(const race_t *r, const world_t *w) {
    save_wait();                                        /* the one of a lap ago: long done */
    if (!(saver.n = race_pack(r, &saver.data))) return;
    data_path(saver.path, sizeof saver.path, w->file);
    if (pthread_create(&saver.thread, NULL, write_best, NULL)) write_best(NULL);
    else saver.busy = 1;
}

/* ---- the races ---- */

static int game_open(game_t *g, render_t *r, int n) {
    game_t new = { .n = n };
    if (world_make(&new.w, n)) return -1;
    if (race_new(&new.race, &new.w)) { world_free(&new.w); return -1; }
    load(&new.race, &new.w);
    race_free(&g->race);
    world_free(&g->w);
    *g = new;
    render_world(r, &g->w);
    return 0;
}

/* The race flown last, by its place in the list */
static int last_race(void) {
    char p[TGC_PATH_MAX];
    const long n = tgc_read_long(data_path(p, sizeof p, TG_FLIGHTSIM_RACE_FILE), 0);
    return n > 0 && n < world_races() ? (int)n : 0;
}

/* ---- the loop ---- */

static void stats_log(const stats_t *s, int64_t now) {
    if (!s->frames) return;
    const double n = s->frames;
    tgc_log('I', MOD, "%.1f fps; a frame: flight %.1f ms, readings %.1f ms, waiting for the display %.1f ms, picture %.1f ms, showing %.1f ms",
            n * 1e6 / (double)(now - s->since), s->fly / n / 1e3, s->hud / n / 1e3, s->wait / n / 1e3, s->render / n / 1e3, s->present / n / 1e3);
}

static void fly(screen_t *screen, render_t *r, game_t *game, const world_t *quad, elrs_t *radio, settings_t c) {
    tg_ui *ui = screen->ui;
    const world_t *w = &game->w;
    race_t *race = &game->race;
    const tune_t pilot = SIM_PILOT_TUNE;
    sim_t sim = { 0 }, demo = { 0 };
    sim_reset(&sim);
    sim_reset(&demo);
    int mine = 0, network = 0, fps_frames = 0, late = 0, slow = 0;          /* mine: the pilot flies, not the demo */
    int64_t then = now_us(), linked_at = 0, network_at = 0, fps_at = then;
    int passed = race->passed;
    int64_t split_at = 0;
    reading_t reading = { 0 };
    const int first_scale = c.scale;
    enum { MOVERS = 16 };
    tri_t *more = malloc((3 * (size_t)quad->tris + MOVERS * WORLD_MOVER_TRIS) * sizeof *more);     /* what moves */
    if (!more) return;
    stats_t st = { .since = then };
    for (;;) {
        const int64_t start = now_us();
        const elrs_state_t rx = elrs_get(radio);
        if (rx.link == ELRS_LINKED) {
            if (!mine) { mine = 1; sim_reset(&sim); }
            linked_at = start;
        } else if (mine && start - linked_at > TG_FLIGHTSIM_LOST_SHOWN_MS * 1000LL) {
            mine = 0;
            sim_reset(&demo);
        }
        const sticks_t in = sticks_of(&rx, &c);
        int64_t steps = (start - then) / 1000;
        then += steps * 1000;
        if (steps > 100) steps = 100;                   /* a hitch slows the sim down, it does not leap */
        sim_t *s = mine ? &sim : &demo;
        for (; steps > 0; steps--) {
            if (mine) {
                sim_step(s, w, &c.tune, &in);
                if (race_watch(race, s)) save(race, w);
            }
            else { const sticks_t a = sim_autopilot(s, w); sim_step(s, w, &pilot, &a); }
        }

        const camera_t cam = render_camera(s->p, &s->m, mine ? c.tilt : FS_RAD(15), c.hfov);
        int mores = world_shadow(quad, s->p, &s->m, more);      /* the quad's own shadow: how high it is */
        if (w->movers <= MOVERS) mores += world_movers(w, s->lap, more + mores);
        v3 at;
        m3 lies;
        if (mine && c.ghost && s->running && race_ghost(race, s->lap, &at, &lies) && len(sub(at, s->p)) > GHOST_NEAR) {
            world_place(quad, at, &lies, more + mores);
            mores += quad->tris;
            mores += world_shadow(quad, at, &lies, more + mores);
        }
        /* the text first: it goes over the picture as that is drawn */
        const int64_t began = now_us();
        overlay_begin(&screen->over);
        if (mine) {
            read_off(&reading, s, &in, start);
            hud(screen, s, race, w, &in, &reading, st.fps);
            if (race->passed != passed) { passed = race->passed; split_at = start; }
            if (split_at && (s->running || s->finished) && start - split_at < TG_FLIGHTSIM_SPLIT_SHOWN_MS * 1000LL) split(screen, race, w);
            if (!s->armed && s->landed && !s->crashed) {
                char name[64];
                race_name(name, sizeof name, w);
                best_laps(screen, race, w, 200);
                centred(screen, TG_FONT_TITLE, 780, name, WHITE);
                centred(screen, TG_FONT_STRONG, 870, w->level, DIM);
            }
            if (rx.link != ELRS_LINKED) centred(screen, TG_FONT_TITLE, 400, "Radio lost", RED);
        } else {
            if (!network_at || start - network_at > 1000000) { network = network_up(); network_at = start; }
            waiting(screen, &rx, w, network);
            best_laps(screen, race, w, 90);
        }
        overlay_end(&screen->over);
        const int64_t written = now_us();
        tg_ui_frame frame;
        const int got = tg_ui_frame_get(ui, &frame) == 0;
        const int64_t ready = now_us();
        if (got) render_frame(r, w, &cam, s->next, more, mores, &(target_t){ frame.luma, frame.chroma, frame.stride, &screen->over }, c.scale);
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
            slow = st.fps < TG_FLIGHTSIM_SLOW_FPS ? slow + 1 : 0;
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
        if (key == TG_UI_BACK || key == TG_UI_EXIT) break;
        if (key == TG_UI_OK) sim_reset(s);
        if ((key == TG_UI_LEFT || key == TG_UI_RIGHT) && (!mine || (!s->armed && s->landed))) {
            const int races = world_races();
            char p[TGC_PATH_MAX];
            if (!game_open(game, r, (game->n + (key == TG_UI_RIGHT ? 1 : races - 1)) % races)) {
                sim_reset(&sim);
                sim_reset(&demo);
                passed = race->passed;
                split_at = 0;
                c.scale = first_scale;                          /* another race, another load */
                slow = 0;
                fps_frames = 0;
                fps_at = now_us();
                if (tgc_write_long(data_path(p, sizeof p, TG_FLIGHTSIM_RACE_FILE), game->n)) tgc_log('W', MOD, "cannot write %s", p);
            }
            then = now_us();
        }
        if (key == TG_UI_UP || key == TG_UI_DOWN)
            c.tilt = clampf(c.tilt + (key == TG_UI_UP ? FS_RAD(5) : -FS_RAD(5)), 0, FS_RAD(60));
        if (key != TG_UI_NONE && (left = (int)(start + TG_FLIGHTSIM_FRAME_US - now_us())) > 0)
            nanosleep(&(struct timespec){ .tv_nsec = left * 1000L }, NULL);
    }
    stats_log(&st, now_us());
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
    world_t quad;
    game_t game = { 0 };
    render_t *r = render_new(TG_FLIGHTSIM_THREADS);
    if (!r || world_quad(&quad) || game_open(&game, r, last_race())) { tgc_log('E', MOD, "no memory"); return 1; }
    screen_t screen = { .ui = tg_ui_open(MOD) };        /* it says itself why not */
    const int seen = screen.ui && !overlay_new(&screen.over, tg_ui_pixels(screen.ui));
    elrs_t *radio = seen ? elrs_start(&ec) : NULL;
    if (radio) fly(&screen, r, &game, &quad, radio, settings());
    tg_ui_close(screen.ui);                                    /* first: the module may take a second to answer */
    elrs_stop(radio);
    overlay_free(&screen.over);
    render_free(r);
    race_free(&game.race);
    world_free(&game.w);
    world_free(&quad);
    return radio ? 0 : 1;
}
