/*
 * purrfec-airgap (AIRGAP_4.0) — Isolated AVX-512BW 4-Cell Batched 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"
#include "airgap_dpw_common.hpp"
#include "airgap_v4_polar.hpp"

#if defined(AIRGAP_HAS_AVX512BW)
#include <immintrin.h>

namespace airgap::kernels {
namespace {

static void dpw_tree64_avx512(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept {
  alignas(64) int16_t l1[32 * 32];
  alignas(64) int16_t l2[16 * 16];
  alignas(64) int16_t l3[8 * 8];

  const __m512i hi = _mm512_set1_epi16(2044);
  const __m512i lo = _mm512_set1_epi16(-2044);
  alignas(64) static constexpr int16_t kIdxEv[32] = {
      0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30,
      32, 34, 36, 38, 40, 42, 44, 46, 48, 50, 52, 54, 56, 58, 60, 62};
  alignas(64) static constexpr int16_t kIdxOd[32] = {
      1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31,
      33, 35, 37, 39, 41, 43, 45, 47, 49, 51, 53, 55, 57, 59, 61, 63};
  const __m512i idx_ev = _mm512_load_si512(kIdxEv);
  const __m512i idx_od = _mm512_load_si512(kIdxOd);

  // l=5: 64x64 -> 32x32 (32 squares per row in ONE ZMM pass!)
  for (size_t my = 0u; my < 32u; ++my) {
    const int16_t *r0 = in_q12 + (2u * my) * 64u;
    const int16_t *r1 = in_q12 + (2u * my + 1u) * 64u;
    const __m512i a0 = _mm512_max_epi16(_mm512_min_epi16(_mm512_loadu_si512(r0), hi), lo);
    const __m512i a1 = _mm512_max_epi16(_mm512_min_epi16(_mm512_loadu_si512(r0 + 32u), hi), lo);
    const __m512i b0 = _mm512_max_epi16(_mm512_min_epi16(_mm512_loadu_si512(r1), hi), lo);
    const __m512i b1 = _mm512_max_epi16(_mm512_min_epi16(_mm512_loadu_si512(r1 + 32u), hi), lo);
    const __m512i d00 = _mm512_permutex2var_epi16(a0, idx_ev, a1);
    const __m512i d10 = _mm512_permutex2var_epi16(a0, idx_od, a1);
    const __m512i d01 = _mm512_permutex2var_epi16(b0, idx_ev, b1);
    const __m512i d11 = _mm512_permutex2var_epi16(b0, idx_od, b1);
    const __m512i sx0 = _mm512_add_epi16(d00, d10);
    const __m512i sx1 = _mm512_add_epi16(d01, d11);
    const size_t off = my * 32u;
    _mm512_storeu_si512(out_modes +    0u + off, _mm512_sub_epi16(d00, d10));
    _mm512_storeu_si512(out_modes + 1024u + off, _mm512_sub_epi16(d01, d11));
    _mm512_storeu_si512(out_modes + 2048u + off, _mm512_sub_epi16(sx0, sx1));
    _mm512_store_si512(l1 + off, _mm512_srai_epi16(_mm512_add_epi16(sx0, sx1), 1));
  }

  // l=4: 32x32 -> 16x16 (process 2 output rows = 32 squares per ZMM pass!)
  for (size_t my = 0u; my < 16u; my += 2u) {
    const __m512i r0_a = _mm512_load_si512(l1 + (2u * my + 0u) * 32u);
    const __m512i r0_b = _mm512_load_si512(l1 + (2u * my + 2u) * 32u);
    const __m512i r1_a = _mm512_load_si512(l1 + (2u * my + 1u) * 32u);
    const __m512i r1_b = _mm512_load_si512(l1 + (2u * my + 3u) * 32u);
    const __m512i d00 = _mm512_permutex2var_epi16(r0_a, idx_ev, r0_b);
    const __m512i d10 = _mm512_permutex2var_epi16(r0_a, idx_od, r0_b);
    const __m512i d01 = _mm512_permutex2var_epi16(r1_a, idx_ev, r1_b);
    const __m512i d11 = _mm512_permutex2var_epi16(r1_a, idx_od, r1_b);
    const __m512i sx0 = _mm512_add_epi16(d00, d10);
    const __m512i sx1 = _mm512_add_epi16(d01, d11);
    const size_t off = my * 16u;
    _mm512_storeu_si512(out_modes + 3072u + off, _mm512_sub_epi16(d00, d10));
    _mm512_storeu_si512(out_modes + 3328u + off, _mm512_sub_epi16(d01, d11));
    _mm512_storeu_si512(out_modes + 3584u + off, _mm512_sub_epi16(sx0, sx1));
    _mm512_store_si512(l2 + off, _mm512_srai_epi16(_mm512_add_epi16(sx0, sx1), 1));
  }

  // l=3: 16x16 -> 8x8 (process 4 output rows = 32 squares per ZMM pass!)
  for (size_t my = 0u; my < 8u; my += 4u) {
    const __m512i r0_02 = _mm512_inserti64x4(
        _mm512_castsi256_si512(_mm256_load_si256(reinterpret_cast<const __m256i *>(l2 + (2u * my + 0u) * 16u))),
        _mm256_load_si256(reinterpret_cast<const __m256i *>(l2 + (2u * my + 2u) * 16u)), 1);
    const __m512i r0_46 = _mm512_inserti64x4(
        _mm512_castsi256_si512(_mm256_load_si256(reinterpret_cast<const __m256i *>(l2 + (2u * my + 4u) * 16u))),
        _mm256_load_si256(reinterpret_cast<const __m256i *>(l2 + (2u * my + 6u) * 16u)), 1);
    const __m512i r1_13 = _mm512_inserti64x4(
        _mm512_castsi256_si512(_mm256_load_si256(reinterpret_cast<const __m256i *>(l2 + (2u * my + 1u) * 16u))),
        _mm256_load_si256(reinterpret_cast<const __m256i *>(l2 + (2u * my + 3u) * 16u)), 1);
    const __m512i r1_57 = _mm512_inserti64x4(
        _mm512_castsi256_si512(_mm256_load_si256(reinterpret_cast<const __m256i *>(l2 + (2u * my + 5u) * 16u))),
        _mm256_load_si256(reinterpret_cast<const __m256i *>(l2 + (2u * my + 7u) * 16u)), 1);
    const __m512i d00 = _mm512_permutex2var_epi16(r0_02, idx_ev, r0_46);
    const __m512i d10 = _mm512_permutex2var_epi16(r0_02, idx_od, r0_46);
    const __m512i d01 = _mm512_permutex2var_epi16(r1_13, idx_ev, r1_57);
    const __m512i d11 = _mm512_permutex2var_epi16(r1_13, idx_od, r1_57);
    const __m512i sx0 = _mm512_add_epi16(d00, d10);
    const __m512i sx1 = _mm512_add_epi16(d01, d11);
    const size_t off = my * 8u;
    _mm512_storeu_si512(out_modes + 3840u + off, _mm512_sub_epi16(d00, d10));
    _mm512_storeu_si512(out_modes + 3904u + off, _mm512_sub_epi16(d01, d11));
    _mm512_storeu_si512(out_modes + 3968u + off, _mm512_sub_epi16(sx0, sx1));
    _mm512_store_si512(l3 + off, _mm512_srai_epi16(_mm512_add_epi16(sx0, sx1), 2));
  }

  dpw_reduce_small_tail(l3, out_modes);
}

static void dpw_tree64_batch_avx512(
    const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept {
  for (size_t t = 0u; t < tile_count; ++t) {
    dpw_tree64_avx512(in_q12 + t * 4096u, out_modes + t * 4096u);
  }
}

static void pyr_down2x_q12_avx512(
    const uint16_t *src, uint32_t src_w, uint16_t *dst, uint32_t dst_w, uint32_t dst_h) noexcept {
  alignas(64) static constexpr int16_t kPermEv[32] = {
      0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30,
      32, 34, 36, 38, 40, 42, 44, 46, 48, 50, 52, 54, 56, 58, 60, 62};
  const __m512i idx_ev = _mm512_load_si512(kPermEv);
  const __m512i idx_od = _mm512_add_epi16(idx_ev, _mm512_set1_epi16(1));
  const __m512i v_two = _mm512_set1_epi16(2);

  for (uint32_t y = 0u; y < dst_h; ++y) {
    const uint16_t *r0 = src + static_cast<size_t>(2u * y) * src_w;
    const uint16_t *r1 = r0 + src_w;
    uint16_t *d = dst + static_cast<size_t>(y) * dst_w;
    uint32_t x = 0u;
    for (; x + 32u <= dst_w; x += 32u) {
      const __m512i a0 = _mm512_loadu_si512(r0 + 2u * x);
      const __m512i a1 = _mm512_loadu_si512(r0 + 2u * x + 32u);
      const __m512i b0 = _mm512_loadu_si512(r1 + 2u * x);
      const __m512i b1 = _mm512_loadu_si512(r1 + 2u * x + 32u);
      const __m512i s0 = _mm512_add_epi16(_mm512_permutex2var_epi16(a0, idx_ev, a1),
                                          _mm512_permutex2var_epi16(a0, idx_od, a1));
      const __m512i s1 = _mm512_add_epi16(_mm512_permutex2var_epi16(b0, idx_ev, b1),
                                          _mm512_permutex2var_epi16(b0, idx_od, b1));
      const __m512i sum = _mm512_add_epi16(_mm512_add_epi16(s0, s1), v_two);
      _mm512_storeu_si512(d + x, _mm512_srli_epi16(sum, 2));
    }
    for (; x < dst_w; ++x) {
      const uint32_t s = static_cast<uint32_t>(r0[2u * x]) + static_cast<uint32_t>(r0[2u * x + 1u]) +
                         static_cast<uint32_t>(r1[2u * x]) + static_cast<uint32_t>(r1[2u * x + 1u]) + 2u;
      d[x] = static_cast<uint16_t>(s >> 2u);
    }
  }
}

static uint32_t resample_tile56_q12_avx512(
    const uint16_t *lin_q12, uint32_t w, uint32_t h, const int32_t uv_corners_q8[8],
    int32_t mid_q12, int32_t inv_amp_q10, int32_t glare_q12,
    const uint8_t cell_cx[56], const uint8_t cell_cy[56],
    int8_t out_q4_q5[224], int16_t *out_dpw4096) noexcept {
  return resample_tile56_q12_common(
      lin_q12, w, h, uv_corners_q8, mid_q12, inv_amp_q10, glare_q12,
      cell_cx, cell_cy, out_q4_q5, out_dpw4096);
}

static const KernelTable kAvx512Table = {
    AIRGAP_BACKEND_AVX512BW,
    &dpw_tree64_avx512,
    &dpw_tree64_batch_avx512,
    &pyr_down2x_q12_avx512,
    &resample_tile56_q12_avx512,
    &airgap::v4inner::v4_polar16_decode_impl,
};

} // namespace

const KernelTable &table_avx512bw() noexcept {
  return kAvx512Table;
}

} // namespace airgap::kernels
#endif
