/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 delirioux */
/* WakeSwarm's sound on a computer: levels, landing on the chord, climbing and dropping, falling asleep, no overflow
 * (built with -fsanitize=undefined,address). cc -O1 -g -fsanitize=undefined,address -Ibuild/gen tests/ws_test.c -lm && ./a.out */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#define WS_POOL
#define WS_RATE 44117.647f
#include "../firmware/src/ws_core.c"
static int bad;
#define OK(c, ...) do { printf("%s ", (c) ? "ok  " : "FAIL"); printf(__VA_ARGS__); puts(""); bad |= !(c); } while (0)
static double pk, rms;
static void run(double s)
{
    uint32_t b, i, n = (uint32_t)(s * 44117.647 / 32);
    double e = 0;
    int32_t o[64];
    pk = 0;
    for (b = 0; b < n; b++) {
        ws_render(o, 32, 4096);
        for (i = 0; i < 64; i++) { double x = o[i] / 32768.0; e += x * x; if (fabs(x) > pk) pk = fabs(x); }
    }
    rms = 10 * log10(e / (n * 64.0) + 1e-12);
}
static int landed(void)
{
    uint32_t i, k = 0;
    for (i = 0; i < ws.nv; i++) {
        double p = ws.v[i].cur / 65536.0, q = floor(p + .5);
        if (fabs(p - q) < .05 && ((ws.pcs >> ((int)q % 12)) & 1)) k++;
    }
    return k == ws.nv;
}
int main(void)
{
    uint32_t i, v;
    double f;
    ws_init();
    ws.knob[WK_WILD] = 0;
    f = ws_hz(69);
    OK(fabs(f - 440) < .1, "A4 %.3f Hz", f);
    f = ws_hz(41);
    OK(fabs(f - 87.307) < .03, "F2 %.3f Hz", f);
    for (i = 0, v = 0; i < WS_NSWARM; i++) v += ws.pid[i] < 0;
    for (i = 0; i < WS_NKEYS; i++) v += ws.kpid[i] < 0;
    OK(v == 0, "every sound offered is one of Overfall's");
    run(2);
    OK(pk == 0, "asleep: silent");
    ws_note(60, 1), ws_note(63, 1), ws_note(67, 1);
    run(1.2);
    OK(landed(), "lands on C minor (%.1f dB, peak %.2f)", rms, pk);
    run(1);
    OK(rms > -30 && rms < -8 && pk <= 1.0, "level %.1f dB, peak %.2f", rms, pk);
    ws_note(60, 0), ws_note(63, 0), ws_note(67, 0);
    run(2);
    OK(rms > -32 && rms < -10, "the swarm alone %.1f dB, peak %.2f", rms, pk);
    ws_note(68, 1);
    run(1.2);
    ws_note(68, 0);
    OK(landed(), "lands again");
    ws_tension(1);
    run(5);
    OK(!landed() && ws.climb > 14 * WS_Q, "tension: loose, climbed %.1f", ws.climb / 65536.0);
    ws_tension(0);
    run(1.5);
    OK(landed(), "drops on the chord");
    for (v = 4; v <= 12; v += 2) {
        ws.nv = v;
        ws.knob[WK_SWARM] = ws.knob[WK_BRIGHT] = ws.knob[WK_WILD] = 100;
        run(3);
        OK(pk <= 1.0 && rms < -4 && rms > -30, "%u voices, all up: %.1f dB, peak %.2f", v, rms, pk);
    }
    ws.nv = 8, ws.knob[WK_SWARM] = 60, ws.knob[WK_BRIGHT] = 50, ws.knob[WK_WILD] = 0;
    run(121);
    OK(ws.doze && !ws.asleep, "nodding off after two minutes");
    run(51);
    OK(ws.asleep, "asleep");
    run(6);
    run(1);
    OK(rms < -80, "silent again (%.0f dB)", rms);
    ws_note(64, 1);
    run(.5);
    OK(!ws.asleep && rms > -40, "a key wakes it");
    for (v = 0; v < WS_NSWARM; v++) {                           /* every sound, changed while it plays */
        ws.sound = (uint8_t)v, ws.ksound = (uint8_t)(v % WS_NKEYS);
        ws_note(57 + v % 12, 1), run(1.5), ws_note(57 + v % 12, 0);
        if (pk > 1.0 || rms < -45) OK(0, "%s: %.1f dB, peak %.2f", WS_SWARM[v].name, rms, pk);
    }
    ws_note(64, 1);
    ws_sleep();
    ws_note(64, 0);
    run(5);
    OK(ws.asleep, "PLAY puts it to sleep");
    srand(1);                                                  /* hands all over it */
    pk = 0;
    for (i = 0; i < 6000; i++) {
        double p = pk;
        ws_note(41 + rand() % 51, rand() % 3 != 0);
        if (rand() % 40 == 0) ws_tension(rand() & 1);
        if (rand() % 200 == 0) ws_sleep();
        if (rand() % 50 == 0) ws.sound = (uint8_t)((uint32_t)rand() % WS_NSWARM), ws.ksound = (uint8_t)((uint32_t)rand() % WS_NKEYS);
        ws.knob[rand() % WK_N] = (uint8_t)(rand() % 101);
        if (rand() % 30 == 0) ws.nv = 4 + (uint32_t)rand() % 9;
        run(.02);
        if (p > pk) pk = p;
    }
    OK(pk <= 1.0, "two minutes of mauling: peak %.2f", pk);
    return bad;
}
