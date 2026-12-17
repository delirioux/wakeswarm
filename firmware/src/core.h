/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* What the parts taken from Felucca share: sizes, levels, the clock, the boot guard. */
#include <stdint.h>
#define FS 44100
#define CTL 32u                  /* the samples of a block of sound */
#define HALF_FRAMES 128          /* I2S half buffer: 2.9 ms (a key waits 0..1 half, then plays 1 half later) */

static struct {
    uint32_t cpu_q8;             /* audio ISR load, 1/256 */
    uint32_t master_q12;
    int32_t batt_raw;            /* smoothed ADC ch3 (battery divider), 0 = not read yet */
} song;
static inline uint32_t master_of_pot(uint32_t k10) { return (k10 * k10) >> 8; }

#define RING_PUBLISH() __asm__ volatile("" ::: "memory")   /* slot store before the index update */
static volatile uint32_t fm1_ms;  /* milliseconds since boot (TIMER4-based, TIMER5 ISR in main.c) */
/* boot-loop guard (main.c): two boots in a row that die in the first 30 s -> UBOOT */
#define BOOTGUARD_MAGIC 0x42475244u
struct { uint32_t magic, failed, pending; } bootguard __attribute__((section(".noinit")));
