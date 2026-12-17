/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* WakeSwarm, on what it takes from Felucca: one compilation unit (the HAL is header-only). Each file uses what the files above it
 * define, so the order matters. */

/* ---------------------------------------------------- build options --- */
/* build.py: FELUCCA_<NAME>=0 / 1 in the environment overrides these. */
#ifndef FELUCCA_FLASH
#define FELUCCA_FLASH 1          /* flash driver + storage.c: the settings */
#endif
#ifndef FELUCCA_OTA
#define FELUCCA_OTA 1            /* M-UPGRADE update entry and the editor SysEx; needs FELUCCA_FLASH */
#endif
#ifndef FELUCCA_OTA_DRYRUN
#define FELUCCA_OTA_DRYRUN 0     /* 1 = stage, ask "success", then undo: no record, no reset */
#endif
#ifndef FELUCCA_CDC
#define FELUCCA_CDC 1            /* USB CDC-ACM serial console */
#endif
#ifndef FELUCCA_UAC
#define FELUCCA_UAC 1            /* USB audio input: the master output, 16-bit stereo 44.1 kHz (usb.c) */
#endif
#ifndef FELUCCA_UAC_AS_FIRST
#define FELUCCA_UAC_AS_FIRST 1   /* bsp/chip/usb.c (off there by default): the audio streaming interface first in the AC
                                  * collection, as since 1.5.1 (#67: macOS) */
#endif
#ifndef FELUCCA_UAC_MIDI_LAST
#define FELUCCA_UAC_MIDI_LAST 1  /* bsp/chip/usb.c (off there by default): the audio streaming interface right after the
                                  * audio control one and MIDI last, the collection in that order (#67: macOS 13 .. 15 show
                                  * no audio device while MIDI is interface 1, whatever the collection's order; MIDI stays
                                  * in the collection for Linux). It replaces FELUCCA_UAC_AS_FIRST. 0: 1.5.1 .. 1.8's layout */
#endif
#ifndef FELUCCA_UAC_TONE
#define FELUCCA_UAC_TONE 0       /* bench: the USB input sends test triangles instead of the music */
#endif
#ifndef FELUCCA_UART
#define FELUCCA_UART 1           /* TRS MIDI IN on UART1 / PH8 */
#endif
#ifndef FELUCCA_ID
#define FELUCCA_ID "FM-1_900"    /* package identity (build.py: the .fwsc marker string) */
#endif
#define FELUCCA_CPU2 0           /* one core */
#define FM1_CRASH_CTX_N 1u         /* chip/fm1_irq.h: the registers of the last crash only (80 B of .noinit; four would
                                    * not fit beside the project slots) */
#ifndef FELUCCA_VERSION
#define FELUCCA_VERSION "v1.8.4" /* shown in the menu, the console and the editor; build.py --release X.Y */
#endif
#if FELUCCA_OTA && !FELUCCA_FLASH
#error "FELUCCA_OTA needs FELUCCA_FLASH"
#endif

/* ------------------------------------------------------------- HAL --- */
#include <stdint.h>
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "fm1_cpu1_stop.h"
#include "fm1_input.h"
#include "fm1_timer.h"
#include "fm1_audio.h"
#include "fm1_adc.h"
#include "fm1_lcd_hw.h"

/* ----------------------------------------------------- base, display --- */
#include "../bsp/chip/libc.c"
#include "core.h"
#include "lcd.c"
#include "gfx.c"

/* ------------------------------------------------------- MIDI, sound --- */
#include "../bsp/chip/usb.c"
#if FELUCCA_UART
#include "midi_uart.c"
#endif
#include "audio.c"

/* ------------------------------------------- the panel, the settings --- */
#include "panel.c"
#include "calibrate.c"
#include "fm1_flash.h"
#include "storage_hw.c"
#include "storage.c"
#include "settings.c"

/* --------------------------------------------------------- WakeSwarm --- */
#include "ws_fw.c"               /* the swarm (with Overfall's synths), its picture, the keys and knobs */

/* ------------------------------------------------------------ update --- */
#if FELUCCA_OTA
#include "../bsp/chip/ota.c"
#include "ota_hw.c"
#endif
#include "master.c"              /* the MASTER pot (read before the audio starts) */
#include "main.c"
