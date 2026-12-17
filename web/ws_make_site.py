#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Make WakeSwarm's site (GitHub Pages, .github/workflows/firmware.yml):

  index.html                 the start page; before the first release it points to the test build
  dev/index.html             the test build's page
  dev/install/index.html     its installer (web/wakeswarm_installer.html with fm1pkg.js and fm1ota.js inlined)
  dev/try/index.html         the browser version (web/try/), with its WebAssembly inlined
  dev/firmware/*.fwsc        its package, with the licences it needs (LICENSE, LICENSING.md, LICENSES/)

  web/ws_make_site.py build/felucca.fwsc COMMIT OUT_DIR
After Overfall FM's web/sa_make_site.py (delirioux) and Felucca's web/make_site.py (Leo Kuroshita)."""
import base64
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent


def strip_module(p):
    src = re.sub(r"^export\s+", "", (HERE / p).read_text(encoding="utf-8"), flags=re.M)
    return re.sub(r"^import .*?;\n", "", src, flags=re.M)


def define(path, name):
    return re.search(rf'#define {name} "([^"]*)"', (ROOT / path).read_text(encoding="utf-8"))[1]


def product_of(raw):                                # (fm1pkg.js productOf: a marker byte after each of 20 blocks)
    return "".join(chr((m - i - 1) & 0xFF) for i in range(20) if (m := raw[i * 0x30 + 0x2F]) != 0x7D)


def page(up, body):
    return f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>WakeSwarm</title><link rel="icon" href="{up}wakeswarm-logo.png">
<style>
  :root {{ color-scheme: dark; }}
  body {{ margin: 0; background: #05050B; color: #EEEAF7; font: 16px/1.6 -apple-system, BlinkMacSystemFont, "Segoe UI", Arial, sans-serif; }}
  main {{ max-width: 540px; margin: 0 auto; padding: 32px 16px; text-align: center; }}
  img {{ width: 400px; max-width: 100%; height: auto; }}
  a {{ color: #B79BFF; }}
  .b {{ display: inline-block; margin: 8px; padding: 10px 22px; border-radius: 6px; background: #B79BFF; color: #05050B; font-weight: 600; text-decoration: none; }}
  small {{ display: block; margin-top: 28px; color: #A3A3C4; }}
</style></head>
<body><main><h1><img src="{up}wakeswarm-logo.png" alt="WakeSwarm"></h1>
<p>Play a chord and wake the swarm. A living synth for the M-VAVE FM-1 that plays along with you.</p>
{body}
<small>GPL-3.0, no warranty. <a href="https://github.com/delirioux/wakeswarm">Source</a>. On Felucca by Leo Kuroshita, Hügelton
Instruments. Not affiliated with M-VAVE.</small></main></body></html>
"""


def main(pkg, commit, out):
    raw, out = Path(pkg).read_bytes(), Path(out)
    product = product_of(raw)
    if product != "FM-1_47925379" or b"FELUCCA-LOADER-1" not in raw:
        raise SystemExit(f"{pkg}: not WakeSwarm's package ({product!r}), or not Felucca's loader")
    version = define("firmware/src/ws_version.h", "WS_VERSION")
    dev = out / "dev"
    (dev / "install").mkdir(parents=True, exist_ok=True)
    (dev / "firmware").mkdir(exist_ok=True)
    name = f"wakeswarm-{version}-dev-{commit}.fwsc"
    shutil.copy(pkg, dev / "firmware" / name)
    for f in ("LICENSE", "LICENSING.md"):
        shutil.copy(ROOT / f, dev / "firmware" / f)
    shutil.copytree(ROOT / "LICENSES", dev / "firmware/LICENSES", dirs_exist_ok=True)
    for d in (out, dev):
        shutil.copy(ROOT / "assets/logo.png", d / "wakeswarm-logo.png")
    meta = json.dumps({"version": f"{version} (dev-{commit})", "felucca": define("firmware/src/felucca.c", "FELUCCA_VERSION"),
                       "product": product, "pkg": "../firmware/" + name})
    html = (HERE / "wakeswarm_installer.html").read_text(encoding="utf-8")
    for mark, text in (("/*LIB*/", strip_module("fm1pkg.js") + "\n" + strip_module("fm1ota.js")), ("/*META*/", meta)):
        if html.count(mark) != 1:
            raise SystemExit(f"installer: {mark} is not there once")
        html = html.replace(mark, text)
    (dev / "install/index.html").write_text(html, encoding="utf-8")
    (dev / "try").mkdir(exist_ok=True)
    shutil.copytree(HERE / "try/fonts", dev / "try/fonts", dirs_exist_ok=True)
    wasm = out / "ws.wasm"
    subprocess.run(["sh", str(HERE / "try/build.sh"), str(wasm.resolve())], check=True)
    panel = (HERE / "try/index.html").read_text(encoding="utf-8")
    (dev / "try/index.html").write_text(panel.replace("/*WASM*/", base64.b64encode(wasm.read_bytes()).decode()), encoding="utf-8")
    wasm.unlink()
    cheat = '<p><a href="https://github.com/delirioux/wakeswarm/blob/dev/docs/CHEATSHEET.md">Cheat sheet</a></p>'
    (dev / "index.html").write_text(page("", f'<p>Test build {version} ({commit}).</p><a class="b" href="try/">Try it here</a><a class="b" href="install/">Install</a>' + cheat),
                                    encoding="utf-8")
    (out / "index.html").write_text(page("", '<p>Not released yet: it is being tested on the FM-1.</p><a class="b" href="dev/try/">Try it '
                                         'here</a><a class="b" href="dev/install/">Install the test build</a>'), encoding="utf-8")
    print(f"site: {out}, {name}")


if __name__ == "__main__":
    main(*sys.argv[1:4])
