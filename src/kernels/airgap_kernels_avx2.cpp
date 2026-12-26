/*
 * purrfec-airgap (AIRGAP_4.0) — Isolated AVX2 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"
#include "airgap_dpw_common.hpp"
#include "airgap_v4_polar.hpp"

#if defined(AIRGAP_HAS_AVX2)
#include <immintrin.h>

namespace airgap::kernels {
namespace {

[[maybe_unused]] static inline void deinterleave16_avx2(
    __m256i v0, __m256i v1, __m256i &ev, __m256i &od) noexcept {
  const __m256i shuf = _mm256_setr_epi8(
      0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15,
      0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15);
  const __m256i p0 = _mm256_shuffle_epi8(v0, shuf);
  const __m256i p1 = _mm256_shuffle_epi8(v1, shuf);
  ev = _mm256_permute4x64_epi64(_mm256_unpacklo_epi64(p0, p1), 0xD8);
  od = _mm256_permute4x64_epi64(_mm256_unpackhi_epi64(p0, p1), 0xD8);
}

[[maybe_unused]] static inline void deinterleave8_sse(
    __m128i v0, __m128i v1, __m128i &ev, __m128i &od) noexcept {
  const __m128i shuf = _mm_setr_epi8(
      0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15);
  const __m128i p0 = _mm_shuffle_epi8(v0, shuf);
  const __m128i p1 = _mm_shuffle_epi8(v1, shuf);
  ev = _mm_unpacklo_epi64(p0, p1);
  od = _mm_unpackhi_epi64(p0, p1);
}


static void dpw_tree64_avx2(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept {
  alignas(32) int16_t l1[32 * 32];
  alignas(32) int16_t l2[16 * 16];
  alignas(32) int16_t l3[8 * 8];

  const __m256i hi = _mm256_set1_epi16(2044);
  const __m256i lo = _mm256_set1_epi16(-2044);

  // l=5: 64x64 -> 32x32 (shift=1, clamp=[-2044, +2044])
  for (size_t my = 0u; my < 32u; ++my) {
    const int16_t *r0 = in_q12 + (2u * my) * 64u;
    const int16_t *r1 = in_q12 + (2u * my + 1u) * 64u;
    for (size_t blk = 0u; blk < 2u; ++blk) {
      __m256i a0 = _mm256_max_epi16(_mm256_min_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(r0 + blk * 32u)), hi), lo);
      __m256i a1 = _mm256_max_epi16(_mm256_min_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(r0 + blk * 32u + 16u)), hi), lo);
      __m256i b0 = _mm256_max_epi16(_mm256_min_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(r1 + blk * 32u)), hi), lo);
      __m256i b1 = _mm256_max_epi16(_mm256_min_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(r1 + blk * 32u + 16u)), hi), lo);
      __m256i d00, d10, d01, d11;
      deinterleave16_avx2(a0, a1, d00, d10);
      deinterleave16_avx2(b0, b1, d01, d11);
      const __m256i dx0 = _mm256_sub_epi16(d00, d10);
      const __m256i dx1 = _mm256_sub_epi16(d01, d11);
      const __m256i sx0 = _mm256_add_epi16(d00, d10);
      const __m256i sx1 = _mm256_add_epi16(d01, d11);
      const size_t off = my * 32u + blk * 16u;
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_modes +    0u + off), dx0);
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_modes + 1024u + off), dx1);
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_modes + 2048u + off), _mm256_sub_epi16(sx0, sx1));
      _mm256_store_si256(reinterpret_cast<__m256i *>(l1 + off), _mm256_srai_epi16(_mm256_add_epi16(sx0, sx1), 1));
    }
  }

  // l=4: 32x32 -> 16x16 (shift=1)
  for (size_t my = 0u; my < 16u; ++my) {
    const int16_t *r0 = l1 + (2u * my) * 32u;
    const int16_t *r1 = l1 + (2u * my + 1u) * 32u;
    __m256i d00, d10, d01, d11;
    deinterleave16_avx2(_mm256_load_si256(reinterpret_cast<const __m256i *>(r0)),
                        _mm256_load_si256(reinterpret_cast<const __m256i *>(r0 + 16u)), d00, d10);
    deinterleave16_avx2(_mm256_load_si256(reinterpret_cast<const __m256i *>(r1)),
                        _mm256_load_si256(reinterpret_cast<const __m256i *>(r1 + 16u)), d01, d11);
    const __m256i sx0 = _mm256_add_epi16(d00, d10);
    const __m256i sx1 = _mm256_add_epi16(d01, d11);
    const size_t off = my * 16u;
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_modes + 3072u + off), _mm256_sub_epi16(d00, d10));
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_modes + 3328u + off), _mm256_sub_epi16(d01, d11));
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_modes + 3584u + off), _mm256_sub_epi16(sx0, sx1));
    _mm256_store_si256(reinterpret_cast<__m256i *>(l2 + off), _mm256_srai_epi16(_mm256_add_epi16(sx0, sx1), 1));
  }

  // l=3: 16x16 -> 8x8 (shift=2)
  for (size_t my = 0u; my < 8u; ++my) {
    const int16_t *r0 = l2 + (2u * my) * 16u;
    const int16_t *r1 = l2 + (2u * my + 1u) * 16u;
    __m128i d00, d10, d01, d11;
    deinterleave8_sse(_mm_load_si128(reinterpret_cast<const __m128i *>(r0)),
                      _mm_load_si128(reinterpret_cast<const __m128i *>(r0 + 8u)), d00, d10);
    deinterleave8_sse(_mm_load_si128(reinterpret_cast<const __m128i *>(r1)),
                      _mm_load_si128(reinterpret_cast<const __m128i *>(r1 + 8u)), d01, d11);
    const __m128i sx0 = _mm_add_epi16(d00, d10);
    const __m128i sx1 = _mm_add_epi16(d01, d11);
    const size_t off = my * 8u;
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_modes + 3840u + off), _mm_sub_epi16(d00, d10));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_modes + 3904u + off), _mm_sub_epi16(d01, d11));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_modes + 3968u + off), _mm_sub_epi16(sx0, sx1));
    _mm_store_si128(reinterpret_cast<__m128i *>(l3 + off), _mm_srai_epi16(_mm_add_epi16(sx0, sx1), 2));
  }

  dpw_reduce_small_tail(l3, out_modes);
}

static void dpw_tree64_batch_avx2(
    const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept {
  for (size_t t = 0u; t < tile_count; ++t) {
    dpw_tree64_avx2(in_q12 + t * 4096u, out_modes + t * 4096u);
  }
}

static void pyr_down2x_q12_avx2(
    const uint16_t *src, uint32_t src_w, uint16_t *dst, uint32_t dst_w, uint32_t dst_h) noexcept {
  const __m256i v_two = _mm256_set1_epi16(2);
  for (uint32_t y = 0u; y < dst_h; ++y) {
    const uint16_t *r0 = src + static_cast<size_t>(2u * y) * src_w;
    const uint16_t *r1 = r0 + src_w;
    uint16_t *d = dst + static_cast<size_t>(y) * dst_w;
    uint32_t x = 0u;
    for (; x + 16u <= dst_w; x += 16u) {
      const __m256i a0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(r0 + 2u * x));
      const __m256i a1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(r0 + 2u * x + 16u));
      const __m256i b0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(r1 + 2u * x));
      const __m256i b1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(r1 + 2u * x + 16u));
      const __m256i h0 = _mm256_permute4x64_epi64(_mm256_hadd_epi16(a0, a1), 0xD8);
      const __m256i h1 = _mm256_permute4x64_epi64(_mm256_hadd_epi16(b0, b1), 0xD8);
      const __m256i sum = _mm256_add_epi16(_mm256_add_epi16(h0, h1), v_two);
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(d + x), _mm256_srli_epi16(sum, 2));
    }
    for (; x < dst_w; ++x) {
      const uint32_t s = static_cast<uint32_t>(r0[2u * x]) + static_cast<uint32_t>(r0[2u * x + 1u]) +
                         static_cast<uint32_t>(r1[2u * x]) + static_cast<uint32_t>(r1[2u * x + 1u]) + 2u;
      d[x] = static_cast<uint16_t>(s >> 2u);
    }
  }
}

static uint32_t resample_tile56_q12_avx2(
    const uint16_t *lin_q12, uint32_t w, uint32_t h, const int32_t uv_corners_q8[8],
    int32_t mid_q12, int32_t inv_amp_q10, int32_t glare_q12,
    const uint8_t cell_cx[56], const uint8_t cell_cy[56],
    int8_t out_q4_q5[224], int16_t *out_dpw4096) noexcept {
  return resample_tile56_q12_common(
      lin_q12, w, h, uv_corners_q8, mid_q12, inv_amp_q10, glare_q12,
      cell_cx, cell_cy, out_q4_q5, out_dpw4096);
}

static const KernelTable kAvx2Table = {
    AIRGAP_BACKEND_AVX2,
    &dpw_tree64_avx2,
    &dpw_tree64_batch_avx2,
    &pyr_down2x_q12_avx2,
    &resample_tile56_q12_avx2,
    &airgap::v4inner::v4_polar16_decode_impl,
};

} // namespace

const KernelTable &table_avx2() noexcept {
  return kAvx2Table;
}

} // namespace airgap::kernels
#endif
