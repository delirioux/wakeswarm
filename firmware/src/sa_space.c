/* SPDX-License-Identifier: GPL-3.0-only */
/* Siren Space on the FM-1: Overfall's (github.com/delirioux/overfall, of_space.h, GPL-3.0). Every track has a place
 * around the listener, an angle (0 in front, +90 right, 180 behind), a distance and a height, and may move: still, an
 * orbit, a sway, a fly-by, in time with the bars. Safe on speakers as on headphones: the time difference between the
 * ears is given to the low band only (below about 700 Hz, so a mono sum stays clean), the head's shadow and the back's
 * darkness are gentle filters (height: (Overfall FM) out, the engine's too); distance is level, air (the top end going) and more of the room. AMOUNT scales the cues; at 0 it is plain
 * equal-power panning. fx.c mix_part places a part with it (in place of PAN); sa_fw.c works out each part's
 * coefficients once a block (sa_space_block). Floats on the FPU; a few dozen operations a sample per sounding part. */

#ifndef OFS_FN
#define OFS_FN                                 /* (the host tests: no RAM window) */
#endif
#define SP_SR 44100.0f
#define SP_D 16                                /* the low band's delay line: 0.26 ms is 11.5 samples at 44.1 kHz */

static inline __attribute__((always_inline)) float sp_abs(float x) { return x < 0.0f ? -x : x; }
static inline float sp_clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static float sp_sin(float ph)                  /* phase in turns (the VIBE FM SDK's vd_sin, Apache-2.0) */
{
    ph -= (float)(int)ph;
    if (ph < 0.0f) ph += 1.0f;
    float x = ph * 6.2831853f - 3.1415927f;
    float y = 1.27323954f * x - 0.405284735f * x * sp_abs(x);
    y = 0.225f * (y * sp_abs(y) - y) + y;
    return -y;
}
static float sp_exp2(float x)                  /* 2^x (vd_exp2) */
{
    if (x < -126.0f) return 0.0f;
    int i = (int)x;
    if (x < 0.0f && x != (float)i) i--;
    float f = x - (float)i;
    float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
    union { float f; uint32_t i; } b;
    b.i = (uint32_t)(i + 127) << 23;
    return p * b.f;
}
static inline float sp_pole(float hz) { return 1.0f - sp_exp2(-6.2831853f * sp_clamp(hz, 500.0f, SP_SR * 0.45f) / SP_SR * 1.4427f); }
enum { SP_STILL, SP_ORBIT, SP_SWAY, SP_FLYBY, SP_MOVES };
static const float SP_BARS[8] = {16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f, 0.125f};   /* SPEED: a turn in .. bars */

typedef struct {
    float gl, gr, dl, dr, shl, shr, air, dg, rs, gld, grd;
    float fl, fr;                              /* (Overfall FM) the delays' fractions, and (ol, or) their whole
                                                * samples back as places ahead mod SP_D: once a block, not a sample */
    uint8_t on, ol, orr;
    uint8_t va, vb;                            /* (Overfall FM) a part: the two virtual speakers it sits between, */
    float ga, gb, pl, pr;                      /* their gains, and (AMOUNT under 100 %) its plain pan's */
} sp_coef;
typedef struct {
    float db[SP_D], lo, sl, sr, air;
    int w;                                     /* (its delay line's write place) */
} sp_state;
#define SPC_N (NTRK + 2)                        /* (Felucca's parts, then ARP and SFX: the side's, fx.c sa_side_mix) */
/* (Overfall FM, CPU) the head model on four virtual speakers only, round you at 45 degrees (FRONT LEFT, FRONT RIGHT,
 * BACK RIGHT, BACK LEFT: after the parts, their slots), each part panned between the two it sits between: four
 * models a sample however many parts sound (was one a part). fx.c gathers the speakers' inputs (sp_in, a core
 * each) and plays them (sa_space_speakers) */
#define SPV 4
#ifndef CTL
#define CTL 32                                  /* (the host's own test: a block's samples) */
#endif
static sp_coef sp_k[SPC_N + SPV];                /* ((Overfall FM) in RAM now: the pool's spare kept, RAM's 16 KB free) */
static sp_state sp_s[SPC_N + SPV];
static __attribute__((unused)) float sp_in[2][SPV][CTL];
static float sp_c700;
static float sp_az_now[SPC_N], sp_dist_now[SPC_N], sp_h_now[SPC_N];   /* where each part is now (moved): the screen's */

/* a part's coefficients for this block. az degrees, dist 0..1, h -1..1, move SP_*, speed 0..7, depth 0..1, amt 0..1,
 * bars the song's position in bars */
static void sa_space_prepare(uint32_t i, float az, float dist, float h, int move, int speed, float depth, float amt,
                             float bars)
{
    static struct { float az, dist, h, depth, amt, bars; int move, speed; } was[SPC_N + SPV] __attribute__((section(".pool")));
    /* (CPU) the last block's place (in the pool: no RAM) */
    if (i >= SPC_N + SPV) return;
    if (move == SP_STILL) bars = 0.0f;           /* (still: the bars change nothing) */
    if (sp_k[i].on && was[i].az == az && was[i].dist == dist && was[i].h == h && was[i].depth == depth &&
        was[i].amt == amt && was[i].bars == bars && was[i].move == move && was[i].speed == speed)
        return;                                  /* the same place as the last block: its coefficients kept */
    was[i].az = az, was[i].dist = dist, was[i].h = h, was[i].depth = depth, was[i].amt = amt, was[i].bars = bars;
    was[i].move = move, was[i].speed = speed;
    if (sp_c700 == 0.0f) sp_c700 = 1.0f - sp_exp2(-6.2831853f * 700.0f / SP_SR * 1.4427f);
    if (move != SP_STILL) {
        float ph = bars / SP_BARS[speed & 7] + (float)i * 0.137f, dep = 0.2f + 0.8f * depth;
        ph -= (float)(int)ph;
        if (move == SP_ORBIT) az += 360.0f * ph;
        else if (move == SP_SWAY) az += 70.0f * dep * sp_sin(ph);
        else {                                  /* fly-by: in from the far left, past close, out to the right */
            float c = 2.0f * ph - 1.0f;
            c = c < 0.0f ? -c : c;
            az = -90.0f * dep + 180.0f * dep * ph;
            dist = dist * (1.0f - c) + sp_clamp(dist + 0.6f, 0.0f, 1.0f) * c;
        }
    }
    while (az > 180.0f) az -= 360.0f;
    while (az < -180.0f) az += 360.0f;
    sp_az_now[i] = az;
    sp_dist_now[i] = dist;
    sp_h_now[i] = h;
    sp_coef *k = &sp_k[i];
    float s = sp_sin(az / 360.0f), c = sp_sin(az / 360.0f + 0.25f), pan = (s + 1.0f) * 0.125f;
    k->gl = sp_sin(pan + 0.25f);
    k->gr = sp_sin(pan);
    float itd = 0.00026f * SP_SR * amt;
    k->dl = s > 0.0f ? s * itd : 0.0f;
    k->dr = s < 0.0f ? -s * itd : 0.0f;
    {   /* (the read places: w - d, as w + o (mod SP_D) and the fraction to the next one) */
        int il = (int)k->dl, ir = (int)k->dr;
        float fl = k->dl - (float)il, fr = k->dr - (float)ir;
        if (fl > 0.0f) { il++; fl = 1.0f - fl; }
        if (fr > 0.0f) { ir++; fr = 1.0f - fr; }
        k->ol = (uint8_t)((SP_D - il) & (SP_D - 1));
        k->orr = (uint8_t)((SP_D - ir) & (SP_D - 1));
        k->fl = fl;
        k->fr = fr;
    }
    float back = c < 0.0f ? -c : 0.0f, shadow = sp_abs(s) * amt, fb = 1.0f - 0.45f * back * amt;
    float cf = sp_pole((18000.0f - 12000.0f * shadow) * fb), cn = sp_pole(18000.0f * fb);
    k->shl = s > 0.0f ? cf : cn;
    k->shr = s < 0.0f ? cf : cn;
    k->air = sp_pole(18000.0f - 13000.0f * dist * amt);
    (void)h;                                       /* (Overfall FM: HEIGHT out, the engine's too) */
    k->dg = 1.0f / (1.0f + 1.2f * dist * (0.4f + 0.6f * amt)) * (1.0f - 0.12f * back * amt);
    k->rs = 0.5f * dist;
    k->gld = k->gl * k->dg;                        /* (CPU: the gains, once a block) */
    k->grd = k->gr * k->dg;
    {   /* (Overfall FM) the virtual speakers it sits between (az -45 FRONT LEFT, 45 FRONT RIGHT, 135, -135), at equal
         * power; its distance's level (the back's darkening the back speakers'); AMOUNT's rest as a plain pan */
        float a = az + 45.0f;
        while (a < 0.0f) a += 360.0f;
        while (a >= 360.0f) a -= 360.0f;
        int sec = (int)(a / 90.0f) & 3;
        float t = (a - 90.0f * (float)sec) / 90.0f, dg = 1.0f / (1.0f + 1.2f * dist * (0.4f + 0.6f * amt));
        k->va = (uint8_t)sec;
        k->vb = (uint8_t)((sec + 1) & 3);
        k->ga = sp_sin(t * 0.25f + 0.25f) * dg * amt;
        k->gb = sp_sin(t * 0.25f) * dg * amt;
        k->pl = k->gl * dg * (1.0f - amt);
        k->pr = k->gr * dg * (1.0f - amt);
    }
    k->on = 1;
}

/* (Overfall FM) the virtual speakers' own places, once (still, near, the full cues) */
static __attribute__((unused)) void sa_space_speakers_set(void)
{
    static const float AZ[SPV] = {-45.0f, 45.0f, 135.0f, -135.0f};
    for (int v = 0; v < SPV; ++v) sa_space_prepare(SPC_N + v, AZ[v], 0.0f, 0.0f, SP_STILL, 0, 0.0f, 1.0f, 0.0f);
}

/* (Overfall FM, CPU) part i's placing quiet: nothing left ringing in it (below a sample's step); a silent block then
 * needs no ticks (fx.c) */
static inline __attribute__((always_inline)) int sa_space_quiet(uint32_t i)
{
    const sp_state *z = &sp_s[i];
    float m = sp_abs(z->air) + sp_abs(z->lo) + sp_abs(z->sl) + sp_abs(z->sr);
    for (int k = 0; k < SP_D; ++k) m += sp_abs(z->db[k]);
    return m < 1.0f;
}

/* (Overfall FM) one sample of part i into the virtual speakers' inputs q (its core's), j the sample; its plain pan's
 * share (AMOUNT under 100 %) into l and r: added to */
OFS_FN static inline __attribute__((always_inline)) void sa_space_feed(uint32_t i, float x, float (*q)[CTL], uint32_t j,
                                                                      float *l, float *r)
{
    const sp_coef *k = &sp_k[i];
    sp_state *z = &sp_s[i];
    z->air += (x - z->air) * k->air;
    x = z->air;
    q[k->va][j] += x * k->ga;
    q[k->vb][j] += x * k->gb;
    *l = x * k->pl;
    *r = x * k->pr;
}
/* one sample of part i, placed: x in, l and r out (the same scale) */
OFS_FN static inline __attribute__((always_inline)) void sa_space_tick(uint32_t i, float x, float *l, float *r)
{
    const sp_coef *k = &sp_k[i];
    sp_state *z = &sp_s[i];
    z->air += (x - z->air) * k->air;
    x = z->air;
    z->lo += (x - z->lo) * sp_c700;
    float lo = z->lo, hi = x - lo;
    z->db[z->w] = lo;
    unsigned il = ((unsigned)z->w + k->ol) & (SP_D - 1u), ir = ((unsigned)z->w + k->orr) & (SP_D - 1u);   /* ((Overfall FM)
                                                * the places worked out once a block) */
    float lol = z->db[il] + (z->db[(il + 1u) & (SP_D - 1u)] - z->db[il]) * k->fl,
          lor = z->db[ir] + (z->db[(ir + 1u) & (SP_D - 1u)] - z->db[ir]) * k->fr;
    z->sl += (hi - z->sl) * k->shl;
    z->sr += (hi - z->sr) * k->shr;
    *l = (lol + z->sl) * k->gld;
    *r = (lor + z->sr) * k->grd;
    z->w = (z->w + 1) & (SP_D - 1);
}

/* (Overfall FM) the side's two tracks, ARP and SFX (sa_ofsynth.c ofs_side_*): what sa_fw.c sets each block (sa_audio_pre),
 * what fx.c's sa_side_mix reads. gain: the level, the pump, the gate, a STYLE MIX's fade (1: a Felucca part at LEVEL
 * 100 %); fb: BRIGHT 0..1; rev, dly: the sends 0..1 (a part's P_REV, P_DLY / 127) */
typedef struct { float gain, fb, rev, dly; uint8_t reso, env; } sa_side_t;   /* (reso, env: the track's RESO, ENV) */

static volatile sa_side_t sa_side_k[2];

