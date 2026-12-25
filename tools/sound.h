// SPDX-License-Identifier: AGPL-3.0-or-later
/* The video's sound, all of it computed: the music, bar by bar as the storyboard asks, the quad's motors, and what
 * happens in the picture. */
#ifndef FS_SOUND_H
#define FS_SOUND_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 48000
#define BPM 150
#define BEAT (RATE * 60 / BPM)
#define TAU 6.2831853f

enum { PART_INTRO, PART_DRIVE, PART_BREAK, PART_CALM, PART_CHASE, PART_FULL, PART_END };        /* a bar's music */
enum { SOUND_GATE, SOUND_SHOT, SOUND_BOOM, SOUND_HURT, SOUND_LANDED };

typedef struct { float *l, *r, *duck; int n; uint32_t seed; } mix_t;

static float hiss(mix_t *m) { m->seed = m->seed * 1664525u + 1013904223u; return (float)(int32_t)m->seed / 2147483648.0f; }
static float hz(float note) { return 440 * powf(2, (note - 69) / 12); }
static void put(mix_t *m, int at, float v, float pan) {
    if (at < 0 || at >= m->n) return;
    m->l[at] += v * (1 - pan);
    m->r[at] += v * (1 + pan);
}

static void kick(mix_t *m, int at, float loud) {
    float turn = 0;
    for (int i = 0; i < RATE * 3 / 10; i++) {
        const float t = (float)i / RATE;
        turn += (46 + 170 * expf(-t * 38)) / RATE;
        put(m, at + i, loud * tanhf(1.8f * sinf(TAU * turn)) * expf(-t * 11), 0);
    }
    for (int i = 0; i < BEAT * 3 / 4 && at + i < m->n; i++) m->duck[at + i] = fminf(m->duck[at + i], 0.25f + 0.75f * (float)i / (BEAT * 0.75f));
}
/* Noise that dies away, the low part left out; tone: a drum's under it */
static void hit_noise(mix_t *m, int at, float loud, float fall, float bright, float tone, float pan) {
    float low = 0;
    for (int i = 0; i < (int)(RATE * 6 / fall); i++) {
        const float t = (float)i / RATE, x = hiss(m);
        low += (x - low) * bright;
        put(m, at + i, loud * ((x - low) * expf(-t * fall) + (tone > 0 ? 0.9f * sinf(TAU * tone * t) * expf(-t * fall * 1.6f) : 0)), pan);
    }
}
/* Two saws slightly apart through a filter that closes */
static void note(mix_t *m, int at, int n, float pitch, float loud, float open, float fall, float pan, int ducks) {
    float a = 0, b = 0.37f, y = 0, z = 0;
    const float f = hz(pitch) / RATE;
    for (int i = 0; i < n + RATE / 50; i++) {
        const float t = (float)i / RATE, cut = clampf(open * expf(-t * fall) + 0.015f, 0, 0.9f);
        a += f * 1.004f; b += f * 0.996f; a -= floorf(a); b -= floorf(b);
        y += (a + b - 1 - y) * cut;
        z += (y - z) * cut;
        const float env = fminf(1, (float)i / 120) * (i < n ? 1 : 1 - (float)(i - n) / (RATE / 50));
        const int k = at + i;
        if (k >= 0 && k < m->n) put(m, k, loud * z * env * (ducks ? m->duck[k] : 1), pan);
    }
}
static void riser(mix_t *m, int from, int n) {
    float low = 0;
    for (int i = 0; i < n; i++) {
        const float t = (float)i / (float)n, x = hiss(m);
        low += (x - low) * (0.02f + 0.5f * t * t);
        put(m, from + i, 0.22f * t * t * low * 2, 0.4f * sinf(TAU * 3 * t));
    }
}

/* part: what each bar is; first the drums, as the rest gives way to the kick */
static void music(mix_t *m, const int *part, int bars) {
    static const int ROOT[4] = { 41, 37, 44, 39 }, THIRD[4] = { 3, 4, 4, 4 };         /* F minor, D flat, A flat, E flat */
    for (int b = 0; b < bars; b++) {
        const int p = part[b], at = b * 4 * BEAT, six = BEAT / 4, last = b + 1 == bars || part[b + 1] != p;
        if (!b || part[b - 1] != p) hit_noise(m, at, 0.20f, 1.6f, 0.5f, 0, 0);
        if (last && b + 1 < bars) riser(m, at, 4 * BEAT);
        for (int k = 0; k < 16; k++) {
            const int t = at + k * six, fill = last && k >= 12 && p != PART_END;
            const int four = p == PART_DRIVE || p == PART_CHASE || p == PART_FULL;
            if (four ? k % 4 == 0 && !fill : p == PART_BREAK ? k == 0 || k == 6 || k == 10 : !k) kick(m, t, p == PART_CALM || p == PART_INTRO ? 0.45f : 0.62f);
            if ((four || p == PART_BREAK) && (k == 4 || k == 12)) hit_noise(m, t, 0.30f, 20, 0.35f, 185, 0);
            if (p == PART_BREAK && (k == 7 || k == 9)) hit_noise(m, t, 0.08f, 34, 0.35f, 185, 0.2f);
            if (fill) hit_noise(m, t, 0.12f + 0.05f * (float)(k - 12), 26, 0.3f, 200 + 20 * (float)(k - 12), 0);
            if (four && k % 4 == 2) hit_noise(m, t, 0.12f, 24, 0.8f, 0, 0.15f);
            if (p == PART_BREAK || four) hit_noise(m, t, k % 2 ? 0.035f : 0.06f, 70, 0.85f, 0, k % 2 ? -0.3f : 0.3f);
            if (p == PART_CALM && k % 4 == 2) hit_noise(m, t, 0.05f, 50, 0.85f, 0, 0.3f);
        }
    }
    for (int b = 0; b < bars; b++) {
        const int p = part[b], at = b * 4 * BEAT, six = BEAT / 4, c = b % 4, end = p == PART_END;
        const int chord[5] = { 0, THIRD[c], 7, 12, 12 + THIRD[c] };
        const float root = (float)ROOT[c];
        for (int i = 0; i < 4; i++)                     /* the chord */
            note(m, at, 4 * BEAT, root + 12 + (float)chord[i], p == PART_BREAK ? 0.035f : p == PART_CALM || end ? 0.085f : 0.055f, p == PART_CALM ? 0.12f : 0.2f, end ? 0.5f : 0.1f, i % 2 ? 0.6f : -0.6f, 1);
        for (int k = 0; k < 16 && !end; k++) {
            const int t = at + k * six;
            const float hop = p == PART_BREAK && (k == 3 || k == 11) ? 12 : 0;
            if (p == PART_DRIVE || p == PART_FULL ? k % 4 != 0 : p == PART_CHASE ? 1 : p == PART_BREAK ? k % 8 == 0 || k % 8 == 3 || k % 8 == 6 : k == 0)
                note(m, t, p == PART_CALM || p == PART_INTRO ? 12 * six : six * 4 / 5, root - (p == PART_CHASE && k % 2 ? 0 : 12) + hop, 0.34f, 0.16f, 9, 0, 1);
            if (p == PART_BREAK && k % 2) continue;
            const float up = p == PART_FULL ? 36 : p == PART_CALM ? 36 : 24;
            for (int echo = 0; echo < 3; echo++)        /* the run of notes, and its echo */
                note(m, t + echo * 3 * six, six, root + up + (float)chord[(k * 3 + b) % 5], (p == PART_FULL ? 0.085f : p == PART_INTRO ? 0.05f : 0.065f) / (float)(1 + 2 * echo), 0.42f, 16, echo % 2 ? 0.7f : -0.5f, p != PART_CALM);
        }
        if (p == PART_FULL) {                           /* a tune over it, in long notes */
            static const int TUNE[4][3] = { { 24, 31, 27 }, { 28, 24, 31 }, { 24, 28, 31 }, { 31, 28, 24 } };
            for (int i = 0; i < 3; i++) note(m, at + i * 6 * six, (i == 2 ? 4 : 6) * six, root + 12 + (float)TUNE[c][i], 0.10f, 0.3f, 1.5f, 0, 1);
        }
    }
}

static void event(mix_t *m, int at, int kind) {
    if (kind == SOUND_GATE) for (int i = 0; i < 2; i++) note(m, at + i * RATE / 18, RATE / 14, i ? 84 : 77, 0.13f, 0.6f, 14, 0, 0);
    if (kind == SOUND_BOOM) { hit_noise(m, at, 0.34f, 7, 0.04f, 62, 0); hit_noise(m, at, 0.20f, 12, 0.5f, 0, 0); }
    if (kind == SOUND_HURT) note(m, at, RATE / 5, 32, 0.4f, 0.5f, 5, 0, 0);
    if (kind == SOUND_LANDED) for (int i = 0; i < 4; i++) note(m, at + i * RATE / 16, RATE / 5, (float[]){ 77, 80, 84, 89 }[i], 0.16f, 0.6f, 8, 0, 0);
    if (kind == SOUND_SHOT) {
        float turn = 0;
        for (int i = 0; i < RATE / 14; i++) { const float t = (float)i / RATE; turn += (300 + 2100 * expf(-t * 45)) / RATE; put(m, at + i, 0.09f * sinf(TAU * turn) * expf(-t * 40), 0); }
    }
}

/* thrust 0..1 and speed in m/s, a value each frame: four propellers and the air */
static void motors(mix_t *m, const float *thrust, const float *speed, int frames, int fps) {
    float turn[4] = { 0 }, t = 0, v = 0, low = 0;
    for (int i = 0; i < m->n; i++) {
        const int f = (int)((int64_t)i * fps / RATE);
        if (f >= frames) return;
        t += (thrust[f] - t) * 0.0009f;
        v += (speed[f] - v) * 0.0006f;
        const float level = 0.018f + 0.075f * t;
        for (int k = 0; k < 4; k++) {
            turn[k] += (110 + 520 * sqrtf(fmaxf(t, 0))) * (1 + 0.013f * (float)k) / RATE;
            turn[k] -= floorf(turn[k]);
            const float x = TAU * turn[k];
            if (v > 0.02f || t > 0.02f) put(m, i, level * (sinf(x) + 0.55f * sinf(2 * x) + 0.4f * sinf(3 * x) + 0.2f * sinf(5 * x)) * 0.5f, k % 2 ? 0.4f : -0.4f);
        }
        low += (hiss(m) - low) * (0.03f + 0.006f * v);
        put(m, i, 0.008f * v * low, 0);
    }
}

static int sound_write(const mix_t *m, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    for (int i = 0; i < m->n; i++) {
        const float end = fminf(1, (float)(m->n - i) / (RATE * 1.2f));
        const float s[2] = { tanhf(1.15f * m->l[i]) * end, tanhf(1.15f * m->r[i]) * end };
        fwrite(s, sizeof s, 1, f);
    }
    return fclose(f);
}
#endif
