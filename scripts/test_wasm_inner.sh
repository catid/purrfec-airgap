#!/usr/bin/env bash
# Run after build_wasm.sh with the same Bobcat and WASI toolchain.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
dir="${1:-$root/build/wasm}"
bobcat="${AIRGAP_BOBCAT_DIR:-$root/build/_deps/bobcat-src}"
cxx="${CXX:-clang++}"
sysroot="${WASI_SYSROOT:-${WASI_SDK_PATH:-/opt/wasi-sdk}/share/wasi-sysroot}"
for mode in scalar simd128; do
  objs="$dir/_obj_$mode"
  "$cxx" --target=wasm32-wasi --sysroot="$sysroot" -O2 -std=c++20 -fno-exceptions -fno-rtti \
    -DAIRGAP_WASM_TBCC=1 -DBOBCAT_STATIC -I"$bobcat/include" -nostartfiles \
    -Wl,--no-entry,--export=check_inner,--stack-first,-z,stack-size=262144 \
    "$root/tests/airgap_wasm_inner.cpp" "$objs/bc_api.o" "$objs/bc_$mode.o" "$objs/wasi_stubs.o" \
    -o "$objs/inner.wasm"
  node -e '
    const mod = new WebAssembly.Module(require("node:fs").readFileSync(process.argv[1]));
    const err = new WebAssembly.Instance(mod).exports.check_inner();
    if (err) throw Error("Inner decoder mismatch at line " + err);
    console.log(process.argv[1] + " passed 192 comparisons");
  ' "$objs/inner.wasm"
done
