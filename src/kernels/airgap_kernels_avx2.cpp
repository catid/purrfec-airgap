/*
 * purrfec-airgap (AIRGAP_1.0) — Isolated AVX2 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"

#if defined(AIRGAP_HAS_AVX2)
#include <cstring>
#include <immintrin.h>

#include "resample_simd.hpp"

namespace airgap::kernels {
namespace {

[[maybe_unused]] static inline void deinterleave16_avx2(
    __m256i row0, __m256i row1, __m256i &ev, __m256i &od) noexcept {
  const __m256i shuf = _mm256_setr_epi8(
      0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15,
      0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15);
  const __m256i p0 = _mm256_shuffle_epi8(row0, shuf);
  const __m256i p1 = _mm256_shuffle_epi8(row1, shuf);
  ev = _mm256_permute4x64_epi64(_mm256_unpacklo_epi64(p0, p1), 0xD8);
  od = _mm256_permute4x64_epi64(_mm256_unpackhi_epi64(p0, p1), 0xD8);
}

[[maybe_unused]] static inline void deinterleave8_sse(
    __m128i row0, __m128i row1, __m128i &ev, __m128i &od) noexcept {
  const __m128i shuf = _mm_setr_epi8(
      0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15);
  const __m128i p0 = _mm_shuffle_epi8(row0, shuf);
  const __m128i p1 = _mm_shuffle_epi8(row1, shuf);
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
      // Sum aligned columns first so only one horizontal reduction needs lane repair.
      const __m256i lo = _mm256_add_epi16(a0, b0);
      const __m256i hi = _mm256_add_epi16(a1, b1);
      const __m256i pairs = _mm256_permute4x64_epi64(_mm256_hadd_epi16(lo, hi), 0xD8);
      const __m256i sum = _mm256_add_epi16(pairs, v_two);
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
  const auto sample = out_dpw4096 ? resample_simd<true> : resample_simd<false>;
  return sample(
      lin_q12, w, h, uv_corners_q8, mid_q12, inv_amp_q10, glare_q12,
      cell_cx, cell_cy, out_q4_q5, out_dpw4096);
}

static inline bool linearize_rgba_q12_fast16_avx2(
    const uint8_t *p, uint16_t *dst, uint64_t a, const uint16_t lut[256]) noexcept {
  const __m256i p0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(p));
  const __m256i p1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(p + 32));
  const bool first2_eq = (static_cast<uint32_t>(a) == static_cast<uint32_t>(a >> 32));
  const bool first2_gray = (((a ^ (a >> 8)) & 0x0000ffff0000ffffULL) == 0ULL);
  if (first2_eq) {
    const __m256i first = _mm256_set1_epi32(static_cast<int32_t>(a));
    const __m256i eq = _mm256_and_si256(_mm256_cmpeq_epi32(p0, first), _mm256_cmpeq_epi32(p1, first));
    if (_mm256_movemask_epi8(eq) == -1) {
      const uint16_t luma = first2_gray
          ? lut[p[0]]
          : static_cast<uint16_t>(
                (static_cast<uint32_t>(lut[p[0]]) + 2u * static_cast<uint32_t>(lut[p[1]]) +
                 static_cast<uint32_t>(lut[p[2]]) + 2u) >> 2u);
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst), _mm256_set1_epi16(static_cast<short>(luma)));
      return true;
    }
  }
  if (first2_gray) {
    const __m256i d0 = _mm256_xor_si256(p0, _mm256_srli_epi32(p0, 8));
    const __m256i d1 = _mm256_xor_si256(p1, _mm256_srli_epi32(p1, 8));
    if (_mm256_testz_si256(_mm256_or_si256(d0, d1), _mm256_set1_epi32(0x0000FFFF))) {
      for (uint32_t k = 0u; k < 16u; k += 4u) {
        const uint8_t *q = p + k * 4u;
        dst[k + 0u] = lut[q[0]];
        dst[k + 1u] = lut[q[4]];
        dst[k + 2u] = lut[q[8]];
        dst[k + 3u] = lut[q[12]];
      }
      return true;
    }
  }
  return false;
}

static void linearize_rgba_q12_avx2(
    const uint8_t *src, ptrdiff_t src_stride, uint16_t *dst,
    uint32_t width, uint32_t height, const uint16_t lut[256]) noexcept {
  for (uint32_t y = 0u; y < height; ++y) {
    const uint8_t *s = src + static_cast<ptrdiff_t>(y) * src_stride;
    uint16_t *d = dst + static_cast<size_t>(y) * width;
    uint32_t x = 0u;
    for (; x + 16u <= width; x += 16u) {
      const uint8_t *p = s + static_cast<size_t>(x) * 4u;
      uint16_t *out = d + x;
      uint64_t a;
      std::memcpy(&a, p, 8);
      const bool maybe_fast =
          (static_cast<uint32_t>(a) == static_cast<uint32_t>(a >> 32)) |
          (((a ^ (a >> 8)) & 0x0000ffff0000ffffULL) == 0ULL);
      if (maybe_fast) [[unlikely]] {
        if (linearize_rgba_q12_fast16_avx2(p, out, a, lut)) continue;
      }
      for (const uint8_t *q = p, *q_end = p + 64u; q != q_end; q += 16u, out += 4u) {
        out[0] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[0]])  + 2u * static_cast<uint32_t>(lut[q[1]])  + static_cast<uint32_t>(lut[q[2]])  + 2u) >> 2u);
        out[1] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[4]])  + 2u * static_cast<uint32_t>(lut[q[5]])  + static_cast<uint32_t>(lut[q[6]])  + 2u) >> 2u);
        out[2] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[8]])  + 2u * static_cast<uint32_t>(lut[q[9]])  + static_cast<uint32_t>(lut[q[10]]) + 2u) >> 2u);
        out[3] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[12]]) + 2u * static_cast<uint32_t>(lut[q[13]]) + static_cast<uint32_t>(lut[q[14]]) + 2u) >> 2u);
      }
    }
    for (; x < width; ++x) {
      const uint8_t *p = s + static_cast<size_t>(x) * 4u;
      d[x] = static_cast<uint16_t>(
          (static_cast<uint32_t>(lut[p[0]]) + 2u * static_cast<uint32_t>(lut[p[1]]) +
           static_cast<uint32_t>(lut[p[2]]) + 2u) >> 2u);
    }
  }
}

static inline int32_t load_u16_pair_i32(const uint16_t *p) noexcept {
  int32_t v;
  std::memcpy(&v, p, 4);
  return v;
}

static void fine_tap_batch_2x2_q12_avx2(
    const uint16_t *lin_q12, uint32_t w, uint32_t h,
    const float a4[4], const float b4[4], float delta, float out_v4[4]) noexcept {
  const __m256 v_max_u = _mm256_set1_ps(static_cast<float>(w - 1u) - 1e-4f);
  const __m256 v_max_v = _mm256_set1_ps(static_cast<float>(h - 1u) - 1e-4f);
  const __m256i v_max_x0 = _mm256_set1_epi32(static_cast<int32_t>(w - 2u));
  const __m256i v_max_y0 = _mm256_set1_epi32(static_cast<int32_t>(h - 2u));
  const __m256 du = _mm256_setr_ps(-delta, delta, -delta, delta, -delta, delta, -delta, delta);
  const __m256 dv = _mm256_setr_ps(-delta, -delta, delta, delta, -delta, -delta, delta, delta);

  for (unsigned half = 0u; half < 2u; ++half) {
    const unsigned j0 = half * 2u;
    const __m256 a8 = _mm256_setr_ps(a4[j0], a4[j0], a4[j0], a4[j0],
                                     a4[j0 + 1u], a4[j0 + 1u], a4[j0 + 1u], a4[j0 + 1u]);
    const __m256 b8 = _mm256_setr_ps(b4[j0], b4[j0], b4[j0], b4[j0],
                                     b4[j0 + 1u], b4[j0 + 1u], b4[j0 + 1u], b4[j0 + 1u]);
    const __m256 u = _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(a8, du), _mm256_setzero_ps()), v_max_u);
    const __m256 v = _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(b8, dv), _mm256_setzero_ps()), v_max_v);

    const __m256i x0 = _mm256_min_epi32(_mm256_cvttps_epi32(u), v_max_x0);
    const __m256i y0 = _mm256_min_epi32(_mm256_cvttps_epi32(v), v_max_y0);
    const __m256 fx = _mm256_sub_ps(u, _mm256_cvtepi32_ps(x0));
    const __m256 fy = _mm256_sub_ps(v, _mm256_cvtepi32_ps(y0));
    const __m256 wx = _mm256_sub_ps(_mm256_set1_ps(1.0f), fx);
    const __m256 wy = _mm256_sub_ps(_mm256_set1_ps(1.0f), fy);

    alignas(32) int32_t sx[8], sy[8];
    _mm256_store_si256(reinterpret_cast<__m256i *>(sx), x0);
    _mm256_store_si256(reinterpret_cast<__m256i *>(sy), y0);

    const uint16_t *ra0 = lin_q12 + static_cast<size_t>(sy[0]) * w;
    const uint16_t *rb0 = ra0 + w;
    const uint16_t *ra2 = lin_q12 + static_cast<size_t>(sy[2]) * w;
    const uint16_t *rb2 = ra2 + w;
    const uint16_t *ra4 = lin_q12 + static_cast<size_t>(sy[4]) * w;
    const uint16_t *rb4 = ra4 + w;
    const uint16_t *ra6 = lin_q12 + static_cast<size_t>(sy[6]) * w;
    const uint16_t *rb6 = ra6 + w;

    const __m256i pair0 = _mm256_setr_epi32(
        load_u16_pair_i32(ra0 + sx[0]), load_u16_pair_i32(ra0 + sx[1]),
        load_u16_pair_i32(ra2 + sx[0]), load_u16_pair_i32(ra2 + sx[1]),
        load_u16_pair_i32(ra4 + sx[4]), load_u16_pair_i32(ra4 + sx[5]),
        load_u16_pair_i32(ra6 + sx[4]), load_u16_pair_i32(ra6 + sx[5]));
    const __m256i pair1 = _mm256_setr_epi32(
        load_u16_pair_i32(rb0 + sx[0]), load_u16_pair_i32(rb0 + sx[1]),
        load_u16_pair_i32(rb2 + sx[0]), load_u16_pair_i32(rb2 + sx[1]),
        load_u16_pair_i32(rb4 + sx[4]), load_u16_pair_i32(rb4 + sx[5]),
        load_u16_pair_i32(rb6 + sx[4]), load_u16_pair_i32(rb6 + sx[5]));

    const __m256i mask16 = _mm256_set1_epi32(0xFFFF);
    const __m256 r00 = _mm256_cvtepi32_ps(_mm256_and_si256(pair0, mask16));
    const __m256 r10 = _mm256_cvtepi32_ps(_mm256_srli_epi32(pair0, 16));
    const __m256 r01 = _mm256_cvtepi32_ps(_mm256_and_si256(pair1, mask16));
    const __m256 r11 = _mm256_cvtepi32_ps(_mm256_srli_epi32(pair1, 16));

    const __m256 row0 = _mm256_add_ps(_mm256_mul_ps(wx, r00), _mm256_mul_ps(fx, r10));
    const __m256 row1 = _mm256_add_ps(_mm256_mul_ps(wx, r01), _mm256_mul_ps(fx, r11));
    const __m256 norm = _mm256_mul_ps(
        _mm256_add_ps(_mm256_mul_ps(wy, row0), _mm256_mul_ps(fy, row1)),
        _mm256_set1_ps(1.0f / 4096.0f));

    alignas(32) float tmp[8];
    _mm256_store_ps(tmp, norm);
    out_v4[j0 + 0u] = ((tmp[0] + tmp[1]) + tmp[2]) + tmp[3];
    out_v4[j0 + 1u] = ((tmp[4] + tmp[5]) + tmp[6]) + tmp[7];
  }
}

static const KernelTable kAvx2Table = {
    AIRGAP_BACKEND_AVX2,
    &dpw_tree64_avx2,
    &dpw_tree64_batch_avx2,
    &pyr_down2x_q12_avx2,
    &resample_tile56_q12_avx2,
    &linearize_rgba_q12_avx2,
    &fine_tap_batch_2x2_q12_avx2,
};

} // namespace

const KernelTable &table_avx2() noexcept {
  return kAvx2Table;
}

} // namespace airgap::kernels
#endif
