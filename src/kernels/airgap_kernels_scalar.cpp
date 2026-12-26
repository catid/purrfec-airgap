/*
 * purrfec-airgap (AIRGAP_1.0) — Baseline Portable Scalar DSP Kernels & Dispatch
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"
#include "airgap_dpw_common.hpp"

namespace airgap::kernels {
namespace {

[[maybe_unused]] static inline int16_t clamp_shift_q9(int16_t x) noexcept {
  int32_t v = static_cast<int32_t>(x);
  if (v > 4088) v = 4088;
  if (v < -4088) v = -4088;
  return static_cast<int16_t>(v >> 3);
}

[[maybe_unused]] static inline void butterfly8_1d(int32_t &x0, int32_t &x1, int32_t &x2, int32_t &x3,
                                                  int32_t &x4, int32_t &x5, int32_t &x6, int32_t &x7) noexcept {
  const int32_t a0 = x0 + x1, a1 = x0 - x1;
  const int32_t a2 = x2 + x3, a3 = x2 - x3;
  const int32_t a4 = x4 + x5, a5 = x4 - x5;
  const int32_t a6 = x6 + x7, a7 = x6 - x7;

  const int32_t b0 = a0 + a2, b1 = a1 + a3, b2 = a0 - a2, b3 = a1 - a3;
  const int32_t b4 = a4 + a6, b5 = a5 + a7, b6 = a4 - a6, b7 = a5 - a7;

  x0 = b0 + b4; x1 = b1 + b5; x2 = b2 + b6; x3 = b3 + b7;
  x4 = b0 - b4; x5 = b1 - b5; x6 = b2 - b6; x7 = b3 - b7;
}

static void fwht8x8_scalar(const int16_t in_q12[64], int16_t out_walsh[64]) noexcept {
  int32_t buf[64];
  for (size_t i = 0; i < 64; ++i) {
    buf[i] = static_cast<int32_t>(clamp_shift_q9(in_q12[i]));
  }
  for (size_t y = 0; y < 8; ++y) {
    int32_t *r = buf + y * 8;
    butterfly8_1d(r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
  }
  for (size_t x = 0; x < 8; ++x) {
    butterfly8_1d(buf[0 * 8 + x], buf[1 * 8 + x], buf[2 * 8 + x], buf[3 * 8 + x],
                  buf[4 * 8 + x], buf[5 * 8 + x], buf[6 * 8 + x], buf[7 * 8 + x]);
  }
  for (size_t i = 0; i < 64; ++i) {
    out_walsh[i] = static_cast<int16_t>(buf[i]);
  }
}

static void fwht8x8_batch_scalar(const int16_t *in_q12, int16_t *out_walsh, size_t cell_count) noexcept {
  for (size_t c = 0; c < cell_count; ++c) {
    fwht8x8_scalar(in_q12 + c * 64, out_walsh + c * 64);
  }
}

static void mrc_accum_scalar(
    int16_t *accum, const int16_t *obs, const uint8_t *glare_erasure_mask, size_t count) noexcept {
  if (glare_erasure_mask == nullptr) {
    for (size_t i = 0; i < count; ++i) {
      int32_t s = static_cast<int32_t>(accum[i]) + static_cast<int32_t>(obs[i]);
      if (s > 32767) s = 32767;
      if (s < -32767) s = -32767;
      accum[i] = static_cast<int16_t>(s);
    }
  } else {
    for (size_t i = 0; i < count; ++i) {
      const uint8_t erased = static_cast<uint8_t>((glare_erasure_mask[i >> 3] >> (7u - (i & 7u))) & 1u);
      const int32_t add = erased ? 0 : static_cast<int32_t>(obs[i]);
      int32_t s = static_cast<int32_t>(accum[i]) + add;
      if (s > 32767) s = 32767;
      if (s < -32767) s = -32767;
      accum[i] = static_cast<int16_t>(s);
    }
  }
}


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

static void eham16_siso_q5_scalar(
    const int16_t r_q5[16], int16_t ext_out_q5[16], int32_t alpha_q8) noexcept {
  int16_t r_clamped[16];
  uint16_t cands[16];
  int16_t metrics[16];
  int16_t best_m = kEhamNegInfQ5;
  uint16_t best_cw = 0u;
  eham16_build_candidates_q5(r_q5, r_clamped, cands, metrics, best_m, best_cw);

  const int32_t fallback_mag = (static_cast<int32_t>(best_m) * 56 + 128) >> 8;
  int16_t comp[16];
  for (int i = 0; i < 16; ++i) comp[i] = kEhamNegInfQ5;
  for (int c = 0; c < 16; ++c) {
    uint32_t diff = static_cast<uint32_t>(cands[c] ^ best_cw);
    if (diff == 0u) continue;
    const int16_t m = metrics[c];
    while (diff != 0u) {
      const int b = __builtin_ctz(diff);
      if (m > comp[b]) comp[b] = m;
      diff &= (diff - 1u);
    }
  }
  for (int i = 0; i < 16; ++i) {
    const uint16_t b_win = static_cast<uint16_t>((best_cw >> i) & 1u);
    ext_out_q5[i] = eham16_finalize_extrinsic_q5(
        best_m, comp[i], b_win, r_clamped[i], fallback_mag, alpha_q8);
  }
}

static bool tpc16_siso_grid256_q5_scalar(
    int16_t llr_q5[256], uint8_t out_msg15[15]) noexcept {
  return tpc16_siso_grid256_q5_common(eham16_siso_q5_scalar, llr_q5, out_msg15);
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

static const KernelTable kScalarTable = {
    AIRGAP_BACKEND_SCALAR,
    &fwht8x8_scalar,
    &fwht8x8_batch_scalar,
    &mrc_accum_scalar,
    &dpw_tree64_scalar,
    &dpw_tree64_batch_scalar,
    &pyr_down2x_q12_scalar,
    &tpc16_siso_grid256_q5_scalar,
    &resample_tile56_q12_scalar,
};

#if defined(AIRGAP_HAS_AVX2)
static bool cpu_has_avx2() noexcept {
#if defined(__GNUC__) || defined(__clang__)
  __builtin_cpu_init();
  return __builtin_cpu_supports("avx2") != 0;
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
