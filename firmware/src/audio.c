/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* I2S output (ALNK0 -> external codec) and the
 * audio ISR: per half buffer, blocks of CTL samples: mix_block (fx.c: events ->
 * each synth part -> dist -> level / pan -> sends -> buses -> master) -> USB audio (uac_tap) -> the metronome's
 * click (click.c, the DAC only) -> 24-bit stereo. */
/* registers: bsp/boards/fm1/fm1_audio.h */
#define HALF_WORDS (HALF_FRAMES * 2u)
#define DAC_TICKS 544u            /* TIMER4 ticks per I2S frame (24 MHz / 44,117.6 Hz) */
#define CPU_AVG (4096u / HALF_FRAMES)   /* halves the load meter averages: ~93 ms whatever the half */
#define OUT_SHIFT 7               /* Q15 -> 24-bit, -6 dBFS ceiling (M0f ran clean at -18 dBFS) */

static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));

/* diagnostics, kept across resets and UBOOT entry: read with `fm1t memr` */
#define DBG_MAGIC 0x44424731u                       /* "DBG1" */
struct felucca_dbg {
    uint32_t magic, halves, max_us, nested, in_audio, late, timer_irqs, ui_frames;
    uint32_t last_us, cpu_q8, boots;
    uint32_t stage, page, home;           /* where the main loop is (breadcrumbs) */
    uint32_t prev_stage, prev_page, prev_home, prev_rst, prev_frames;   /* as found at boot */
} felucca_dbg __attribute__((section(".noinit")));
static volatile uint32_t audio_halves, audio_max_us;
static volatile uint32_t half_pk;
static uint32_t dg_seq;                                 /* (Overfall FM) DIAG: this half's ticks in the sequencer */
static volatile uint32_t dg_pos, dg_pk_pos;            /* (Overfall FM) DIAG: where the groove is (bar << 8 | tick, sa_fw.c), the worst half's */
static volatile uint32_t dg_pk_seq, dg_pk_ev;
static uint32_t dg_ln, dg_sl, dg_nt;                   /* (Overfall FM) DIAG: the sequencer's tick: its bar line, slices, notes */
static volatile uint32_t dg_pk_ln, dg_pk_sl, dg_pk_nt;           /* (the worst half's: its sequencer's and note events' ticks) */
#define SA_LD_N 192u                                    /* (Overfall FM) DIAG's load scope: a column each 16 halves (46 ms),
                                                         * 192 of them (~9 s): the worst half of each, % (255 at most) */
static uint8_t sa_ld_ring[SA_LD_N];
static volatile uint16_t sa_ld_w;                       /* (Overfall FM) the longest half since the glue read it, ticks */
static volatile uint32_t t5_nested_ticks;              /* TIMER4 ticks TIMER5 spent nested in this ISR (main.c) */
static uint32_t audio_cpu_rem;                         /* keep the fractional IIR step: no low-load bias */

#if FELUCCA_UAC
/* bsp/chip/usb.c uac_tap takes the samples as the I2S does (24-bit); here they are still Q15: up for it and back
 * (exact), only while a computer records (out of line: the audio ISR's own loops stay as they were) */
static __attribute__((noinline)) void uac_tap_q15(int32_t *out, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < 2u * n; i++)
        out[i] *= 256;
    uac_tap(out, n);
    for (i = 0; i < 2u * n; i++)
        out[i] >>= 8;
}
#endif

static void ws_audio(int32_t *out, uint32_t n);         /* WakeSwarm (ws_fw.c) */
static void ws_half_took(uint32_t ticks);
static void audio_block(int32_t *out, uint32_t n)       /* mix (fx.c), then Q15 -> 24 bit */
{
    uint32_t i, t0 = sa_diag ? SA_TICKS() : 0u;
    (void)t0;
    ws_audio(out, n);                                   /* WakeSwarm (ws_fw.c): the keys, the swarm, MASTER */
#if FELUCCA_UAC
    if (uac.feed)                                       /* the USB audio input: the same master output */
        uac_tap_q15(out, n);
#endif
    if (fx_usb_fixed)                                   /* USB LEVEL FIXED: USB took the full level, the DAC */
        usb_fixed_dac(out, n);                          /* (speaker, headphones) gets MASTER's (fx.c) */
    if (!scope_mix)                                     /* the HOME scope (SCOPE OUT): the music, before the click */
        for (i = 1; i < n; i += 2u)                     /* (MIX: fx.c mix_block took it) */
            scope_buf[scope_w++ & (SCOPE_N - 1u)] = (int16_t)out[2u * i];
    click_render(out, n);                               /* the metronome (click.c): the DAC only, not USB */
    for (i = 0; i < n; i++) {
        out[2u * i] *= 1 << OUT_SHIFT;
        out[2u * i + 1u] *= 1 << OUT_SHIFT;
    }
}

/* Overload: a half above 85 % (the render plus TIMER5 nested in it; (Overfall FM) was two in a row), fade one voice
 * over the next blocks, and one more each half while it lasts. Keep each part's
 * lowest POLY note and MONO / LEGATO / UNISON lead, as the shared budget does. */
static volatile uint8_t shed_req;
static uint8_t shed_over;                              /* bit k: the half k halves ago was over 85 % */
#define SHED_TICKS ((HALF_FRAMES * 1000000u / FS) * 85u / 100u * FM1_TICKS_PER_US)   /* 85 % of a half */
static uint32_t shed_count;
static volatile uint32_t bn_sum, bn_max, bn_n;   /* (Overfall FM) DIAG's BENCH: the halves' time, summed, the worst */
static uint32_t miss_count;          /* (Overfall FM) halves not done within a half: the DMA played them unfinished */
static volatile uint32_t cpu1_q8;                      /* (Overfall FM) the second core's load, 1/256 (0: none running) */

/* end of a half: all = its ticks, TIMER5 nested in it included -> the render alone in us. The deadline sees
 * both; shed after an overloaded half (out of line: keeps the ISR's render loops as they were) */
#define DEADLINE_TICKS (HALF_FRAMES * 1000000u / FS * FM1_TICKS_PER_US * 92u / 100u)   /* (Overfall FM) a half's
                                                        * time, some left for the mix after the last block */
static __attribute__((noinline)) uint32_t shed_check(uint32_t all)
{
    shed_over = (uint8_t)(shed_over << 1 | (all > SHED_TICKS));
    if ((shed_over & 1u) && !sa_bench)                 /* (Overfall FM) at once: one half over (DIAG's WORST: one
                                                        * half's peak, the voices alone over 100 %, cracked) */
        shed_req = 1;
    return (all - t5_nested_ticks) / FM1_TICKS_PER_US;
}

void fm1_alnk0_irq(void)                       /* via isr_alnk0 (bsp/chip/fm1_isr.S) */
{
    uint8_t p;
    uint32_t t0;
    felucca_dbg.in_audio = 1;                   /* first: TIMER5 nests from here on (main.c) */
    p = fm1_audio_pending();
    t0 = fm1_ticks();
    t5_nested_ticks = 0;
    fm1_audio_ack_aux(p);
    if (p & FM1_AUDIO_HALF) {
        uint32_t half = fm1_audio_free_half(), b, us;
        int32_t *o = &abuf[half * HALF_WORDS];
#if FELUCCA_UAC
        uac_render_start();
#endif
        for (b = 0; b < HALF_FRAMES; b += CTL) {
#ifdef FM1_INPUT_LAT
            kb_out_tick = t0 + (HALF_FRAMES + b) * DAC_TICKS;   /* when this block plays (seq.c kb_lat) */
#endif
            audio_block(o + 2u * b, CTL);
        }
        fm1_audio_ack_half();
        audio_halves++;
        {
            uint32_t all = fm1_ticks() - t0;
            ws_half_took(all);
            if (all > HALF_FRAMES * 1000000u / FS * FM1_TICKS_PER_US)   /* (Overfall FM) MISS: a crack heard */
                miss_count++;
            if (all > half_pk) {
                half_pk = all;
                dg_pk_seq = dg_seq, dg_pk_ev = dg_ev, dg_pk_pos = dg_pos, dg_pk_ln = dg_ln, dg_pk_sl = dg_sl, dg_pk_nt = dg_nt;   /* (Overfall FM) DIAG: what the worst half spent on what */
            }
            dg_seq = dg_ev = 0;
            dg_ln = dg_sl = dg_nt = 0;
            if (sa_diag) {                              /* (Overfall FM) DIAG's load scope */
                static uint32_t ld_max, ld_n;
                if (all > ld_max) ld_max = all;
                if (++ld_n >= 16u) {
                    uint32_t pc = ld_max / FM1_TICKS_PER_US * 100u / (HALF_FRAMES * 1000000u / FS);
                    sa_ld_ring[sa_ld_w % SA_LD_N] = (uint8_t)(pc > 255u ? 255u : pc);
                    sa_ld_w = (uint16_t)((sa_ld_w + 1u) % SA_LD_N);
                    ld_n = ld_max = 0;
                }
            }                          /* (Overfall FM) DIAG's PEAK: the worst half, the glue resets it */
            if (sa_bench) {                             /* (Overfall FM) BENCH: measured, and not heard */
                bn_sum += all;
                if (all > bn_max) bn_max = all;
                bn_n++;
                for (b = 0; b < HALF_WORDS; ++b) o[b] = 0;
            }
            us = shed_check(all);
            if (us > audio_max_us)
                audio_max_us = us;
            /* (Overfall FM) the load for the voices (engines.c voice_load_q8): up at once, down over some 16 halves.
             * The half's whole time, the panel's TIMER5 nested in it too, as SHED counts it (us leaves that out: the
             * gate below 70 % of that, while SHED's 85 % of the whole was hit) */
            uint32_t l = all / FM1_TICKS_PER_US * 256u / (HALF_FRAMES * 1000000u / FS), h = voice_load_q8;
            voice_load_q8 = (uint16_t)(l >= h ? (l > 65535u ? 65535u : l) : h - ((h - l + 15u) >> 4));
        }
        {
            uint32_t load = song.cpu_q8 * (CPU_AVG - 1u) + (us * 256u) / (HALF_FRAMES * 1000000u / FS) + audio_cpu_rem;
            song.cpu_q8 = load / CPU_AVG;
            audio_cpu_rem = load % CPU_AVG;
        }
        for (uint32_t k = 0; sa_diag && k < NTRK + 2u; ++k) {   /* (Overfall FM) each track's share of the half, smoothed */
            uint32_t tk = sa_part_ticks[k];
            sa_part_ticks[k] = 0;
            sa_part_q8[k] = (uint16_t)((sa_part_q8[k] * (CPU_AVG - 1u) + tk * 256u / (HALF_FRAMES * DAC_TICKS)) / CPU_AVG);
        }
#if FELUCCA_CPU2 && defined(FM1_CPU1)
        {   /* (Overfall FM) the second core's load: its ticks at work this half, against a half's, averaged as the first's */
            static uint32_t c1_seen, c1_rem;
            uint32_t busy = c1_busy, d = busy - c1_seen, us1 = d / FM1_TICKS_PER_US;
            c1_seen = busy;
            uint32_t load = cpu1_q8 * (CPU_AVG - 1u) + (us1 * 256u) / (HALF_FRAMES * 1000000u / FS) + c1_rem;
            cpu1_q8 = load / CPU_AVG;
            c1_rem = load % CPU_AVG;
        }
#endif
        if (fm1_audio_free_half() != half)
            felucca_dbg.late++;                         /* the DMA moved on while we rendered */
        felucca_dbg.halves++;
        felucca_dbg.last_us = us;
        if (us > felucca_dbg.max_us)
            felucca_dbg.max_us = us;
        felucca_dbg.cpu_q8 = song.cpu_q8;
    }
    felucca_dbg.in_audio = 0;
}
extern void isr_alnk0(void);

static void audio_init(void)                   /* codec and ALNK0 bring-up (fm1_audio.h) */
{
    uint32_t i;
    for (i = 0; i < 2u * HALF_WORDS; i++)
        abuf[i] = 0;
    fm1_audio_init(abuf, HALF_WORDS, isr_alnk0, 3);
}
