#!/usr/bin/env bash
# purrfec-airgap (AIRGAP_1.0) — Freestanding Zero-Import WebAssembly Builder
# Builds:
#   <out_dir>/purrfec_airgap_simd128.wasm  (W3C WebAssembly SIMD128, < 300 KiB)
#   <out_dir>/purrfec_airgap_scalar.wasm   (Portable wasm32 scalar fallback)
#
# Usage: scripts/build_wasm.sh [out_dir]
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
OUT_DIR="${1:-${REPO_ROOT}/build/wasm}"
mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

CARACAL_DIR="${AIRGAP_CARACAL_DIR:-${REPO_ROOT}/../caracal}"
BOBCAT_DIR="${AIRGAP_BOBCAT_DIR:-${REPO_ROOT}/../bobcat}"
WIREHAIR_DIR="${AIRGAP_WIREHAIR_DIR:-${REPO_ROOT}/../wirehair}"

for dep_var in CARACAL_DIR BOBCAT_DIR WIREHAIR_DIR; do
  dep_path="${!dep_var}"
  if [[ ! -d "${dep_path}" ]]; then
    echo "ERROR: ${dep_var} directory not found at '${dep_path}' (set AIRGAP_${dep_var})." >&2
    exit 1
  fi
done
CARACAL_DIR="$(cd "${CARACAL_DIR}" && pwd)"
BOBCAT_DIR="$(cd "${BOBCAT_DIR}" && pwd)"
WIREHAIR_DIR="$(cd "${WIREHAIR_DIR}" && pwd)"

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
mkdir -p "${GEN_DIR}/ldpc"
trap 'rm -rf "${GEN_DIR}"' EXIT

# 1. Freestanding WASI 0-import syscall stubs for libc / dlmalloc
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

# 2. Stub unreachable Caracal nested CMS M1/M3 entrypoints (purrfec-airgap uses CARACAL_FAR strictly)
cat > "${GEN_DIR}/caracal_cms_stubs.cpp" << 'CMSEOF'
#include "nested/types.hpp"

int cms_ink(cms_print print, int id, double u, double v) {
  (void)print; (void)id; (void)u; (void)v;
  return -1;
}
size_t cms_workspace_size(int width, int height) {
  (void)width; (void)height;
  return 64u;
}
int cms_detect(const cms_config *cfg, void *scratch, size_t bytes,
               const uint8_t *image, int width, int height, int stride,
               cms_detection *out) {
  (void)cfg; (void)scratch; (void)bytes; (void)image;
  (void)width; (void)height; (void)stride; (void)out;
  return -1;
}
int cms_coarse(const int8_t samples[64], cms_backend backend, cms_score *out) {
  (void)samples; (void)backend; (void)out;
  return -1;
}
int cms_available(cms_backend backend) {
  return (backend == CARACAL_SCALAR || backend == CARACAL_WASM_SIMD128) ? 1 : 0;
}

#if __has_include("../caracal_sc2.hpp")
#include "../caracal_sc2.hpp"
namespace caracal {
int sc2_ink(int, double, double, double) noexcept { return -1; }
caracal_status_t sc2_render_gray(const caracal_render_options_t *, uint8_t *, int, size_t) noexcept {
  return CARACAL_INVALID_ARGUMENT;
}
caracal_status_t sc2_render_svg(const caracal_render_options_t *, char *, size_t, size_t *) noexcept {
  return CARACAL_INVALID_ARGUMENT;
}
int sc2_detect_one(const caracal_config_t &, const caracal_camera_t &, caracal_workspace_t,
                   const uint8_t *, int, int, int, caracal_detection_t &, double *) noexcept {
  return -1;
}
int sc2_extract_points(const caracal_config_t &, caracal_workspace_t, const uint8_t *, int, int, int,
                       const caracal_detection_t &, caracal_point_t *, int) noexcept {
  return -1;
}
} // namespace caracal
#endif
CMSEOF

# 3. Generate trimmed Bobcat LDPC ParentId==15 (C2_1024_2048) table for WASM (< 300 KiB budget)
python3 - "${BOBCAT_DIR}/src/ldpc/graphs_data.inc" "${GEN_DIR}/ldpc/graphs_data.inc" << 'PYEOF'
import re
import sys
from pathlib import Path

src = Path(sys.argv[1]).read_text(encoding="utf-8")

def extract_ints(array_name: str) -> list[int]:
    m = re.search(rf"{array_name}\s*\[[^\]]+\]\s*=\s*\{{(.*?)\}};", src, flags=re.S)
    if not m:
        raise RuntimeError(f"Missing {array_name}")
    return [int(tok.rstrip("uULL"), 0) for tok in re.findall(r"0x[0-9a-fA-F]+u*|\d+u*", m.group(1))]

cols = extract_ints("kLdpcCheckCols")
roff = extract_ints("kLdpcRowOffsets")

# ParentId 15 in Bobcat graphs_data.inc: n=2048, k=1024, m=1024, max_deg=14, edges=8923, roff=2112, eoff=18210
p15_roff = roff[2112 : 2112 + 1025]
p15_cols = cols[18210 : 18210 + 8923]
if len(p15_roff) != 1025 or p15_roff[0] != 0 or p15_roff[-1] != 8923 or len(p15_cols) != 8923:
    raise RuntimeError("Unexpected ParentId 15 slice geometry")

new_roff = [0, 2] + p15_roff
new_cols = [0, 1] + p15_cols + [0] * 8

out = []
out.append("// Trimmed WASM LDPC table retaining exact ParentId 15 (BOBCAT_LDPC_C2_1024_2048)\n")
out.append("static constexpr uint8_t kMsk80ColOrder[128] = {0};\n")
out.append(f"static constexpr uint16_t kLdpcCheckCols[{len(new_cols)}] = {{\n")
for i in range(0, len(new_cols), 16):
    out.append("  " + ", ".join(f"{v}u" for v in new_cols[i:i+16]) + ",\n")
out.append("};\n")
out.append(f"static constexpr uint32_t kLdpcRowOffsets[{len(new_roff)}] = {{\n")
for i in range(0, len(new_roff), 16):
    out.append("  " + ", ".join(f"{v}u" for v in new_roff[i:i+16]) + ",\n")
out.append("};\n")
out.append("static constexpr uint64_t kLdpcDenseGenWords[1] = {0ULL};\n")
out.append("""struct ParentGraphDesc {
  uint16_t n, k, m, max_row_deg;
  uint32_t num_edges, row_off_start, edge_start, dense_gen_off;
  uint8_t scale_num;
};
""")
out.append("static constexpr ParentGraphDesc kParentGraphs[17] = {\n")
out.append("  { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0xFFFFFFFFu, 0u },\n")
p_nk = {
    1: (174, 91), 2: (128, 80), 3: (128, 90), 4: (240, 101), 5: (240, 74),
    6: (128, 64), 7: (256, 128), 8: (512, 256), 9: (112, 56), 10: (224, 112),
    11: (256, 128), 12: (512, 256), 13: (504, 396), 14: (2580, 2064), 16: (8192, 4096),
}
for gid in range(1, 17):
    if gid == 15:
        out.append("  { 2048u, 1024u, 1024u, 14u, 8923u, 2u, 2u, 0xFFFFFFFFu, 7u },\n")
    else:
        n_v, k_v = p_nk[gid]
        out.append(f"  {{ {n_v}u, {k_v}u, 1u, 2u, 2u, 0u, 0u, 0xFFFFFFFFu, 7u }},\n")
out.append("};\n")
out.append("static constexpr uint64_t kFt8FoldedGenWords[1] = {0ULL};\n")
Path(sys.argv[2]).write_text("".join(out), encoding="utf-8")
PYEOF

# 4. Copy Bobcat WASM SIMD128 .inl TU stems to generated .cpp TUs
for stem in \
    "kernels/bobcat_kernels_wasm_simd128" \
    "golay/golay_kernels_wasm_simd128" \
    "tpc/tpc_kernels_wasm_simd128" \
    "rs1b/rs1b_kernels_wasm_simd128" \
    "ldpc/ldpc_kernels_wasm_simd128"; do
  mkdir -p "${GEN_DIR}/bobcat_simd/$(dirname "${stem}")"
  cp -f "${BOBCAT_DIR}/src/${stem}.inl" "${GEN_DIR}/bobcat_simd/${stem}.cpp"
done

# Collect exact 24 AIRGAP_1.0 C99 exports + malloc + free
EXPORT_FLAGS=()
while IFS= read -r sym; do
  sym="${sym%%#*}"
  sym="${sym//[[:space:]]/}"; sym="${sym#_}"
  if [[ -n "${sym}" ]]; then
    EXPORT_FLAGS+=("-Wl,--export=${sym}")
  fi
done < "${REPO_ROOT}/src/airgap.exports"
EXPORT_FLAGS+=("-Wl,--export=malloc" "-Wl,--export=free")

HOT_FLAGS=(
  --target=wasm32-wasi
  "--sysroot=${WASI_SYSROOT}"
  ${RES_ARGS[@]+"${RES_ARGS[@]}"}
  -O3
  -mbulk-memory
  -msign-ext
  -mnontrapping-fptoint
  -fno-exceptions
  -fno-lto
  -fno-math-errno
  -fvisibility=hidden
  -ffunction-sections
  -fdata-sections
  -mno-relaxed-simd
)

COMMON_FLAGS=(
  --target=wasm32-wasi
  "--sysroot=${WASI_SYSROOT}"
  ${RES_ARGS[@]+"${RES_ARGS[@]}"}
  -Oz
  -mbulk-memory
  -msign-ext
  -mnontrapping-fptoint
  -fno-exceptions
  -fno-lto
  -fno-math-errno
  -fvisibility=hidden
  -ffunction-sections
  -fdata-sections
  -mno-relaxed-simd
)

build_variant() {
  local mode="$1"
  local objdir="${OUT_DIR}/_obj_${mode}"
  local out_wasm="${OUT_DIR}/purrfec_airgap_${mode}.wasm"
  mkdir -p "${objdir}"

  local airgap_defs=("-DAIRGAP_BUILDING_DLL=1")
  local caracal_defs=()
  local wirehair_defs=()
  local bobcat_defs=(
    "-DBOBCAT_BUILDING=1"
    "-DBOBCAT_STATIC=1"
    "-DBOBCAT_HAS_TU_TARGET_FLAGS=1"
    "-DBOBCAT_HAS_WASM32=1"
  )

  if [[ "${mode}" == "simd128" ]]; then
    airgap_defs+=("-DAIRGAP_HAS_WASM_SIMD128=1")
    caracal_defs+=("-DCARACAL_WASM_SIMD128_ENABLED=1")
    wirehair_defs+=("-DWH3_COMPILED_WASM_SIMD128=1")
    bobcat_defs+=(
      "-DBOBCAT_HAS_KERNEL_WASM_SIMD128=1"
      "-DBOBCAT_HAS_GOLAY_KERNEL_WASM_SIMD128=1"
      "-DBOBCAT_HAS_TPC_WASM_SIMD128=1"
      "-DBOBCAT_HAS_RS1B_KERNEL_WASM_SIMD128=1"
      "-DBOBCAT_HAS_LDPC_WASM_SIMD128=1"
    )
  fi

  local pids=()
  run_bg() {
    "$@" &
    pids+=("$!")
    if (( ${#pids[@]} >= JOBS )); then
      wait "${pids[0]}"
      pids=("${pids[@]:1}")
    fi
  }

  # WASI 0-import stubs
  run_bg "${CLANG_BIN}" "${COMMON_FLAGS[@]}" -std=c99 -mno-simd128 \
    -c "${GEN_DIR}/wasi_freestanding_stubs.c" -o "${objdir}/wasi_stubs.o"

  # Caracal FAR / core TUs (scalar baseline) + CMS stub
  local caracal_tus=(api calibrate code detect fwht_scalar mesh pose position render)
  if [[ -f "${CARACAL_DIR}/src/caracal/blur.cpp" ]]; then
    caracal_tus+=(blur)
  fi
  for cu in "${caracal_tus[@]}"; do
    run_bg "${CLANGXX_BIN}" "${COMMON_FLAGS[@]}" -std=c++20 -fno-rtti -mno-simd128 \
      "${caracal_defs[@]}" -I"${CARACAL_DIR}/include" -I"${CARACAL_DIR}/src/caracal" \
      -c "${CARACAL_DIR}/src/caracal/${cu}.cpp" -o "${objdir}/caracal_${cu}.o"
  done
  run_bg "${CLANGXX_BIN}" "${COMMON_FLAGS[@]}" -std=c++20 -fno-rtti -mno-simd128 \
    "${caracal_defs[@]}" -I"${CARACAL_DIR}/include" -I"${CARACAL_DIR}/src/caracal" \
    -c "${GEN_DIR}/caracal_cms_stubs.cpp" -o "${objdir}/caracal_cms_stubs.o"
  if [[ "${mode}" == "simd128" ]]; then
    run_bg "${CLANGXX_BIN}" "${COMMON_FLAGS[@]}" -std=c++20 -fno-rtti -msimd128 \
      "${caracal_defs[@]}" -I"${CARACAL_DIR}/include" -I"${CARACAL_DIR}/src/caracal" \
      -c "${CARACAL_DIR}/src/caracal/fwht_wasm_simd128.cpp" -o "${objdir}/caracal_fwht_simd128.o"
  fi

  # Wirehair V3 TUs
  for wu in wh3_c_api wh3_pencil_solver wh3_prf kernels/wh3_kernels_scalar; do
    run_bg "${CLANGXX_BIN}" "${COMMON_FLAGS[@]}" -std=c++20 -fno-rtti -mno-simd128 \
      "${wirehair_defs[@]}" -I"${WIREHAIR_DIR}/include" -I"${WIREHAIR_DIR}/codec" -I"${WIREHAIR_DIR}/codec/v3" \
      -c "${WIREHAIR_DIR}/codec/v3/${wu}.cpp" -o "${objdir}/wh3_${wu//\//_}.o"
  done
  if [[ "${mode}" == "simd128" ]]; then
    run_bg "${CLANGXX_BIN}" "${HOT_FLAGS[@]}" -std=c++20 -fno-rtti -msimd128 \
      "${wirehair_defs[@]}" -I"${WIREHAIR_DIR}/include" -I"${WIREHAIR_DIR}/codec" -I"${WIREHAIR_DIR}/codec/v3" \
      -c "${WIREHAIR_DIR}/codec/v3/kernels/wh3_kernels_wasm_simd128.cpp" -o "${objdir}/wh3_simd128.o"
  fi

  # Bobcat v2.0 active codec TUs (core + verify + golay + tpc + rs1b + ldpc)
  for bu in \
      core/api core/commit core/dispatch \
      verify/api verify/calibration verify/posterior \
      kernels/bobcat_kernels_scalar \
      core/deferred/golay_short golay/api golay/dispatch golay/syndrome golay/turyn golay/golay_kernels_scalar \
      core/deferred/tpc tpc/dispatch tpc/engine tpc/tpc_kernels_scalar \
      core/deferred/rs1b rs1b/dispatch rs1b/engine rs1b/field rs1b/soft rs1b/rs1b_kernels_scalar \
      core/deferred/ldpc_hf ldpc/crc ldpc/dispatch ldpc/engine ldpc/graphs ldpc/ldpc_kernels_scalar; do
    run_bg "${CLANGXX_BIN}" "${COMMON_FLAGS[@]}" -std=c++20 -fno-rtti -mno-simd128 \
      "${bobcat_defs[@]}" -I"${GEN_DIR}" -I"${BOBCAT_DIR}/include" -I"${BOBCAT_DIR}/src" \
      -c "${BOBCAT_DIR}/src/${bu}.cpp" -o "${objdir}/bobcat_${bu//\//_}.o"
  done
  if [[ "${mode}" == "simd128" ]]; then
    for bsu in \
        kernels/bobcat_kernels_wasm_simd128 \
        golay/golay_kernels_wasm_simd128 \
        tpc/tpc_kernels_wasm_simd128 \
        rs1b/rs1b_kernels_wasm_simd128 \
        ldpc/ldpc_kernels_wasm_simd128; do
      run_bg "${CLANGXX_BIN}" "${COMMON_FLAGS[@]}" -std=c++20 -fno-rtti -msimd128 \
        "${bobcat_defs[@]}" -I"${GEN_DIR}" -I"${BOBCAT_DIR}/include" -I"${BOBCAT_DIR}/src" \
        -c "${GEN_DIR}/bobcat_simd/${bsu}.cpp" -o "${objdir}/bobcat_${bsu//\//_}.o"
    done
  fi

  # purrfec-airgap core + hot RX/SIMD128 TUs
  for au in airgap_common airgap_geometry airgap_sender airgap_receiver; do
    run_bg "${CLANGXX_BIN}" "${COMMON_FLAGS[@]}" -std=c++20 -fno-rtti -mno-simd128 \
      "${airgap_defs[@]}" \
      -I"${REPO_ROOT}/include" -I"${REPO_ROOT}/src" \
      -I"${CARACAL_DIR}/include" -I"${BOBCAT_DIR}/include" -I"${WIREHAIR_DIR}/include" \
      -c "${REPO_ROOT}/src/${au}.cpp" -o "${objdir}/airgap_${au//\//_}.o"
  done
  for au in airgap_continuous kernels/airgap_kernels_scalar; do
    run_bg "${CLANGXX_BIN}" "${HOT_FLAGS[@]}" -O2 -std=c++20 -fno-rtti -mno-simd128 \
      "${airgap_defs[@]}" \
      -I"${REPO_ROOT}/include" -I"${REPO_ROOT}/src" \
      -I"${CARACAL_DIR}/include" -I"${BOBCAT_DIR}/include" -I"${WIREHAIR_DIR}/include" \
      -c "${REPO_ROOT}/src/${au}.cpp" -o "${objdir}/airgap_${au//\//_}.o"
  done
  if [[ "${mode}" == "simd128" ]]; then
    run_bg "${CLANGXX_BIN}" "${HOT_FLAGS[@]}" -std=c++20 -fno-rtti -msimd128 \
      "${airgap_defs[@]}" -I"${REPO_ROOT}/include" -I"${REPO_ROOT}/src" \
      -c "${REPO_ROOT}/src/kernels/airgap_kernels_wasm_simd128.cpp" -o "${objdir}/airgap_k_wasm_simd128.o"
  fi

  for pid in "${pids[@]}"; do
    wait "${pid}"
  done

  "${CLANGXX_BIN}" --target=wasm32-wasi "--sysroot=${WASI_SYSROOT}" ${RES_ARGS[@]+"${RES_ARGS[@]}"} \
    -Oz -fno-exceptions -fno-rtti -nostartfiles \
    -Wl,--no-entry -Wl,--gc-sections -Wl,--strip-all \
    -Wl,--stack-first -Wl,-z,stack-size=262144 \
    "${EXPORT_FLAGS[@]}" \
    "${objdir}"/*.o \
    -o "${out_wasm}"

  if [[ -n "${WASM_OPT:-}" && -x "${WASM_OPT}" ]]; then
    local wopt_flags=(-O2 --enable-bulk-memory --enable-sign-ext --enable-mutable-globals --enable-nontrapping-float-to-int)
    [[ "${mode}" == "simd128" ]] && wopt_flags+=(--enable-simd)
    "${WASM_OPT}" "${wopt_flags[@]}" "${out_wasm}" -o "${out_wasm}"
  elif command -v wasm-opt >/dev/null 2>&1; then
    local wopt_flags=(-O2 --enable-bulk-memory --enable-sign-ext --enable-mutable-globals --enable-nontrapping-float-to-int)
    [[ "${mode}" == "simd128" ]] && wopt_flags+=(--enable-simd)
    wasm-opt "${wopt_flags[@]}" "${out_wasm}" -o "${out_wasm}"
  fi
  local sz
  sz="$(wc -c < "${out_wasm}")"
  echo "[build_wasm] Built ${out_wasm} (${sz} bytes)"
}

build_variant simd128
build_variant scalar
