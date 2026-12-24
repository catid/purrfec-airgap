/*
 * purrfec-airgap (AIRGAP_1.0) — Shared Small-Octave DPW-Tree Tail Reducer (8x8 -> 4x4 -> 2x2 -> DC)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_DPW_COMMON_HPP
#define PURRFEC_AIRGAP_DPW_COMMON_HPP

#include <cstddef>
#include <cstdint>

namespace airgap::kernels {

static inline void dpw_reduce_small_step(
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
      const size_t q = my * M + mx;
      out_x[q]  = static_cast<int16_t>(dx0 + dx1);
      out_xy[q] = static_cast<int16_t>(dx0 - dx1);
      out_y[q]  = static_cast<int16_t>(sx0 - sx1);
      nxt[q]    = static_cast<int16_t>(static_cast<int16_t>(sx0 + sx1) >> 2);
    }
  }
}

static inline void dpw_reduce_small_tail(const int16_t *l3_8x8, int16_t *out_modes) noexcept {
  int16_t l4[16];
  int16_t l5[4];
  int16_t root[1];
  dpw_reduce_small_step(l3_8x8, l4,   out_modes + 4032u, 8u);
  dpw_reduce_small_step(l4,     l5,   out_modes + 4080u, 4u);
  dpw_reduce_small_step(l5,     root, out_modes + 4092u, 2u);
  out_modes[4095u] = root[0];
}

} // namespace airgap::kernels

#endif /* PURRFEC_AIRGAP_DPW_COMMON_HPP */
