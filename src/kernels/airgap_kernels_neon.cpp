/*
 * purrfec-airgap (AIRGAP_1.0) — Strict Baseline ARMv8.0-A NEON 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"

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


static void dpw_reduce_small_neon(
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

static void dpw_tree64_neon(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept {
  alignas(16) int16_t l1[32 * 32];
  alignas(16) int16_t l2[16 * 16];
  alignas(16) int16_t l3[8 * 8];
  int16_t l4[4 * 4];
  int16_t l5[2 * 2];
  int16_t root[1];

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

  dpw_reduce_small_neon(l3, l4,   out_modes + 4032u, 8u);
  dpw_reduce_small_neon(l4, l5,   out_modes + 4080u, 4u);
  dpw_reduce_small_neon(l5, root, out_modes + 4092u, 2u);
  out_modes[4095] = root[0];
}

static void dpw_tree64_batch_neon(
    const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept {
  for (size_t t = 0u; t < tile_count; ++t) {
    dpw_tree64_neon(in_q12 + t * 4096u, out_modes + t * 4096u);
  }
}

static const KernelTable kNeonTable = {
    AIRGAP_BACKEND_NEON,
    &fwht8x8_neon,
    &fwht8x8_batch_neon,
    &mrc_accum_neon,
    &dpw_tree64_neon,
    &dpw_tree64_batch_neon,
};

} // namespace

const KernelTable &table_neon() noexcept {
  return kNeonTable;
}

} // namespace airgap::kernels
#endif
