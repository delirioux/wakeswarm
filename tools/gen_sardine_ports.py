#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 delirioux
"""Sardine's 125 sounds (Felucca's engines, retired in 0.2) as patches for the OVERFALL engine.

Reads the sound list as it was before the engines went (git show 1afbedf^:firmware/src/sa_sounds.h) and Felucca's
factory presets, and writes firmware/src/sa_ofsounds_port.inc: OFSX(name, role, voice, glide, vib, wide, rev, dly,
then the OFS patch as sa_ofsounds.inc has it).

ANALOG (and TRIO, PHASE, LOFI, NOISE: also subtractive) are translated setting by setting: the waves, DTN in cents,
MIX, NOIS, CUT (30 Hz .. 16 kHz over 0..127), RES (the filter's damping 2.0 .. 0.15 as Overfall's Q), DRV, the one
ADSR (Felucca's times 1 ms .. 10 s over 0..127) for both of Overfall's envelopes, ENV->FLT in octaves (a step of
CUT is 0.0713 octave), the glide. FM6, the SAMPLE piano, WHEEL, VOICE, GRAIN and PHYS have no counterpart: an
Overfall sound of their kind (a template, named in the line's comment) with their envelope.

Usage: tools/gen_sardine_ports.py   (from the repo root; needs git)"""
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "firmware" / "src"
OLD = subprocess.run(["git", "-C", str(ROOT), "show", "1afbedf^:firmware/src/sa_sounds.h"],
                     capture_output=True, text=True, check=True).stdout
OUT = SRC / "sa_ofsounds_port.inc"

ENG = {"SAS_ANALOG": 0, "SAS_PHASE": 2, "SAS_LOFI": 3, "SAS_SAMPLE": 4, "SAS_VOICE": 5, "SAS_TRIO": 6,
       "SAS_WHEEL": 7, "SAS_GRAIN": 8, "SAS_PHYS": 9, "SAS_NOISE": 11, "SAS_FM6": 12}
FACTORY = {0: "firmware/engines/src/eng_analog.c", 2: "firmware/engines/src/eng_phase.c",
           3: "firmware/engines/src/eng_lofi.c", 5: "firmware/src/eng_formant.c", 6: "firmware/engines/src/eng_trio.c",
           7: "firmware/engines/src/eng_wheel.c", 8: "firmware/src/eng_grain.c", 9: "firmware/src/eng_phys.c",
           11: "firmware/engines/src/eng_noise.c", 12: "firmware/src/eng_fm6.c"}


def preset_of(text):
    """{"NAME", {e0..e7}, {a, d, s, r}, fenv, mono, FX(d, c, dl, r) ...} -> dict"""
    m = re.match(r'\s*\{\s*"([^"]*)",\s*\{([^}]*)\},\s*\{([^}]*)\},\s*(-?\d+),\s*(\d+)(.*)', text, re.S)
    if not m:
        return None
    e = [int(x) if re.match(r"\s*-?\d+\s*$", x) else 0 for x in m.group(2).split(",")]   # (a named value: 0)
    env = [int(x) for x in m.group(3).split(",")]
    fx = re.search(r"FX\((-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+)\)", m.group(6))
    return {"name": m.group(1), "e": e + [0] * (8 - len(e)), "env": env, "fenv": int(m.group(4)),
            "mono": int(m.group(5)), "fx": [int(x) for x in fx.groups()] if fx else [0, 0, 0, 0]}


def own_presets():
    out = {}
    for m in re.finditer(r"static const preset_t (\w+) = (\{.*?\});", OLD, re.S):
        out[m.group(1)] = preset_of(m.group(2))
    return out


def factory(e):
    t = (ROOT / FACTORY[e]).read_text()
    m = re.search(r"static const preset_t \w+_PRESETS\[\] = \{(.*?)\n\};", t, re.S)
    rows = []
    for ln in m.group(1).split("\n"):
        ln = ln.strip()
        if ln.startswith("{\""):
            rows.append(preset_of(ln))
    return rows


def args(s):
    """the macro's arguments, split at the top level"""
    out, depth, cur = [], 0, ""
    for ch in s:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    out.append(cur.strip())
    return out


ROLE = {"B": "B", "K": "K", "P": "P", "L": "L", "F": "F", "SAS_R_BASS": "B", "SAS_R_KEYS": "K", "SAS_R_PAD": "P",
        "SAS_R_LEAD": "L", "SAS_R_FX": "F"}
VOICE = {"SAS_POLY": 0, "SAS_MONO": 1, "SAS_LEGATO": 2, "SAS_UNISON": 3}


def num(s, d=0):
    s = s.strip()
    if s in VOICE:
        return VOICE[s]
    if s == "SAS_KEEP":
        return -1
    try:
        return int(s, 0)
    except ValueError:
        return d


def sounds():
    seg = OLD[OLD.index("#undef OFS"):]
    seg = seg[:seg.index("\n};")]
    own = own_presets()
    fac = {}
    out = []
    for m in re.finditer(r"^\s+(S|SG|SO|SA|SL|SR|SX|SF)\((.*?)\),\s*(?:/\*.*?\*/\s*)?$", seg, re.M | re.S):
        k, a = m.group(1), args(m.group(2))
        d = {"kind": k, "name": a[0].strip('"'), "glide": -1, "voice": 0, "vib": 0, "wide": 0, "rev": 0, "dly": 0}
        if k in ("S", "SG"):
            d["role"], e, p = ROLE[a[1]], ENG[a[2]], num(a[3])
            if k == "SG":
                d["glide"], d["voice"] = num(a[4]), num(a[5])
            else:
                d["voice"] = num(a[6])
            if e in FACTORY:
                fac.setdefault(e, factory(e))
            d["eng"], d["pre"] = e, fac[e][p] if e in FACTORY else None   # (SAMPLE: the piano, no preset)
        elif k == "SF":
            d["role"], d["eng"], d["pre"], d["glide"], d["voice"] = ROLE[a[1]], 12, None, num(a[3]), num(a[4])
            d["patch"] = a[2]
        else:
            if k in ("SL", "SR"):
                d["role"], e, ownn, d["glide"], d["voice"] = "L", ENG[a[1]], a[2], num(a[3]), 2
                d["wide"], d["rev"], d["dly"] = num(a[7]), num(a[8]), num(a[9])
                if k == "SL":
                    d["vib"] = num(a[10])
            else:
                d["role"], e, ownn, d["glide"], d["voice"] = ROLE[a[1]], ENG[a[2]], a[3], num(a[4]), num(a[5])
                if k in ("SA", "SX"):
                    d["wide"], d["rev"], d["dly"] = num(a[9]), num(a[10]), num(a[11])
                if k == "SX":
                    d["vib"] = num(a[12])
            d["eng"], d["pre"] = e, own.get(ownn)
            if d["pre"] is None:
                raise SystemExit(f"no preset {ownn} for {d['name']}")
        out.append(d)
    return out


def t_s(v):
    """Felucca's time of a value 0..127, in seconds"""
    return 10000 ** (max(0, min(127, v)) / 127) / 1000.0


def cut_hz(v):
    return 30.0 * (16000 / 30) ** (max(0, min(127, v)) / 127)


def res_of(v):
    k = (8192 - v * 7600 / 127) / 4096
    return max(0.0, min(1.0, (1.0 / k - 0.5) / 6.0))


def env(p):
    a, d, s, r = p["env"]
    return t_s(a), t_s(d), s / 127.0, t_s(r)


def ofs_lines():
    tmpl = {}
    for m in re.finditer(r'^OFS\("([^"]+)", ([BKPLF]), (OFE_\w+), (.*)\)\s*$', (SRC / "sa_ofsounds.inc").read_text(),
                         re.M):
        tmpl[m.group(1)] = (m.group(3), [float(x.rstrip("f")) for x in m.group(4).split(",")])
    return tmpl


def an_patch(d):
    p = d["pre"]
    e, eng = p["e"], d["eng"]
    a, dc, s, r = env(p)
    w1 = w2 = 0
    tune2, det, mix2, noise, cut, res, drv = 0.0, 0.0, 0.5, 0.0, 2000.0, 0.15, 0.0
    if eng == 0:                                      # ANALOG: WAVE DTN MIX NOIS CUT RES DRV KTR
        wv = e[0]
        w1 = w2 = {0: 0, 1: 1, 2: 2, 3: 3, 4: 1}.get(wv, 0)
        if wv == 5:                                   # SYNC: two saws, the second an octave and a fifth up
            tune2 = 19.0
        if wv == 6:                                   # SUB: a saw over a square an octave down
            w2, tune2 = 1, -12.0
        det, mix2, noise = float(e[1]), e[2] / 127.0, e[3] * 200 / 32767.0
        cut, res, drv = cut_hz(e[4]), res_of(e[5]), (e[6] / 64.0) / 3.0
    elif eng == 6:                                    # TRIO: WAVE INT2 INT3 DTN MODE CUT RES PW
        name = ["SAW3", "PLS3", "PPT", "SST", "TRI3", "S&T", "P&S", "P+N", "NOIS", "SYNC", "SYNCP", "SYNC3", "RING",
                "RING3", "R+S", "R+SP"][e[0] % 16]
        w1 = 1 if name.startswith("P") else 2 if name.startswith("TRI") else 0
        w2 = 2 if name in ("PPT", "SST", "S&T") else 1 if name in ("P&S", "PLS3") else w1
        tune2, det, mix2 = float(e[1]), float(e[3]), 0.6
        noise = 0.4 if "N" in name and name != "SYNC" else 0.0
        cut, res = cut_hz(e[5]), res_of(e[6])
    elif eng == 2:                                    # PHASE: WAVE WAVE2 DCW ENV DTN LINE SUB FOLD (CZ)
        w1 = 1 if e[0] in (1, 2, 4) else 0
        w2 = 1 if e[1] in (2, 3, 5) else w1
        det, mix2 = float(e[4]) * 0.3, 0.5 if e[1] else 0.0
        cut = 120.0 * 2 ** (e[2] / 127 * 7)           # DCW: how far the phase bends, the brightness
        res, drv = 0.1, e[7] / 127.0 * 0.6
        if e[6]:
            tune2, mix2 = -12.0, e[6] / 127.0
    elif eng == 3:                                    # LOFI: CHIP WAVE DUTY CRSH SWP VIB ARP TONE
        w1 = w2 = {0: 1, 1: 2, 2: 0, 3: 1, 4: 2}.get(e[1], 1)
        noise = 0.8 if e[1] == 3 else 0.0
        mix2, cut, res, drv = 0.0, cut_hz(40 + e[7] * 87 // 127), 0.05, e[3] / 127.0 * 0.5
    elif eng == 11:                                   # NOISE: MODE COLR FREQ RES TRK DENS DRFT CRSH
        mix2, noise = 0.0, 0.9
        cut, res = cut_hz(e[2]), res_of(e[3])
    fenv = max(0, p["fenv"]) * 0.0713
    drv = min(1.0, drv + max(0, p["fx"][0]) / 127.0 * 0.5)
    gl = t_s(d["glide"]) if d["glide"] > 0 else 0.0
    f = [tune2, det, mix2, noise, cut, res, fenv, a, dc, s, r, a, dc, s, r, drv, gl, 0.0, 0.0, 0.0]
    return "OFE_AN", [w1, w2, 0], f


def templated(d, tmpl):
    eng, role, name = d["eng"], d["role"], d["name"]
    pick = {4: "GRAND PIANO", 7: "ORGAN BARS",
            5: "VOWEL LEAD" if role == "L" else "CHOIR",
            8: "GLASS DUST" if role == "F" else "CLOUD PAD",
            9: "VIBES" if role == "P" else "NYLON"}.get(eng)
    if eng == 12:
        n = name.upper()
        pick = "FM SLAP" if "SLAP" in n else "DEEP FM" if role == "B" and ("GROWL" in n or "DEEP" in n) else \
            "FM BASS" if role == "B" else "HARD KEYS FM" if role == "K" else "E PIANO"
    e, v = tmpl[pick]
    v = list(v)
    p = d["pre"]
    if p is not None:                                 # its own envelope onto the template's amp envelope
        a, dc, s, r = env(p)
        if e == "OFE_FM":
            v[3 + 17], v[3 + 18] = a, r
        elif e == "OFE_WT":
            v[3 + 9], v[3 + 10], v[3 + 11], v[3 + 12] = a, dc, s, r
        elif e == "OFE_AN":
            v[3 + 11], v[3 + 12], v[3 + 13], v[3 + 14] = a, dc, s, r
        elif e == "OFE_PM":
            v[3 + 5] = r
    return e, [int(x) for x in v[:3]], v[3:], pick


def fmt(x):
    s = repr(float(x))
    return (s if "e" in s or "." in s else s + ".0") + "f"


def main():
    tmpl = ofs_lines()
    names = set(tmpl)
    rows = []
    for d in sounds():
        if d["name"] in names:
            raise SystemExit(f"{d['name']}: an Overfall sound has that name")
        if d["eng"] in (0, 2, 3, 6, 11):
            e, b, f = an_patch(d)
            how = "translated"
        else:
            e, b, f, pick = templated(d, tmpl)
            how = f"after {pick}"
        eng = [k for k, v in ENG.items() if v == d["eng"]][0][4:]
        rows.append(f'OFSX("{d["name"]}", {d["role"]}, {d["voice"]}, {d["glide"]}, {d["vib"]}, {d["wide"]}, '
                    f'{d["rev"]}, {d["dly"]}, {e}, {b[0]}, {b[1]}, {b[2]}, ' + ", ".join(fmt(x) for x in f) +
                    f")   /* {eng}: {how} */")
    OUT.write_text("/* SPDX-License-Identifier: GPL-3.0-only */\n/* Sardine's sounds (Felucca's engines, retired) as "
                   "OVERFALL patches, generated by tools/gen_sardine_ports.py:\n * OFSX(name, role, voice, glide, vib, "
                   "wide, rev, dly, then the patch as sa_ofsounds.inc). Do not edit: run the tool. */\n" +
                   "\n".join(rows) + "\n")
    print(len(rows), "sounds")


if __name__ == "__main__":
    main()
