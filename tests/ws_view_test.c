/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 delirioux */
/* WakeSwarm's picture on a computer: pictures of it asleep, on a chord, loose and falling asleep, as .ppm files in the
 * folder given. cc -O1 -g -fsanitize=undefined,address -Ibuild/gen tests/ws_view_test.c && ./a.out /tmp */
#include <stdio.h>
#define WS_POOL
#define WS_RATE 44117.647f
#include "../firmware/src/ws_core.c"
#include "../firmware/src/ws_view.c"
static const char *dir;
static void go(float s, float fps)
{
    int32_t o[64];
    static double sec;
    uint32_t i, n = (uint32_t)(s * fps);
    for (i = 0; i < n; i++) {
        for (sec += 1.0 / fps; sec > 0; sec -= 32 / 44117.647) ws_render(o, 32, 4096);
        ws_view(1.0f / fps, 260);
    }
}
static void snap(const char *name)
{
    char p[256];
    uint32_t i;
    FILE *f;
    snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    f = fopen(p, "wb");
    fprintf(f, "P6 240 %u 255\n", WS_VH);
    for (i = 0; i < 240 * WS_VH; i++) {
        uint32_t c = ws_pal[((uint8_t *)ws_fb)[i]];
        c = (c >> 8 | c << 8) & 0xFFFF;
        fputc((int)(c >> 11) * 255 / 31, f), fputc((int)(c >> 5 & 63) * 255 / 63, f), fputc((int)(c & 31) * 255 / 31, f);
    }
    fclose(f);
}
static void key(uint32_t n, int on) { ws_note(n, on); ws_view_note(n, (n + 120 - 53) % 27, on); }
int main(int c, char **v)
{
    float fps = c > 2 ? 30.0f : 13.0f;
    dir = v[1];
    ws_init(), ws_view_init();
    go(5, fps), snap("1asleep");
    key(60, 1), go(.2f, fps), snap("2woken"), key(63, 1), key(67, 1), go(2, fps), snap("3chord");
    key(60, 0), key(63, 0), key(67, 0), key(65, 1), key(68, 1), key(72, 1), go(1.5f, fps), snap("4other");
    key(65, 0), key(68, 0), key(72, 0), ws_tension(1), go(3.5f, fps), snap("5loose"), ws_tension(0), go(.3f, fps), snap("6drop");
    go(2, fps), ws_sleep(), go(2.2f, fps), snap("7dozing"), go(5, fps), snap("8asleep");
    return 0;
}
