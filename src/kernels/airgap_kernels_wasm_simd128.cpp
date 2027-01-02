/*
 * purrfec-airgap (AIRGAP_1.0) — Freestanding W3C WASM SIMD128 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"

#if defined(AIRGAP_HAS_WASM_SIMD128)
#include <cstring>
#include <wasm_simd128.h>

#include "resample_simd.hpp"

namespace airgap::kernels {
namespace {

static void dpw_tree64_wasm(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept {
  alignas(16) int16_t l1[32 * 32];
  alignas(16) int16_t l2[16 * 16];
  alignas(16) int16_t l3[8 * 8];

  const v128_t hi = wasm_i16x8_splat(2044);
  const v128_t lo = wasm_i16x8_splat(-2044);

  // l=5: 64x64 -> 32x32 (shift=1, clamp=[-2044, +2044])
  for (size_t my = 0u; my < 32u; ++my) {
    const int16_t *r0 = in_q12 + (2u * my) * 64u;
    const int16_t *r1 = in_q12 + (2u * my + 1u) * 64u;
    for (size_t blk = 0u; blk < 4u; ++blk) {
      const v128_t a0 = wasm_i16x8_max(wasm_i16x8_min(wasm_v128_load(r0 + blk * 16u), hi), lo);
      const v128_t a1 = wasm_i16x8_max(wasm_i16x8_min(wasm_v128_load(r0 + blk * 16u + 8u), hi), lo);
      const v128_t b0 = wasm_i16x8_max(wasm_i16x8_min(wasm_v128_load(r1 + blk * 16u), hi), lo);
      const v128_t b1 = wasm_i16x8_max(wasm_i16x8_min(wasm_v128_load(r1 + blk * 16u + 8u), hi), lo);
      const v128_t d00 = wasm_i16x8_shuffle(a0, a1, 0, 2, 4, 6, 8, 10, 12, 14);
      const v128_t d10 = wasm_i16x8_shuffle(a0, a1, 1, 3, 5, 7, 9, 11, 13, 15);
      const v128_t d01 = wasm_i16x8_shuffle(b0, b1, 0, 2, 4, 6, 8, 10, 12, 14);
      const v128_t d11 = wasm_i16x8_shuffle(b0, b1, 1, 3, 5, 7, 9, 11, 13, 15);
      const v128_t sx0 = wasm_i16x8_add(d00, d10);
      const v128_t sx1 = wasm_i16x8_add(d01, d11);
      const size_t off = my * 32u + blk * 8u;
      wasm_v128_store(out_modes +    0u + off, wasm_i16x8_sub(d00, d10));
      wasm_v128_store(out_modes + 1024u + off, wasm_i16x8_sub(d01, d11));
      wasm_v128_store(out_modes + 2048u + off, wasm_i16x8_sub(sx0, sx1));
      wasm_v128_store(l1 + off, wasm_i16x8_shr(wasm_i16x8_add(sx0, sx1), 1));
    }
  }

  // l=4: 32x32 -> 16x16 (shift=1)
  for (size_t my = 0u; my < 16u; ++my) {
    const int16_t *r0 = l1 + (2u * my) * 32u;
    const int16_t *r1 = l1 + (2u * my + 1u) * 32u;
    for (size_t blk = 0u; blk < 2u; ++blk) {
      const v128_t a0 = wasm_v128_load(r0 + blk * 16u);
      const v128_t a1 = wasm_v128_load(r0 + blk * 16u + 8u);
      const v128_t b0 = wasm_v128_load(r1 + blk * 16u);
      const v128_t b1 = wasm_v128_load(r1 + blk * 16u + 8u);
      const v128_t d00 = wasm_i16x8_shuffle(a0, a1, 0, 2, 4, 6, 8, 10, 12, 14);
      const v128_t d10 = wasm_i16x8_shuffle(a0, a1, 1, 3, 5, 7, 9, 11, 13, 15);
      const v128_t d01 = wasm_i16x8_shuffle(b0, b1, 0, 2, 4, 6, 8, 10, 12, 14);
      const v128_t d11 = wasm_i16x8_shuffle(b0, b1, 1, 3, 5, 7, 9, 11, 13, 15);
      const v128_t sx0 = wasm_i16x8_add(d00, d10);
      const v128_t sx1 = wasm_i16x8_add(d01, d11);
      const size_t off = my * 16u + blk * 8u;
      wasm_v128_store(out_modes + 3072u + off, wasm_i16x8_sub(d00, d10));
      wasm_v128_store(out_modes + 3328u + off, wasm_i16x8_sub(d01, d11));
      wasm_v128_store(out_modes + 3584u + off, wasm_i16x8_sub(sx0, sx1));
      wasm_v128_store(l2 + off, wasm_i16x8_shr(wasm_i16x8_add(sx0, sx1), 1));
    }
  }

  // l=3: 16x16 -> 8x8 (shift=2)
  for (size_t my = 0u; my < 8u; ++my) {
    const int16_t *r0 = l2 + (2u * my) * 16u;
    const int16_t *r1 = l2 + (2u * my + 1u) * 16u;
    const v128_t a0 = wasm_v128_load(r0), a1 = wasm_v128_load(r0 + 8u);
    const v128_t b0 = wasm_v128_load(r1), b1 = wasm_v128_load(r1 + 8u);
    const v128_t d00 = wasm_i16x8_shuffle(a0, a1, 0, 2, 4, 6, 8, 10, 12, 14);
    const v128_t d10 = wasm_i16x8_shuffle(a0, a1, 1, 3, 5, 7, 9, 11, 13, 15);
    const v128_t d01 = wasm_i16x8_shuffle(b0, b1, 0, 2, 4, 6, 8, 10, 12, 14);
    const v128_t d11 = wasm_i16x8_shuffle(b0, b1, 1, 3, 5, 7, 9, 11, 13, 15);
    const v128_t sx0 = wasm_i16x8_add(d00, d10);
    const v128_t sx1 = wasm_i16x8_add(d01, d11);
    const size_t off = my * 8u;
    wasm_v128_store(out_modes + 3840u + off, wasm_i16x8_sub(d00, d10));
    wasm_v128_store(out_modes + 3904u + off, wasm_i16x8_sub(d01, d11));
    wasm_v128_store(out_modes + 3968u + off, wasm_i16x8_sub(sx0, sx1));
    wasm_v128_store(l3 + off, wasm_i16x8_shr(wasm_i16x8_add(sx0, sx1), 2));
  }

  dpw_reduce_small_tail(l3, out_modes);
}

static void dpw_tree64_batch_wasm(
    const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept {
  for (size_t t = 0u; t < tile_count; ++t) {
    dpw_tree64_wasm(in_q12 + t * 4096u, out_modes + t * 4096u);
  }
}

static void pyr_down2x_q12_wasm(
    const uint16_t *src, uint32_t src_w, uint16_t *dst, uint32_t dst_w, uint32_t dst_h) noexcept {
  const v128_t v_two = wasm_i16x8_splat(2);
  for (uint32_t y = 0u; y < dst_h; ++y) {
    const uint16_t *r0 = src + static_cast<size_t>(2u * y) * src_w;
    const uint16_t *r1 = r0 + src_w;
    uint16_t *d = dst + static_cast<size_t>(y) * dst_w;
    uint32_t x = 0u;
    for (; x + 8u <= dst_w; x += 8u) {
      const v128_t a0 = wasm_v128_load(r0 + 2u * x);
      const v128_t a1 = wasm_v128_load(r0 + 2u * x + 8u);
      const v128_t b0 = wasm_v128_load(r1 + 2u * x);
      const v128_t b1 = wasm_v128_load(r1 + 2u * x + 8u);
      // Reduce vertically before deinterleaving. Round only after all four taps.
      const v128_t lo = wasm_i16x8_add(a0, b0);
      const v128_t hi = wasm_i16x8_add(a1, b1);
      const v128_t even = wasm_i16x8_shuffle(lo, hi, 0, 2, 4, 6, 8, 10, 12, 14);
      const v128_t odd = wasm_i16x8_shuffle(lo, hi, 1, 3, 5, 7, 9, 11, 13, 15);
      const v128_t sum = wasm_i16x8_add(wasm_i16x8_add(even, odd), v_two);
      wasm_v128_store(d + x, wasm_u16x8_shr(sum, 2));
    }
    for (; x < dst_w; ++x) {
      const uint32_t s = static_cast<uint32_t>(r0[2u * x]) + static_cast<uint32_t>(r0[2u * x + 1u]) +
                         static_cast<uint32_t>(r1[2u * x]) + static_cast<uint32_t>(r1[2u * x + 1u]) + 2u;
      d[x] = static_cast<uint16_t>(s >> 2u);
    }
  }
}

[[gnu::always_inline]] static uint32_t resample_tile56_q12_wasm(
    const uint16_t *lin_q12, uint32_t w, uint32_t h, const int32_t uv_corners_q8[8],
    int32_t mid_q12, int32_t inv_amp_q10, int32_t glare_q12,
    const uint8_t cell_cx[56], const uint8_t cell_cy[56],
    int8_t out_q4_q5[224], int16_t *out_dpw4096) noexcept {
  if (out_dpw4096 != nullptr) {
    return resample_simd<true>(
        lin_q12, w, h, uv_corners_q8, mid_q12, inv_amp_q10, glare_q12,
        cell_cx, cell_cy, out_q4_q5, out_dpw4096);
  }

  const int32_t u00 = uv_corners_q8[0], v00 = uv_corners_q8[1];
  const int32_t u10 = uv_corners_q8[2], v10 = uv_corners_q8[3];
  const int32_t u01 = uv_corners_q8[4], v01 = uv_corners_q8[5];
  const int32_t u11 = uv_corners_q8[6], v11 = uv_corners_q8[7];
  const v128_t v_zero  = wasm_i32x4_splat(0);
  const v128_t v_max_u = wasm_i32x4_splat(static_cast<int32_t>((w - 1u) * 256u - 1u));
  const v128_t v_max_v = wasm_i32x4_splat(static_cast<int32_t>((h - 1u) * 256u - 1u));
  const v128_t v_32    = wasm_i32x4_splat(32);
  const v128_t v_64    = wasm_i32x4_splat(64);
  const v128_t v_255   = wasm_i32x4_splat(255);
  const v128_t v_256   = wasm_i32x4_splat(256);
  const v128_t v_32768 = wasm_i32x4_splat(32768);
  const v128_t v_65536 = wasm_i32x4_splat(65536);
  const v128_t v_70    = wasm_i32x4_splat(70);
  const v128_t v_mid   = wasm_i32x4_splat(mid_q12);
  const v128_t v_inv   = wasm_i32x4_splat(inv_amp_q10);
  const v128_t v_glare = wasm_i32x4_splat(glare_q12);

  alignas(16) int32_t tu16[16], bu16[16], tv16[16], bv16[16];
  for (int qx = 0; qx < 16; ++qx) {
    const int32_t lx = 4 * qx + 2;
    const int32_t wx0 = 64 - lx;
    tu16[qx] = (wx0 * u00 + lx * u10 + 32) >> 6;
    bu16[qx] = (wx0 * u01 + lx * u11 + 32) >> 6;
    tv16[qx] = (wx0 * v00 + lx * v10 + 32) >> 6;
    bv16[qx] = (wx0 * v01 + lx * v11 + 32) >> 6;
  }

  v128_t sat_acc = v_zero;
  for (uint32_t c = 0u; c < 56u; ++c) {
    const uint32_t qx0 = static_cast<uint32_t>(cell_cx[c]) * 2u;
    const uint32_t cy  = static_cast<uint32_t>(cell_cy[c]);
    const int32_t ly0 = static_cast<int32_t>(cy * 8u + 2u);
    const int32_t ly1 = ly0 + 4;
    const v128_t v_ly  = wasm_i32x4_make(ly0, ly0, ly1, ly1);
    const v128_t v_wy0 = wasm_i32x4_sub(v_64, v_ly);

    const v128_t p_tu = wasm_v128_load64_splat(tu16 + qx0);
    const v128_t p_bu = wasm_v128_load64_splat(bu16 + qx0);
    const v128_t p_tv = wasm_v128_load64_splat(tv16 + qx0);
    const v128_t p_bv = wasm_v128_load64_splat(bv16 + qx0);

    v128_t cu = wasm_i32x4_shr(
        wasm_i32x4_add(wasm_i32x4_add(wasm_i32x4_mul(v_wy0, p_tu), wasm_i32x4_mul(v_ly, p_bu)), v_32), 6);
    v128_t cv = wasm_i32x4_shr(
        wasm_i32x4_add(wasm_i32x4_add(wasm_i32x4_mul(v_wy0, p_tv), wasm_i32x4_mul(v_ly, p_bv)), v_32), 6);
    cu = wasm_i32x4_min(wasm_i32x4_max(cu, v_zero), v_max_u);
    cv = wasm_i32x4_min(wasm_i32x4_max(cv, v_zero), v_max_v);

    const v128_t vx0 = wasm_u32x4_shr(cu, 8);
    const v128_t vy0 = wasm_u32x4_shr(cv, 8);
    const v128_t vfx = wasm_v128_and(cu, v_255);
    const v128_t vfy = wasm_v128_and(cv, v_255);

    // Camera axes are bounded by 8192. All four row offsets fit in i32.
    const v128_t offset = wasm_i32x4_add(wasm_i32x4_mul(vy0, wasm_i32x4_splat(w)), vx0);
    const size_t off0 = wasm_u32x4_extract_lane(offset, 0);
    const size_t off1 = wasm_u32x4_extract_lane(offset, 1);
    const size_t off2 = wasm_u32x4_extract_lane(offset, 2);
    const size_t off3 = wasm_u32x4_extract_lane(offset, 3);

    v128_t vr0 = wasm_v128_load32_zero(lin_q12 + off0);
    vr0 = wasm_v128_load32_lane(lin_q12 + off1, vr0, 1);
    vr0 = wasm_v128_load32_lane(lin_q12 + off2, vr0, 2);
    vr0 = wasm_v128_load32_lane(lin_q12 + off3, vr0, 3);

    v128_t vr1 = wasm_v128_load32_zero(lin_q12 + off0 + w);
    vr1 = wasm_v128_load32_lane(lin_q12 + off1 + w, vr1, 1);
    vr1 = wasm_v128_load32_lane(lin_q12 + off2 + w, vr1, 2);
    vr1 = wasm_v128_load32_lane(lin_q12 + off3 + w, vr1, 3);

    const v128_t vwx = wasm_v128_or(wasm_i32x4_shl(vfx, 16), wasm_i32x4_sub(v_256, vfx));
    const v128_t vv0 = wasm_i32x4_dot_i16x8(vr0, vwx);
    const v128_t vv1 = wasm_i32x4_dot_i16x8(vr1, vwx);
    const v128_t raw_q12 = wasm_i32x4_shr(
        wasm_i32x4_add(
            wasm_i32x4_add(wasm_i32x4_mul(wasm_i32x4_sub(v_256, vfy), vv0), wasm_i32x4_mul(vfy, vv1)),
            v_32768),
        16);

    const v128_t is_sat = wasm_i32x4_ge(raw_q12, v_glare);
    sat_acc = wasm_i32x4_sub(sat_acc, is_sat);

    const v128_t diff = wasm_i32x4_sub(raw_q12, v_mid);
    const v128_t prod = wasm_i32x4_mul(diff, v_inv);
    const v128_t sgn = wasm_i32x4_shr(prod, 31);
    const v128_t abs_p = wasm_i32x4_abs(prod);
    const v128_t abs_q5 = wasm_i32x4_min(wasm_i32x4_shr(wasm_i32x4_add(abs_p, v_65536), 17), v_70);
    const v128_t q5_raw = wasm_i32x4_sub(wasm_v128_xor(abs_q5, sgn), sgn);
    const v128_t q5 = wasm_v128_andnot(q5_raw, is_sat);

    const v128_t q16 = wasm_i16x8_narrow_i32x4(q5, q5);
    const v128_t q8  = wasm_i8x16_narrow_i16x8(q16, q16);
    wasm_v128_store32_lane(out_q4_q5 + c * 4u, q8, 0);
  }

  const uint32_t sat_quads =
      wasm_u32x4_extract_lane(sat_acc, 0) + wasm_u32x4_extract_lane(sat_acc, 1) +
      wasm_u32x4_extract_lane(sat_acc, 2) + wasm_u32x4_extract_lane(sat_acc, 3);
  return sat_quads * 4u;
}

static void linearize_rgba_q12_wasm(
    const uint8_t *src, ptrdiff_t src_stride, uint16_t *dst,
    uint32_t width, uint32_t height, const uint16_t lut[256]) noexcept {
  const v128_t mask_rg_gb = wasm_i32x4_splat(0x0000FFFF);
  for (uint32_t y = 0u; y < height; ++y) {
    const uint8_t *s = src + static_cast<ptrdiff_t>(y) * src_stride;
    uint16_t *d = dst + static_cast<size_t>(y) * width;
    uint32_t x = 0u;
    for (; x + 16u <= width; x += 16u) {
      const uint8_t *p = s + static_cast<size_t>(x) * 4u;
      const v128_t v0 = wasm_v128_load(p);
      const v128_t v1 = wasm_v128_load(p + 16);
      const v128_t v2 = wasm_v128_load(p + 32);
      const v128_t v3 = wasm_v128_load(p + 48);
      const v128_t first = wasm_v128_load32_splat(p);
      const v128_t udiff = wasm_v128_or(
          wasm_v128_or(wasm_v128_xor(v0, first), wasm_v128_xor(v1, first)),
          wasm_v128_or(wasm_v128_xor(v2, first), wasm_v128_xor(v3, first)));
      if (!wasm_v128_any_true(udiff)) {
        const uint16_t luma = static_cast<uint16_t>(
            (static_cast<uint32_t>(lut[p[0]]) + 2u * static_cast<uint32_t>(lut[p[1]]) +
             static_cast<uint32_t>(lut[p[2]]) + 2u) >> 2u);
        const v128_t fill = wasm_i16x8_splat(static_cast<int16_t>(luma));
        wasm_v128_store(d + x, fill);
        wasm_v128_store(d + x + 8u, fill);
        continue;
      }
      const v128_t d0 = wasm_v128_xor(v0, wasm_u32x4_shr(v0, 8));
      const v128_t d1 = wasm_v128_xor(v1, wasm_u32x4_shr(v1, 8));
      const v128_t d2 = wasm_v128_xor(v2, wasm_u32x4_shr(v2, 8));
      const v128_t d3 = wasm_v128_xor(v3, wasm_u32x4_shr(v3, 8));
      const v128_t adiff = wasm_v128_and(wasm_v128_or(wasm_v128_or(d0, d1), wasm_v128_or(d2, d3)), mask_rg_gb);
      if (!wasm_v128_any_true(adiff)) {
        for (uint32_t j = 0u; j < 16u; j += 2u) {
          const uint32_t pair = static_cast<uint32_t>(lut[p[4u * j]]) |
                                (static_cast<uint32_t>(lut[p[4u * j + 4u]]) << 16u);
          std::memcpy(d + x + j, &pair, 4);
        }
        continue;
      }
      for (uint32_t j = 0u; j < 16u; j += 4u) {
        const uint8_t *q = p + j * 4u;
        d[x + j + 0u] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[0]])  + 2u * static_cast<uint32_t>(lut[q[1]])  + static_cast<uint32_t>(lut[q[2]])  + 2u) >> 2u);
        d[x + j + 1u] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[4]])  + 2u * static_cast<uint32_t>(lut[q[5]])  + static_cast<uint32_t>(lut[q[6]])  + 2u) >> 2u);
        d[x + j + 2u] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[8]])  + 2u * static_cast<uint32_t>(lut[q[9]])  + static_cast<uint32_t>(lut[q[10]]) + 2u) >> 2u);
        d[x + j + 3u] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[12]]) + 2u * static_cast<uint32_t>(lut[q[13]]) + static_cast<uint32_t>(lut[q[14]]) + 2u) >> 2u);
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

static void fine_tap_batch_2x2_q12_wasm(
    const uint16_t *lin_q12, uint32_t w, uint32_t h,
    const float a4[4], const float b4[4], float delta, float out_v4[4]) noexcept {
  fine_tap_batch_2x2_q12_common(lin_q12, w, h, a4, b4, delta, out_v4);
}

static const KernelTable kWasmTable = {
    AIRGAP_BACKEND_WASM_SIMD128,
    &dpw_tree64_wasm,
    &dpw_tree64_batch_wasm,
    &pyr_down2x_q12_wasm,
    &resample_tile56_q12_wasm,
    &linearize_rgba_q12_wasm,
    &fine_tap_batch_2x2_q12_wasm,
};

} // namespace

const KernelTable &table_wasm_simd128() noexcept {
  return kWasmTable;
}

} // namespace airgap::kernels
#endif
