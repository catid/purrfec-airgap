/*
 * purrfec-airgap (AIRGAP_1.0) — Freestanding W3C WASM SIMD128 8x8 FWHT & MRC Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"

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


static void dpw_reduce_small_wasm(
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

static void dpw_tree64_wasm(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept {
  alignas(16) int16_t l1[32 * 32];
  alignas(16) int16_t l2[16 * 16];
  alignas(16) int16_t l3[8 * 8];
  int16_t l4[4 * 4];
  int16_t l5[2 * 2];
  int16_t root[1];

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

  dpw_reduce_small_wasm(l3, l4,   out_modes + 4032u, 8u);
  dpw_reduce_small_wasm(l4, l5,   out_modes + 4080u, 4u);
  dpw_reduce_small_wasm(l5, root, out_modes + 4092u, 2u);
  out_modes[4095] = root[0];
}

static void dpw_tree64_batch_wasm(
    const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept {
  for (size_t t = 0u; t < tile_count; ++t) {
    dpw_tree64_wasm(in_q12 + t * 4096u, out_modes + t * 4096u);
  }
}

static const KernelTable kWasmTable = {
    AIRGAP_BACKEND_WASM_SIMD128,
    &fwht8x8_wasm,
    &fwht8x8_batch_wasm,
    &mrc_accum_wasm,
    &dpw_tree64_wasm,
    &dpw_tree64_batch_wasm,
};

} // namespace

const KernelTable &table_wasm_simd128() noexcept {
  return kWasmTable;
}

} // namespace airgap::kernels
#endif
