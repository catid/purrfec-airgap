/*
 * purrfec-airgap (AIRGAP_1.0) — Isolated AVX-512BW 4-Cell Batched 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"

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


static void dpw_reduce_small_avx512(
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

static void dpw_tree64_avx512(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept {
  alignas(64) int16_t l1[32 * 32];
  alignas(64) int16_t l2[16 * 16];
  alignas(64) int16_t l3[8 * 8];
  int16_t l4[4 * 4];
  int16_t l5[2 * 2];
  int16_t root[1];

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

  dpw_reduce_small_avx512(l3, l4,   out_modes + 4032u, 8u);
  dpw_reduce_small_avx512(l4, l5,   out_modes + 4080u, 4u);
  dpw_reduce_small_avx512(l5, root, out_modes + 4092u, 2u);
  out_modes[4095] = root[0];
}

static void dpw_tree64_batch_avx512(
    const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept {
  for (size_t t = 0u; t < tile_count; ++t) {
    dpw_tree64_avx512(in_q12 + t * 4096u, out_modes + t * 4096u);
  }
}

static const KernelTable kAvx512Table = {
    AIRGAP_BACKEND_AVX512BW,
    &fwht8x8_avx512,
    &fwht8x8_batch_avx512,
    &mrc_accum_avx512,
    &dpw_tree64_avx512,
    &dpw_tree64_batch_avx512,
};

} // namespace

const KernelTable &table_avx512bw() noexcept {
  return kAvx512Table;
}

} // namespace airgap::kernels
#endif
