/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 delirioux */
/* WakeSwarm: the swarm's sound. Plain C without hardware access (tests/ws_test.c runs it on a computer).
 * Every voice is one of Overfall's synths (of_synth.c). The swarm's voices each rest on a spread of pitches; one sounds for a
 * while on the note of the chord nearest to it, lets go, and comes back later, so the swarm breathes. A new chord: those
 * that sound glide to it. The player's own notes are up to five voices beside them, with a sound of their own.
 * Every buffer fixed, nothing allocated. ws_render runs in the audio interrupt, the rest of the interface is single words
 * written by one side. */
#include <stdint.h>
#include "of_synth.c"

#define WS_MAXV 12u
#define WS_KEYV 5u
#define WS_Q 65536                       /* a semitone */
#define WS_STEP 169u                     /* blocks of 32 samples in a sixteenth at 122 BPM */
#define WS_IDLE_BLOCKS 165441u           /* two minutes without a key */
#define WS_DOZE_BLOCKS 68934u            /* then 50 s of falling asleep */
#define WS_CUT_BLOCKS 5515u              /* PLAY: the same in 4 s */
#define WS_FADE 10u                      /* blocks a voice with the sound before this one fades out in */

enum { WK_SWARM, WK_WILD, WK_LIGHTS, WK_BRIGHT, WK_N };

/* of_synth.c runs from RAM, out of reach of a direct call from the flash: through a pointer the compiler cannot see through */
static __typeof__(&ofs_start) volatile ws_of_start = ofs_start;
static __typeof__(&ofs_let_go) volatile ws_of_let_go = ofs_let_go;
static __typeof__(&ofs_run) volatile ws_of_run = ofs_run;
static __typeof__(&ofs_tick) volatile ws_of_tick = ofs_tick;

/* ---- the sounds offered, Overfall's by name: the swarm's (slow ones that swell, then short ones that fall like rain), and
 * those for the keys ---- */
typedef struct { const char *name; uint8_t rain; } ws_sound;
static const ws_sound WS_SWARM[] = {
    {"WARM BLANKET", 0}, {"SILK STRINGS", 0}, {"VELVET HUM", 0}, {"REEL CHOIR", 0}, {"CANDLELIGHT", 0}, {"REEL STRINGS", 0},
    {"BREATH", 0}, {"JUNO PAD", 0}, {"REEL FLUTE", 0}, {"CHOIR", 0}, {"MORNING MIST", 0}, {"DREAMY PAD TAPE", 0},
    {"CLOUD PAD", 0}, {"HONEY PAD", 0}, {"WIND CHOIR", 0}, {"DEEP CALM", 0}, {"WARM PAD GLASS", 0}, {"LATE NIGHT", 0},
    {"NYLON", 1}, {"HARP", 1}, {"TINE PIANO", 1}, {"WARM PLUCK SAW", 1}, {"MARIMBA", 1}, {"WARM KEYS TAPE", 1},
    {"DREAMY PLUCK PLUCKED", 1}, {"SATIN KEYS", 1}};
static const ws_sound WS_KEYS[] = {
    {"TINE PIANO", 0}, {"WARM KEYS", 0}, {"SATIN KEYS", 0}, {"REEL FLUTE", 0}, {"SOFT LEAD", 0}, {"NYLON", 0}, {"BUTTER LEAD", 0},
    {"GRAND PIANO", 0}, {"DX ELECTRIC", 0}, {"WOODEN FLUTE", 0}, {"REEL BRASS", 0}, {"HARP", 0}, {"CREAMY SAW", 0}, {"CLARINET", 0},
    {"WARM PLUCK SAW", 0}, {"POLY STAB", 0}, {"GOSPEL ORGAN", 0}, {"DREAMY KEYS TAPE", 0}, {"SOFT SQUARE", 0}, {"MARIMBA", 0}};
#define WS_NSWARM (sizeof WS_SWARM / sizeof WS_SWARM[0])
#define WS_NKEYS (sizeof WS_KEYS / sizeof WS_KEYS[0])
#define OFS(n, ...) n,
#define OFSX(n, ...) n,
static const char *const WS_OF_NAME[] = {
#include "of_sounds.inc"
#include "of_sounds_port.inc"
};
#undef OFS
#undef OFSX
_Static_assert(sizeof WS_OF_NAME / sizeof WS_OF_NAME[0] == sizeof OFS_PATCH / sizeof OFS_PATCH[0], "a name a sound");
static int32_t ws_find(const char *s)
{
    uint32_t i, k;
    for (i = 0; i < (uint32_t)OFS_NPATCH; i++) {
        for (k = 0; s[k] && s[k] == WS_OF_NAME[i][k]; k++)
            ;
        if (s[k] == WS_OF_NAME[i][k]) return (int32_t)i;
    }
    return -1;
}

typedef struct { int32_t cur, tgt, base, glide, det; uint32_t life; uint16_t wait; uint8_t fade; float gl, gr; } ws_voice;

static struct {
    ws_voice v[WS_MAXV];
    uint8_t kfade[WS_KEYV];
    uint32_t rng;
    uint32_t quiet, step;                /* blocks since a key was down (stops counting at the limit); to the next stir */
    uint32_t doze, doze_len;             /* blocks into falling asleep; 0 = awake */
    int32_t climb;
    float amp, bright;                   /* the swarm's level and Overfall's BRIGHT, smoothed */
    uint16_t pcs;                        /* the chord's pitch classes, bit 0 = C */
    uint8_t root;                        /* the lowest one's */
    uint8_t asleep, tense;
    uint16_t recent[6];                  /* the last notes pressed, newest first: note + 1 */
    volatile uint32_t woke;              /* counts: the picture's bursts (wraps; only differences are read) */
    volatile uint32_t nv;                /* voices, 4 .. 12 */
    uint32_t nv_was;
    volatile uint8_t knob[WK_N];         /* 0 .. 100 */
    volatile uint8_t sound, ksound;      /* WS_SWARM's, WS_KEYS' */
    int16_t pid[WS_NSWARM], kpid[WS_NKEYS];
    uint32_t rpos[8];
    int32_t rlp[4];
} ws;
static ofs_voice_t ws_vo[WS_MAXV] WS_POOL, ws_ko[WS_KEYV] WS_POOL;

/* the room: four short all-passes blur what goes in, four long lines carry it round */
static const uint16_t WS_RLEN[8] = {3001, 3593, 4211, 4801, 149, 211, 379, 463};
static const uint16_t WS_ROFS[8] = {0, 3001, 6594, 10805, 15606, 15755, 15966, 16345};
static int32_t ws_rv[16808] WS_POOL;     /* Q4 */

static uint32_t ws_rand(void)
{
    uint32_t x = ws.rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return ws.rng = x;
}
static int32_t ws_clamp(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : x > hi ? hi : x; }

static void ws_spread(uint32_t n)        /* the voices' resting pitches, MIDI 41 .. 86, whatever their number */
{
    uint32_t i;
    ws.nv_was = n;
    for (i = 0; i < WS_MAXV; i++)
        ws.v[i].base = 41 * WS_Q + (int32_t)(i % n) * (45 * WS_Q / (int32_t)(n - 1u));
}

static int32_t ws_near(int32_t base, uint32_t pcs)     /* the note of those nearest to a resting pitch */
{
    int32_t b = (base + WS_Q / 2) / WS_Q, d;
    if (b < 48) pcs = 1u << ws.root;     /* (down there the chord's lowest alone: no mud) */
    for (d = 0; d < 12; d++) {
        if ((pcs >> ((b + d) % 12)) & 1u) return b + d;
        if ((pcs >> ((b - d + 120) % 12)) & 1u) return b - d;
    }
    return b;
}
/* the chord with a fifth on each of its notes, where that is no neighbour of one: C major brings a D, C minor a B flat. Wild,
 * and still in tune */
static uint32_t ws_wide(void)
{
    uint32_t i, w = ws.pcs;
    for (i = 0; i < 12u; i++) {
        uint32_t c = (i + 7u) % 12u;
        if (((ws.pcs >> i) & 1u) && !((ws.pcs >> ((c + 1u) % 12u)) & 1u) && !((ws.pcs >> ((c + 11u) % 12u)) & 1u)) w |= 1u << c;
    }
    return w;
}

static int32_t ws_wild(void)             /* 0 .. 256: how loose the swarm is */
{
    int32_t w = (int32_t)ws.knob[WK_WILD] * 256 / 100;
    if (ws.tense) w += 60 + ws.climb / (WS_Q / 12);
    return w > 256 ? 256 : w;
}

static void ws_aim(uint32_t i, int32_t tgt, int32_t glide, uint32_t wait)
{
    ws.v[i].tgt = tgt;
    ws.v[i].glide = glide;
    ws.v[i].wait = (uint16_t)wait;
}
static void ws_land(int32_t glide)       /* everyone to the chord, not quite together */
{
    uint32_t i;
    for (i = 0; i < WS_MAXV; i++)
        ws_aim(i, ws_near(ws.v[i].base, ws.pcs) * WS_Q, glide, ws_rand() % 90u);
}
static void ws_stir(void)                /* some of them move to another note of it, the wilder the more and the further */
{
    int32_t w = ws_wild();
    uint32_t i, wide = ws_wide();
    if (ws.asleep || w < 10) return;
    for (i = 0; i < WS_MAXV; i++)
        if ((int32_t)(ws_rand() % 1024u) < w) {
            int32_t off = ((int32_t)(ws_rand() % 25u) - 12) * WS_Q / 256 * w, b = ws_clamp(ws.v[i].base + off, 40 * WS_Q, 91 * WS_Q);
            ws_aim(i, ws_near(b, w > 90 ? wide : ws.pcs) * WS_Q, 60 + w / 2, 0);
        }
}

static void ws_wake(void)
{
    if (ws.asleep || ws.doze) ws.woke++;
    ws.asleep = 0;
    ws.doze = 0;
    ws.quiet = 0;
}

static void ws_chord(void)               /* from the keys held, else the last ones pressed */
{
    uint32_t i, n = 0, low = 0;
    uint16_t pcs = 0;
    for (i = 0; i < 6u && n < 4u; i++) {
        uint32_t c = ws.recent[i] ? (ws.recent[i] - 1u) % 12u : 12u;
        uint32_t side = c < 12u ? (1u << ((c + 1u) % 12u)) | (1u << ((c + 11u) % 12u)) : 0u;
        if (c > 11u || ((pcs >> c) & 1u) || (pcs & side)) continue;           /* no two neighbours in one chord */
        pcs |= (uint16_t)(1u << c);
        if (!low || ws.recent[i] < low) low = ws.recent[i];
        n++;
    }
    if (n == 1u)                                                               /* a single note: with its fifth */
        pcs |= (uint16_t)(1u << ((ws.recent[0] - 1u + 7u) % 12u));
    if (pcs) ws.pcs = pcs, ws.root = (uint8_t)((low - 1u) % 12u);
}

static void ws_note(uint32_t note, int on)
{
    uint32_t i, best = 0;
    if (!on) {
        for (i = 0; i < WS_KEYV; i++)
            if (ws_ko[i].active && ws_ko[i].held && ws_ko[i].note == note) ws_of_let_go(&ws_ko[i]);
        return;
    }
    ws_wake();
    for (i = 5; i; i--) ws.recent[i] = ws.recent[i - 1u];
    ws.recent[0] = (uint16_t)(note + 1u);
    ws_chord();
    if (!ws.tense) ws_land(110);
    for (i = 0; i < WS_KEYV; i++)                                              /* the same note's voice, a free one, the oldest */
        if (ws_ko[i].active && ws_ko[i].note == note) { best = i; goto got; }
    for (i = 0; i < WS_KEYV; i++)
        if (!ws_ko[i].active) { best = i; goto got; }
    for (i = 0; i < WS_KEYV; i++)
        if (ws_ko[i].held < ws_ko[best].held ||
            (ws_ko[i].held == ws_ko[best].held && (int32_t)(ws_ko[i].age - ws_ko[best].age) < 0)) best = i;
got:
    ws.kfade[best] = 0;
    ws_of_start(&ws_ko[best], ws.kpid[ws.ksound], (int)note, 92, 1);
}

static void ws_tension(int on)           /* REC held: loose and climbing; let go: down on the chord at once */
{
    if (on == ws.tense) return;
    ws_wake();
    ws.tense = (uint8_t)on;
    if (!on) {
        ws.woke++;
        ws_land(215);
    }
}
static void ws_sleep(void)               /* PLAY: to sleep in a few seconds */
{
    if (ws.asleep || ws.doze) return;
    ws.doze = 1;
    ws.doze_len = WS_CUT_BLOCKS;
}

static void ws_init(void)
{
    uint32_t i;
    ws.rng = 0x2F6E2B1u;
    ws.pcs = (1u << 0) | (1u << 3) | (1u << 7);
    ws.asleep = 1;
    ws.nv = 8;
    ws.knob[WK_SWARM] = 60;
    ws.knob[WK_WILD] = 20;
    ws.knob[WK_LIGHTS] = 50;
    ws.knob[WK_BRIGHT] = 50;
    ws.bright = 0.5f;
    ofs_half[0] = 1;                                                            /* (the swarm at half rate: half the work) */
    for (i = 0; i < WS_NSWARM; i++) ws.pid[i] = (int16_t)ws_find(WS_SWARM[i].name);
    for (i = 0; i < WS_NKEYS; i++) ws.kpid[i] = (int16_t)ws_find(WS_KEYS[i].name);
    ws_spread(8);
    for (i = 0; i < WS_MAXV; i++) {
        ws_voice *v = &ws.v[i];
        float pan = 0.2f + 0.6f * (float)((i * 5u) % 8u) / 7.0f;                /* neighbours apart */
        v->cur = v->tgt = v->base;
        v->glide = 100;
        v->gl = 1.0f - pan;
        v->gr = pan;
    }
}

static float ws_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static int32_t ws_int(float x) { return (int32_t)ws_clampf(x, -120000.0f, 120000.0f); }
static float ws_hz(float note)           /* (of_synth.c's vd_mtof, for code outside its RAM) */
{
    float x = (note - 69.0f) * (1.0f / 12.0f), f;
    int32_t i;
    union { float f; uint32_t i; } b;
    x = ws_clampf(x, -7.0f, 5.0f);
    i = (int32_t)(x + 8.0f) - 8;
    f = x - (float)i;
    b.i = (uint32_t)(i + 127) << 23;
    return 440.0f * b.f * (1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f)))));
}
/* the swarm's level by its number, 4 .. 12 */
static const float WS_NORM[9] = {31100, 27800, 25400, 23500, 22000, 20700, 19700, 18800, 18000};

static int32_t ws_soft(int32_t x)        /* round the peaks off: +-32767 */
{
    int32_t a = x < 0 ? -x : x;
    if (a > 20000) {
        a -= 20000;
        a = 20000 + (a < 25534 ? a - (a >> 3) * (a >> 3) / 798 : 12767);
        if (a > 32767) a = 32767;
    }
    return x < 0 ? -a : a;
}

/* one of the swarm's voices: when it comes, how long it stays, when it goes */
static void ws_live(ofs_voice_t *o, ws_voice *v, uint32_t rain)
{
    uint32_t w = (uint32_t)ws_wild();
    int moved = rain && !v->wait && v->cur != v->tgt;                          /* (rain falls on a new note, never slides) */
    if (v->life) v->life--;
    if (!moved) {
        if (o->active && o->held && !v->life) {
            ws_of_let_go(o);
            v->life = rain ? 90u + ws_rand() % (2400u - 6u * w) : 500u + ws_rand() % 1800u;         /* the pause after it */
        }
        if (v->life || (o->active && !rain)) return;                            /* (a pad's tail runs out first) */
    }
    v->cur = v->tgt;
    v->det = (int32_t)(ws_rand() % 10000u) - 5000;                             /* +-8 cents */
    ws_of_start(o, ws.pid[ws.sound], (int)(v->cur / WS_Q), 60 + (int)(ws_rand() % 40u), 0);
    v->life = rain ? 200u + ws_rand() % 500u : 2200u + ws_rand() % 5200u;       /* 1.6 to 5.4 s, or short */
}

/* out: n (at most 32) stereo frames, Q15; master: the MASTER knob, Q12 */
static void ws_render(int32_t *out, uint32_t n, int32_t master)
{
    float l[32], r[32], kb[32], y[32], want, amp0, damp, sinkf, level = 1.0f;
    int32_t sink = 0;
    uint32_t i, s, nv = ws.nv, held = 0, rain = WS_SWARM[ws.sound].rain;
    for (i = 0; i < n; i++) l[i] = r[i] = kb[i] = 0.0f;
    if (nv != ws.nv_was) {
        ws_spread(nv);
        ws_land(110);
    }
    for (i = 0; i < WS_KEYV; i++) held |= ws_ko[i].active && ws_ko[i].held;
    if (held || ws.tense) ws.quiet = 0;
    else if (!ws.asleep && !ws.doze && ++ws.quiet >= WS_IDLE_BLOCKS) {
        ws.quiet = 0;
        ws.doze = 1;
        ws.doze_len = WS_DOZE_BLOCKS;
    }
    if (ws.doze) {                                   /* pitch, light and level sink together */
        uint32_t z = ws.doze * 256u / ws.doze_len;
        if (++ws.doze > ws.doze_len) {
            ws.doze = 0;
            ws.asleep = 1;
        }
        sink = (int32_t)(z * z / 256u) * (24 * WS_Q / 256);
        level = 1.0f - (float)z / 256.0f;
    }
    if (ws.tense && ws.climb < 15 * WS_Q) ws.climb += 15 * WS_Q / 5515;        /* to the top in four seconds */
    else if (!ws.tense && ws.climb) ws.climb -= ws.climb / 24 + 1;             /* and down in a blink */
    if (++ws.step >= WS_STEP) {
        ws.step = 0;
        ws_stir();
    }
    want = ws.asleep ? 0.0f : (float)ws.knob[WK_SWARM] * 0.01f * level;
    amp0 = ws.amp;
    ws.amp += (want - ws.amp) * (1.0f / 64.0f);
    if (want == 0.0f && ws.amp < 0.0001f) ws.amp = 0.0f;
    ws.bright += (ws_clampf((float)ws.knob[WK_BRIGHT] * 0.01f * (0.4f + 0.6f * level) + (float)ws.climb / (40.0f * WS_Q), 0.0f, 1.0f) -
                  ws.bright) * (1.0f / 48.0f);
    sinkf = (float)(ws.climb - sink) / (float)WS_Q;

    ws_of_tick(0);
    ws_of_tick(1);
    for (i = 0; i < WS_MAXV; i++) {
        ws_voice *v = &ws.v[i];
        ofs_voice_t *o = &ws_vo[i];
        float g, dg = 0.0f;
        if (v->wait) v->wait--;
        else if (!rain) v->cur += ((v->tgt - v->cur) / 256) * v->glide / 64;
        if (ws.asleep && ws.amp == 0.0f) {
            o->active = 0;
            v->life = ws_rand() % 700u;                                         /* (they come one after another) */
            continue;
        }
        if (o->active && (i >= nv || o->pid != ws.pid[ws.sound]) && !v->fade) v->fade = WS_FADE;
        if (!v->fade && i < nv && !ws.asleep) ws_live(o, v, rain);
        if (!o->active) continue;
        o->freq = ws_hz((float)(v->cur + v->det) / (float)WS_Q + sinkf);
        for (s = 0; s < n; s++) y[s] = 0.0f;
        ws_of_run(o, &OFS_PATCH[o->pid], 0, ws.bright, y, (int)n);
        g = o->gain * (rain ? 2.4f : 1.4f);
        if (v->fade) {
            dg = -g / ((float)WS_FADE * (float)n);
            g *= (float)v->fade / (float)WS_FADE;
            if (!--v->fade) o->active = 0, v->life = 1;
        }
        for (s = 0; s < n; s++, g += dg) {
            l[s] += y[s] * g * v->gl;
            r[s] += y[s] * g * v->gr;
        }
    }
    amp0 *= WS_NORM[nv < 4u ? 0u : nv > 12u ? 8u : nv - 4u];
    damp = (ws.amp * WS_NORM[nv < 4u ? 0u : nv > 12u ? 8u : nv - 4u] - amp0) / (float)n;
    for (s = 0; s < n; s++, amp0 += damp) l[s] *= amp0, r[s] *= amp0;

    for (i = 0; i < WS_KEYV; i++) {                  /* the player's notes */
        ofs_voice_t *o = &ws_ko[i];
        float g, dg = 0.0f;
        if (!o->active) continue;
        if (o->pid != ws.kpid[ws.ksound] && !ws.kfade[i]) ws.kfade[i] = WS_FADE;
        o->freq = ws_hz((float)o->note - (float)sink / (float)WS_Q);
        for (s = 0; s < n; s++) y[s] = 0.0f;
        ws_of_run(o, &OFS_PATCH[o->pid], 1, ws.bright, y, (int)n);
        g = o->gain * 19000.0f;
        if (ws.kfade[i]) {
            dg = -g / ((float)WS_FADE * (float)n);
            g *= (float)ws.kfade[i] / (float)WS_FADE;
            if (!--ws.kfade[i]) o->active = 0;
        }
        for (s = 0; s < n; s++, g += dg) kb[s] += y[s] * g;
    }

    for (s = 0; s < n; s++) {                        /* the room, the mix, MASTER */
        int32_t d[4], h, x, wl, wr, li = ws_int(l[s]), ri = ws_int(r[s]), ki = ws_int(kb[s]);
        x = (li + ri) * 5 + ki * 5;                  /* (Q4: a third of it) */
        for (i = 4; i < 8u; i++) {
            int32_t *p = &ws_rv[WS_ROFS[i] + ws.rpos[i]], q = *p, t = x - q / 16 * 10;
            *p = ws_clamp(t, -3000000, 3000000);
            x = q + t / 16 * 10;
            if (++ws.rpos[i] >= WS_RLEN[i]) ws.rpos[i] = 0;
        }
        for (i = 0; i < 4u; i++) {
            ws.rlp[i] += (ws_rv[WS_ROFS[i] + ws.rpos[i]] - ws.rlp[i]) / 16 * 7;
            d[i] = ws.rlp[i];
        }
        h = (d[0] + d[1] + d[2] + d[3]) / 2;
        for (i = 0; i < 4u; i++) {
            ws_rv[WS_ROFS[i] + ws.rpos[i]] = ws_clamp(x / 2 + (d[i] - h) / 32 * 29, -3000000, 3000000);
            if (++ws.rpos[i] >= WS_RLEN[i]) ws.rpos[i] = 0;
        }
        wl = (d[0] + d[2]) / 16;
        wr = (d[1] + d[3]) / 16;
        out[2u * s] = (ws_soft(li + ki + wl) * master) >> 12;
        out[2u * s + 1u] = (ws_soft(ri + ki + wr) * master) >> 12;
    }
}
