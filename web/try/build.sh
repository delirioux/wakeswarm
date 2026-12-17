#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# the browser version's WebAssembly: web/try/build.sh OUT.wasm (clang with the wasm32 target, lld)
set -e
cd "$(dirname "$0")"
clang --target=wasm32 -O2 -nostdlib -ffreestanding -fno-builtin -Wno-unused-function -Wl,--no-entry -Wl,--strip-all \
  -Wl,-z,stack-size=65536 -o "$1" ws_wasm.c
