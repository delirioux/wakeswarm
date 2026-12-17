/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Engine table (order = PRESETS browsing order and the engine numbers of the editor protocol), the
 * factory patterns (SAVE > PHRASES) and the parts' sounds at power-on. */
#include "../engines/src/dsp.c"   /* Felucca-Engines (MIT): the shared DSP blocks */

/* The parts' engine memory (1.5): a part plays one engine at a time, so the engines with large per-part state
 * (engine_t.mem: PHYS's slots, GRAIN's grains and index, DRUM's lanes, FM6's notes, SLICE's reverse windows)
 * keep it in one region per part instead of an array each. The region holds the state of the engine that
 * last claimed it (eng_mem_owner); a switch to another such engine zeroes its engine_t.mem bytes, which is
 * the state each had at power-on, so a switch sounds as it did with the arrays (tests/union_test.c). State
 * that runs on across notes and switches stays outside (WHEEL's wheels, GRAIN's random numbers).
 * Sized by the largest, ADPCM when it is built (else PHYS, 3 x SYMP's slot); an engine that needs more than ENG_MEM_PART grows it for
 * every part (x NPART of the pool). Zero-initialised pool section: main.c fm1_cstart clears it. */
#define ENG_MEM_PART 12888u
static union {
    uint64_t align;
    uint8_t b[ENG_MEM_PART];
} eng_mem[NPART] __attribute__((section(".pool")));
static uint8_t eng_mem_owner[NPART];       /* engine index + 1 whose state is in the region, 0 = none (zeros) */
#define ENG_MEM(p) ((void *)eng_mem[p].b)  /* part p's region (p < NPART) */
#define ENG_MEM_FITS(name, size) _Static_assert((size) <= ENG_MEM_PART, name " state over ENG_MEM_PART")

#include "../engines/src/eng_analog.c"   /* Felucca-Engines (MIT): ANALOG LOFI TRIO WHEEL NOISE */
#include "../engines/src/eng_phase.c"   /* Felucca-Engines (MIT): PHASE */
#include "../engines/src/eng_lofi.c"
#include "eng_sample.c"
#include "eng_formant.c"
#include "../engines/src/eng_trio.c"
#include "../engines/src/eng_wheel.c"
#include "eng_grain.c"
#include "eng_phys.c"           /* PHYS: DaisySP physical models (phys_dsp.c, MIT) */
/* (Overfall FM) OFS_FN: a function run from internal RAM on the FM-1 (.ram_text.ofs, copied there at boot), not from
 * the flash through the cache: the drum engine (eng_drum.c, drum_voice.c, sa_ofdrum.c) and the Overfall engine
 * (sa_ofsynth.c), the heaviest audio code. A section attribute, as RAMFN (the JieLi clang ignores #pragma clang
 * section). They call nothing in the flash (out of a direct call's reach): calls in go through the engine tables or
 * OFS_FAR */
#if defined(OFS_RAMCODE) && OFS_RAMCODE
#define OFS_FN __attribute__((section(".ram_text.ofs")))
#else
#define OFS_FN
#endif
#include "ram_dsp.h"                                 /* (dsp.c's helpers, always inlined, in RAM) */
#if defined(OFS_RAMCODE) && OFS_RAMCODE              /* (the drum engine: those, not dsp.c's) */
#define clamp r_clamp
#define mulq15 r_mulq15
#define mulq16 r_mulq16
#define sine_i r_sine_i
#define softclip r_softclip
#define noise32 r_noise32
#define tsvf_coef_k r_tsvf_coef_k
#define amp_at r_amp_at
#define voice_amp r_voice_amp
#define soft_knee r_soft_knee
#define pitch_inc r_pitch_inc
#endif
#include "eng_drum.c"           /* DRUM: the 8-lane kit (drum_voice.c) */
#if defined(OFS_RAMCODE) && OFS_RAMCODE
#undef clamp
#undef mulq15
#undef mulq16
#undef sine_i
#undef softclip
#undef noise32
#undef tsvf_coef_k
#undef amp_at
#undef voice_amp
#undef soft_knee
#undef pitch_inc
#endif
#include "../engines/src/eng_noise.c"
#include "eng_fm6.c"            /* FM6: 6-operator FM, msfa ported (fm6_core.c, Apache-2.0) */
#include "fm4_convert.c"        /* DIGITAL's tables, and its sounds -> FM6 */
/* (Overfall FM) the audio's load as measured (audio.c, each half: up at once, down slowly), 1/256: above VOICE_LOAD_CAP
 * a new note takes a voice over instead of adding one (voice.c voice_full, sa_ofsynth.c ARP and SFX). The voice count alone
 * cannot see how heavy a voice is (Overfall's synths in float); this sees the time. SHED (85 %) stays the last resort */
static volatile uint16_t voice_load_q8;
static volatile uint8_t mute_quiet[NTRK];          /* (Overfall FM) a track muted by its black key, faded out: no
                                                   * new notes, its voices stopped (fx.c mix_part_i, voice.c) */
static volatile uint16_t lm_now;                   /* (Overfall FM) the load model's load now, tenths of a % (voice.c's
                                                   * lm_load, each half: audio.c) */
static int32_t lm_inc;                            /* (Overfall FM, CPU) the voices started (+) and faded (-) since
                                                   * lm_now: their cost, so a note asks the model in a few steps, not
                                                   * a split worked out again (voice.c lm_quick) */
static uint32_t lm_tails, lm_cuts;                /* (Overfall FM) LIFEGUARD's: tails out on a bar line (voice.c),
                                                   * voices cut by a half's deadline (audio.c); held: lm_held */
static uint8_t lm_bar;                            /* (Overfall FM, CPU) this half has a bar line: the model's cap
                                                   * lower by its own work (voice.c) */
static uint16_t lm_mc[6], lm_vc[6];               /* (each part's cost of one voice more as of lm_now, part and all;
                                                   * of one voice of it) */
static volatile uint8_t lm_over;                   /* over its cap now: ARP's and SFX's voices take one over */
static volatile uint32_t lm_held;                  /* notes the model held to the voices there were */
static volatile uint8_t sa_bench;                  /* (Overfall FM) DIAG's BENCH running: no gate, no SHED, the output silent
                                                   * (sa_fw.c), each half's time summed (audio.c) */
#define VOICE_LOAD_CAP 179u                       /* 70 % */
#define OFS_BUSY() (voice_load_q8 >= VOICE_LOAD_CAP)
#define OFS_LM_OVER() (lm_over && !sa_bench)    /* (Overfall FM) the load model over its cap (voice.c) */
/* (Overfall FM) a call from the flash into the Overfall engine (in RAM on the FM-1, sa_ofsynth.c): through a pointer
 * the compiler cannot fold back (as fm1_flash.h FL_FAR); never inlined into the flash */
static inline __attribute__((always_inline)) void *ofs_far_p(void *p) { void *volatile q = p; return q; }
#define OFS_FAR(fn) ((__typeof__(&fn))ofs_far_p((void *)&fn))
#include "sa_ofsynth.c"          /* (Overfall FM) OVERFALL: Overfall's own synths, the last engine */

/* the editor protocol, user presets and projects store these indices: append, never reorder */
#if FELUCCA_SARDINE
/* (Overfall FM) Felucca's synth engines retired: Overfall's (OVERFALL, from RAM) and the drums (DRUM, from RAM) play
 * every sound; the numbers stay (the stores hold them), the others a silent stub (no sound has them) */
#define ENG_SA_GONE(e) (&ENG_FM4_GONE)
#else
#define ENG_SA_GONE(e) (&(e))
#endif
static const engine_t *const ENGINES[NENGINES] = {
    ENG_SA_GONE(ENG_ANALOG),     /* 0 */
    &ENG_FM4_GONE,               /* 1: reserved (DIGITAL, retired: its sounds convert to FM6, fm4_convert.c) */
    ENG_SA_GONE(ENG_PHASE),                  /* 2 */
    ENG_SA_GONE(ENG_LOFI),                   /* 3 */
    ENG_SA_GONE(ENG_SAMPLE),                 /* 4 */
    ENG_SA_GONE(ENG_FORMANT),                /* 5 VOICE (eng_formant.c: "voice" is a sounding note in voice.c) */
    ENG_SA_GONE(ENG_TRIO),                   /* 6 */
    ENG_SA_GONE(ENG_WHEEL),                  /* 7 */
    ENG_SA_GONE(ENG_GRAIN),                  /* 8 */
    ENG_SA_GONE(ENG_PHYS),                   /* 9 (ENGI_PHYS) */
    &ENG_DRUM,                   /* 10 (ENGI_DRUM) */
    ENG_SA_GONE(ENG_NOISE),                  /* 11 */
    ENG_SA_GONE(ENG_FM6),                    /* 12 (ENGI_FM6) */
    &ENG_OVERFALL,               /* (Overfall FM: ENGI_OVERFALL, the last) */
};

/* a track's engine number as an index (the audio paths: a compare, cheaper than % NENGINES; a bad number: 0) */
static inline __attribute__((always_inline)) uint32_t eng_idx(uint32_t e) { return e < NENGINES ? e : 0u; }

/* part t's engine memory goes to its engine (t->engine; voice.c engine_block, once a block: on a switch, after
 * the old engine's fade, before any note on the new one): zeroed (its engine_t.mem bytes) when another
 * engine's state is in it. An engine without memory leaves it as it is: a switch back finds its state. */
static void eng_mem_claim(const track_t *t)
{
    uint32_t p = (uint32_t)(t - trk), e, k, n;
    uint32_t *w;
    if (p >= NPART)
        return;
    e = eng_idx(t->engine);
    n = ENGINES[e]->mem;
    if (!n || eng_mem_owner[p] == e + 1u)
        return;
    w = (uint32_t *)ENG_MEM(p);
    for (k = 0; k < (n + 3u) / 4u; k++)
        w[k] = 0;
    eng_mem_owner[p] = (uint8_t)(e + 1u);
}

/* the order the engines are shown in (PRESETS browsing and its ENG knob, the EDIT layer's keys, the editor's list):
 * engine indices, never DIGITAL's reserved 1 (with FELUCCA_FM4 it follows FM6). The indices stay as they are (the
 * stores and the protocol hold them); only this table orders them */
static const uint8_t ENGINE_ORDER[NENG_SHOWN] = {
    0,                           /* ANALOG */
    12,                          /* FM6 */
    2, 3, 4, 5, 6, 7, 8, 9,      /* PHASE LOFI SAMPLE VOICE TRIO WHEEL GRAIN PHYS */
    11,                          /* NOISE */
    10,                          /* DRUM */
    ENGI_OVERFALL,               /* (Overfall FM) OVERFALL */
};

/* the engines one can pick (engine 1 only with FELUCCA_FM4), in ENGINE_ORDER: eng_ok(e), the n-th of them
 * eng_vis(n), e's place among them eng_rank(e), the next / previous one eng_step(e, dir) (wraps) */
static int eng_ok(uint32_t e) { return e < NENGINES && (FELUCCA_FM4 || e != ENGI_DIGITAL); }

/* factory sequence patterns: SAVE > PHRASES loads one into the selected track (ui.c pat_load); a preset
 * only suggests one with PAT(n), loading a sound never touches the steps. Absolute notes, loaded as they
 * are (DRUM plays them as GM drums, SLICE as slices; SCL TRANS and OCT transpose): 0 = rest;
 * flags 1 = accent, 2 = slide, 4 = tie (holds the previous note). Names: at most 8 characters */
#define T_ 4
static const struct {
    const char *name;
    uint8_t note[16], flags[16];
} PATTERNS[] = {
    {"ACID", {45, 45, 57, 45, 0, 48, 45, 55, 45, 0, 57, 52, 45, 48, 0, 50},          /* 1 */
     {1, 0, 2, 0, 0, 0, 1, 2, 0, 0, 1, 0, 0, 2, 0, 1}},
    {"OFFBEAT", {0, 36, 0, 36, 0, 36, 0, 48, 0, 36, 0, 36, 0, 39, 0, 43},          /* 2 bass */
     {0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0}},
    {"MELODY", {60, 0, 67, 0, 72, 67, 0, 64, 62, 0, 69, 0, 74, 69, 0, 67},         /* 3 pluck */
     {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}},
    {"LEAD", {72, 0, 0, 74, 0, 0, 76, 0, 79, 0, 76, 0, 74, 0, 0, 0},               /* 4 */
     {1, T_, 0, 2, T_, 0, 0, 0, 1, 0, 2, 0, 0, T_, T_, 0}},
    {"PAD", {60, 0, 0, 0, 0, 0, 0, 0, 57, 0, 0, 0, 55, 0, 0, 0},                   /* 5 long notes */
     {0, T_, T_, T_, T_, T_, T_, 0, 0, T_, T_, 0, 0, T_, T_, 0}},
    {"KEYS", {0, 0, 60, 0, 0, 63, 0, 0, 0, 0, 60, 0, 0, 65, 0, 63},                /* 6 offbeat stabs */
     {0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0}},
    {"BELL", {72, 0, 0, 79, 0, 0, 84, 0, 0, 0, 76, 0, 0, 0, 0, 0},                 /* 7 sparse */
     {1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {"SUB", {36, 0, 0, 0, 0, 0, 0, 36, 0, 0, 34, 0, 0, 0, 0, 0},                   /* 8 low, held */
     {1, T_, T_, T_, 0, 0, 0, 0, 0, 0, 0, T_, T_, T_, 0, 0}},
    /* SLICE (eng_slice.c): note = C4 + slice */
    {"CHOP", {60, 61, 62, 67, 64, 65, 60, 69, 68, 70, 62, 67, 72, 72, 74, 64},     /* 9 16 slices re-ordered */
     {1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {"STUTTER", {60, 60, 61, 61, 62, 0, 63, 63, 64, 65, 65, 0, 66, 66, 66, 67},    /* 10 8 slices, repeats */
     {1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {"SLICES", {60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75},   /* 11 in order */
     {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}},
    /* DRUM (General MIDI: 36 kick, 38 snare, 42 closed / 46 open hi-hat) */
    {"BEAT", {36, 42, 42, 42, 38, 42, 36, 42, 36, 42, 42, 36, 38, 42, 46, 42},     /* 12 */
     {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}},
    /* 16ths up a C minor arpeggio, twice: the line the ARP presets (RAVE, ARP 8BIT, ARP LEAD) suggest
     * now that the arpeggiator is the track's and a preset no longer switches it on */
    {"ARP", {48, 51, 55, 60, 63, 67, 72, 75, 48, 51, 55, 60, 63, 67, 72, 75},       /* 13 */
     {1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0}},
};
#undef T_
#define NPATTERNS (sizeof PATTERNS / sizeof PATTERNS[0])

/* the parts at power-on (engine, preset, PATTERNS[n - 1] in the sequencer, 0 = empty: all are): bass, pad, lead, drums */
static const uint8_t TRK_DEF[NPART][3] = {{0, 4, 0}, {ENGI_FM6, 4, 0}, {3, 0, 0}, {ENGI_DRUM, 0, 0}}; /* ANALOG ACID,
                                                                       * FM6 PAD (was DIGITAL PAD), LOFI PULSE LD, DRUM KIT */
