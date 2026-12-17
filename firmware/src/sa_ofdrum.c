/* SPDX-License-Identifier: GPL-3.0-only */
/* Overfall's drum kits on the FM-1: Overfall's drum synthesis (github.com/delirioux/overfall, of_synth.h drum_on and
 * drum_tick, GPL-3.0) inside the DRUM engine (eng_drum.c includes this). When the drum part plays one of these kits
 * (ofd_kit), every hit is Overfall's drum on the lane the note falls on: the lane's LEVEL, mute, DRV and knee stay
 * the DRUM engine's. The kit's knobs move it as they move a Felucca kit: TUNE (+-12 semitones), TONE (the snare's
 * and the hats' tone), DECY (every drum's length); a row's variation (drum_lane_ov) its semitones, tone and decay.
 *
 * Floats on the FPU, per sample, as Overfall. The maths below (sine, 2^x, the soft clip, the one-pole coefficient,
 * the noise and the state-variable filter) are the VIBE FM SDK's (vibe_dsp, Apache-2.0, Sven Trogus), so the drums
 * sound as they do in Overfall. */

#define OFD_SR 44100.0f
#define OFD_KITS 16

#ifndef OFS_FN                                     /* (Overfall FM: engines.c's; a host test alone: none) */
#define OFS_FN
#endif
OFS_FN static inline float ofd_abs(float x) { return x < 0.0f ? -x : x; }
OFS_FN static inline float ofd_fr(float x) { return x - (float)(int)x; }   /* (x >= 0) */
OFS_FN static float ofd_sin(float ph)
{
    ph -= (float)(int)ph;
    if (ph < 0.0f) ph += 1.0f;
    float x = ph * 6.2831853f - 3.1415927f;
    float y = 1.27323954f * x - 0.405284735f * x * ofd_abs(x);
    y = 0.225f * (y * ofd_abs(y) - y) + y;
    return -y;
}
OFS_FN static float ofd_exp2(float x)
{
    if (x < -126.0f) return 0.0f;
    if (x > 126.0f) x = 126.0f;
    int i = (int)x;
    if (x < 0.0f && x != (float)i) i--;
    float f = x - (float)i;
    float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
    union { float f; uint32_t i; } b;
    b.i = (uint32_t)(i + 127) << 23;
    return p * b.f;
}
OFS_FN static inline float ofd_tanh(float x)
{
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}
OFS_FN static inline float ofd_coef(float s) { return s <= 0.0f ? 0.0f : ofd_exp2(-1.442695f / (s * OFD_SR)); }
OFS_FN static inline float ofd_noise(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *s = x;
    return (float)(int32_t)x * (1.0f / 2147483648.0f);
}
typedef struct { float k, a1, a2, a3; } ofd_svf_c;
typedef struct { float lp, bp, hp; } ofd_svf_out;
OFS_FN static void ofd_svf_set(ofd_svf_c *c, float fc, float q)
{
    if (fc < 10.0f) fc = 10.0f;
    if (fc > OFD_SR * 0.45f) fc = OFD_SR * 0.45f;
    float ph = fc / OFD_SR * 0.5f, g = ofd_sin(ph) / ofd_sin(ph + 0.25f);
    c->k = 1.0f / (q > 0.3f ? q : 0.3f);
    c->a1 = 1.0f / (1.0f + g * (g + c->k));
    c->a2 = g * c->a1;
    c->a3 = g * c->a2;
}
OFS_FN static inline ofd_svf_out ofd_svf(float *ic, const ofd_svf_c *c, float in)
{
    float v3 = in - ic[1], v1 = c->a1 * ic[0] + c->a2 * v3, v2 = ic[1] + c->a2 * ic[0] + c->a3 * v3;
    ic[0] = 2.0f * v1 - ic[0];
    ic[1] = 2.0f * v2 - ic[1];
    ofd_svf_out o = {v2, v1, in - c->k * v1 - v2};
    return o;
}

/* Overfall's kit pieces and kits (of_core.h, of_synth.h) */
enum { OK_ROUND, OK_909, OK_808, OK_ACOUSTIC, OK_HARD, OK_LOFI, OK_CONCERT, OK_N };
enum { OS_CLASSIC, OS_909, OS_808, OS_BRUSH, OS_CRACK, OS_ACOUSTIC, OS_MARCH, OS_N };
enum { OH_NOISE, OH_METAL, OH_DARK, OH_ACOUSTIC, OH_N };
enum { OD_KICK, OD_SNARE, OD_CLAP, OD_CHH, OD_OHH, OD_TOMLO, OD_TOMHI, OD_RIM, OD_SHAKER, OD_RIDE, OD_CRASH,
       OD_CONGAHI, OD_CONGALO, OD_COWBELL, OD_TAMB, OD_CLAVE, OD_TOMMID };
typedef struct {
    float tune, kick_decay, kick_punch, snare_tone, snare_snap, hat_decay, hat_tone, drive;
    uint8_t kk, sk, hk;
} ofd_kit_t;
#define OFK(tu, kd, kp, st, ss, hd, ht, drv, kk, sk, hk) {tu, kd, kp, st, ss, hd, ht, drv, kk, sk, hk}
static const ofd_kit_t OFD_KIT[OFD_KITS] = {
    OFK(0.0f, 0.32f, 0.55f, 0.45f, 0.60f, 0.045f, 0.55f, 0.15f, OK_ROUND, OS_CRACK, OH_NOISE),         /* CRISP */
    OFK(-2.0f, 0.60f, 0.70f, 0.35f, 0.45f, 0.060f, 0.40f, 0.35f, OK_808, OS_808, OH_METAL),            /* BIG 808 */
    OFK(0.0f, 0.42f, 0.80f, 0.55f, 0.70f, 0.035f, 0.70f, 0.25f, OK_909, OS_909, OH_METAL),             /* CLUB */
    OFK(1.0f, 0.28f, 0.35f, 0.30f, 0.35f, 0.050f, 0.30f, 0.05f, OK_ACOUSTIC, OS_BRUSH, OH_DARK),       /* PLUSH */
    OFK(2.0f, 0.22f, 0.30f, 0.25f, 0.30f, 0.030f, 0.35f, 0.0f, OK_ROUND, OS_CLASSIC, OH_NOISE),        /* R-BOX */
    OFK(-1.0f, 0.50f, 0.85f, 0.50f, 0.80f, 0.030f, 0.80f, 0.45f, OK_HARD, OS_CRACK, OH_METAL),         /* TECHNO */
    OFK(0.0f, 0.35f, 0.50f, 0.60f, 0.40f, 0.055f, 0.25f, 0.30f, OK_LOFI, OS_909, OH_DARK),             /* VINYL */
    OFK(1.0f, 0.30f, 0.45f, 0.65f, 0.55f, 0.070f, 0.60f, 0.10f, OK_ACOUSTIC, OS_CLASSIC, OH_NOISE),    /* FUNK */
    OFK(-3.0f, 1.20f, 0.40f, 0.40f, 0.85f, 0.025f, 0.75f, 0.20f, OK_808, OS_CRACK, OH_METAL),          /* TRAP */
    OFK(0.0f, 0.34f, 0.45f, 0.60f, 0.60f, 0.050f, 0.55f, 0.10f, OK_ACOUSTIC, OS_ACOUSTIC, OH_ACOUSTIC), /* SESSION */
    OFK(1.0f, 0.30f, 0.25f, 0.55f, 0.45f, 0.040f, 0.45f, 0.0f, OK_ACOUSTIC, OS_BRUSH, OH_ACOUSTIC),    /* JAZZ */
    OFK(0.0f, 0.36f, 0.50f, 0.65f, 0.70f, 0.045f, 0.60f, 0.15f, OK_ACOUSTIC, OS_ACOUSTIC, OH_ACOUSTIC), /* SWING */
    OFK(0.0f, 0.60f, 0.40f, 0.55f, 0.80f, 0.050f, 0.65f, 0.10f, OK_CONCERT, OS_MARCH, OH_ACOUSTIC),    /* MARCH */
    OFK(-1.0f, 0.38f, 0.18f, 0.25f, 0.20f, 0.040f, 0.20f, 0.0f, OK_ROUND, OS_BRUSH, OH_DARK),          /* FEATHER */
    OFK(1.0f, 0.26f, 0.30f, 0.40f, 0.35f, 0.050f, 0.30f, 0.0f, OK_ACOUSTIC, OS_BRUSH, OH_DARK),        /* LOUNGE */
    OFK(-1.0f, 0.30f, 0.95f, 0.70f, 0.85f, 0.040f, 0.65f, 0.30f, OK_HARD, OS_ACOUSTIC, OH_ACOUSTIC),   /* METAL */
};

/* a sounding hit, one per lane of the drum part */
typedef struct {
    uint8_t active, type, kind, kit;
    float vel, t, ph, gain, e1, e2, pe, c1, c2, cp, f0, tone, snap, punch, drive;
    uint32_t nz;
    float ic[2];
    ofd_svf_c fc;
    float tl;                                     /* (Overfall FM) KIT TONE's split: the lows below ~600 Hz */
} ofd_voice_t;

static uint8_t ofd_kit;                       /* the drum part's: 0 its Felucca kit, 1..OFD_KITS one of these */
#define OFD_PART 3u                           /* (the drum part: SA_PART_DRUMS) */
#ifdef OFD_HOST_TEST
static ofd_voice_t ofd_v[DV_NLANE];
#else
/* the hits live in the drum part's engine memory, after its lanes (eng_drum.c ENG_DRUM.mem): no RAM of their own,
 * zeroed (silent) when the part takes another engine */
#define ofd_v ((ofd_voice_t *)((uint8_t *)ENG_MEM(OFD_PART) + sizeof(drum_lane_t) * DV_NLANE))
ENG_MEM_FITS("DRUM with Overfall's hits", sizeof(drum_lane_t) * DV_NLANE + sizeof(ofd_voice_t) * DV_NLANE);
_Static_assert(sizeof(drum_lane_t) % 4u == 0u, "Overfall's hits after the lanes: 4-byte aligned");
#endif

/* a note's drum: General MIDI's (Overfall's drum_type, perc_type), and the PERC row's own 82..87 */
OFS_FN static int ofd_type(uint32_t note, int *muted)
{
    *muted = 0;
    switch (note) {
    case 35: case 36: return OD_KICK;
    case 38: case 40: return OD_SNARE;
    case 39: return OD_CLAP;
    case 42: case 44: return OD_CHH;
    case 46: return OD_OHH;
    case 41: case 43: case 45: return OD_TOMLO;
    case 47: return OD_TOMMID;
    case 48: case 50: return OD_TOMHI;
    case 37: return OD_RIM;
    case 51: case 53: case 59: return OD_RIDE;
    case 49: case 52: case 55: case 57: return OD_CRASH;
    case 69: case 70: case 82: return note == 82 ? OD_TAMB : OD_SHAKER;   /* 82 the PERC row's tambourine */
    case 54: return OD_TAMB;
    case 56: case 85: return OD_COWBELL;
    case 60: case 62: case 83: *muted = note == 62; return OD_CONGAHI;   /* (83 the bongo) */
    case 63: return OD_CONGAHI;
    case 61: case 64: return OD_CONGALO;
    case 75: case 76: case 84: return OD_CLAVE;   /* (84 the wood block) */
    case 86: return OD_SHAKER;                    /* (the cabasa) */
    default: return OD_RIM;                       /* (87 the zap among them) */
    }
}

/* a hit: Overfall's drum_on, moved by the knobs. semi: semitones; tone: -0.5..0.5 onto the tones; dm: the lengths' factor */
OFS_FN static void ofd_on(ofd_voice_t *d, uint32_t note, float vel, float semi, float tone, float dm)
{
    const ofd_kit_t *p = &OFD_KIT[(ofd_kit - 1u) % OFD_KITS];
    int muted = 0, type = ofd_type(note, &muted);
    float tune = ofd_exp2((p->tune + semi) / 12.0f), to = p->snare_tone + tone, sn = p->snare_snap, ht = p->hat_tone + tone;
    to = to < 0.0f ? 0.0f : to > 1.0f ? 1.0f : to;
    ht = ht < 0.0f ? 0.0f : ht > 1.0f ? 1.0f : ht;
    d->active = 1; d->type = (uint8_t)type; d->kind = 0; d->vel = vel; d->t = 0.0f; d->ph = 0.0f;
    d->e1 = 1.0f; d->e2 = 1.0f; d->pe = 1.0f; d->gain = 1.0f; d->c1 = d->c2 = d->cp = 0.0f; d->f0 = tune;
    ofd_svf_set(&d->fc, 1000.0f, 0.7f);            /* (set again below where a drum filters)*/
    d->tone = to; d->snap = sn; d->punch = p->kick_punch; d->drive = p->drive;
    d->nz = 0xACE1u + note * 2654435761u + (uint32_t)(vel * 1000.0f);
    d->ic[0] = d->ic[1] = 0.0f;
    switch (type) {
    case OD_KICK: {
        int k = d->kind = p->kk % OK_N;
        float pu = 1.0f - p->kick_punch;
        static const float F0[OK_N] = {48.0f, 54.0f, 44.0f, 62.0f, 50.0f, 52.0f, 40.0f},
                           DM[OK_N] = {1.0f, 1.0f, 1.8f, 0.9f, 1.2f, 1.0f, 2.2f},
                           CL[OK_N] = {0.004f, 0.0025f, 0.004f, 0.025f, 0.003f, 0.004f, 0.04f},
                           PA[OK_N] = {0.035f, 0.018f, 0.05f, 0.02f, 0.012f, 0.03f, 0.05f},
                           PB[OK_N] = {0.04f, 0.02f, 0.05f, 0.0f, 0.015f, 0.02f, 0.0f};
        d->f0 = F0[k] * tune; d->c1 = ofd_coef(p->kick_decay * DM[k] * dm); d->c2 = ofd_coef(CL[k]);
        d->cp = ofd_coef(PA[k] + PB[k] * pu);
        if (k == OK_ACOUSTIC) ofd_svf_set(&d->fc, 2800.0f, 0.7f);
        if (k == OK_CONCERT) ofd_svf_set(&d->fc, 900.0f, 0.6f);
        d->gain = k == OK_HARD ? 1.0f : 1.15f;
        break; }
    case OD_SNARE: {
        int k = d->kind = p->sk % OS_N;
        switch (k) {
        case OS_909: d->f0 = 180.0f * tune; d->c1 = ofd_coef((0.12f + 0.08f * to) * dm); d->c2 = ofd_coef((0.18f + 0.15f * sn) * dm); ofd_svf_set(&d->fc, 4500.0f + 2000.0f * sn, 0.7f); d->gain = 0.72f; break;
        case OS_808: d->f0 = 238.0f * tune; d->c1 = ofd_coef((0.11f + 0.05f * to) * dm); d->c2 = ofd_coef((0.09f + 0.06f * sn) * dm); ofd_svf_set(&d->fc, 6500.0f, 0.8f); d->gain = 0.8f; break;
        case OS_BRUSH: d->f0 = 200.0f * tune; d->c1 = ofd_coef((0.28f + 0.20f * sn) * dm); d->c2 = d->c1; ofd_svf_set(&d->fc, 2600.0f + 1200.0f * to, 0.9f); d->gain = 0.6f; break;
        case OS_MARCH: d->f0 = 330.0f * tune; d->c1 = ofd_coef((0.05f + 0.03f * to) * dm); d->c2 = ofd_coef((0.11f + 0.08f * sn) * dm); ofd_svf_set(&d->fc, 6000.0f, 1.0f); d->gain = 0.7f; break;
        case OS_ACOUSTIC: d->f0 = 190.0f * tune; d->c1 = ofd_coef((0.10f + 0.06f * to) * dm); d->c2 = ofd_coef((0.20f + 0.15f * sn) * dm); ofd_svf_set(&d->fc, 5000.0f, 0.8f); d->gain = 0.8f; break;
        case OS_CRACK: d->f0 = 300.0f * tune; d->c1 = ofd_coef((0.06f + 0.04f * to) * dm); d->c2 = ofd_coef((0.07f + 0.05f * sn) * dm); ofd_svf_set(&d->fc, 5000.0f, 1.2f); d->gain = 0.7f; break;
        default: d->f0 = 185.0f * tune; d->c1 = ofd_coef((0.09f + 0.10f * to) * dm); d->c2 = ofd_coef((0.12f + 0.12f * sn) * dm); ofd_svf_set(&d->fc, 3200.0f + 2500.0f * sn, 0.6f); d->gain = 0.75f; break;
        }
        d->cp = ofd_coef(0.02f);
        break; }
    case OD_CLAP:
        d->c1 = ofd_coef(0.18f * dm); d->c2 = ofd_coef(0.006f); ofd_svf_set(&d->fc, 1300.0f, 1.2f); d->gain = 0.95f;
        break;
    case OD_CHH: case OD_OHH: {
        int k = d->kind = p->hk % OH_N;
        float dec = (type == OD_CHH ? p->hat_decay : p->hat_decay * 7.0f) * (k == OH_DARK ? 1.3f : 1.0f) * dm;
        d->c1 = ofd_coef(dec); d->f0 = tune;
        if (k == OH_METAL) { ofd_svf_set(&d->fc, 8500.0f + 3000.0f * ht, 1.0f); d->gain = 1.6f; }
        else if (k == OH_ACOUSTIC) { ofd_svf_set(&d->fc, 5000.0f + 4000.0f * ht, 0.7f); d->gain = 0.31f; }
        else if (k == OH_DARK) { ofd_svf_set(&d->fc, 3500.0f + 2500.0f * ht, 0.9f); d->gain = 0.26f; }
        else { ofd_svf_set(&d->fc, 6500.0f + 4000.0f * ht, 0.7f); d->gain = 0.22f; }
        break; }
    case OD_TOMLO: case OD_TOMHI: case OD_TOMMID:
        d->f0 = (type == OD_TOMLO ? 98.0f : type == OD_TOMMID ? 122.0f : 147.0f) * tune;
        d->c1 = ofd_coef((type == OD_TOMMID ? 0.30f : 0.32f) * dm); d->cp = ofd_coef(0.08f); d->c2 = ofd_coef(0.01f);
        d->gain = 0.75f;
        break;
    case OD_RIM:
        d->f0 = 1650.0f * tune; d->c1 = ofd_coef(0.025f * dm); d->c2 = ofd_coef(0.004f); ofd_svf_set(&d->fc, 2500.0f, 2.0f); d->gain = 0.45f;
        break;
    case OD_RIDE:
        d->f0 = tune; d->c1 = ofd_coef(1.6f * dm); d->c2 = ofd_coef(0.18f); ofd_svf_set(&d->fc, 5200.0f + 3000.0f * ht, 1.2f); d->gain = 0.26f;
        break;
    case OD_CRASH:
        d->f0 = tune; d->c1 = ofd_coef(2.2f * dm); d->c2 = ofd_coef(0.03f); ofd_svf_set(&d->fc, 3800.0f + 2500.0f * ht, 0.6f); d->gain = 0.30f;
        break;
    case OD_SHAKER:
        d->c1 = ofd_coef(0.055f * dm); d->c2 = ofd_coef(0.004f); ofd_svf_set(&d->fc, 5200.0f, 0.9f); d->gain = 0.16f;
        break;
    case OD_CONGAHI: case OD_CONGALO:
        d->kind = (uint8_t)muted;
        d->f0 = (type == OD_CONGAHI ? 330.0f : 220.0f) * tune;
        d->c1 = ofd_coef((muted ? 0.045f : type == OD_CONGAHI ? 0.17f : 0.24f) * dm); d->c2 = ofd_coef(muted ? 0.012f : 0.006f);
        d->cp = ofd_coef(0.012f);
        ofd_svf_set(&d->fc, muted ? 2200.0f : 1500.0f, 1.0f); d->gain = 0.5f;
        break;
    case OD_COWBELL:
        d->f0 = tune; d->c1 = ofd_coef(0.035f * dm); d->c2 = ofd_coef(0.22f * dm); ofd_svf_set(&d->fc, 2600.0f, 1.8f); d->gain = 0.65f;
        break;
    case OD_TAMB:
        d->f0 = tune; d->c1 = ofd_coef(0.15f * dm); ofd_svf_set(&d->fc, 7500.0f, 0.8f); d->gain = 0.75f;
        break;
    case OD_CLAVE:
        d->f0 = 2500.0f * tune; d->c1 = ofd_coef(0.05f * dm); d->c2 = ofd_coef(0.002f); ofd_svf_set(&d->fc, 2500.0f, 4.0f); d->gain = 0.72f;
        break;
    }
}

/* one sample of a hit: Overfall's drum_tick */
OFS_FN static float ofd_tick(ofd_voice_t *d)
{
    const float dt = 1.0f / OFD_SR;
    float out = 0.0f, n;
    switch (d->type) {
    case OD_KICK: {
        float pk = d->punch, sw;
        switch (d->kind) {
        case OK_909: sw = 2.0f + 8.0f * pk; break;
        case OK_808: sw = 1.5f * pk; break;
        case OK_ACOUSTIC: sw = 0.5f; break;
        case OK_HARD: sw = 3.0f + 10.0f * pk; break;
        case OK_LOFI: sw = 4.0f * pk; break;
        case OK_CONCERT: sw = 0.3f; break;
        default: sw = 6.0f * pk; break;
        }
        float f = d->f0 * (1.0f + sw * d->pe);
        d->ph += f * dt; if (d->ph >= 1.0f) d->ph -= 1.0f;
        n = ofd_noise(&d->nz);
        float body = ofd_sin(d->ph) * d->e1, dr = d->drive;
        switch (d->kind) {
        case OK_909: out = ofd_tanh((body + n * d->e2 * (0.35f + 0.4f * pk)) * (1.3f + 2.5f * dr)); break;
        case OK_808: out = ofd_tanh(body * (1.2f + 1.5f * dr)); break;
        case OK_ACOUSTIC: {
            ofd_svf_out o = ofd_svf(d->ic, &d->fc, n);
            out = ofd_tanh((body * 0.9f + ofd_sin(ofd_fr(d->t * d->f0 * 1.62f)) * d->e2 * 0.35f + o.lp * d->e2 * 0.6f) * (1.1f + 1.5f * dr));
            break; }
        case OK_HARD: out = ofd_tanh((body + n * d->e2 * 0.5f) * (3.0f + 5.0f * dr)) * 0.8f; break;
        case OK_CONCERT: {
            ofd_svf_out o = ofd_svf(d->ic, &d->fc, n);
            out = ofd_tanh((body + ofd_sin(ofd_fr(d->t * d->f0 * 1.5f)) * d->e1 * 0.2f + o.lp * d->e2 * 0.4f) * (1.1f + dr));
            break; }
        case OK_LOFI: out = ofd_tanh((body + n * d->e2 * 0.3f) * (1.5f + 2.0f * dr)); out = (float)(int)(out * 12.0f) / 12.0f; break;
        default: out = ofd_tanh((body + n * d->e2 * 0.25f * pk) * (1.0f + 2.5f * dr)); break;
        }
        d->e1 *= d->c1; d->e2 *= d->c2; d->pe *= d->cp;
        break; }
    case OD_SNARE: {
        float f = d->f0 * (1.0f + 0.5f * d->pe);
        d->ph += f * dt; if (d->ph >= 1.0f) d->ph -= 1.0f;
        n = ofd_noise(&d->nz);
        ofd_svf_out o = ofd_svf(d->ic, &d->fc, n);
        float to = 0.4f + 0.6f * d->tone, sn = d->snap;
        switch (d->kind) {
        case OS_909: out = (ofd_sin(d->ph) * 0.55f + ofd_sin(ofd_fr(d->t * d->f0 * 1.83f)) * 0.35f) * d->e1 * to + (o.hp * 0.85f + o.bp * 0.3f) * d->e2 * (0.6f + 0.5f * sn); break;
        case OS_808: out = (ofd_sin(d->ph) * 0.5f + ofd_sin(ofd_fr(d->t * d->f0 * 2.0f)) * 0.35f) * d->e1 * to + o.hp * d->e2 * (0.4f + 0.6f * sn); break;
        case OS_BRUSH: { float att = d->t < 0.008f ? d->t / 0.008f : 1.0f; out = o.bp * d->e1 * att * 0.9f; break; }
        case OS_MARCH: out = ofd_tanh((ofd_sin(d->ph) * d->e1 * 0.35f * to + (o.hp * 0.9f + o.bp * 0.4f) * d->e2 * (0.7f + 0.4f * sn)) * 2.0f); break;
        case OS_ACOUSTIC: {
            float stick = d->t < 0.002f ? n * (1.0f - d->t * 500.0f) * 0.6f : 0.0f;
            out = ofd_tanh(((ofd_sin(d->ph) * 0.6f + ofd_sin(ofd_fr(d->t * d->f0 * 1.59f)) * 0.25f) * d->e1 * to + (o.bp * 0.6f + o.hp * 0.5f) * d->e2 * (0.5f + 0.6f * sn) + stick) * 1.3f);
            break; }
        case OS_CRACK: out = ofd_tanh((ofd_sin(d->ph) * d->e1 * 0.4f * to + (o.hp + o.bp * 0.5f) * d->e2 * (0.8f + 0.4f * sn)) * 1.8f); break;
        default: out = (ofd_sin(d->ph) * 0.6f + ofd_sin(d->ph * 1.78f) * 0.3f) * d->e1 * to + (o.hp * 0.7f + o.bp * 0.5f) * d->e2 * (0.5f + 0.5f * sn); break;
        }
        d->e1 *= d->c1; d->e2 *= d->c2; d->pe *= d->cp;
        break; }
    case OD_CLAP: {
        float ms = d->t * 1000.0f;
        float burst = ms < 30.0f ? ((int)(ms / 10.0f) < 3 ? ofd_exp2(-(ms - 10.0f * (int)(ms / 10.0f)) * 0.5f) : 0.0f) : 0.0f;
        n = ofd_noise(&d->nz);
        ofd_svf_out o = ofd_svf(d->ic, &d->fc, n);
        out = o.bp * (ms < 30.0f ? burst : d->e1) * 1.6f;
        if (ms >= 30.0f) d->e1 *= d->c1;
        break; }
    case OD_CHH: case OD_OHH: {
        if (d->kind == OH_METAL) {
            static const float MF[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};
            static const float PH[6] = {0.13f, 0.41f, 0.77f, 0.29f, 0.58f, 0.91f};
            float x = 0.0f;
            for (int i = 0; i < 6; i++) x += ofd_fr(d->t * MF[i] * d->f0 + PH[i]) < 0.5f ? 1.0f : -1.0f;
            ofd_svf_out o = ofd_svf(d->ic, &d->fc, x * (1.0f / 6.0f));
            out = (o.bp * 0.7f + o.hp * 0.6f) * d->e1;
        } else if (d->kind == OH_ACOUSTIC) {
            static const float MF[6] = {554.3f, 821.9f, 997.9f, 1411.3f, 1458.0f, 2160.0f};
            float x = 0.0f;
            for (int i = 0; i < 6; i++) x += ofd_fr(d->t * MF[i] * d->f0) < 0.5f ? 1.0f : -1.0f;
            n = ofd_noise(&d->nz);
            ofd_svf_out o = ofd_svf(d->ic, &d->fc, n * 0.8f + x * (0.35f / 6.0f));
            out = (o.hp * 0.8f + o.bp * 0.5f) * d->e1;
        } else {
            n = ofd_noise(&d->nz);
            ofd_svf_out o = ofd_svf(d->ic, &d->fc, n);
            out = (d->kind == OH_DARK ? o.bp : o.hp) * d->e1;
        }
        d->e1 *= d->c1;
        break; }
    case OD_TOMLO: case OD_TOMHI: case OD_TOMMID: {
        float f = d->f0 * (1.0f + 0.6f * d->pe);
        d->ph += f * dt; if (d->ph >= 1.0f) d->ph -= 1.0f;
        n = ofd_noise(&d->nz);
        out = ofd_sin(d->ph) * d->e1 + n * d->e2 * 0.15f;
        d->e1 *= d->c1; d->e2 *= d->c2; d->pe *= d->cp;
        break; }
    case OD_RIM: {
        d->ph += d->f0 * dt; if (d->ph >= 1.0f) d->ph -= 1.0f;
        n = ofd_noise(&d->nz);
        ofd_svf_out o = ofd_svf(d->ic, &d->fc, n);
        out = ofd_sin(d->ph) * d->e1 * 0.6f + o.bp * d->e2 * 0.8f;
        d->e1 *= d->c1; d->e2 *= d->c2;
        break; }
    case OD_RIDE: case OD_CRASH: {
        static const float RF[6] = {587.0f, 845.0f, 1023.0f, 1447.0f, 1683.0f, 2291.0f},
                           CF[6] = {1123.0f, 1597.0f, 2011.0f, 2689.0f, 3301.0f, 4127.0f};
        const float *F = d->type == OD_RIDE ? RF : CF;
        float x = 0.0f;
        for (int i = 0; i < 6; i++) x += ofd_fr(d->t * F[i] * d->f0) < 0.5f ? 1.0f : -1.0f;
        n = ofd_noise(&d->nz);
        if (d->type == OD_RIDE) {
            ofd_svf_out o = ofd_svf(d->ic, &d->fc, x * (1.0f / 6.0f) + n * 0.25f);
            float ping = (ofd_sin(ofd_fr(d->t * 3150.0f * d->f0)) + 0.6f * ofd_sin(ofd_fr(d->t * 4730.0f * d->f0))) * d->e2;
            out = (o.bp * 0.8f + o.hp * 0.35f) * d->e1 + ping * 0.18f;
        } else {
            ofd_svf_out o = ofd_svf(d->ic, &d->fc, x * (0.5f / 6.0f) + n * (0.8f + d->e2));
            out = o.hp * d->e1;
        }
        d->e1 *= d->c1; d->e2 *= d->c2;
        break; }
    case OD_SHAKER: {
        n = ofd_noise(&d->nz);
        ofd_svf_out o = ofd_svf(d->ic, &d->fc, n);
        float att = d->t < 0.006f ? d->t / 0.006f : 1.0f;
        out = o.bp * d->e1 * att;
        if (d->t >= 0.006f) d->e1 *= d->c1;
        break; }
    case OD_CONGAHI: case OD_CONGALO: {
        float f = d->f0 * (1.0f + 0.12f * d->pe);
        d->ph += f * dt; if (d->ph >= 1.0f) d->ph -= 1.0f;
        n = ofd_noise(&d->nz);
        ofd_svf_out o = ofd_svf(d->ic, &d->fc, n);
        out = (ofd_sin(d->ph) + 0.25f * ofd_sin(ofd_fr(d->t * f * 1.52f))) * d->e1 + o.bp * d->e2 * (d->kind ? 1.4f : 0.8f);
        d->e1 *= d->c1; d->e2 *= d->c2; d->pe *= d->cp;
        break; }
    case OD_COWBELL: {
        float x = (ofd_fr(d->t * 540.0f * d->f0) < 0.5f ? 1.0f : -1.0f) + (ofd_fr(d->t * 800.0f * d->f0 + 0.3f) < 0.5f ? 1.0f : -1.0f);
        ofd_svf_out o = ofd_svf(d->ic, &d->fc, x * 0.5f);
        out = (o.bp + o.lp * 0.25f) * (0.65f * d->e1 + 0.35f * d->e2);
        d->e1 *= d->c1; d->e2 *= d->c2;
        break; }
    case OD_TAMB: {
        float ms = d->t * 1000.0f;
        float shake = ms < 45.0f ? (0.55f + 0.45f * ofd_sin(ofd_fr(d->t * 55.0f))) : 1.0f;
        float x = (ofd_fr(d->t * 5130.0f * d->f0) < 0.5f ? 1.0f : -1.0f) + (ofd_fr(d->t * 7270.0f * d->f0) < 0.5f ? 1.0f : -1.0f) +
                  (ofd_fr(d->t * 8810.0f * d->f0) < 0.5f ? 1.0f : -1.0f);
        n = ofd_noise(&d->nz);
        ofd_svf_out o = ofd_svf(d->ic, &d->fc, n + x * 0.12f);
        float att = d->t < 0.002f ? d->t / 0.002f : 1.0f;
        out = o.hp * d->e1 * shake * att;
        d->e1 *= d->c1;
        break; }
    case OD_CLAVE: {
        d->ph += d->f0 * dt; if (d->ph >= 1.0f) d->ph -= 1.0f;
        n = ofd_noise(&d->nz);
        ofd_svf_out o = ofd_svf(d->ic, &d->fc, n);
        out = ofd_sin(d->ph) * d->e1 + o.bp * d->e2 * 0.4f;
        d->e1 *= d->c1; d->e2 *= d->c2;
        break; }
    }
    d->t += dt;
    if (d->e1 < 0.001f && d->t > 0.03f) d->active = 0;   /* ((Overfall FM) -60 dB, was -66) */
    return out * d->gain * d->vel;
}

/* a block of a lane's hit into y (the DRUM engine's lane scale: about +-24000 at full), as dv_run fills it */
/* (Overfall FM) KIT TONE: the kit warm or cold, a tilt round ~600 Hz on every hit: -1 warm (the lows up, the highs
 * far down), 0 as made (TONE 55), +1 cold (the lows down, the highs up); sas_drums sets it */
static float ofd_tilt;
OFS_FN static inline void ofd_tilt_set(int tone) { ofd_tilt = tone >= 55 ? (float)(tone - 55) * (1.0f / 45.0f) : (float)(tone - 55) * (1.0f / 55.0f); }
OFS_FN static void ofd_run(ofd_voice_t *d, int32_t *y, uint32_t n)
{
    const float gl = 1.0f - 0.3f * ofd_tilt, gh = 1.0f + 0.8f * ofd_tilt, c = 0.075f;
    for (uint32_t i = 0; i < n; i++) {
        float s = d->active ? ofd_tick(d) * 22000.0f : 0.0f;
        d->tl += c * (s - d->tl);
        s = d->tl * gl + (s - d->tl) * gh;
        y[i] = (int32_t)(s > 32000.0f ? 32000.0f : s < -32000.0f ? -32000.0f : s);
    }
}
