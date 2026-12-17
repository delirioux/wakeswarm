/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 delirioux */
/* WakeSwarm: the swarm's sound. Plain C without hardware access (tests/ws_test.c runs it on a computer).
 * Voices of two detuned saws each rest on a spread of pitches and glide to the nearest note of the chord held; one
 * low-pass, a small reverb. The player's own notes sound on up to four voices beside them.
 * Integer only in the render; every buffer fixed, nothing allocated. ws_render runs in the audio interrupt, the rest
 * of the interface is single words written by one side. */
#include <stdint.h>

#define WS_MAXV 24u
#define WS_KEYV 4u
#define WS_Q 65536                       /* a semitone */
#define WS_STEP 169u                     /* blocks of 32 samples in a sixteenth at 122 BPM */
#define WS_IDLE_BLOCKS 165441u           /* two minutes without a key */
#define WS_DOZE_BLOCKS 68934u            /* then 50 s of falling asleep */
#define WS_CUT_BLOCKS 5515u              /* PLAY: the same in 4 s */

enum { WK_SWARM, WK_WILD, WK_LIGHTS, WK_BRIGHT, WK_N };

typedef struct { uint32_t ph[2]; int32_t cur, tgt, base, glide, det; uint16_t wait; int16_t pl, pr; } ws_voice;
typedef struct { uint32_t ph[2], age; int32_t pitch, env, lp1, lp2, bright; uint8_t note, gate, on; } ws_key;

static struct {
    ws_voice v[WS_MAXV];
    ws_key k[WS_KEYV];
    uint32_t inc[258];                   /* phase steps over one octave (notes 120 .. 132), 256 parts */
    uint32_t rng, held, age;
    uint32_t quiet, step;                /* blocks since a key was down (stops counting at the limit); to the next stir */
    uint32_t doze, doze_len;             /* blocks into falling asleep; 0 = awake */
    int32_t low_l, band_l, low_r, band_r, amp, cut, climb;
    uint16_t pcs;                        /* the chord's pitch classes, bit 0 = C */
    uint8_t asleep, tense;
    uint16_t recent[6];                  /* the last notes pressed, newest first: note + 1 */
    uint32_t rpos[4];
    int32_t rlp[4];
    volatile uint32_t woke;              /* counts: the picture's bursts (wraps; only differences are read) */
    volatile uint32_t nv;                /* voices, 4 .. 24 */
    uint32_t nv_was;
    volatile uint8_t knob[WK_N];         /* 0 .. 100 */
} ws;

#define WS_R0 1499u
#define WS_R1 1877u
#define WS_R2 2269u
#define WS_R3 2593u
static int16_t ws_rv[WS_R0 + WS_R1 + WS_R2 + WS_R3] WS_POOL;
static const uint16_t WS_RLEN[4] = {WS_R0, WS_R1, WS_R2, WS_R3};
static const uint16_t WS_ROFS[4] = {0, WS_R0, WS_R0 + WS_R1, WS_R0 + WS_R1 + WS_R2};

static uint32_t ws_rand(void)
{
    uint32_t x = ws.rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return ws.rng = x;
}
static int32_t ws_clamp(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : x > hi ? hi : x; }

/* pitch (note x 65536) to a phase step */
static uint32_t ws_inc(int32_t p)
{
    uint32_t o = 0, i, f, a;
    p = ws_clamp(p, 12 * WS_Q, 131 * WS_Q);
    while (p < 120 * WS_Q) {
        p += 12 * WS_Q;
        o++;
    }
    p -= 120 * WS_Q;
    i = (uint32_t)p / 3072u;             /* 12 x 65536 / 256 */
    f = (uint32_t)p % 3072u;
    a = ws.inc[i];
    return (a + (ws.inc[i + 1u] - a) / 3072u * f) >> o;
}

static void ws_spread(uint32_t n)        /* the voices' resting pitches, MIDI 41 .. 86, whatever their number */
{
    uint32_t i;
    ws.nv_was = n;
    for (i = 0; i < WS_MAXV; i++)
        ws.v[i].base = 41 * WS_Q + (int32_t)(i % n) * (45 * WS_Q / (int32_t)(n - 1u));
}

static int32_t ws_near(int32_t base)     /* the chord's note nearest to a resting pitch */
{
    int32_t b = (base + WS_Q / 2) / WS_Q, d;
    for (d = 0; d < 12; d++) {
        if ((ws.pcs >> ((b + d) % 12)) & 1u) return b + d;
        if ((ws.pcs >> ((b - d + 120) % 12)) & 1u) return b - d;
    }
    return b;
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
        ws_aim(i, ws_near(ws.v[i].base) * WS_Q, glide, ws_rand() % 90u);
}
static void ws_stir(void)                /* some of them stray from it */
{
    int32_t w = ws_wild();
    uint32_t i;
    if (w < 40 || ws.asleep) return;
    for (i = 0; i < WS_MAXV; i++)
        if (ws_rand() % 100u < 35u) {
            int32_t off = (int32_t)(ws_rand() % (18u * 256u)) - 9 * 256;      /* +-9 semitones, /256 */
            ws_aim(i, ws_near(ws.v[i].base) * WS_Q + off * w + ws.climb, 100, 0);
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
    uint32_t i, n = 0;
    uint16_t pcs = 0;
    for (i = 0; i < 6u && n < 4u; i++) {
        uint32_t c = ws.recent[i] ? (ws.recent[i] - 1u) % 12u : 12u;
        uint32_t side = c < 12u ? (1u << ((c + 1u) % 12u)) | (1u << ((c + 11u) % 12u)) : 0u;
        if (c > 11u || ((pcs >> c) & 1u) || (pcs & side)) continue;           /* no two neighbours in one chord */
        pcs |= (uint16_t)(1u << c);
        n++;
    }
    if (n == 1u)                                                               /* a single note: with its fifth */
        pcs |= (uint16_t)(1u << ((ws.recent[0] - 1u + 7u) % 12u));
    if (pcs) ws.pcs = pcs;
}

static void ws_note(uint32_t note, int on)
{
    uint32_t i, best = 0;
    if (!on) {
        for (i = 0; i < WS_KEYV; i++)
            if (ws.k[i].gate && ws.k[i].note == note) ws.k[i].gate = 0;
        return;
    }
    ws_wake();
    for (i = 5; i; i--) ws.recent[i] = ws.recent[i - 1u];
    ws.recent[0] = (uint16_t)(note + 1u);
    ws_chord();
    if (!ws.tense) ws_land(110);
    for (i = 0; i < WS_KEYV; i++) {                                            /* a free voice, else the oldest */
        if (!ws.k[i].on) { best = i; break; }
        if ((int32_t)(ws.k[i].age - ws.k[best].age) < 0) best = i;
    }
    {
        ws_key *k = &ws.k[best];
        if (!k->on) k->env = k->lp1 = k->lp2 = 0;
        k->note = (uint8_t)note;
        k->pitch = (int32_t)note * WS_Q;
        k->bright = 32767;
        k->gate = k->on = 1;
        k->age = ws.age++;
    }
}

static void ws_tension(int on)           /* REC held: loose and climbing; let go: down on the chord at once */
{
    if (on == ws.tense) return;
    ws_wake();
    ws.tense = (uint8_t)on;
    ws.climb = 0;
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
    float f = 8372.018f / WS_RATE * 4294967296.0f;
    for (i = 0; i < 258u; i++) {
        ws.inc[i] = (uint32_t)f;
        f *= 1.0027112750502025f;
    }
    ws.rng = 0x2F6E2B1u;
    ws.pcs = (1u << 0) | (1u << 3) | (1u << 7);
    ws.asleep = 1;
    ws.nv = 8;
    ws.knob[WK_SWARM] = 70;
    ws.knob[WK_WILD] = 10;
    ws.knob[WK_LIGHTS] = 50;
    ws.knob[WK_BRIGHT] = 55;
    ws_spread(8);
    for (i = 0; i < WS_MAXV; i++) {
        ws_voice *v = &ws.v[i];
        int32_t pan = (int32_t)((i * 5u) % 8u) * 3276 + 4915;                  /* .15 .. .85, neighbours apart */
        v->cur = v->tgt = v->base;
        v->glide = 100;
        v->det = 4600 + (int32_t)(ws_rand() % 2600u);
        v->ph[0] = ws_rand();
        v->ph[1] = ws_rand();
        v->pl = (int16_t)(32767 - pan);
        v->pr = (int16_t)pan;
    }
}

static inline __attribute__((always_inline)) int32_t ws_saw(uint32_t ph, uint32_t inc)     /* a saw, its corner rounded (polyBLEP), +-16384 */
{
    int32_t x = (int32_t)(ph >> 17) - 16384, t;
    uint32_t d = inc >> 14;
    if (!d) return x;
    if (ph < inc) {
        t = 16384 - (int32_t)(ph / d);
        if (t > 0) x += (t * t) >> 14;
    } else if (ph > 0u - inc) {
        t = 16384 - (int32_t)((0u - ph) / d);
        if (t > 0) x -= (t * t) >> 14;
    }
    return x;
}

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

/* out: n (at most 32) stereo frames, Q15; master: the MASTER knob, Q12 */
static void ws_render(int32_t *out, uint32_t n, int32_t master)
{
    int32_t l[32], r[32], kb[32], want, amp0, cut0, sink = 0, level = 256;
    uint32_t i, s, nv = ws.nv, held = 0;
    static const int16_t NORM[7] = {32767, 23170, 18918, 16384, 14654, 13377, 12385};   /* 1/sqrt(voices / 4) */
    for (i = 0; i < n; i++) l[i] = r[i] = kb[i] = 0;

    if (nv != ws.nv_was) {
        ws_spread(nv);
        ws_land(110);
    }
    for (i = 0; i < WS_KEYV; i++) held |= ws.k[i].gate;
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
        level = 256 - (int32_t)z;
    }
    if (ws.tense && ws.climb < 15 * WS_Q) ws.climb += 15 * WS_Q / 5515;        /* to the top in four seconds */
    if (++ws.step >= WS_STEP) {
        ws.step = 0;
        ws_stir();
    }
    want = ws.asleep ? 0 : (int32_t)ws.knob[WK_SWARM] * 300 * level / 256;     /* up to 30000 */
    amp0 = ws.amp;
    ws.amp += (want - ws.amp) / 64 + (want > ws.amp) - (want < ws.amp);
    {
        int32_t b = ws.knob[WK_BRIGHT], c = 700 + b * b * 2 + ws.climb / 80;
        c = c * level / 256;
        cut0 = ws.cut += (ws_clamp(c, 400, 26000) - ws.cut) / 48;
    }

    for (i = 0; i < WS_MAXV; i++) {
        ws_voice *v = &ws.v[i];
        uint32_t a, b;
        int32_t p;
        if (v->wait) v->wait--;
        else v->cur += ((v->tgt - v->cur) / 256) * v->glide / 64;
        if (i >= nv || (ws.asleep && !ws.amp)) continue;
        p = v->cur - sink;
        a = ws_inc(p - v->det);
        b = ws_inc(p + v->det);
        for (s = 0; s < n; s++) {
            int32_t x = (ws_saw(v->ph[0] += a, a) + ws_saw(v->ph[1] += b, b)) >> 2;
            l[s] += (x * v->pl) >> 15;
            r[s] += (x * v->pr) >> 15;
        }
    }
    {
        int32_t g = (amp0 * NORM[(nv - 4u) >> 2 > 6u ? 6u : (nv - 4u) >> 2]) >> 15, f = cut0;
        int32_t ll = ws.low_l, bl = ws.band_l, lr = ws.low_r, br = ws.band_r;
        for (s = 0; s < n; s++) {                    /* a state variable low-pass a side */
            int32_t h;
            ll += (f * (bl >> 2)) >> 13;
            h = l[s] - ll - ((bl * 27) >> 5);
            bl = ws_clamp(bl + ((f * (h >> 2)) >> 13), -100000, 100000);
            lr += (f * (br >> 2)) >> 13;
            h = r[s] - lr - ((br * 27) >> 5);
            br = ws_clamp(br + ((f * (h >> 2)) >> 13), -100000, 100000);
            l[s] = (ws_clamp(ll, -60000, 60000) * g) >> 14;
            r[s] = (ws_clamp(lr, -60000, 60000) * g) >> 14;
        }
        ws.low_l = ll, ws.band_l = bl, ws.low_r = lr, ws.band_r = br;
    }

    for (i = 0; i < WS_KEYV; i++) {                  /* the player's notes */
        ws_key *k = &ws.k[i];
        uint32_t a, b;
        int32_t f, e0, e1;
        if (!k->on) continue;
        a = ws_inc(k->pitch - 5000 - sink);
        b = ws_inc(k->pitch + 5000 - sink);
        e0 = k->env;
        e1 = k->gate ? e0 + ((k->bright > 24000 ? 32000 : 22000) - e0) / 14 : e0 - e0 / 180 - 8;
        if (e1 <= 0) {
            e1 = 0;
            k->on = k->gate;
        }
        k->env = e1;
        k->bright -= k->bright / 400;
        f = 3000 + k->bright / 3;
        for (s = 0; s < n; s++) {
            int32_t x = (ws_saw(k->ph[0] += a, a) + ws_saw(k->ph[1] += b, b)) >> 1;
            k->lp1 += ((x - k->lp1) * f) >> 15;
            k->lp2 += ((k->lp1 - k->lp2) * f) >> 15;
            kb[s] += ((k->lp2 >> 1) * ((e0 + (e1 - e0) * (int32_t)s / (int32_t)n) >> 2) * 3) >> 14;
        }
    }

    for (s = 0; s < n; s++) {                        /* the room, the mix, MASTER */
        int32_t d[4], h, in = (l[s] + r[s]) / 4 + kb[s] / 4, wl, wr;
        for (i = 0; i < 4u; i++) {
            int32_t x = ws_rv[WS_ROFS[i] + ws.rpos[i]];
            ws.rlp[i] += (x - ws.rlp[i]) * 5 / 8;
            d[i] = ws.rlp[i];
        }
        h = (d[0] + d[1] + d[2] + d[3]) / 2;
        for (i = 0; i < 4u; i++) {
            int32_t x = in + (d[i] - h) * 29 / 32;
            ws_rv[WS_ROFS[i] + ws.rpos[i]] = (int16_t)ws_clamp(x, -32768, 32767);
            if (++ws.rpos[i] >= WS_RLEN[i]) ws.rpos[i] = 0;
        }
        wl = (d[0] + d[2]) / 2;
        wr = (d[1] + d[3]) / 2;
        out[2u * s] = (ws_soft(l[s] + kb[s] + wl) * master) >> 12;
        out[2u * s + 1u] = (ws_soft(r[s] + kb[s] + wr) * master) >> 12;
    }
}
