#ifdef OFS_RAMCODE   /* (Overfall FM) dsp.c's helpers as their inlined copies: this file's audio code runs from RAM */
#define clamp r_clamp
#define mulq15 r_mulq15
#define mulq16 r_mulq16
#define pitch_inc r_pitch_inc
#define osc_sine r_sine_i
#define osc_tri r_osc_tri
#endif
/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Voice allocation, envelopes, LFO and per-track rendering.
 * Runs in the audio ISR.
 *
 * Each synth part has its own NVOICE voices (so MONO / LEGATO / UNISON keep using
 * v[0..]), but only NVOICE of all the parts' voices sound at once: a part that starts
 * a voice while the budget is full takes one from any part (voice_victim): the oldest
 * released voice, else the oldest extra UNISON voice, else the oldest held voice of a
 * POLY part that is not its lowest note. A voice taken from another part fades out
 * over ~14 ms (stage 4: the envelope -2.5 dB a block, the blocks' amplitude ramps
 * between); one of the part's own is restarted in place, as before. Extra UNISON
 * voices only start when there is room. */
static uint32_t vage;                                   /* voice ages: one clock for every part */
OFS_FN static inline __attribute__((always_inline)) int32_t lfo_wave(track_t *t, uint32_t ph)
{
    switch (t->p[P_LWAVE]) {
    case 1:
        return osc_tri(ph);
    case 2:
        return (int32_t)(ph >> 16) - 32768;
    case 3:
        return ph < 0x80000000u ? 32767 : -32767;
    case 4:
        return (int32_t)(t->lfo_rnd >> 16) - 32768;
    default:
        return osc_sine(ph);
    }
}

/* the S&H value of a new LFO cycle. Parts 1..3 draw it from the shared generator (rng); part 4 has its
 * own xorshift, so the shared sequence, which also seeds the engines' noise (PHYS, VOICE, ..), does not
 * depend on part 4's LFO (the golden renders rely on it) */
#define LFO_SHARED_RNG 3u
OFS_FN static inline __attribute__((always_inline)) uint32_t lfo_rand(track_t *t)
{
    uint32_t s = t->lfo_rnd ? t->lfo_rnd : 0x9E3779B9u;
    if ((uint32_t)(t - trk) < LFO_SHARED_RNG)
        return OFS_FAR(rng)();                    /* (the shared generator, in the flash: a new S&H value now and then) */
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

/* LFO 2 (1.2, #154; params.c N_LSYNC): with SYNC on, one cycle lasts the note value of the tempo (fx.c div_samples:
 * BPM, or the external clock's measured tempo while it runs), whatever RATE says (the matrix's RATE too): the phase
 * advances 2^32 x CTL / cycle a block (two 32-bit divides; the 1-bit truncation of 0xFFFFFFFF drifts by less than a
 * millionth of a cycle a cycle). OFF: RATE's table, as before */
static uint32_t div_samples(uint32_t div);         /* (fx.c) */
OFS_FN static __attribute__((noinline)) uint32_t lfo_sync_inc(const track_t *t)   /* (not inlined: its divides stay out of
                                                                           * the audio ISR's loop over the tracks) */
{
    uint32_t cyc, q, r;
    cyc = OFS_FAR(div_samples)(LSYNC_DIV[(uint32_t)t->p[P_LSYNC] % NELEM(LSYNC_DIV)]);
    cyc = cyc ? cyc : 1u;
    q = 0xFFFFFFFFu / cyc;
    r = 0xFFFFFFFFu % cyc;
    return q * CTL + (r * CTL + CTL) / cyc;
}

#if FELUCCA_CPU2
/* the LFO's block, in two: its phase on the part's own core, in track_render (at the RATE the matrix may have moved,
 * mod.c), and the rest after the parts (fx.c mix_block, part by part as before: lfo_rand's shared generator is drawn
 * in the same order on one core or two). Nothing reads the LFO between the two */
OFS_FN static void track_lfo_adv(track_t *t)
{
    uint32_t old = t->lfo_ph;
    t->lfo_ph += t->p[P_LSYNC] ? lfo_sync_inc(t) : LFO_INC[t->p[P_LRATE] & 127];
    t->lfo_wrap = t->lfo_ph < old;
}
static void track_lfo_end(track_t *t)
{
    if (t->lfo_wrap) {
        t->lfo_wrap = 0;
        t->lfo_prev = (int16_t)mod_sh(t);               /* mod.c SLEW: it glides on from there */
        t->lfo_rnd = lfo_rand(t);
    }
    t->lfo_val = lfo_wave(t, t->lfo_ph);
    if (t->p[P_LPOL])                                   /* UNI: 0..+1 (the depths reach as far, one way only) */
        t->lfo_val = (t->lfo_val + 32768) >> 1;
    if (t->lfo_fade < 32767) {
        int32_t step = (int32_t)(ENV_LIN[t->p[P_LFADE] & 127] >> 9);
        t->lfo_fade = t->p[P_LFADE] ? clamp(t->lfo_fade + (step ? step : 1), 0, 32767) : 32767;
    }
}
#else
#endif

/* voices the engine may use (POLY and UNISON): its cap, else all of them */
static inline __attribute__((always_inline)) uint32_t trk_nvoice(const track_t *t)
{
    uint32_t c = ENGINES[t->engine]->poly;
    return c && c < NVOICE ? c : NVOICE;
}

/* the part's voice mode: P_VOICE, POLY for an engine of hits (engine_t.oneshot: DRUM) */
static inline __attribute__((always_inline)) uint32_t trk_vmode(const track_t *t)
{
    return ENGINES[t->engine]->oneshot ? V_POLY : (uint32_t)t->p[P_VOICE];
}

/* ------------------------------------------------- the shared voice budget --- */
OFS_FN static uint32_t voices_busy(void)                       /* sounding voices of all parts (not the fading ones) */
{
    uint32_t p, i, n = 0;
    for (p = 0; p < NPART; p++)
        for (i = 0; i < NVOICE; i++)
            n += trk[p].v[i].active && trk[p].v[i].stage != 4u;
    return n;
}

/* ---- (Overfall FM) the load model: what the voices sounding cost a half on the FM-1, as DIAG's BENCH measured it
 * there (tenths of a %): the fixed part (the mix, the reverb, Siren Space with nothing in it), each synth track with a
 * voice (its own work: its place, its mix) and each voice, by its engine; each drum ringing. A note that would take it
 * over LM_CAP takes a voice over instead (the worst half some 15 % over the average: under 100). The emulator works it
 * out alike: the tests see what the FM-1 could not play ---- */
enum { LM_AN, LM_FM, LM_PM, LM_WT, LM_TP, LM_DR, LM_N };
static uint8_t lm_eng[NPART + 2];                       /* each part's engine (LM_*): the glue sets it as it loads */
/* (DIAG's BENCH on one core, the cases clean: a voice of each engine, the first one's track; a drum ringing) */
static const uint8_t LM_VOICE[LM_N] = {49, 54, 40, 37, 50, 80};
static const uint8_t LM_PART[LM_N] = {45, 58, 79, 78, 83, 0};
#define LM_BASE 88u                                     /* nothing sounding: the mix, the reverb, Siren Space empty */
#define LM_MULTI 54u                                    /* each track more with two or more at once (AN 12: 97 %, not
                                                         * three times AN 4's) */
#define LM_CAP 800u                                     /* (85 % till 0.5: 80, room; the half's deadline, audio.c, the rest) */
#define LM_BAR 120u                                     /* (the bar line's own: the 1's notes, its work, some 12 %; its
                                                         * half's cap that much lower: DIAG on DOWNTEMPO) */
#ifdef C1_ON
#define LM_C1() C1_ON()                                 /* the second core answering */
#else
#define LM_C1() 1                                       /* (the host: as the FM-1 out of the box, CORE 1 on) */
#endif
OFS_FN static uint32_t lm_load2(int add, int c1)               /* the load, with one voice more on part add (-1: none); c1:
                                                         * the second core answering */
{
    uint32_t pc[NPART + 2], np = 0, sum = 0;
    for (int p = 0; p < NPART + 2; ++p) {
        uint32_t n = p == add, e;
        if (p < NPART) {
            for (int i = 0; i < NVOICE; ++i) n += trk[p].v[i].active && trk[p].v[i].stage != 4u;
            e = trk[p].engine == ENGI_DRUM ? LM_DR : lm_eng[p] % LM_N;
        } else {                                        /* ARP, SFX: Overfall's voices of their own */
            const ofs_voice_t *v = &ofs_side_v[p > NPART ? OFS_SIDE_N[0] : 0];
            for (int i = 0; i < OFS_SIDE_N[p - NPART]; ++i) n += v[i].active && !v[i].kill;
            e = lm_eng[p] % LM_N;
        }
        uint32_t vc = LM_VOICE[e];
        if (p < 3 && ofs_half[p] && (e == LM_AN || e == LM_WT)) vc = vc * 55u / 100u;   /* (half rate: BASS, PAD) */
        pc[p] = n ? LM_PART[e] + n * vc : 0u;
        if (add < 0) {                                  /* (the half's own: what one voice more costs each part) */
            lm_vc[p] = (uint16_t)vc;
            lm_mc[p] = (uint16_t)(n ? vc : vc + LM_PART[e] + LM_MULTI);
        }
        np += n != 0;
    }
    for (int p = 0; p < NPART + 2; ++p) {
        if (pc[p] && np >= 2u) pc[p] += LM_MULTI;
        sum += pc[p];
    }
    if (c1 && np >= 2u) {                          /* the second core: the parts split as evenly as they go; the
                                                         * busier core's, and some of the other's (the handing over, the
                                                         * waiting: BENCH, CORE 1 on, AN 12 and ALL) */
        static const uint8_t CTZ[32] = {0, 0, 1, 0, 2, 0, 1, 0, 3, 0, 1, 0, 2, 0, 1, 0, 4, 0, 1, 0, 2, 0, 1, 0, 3, 0, 1, 0, 2, 0, 1, 0};
        uint32_t best = sum, g = 0;                     /* (CPU) every split once: the last part kept on one side, the
                                                         * others' 32 ways in Gray order, a part in or out each step */
        int32_t a = 0;
        for (uint32_t i = 1; i < 32u; ++i) {
            uint32_t b = CTZ[i];
            g ^= 1u << b;
            a += (g >> b & 1u) ? (int32_t)pc[b] : -(int32_t)pc[b];
            uint32_t hi = (uint32_t)a > sum - (uint32_t)a ? (uint32_t)a : sum - (uint32_t)a;
            if (hi < best) best = hi;
        }
        return LM_BASE + best + (sum - best) * 45u / 100u;
    }
    return LM_BASE + sum;
}
OFS_FN static uint32_t lm_load(int add) { return lm_load2(add, LM_C1()); }
/* (Overfall FM, CPU) the model asked by a note: the half's load (lm_now, its split worked out once a half, audio.c) and
 * the voices since (lm_inc), and this one's. The split worked out for every note (lm_load) was the bar line's own
 * spike: some 3,000 instructions a note, more than the note itself (the emulator: 55 % of the notes' time) */
OFS_FN static uint32_t lm_quick(int add)
{
    int32_t l = (int32_t)lm_now + lm_inc + (add >= 0 ? (int32_t)lm_mc[add] : 0);
    return l < 0 ? 0u : (uint32_t)l;
}

/* (Overfall FM) no voice more for part t: the budget's count reached, (four sounding at least) the audio loaded, or
 * the load model over its cap with it (a note held back: counted, the screen says so) */
OFS_FN static int voice_full(const track_t *t)
{
    uint32_t n = voices_busy();
    if (n >= NVOICE_BUDGET) return 1;                   /* (the budget: a voice taken over, not one held back) */
    if (n >= 4u && voice_load_q8 >= VOICE_LOAD_CAP && !sa_bench) {   /* (the load measured: held back, counted) */
        lm_held++;
        return 1;
    }
    int p = t ? (int)(t - trk) : -1;
    if (!sa_bench && n >= 2u && lm_quick(p) > LM_CAP - (lm_bar ? LM_BAR : 0u)) {
        lm_held++;
        return 1;
    }
    if (p >= 0) lm_inc += lm_mc[p];                     /* (the voice it will have: counted till the next half) */
    return 0;
}

OFS_FN static uint32_t lowest_held(const track_t *t)           /* index of the lowest held note (the bass), NVOICE = none */
{
    uint32_t i, low = NVOICE;
    for (i = 0; i < NVOICE; i++)
        if (t->v[i].active && t->v[i].gate && (low == NVOICE || t->v[i].note < t->v[low].note))
            low = i;
    return low;
}

/* the voice to give up for a new one (see the top); soft: only released voices and
 * extra voices of other non-POLY parts (also ones left after a mode change).
 * Returns its index, *pp its part; NVOICE = none */
OFS_FN static uint32_t voice_victim(const track_t *self, int soft, track_t **pp)
{
    uint32_t p, i, best = NVOICE, cat = 5;
    for (p = 0; p < NPART; p++) {
        track_t *t = &trk[p];
        uint32_t mode = trk_vmode(t);
        uint32_t low = mode == V_POLY ? lowest_held(t) : NVOICE;
        if (soft && t == self)
            continue;
        for (i = 0; i < NVOICE; i++) {
            const voice_t *v = &t->v[i];
            uint32_t c;
            if (!v->active || v->stage == 4u)
                continue;
            if (!v->gate)
                c = 1;                                  /* released */
            else if (mode != V_POLY && i > 0)
                c = 2;                                  /* extra UNISON, or a voice left by a mode / cap change */
            else if (!soft && mode == V_POLY && i != low)
                c = p == 0 || p == 2 ? 4u : 3u;         /* held, not the bass; (Overfall FM) the LEAD's and the BASS's
                                                         * (parts 0, 2) the last of them: the melody not cut for a chord */
            else
                continue;
            if (c < cat || (c == cat && v->age < (*pp)->v[best].age)) {
                cat = c;
                best = i;
                *pp = t;
            }
        }
    }
    return best;
}

static uint32_t voice_kills;                            /* voices given up (budget, overload): console, hostsim */
static void voice_kill(voice_t *v)                      /* fade out (env_tick stage 4: ~14 ms) */
{
    v->gate = 0;
    v->stage = 4;
    voice_kills++;
}
/* (Overfall FM, CPU) the bar line with the model over: the oldest release tails out first (stage 4: under load
 * -6 dB a block), the new bar's notes in on top of the old chord's tails otherwise (DIAG: WORST at TICK 0, VOICE alone
 * over 100). Down to a tenth under the cap, room for the 1's notes; at most 8 */
OFS_FN static void voice_bar_clear(void)
{
    if (sa_bench) return;
    for (int k = 0; k < 8; ++k) {
        if (lm_quick(-1) <= LM_CAP - LM_BAR - 60u) return;   /* (under the bar line's cap, room for its notes) */
        voice_t *old = 0;
        uint32_t op = 0;
        for (uint32_t p = 0; p < NPART; p++)
            for (uint32_t i = 0; i < NVOICE; i++) {
                voice_t *v = &trk[p].v[i];
                if (v->active && !v->gate && v->stage != 4u && (!old || v->age < old->age)) old = v, op = p;
            }
        if (!old) return;
        OFS_FAR(voice_kill)(old);
        lm_inc -= lm_vc[op];                            /* (its cost gone) */
        lm_tails++;                                     /* (LIFEGUARD: a tail out on the bar line) */
    }
}


/* the budget is full: free a voice for part t. 0 = nothing to take (soft) */
OFS_FN static int voice_room(track_t *t, int soft)
{
    track_t *vp = 0;
    uint32_t k;
    if (!voice_full(t))
        return 1;
    k = voice_victim(t, soft, &vp);
    if (k == NVOICE)
        return !soft;                                   /* hard: over the budget (cannot happen: each of the
                                                         * NPART < NVOICE parts protects one voice at most) */
    OFS_FAR(voice_kill)(&vp->v[k]);
    return 1;
}

OFS_FN static voice_t *voice_reuse(track_t *t, voice_t *v)
{
    if (v->stage == 4u)
        voice_room(t, 0);                               /* its budget was taken before this block */
    return v;
}

/* POLY allocation (within the engine's voice cap). DRUM: reuse its lane; other engines: the same note.
 * Else a free voice: ROTATE takes
 * the next one round-robin (release tails ring out), REUSE (or any GLIDE) takes
 * the free voice whose last pitch is closest, so poly portamento moves each
 * voice the shortest way. Steal: the oldest released voice, else the oldest
 * held one, never the lowest held note (the bass). A free voice needs room in the
 * shared budget: when the voice to give up is one of this part's, it is restarted
 * in place instead. */
OFS_FN static voice_t *voice_alloc(track_t *t, uint32_t note)
{
    uint32_t i, np = trk_nvoice(t), best = np, low = np, nfree = 0;
    int32_t bd = 0x7FFFFFFF;
    if (t->engine == ENGI_DRUM) {
        voice_t *v = OFS_FAR(drum_reuse)(t, note);   /* (Overfall FM: the drum engine in RAM) */
        if (v)
            return voice_reuse(t, v);
    }
    for (i = 0; i < np; i++) {
        if (t->v[i].active && t->v[i].note == note)
            return voice_reuse(t, &t->v[i]);
        nfree += !t->v[i].active;
    }
    if (nfree && voice_full(t)) {
        track_t *vp = 0;
        uint32_t k = voice_victim(t, 0, &vp);
        if (k < np && vp == t)
            return &t->v[k];                            /* our own: restart it in place (no click) */
        if (k < NVOICE)
            OFS_FAR(voice_kill)(&vp->v[k]);
    }
    if (t->p[P_ALLOC] || t->p[P_GLIDE]) {
        for (i = 0; i < np; i++) {
            int32_t d = t->v[i].pitch_cur - (int32_t)note * 16;
            if (t->v[i].active)
                continue;
            d = d < 0 ? -d : d;
            if (!t->v[i].pitch_cur)
                d = 0x7FFFFFF0;                          /* never played: last choice */
            if (d < bd) {
                bd = d;
                best = i;
            }
        }
    } else {
        for (i = 0; i < np && best == np; i++) {
            uint32_t k = (t->rr + i) % np;
            if (!t->v[k].active)
                best = k;
        }
        t->rr = (uint8_t)((best == np ? t->rr : best) + 1u) % np;
    }
    if (best < np)
        return &t->v[best];
    for (i = 0; i < np; i++)                             /* the lowest held note is protected */
        if (t->v[i].gate && (low == np || t->v[i].note < t->v[low].note))
            low = i;
    for (i = 0; i < np; i++)                             /* oldest released (not one fading out for another part) */
        if (!t->v[i].gate && t->v[i].stage != 4u && (best == np || t->v[i].age < t->v[best].age))
            best = i;
    if (best == np)
        for (i = 0; i < np; i++)                         /* oldest held, not the bass */
            if (i != low && (best == np || t->v[i].age < t->v[best].age))
                best = i;
    return voice_reuse(t, &t->v[best == np ? 0 : best]);
}

/* glide: RATE = a fixed speed, TIME = the same time for any interval */
OFS_FN static void glide_set(track_t *t, voice_t *v, int glide)
{
    if (!glide || !v->pitch_cur) {
        v->pitch_cur = v->pitch16;
        v->gstep = 0;
        return;
    }
    if (t->p[P_GLMODE]) {
        int32_t d = v->pitch16 - v->pitch_cur, ticks = 1 + t->p[P_GLIDE] * t->p[P_GLIDE] / 8;
        d = d < 0 ? -d : d;
        v->gstep = d / ticks > 0 ? d / ticks : 1;
    } else {
        v->gstep = 0;
    }
}

OFS_FN static void voice_start(track_t *t, voice_t *v, uint32_t note, uint32_t vel, int glide)
{
    const engine_t *e = ENGINES[t->engine];
    int sounding = v->active && v->stage != 0;
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2];
    int32_t s0 = v->s[0], s1 = v->s[1], s4 = v->s[4], s5 = v->s[5], s6 = v->s[6], s7 = v->s[7];
    uint32_t keep = e->keep;
    v->note = (uint8_t)note;
    v->vel = (uint8_t)vel;
    v->gate = 1;
    v->active = 1;
    v->stage = 1;
    v->age = ++vage;
    v->pitch16 = (int32_t)note * 16;
    v->mvel = t->m_vel;                                 /* mod.c: the note's VEL and RAND */
    v->mrnd = t->m_rnd;
    t->m_vi = (uint8_t)(v - t->v);
    glide_set(t, v, glide);
    if (!sounding) {
        v->env = 0;
        v->env_out = 0;
        v->side = t->sp_alt;                            /* SPREAD: left, right, left .. (UNISON: mono_play); a */
        t->sp_alt ^= 1u;                                /* sounding voice keeps its side (no jump) */
    }                                                   /* sounding: the attack starts from the current level */
    e->note_on(t, v);
    if (sounding && !e->sampled) {                     /* retrigger / steal: keep phases and filter */
        v->ph[0] = ph0;                                 /* states (resetting them clicks) */
        v->ph[1] = ph1;
        v->ph[2] = ph2;
        if (keep & 0x01u)                               /* engine_t.keep: the slots the engines use */
            v->s[0] = s0;
        if (keep & 0x02u)
            v->s[1] = s1;
        if (keep & 0x10u)
            v->s[4] = s4;
        if (keep & 0x20u)
            v->s[5] = s5;
        if (keep & 0x40u)
            v->s[6] = s6;
        if (keep & 0x80u)
            v->s[7] = s7;
    }
}

/* MONO / LEGATO / UNISON: one note on one voice (eight for UNISON, or the
 * engine's voice cap, spread by DETUNE over the same width) */
OFS_FN static void mono_play(track_t *t, uint32_t note, uint32_t vel, int retrig, int glide)
{
    uint32_t mode = (uint32_t)t->p[P_VOICE], nv = mode == V_UNISON ? trk_nvoice(t) : 1u, i;
    for (i = 0; i < nv; i++) {
        voice_t *v = &t->v[i];
        int32_t k = 2 * (int32_t)i - (int32_t)(nv - 1u);   /* -7 .. 7 */
        if (nv > 1u && nv < NVOICE)
            k = k * (NVOICE - 1) / (int32_t)(nv - 1u);      /* fewer voices: the outer ones as wide */
        v->fine = nv > 1u ? k * t->p[P_DETUNE] * 56 / 889 : 0;   /* up to ~±40 cents */
        if (retrig || !v->active || !v->gate) {
            if ((!v->active || v->stage == 4u) && !voice_room(t, i > 0))
                continue;                                   /* no room for this extra UNISON voice */
            /* level: about the same sum for 8 or 4 voices at random phases */
            voice_start(t, v, note, nv >= NVOICE ? vel * 36u / 100u : nv > 1u ? vel / 2u : vel, glide);
            v->side = (uint8_t)(i & 1u);                    /* SPREAD: the detuned voices alternate */
            if (nv > 1u && i && !ENGINES[t->engine]->sampled) {   /* random start phases: */
                static uint32_t seed = 0x1234567u;          /* in phase they stack, evenly spread they cancel */
                seed = seed * 1664525u + 1013904223u;
                v->ph[0] += seed;
            }
        } else {                                            /* legato: new pitch, same envelope */
            v->note = (uint8_t)note;
            v->pitch16 = (int32_t)note * 16;
            v->mvel = t->m_vel;
            v->mrnd = t->m_rnd;
            if (vel > v->vel && nv == 1u)
                v->vel = (uint8_t)vel;
            glide_set(t, v, glide);
        }
    }
    t->mono_note = (uint8_t)note;
}

/* the note the mono stack asks for (PRIO: LAST / LOW / HIGH), 0 = none */
OFS_FN static uint32_t mono_pick(const track_t *t)
{
    uint32_t i, n;
    if (!t->nmono)
        return 0;
    n = t->mono_stack[t->nmono - 1u];
    for (i = 0; i < t->nmono; i++) {
        if (t->p[P_PRIO] == 1 && t->mono_stack[i] < n)
            n = t->mono_stack[i];
        if (t->p[P_PRIO] == 2 && t->mono_stack[i] > n)
            n = t->mono_stack[i];
    }
    return n;
}

OFS_FN static void mono_remove(track_t *t, uint32_t note)
{
    uint32_t j, k = 0;
    for (j = 0; j < t->nmono; j++)
        if (t->mono_stack[j] != note)
            t->mono_stack[k++] = t->mono_stack[j];
    t->nmono = (uint8_t)k;
}

/* (Overfall FM, CPU) a note's way to its voice from RAM (OFS_FN): on the bar line every track starts one, this code
 * cold in the flash each time (DIAG: WORST at TICK 0, its SEQ some 20 % of a half). The flash's callers through
 * trk_note_on / trk_note_off below */
OFS_FN static void trk_note_on_r(track_t *t, uint32_t note, uint32_t vel)
{
    uint32_t any = 0, i, mode = trk_vmode(t);
    if (t->p[P_MUTE] || mute_quiet[(uint32_t)(t - trk) % NTRK])
        return;
    if (t->xf_on || t->eng_req != t->engine) {          /* engine switch under way: after the fade */
        for (i = 0; i < t->xp_n && t->xp_note[i] != note; i++)
            ;
        if (i == t->xp_n && t->xp_n < 4u)
            t->xp_n++;
        i = i < t->xp_n ? i : t->xp_n - 1u;             /* (full: the last one is replaced) */
        t->xp_note[i] = (uint8_t)note;
        t->xp_vel[i] = (uint8_t)vel;
        return;
    }
    vel = mod_note(t, note, vel);                       /* the matrix's VEL / KEY / RAND (1.5.6: VEL as a destination) */
    for (i = 0; i < NVOICE; i++)
        any |= t->v[i].gate;
    if (!any) {                                        /* fresh phrase: LFO retrigger (TRIG NOTE) and fade */
        if (!t->p[P_LTRIG])
            t->lfo_ph = (uint32_t)t->p[P_LPHASE] << 25;
        t->lfo_fade = 0;
    }
    if (mode == V_POLY) {
        voice_t *v = voice_alloc(t, note);
        t->nmono = 0;                                   /* no stale mono stack after a mode change */
        t->mono_note = 0;
        v->fine = 0;
        voice_start(t, v, note, vel, t->p[P_GLIDE] != 0 && !ENGINES[t->engine]->oneshot);
        return;
    }
    {
        uint32_t sounding = t->mono_note && t->v[0].active && t->v[0].gate, want;
        mono_remove(t, note);
        if (t->nmono >= 8u)
            mono_remove(t, t->mono_stack[0]);
        t->mono_stack[t->nmono++] = (uint8_t)note;
        want = mono_pick(t);
        if (sounding && want == t->mono_note)
            return;                                     /* LOW / HIGH priority: this key does not win */
        if (mode == V_MONO)                             /* MONO: always retrigger, glide when GLIDE is set */
            mono_play(t, want, vel, 1, t->p[P_GLIDE] != 0 || t->slide_glide);
        else                                            /* LEGATO / UNISON: glide only between held notes */
            mono_play(t, want, vel, !sounding, sounding && (t->p[P_GLIDE] != 0 || t->slide_glide));
    }
}

OFS_FN static void trk_note_off_r(track_t *t, uint32_t note)
{
    uint32_t i, k = 0, mode = trk_vmode(t);
    for (i = 0; i < t->xp_n; i++)                       /* not sounding yet (engine switch): forget it */
        if (t->xp_note[i] != note) {
            t->xp_note[k] = t->xp_note[i];
            t->xp_vel[k++] = t->xp_vel[i];
        }
    t->xp_n = (uint8_t)k;
    mono_remove(t, note);                              /* a mode change must not retain a released key */
    if (mode != V_POLY) {
        uint32_t nv = mode == V_UNISON ? trk_nvoice(t) : 1u;
        if (t->mono_note == note) {
            uint32_t next = mono_pick(t);
            if (next) {                                 /* fall back to a held note, legato */
                mono_play(t, next, t->v[0].vel, 0, t->p[P_GLIDE] != 0);
            } else {
                for (i = 0; i < nv; i++)
                    if (t->v[i].gate) {
                        t->v[i].gate = 0;
                        t->v[i].stage = 3;
                    }
                t->mono_note = 0;
            }
        }
    }
    for (i = 0; i < NVOICE; i++)                        /* a fallback above already has its new pitch */
        if (t->v[i].note == note && t->v[i].gate) {
            t->v[i].gate = 0;
            t->v[i].stage = 3;
        }
}
static void trk_note_on(track_t *t, uint32_t note, uint32_t vel) { OFS_FAR(trk_note_on_r)(t, note, vel); }
static void trk_note_off(track_t *t, uint32_t note) { OFS_FAR(trk_note_off_r)(t, note); }

static void trk_all_off(track_t *t)
{
    uint32_t i;
    for (i = 0; i < NVOICE; i++) {
        t->v[i].gate = 0;
        t->v[i].stage = t->v[i].active ? 3 : 0;
    }
    t->nmono = 0;
    t->mono_note = 0;
    t->xp_n = 0;
}

/* engine switch, at each block start (events_block), before any note of the block. The UI writes
 * eng_req and the new engine's P_E0..P_E7 together (IRQ off). The part's sounding voices (released by
 * the preset change) then fade out over XF_BLOCKS blocks on the old engine, rendered with its own
 * parameters (pe_old: an engine never reads another engine's values, which index its tables); only
 * then the engine switches and the notes that came during the fade start on it. A part with nothing
 * sounding switches at once. */
#define XF_BLOCKS 4u                                    /* 4 x 32 samples: 2.9 ms */
static void engine_block(track_t *t)
{
    uint32_t i, any = 0;
    if (t->xf_on || t->eng_req != t->engine) {
        if (!t->xf_on) {
            for (i = 0; i < NVOICE; i++)
                any |= t->v[i].active;
            if (any) {
                t->xf_on = 1;
                t->xf = XF_BLOCKS;
                return;
            }
        } else if (t->xf) {
            return;                                     /* still fading (track_render counts down) */
        }
        for (i = 0; i < NVOICE; i++) {                  /* faded to 0: gone */
            voice_t *v = &t->v[i];
            v->active = v->gate = 0;
            v->stage = 0;
            v->env = v->env_out = 0;
        }
        t->engine = eng_idx(t->eng_req);
        eng_mem_claim(t);                               /* its state region, before the waiting notes */
        t->xf_on = 0;
        t->nmono = 0;
        t->mono_note = 0;
        {
            uint32_t n = t->xp_n;
            t->xp_n = 0;
            for (i = 0; i < n; i++)
                trk_note_on(t, t->xp_note[i], t->xp_vel[i]);
        }
    }
    eng_mem_claim(t);                                   /* (an engine set directly: power-on, a test) */
    if (t->engine != ENGI_FM6)                          /* the audio-owned effective patch expires outside FM6 */
        fm6_eff_drop(t);
    for (i = 0; i < 8u; i++)                            /* the engine's own values, for a later fade */
        t->pe_old[i] = t->p[P_E0 + i];
}

/* ENV SYNC (1.5, #175; P_ESYNC, params.c ESYNC_NAMES): ATK DEC REL as note values of the tempo (BPM, or the external
 * clock's measured tempo: fx.c beat_samples, as LFO 2 SYNC). The part's three steps (t->esync_k), made once a block
 * before its voices (track_render), as gen_tables.py makes ENV_LIN / ENV_EXP for a time in ms:
 * the attack's linear step 2^24 CTL / T (rounded), the decay's and release's 1 - e^-x (x = 4.6 CTL / T: ~99 % of the way
 * after T), here as x - x^2/2 + x^3/6 - x^4/24 (x <= 0.33 at the shortest, 1/64T at 240 BPM: under 0.04 % off). The
 * coefficient is Q16 as ENV_EXP's: past ~2 s it is a few units, the time within half of one (4BAR at 90 BPM: 2.5 %).
 * Value 0 (and a time below a block) takes the tables' 0, as with SYNC OFF. OFF: the tables' values, as before (looked
 * up once a block here instead of once a voice in env_tick: the same numbers) */
static uint32_t beat_samples(void);                /* (fx.c) */
_Static_assert(CTL == 32, "esync_one: 4.6 CTL in Q16 is 9646899");
#if FELUCCA_CPU2
#define T_ESYNC(t) ((t)->esync_k)                       /* the part's own (two cores render parts at once) */
#else
static uint32_t esync_k[3];      /* ATK's step, DEC's and REL's coefficient (Q16): the part's, this block (env_tick) */
#define T_ESYNC(t) esync_k                              /* (one core: one for the part rendering, as up to 1.6) */
#endif
OFS_FN static uint32_t esync_one(uint32_t quarter, int32_t v, uint32_t i)
{
    uint32_t u = ESYNC_UNITS[esync_idx(v)], T = quarter * u / 96u, x, x2, x3, x4;   /* T: samples */
    if (T < CTL)
        return i ? ENV_EXP[0] : ENV_LIN[0];
    if (!i)
        return ((1u << 24) * CTL + T / 2u) / T;
    x = (9646899u + T / 2u) / T;                        /* 4.6 CTL (CTL 32), Q16, rounded */
    if (x > 49152u)                                     /* (below ~200 samples: 0.75, the series 0.3 % low) */
        x = 49152u;
    x2 = x * x >> 16;
    x3 = x2 * x >> 16;
    x4 = x3 * x >> 16;
    x = x - x2 / 2u + x3 / 6u - x4 / 24u;
    return x < 1u ? 1u : x > 65535u ? 65535u : x;
}
OFS_FN static __attribute__((noinline)) void esync_coef(track_t *t)   /* (not inlined: its divides stay out of the
                                                                    * audio ISR's loop over the voices) */
{
    const int16_t *p = t->p;
    if (p[P_ESYNC]) {
        uint32_t q = OFS_FAR(beat_samples)();      /* (in the flash) */
        T_ESYNC(t)[0] = esync_one(q, p[P_ATK], 0);
        T_ESYNC(t)[1] = esync_one(q, p[P_DEC], 1);
        T_ESYNC(t)[2] = esync_one(q, p[P_REL], 2);
    } else {                                            /* OFF: the tables, as always */
        T_ESYNC(t)[0] = ENV_LIN[p[P_ATK] & 127];
        T_ESYNC(t)[1] = ENV_EXP[p[P_DEC] & 127];
        T_ESYNC(t)[2] = ENV_EXP[p[P_REL] & 127];
    }
}

/* one control tick (CTL samples) of the amplitude envelope; returns Q15 */
/* (Overfall FM) LIFEGUARD's step 0, not heard: a release tail ends at its real level (envelope, velocity, the
 * track's LEVEL) under -66 dB, the load model under 50 %; -60 to 65 %, -54 to 80 %, -48 above (6 dB a step: a
 * shift). A busy groove hides more; no dot, no counter */
static inline __attribute__((always_inline)) int tail_quiet(const track_t *t, const voice_t *v)
{
    uint32_t l = lm_now, e = ((uint32_t)v->env >> 8) * v->vel >> 7;   /* Q16, velocity in */
    e = e * LEVEL_Q12[t->p[P_LEVEL] & 127] >> 12;                    /* (under 2^31: 65,536 x 127 / 128 x 9,716) */
    return e < (32u << (l >= 500u) << (l >= 650u) << (l >= 800u));   /* Q16: 32 = -66 dB */
}
OFS_FN static int32_t env_tick(track_t *t, voice_t *v)
{
    const int16_t *p = t->p;
    int32_t sus = (int32_t)p[P_SUS] << 17;              /* Q24 */
    switch (v->stage) {
    case 1:
        v->env += (int32_t)T_ESYNC(t)[0];                  /* ATK's step (esync_coef: the table's, or ENV SYNC's) */
        if (v->env >= (1 << 24)) {
            v->env = 1 << 24;
            v->stage = 2;
        }
        break;
    case 2:
        v->env += mulq16(sus - v->env, T_ESYNC(t)[1]);
        break;
    case 3:
        v->env -= mulq16(v->env, T_ESYNC(t)[2]);
        if (v->env < (1 << 12) || tail_quiet(t, v)) {
            v->env = 0;
            v->stage = 0;
            v->active = 0;
        }
        break;
    case 4:                                             /* given up (another part, the load, SHED): out over ~14 ms
                                                         * (-2.5 dB a block; one block's drop clicked on a loud voice);
                                                         * (Overfall FM) the audio loaded: over ~6 ms (-6 dB a block, as
                                                         * a side voice's): the voice given up and the one for it
                                                         * otherwise both sound, and cost, for 14 ms */
        v->env -= voice_load_q8 >= VOICE_LOAD_CAP ? v->env >> 1 : v->env >> 2;
        if (v->env < (1 << 16)) {
            v->env = 0;
            v->stage = 0;
            v->active = 0;
        }
        break;
    default:
        v->env = 0;
        break;
    }
    return v->env >> 9;
}

/* SPREAD (#148, fx.c mix_spread): while T_SPREAD(t) (mix_part sets it for the part it renders), track_render renders
 * the voices of side 0 into the part's spread_buf and the others into out, then adds spread_buf to out: out is every
 * voice, as always (the engines add into either the same way), spread_buf the left ones. A cost per block, none per
 * voice. A buffer per part (the two cores render parts at once, fx.c mix_block) */
#if FELUCCA_CPU2
#define T_SPREAD(t) ((t)->spread_on)
static int32_t spread_buf[NTRK][CTL];
#define SPREAD_BUF(t) spread_buf[C1_PI(t)]
#define SPREAD_CLEAR(t) spread_clear(SPREAD_BUF(t))
#define SPREAD_SUM(out, t) spread_sum(out, SPREAD_BUF(t))
OFS_FN static __attribute__((noinline)) void spread_clear(int32_t *sb)
{
    uint32_t i;
    for (i = 0; i < CTL; i++)
        sb[i] = 0;
}
OFS_FN static __attribute__((noinline)) void spread_sum(int32_t *out, const int32_t *sb)
{
    uint32_t i;
    for (i = 0; i < CTL; i++)
        out[i] += sb[i];
}
#else                                                   /* one core: one flag and one buffer, as up to 1.6 */
static uint8_t spread_on;
#define T_SPREAD(t) spread_on
static int32_t spread_buf[CTL];
#define SPREAD_BUF(t) spread_buf
#define SPREAD_CLEAR(t) spread_clear()
#define SPREAD_SUM(out, t) spread_sum(out)
OFS_FN static __attribute__((noinline)) void spread_clear(void)
{
    uint32_t i;
    for (i = 0; i < CTL; i++)
        spread_buf[i] = 0;
}
OFS_FN static __attribute__((noinline)) void spread_sum(int32_t *out)
{
    uint32_t i;
    for (i = 0; i < CTL; i++)
        out[i] += spread_buf[i];
}
#endif

/* render one block of a part into out (cleared here); returns the voices rendered */
/* Channel bend is live performance state, outside projects/presets. Q8 semitones. */
static int32_t midi_bend_q8[NTRK], midi_bend_target[NTRK];
OFS_FN static uint32_t track_render(track_t *t, int32_t *out, uint32_t n)
{
    const engine_t *e = ENGINES[t->engine];
    const int16_t *p = t->p;
    uint32_t i;
    int32_t lfo = mulq15(t->lfo_val, t->lfo_fade);
    /* TUNE in cents: whole 1/16 semitones in the pitch, the rest as a fine factor (no dead zone) */
    int32_t tune = song.g[G_TUNE] >= 0 ? song.g[G_TUNE] * 16 / 100 : -((-song.g[G_TUNE] * 16 + 99) / 100);
    int32_t tune_fine = (song.g[G_TUNE] * 16 - tune * 100) * 2367 / 16000;   /* rest, in 1/4096 (1 ct = 2.367) */
    int32_t bend, bend16, bend_fine;
    uint32_t ti = (uint32_t)(t - trk);
    if (ENGINES[eng_idx(t->eng_req)] == &ENG_DRUM) {
        midi_bend_q8[ti] = midi_bend_target[ti] = 0;
    } else {
        int32_t d = midi_bend_target[ti] - midi_bend_q8[ti];
        /* ~6 ms smoothing, with an exact landing (no permanent small offset). */
        midi_bend_q8[ti] += d > 0 ? (d < 4 ? d : (d + 3) / 4) : (d > -4 ? d : (d - 3) / 4);
    }
    bend = midi_bend_q8[ti];
    bend16 = bend >= 0 ? bend / 16 : -((-bend + 15) / 16);
    bend_fine = (bend - bend16 * 16) * 2367 / 2560;
    uint32_t nr = 0, fade = t->xf_on && t->xf;
    int16_t pe_new[8];
    for (i = 0; i < n; i++)
        out[i] = 0;
    if (MOD(t).on && MOD(t).ldep < 32767)                     /* the matrix's DEPTH (mod.c) */
        lfo = mulq15(lfo, MOD(t).ldep);
    if (T_SPREAD(t))
        SPREAD_CLEAR(t);
    if (fade)                                           /* engine switch: the old engine, its own values */
        for (i = 0; i < 8u; i++) {
            pe_new[i] = t->p[P_E0 + i];
            t->p[P_E0 + i] = t->pe_old[i];
        }
#if FELUCCA_CPU2
    track_lfo_adv(t);                                   /* (the rest of its block after the parts: fx.c mix_block) */
#else
    track_lfo_tick(t);
#endif
    esync_coef(t);                                      /* this block's envelope steps for env_tick (ENV SYNC) */
    if (e->block)                                       /* the engine's per-part work (WHEEL: bars, rotor) */
        e->block(t);
    for (i = 0; i < NVOICE; i++) {
        voice_t *v = &t->v[i];
        vmod_t m;
        int32_t env, pitch;
        if (!v->active)
            continue;
        {
            env = env_tick(t, v);
            if (e->ownenv && v->active && v->stage != 4u) {   /* the engine's envelopes (FM6): they end the voice
                                                         * (given up, stage 4: env_tick's fade is the gain) */
                if (e->done(t, v)) {
                    v->active = v->gate = 0;
                    v->stage = 0;
                    v->env = v->env_out = 0;
                    continue;
                }
                v->env = 1 << 24;                       /* (the ADSR's release never ends it) */
                env = 32767;
            }
            if (e->amp)                                 /* the engine's own amplitude curve */
                env = e->amp(t, v, env);
            m.envq15 = e->ownenv ? 0 : env;
            m.amp1 = e->ownenv ? env : mulq15(env, v->vel * 258);
            if (p[P_LD_AMP])
                m.amp1 = mulq15(m.amp1, 32767 - mulq15(p[P_LPOL] ? lfo : (lfo + 32768) >> 1, p[P_LD_AMP] * 258));
            if (fade)                                   /* linear to 0 over the fade */
                m.amp1 = m.amp1 * (int32_t)(t->xf - 1u) / (int32_t)XF_BLOCKS;
            m.amp0 = v->env_out;
            v->env_out = m.amp1;
        }
        if (v->pitch_cur != v->pitch16) {               /* glide */
            int32_t d = v->pitch16 - v->pitch_cur;
            int32_t st = v->gstep ? v->gstep : (int32_t)(ENV_LIN[(p[P_GLIDE] ? p[P_GLIDE] : 40) & 127] >> 14);   /* slide: ~45 ms */
            if (st < 1)
                st = 1;
            v->pitch_cur += d > 0 ? (d < st ? d : st) : (-d < st ? d : -st);
        }
        if (!env && !m.amp0 && v->stage == 2 && !e->sampled)
            continue;                                   /* held at a silent sustain (SUS 0): nothing to render */
        pitch = v->pitch_cur + tune + bend16 + ((lfo * p[P_LD_PIT] * 3) >> 15) + ((m.envq15 * p[P_ED_PIT] * 3) >> 15);
        m.pitch16 = clamp(pitch, 0, 2047);
        m.inc = pitch_inc(m.pitch16);
        m.fine = v->fine + tune_fine + bend_fine;
        if (v->fine + tune_fine + bend_fine)             /* residual below 1/16 semitone */
            m.inc += (uint32_t)((int32_t)(m.inc >> 12) * (v->fine + tune_fine + bend_fine));
        m.cutoff = ((lfo * p[P_LD_FLT]) >> 7) + ((m.envq15 * p[P_ED_FLT]) >> 7);
        if (v->vel > 110)                               /* accent opens the filter with the env */
            m.cutoff += (m.envq15 * 24) >> 7;
        m.shape = (64 << 8) + ((lfo * p[P_LD_SHP]) >> 7) + ((m.envq15 * p[P_ED_SHP]) >> 7);
        if (MOD(t).on)                                  /* the modulation matrix (mod.c) */
            mod_voice(t, v, &m, v->fine + tune_fine + bend_fine);
        e->render(t, v, T_SPREAD(t) > v->side ? SPREAD_BUF(t) : out, n, &m);   /* (SPREAD: the left ones) */
        nr++;
    }
    if (T_SPREAD(t))
        SPREAD_SUM(out, t);                /* out: every voice; spread_buf: the left ones */
    if (e->post)                                        /* the engine's own effect over the part (ADPCM: its echo) */
        nr += e->post(t, out, n);
    if (fade) {
        for (i = 0; i < 8u; i++)
            t->p[P_E0 + i] = pe_new[i];
        t->xf--;
    }
    return nr;
}
#ifdef OFS_RAMCODE
#undef clamp
#undef mulq15
#undef mulq16
#undef pitch_inc
#undef osc_sine
#undef osc_tri
#endif
