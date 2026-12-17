/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 delirioux */
/* The panel table learned by HARDWARE CALIBRATION, in the settings record Felucca and Overfall FM keep (storage.c): read at
 * power-on, and written only after a calibration. The rest of the record is theirs and goes back as it was. */
typedef struct {
    uint32_t magic, palette, lowcut, zoom;
    panel_t panel;
    uint32_t bold;
    struct { uint8_t factory[16][32]; uint32_t user, filter; } favorites;
} persist_t;
#define PERSIST_MAGIC 0x50455234u
static persist_t persist __attribute__((section(".pool")));

static void persist_boot(void)                    /* before panel_init */
{
    uint32_t f = irq_save();
    uint32_t flash_id = FL_FAR(fl_jedec_ram)();
    flash_ok = flash_id == 0x856014u || flash_id == 0xB36014u; /* known 1 MiB parts, else RAM-only */
    irq_restore(f);
    if (!flash_ok)
        return;
    fl_plain_window_init();                        /* flash above 0x93000 reads as plaintext through XIP */
    if (st_load(OBJ_SETTINGS, &persist, sizeof persist) != (int)sizeof persist || persist.magic != PERSIST_MAGIC) {
        memset(&persist, 0, sizeof persist);
        return;
    }
    if (persist.panel.magic == PANEL_MAGIC)
        panel = persist.panel;
}
static void settings_save(void)                   /* after a calibration, at power-on: nothing sounds yet */
{
    if (!flash_ok || (persist.magic == PERSIST_MAGIC && !memcmp(&persist.panel, &panel, sizeof panel)))
        return;
    persist.magic = PERSIST_MAGIC;
    persist.panel = panel;
    (void)st_save(OBJ_SETTINGS, &persist, sizeof persist);
}
_Static_assert(sizeof(persist_t) <= ST_PAYLOAD_MAX, "settings do not fit one flash sector");
