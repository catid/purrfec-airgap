/*
 * purrfec-airgap (AIRGAP_1.0) — Strict Baseline ARMv8.0-A NEON 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"
#include "airgap_dpw_common.hpp"

#if defined(AIRGAP_HAS_NEON)
#include <arm_neon.h>

namespace airgap::kernels {
namespace {

[[maybe_unused]] static inline int16x8_t load_q9_neon(const int16_t *p) noexcept {
  int16x8_t v = vld1q_s16(p);
  v = vminq_s16(v, vdupq_n_s16(4088));
  v = vmaxq_s16(v, vdupq_n_s16(-4088));
  return vshrq_n_s16(v, 3);
}

[[maybe_unused]] static inline void transpose8x8_neon(
    int16x8_t &r0, int16x8_t &r1, int16x8_t &r2, int16x8_t &r3,
    int16x8_t &r4, int16x8_t &r5, int16x8_t &r6, int16x8_t &r7) noexcept {
  const int16x8x2_t t01 = vzipq_s16(r0, r1);
  const int16x8x2_t t23 = vzipq_s16(r2, r3);
  const int16x8x2_t t45 = vzipq_s16(r4, r5);
  const int16x8x2_t t67 = vzipq_s16(r6, r7);

  const int32x4x2_t s0 = vzipq_s32(vreinterpretq_s32_s16(t01.val[0]), vreinterpretq_s32_s16(t23.val[0]));
  const int32x4x2_t s1 = vzipq_s32(vreinterpretq_s32_s16(t01.val[1]), vreinterpretq_s32_s16(t23.val[1]));
  const int32x4x2_t s2 = vzipq_s32(vreinterpretq_s32_s16(t45.val[0]), vreinterpretq_s32_s16(t67.val[0]));
  const int32x4x2_t s3 = vzipq_s32(vreinterpretq_s32_s16(t45.val[1]), vreinterpretq_s32_s16(t67.val[1]));

  r0 = vreinterpretq_s16_s32(vcombine_s32(vget_low_s32(s0.val[0]), vget_low_s32(s2.val[0])));
  r1 = vreinterpretq_s16_s32(vcombine_s32(vget_high_s32(s0.val[0]), vget_high_s32(s2.val[0])));
  r2 = vreinterpretq_s16_s32(vcombine_s32(vget_low_s32(s0.val[1]), vget_low_s32(s2.val[1])));
  r3 = vreinterpretq_s16_s32(vcombine_s32(vget_high_s32(s0.val[1]), vget_high_s32(s2.val[1])));
  r4 = vreinterpretq_s16_s32(vcombine_s32(vget_low_s32(s1.val[0]), vget_low_s32(s3.val[0])));
  r5 = vreinterpretq_s16_s32(vcombine_s32(vget_high_s32(s1.val[0]), vget_high_s32(s3.val[0])));
  r6 = vreinterpretq_s16_s32(vcombine_s32(vget_low_s32(s1.val[1]), vget_low_s32(s3.val[1])));
  r7 = vreinterpretq_s16_s32(vcombine_s32(vget_high_s32(s1.val[1]), vget_high_s32(s3.val[1])));
}

[[maybe_unused]] static inline void butterfly8_neon(
    int16x8_t &r0, int16x8_t &r1, int16x8_t &r2, int16x8_t &r3,
    int16x8_t &r4, int16x8_t &r5, int16x8_t &r6, int16x8_t &r7) noexcept {
  const int16x8_t a0 = vaddq_s16(r0, r1), a1 = vsubq_s16(r0, r1);
  const int16x8_t a2 = vaddq_s16(r2, r3), a3 = vsubq_s16(r2, r3);
  const int16x8_t a4 = vaddq_s16(r4, r5), a5 = vsubq_s16(r4, r5);
  const int16x8_t a6 = vaddq_s16(r6, r7), a7 = vsubq_s16(r6, r7);

  const int16x8_t b0 = vaddq_s16(a0, a2), b1 = vaddq_s16(a1, a3);
  const int16x8_t b2 = vsubq_s16(a0, a2), b3 = vsubq_s16(a1, a3);
  const int16x8_t b4 = vaddq_s16(a4, a6), b5 = vaddq_s16(a5, a7);
  const int16x8_t b6 = vsubq_s16(a4, a6), b7 = vsubq_s16(a5, a7);

  r0 = vaddq_s16(b0, b4); r1 = vaddq_s16(b1, b5);
  r2 = vaddq_s16(b2, b6); r3 = vaddq_s16(b3, b7);
  r4 = vsubq_s16(b0, b4); r5 = vsubq_s16(b1, b5);
  r6 = vsubq_s16(b2, b6); r7 = vsubq_s16(b3, b7);
}

static void fwht8x8_neon(const int16_t in_q12[64], int16_t out_walsh[64]) noexcept {
  int16x8_t r0 = load_q9_neon(in_q12 + 0 * 8);
  int16x8_t r1 = load_q9_neon(in_q12 + 1 * 8);
  int16x8_t r2 = load_q9_neon(in_q12 + 2 * 8);
  int16x8_t r3 = load_q9_neon(in_q12 + 3 * 8);
  int16x8_t r4 = load_q9_neon(in_q12 + 4 * 8);
  int16x8_t r5 = load_q9_neon(in_q12 + 5 * 8);
  int16x8_t r6 = load_q9_neon(in_q12 + 6 * 8);
  int16x8_t r7 = load_q9_neon(in_q12 + 7 * 8);

  butterfly8_neon(r0, r1, r2, r3, r4, r5, r6, r7);
  transpose8x8_neon(r0, r1, r2, r3, r4, r5, r6, r7);
  butterfly8_neon(r0, r1, r2, r3, r4, r5, r6, r7);
  transpose8x8_neon(r0, r1, r2, r3, r4, r5, r6, r7);

  vst1q_s16(out_walsh + 0 * 8, r0);
  vst1q_s16(out_walsh + 1 * 8, r1);
  vst1q_s16(out_walsh + 2 * 8, r2);
  vst1q_s16(out_walsh + 3 * 8, r3);
  vst1q_s16(out_walsh + 4 * 8, r4);
  vst1q_s16(out_walsh + 5 * 8, r5);
  vst1q_s16(out_walsh + 6 * 8, r6);
  vst1q_s16(out_walsh + 7 * 8, r7);
}

static void fwht8x8_batch_neon(const int16_t *in_q12, int16_t *out_walsh, size_t cell_count) noexcept {
  for (size_t c = 0; c < cell_count; ++c) {
    fwht8x8_neon(in_q12 + c * 64, out_walsh + c * 64);
  }
}

static void mrc_accum_neon(
    int16_t *accum, const int16_t *obs, const uint8_t *glare_erasure_mask, size_t count) noexcept {
  const int16x8_t floor_sym = vdupq_n_s16(-32767);
  size_t i = 0;
  if (glare_erasure_mask == nullptr) {
    for (; i + 8 <= count; i += 8) {
      const int16x8_t acc = vld1q_s16(accum + i);
      const int16x8_t ob = vld1q_s16(obs + i);
      vst1q_s16(accum + i, vmaxq_s16(vqaddq_s16(acc, ob), floor_sym));
    }
  } else {
    static const uint16_t kBits[8] = {0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u};
    const uint16x8_t bmask = vld1q_u16(kBits);
    for (; i + 8 <= count; i += 8) {
      const uint16x8_t mb = vdupq_n_u16(static_cast<uint16_t>(glare_erasure_mask[i >> 3]));
      const uint16x8_t keep = vceqq_u16(vandq_u16(mb, bmask), vdupq_n_u16(0u));
      const int16x8_t acc = vld1q_s16(accum + i);
      const int16x8_t ob = vreinterpretq_s16_u16(vandq_u16(vreinterpretq_u16_s16(vld1q_s16(obs + i)), keep));
      vst1q_s16(accum + i, vmaxq_s16(vqaddq_s16(acc, ob), floor_sym));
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

static inline int16_t hmax8_neon(int16x8_t v) noexcept {
  int16x4_t m = vmax_s16(vget_low_s16(v), vget_high_s16(v));
  m = vpmax_s16(m, m);
  m = vpmax_s16(m, m);
  return vget_lane_s16(m, 0);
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

static void eham16_siso_q5_neon(
    const int16_t r_q5[16], int16_t ext_out_q5[16], int32_t alpha_q8) noexcept {
  int16_t r_clamped[16];
  uint16_t cands[16];
  int16_t metrics[16];
  int16_t best_m = kEhamNegInfQ5;
  uint16_t best_cw = 0u;
  eham16_build_candidates_q5(r_q5, r_clamped, cands, metrics, best_m, best_cw);

  const uint16x8_t vc0 = vld1q_u16(cands);
  const uint16x8_t vc1 = vld1q_u16(cands + 8);
  const int16x8_t vm0 = vld1q_s16(metrics);
  const int16x8_t vm1 = vld1q_s16(metrics + 8);
  const int16x8_t vneg = vdupq_n_s16(kEhamNegInfQ5);
  const uint16x8_t vzero = vdupq_n_u16(0u);
  const int32_t fallback_mag = (static_cast<int32_t>(best_m) * 56 + 128) >> 8;

  for (int i = 0; i < 16; ++i) {
    const uint16_t b_win = static_cast<uint16_t>((best_cw >> i) & 1u);
    const uint16x8_t bmask = vdupq_n_u16(static_cast<uint16_t>(1u << i));
    const uint16x8_t want = (b_win != 0u) ? vzero : bmask;
    const int16x8_t s0 = vbslq_s16(vceqq_u16(vandq_u16(vc0, bmask), want), vm0, vneg);
    const int16x8_t s1 = vbslq_s16(vceqq_u16(vandq_u16(vc1, bmask), want), vm1, vneg);
    const int16_t comp_m = hmax8_neon(vmaxq_s16(s0, s1));
    ext_out_q5[i] = eham16_finalize_extrinsic_q5(
        best_m, comp_m, b_win, r_clamped[i], fallback_mag, alpha_q8);
  }
}

static bool tpc16_siso_grid256_q5_neon(
    int16_t llr_q5[256], uint8_t out_msg15[15]) noexcept {
  return tpc16_siso_grid256_q5_common(eham16_siso_q5_neon, llr_q5, out_msg15);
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
    &fwht8x8_neon,
    &fwht8x8_batch_neon,
    &mrc_accum_neon,
    &dpw_tree64_neon,
    &dpw_tree64_batch_neon,
    &pyr_down2x_q12_neon,
    &tpc16_siso_grid256_q5_neon,
    &resample_tile56_q12_neon,
};

} // namespace

const KernelTable &table_neon() noexcept {
  return kNeonTable;
}

} // namespace airgap::kernels
#endif
