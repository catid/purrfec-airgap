/*
 * purrfec-airgap (AIRGAP_1.0) — Strict Baseline ARMv8.0-A NEON 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"

#if defined(AIRGAP_HAS_NEON)
#include <arm_neon.h>
#include <bit>
#include <cstring>

namespace airgap::kernels {
namespace {

static void dpw_tree64_neon(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept {
  alignas(16) int16_t l1[32 * 32];
  alignas(16) int16_t l2[16 * 16];
  alignas(16) int16_t l3[8 * 8];

  const int16x8_t hi = vdupq_n_s16(2044);
  const int16x8_t lo = vdupq_n_s16(-2044);

  // l=5: 64x64 -> 32x32 (shift=1, clamp=[-2044, +2044])
  for (size_t my = 0u; my < 32u; ++my) {
    const int16_t *r0 = in_q12 + (2u * my) * 64u;
    const int16_t *r1 = in_q12 + (2u * my + 1u) * 64u;
    for (size_t blk = 0u; blk < 4u; ++blk) {
      const int16x8_t a0 = vmaxq_s16(vminq_s16(vld1q_s16(r0 + blk * 16u), hi), lo);
      const int16x8_t a1 = vmaxq_s16(vminq_s16(vld1q_s16(r0 + blk * 16u + 8u), hi), lo);
      const int16x8_t b0 = vmaxq_s16(vminq_s16(vld1q_s16(r1 + blk * 16u), hi), lo);
      const int16x8_t b1 = vmaxq_s16(vminq_s16(vld1q_s16(r1 + blk * 16u + 8u), hi), lo);
      const int16x8x2_t uz_a = vuzpq_s16(a0, a1);
      const int16x8x2_t uz_b = vuzpq_s16(b0, b1);
      const int16x8_t sx0 = vaddq_s16(uz_a.val[0], uz_a.val[1]);
      const int16x8_t sx1 = vaddq_s16(uz_b.val[0], uz_b.val[1]);
      const size_t off = my * 32u + blk * 8u;
      vst1q_s16(out_modes +    0u + off, vsubq_s16(uz_a.val[0], uz_a.val[1]));
      vst1q_s16(out_modes + 1024u + off, vsubq_s16(uz_b.val[0], uz_b.val[1]));
      vst1q_s16(out_modes + 2048u + off, vsubq_s16(sx0, sx1));
      vst1q_s16(l1 + off, vshrq_n_s16(vaddq_s16(sx0, sx1), 1));
    }
  }

  // l=4: 32x32 -> 16x16 (shift=1)
  for (size_t my = 0u; my < 16u; ++my) {
    const int16_t *r0 = l1 + (2u * my) * 32u;
    const int16_t *r1 = l1 + (2u * my + 1u) * 32u;
    for (size_t blk = 0u; blk < 2u; ++blk) {
      const int16x8x2_t uz_a = vuzpq_s16(vld1q_s16(r0 + blk * 16u), vld1q_s16(r0 + blk * 16u + 8u));
      const int16x8x2_t uz_b = vuzpq_s16(vld1q_s16(r1 + blk * 16u), vld1q_s16(r1 + blk * 16u + 8u));
      const int16x8_t sx0 = vaddq_s16(uz_a.val[0], uz_a.val[1]);
      const int16x8_t sx1 = vaddq_s16(uz_b.val[0], uz_b.val[1]);
      const size_t off = my * 16u + blk * 8u;
      vst1q_s16(out_modes + 3072u + off, vsubq_s16(uz_a.val[0], uz_a.val[1]));
      vst1q_s16(out_modes + 3328u + off, vsubq_s16(uz_b.val[0], uz_b.val[1]));
      vst1q_s16(out_modes + 3584u + off, vsubq_s16(sx0, sx1));
      vst1q_s16(l2 + off, vshrq_n_s16(vaddq_s16(sx0, sx1), 1));
    }
  }

  // l=3: 16x16 -> 8x8 (shift=2)
  for (size_t my = 0u; my < 8u; ++my) {
    const int16_t *r0 = l2 + (2u * my) * 16u;
    const int16_t *r1 = l2 + (2u * my + 1u) * 16u;
    const int16x8x2_t uz_a = vuzpq_s16(vld1q_s16(r0), vld1q_s16(r0 + 8u));
    const int16x8x2_t uz_b = vuzpq_s16(vld1q_s16(r1), vld1q_s16(r1 + 8u));
    const int16x8_t sx0 = vaddq_s16(uz_a.val[0], uz_a.val[1]);
    const int16x8_t sx1 = vaddq_s16(uz_b.val[0], uz_b.val[1]);
    const size_t off = my * 8u;
    vst1q_s16(out_modes + 3840u + off, vsubq_s16(uz_a.val[0], uz_a.val[1]));
    vst1q_s16(out_modes + 3904u + off, vsubq_s16(uz_b.val[0], uz_b.val[1]));
    vst1q_s16(out_modes + 3968u + off, vsubq_s16(sx0, sx1));
    vst1q_s16(l3 + off, vshrq_n_s16(vaddq_s16(sx0, sx1), 2));
  }

  dpw_reduce_small_tail(l3, out_modes);
}

static void dpw_tree64_batch_neon(
    const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept {
  for (size_t t = 0u; t < tile_count; ++t) {
    dpw_tree64_neon(in_q12 + t * 4096u, out_modes + t * 4096u);
  }
}

static void pyr_down2x_q12_neon(
    const uint16_t *src, uint32_t src_w, uint16_t *dst, uint32_t dst_w, uint32_t dst_h) noexcept {
  const uint16x8_t v_two = vdupq_n_u16(2u);
  for (uint32_t y = 0u; y < dst_h; ++y) {
    const uint16_t *r0 = src + static_cast<size_t>(2u * y) * src_w;
    const uint16_t *r1 = r0 + src_w;
    uint16_t *d = dst + static_cast<size_t>(y) * dst_w;
    uint32_t x = 0u;
    for (; x + 8u <= dst_w; x += 8u) {
      const uint16x8x2_t uz0 = vuzpq_u16(vld1q_u16(r0 + 2u * x), vld1q_u16(r0 + 2u * x + 8u));
      const uint16x8x2_t uz1 = vuzpq_u16(vld1q_u16(r1 + 2u * x), vld1q_u16(r1 + 2u * x + 8u));
      const uint16x8_t sum = vaddq_u16(vaddq_u16(uz0.val[0], uz0.val[1]),
                                       vaddq_u16(vaddq_u16(uz1.val[0], uz1.val[1]), v_two));
      vst1q_u16(d + x, vshrq_n_u16(sum, 2));
    }
    for (; x < dst_w; ++x) {
      const uint32_t s = static_cast<uint32_t>(r0[2u * x]) + static_cast<uint32_t>(r0[2u * x + 1u]) +
                         static_cast<uint32_t>(r1[2u * x]) + static_cast<uint32_t>(r1[2u * x + 1u]) + 2u;
      d[x] = static_cast<uint16_t>(s >> 2u);
    }
  }
}

static uint32_t resample_tile56_q12_neon(
    const uint16_t *lin_q12, uint32_t w, uint32_t h, const int32_t uv_corners_q8[8],
    int32_t mid_q12, int32_t inv_amp_q10, int32_t glare_q12,
    const uint8_t cell_cx[56], const uint8_t cell_cy[56],
    int8_t out_q4_q5[224], int16_t *out_dpw4096) noexcept {
  return resample_tile56_q12_common(
      lin_q12, w, h, uv_corners_q8, mid_q12, inv_amp_q10, glare_q12,
      cell_cx, cell_cy, out_q4_q5, out_dpw4096);
}

static void linearize_rgba_q12_neon(
    const uint8_t *src, ptrdiff_t src_stride, uint16_t *dst,
    uint32_t width, uint32_t height, const uint16_t lut[256]) noexcept {
  // Empirical ARMv8.0-A (Neoverse-V2) benchmarks showed 64-bit SWAR beats vld4q_u8 + vmaxvq_u32
  // on both GCC-13 and Clang-18, while still cutting achromatic ingest ~47-50%.
  linearize_rgba_q12_common(src, src_stride, dst, width, height, lut);
}

static inline uint32_t load_u16_pair_u32(const uint16_t *p) noexcept {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}

static void fine_tap_batch_2x2_q12_neon(
    const uint16_t *lin_q12, uint32_t w, uint32_t h,
    const float a4[4], const float b4[4], float delta, float out_v4[4]) noexcept {
#if defined(__aarch64__)
  const float32x4_t v_zero = vdupq_n_f32(0.0f);
  const float32x4_t v_one = vdupq_n_f32(1.0f);
  const float32x4_t v_inv = vdupq_n_f32(1.0f / 4096.0f);
  const float32x4_t v_max_u = vdupq_n_f32(static_cast<float>(w - 1u) - 1e-4f);
  const float32x4_t v_max_v = vdupq_n_f32(static_cast<float>(h - 1u) - 1e-4f);
  const uint32x4_t v_max_x0 = vdupq_n_u32(w - 2u);
  const uint32x4_t v_max_y0 = vdupq_n_u32(h - 2u);
  const float32x4_t du = {-delta, delta, -delta, delta};
  const float32x4_t dv = {-delta, -delta, delta, delta};

  for (unsigned j = 0u; j < 4u; ++j) {
    const float32x4_t u = vminnmq_f32(vmaxnmq_f32(vaddq_f32(vdupq_n_f32(a4[j]), du), v_zero), v_max_u);
    const float32x4_t v = vminnmq_f32(vmaxnmq_f32(vaddq_f32(vdupq_n_f32(b4[j]), dv), v_zero), v_max_v);
    const uint32x4_t x0 = vminq_u32(vcvtq_u32_f32(u), v_max_x0);
    const uint32x4_t y0 = vminq_u32(vcvtq_u32_f32(v), v_max_y0);

    const float32x4_t fx = vsubq_f32(u, vcvtq_f32_u32(x0));
    const float32x4_t fy = vsubq_f32(v, vcvtq_f32_u32(y0));
    const float32x4_t wx = vsubq_f32(v_one, fx);
    const float32x4_t wy = vsubq_f32(v_one, fy);

    const uint32_t sx0 = vgetq_lane_u32(x0, 0);
    const uint32_t sx1 = vgetq_lane_u32(x0, 1);
    const uint32_t sy0 = vgetq_lane_u32(y0, 0);
    const uint32_t sy1 = vgetq_lane_u32(y0, 2);

    const uint16_t *r0a = lin_q12 + static_cast<size_t>(sy0) * w;
    const uint16_t *r0b = r0a + w;
    const uint16_t *r1a = lin_q12 + static_cast<size_t>(sy1) * w;
    const uint16_t *r1b = r1a + w;

    uint32x4_t p0 = vdupq_n_u32(0u);
    uint32x4_t p1 = vdupq_n_u32(0u);
    p0 = vsetq_lane_u32(load_u16_pair_u32(r0a + sx0), p0, 0);
    p0 = vsetq_lane_u32(load_u16_pair_u32(r0a + sx1), p0, 1);
    p0 = vsetq_lane_u32(load_u16_pair_u32(r1a + sx0), p0, 2);
    p0 = vsetq_lane_u32(load_u16_pair_u32(r1a + sx1), p0, 3);

    p1 = vsetq_lane_u32(load_u16_pair_u32(r0b + sx0), p1, 0);
    p1 = vsetq_lane_u32(load_u16_pair_u32(r0b + sx1), p1, 1);
    p1 = vsetq_lane_u32(load_u16_pair_u32(r1b + sx0), p1, 2);
    p1 = vsetq_lane_u32(load_u16_pair_u32(r1b + sx1), p1, 3);

    const uint16x4x2_t uz0 = vuzp_u16(
        vreinterpret_u16_u32(vget_low_u32(p0)),
        vreinterpret_u16_u32(vget_high_u32(p0)));
    const uint16x4x2_t uz1 = vuzp_u16(
        vreinterpret_u16_u32(vget_low_u32(p1)),
        vreinterpret_u16_u32(vget_high_u32(p1)));

    const float32x4_t row0 = vaddq_f32(
        vmulq_f32(wx, vcvtq_f32_u32(vmovl_u16(uz0.val[0]))),
        vmulq_f32(fx, vcvtq_f32_u32(vmovl_u16(uz0.val[1]))));
    const float32x4_t row1 = vaddq_f32(
        vmulq_f32(wx, vcvtq_f32_u32(vmovl_u16(uz1.val[0]))),
        vmulq_f32(fx, vcvtq_f32_u32(vmovl_u16(uz1.val[1]))));
    const float32x4_t norm = vmulq_f32(
        vaddq_f32(vmulq_f32(wy, row0), vmulq_f32(fy, row1)), v_inv);

    out_v4[j] = ((vgetq_lane_f32(norm, 0) + vgetq_lane_f32(norm, 1)) +
                 vgetq_lane_f32(norm, 2)) + vgetq_lane_f32(norm, 3);
  }
#else
  fine_tap_batch_2x2_q12_common(lin_q12, w, h, a4, b4, delta, out_v4);
#endif
}

static const KernelTable kNeonTable = {
    AIRGAP_BACKEND_NEON,
    &dpw_tree64_neon,
    &dpw_tree64_batch_neon,
    &pyr_down2x_q12_neon,
    &resample_tile56_q12_neon,
    &linearize_rgba_q12_neon,
    &fine_tap_batch_2x2_q12_neon,
};

} // namespace

const KernelTable &table_neon() noexcept {
  return kNeonTable;
}

} // namespace airgap::kernels
#endif
