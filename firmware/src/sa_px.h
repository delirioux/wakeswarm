/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 delirioux
 *
 * Overfall FM – a track's sound edited as Overfall's SOUND pages (of_params.h): per engine, rows of four parameters
 * (ANALOG: OSC, CHARACTER, FILTER, FILTER ENV, AMP ENV; FM: ALGO, RATIOS, LEVELS, DECAYS, SUSTAINS, AMP; PHYSICAL: TONE,
 * TOUCH, ENVELOPE; WAVETABLE: TONE, MOTION, FILTER, AMP ENV; TAPE: TAPE, AMP). Overfall's lane settings (VOICES, TIE,
 * the lane's GLIDE, TONE) are not here: Overfall FM has no lanes.
 * A parameter is kept as a byte (sa_px.v, by its number in its engine's list): 0 the sound's own value, 1..255 the
 * edited one over its range (a ratio in sixteenths, semitones whole, a time or a frequency on a curve). The engine
 * (sa_ofsynth.c) maps the same numbers to its patch's fields; the screen (sa_ui.c) shows and turns them.
 */
#ifndef SA_PX_H
#define SA_PX_H
#include <stdint.h>

enum { PXU_PCT, PXU_HZ, PXU_S, PXU_ST, PXU_CT, PXU_X, PXU_ENUM, PXU_OCT, PXU_BI, PXU_P };
typedef struct { const char *name; uint8_t unit; float lo, hi; const char *const *names; } sa_pxd;
typedef struct { const char *title; int8_t p[4]; } sa_pxrow;   /* (p: the parameters' numbers, -1 none) */
#define SA_PX_N 22                                  /* the most parameters an engine has (FM 21) */

static const char *const PX_WAVE[4] = {"SAW", "SQUARE", "TRI", "SINE"};   /* (TRI: a card's width) */
static const char *const PX_ALGO[4] = {"CHAIN", "2 PAIRS", "3 TO 1", "1 TO 3"};   /* (SOUND EDIT draws them) */
static const char *const PX_PMT[17] = {"STRING", "BLOWN", "MARIMBA", "VIBES", "BELL", "KALIMBA", "RAIN", "DROPS",
                                       "FALLS", "THUNDER", "SLEIGH", "HANDBELL", "CHURCH", "CELESTA", "E-GUITAR",
                                       "AMP GUITAR", "SCRATCH"};
static const char *const PX_WT[8] = {"BASIC", "PULSE", "VOWEL", "DIGITAL", "ORGAN", "GLASS", "SYNC", "GROWL"};
static const char *const PX_ME[4] = {"STRINGS", "FLUTE", "CHOIR", "BRASS"};
static const char *const PX_ONOFF[2] = {"OFF", "ON"};

/* ANALOG: the order of ofs_an's fields as sa_ofsynth.c maps them */
static const sa_pxd PXD_AN[] = {
    {"WAVE 1", PXU_ENUM, 0, 3, PX_WAVE}, {"WAVE 2", PXU_ENUM, 0, 3, PX_WAVE}, {"BLEND", PXU_PCT, 0, 1, 0},
    {"TUNE 2", PXU_ST, -24, 24, 0}, {"DETUNE", PXU_CT, 0, 50, 0}, {"NOISE", PXU_PCT, 0, 1, 0},
    {"GLIDE", PXU_S, 0, 1, 0}, {"CUTOFF", PXU_HZ, 40, 18000, 0}, {"RESO", PXU_PCT, 0, 1, 0},
    {"DRIVE", PXU_PCT, 0, 1, 0}, {"ENV>F", PXU_OCT, 0, 6, 0},
    {"ATTACK", PXU_S, 0.001f, 4, 0}, {"DECAY", PXU_S, 0.01f, 4, 0}, {"SUSTAIN", PXU_PCT, 0, 1, 0},
    {"RELEASE", PXU_S, 0.01f, 6, 0},
    {"ATTACK", PXU_S, 0.001f, 4, 0}, {"DECAY", PXU_S, 0.01f, 4, 0}, {"SUSTAIN", PXU_PCT, 0, 1, 0},
    {"RELEASE", PXU_S, 0.01f, 6, 0}};
static const sa_pxrow PXR_AN[] = {{"OSC", {0, 1, 2, 3}}, {"CHARACTER", {4, 5, 6, -1}}, {"FILTER", {7, 8, 9, 10}},
                                  {"FILTER ENV", {11, 12, 13, 14}}, {"AMP ENV", {15, 16, 17, 18}}};
/* FM */
static const sa_pxd PXD_FM[] = {
    {"ALGO", PXU_ENUM, 0, 3, PX_ALGO}, {"FEEDBK", PXU_PCT, 0, 1, 0}, {"VEL>BRT", PXU_PCT, 0, 1, 0},
    {"OP 1", PXU_X, 0.25f, 16, 0}, {"OP 2", PXU_X, 0.25f, 16, 0}, {"OP 3", PXU_X, 0.25f, 16, 0}, {"OP 4", PXU_X, 0.25f, 16, 0},
    {"OP 1", PXU_PCT, 0, 1, 0}, {"OP 2", PXU_PCT, 0, 1, 0}, {"OP 3", PXU_PCT, 0, 1, 0}, {"OP 4", PXU_PCT, 0, 1, 0},
    {"OP 1", PXU_S, 0.01f, 8, 0}, {"OP 2", PXU_S, 0.01f, 8, 0}, {"OP 3", PXU_S, 0.01f, 8, 0}, {"OP 4", PXU_S, 0.01f, 8, 0},
    {"OP 1", PXU_PCT, 0, 1, 0}, {"OP 2", PXU_PCT, 0, 1, 0}, {"OP 3", PXU_PCT, 0, 1, 0}, {"OP 4", PXU_PCT, 0, 1, 0},
    {"ATTACK", PXU_S, 0.001f, 4, 0}, {"RELEASE", PXU_S, 0.01f, 6, 0}};
static const sa_pxrow PXR_FM[] = {{"ALGO", {0, 1, 2, -1}}, {"RATIOS", {3, 4, 5, 6}}, {"LEVELS", {7, 8, 9, 10}},
                                  {"DECAYS", {11, 12, 13, 14}}, {"SUSTAINS", {15, 16, 17, 18}}, {"AMP", {19, 20, -1, -1}}};
/* PHYSICAL */
static const sa_pxd PXD_PM[] = {
    {"MODEL", PXU_ENUM, 0, 16, PX_PMT}, {"BRIGHT", PXU_PCT, 0, 1, 0}, {"BODY", PXU_PCT, 0, 1, 0},
    {"HARD", PXU_PCT, 0, 1, 0}, {"DETUNE", PXU_P, 0, 10, 0}, {"VIBRATO", PXU_PCT, 0, 1, 0},
    {"RING", PXU_S, 0.05f, 12, 0}, {"RELEASE", PXU_S, 0.01f, 6, 0}};
static const sa_pxrow PXR_PM[] = {{"TONE", {0, 1, 2, -1}}, {"TOUCH", {3, 4, 5, -1}}, {"ENVELOPE", {6, 7, -1, -1}}};
/* WAVETABLE */
static const sa_pxd PXD_WT[] = {
    {"TABLE", PXU_ENUM, 0, 7, PX_WT}, {"POS", PXU_PCT, 0, 1, 0}, {"DETUNE", PXU_CT, 0, 50, 0},
    {"SWEEP", PXU_BI, -1, 1, 0}, {"TIME", PXU_S, 0.01f, 8, 0}, {"LFO", PXU_HZ, 0.05f, 12, 0},
    {"DEPTH", PXU_PCT, 0, 1, 0}, {"CUTOFF", PXU_HZ, 40, 18000, 0}, {"RESO", PXU_PCT, 0, 1, 0},
    {"ENV>F", PXU_OCT, 0, 6, 0},
    {"ATTACK", PXU_S, 0.001f, 4, 0}, {"DECAY", PXU_S, 0.01f, 4, 0}, {"SUSTAIN", PXU_PCT, 0, 1, 0},
    {"RELEASE", PXU_S, 0.01f, 6, 0}};
static const sa_pxrow PXR_WT[] = {{"TONE", {0, 1, 2, -1}}, {"MOTION", {3, 4, 5, 6}}, {"FILTER", {7, 8, 9, -1}},
                                  {"AMP ENV", {10, 11, 12, 13}}};
/* TAPE (Overfall's tape keys) */
static const sa_pxd PXD_ME[] = {
    {"TAPE", PXU_ENUM, 0, 3, PX_ME}, {"TONE", PXU_PCT, 0, 1, 0}, {"WOBBLE", PXU_PCT, 0, 1, 0},
    {"AGE", PXU_PCT, 0, 1, 0}, {"ATTACK", PXU_S, 0.004f, 2, 0}, {"TAPE END", PXU_S, 0, 12, 0},
    {"RELEASE", PXU_S, 0.01f, 4, 0}, {"VELOCITY", PXU_ENUM, 0, 1, PX_ONOFF}};
static const sa_pxrow PXR_ME[] = {{"TAPE", {0, 1, 2, 3}}, {"AMP", {4, 5, 6, 7}}};

#define PX_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
/* an engine's (0 ANALOG .. 4 TAPE) parameters and rows; 0: none */
static inline const sa_pxd *sa_px_list(int e, int *n)
{
    switch (e) {
    case 0: *n = PX_LEN(PXD_AN); return PXD_AN;
    case 1: *n = PX_LEN(PXD_FM); return PXD_FM;
    case 2: *n = PX_LEN(PXD_PM); return PXD_PM;
    case 3: *n = PX_LEN(PXD_WT); return PXD_WT;
    case 4: *n = PX_LEN(PXD_ME); return PXD_ME;
    default: *n = 0; return 0;
    }
}
static inline const sa_pxrow *sa_px_rows(int e, int *n)
{
    switch (e) {
    case 0: *n = PX_LEN(PXR_AN); return PXR_AN;
    case 1: *n = PX_LEN(PXR_FM); return PXR_FM;
    case 2: *n = PX_LEN(PXR_PM); return PXR_PM;
    case 3: *n = PX_LEN(PXR_WT); return PXR_WT;
    case 4: *n = PX_LEN(PXR_ME); return PXR_ME;
    default: *n = 0; return 0;
    }
}
_Static_assert(PX_LEN(PXD_FM) <= SA_PX_N && PX_LEN(PXD_AN) <= SA_PX_N, "the edits' bytes");

/* a byte's value (1..255; the curve by unit) and the byte nearest a value */
static inline float sa_px_pow2(float x)              /* 2^x, no libc */
{
    int i = (int)(x >= 0 ? x : x - 1.0f);
    float f = x - (float)i, r = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0096181f)));
    for (; i > 0; --i) r *= 2.0f;
    for (; i < 0; ++i) r *= 0.5f;
    return r;
}
static inline float sa_px_log2(float x)              /* log2, x > 0 */
{
    int e = 0;
    while (x >= 2.0f) { x *= 0.5f; ++e; }
    while (x < 1.0f) { x *= 2.0f; --e; }
    float y = (x - 1.0f) / (x + 1.0f), y2 = y * y;
    return (float)e + 2.8853901f * y * (1.0f + y2 * (0.3333333f + y2 * (0.2f + y2 * 0.1428571f)));
}
static inline float sa_px_val(const sa_pxd *d, int b)
{
    if (b < 1) b = 1;
    if (b > 255) b = 255;
    float t = (float)(b - 1) / 254.0f;
    switch (d->unit) {
    case PXU_ENUM: case PXU_ST: {
        float v = d->lo + (float)(b - 1);
        return v > d->hi ? d->hi : v;
    }
    case PXU_X: {
        float v = d->lo + (float)(b - 1) / 16.0f;
        return v > d->hi ? d->hi : v;
    }
    case PXU_S: case PXU_HZ:
        if (d->lo <= 0.0f) return d->hi * t * t;
        return d->lo * sa_px_pow2(t * sa_px_log2(d->hi / d->lo));
    default: return d->lo + t * (d->hi - d->lo);
    }
}
static inline int sa_px_byte(const sa_pxd *d, float v)
{
    float t;
    if (v < d->lo) v = d->lo;
    if (v > d->hi) v = d->hi;
    switch (d->unit) {
    case PXU_ENUM: case PXU_ST: return 1 + (int)(v - d->lo + 0.5f);
    case PXU_X: return 1 + (int)((v - d->lo) * 16.0f + 0.5f);
    case PXU_S: case PXU_HZ:
        if (d->lo <= 0.0f) {
            float q = v / d->hi, s = q;                /* (the square root, by Newton) */
            for (int i = 0; i < 12 && s > 0.0f; ++i) s = 0.5f * (s + q / s);
            t = s;
        } else t = sa_px_log2(v / d->lo) / sa_px_log2(d->hi / d->lo);
        break;
    default: t = d->hi > d->lo ? (v - d->lo) / (d->hi - d->lo) : 0.0f;
    }
    int b = 1 + (int)(t * 254.0f + 0.5f);
    return b < 1 ? 1 : b > 255 ? 255 : b;
}
/* the most a byte goes to (an enum, semitones, a ratio: their last step) */
static inline int sa_px_top(const sa_pxd *d)
{
    switch (d->unit) {
    case PXU_ENUM: case PXU_ST: return 1 + (int)(d->hi - d->lo + 0.5f);
    case PXU_X: return 1 + (int)((d->hi - d->lo) * 16.0f + 0.5f);
    default: return 255;
    }
}
#endif
