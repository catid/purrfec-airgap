/*
 * purrfec-airgap (AIRGAP_1.0) — Internal Per-ISA DSP Kernel Dispatch Table & Shared Haar/Resample Helpers
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_KERNELS_HPP
#define PURRFEC_AIRGAP_KERNELS_HPP

#include "airgap/airgap.h"
#include <cstddef>
#include <cstdint>

namespace airgap::kernels {

using DpwTree64Fn = void (*)(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept;
using DpwTree64BatchFn = void (*)(const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept;
using PyrDown2xQ12Fn = void (*)(
    const uint16_t *src, uint32_t src_w, uint16_t *dst, uint32_t dst_w, uint32_t dst_h) noexcept;
using ResampleTile56Q12Fn = uint32_t (*)(
    const uint16_t *lin_q12, uint32_t w, uint32_t h, const int32_t uv_corners_q8[8],
    int32_t mid_q12, int32_t inv_amp_q10, int32_t glare_q12,
    const uint8_t cell_cx[56], const uint8_t cell_cy[56],
    int8_t out_q4_q5[224], int16_t *out_dpw4096) noexcept;

struct KernelTable {
  airgap_backend_t backend;
  DpwTree64Fn dpw_tree64_q12;
  DpwTree64BatchFn dpw_tree64_batch_q12;
  PyrDown2xQ12Fn pyr_downsample_2x_q12;
  ResampleTile56Q12Fn resample_tile56_q12;
};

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

[[maybe_unused]] static inline void dpw_reduce_small_tail(const int16_t *l3_8x8, int16_t *out_modes) noexcept {
  int16_t l4[16];
  int16_t l5[4];
  int16_t root[1];
  dpw_reduce_small_step(l3_8x8, l4,   out_modes + 4032u, 8u);
  dpw_reduce_small_step(l4,     l5,   out_modes + 4080u, 4u);
  dpw_reduce_small_step(l5,     root, out_modes + 4092u, 2u);
  out_modes[4095u] = root[0];
}

[[maybe_unused]] static inline uint32_t resample_tile56_q12_common(
    const uint16_t *lin_q12, uint32_t w, uint32_t h, const int32_t uv_corners_q8[8],
    int32_t mid_q12, int32_t inv_amp_q10, int32_t glare_q12,
    const uint8_t cell_cx[56], const uint8_t cell_cy[56],
    int8_t out_q4_q5[224], int16_t *out_dpw4096) noexcept {
  const int32_t u00 = uv_corners_q8[0], v00 = uv_corners_q8[1];
  const int32_t u10 = uv_corners_q8[2], v10 = uv_corners_q8[3];
  const int32_t u01 = uv_corners_q8[4], v01 = uv_corners_q8[5];
  const int32_t u11 = uv_corners_q8[6], v11 = uv_corners_q8[7];
  const int32_t max_u = static_cast<int32_t>((w - 1u) * 256u - 1u);
  const int32_t max_v = static_cast<int32_t>((h - 1u) * 256u - 1u);

  if (out_dpw4096 == nullptr) {
    int32_t tu16[16], bu16[16], tv16[16], bv16[16];
    for (int qx = 0; qx < 16; ++qx) {
      const int32_t lx = 4 * qx + 2;
      const int32_t wx0 = 64 - lx;
      tu16[qx] = (wx0 * u00 + lx * u10 + 32) >> 6;
      bu16[qx] = (wx0 * u01 + lx * u11 + 32) >> 6;
      tv16[qx] = (wx0 * v00 + lx * v10 + 32) >> 6;
      bv16[qx] = (wx0 * v01 + lx * v11 + 32) >> 6;
    }

    uint32_t sat_quads = 0u;
    for (uint32_t c = 0u; c < 56u; ++c) {
      const uint32_t cx_cell = cell_cx[c];
      const uint32_t cy_cell = cell_cy[c];
      for (uint32_t qv = 0u; qv < 2u; ++qv) {
        const int32_t ly = static_cast<int32_t>(4u * (cy_cell * 2u + qv) + 2u);
        const int32_t wy0 = 64 - ly;
        for (uint32_t qu = 0u; qu < 2u; ++qu) {
          const uint32_t qx = cx_cell * 2u + qu;
          int32_t cu = (wy0 * tu16[qx] + ly * bu16[qx] + 32) >> 6;
          int32_t cv = (wy0 * tv16[qx] + ly * bv16[qx] + 32) >> 6;
          if (cu < 0) cu = 0; else if (cu > max_u) cu = max_u;
          if (cv < 0) cv = 0; else if (cv > max_v) cv = max_v;

          const uint32_t x0 = static_cast<uint32_t>(cu >> 8);
          const uint32_t y0 = static_cast<uint32_t>(cv >> 8);
          const int32_t fx = cu & 255;
          const int32_t fy = cv & 255;
          const uint16_t *r0 = lin_q12 + static_cast<size_t>(y0) * w + x0;
          const uint16_t *r1 = r0 + w;
          const int32_t row0 = (256 - fx) * static_cast<int32_t>(r0[0]) + fx * static_cast<int32_t>(r0[1]);
          const int32_t row1 = (256 - fx) * static_cast<int32_t>(r1[0]) + fx * static_cast<int32_t>(r1[1]);
          const int32_t raw_q12 = ((256 - fy) * row0 + fy * row1 + 32768) >> 16;

          const uint32_t q_i = qv * 2u + qu;
          if (raw_q12 >= glare_q12) {
            ++sat_quads;
            out_q4_q5[c * 4u + q_i] = 0;
          } else {
            const int32_t diff = raw_q12 - mid_q12;
            const int32_t prod = diff * inv_amp_q10;
            const int32_t sgn = prod >> 31;
            const int32_t abs_p = (prod ^ sgn) - sgn;
            int32_t abs_q5 = (abs_p + 65536) >> 17;
            if (abs_q5 > 70) abs_q5 = 70;
            out_q4_q5[c * 4u + q_i] = static_cast<int8_t>((abs_q5 ^ sgn) - sgn);
          }
        }
      }
    }
    return sat_quads * 4u;
  }

  int32_t tu[32], bu[32], tv[32], bv[32];
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
  // Keep the vectorized interpolation loop rolled. Expanding all four
  // coordinate tables at once spills a NEON register on GCC 13.
#pragma GCC unroll 1
#endif
  for (int k = 0; k < 32; ++k) {
    const int32_t lx = 2 * k + 1;
    const int32_t wx0 = 64 - lx;
    tu[k] = (wx0 * u00 + lx * u10 + 32) >> 6;
    bu[k] = (wx0 * u01 + lx * u11 + 32) >> 6;
    tv[k] = (wx0 * v00 + lx * v10 + 32) >> 6;
    bv[k] = (wx0 * v01 + lx * v11 + 32) >> 6;
  }

  uint32_t sat_cnt = 0u;
  for (uint32_t c = 0u; c < 56u; ++c) {
    const uint32_t cx_cell = cell_cx[c];
    const uint32_t cy_cell = cell_cy[c];
    for (uint32_t qv = 0u; qv < 2u; ++qv) {
      const uint32_t ky_base = cy_cell * 4u + qv * 2u;
      for (uint32_t qu = 0u; qu < 2u; ++qu) {
        const uint32_t kx_base = cx_cell * 4u + qu * 2u;
        int32_t m_q10[4];
        bool q_sat = false;

        for (uint32_t mv = 0u; mv < 2u; ++mv) {
          const int32_t ly = static_cast<int32_t>(2u * (ky_base + mv) + 1u);
          const int32_t wy0 = 64 - ly;
          for (uint32_t mu = 0u; mu < 2u; ++mu) {
            const uint32_t kx = kx_base + mu;
            int32_t cu = (wy0 * tu[kx] + ly * bu[kx] + 32) >> 6;
            int32_t cv = (wy0 * tv[kx] + ly * bv[kx] + 32) >> 6;
            if (cu < 0) cu = 0; else if (cu > max_u) cu = max_u;
            if (cv < 0) cv = 0; else if (cv > max_v) cv = max_v;

            const uint32_t x0 = static_cast<uint32_t>(cu >> 8);
            const uint32_t y0 = static_cast<uint32_t>(cv >> 8);
            const int32_t fx = cu & 255;
            const int32_t fy = cv & 255;
            const uint16_t *r0 = lin_q12 + static_cast<size_t>(y0) * w + x0;
            const uint16_t *r1 = r0 + w;
            const int32_t row0 = (256 - fx) * static_cast<int32_t>(r0[0]) + fx * static_cast<int32_t>(r0[1]);
            const int32_t row1 = (256 - fx) * static_cast<int32_t>(r1[0]) + fx * static_cast<int32_t>(r1[1]);
            const int32_t raw_q12 = ((256 - fy) * row0 + fy * row1 + 32768) >> 16;

            if (raw_q12 >= glare_q12) { ++sat_cnt; q_sat = true; }
            const int32_t diff = raw_q12 - mid_q12;
            const int32_t prod = diff * inv_amp_q10;
            const int32_t sgn = prod >> 31;
            const int32_t abs_p = (prod ^ sgn) - sgn;
            int32_t abs_mq = (abs_p + 2048) >> 12;
            if (abs_mq > 2253) abs_mq = 2253;
            m_q10[mv * 2u + mu] = (abs_mq ^ sgn) - sgn;
          }
        }

        const uint32_t q_i = qv * 2u + qu;
        if (q_sat) {
          out_q4_q5[c * 4u + q_i] = 0;
        } else {
          const int32_t sum4 = m_q10[0] + m_q10[1] + m_q10[2] + m_q10[3];
          int32_t q5 = (sum4 >= 0) ? ((sum4 + 64) >> 7) : -((-sum4 + 64) >> 7);
          if (q5 > 127) q5 = 127;
          if (q5 < -127) q5 = -127;
          out_q4_q5[c * 4u + q_i] = static_cast<int8_t>(q5);

          const uint32_t px0 = cx_cell * 8u + qu * 4u;
          const uint32_t py0 = cy_cell * 8u + qv * 4u;
          for (uint32_t mv = 0u; mv < 2u; ++mv) {
            for (uint32_t mu = 0u; mu < 2u; ++mu) {
              const int32_t m10 = m_q10[mv * 2u + mu];
              int32_t mq8 = (m10 >= 0) ? ((m10 + 2) >> 2) : -((-m10 + 2) >> 2);
              if (mq8 > 1000) mq8 = 1000;
              if (mq8 < -1000) mq8 = -1000;
              const int16_t v16 = static_cast<int16_t>(mq8);
              const uint32_t rx0 = px0 + mu * 2u;
              const uint32_t ry0 = py0 + mv * 2u;
              out_dpw4096[(ry0 + 0u) * 64u + rx0 + 0u] = v16;
              out_dpw4096[(ry0 + 0u) * 64u + rx0 + 1u] = v16;
              out_dpw4096[(ry0 + 1u) * 64u + rx0 + 0u] = v16;
              out_dpw4096[(ry0 + 1u) * 64u + rx0 + 1u] = v16;
            }
          }
        }
      }
    }
  }
  return sat_cnt;
}

const KernelTable &table_scalar() noexcept;
#if defined(AIRGAP_HAS_AVX2)
const KernelTable &table_avx2() noexcept;
#endif
#if defined(AIRGAP_HAS_AVX512BW)
const KernelTable &table_avx512bw() noexcept;
#endif
#if defined(AIRGAP_HAS_NEON)
const KernelTable &table_neon() noexcept;
#endif
#if defined(AIRGAP_HAS_WASM_SIMD128)
const KernelTable &table_wasm_simd128() noexcept;
#endif

uint32_t detect_available_backends() noexcept;
airgap_backend_t resolve_backend(int requested) noexcept;
const KernelTable *get_kernel_table(int requested) noexcept;

} // namespace airgap::kernels

#endif /* PURRFEC_AIRGAP_KERNELS_HPP */
