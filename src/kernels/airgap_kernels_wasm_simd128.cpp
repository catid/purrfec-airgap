/*
 * purrfec-airgap (AIRGAP_1.0) — Freestanding W3C WASM SIMD128 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"
#include "airgap_dpw_common.hpp"

#if defined(AIRGAP_HAS_WASM_SIMD128)
#include <wasm_simd128.h>

namespace airgap::kernels {
namespace {

[[maybe_unused]] static inline v128_t load_q9_wasm(const int16_t *p) noexcept {
  v128_t v = wasm_v128_load(p);
  v = wasm_i16x8_min(v, wasm_i16x8_splat(4088));
  v = wasm_i16x8_max(v, wasm_i16x8_splat(-4088));
  return wasm_i16x8_shr(v, 3);
}

[[maybe_unused]] static inline void transpose8x8_wasm(
    v128_t &r0, v128_t &r1, v128_t &r2, v128_t &r3,
    v128_t &r4, v128_t &r5, v128_t &r6, v128_t &r7) noexcept {
  const v128_t t0 = wasm_i16x8_shuffle(r0, r1, 0, 8, 1, 9, 2, 10, 3, 11);
  const v128_t t1 = wasm_i16x8_shuffle(r0, r1, 4, 12, 5, 13, 6, 14, 7, 15);
  const v128_t t2 = wasm_i16x8_shuffle(r2, r3, 0, 8, 1, 9, 2, 10, 3, 11);
  const v128_t t3 = wasm_i16x8_shuffle(r2, r3, 4, 12, 5, 13, 6, 14, 7, 15);
  const v128_t t4 = wasm_i16x8_shuffle(r4, r5, 0, 8, 1, 9, 2, 10, 3, 11);
  const v128_t t5 = wasm_i16x8_shuffle(r4, r5, 4, 12, 5, 13, 6, 14, 7, 15);
  const v128_t t6 = wasm_i16x8_shuffle(r6, r7, 0, 8, 1, 9, 2, 10, 3, 11);
  const v128_t t7 = wasm_i16x8_shuffle(r6, r7, 4, 12, 5, 13, 6, 14, 7, 15);

  const v128_t s0 = wasm_i32x4_shuffle(t0, t2, 0, 4, 1, 5);
  const v128_t s1 = wasm_i32x4_shuffle(t0, t2, 2, 6, 3, 7);
  const v128_t s2 = wasm_i32x4_shuffle(t1, t3, 0, 4, 1, 5);
  const v128_t s3 = wasm_i32x4_shuffle(t1, t3, 2, 6, 3, 7);
  const v128_t s4 = wasm_i32x4_shuffle(t4, t6, 0, 4, 1, 5);
  const v128_t s5 = wasm_i32x4_shuffle(t4, t6, 2, 6, 3, 7);
  const v128_t s6 = wasm_i32x4_shuffle(t5, t7, 0, 4, 1, 5);
  const v128_t s7 = wasm_i32x4_shuffle(t5, t7, 2, 6, 3, 7);

  r0 = wasm_i64x2_shuffle(s0, s4, 0, 2);
  r1 = wasm_i64x2_shuffle(s0, s4, 1, 3);
  r2 = wasm_i64x2_shuffle(s1, s5, 0, 2);
  r3 = wasm_i64x2_shuffle(s1, s5, 1, 3);
  r4 = wasm_i64x2_shuffle(s2, s6, 0, 2);
  r5 = wasm_i64x2_shuffle(s2, s6, 1, 3);
  r6 = wasm_i64x2_shuffle(s3, s7, 0, 2);
  r7 = wasm_i64x2_shuffle(s3, s7, 1, 3);
}

[[maybe_unused]] static inline void butterfly8_wasm(
    v128_t &r0, v128_t &r1, v128_t &r2, v128_t &r3,
    v128_t &r4, v128_t &r5, v128_t &r6, v128_t &r7) noexcept {
  const v128_t a0 = wasm_i16x8_add(r0, r1), a1 = wasm_i16x8_sub(r0, r1);
  const v128_t a2 = wasm_i16x8_add(r2, r3), a3 = wasm_i16x8_sub(r2, r3);
  const v128_t a4 = wasm_i16x8_add(r4, r5), a5 = wasm_i16x8_sub(r4, r5);
  const v128_t a6 = wasm_i16x8_add(r6, r7), a7 = wasm_i16x8_sub(r6, r7);

  const v128_t b0 = wasm_i16x8_add(a0, a2), b1 = wasm_i16x8_add(a1, a3);
  const v128_t b2 = wasm_i16x8_sub(a0, a2), b3 = wasm_i16x8_sub(a1, a3);
  const v128_t b4 = wasm_i16x8_add(a4, a6), b5 = wasm_i16x8_add(a5, a7);
  const v128_t b6 = wasm_i16x8_sub(a4, a6), b7 = wasm_i16x8_sub(a5, a7);

  r0 = wasm_i16x8_add(b0, b4); r1 = wasm_i16x8_add(b1, b5);
  r2 = wasm_i16x8_add(b2, b6); r3 = wasm_i16x8_add(b3, b7);
  r4 = wasm_i16x8_sub(b0, b4); r5 = wasm_i16x8_sub(b1, b5);
  r6 = wasm_i16x8_sub(b2, b6); r7 = wasm_i16x8_sub(b3, b7);
}

static void fwht8x8_wasm(const int16_t in_q12[64], int16_t out_walsh[64]) noexcept {
  v128_t r0 = load_q9_wasm(in_q12 + 0 * 8);
  v128_t r1 = load_q9_wasm(in_q12 + 1 * 8);
  v128_t r2 = load_q9_wasm(in_q12 + 2 * 8);
  v128_t r3 = load_q9_wasm(in_q12 + 3 * 8);
  v128_t r4 = load_q9_wasm(in_q12 + 4 * 8);
  v128_t r5 = load_q9_wasm(in_q12 + 5 * 8);
  v128_t r6 = load_q9_wasm(in_q12 + 6 * 8);
  v128_t r7 = load_q9_wasm(in_q12 + 7 * 8);

  butterfly8_wasm(r0, r1, r2, r3, r4, r5, r6, r7);
  transpose8x8_wasm(r0, r1, r2, r3, r4, r5, r6, r7);
  butterfly8_wasm(r0, r1, r2, r3, r4, r5, r6, r7);
  transpose8x8_wasm(r0, r1, r2, r3, r4, r5, r6, r7);

  wasm_v128_store(out_walsh + 0 * 8, r0);
  wasm_v128_store(out_walsh + 1 * 8, r1);
  wasm_v128_store(out_walsh + 2 * 8, r2);
  wasm_v128_store(out_walsh + 3 * 8, r3);
  wasm_v128_store(out_walsh + 4 * 8, r4);
  wasm_v128_store(out_walsh + 5 * 8, r5);
  wasm_v128_store(out_walsh + 6 * 8, r6);
  wasm_v128_store(out_walsh + 7 * 8, r7);
}

static void fwht8x8_batch_wasm(const int16_t *in_q12, int16_t *out_walsh, size_t cell_count) noexcept {
  for (size_t c = 0; c < cell_count; ++c) {
    fwht8x8_wasm(in_q12 + c * 64, out_walsh + c * 64);
  }
}

static void mrc_accum_wasm(
    int16_t *accum, const int16_t *obs, const uint8_t *glare_erasure_mask, size_t count) noexcept {
  const v128_t floor_sym = wasm_i16x8_splat(-32767);
  size_t i = 0;
  if (glare_erasure_mask == nullptr) {
    for (; i + 8 <= count; i += 8) {
      const v128_t acc = wasm_v128_load(accum + i);
      const v128_t ob = wasm_v128_load(obs + i);
      wasm_v128_store(accum + i, wasm_i16x8_max(wasm_i16x8_add_sat(acc, ob), floor_sym));
    }
  } else {
    const v128_t bmask = wasm_u16x8_make(0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u);
    const v128_t zero = wasm_i16x8_splat(0);
    for (; i + 8 <= count; i += 8) {
      const v128_t mb = wasm_u16x8_splat(static_cast<uint16_t>(glare_erasure_mask[i >> 3]));
      const v128_t keep = wasm_i16x8_eq(wasm_v128_and(mb, bmask), zero);
      const v128_t acc = wasm_v128_load(accum + i);
      const v128_t ob = wasm_v128_and(wasm_v128_load(obs + i), keep);
      wasm_v128_store(accum + i, wasm_i16x8_max(wasm_i16x8_add_sat(acc, ob), floor_sym));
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

[[maybe_unused]] static inline int16_t hmax8_wasm(v128_t v) noexcept {
  v = wasm_i16x8_max(v, wasm_i16x8_shuffle(v, v, 4, 5, 6, 7, 0, 1, 2, 3));
  v = wasm_i16x8_max(v, wasm_i16x8_shuffle(v, v, 2, 3, 0, 1, 6, 7, 4, 5));
  v = wasm_i16x8_max(v, wasm_i16x8_shuffle(v, v, 1, 0, 3, 2, 5, 4, 7, 6));
  return static_cast<int16_t>(wasm_i16x8_extract_lane(v, 0));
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

[[gnu::always_inline]] static inline void eham16_siso_q5_wasm(
    const int16_t r_q5[16], int16_t ext_out_q5[16], int32_t alpha_q8) noexcept {
  alignas(16) int16_t r_clamped[16];
  uint16_t cands[16];
  int16_t metrics[16];
  int16_t best_m = kEhamNegInfQ5;
  uint16_t best_cw = 0u;
  eham16_build_candidates_q5(r_q5, r_clamped, cands, metrics, best_m, best_cw);

  const v128_t vbits_lo = wasm_i16x8_const(1, 2, 4, 8, 16, 32, 64, 128);
  const v128_t vbits_hi = wasm_i16x8_const(256, 512, 1024, 2048, 4096, 8192, 16384, -32768);
  const v128_t vneg = wasm_i16x8_splat(kEhamNegInfQ5);
  v128_t comp_lo = vneg;
  v128_t comp_hi = vneg;
  const int16_t fallback_mag16 = static_cast<int16_t>((static_cast<int32_t>(best_m) * 56 + 128) >> 8);

  for (int c = 0; c < 16; ++c) {
    const uint16_t diff = static_cast<uint16_t>(cands[c] ^ best_cw);
    if (diff == 0u) continue;
    const v128_t vm = wasm_i16x8_splat(metrics[c]);
    const v128_t vd = wasm_i16x8_splat(static_cast<int16_t>(diff));
    const v128_t m_lo = wasm_i16x8_eq(wasm_v128_and(vd, vbits_lo), vbits_lo);
    const v128_t m_hi = wasm_i16x8_eq(wasm_v128_and(vd, vbits_hi), vbits_hi);
    comp_lo = wasm_i16x8_max(comp_lo, wasm_v128_bitselect(vm, vneg, m_lo));
    comp_hi = wasm_i16x8_max(comp_hi, wasm_v128_bitselect(vm, vneg, m_hi));
  }

  const v128_t vbest  = wasm_i16x8_splat(best_m);
  const v128_t vfall  = wasm_i16x8_splat(fallback_mag16);
  const v128_t vcw    = wasm_i16x8_splat(static_cast<int16_t>(best_cw));
  const v128_t valpha = wasm_i32x4_splat(alpha_q8);
  const v128_t v128   = wasm_i32x4_splat(128);
  const v128_t v1024  = wasm_i16x8_splat(1024);
  const v128_t vm1024 = wasm_i16x8_splat(-1024);

  auto finalize8 = [&](v128_t comp, v128_t vbits, const int16_t *r_ptr) noexcept -> v128_t {
    const v128_t has_c = wasm_i16x8_gt(comp, vneg);
    const v128_t half_d = wasm_u16x8_shr(wasm_i16x8_sub(vbest, comp), 1);
    const v128_t mag = wasm_v128_bitselect(half_d, vfall, has_c);
    const v128_t win_m = wasm_i16x8_eq(wasm_v128_and(vcw, vbits), vbits);
    const v128_t l_app = wasm_i16x8_sub(wasm_v128_xor(mag, win_m), win_m);
    const v128_t diff16 = wasm_i16x8_sub(l_app, wasm_v128_load(r_ptr));
    const v128_t d_lo = wasm_i32x4_shr(wasm_i32x4_add(wasm_i32x4_mul(wasm_i32x4_extend_low_i16x8(diff16), valpha), v128), 8);
    const v128_t d_hi = wasm_i32x4_shr(wasm_i32x4_add(wasm_i32x4_mul(wasm_i32x4_extend_high_i16x8(diff16), valpha), v128), 8);
    const v128_t ext16 = wasm_i16x8_narrow_i32x4(d_lo, d_hi);
    return wasm_i16x8_max(wasm_i16x8_min(ext16, v1024), vm1024);
  };

  wasm_v128_store(ext_out_q5 + 0, finalize8(comp_lo, vbits_lo, r_clamped + 0));
  wasm_v128_store(ext_out_q5 + 8, finalize8(comp_hi, vbits_hi, r_clamped + 8));
}

static bool tpc16_siso_grid256_q5_wasm(
    int16_t llr_q5[256], uint8_t out_msg15[15]) noexcept {
  return tpc16_siso_grid256_q5_common(eham16_siso_q5_wasm, llr_q5, out_msg15);
}

static uint32_t resample_tile56_q12_wasm(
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
    &fwht8x8_wasm,
    &fwht8x8_batch_wasm,
    &mrc_accum_wasm,
    &dpw_tree64_wasm,
    &dpw_tree64_batch_wasm,
    &pyr_down2x_q12_wasm,
    &tpc16_siso_grid256_q5_wasm,
    &resample_tile56_q12_wasm,
};

} // namespace

const KernelTable &table_wasm_simd128() noexcept {
  return kWasmTable;
}

} // namespace airgap::kernels
#endif
