/*
 * purrfec-airgap (AIRGAP_1.0) — Baseline Portable Scalar DSP Kernels & Dispatch
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"
#include <bit>
#include <cstring>
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#endif

namespace airgap::kernels {
namespace {

[[maybe_unused]] static inline int16_t clamp2044_i16(int16_t x) noexcept {
  if (x > 2044) return 2044;
  if (x < -2044) return -2044;
  return x;
}

static void dpw_reduce_scalar(
    const int16_t *src, int16_t *nxt, int16_t *dst_modes,
    size_t N, int shift, bool fine_mode, bool clamp_input) noexcept {
  const size_t M = N >> 1u;
  const size_t sq = M * M;
  int16_t *out_a0 = dst_modes;
  int16_t *out_a1 = dst_modes + sq;
  int16_t *out_b  = dst_modes + 2u * sq;

#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
  // Keep vectorization across columns without spilling Q registers when
  // GCC expands several rows of the smaller reductions together.
#pragma GCC unroll 1
#endif
  for (size_t my = 0u; my < M; ++my) {
    const int16_t *r0 = src + (2u * my) * N;
    const int16_t *r1 = src + (2u * my + 1u) * N;
    for (size_t mx = 0u; mx < M; ++mx) {
      int16_t d00 = r0[2u * mx];
      int16_t d10 = r0[2u * mx + 1u];
      int16_t d01 = r1[2u * mx];
      int16_t d11 = r1[2u * mx + 1u];
      if (clamp_input) {
        d00 = clamp2044_i16(d00);
        d10 = clamp2044_i16(d10);
        d01 = clamp2044_i16(d01);
        d11 = clamp2044_i16(d11);
      }
      const int16_t dx0 = static_cast<int16_t>(d00 - d10);
      const int16_t dx1 = static_cast<int16_t>(d01 - d11);
      const int16_t sx0 = static_cast<int16_t>(d00 + d10);
      const int16_t sx1 = static_cast<int16_t>(d01 + d11);
      const int16_t dy  = static_cast<int16_t>(sx0 - sx1);
      const int16_t s   = static_cast<int16_t>(sx0 + sx1);
      const size_t oidx = my * M + mx;
      nxt[oidx] = static_cast<int16_t>(s >> shift);
      if (fine_mode) {
        out_a0[oidx] = dx0;
        out_a1[oidx] = dx1;
        out_b[oidx]  = dy;
      } else {
        out_a0[oidx] = static_cast<int16_t>(dx0 + dx1);
        out_a1[oidx] = static_cast<int16_t>(dx0 - dx1);
        out_b[oidx]  = dy;
      }
    }
  }
}

static void dpw_tree64_scalar(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept {
  int16_t l1[32 * 32];
  int16_t l2[16 * 16];
  int16_t l3[8 * 8];
  int16_t l4[4 * 4];
  int16_t l5[2 * 2];
  int16_t root[1];

  dpw_reduce_scalar(in_q12, l1,   out_modes +    0, 64u, 1, true,  true);
  dpw_reduce_scalar(l1,     l2,   out_modes + 3072, 32u, 1, true,  false);
  dpw_reduce_scalar(l2,     l3,   out_modes + 3840, 16u, 2, true,  false);
  dpw_reduce_scalar(l3,     l4,   out_modes + 4032,  8u, 2, false, false);
  dpw_reduce_scalar(l4,     l5,   out_modes + 4080,  4u, 2, false, false);
  dpw_reduce_scalar(l5,     root, out_modes + 4092,  2u, 2, false, false);
  out_modes[4095] = root[0];
}

static void dpw_tree64_batch_scalar(
    const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept {
  for (size_t t = 0u; t < tile_count; ++t) {
    dpw_tree64_scalar(in_q12 + t * 4096u, out_modes + t * 4096u);
  }
}

static void pyr_down2x_q12_scalar(
    const uint16_t *src, uint32_t src_w, uint16_t *dst, uint32_t dst_w, uint32_t dst_h) noexcept {
  for (uint32_t y = 0u; y < dst_h; ++y) {
    const uint16_t *r0 = src + static_cast<size_t>(2u * y) * src_w;
    const uint16_t *r1 = r0 + src_w;
    uint16_t *d = dst + static_cast<size_t>(y) * dst_w;
    for (uint32_t x = 0u; x < dst_w; ++x) {
      const uint32_t s = static_cast<uint32_t>(r0[2u * x]) + static_cast<uint32_t>(r0[2u * x + 1u]) +
                         static_cast<uint32_t>(r1[2u * x]) + static_cast<uint32_t>(r1[2u * x + 1u]) + 2u;
      d[x] = static_cast<uint16_t>(s >> 2u);
    }
  }
}

static uint32_t resample_tile56_q12_scalar(
    const uint16_t *lin_q12, uint32_t w, uint32_t h, const int32_t uv_corners_q8[8],
    int32_t mid_q12, int32_t inv_amp_q10, int32_t glare_q12,
    const uint8_t cell_cx[56], const uint8_t cell_cy[56],
    int8_t out_q4_q5[224], int16_t *out_dpw4096) noexcept {
  return resample_tile56_q12_common(
      lin_q12, w, h, uv_corners_q8, mid_q12, inv_amp_q10, glare_q12,
      cell_cx, cell_cy, out_q4_q5, out_dpw4096);
}

static void linearize_rgba_q12_scalar(
    const uint8_t *src, ptrdiff_t src_stride, uint16_t *dst,
    uint32_t width, uint32_t height, const uint16_t lut[256]) noexcept {
  linearize_rgba_q12_common(src, src_stride, dst, width, height, lut);
}

static void fine_tap_batch_2x2_q12_scalar(
    const uint16_t *lin_q12, uint32_t w, uint32_t h,
    const float a4[4], const float b4[4], float delta, float out_v4[4]) noexcept {
  fine_tap_batch_2x2_q12_common(lin_q12, w, h, a4, b4, delta, out_v4);
}

static const KernelTable kScalarTable = {
    AIRGAP_BACKEND_SCALAR,
    &dpw_tree64_scalar,
    &dpw_tree64_batch_scalar,
    &pyr_down2x_q12_scalar,
    &resample_tile56_q12_scalar,
    &linearize_rgba_q12_scalar,
    &fine_tap_batch_2x2_q12_scalar,
};

#if defined(AIRGAP_HAS_AVX2)
static bool cpu_has_avx2() noexcept {
#if defined(__GNUC__) || defined(__clang__)
  __builtin_cpu_init();
  return __builtin_cpu_supports("avx2") != 0;
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  int info[4] = {};
  __cpuid(info, 0);
  if (info[0] < 7) return false;
  __cpuid(info, 1);
  const bool osxsave = (info[2] & (1 << 27)) != 0;
  const bool avx = (info[2] & (1 << 28)) != 0;
  if (!osxsave || !avx) return false;
  if ((_xgetbv(0) & 0x6ULL) != 0x6ULL) return false;
  __cpuidex(info, 7, 0);
  return (info[1] & (1 << 5)) != 0;
#else
  return false;
#endif
}
#endif

#if defined(AIRGAP_HAS_AVX512BW)
static bool cpu_has_avx512bw() noexcept {
#if defined(__GNUC__) || defined(__clang__)
  __builtin_cpu_init();
  return (__builtin_cpu_supports("avx512f") != 0) &&
         (__builtin_cpu_supports("avx512bw") != 0) &&
         (__builtin_cpu_supports("avx512vl") != 0);
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  int info[4] = {};
  __cpuid(info, 0);
  if (info[0] < 7) return false;
  __cpuid(info, 1);
  const bool osxsave = (info[2] & (1 << 27)) != 0;
  const bool avx = (info[2] & (1 << 28)) != 0;
  if (!osxsave || !avx) return false;
  if ((_xgetbv(0) & 0xE6ULL) != 0xE6ULL) return false;
  __cpuidex(info, 7, 0);
  const uint32_t ebx = static_cast<uint32_t>(info[1]);
  constexpr uint32_t kReq = (1u << 16u) | (1u << 30u) | (1u << 31u);
  return (ebx & kReq) == kReq;
#else
  return false;
#endif
}
#endif

} // namespace

const KernelTable &table_scalar() noexcept {
  return kScalarTable;
}

uint32_t detect_available_backends() noexcept {
  uint32_t mask = (1u << static_cast<uint32_t>(AIRGAP_BACKEND_SCALAR));
#if defined(AIRGAP_HAS_AVX2)
  if (cpu_has_avx2()) {
    mask |= (1u << static_cast<uint32_t>(AIRGAP_BACKEND_AVX2));
  }
#endif
#if defined(AIRGAP_HAS_AVX512BW)
  if (cpu_has_avx512bw()) {
    mask |= (1u << static_cast<uint32_t>(AIRGAP_BACKEND_AVX512BW));
  }
#endif
#if defined(AIRGAP_HAS_NEON)
  mask |= (1u << static_cast<uint32_t>(AIRGAP_BACKEND_NEON));
#endif
#if defined(AIRGAP_HAS_WASM_SIMD128)
  mask |= (1u << static_cast<uint32_t>(AIRGAP_BACKEND_WASM_SIMD128));
#endif
  return mask;
}

airgap_backend_t resolve_backend(int requested) noexcept {
  const uint32_t avail = detect_available_backends();
  if (requested == static_cast<int>(AIRGAP_BACKEND_AUTO)) {
    const airgap_backend_t order[] = {
        AIRGAP_BACKEND_AVX512BW,
        AIRGAP_BACKEND_AVX2,
        AIRGAP_BACKEND_NEON,
        AIRGAP_BACKEND_WASM_SIMD128,
        AIRGAP_BACKEND_SCALAR,
    };
    for (airgap_backend_t b : order) {
      if ((avail & (1u << static_cast<uint32_t>(b))) != 0u) {
        return b;
      }
    }
    return AIRGAP_BACKEND_SCALAR;
  }
  if (requested < static_cast<int>(AIRGAP_BACKEND_SCALAR) ||
      requested > static_cast<int>(AIRGAP_BACKEND_WASM_SIMD128)) {
    return AIRGAP_BACKEND_AUTO;
  }
  if ((avail & (1u << static_cast<uint32_t>(requested))) == 0u) {
    return AIRGAP_BACKEND_AUTO;
  }
  return static_cast<airgap_backend_t>(requested);
}

const KernelTable *get_kernel_table(int requested) noexcept {
  const airgap_backend_t active = resolve_backend(requested);
  if (active == AIRGAP_BACKEND_AUTO) {
    return nullptr;
  }
  switch (active) {
    case AIRGAP_BACKEND_SCALAR:
      return &table_scalar();
#if defined(AIRGAP_HAS_AVX2)
    case AIRGAP_BACKEND_AVX2:
      return &table_avx2();
#endif
#if defined(AIRGAP_HAS_AVX512BW)
    case AIRGAP_BACKEND_AVX512BW:
      return &table_avx512bw();
#endif
#if defined(AIRGAP_HAS_NEON)
    case AIRGAP_BACKEND_NEON:
      return &table_neon();
#endif
#if defined(AIRGAP_HAS_WASM_SIMD128)
    case AIRGAP_BACKEND_WASM_SIMD128:
      return &table_wasm_simd128();
#endif
    default:
      return nullptr;
  }
}

} // namespace airgap::kernels
