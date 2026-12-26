/*
 * purrfec-airgap (AIRGAP_4.0) — Freestanding W3C WASM SIMD128 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"
#include "airgap_dpw_common.hpp"
#include "airgap_v4_polar.hpp"

#if defined(AIRGAP_HAS_WASM_SIMD128)
#include <wasm_simd128.h>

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

[[maybe_unused]] static void pyr_down2x_q12_wasm(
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
      const v128_t r0_ev = wasm_i16x8_shuffle(a0, a1, 0, 2, 4, 6, 8, 10, 12, 14);
      const v128_t r0_od = wasm_i16x8_shuffle(a0, a1, 1, 3, 5, 7, 9, 11, 13, 15);
      const v128_t r1_ev = wasm_i16x8_shuffle(b0, b1, 0, 2, 4, 6, 8, 10, 12, 14);
      const v128_t r1_od = wasm_i16x8_shuffle(b0, b1, 1, 3, 5, 7, 9, 11, 13, 15);
      const v128_t sum = wasm_i16x8_add(wasm_i16x8_add(r0_ev, r0_od),
                                        wasm_i16x8_add(wasm_i16x8_add(r1_ev, r1_od), v_two));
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
    return resample_tile56_q12_common(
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

    const size_t off0 = static_cast<size_t>(wasm_u32x4_extract_lane(vy0, 0)) * w + wasm_u32x4_extract_lane(vx0, 0);
    const size_t off1 = static_cast<size_t>(wasm_u32x4_extract_lane(vy0, 1)) * w + wasm_u32x4_extract_lane(vx0, 1);
    const size_t off2 = static_cast<size_t>(wasm_u32x4_extract_lane(vy0, 2)) * w + wasm_u32x4_extract_lane(vx0, 2);
    const size_t off3 = static_cast<size_t>(wasm_u32x4_extract_lane(vy0, 3)) * w + wasm_u32x4_extract_lane(vx0, 3);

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
    const v128_t abs_p = wasm_i32x4_sub(wasm_v128_xor(prod, sgn), sgn);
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

static const KernelTable kWasmTable = {
    AIRGAP_BACKEND_WASM_SIMD128,
    &dpw_tree64_wasm,
    &dpw_tree64_batch_wasm,
    &pyr_down2x_q12_wasm,
    &resample_tile56_q12_wasm,
    &airgap::v4inner::v4_polar16_decode_impl,
};

} // namespace

const KernelTable &table_wasm_simd128() noexcept {
  return kWasmTable;
}

} // namespace airgap::kernels
#endif
