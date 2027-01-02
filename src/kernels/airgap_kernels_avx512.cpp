/*
 * purrfec-airgap (AIRGAP_1.0) — Isolated AVX-512BW 4-Cell Batched 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"

#if defined(AIRGAP_HAS_AVX512BW)
#include <cstring>
#include <immintrin.h>

#include "resample_simd.hpp"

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
  // Low-resolution receiver path. Each lane gathers a pair of horizontal
  // neighbours, as in the SIMD128 dot product. Camera dimensions are capped
  // at 8192, so the pixel offsets fit signed 32-bit gather indices.
  if (!out_dpw4096) {
    const auto splat = [](int x) { return _mm512_set1_epi32(x); };
    const __m512i lx = _mm512_setr_epi32(2,6,10,14,18,22,26,30,34,38,42,46,50,54,58,62);
    // Preserve both Q6 rounding steps. The corner differences fit 25 bits.
    const auto interp = [&](const __m512i a, const __m512i b, const __m512i t) {
      const __m512i delta = _mm512_mullo_epi32(_mm512_sub_epi32(b, a), t);
      return _mm512_add_epi32(a, _mm512_maskz_srai_epi32(0xffff, _mm512_add_epi32(delta, splat(32)), 6));
    };
    const auto edge = [&](int i) {
      return interp(splat(uv_corners_q8[i]), splat(uv_corners_q8[i+2]), lx);
    };
    const __m512i tu = edge(0), bu = edge(4), tv = edge(1), bv = edge(5);
    const __m512i dx = _mm512_setr_epi32(0,1,0,1, 0,1,0,1, 0,1,0,1, 0,1,0,1);
    const __m512i dy = _mm512_setr_epi32(2,2,6,6, 2,2,6,6, 2,2,6,6, 2,2,6,6);
    const auto cells = [](const uint8_t *p) {
      const __m128i bytes = _mm_shuffle_epi8(_mm_loadu_si32(p),
          _mm_setr_epi8(0,0,0,0, 1,1,1,1, 2,2,2,2, 3,3,3,3));
      return _mm512_maskz_cvtepu8_epi32(0xffff, bytes);
    };
    __m512i sat = _mm512_setzero_si512();
    for (unsigned c = 0; c < 56; c += 4) {
      const __m512i qx = _mm512_add_epi32(_mm512_maskz_slli_epi32(0xffff, cells(cell_cx+c), 1), dx);
      const __m512i ly = _mm512_add_epi32(_mm512_maskz_slli_epi32(0xffff, cells(cell_cy+c), 3), dy);
      const auto coord = [&](const __m512i top, const __m512i bot, uint32_t dim) {
        const __m512i v = interp(_mm512_maskz_permutexvar_epi32(0xffff, qx, top),
                                 _mm512_maskz_permutexvar_epi32(0xffff, qx, bot), ly);
        return _mm512_maskz_min_epi32(0xffff, _mm512_maskz_max_epi32(0xffff, v, splat(0)),
                                     splat(int((dim - 1u) * 256u - 1u)));
      };
      const __m512i u = coord(tu, bu, w), v = coord(tv, bv, h);
      const __m512i off = _mm512_add_epi32(_mm512_maskz_srli_epi32(0xffff, u, 8),
          _mm512_mullo_epi32(_mm512_maskz_srli_epi32(0xffff, v, 8), splat(int(w))));
      const __m512i fx = _mm512_and_si512(u, splat(255));
      const __m512i fy = _mm512_and_si512(v, splat(255));
      const __m512i wx = _mm512_or_si512(_mm512_maskz_slli_epi32(0xffff, fx, 16),
                                         _mm512_sub_epi32(splat(256), fx));
      const auto row = [&](const uint16_t *p) {
        return _mm512_madd_epi16(_mm512_mask_i32gather_epi32(splat(0), 0xffff, off, p, 2), wx);
      };
      const __m512i r0 = row(lin_q12), r1 = row(lin_q12 + w);
      const __m512i sum = _mm512_add_epi32(_mm512_maskz_slli_epi32(0xffff, r0, 8),
          _mm512_mullo_epi32(_mm512_sub_epi32(r1, r0), fy));
      const __m512i raw = _mm512_maskz_srli_epi32(0xffff, _mm512_add_epi32(sum, splat(32768)), 16);
      const __mmask16 glare = _mm512_cmpge_epi32_mask(raw, splat(glare_q12));
      sat = _mm512_mask_add_epi32(sat, glare, sat, splat(1));
      const __m512i prod = _mm512_mullo_epi32(_mm512_sub_epi32(raw, splat(mid_q12)), splat(inv_amp_q10));
      const __m512i rounded = _mm512_add_epi32(_mm512_maskz_abs_epi32(0xffff, prod), splat(65536));
      const __m512i mag = _mm512_maskz_min_epi32(~glare,
          _mm512_maskz_srli_epi32(0xffff, rounded, 17), splat(70));
      const __m512i q = _mm512_mask_sub_epi32(mag, _mm512_cmplt_epi32_mask(prod, splat(0)), splat(0), mag);
      _mm_storeu_si128(reinterpret_cast<__m128i *>(out_q4_q5 + 4*c), _mm512_maskz_cvtepi32_epi8(0xffff, q));
    }
    return 4u * static_cast<uint32_t>(_mm512_reduce_add_epi32(sat));
  }
  return resample_simd<true>(lin_q12, w, h, uv_corners_q8, mid_q12, inv_amp_q10, glare_q12,
                             cell_cx, cell_cy, out_q4_q5, out_dpw4096);
}

static inline __m512i lut32_u16_avx512(
    __m512i idx,
    __m512i t0, __m512i t1, __m512i t2, __m512i t3,
    __m512i t4, __m512i t5, __m512i t6, __m512i t7) noexcept {
  const __m512i q0 = _mm512_permutex2var_epi16(t0, idx, t1);
  const __m512i q1 = _mm512_permutex2var_epi16(t2, idx, t3);
  const __m512i q2 = _mm512_permutex2var_epi16(t4, idx, t5);
  const __m512i q3 = _mm512_permutex2var_epi16(t6, idx, t7);
  const __mmask32 m6 = _mm512_test_epi16_mask(idx, _mm512_set1_epi16(64));
  const __mmask32 m7 = _mm512_test_epi16_mask(idx, _mm512_set1_epi16(128));
  const __m512i lo = _mm512_mask_mov_epi16(q0, m6, q1);
  const __m512i hi = _mm512_mask_mov_epi16(q2, m6, q3);
  return _mm512_mask_mov_epi16(lo, m7, hi);
}

static inline __m512i pack_chan32_u16_avx512(__m512i px0, __m512i px1, __m512i mask_ff) noexcept {
  const __m256i lo = _mm512_cvtepi32_epi16(_mm512_and_si512(px0, mask_ff));
  const __m256i hi = _mm512_cvtepi32_epi16(_mm512_and_si512(px1, mask_ff));
  return _mm512_inserti64x4(_mm512_castsi256_si512(lo), hi, 1);
}

static void linearize_rgba_q12_avx512(
    const uint8_t *src, ptrdiff_t src_stride, uint16_t *dst,
    uint32_t width, uint32_t height, const uint16_t lut[256]) noexcept {
  // Keep the entire 256x16b gamma LUT in 8 ZMM registers (0 gathers, 0 spills).
  const __m512i t0 = _mm512_loadu_si512(lut +   0u);
  const __m512i t1 = _mm512_loadu_si512(lut +  32u);
  const __m512i t2 = _mm512_loadu_si512(lut +  64u);
  const __m512i t3 = _mm512_loadu_si512(lut +  96u);
  const __m512i t4 = _mm512_loadu_si512(lut + 128u);
  const __m512i t5 = _mm512_loadu_si512(lut + 160u);
  const __m512i t6 = _mm512_loadu_si512(lut + 192u);
  const __m512i t7 = _mm512_loadu_si512(lut + 224u);
  const __m512i mask_rg_gb = _mm512_set1_epi32(0x0000FFFF);
  const __m512i mask_ff = _mm512_set1_epi32(0xFF);
  const __m512i v_two16 = _mm512_set1_epi16(2);

  for (uint32_t y = 0u; y < height; ++y) {
    const uint8_t *s = src + static_cast<ptrdiff_t>(y) * src_stride;
    uint16_t *d = dst + static_cast<size_t>(y) * width;
    uint32_t x = 0u;
    for (; x + 32u <= width; x += 32u) {
      const uint8_t *p = s + static_cast<size_t>(x) * 4u;
      const __m512i px0 = _mm512_loadu_si512(p);
      const __m512i px1 = _mm512_loadu_si512(p + 64);
      const __m512i diff = _mm512_or_si512(
          _mm512_xor_si512(px0, _mm512_srli_epi32(px0, 8)),
          _mm512_xor_si512(px1, _mm512_srli_epi32(px1, 8)));
      if (_mm512_test_epi32_mask(diff, mask_rg_gb) == 0u) {
        int32_t first_px = 0;
        std::memcpy(&first_px, p, 4);
        const __m512i first = _mm512_set1_epi32(first_px);
        if ((_mm512_cmpeq_epi32_mask(px0, first) & _mm512_cmpeq_epi32_mask(px1, first)) == 0xFFFFu) {
          _mm512_storeu_si512(d + x, _mm512_set1_epi16(static_cast<short>(lut[p[0]])));
          continue;
        }
        const __m512i r = pack_chan32_u16_avx512(px0, px1, mask_ff);
        _mm512_storeu_si512(d + x, lut32_u16_avx512(r, t0, t1, t2, t3, t4, t5, t6, t7));
        continue;
      }
      uint64_t a;
      std::memcpy(&a, p, 8);
      if (static_cast<uint32_t>(a) == static_cast<uint32_t>(a >> 32)) {
        const __m512i first = _mm512_set1_epi32(static_cast<int32_t>(a));
        if ((_mm512_cmpeq_epi32_mask(px0, first) & _mm512_cmpeq_epi32_mask(px1, first)) == 0xFFFFu) {
          const uint16_t luma = static_cast<uint16_t>(
              (static_cast<uint32_t>(lut[p[0]]) + 2u * static_cast<uint32_t>(lut[p[1]]) +
               static_cast<uint32_t>(lut[p[2]]) + 2u) >> 2u);
          _mm512_storeu_si512(d + x, _mm512_set1_epi16(static_cast<short>(luma)));
          continue;
        }
      }
      const __m512i lr = lut32_u16_avx512(pack_chan32_u16_avx512(px0, px1, mask_ff),
                                          t0, t1, t2, t3, t4, t5, t6, t7);
      const __m512i lg = lut32_u16_avx512(
          pack_chan32_u16_avx512(_mm512_srli_epi32(px0, 8), _mm512_srli_epi32(px1, 8), mask_ff),
          t0, t1, t2, t3, t4, t5, t6, t7);
      const __m512i lb = lut32_u16_avx512(
          pack_chan32_u16_avx512(_mm512_srli_epi32(px0, 16), _mm512_srli_epi32(px1, 16), mask_ff),
          t0, t1, t2, t3, t4, t5, t6, t7);
      // lut values are in [0, 4096], so lr + 2*lg + lb + 2 <= 16386 fits uint16_t cleanly.
      const __m512i sum = _mm512_add_epi16(
          _mm512_add_epi16(lr, lb),
          _mm512_add_epi16(_mm512_add_epi16(lg, lg), v_two16));
      _mm512_storeu_si512(d + x, _mm512_srli_epi16(sum, 2));
    }
    for (; x + 16u <= width; x += 16u) {
      const uint8_t *p = s + static_cast<size_t>(x) * 4u;
      const __m512i px = _mm512_loadu_si512(p);
      const __m512i diff = _mm512_xor_si512(px, _mm512_srli_epi32(px, 8));
      if (_mm512_test_epi32_mask(diff, mask_rg_gb) == 0u) {
        const __m512i r = _mm512_castsi256_si512(_mm512_cvtepi32_epi16(_mm512_and_si512(px, mask_ff)));
        const __m512i res = lut32_u16_avx512(r, t0, t1, t2, t3, t4, t5, t6, t7);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(d + x), _mm512_castsi512_si256(res));
        continue;
      }
      for (uint32_t k = 0u; k < 16u; ++k) {
        const uint8_t *q = p + k * 4u;
        d[x + k] = static_cast<uint16_t>(
            (static_cast<uint32_t>(lut[q[0]]) + 2u * static_cast<uint32_t>(lut[q[1]]) +
             static_cast<uint32_t>(lut[q[2]]) + 2u) >> 2u);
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

static void fine_tap_batch_2x2_q12_avx512(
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

static const KernelTable kAvx512Table = {
    AIRGAP_BACKEND_AVX512BW,
    &dpw_tree64_avx512,
    &dpw_tree64_batch_avx512,
    &pyr_down2x_q12_avx512,
    &resample_tile56_q12_avx512,
    &linearize_rgba_q12_avx512,
    &fine_tap_batch_2x2_q12_avx512,
};

} // namespace

const KernelTable &table_avx512bw() noexcept {
  return kAvx512Table;
}

} // namespace airgap::kernels
#endif
