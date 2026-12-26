/*
 * purrfec-airgap (AIRGAP_1.0) — Shared Small-Octave DPW-Tree Tail Reducer & Extended Hamming (16,11,4) Helpers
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

[[maybe_unused]] static inline void dpw_reduce_small_tail(const int16_t *l3_8x8, int16_t *out_modes) noexcept {
  int16_t l4[16];
  int16_t l5[4];
  int16_t root[1];
  dpw_reduce_small_step(l3_8x8, l4,   out_modes + 4032u, 8u);
  dpw_reduce_small_step(l4,     l5,   out_modes + 4080u, 4u);
  dpw_reduce_small_step(l5,     root, out_modes + 4092u, 2u);
  out_modes[4095u] = root[0];
}

struct EhamSynLut {
  uint8_t lo[256];
  uint8_t hi[256];
};

consteval EhamSynLut build_eham_syn_lut() noexcept {
  EhamSynLut lut{};
  for (uint32_t b = 0u; b < 256u; ++b) {
    uint32_t s_lo = 0u, p_lo = 0u;
    uint32_t s_hi = 0u, p_hi = 0u;
    for (uint32_t i = 0u; i < 8u; ++i) {
      if ((b >> i) & 1u) {
        s_lo ^= i;
        p_lo ^= 1u;
        s_hi ^= (i + 8u);
        p_hi ^= 1u;
      }
    }
    lut.lo[b] = static_cast<uint8_t>(s_lo | (p_lo << 4u));
    lut.hi[b] = static_cast<uint8_t>(s_hi | (p_hi << 4u));
  }
  return lut;
}

[[maybe_unused]] static constexpr EhamSynLut kEhamSynLut = build_eham_syn_lut();

[[maybe_unused]] static inline uint16_t eham16_syndrome(uint16_t v) noexcept {
  const uint8_t sp = static_cast<uint8_t>(kEhamSynLut.lo[v & 0xFFu] ^ kEhamSynLut.hi[v >> 8u]);
  if (sp == 0u) return 0u;
  if ((sp & 0x10u) != 0u) return static_cast<uint16_t>((sp & 0x0Fu) + 1u);
  return 0xFFFFu;
}

static constexpr int16_t kEhamNegInfQ5 = -30000;

[[maybe_unused]] static inline void eham16_build_candidates_q5(
    const int16_t r_q5[16],
    int16_t r_clamped[16],
    uint16_t cands[16],
    int16_t metrics[16],
    int16_t &out_best_m,
    uint16_t &out_best_cw) noexcept {
  uint16_t y_hard = 0u;
  int32_t tot_abs = 0;
  int32_t abs_r[16];
  int lrb0 = 0, lrb1 = 1, lrb2 = 2, lrb3 = 3;
  int32_t v0 = 1 << 28, v1 = 1 << 28, v2 = 1 << 28, v3 = 1 << 28;

  for (int i = 0; i < 16; ++i) {
    int32_t val = static_cast<int32_t>(r_q5[i]);
    if (val > 1024) val = 1024;
    if (val < -1024) val = -1024;
    r_clamped[i] = static_cast<int16_t>(val);
    if (val < 0) y_hard |= static_cast<uint16_t>(1u << i);
    const int32_t a = (val < 0) ? -val : val;
    abs_r[i] = a;
    tot_abs += a;
    if (a < v0) {
      v3 = v2; lrb3 = lrb2; v2 = v1; lrb2 = lrb1; v1 = v0; lrb1 = lrb0; v0 = a; lrb0 = i;
    } else if (a < v1) {
      v3 = v2; lrb3 = lrb2; v2 = v1; lrb2 = lrb1; v1 = a; lrb1 = i;
    } else if (a < v2) {
      v3 = v2; lrb3 = lrb2; v2 = a; lrb2 = i;
    } else if (a < v3) {
      v3 = a; lrb3 = i;
    }
  }

  const uint16_t m0 = static_cast<uint16_t>(1u << lrb0);
  const uint16_t m1 = static_cast<uint16_t>(1u << lrb1);
  const uint16_t m2 = static_cast<uint16_t>(1u << lrb2);
  const uint16_t m3 = static_cast<uint16_t>(1u << lrb3);

  const uint8_t sp_base = static_cast<uint8_t>(
      kEhamSynLut.lo[y_hard & 0xFFu] ^ kEhamSynLut.hi[y_hard >> 8u]);
  const uint8_t sp0 = static_cast<uint8_t>(lrb0 | 0x10u);
  const uint8_t sp1 = static_cast<uint8_t>(lrb1 | 0x10u);
  const uint8_t sp2 = static_cast<uint8_t>(lrb2 | 0x10u);
  const uint8_t sp3 = static_cast<uint8_t>(lrb3 | 0x10u);

  int16_t best_m = kEhamNegInfQ5;
  uint16_t best_cw = 0u;

  for (int pat = 0; pat < 16; ++pat) {
    uint16_t flip = 0u;
    uint8_t sp = sp_base;
    int32_t pen = 0;
    if (pat & 1) { flip ^= m0; sp ^= sp0; pen += v0; }
    if (pat & 2) { flip ^= m1; sp ^= sp1; pen += v1; }
    if (pat & 4) { flip ^= m2; sp ^= sp2; pen += v2; }
    if (pat & 8) { flip ^= m3; sp ^= sp3; pen += v3; }

    if (sp != 0u) {
      if ((sp & 0x10u) == 0u) {
        pen += (flip & m0) ? -v0 : +v0;
        flip ^= m0;
        sp ^= sp0;
      }
      const uint32_t eb = static_cast<uint32_t>(sp & 0x0Fu);
      const uint16_t em = static_cast<uint16_t>(1u << eb);
      pen += (flip & em) ? -abs_r[eb] : +abs_r[eb];
      flip ^= em;
    }
    const uint16_t cw = static_cast<uint16_t>(y_hard ^ flip);
    const int16_t corr = static_cast<int16_t>(tot_abs - 2 * pen);
    cands[pat] = cw;
    metrics[pat] = corr;
    if (corr > best_m) {
      best_m = corr;
      best_cw = cw;
    }
  }
  out_best_m = best_m;
  out_best_cw = best_cw;
}

[[maybe_unused]] static inline int16_t eham16_finalize_extrinsic_q5(
    int16_t best_m, int16_t comp_m, uint16_t b_win, int16_t r_i, int32_t fallback_mag, int32_t alpha_q8) noexcept {
  const int32_t mag = (comp_m > kEhamNegInfQ5)
      ? ((static_cast<int32_t>(best_m) - static_cast<int32_t>(comp_m)) >> 1)
      : fallback_mag;
  const int32_t l_app = (b_win != 0u) ? -mag : +mag;
  int32_t ext = ((l_app - static_cast<int32_t>(r_i)) * alpha_q8 + 128) >> 8;
  if (ext > 1024) ext = 1024;
  if (ext < -1024) ext = -1024;
  return static_cast<int16_t>(ext);
}


static constexpr uint8_t kTpc16DataPos[11] = {3, 5, 6, 7, 9, 10, 11, 12, 13, 14, 15};

[[maybe_unused]] static inline bool tpc16_try_extract_valid_q5_common(
    const int16_t llr_q5[256], const int16_t ext_q5[256], uint8_t out_msg15[15]) noexcept {
  uint16_t grid[16];
  for (int r = 0; r < 16; ++r) {
    uint16_t w = 0u;
    const int16_t *lr = llr_q5 + r * 16;
    const int16_t *er = ext_q5 + r * 16;
    for (int c = 0; c < 16; ++c) {
      if (static_cast<int32_t>(lr[c]) + static_cast<int32_t>(er[c]) < 0) {
        w |= static_cast<uint16_t>(1u << c);
      }
    }
    if (eham16_syndrome(w) != 0u) return false;
    grid[r] = w;
  }
  for (int c = 0; c < 16; ++c) {
    uint16_t w = 0u;
    for (int r = 0; r < 16; ++r) {
      if ((grid[r] >> c) & 1u) w |= static_cast<uint16_t>(1u << r);
    }
    if (eham16_syndrome(w) != 0u) return false;
  }
  if ((grid[15] >> 15u) & 1u) return false;

  for (int i = 0; i < 15; ++i) out_msg15[i] = 0u;
  for (int b = 0; b < 120; ++b) {
    const int r = b / 11, c = b % 11;
    if ((grid[kTpc16DataPos[r]] >> kTpc16DataPos[c]) & 1u) {
      out_msg15[b >> 3] |= static_cast<uint8_t>(1u << (7 - (b & 7)));
    }
  }
  return true;
}

[[maybe_unused]] static inline bool tpc16_try_hard_valid_q5_common(
    const int16_t llr_q5[256], uint8_t out_msg15[15]) noexcept {
  uint16_t grid[16];
  for (int r = 0; r < 16; ++r) {
    uint16_t w = 0u;
    const int16_t *lr = llr_q5 + r * 16;
    for (int c = 0; c < 16; ++c) {
      if (lr[c] < 0) w |= static_cast<uint16_t>(1u << c);
    }
    const uint16_t syn = eham16_syndrome(w);
    if (syn != 0u) {
      if (syn > 16u) return false;
      const uint32_t eb = static_cast<uint32_t>(syn - 1u);
      const int32_t v_eb = static_cast<int32_t>(lr[eb]);
      const int32_t a_eb = (v_eb < 0) ? -v_eb : v_eb;
      const int32_t min_ac306 = 256 * a_eb + 256;
      for (int c = 0; c < 16; ++c) {
        if (c == static_cast<int>(eb)) continue;
        const int32_t vc = static_cast<int32_t>(lr[c]);
        const int32_t ac = (vc < 0) ? -vc : vc;
        if (306 * ac < min_ac306) return false;
      }
      w ^= static_cast<uint16_t>(1u << eb);
    }
    grid[r] = w;
  }
  if ((grid[15] >> 15u) & 1u) return false;
  for (int c = 0; c < 16; ++c) {
    uint16_t w = 0u;
    for (int r = 0; r < 16; ++r) {
      if ((grid[r] >> c) & 1u) w |= static_cast<uint16_t>(1u << r);
    }
    if (eham16_syndrome(w) != 0u) return false;
  }
  for (int i = 0; i < 15; ++i) out_msg15[i] = 0u;
  for (int b = 0; b < 120; ++b) {
    const int r = b / 11, c = b % 11;
    if ((grid[kTpc16DataPos[r]] >> kTpc16DataPos[c]) & 1u) {
      out_msg15[b >> 3] |= static_cast<uint8_t>(1u << (7 - (b & 7)));
    }
  }
  return true;
}

template <typename SisoRowFn>
[[maybe_unused]] static inline bool tpc16_siso_grid256_q5_common(
    SisoRowFn siso_row, int16_t llr_q5[256], uint8_t out_msg15[15]) noexcept {
  llr_q5[255] = 1024;
  if (tpc16_try_hard_valid_q5_common(llr_q5, out_msg15)) return true;
  int16_t ext_q5[256] = {};
  int16_t r_in[16], e_out[16];
  static constexpr int32_t kAlphaQ8[4] = {102, 141, 179, 218};

  for (int it = 0; it < 4; ++it) {
    for (int r = 0; r < 16; ++r) {
      const int16_t *lr = llr_q5 + r * 16;
      const int16_t *er = ext_q5 + r * 16;
      for (int c = 0; c < 16; ++c) {
        int32_t v = static_cast<int32_t>(lr[c]) + static_cast<int32_t>(er[c]);
        if (v > 1024) v = 1024;
        if (v < -1024) v = -1024;
        r_in[c] = static_cast<int16_t>(v);
      }
      siso_row(r_in, e_out, kAlphaQ8[it]);
      int16_t *ed = ext_q5 + r * 16;
      for (int c = 0; c < 16; ++c) ed[c] = e_out[c];
    }
    if (tpc16_try_extract_valid_q5_common(llr_q5, ext_q5, out_msg15)) return true;

    for (int c = 0; c < 16; ++c) {
      for (int r = 0; r < 16; ++r) {
        int32_t v = static_cast<int32_t>(llr_q5[r * 16 + c]) + static_cast<int32_t>(ext_q5[r * 16 + c]);
        if (v > 1024) v = 1024;
        if (v < -1024) v = -1024;
        r_in[r] = static_cast<int16_t>(v);
      }
      siso_row(r_in, e_out, kAlphaQ8[it]);
      for (int r = 0; r < 16; ++r) ext_q5[r * 16 + c] = e_out[r];
    }
    if (tpc16_try_extract_valid_q5_common(llr_q5, ext_q5, out_msg15)) return true;
  }
  return false;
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
          const int32_t v0 = (256 - fx) * static_cast<int32_t>(r0[0]) + fx * static_cast<int32_t>(r0[1]);
          const int32_t v1 = (256 - fx) * static_cast<int32_t>(r1[0]) + fx * static_cast<int32_t>(r1[1]);
          const int32_t raw_q12 = ((256 - fy) * v0 + fy * v1 + 32768) >> 16;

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
            const int32_t v0 = (256 - fx) * static_cast<int32_t>(r0[0]) + fx * static_cast<int32_t>(r0[1]);
            const int32_t v1 = (256 - fx) * static_cast<int32_t>(r1[0]) + fx * static_cast<int32_t>(r1[1]);
            const int32_t raw_q12 = ((256 - fy) * v0 + fy * v1 + 32768) >> 16;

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

} // namespace airgap::kernels



#endif /* PURRFEC_AIRGAP_DPW_COMMON_HPP */
