/*
 * purrfec-airgap (AIRGAP_1.0) — Internal Per-ISA DSP Kernel Dispatch Table & Shared Haar/Resample Helpers
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_KERNELS_HPP
#define PURRFEC_AIRGAP_KERNELS_HPP

#include "airgap/airgap.h"
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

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
using LinearizeRgbaQ12Fn = void (*)(
    const uint8_t *src, ptrdiff_t src_stride, uint16_t *dst,
    uint32_t width, uint32_t height, const uint16_t lut[256]) noexcept;
using FineTapBatch2x2Fn = void (*)(
    const uint16_t *lin_q12, uint32_t w, uint32_t h,
    const float a4[4], const float b4[4], float delta, float out_v4[4]) noexcept;

struct KernelTable {
  airgap_backend_t backend;
  DpwTree64Fn dpw_tree64_q12;
  DpwTree64BatchFn dpw_tree64_batch_q12;
  PyrDown2xQ12Fn pyr_downsample_2x_q12;
  ResampleTile56Q12Fn resample_tile56_q12;
  LinearizeRgbaQ12Fn linearize_rgba_q12;
  FineTapBatch2x2Fn fine_tap_batch_2x2_q12;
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

// A saturated tap erases the entire quadrant, including all four 2x2
// replicas in the DPW input. Reserved (non-data) cells remain caller-owned.
static inline void store_quadrant(const int32_t m[4], bool saturated, int8_t &q, int16_t *dst) noexcept {
  // |m| <= 2253, so the rounded mean fits int8_t and the replicas fit int16_t.
  const int sum = m[0] + m[1] + m[2] + m[3];
  const int mean = (sum + 64 - (sum < 0)) >> 7;
  q = static_cast<int8_t>(saturated ? 0 : mean);
  for (unsigned i = 0; i < 4; ++i) {
    const int rounded = (m[i] + 2 - (m[i] < 0)) >> 2;
    const int16_t value = static_cast<int16_t>(saturated ? 0 : rounded);
    int16_t *p = dst + (i / 2) * 128 + (i % 2) * 2;
    p[0] = p[1] = p[64] = p[65] = value;
  }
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

        store_quadrant(m_q10, q_sat, out_q4_q5[c * 4u + qv * 2u + qu],
                       out_dpw4096 + (cy_cell * 8u + qv * 4u) * 64u + cx_cell * 8u + qu * 4u);
      }
    }
  }
  return sat_cnt;
}

[[maybe_unused]] static inline bool linearize_rgba_q12_fast16_swar(
    const uint8_t *p, uint16_t *dst, uint64_t a, const uint16_t lut[256]) noexcept {
  if (static_cast<uint32_t>(a) == static_cast<uint32_t>(a >> 32)) {
    uint64_t udiff = 0ULL;
    for (unsigned off = 8u; off < 64u; off += 8u) {
      uint64_t v;
      std::memcpy(&v, p + off, 8);
      udiff |= v ^ a;
    }
    if (udiff == 0ULL) {
      const uint64_t luma =
          (static_cast<uint32_t>(lut[p[0]]) + 2u * static_cast<uint32_t>(lut[p[1]]) +
           static_cast<uint32_t>(lut[p[2]]) + 2u) >> 2u;
      const uint64_t group = luma * 0x0001000100010001ULL;
      for (unsigned i = 0u; i < 16u; i += 4u) std::memcpy(dst + i, &group, 8);
      return true;
    }
  }
  if (((a ^ (a >> 8)) & 0x0000ffff0000ffffULL) == 0ULL) {
    uint64_t adiff = 0ULL;
    for (unsigned off = 8u; off < 64u; off += 8u) {
      uint64_t v;
      std::memcpy(&v, p + off, 8);
      adiff |= v ^ (v >> 8);
    }
    if ((adiff & 0x0000ffff0000ffffULL) == 0ULL) {
      for (unsigned j = 0u; j < 16u; j += 4u) {
        const uint8_t *q = p + j * 4u;
        dst[j + 0u] = lut[q[0]];
        dst[j + 1u] = lut[q[4]];
        dst[j + 2u] = lut[q[8]];
        dst[j + 3u] = lut[q[12]];
      }
      return true;
    }
  }
  return false;
}

[[maybe_unused]] static inline void linearize_rgba_q12_common(
    const uint8_t *src, ptrdiff_t src_stride, uint16_t *dst,
    uint32_t width, uint32_t height, const uint16_t lut[256]) noexcept {
  for (uint32_t y = 0u; y < height; ++y) {
    const uint8_t *s = src + static_cast<ptrdiff_t>(y) * src_stride;
    uint16_t *d = dst + static_cast<size_t>(y) * width;
    uint32_t x = 0u;
    if constexpr (std::endian::native == std::endian::little) {
      for (; x + 16u <= width; x += 16u) {
        const uint8_t *p = s + static_cast<size_t>(x) * 4u;
        uint16_t *out = d + x;
        uint64_t a;
        std::memcpy(&a, p, 8);
        const bool maybe_fast =
            (static_cast<uint32_t>(a) == static_cast<uint32_t>(a >> 32)) |
            (((a ^ (a >> 8)) & 0x0000ffff0000ffffULL) == 0ULL);
        if (maybe_fast) [[unlikely]] {
          if (linearize_rgba_q12_fast16_swar(p, out, a, lut)) continue;
        }
        for (const uint8_t *q = p, *q_end = p + 64u; q != q_end; q += 16u, out += 4u) {
          out[0] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[0]])  + 2u * static_cast<uint32_t>(lut[q[1]])  + static_cast<uint32_t>(lut[q[2]])  + 2u) >> 2u);
          out[1] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[4]])  + 2u * static_cast<uint32_t>(lut[q[5]])  + static_cast<uint32_t>(lut[q[6]])  + 2u) >> 2u);
          out[2] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[8]])  + 2u * static_cast<uint32_t>(lut[q[9]])  + static_cast<uint32_t>(lut[q[10]]) + 2u) >> 2u);
          out[3] = static_cast<uint16_t>((static_cast<uint32_t>(lut[q[12]]) + 2u * static_cast<uint32_t>(lut[q[13]]) + static_cast<uint32_t>(lut[q[14]]) + 2u) >> 2u);
        }
      }
    }
    for (; x + 4u <= width; x += 4u) {
      const uint8_t *p = s + static_cast<size_t>(x) * 4u;
      uint16_t *out = d + x;
      out[0] = static_cast<uint16_t>((static_cast<uint32_t>(lut[p[0]])  + 2u * static_cast<uint32_t>(lut[p[1]])  + static_cast<uint32_t>(lut[p[2]])  + 2u) >> 2u);
      out[1] = static_cast<uint16_t>((static_cast<uint32_t>(lut[p[4]])  + 2u * static_cast<uint32_t>(lut[p[5]])  + static_cast<uint32_t>(lut[p[6]])  + 2u) >> 2u);
      out[2] = static_cast<uint16_t>((static_cast<uint32_t>(lut[p[8]])  + 2u * static_cast<uint32_t>(lut[p[9]])  + static_cast<uint32_t>(lut[p[10]]) + 2u) >> 2u);
      out[3] = static_cast<uint16_t>((static_cast<uint32_t>(lut[p[12]]) + 2u * static_cast<uint32_t>(lut[p[13]]) + static_cast<uint32_t>(lut[p[14]]) + 2u) >> 2u);
    }
    for (; x < width; ++x) {
      const uint8_t *p = s + static_cast<size_t>(x) * 4u;
      d[x] = static_cast<uint16_t>((static_cast<uint32_t>(lut[p[0]]) + 2u * static_cast<uint32_t>(lut[p[1]]) + static_cast<uint32_t>(lut[p[2]]) + 2u) >> 2u);
    }
  }
}

[[maybe_unused]] static inline void fine_tap_batch_2x2_q12_common(
    const uint16_t *lin_q12, uint32_t w, uint32_t h,
    const float a4[4], const float b4[4], float delta, float out_v4[4]) noexcept {
  const float max_u = static_cast<float>(w - 1u) - 1e-4f;
  const float max_v = static_cast<float>(h - 1u) - 1e-4f;
  const uint32_t max_x0 = w - 2u;
  const uint32_t max_y0 = h - 2u;
  constexpr float kInv4096 = 1.0f / 4096.0f;

  auto clamp_axis = [](float v, float hi) noexcept -> float {
    return (v >= 0.0f) ? ((v <= hi) ? v : hi) : 0.0f;
  };

  for (unsigned j = 0u; j < 4u; ++j) {
    const float u0 = clamp_axis(a4[j] - delta, max_u);
    const float u1 = clamp_axis(a4[j] + delta, max_u);
    const float v0 = clamp_axis(b4[j] - delta, max_v);
    const float v1 = clamp_axis(b4[j] + delta, max_v);

    const uint32_t x0 = (static_cast<uint32_t>(u0) <= max_x0) ? static_cast<uint32_t>(u0) : max_x0;
    const uint32_t x1 = (static_cast<uint32_t>(u1) <= max_x0) ? static_cast<uint32_t>(u1) : max_x0;
    const uint32_t y0 = (static_cast<uint32_t>(v0) <= max_y0) ? static_cast<uint32_t>(v0) : max_y0;
    const uint32_t y1 = (static_cast<uint32_t>(v1) <= max_y0) ? static_cast<uint32_t>(v1) : max_y0;

    const float fx0 = u0 - static_cast<float>(x0), wx0 = 1.0f - fx0;
    const float fx1 = u1 - static_cast<float>(x1), wx1 = 1.0f - fx1;
    const float fy0 = v0 - static_cast<float>(y0), wy0 = 1.0f - fy0;
    const float fy1 = v1 - static_cast<float>(y1), wy1 = 1.0f - fy1;

    const uint16_t *r0a = lin_q12 + static_cast<size_t>(y0) * w;
    const uint16_t *r0b = r0a + w;
    const uint16_t *r1a = lin_q12 + static_cast<size_t>(y1) * w;
    const uint16_t *r1b = r1a + w;

    const float t00 = (wy0 * (wx0 * static_cast<float>(r0a[x0]) + fx0 * static_cast<float>(r0a[x0 + 1u])) +
                       fy0 * (wx0 * static_cast<float>(r0b[x0]) + fx0 * static_cast<float>(r0b[x0 + 1u]))) * kInv4096;
    const float t10 = (wy0 * (wx1 * static_cast<float>(r0a[x1]) + fx1 * static_cast<float>(r0a[x1 + 1u])) +
                       fy0 * (wx1 * static_cast<float>(r0b[x1]) + fx1 * static_cast<float>(r0b[x1 + 1u]))) * kInv4096;
    const float t01 = (wy1 * (wx0 * static_cast<float>(r1a[x0]) + fx0 * static_cast<float>(r1a[x0 + 1u])) +
                       fy1 * (wx0 * static_cast<float>(r1b[x0]) + fx0 * static_cast<float>(r1b[x0 + 1u]))) * kInv4096;
    const float t11 = (wy1 * (wx1 * static_cast<float>(r1a[x1]) + fx1 * static_cast<float>(r1a[x1 + 1u])) +
                       fy1 * (wx1 * static_cast<float>(r1b[x1]) + fx1 * static_cast<float>(r1b[x1 + 1u]))) * kInv4096;
    out_v4[j] = ((t00 + t10) + t01) + t11;
  }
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
