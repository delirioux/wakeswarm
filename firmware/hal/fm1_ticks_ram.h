/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 delirioux */
/* (Overfall FM) TIMER4's count, always read in place: code running from RAM (.ram_text.ofs) cannot call the flash's
 * fm1_ticks() (beyond a call's reach), so its load meters read the register through this */
#pragma once
#include <stdint.h>
#include "fm1_time.h"
static inline __attribute__((always_inline)) uint32_t fm1_ticks_ram(void) { return FM1_T4_CNT; }
