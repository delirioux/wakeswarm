/* SPDX-License-Identifier: GPL-3.0-only */
/* OVERFALL: Overfall's own synths on the FM-1 (github.com/delirioux/overfall, of_synth.h oan_render ofm_render and
 * of_engines.h pm_* nt_* wt_* me_*, GPL-3.0, the same author's), as a Felucca engine (engines.c includes this, the
 * last engine: ENGI_OVERFALL): ANALOG (two band-limited oscillators, a state-variable filter, two envelopes), FM (four
 * operators, four algorithms), PHYS (a plucked string, an electric and an amp guitar, a flute, struck bars and bells,
 * rain, drops, a waterfall, thunder, a scratch), WAVE (eight tables of eight frames, tools/gen_of_wavetables.py) and
 * REELTAPE (a tape per key). The sounds are Overfall's patches as they are (sa_ofsounds.inc, tools/gen_of_sounds.py);
 * EDIT 1 (P_E0) picks one, EDIT 2 (P_E1) is Overfall's BRIGHT (64: as made), what Overfall FM's CUTOFF moves.
 *
 * Floats on the FPU, per sample, as Overfall; its control rate (16 samples) inside Felucca's blocks. The maths (vd_*:
 * the sine, 2^x, the polyBLEP waves, the filter, the envelopes, the noise) are the VIBE FM SDK's (vibe_dsp, Apache-2.0,
 * Sven Trogus), so the sounds come out as they do in Overfall. Its own envelopes are the voice's amplitude (ownenv).
 * What the FM-1 cannot hold is smaller: five voices a part; a string's or a pipe's delay line 1024 int16 samples (down
 * to 43 Hz; Overfall's: 2048 floats), the cave's echo of DROPS 9 ms (Overfall's 37); the wavetables' top band (4
 * harmonics) is the 16 one; GRAIN (sources and samples) is a WAVE pad close to it (the generator). */

#include "sa_ofwt.h"                              /* OFS_WT[8][8][2][256] (build/gen) */

/* (Overfall FM) on the FM-1 the whole engine runs from internal RAM (.ram_text, copied there at boot), not from the
 * flash through the cache: its float voices are the heaviest code in the audio (M-VAVE's own DX7 voices, Melodee's
 * and Frodhes' engines run from RAM too). Its tables stay in the flash. RAM is out of a direct call's reach from the
 * flash (23 bits): the firmware calls in through the engine's table or OFS_FAR (engines.c), and the engine calls
 * nothing in the flash (its own sqrt below). OFS_FN on each function: the section attribute, as the flash driver's
 * RAMFN (the JieLi clang ignores #pragma clang section, too old for it) */
#ifndef OFS_FN                                     /* (engines.c defines it; the host tests here) */
#if defined(OFS_RAMCODE) && OFS_RAMCODE
#define OFS_FN __attribute__((section(".ram_text.ofs")))
#else
#define OFS_FN
#endif
#endif
/* (the JieLi clang left dsp.c's clamp a call into the flash, out of reach: the engine's own, always inlined) */
OFS_FN static inline __attribute__((always_inline)) int32_t ofs_clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}
#define clamp(v, lo, hi) ofs_clamp(v, lo, hi)

#define OFS_SR 44100.0f
#define OFS_SUB 16
#define OFS_POLY 5
#define OFS_PN 1024
#define OFS_GAIN 56000.0f                         /* Overfall's one voice (about 0.42) as loud as Felucca's (VOICE_FS) */
#ifndef OFS_TRIMS
#define OFS_TRIMS 1                               /* (the trims' measurement: 0) */
#endif

/* ---- the VIBE FM SDK's maths (Apache-2.0) ---- */
OFS_FN static inline float vd_clamp(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
OFS_FN static inline float vd_absf(float v) { return v < 0 ? -v : v; }
OFS_FN static float vd_sin(float ph)
{
    ph -= (float)(int)ph;
    if (ph < 0) ph += 1.0f;
    float x = ph * 6.28318530717959f - 3.14159265358979f;
    float y = 1.27323954f * x - 0.405284735f * x * vd_absf(x);
    y = 0.225f * (y * vd_absf(y) - y) + y;
    return -y;
}
OFS_FN static float vd_exp2(float x)
{
    if (x < -126.0f) return 0.0f;
    if (x > 126.0f) x = 126.0f;
    int i = (int)x;
    if (x < 0 && x != (float)i) i--;
    float f = x - (float)i;
    float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
    union { float f; uint32_t i; } b;
    b.i = (uint32_t)(i + 127) << 23;
    return p * b.f;
}
OFS_FN static float vd_log2(float x)
{
    if (x <= 0) return -126.0f;
    union { float f; uint32_t i; } b;
    b.f = x;
    int e = (int)((b.i >> 23) & 255) - 127;
    b.i = (b.i & 0x007FFFFF) | 0x3F800000;
    float m = b.f;
    float p = -1.7417939f + (2.8212026f + (-1.4699568f + (0.44717955f - 0.056570851f * m) * m) * m) * m;
    return p * 1.4426950f + (float)e;
}
OFS_FN static inline float vd_tanh(float x)
{
    if (x > 3) return 1;
    if (x < -3) return -1;
    float x2 = x * x;
    return x * (27 + x2) / (27 + 9 * x2);
}
#if defined(OFS_RAMCODE) && OFS_RAMCODE
OFS_FN static inline float vd_sqrt(float x)               /* (Overfall FM) Tuna's sqrtf (tuna_libm.c), here in RAM */
{
    if (x <= 0) return 0;
    union { float f; uint32_t u; } b = {x};
    b.u = 0x1FBD1DF5u + (b.u >> 1);
    float y = b.f;
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    return y;
}
#else
OFS_FN static inline float vd_sqrt(float x) { return x <= 0 ? 0 : __builtin_sqrtf(x); }
#endif
OFS_FN static inline float vd_mtof(float n) { return 440.0f * vd_exp2((n - 69.0f) / 12.0f); }
OFS_FN static inline float vd_coef(float s, float sr) { return s <= 0 ? 0 : vd_exp2(-1.442695f / (s * sr)); }
typedef struct { uint32_t s; } vd_noise;
OFS_FN static inline float vd_noise_next(vd_noise *n)
{
    uint32_t x = n->s ? n->s : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    n->s = x;
    return (float)(int32_t)x * (1.0f / 2147483648.0f);
}
OFS_FN static inline float vd_blep(float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}
OFS_FN static inline float vd_saw(float ph, float dt) { return 2.0f * ph - 1.0f - vd_blep(ph, dt); }
OFS_FN static inline float vd_square(float ph, float dt)
{
    float v = ph < 0.5f ? 1.0f : -1.0f, p2 = ph + 0.5f;
    if (p2 >= 1.0f) p2 -= 1.0f;
    return v + vd_blep(ph, dt) - vd_blep(p2, dt);
}
typedef struct { float ic1, ic2; } vd_svf;
typedef struct { float lp, bp, hp; } vd_svf_out;
typedef struct { float k, a1, a2, a3; } vd_svf_c;
OFS_FN static void vd_svf_set(vd_svf_c *c, float fc, float q, float sr)
{
    fc = vd_clamp(fc, 10.0f, sr * 0.45f);
    float ph = fc / sr * 0.5f, g = vd_sin(ph) / vd_sin(ph + 0.25f);
    c->k = 1.0f / (q > 0.3f ? q : 0.3f);
    c->a1 = 1.0f / (1.0f + g * (g + c->k)); c->a2 = g * c->a1; c->a3 = g * c->a2;
}
OFS_FN static inline vd_svf_out vd_svf_tick(vd_svf *f, const vd_svf_c *c, float in)
{
    float v3 = in - f->ic2, v1 = c->a1 * f->ic1 + c->a2 * v3, v2 = f->ic2 + c->a2 * f->ic1 + c->a3 * v3;
    f->ic1 = 2.0f * v1 - f->ic1; f->ic2 = 2.0f * v2 - f->ic2;
    vd_svf_out o = {v2, v1, in - c->k * v1 - v2};
    return o;
}
typedef struct { float level, a_inc, d_coef, r_coef, sustain; int stage; } vd_env;   /* 0 off 1 a 2 d 3 r */
OFS_FN static void vd_env_set(vd_env *e, float a, float d, float s, float r, float sr)
{
    e->a_inc = a > 0.0005f ? 1.0f / (a * sr) : 1.0f;
    e->d_coef = vd_coef(d / 3.0f, sr);
    e->r_coef = vd_coef(r / 3.0f, sr);
    e->sustain = s;
}
OFS_FN static inline void vd_env_gate(vd_env *e, int on) { e->stage = on ? 1 : (e->stage ? 3 : 0); }
OFS_FN static inline float vd_env_next(vd_env *e)
{
    switch (e->stage) {
    case 1: e->level += e->a_inc; if (e->level >= 1.0f) { e->level = 1.0f; e->stage = 2; } break;
    case 2: e->level = e->sustain + (e->level - e->sustain) * e->d_coef; break;
    case 3: e->level *= e->r_coef; if (e->level < 0.0001f) { e->level = 0; e->stage = 0; } break;
    default: e->level = 0;
    }
    return e->level;
}
/* (Overfall FM, CPU) m samples of an envelope at once, as m calls of vd_env_next (the decay's and the release's
 * coefficient to the m-th power, the attack's line to its top and the decay on from there): for one read once a
 * sub-block only (ANALOG's filter envelope), not a sample */
OFS_FN static inline float vd_pow_n(float c, int m)
{
    float r = 1.0f;
    while (m) { if (m & 1) r *= c; c *= c; m >>= 1; }
    return r;
}
OFS_FN static inline void vd_env_skip(vd_env *e, int m)
{
    if (e->stage == 1) {
        int k = e->a_inc > 0.0f ? (int)((1.0f - e->level) / e->a_inc) + 1 : m + 1;   /* (the steps to the top) */
        if (k > m) { e->level += e->a_inc * (float)m; return; }
        e->level = 1.0f;
        e->stage = 2;
        m -= k;
    }
    if (e->stage == 2) e->level = e->sustain + (e->level - e->sustain) * vd_pow_n(e->d_coef, m);
    else if (e->stage == 3) {
        e->level *= vd_pow_n(e->r_coef, m);
        if (e->level < 0.0001f) { e->level = 0; e->stage = 0; }
    } else if (e->stage == 0) e->level = 0;
}
OFS_FN static inline float of_lerp(float a, float b, float t) { return a + (b - a) * t; }
OFS_FN static inline float of_pole(float x)
{
    return x > -0.02f ? 1.0f + x * (1.0f + x * (0.5f + x * 0.16666667f)) : vd_exp2(x * 1.4426950f);
}

/* ---- Overfall's patches (of_core.h) ---- */
typedef struct {
    uint8_t wave1, wave2;
    float tune2, detune, mix2, noise, cutoff, res, env_amt, fa, fd, fs, fr, aa, ad, as, ar, drive, glide;
} ofs_an;
typedef struct {
    uint8_t algo;
    float ratio[4], level[4], decay[4], sustain[4], feedback, attack, release, vel_bright;
} ofs_fm;
enum { OPM_STRING, OPM_BLOWN, OPM_MARIMBA, OPM_VIBES, OPM_BELL, OPM_KALIMBA, OPM_RAIN, OPM_DROPS, OPM_FALLS, OPM_THUNDER,
       OPM_SLEIGH, OPM_HANDBELL, OPM_CHURCH, OPM_CELESTA, OPM_EGTR, OPM_DGTR, OPM_SCRATCH, OPM_COUNT };
OFS_FN static inline int opm_str(int t) { return t == OPM_STRING || t == OPM_EGTR || t == OPM_DGTR; }
OFS_FN static inline int opm_nature(int t) { return t >= OPM_RAIN && t <= OPM_THUNDER; }
typedef struct { uint8_t type; float decay, bright, body, hard, detune, release, vib; } ofs_pm;
typedef struct {
    uint8_t table;
    float pos, pos_env, pos_decay, lfo_rate, lfo_pos, detune, cutoff, res, env_amt, aa, ad, as, ar;
} ofs_wt;
enum { OME_STRINGS, OME_FLUTE, OME_CHOIR, OME_BRASS, OME_N };
typedef struct { uint8_t tape; float tone, wobble, age, attack, length, release; uint8_t vel; } ofs_me;
enum { OFE_AN, OFE_FM, OFE_PM, OFE_WT, OFE_ME };
typedef struct {
    uint8_t engine;
    union { ofs_an an; ofs_fm fm; ofs_pm pm; ofs_wt wt; ofs_me me; } p;
} ofs_patch;

#define OFS(name, role, e, b0, b1, b2, f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, \
            f18, f19) OFS_##e(b0, b1, b2, f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, \
                              f18, f19),
#define OFS_OFE_AN(b0, b1, b2, f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19) \
    {OFE_AN, .p.an = {(uint8_t)(b0), (uint8_t)(b1), f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16}}
#define OFS_OFE_FM(b0, b1, b2, f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19) \
    {OFE_FM, .p.fm = {(uint8_t)(b0), {f0, f1, f2, f3}, {f4, f5, f6, f7}, {f8, f9, f10, f11}, {f12, f13, f14, f15}, f16, f17, \
                      f18, f19}}
#define OFS_OFE_PM(b0, b1, b2, f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19) \
    {OFE_PM, .p.pm = {(uint8_t)(b0), f0, f1, f2, f3, f4, f5, f6}}
#define OFS_OFE_WT(b0, b1, b2, f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19) \
    {OFE_WT, .p.wt = {(uint8_t)(b0), f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12}}
#define OFS_OFE_ME(b0, b1, b2, f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19) \
    {OFE_ME, .p.me = {(uint8_t)(b0), f0, f1, f2, f3, f4, f5, (uint8_t)(b1)}}
static const ofs_patch OFS_PATCH[] = {
#include "sa_ofsounds.inc"
#define OFSX(n, r, v, gl, vb, w, rv, dl, ...) OFS(n, r, __VA_ARGS__)
#include "sa_ofsounds_port.inc"   /* (Sardine's sounds as OVERFALL patches) */
#undef OFSX
};
#undef OFS
#define OFS_NPATCH ((int)(sizeof OFS_PATCH / sizeof OFS_PATCH[0]))
/* each sound's level trim, half-dB steps (measured: tests/sa_ofsynth_test.c --trims), so the list plays at one loudness */
static const int8_t OFS_TRIM[] = {
#include "sa_oftrim.inc"
};
_Static_assert(sizeof OFS_TRIM == OFS_NPATCH, "a trim per sound: run tests/sa_ofsynth_test.c --trims");

/* ---- a voice (Overfall's of_voice, without the sample and the grains) ---- */
typedef struct {
    uint8_t active, held, note, pm_type;
    float vel, freq;
    uint32_t age;
    float ph1, ph2;
    vd_svf flt; vd_svf_c fc;
    vd_env amp, fenv;
    vd_noise nz;
    float oph[4], oenv[4], fb_prev;
    int32_t pm_w; float pm_lp, pm_lp2, pm_t, pm_len;
    float md[4][2], mc[4][2], mg[4];
    int16_t pid;                                  /* the patch it plays (another one: it ends) */
    uint8_t kill;                                 /* (the side's, dropped under load: the blocks left of its fade, OFS_KILL) */
    float gain;                                   /* its trim */
    float hy;                                     /* (Overfall FM) at half rate: the last sample computed (between) */
    union { int16_t s[OFS_PN]; float f[OFS_PN / 2]; } b;   /* the string's or the pipe's line; nature's state */
} ofs_voice_t;
ENG_MEM_FITS("OVERFALL", sizeof(ofs_voice_t) * OFS_POLY);
#define OFS_NP (NPART + 2)                       /* (Overfall FM: Felucca's parts, then ARP and SFX, the side's) */
static uint32_t ofs_clock[OFS_NP];                /* samples, a part's (REELTAPE's springs: differences only, so a wrap
                                                  * after 27 hours is harmless) */
static float ofs_wow[OFS_NP][2];                  /* REELTAPE's motor: its two slow phases, in turns, kept within 0..1 (as
                                                  * Overfall's from its clock, which loses its fractions after hours) */
static uint32_t ofs_ages;

OFS_FN static ofs_voice_t *ofs_voice_of(track_t *t, voice_t *v)
{
    if (t < &trk[0] || t >= &trk[NPART]) return 0;
    uint32_t i = (uint32_t)(v - t->v);
    return i < OFS_POLY ? (ofs_voice_t *)ENG_MEM(t - trk) + i : 0;
}
/* ---- (Overfall FM) a track's sound edited (sa_px.h): its patch copied and changed, kept per slot (the three synth
 * tracks, then ARP and SFX); the glue sets it, the voices of that slot playing that patch take it ---- */
#include <stddef.h>
#include "sa_px.h"
#define OFS_PXO(f) ((uint16_t)offsetof(ofs_patch, f))
#define OFS_PXB 0x8000u                                /* (a byte field: an enum) */
static const uint16_t OFS_PX_AN[] = {OFS_PXO(p.an.wave1) | OFS_PXB, OFS_PXO(p.an.wave2) | OFS_PXB, OFS_PXO(p.an.mix2),
    OFS_PXO(p.an.tune2), OFS_PXO(p.an.detune), OFS_PXO(p.an.noise), OFS_PXO(p.an.glide), OFS_PXO(p.an.cutoff),
    OFS_PXO(p.an.res), OFS_PXO(p.an.drive), OFS_PXO(p.an.env_amt), OFS_PXO(p.an.fa), OFS_PXO(p.an.fd), OFS_PXO(p.an.fs),
    OFS_PXO(p.an.fr), OFS_PXO(p.an.aa), OFS_PXO(p.an.ad), OFS_PXO(p.an.as), OFS_PXO(p.an.ar)};
static const uint16_t OFS_PX_FM[] = {OFS_PXO(p.fm.algo) | OFS_PXB, OFS_PXO(p.fm.feedback), OFS_PXO(p.fm.vel_bright),
    OFS_PXO(p.fm.ratio[0]), OFS_PXO(p.fm.ratio[1]), OFS_PXO(p.fm.ratio[2]), OFS_PXO(p.fm.ratio[3]),
    OFS_PXO(p.fm.level[0]), OFS_PXO(p.fm.level[1]), OFS_PXO(p.fm.level[2]), OFS_PXO(p.fm.level[3]),
    OFS_PXO(p.fm.decay[0]), OFS_PXO(p.fm.decay[1]), OFS_PXO(p.fm.decay[2]), OFS_PXO(p.fm.decay[3]),
    OFS_PXO(p.fm.sustain[0]), OFS_PXO(p.fm.sustain[1]), OFS_PXO(p.fm.sustain[2]), OFS_PXO(p.fm.sustain[3]),
    OFS_PXO(p.fm.attack), OFS_PXO(p.fm.release)};
static const uint16_t OFS_PX_PM[] = {OFS_PXO(p.pm.type) | OFS_PXB, OFS_PXO(p.pm.bright), OFS_PXO(p.pm.body),
    OFS_PXO(p.pm.hard), OFS_PXO(p.pm.detune), OFS_PXO(p.pm.vib), OFS_PXO(p.pm.decay), OFS_PXO(p.pm.release)};
static const uint16_t OFS_PX_WT[] = {OFS_PXO(p.wt.table) | OFS_PXB, OFS_PXO(p.wt.pos), OFS_PXO(p.wt.detune),
    OFS_PXO(p.wt.pos_env), OFS_PXO(p.wt.pos_decay), OFS_PXO(p.wt.lfo_rate), OFS_PXO(p.wt.lfo_pos), OFS_PXO(p.wt.cutoff),
    OFS_PXO(p.wt.res), OFS_PXO(p.wt.env_amt), OFS_PXO(p.wt.aa), OFS_PXO(p.wt.ad), OFS_PXO(p.wt.as), OFS_PXO(p.wt.ar)};
static const uint16_t OFS_PX_ME[] = {OFS_PXO(p.me.tape) | OFS_PXB, OFS_PXO(p.me.tone), OFS_PXO(p.me.wobble),
    OFS_PXO(p.me.age), OFS_PXO(p.me.attack), OFS_PXO(p.me.length), OFS_PXO(p.me.release), OFS_PXO(p.me.vel) | OFS_PXB};
_Static_assert(PX_LEN(OFS_PX_AN) == PX_LEN(PXD_AN) && PX_LEN(OFS_PX_FM) == PX_LEN(PXD_FM) &&
               PX_LEN(OFS_PX_PM) == PX_LEN(PXD_PM) && PX_LEN(OFS_PX_WT) == PX_LEN(PXD_WT) &&
               PX_LEN(OFS_PX_ME) == PX_LEN(PXD_ME), "a parameter each");
/* (the sound pages' editing, ofs_px_map to ofs_px_set: in the flash, no OFS_FN, beside memcpy; ofs_px_slot and ofs_pp
 * always inlined into both) */
static const uint16_t *ofs_px_map(int e, int *n)
{
    switch (e) {
    case OFE_AN: *n = PX_LEN(OFS_PX_AN); return OFS_PX_AN;
    case OFE_FM: *n = PX_LEN(OFS_PX_FM); return OFS_PX_FM;
    case OFE_PM: *n = PX_LEN(OFS_PX_PM); return OFS_PX_PM;
    case OFE_WT: *n = PX_LEN(OFS_PX_WT); return OFS_PX_WT;
    case OFE_ME: *n = PX_LEN(OFS_PX_ME); return OFS_PX_ME;
    default: *n = 0; return 0;
    }
}
#define OFS_PXSLOTS 5                                  /* LEAD CHORD BASS (their tracks), ARP SFX (the sides) */
static ofs_patch ofs_px[OFS_PXSLOTS] __attribute__((section(".pool")));
static uint16_t ofs_px_on[OFS_PXSLOTS];               /* the patch + 1 it holds (0: none) */
OFS_FN static inline __attribute__((always_inline)) int ofs_px_slot(int part)                /* a voice's part (0..NPART-1 tracks, NPART + side) */
{
    return part < 3 ? part : part >= NPART && part < NPART + 2 ? 3 + part - NPART : -1;
}
OFS_FN static inline __attribute__((always_inline)) const ofs_patch *ofs_pp(int part, int pid)
{
    int k = ofs_px_slot(part);
    return k >= 0 && ofs_px_on[k] == (uint16_t)(pid + 1) ? &ofs_px[k] : &OFS_PATCH[pid];
}
/* a parameter's value in patch pid as it is made (the screen's starting point) */
__attribute__((unused)) static float ofs_px_get(int pid, int i)
{
    int n;
    pid = clamp(pid, 0, OFS_NPATCH - 1);
    const uint16_t *m = ofs_px_map(OFS_PATCH[pid].engine, &n);
    if (!m || i < 0 || i >= n) return 0.0f;
    const uint8_t *b = (const uint8_t *)&OFS_PATCH[pid] + (m[i] & 0x7FFFu);
    if (m[i] & OFS_PXB) return (float)*b;
    float f;
    memcpy(&f, b, sizeof f);
    return f;
}
/* slot k plays patch pid with the edits v (SA_PX_N bytes, 0 its own); none (v 0, or every byte 0): as made */
__attribute__((unused)) static void ofs_px_set(int k, int pid, const uint8_t *v)
{
    if ((unsigned)k >= OFS_PXSLOTS) return;
    int n, any = 0, nd;
    pid = clamp(pid, 0, OFS_NPATCH - 1);
    const uint16_t *m = ofs_px_map(OFS_PATCH[pid].engine, &n);
    const sa_pxd *d = sa_px_list(OFS_PATCH[pid].engine, &nd);
    for (int i = 0; v && m && i < n; ++i) any |= v[i];
    if (!any) { ofs_px_on[k] = 0; return; }
    ofs_px_on[k] = 0;                                  /* (the voices on the preset while it is made) */
    ofs_px[k] = OFS_PATCH[pid];
    for (int i = 0; i < n && i < nd; ++i) {
        if (!v[i]) continue;
        float x = sa_px_val(&d[i], v[i]);
        uint8_t *b = (uint8_t *)&ofs_px[k] + (m[i] & 0x7FFFu);
        if (m[i] & OFS_PXB) *b = (uint8_t)(x + 0.5f);
        else memcpy(b, &x, sizeof x);
    }
    ofs_px_on[k] = (uint16_t)(pid + 1);
}
OFS_FN static inline const ofs_patch *ofs_patch_of(const track_t *t)
{
    return ofs_pp((int)(t - trk) % NPART, clamp(t->p[P_E0], 0, OFS_NPATCH - 1));
}

/* ---- the wavetables ---- */
#define OWT_F 8
#define OWT_N 256
OFS_FN static inline float owt_read(const int16_t *w, float ph)
{
    float p = ph * OWT_N;
    int i = (int)p;
    float f = p - i, a = w[i & (OWT_N - 1)];
    return (a + (w[(i + 1) & (OWT_N - 1)] - a) * f) * (1.0f / 32767.0f);
}
OFS_FN static inline const int16_t *owt_tab(int t, int f, int lvl) { return OFS_WT[t & 7][f & 7][lvl ? 1 : 0]; }
OFS_FN static inline int owt_lvl(float pf) { return pf * 64.0f < OFS_SR * 0.45f ? 0 : 1; }

/* ---- ANALOG (of_synth.h) ---- */
OFS_FN static inline float oan_wave(int w, float ph, float dt)
{
    switch (w) {
    case 0: return vd_saw(ph, dt);
    case 1: return vd_square(ph, dt);
    case 2: { float t = ph < 0.5f ? ph : 1.0f - ph; return 4.0f * t - 1.0f; }
    default: return vd_sin(ph);
    }
}
/* (Overfall FM) the track's RESO and ENV on the sound being rendered: -1..+1, 0 the sound as made (RESO 30, ENV 50).
 * RESO: ANALOG and WAVETABLE the filter's resonance, FM the edge (the modulators' depth, the feedback), PHYSICAL the ring; ENV: ANALOG and WAVETABLE how
 * far the filter (and the wave) sweeps on a note, FM how fast the brightness falls after the attack, PHYSICAL how hard
 * the note is struck */
static float ofs_mr, ofs_menv;
OFS_FN static void ofs_macros(int reso, int env)
{
    ofs_mr = reso >= 30 ? (float)(reso - 30) * (1.0f / 70.0f) : (float)(reso - 30) * (1.0f / 30.0f);
    ofs_menv = (float)(env - 50) * (1.0f / 50.0f);
}
OFS_FN static float ofs_res_of(float res)                /* a filter's resonance 0..1, RESO on it */
{
    float r = res * vd_exp2(ofs_mr * 1.5f) + (ofs_mr > 0.0f ? ofs_mr * 0.5f : 0.0f);
    return r > 1.4f ? 1.4f : r;
}
OFS_FN static float ofs_env_of(float amt)                /* a filter envelope's reach (octaves), ENV on it */
{
    float a = amt * (1.0f + ofs_menv) + (ofs_menv > 0.0f ? ofs_menv * 2.0f : 0.0f);
    return a < 0.0f ? 0.0f : a;
}
/* (Overfall FM, CPU) half rate: BASS's and PAD's tracks (the glue sets it a block, by ROLE): their ANALOG and
 * WAVETABLE voices computed every other sample (the oscillators twice the step, the filter set for 22 kHz, its top
 * 9.9 kHz), the samples between the halfway of the two either side; the envelopes still a sample each. Half the work, a
 * bass's or a pad's sound under 10 kHz as it was */
static volatile uint8_t ofs_half[6];
OFS_FN static void oan_render(ofs_voice_t *v, const ofs_an *p, float fb, float *out, int n, int half)
{
    const float env_amt = ofs_env_of(p->env_amt), res = ofs_res_of(p->res);
    float bright = vd_exp2((fb - 0.5f) * 2.5f);
    float d2 = vd_exp2((p->tune2 + p->detune * 0.01f) / 12.0f);
    float keytrk = vd_exp2((v->note - 60) * 0.5f / 12.0f);
    float m1 = 1.0f - 0.5f * p->mix2, m2 = p->mix2;
    float drive = 1.0f + 3.0f * p->drive;
    for (int s0 = 0; s0 < n; s0 += OFS_SUB) {
        int m = n - s0 < OFS_SUB ? n - s0 : OFS_SUB;
        float fe = v->fenv.level;
        float cut = p->cutoff * keytrk * bright * vd_exp2(env_amt * fe * (0.6f + 0.4f * v->vel));
        float sr = half ? OFS_SR * 0.5f : OFS_SR;
        cut = vd_clamp(cut, 30.0f, sr * 0.45f);
        vd_svf_set(&v->fc, cut, 0.5f + res * 6.0f, sr);
        float dt1 = v->freq / sr, dt2 = v->freq * d2 / sr;
        vd_env_skip(&v->fenv, m);                  /* ((Overfall FM, CPU) the filter's envelope: read once a sub-block,
                                                    * stepped so: m samples at once, not each) */
        for (int i = 0; i < m; i += 1 + half) {
            float x = oan_wave(p->wave1, v->ph1, dt1) * m1;
            if (m2 != 0.0f) x += oan_wave(p->wave2, v->ph2, dt2) * m2;   /* ((CPU) BLEND at 0: no second oscillator) */
            if (p->noise > 0.0f) x += vd_noise_next(&v->nz) * p->noise;
            v->ph1 += dt1; if (v->ph1 >= 1.0f) v->ph1 -= 1.0f;
            v->ph2 += dt2; if (v->ph2 >= 1.0f) v->ph2 -= 1.0f;
            vd_svf_out o = vd_svf_tick(&v->flt, &v->fc, x);
            float a = vd_env_next(&v->amp);
            float y = o.lp;
            if (p->drive > 0.0f) y = vd_tanh(y * drive) / drive * 1.4f;
            y *= v->vel * 0.42f;
            if (half) {                            /* (the one between, then this one) */
                out[s0 + i] += (v->hy + y) * 0.5f * a;
                float a2 = vd_env_next(&v->amp);
                if (i + 1 < m) out[s0 + i + 1] += y * a2;
                v->hy = y;
            } else out[s0 + i] += y * a;
        }
    }
    if (!v->amp.stage) v->active = 0;
}

/* ---- FM (of_synth.h) ---- */
OFS_FN static void ofm_render(ofs_voice_t *v, const ofs_fm *p, float fb, float *out, int n)
{
    float bright = 0.4f + 1.2f * vd_clamp(fb, 0.0f, 1.2f);
    float depth = bright * (1.0f - p->vel_bright + p->vel_bright * v->vel) * vd_exp2(ofs_mr);   /* (RESO: the edge,
                                                  * the modulators deeper or shallower, with the feedback) */
    float dts[4], dc[4];
    const float fbk = vd_clamp(p->feedback * (1.0f + ofs_mr) + (ofs_mr > 0.0f ? ofs_mr * 0.6f : 0.0f), 0.0f, 1.5f);
    for (int k = 0; k < 4; k++) {
        dts[k] = v->freq * p->ratio[k] / OFS_SR;
        dc[k] = vd_coef(k ? p->decay[k] * vd_exp2(-ofs_menv * 1.5f) : p->decay[k], OFS_SR / OFS_SUB);   /* (ENV: the
                                                  * modulators' fall, faster: a brighter attack dying down) */
    }
    for (int s0 = 0; s0 < n; s0 += OFS_SUB) {
        int m = n - s0 < OFS_SUB ? n - s0 : OFS_SUB;
        float l[4];
        for (int k = 0; k < 4; k++) {
            v->oenv[k] = p->sustain[k] + (v->oenv[k] - p->sustain[k]) * dc[k];
            l[k] = p->level[k] * v->oenv[k] * (k ? depth : 1.0f);
        }
        for (int i = 0; i < m; i++) {            /* (Overfall, 7 Dec: OP 1's LEVEL, DECAY, SUSTAIN act, the carrier
                                                  * dying away while held: a piano, a pluck, a mallet) */
            float o4 = vd_sin(v->oph[3] + v->fb_prev * fbk) * l[3];
            v->fb_prev = o4;
            float o1, o2, o3, y;
            switch (p->algo) {
            case 0: o3 = vd_sin(v->oph[2] + o4) * l[2]; o2 = vd_sin(v->oph[1] + o3) * l[1]; o1 = vd_sin(v->oph[0] + o2) * l[0]; y = o1; break;
            case 1: o2 = vd_sin(v->oph[1]) * l[1]; o1 = vd_sin(v->oph[0] + o2) * l[0]; o3 = vd_sin(v->oph[2] + o4); y = (o1 + o3 * l[2]) * 0.7f; break;
            case 2: o2 = vd_sin(v->oph[1]) * l[1]; o3 = vd_sin(v->oph[2]) * l[2]; o1 = vd_sin(v->oph[0] + o2 + o3 + o4) * l[0]; y = o1; break;
            default: o1 = vd_sin(v->oph[0] + o4) * l[0]; o2 = vd_sin(v->oph[1] + o4); o3 = vd_sin(v->oph[2] + o4);
                     y = (o1 + o2 * l[1] + o3 * l[2]) * 0.6f; break;
            }
            for (int k = 0; k < 4; k++) { v->oph[k] += dts[k]; if (v->oph[k] >= 1.0f) v->oph[k] -= 1.0f; }
            float a = vd_env_next(&v->amp);
            out[s0 + i] += y * a * v->vel * 0.36f;
        }
    }
    if (!v->amp.stage) v->active = 0;
}

/* ---- PHYSICAL (of_engines.h) ---- */
#define OMODE_ROWS 8
static const float OMODE_RATIO[OMODE_ROWS][4] = {
    {1.0f, 3.93f, 9.54f, 16.0f}, {1.0f, 4.0f, 10.0f, 17.0f}, {1.0f, 2.756f, 5.404f, 8.933f}, {1.0f, 5.95f, 9.8f, 16.4f},
    {1.0f, 1.31f, 1.73f, 2.27f}, {1.0f, 3.01f, 4.95f, 7.62f}, {0.5f, 1.0f, 1.19f, 2.0f}, {1.0f, 2.756f, 5.404f, 8.933f}};
static const float OMODE_GAIN[OMODE_ROWS][4] = {
    {1.0f, 0.35f, 0.12f, 0.05f}, {1.0f, 0.4f, 0.15f, 0.06f}, {1.0f, 0.7f, 0.5f, 0.35f}, {1.0f, 0.25f, 0.1f, 0.04f},
    {1.0f, 0.9f, 0.8f, 0.7f}, {1.0f, 0.45f, 0.15f, 0.07f}, {0.55f, 1.0f, 0.75f, 0.6f}, {1.0f, 0.12f, 0.05f, 0.02f}};
static const float OMODE_DECAY[OMODE_ROWS][4] = {
    {1.0f, 0.35f, 0.15f, 0.08f}, {1.0f, 0.6f, 0.3f, 0.15f}, {1.0f, 0.75f, 0.55f, 0.4f}, {1.0f, 0.2f, 0.1f, 0.05f},
    {1.0f, 0.85f, 0.75f, 0.6f}, {1.0f, 0.45f, 0.25f, 0.15f}, {1.3f, 0.75f, 0.6f, 0.4f}, {1.0f, 0.22f, 0.08f, 0.04f}};
OFS_FN static inline int opm_row(int t)
{
    return t >= OPM_SLEIGH && t <= OPM_CELESTA ? 4 + t - OPM_SLEIGH : (t >= OPM_MARIMBA && t <= OPM_KALIMBA ? t - OPM_MARIMBA : 0);
}
#define OPM_Q 16384.0f                             /* the line's int16 scale (a string: within +-1) */
#define OPM_BORE 768                               /* the pipe: its bore 0..767, its jet 768..1023 */
#define OPM_JET 256

/* nature: rain, drops, a waterfall, thunder; its state in the voice's line, as floats */
enum { NT_DROPS = 0, NT_ST = 64, NT_ECHO = 112, NT_ECHO_N = 400 };
enum { NS_HP1, NS_HP2, NS_LP1, NS_LP2, NS_LP3, NS_B1L, NS_B1B, NS_B2L, NS_B2B, NS_B3L, NS_B3B, NS_M1, NS_M1T, NS_M2, NS_M2T,
       NS_M3, NS_M3T, NS_GUST, NS_GUSTT, NS_ROLLT, NS_ROLLN, NS_WAIT, NS_CRACK, NS_BUMP, NS_EW = NS_BUMP + 16, NS_CLK };
OFS_FN static inline float ont_u(ofs_voice_t *v) { return 0.5f + 0.5f * vd_noise_next(&v->nz); }
OFS_FN static void ont_drop(float *b, float f, float tau, float amp, float rise)
{
    int k = -1;
    float q = 1e9f;
    for (int i = 0; i < 8; i++) {
        float *d = b + NT_DROPS + i * 8;
        if (d[0] == 0.0f) { k = i; break; }
        if (d[4] < q) { q = d[4]; k = i; }
    }
    float *d = b + NT_DROPS + k * 8;
    if (f > OFS_SR * 0.42f) f = OFS_SR * 0.42f;
    if (tau < 0.0008f) tau = 0.0008f;
    d[0] = 1.0f; d[1] = 0.0f; d[2] = f; d[3] = vd_exp2(vd_log2(rise) / (tau * 3.0f * OFS_SR)); d[4] = amp;
    d[5] = of_pole(-1.0f / (tau * OFS_SR));
}
OFS_FN static void ont_roll(ofs_voice_t *v, float *s, const ofs_pm *p)
{
    float len = vd_clamp(p->decay, 1.0f, 12.0f), t = 0.0f, a = 1.0f;
    s[NS_ROLLT] = 0.0f; s[NS_ROLLN] = len;
    s[NS_CRACK] = ont_u(v) < p->hard * 0.8f + 0.15f ? 0.6f + 0.4f * p->hard : 0.0f;
    for (int k = 0; k < 8; k++) {
        s[NS_BUMP + k * 2] = t; s[NS_BUMP + k * 2 + 1] = a * (0.5f + 0.5f * ont_u(v));
        t += (0.3f + 1.1f * ont_u(v)) * len / 8.0f;
        a *= 0.62f + 0.4f * ont_u(v);
        if (a > 1.0f) a = 1.0f;
    }
}
OFS_FN static void ont_on(ofs_voice_t *v, const ofs_pm *p, int fresh)
{
    float *b = v->b.f, *s = b + NT_ST;
    if (fresh) {
        for (int i = 0; i < OFS_PN / 2; i++) b[i] = 0.0f;
        v->nz.s = 0x2545F491u ^ (v->age * 2654435761u); v->pm_w = 0; v->pm_t = 0.0f;
        s[NS_WAIT] = 1e9f; s[NS_ROLLT] = 1e9f;
        for (int k = NS_M1; k <= NS_M3T; k++) s[k] = 0.5f;
        s[NS_GUST] = s[NS_GUSTT] = 0.5f;
    }
    if (p->type == OPM_THUNDER) ont_roll(v, s, p);
    if (p->type == OPM_DROPS)
        ont_drop(b, v->freq * 4.0f * vd_exp2((ont_u(v) - 0.5f) * p->detune * 0.2f), vd_clamp(p->decay * 0.02f, 0.004f, 0.3f),
                0.6f + 0.4f * v->vel, 1.2f + 0.6f * p->bright);
}
OFS_FN static void ont_render(ofs_voice_t *v, const ofs_pm *p, float fb, float *out, int n)
{
    float *b = v->b.f, *s = b + NT_ST;
    float bright = vd_clamp(p->bright + (fb - 0.5f) * 0.6f, 0.0f, 1.0f);
    float pf = v->freq, kt = vd_sqrt(pf / 261.63f);
    float hard = vd_clamp(p->hard, 0.0f, 1.0f), body = vd_clamp(p->body, 0.0f, 1.0f);
    const float inv = 1.0f / OFS_SR;
#define NT_LP(fc) (6.2831853f * (fc) * inv > 0.9f ? 0.9f : 6.2831853f * (fc) * inv)
#define NT_SVF(fc) vd_clamp(2.0f * vd_sin(vd_clamp((fc) * inv, 0.0f, 0.24f) * 0.5f), 0.0f, 0.55f)
    float rate = 0.0f, ctau = 0.004f;
    switch (p->type) {
    case OPM_RAIN: rate = 30.0f + 900.0f * hard * vd_sqrt(hard); break;
    case OPM_DROPS: rate = 0.4f + 10.0f * hard * hard; ctau = vd_clamp(p->decay * 0.02f, 0.004f, 0.3f); break;
    case OPM_FALLS: rate = 60.0f + 400.0f * hard; break;
    default: break;
    }
    float pdrop = rate * inv;
    float c_lp_low = NT_LP(160.0f * kt), c_m = NT_LP(0.8f), c_g = NT_LP(0.3f);
    float f_hiss = NT_SVF((2500.0f + 5000.0f * bright) * kt), f_mid = NT_SVF(700.0f * kt), f_hi = NT_SVF((1800.0f + 3500.0f * bright) * kt);
    float c_th1 = NT_LP(55.0f * kt * (1.0f + 1.5f * bright)), c_th2 = NT_LP(300.0f * (0.4f + bright)), c_cr = NT_LP(1500.0f);
    for (int i = 0; i < n; i++) {
        float a = vd_env_next(&v->amp);
        float w = vd_noise_next(&v->nz), y = 0.0f;
        if (pdrop > 0.0f && a > 0.001f && ont_u(v) < pdrop) {
            float u = ont_u(v);
            if (p->type == OPM_RAIN) ont_drop(b, (1500.0f + 4500.0f * u * u) * kt * (0.7f + 0.6f * bright), 0.002f + 0.006f * ont_u(v), 0.08f + 0.3f * u * u * u, 1.3f);
            else if (p->type == OPM_FALLS) ont_drop(b, (300.0f + 1700.0f * u * u) * kt, 0.008f + 0.012f * ont_u(v), 0.05f + 0.1f * ont_u(v), 1.4f);
            else ont_drop(b, pf * 4.0f * vd_exp2((u - 0.5f) * p->detune * 0.2f), ctau * (0.7f + 0.6f * ont_u(v)), 0.35f + 0.65f * ont_u(v), 1.2f + 0.6f * bright);
        }
        float dsum = 0.0f;
        for (int k = 0; k < 8; k++) {
            float *d = b + NT_DROPS + k * 8;
            if (d[0] == 0.0f) continue;
            dsum += d[4] * vd_sin(d[1]);
            d[1] += d[2] * inv; if (d[1] >= 1.0f) d[1] -= 1.0f;
            d[2] *= d[3]; d[4] *= d[5];
            if (d[4] < 1e-4f) d[0] = 0.0f;
        }
        switch (p->type) {
        case OPM_RAIN: {
            s[NS_B1L] += f_hiss * s[NS_B1B]; float hp = w - s[NS_B1L] - 1.4f * s[NS_B1B]; s[NS_B1B] += f_hiss * hp;
            s[NS_LP1] += (w - s[NS_LP1]) * c_lp_low; s[NS_LP2] += (s[NS_LP1] - s[NS_LP2]) * c_lp_low;
            if (ont_u(v) < 0.3f * inv) s[NS_GUSTT] = ont_u(v);
            s[NS_GUST] += (s[NS_GUSTT] - s[NS_GUST]) * c_g;
            float g = 0.75f + 0.5f * s[NS_GUST];
            y = (s[NS_B1B] * (0.12f + 0.3f * hard) + dsum + s[NS_LP2] * body * (0.5f + hard) * 6.0f) * g * 0.8f;
            break; }
        case OPM_DROPS: {
            float e = b[NT_ECHO + (v->pm_w + 1) % NT_ECHO_N];
            s[NS_EW] += (e - s[NS_EW]) * 0.35f;
            b[NT_ECHO + v->pm_w] = dsum + s[NS_EW] * body * 0.65f;
            v->pm_w = (v->pm_w + 1) % NT_ECHO_N;
            y = (dsum + s[NS_EW] * body * 0.8f) * 0.7f;
            break; }
        case OPM_FALLS: {
            for (int k = 0; k < 3; k++) {
                if (ont_u(v) < (3.0f + 2.5f * k) * inv) s[NS_M1T + k * 2] = ont_u(v);
                s[NS_M1 + k * 2] += (s[NS_M1T + k * 2] - s[NS_M1 + k * 2]) * c_m * (1.0f + k);
            }
            float dp = 0.15f + 0.5f * hard;
            s[NS_LP1] += (w - s[NS_LP1]) * c_lp_low; s[NS_LP2] += (s[NS_LP1] - s[NS_LP2]) * c_lp_low;
            s[NS_B2L] += f_mid * s[NS_B2B]; float h2 = w - s[NS_B2L] - 1.4f * s[NS_B2B]; s[NS_B2B] += f_mid * h2;
            s[NS_B3L] += f_hi * s[NS_B3B]; float h3 = w - s[NS_B3L] - 1.4f * s[NS_B3B]; s[NS_B3B] += f_hi * h3;
            float lo = s[NS_LP2] * 8.0f * (0.2f + body) * (1.0f - dp + dp * 2.0f * s[NS_M1]);
            float mi = s[NS_B2B] * 0.6f * (1.0f - dp + dp * 2.0f * s[NS_M2]);
            float hi = s[NS_B3B] * (0.25f + 0.5f * bright) * (1.0f - dp + dp * 2.0f * s[NS_M3]);
            y = (lo + mi + hi + dsum) * 0.7f;
            break; }
        case OPM_THUNDER: {
            if (s[NS_ROLLT] < 1e8f) s[NS_ROLLT] += inv;
            if (v->amp.stage && v->amp.stage != 3 && s[NS_ROLLT] > s[NS_ROLLN] * 0.8f) {
                if (s[NS_WAIT] > 1e8f) s[NS_WAIT] = (1.5f + (1.0f - hard) * 8.0f) * (0.5f + ont_u(v));
                s[NS_WAIT] -= inv;
                if (s[NS_WAIT] <= 0.0f) { s[NS_WAIT] = 1e9f; ont_roll(v, s, p); }
            }
            float t = s[NS_ROLLT], env = 0.0f, dk = 0.3f + 0.3f * s[NS_ROLLN] / 7.0f;
            if (t < 1e8f)
                for (int k = 0; k < 8; k++) {
                    float x = t - s[NS_BUMP + k * 2];
                    if (x < 0.0f) continue;
                    env += s[NS_BUMP + k * 2 + 1] * (x < 0.15f ? x * 6.667f : vd_exp2(-(x - 0.15f) / dk * 1.4427f));
                }
            s[NS_LP1] += (w - s[NS_LP1]) * c_th1; s[NS_LP2] += (s[NS_LP1] - s[NS_LP2]) * c_th1;
            s[NS_LP3] += (w - s[NS_LP3]) * c_th2;
            float rum = s[NS_LP2] * (14.0f + 10.0f * body) + s[NS_LP3] * (1.5f + 2.0f * bright);
            float cr = 0.0f;
            if (s[NS_CRACK] > 0.0f && t < 0.6f) {
                s[NS_HP1] += (w - s[NS_HP1]) * c_cr;
                float ce = vd_exp2(-t / 0.09f * 1.4427f) * s[NS_CRACK];
                cr = (w - s[NS_HP1]) * ce * (ont_u(v) < 0.3f ? 1.6f : 0.6f);
            }
            y = (rum * env + cr) * 0.9f;
            break; }
        default: break;
        }
        out[i] += y * a * (0.6f + 0.4f * v->vel);
        if (v->amp.stage == 3 && a < 0.0005f) { v->active = 0; return; }
    }
    if (!v->amp.stage) v->active = 0;
#undef NT_LP
#undef NT_SVF
}

OFS_FN static void opm_on(ofs_voice_t *v, const ofs_pm *p, int sounding)
{
    float f = v->freq;
    if (!sounding || v->pm_type != p->type) { v->pm_w = 0; v->pm_lp = 0.0f; v->pm_lp2 = 0.0f; }
    v->pm_t = 0.0f; v->pm_type = p->type;
    if (opm_nature(p->type)) {
        vd_env_set(&v->amp, p->type == OPM_RAIN || p->type == OPM_FALLS ? 0.8f : 0.002f, 0.1f, 1.0f, p->release, OFS_SR);
        vd_env_gate(&v->amp, 1);
        ont_on(v, p, 1);
        return;
    }
    vd_env_set(&v->amp, p->type == OPM_BLOWN ? 0.04f + p->hard * 0.1f : 0.0005f, 0.1f, 1.0f, p->release, OFS_SR);
    vd_env_gate(&v->amp, 1);
    if (opm_str(p->type)) {
        for (int k = 0; k < 4; k++) v->md[k][0] = v->md[k][1] = 0.0f;
        float len = OFS_SR / f;
        if (len > OFS_PN - 4) len = OFS_PN - 4;
        if (len < 4) len = 4;
        int n = (int)len;
        float lp = 0.0f, b = 0.15f + 0.8f * p->bright * (0.5f + 0.5f * v->vel);
        for (int i = 0; i < OFS_PN; i++) v->b.s[i] = 0;
        for (int i = 0; i < n; i++) {             /* (at half scale: the pick's comb below adds up to 0.8 more) */
            lp += (vd_noise_next(&v->nz) - lp) * b;
            v->b.s[i] = (int16_t)vd_clamp(lp * OPM_Q * 0.5f, -32767.0f, 32767.0f);
        }
        int pick = (int)(n * (0.08f + 0.3f * (1.0f - p->hard)));
        for (int i = n - 1; i >= pick; i--) {     /* (from the top down: each reads the shape before its comb) */
            int32_t x = (int32_t)v->b.s[i] - (int32_t)v->b.s[i - pick] * 4 / 5;
            v->b.s[i] = (int16_t)(x > 16383 ? 16383 : x < -16383 ? -16383 : x);
        }
        for (int i = 0; i < n; i++) v->b.s[i] = (int16_t)(v->b.s[i] * 2);
        v->pm_w = n;
    } else if (p->type == OPM_BLOWN) {
        for (int i = 0; i < OFS_PN; i++) v->b.s[i] = 0;
    } else if (p->type == OPM_SCRATCH) {
        for (int k = 0; k < 4; k++) v->md[k][0] = v->md[k][1] = 0.0f;   /* (md[3][1]: the strokes' phase) */
        if (!v->nz.s) v->nz.s = 0x2545F491u;
    } else {
        int t = opm_row(p->type);
        if (p->type == OPM_SLEIGH) {
            if (!v->nz.s) v->nz.s = 0x9E3779B9u;
            f = 2960.0f * vd_exp2(((float)v->note - 84.0f) / 48.0f) * (1.0f + vd_noise_next(&v->nz) * 0.03f);
            v->pm_lp = 0.0f; v->pm_lp2 = 0.0f;
        }
        for (int k = 0; k < 4; k++) {
            float fk = f * OMODE_RATIO[t][k] * (k ? 1.0f + p->detune * 0.01f * k : 1.0f);
            v->md[k][0] = v->md[k][1] = 0.0f;
            if (fk > OFS_SR * 0.45f) { v->mc[k][0] = v->mc[k][1] = 0.0f; v->mg[k] = 0.0f; continue; }
            float hi = 1.4f - 0.4f * f / 2000.0f;
            if (hi < 0.2f) hi = 0.2f;
            float dk = p->decay * OMODE_DECAY[t][k] * hi;
            if (dk < 0.001f) dk = 0.001f;
            if (p->type == OPM_SLEIGH) dk = p->decay * OMODE_DECAY[t][k];
            float r = of_pole(-6.9078f / (dk * OFS_SR));
            float w = 6.2831853f * fk / OFS_SR;
            v->mc[k][0] = 2.0f * r * vd_sin(0.25f + fk / OFS_SR); v->mc[k][1] = -r * r;
            v->mg[k] = OMODE_GAIN[t][k] * (k ? (0.4f + 0.6f * p->bright * v->vel) : 1.0f) * w * 0.5f;
        }
    }
}

OFS_FN static void opm_render(ofs_voice_t *v, const ofs_pm *p, float fb, float *out, int n)
{
    if (v->pm_type != p->type) { v->active = 0; return; }
    if (opm_nature(p->type)) { ont_render(v, p, fb, out, n); return; }
    int16_t *buf = v->b.s;
    float bright = vd_clamp(p->bright + (fb - 0.5f) * 0.6f + ofs_menv * 0.35f, 0.0f, 1.0f);   /* (ENV: struck harder) */
    float pf = v->freq, g = 0.0f;
    if (opm_str(p->type)) {
        float len = OFS_SR / pf - 0.5f;
        if (len > OFS_PN - 4) len = OFS_PN - 4;
        if (len < 2) len = 2;
        v->pm_len = len;
        g = of_pole(-6.9078f / (p->decay * vd_exp2(ofs_mr * 1.5f) * pf));   /* (RESO: the ring, longer or shorter) */
    }
    float lpk = 0.2f + 0.75f * bright;
    float vib = p->vib > 0.0f ? p->vib : 0.0f;
    const float iq = 1.0f / OPM_Q;
    float s_spd = 0.0f, s_brv = 0.0f, s_fan = 0.0f;   /* (Overfall FM, CPU) the slow wobbles' sines: one each 8 samples */
    for (int i = 0; i < n; i++) {
        const int k8 = (i & 7) == 0;
        float a = vd_env_next(&v->amp);
        float y = 0.0f;
        if (opm_str(p->type)) {
            float rp = (float)v->pm_w - v->pm_len;
            while (rp < 0.0f) rp += OFS_PN;
            int i0 = (int)rp;
            float fr = rp - i0;
            int i1 = i0 + 1 >= OFS_PN ? 0 : i0 + 1;
            float x = (buf[i0] + (buf[i1] - buf[i0]) * fr) * iq;
            v->pm_lp += (x - v->pm_lp) * lpk;
            float fbk = v->pm_lp * (v->amp.stage == 3 ? g * 0.985f : g);
            buf[v->pm_w] = (int16_t)vd_clamp(fbk * OPM_Q, -32767.0f, 32767.0f);
            if (++v->pm_w >= OFS_PN) v->pm_w = 0;
            v->pm_lp2 += (x - v->pm_lp2) * 0.04f;
            y = (x + v->pm_lp2 * p->body * 1.6f) * 4.0f;
            if (p->type == OPM_EGTR) {
                v->md[0][0] += (x - v->md[0][0]) * 0.02f;
                y = (x - v->md[0][0] * 0.7f) * 4.0f;
                v->md[0][1] += (y - v->md[0][1]) * (0.25f + 0.5f * bright);
                y = v->md[0][1];
            } else if (p->type == OPM_DGTR) {
                v->md[0][0] += (x - v->md[0][0]) * 0.035f;
                float d = (x - v->md[0][0] * (0.6f + 0.35f * p->body)) * (10.0f + 50.0f * p->hard);
                d = d / (1.0f + vd_absf(d));
                v->md[0][1] += (d - v->md[0][1]) * (0.30f + 0.35f * bright);
                v->md[1][0] += (v->md[0][1] - v->md[1][0]) * (0.30f + 0.35f * bright);
                v->md[1][1] += (v->md[1][0] - v->md[1][1]) * 0.012f;
                y = (v->md[1][0] + v->md[1][1] * 0.8f) * 0.55f;
            }
        } else if (p->type == OPM_SCRATCH) {
            float rate = 1.5f + p->decay * 1.5f;
            v->md[3][1] += rate / OFS_SR;          /* (the strokes' phase, in turns, within 0..64: Overfall's from seconds) */
            if (v->md[3][1] >= 64.0f) v->md[3][1] -= 64.0f;
            float ph = v->md[3][1];
            if (k8) s_spd = vd_sin(ph);
            float spd = s_spd, as = vd_absf(spd);
            float fi = pf * (0.15f + 1.85f * as);
            v->md[0][0] += fi / OFS_SR; if (v->md[0][0] >= 1.0f) v->md[0][0] -= 1.0f;
            float src = 2.0f * v->md[0][0] - 1.0f + vd_noise_next(&v->nz) * (0.05f + 0.25f * p->hard);
            float fc = (500.0f + 2600.0f * as * (0.5f + 0.5f * bright)) / OFS_SR, q = 0.18f;
            float f1 = 6.2831853f * fc;
            if (f1 > 0.9f) f1 = 0.9f;
            float hp = src - v->md[1][0] - q * v->md[1][1];
            v->md[1][1] += f1 * hp; v->md[1][0] += f1 * v->md[1][1];
            float cut = 1.0f;
            if (p->body > 0.05f) {                 /* (the fader: a phase of its own, in turns within 0..1; from the strokes'
                                                    * one it jumped at their wrap) */
                v->md[3][0] += rate * (1.0f + 3.0f * p->body) / OFS_SR;
                if (v->md[3][0] >= 1.0f) v->md[3][0] -= 1.0f;
                cut = v->md[3][0] < 0.5f ? 1.0f : 0.0f;
            }
            v->md[2][0] += (cut - v->md[2][0]) * 0.02f;
            y = v->md[1][1] * vd_sqrt(as) * v->md[2][0] * 2.2f;
            if (v->amp.stage == 3 && a < 0.0005f) { v->active = 0; return; }
        } else if (p->type == OPM_BLOWN) {
            float len = OFS_SR / (pf * 0.66667f) - 0.5f;
            if (len > OPM_BORE - 8) len = OPM_BORE - 8;
            if (len < 4.0f) len = 4.0f;
            float jl = len * 0.32f;
            if (jl > OPM_JET - 6) jl = OPM_JET - 6;
            if (k8) s_brv = vd_sin(v->pm_t * 5.0f);
            float breath = a * (0.75f + 0.2f * v->vel) * (1.0f + vib * 0.08f * s_brv);
            breath *= 1.0f + vd_noise_next(&v->nz) * (0.02f + 0.12f * p->hard);
            v->pm_t += 1.0f / OFS_SR; if (v->pm_t >= 2.0f) v->pm_t -= 2.0f;   /* (ten vibrato turns: Overfall's 1000 s
                                                                                * lost the 1 / SR steps after ~4 minutes) */
            int bw = v->pm_w % OPM_BORE, jw0 = v->pm_w % OPM_JET;
            float rb = (float)bw - len;
            while (rb < 0.0f) rb += (float)OPM_BORE;
            int b0 = (int)rb;
            float bf = rb - b0;
            int b1 = b0 + 1 >= OPM_BORE ? 0 : b0 + 1;
            const float bq = 1.0f / 8192.0f;
            float bore = (buf[b0] + (buf[b1] - buf[b0]) * bf) * bq;
            float pole = 0.75f - 0.25f * bright;
            v->pm_lp = (1.0f - pole) * bore + pole * v->pm_lp;
            float temp = -v->pm_lp, pd = breath * 1.1f - 0.5f * temp;
            buf[OPM_BORE + jw0] = (int16_t)vd_clamp(pd * 8192.0f, -32767.0f, 32767.0f);
            float rj = (float)jw0 - jl;
            while (rj < 0.0f) rj += (float)OPM_JET;
            float jet = buf[OPM_BORE + ((int)rj % OPM_JET)] * bq;
            jet = vd_clamp(jet * (jet * jet - 1.0f), -1.0f, 1.0f);
            float o = jet + 0.5f * temp;
            buf[bw] = (int16_t)vd_clamp(o * 8192.0f, -32767.0f, 32767.0f);
            v->pm_w = (v->pm_w + 1) % OPM_BORE;    /* (768 is a multiple of 256: both rings from one counter) */
            v->pm_lp2 += (bore - v->pm_lp2) * 0.002f;
            y = (bore - v->pm_lp2) * 0.45f;
            a = 1.0f;
            if (v->amp.stage == 0) { v->active = 0; return; }
        } else {
            float x;
            if (p->type == OPM_SLEIGH) {
                if (v->pm_t >= v->pm_lp && v->pm_t < 0.02f + 0.08f * p->hard) {
                    v->pm_lp2 = 0.4f + 0.6f * ont_u(v);
                    v->pm_lp = v->pm_t + 0.002f + 0.009f * ont_u(v);
                }
                x = vd_noise_next(&v->nz) * v->pm_lp2 * 0.12f;
                v->pm_lp2 *= 0.985f;
                y += x * (0.15f + 0.25f * bright);
            } else {
                x = v->pm_t == 0.0f ? 1.0f : 0.0f;
                if (v->pm_t < 0.002f) x += vd_noise_next(&v->nz) * p->hard * 0.3f;
            }
            if (v->pm_t < 1.0f) v->pm_t += 1.0f / OFS_SR;   /* (the strike's time: only its first 100 ms matter) */
            for (int k = 0; k < 4; k++) {
                float s = v->mc[k][0] * v->md[k][0] + v->mc[k][1] * v->md[k][1] + x;
                v->md[k][1] = v->md[k][0]; v->md[k][0] = s;
                y += s * v->mg[k] * 4.0f;
            }
            if (vib > 0.0f && p->type != OPM_SLEIGH) {   /* the vibraphone's fans: their own phase (pm_lp) */
                v->pm_lp += 5.5f / OFS_SR;
                if (v->pm_lp >= 1.0f) v->pm_lp -= 1.0f;
                if (k8) s_fan = vd_sin(v->pm_lp);
                y *= 1.0f - vib * 0.4f * (0.5f + 0.5f * s_fan);
            }
            if (v->amp.stage == 3 && a < 0.0005f) { v->active = 0; return; }
        }
        out[i] += y * a * v->vel * 0.5f;
    }
    if (!v->amp.stage) v->active = 0;
    if (opm_str(p->type) && v->pm_t == 0.0f) {         /* a string stops on its own: when its loop is silent */
        int32_t e = 0;
        for (int k = 0; k < 64; k++) { int32_t q = buf[(v->pm_w + OFS_PN - 1 - k) % OFS_PN]; e += q < 0 ? -q : q; }
        if (e < 8) v->active = 0;
    }
}

/* ---- WAVETABLE (of_engines.h) ---- */
OFS_FN static void owt_on(ofs_voice_t *v, const ofs_wt *p, int sounding)
{
    if (!sounding) { v->ph1 = 0.0f; v->ph2 = 0.5f; v->flt.ic1 = v->flt.ic2 = 0.0f; v->hy = 0.0f; }
    vd_env_set(&v->amp, p->aa, p->ad, p->as, p->ar, OFS_SR);
    vd_env_set(&v->fenv, 0.002f, p->pos_decay, 0.0f, p->pos_decay, OFS_SR);
    vd_env_gate(&v->amp, 1); vd_env_gate(&v->fenv, 1);
    v->pm_t = 0.0f;
}
OFS_FN static void owt_render(ofs_voice_t *v, const ofs_wt *p, float fb, float *out, int n, int half)
{
    float bright = vd_exp2((fb - 0.5f) * 2.5f);
    for (int s0 = 0; s0 < n; s0 += OFS_SUB) {
        int m = n - s0 < OFS_SUB ? n - s0 : OFS_SUB;
        float pf = v->freq;
        int lvl = owt_lvl(pf);
        v->pm_t += m * p->lfo_rate / OFS_SR;      /* (the LFO's phase in turns, kept within 0..1: Overfall's seconds lose
                                                   * their fractions on a pad held for hours) */
        if (v->pm_t >= 1.0f) v->pm_t -= (float)(int)v->pm_t;
        float lfo = vd_sin(v->pm_t);
        float pos = vd_clamp(p->pos + (p->pos_env * (1.0f + ofs_menv) + (ofs_menv > 0.0f ? ofs_menv * 0.3f : 0.0f)) *
                             v->fenv.level + p->lfo_pos * lfo, 0.0f, 1.0f) * (OWT_F - 1);
        int f0 = (int)pos;
        if (f0 > OWT_F - 2) f0 = OWT_F - 2;
        float ff = pos - f0;
        const int16_t *wa = owt_tab(p->table, f0, lvl), *wb = owt_tab(p->table, f0 + 1, lvl);
        float sr = half ? OFS_SR * 0.5f : OFS_SR;   /* ((Overfall FM) half rate: ofs_half) */
        float dt1 = pf / sr, dt2 = pf * vd_exp2(p->detune / 1200.0f) / sr;
        float cut = vd_clamp(p->cutoff * bright * vd_exp2(ofs_env_of(p->env_amt) * v->fenv.level), 40.0f, sr * 0.45f);
        vd_svf_set(&v->fc, cut, 0.5f + ofs_res_of(p->res) * 6.0f, sr);
        vd_env_skip(&v->fenv, m);                  /* ((Overfall FM, CPU) read once a sub-block: stepped so) */
        for (int i = 0; i < m; i += 1 + half) {
            float x = of_lerp(owt_read(wa, v->ph1), owt_read(wb, v->ph1), ff);
            if (p->detune > 0.0f) x = 0.6f * (x + of_lerp(owt_read(wa, v->ph2), owt_read(wb, v->ph2), ff));
            v->ph1 += dt1; if (v->ph1 >= 1.0f) v->ph1 -= 1.0f;
            v->ph2 += dt2; if (v->ph2 >= 1.0f) v->ph2 -= 1.0f;
            vd_svf_out o = vd_svf_tick(&v->flt, &v->fc, x);
            float a = vd_env_next(&v->amp), y = o.lp * v->vel * 0.42f;
            if (half) {
                out[s0 + i] += (v->hy + y) * 0.5f * a;
                float a2 = vd_env_next(&v->amp);
                if (i + 1 < m) out[s0 + i + 1] += y * a2;
                v->hy = y;
            } else out[s0 + i] += y * a;
        }
    }
    if (!v->amp.stage) v->active = 0;
}

/* ---- REELTAPE (of_engines.h): a tape per key, G2 to F5 ---- */
#define OME_LO 43
#define OME_HI 77
#define OME_REWIND 12.0f
static float ome_pos[OFS_NP][OME_HI - OME_LO + 1];   /* where each key's tape was let go, in seconds of tape */
static uint32_t ome_rel[OFS_NP][OME_HI - OME_LO + 1];   /* and when (ofs_clock) */
OFS_FN static void ome_on(ofs_voice_t *v, const ofs_me *p, int part, int sounding)
{
    int key = v->note;
    while (key < OME_LO) key += 12;
    while (key > OME_HI) key -= 12;
    if (key != v->note) v->md[3][0] = (float)(key - v->note);   /* (the octaves in: the pitch follows) */
    else v->md[3][0] = 0.0f;
    v->md[0][1] = (float)(key - OME_LO);
    float back = (float)(ofs_clock[part] - ome_rel[part][key - OME_LO]) / OFS_SR * OME_REWIND;
    float pos = ome_pos[part][key - OME_LO] - back;
    if (pos < 0.0f) pos = 0.0f;
    if (!sounding) { v->ph1 = 0.0f; v->ph2 = 0.31f; v->oph[0] = 0.67f; v->flt.ic1 = v->flt.ic2 = 0.0f; }
    float att = pos > 0.05f ? 0.004f : p->attack;
    vd_env_set(&v->amp, att > 0.004f ? att : 0.004f, 0.2f, 1.0f, p->release > 0.01f ? p->release : 0.01f, OFS_SR);
    vd_env_gate(&v->amp, 1);
    v->pm_t = pos;
    v->pm_lp2 = 0.0f;
    uint32_t h = (uint32_t)v->note * 2654435761u ^ (uint32_t)(part * 40503u);
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
    float spread = 0.3f + vd_clamp(p->age, 0.0f, 1.0f);
    float u1 = (float)(h & 1023) / 1023.0f - 0.5f, u2 = (float)((h >> 10) & 1023) / 1023.0f - 0.5f;
    v->mg[0] = vd_exp2(u1 * 8.0f * spread / 1200.0f);
    v->mg[1] = vd_exp2(u2 * 0.5f * spread);
    v->pm_lp = (float)(h >> 20 & 255) / 255.0f;
    v->md[0][0] = 0.0f;
    v->md[2][0] = v->md[2][1] = 0.0f;
}
OFS_FN static void ome_render(ofs_voice_t *v, const ofs_me *p, int part, float fb, float *out, int n)
{
    int t = p->tape % OME_N;
    static const uint8_t TAB[OME_N] = {0, 0, 2, 0};
    static const float FRAME[OME_N] = {0.66f, 0.18f, 0.12f, 0.82f};
    static const float DET[OME_N] = {7.0f, 0.0f, 5.0f, 3.0f};
    float bright = vd_exp2((fb - 0.5f) * 2.0f);
    float age = vd_clamp(p->age, 0.0f, 1.0f), wobble = vd_clamp(p->wobble, 0.0f, 1.0f);
    float sat = 1.0f + age * 1.5f;
    float bump = 1.0f - vd_exp2(-6.2831853f * 120.0f / OFS_SR * 1.4427f);
    float vel = p->vel ? v->vel : 0.8f;
    float oct = vd_exp2(v->md[3][0] / 12.0f);
    for (int s0 = 0; s0 < n; s0 += OFS_SUB) {
        int m = n - s0 < OFS_SUB ? n - s0 : OFS_SUB;
        if (v->pm_t < 4096.0f) v->pm_t += m / OFS_SR;   /* (the tape's seconds: a tape for ever stops counting) */
        if (p->length > 0.05f && v->pm_t > p->length && v->amp.stage && v->amp.stage != 3) {
            vd_env_set(&v->amp, 0.01f, 0.2f, 1.0f, 0.06f, OFS_SR);
            vd_env_gate(&v->amp, 0);
        }
        if (v->amp.stage == 3 && v->md[0][1] >= 0.0f) {
            int k = (int)v->md[0][1];
            if (k >= 0 && k <= OME_HI - OME_LO) {
                ome_pos[part][k] = p->length > 0.05f && v->pm_t > p->length ? p->length : v->pm_t;
                ome_rel[part][k] = ofs_clock[part];
            }
            v->md[0][1] = -1.0f;
        }
        float wow = 0.0065f * vd_sin(ofs_wow[part][0] + part * 0.13f) + 0.0025f * vd_sin(ofs_wow[part][1]);
        v->md[2][0] += m * (7.3f / OFS_SR);       /* (flutter: its own phase, not the tape's seconds) */
        if (v->md[2][0] >= 1.0f) v->md[2][0] -= 1.0f;
        float flut = 0.0018f * vd_sin(v->md[2][0] + v->pm_lp);
        float grab = -0.010f * (0.4f + age) * vd_exp2(-v->pm_t / 0.035f * 1.4427f);
        float pf = v->freq * oct * v->mg[0] * (1.0f + wobble * (wow + flut) + grab);
        int lvl = owt_lvl(pf);
        float fx = FRAME[t] * (OWT_F - 1);
        v->md[2][1] += m * (0.21f / OFS_SR);      /* (the choir's drift: its own phase, not the tape's seconds) */
        if (v->md[2][1] >= 1.0f) v->md[2][1] -= 1.0f;
        if (t == OME_CHOIR) fx += 0.4f * vd_sin(v->md[2][1]);
        int f0 = (int)fx;
        if (f0 > OWT_F - 2) f0 = OWT_F - 2;
        if (f0 < 0) f0 = 0;
        float ff = fx - f0;
        const int16_t *wa = owt_tab(TAB[t], f0, lvl), *wb = owt_tab(TAB[t], f0 + 1, lvl);
        float d = vd_exp2(DET[t] / 1200.0f);
        float dt0 = pf / OFS_SR, dt1 = dt0 * d, dt2 = dt0 / d;
        float cut = (700.0f + vd_clamp(p->tone, 0.0f, 1.0f) * 5200.0f) * (1.0f - 0.45f * age) * bright;
        if (t == OME_BRASS) cut *= 0.45f + 0.75f * v->amp.level;
        vd_svf_set(&v->fc, vd_clamp(cut, 60.0f, OFS_SR * 0.45f), 0.6f, OFS_SR);
        v->pm_lp2 += (vd_noise_next(&v->nz) * age - v->pm_lp2) * 0.002f * m;
        float lvl_g = v->mg[1] * (1.0f + 0.25f * v->pm_lp2);
        for (int i = 0; i < m; i++) {
            float x = of_lerp(owt_read(wa, v->ph1), owt_read(wb, v->ph1), ff);
            if (DET[t] > 0.0f) {
                x += of_lerp(owt_read(wa, v->ph2), owt_read(wb, v->ph2), ff) + of_lerp(owt_read(wa, v->oph[0]), owt_read(wb, v->oph[0]), ff);
                x *= 0.42f;
            }
            v->ph1 += dt0; if (v->ph1 >= 1.0f) v->ph1 -= 1.0f;
            v->ph2 += dt1; if (v->ph2 >= 1.0f) v->ph2 -= 1.0f;
            v->oph[0] += dt2; if (v->oph[0] >= 1.0f) v->oph[0] -= 1.0f;
            float nz = vd_noise_next(&v->nz);
            if (t == OME_FLUTE) x += nz * 0.10f;
            x += nz * age * 0.03f;
            if (v->pm_t < 0.012f) x += nz * 0.12f * (1.0f - v->pm_t / 0.012f);
            vd_svf_out o = vd_svf_tick(&v->flt, &v->fc, x);
            float y = o.lp;
            v->md[0][0] += (y - v->md[0][0]) * bump;
            y += v->md[0][0] * 0.35f;
            y = y * sat; y = y / (1.0f + vd_absf(y)) / sat * 1.25f;
            float a = vd_env_next(&v->amp);
            out[s0 + i] += y * a * vel * 0.38f * lvl_g;
        }
    }
    if (!v->amp.stage) v->active = 0;
}

/* ---- the engine ---- */
/* a voice started: patch pid, the note, its velocity (0..127), on part (the clock and the tapes: OFS_NP) */
OFS_FN static void ofs_start(ofs_voice_t *o, int pid, int note, int vel, int part)
{
    pid = clamp(pid, 0, OFS_NPATCH - 1);
    const ofs_patch *pp = ofs_pp(part, pid);
    int sounding = o->active && o->pid == (int16_t)pid;
    o->note = (uint8_t)note;
    o->vel = (float)vel * (1.0f / 127.0f);
    o->freq = vd_mtof((float)note);
    o->held = 1;
    o->age = ++ofs_ages;
    o->pid = (int16_t)pid;
    o->gain = OFS_TRIMS ? vd_exp2((float)OFS_TRIM[pid] * (0.5f / 6.0206f)) : 1.0f;
    if (!o->nz.s) o->nz.s = 0x1234567u + o->age * 7919u;
    switch (pp->engine) {
    case OFE_AN: {
        const ofs_an *p = &pp->p.an;
        if (!sounding) { o->ph1 = 0.0f; o->ph2 = 0.37f; o->flt.ic1 = o->flt.ic2 = 0.0f; o->hy = 0.0f; }
        o->nz.s = 0x1234567u + o->age * 7919u;
        vd_env_set(&o->amp, p->aa, p->ad, p->as, p->ar, OFS_SR);
        vd_env_set(&o->fenv, p->fa, p->fd, p->fs, p->fr, OFS_SR);
        vd_env_gate(&o->amp, 1); vd_env_gate(&o->fenv, 1);
        break; }
    case OFE_FM: {
        const ofs_fm *p = &pp->p.fm;
        for (int k = 0; k < 4; k++) { if (!sounding) o->oph[k] = 0.0f; o->oenv[k] = 1.0f; }
        if (!sounding) o->fb_prev = 0.0f;
        vd_env_set(&o->amp, p->attack, 0.05f, 1.0f, p->release, OFS_SR);
        vd_env_gate(&o->amp, 1);
        break; }
    case OFE_PM: opm_on(o, &pp->p.pm, sounding); break;
    case OFE_WT: owt_on(o, &pp->p.wt, sounding); break;
    default: ome_on(o, &pp->p.me, part, sounding); break;
    }
    o->active = 1;
}

OFS_FN static void ofs_note_on(track_t *t, voice_t *v)
{
    ofs_voice_t *o = ofs_voice_of(t, v);
    if (o) ofs_start(o, t->p[P_E0], v->note, v->vel, (int)(t - trk) % NPART);
}

OFS_FN static int ofs_done(track_t *t, voice_t *v)
{
    ofs_voice_t *o = ofs_voice_of(t, v);
    return !o || !o->active;
}

OFS_FN static void ofs_run(ofs_voice_t *o, const ofs_patch *pp, int part, float fb, float *y, int n)
{
    int half = part >= 0 && part < 6 && ofs_half[part];
    switch (pp->engine) {
    case OFE_AN: oan_render(o, &pp->p.an, fb, y, n, half); break;
    case OFE_FM: ofm_render(o, &pp->p.fm, fb, y, n); break;
    case OFE_PM: opm_render(o, &pp->p.pm, fb, y, n); break;
    case OFE_WT: owt_render(o, &pp->p.wt, fb, y, n, half); break;
    default: ome_render(o, &pp->p.me, part, fb, y, n); break;
    }
}

OFS_FN static void ofs_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    ofs_voice_t *o = ofs_voice_of(t, v);
    if (!o || !o->active || n > CTL) return;
    if (o->pid != (int16_t)t->p[P_E0]) { o->active = 0; return; }   /* (another sound: this voice ends) */
    const ofs_patch *pp = ofs_patch_of(t);
    int part = (int)(t - trk) % NPART;
    if (!v->gate && o->held) {                    /* let go: the envelopes' release */
        o->held = 0;
        vd_env_gate(&o->amp, 0); vd_env_gate(&o->fenv, 0);
    }
    /* the pitch as Felucca plays it (glide, bend, TUNE, the LFO), in Hz */
    o->freq = vd_mtof((float)m->pitch16 * (1.0f / 16.0f)) * (1.0f + (float)m->fine * (1.0f / 4096.0f));
    float fb = (float)clamp(t->p[P_E1], 0, 127) * (1.0f / 127.0f);   /* Overfall's BRIGHT */
    float y[CTL];
    for (uint32_t i = 0; i < n; i++) y[i] = 0.0f;
    ofs_macros(t->p[P_E2], t->p[P_E3]);
    ofs_run(o, pp, part, fb, y, (int)n);
    float g = OFS_GAIN / 32768.0f * o->gain;
    float a0 = (float)m->amp0 * g, da = ((float)m->amp1 - (float)m->amp0) * g / (float)n;
    for (uint32_t i = 0; i < n; i++, a0 += da) {
        float s = y[i] * a0;
        out[i] += (int32_t)(s > 60000.0f ? 60000.0f : s < -60000.0f ? -60000.0f : s);
    }
}

OFS_FN static void ofs_tick(uint32_t p)
{
    ofs_clock[p] += CTL;
    ofs_wow[p][0] += CTL * (0.55f / OFS_SR);
    ofs_wow[p][1] += CTL * (0.23f / OFS_SR);
    for (int k = 0; k < 2; k++) if (ofs_wow[p][k] >= 1.0f) ofs_wow[p][k] -= 1.0f;
}
OFS_FN static void ofs_block(track_t *t) { ofs_tick((uint32_t)(t - trk) % NPART); }

/* ---- (Overfall FM) the side: ARP's and SFX's voices, outside Felucca's parts (no track, no Felucca voice: the notes
 * straight from the groove, the envelopes Overfall's own). Mono out, at the voices' level (Felucca's voice scale);
 * fx.c sa_side_mix places and sends it. The voices in the pool ---- */
#define OFS_SIDES 2
#ifndef OFS_BUSY
#define OFS_BUSY() 0                         /* (the host tests: no load) */
#endif
#ifndef OFS_LM_OVER
#define OFS_LM_OVER() 0                      /* (the host tests: no load model) */
#endif
#define OFS_KILL 8                                /* a dropped side voice's fade, in blocks */
static const uint8_t OFS_SIDE_N[OFS_SIDES] = {3, 2};   /* (ARP three, SFX two: a held sound and the next) */
static ofs_voice_t ofs_side_v[5] __attribute__((section(".pool")));
static int16_t ofs_side_pid[OFS_SIDES];
OFS_FN static ofs_voice_t *ofs_side_first(int sd) { return &ofs_side_v[sd ? OFS_SIDE_N[0] : 0]; }
OFS_FN static void ofs_side_sound(int sd, int pid)       /* its sound (another: its voices end) */
{
    if ((unsigned)sd >= OFS_SIDES) return;
    ofs_side_pid[sd] = (int16_t)clamp(pid, 0, OFS_NPATCH - 1);
}
OFS_FN static void ofs_side_on(int sd, int note, int vel)
{
    if ((unsigned)sd >= OFS_SIDES) return;
    ofs_voice_t *v = ofs_side_first(sd), *o = 0;
    for (int i = 0; i < OFS_SIDE_N[sd] && !o; i++)   /* (the same note again: its voice; else a free one; else the
                                                     * oldest) */
        if (v[i].active && v[i].note == note) o = &v[i];
    if (!o && (OFS_BUSY() || OFS_LM_OVER()))      /* (Overfall FM) the audio loaded (or the load model over its cap): the oldest one sounding taken
                                                     * over, no voice more */
        for (int i = 0; i < OFS_SIDE_N[sd]; i++)
            if (v[i].active && (!o || (int32_t)(v[i].age - o->age) < 0)) o = &v[i];
    for (int i = 0; i < OFS_SIDE_N[sd] && !o; i++)
        if (!v[i].active) o = &v[i];
    if (!o) {
        o = &v[0];
        for (int i = 1; i < OFS_SIDE_N[sd]; i++)
            if ((int32_t)(v[i].age - o->age) < 0) o = &v[i];
    }
    o->kill = 0;
    ofs_start(o, ofs_side_pid[sd], note, vel, NPART + sd);
}
OFS_FN static void ofs_side_off(int sd, int note)
{
    if ((unsigned)sd >= OFS_SIDES) return;
    ofs_voice_t *v = ofs_side_first(sd);
    for (int i = 0; i < OFS_SIDE_N[sd]; i++)
        if (v[i].active && v[i].held && v[i].note == note) {
            v[i].held = 0;
            vd_env_gate(&v[i].amp, 0); vd_env_gate(&v[i].fenv, 0);
        }
}
OFS_FN static void ofs_side_all_off(int sd)
{
    if ((unsigned)sd >= OFS_SIDES) return;
    ofs_voice_t *v = ofs_side_first(sd);
    for (int i = 0; i < OFS_SIDE_N[sd]; i++)
        if (v[i].active && v[i].held) {
            v[i].held = 0;
            vd_env_gate(&v[i].amp, 0); vd_env_gate(&v[i].fenv, 0);
        }
}
/* a block of side sd into y (added, n <= CTL), BRIGHT fb 0..1; 1: something sounded */
OFS_FN static int ofs_side_render(int sd, float fb, int reso, int env, float *y, int n)
{
    if ((unsigned)sd >= OFS_SIDES || n > CTL) return 0;
    ofs_voice_t *v = ofs_side_first(sd);
    const ofs_patch *pp = ofs_pp(NPART + sd, ofs_side_pid[sd]);
    int any = 0;
    float t[CTL];
    ofs_tick(NPART + (uint32_t)sd);
    for (int i = 0; i < OFS_SIDE_N[sd]; i++) {
        ofs_voice_t *o = &v[i];
        if (!o->active) continue;
        if (o->pid != ofs_side_pid[sd]) { o->active = 0; continue; }
        for (int k = 0; k < n; k++) t[k] = 0.0f;
        ofs_macros(reso, env);
        ofs_run(o, pp, NPART + sd, fb, t, n);
        float g = OFS_GAIN * o->gain;
        if (o->kill) {                             /* (dropped: faded out over OFS_KILL blocks, ~6 ms, then gone) */
            float g0 = g * (float)o->kill / (float)OFS_KILL, dg = g / ((float)OFS_KILL * (float)n);
            for (int k = 0; k < n; k++) y[k] += t[k] * (g0 - dg * (float)k);
            if (!--o->kill) o->active = 0;
        } else {
            for (int k = 0; k < n; k++) y[k] += t[k] * g;
        }
        any = 1;
    }
    return any;
}
/* the CPU over its budget (audio.c shed_voice): one of the side's voices dropped, the oldest; held 0: only one already
 * let go. 1: one was */
OFS_FN static int ofs_side_shed(int held)
{
    ofs_voice_t *best = 0;
    for (int i = 0; i < OFS_SIDE_N[0] + OFS_SIDE_N[1]; i++) {
        ofs_voice_t *o = &ofs_side_v[i];
        if (!o->active || o->kill || (o->held && !held)) continue;
        if (!best || (int32_t)(o->age - best->age) < 0) best = o;
    }
    if (!best) return 0;
    best->kill = OFS_KILL;
    return 1;
}

static const preset_t OFS_PRESETS[] = {
    {"OVERFALL", {0, 64, 0, 0, 0, 0, 0, 0}, {0, 64, 127, 40}, 0, 0, FX(0, 0, 0, 0), 0},
};
static const engine_t ENG_OVERFALL = {
    .name = "OVERFALL",
    .page_title = {"SOUND", "-"},
    .edit = {
        {"SOUND", F_INT, 0, 511, 0, 0, 0},
        {"BRIT", F_PCT, 0, 127, 64, 0, 0},
        {"-", F_INT, 0, 127, 0, 0, 0},
        {"-", F_INT, 0, 127, 0, 0, 0},
        {"-", F_INT, 0, 127, 0, 0, 0},
        {"-", F_INT, 0, 127, 0, 0, 0},
        {"-", F_INT, 0, 127, 0, 0, 0},
        {"-", F_INT, 0, 127, 0, 0, 0},
    },
    .presets = OFS_PRESETS,
    .npresets = 1,
    .knob = {P_E0, P_E1, P_E2, P_E3},
    .poly = OFS_POLY,
    .note_on = ofs_note_on,
    .render = ofs_render,
    .block = ofs_block,
    .ownenv = 1,
    .done = ofs_done,
    .mem = sizeof(ofs_voice_t) * OFS_POLY,
};
#undef clamp                                       /* (the rest of the firmware: dsp.c's) */
