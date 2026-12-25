// SPDX-License-Identifier: AGPL-3.0-or-later
/* The README's pictures: the app's own code draws them, the autopilot flies. tools/shots.sh builds and runs this. */
#define main app_main
#include "../src/main.c"
#undef main
#include <assert.h>

static const struct { const char *file; int race, mode; float at; } SHOT[] = {
    { "meadow", 0, RACE, 20 }, { "crossover", 1, RACE, 10 }, { "downtown", 2, RACE, 30 }, { "canyon", 3, RACE, 10 },
    { "slalom", 4, RACE, 10 }, { "towers", 5, RACE, 25 }, { "foundry", 6, RACE, 25 },
    { "shooter-1", 4, SHOOTER, 5 }, { "shooter-2", 6, SHOOTER, 15 }, { "shooter-3", 0, SHOOTER, 10 },
    { "landing", 5, LANDING, 38.6f }, { "chase", 0, CHASE, 25 },
};

static uint8_t frame[TG_UI_W * TG_UI_H * 3 / 2];
static const char *dir;

static void write_out(const char *name) {
    char p[TGC_PATH_MAX];
    snprintf(p, sizeof p, "%s/%s.nv12", dir, name);
    FILE *f = fopen(p, "wb");
    assert(f && fwrite(frame, 1, sizeof frame, f) == sizeof frame);
    fclose(f);
}

static sticks_t autopilot(game_t *g, sim_t *s) {
    return g->mode == LANDING ? landing_autopilot(&g->land, s) : g->mode == CHASE ? chase_autopilot(&g->chase, s) : sim_autopilot(s, &g->w);
}

static void draw(render_t *r, screen_t *sc, game_t *g, const looks_t *looks, const sim_t *s, const camera_t *c, tri_t *more) {
    const world_t *w = &g->w;
    int n = world_shadow(&looks->quad, w->land, s->p, &s->m, more);
    v3 at;
    m3 lies;
    n += world_movers(w, s->lap, more + n);
    if (g->mode == SHOOTER) n += combat_tris(&g->fight, &looks->foes, w->land, c->p, &c->m, more + n);
    if (g->mode == LANDING) n += landing_tris(&g->land, w->land, s->p, c->p, &c->m, more + n);
    if (g->mode == CHASE) n += chase_tris(&g->chase, &looks->car, c->p, &c->m, more + n);
    /* the best lap is this very one: its ghost a little ahead, as if it had been faster */
    if (g->mode == RACE && s->running && race_ghost(&g->race, s->lap + 0.45f, &at, &lies)) {
        world_place(&looks->quad, at, &lies, more + n);
        n += looks->quad.tris;
        n += world_shadow(&looks->quad, w->land, at, &lies, more + n);
    }
    render_frame(r, w, c, g->mode == RACE ? s->next : -1, more, n, &(target_t){ frame, frame + TG_UI_W * TG_UI_H, TG_UI_W, &sc->over }, 2);
}

/* shots <folder> [every]: the pictures as raw NV12 frames; with every, one each so many seconds, to choose from */
int main(int argc, char **argv) {
    const float every = argc > 2 ? (float)atof(argv[2]) : 0;
    dir = argv[1];
    screen_t sc = { .ui = tg_ui_open_canvas("shots") };
    assert(argc > 1 && sc.ui && !overlay_new(&sc.over, tg_ui_pixels(sc.ui)));
    render_t *r = render_new(8);
    looks_t looks;
    assert(r && !world_quad(&looks.quad, WORLD_GHOST) && !world_car(&looks.car) && !combat_models(&looks.foes));
    tri_t *more = malloc((3 * (size_t)looks.quad.tris + 16 * WORLD_MOVER_TRIS + COMBAT_TRIS + LANDING_TRIS + CHASE_TRIS) * sizeof *more);
    const tune_t t = SIM_PILOT_TUNE;
    for (size_t j = 0; j < sizeof SHOT / sizeof *SHOT; j++) {
        game_t g = { 0 };
        assert(more && !game_open(&g, r, SHOT[j].race, SHOT[j].mode));
        sim_t s = { .free = g.mode == LANDING || g.mode == CHASE };
        sim_reset(&s);
        if (g.mode == RACE) {                                   /* a lap to have a best one, then once more */
            while (!s.laps) { const sticks_t in = sim_autopilot(&s, &g.w); sim_step(&s, &g.w, &t, &in); race_watch(&g.race, &s); }
            memset(&s, 0, sizeof s);
            sim_reset(&s);
        }
        if (g.mode == SHOOTER) { g.fight.seed = 99 + (uint32_t)g.n; g.fight.wave = 5; }        /* later waves show more */
        news_t news = { 0 };
        reading_t rd = { 0 };
        int64_t us = 1000000, split_at = 0;
        int passed = g.race.passed, k = 0;
        for (float at = 0; at < (every > 0 ? 60 : SHOT[j].at + 5); at += 0.017f, us += 17000) {
            sticks_t in = { 0 };
            for (int i = 0; i < 17; i++) {
                if (g.mode == LANDING) { landing_tick(&g.land); s.deck = g.land.deck; s.decks = g.land.decks; }
                in = autopilot(&g, &s);
                sim_step(&s, &g.w, &t, &in);
                if (g.mode == RACE) race_watch(&g.race, &s);
            }
            const camera_t c = render_camera(s.p, &s.m, FS_RAD(g.mode == LANDING ? -35 : 15), FS_RAD(110));
            if (g.mode == SHOOTER) combat_step(&g.fight, &g.w, &(gunner_t){ s.p, s.v, c.m, 0, 1, s.armed && !s.landed, s.crashed, 1 }, 0.017f);
            if (g.mode == LANDING) landing_step(&g.land, &s, 0.017f);
            if (g.mode == CHASE) chase_step(&g.chase, &s, c.m.f, 0.017f);
            overlay_begin(&sc.over);
            read_off(&rd, &g.w, &s, &in, g.chase.far, us);
            flight(&sc, &s, &in, &rd, 60, g.mode == SHOOTER && g.fight.aimed >= 0);
            if (g.mode == RACE) {
                laps(&sc, &s, &g.race, &g.w, &rd);
                if (g.race.passed != passed) { passed = g.race.passed; split_at = us; }
                if (split_at && us - split_at < 2500000 && s.running) split(&sc, &g.race, &g.w);
            } else if (g.mode == SHOOTER) battle(&sc, &g.fight, &s, &news, us);
            else if (g.mode == LANDING) pads(&sc, &g.land, &s, &rd.s, &news, us);
            else pursuit(&sc, &g.chase, &s, rd.far);
            overlay_end(&sc.over);
            const float now = g.mode == RACE ? s.lap : at;
            if (now < (every > 0 ? every * (float)(k + 1) : SHOT[j].at) || (g.mode == RACE && !s.running)) continue;
            char name[64];
            snprintf(name, sizeof name, every > 0 ? "%s-%03d" : "%s", SHOT[j].file, (int)(every * (float)(k + 1) * 10 + 0.5f));
            draw(r, &sc, &g, &looks, &s, &c, more);
            write_out(name);
            k++;
            if (every <= 0) break;
        }
        game_free(&g);
    }
    return 0;
}
