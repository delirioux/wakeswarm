/* SPDX-License-Identifier: GPL-3.0-only */
/* (Overfall FM) dsp.c's small helpers (Felucca-Engines, MIT: the same bodies), for the code that runs from internal
 * RAM (OFS_FN, engines.c): always inlined and in that section, so nothing there calls into the flash, out of a
 * direct call's reach (the JieLi clang left dsp.c's clamp a call). engines.c switches the names to these around the
 * drum engine's include, and back after it */
#pragma once

OFS_FN static inline __attribute__((always_inline)) int32_t r_clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}
OFS_FN static inline __attribute__((always_inline)) int32_t r_mulq15(int32_t a, int32_t b) { return (a * b) >> 15; }
OFS_FN static inline __attribute__((always_inline)) int32_t r_mulq16(int32_t a, uint32_t k)
{
    return (int32_t)(((a >> 16) * (int32_t)k) + (int32_t)(((uint32_t)(a & 0xFFFF) * k) >> 16));
}
OFS_FN static inline __attribute__((always_inline)) int32_t r_sine_i(uint32_t ph)
{
    uint32_t i = ph >> 22;
    int32_t a = SINE[i], b = SINE[(i + 1u) & 1023u];
    return a + (((b - a) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}
OFS_FN static inline __attribute__((always_inline)) int32_t r_osc_tri(uint32_t ph)
{
    int32_t s = (int32_t)(ph >> 15);
    return s < 65536 ? s - 32768 : 98303 - s;
}
OFS_FN static inline __attribute__((always_inline)) int32_t r_softclip(int32_t x)
{
    int32_t a = x < 0 ? -x : x, i = a >> 8, y;
    if (i >= 256)
        y = TANH_Q15[256];
    else
        y = TANH_Q15[i] + (((TANH_Q15[i + 1] - TANH_Q15[i]) * (a & 255)) >> 8);
    return x < 0 ? -y : y;
}
OFS_FN static inline __attribute__((always_inline)) uint32_t r_noise32(int32_t *st)
{
    uint32_t s = (uint32_t)*st;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    *st = (int32_t)s;
    return s;
}
OFS_FN static inline __attribute__((always_inline)) void r_tsvf_coef_k(tsvf_t *c, int32_t cut, int32_t k)
{
    int32_t i, g, den;
    cut = r_clamp(cut, 0, 127 << 8);
    i = cut >> 8;
    g = SVF_G[i];
    if (i < 127)
        g += ((SVF_G[i + 1] - g) * (cut & 255)) >> 8;
    den = 4096 + ((g * (g + k)) >> 12);
    c->a1 = (int32_t)((4096u << 13) / (uint32_t)den);
    c->a2 = (c->a1 * g) >> 12;
    c->a3 = (c->a2 * g) >> 12;
}
OFS_FN static inline __attribute__((always_inline)) int32_t r_amp_at(const vmod_t *m, uint32_t i)
{
    int32_t x = (m->amp1 - m->amp0) * (int32_t)i;
    return m->amp0 + ((x + ((x >> 31) & (CTL - 1))) >> CTL_LOG2);
}
OFS_FN static inline __attribute__((always_inline)) int32_t r_voice_amp(int32_t s, const vmod_t *m, uint32_t i)
{
    return r_mulq15(r_mulq15(s, r_amp_at(m, i)), VOICE_FS);
}
OFS_FN static inline __attribute__((always_inline)) int32_t r_soft_knee(int32_t y, int32_t k)
{
    int32_t a = y < 0 ? -y : y;
    if (a <= k)
        return y;
    a = k + (r_softclip((a - k) * 2) >> 1);
    return y < 0 ? -a : a;
}
OFS_FN static inline __attribute__((always_inline)) uint32_t r_pitch_inc(uint32_t p)
{
    uint32_t i = p + 64u, o = (i * 21846u) >> 22;
    return PITCH_OCT[i - o * 192u] >> (10u - o);
}
