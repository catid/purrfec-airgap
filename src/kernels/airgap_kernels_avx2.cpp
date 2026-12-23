/*
 * purrfec-airgap (AIRGAP_1.0) — Isolated AVX2 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"

#if defined(AIRGAP_HAS_AVX2)
#include <immintrin.h>

namespace airgap::kernels {
namespace {

[[maybe_unused]] static inline __m128i load_q9_row128(const int16_t *p) noexcept {
  const __m128i hi = _mm_set1_epi16(4088);
  const __m128i lo = _mm_set1_epi16(-4088);
  __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(p));
  v = _mm_min_epi16(v, hi);
  v = _mm_max_epi16(v, lo);
  return _mm_srai_epi16(v, 3);
}

[[maybe_unused]] static inline void transpose8x8_128(
    __m128i &r0, __m128i &r1, __m128i &r2, __m128i &r3,
    __m128i &r4, __m128i &r5, __m128i &r6, __m128i &r7) noexcept {
  const __m128i t0 = _mm_unpacklo_epi16(r0, r1);
  const __m128i t1 = _mm_unpackhi_epi16(r0, r1);
  const __m128i t2 = _mm_unpacklo_epi16(r2, r3);
  const __m128i t3 = _mm_unpackhi_epi16(r2, r3);
  const __m128i t4 = _mm_unpacklo_epi16(r4, r5);
  const __m128i t5 = _mm_unpackhi_epi16(r4, r5);
  const __m128i t6 = _mm_unpacklo_epi16(r6, r7);
  const __m128i t7 = _mm_unpackhi_epi16(r6, r7);

  const __m128i s0 = _mm_unpacklo_epi32(t0, t2);
  const __m128i s1 = _mm_unpackhi_epi32(t0, t2);
  const __m128i s2 = _mm_unpacklo_epi32(t1, t3);
  const __m128i s3 = _mm_unpackhi_epi32(t1, t3);
  const __m128i s4 = _mm_unpacklo_epi32(t4, t6);
  const __m128i s5 = _mm_unpackhi_epi32(t4, t6);
  const __m128i s6 = _mm_unpacklo_epi32(t5, t7);
  const __m128i s7 = _mm_unpackhi_epi32(t5, t7);

  r0 = _mm_unpacklo_epi64(s0, s4);
  r1 = _mm_unpackhi_epi64(s0, s4);
  r2 = _mm_unpacklo_epi64(s1, s5);
  r3 = _mm_unpackhi_epi64(s1, s5);
  r4 = _mm_unpacklo_epi64(s2, s6);
  r5 = _mm_unpackhi_epi64(s2, s6);
  r6 = _mm_unpacklo_epi64(s3, s7);
  r7 = _mm_unpackhi_epi64(s3, s7);
}

[[maybe_unused]] static inline void butterfly8_128(
    __m128i &r0, __m128i &r1, __m128i &r2, __m128i &r3,
    __m128i &r4, __m128i &r5, __m128i &r6, __m128i &r7) noexcept {
  const __m128i a0 = _mm_add_epi16(r0, r1), a1 = _mm_sub_epi16(r0, r1);
  const __m128i a2 = _mm_add_epi16(r2, r3), a3 = _mm_sub_epi16(r2, r3);
  const __m128i a4 = _mm_add_epi16(r4, r5), a5 = _mm_sub_epi16(r4, r5);
  const __m128i a6 = _mm_add_epi16(r6, r7), a7 = _mm_sub_epi16(r6, r7);

  const __m128i b0 = _mm_add_epi16(a0, a2), b1 = _mm_add_epi16(a1, a3);
  const __m128i b2 = _mm_sub_epi16(a0, a2), b3 = _mm_sub_epi16(a1, a3);
  const __m128i b4 = _mm_add_epi16(a4, a6), b5 = _mm_add_epi16(a5, a7);
  const __m128i b6 = _mm_sub_epi16(a4, a6), b7 = _mm_sub_epi16(a5, a7);

  r0 = _mm_add_epi16(b0, b4); r1 = _mm_add_epi16(b1, b5);
  r2 = _mm_add_epi16(b2, b6); r3 = _mm_add_epi16(b3, b7);
  r4 = _mm_sub_epi16(b0, b4); r5 = _mm_sub_epi16(b1, b5);
  r6 = _mm_sub_epi16(b2, b6); r7 = _mm_sub_epi16(b3, b7);
}

[[maybe_unused]] static inline void transpose8x8_dual256(
    __m256i &r0, __m256i &r1, __m256i &r2, __m256i &r3,
    __m256i &r4, __m256i &r5, __m256i &r6, __m256i &r7) noexcept {
  const __m256i t0 = _mm256_unpacklo_epi16(r0, r1);
  const __m256i t1 = _mm256_unpackhi_epi16(r0, r1);
  const __m256i t2 = _mm256_unpacklo_epi16(r2, r3);
  const __m256i t3 = _mm256_unpackhi_epi16(r2, r3);
  const __m256i t4 = _mm256_unpacklo_epi16(r4, r5);
  const __m256i t5 = _mm256_unpackhi_epi16(r4, r5);
  const __m256i t6 = _mm256_unpacklo_epi16(r6, r7);
  const __m256i t7 = _mm256_unpackhi_epi16(r6, r7);

  const __m256i s0 = _mm256_unpacklo_epi32(t0, t2);
  const __m256i s1 = _mm256_unpackhi_epi32(t0, t2);
  const __m256i s2 = _mm256_unpacklo_epi32(t1, t3);
  const __m256i s3 = _mm256_unpackhi_epi32(t1, t3);
  const __m256i s4 = _mm256_unpacklo_epi32(t4, t6);
  const __m256i s5 = _mm256_unpackhi_epi32(t4, t6);
  const __m256i s6 = _mm256_unpacklo_epi32(t5, t7);
  const __m256i s7 = _mm256_unpackhi_epi32(t5, t7);

  r0 = _mm256_unpacklo_epi64(s0, s4);
  r1 = _mm256_unpackhi_epi64(s0, s4);
  r2 = _mm256_unpacklo_epi64(s1, s5);
  r3 = _mm256_unpackhi_epi64(s1, s5);
  r4 = _mm256_unpacklo_epi64(s2, s6);
  r5 = _mm256_unpackhi_epi64(s2, s6);
  r6 = _mm256_unpacklo_epi64(s3, s7);
  r7 = _mm256_unpackhi_epi64(s3, s7);
}

[[maybe_unused]] static inline void butterfly8_256(
    __m256i &r0, __m256i &r1, __m256i &r2, __m256i &r3,
    __m256i &r4, __m256i &r5, __m256i &r6, __m256i &r7) noexcept {
  const __m256i a0 = _mm256_add_epi16(r0, r1), a1 = _mm256_sub_epi16(r0, r1);
  const __m256i a2 = _mm256_add_epi16(r2, r3), a3 = _mm256_sub_epi16(r2, r3);
  const __m256i a4 = _mm256_add_epi16(r4, r5), a5 = _mm256_sub_epi16(r4, r5);
  const __m256i a6 = _mm256_add_epi16(r6, r7), a7 = _mm256_sub_epi16(r6, r7);

  const __m256i b0 = _mm256_add_epi16(a0, a2), b1 = _mm256_add_epi16(a1, a3);
  const __m256i b2 = _mm256_sub_epi16(a0, a2), b3 = _mm256_sub_epi16(a1, a3);
  const __m256i b4 = _mm256_add_epi16(a4, a6), b5 = _mm256_add_epi16(a5, a7);
  const __m256i b6 = _mm256_sub_epi16(a4, a6), b7 = _mm256_sub_epi16(a5, a7);

  r0 = _mm256_add_epi16(b0, b4); r1 = _mm256_add_epi16(b1, b5);
  r2 = _mm256_add_epi16(b2, b6); r3 = _mm256_add_epi16(b3, b7);
  r4 = _mm256_sub_epi16(b0, b4); r5 = _mm256_sub_epi16(b1, b5);
  r6 = _mm256_sub_epi16(b2, b6); r7 = _mm256_sub_epi16(b3, b7);
}

static void fwht8x8_avx2(const int16_t in_q12[64], int16_t out_walsh[64]) noexcept {
  __m128i r0 = load_q9_row128(in_q12 + 0 * 8);
  __m128i r1 = load_q9_row128(in_q12 + 1 * 8);
  __m128i r2 = load_q9_row128(in_q12 + 2 * 8);
  __m128i r3 = load_q9_row128(in_q12 + 3 * 8);
  __m128i r4 = load_q9_row128(in_q12 + 4 * 8);
  __m128i r5 = load_q9_row128(in_q12 + 5 * 8);
  __m128i r6 = load_q9_row128(in_q12 + 6 * 8);
  __m128i r7 = load_q9_row128(in_q12 + 7 * 8);

  butterfly8_128(r0, r1, r2, r3, r4, r5, r6, r7);
  transpose8x8_128(r0, r1, r2, r3, r4, r5, r6, r7);
  butterfly8_128(r0, r1, r2, r3, r4, r5, r6, r7);
  transpose8x8_128(r0, r1, r2, r3, r4, r5, r6, r7);

  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 0 * 8), r0);
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 1 * 8), r1);
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 2 * 8), r2);
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 3 * 8), r3);
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 4 * 8), r4);
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 5 * 8), r5);
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 6 * 8), r6);
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 7 * 8), r7);
}

static void fwht8x8_batch_avx2(const int16_t *in_q12, int16_t *out_walsh, size_t cell_count) noexcept {
  const __m256i hi = _mm256_set1_epi16(4088);
  const __m256i lo = _mm256_set1_epi16(-4088);
  size_t c = 0;
  for (; c + 2 <= cell_count; c += 2) {
    const int16_t *a = in_q12 + c * 64;
    const int16_t *b = a + 64;
    auto load_dual = [&](size_t row) noexcept -> __m256i {
      const __m128i la = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a + row * 8));
      const __m128i lb = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + row * 8));
      __m256i v = _mm256_set_m128i(lb, la);
      v = _mm256_min_epi16(v, hi);
      v = _mm256_max_epi16(v, lo);
      return _mm256_srai_epi16(v, 3);
    };
    __m256i r0 = load_dual(0), r1 = load_dual(1), r2 = load_dual(2), r3 = load_dual(3);
    __m256i r4 = load_dual(4), r5 = load_dual(5), r6 = load_dual(6), r7 = load_dual(7);

    butterfly8_256(r0, r1, r2, r3, r4, r5, r6, r7);
    transpose8x8_dual256(r0, r1, r2, r3, r4, r5, r6, r7);
    butterfly8_256(r0, r1, r2, r3, r4, r5, r6, r7);
    transpose8x8_dual256(r0, r1, r2, r3, r4, r5, r6, r7);

    int16_t *oa = out_walsh + c * 64;
    int16_t *ob = oa + 64;
    auto store_dual = [&](size_t row, __m256i v) noexcept {
      _mm_storeu_si128(reinterpret_cast<__m128i *>(oa + row * 8), _mm256_castsi256_si128(v));
      _mm_storeu_si128(reinterpret_cast<__m128i *>(ob + row * 8), _mm256_extracti128_si256(v, 1));
    };
    store_dual(0, r0); store_dual(1, r1); store_dual(2, r2); store_dual(3, r3);
    store_dual(4, r4); store_dual(5, r5); store_dual(6, r6); store_dual(7, r7);
  }
  for (; c < cell_count; ++c) {
    fwht8x8_avx2(in_q12 + c * 64, out_walsh + c * 64);
  }
}

static void mrc_accum_avx2(
    int16_t *accum, const int16_t *obs, const uint8_t *glare_erasure_mask, size_t count) noexcept {
  const __m256i floor_sym = _mm256_set1_epi16(-32767);
  size_t i = 0;
  if (glare_erasure_mask == nullptr) {
    for (; i + 16 <= count; i += 16) {
      const __m256i acc = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(accum + i));
      const __m256i ob = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(obs + i));
      const __m256i sum = _mm256_max_epi16(_mm256_adds_epi16(acc, ob), floor_sym);
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(accum + i), sum);
    }
  } else {
    const __m256i bit_masks = _mm256_setr_epi16(
        0x0080, 0x0040, 0x0020, 0x0010, 0x0008, 0x0004, 0x0002, 0x0001,
        0x0080, 0x0040, 0x0020, 0x0010, 0x0008, 0x0004, 0x0002, 0x0001);
    for (; i + 16 <= count; i += 16) {
      const int32_t m0 = static_cast<int32_t>(glare_erasure_mask[(i >> 3) + 0]);
      const int32_t m1 = static_cast<int32_t>(glare_erasure_mask[(i >> 3) + 1]);
      const __m128i lo8 = _mm_set1_epi16(static_cast<int16_t>(m0));
      const __m128i hi8 = _mm_set1_epi16(static_cast<int16_t>(m1));
      const __m256i mbytes = _mm256_set_m128i(hi8, lo8);
      const __m256i keep = _mm256_cmpeq_epi16(_mm256_and_si256(mbytes, bit_masks), _mm256_setzero_si256());
      const __m256i acc = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(accum + i));
      const __m256i ob = _mm256_and_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(obs + i)), keep);
      const __m256i sum = _mm256_max_epi16(_mm256_adds_epi16(acc, ob), floor_sym);
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(accum + i), sum);
    }
  }
  for (; i < count; ++i) {
    const uint8_t erased = (glare_erasure_mask == nullptr)
        ? 0u
        : static_cast<uint8_t>((glare_erasure_mask[i >> 3] >> (7u - (i & 7u))) & 1u);
    const int32_t add = erased ? 0 : static_cast<int32_t>(obs[i]);
    int32_t s = static_cast<int32_t>(accum[i]) + add;
    if (s > 32767) s = 32767;
    if (s < -32767) s = -32767;
    accum[i] = static_cast<int16_t>(s);
  }
}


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

static void dpw_reduce_small_avx2(
    const int16_t *src, int16_t *nxt, int16_t *dst_modes, size_t N) noexcept {
  const size_t M = N >> 1u;
  const size_t sq = M * M;
  int16_t *out_x  = dst_modes;
  int16_t *out_xy = dst_modes + sq;
  int16_t *out_y  = dst_modes + 2u * sq;
  for (size_t my = 0u; my < M; ++my) {
    const int16_t *r0 = src + (2u * my) * N;
    const int16_t *r1 = src + (2u * my + 1u) * N;
    for (size_t mx = 0u; mx < M; ++mx) {
      const int16_t d00 = r0[2u * mx], d10 = r0[2u * mx + 1u];
      const int16_t d01 = r1[2u * mx], d11 = r1[2u * mx + 1u];
      const int16_t dx0 = static_cast<int16_t>(d00 - d10);
      const int16_t dx1 = static_cast<int16_t>(d01 - d11);
      const int16_t sx0 = static_cast<int16_t>(d00 + d10);
      const int16_t sx1 = static_cast<int16_t>(d01 + d11);
      const size_t oidx = my * M + mx;
      nxt[oidx]    = static_cast<int16_t>(static_cast<int16_t>(sx0 + sx1) >> 2);
      out_x[oidx]  = static_cast<int16_t>(dx0 + dx1);
      out_xy[oidx] = static_cast<int16_t>(dx0 - dx1);
      out_y[oidx]  = static_cast<int16_t>(sx0 - sx1);
    }
  }
}

static void dpw_tree64_avx2(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept {
  alignas(32) int16_t l1[32 * 32];
  alignas(32) int16_t l2[16 * 16];
  alignas(32) int16_t l3[8 * 8];
  int16_t l4[4 * 4];
  int16_t l5[2 * 2];
  int16_t root[1];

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

  dpw_reduce_small_avx2(l3, l4,   out_modes + 4032u, 8u);
  dpw_reduce_small_avx2(l4, l5,   out_modes + 4080u, 4u);
  dpw_reduce_small_avx2(l5, root, out_modes + 4092u, 2u);
  out_modes[4095] = root[0];
}

static void dpw_tree64_batch_avx2(
    const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept {
  for (size_t t = 0u; t < tile_count; ++t) {
    dpw_tree64_avx2(in_q12 + t * 4096u, out_modes + t * 4096u);
  }
}

static const KernelTable kAvx2Table = {
    AIRGAP_BACKEND_AVX2,
    &fwht8x8_avx2,
    &fwht8x8_batch_avx2,
    &mrc_accum_avx2,
    &dpw_tree64_avx2,
    &dpw_tree64_batch_avx2,
};

} // namespace

const KernelTable &table_avx2() noexcept {
  return kAvx2Table;
}

} // namespace airgap::kernels
#endif
