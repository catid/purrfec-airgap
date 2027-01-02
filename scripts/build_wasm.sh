#!/usr/bin/env bash
# purrfec-airgap (AIRGAP_1.0) — Freestanding Zero-Import Pure-Continuous WebAssembly Builder
# Builds:
#   <out_dir>/purrfec_airgap_simd128.wasm  (W3C WebAssembly SIMD128, <= 220 KiB Brotli, 0 imports)
#   <out_dir>/purrfec_airgap_scalar.wasm   (Portable wasm32 scalar fallback, <= 180 KiB Brotli, 0 imports)
#
# Usage: scripts/build_wasm.sh [out_dir]
# Set WASM_RELAXED_SIMD=ON for an additional *_relaxed_simd128.wasm.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
OUT_DIR="${1:-${REPO_ROOT}/build/wasm}"
mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

if [[ -n "${AIRGAP_WIREHAIR_DIR:-}" ]]; then
  WIREHAIR_DIR="${AIRGAP_WIREHAIR_DIR}"
elif [[ -d "${REPO_ROOT}/../wirehair" ]]; then
  WIREHAIR_DIR="${REPO_ROOT}/../wirehair"
elif [[ -d "${REPO_ROOT}/build/_deps/wirehair-src" ]]; then
  WIREHAIR_DIR="${REPO_ROOT}/build/_deps/wirehair-src"
else
  echo "ERROR: WIREHAIR_DIR not found (set AIRGAP_WIREHAIR_DIR or run CMake FetchContent first)." >&2
  exit 1
fi
WIREHAIR_DIR="$(cd "${WIREHAIR_DIR}" && pwd)"

if [[ -n "${AIRGAP_BOBCAT_DIR:-}" ]]; then
  BOBCAT_DIR="${AIRGAP_BOBCAT_DIR}"
elif [[ -d "${REPO_ROOT}/../bobcat" ]]; then
  BOBCAT_DIR="${REPO_ROOT}/../bobcat"
elif [[ -d "${REPO_ROOT}/build/_deps/bobcat-src" ]]; then
  BOBCAT_DIR="${REPO_ROOT}/build/_deps/bobcat-src"
else
  echo "ERROR: BOBCAT_DIR not found (set AIRGAP_BOBCAT_DIR or run CMake FetchContent first)." >&2
  exit 1
fi
BOBCAT_DIR="$(cd "${BOBCAT_DIR}" && pwd)"

if [[ -z "${WASI_SYSROOT:-}" ]]; then
  if [[ -n "${WASI_SDK_PATH:-}" && -d "${WASI_SDK_PATH}/share/wasi-sysroot" ]]; then
    WASI_SYSROOT="${WASI_SDK_PATH}/share/wasi-sysroot"
  elif [[ -d "/opt/wasi-sdk/share/wasi-sysroot" ]]; then
    WASI_SYSROOT="/opt/wasi-sdk/share/wasi-sysroot"
  elif [[ -d "/usr/share/wasi-sysroot" ]]; then
    WASI_SYSROOT="/usr/share/wasi-sysroot"
  else
    echo "ERROR: WASI_SYSROOT not found (set WASI_SYSROOT or WASI_SDK_PATH)." >&2
    exit 1
  fi
fi

CLANG_BIN="${CC:-}"
CLANGXX_BIN="${CXX:-}"
if [[ -z "${CLANG_BIN}" ]]; then
  for cand in clang-20 clang-19 clang-18 clang; do
    if command -v "${cand}" >/dev/null 2>&1; then CLANG_BIN="${cand}"; break; fi
  done
fi
if [[ -z "${CLANGXX_BIN}" ]]; then
  for cand in clang++-20 clang++-19 clang++-18 clang++; do
    if command -v "${cand}" >/dev/null 2>&1; then CLANGXX_BIN="${cand}"; break; fi
  done
fi
if [[ -z "${CLANG_BIN}" || -z "${CLANGXX_BIN}" ]]; then
  echo "ERROR: clang / clang++ with wasm32 target support not found." >&2
  exit 1
fi

RES_ARGS=()
if [[ -n "${WASM_CLANG_RESOURCE_DIR:-}" && -d "${WASM_CLANG_RESOURCE_DIR}" ]]; then
  RES_ARGS+=("-resource-dir=${WASM_CLANG_RESOURCE_DIR}")
elif [[ -n "${WASI_CLANG_RESOURCE_DIR:-}" && -d "${WASI_CLANG_RESOURCE_DIR}" ]]; then
  RES_ARGS+=("-resource-dir=${WASI_CLANG_RESOURCE_DIR}")
fi

JOBS="${JOBS:-8}"
GEN_DIR="${OUT_DIR}/_gen"
rm -rf "${GEN_DIR}" "${OUT_DIR}/_obj_simd128" "${OUT_DIR}/_obj_scalar"
mkdir -p "${GEN_DIR}"
trap 'rm -rf "${GEN_DIR}"' EXIT

# Freestanding WASI 0-import syscall stubs for libc / dlmalloc
cat > "${GEN_DIR}/wasi_freestanding_stubs.c" << 'STUBEOF'
#include <stdint.h>

__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_fd_close(int32_t fd) {
  (void)fd;
  return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_fd_seek(
    int32_t fd, int64_t off, int32_t whence, int32_t newoff_ptr) {
  (void)fd; (void)off; (void)whence; (void)newoff_ptr;
  return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_fd_write(
    int32_t fd, int32_t iovs, int32_t iovs_len, int32_t nwritten_ptr) {
  (void)fd; (void)iovs; (void)iovs_len;
  if (nwritten_ptr) *(uint32_t *)(uintptr_t)nwritten_ptr = 0u;
  return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_fd_read(
    int32_t fd, int32_t iovs, int32_t iovs_len, int32_t nread_ptr) {
  (void)fd; (void)iovs; (void)iovs_len;
  if (nread_ptr) *(uint32_t *)(uintptr_t)nread_ptr = 0u;
  return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_environ_sizes_get(
    int32_t c_ptr, int32_t b_ptr) {
  if (c_ptr) *(uint32_t *)(uintptr_t)c_ptr = 0u;
  if (b_ptr) *(uint32_t *)(uintptr_t)b_ptr = 0u;
  return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_environ_get(int32_t e, int32_t b) {
  (void)e; (void)b;
  return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_clock_time_get(
    int32_t id, int64_t prec, int32_t t_ptr) {
  (void)id; (void)prec;
  if (t_ptr) *(uint64_t *)(uintptr_t)t_ptr = 0ULL;
  return 0;
}
__attribute__((weak)) _Noreturn void __imported_wasi_snapshot_preview1_proc_exit(int32_t code) {
  (void)code;
  __builtin_trap();
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_sched_yield(void) {
  return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_poll_oneoff(
    int32_t in_ptr, int32_t out_ptr, int32_t nsubscriptions, int32_t *nevents) {
  (void)in_ptr; (void)out_ptr; (void)nsubscriptions;
  if (nevents) *nevents = 0;
  return 0;
}
STUBEOF

# Use the same optimization level for every object when benchmarking.
common_opt=-Oz
scalar_opt=-Os
if [[ "${AIRGAP_WASM_O3:-OFF}" == ON ]]; then
  common_opt=-O3
  scalar_opt=-O3
fi

COMMON_FLAGS=(
  --target=wasm32-wasi
  "--sysroot=${WASI_SYSROOT}"
  ${RES_ARGS[@]+"${RES_ARGS[@]}"}
  "$common_opt"
  -fstack-usage
  -DNDEBUG
  -fno-exceptions
  -fno-lto
  -fno-math-errno
  -ffunction-sections
  -fdata-sections
  -fvisibility=hidden
  -mno-relaxed-simd
)

HOT_FLAGS=(
  --target=wasm32-wasi
  "--sysroot=${WASI_SYSROOT}"
  ${RES_ARGS[@]+"${RES_ARGS[@]}"}
  -O3
  -fstack-usage
  -DNDEBUG
  -fno-exceptions
  -fno-lto
  -fno-math-errno
  -ffunction-sections
  -fdata-sections
  -fvisibility=hidden
  -mno-relaxed-simd
)

EXPORT_FLAGS=(-Wl,--export=malloc -Wl,--export=free)
while IFS= read -r raw_sym; do
  sym="${raw_sym#_}"
  sym="${sym//[[:space:]]/}"
  if [[ -n "${sym}" ]]; then
    EXPORT_FLAGS+=("-Wl,--export=${sym}")
  fi
done < "${REPO_ROOT}/src/airgap.exports"

build_variant() {
  local mode="$1" simd_flag=-mno-relaxed-simd
  [[ "$mode" == relaxed_simd128 ]] && simd_flag=-mrelaxed-simd
  local objdir="${OUT_DIR}/_obj_${mode}"
  local out_wasm="${OUT_DIR}/purrfec_airgap_${mode}.wasm"
  mkdir -p "${objdir}"

  local wirehair_defs=(-DWIREHAIR_STATIC)
  local airgap_defs=(-DAIRGAP_STATIC)
  local airgap_inc=(-I"${REPO_ROOT}/include" -I"${REPO_ROOT}/src" -I"${WIREHAIR_DIR}/include" -I"${BOBCAT_DIR}/include")
  local bobcat_defs=(-DBOBCAT_BUILDING -DBOBCAT_STATIC -DBOBCAT_HAS_WASM32=1 -DBOBCAT_HAS_TU_TARGET_FLAGS=1
                     -DBOBCAT_MAX_BLOCK=256
                     -fno-strict-aliasing -fno-vectorize -fno-slp-vectorize)
  local bc_kernel="${BOBCAT_DIR}/src/fec/bobcat_fec_scalar.cpp"
  local bc_api_defs=()
  if [[ "${mode}" != scalar ]]; then
    # Bulk memory avoids libc calls for tile copies and clearing per-frame buffers.
    wirehair_defs+=(-DWH3_BUILD_WASM_SIMD128=1 -mbulk-memory)
    airgap_defs+=(-DAIRGAP_HAS_WASM_SIMD128=1 -mbulk-memory)
    bobcat_defs+=(-DBOBCAT_HAS_FEC_WASM_SIMD128=1 -mbulk-memory)
    bc_kernel="${BOBCAT_DIR}/src/fec/bobcat_fec_wasm_simd128.inl"
    bc_api_defs+=(-DBOBCAT_WASM_ONLY -ffreestanding -nostdlibinc -nostdinc++)
  fi

  local pids=()
  run_bg() {
    "$@" &
    pids+=("$!")
    if [[ "${#pids[@]}" -ge "${JOBS}" ]]; then
      wait "${pids[0]}"
      pids=("${pids[@]:1}")
    fi
  }

  # 1. Freestanding WASI stubs (1 TU)
  run_bg "${CLANG_BIN}" "${COMMON_FLAGS[@]}" -std=c11 -mno-simd128 \
    -c "${GEN_DIR}/wasi_freestanding_stubs.c" -o "${objdir}/wasi_stubs.o"

  # 2. Wirehair V3 outer rateless fountain (4 scalar + 1 SIMD128 TUs)
  for wu in wh3_c_api wh3_pencil_solver wh3_prf kernels/wh3_kernels_scalar; do
    run_bg "${CLANGXX_BIN}" "${COMMON_FLAGS[@]}" -std=c++20 -fno-rtti -mno-simd128 \
      "${wirehair_defs[@]}" -I"${WIREHAIR_DIR}/include" -I"${WIREHAIR_DIR}/codec" -I"${WIREHAIR_DIR}/codec/v3" \
      -c "${WIREHAIR_DIR}/codec/v3/${wu}.cpp" -o "${objdir}/wh3_${wu//\//_}.o"
  done
  if [[ "${mode}" != scalar ]]; then
    run_bg "${CLANGXX_BIN}" "${HOT_FLAGS[@]}" -std=c++20 -fno-rtti -msimd128 "$simd_flag" \
      "${wirehair_defs[@]}" -I"${WIREHAIR_DIR}/include" -I"${WIREHAIR_DIR}/codec" -I"${WIREHAIR_DIR}/codec/v3" \
      -c "${WIREHAIR_DIR}/codec/v3/kernels/wh3_kernels_wasm_simd128.cpp" -o "${objdir}/wh3_simd128.o"
  fi

  # 3. Bobcat 2.0.0 tail-biting inner FEC.
  run_bg "${CLANGXX_BIN}" "${HOT_FLAGS[@]}" -std=c++20 -fno-rtti -mno-simd128 \
    "${bobcat_defs[@]}" -I"${BOBCAT_DIR}/include" -I"${BOBCAT_DIR}/src/fec" \
    "${bc_api_defs[@]}" -c "${BOBCAT_DIR}/src/fec/api.cpp" -o "${objdir}/bc_api.o"
  if [[ "${mode}" != scalar ]]; then
    run_bg "${CLANGXX_BIN}" "${HOT_FLAGS[@]}" -std=c++20 -fno-rtti -msimd128 "$simd_flag" \
      "${bobcat_defs[@]}" -I"${BOBCAT_DIR}/include" -I"${BOBCAT_DIR}/src/fec" \
      -x c++ -c "${bc_kernel}" -o "${objdir}/bc_simd128.o"
  else
    # Limit inlining in the scalar decoder to keep the fallback below 180 KiB.
    run_bg "${CLANGXX_BIN}" "${HOT_FLAGS[@]}" "$scalar_opt" -std=c++20 -fno-rtti -mno-simd128 \
      "${bobcat_defs[@]}" -I"${BOBCAT_DIR}/include" -I"${BOBCAT_DIR}/src/fec" \
      -c "${bc_kernel}" -o "${objdir}/bc_scalar.o"
  fi

  # 4. purrfec-airgap Pure-Continuous AIRGAP_1.0 (5 scalar + 1 SIMD128 TUs)
  for au in airgap_common airgap_sender; do
    run_bg "${CLANGXX_BIN}" "${COMMON_FLAGS[@]}" -std=c++20 -fno-rtti -mno-simd128 \
      "${airgap_defs[@]}" "${airgap_inc[@]}" \
      -c "${REPO_ROOT}/src/${au}.cpp" -o "${objdir}/airgap_${au//\//_}.o"
  done
  local ag_hot_flags=("${HOT_FLAGS[@]}")
  if [[ "${mode}" == "scalar" ]]; then
    ag_hot_flags=("${COMMON_FLAGS[@]}")
  fi
  for au in airgap_receiver airgap_continuous kernels/airgap_kernels_scalar; do
    local scan_flags=(-mno-simd128)
    if [[ "$mode" == relaxed_simd128 && "$au" == airgap_continuous ]]; then
      scan_flags=(-msimd128 -DAIRGAP_WASM_SCAN=1 -fno-vectorize -fno-slp-vectorize)
    fi
    run_bg "${CLANGXX_BIN}" "${ag_hot_flags[@]}" -std=c++20 -fno-rtti "${scan_flags[@]}" \
      "${airgap_defs[@]}" "${airgap_inc[@]}" \
      -c "${REPO_ROOT}/src/${au}.cpp" -o "${objdir}/airgap_${au//\//_}.o"
  done
  if [[ "${mode}" != scalar ]]; then
    run_bg "${CLANGXX_BIN}" "${HOT_FLAGS[@]}" -std=c++20 -fno-rtti -msimd128 "$simd_flag" \
      "${airgap_defs[@]}" "${airgap_inc[@]}" \
      -c "${REPO_ROOT}/src/kernels/airgap_kernels_wasm_simd128.cpp" -o "${objdir}/airgap_k_wasm_simd128.o"
  fi

  for pid in "${pids[@]}"; do
    wait "${pid}"
  done

  "${CLANGXX_BIN}" --target=wasm32-wasi "--sysroot=${WASI_SYSROOT}" ${RES_ARGS[@]+"${RES_ARGS[@]}"} \
    "$common_opt" -fno-exceptions -fno-rtti -nostartfiles \
    -Wl,--no-entry -Wl,--gc-sections -Wl,--strip-all -Wl,--compress-relocations \
    -Wl,--stack-first -Wl,-z,stack-size=262144 \
    "${EXPORT_FLAGS[@]}" \
    "${objdir}"/*.o \
    -o "${out_wasm}"

  if [[ -n "${WASM_OPT:-}" && -x "${WASM_OPT}" ]]; then
    local wopt_flags=(-O3 --enable-bulk-memory --enable-sign-ext --enable-mutable-globals --enable-nontrapping-float-to-int)
    [[ "${mode}" != scalar ]] && wopt_flags+=(--enable-simd)
    [[ "$mode" == relaxed_simd128 ]] && wopt_flags+=(--enable-relaxed-simd)
    "${WASM_OPT}" "${wopt_flags[@]}" "${out_wasm}" -o "${out_wasm}"
  elif command -v wasm-opt >/dev/null 2>&1; then
    local wopt_flags=(-O3 --enable-bulk-memory --enable-sign-ext --enable-mutable-globals --enable-nontrapping-float-to-int)
    [[ "${mode}" != scalar ]] && wopt_flags+=(--enable-simd)
    [[ "$mode" == relaxed_simd128 ]] && wopt_flags+=(--enable-relaxed-simd)
    wasm-opt "${wopt_flags[@]}" "${out_wasm}" -o "${out_wasm}"
  fi
  local sz
  sz="$(wc -c < "${out_wasm}")"
  echo "[build_wasm] Built ${out_wasm} (${sz} bytes)"
}

build_variant simd128
build_variant scalar

if [[ "${WASM_RELAXED_SIMD:-OFF}" == ON ]]; then
  build_variant relaxed_simd128
fi
