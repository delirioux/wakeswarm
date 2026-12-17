#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Overfall's sounds for Overfall FM: the built-in ones (of_synth.h PRESET), the SOUND page's hundred (of_design.h DSN)
and the made library (of_lib.h lib_init: mood x part x kind), taken from an Overfall checkout as they are, written to
firmware/src/sa_ofsounds.inc for the OVERFALL engine (sa_ofsynth.c) and the sound list (sa_sounds.h).

  tools/gen_of_sounds.py [OVERFALL_DIR]        default: ../overfall (github.com/delirioux/overfall)

The patches are Overfall's own code and numbers: this script copies the blocks out of Overfall's headers into a small
host program, runs it and keeps what it prints. Drum kits (Overfall FM has them: sa_ofdrum.c) and the INIT starts are
left out. GRAIN needs Overfall's sources and samples (too big for the FM-1): its sounds become WAVE pads close to them.
"""
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
OF = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ROOT.parent / "overfall") / "overfall"
OUT = ROOT / "firmware" / "src" / "sa_ofsounds.inc"


def block(text, start, end="\n};"):
    i = text.index(start)
    j = text.index(end, i)
    return text[i:j + len(end)]


syn = (OF / "of_synth.h").read_text()
dsn = (OF / "of_design.h").read_text()
lib = (OF / "of_lib.h").read_text()
core = (OF / "of_core.h").read_text()

structs = block(core, "typedef struct {\n  uint8_t wave1", "} gr_patch;")
macros = block(syn, "typedef struct { const char *name; uint16_t roles; of_patch patch; } of_preset;",
               "{ .engine = E_REEL, .p.me = { tp, tn, wb, ag, at, ln, rl } }")
preset = block(syn, "static const of_preset PRESET[] = {")
design = block(dsn, "#define RB_DESIGN")
lib_enums = block(lib, "enum { MD_DARK", "RB(R_TEXTURE) | RB(R_PAD) };")
lib_code = lib[lib.index("/* ---- the made sounds"):lib.index("/* a built-in sound's tags")]

prog = r"""
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
enum of_role { R_NONE, R_DRUMS, R_BASS, R_CHORDS, R_PAD, R_LEAD, R_PLUCK, R_PERC, R_TEXTURE, R_TAKE, R_INPUT, R_AUDIO, R_COUNT };
enum of_engine { E_NONE, E_ANALOG, E_FM, E_DRUM, E_SAMPLE, E_PHYS, E_WAVE, E_GRAIN, E_REEL, E_COUNT };
""" + structs + r"""
typedef struct { uint8_t smp, mode; float root; } sm_patch;
typedef struct { uint8_t engine; union { an_patch an; fm_patch fm; dr_patch dr; sm_patch sm; pm_patch pm; wt_patch wt;
                 gr_patch gr; me_patch me; uint8_t room[124]; } p; } of_patch;
""" + macros + "\n" + preset + "\n#define N_PRESET ((int)(sizeof PRESET / sizeof PRESET[0]))\n" + design + "\n" + lib_enums + "\n" + lib_code + r"""
static void put(const char *name, unsigned roles, const of_patch *p)
{
  if (roles & RB_INIT) return;
  if (p->engine == E_DRUM || p->engine == E_SAMPLE || p->engine == E_NONE) return;
  /* the role the sound list files it under: B bass, P pad, K keys (chords, plucks), L lead, F texture */
  const char *r = roles & RB(R_BASS) ? "B" : roles & RB(R_PAD) ? "P" : roles & RB(R_CHORDS) ? "K" :
                  roles & RB(R_LEAD) ? "L" : roles & RB(R_PLUCK) ? "K" : "F";
  printf("OFS(\"%s\", %s, ", name, r);
  const float *f;
  int n;
  switch (p->engine) {
  case E_ANALOG: { const an_patch *a = &p->p.an;
    printf("OFE_AN, %d, %d, %d, ", a->wave1, a->wave2, 0); f = &a->tune2; n = 17; break; }
  case E_FM: { const fm_patch *a = &p->p.fm;
    printf("OFE_FM, %d, %d, %d, ", a->algo, 0, 0); f = a->ratio; n = 20; break; }
  case E_PHYS: { const pm_patch *a = &p->p.pm;
    printf("OFE_PM, %d, %d, %d, ", a->type, 0, 0); f = &a->decay; n = 7; break; }
  case E_WAVE: { const wt_patch *a = &p->p.wt;
    printf("OFE_WT, %d, %d, %d, ", a->table, 0, 0); f = &a->pos; n = 13; break; }
  case E_REEL: { const me_patch *a = &p->p.me;
    printf("OFE_ME, %d, %d, %d, ", a->tape, a->vel, 0); f = &a->tone; n = 6; break; }
  default: { /* GRAIN: a WAVE pad close to it – the voices on the vowel table, glass on the glass one, breath on the
                vowels, the cloud's swell and tail, its spray as the wavetable's drift, its detune as the second oscillator */
    const gr_patch *g = &p->p.gr;
    static const int TB[3] = { 2, 5, 2 };
    float w[13] = { g->pos, 0.10f, 1.0f, 0.12f + g->scan * 2.0f, 0.15f + g->spray * 0.5f, g->detune > 2.0f ? g->detune : 6.0f,
                    g->src == 1 ? 6000.0f : 2600.0f, 0.10f, 0.3f, g->aa, 1.0f, 0.9f, g->ar };
    printf("OFE_WT, %d, %d, %d", g->src < 3 ? TB[g->src] : 2, 0, 0);
    for (int i = 0; i < 20; i++) printf(", %.9g", i < 13 ? w[i] : 0.0f);
    printf(")\n");
    return; }
  }
  for (int i = 0; i < 20; i++) printf("%s%.9g", i ? ", " : "", i < n ? f[i] : 0.0f);
  printf(")\n");
}
int main(void)
{
  for (int i = 0; i < N_PRESET; i++) put(PRESET[i].name, PRESET[i].roles, &PRESET[i].patch);
  for (int i = 0; i < (int)(sizeof DSN / sizeof DSN[0]); i++) put(DSN[i].name, DSN[i].roles, &DSN[i].patch);
  lib_init();
  for (int i = 0; i < gen_n; i++) put(GEN[i].name, GEN[i].roles, &GEN[i].patch);
  return 0;
}
"""

with tempfile.TemporaryDirectory() as d:
    c = pathlib.Path(d) / "of_dump.c"
    exe = pathlib.Path(d) / "of_dump"
    c.write_text(prog)
    subprocess.run(["cc", "-w", "-O1", "-o", str(exe), str(c), "-lm"], check=True)
    rows = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout

seen, out = set(), []
for line in rows.splitlines():
    name = re.match(r'OFS\("([^"]*)"', line).group(1)
    if name in seen:
        continue
    seen.add(name)
    out.append(re.sub(r"(?<=[ (,])(-?[0-9][0-9.e+-]*)(?=[,)])",
                      lambda m: m.group(1) + ("f" if "." in m.group(1) or "e" in m.group(1) else ".0f"), line))
# (Overfall FM's first groove: sound 0 a bass, 1 a stab: sa_layer.c SA_DEF_BASS / SA_DEF_STAB)
for k, first in enumerate(("SUB BASS", "POLY STAB")):
    i = next(j for j, l in enumerate(out) if l.startswith(f'OFS("{first}"'))
    out.insert(k, out.pop(i))
# (a save keeps a sound's number: the sounds already in the file keep their places, new ones come after them)
if OUT.exists():
    old = {n: k for k, n in enumerate(re.findall(r'^OFS\("([^"]*)"', OUT.read_text(), re.M))}
    out.sort(key=lambda l: old.get(re.match(r'OFS\("([^"]*)"', l).group(1), len(old)))
OUT.write_text("/* SPDX-License-Identifier: GPL-3.0-only */\n"
               "/* Overfall's sounds (github.com/delirioux/overfall: of_synth.h PRESET, of_design.h DSN, of_lib.h's made\n"
               " * library), generated by tools/gen_of_sounds.py: OFS(name, role, engine, three bytes, twenty floats as\n"
               " * Overfall's patch has them). Do not edit: run the tool on an Overfall checkout. */\n"
               + "\n".join(out) + "\n")
print(f"{len(out)} sounds -> {OUT}")
