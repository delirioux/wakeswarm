/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 delirioux */
/* The browser version: the firmware's own sound (ws_core.c) and picture (ws_view.c) as WebAssembly, without a library.
 * web/try/build.sh builds it; web/try/index.html holds the panel. */
#define WS_POOL
#define WS_RATE 44100.0f
#define API(n) __attribute__((export_name(#n)))
#include "../../firmware/src/ws_core.c"
#include "../../firmware/src/ws_view.c"
void *memset(void *d, int c, unsigned long n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, unsigned long n) { unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }
static float snd[2][128];
static uint32_t rgba[240u * WS_VH];
API(init) void init(void) { ws_init(); ws_view_init(); }
API(note) void note(uint32_t n, int on) { if (n < 128u) ws_note(n, on); }
API(light) void light(uint32_t n, uint32_t key, int on) { ws_view_note(n, key, on); }
API(rec) void rec(int on) { ws_tension(on); }
API(sleep) void sleep(void) { ws_sleep(); }
API(knob) void knob(uint32_t i, uint32_t v) { if (i < WK_N) ws.knob[i] = (uint8_t)(v > 100u ? 100u : v); }
API(voices) void voices(uint32_t n) { ws.nv = n < 4u ? 4u : n > WS_MAXV ? WS_MAXV : n; }
API(sounds) uint32_t sounds(int keys) { return keys ? WS_NKEYS : WS_NSWARM; }
API(sound_is) const char *sound_is(int keys) { return keys ? WS_KEYS[ws.ksound].name : WS_SWARM[ws.sound].name; }
API(pick) void pick(int keys, uint32_t i) { if (i < sounds(keys)) { if (keys) ws.ksound = (uint8_t)i; else ws.sound = (uint8_t)i; } }
API(count) uint32_t count(void) { return ws.nv; }
API(state) uint32_t state(void) { return ws.asleep | (ws.tense ? 2u : 0u); }
API(sound) float *sound(void)                        /* 128 frames: 128 left, 128 right */
{
    int32_t o[64];
    uint32_t b, i;
    for (b = 0; b < 4u; b++) {
        ws_render(o, 32, 2600);
        for (i = 0; i < 32u; i++) {
            snd[0][b * 32u + i] = (float)o[2u * i] / 32768.0f;
            snd[1][b * 32u + i] = (float)o[2u * i + 1u] / 32768.0f;
        }
    }
    return snd[0];
}
API(picture) uint32_t *picture(float dt)             /* 240 x WS_VH, RGBA */
{
    uint32_t i;
    ws_view(dt, 40u + (uint32_t)ws.knob[WK_LIGHTS] * 440u / 100u);
    for (i = 0; i < 240u * WS_VH; i++) {
        uint32_t c = ws_pal[((uint8_t *)ws_fb)[i]];
        c = (c >> 8 | c << 8) & 0xFFFFu;
        rgba[i] = 0xFF000000u | (c & 31u) * 255u / 31u << 16 | ((c >> 5) & 63u) * 255u / 63u << 8 | (c >> 11) * 255u / 31u;
    }
    return rgba;
}
