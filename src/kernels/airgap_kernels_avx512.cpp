/*
 * purrfec-airgap (AIRGAP_1.0) — Isolated AVX-512BW 4-Cell Batched 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"
#include "airgap_dpw_common.hpp"

#if defined(AIRGAP_HAS_AVX512BW)
#include <immintrin.h>

namespace airgap::kernels {
namespace {

[[maybe_unused]] static inline __m128i load_q9_row128_512(const int16_t *p) noexcept {
  const __m128i hi = _mm_set1_epi16(4088);
  const __m128i lo = _mm_set1_epi16(-4088);
  __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(p));
  v = _mm_min_epi16(v, hi);
  v = _mm_max_epi16(v, lo);
  return _mm_srai_epi16(v, 3);
}

[[maybe_unused]] static inline void transpose8x8_quad512(
    __m512i &r0, __m512i &r1, __m512i &r2, __m512i &r3,
    __m512i &r4, __m512i &r5, __m512i &r6, __m512i &r7) noexcept {
  const __m512i t0 = _mm512_unpacklo_epi16(r0, r1);
  const __m512i t1 = _mm512_unpackhi_epi16(r0, r1);
  const __m512i t2 = _mm512_unpacklo_epi16(r2, r3);
  const __m512i t3 = _mm512_unpackhi_epi16(r2, r3);
  const __m512i t4 = _mm512_unpacklo_epi16(r4, r5);
  const __m512i t5 = _mm512_unpackhi_epi16(r4, r5);
  const __m512i t6 = _mm512_unpacklo_epi16(r6, r7);
  const __m512i t7 = _mm512_unpackhi_epi16(r6, r7);

  const __m512i s0 = _mm512_unpacklo_epi32(t0, t2);
  const __m512i s1 = _mm512_unpackhi_epi32(t0, t2);
  const __m512i s2 = _mm512_unpacklo_epi32(t1, t3);
  const __m512i s3 = _mm512_unpackhi_epi32(t1, t3);
  const __m512i s4 = _mm512_unpacklo_epi32(t4, t6);
  const __m512i s5 = _mm512_unpackhi_epi32(t4, t6);
  const __m512i s6 = _mm512_unpacklo_epi32(t5, t7);
  const __m512i s7 = _mm512_unpackhi_epi32(t5, t7);

  r0 = _mm512_unpacklo_epi64(s0, s4);
  r1 = _mm512_unpackhi_epi64(s0, s4);
  r2 = _mm512_unpacklo_epi64(s1, s5);
  r3 = _mm512_unpackhi_epi64(s1, s5);
  r4 = _mm512_unpacklo_epi64(s2, s6);
  r5 = _mm512_unpackhi_epi64(s2, s6);
  r6 = _mm512_unpacklo_epi64(s3, s7);
  r7 = _mm512_unpackhi_epi64(s3, s7);
}

[[maybe_unused]] static inline void butterfly8_512(
    __m512i &r0, __m512i &r1, __m512i &r2, __m512i &r3,
    __m512i &r4, __m512i &r5, __m512i &r6, __m512i &r7) noexcept {
  const __m512i a0 = _mm512_add_epi16(r0, r1), a1 = _mm512_sub_epi16(r0, r1);
  const __m512i a2 = _mm512_add_epi16(r2, r3), a3 = _mm512_sub_epi16(r2, r3);
  const __m512i a4 = _mm512_add_epi16(r4, r5), a5 = _mm512_sub_epi16(r4, r5);
  const __m512i a6 = _mm512_add_epi16(r6, r7), a7 = _mm512_sub_epi16(r6, r7);

  const __m512i b0 = _mm512_add_epi16(a0, a2), b1 = _mm512_add_epi16(a1, a3);
  const __m512i b2 = _mm512_sub_epi16(a0, a2), b3 = _mm512_sub_epi16(a1, a3);
  const __m512i b4 = _mm512_add_epi16(a4, a6), b5 = _mm512_add_epi16(a5, a7);
  const __m512i b6 = _mm512_sub_epi16(a4, a6), b7 = _mm512_sub_epi16(a5, a7);

  r0 = _mm512_add_epi16(b0, b4); r1 = _mm512_add_epi16(b1, b5);
  r2 = _mm512_add_epi16(b2, b6); r3 = _mm512_add_epi16(b3, b7);
  r4 = _mm512_sub_epi16(b0, b4); r5 = _mm512_sub_epi16(b1, b5);
  r6 = _mm512_sub_epi16(b2, b6); r7 = _mm512_sub_epi16(b3, b7);
}

static void fwht8x8_avx512(const int16_t in_q12[64], int16_t out_walsh[64]) noexcept {
  __m128i r0 = load_q9_row128_512(in_q12 + 0 * 8);
  __m128i r1 = load_q9_row128_512(in_q12 + 1 * 8);
  __m128i r2 = load_q9_row128_512(in_q12 + 2 * 8);
  __m128i r3 = load_q9_row128_512(in_q12 + 3 * 8);
  __m128i r4 = load_q9_row128_512(in_q12 + 4 * 8);
  __m128i r5 = load_q9_row128_512(in_q12 + 5 * 8);
  __m128i r6 = load_q9_row128_512(in_q12 + 6 * 8);
  __m128i r7 = load_q9_row128_512(in_q12 + 7 * 8);

  __m512i z0 = _mm512_castsi128_si512(r0), z1 = _mm512_castsi128_si512(r1);
  __m512i z2 = _mm512_castsi128_si512(r2), z3 = _mm512_castsi128_si512(r3);
  __m512i z4 = _mm512_castsi128_si512(r4), z5 = _mm512_castsi128_si512(r5);
  __m512i z6 = _mm512_castsi128_si512(r6), z7 = _mm512_castsi128_si512(r7);

  butterfly8_512(z0, z1, z2, z3, z4, z5, z6, z7);
  transpose8x8_quad512(z0, z1, z2, z3, z4, z5, z6, z7);
  butterfly8_512(z0, z1, z2, z3, z4, z5, z6, z7);
  transpose8x8_quad512(z0, z1, z2, z3, z4, z5, z6, z7);

  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 0 * 8), _mm512_castsi512_si128(z0));
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 1 * 8), _mm512_castsi512_si128(z1));
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 2 * 8), _mm512_castsi512_si128(z2));
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 3 * 8), _mm512_castsi512_si128(z3));
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 4 * 8), _mm512_castsi512_si128(z4));
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 5 * 8), _mm512_castsi512_si128(z5));
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 6 * 8), _mm512_castsi512_si128(z6));
  _mm_storeu_si128(reinterpret_cast<__m128i *>(out_walsh + 7 * 8), _mm512_castsi512_si128(z7));
}

static void fwht8x8_batch_avx512(const int16_t *in_q12, int16_t *out_walsh, size_t cell_count) noexcept {
  const __m512i hi = _mm512_set1_epi16(4088);
  const __m512i lo = _mm512_set1_epi16(-4088);
  size_t c = 0;
  for (; c + 4 <= cell_count; c += 4) {
    const int16_t *c0 = in_q12 + (c + 0) * 64;
    const int16_t *c1 = in_q12 + (c + 1) * 64;
    const int16_t *c2 = in_q12 + (c + 2) * 64;
    const int16_t *c3 = in_q12 + (c + 3) * 64;
    auto load_quad = [&](size_t row) noexcept -> __m512i {
      __m512i v = _mm512_castsi128_si512(_mm_loadu_si128(reinterpret_cast<const __m128i *>(c0 + row * 8)));
      v = _mm512_inserti32x4(v, _mm_loadu_si128(reinterpret_cast<const __m128i *>(c1 + row * 8)), 1);
      v = _mm512_inserti32x4(v, _mm_loadu_si128(reinterpret_cast<const __m128i *>(c2 + row * 8)), 2);
      v = _mm512_inserti32x4(v, _mm_loadu_si128(reinterpret_cast<const __m128i *>(c3 + row * 8)), 3);
      v = _mm512_min_epi16(v, hi);
      v = _mm512_max_epi16(v, lo);
      return _mm512_srai_epi16(v, 3);
    };
    __m512i r0 = load_quad(0), r1 = load_quad(1), r2 = load_quad(2), r3 = load_quad(3);
    __m512i r4 = load_quad(4), r5 = load_quad(5), r6 = load_quad(6), r7 = load_quad(7);

    butterfly8_512(r0, r1, r2, r3, r4, r5, r6, r7);
    transpose8x8_quad512(r0, r1, r2, r3, r4, r5, r6, r7);
    butterfly8_512(r0, r1, r2, r3, r4, r5, r6, r7);
    transpose8x8_quad512(r0, r1, r2, r3, r4, r5, r6, r7);

    int16_t *o0 = out_walsh + (c + 0) * 64;
    int16_t *o1 = out_walsh + (c + 1) * 64;
    int16_t *o2 = out_walsh + (c + 2) * 64;
    int16_t *o3 = out_walsh + (c + 3) * 64;
    auto store_quad = [&](size_t row, __m512i v) noexcept {
      _mm_storeu_si128(reinterpret_cast<__m128i *>(o0 + row * 8), _mm512_castsi512_si128(v));
      _mm_storeu_si128(reinterpret_cast<__m128i *>(o1 + row * 8), _mm512_extracti32x4_epi32(v, 1));
      _mm_storeu_si128(reinterpret_cast<__m128i *>(o2 + row * 8), _mm512_extracti32x4_epi32(v, 2));
      _mm_storeu_si128(reinterpret_cast<__m128i *>(o3 + row * 8), _mm512_extracti32x4_epi32(v, 3));
    };
    store_quad(0, r0); store_quad(1, r1); store_quad(2, r2); store_quad(3, r3);
    store_quad(4, r4); store_quad(5, r5); store_quad(6, r6); store_quad(7, r7);
  }
  for (; c < cell_count; ++c) {
    fwht8x8_avx512(in_q12 + c * 64, out_walsh + c * 64);
  }
}

[[maybe_unused]] static inline uint8_t bitrev8(uint8_t b) noexcept {
  b = static_cast<uint8_t>(((b & 0xF0u) >> 4u) | ((b & 0x0Fu) << 4u));
  b = static_cast<uint8_t>(((b & 0xCCu) >> 2u) | ((b & 0x33u) << 2u));
  b = static_cast<uint8_t>(((b & 0xAAu) >> 1u) | ((b & 0x55u) << 1u));
  return b;
}

static void mrc_accum_avx512(
    int16_t *accum, const int16_t *obs, const uint8_t *glare_erasure_mask, size_t count) noexcept {
  const __m512i floor_sym = _mm512_set1_epi16(-32767);
  size_t i = 0;
  if (glare_erasure_mask == nullptr) {
    for (; i + 32 <= count; i += 32) {
      const __m512i acc = _mm512_loadu_si512(accum + i);
      const __m512i ob = _mm512_loadu_si512(obs + i);
      const __m512i sum = _mm512_max_epi16(_mm512_adds_epi16(acc, ob), floor_sym);
      _mm512_storeu_si512(accum + i, sum);
    }
  } else {
    for (; i + 32 <= count; i += 32) {
      const uint32_t e0 = bitrev8(glare_erasure_mask[(i >> 3) + 0]);
      const uint32_t e1 = bitrev8(glare_erasure_mask[(i >> 3) + 1]);
      const uint32_t e2 = bitrev8(glare_erasure_mask[(i >> 3) + 2]);
      const uint32_t e3 = bitrev8(glare_erasure_mask[(i >> 3) + 3]);
      const __mmask32 keep = static_cast<__mmask32>(~(e0 | (e1 << 8u) | (e2 << 16u) | (e3 << 24u)));
      const __m512i acc = _mm512_loadu_si512(accum + i);
      const __m512i ob = _mm512_maskz_loadu_epi16(keep, obs + i);
      const __m512i sum = _mm512_max_epi16(_mm512_adds_epi16(acc, ob), floor_sym);
      _mm512_storeu_si512(accum + i, sum);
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

static inline int16_t hmax16_256(__m256i v) noexcept {
  __m128i m = _mm_max_epi16(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
  m = _mm_max_epi16(m, _mm_srli_si128(m, 8));
  m = _mm_max_epi16(m, _mm_srli_si128(m, 4));
  m = _mm_max_epi16(m, _mm_srli_si128(m, 2));
  return static_cast<int16_t>(_mm_extract_epi16(m, 0));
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

static void eham16_siso_q5_avx512(
    const int16_t r_q5[16], int16_t ext_out_q5[16], int32_t alpha_q8) noexcept {
  int16_t r_clamped[16];
  alignas(32) uint16_t cands[16];
  alignas(32) int16_t metrics[16];
  int16_t best_m = kEhamNegInfQ5;
  uint16_t best_cw = 0u;
  eham16_build_candidates_q5(r_q5, r_clamped, cands, metrics, best_m, best_cw);

  const __m512i vc = _mm512_broadcast_i64x4(_mm256_load_si256(reinterpret_cast<const __m256i *>(cands)));
  const __m512i vm = _mm512_broadcast_i64x4(_mm256_load_si256(reinterpret_cast<const __m256i *>(metrics)));
  const __m512i vneg = _mm512_set1_epi16(kEhamNegInfQ5);
  const int32_t fallback_mag = (static_cast<int32_t>(best_m) * 56 + 128) >> 8;

  for (int i = 0; i < 16; i += 2) {
    const uint16_t b0 = static_cast<uint16_t>((best_cw >> i) & 1u);
    const uint16_t b1 = static_cast<uint16_t>((best_cw >> (i + 1)) & 1u);
    const int16_t m0 = static_cast<int16_t>(1u << i);
    const int16_t m1 = static_cast<int16_t>(1u << (i + 1));
    const __m512i bmask = _mm512_inserti64x4(_mm512_castsi256_si512(_mm256_set1_epi16(m0)),
                                             _mm256_set1_epi16(m1), 1);
    const __m512i want = _mm512_inserti64x4(_mm512_castsi256_si512(_mm256_set1_epi16(b0 ? int16_t{0} : m0)),
                                            _mm256_set1_epi16(b1 ? int16_t{0} : m1), 1);
    const __mmask32 eq = _mm512_cmpeq_epi16_mask(_mm512_and_si512(vc, bmask), want);
    const __m512i sel = _mm512_mask_blend_epi16(eq, vneg, vm);
    const int16_t comp0 = hmax16_256(_mm512_castsi512_si256(sel));
    const int16_t comp1 = hmax16_256(_mm512_extracti64x4_epi64(sel, 1));
    ext_out_q5[i] = eham16_finalize_extrinsic_q5(
        best_m, comp0, b0, r_clamped[i], fallback_mag, alpha_q8);
    ext_out_q5[i + 1] = eham16_finalize_extrinsic_q5(
        best_m, comp1, b1, r_clamped[i + 1], fallback_mag, alpha_q8);
  }
}

static bool tpc16_siso_grid256_q5_avx512(
    int16_t llr_q5[256], uint8_t out_msg15[15]) noexcept {
  return tpc16_siso_grid256_q5_common(eham16_siso_q5_avx512, llr_q5, out_msg15);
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
    &fwht8x8_avx512,
    &fwht8x8_batch_avx512,
    &mrc_accum_avx512,
    &dpw_tree64_avx512,
    &dpw_tree64_batch_avx512,
    &pyr_down2x_q12_avx512,
    &tpc16_siso_grid256_q5_avx512,
    &resample_tile56_q12_avx512,
};

} // namespace

const KernelTable &table_avx512bw() noexcept {
  return kAvx512Table;
}

} // namespace airgap::kernels
#endif
