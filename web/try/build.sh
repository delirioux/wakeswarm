#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# the browser version's WebAssembly: web/try/build.sh OUT.wasm (clang with the wasm32 target, lld)
set -e
cd "$(dirname "$0")"
[ -f ../../build/gen/sa_ofwt.h ] || { mkdir -p ../../build/gen; python3 ../../tools/gen_of_wavetables.py ../../build/gen/sa_ofwt.h; }
clang --target=wasm32 -O2 -nostdlib -ffreestanding -fno-builtin -I../../build/gen -Wno-unused-function -Wl,--no-entry -Wl,--strip-all \
  -Wl,-z,stack-size=65536 -o "$1" ws_wasm.c
