/*
 * purrfec-airgap (AIRGAP_4.0) — Strict Baseline ARMv8.0-A NEON 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"
#include "airgap_dpw_common.hpp"
#include "airgap_v4_polar.hpp"

#if defined(AIRGAP_HAS_NEON)
#include <arm_neon.h>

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

static const KernelTable kNeonTable = {
    AIRGAP_BACKEND_NEON,
    &dpw_tree64_neon,
    &dpw_tree64_batch_neon,
    &pyr_down2x_q12_neon,
    &resample_tile56_q12_neon,
    &airgap::v4inner::v4_polar16_decode_impl,
};

} // namespace

const KernelTable &table_neon() noexcept {
  return kNeonTable;
}

} // namespace airgap::kernels
#endif
