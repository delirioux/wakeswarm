/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 delirioux */
/* WakeSwarm: the picture. 240 x WS_VH pixels of one byte each: three bits of colour (seven rings from the middle out,
 * 7 = the player's white), five of light. Every frame the old light fades a little (the trails), the lights move on
 * and are drawn as short lines. Plain C (tests/ws_view_test.c draws it on a computer). */
#define WS_VH 208u
#define WS_MAXL 480u
static uint32_t ws_fb[240u * WS_VH / 4u] WS_POOL;
static float ws_sin_t[257];
typedef struct { float r, v, a; uint8_t w, s, n, m; int16_t x, y; } ws_light;
static ws_light ws_l[WS_MAXL] WS_POOL;
static uint16_t ws_pal[256];                         /* RGB565, high byte first, as the panel takes it */
static struct {
    float t, spin, loose, sleep, light, hue, burst;
    uint32_t woke, rng;
    struct { float a, age; uint8_t note, down; } c[4];
} vw;

static float ws_sinf(float a)                        /* a in turns */
{
    float f = a - (float)(int32_t)a;
    int32_t i;
    if (f < 0.0f) f += 1.0f;
    f *= 256.0f;
    i = (int32_t)f;
    if (i > 255) i = 255;
    return ws_sin_t[i] + (ws_sin_t[i + 1] - ws_sin_t[i]) * (f - (float)i);
}
static float ws_cosf(float a) { return ws_sinf(a + 0.25f); }

static uint32_t vw_rand(void)
{
    vw.rng = vw.rng * 1664525u + 1013904223u;
    return vw.rng >> 8;
}

static void ws_view_init(void)
{
    uint32_t i;
    float c = 1.0f, s = 0.0f;
    for (i = 0; i < 257u; i++) {                     /* turned step by step: cos, sin of 1/256 turn */
        float n = c * 0.99969881869620425f - s * 0.024541228522912288f;
        ws_sin_t[i] = s;
        s = s * 0.99969881869620425f + c * 0.024541228522912288f;
        c = n;
    }
    vw.rng = 77u;
    vw.sleep = 1.0f;
    vw.hue = 240.0f;
    for (i = 0; i < WS_MAXL; i++) {
        ws_light *l = &ws_l[i];
        l->r = 0.1f;
        l->v = 0.0f;
        l->a = (float)(vw_rand() & 1023u) / 1024.0f;
        l->w = (uint8_t)(150u + vw_rand() % 200u % 106u);
        l->s = (uint8_t)vw_rand();
        l->n = (uint8_t)vw_rand();
        l->m = (uint8_t)vw_rand();
        l->x = -1;
    }
}

static void ws_fade(void)                            /* four pixels at a time: the light down by a quarter and one */
{
    uint32_t i;
    for (i = 0; i < 240u * WS_VH / 4u; i++) {
        uint32_t w = ws_fb[i], l, q, t, m;
        if (!w) continue;
        l = w & 0x1F1F1F1Fu;
        q = ((l >> 2) & 0x07070707u) + 0x01010101u;
        t = (l | 0x20202020u) - q;                   /* bit 5 stays set where light is left or just gone */
        m = (t >> 5) & 0x01010101u;
        l = t & (m * 0x1Fu);
        m = ((l + 0x1F1F1F1Fu) >> 5) & 0x01010101u;  /* no light: no colour either (the byte 0) */
        ws_fb[i] = (w & (m * 0xE0u)) | l;
    }
}

static inline __attribute__((always_inline)) void ws_dot(int32_t x, int32_t y, uint32_t hue, uint32_t li)
{
    uint8_t *p;
    if ((uint32_t)x >= 240u || (uint32_t)y >= WS_VH) return;
    p = (uint8_t *)ws_fb + (uint32_t)y * 240u + (uint32_t)x;
    if ((*p & 31u) <= li) *p = (uint8_t)(hue << 5 | li);
}
static void ws_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t hue, uint32_t li)
{
    int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int32_t sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;) {
        int32_t e2 = 2 * e;
        ws_dot(x0, y0, hue, li);
        if (x0 == x1 && y0 == y1) return;
        if (e2 >= dy) e += dy, x0 += sx;
        if (e2 <= dx) e += dx, y0 += sy;
    }
}
static void ws_blob(int32_t x, int32_t y, int32_t r, uint32_t li)
{
    int32_t i, j;
    for (j = -r; j <= r; j++)
        for (i = -r; i <= r; i++) {
            int32_t d = i * i + j * j;
            if (d <= r * r) ws_dot(x + i, y + j, 7, li - (uint32_t)(d * 20 / (r * r + 1)));
        }
}

static float ws_rad(float note) { return 0.05f + 0.0074f * (note < 38.0f ? 0.0f : note > 105.0f ? 67.0f : note - 38.0f); }

static struct { float ct, st, cr, sr; } vp;
static void ws_proj(float r, float a, float o, int32_t *px, int32_t *py)
{
    float x = r * ws_cosf(a), y = r * ws_sinf(a), v = y * vp.ct - o * vp.st, d = 1.0f + (y * vp.st + o * vp.ct) * 0.55f;
    d = 228.0f / (d < 0.4f ? 0.4f : d);
    *px = (int32_t)(120.0f + (x * vp.cr - v * vp.sr) * d);
    *py = (int32_t)((float)WS_VH * 0.5f + (x * vp.sr + v * vp.cr) * d);
}

static void ws_palette(float hue)                    /* Night: from blue by the chord through violet to pink */
{
    uint32_t h, i;
    for (h = 0; h < 8u; h++) {
        float u = hue + (float)h * 15.0f - 34.0f, r, g, b, x, w = (float)h * 0.02f;
        if (u < 195.0f) u = 195.0f;
        if (u > 340.0f) u = 340.0f;
        /* fully coloured at lightness 1/2, then some white */
        x = u / 60.0f;
        r = x < 4.0f ? 0.0f : x < 5.0f ? x - 4.0f : 1.0f;
        g = x < 4.0f ? 4.0f - x : 0.0f;
        b = x < 5.0f ? 1.0f : 6.0f - x;
        if (g > 1.0f) g = 1.0f;
        if (h == 7u) r = g = b = 1.0f;
        for (i = 0; i < 32u; i++) {
            float l = (float)i / 31.0f, p = i > 24u ? (float)(i - 24u) * 0.07f : 0.0f;
            float R = (r * (0.92f - w) + 0.08f + w) * l + p, G = (g * (0.84f - w) + 0.16f + w) * l + p, B = b * l + p;
            uint32_t c = (uint32_t)((R > 1.0f ? 1.0f : R) * 31.0f) << 11 | (uint32_t)((G > 1.0f ? 1.0f : G) * 63.0f) << 5 |
                         (uint32_t)((B > 1.0f ? 1.0f : B) * 31.0f);
            if (!i) c = 0;
            ws_pal[h << 5 | i] = (uint16_t)(c >> 8 | c << 8);
        }
    }
}

/* one picture: dt in seconds, lights 40 .. WS_MAXL */
static void ws_view(float dt, uint32_t lights)
{
    uint32_t i, nv = ws.nv, z = ws.doze ? ws.doze * 256u / ws.doze_len : 0u, root;
    float zz = (float)z / 256.0f, want, tilt, rz, sc, chaos, bright;
    if (dt > 0.12f) dt = 0.12f;
    vw.t += dt;
    if (vw.t > 4096.0f) vw.t -= 4096.0f;             /* (whole turns of every slow motion below: no jump) */
    want = ws.asleep ? 1.0f : zz;
    vw.sleep += (want - vw.sleep) * dt * (want > vw.sleep ? 1.1f : 5.0f);
    want = (float)ws_wild() / 256.0f;
    if (want < 0.15f || ws.asleep) want = 0.0f;
    vw.loose += (want - vw.loose) * dt * 4.0f;
    want = ws.asleep ? 0.15f : (0.25f + 0.0075f * (float)ws.knob[WK_SWARM]) * (1.0f - 0.7f * zz);
    vw.light += (want - vw.light) * dt * 3.0f;
    vw.spin += dt * (0.03f + 0.05f * vw.light);
    if (vw.spin > 1.0f) vw.spin -= 1.0f;
    if (vw.woke != ws.woke) {                        /* woken, or let go: outwards, then back */
        vw.woke = ws.woke;
        vw.burst = 1.0f;
        for (i = 0; i < lights; i++) ws_l[i].v += 0.5f + (float)ws_l[i].s * 0.004f;
    }
    vw.burst -= vw.burst * dt * 2.0f;
    for (root = 0; root < 11u && !((ws.pcs >> root) & 1u); root++)
        ;
    vw.hue += (236.0f + (float)(root * 7u % 12u) * 6.0f - vw.hue) * dt * 4.0f;
    ws_palette(vw.hue);

    tilt = 0.108f + 0.054f * ws_sinf(vw.t * (21.0f / 1024.0f));
    rz = 0.08f * ws_sinf(vw.t * (15.0f / 1024.0f));
    vp.ct = ws_cosf(tilt), vp.st = ws_sinf(tilt), vp.cr = ws_cosf(rz), vp.sr = ws_sinf(rz);
    chaos = vw.loose * vw.loose * 0.34f * (1.0f - 0.9f * vw.sleep) + 0.008f + 0.02f * vw.burst;
    sc = 1.0f - vw.sleep * vw.sleep;
    bright = vw.light > 1.0f ? 1.0f : vw.light;
    ws_fade();
    for (i = 0; i < lights; i++) {
        ws_light *l = &ws_l[i];
        uint32_t k = i % nv, li;
        float w = (float)l->w / 256.0f, note = (float)ws.v[k].cur / 65536.0f - 24.0f * zz * zz, to, n1, n2;
        int32_t x, y;
        to = ws_rad(note);
        to += ((0.05f + 0.00033f * (float)l->s) * (1.0f + 0.1f * ws_sinf(vw.t * (171.0f / 1024.0f) + (float)l->s / 1600.0f)) - to) *
              (1.0f - sc);
        {                                            /* a spring, in steps short enough to stay calm at any frame rate */
            uint32_t q;
            for (q = 0; q < 4u; q++) {
                l->v += ((to - l->r) * 34.0f - l->v * 6.5f) * dt * 0.25f;
                l->r += l->v * dt * 0.25f;
            }
        }
        l->a += dt * w * (0.026f + 0.006f / (l->r * l->r + 0.09f)) * (1.0f + 1.6f * bright);
        if (l->a > 1.0f) l->a -= 1.0f;
        n1 = ws_sinf(vw.t * (212.0f / 1024.0f) * 1.0f + (float)l->n / 37.0f + l->a) + ws_sinf(vw.t * (114.0f / 1024.0f) + (float)l->m / 51.0f);
        n2 = ws_sinf(vw.t * (179.0f / 1024.0f) + (float)l->m / 43.0f) + ws_sinf(vw.t * (131.0f / 1024.0f) + (float)l->n / 64.0f - l->a);
        ws_proj(l->r + n1 * chaos * 0.6f, l->a + vw.spin + n2 * chaos * 0.19f, n2 * chaos * 0.7f, &x, &y);
        li = (uint32_t)((l->s > 205u ? 31.0f : 25.0f) * (0.35f + 0.65f * bright));
        if (l->x >= 0 && x - l->x < 60 && l->x - x < 60 && y - l->y < 60 && l->y - y < 60)
            ws_line(l->x, l->y, x, y, k * 7u / nv, li > 31u ? 31u : li);
        l->x = (int16_t)(x < 0 ? -1 : x);
        l->y = (int16_t)y;
    }
    for (i = 0; i < 4u; i++) {                       /* the player's notes: white, with a beam from the key */
        int32_t x, y, kx;
        if (vw.c[i].age > 0.6f && !vw.c[i].down) continue;
        if (vw.c[i].down) vw.c[i].age = vw.c[i].age < 0.1f ? vw.c[i].age + dt : 0.1f;
        else vw.c[i].age += dt;
        vw.c[i].a += dt * 0.22f;
        if (vw.c[i].a > 1.0f) vw.c[i].a -= 1.0f;
        ws_proj(ws_rad((float)vw.c[i].note) + 0.05f, vw.c[i].a, 0.0f, &x, &y);
        kx = 8 + (int32_t)((vw.c[i].note + 120u - 41u) % 27u) * 224 / 26;
        if (vw.c[i].down && vw.c[i].age < 0.09f) ws_line(kx, (int32_t)WS_VH - 1, x, y, 7, 20);
        ws_blob(x, y, vw.c[i].down ? 6 : 3, vw.c[i].down ? 31 : 22);
    }
}

static void ws_view_note(uint32_t note, uint32_t key, int on)
{
    uint32_t i, best = 0;
    for (i = 0; i < 4u; i++) {
        if (!on) {
            if (vw.c[i].note == note && vw.c[i].down) vw.c[i].down = 0, vw.c[i].age = 0.1f;
            continue;
        }
        if (!vw.c[i].down && (vw.c[best].down || (int32_t)(vw.c[i].age * 1000.0f) > (int32_t)(vw.c[best].age * 1000.0f))) best = i;   /* (whole ms: a float compare
                                                        * here became a library call the firmware does not have) */
    }
    if (!on) return;
    vw.c[best].note = (uint8_t)note;
    vw.c[best].down = 1;
    vw.c[best].age = 0.0f;
    vw.c[best].a = (float)key / 27.0f;
}
