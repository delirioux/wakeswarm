/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 delirioux */
/* WakeSwarm on the FM-1: the keys into the swarm (in the audio interrupt, so a note waits for a block of sound and
 * never for a picture), the buttons and knobs, the picture onto the panel, and this test build's readout.
 *   keys play   REC held: loose and climbing, let go: down on the chord   PLAY: to sleep   OCT- OCT+: octave
 *   knobs 1..4: swarm, wild, lights, bright   PRESETS: the swarm's sound   ALGORITHM: your own notes' sound
 *   SELECT: voices   GLO: the panel's clock */
#define WS_POOL __attribute__((section(".pool")))
#define WS_RATE 44117.647f
#define OFS_RAMCODE 1                                  /* the synths run from RAM (of_synth.c) */
#include "ws_core.c"
#include "ws_view.c"
#include "ws_version.h"

#define WS_SPLASH_MS 900u
static volatile int8_t ws_oct;                         /* -2 .. 2 */
static uint8_t ws_sounding[27];                        /* the note each key started (0: none), so OCT never hangs one */
static uint32_t ws_keys_was, ws_play_was;
static volatile uint32_t ws_load_max;                  /* the longest half since the readout looked, ticks */

static void ws_audio(int32_t *out, uint32_t n)         /* one block, in the audio interrupt */
{
    uint32_t notes = fm1_in.notes, btn = fm1_in.buttons, ch = notes ^ ws_keys_was, k;
    uint32_t play = (btn >> panel.btn[B_PLAY]) & 1u;
    for (k = 0; ch && k < 27u; k++) {
        if (!((ch >> k) & 1u)) continue;
        if ((notes >> k) & 1u) {
            ws_sounding[k] = (uint8_t)(53 + (int32_t)k + 12 * ws_oct);
            ws_note(ws_sounding[k], 1);
        } else if (ws_sounding[k]) {
            ws_note(ws_sounding[k], 0);
            ws_sounding[k] = 0;
        }
    }
    ws_keys_was = notes;
    /* MIDI in, USB and TRS: always taken, whatever it is. The USB side holds the host off while this ring is nearly full
     * (bsp/chip/usb.c), an update's SysEx with the rest: left standing, it would shut the installer out */
    while (mi_r != mi_w) {
        uint32_t pkt = midi_in_q[mi_r % MQ], st = (pkt >> 12) & 15u, note = (pkt >> 16) & 127u, vel = (pkt >> 24) & 127u;
        RING_PUBLISH();
        mi_r++;
        if (st == 9u && vel) ws_note(note, 1);
        else if (st == 8u || st == 9u) ws_note(note, 0);
    }
    if (midi_in_overflow || midi_usb_lost) {           /* (notes may have been lost: let go of those no key holds) */
        midi_in_overflow = midi_usb_lost = 0;
        for (k = 0; k < WS_KEYV; k++) {
            uint32_t j;
            for (j = 0; j < 27u && ws_sounding[j] != ws_ko[k].note; j++)
                ;
            if (j == 27u && ws_ko[k].active) ws_of_let_go(&ws_ko[k]);
        }
    }
    ws_tension((int)((btn >> panel.btn[B_REC]) & 1u));
    if (play && !ws_play_was) ws_sleep();
    ws_play_was = play;
    ws_render(out, n, (int32_t)song.master_q12);
}
static void ws_half_took(uint32_t ticks)               /* (audio.c, at the end of every half) */
{
    if (ticks > ws_load_max) ws_load_max = ticks;
    static uint32_t over;                              /* too much for this FM-1, eight halves in a row: a voice less */
    if (ticks * 20u <= HALF_FRAMES * DAC_TICKS * 19u) over = 0;
    else if (++over >= 8u) {
        over = 0;
        if (ws.nv > 4u) ws.nv--;
    }
}

/* ---- the panel: the picture in strips of 8 rows, each only as wide as what is lit in it now or was before ---- */
#define WS_ROWS 8u
static uint16_t ws_strip[2][240u * WS_ROWS] WS_POOL;   /* one goes out (DMA) while the next is made */
static uint8_t ws_was[WS_VH / WS_ROWS][2];             /* the words of each strip on the panel: from, to (none: 1, 0) */
static const uint8_t WS_BAUD[4] = {1, 2, 3, 4};        /* 30, 20, 15, 12 MHz */
static uint8_t ws_baud;                                /* (30: clean on the FM-1 it was tried on; GLO steps down) */

static void ws_show(void)
{
    uint32_t st, y, x, b = 0;
    for (st = 0; st < WS_VH / WS_ROWS; st++) {
        const uint32_t *w = ws_fb + st * WS_ROWS * 60u;
        uint32_t lo = 60u, hi = 0u, a, z, n;
        for (y = 0; y < WS_ROWS; y++) {
            for (x = 0; x < lo; x++)
                if (w[y * 60u + x]) lo = x;
            for (x = 59u; x > hi; x--)
                if (w[y * 60u + x]) hi = x;
        }
        if (lo > hi) lo = 1u, hi = 0u;                 /* (dark; a strip lit in its first word only: lo 0, hi 0) */
        a = lo, z = hi;
        if (ws_was[st][0] <= ws_was[st][1]) {
            if (a > z) a = ws_was[st][0], z = ws_was[st][1];
            if (ws_was[st][0] < a) a = ws_was[st][0];
            if (ws_was[st][1] > z) z = ws_was[st][1];
        }
        ws_was[st][0] = (uint8_t)lo, ws_was[st][1] = (uint8_t)hi;
        if (a > z) continue;
        n = (z - a + 1u) * 4u;
        {
            uint16_t *o = ws_strip[b];
            for (y = 0; y < WS_ROWS; y++) {
                const uint8_t *p = (const uint8_t *)(w + y * 60u + a);
                for (x = 0; x < n; x += 4u, o += 4, p += 4)
                    o[0] = ws_pal[p[0]], o[1] = ws_pal[p[1]], o[2] = ws_pal[p[2]], o[3] = ws_pal[p[3]];
            }
        }
        lcd_blit(a * 4u, st * WS_ROWS, n, WS_ROWS, ws_strip[b]);   /* (waits for the strip before this one) */
        b ^= 1u;
    }
}

/* ---- the readout ---- */
static char *ws_num(char *p, uint32_t v)
{
    char t[10];
    uint32_t n = 0;
    do t[n++] = (char)('0' + v % 10u); while ((v /= 10u) && n < 10u);
    while (n) *p++ = t[--n];
    return p;
}
static char *ws_str(char *p, const char *s)
{
    while (*s) *p++ = *s++;
    return p;
}
static uint32_t ws_lights(void) { return 40u + (uint32_t)ws.knob[WK_LIGHTS] * 440u / 100u; }
static const uint8_t WS_MHZ[4] = {30, 20, 15, 12};

static uint32_t ws_frames, ws_read_ms, ws_draw_us, ws_touch_ms, ws_peak_hold;
static uint8_t ws_touch = 255;
enum { WS_T_SOUND = WK_N, WS_T_KEYS };
static void ws_readout(void)
{
    static const char *const KN[WK_N] = {"swarm ", "wild ", "lights ", "bright "};
    char a[48], b[48], *p = a, *q = b;
    uint32_t dt = fm1_ms - ws_read_ms, half = HALF_FRAMES * DAC_TICKS, pk;
    if (dt < 500u) return;
    ws_read_ms = fm1_ms;
    pk = ws_load_max / (half / 100u);
    ws_load_max = 0;
    if (pk > ws_peak_hold) ws_peak_hold = pk;
    p = ws_str(p, "cpu "), p = ws_num(p, song.cpu_q8 * 100u / 256u);
    p = ws_str(p, "  peak "), p = ws_num(p, pk);
    p = ws_str(p, "  max "), p = ws_num(p, ws_peak_hold);
    p = ws_str(p, "  late "), p = ws_num(p, miss_count);
    *p = 0;
    q = ws_num(q, (ws_frames * 1000u + dt / 2u) / dt), q = ws_str(q, " fps  draw ");
    q = ws_num(q, ws_draw_us / 1000u), q = ws_str(q, " ms  ");
    if (ws_touch == WS_T_SOUND && fm1_ms - ws_touch_ms < 2500u) {
        q = ws_str(b, "swarm: "), q = ws_str(q, WS_SWARM[ws.sound].name);
    } else if (ws_touch == WS_T_KEYS && fm1_ms - ws_touch_ms < 2500u) {
        q = ws_str(b, "keys: "), q = ws_str(q, WS_KEYS[ws.ksound].name);
    } else if (ws_touch < WK_N && fm1_ms - ws_touch_ms < 2000u) {
        q = ws_str(q, KN[ws_touch]);
        q = ws_num(q, ws_touch == WK_LIGHTS ? ws_lights() : ws.knob[ws_touch]);
    } else {
        q = ws_num(q, ws.nv), q = ws_str(q, " voices  "), q = ws_num(q, WS_MHZ[ws_baud]), q = ws_str(q, " MHz");
    }
    *q = 0;
    ws_frames = 0;
    cv_begin(240u, 32u, 0);
    cv_text(6, 0, &AF_S, a, 0xC618u);
    cv_text(6, 15, &AF_S, b, 0xC618u);
    cv_blit(0, 208u);
}

/* ---- start, buttons and knobs, a frame (main.c) ---- */
static void ws_splash(void)
{
    lcd_fill(0, 0, 240, 240, 0);
    draw_text_line(0, 104, 240, &AF_L, "wakeswarm", 0xFFFFu, 0, 1);
    draw_text_line(0, 150, 240, &AF_S, "test build " WS_BUILD, 0x8410u, 0, 1);
    lcd_sync();
}
static void ws_fw_init(void)
{
    song.master_q12 = 2048;
    lcd_sync();
    fm1_lcd_baud(WS_BAUD[ws_baud]);
    ws_init();
    ws_view_init();
    for (uint32_t i = 0; i < WS_VH / WS_ROWS; i++) ws_was[i][0] = 1, ws_was[i][1] = 0;
}

static uint32_t ws_shown;                              /* the keys the picture knows of */
static uint8_t ws_shown_note[27];
static void ws_input(void)
{
    uint32_t rel = 0, btn = fm1_input_edges(&rel), k, ch;
    static const uint8_t KN[4] = {EN_K1, EN_K2, EN_K3, EN_K4};
    fm1_input_note_edges();
    if ((btn >> panel.btn[B_OCTUP]) & 1u && ws_oct < 2) ws_oct++;
    if ((btn >> panel.btn[B_OCTDN]) & 1u && ws_oct > -2) ws_oct--;
    for (k = 0; k < NE; k++) {
        int32_t s = panel_enc(k), v;
        uint32_t i;
        if (!s) continue;
        for (i = 0; i < 4u; i++)
            if (k == KN[i]) {
                v = (int32_t)ws.knob[i] + s * 4;
                ws.knob[i] = (uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v);
                ws_touch = (uint8_t)i;
                ws_touch_ms = fm1_ms;
            }
        if (k == EN_SELECT) {
            v = (int32_t)ws.nv + s;
            ws.nv = (uint32_t)(v < 4 ? 4 : v > (int32_t)WS_MAXV ? (int32_t)WS_MAXV : v);
        }
        if (k == EN_PRESET || k == EN_ALGO) {          /* (max and late: of this sound from here) */
            uint32_t sw = k == EN_PRESET, n = sw ? WS_NSWARM : WS_NKEYS, at = sw ? ws.sound : ws.ksound;
            at = (at + n + (s > 0 ? 1u : n - 1u)) % n;
            if (sw) ws.sound = (uint8_t)at;
            else ws.ksound = (uint8_t)at;
            ws_touch = sw ? WS_T_SOUND : WS_T_KEYS;
            ws_touch_ms = fm1_ms;
            ws_peak_hold = 0;
            miss_count = 0;
        }
    }
    if ((btn >> panel.btn[B_GLO]) & 1u) {
        ws_baud = (uint8_t)((ws_baud + 1u) % 4u);
        lcd_sync();
        fm1_lcd_baud(WS_BAUD[ws_baud]);
    }
    ch = fm1_in.notes ^ ws_shown;
    for (k = 0; ch && k < 27u; k++)
        if ((ch >> k) & 1u) {
            int on = (int)((fm1_in.notes >> k) & 1u);
            if (on) ws_shown_note[k] = (uint8_t)(53 + (int32_t)k + 12 * ws_oct);
            ws_view_note(ws_shown_note[k], k, on);
            ws_shown ^= 1u << k;
        }
}

static void ws_frame(void)
{
    static uint32_t last;
    uint32_t t0 = fm1_ticks(), now = fm1_ms, dt = now - last, c, us;
    uint8_t nl[FM1_NCOL] = {0};
    last = now;
    ws_view((float)(dt > 200u ? 200u : dt) * 0.001f, ws_lights());
    ws_show();
    us = (uint32_t)(fm1_ticks() - t0) / FM1_TICKS_PER_US;
    ws_draw_us += ((int32_t)us - (int32_t)ws_draw_us) / 8;
    ws_frames++;
    ws_readout();
    for (c = 0; c < 27u; c++)                          /* lit: the keys held, REC while it climbs */
        if ((fm1_in.notes >> c) & 1u) led_put(nl, 14u + c, 1);
    if (ws.tense) led_put(nl, panel.btn[B_REC], 1);
    if (!ws.asleep) led_put(nl, panel.btn[B_PLAY], 1);
    if (ws_oct > 0) led_put(nl, panel.btn[B_OCTUP], 1);
    if (ws_oct < 0) led_put(nl, panel.btn[B_OCTDN], 1);
    for (c = 0; c < FM1_NCOL; c++) fm1_led[c] = nl[c];
}

static void ws_uboot_msg(uint32_t left)                /* OCT- and OCT+ held: the update mode in so many seconds */
{
    char m[32], *p = ws_str(m, "update mode in ");
    p = ws_num(p, left);
    *p = 0;
    draw_text_line(0, 212, 240, &AF_M, m, 0xFFFFu, 0, 1);
    ws_read_ms = fm1_ms;
}
