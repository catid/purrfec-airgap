/*
 * purrfec-airgap (AIRGAP_1.0) — 91-Bullseye 5-Shell Linear-Radiance Haar Wavelet + Bobcat 2.0.0 Engine
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

#include "airgap_state.hpp"

#if !defined(__wasm__)
#include <chrono>
#endif
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(AIRGAP_WASM_SCAN)
#include <wasm_simd128.h>
#endif

namespace airgap::internal {
namespace {

static constexpr uint32_t kDispW       = 1664u;
static constexpr uint32_t kDispH       = 960u;
static constexpr uint32_t kTilesX      = 26u;  // 26 * 64 = 1664
static constexpr uint32_t kTilesY      = 15u;  // 15 * 64 = 960
static constexpr uint32_t kNumTiles    = kTilesX * kTilesY; // 390
static constexpr uint32_t kHubsX       = 13u;  // X_u = 64 + 128*u (u = 0..12)
static constexpr uint32_t kHubsY       = 7u;   // Y_v = 64 + 128*v (v = 0..6)
static constexpr uint32_t kNumHubs     = kHubsX * kHubsY;   // 91
static constexpr uint32_t kNumFarQuads = 18u;

// Multi-shell linear-radiance amplitudes (sum = 1.000 -> zero clipping, zero inter-shell crosstalk)
static constexpr float kAmpSm1 = 0.115f;
static constexpr float kAmpS0  = 0.400f;
static constexpr float kAmpS1  = 0.330f;
static constexpr float kAmpS2  = 0.155f;

static constexpr uint32_t kLatticeSeed = 0x41474650u;

consteval uint64_t splitmix64_ce(uint64_t x) noexcept {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27u)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31u);
}

consteval double sqrt_ce(double x) noexcept {
  if (x <= 0.0) return 0.0;
  double r = (x >= 1.0) ? x * 0.5 : 1.0;
  for (int i = 0; i < 28; ++i) {
    r = 0.5 * (r + x / r);
  }
  return r;
}

// ============================================================================
// Compile-Time .rodata Tables (0 .bss bytes, 0 startup cost!)
// ============================================================================
struct Gamma22EotfTables {
  uint16_t gamma22_to_q12[256];
  uint8_t  q12_to_gamma22[4097];
};

consteval Gamma22EotfTables build_gamma22_tables() noexcept {
  Gamma22EotfTables T{};
  // Exact gamma 2.2 = 11/5 EOTF: x^(11/5) via warm-started 5th-root Newton-Raphson
  T.gamma22_to_q12[0] = 0u;
  T.gamma22_to_q12[255] = 4096u;
  double r5 = 0.33;
  for (uint32_t i = 1u; i < 255u; ++i) {
    const double x = static_cast<double>(i) / 255.0;
    const int n_it = (i == 1u) ? 8 : 4;
    for (int it = 0; it < n_it; ++it) {
      const double r2 = r5 * r5;
      const double r4 = r2 * r2;
      r5 = (4.0 * r5 + x / r4) * 0.2;
    }
    const double r2 = r5 * r5;
    const double r4 = r2 * r2;
    const double r8 = r4 * r4;
    const double L = r8 * r2 * r5;
    int32_t q = static_cast<int32_t>(L * 4096.0 + 0.5);
    if (q < 0) q = 0;
    if (q > 4096) q = 4096;
    T.gamma22_to_q12[i] = static_cast<uint16_t>(q);
  }

  // Exact inverse gamma 1/2.2 = 5/11: L^(5/11) via warm-started 11th-root Newton-Raphson
  T.q12_to_gamma22[0] = 0u;
  T.q12_to_gamma22[4096] = 255u;
  double r11 = 0.47;
  for (uint32_t q = 1u; q < 4096u; ++q) {
    const double L = static_cast<double>(q) / 4096.0;
    const int n_it = (q == 1u) ? 8 : 3;
    for (int it = 0; it < n_it; ++it) {
      const double r2 = r11 * r11;
      const double r4 = r2 * r2;
      const double r8 = r4 * r4;
      const double r10 = r8 * r2;
      r11 = (10.0 * r11 + L / r10) / 11.0;
    }
    const double r2 = r11 * r11;
    const double s = r2 * r2 * r11;
    int32_t u = static_cast<int32_t>(s * 255.0 + 0.5);
    if (u < 0) u = 0;
    if (u > 255) u = 255;
    T.q12_to_gamma22[q] = static_cast<uint8_t>(u);
  }
  return T;
}

static constexpr Gamma22EotfTables kGamma22Tables = build_gamma22_tables();

struct LatticeConstTables {
  uint8_t data_cell_cx[2][2][56];
  uint8_t data_cell_cy[2][2][56];
  int8_t  beacon_off_dx[16];
  int8_t  beacon_off_dy[16];
  int8_t  static_coord_signs[kNumHubs][8];
  int8_t  dyn_scramble_signs[kNumHubs][8];
  int8_t  H8[8][8];
  int8_t  epoch_hub_signs[512][kNumHubs];
  uint8_t far_quad_tx[kNumFarQuads][16];
  uint8_t far_quad_ty[kNumFarQuads][16];
  int8_t  tile_far_q[kNumTiles];
  uint8_t tile_far_ti[kNumTiles];
  int16_t bullseye_q12[32][32];
};

consteval LatticeConstTables build_lattice_tables() noexcept {
  LatticeConstTables L{};
  for (int qy = 0; qy < 2; ++qy) {
    for (int qx = 0; qx < 2; ++qx) {
      int k = 0;
      for (int by2 = 0; by2 < 4; ++by2) {
        for (int bx2 = 0; bx2 < 4; ++bx2) {
          for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
              const int cy = by2 * 2 + dy;
              const int cx = bx2 * 2 + dx;
              const int ix = (qx == 0) ? (7 - cx) : cx;
              const int iy = (qy == 0) ? (7 - cy) : cy;
              const bool is_bull = (ix < 2 && iy < 2);
              const bool is_beac = (ix == 2 && iy < 2) || (iy == 2 && ix < 2);
              if (!is_bull && !is_beac) {
                L.data_cell_cx[qy][qx][k] = static_cast<uint8_t>(cx);
                L.data_cell_cy[qy][qx][k] = static_cast<uint8_t>(cy);
                ++k;
              }
            }
          }
        }
      }
    }
  }

  const int8_t kDx[16] = {-12, -4, +4, +12, +20, +20, +20, +20, +12, +4, -4, -12, -20, -20, -20, -20};
  const int8_t kDy[16] = {-20, -20, -20, -20, -12, -4, +4, +12, +20, +20, +20, +20, +12, +4, -4, -12};
  for (int i = 0; i < 16; ++i) {
    L.beacon_off_dx[i] = kDx[i];
    L.beacon_off_dy[i] = kDy[i];
  }

  for (int r = 0; r < 8; ++r) {
    for (int c = 0; c < 8; ++c) {
      const unsigned v = static_cast<unsigned>(r & c);
      const unsigned pc = (v & 1u) + ((v >> 1u) & 1u) + ((v >> 2u) & 1u);
      L.H8[r][c] = (pc & 1u) ? int8_t{-1} : int8_t{+1};
    }
  }

  for (uint32_t h = 0u; h < kNumHubs; ++h) {
    for (uint32_t attempt = 0u; attempt < 256u; ++attempt) {
      const uint64_t w = splitmix64_ce(
          (static_cast<uint64_t>(kLatticeSeed) << 32u) | (h * 257u + attempt));
      int pos_cnt = 0;
      for (int b = 0; b < 8; ++b) {
        const int8_t s = ((w >> b) & 1ULL) ? int8_t{+1} : int8_t{-1};
        L.static_coord_signs[h][b] = s;
        if (s > 0) ++pos_cnt;
      }
      if (pos_cnt >= 3 && pos_cnt <= 5) break;
    }
    const uint64_t wd = splitmix64_ce(
        (static_cast<uint64_t>(kLatticeSeed ^ 0x5A5AA5A5u) << 32u) | (h * 131u + 7u));
    for (int b = 0; b < 8; ++b) {
      L.dyn_scramble_signs[h][b] = ((wd >> b) & 1ULL) ? int8_t{+1} : int8_t{-1};
    }
  }

  for (uint32_t ep = 0u; ep < 512u; ++ep) {
    for (uint32_t h = 0u; h < kNumHubs; ++h) {
      if (ep == 0u) {
        L.epoch_hub_signs[ep][h] = int8_t{+1};
      } else {
        const uint64_t we = splitmix64_ce((static_cast<uint64_t>(ep) << 16u) ^ (h * 0x9E37u + 0x4147u));
        L.epoch_hub_signs[ep][h] = (we & 1ULL) ? int8_t{+1} : int8_t{-1};
      }
    }
  }

  for (uint32_t t = 0u; t < kNumTiles; ++t) {
    L.tile_far_q[t] = int8_t{-1};
    L.tile_far_ti[t] = 0u;
  }
  const uint8_t qx0[6] = {1u, 5u, 9u, 13u, 17u, 21u};
  const uint8_t qy0[3] = {0u, 5u, 10u};
  for (int qv = 0; qv < 3; ++qv) {
    for (int qu = 0; qu < 6; ++qu) {
      const int qidx = qv * 6 + qu;
      for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 4; ++dx) {
          const uint8_t tx_c = static_cast<uint8_t>(qx0[qu] + dx);
          const uint8_t ty_c = static_cast<uint8_t>(qy0[qv] + dy);
          const int ti = dy * 4 + dx;
          L.far_quad_tx[qidx][ti] = tx_c;
          L.far_quad_ty[qidx][ti] = ty_c;
          const uint32_t tidx = static_cast<uint32_t>(ty_c) * kTilesX + tx_c;
          L.tile_far_q[tidx]  = static_cast<int8_t>(qidx);
          L.tile_far_ti[tidx] = static_cast<uint8_t>(ti);
        }
      }
    }
  }

  for (int dy = -16; dy < 16; ++dy) {
    const double fy = static_cast<double>(dy) + 0.5;
    for (int dx = -16; dx < 16; ++dx) {
      const double fx = static_cast<double>(dx) + 0.5;
      const double r = sqrt_ce(fx * fx + fy * fy);
      double v = 0.0;
      if (r <= 5.0) {
        v = -1.0;
      } else if (r <= 10.8) {
        double t1 = (r - 4.65) / 0.7;
        if (t1 < 0.0) t1 = 0.0;
        if (t1 > 1.0) t1 = 1.0;
        double t2 = (11.15 - r) / 0.7;
        if (t2 < 0.0) t2 = 0.0;
        if (t2 > 1.0) t2 = 1.0;
        const double tm = (t1 < t2) ? t1 : t2;
        v = -1.0 + 2.0 * tm;
      } else if (r <= 15.6) {
        double t3 = (15.95 - r) / 0.7;
        if (t3 < 0.0) t3 = 0.0;
        if (t3 > 1.0) t3 = 1.0;
        v = -1.0 * t3;
      }
      int32_t q = static_cast<int32_t>(v * 4096.0 + (v >= 0.0 ? 0.5 : -0.5));
      if (q < -4096) q = -4096;
      if (q > 4096) q = 4096;
      L.bullseye_q12[dy + 16][dx + 16] = static_cast<int16_t>(q);
    }
  }
  return L;
}

static constexpr LatticeConstTables kLatticeTables = build_lattice_tables();

// ============================================================================
// Packet Whitening, Session-Keyed CRC-32C & TPC(16,11,4)^2 Fixed-Point Codec
// ============================================================================
static inline int32_t fast_round_i32(float x) noexcept {
  if (!(x > -2147483520.0f)) return (x < 0.0f) ? -2147483520 : 0;
  if (!(x <  2147483520.0f)) return  2147483520;
  return static_cast<int32_t>(x + (x >= 0.0f ? 0.5f : -0.5f));
}

static inline int32_t fast_round_d32(double x) noexcept {
  if (!(x > -2147483640.0)) return (x < 0.0) ? -2147483640 : 0;
  if (!(x <  2147483640.0)) return  2147483640;
  return static_cast<int32_t>(x + (x >= 0.0 ? 0.5 : -0.5));
}

static inline float packed_tx_sign(const uint8_t bits28[28], uint32_t idx) noexcept {
  return ((bits28[idx >> 3u] >> (idx & 7u)) & 1u) ? -1.0f : +1.0f;
}

// ============================================================================
// Sender Scratch Arena (Zero Allocations, Zero .bss)
// ============================================================================
struct ContinuousTxScratch {
  int16_t luma_q12[kDispW * kDispH];
  int8_t  sm1_signs[kNumTiles * 2u];
  int8_t  s0_signs[kNumTiles * 56u];
  int8_t  s1_signs[kNumTiles * 112u];
  int8_t  s2_signs[kNumTiles * 448u];
  uint8_t wh_block_buf[1024];
  uint32_t cached_wh_pid;
  bool     has_cached_wh;
};

// ============================================================================
// Receiver Compact int8_t / int16_t / uint16_t Workspace Arenas (<= 4.8 MiB @ 1080x768!)
// ============================================================================
struct RawPeak {
  uint16_t bx;
  uint16_t by;
  uint16_t r3;
  uint16_t pad;
  float    d_in;
};

struct BullCand {
  float cx;
  float cy;
  float rad;
  float score;
  float l_black;
  float l_white;
};

struct RelNode {
  uint32_t cid;
  int16_t  du;
  int16_t  dv;
  float    e_ux;
  float    e_uy;
  float    e_vx;
  float    e_vy;
};

struct NodeCoordObs {
  int16_t ru;
  int16_t rv;
  uint8_t valid;
  float   obs[8];
};

struct IndexedHub {
  int16_t  u;
  int16_t  v;
  uint8_t  glare_bad;
  float    cx;
  float    cy;
  float    l_black;
  float    l_white;
  uint32_t q_main;
  uint32_t q_alt;
  float    w_main;
  float    w_alt;
  float    w_prev;
  float    noise_std;
};

struct ConvergedUnit {
  uint16_t ring_kind;
  uint16_t unit_idx;
  uint32_t q_fseq;
  uint8_t  unit_kind;
  uint8_t  verified;
  uint8_t  num_cands;
  uint8_t  pad;
  uint16_t unver_slot;
  uint8_t  pay32[16];
};

struct ContinuousTransientHdr {
  IndexedHub    idx_nodes[128];
  IndexedHub    clean_nodes[128];
  float         fit_dx[128];
  float         fit_dy[128];
  float         fit_cx[128];
  float         fit_cy[128];
  float         hub_P8[128][8];
  uint8_t       hub_detected[kNumHubs];
  float         hub_res_dx[kNumHubs];
  float         hub_res_dy[kNumHubs];

  uint8_t       tile_vis[kNumTiles];
  uint8_t       tile_glared[kNumTiles];
  float         tile_lblack[kNumTiles];
  float         tile_lwhite[kNumTiles];
  float         tile_nstd[kNumTiles];
  uint32_t      tile_qmain[kNumTiles];
  uint32_t      tile_qalt[kNumTiles];
  float         tile_wmain[kNumTiles];
  float         tile_walt[kNumTiles];
  float         tile_wprev[kNumTiles];
};

struct ContinuousPhase1Scratch {
  RawPeak       raw_peaks[4096];
  BullCand      cands[512];
  BullCand      dedup_tmp[512];
  BullCand      saved_coarse[192];
  RelNode       q_bfs[256];
  RelNode       best_comp[256];
  NodeCoordObs  nobs[256];
  int8_t        bfs_used[512];
};

struct ContinuousPhase2Scratch {
  // dpw_in/dpw_modes are used strictly during resample_visible_tiles() before Bobcat inner decoding.
  struct DpwBuf {
    alignas(64) int16_t in[4u * 4096u];
    alignas(64) int16_t modes[4u * 4096u];
  };
  union {
    DpwBuf dpw;
    airgap::inner::InnerFecWorkspace inner_ws;
  };
  ConvergedUnit conv[1792];
  uint32_t      num_conv;
  uint32_t      num_unver;
  uint8_t       unver_cands[256][4][38];
  int8_t        tile_m16_q7[kNumTiles * 672u];
};

struct UnitSlotI16 {
  uint32_t capture;
  uint32_t fseq;
  uint8_t  decoded;
  uint8_t  obs_count;
  uint8_t  fail_count;
  uint8_t  pad;
  uint8_t  tx_bits[28];
  int16_t  llr[224];
};
static_assert(sizeof(UnitSlotI16) == 488u, "488 B int16_t UnitSlot for high-dynamic-range Wiener MRC");

struct UnitSlotI8 {
  uint32_t capture;
  uint32_t fseq;
  uint8_t  decoded;
  uint8_t  obs_count;
  uint8_t  fail_count;
  uint8_t  pad;
  uint8_t  tx_bits[28];
  int8_t   llr[224];
};
static_assert(sizeof(UnitSlotI8) == 264u, "Compact 264 B int8_t UnitSlot");

static constexpr uint32_t kTotalSm1Slots = 3u * 4u;
static constexpr uint32_t kTotalFarSlots = 18u * 4u;
static constexpr uint32_t kTotalS0Slots  = 91u * 4u;
static constexpr uint32_t kTotalS1Slots  = 195u * 4u;
static constexpr uint32_t kS2RingDepth   = 2u;
static constexpr uint32_t kTotalS2Slots  = (kNumTiles * 2u) * kS2RingDepth;

struct LargeBlockStage {
  uint32_t wh_pkt_id;
  uint32_t last_touch;
  uint64_t lo_mask;
  uint64_t hi_mask;
  uint8_t  data[1024];
};

static constexpr uint32_t kLargeStageSets  = 8u;
static constexpr uint32_t kLargeStageWays  = 8u;
static constexpr uint32_t kLargeStageSlots = kLargeStageSets * kLargeStageWays; // 64
static constexpr uint32_t kMaxEarlyPkts    = 512u;

struct EarlyUnit {
  uint16_t ring_kind;
  uint16_t unit_idx;
  uint32_t q_fseq;
  uint8_t  num_slices;
  uint8_t  data[32];
};

struct BootFarHalfSlot {
  uint64_t data51_a;
  uint64_t data51_b;
  uint16_t group12;
  uint8_t  valid_mask;
  uint8_t  pad;
  uint32_t capture;
};

struct ContinuousPersistent {
  uint64_t magic;
  bool     tracked_valid;
  bool     last_used_blob;
  bool     has_last_fseq;
  bool     epoch_confirmed;
  bool     has_ref_full_fseq;
  bool     require_descriptor;
  uint32_t ref_full_fseq;
  uint32_t last_fseq;
  uint32_t consec_zero_dec;
  uint32_t prev_cam_w;
  uint32_t prev_cam_h;
  uint32_t last_num_idx;
  float    est_px_per_tile;
  double   ema_shell_snr_db[5];
  uint8_t  has_shell_snr_ema[5];
  double   H[9];
  float    hub_res_dx[kNumHubs];
  float    hub_res_dy[kNumHubs];

  int8_t   tile_q4_q5[kNumTiles * 224u];
  int8_t   prev_tile_q4_q5[kNumTiles * 224u];
  int16_t  tile_half_dc_q8[kNumTiles * 2u];
  int16_t  prev_tile_half_dc_q8[kNumTiles * 2u];
  uint8_t  prev_tile_valid[kNumTiles];
  uint32_t prev_tile_qmain[kNumTiles];
  uint32_t prev_tile_qalt[kNumTiles];
  uint8_t  prev_tile_wmain_q8[kNumTiles];
  uint8_t  prev_tile_walt_q8[kNumTiles];

  uint32_t        large_stage_tick;
  uint32_t        num_early;
  EarlyUnit       early_units[kMaxEarlyPkts];
  BootFarHalfSlot bootfar_ring[4];

  UnitSlotI16 sm1_ring[kTotalSm1Slots];
  UnitSlotI16 far_ring[kTotalFarSlots];
  UnitSlotI16 s0_ring[kTotalS0Slots];
  UnitSlotI16 s1_ring[kTotalS1Slots];
  UnitSlotI8  s2_ring[kTotalS2Slots];
};

static constexpr uint64_t kContPersistMagic = 0x4147563150455231ULL;

static inline size_t phase1_pyramid_and_ring_bytes(uint32_t max_w, uint32_t max_h) noexcept {
  const uint64_t p1_hdr = align_up_64(sizeof(ContinuousPhase1Scratch));
  const uint64_t w2 = static_cast<uint64_t>(max_w) / 2ULL + 2ULL;
  const uint64_t h2 = static_cast<uint64_t>(max_h) / 2ULL + 2ULL;
  const uint64_t w4 = static_cast<uint64_t>(max_w) / 4ULL + 2ULL;
  const uint64_t h4 = static_cast<uint64_t>(max_h) / 4ULL + 2ULL;
  const uint64_t w8 = static_cast<uint64_t>(max_w) / 8ULL + 2ULL;
  const uint64_t h8 = static_cast<uint64_t>(max_h) / 8ULL + 2ULL;
  const uint64_t pyr_elems = w2 * h2 + w4 * h4 + w8 * h8;
  if (pyr_elems > (static_cast<uint64_t>(SIZE_MAX) - 64ULL) / sizeof(uint16_t)) return 0u;
  const uint64_t pyr_bytes = ((pyr_elems * sizeof(uint16_t)) + 63ULL) & ~uint64_t{63ULL};
  const uint64_t ring_raw = 32ULL * (static_cast<uint64_t>(max_w) + 2ULL) * sizeof(uint32_t);
  if (ring_raw > static_cast<uint64_t>(SIZE_MAX) - 64ULL) return 0u;
  const uint64_t ring_bytes = (ring_raw + 63ULL) & ~uint64_t{63ULL};
  if (pyr_bytes > static_cast<uint64_t>(SIZE_MAX) - p1_hdr) return 0u;
  const uint64_t sum1 = p1_hdr + pyr_bytes;
  if (ring_bytes > static_cast<uint64_t>(SIZE_MAX) - sum1) return 0u;
  return static_cast<size_t>(sum1 + ring_bytes);
}

static inline size_t phase2_tile_m16_bytes() noexcept {
  return align_up_64(sizeof(ContinuousPhase2Scratch));
}

// ============================================================================
// Homography & Affine Solvers + Subpixel Bullseye Refinement
// ============================================================================
static bool solve_affine_6dof(
    const float *dx, const float *dy, const float *cx, const float *cy,
    uint32_t n, double H_out[9]) noexcept {
  if (n < 3u) return false;
  double M[3][3] = {};
  double bu[3] = {}, bv[3] = {};
  for (uint32_t i = 0u; i < n; ++i) {
    const double r[3] = {static_cast<double>(dx[i]), static_cast<double>(dy[i]), 1.0};
    for (int a = 0; a < 3; ++a) {
      for (int b = 0; b < 3; ++b) M[a][b] += r[a] * r[b];
      bu[a] += r[a] * static_cast<double>(cx[i]);
      bv[a] += r[a] * static_cast<double>(cy[i]);
    }
  }
  double aug[3][5];
  for (int a = 0; a < 3; ++a) {
    aug[a][0] = M[a][0]; aug[a][1] = M[a][1]; aug[a][2] = M[a][2];
    aug[a][3] = bu[a];   aug[a][4] = bv[a];
  }
  for (int col = 0; col < 3; ++col) {
    int piv = col;
    double best = std::abs(aug[col][col]);
    for (int r = col + 1; r < 3; ++r) {
      if (std::abs(aug[r][col]) > best) { best = std::abs(aug[r][col]); piv = r; }
    }
    if (best < 1e-9) return false;
    if (piv != col) {
      for (int c = col; c < 5; ++c) std::swap(aug[col][c], aug[piv][c]);
    }
    const double inv_p = 1.0 / aug[col][col];
    for (int c = col; c < 5; ++c) aug[col][c] *= inv_p;
    for (int r = 0; r < 3; ++r) {
      if (r == col) continue;
      const double f = aug[r][col];
      for (int c = col; c < 5; ++c) aug[r][c] -= f * aug[col][c];
    }
  }
  H_out[0] = aug[0][3]; H_out[1] = aug[1][3]; H_out[2] = aug[2][3];
  H_out[3] = aug[0][4]; H_out[4] = aug[1][4]; H_out[5] = aug[2][4];
  H_out[6] = 0.0;       H_out[7] = 0.0;       H_out[8] = 1.0;
  return true;
}

static bool solve_homography_dlt(
    const float *dx, const float *dy, const float *cx, const float *cy,
    uint32_t n, double H_out[9]) noexcept {
  if (n < 4u) return false;
  uint32_t max_same_x = 0u, max_same_y = 0u;
  for (uint32_t i = 0u; i < n; ++i) {
    uint32_t cx_cnt = 0u, cy_cnt = 0u;
    for (uint32_t j = 0u; j < n; ++j) {
      if (std::abs(dx[j] - dx[i]) < 1.0f) ++cx_cnt;
      if (std::abs(dy[j] - dy[i]) < 1.0f) ++cy_cnt;
    }
    max_same_x = std::max(max_same_x, cx_cnt);
    max_same_y = std::max(max_same_y, cy_cnt);
  }
  if ((n - max_same_x) < 2u || (n - max_same_y) < 2u) {
    return solve_affine_6dof(dx, dy, cx, cy, n, H_out);
  }

  double mx_d = 0.0, my_d = 0.0, mx_c = 0.0, my_c = 0.0;
  for (uint32_t i = 0u; i < n; ++i) {
    mx_d += dx[i]; my_d += dy[i]; mx_c += cx[i]; my_c += cy[i];
  }
  const double inv_n = 1.0 / static_cast<double>(n);
  mx_d *= inv_n; my_d *= inv_n; mx_c *= inv_n; my_c *= inv_n;

  double sd = 0.0, sc = 0.0;
  for (uint32_t i = 0u; i < n; ++i) {
    sd += std::sqrt((dx[i] - mx_d) * (dx[i] - mx_d) + (dy[i] - my_d) * (dy[i] - my_d));
    sc += std::sqrt((cx[i] - mx_c) * (cx[i] - mx_c) + (cy[i] - my_c) * (cy[i] - my_c));
  }
  sd = (sd > 1e-6) ? (1.41421356237 * static_cast<double>(n) / sd) : 1.0;
  sc = (sc > 1e-6) ? (1.41421356237 * static_cast<double>(n) / sc) : 1.0;

  double ATA[8][9] = {};
  for (uint32_t i = 0u; i < n; ++i) {
    const double X = (dx[i] - mx_d) * sd;
    const double Y = (dy[i] - my_d) * sd;
    const double u = (cx[i] - mx_c) * sc;
    const double v = (cy[i] - my_c) * sc;
    const double r0[9] = {X, Y, 1.0, 0.0, 0.0, 0.0, -u * X, -u * Y, -u};
    const double r1[9] = {0.0, 0.0, 0.0, X, Y, 1.0, -v * X, -v * Y, -v};
    for (int r = 0; r < 8; ++r) {
      for (int c = 0; c < 8; ++c) {
        ATA[r][c] += r0[r] * r0[c] + r1[r] * r1[c];
      }
      ATA[r][8] += -(r0[r] * r0[8] + r1[r] * r1[8]);
    }
  }

  for (int col = 0; col < 8; ++col) {
    int piv = col;
    double best = std::abs(ATA[col][col]);
    for (int r = col + 1; r < 8; ++r) {
      if (std::abs(ATA[r][col]) > best) { best = std::abs(ATA[r][col]); piv = r; }
    }
    if (best < 1e-11) return false;
    if (piv != col) {
      for (int c = col; c < 9; ++c) std::swap(ATA[col][c], ATA[piv][c]);
    }
    const double inv_p = 1.0 / ATA[col][col];
    for (int c = col; c < 9; ++c) ATA[col][c] *= inv_p;
    for (int r = 0; r < 8; ++r) {
      if (r == col) continue;
      const double f = ATA[r][col];
      for (int c = col; c < 9; ++c) ATA[r][c] -= f * ATA[col][c];
    }
  }

  const double Hn[9] = {
      ATA[0][8], ATA[1][8], ATA[2][8],
      ATA[3][8], ATA[4][8], ATA[5][8],
      ATA[6][8], ATA[7][8], 1.0};
  const double Hd[9] = {
      Hn[0] * sd, Hn[1] * sd, Hn[2] - sd * (Hn[0] * mx_d + Hn[1] * my_d),
      Hn[3] * sd, Hn[4] * sd, Hn[5] - sd * (Hn[3] * mx_d + Hn[4] * my_d),
      Hn[6] * sd, Hn[7] * sd, Hn[8] - sd * (Hn[6] * mx_d + Hn[7] * my_d)};
  const double inv_sc = 1.0 / sc;
  H_out[0] = inv_sc * Hd[0] + mx_c * Hd[6];
  H_out[1] = inv_sc * Hd[1] + mx_c * Hd[7];
  H_out[2] = inv_sc * Hd[2] + mx_c * Hd[8];
  H_out[3] = inv_sc * Hd[3] + my_c * Hd[6];
  H_out[4] = inv_sc * Hd[4] + my_c * Hd[7];
  H_out[5] = inv_sc * Hd[5] + my_c * Hd[8];
  H_out[6] = Hd[6];
  H_out[7] = Hd[7];
  H_out[8] = Hd[8];
  return true;
}

static inline float bilerp_q12_norm(
    const uint16_t *lin_q12, uint32_t w, uint32_t h, float u, float v) noexcept {
  const float max_u = static_cast<float>(w - 1u) - 1e-4f;
  const float max_v = static_cast<float>(h - 1u) - 1e-4f;
  u = (u >= 0.0f) ? ((u <= max_u) ? u : max_u) : 0.0f;
  v = (v >= 0.0f) ? ((v <= max_v) ? v : max_v) : 0.0f;
  const uint32_t x0 = std::min<uint32_t>(static_cast<uint32_t>(u), w - 2u);
  const uint32_t y0 = std::min<uint32_t>(static_cast<uint32_t>(v), h - 2u);
  const float fx = u - static_cast<float>(x0);
  const float fy = v - static_cast<float>(y0);
  const uint16_t *r0 = lin_q12 + static_cast<size_t>(y0) * w + x0;
  const uint16_t *r1 = r0 + w;
  const float row0 = (1.0f - fx) * static_cast<float>(r0[0]) + fx * static_cast<float>(r0[1]);
  const float row1 = (1.0f - fx) * static_cast<float>(r1[0]) + fx * static_cast<float>(r1[1]);
  return ((1.0f - fy) * row0 + fy * row1) * (1.0f / 4096.0f);
}

// The denominator is affine. Its extrema on a tile occur at the corners.
// Test the entire sampling footprint, including the two-pixel visibility inset.
static inline bool projectable_tile(const double H[9], double x, double y) noexcept {
  const auto d = [&](double u, double v) { return H[6] * u + H[7] * v + H[8]; };
  const double a = d(x, y), b = d(x + 64, y), c = d(x, y + 64), e = d(x + 64, y + 64);
  if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c) || !std::isfinite(e)) return false;
  return (a > 1e-9 && b > 1e-9 && c > 1e-9 && e > 1e-9) ||
         (a < -1e-9 && b < -1e-9 && c < -1e-9 && e < -1e-9);
}

static inline void project_disp_raw(
    const double H[9], float X, float Y, float &out_u, float &out_v) noexcept {
  const double d = H[6] * X + H[7] * Y + H[8];
  if (!std::isfinite(d) || std::abs(d) <= 1e-9) {
    // Keep isolated registration probes outside every supported camera.
    out_u = out_v = -32768.f;
    return;
  }
  const double inv_d = 1.0 / d;
  out_u = static_cast<float>((H[0] * X + H[1] * Y + H[2]) * inv_d);
  out_v = static_cast<float>((H[3] * X + H[4] * Y + H[5]) * inv_d);
}

static inline void project_disp_mesh(
    const double H[9], const float res_dx[kNumHubs], const float res_dy[kNumHubs],
    float X, float Y, float &out_u, float &out_v) noexcept {
  project_disp_raw(H, X, Y, out_u, out_v);
  const float max_fu = static_cast<float>(kHubsX - 1u) - 1e-4f;
  const float max_fv = static_cast<float>(kHubsY - 1u) - 1e-4f;
  const float raw_fu = (X - 64.0f) * (1.0f / 128.0f);
  const float raw_fv = (Y - 64.0f) * (1.0f / 128.0f);
  const float fu = (raw_fu >= 0.0f) ? ((raw_fu <= max_fu) ? raw_fu : max_fu) : 0.0f;
  const float fv = (raw_fv >= 0.0f) ? ((raw_fv <= max_fv) ? raw_fv : max_fv) : 0.0f;
  const uint32_t u0 = static_cast<uint32_t>(fu);
  const uint32_t v0 = static_cast<uint32_t>(fv);
  const float tx = fu - static_cast<float>(u0);
  const float ty = fv - static_cast<float>(v0);

  const uint32_t i00 = v0 * kHubsX + u0;
  const uint32_t i10 = i00 + 1u;
  const uint32_t i01 = i00 + kHubsX;
  const uint32_t i11 = i01 + 1u;

  const float rx = (1.0f - ty) * ((1.0f - tx) * res_dx[i00] + tx * res_dx[i10]) +
                   ty * ((1.0f - tx) * res_dx[i01] + tx * res_dx[i11]);
  const float ry = (1.0f - ty) * ((1.0f - tx) * res_dy[i00] + tx * res_dy[i10]) +
                   ty * ((1.0f - tx) * res_dy[i01] + tx * res_dy[i11]);
  out_u += rx;
  out_v += ry;
}

static bool refine_bullseye_fullres(
    const uint16_t *lin_q12, uint32_t full_w, uint32_t full_h,
    float &cx, float &cy, float &io_rad_full,
    float &out_lblack, float &out_lwhite,
    bool low_contrast_blur, int extra_search_px = 0,
    bool allow_7of8_rays = false,
    bool *out_near_7of8 = nullptr) noexcept {
  const float rad_full = io_rad_full;
  if (!(rad_full >= 2.0f && rad_full <= 4096.0f) || !std::isfinite(cx) || !std::isfinite(cy)) return false;
  const int fw = static_cast<int>(full_w);
  const int fh = static_cast<int>(full_h);
  const bool small_scale = (rad_full <= 5.5f) && !low_contrast_blur;
  const int r_win_cap = (extra_search_px == 0 && !low_contrast_blur) ? 14 : 24;
  const int r_win_def = std::clamp(static_cast<int>(std::ceil(rad_full * 0.42f)), 1, r_win_cap);
  const int r_win_raw = (extra_search_px > 0 && extra_search_px <= 2)
      ? extra_search_px
      : std::max(extra_search_px, r_win_def);
  const int r_win = small_scale
      ? std::min(r_win_raw, std::max(2, static_cast<int>(std::ceil(rad_full * (extra_search_px > 0 ? 1.15f : 0.70f)))))
      : r_win_raw;
  const int r_mom = small_scale ? 1 : std::clamp(static_cast<int>(std::ceil(rad_full * 0.30f)), 1, 14);
  const int min_margin = std::max(3, static_cast<int>(std::ceil(rad_full * 0.90f)));
  if (cx < static_cast<float>(min_margin) || cy < static_cast<float>(min_margin) ||
      cx >= static_cast<float>(fw - min_margin) ||
      cy >= static_cast<float>(fh - min_margin)) {
    return false;
  }
  const int ix0 = std::clamp(static_cast<int>(fast_round_i32(cx)), 2, fw - 3);
  const int iy0 = std::clamp(static_cast<int>(fast_round_i32(cy)), 2, fh - 3);

  float l_min = 1e9f;
  float best_ring_diff = -1e9f;
  int min_d2_tie = 1 << 28;
  int min_x = ix0, min_y = iy0;
  const int d_ring = std::clamp(static_cast<int>(fast_round_i32(rad_full * 0.48f)), 1, 4);
  const int y_lo = std::max(d_ring + 1, iy0 - r_win), y_hi = std::min(fh - d_ring - 2, iy0 + r_win);
  const int x_lo = std::max(d_ring + 1, ix0 - r_win), x_hi = std::min(fw - d_ring - 2, ix0 + r_win);
  const int r_win2 = r_win * r_win;

  for (int yy = y_lo; yy <= y_hi; ++yy) {
    const int dy = yy - iy0;
    const uint16_t *row = lin_q12 + static_cast<size_t>(yy) * full_w;
    for (int xx = x_lo; xx <= x_hi; ++xx) {
      const int dx = xx - ix0;
      const int d2 = dx * dx + dy * dy;
      if (d2 > r_win2) continue;
      const float c_v = static_cast<float>(row[xx]) * (1.0f / 4096.0f);
      if (small_scale || low_contrast_blur) {
        if (c_v > 0.65f) continue;
        const uint16_t *r_up = row - static_cast<ptrdiff_t>(d_ring) * full_w;
        const uint16_t *r_dn = row + static_cast<ptrdiff_t>(d_ring) * full_w;
        const uint32_t sum8 =
            static_cast<uint32_t>(r_up[xx - d_ring]) + static_cast<uint32_t>(r_up[xx]) + static_cast<uint32_t>(r_up[xx + d_ring]) +
            static_cast<uint32_t>(row[xx - d_ring])                                    + static_cast<uint32_t>(row[xx + d_ring]) +
            static_cast<uint32_t>(r_dn[xx - d_ring]) + static_cast<uint32_t>(r_dn[xx]) + static_cast<uint32_t>(r_dn[xx + d_ring]);
        const float r_avg  = static_cast<float>(sum8) * (0.125f / 4096.0f);
        const float r_diff = r_avg - c_v;
        if (r_diff > best_ring_diff) {
          best_ring_diff = r_diff;
          l_min = c_v;
          min_x = xx;
          min_y = yy;
        }
      } else {
        if (c_v + (1.5f / 4096.0f) < l_min ||
            (c_v <= l_min + (1.5f / 4096.0f) && d2 < min_d2_tie)) {
          if (c_v < l_min) l_min = c_v;
          min_d2_tie = d2;
          min_x = xx;
          min_y = yy;
        }
      }
    }
  }
  if (l_min > 0.65f ||
      ((small_scale || low_contrast_blur) && best_ring_diff < (low_contrast_blur ? 0.012f : 0.030f))) {
    return false;
  }

  const float init_thr = (small_scale || low_contrast_blur)
      ? std::min(0.62f, l_min + 0.45f * best_ring_diff)
      : std::min(0.66f, l_min + 0.14f);
  float ccx = static_cast<float>(min_x);
  float ccy = static_cast<float>(min_y);
  const int r_mom2 = r_mom * r_mom + 1;
  const int n_cpasses = small_scale ? 1 : 2;
  for (int cp = 0; cp < n_cpasses; ++cp) {
    const int cx_i = std::clamp(static_cast<int>(fast_round_i32(ccx)), 1, fw - 2);
    const int cy_i = std::clamp(static_cast<int>(fast_round_i32(ccy)), 1, fh - 2);
    double sw = 0.0, sx = 0.0, sy = 0.0;
    const int my_lo = std::max(1, cy_i - r_mom), my_hi = std::min(fh - 2, cy_i + r_mom);
    const int mx_lo = std::max(1, cx_i - r_mom), mx_hi = std::min(fw - 2, cx_i + r_mom);
    for (int yy = my_lo; yy <= my_hi; ++yy) {
      const int dy = yy - cy_i;
      const uint16_t *row = lin_q12 + static_cast<size_t>(yy) * full_w;
      for (int xx = mx_lo; xx <= mx_hi; ++xx) {
        const int dx = xx - cx_i;
        if (dx * dx + dy * dy > r_mom2) continue;
        const float wgt = init_thr - static_cast<float>(row[xx]) * (1.0f / 4096.0f);
        if (wgt > 0.0f) {
          const double w2 = static_cast<double>(wgt * wgt);
          sw += w2;
          sx += w2 * static_cast<double>(xx);
          sy += w2 * static_cast<double>(yy);
        }
      }
    }
    if (sw > 1e-9) {
      ccx = static_cast<float>(sx / sw);
      ccy = static_cast<float>(sy / sw);
    }
  }

  static constexpr float kDirX[8] = {1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f};
  static constexpr float kDirY[8] = {0.0f, 0.70710678f, 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f};

  float ray_mid_v[8], ray_out_v[8], ray_rmid[8];
  float sum_mid = 0.0f, sum_out = 0.0f, sum_rmid = 0.0f;
  const float r_scan0 = std::max(0.95f, rad_full * 0.20f);
  const float r_scan1 = std::max(2.45f, rad_full * 1.28f);
  const float rise_min = low_contrast_blur ? 0.014f : 0.045f;

  for (int k = 0; k < 8; ++k) {
    float vals[13], rrs[13];
    int n_samp = 0;
    float best_v = -1e9f;
    float argmax_r = 0.50f * rad_full;
    for (int s = 0; s < 13; ++s) {
      const float rr = r_scan0 + (r_scan1 - r_scan0) * (static_cast<float>(s) * (1.0f / 12.0f));
      const float u = ccx + kDirX[k] * rr;
      const float v = ccy + kDirY[k] * rr;
      if (u < 1.0f || v < 1.0f ||
          u >= static_cast<float>(full_w - 2u) || v >= static_cast<float>(full_h - 2u)) {
        if (n_samp >= 5 && (best_v - l_min) >= rise_min) break;
        return false;
      }
      const float val = bilerp_q12_norm(lin_q12, full_w, full_h, u, v);
      if (s >= 2 && (best_v - l_min) >= rise_min &&
          val <= l_min + 0.38f * (best_v - l_min)) {
        break;
      }
      vals[n_samp] = val;
      rrs[n_samp]  = rr;
      ++n_samp;
      if (val > best_v) { best_v = val; argmax_r = rr; }
    }
    if (n_samp == 0 || best_v - l_min < (low_contrast_blur ? 0.012f : 0.025f)) return false;

    const float p_thr = l_min + 0.65f * (best_v - l_min);
    float rw_sum = 0.0f, rr_sum = 0.0f;
    for (int s = 0; s < n_samp; ++s) {
      const float wgt = vals[s] - p_thr;
      if (wgt > 0.0f) {
        rw_sum += wgt;
        rr_sum += wgt * rrs[s];
      }
    }
    const float best_r = (rw_sum > 1e-6f) ? (rr_sum / rw_sum) : argmax_r;
    const float mid_v  = best_v;

    const float r_out1 = best_r * (low_contrast_blur ? 1.46f : 1.56f);
    const float r_out2 = best_r * (low_contrast_blur ? 1.56f : 1.66f);
    const float uo = ccx + kDirX[k] * r_out2;
    const float vo = ccy + kDirY[k] * r_out2;
    if (uo < 1.0f || vo < 1.0f ||
        uo >= static_cast<float>(full_w - 2u) || vo >= static_cast<float>(full_h - 2u)) {
      return false;
    }
    const float out_v = 0.5f * (
        bilerp_q12_norm(lin_q12, full_w, full_h, uo, vo) +
        bilerp_q12_norm(lin_q12, full_w, full_h, ccx + kDirX[k] * r_out1, ccy + kDirY[k] * r_out1));
    ray_mid_v[k] = mid_v;
    ray_out_v[k] = out_v;
    ray_rmid[k]  = best_r;
    sum_mid  += mid_v;
    sum_out  += out_v;
    sum_rmid += best_r;
  }

  float pair_r[4];
  int k_maj = 0;
  float max_pair = 0.0f, min_pair = 1e9f;
  for (int k = 0; k < 4; ++k) {
    const float r_a = ray_rmid[k], r_b = ray_rmid[k + 4];
    if (std::max(r_a, r_b) > 1.48f * std::min(r_a, r_b) + 0.65f) return false;
    pair_r[k] = 0.5f * (r_a + r_b);
    if (pair_r[k] > max_pair) { max_pair = pair_r[k]; k_maj = k; }
    if (pair_r[k] < min_pair) { min_pair = pair_r[k]; }
  }
  const int k_perp = (k_maj + 2) & 3;
  const int k_d1   = (k_maj + 1) & 3;
  const int k_d2   = (k_maj + 3) & 3;
  const float diag_min = std::min(pair_r[k_d1], pair_r[k_d2]);
  const float diag_max = std::max(pair_r[k_d1], pair_r[k_d2]);
  const bool is_tilted_ellipse =
      (!low_contrast_blur) &&
      (max_pair >= 1.24f * std::max(0.8f, min_pair)) &&
      (max_pair <= 2.85f * std::max(0.8f, min_pair)) &&
      (pair_r[k_perp] <= diag_min + 0.25f) &&
      (diag_max <= max_pair + 0.25f) &&
      (diag_max <= 1.38f * std::max(0.8f, diag_min) + 0.35f) &&
      (pair_r[k_perp] <= 0.85f * max_pair);

  const bool relaxed = (rad_full <= 4.5f) || low_contrast_blur || (extra_search_px > 0) || allow_7of8_rays || is_tilted_ellipse;
  const float mean_mid = sum_mid * 0.125f;
  const float mean_out = sum_out * 0.125f;
  const float contrast = mean_mid - l_min;
  if (contrast < (low_contrast_blur ? 0.014f : ((rad_full <= 4.5f) ? 0.038f : 0.052f)) ||
      (mean_mid - mean_out) < (low_contrast_blur ? 0.11f : (relaxed ? 0.28f : 0.40f)) * contrast) {
    return false;
  }

  if (is_tilted_ellipse && !allow_7of8_rays && extra_search_px == 0 && rad_full > 4.5f) {
    if ((ray_mid_v[k_maj] - l_min < 0.42f * contrast) ||
        (ray_mid_v[k_maj + 4] - l_min < 0.42f * contrast) ||
        (ray_mid_v[k_maj] - ray_out_v[k_maj] < 0.20f * contrast) ||
        (ray_mid_v[k_maj + 4] - ray_out_v[k_maj + 4] < 0.20f * contrast)) {
      return false;
    }
  }

  int good_in = 0, good_out = 0;
  const float in_thr_mul  = is_tilted_ellipse ? 0.26f : (relaxed ? 0.30f : 0.44f);
  const float out_thr_mul = low_contrast_blur ? 0.08f : (is_tilted_ellipse ? 0.14f : (relaxed ? 0.16f : 0.24f));
  for (int k = 0; k < 8; ++k) {
    if (ray_mid_v[k] - l_min >= in_thr_mul * contrast) ++good_in;
    if (ray_mid_v[k] - ray_out_v[k] >= out_thr_mul * contrast) ++good_out;
  }
  const int req_in  = is_tilted_ellipse ? 6 : (relaxed ? 7 : 8);
  const int req_out = low_contrast_blur ? 4 : (is_tilted_ellipse ? 6 : (relaxed ? 7 : 8));
  if (good_in < req_in || good_out < req_out) {
    if (out_near_7of8 != nullptr && !allow_7of8_rays && !low_contrast_blur &&
        good_in >= 6 && good_out >= 6) {
      *out_near_7of8 = true;
    }
    return false;
  }

  const float meas_rad = 2.02f * (sum_rmid * 0.125f);
  if (extra_search_px == 0 && !low_contrast_blur &&
      (meas_rad < 0.36f * rad_full || meas_rad > 1.85f * rad_full)) {
    return false;
  }
  cx = ccx;
  cy = ccy;
  io_rad_full = meas_rad;
  out_lblack = 0.5f * (l_min + mean_out);
  out_lwhite = mean_mid;
  return true;
}

static void detect_bullseyes_on_plane(
    const uint16_t *plane, uint32_t pw, uint32_t ph, float scale_to_full,
    const uint16_t *full_lin_q12, uint32_t full_w, uint32_t full_h,
    bool blob_fallback,
    uint32_t *integ_ring32,
    ContinuousPhase1Scratch &p1, uint32_t &io_num_cands,
    bool allow_7of8_rays = false,
    bool fine_si0_only = false,
    uint32_t *io_saved_7of8 = nullptr) noexcept {
  if (pw < 24u || ph < 24u) return;

  auto peak_gt = [](const RawPeak &a, const RawPeak &b) noexcept -> bool {
    if (a.d_in != b.d_in) return a.d_in > b.d_in;
    if (a.by != b.by) return a.by < b.by;
    return a.bx < b.bx;
  };

  // Fast integral-free path for full-res micro-bullseye si=0 (r1=0, r2=1, r3=3):
  // Exact same m_core, m_mid (8 neighbors >> 3), and m_out (7x7 - 3x3), zero 2MP integral build!
  if (fine_si0_only && !blob_fallback) {
    if (pw <= 10u || ph <= 10u) return;
    constexpr float inv_a1  = 1.0f / 4096.0f;
    constexpr float inv_mid = 1.0f / (4096.0f * 8.0f);
    constexpr float inv_out = 1.0f / (4096.0f * 40.0f);
    uint32_t num_raw = 0u;
    for (int y = 5; y < static_cast<int>(ph) - 5; y += 2) {
      const uint16_t *AIRGAP_RESTRICT row0 = plane + static_cast<size_t>(y) * pw;
      const uint16_t *AIRGAP_RESTRICT row1 = row0 + pw;
      for (int x = 5; x < static_cast<int>(pw) - 5; x += 2) {
        const uint16_t c00 = row0[x];
        if (c00 > 2662u) continue;
        int bx = x, by = y;
        uint16_t bv = c00;
        const uint16_t c10 = row0[x + 1];
        const uint16_t c01 = row1[x];
        const uint16_t c11 = row1[x + 1];
        if (c10 < bv) { bv = c10; bx = x + 1; }
        if (c01 < bv) { bv = c01; bx = x;     by = y + 1; }
        if (c11 < bv) { bv = c11; bx = x + 1; by = y + 1; }
        if (bx < 4 || by < 4 || bx >= static_cast<int>(pw) - 4 || by >= static_cast<int>(ph) - 4) continue;
        const uint16_t *AIRGAP_RESTRICT brow = plane + static_cast<size_t>(by) * pw;
        const ptrdiff_t spw = static_cast<ptrdiff_t>(pw);
        const uint32_t n_w = brow[bx - 1], n_e = brow[bx + 1];
        const uint32_t n_n = brow[bx - spw], n_s = brow[bx + spw];
        if (bv > n_w || bv > n_e || bv > n_n || bv > n_s) continue;

        // At r2=1 px, at least one opposite pair must be bright (+120) and the other pair >= bv + 40:
        const uint32_t min_we = std::min(n_w, n_e);
        const uint32_t min_ns = std::min(n_n, n_s);
        if (std::max(min_we, min_ns) < static_cast<uint32_t>(bv) + 120u ||
            std::min(min_we, min_ns) < static_cast<uint32_t>(bv) + 36u) {
          continue;
        }

        const uint32_t ring8 =
            n_w + n_e + n_n + n_s +
            brow[bx - spw - 1] + brow[bx - spw + 1] +
            brow[bx + spw - 1] + brow[bx + spw + 1];
        if (ring8 < 8u * static_cast<uint32_t>(bv) + 721u) continue;

        // Outer black ring at r3=3: require >=3 of 4 outer cardinal pixels to drop below mid_avg - 56:
        const uint32_t mid_avg = ring8 >> 3u;
        const uint32_t o_thr = (mid_avg > 56u) ? (mid_avg - 56u) : 0u;
        const int o_dark =
            (brow[bx - 3] <= o_thr ? 1 : 0) +
            (brow[bx + 3] <= o_thr ? 1 : 0) +
            (brow[bx - 3 * spw] <= o_thr ? 1 : 0) +
            (brow[bx + 3 * spw] <= o_thr ? 1 : 0);
        if (o_dark < 3) continue;

        uint32_t s3_q12 = 0u;
        for (int dy = -3; dy <= 3; ++dy) {
          const uint16_t *AIRGAP_RESTRICT r7 = brow + dy * spw + (bx - 3);
          s3_q12 += static_cast<uint32_t>(r7[0]) + r7[1] + r7[2] + r7[3] + r7[4] + r7[5] + r7[6];
        }
        const uint32_t s2_q12 = ring8 + static_cast<uint32_t>(bv);
        const float m_core = static_cast<float>(bv) * inv_a1;
        const float m_mid  = static_cast<float>(ring8) * inv_mid;
        const float m_out  = static_cast<float>(s3_q12 - s2_q12) * inv_out;
        if (m_mid - m_out < 0.016f) continue;
        if (num_raw < 1024u) {
          p1.raw_peaks[num_raw++] = RawPeak{
              static_cast<uint16_t>(bx), static_cast<uint16_t>(by), 3u, 0u, m_mid - m_core};
        }
      }
    }
    if (num_raw > 120u) {
      std::nth_element(p1.raw_peaks, p1.raw_peaks + 120u, p1.raw_peaks + num_raw, peak_gt);
      num_raw = 120u;
    }
    std::sort(p1.raw_peaks, p1.raw_peaks + num_raw, peak_gt);
    for (uint32_t pi = 0u; pi < num_raw; ++pi) {
      const RawPeak &pk = p1.raw_peaks[pi];
      float full_cx = (static_cast<float>(pk.bx) + 0.5f) * scale_to_full;
      float full_cy = (static_cast<float>(pk.by) + 0.5f) * scale_to_full;
      float full_rad = 3.0f * scale_to_full;
      float lb = 0.0f, lw = 0.0f;
      if (refine_bullseye_fullres(
              full_lin_q12, full_w, full_h, full_cx, full_cy, full_rad, lb, lw, false, 0, allow_7of8_rays)) {
        if (io_num_cands < 512u) {
          const float ctr = std::max(0.01f, lw - lb);
          const float rank_sc = ctr * ctr * std::sqrt(std::min(full_rad, 24.0f));
          p1.cands[io_num_cands++] = BullCand{full_cx, full_cy, full_rad, rank_sc, lb, lw};
        }
      }
    }
    return;
  }

  const uint32_t stride = pw + 1u;
  static constexpr int kR1[6] = {0, 0, 1, 1, 2, 3};
  static constexpr int kR2[6] = {1, 2, 2, 3, 5, 7};
  static constexpr int kR3[6] = {3, 3, 3, 5, 8, 10};
  // Keep r1=0 (1x1 micro-core: si=0,1) strictly separate from r1=1 (3x3 core: si=2) so 1-px data/noise dips never crowd out 3x3 bullseye cores!
  static constexpr int kBktIdx[6] = {0, 0, 1, 2, 3, 4};

  struct ScaleCfg {
    int r1, r2, r3, bkt;
    float inv_a1, inv_mid, inv_out, min_din, min_dout;
  };
  ScaleCfg scfgs[6];
  int n_sc = 0;
  int max_r3 = 0;
  for (int si = 0; si < 6; ++si) {
    if (si == 0 && scale_to_full > 2.5f) continue;
    if (scale_to_full < 1.5f && si >= 3) continue;
    if (scale_to_full >= 1.8f && scale_to_full <= 2.2f &&
        si >= ((static_cast<uint64_t>(full_w) * static_cast<uint64_t>(full_h) > 1150000ULL) ? 4 : 5)) continue;
    if (scale_to_full > 6.0f && si >= 5) continue;
    if (blob_fallback && static_cast<float>(kR3[si]) * scale_to_full > 12.5f) continue;
    if (blob_fallback && scale_to_full >= 1.8f && scale_to_full <= 2.2f && full_w * full_h > 960000u && si >= 3) continue;

    const int r1 = kR1[si], r2 = kR2[si], r3 = kR3[si];
    const int margin = r3 + 2;
    if (static_cast<int>(pw) <= 2 * margin || static_cast<int>(ph) <= 2 * margin) continue;

    const float a1 = static_cast<float>((2 * r1 + 1) * (2 * r1 + 1));
    const float a2 = static_cast<float>((2 * r2 + 1) * (2 * r2 + 1));
    const float a3 = static_cast<float>((2 * r3 + 1) * (2 * r3 + 1));
    scfgs[n_sc++] = ScaleCfg{
        r1, r2, r3, kBktIdx[si],
        1.0f / (4096.0f * a1),
        1.0f / (4096.0f * (a2 - a1)),
        1.0f / (4096.0f * (a3 - a2)),
        blob_fallback ? 0.011f : ((si == 0) ? 0.022f : 0.036f),
        blob_fallback ? 0.0055f : ((si == 0) ? 0.016f : 0.024f)};
    if (r3 > max_r3) max_r3 = r3;
  }
  if (n_sc == 0) return;

  std::memset(integ_ring32, 0, stride * sizeof(uint32_t));
  uint32_t next_iy = 1u;

  auto advance_integral_to = [&](uint32_t target_iy) noexcept {
    while (next_iy <= target_iy && next_iy <= ph) {
      const uint16_t *AIRGAP_RESTRICT srow = plane + static_cast<size_t>(next_iy - 1u) * pw;
      const uint32_t *AIRGAP_RESTRICT prow = integ_ring32 + static_cast<size_t>((next_iy - 1u) & 31u) * stride;
      uint32_t *AIRGAP_RESTRICT drow = integ_ring32 + static_cast<size_t>(next_iy & 31u) * stride;
      uint32_t row_acc = 0u;
      drow[0] = 0u;
#if defined(AIRGAP_WASM_SCAN)
      // Eight Q12 samples sum to at most 32768. Inclusive prefix
      // sums therefore fit unsigned halfwords before adding the carry.
      uint32_t x = 0;
      const auto zero = wasm_i32x4_splat(0);
      for (; x + 8 <= pw; x += 8) {
        auto v = wasm_v128_load(srow+x);
        v = wasm_i16x8_add(v,wasm_i16x8_shuffle(zero,v,7,8,9,10,11,12,13,14));
        v = wasm_i16x8_add(v,wasm_i16x8_shuffle(zero,v,6,7,8,9,10,11,12,13));
        v = wasm_i16x8_add(v,wasm_i16x8_shuffle(zero,v,4,5,6,7,8,9,10,11));
        const auto carry = wasm_i32x4_splat(row_acc);
        const auto lo = wasm_i32x4_add(wasm_u32x4_extend_low_u16x8(v),carry);
        const auto hi = wasm_i32x4_add(wasm_u32x4_extend_high_u16x8(v),carry);
        wasm_v128_store(drow+x+1,wasm_i32x4_add(lo,wasm_v128_load(prow+x+1)));
        wasm_v128_store(drow+x+5,wasm_i32x4_add(hi,wasm_v128_load(prow+x+5)));
        row_acc += wasm_u16x8_extract_lane(v,7);
      }
      for (; x < pw; ++x) {
#else
      for (uint32_t x = 0u; x < pw; ++x) {
#endif
        row_acc += static_cast<uint32_t>(srow[x]);
        drow[x + 1u] = prow[x + 1u] + row_acc;
      }
      ++next_iy;
    }
  };

  auto box_sum_q12 = [&](int x0, int y0, int x1, int y1) noexcept -> uint32_t {
    const uint32_t *ry0 = integ_ring32 + static_cast<size_t>(static_cast<uint32_t>(y0) & 31u) * stride;
    const uint32_t *ry1 = integ_ring32 + static_cast<size_t>(static_cast<uint32_t>(y1) & 31u) * stride;
    return ry1[x1] - ry0[x1] - ry1[x0] + ry0[x0];
  };

  const bool hi_mp = (static_cast<uint64_t>(full_w) * static_cast<uint64_t>(full_h) > 1150000ULL);
  const uint32_t per_bkt_keep  = blob_fallback ? (hi_mp ? 32u : 48u) : 128u;
  const uint32_t empty_bkt_cap = blob_fallback ? (hi_mp ? 12u : 18u) : (hi_mp ? ((scale_to_full <= 2.2f) ? 8u : 12u) : 28u);

  constexpr uint32_t kBucketCap = 512u; // 5 * 512 = 2560 (streaming top-K ratchet: zero spatial truncation!)
  uint32_t num_raw_b[5] = {};
  float bkt_floor[5] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
  for (int k = 0; k < n_sc; ++k) {
    const int b = scfgs[k].bkt;
    if (bkt_floor[b] == 0.0f || scfgs[k].min_din < bkt_floor[b]) bkt_floor[b] = scfgs[k].min_din;
  }

  auto push_bucket_peak = [&](uint32_t b, uint16_t bx_u, uint16_t by_u, uint16_t r3_u, float din) noexcept {
    RawPeak *bkt = p1.raw_peaks + b * kBucketCap;
    bkt[num_raw_b[b]++] = RawPeak{bx_u, by_u, r3_u, 0u, din};
    if (num_raw_b[b] == kBucketCap) {
      // Only the pivot is in sorted position. The retained prefix can be unordered.
      RawPeak *const cutoff = bkt + (per_bkt_keep - 1u);
      std::nth_element(bkt, cutoff, bkt + kBucketCap, peak_gt);
      bkt_floor[b] = cutoff->d_in;
      num_raw_b[b] = per_bkt_keep;
    }
  };

  const int min_m = scfgs[0].r3 + 2;
  const ptrdiff_t spw = static_cast<ptrdiff_t>(pw);

  for (int y = min_m; y < static_cast<int>(ph) - min_m; y += 2) {
    const uint32_t need_iy = static_cast<uint32_t>(std::min<int>(static_cast<int>(ph), y + max_r3 + 2));
    advance_integral_to(need_iy);

    const uint16_t *AIRGAP_RESTRICT row0 = plane + static_cast<size_t>(y) * pw;
    const uint16_t *AIRGAP_RESTRICT row1 = row0 + pw;
#if defined(AIRGAP_WASM_SCAN)
    const int limit = int(pw) - min_m;
    int next = min_m, block = 0;
    unsigned pending = 0, bottom = 0;
    while (next < limit || pending) {
      if (!pending) {
        // Overlap two cells on the final load if needed. All loads
        // (including horizontal neighbours) stay inside the row.
        const int skip = next + 8 >= int(pw) ? 4 : 0;
        block = next - skip;
        next = block + 8;
        // Four adjacent 2x2 cells. The low two bits encode raster
        // order, so equal Q12 intensities pick the original first pixel.
        const auto a = wasm_v128_load(row0+block);
        const auto b = wasm_v128_load(row1+block);
        const auto lower = wasm_u16x8_lt(b,a);
        const auto m = wasm_u16x8_min(a,b);
        const auto tag = wasm_v128_or(wasm_i16x8_const(0,1,0,1,0,1,0,1),
                                     wasm_v128_and(lower,wasm_i16x8_splat(2)));
        const auto key = wasm_v128_or(wasm_i16x8_shl(m,2),tag);
        const auto sibling = wasm_i16x8_shuffle(key,key,1,0,3,2,5,4,7,6);
        const auto outer = [](const uint16_t* row, const uint16_t* side) {
          return wasm_u16x8_min(wasm_v128_load(side),
              wasm_u16x8_min(wasm_v128_load(row-1),wasm_v128_load(row+1)));
        };
        const auto neighbour = wasm_v128_bitselect(outer(row1+block,row1+block+spw),
                                                   outer(row0+block,row0+block-spw),lower);
        const auto keep = wasm_v128_and(wasm_u16x8_lt(key,sibling),
            wasm_u16x8_le(m,wasm_u16x8_min(neighbour,wasm_i16x8_splat(2662))));
        bottom = wasm_i16x8_bitmask(lower);
        pending = wasm_i16x8_bitmask(keep) & (0xffu << skip);
        if (next > limit) pending &= (1u << ((limit-block+1)&~1)) - 1u;
        if (!pending) continue;
      }
      const int j = std::countr_zero(pending);
      pending &= pending-1;
      const int bx = block+j;
      const int by = y + ((bottom>>j)&1);
      const uint32_t bv = plane[size_t(by)*pw+bx];
#else
    for (int x = min_m; x < static_cast<int>(pw) - min_m; x += 2) {
      const uint32_t c00 = row0[x];
      const uint32_t c10 = row0[x + 1];
      const uint32_t c01 = row1[x];
      const uint32_t c11 = row1[x + 1];
      const bool r0_pick1 = (c10 < c00);
      const uint32_t min0 = r0_pick1 ? c10 : c00;
      const int      x0_m = x + static_cast<int>(r0_pick1);
      const bool r1_pick1 = (c11 < c01);
      const uint32_t min1 = r1_pick1 ? c11 : c01;
      const int      x1_m = x + static_cast<int>(r1_pick1);
      const bool pick_r1  = (min1 < min0);
      const uint32_t bv   = pick_r1 ? min1 : min0;
      if (bv > 2662u) continue;
      const int bx = pick_r1 ? x1_m : x0_m;
      const int by = y + static_cast<int>(pick_r1);
      const uint16_t *AIRGAP_RESTRICT brow = plane + static_cast<size_t>(by) * pw;
      const int non_min =
          static_cast<int>(bv > brow[bx - 1]) |
          static_cast<int>(bv > brow[bx + 1]) |
          static_cast<int>(bv > brow[bx - spw]) |
          static_cast<int>(bv > brow[bx + spw]);
      if (non_min != 0) continue;

#endif
#if defined(AIRGAP_WASM_SCAN)
      // On the interior the common camera passes use contiguous
      // scales. Share their boxes, preserving the exact scalar order
      // of the threshold tests and per-bucket inserts.
      const bool half = n_sc == 4 && scfgs[0].r2 == 1 && max_r3 == 5;
      const bool coarse = (n_sc == 4 || n_sc == 5) && scfgs[0].r2 == 2 &&
                          scfgs[0].r1 == 0 && scfgs[3].r3 == 8;
      if ((half || coarse) && bx > max_r3 && by > max_r3 &&
          bx+max_r3+1 < int(pw) && by+max_r3+1 < int(ph)) {
        const auto box = [&](int r) {
          return box_sum_q12(bx-r, by-r, bx+r+1, by+r+1);
        };
        const uint32_t s1 = box(1), s2 = box(2), s3 = box(3);
        if (half) {
          // Reject all four scales at once using their exact inner
          // contrasts. Scales 0 and 1 share a bucket and center.
          const auto sums = wasm_i32x4_make(bv,s1,s2,s3);
          const auto core = wasm_i32x4_shuffle(sums,sums,0,0,1,1);
          const auto mid = wasm_i32x4_shuffle(sums,sums,1,2,2,3);
          const auto center = wasm_f32x4_mul(wasm_f32x4_convert_i32x4(core),
              wasm_f32x4_const(1.f/4096,1.f/4096,1.f/36864,1.f/36864));
          const auto ring = wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_sub(mid,core)),
              wasm_f32x4_const(1.f/32768,1.f/98304,1.f/65536,1.f/163840));
          const auto delta = wasm_f32x4_sub(ring,center);
          const auto floors = wasm_f32x4_make(bkt_floor[0],bkt_floor[0],bkt_floor[1],bkt_floor[2]);
          const auto threshold = wasm_f32x4_max(floors,wasm_f32x4_make(
              scfgs[0].min_din,scfgs[1].min_din,scfgs[2].min_din,scfgs[3].min_din));
          const auto admissible = wasm_v128_and(wasm_f32x4_ge(delta,threshold),
              wasm_f32x4_ge(wasm_f32x4_sub(wasm_f32x4_splat(1.0f),center),threshold));
          if (!wasm_v128_any_true(admissible)) continue;
          const auto sums3 = wasm_i32x4_make(s3,s3,s3,box(5));
          const auto outer = wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_sub(sums3,mid)),
              wasm_f32x4_const(1.f/163840,1.f/98304,1.f/98304,1.f/294912));
          const auto accept = wasm_v128_and(admissible,wasm_f32x4_ge(
              wasm_f32x4_sub(ring,outer),wasm_f32x4_make(
                  scfgs[0].min_dout,scfgs[1].min_dout,scfgs[2].min_dout,scfgs[3].min_dout)));
          const int winners = wasm_i32x4_bitmask(accept);
          if (winners & 4) push_bucket_peak(1,bx,by,3,wasm_f32x4_extract_lane(delta,2));
          if (winners & 8) push_bucket_peak(2,bx,by,5,wasm_f32x4_extract_lane(delta,3));
          if (winners & 3) {
            const auto scores = wasm_v128_and(delta,accept);
            push_bucket_peak(0,bx,by,3,std::max(wasm_f32x4_extract_lane(scores,0),
                                               wasm_f32x4_extract_lane(scores,1)));
          }
          continue;
        }
        float best = -1.0f;
        const auto test = [&](int si, uint32_t core, uint32_t mid, uint32_t outer)
            __attribute__((always_inline)) {
          const auto &sc = scfgs[si - 1];
          const int bin = kBktIdx[si];
          const float center = float(core) * sc.inv_a1;
          const float ring = float(mid-core) * sc.inv_mid;
          const float delta = ring-center;
          const float floor = std::max(sc.min_din, bkt_floor[bin]);
          if ((delta < floor) | (1.0f-center < floor)) return;
          if (bin == 0 && delta <= best) return;
          if (si >= 3) outer = box(kR3[si]);
          if (ring - float(outer-mid) * sc.inv_out < sc.min_dout) return;
          if (bin == 0) best = delta;
          else push_bucket_peak(bin, bx, by, kR3[si], delta);
        };
        test(1, bv, s2, s3);
        test(2, s1, s2, s3);
        test(3, s1, s3, 0);
        test(4, s2, box(5), 0);
        if (n_sc == 5) test(5, s3, box(7), 0);
        if (best > 0.0f) push_bucket_peak(0u, bx, by, 3u, best);
        continue;
      }
#endif
      uint32_t bcache[11];
      uint32_t bmask = 1u;
      bcache[0] = bv;
      auto get_box = [&](int r) noexcept -> uint32_t {
        const uint32_t bit = 1u << static_cast<uint32_t>(r);
        if ((bmask & bit) == 0u) {
          bcache[r] = box_sum_q12(bx - r, by - r, bx + r + 1, by + r + 1);
          bmask |= bit;
        }
        return bcache[r];
      };

      float best_b0_din = -1.0f;
      for (int k = 0; k < n_sc; ++k) {
        const ScaleCfg &sc = scfgs[k];
        const int m = sc.r3 + 1;
        if (bx < m || by < m || bx >= static_cast<int>(pw) - m || by >= static_cast<int>(ph) - m) continue;

        const float thr_din = std::max(sc.min_din, bkt_floor[sc.bkt]);
        const uint32_t s1_q12 = get_box(sc.r1);
        const float m_core = static_cast<float>(s1_q12) * sc.inv_a1;
        if (1.0f - m_core < thr_din) continue;
        const uint32_t s2_q12 = get_box(sc.r2);
        const float m_mid  = static_cast<float>(s2_q12 - s1_q12) * sc.inv_mid;
        const float d_in   = m_mid - m_core;
        if (d_in < thr_din) continue;
        if (sc.bkt == 0 && d_in <= best_b0_din) continue;

        const uint32_t s3_q12 = get_box(sc.r3);
        const float m_out = static_cast<float>(s3_q12 - s2_q12) * sc.inv_out;
        if (m_mid - m_out < sc.min_dout) continue;

        if (sc.bkt == 0) {
          best_b0_din = d_in;
        } else {
          push_bucket_peak(static_cast<uint32_t>(sc.bkt),
                           static_cast<uint16_t>(bx), static_cast<uint16_t>(by),
                           static_cast<uint16_t>(sc.r3), d_in);
        }
      }
      if (best_b0_din > 0.0f) {
        push_bucket_peak(0u, static_cast<uint16_t>(bx), static_cast<uint16_t>(by), 3u, best_b0_din);
      }
    }
  }

  const uint16_t sc_tag = static_cast<uint16_t>(fast_round_i32(scale_to_full));

  for (uint32_t b = 0u; b < 5u; ++b) {
    RawPeak *bkt = p1.raw_peaks + b * kBucketCap;
    uint32_t nr = num_raw_b[b];
    if (nr == 0u) continue;
    if (nr > per_bkt_keep) {
      std::nth_element(bkt, bkt + per_bkt_keep, bkt + nr, peak_gt);
      nr = per_bkt_keep;
    }
    std::sort(bkt, bkt + nr, peak_gt);

    uint32_t bkt_acc = 0u;
    for (uint32_t pi = 0u; pi < nr; ++pi) {
      if (pi == empty_bkt_cap && bkt_acc == 0u) break;
      const RawPeak &pk = bkt[pi];
      float full_cx = (static_cast<float>(pk.bx) + 0.5f) * scale_to_full;
      float full_cy = (static_cast<float>(pk.by) + 0.5f) * scale_to_full;
      float full_rad = static_cast<float>(pk.r3) * scale_to_full;
      float lb = 0.0f, lw = 0.0f;
      bool near_7of8 = false;
      if (refine_bullseye_fullres(
              full_lin_q12, full_w, full_h, full_cx, full_cy, full_rad, lb, lw,
              blob_fallback, 0, allow_7of8_rays,
              (io_saved_7of8 != nullptr && !allow_7of8_rays && !blob_fallback) ? &near_7of8 : nullptr)) {
        ++bkt_acc;
        if (io_num_cands < 512u) {
          const float ctr = std::max(0.01f, lw - lb);
          const float rank_sc = ctr * ctr * std::sqrt(std::min(full_rad, 24.0f));
          p1.cands[io_num_cands++] = BullCand{full_cx, full_cy, full_rad, rank_sc, lb, lw};
        }
      } else if (near_7of8 && *io_saved_7of8 < 64u) {
        RawPeak sv = pk;
        sv.pad = sc_tag;
        p1.raw_peaks[3840u + (*io_saved_7of8)++] = sv;
      }
    }
  }
}

static void dedup_candidates(ContinuousPhase1Scratch &p1, uint32_t &io_num_cands) noexcept {
  std::sort(p1.cands, p1.cands + io_num_cands, [](const BullCand &a, const BullCand &b) noexcept {
    if (a.score != b.score) return a.score > b.score;
    if (a.cy != b.cy) return a.cy < b.cy;
    return a.cx < b.cx;
  });
  uint32_t nd = 0u;
  for (uint32_t i = 0u; i < io_num_cands; ++i) {
    const BullCand &c = p1.cands[i];
    bool dup = false;
    for (uint32_t k = 0u; k < nd; ++k) {
      const float rk = p1.dedup_tmp[k].rad;
      if (std::max(c.rad, rk) > 1.75f * std::min(c.rad, rk)) continue;
      const float r_m = std::min(c.rad, rk);
      const float min_d2 = std::max(9.0f, r_m * r_m * 1.35f);
      const float dx = c.cx - p1.dedup_tmp[k].cx;
      const float dy = c.cy - p1.dedup_tmp[k].cy;
      if (dx * dx + dy * dy < min_d2) { dup = true; break; }
    }
    if (!dup) {
      p1.dedup_tmp[nd++] = c;
      if (nd >= 192u) break;
    }
  }
  std::memcpy(p1.cands, p1.dedup_tmp, nd * sizeof(BullCand));
  io_num_cands = nd;
}

static void diffuse_hub_residuals(
    ContinuousTransientHdr &tr, uint32_t num_idx,
    const double H[9], float out_dx[kNumHubs], float out_dy[kNumHubs]) noexcept {
  std::memset(tr.hub_detected, 0, sizeof(tr.hub_detected));
  std::memset(out_dx, 0, kNumHubs * sizeof(float));
  std::memset(out_dy, 0, kNumHubs * sizeof(float));

  for (uint32_t i = 0u; i < num_idx; ++i) {
    const IndexedHub &ih = tr.idx_nodes[i];
    float px = 0.0f, py = 0.0f;
    project_disp_raw(H, static_cast<float>(64 + 128 * ih.u), static_cast<float>(64 + 128 * ih.v), px, py);
    const uint32_t hidx = static_cast<uint32_t>(ih.v) * kHubsX + static_cast<uint32_t>(ih.u);
    tr.hub_detected[hidx] = 1u;
    out_dx[hidx] = ih.cx - px;
    out_dy[hidx] = ih.cy - py;
  }
  for (uint32_t hv = 0u; hv < kHubsY; ++hv) {
    for (uint32_t hu = 0u; hu < kHubsX; ++hu) {
      const uint32_t hidx = hv * kHubsX + hu;
      if (tr.hub_detected[hidx]) continue;
      float num_x = 0.0f, num_y = 0.0f, den = 0.0f;
      for (uint32_t i = 0u; i < num_idx; ++i) {
        const IndexedHub &ih = tr.idx_nodes[i];
        const float du = static_cast<float>(static_cast<int>(hu) - ih.u);
        const float dv = static_cast<float>(static_cast<int>(hv) - ih.v);
        const float d2 = du * du + dv * dv;
        const float wgt = 1.0f / (d2 * d2 + 0.5f);
        const uint32_t src = static_cast<uint32_t>(ih.v) * kHubsX + static_cast<uint32_t>(ih.u);
        num_x += wgt * out_dx[src];
        num_y += wgt * out_dy[src];
        den   += wgt;
      }
      if (den > 0.0f) {
        out_dx[hidx] = num_x / den;
        out_dy[hidx] = num_y / den;
      }
    }
  }
}

// Median-relative tight DLT outlier pruner: removes clipped border / false bullseye matches at close-up scale
// (e.g., 83.5 px/tile where rad_est*0.72 reaches ~15 px) while preserving smooth radial barrel distortion.
AIRGAP_NOINLINE static void prune_homography_outliers(
    IndexedHub *nodes,
    float *fdx,
    float *fdy,
    float *fcx,
    float *fcy,
    uint32_t &io_n,
    double H[9]) noexcept {
  if (io_n < 5u || io_n > 128u) return;
  float err2s[128];
  float sorted_e[128];
  double old_mse = 0.0;
  float max_e2 = 0.0f;
  for (uint32_t i = 0u; i < io_n; ++i) {
    const float X = static_cast<float>(64 + 128 * nodes[i].u);
    const float Y = static_cast<float>(64 + 128 * nodes[i].v);
    float pu = 0.0f, pv = 0.0f;
    project_disp_raw(H, X, Y, pu, pv);
    const float dx = pu - nodes[i].cx, dy = pv - nodes[i].cy;
    const float e2 = dx * dx + dy * dy;
    err2s[i] = e2;
    old_mse += static_cast<double>(e2);
    if (e2 > max_e2) max_e2 = e2;
  }
  if (max_e2 <= 2.6f * 2.6f) return;
  old_mse /= static_cast<double>(io_n);
  for (uint32_t i = 0u; i < io_n; ++i) sorted_e[i] = std::sqrt(err2s[i]);
  const uint32_t mid = io_n >> 1u;
  std::nth_element(sorted_e, sorted_e + mid, sorted_e + io_n);
  const float thr = std::max(2.6f, 2.8f * sorted_e[mid] + 0.75f);
  const float thr2 = thr * thr;
  if (max_e2 <= thr2) return;

  uint8_t keep_mask[128] = {};
  uint32_t n_keep = 0u;
  int min_u = 99, max_u = -99, min_v = 99, max_v = -99;
  for (uint32_t i = 0u; i < io_n; ++i) {
    if (err2s[i] <= thr2) {
      keep_mask[i] = 1u;
      fdx[n_keep] = static_cast<float>(64 + 128 * nodes[i].u);
      fdy[n_keep] = static_cast<float>(64 + 128 * nodes[i].v);
      fcx[n_keep] = nodes[i].cx;
      fcy[n_keep] = nodes[i].cy;
      min_u = std::min<int>(min_u, nodes[i].u);
      max_u = std::max<int>(max_u, nodes[i].u);
      min_v = std::min<int>(min_v, nodes[i].v);
      max_v = std::max<int>(max_v, nodes[i].v);
      ++n_keep;
    }
  }
  if (n_keep < 4u || n_keep == io_n || max_u == min_u || max_v == min_v) return;

  double H_new[9] = {};
  if (!solve_homography_dlt(fdx, fdy, fcx, fcy, n_keep, H_new)) return;

  double new_mse = 0.0;
  for (uint32_t i = 0u; i < n_keep; ++i) {
    float pu = 0.0f, pv = 0.0f;
    project_disp_raw(H_new, fdx[i], fdy[i], pu, pv);
    const double dx = static_cast<double>(pu - fcx[i]);
    const double dy = static_cast<double>(pv - fcy[i]);
    new_mse += dx * dx + dy * dy;
  }
  new_mse /= static_cast<double>(n_keep);
  if (new_mse < old_mse) {
    uint32_t w_idx = 0u;
    for (uint32_t i = 0u; i < io_n; ++i) {
      if (keep_mask[i]) {
        if (w_idx != i) nodes[w_idx] = nodes[i];
        ++w_idx;
      }
    }
    std::memcpy(H, H_new, sizeof(H_new));
    io_n = n_keep;
  }
}

static bool try_lock_tracked_lattice(
    const uint16_t *lin_q12, uint32_t w, uint32_t h,
    ContinuousPersistent &ps, ContinuousTransientHdr &tr,
    uint32_t &out_num_idx, double &out_rms_px) noexcept {
  const float rad_est = std::clamp(ps.est_px_per_tile * 0.25f, 2.2f, 56.0f);
  const int pan_win   = std::clamp(static_cast<int>(std::ceil(ps.est_px_per_tile * 0.42f)), 8, 40);
  const float em = rad_est * 0.90f + 3.0f;

  uint32_t n_in = 0u;
  double H_cand[9] = {};
  for (int allow_fast2 = 1; allow_fast2 >= 0; --allow_fast2) {
    uint32_t n_fit = 0u;
    int min_u = 99, max_u = -99, min_v = 99, max_v = -99;
    float shift_x = 0.0f, shift_y = 0.0f;
    bool have_shift = false;

    for (uint32_t hv = 0u; hv < kHubsY; ++hv) {
      for (uint32_t hu = 0u; hu < kHubsX; ++hu) {
        const float X = static_cast<float>(64u + 128u * hu);
        const float Y = static_cast<float>(64u + 128u * hv);
        float px = 0.0f, py = 0.0f;
        project_disp_mesh(ps.H, ps.hub_res_dx, ps.hub_res_dy, X, Y, px, py);
        if (!std::isfinite(px) || !std::isfinite(py)) continue;
        const float pred_x = px + shift_x;
        const float pred_y = py + shift_y;
        if (pred_x < em || pred_y < em ||
            pred_x >= static_cast<float>(w) - em || pred_y >= static_cast<float>(h) - em) {
          continue;
        }
        float lb = 0.0f, lw = 0.0f;
        float tx = pred_x, ty = pred_y;
        float r_tr = rad_est;
        bool ok = false;
        if (rad_est >= 5.0f && ((allow_fast2 != 0 && (ps.last_num_idx >= 64u || have_shift)) || n_fit >= 4u)) {
          ok = refine_bullseye_fullres(lin_q12, w, h, tx, ty, r_tr, lb, lw, ps.last_used_blob, 2);
        }
        if (!ok) {
          tx = pred_x; ty = pred_y; r_tr = rad_est;
          ok = refine_bullseye_fullres(lin_q12, w, h, tx, ty, r_tr, lb, lw, ps.last_used_blob, pan_win);
        }
        if (!ok && have_shift &&
            px >= em && py >= em && px < static_cast<float>(w) - em && py < static_cast<float>(h) - em) {
          tx = px; ty = py; r_tr = rad_est;
          ok = refine_bullseye_fullres(lin_q12, w, h, tx, ty, r_tr, lb, lw, ps.last_used_blob, pan_win);
        }
        if (ok && n_fit < 128u) {
          const float dx_obs = tx - px;
          const float dy_obs = ty - py;
          if (!have_shift) {
            shift_x = dx_obs;
            shift_y = dy_obs;
            have_shift = true;
          } else {
            shift_x = 0.70f * shift_x + 0.30f * dx_obs;
            shift_y = 0.70f * shift_y + 0.30f * dy_obs;
          }
          IndexedHub ih{};
          ih.u = static_cast<int16_t>(hu);
          ih.v = static_cast<int16_t>(hv);
          ih.cx = tx;
          ih.cy = ty;
          ih.l_black = lb;
          ih.l_white = lw;
          tr.idx_nodes[n_fit] = ih;
          tr.fit_dx[n_fit] = X;
          tr.fit_dy[n_fit] = Y;
          tr.fit_cx[n_fit] = tx;
          tr.fit_cy[n_fit] = ty;
          ++n_fit;
          min_u = std::min<int>(min_u, ih.u); max_u = std::max<int>(max_u, ih.u);
          min_v = std::min<int>(min_v, ih.v); max_v = std::max<int>(max_v, ih.v);
        }
      }
    }
    if (n_fit < 3u || max_u == min_u || max_v == min_v) {
      if (allow_fast2 == 1 && ps.last_num_idx >= 85u) continue;
      return false;
    }

    const bool fit_ok = (n_fit == 3u)
        ? solve_affine_6dof(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_fit, H_cand)
        : solve_homography_dlt(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_fit, H_cand);
    if (!fit_ok) {
      if (allow_fast2 == 1 && ps.last_num_idx >= 85u) continue;
      return false;
    }

    n_in = 0u;
    min_u = 99; max_u = -99; min_v = 99; max_v = -99;
    const float in_tol = std::max(2.6f, rad_est * 0.65f);
    for (uint32_t i = 0u; i < n_fit; ++i) {
      const IndexedHub &ih = tr.idx_nodes[i];
      const float X = static_cast<float>(64 + 128 * ih.u);
      const float Y = static_cast<float>(64 + 128 * ih.v);
      float pu = 0.0f, pv = 0.0f;
      project_disp_raw(H_cand, X, Y, pu, pv);
      if (std::hypot(pu - ih.cx, pv - ih.cy) < in_tol) {
        tr.clean_nodes[n_in] = ih;
        tr.fit_dx[n_in] = X;
        tr.fit_dy[n_in] = Y;
        tr.fit_cx[n_in] = ih.cx;
        tr.fit_cy[n_in] = ih.cy;
        ++n_in;
        min_u = std::min<int>(min_u, ih.u); max_u = std::max<int>(max_u, ih.u);
        min_v = std::min<int>(min_v, ih.v); max_v = std::max<int>(max_v, ih.v);
      }
    }
    if (n_in < 3u || max_u == min_u || max_v == min_v) {
      if (allow_fast2 == 1 && ps.last_num_idx >= 85u) continue;
      return false;
    }
    if (n_in != n_fit) {
      const bool refit_ok = (n_in == 3u)
          ? solve_affine_6dof(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_in, H_cand)
          : solve_homography_dlt(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_in, H_cand);
      if (!refit_ok) {
        if (allow_fast2 == 1 && ps.last_num_idx >= 85u) continue;
        return false;
      }
    }
    if (allow_fast2 == 1 && ps.last_num_idx >= 85u && n_in < 64u) {
      continue;
    }
    break;
  }

  std::memcpy(tr.idx_nodes, tr.clean_nodes, n_in * sizeof(IndexedHub));
  prune_homography_outliers(tr.idx_nodes, tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_in, H_cand);
  diffuse_hub_residuals(tr, n_in, H_cand, tr.hub_res_dx, tr.hub_res_dy);

  auto estimate_tile_px = [&](uint32_t count) noexcept -> float {
    float mX = 0.0f, mY = 0.0f;
    for (uint32_t i = 0u; i < count; ++i) {
      mX += static_cast<float>(64 + 128 * tr.idx_nodes[i].u);
      mY += static_cast<float>(64 + 128 * tr.idx_nodes[i].v);
    }
    mX /= static_cast<float>(count);
    mY /= static_cast<float>(count);
    float q0x, q0y, q1x, q1y, q2x, q2y;
    project_disp_mesh(H_cand, tr.hub_res_dx, tr.hub_res_dy, mX, mY, q0x, q0y);
    project_disp_mesh(H_cand, tr.hub_res_dx, tr.hub_res_dy, mX + 64.0f, mY, q1x, q1y);
    project_disp_mesh(H_cand, tr.hub_res_dx, tr.hub_res_dy, mX, mY + 64.0f, q2x, q2y);
    return 0.5f * (std::hypot(q1x - q0x, q1y - q0y) + std::hypot(q2x - q0x, q2y - q0y));
  };

  const float est_tile_mid = estimate_tile_px(n_in);
  if (est_tile_mid >= 6.0f && est_tile_mid <= 260.0f &&
      (n_in < 88u || std::abs(est_tile_mid - ps.est_px_per_tile) > 0.035f * ps.est_px_per_tile)) {
    std::memset(tr.hub_detected, 0, sizeof(tr.hub_detected));
    for (uint32_t i = 0u; i < n_in; ++i) {
      const uint32_t hidx = static_cast<uint32_t>(tr.idx_nodes[i].v) * kHubsX +
                            static_cast<uint32_t>(tr.idx_nodes[i].u);
      if (hidx < kNumHubs) tr.hub_detected[hidx] = 1u;
    }
    const float rad_new = std::clamp(est_tile_mid * 0.25f, 2.2f, 56.0f);
    const float em_new  = rad_new * 0.90f + 3.0f;
    const int comp_win  = std::clamp(static_cast<int>(std::ceil(est_tile_mid * 0.34f)), 6, 30);
    const float tol_new = std::max(2.7f, rad_new * 0.72f);
    uint32_t n_ext = n_in;

    for (uint32_t i = 0u; i < n_in; ++i) {
      tr.fit_dx[i] = static_cast<float>(64 + 128 * tr.idx_nodes[i].u);
      tr.fit_dy[i] = static_cast<float>(64 + 128 * tr.idx_nodes[i].v);
      tr.fit_cx[i] = tr.idx_nodes[i].cx;
      tr.fit_cy[i] = tr.idx_nodes[i].cy;
    }

    for (uint32_t hv = 0u; hv < kHubsY; ++hv) {
      for (uint32_t hu = 0u; hu < kHubsX; ++hu) {
        const uint32_t hidx = hv * kHubsX + hu;
        if (tr.hub_detected[hidx]) continue;
        const float X = static_cast<float>(64u + 128u * hu);
        const float Y = static_cast<float>(64u + 128u * hv);
        float px = 0.0f, py = 0.0f;
        project_disp_mesh(H_cand, tr.hub_res_dx, tr.hub_res_dy, X, Y, px, py);
        if (!std::isfinite(px) || !std::isfinite(py)) continue;
        if (px < em_new || py < em_new ||
            px >= static_cast<float>(w) - em_new || py >= static_cast<float>(h) - em_new) {
          continue;
        }
        float lb = 0.0f, lw = 0.0f;
        float tx = px, ty = py, r_tr = rad_new;
        if (refine_bullseye_fullres(lin_q12, w, h, tx, ty, r_tr, lb, lw, ps.last_used_blob, comp_win) &&
            std::hypot(tx - px, ty - py) < tol_new && n_ext < 128u) {
          IndexedHub ih{};
          ih.u = static_cast<int16_t>(hu);
          ih.v = static_cast<int16_t>(hv);
          ih.cx = tx;
          ih.cy = ty;
          ih.l_black = lb;
          ih.l_white = lw;
          tr.idx_nodes[n_ext] = ih;
          tr.fit_dx[n_ext] = X;
          tr.fit_dy[n_ext] = Y;
          tr.fit_cx[n_ext] = tx;
          tr.fit_cy[n_ext] = ty;
          ++n_ext;
        }
      }
    }

    if (n_ext > n_in) {
      double H_ext[9] = {};
      if (solve_homography_dlt(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_ext, H_ext)) {
        uint32_t n_in2 = 0u;
        int min_u2 = 99, max_u2 = -99, min_v2 = 99, max_v2 = -99;
        const float in_tol2 = std::max(2.7f, rad_new * 0.68f);
        for (uint32_t i = 0u; i < n_ext; ++i) {
          const IndexedHub &ih = tr.idx_nodes[i];
          const float X = static_cast<float>(64 + 128 * ih.u);
          const float Y = static_cast<float>(64 + 128 * ih.v);
          float pu = 0.0f, pv = 0.0f;
          project_disp_raw(H_ext, X, Y, pu, pv);
          if (std::hypot(pu - ih.cx, pv - ih.cy) < in_tol2) {
            tr.clean_nodes[n_in2] = ih;
            tr.fit_dx[n_in2] = X;
            tr.fit_dy[n_in2] = Y;
            tr.fit_cx[n_in2] = ih.cx;
            tr.fit_cy[n_in2] = ih.cy;
            ++n_in2;
            min_u2 = std::min<int>(min_u2, ih.u); max_u2 = std::max<int>(max_u2, ih.u);
            min_v2 = std::min<int>(min_v2, ih.v); max_v2 = std::max<int>(max_v2, ih.v);
          }
        }
        if (n_in2 > n_in && max_u2 > min_u2 && max_v2 > min_v2) {
          bool ok2 = true;
          if (n_in2 != n_ext) {
            ok2 = (n_in2 == 3u)
                ? solve_affine_6dof(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_in2, H_ext)
                : solve_homography_dlt(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_in2, H_ext);
          }
          if (ok2) {
            std::memcpy(H_cand, H_ext, sizeof(H_cand));
            std::memcpy(tr.idx_nodes, tr.clean_nodes, n_in2 * sizeof(IndexedHub));
            n_in = n_in2;
            prune_homography_outliers(tr.idx_nodes, tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_in, H_cand);
            diffuse_hub_residuals(tr, n_in, H_cand, tr.hub_res_dx, tr.hub_res_dy);
          }
        }
      }
    }
  }

  float corr_sum = 0.0f, sq_sum = 0.0f;
  uint32_t vnodes = 0u;
  double rms_sq = 0.0;
  for (uint32_t i = 0u; i < n_in; ++i) {
    const IndexedHub &ih = tr.idx_nodes[i];
    const float Xc = static_cast<float>(64 + 128 * ih.u);
    const float Yc = static_cast<float>(64 + 128 * ih.v);
    float rpx = 0.0f, rpy = 0.0f;
    project_disp_raw(H_cand, Xc, Yc, rpx, rpy);
    rms_sq += static_cast<double>((ih.cx - rpx) * (ih.cx - rpx) + (ih.cy - rpy) * (ih.cy - rpy));

    const float mid = 0.5f * (ih.l_black + ih.l_white);
    const float hr  = std::max(0.02f, 0.5f * (ih.l_white - ih.l_black));
    const int8_t *code = kLatticeTables.static_coord_signs[static_cast<uint32_t>(ih.v) * kHubsX + static_cast<uint32_t>(ih.u)];
    bool ib = true;
    float l_obs[8];
    for (int k = 0; k < 8; ++k) {
      float cu = 0.0f, cv = 0.0f;
      project_disp_mesh(H_cand, tr.hub_res_dx, tr.hub_res_dy,
                        Xc + kLatticeTables.beacon_off_dx[k * 2],
                        Yc + kLatticeTables.beacon_off_dy[k * 2], cu, cv);
      if (!(cu >= 2.0f && cv >= 2.0f) ||
          cu >= static_cast<float>(w - 3u) || cv >= static_cast<float>(h - 3u)) {
        ib = false;
        break;
      }
      l_obs[k] = std::clamp((bilerp_q12_norm(lin_q12, w, h, cu, cv) - mid) / hr, -1.5f, +1.5f);
    }
    if (!ib) continue;
    for (int k = 0; k < 8; ++k) {
      corr_sum += l_obs[k] * static_cast<float>(code[k]);
      sq_sum   += l_obs[k] * l_obs[k];
    }
    ++vnodes;
  }
  if (vnodes < 3u || sq_sum < 1e-5f || (corr_sum / std::sqrt(sq_sum)) < 3.9f) return false;

  float mean_X = 0.0f, mean_Y = 0.0f;
  for (uint32_t i = 0u; i < n_in; ++i) {
    mean_X += static_cast<float>(64 + 128 * tr.idx_nodes[i].u);
    mean_Y += static_cast<float>(64 + 128 * tr.idx_nodes[i].v);
  }
  mean_X /= static_cast<float>(n_in);
  mean_Y /= static_cast<float>(n_in);
  float p0x, p0y, p1x, p1y, p2x, p2y;
  project_disp_mesh(H_cand, tr.hub_res_dx, tr.hub_res_dy, mean_X, mean_Y, p0x, p0y);
  project_disp_mesh(H_cand, tr.hub_res_dx, tr.hub_res_dy, mean_X + 64.0f, mean_Y, p1x, p1y);
  project_disp_mesh(H_cand, tr.hub_res_dx, tr.hub_res_dy, mean_X, mean_Y + 64.0f, p2x, p2y);
  const float est_tile = 0.5f * (std::hypot(p1x - p0x, p1y - p0y) + std::hypot(p2x - p0x, p2y - p0y));
  if (!(est_tile >= 6.0f && est_tile <= 260.0f)) return false;
  const double cand_rms = std::sqrt(rms_sq / static_cast<double>(n_in));
  if (est_tile >= 32.0f && n_in <= 36u && cand_rms > 2.6) return false;

  std::memcpy(ps.H, H_cand, sizeof(H_cand));
  std::memcpy(ps.hub_res_dx, tr.hub_res_dx, sizeof(ps.hub_res_dx));
  std::memcpy(ps.hub_res_dy, tr.hub_res_dy, sizeof(ps.hub_res_dy));
  ps.est_px_per_tile = est_tile;
  out_num_idx = n_in;
  out_rms_px  = cand_rms;
  return true;
}

static bool assemble_and_index_lattice(
    const uint16_t *lin_q12, uint32_t w, uint32_t h,
    uint32_t num_cands, ContinuousPhase1Scratch &p1, ContinuousTransientHdr &tr,
    double H_out[9], float res_dx_out[kNumHubs], float res_dy_out[kNumHubs],
    float &out_est_tile, uint32_t &out_num_idx, double &out_rms_px,
    bool low_contrast_blur = false) noexcept {
  const uint32_t n = std::min<uint32_t>(num_cands, 160u);
  if (n < 4u) return false;

  uint32_t best_comp_len = 0u;
  float best_coord_score = -1e9f;
  int best_u0 = 0, best_v0 = 0, best_rot = 0;

  struct Nbr {
    uint32_t idx;
    float dx, dy, d;
  };

  uint8_t dead_seed[160] = {};
  const uint32_t max_seeds = std::min<uint32_t>(n, low_contrast_blur ? 14u : 20u);
  for (uint32_t s = 0u; s < max_seeds; ++s) {
    if (dead_seed[s]) continue;
    Nbr nbrs[14];
    uint32_t nn = 0u;
    const float r_s = p1.cands[s].rad;
    for (uint32_t j = 0u; j < n; ++j) {
      if (j == s) continue;
      const float r_j = p1.cands[j].rad;
      if (std::max(r_s, r_j) > 2.05f * std::min(r_s, r_j)) continue;
      const float dx = p1.cands[j].cx - p1.cands[s].cx;
      const float dy = p1.cands[j].cy - p1.cands[s].cy;
      const float d  = std::hypot(dx, dy);
      if (d < 2.8f * r_s || d > 15.0f * r_s) continue;
      if (nn < 14u) {
        nbrs[nn++] = Nbr{j, dx, dy, d};
      } else {
        uint32_t worst = 0u;
        for (uint32_t k = 1u; k < 14u; ++k) if (nbrs[k].d > nbrs[worst].d) worst = k;
        if (d < nbrs[worst].d) nbrs[worst] = Nbr{j, dx, dy, d};
      }
    }
    for (uint32_t ii = 1u; ii < nn; ++ii) {
      const Nbr key = nbrs[ii];
      uint32_t jj = ii;
      while (jj > 0u && (key.d < nbrs[jj - 1u].d || (key.d == nbrs[jj - 1u].d && key.idx < nbrs[jj - 1u].idx))) {
        nbrs[jj] = nbrs[jj - 1u];
        --jj;
      }
      nbrs[jj] = key;
    }
    if (nn < 2u) continue;

    auto is_harmonic_2x = [&](uint32_t idx_n) noexcept -> bool {
      const float hx = 0.5f * nbrs[idx_n].dx;
      const float hy = 0.5f * nbrs[idx_n].dy;
      const float tol2 = (0.24f * nbrs[idx_n].d) * (0.24f * nbrs[idx_n].d);
      for (uint32_t m = 0u; m < idx_n; ++m) {
        const float ex = nbrs[m].dx - hx;
        const float ey = nbrs[m].dy - hy;
        if (ex * ex + ey * ey <= tol2) return true;
      }
      return false;
    };

    bool found_good_comp = false;
    for (uint32_t a = 0u; a < std::min<uint32_t>(nn, 4u) && !found_good_comp; ++a) {
      if (is_harmonic_2x(a)) continue;
      for (uint32_t b = 0u; b < std::min<uint32_t>(nn, 8u) && !found_good_comp; ++b) {
        if (a == b || is_harmonic_2x(b)) continue;
        const float cross = nbrs[a].dx * nbrs[b].dy - nbrs[a].dy * nbrs[b].dx;
        const float dot   = nbrs[a].dx * nbrs[b].dx + nbrs[a].dy * nbrs[b].dy;
        const float prod  = nbrs[a].d * nbrs[b].d;
        if (cross <= 0.28f * prod) continue;
        if (std::abs(dot) > 0.65f * prod) continue;
        if (nbrs[b].d > 2.85f * nbrs[a].d || nbrs[a].d > 2.85f * nbrs[b].d) continue;

        bool sheared_diag = false;
        for (uint32_t m = 0u; m < nn; ++m) {
          if (m == a || m == b) continue;
          const float sx1 = nbrs[b].dx - nbrs[a].dx - nbrs[m].dx;
          const float sy1 = nbrs[b].dy - nbrs[a].dy - nbrs[m].dy;
          if (nbrs[m].d < 0.90f * std::max(nbrs[a].d, nbrs[b].d) &&
              (sx1 * sx1 + sy1 * sy1) < (0.22f * nbrs[m].d) * (0.22f * nbrs[m].d)) {
            sheared_diag = true;
            break;
          }
        }
        if (sheared_diag) continue;

        std::memset(p1.bfs_used, 0, n);
        uint32_t q_len = 0u;
        p1.q_bfs[q_len++] = RelNode{s, 0, 0, nbrs[a].dx, nbrs[a].dy, nbrs[b].dx, nbrs[b].dy};
        p1.bfs_used[s] = 1;

        // Local unit-step (|du|<=3, |dv|<=3) BFS: zero perspective row-skipping & zero inner-loop DLT overhead!
        for (uint32_t qi = 0u; qi < q_len; ++qi) {
          const RelNode cur = p1.q_bfs[qi];
          const float cx0 = p1.cands[cur.cid].cx;
          const float cy0 = p1.cands[cur.cid].cy;
          static constexpr int kLocalSteps[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
          for (int st_i = 0; st_i < 4; ++st_i) {
            const int sdu = kLocalSteps[st_i][0];
            const int sdv = kLocalSteps[st_i][1];
            const int t_du = static_cast<int>(cur.du) + sdu;
            const int t_dv = static_cast<int>(cur.dv) + sdv;
            if (std::abs(t_du) > 3 || std::abs(t_dv) > 3) continue;
            bool cell_taken = false;
            for (uint32_t k = 0u; k < q_len; ++k) {
              if (p1.q_bfs[k].du == t_du && p1.q_bfs[k].dv == t_dv) { cell_taken = true; break; }
            }
            if (cell_taken) continue;

            const float pred_x = cx0 + static_cast<float>(sdu) * cur.e_ux + static_cast<float>(sdv) * cur.e_vx;
            const float pred_y = cy0 + static_cast<float>(sdu) * cur.e_uy + static_cast<float>(sdv) * cur.e_vy;
            const float step_len = std::hypot(
                static_cast<float>(sdu) * cur.e_ux + static_cast<float>(sdv) * cur.e_vx,
                static_cast<float>(sdu) * cur.e_uy + static_cast<float>(sdv) * cur.e_vy);
            const float tol2 = (0.28f * step_len) * (0.28f * step_len);

            int best_j = -1;
            float best_d2 = tol2;
            for (uint32_t j = 0u; j < n; ++j) {
              if (p1.bfs_used[j]) continue;
              const float dx = p1.cands[j].cx - pred_x;
              const float dy = p1.cands[j].cy - pred_y;
              const float d2 = dx * dx + dy * dy;
              if (d2 < best_d2) { best_d2 = d2; best_j = static_cast<int>(j); }
            }
            if (best_j >= 0 && q_len < 64u) {
              p1.bfs_used[best_j] = 1;
              float n_eux = cur.e_ux, n_euy = cur.e_uy;
              float n_evx = cur.e_vx, n_evy = cur.e_vy;
              if (sdv == 0) {
                n_eux = 0.50f * cur.e_ux + 0.50f * ((p1.cands[best_j].cx - cx0) / static_cast<float>(sdu));
                n_euy = 0.50f * cur.e_uy + 0.50f * ((p1.cands[best_j].cy - cy0) / static_cast<float>(sdu));
              } else {
                n_evx = 0.50f * cur.e_vx + 0.50f * ((p1.cands[best_j].cx - cx0) / static_cast<float>(sdv));
                n_evy = 0.50f * cur.e_vy + 0.50f * ((p1.cands[best_j].cy - cy0) / static_cast<float>(sdv));
              }
              p1.q_bfs[q_len++] = RelNode{
                  static_cast<uint32_t>(best_j),
                  static_cast<int16_t>(t_du), static_cast<int16_t>(t_dv),
                  n_eux, n_euy, n_evx, n_evy};
            }
          }
        }

        if (q_len < 6u) {
          for (uint32_t qi = 0u; qi < q_len; ++qi) {
            const RelNode cur = p1.q_bfs[qi];
            const float cx0 = p1.cands[cur.cid].cx;
            const float cy0 = p1.cands[cur.cid].cy;
            static constexpr int kGapSteps[4][2] = {{2, 0}, {-2, 0}, {0, 2}, {0, -2}};
            for (int st_i = 0; st_i < 4; ++st_i) {
              const int sdu = kGapSteps[st_i][0], sdv = kGapSteps[st_i][1];
              const int t_du = static_cast<int>(cur.du) + sdu;
              const int t_dv = static_cast<int>(cur.dv) + sdv;
              if (std::abs(t_du) > 4 || std::abs(t_dv) > 4) continue;
              bool cell_taken = false;
              for (uint32_t k = 0u; k < q_len; ++k) {
                if (p1.q_bfs[k].du == t_du && p1.q_bfs[k].dv == t_dv) { cell_taken = true; break; }
              }
              if (cell_taken) continue;
              const float pred_x = cx0 + static_cast<float>(sdu) * cur.e_ux + static_cast<float>(sdv) * cur.e_vx;
              const float pred_y = cy0 + static_cast<float>(sdu) * cur.e_uy + static_cast<float>(sdv) * cur.e_vy;
              const float step_len = std::hypot(
                  static_cast<float>(sdu) * cur.e_ux + static_cast<float>(sdv) * cur.e_vx,
                  static_cast<float>(sdu) * cur.e_uy + static_cast<float>(sdv) * cur.e_vy);
              const float tol2 = (0.24f * step_len) * (0.24f * step_len);
              int best_j = -1;
              float best_d2 = tol2;
              for (uint32_t j = 0u; j < n; ++j) {
                if (p1.bfs_used[j]) continue;
                const float dx = p1.cands[j].cx - pred_x;
                const float dy = p1.cands[j].cy - pred_y;
                const float d2 = dx * dx + dy * dy;
                if (d2 < best_d2) { best_d2 = d2; best_j = static_cast<int>(j); }
              }
              if (best_j >= 0 && q_len < 64u) {
                p1.bfs_used[best_j] = 1;
                p1.q_bfs[q_len++] = RelNode{
                    static_cast<uint32_t>(best_j),
                    static_cast<int16_t>(t_du), static_cast<int16_t>(t_dv),
                    cur.e_ux, cur.e_uy, cur.e_vx, cur.e_vy};
              }
            }
          }
        }

        if (q_len < 4u) continue;
        int min_u = 999, max_u = -999, min_v = 999, max_v = -999;
        for (uint32_t i = 0u; i < q_len; ++i) {
          min_u = std::min<int>(min_u, p1.q_bfs[i].du); max_u = std::max<int>(max_u, p1.q_bfs[i].du);
          min_v = std::min<int>(min_v, p1.q_bfs[i].dv); max_v = std::max<int>(max_v, p1.q_bfs[i].dv);
        }
        if (max_u == min_u || max_v == min_v) continue;

        bool comp_matched = false;
        for (int rot = 0; rot < 4; ++rot) {
          int r_min_u = 999, r_max_u = -999, r_min_v = 999, r_max_v = -999;
          for (uint32_t i = 0u; i < q_len; ++i) {
            const RelNode &rn = p1.q_bfs[i];
            int ru = 0, rv = 0;
            float bux = 0.0f, buy = 0.0f, bvx = 0.0f, bvy = 0.0f;
            if (rot == 0) {
              ru = rn.du; rv = rn.dv; bux = rn.e_ux; buy = rn.e_uy; bvx = rn.e_vx; bvy = rn.e_vy;
            } else if (rot == 1) {
              ru = -rn.dv; rv = rn.du; bux = -rn.e_vx; buy = -rn.e_vy; bvx = rn.e_ux; bvy = rn.e_uy;
            } else if (rot == 2) {
              ru = -rn.du; rv = -rn.dv; bux = -rn.e_ux; buy = -rn.e_uy; bvx = -rn.e_vx; bvy = -rn.e_vy;
            } else {
              ru = rn.dv; rv = -rn.du; bux = rn.e_vx; buy = rn.e_vy; bvx = -rn.e_ux; bvy = -rn.e_uy;
            }
            p1.nobs[i].ru = static_cast<int16_t>(ru);
            p1.nobs[i].rv = static_cast<int16_t>(rv);
            p1.nobs[i].valid = 1u;
            r_min_u = std::min(r_min_u, ru); r_max_u = std::max(r_max_u, ru);
            r_min_v = std::min(r_min_v, rv); r_max_v = std::max(r_max_v, rv);

            const float mid = 0.5f * (p1.cands[rn.cid].l_black + p1.cands[rn.cid].l_white);
            const float half_rng = std::max(0.02f, 0.5f * (p1.cands[rn.cid].l_white - p1.cands[rn.cid].l_black));
            for (int k = 0; k < 8; ++k) {
              const float fdx = static_cast<float>(kLatticeTables.beacon_off_dx[k * 2]) * (1.0f / 128.0f);
              const float fdy = static_cast<float>(kLatticeTables.beacon_off_dy[k * 2]) * (1.0f / 128.0f);
              const float sx = p1.cands[rn.cid].cx + fdx * bux + fdy * bvx;
              const float sy = p1.cands[rn.cid].cy + fdx * buy + fdy * bvy;
              if (sx < 1.0f || sy < 1.0f ||
                  sx >= static_cast<float>(w - 2u) || sy >= static_cast<float>(h - 2u)) {
                p1.nobs[i].valid = 0u;
                break;
              }
              p1.nobs[i].obs[k] = std::clamp(
                  (bilerp_q12_norm(lin_q12, w, h, sx, sy) - mid) / half_rng, -1.5f, +1.5f);
            }
          }

          for (int u0 = -r_min_u - 1; u0 <= static_cast<int>(kHubsX) - 1 - r_max_u + 1; ++u0) {
            for (int v0 = -r_min_v - 1; v0 <= static_cast<int>(kHubsY) - 1 - r_max_v + 1; ++v0) {
              float corr_sum = 0.0f, mag_sum = 0.0f, sq_sum = 0.0f;
              uint32_t valid_nodes = 0u;
              for (uint32_t i = 0u; i < q_len; ++i) {
                if (!p1.nobs[i].valid) continue;
                const int uu = u0 + p1.nobs[i].ru;
                const int vv = v0 + p1.nobs[i].rv;
                if (uu < 0 || uu >= static_cast<int>(kHubsX) ||
                    vv < 0 || vv >= static_cast<int>(kHubsY)) continue;
                const int8_t *code = kLatticeTables.static_coord_signs[vv * kHubsX + uu];
                for (int k = 0; k < 8; ++k) {
                  const float ob = p1.nobs[i].obs[k];
                  corr_sum += ob * static_cast<float>(code[k]);
                  mag_sum  += std::abs(ob);
                  sq_sum   += ob * ob;
                }
                ++valid_nodes;
              }
              if (valid_nodes < 4u || mag_sum < 0.5f || sq_sum < 1e-5f) continue;
              const float norm_corr = corr_sum / mag_sum;
              const float z_sigma   = corr_sum / std::sqrt(sq_sum);
              const float total_sc  = norm_corr * std::sqrt(static_cast<float>(valid_nodes));
              const float min_norm  = (valid_nodes >= 12u) ? 0.20f : 0.55f;
              const float min_z     = (valid_nodes >= 12u) ? 5.25f : 4.75f;
              if (norm_corr >= min_norm && z_sigma >= min_z && total_sc > best_coord_score) {
                best_coord_score = total_sc;
                best_comp_len = q_len;
                std::memcpy(p1.best_comp, p1.q_bfs, q_len * sizeof(RelNode));
                best_u0 = u0;
                best_v0 = v0;
                best_rot = rot;
                comp_matched = true;
                if (norm_corr > 0.78f && valid_nodes >= 8u) found_good_comp = true;
              }
            }
          }
        }
        if (!comp_matched && q_len >= 12u) {
          for (uint32_t i = 0u; i < q_len; ++i) {
            if (std::abs(p1.q_bfs[i].du) <= 2 && std::abs(p1.q_bfs[i].dv) <= 2 && p1.q_bfs[i].cid < 160u) {
              dead_seed[p1.q_bfs[i].cid] = 1u;
            }
          }
          if (q_len >= 16u) break;
        }
      }
      if (dead_seed[s]) break;
    }
    if (best_coord_score > 2.4f && best_comp_len >= 10u) break;
  }

  if (best_comp_len < 4u || best_coord_score < 0.92f) return false;

  uint32_t n_fit = 0u;
  for (uint32_t i = 0u; i < best_comp_len; ++i) {
    const RelNode &rn = p1.best_comp[i];
    int ru = 0, rv = 0;
    if (best_rot == 0)      { ru = rn.du;  rv = rn.dv; }
    else if (best_rot == 1) { ru = -rn.dv; rv = rn.du; }
    else if (best_rot == 2) { ru = -rn.du; rv = -rn.dv; }
    else                    { ru = rn.dv;  rv = -rn.du; }
    const int uu = best_u0 + ru;
    const int vv = best_v0 + rv;
    if (uu < 0 || uu >= static_cast<int>(kHubsX) || vv < 0 || vv >= static_cast<int>(kHubsY)) continue;
    if (n_fit < 128u) {
      IndexedHub ih{};
      ih.u = static_cast<int16_t>(uu);
      ih.v = static_cast<int16_t>(vv);
      ih.cx = p1.cands[rn.cid].cx;
      ih.cy = p1.cands[rn.cid].cy;
      ih.l_black = p1.cands[rn.cid].l_black;
      ih.l_white = p1.cands[rn.cid].l_white;
      tr.idx_nodes[n_fit] = ih;
      tr.fit_dx[n_fit] = static_cast<float>(64 + 128 * uu);
      tr.fit_dy[n_fit] = static_cast<float>(64 + 128 * vv);
      tr.fit_cx[n_fit] = ih.cx;
      tr.fit_cy[n_fit] = ih.cy;
      ++n_fit;
    }
  }
  if (n_fit < 4u) return false;
  if (!solve_homography_dlt(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_fit, H_out)) return false;

  float h0x, h0y, h1x, h1y, h2x, h2y;
  project_disp_raw(H_out, 832.0f, 480.0f, h0x, h0y);
  project_disp_raw(H_out, 896.0f, 480.0f, h1x, h1y);
  project_disp_raw(H_out, 832.0f, 544.0f, h2x, h2y);
  const float fit_tile_px = 0.5f * (std::hypot(h1x - h0x, h1y - h0y) + std::hypot(h2x - h0x, h2y - h0y));
  uint32_t n_in = 0u;
  const float in_tol = std::max(2.6f, std::min(24.0f, fit_tile_px * 0.18f));
  for (uint32_t i = 0u; i < n_fit; ++i) {
    const IndexedHub &ih = tr.idx_nodes[i];
    float px = 0.0f, py = 0.0f;
    project_disp_raw(H_out, static_cast<float>(64 + 128 * ih.u), static_cast<float>(64 + 128 * ih.v), px, py);
    if (std::hypot(px - ih.cx, py - ih.cy) < in_tol) {
      tr.clean_nodes[n_in] = ih;
      tr.fit_dx[n_in] = static_cast<float>(64 + 128 * ih.u);
      tr.fit_dy[n_in] = static_cast<float>(64 + 128 * ih.v);
      tr.fit_cx[n_in] = ih.cx;
      tr.fit_cy[n_in] = ih.cy;
      ++n_in;
    }
  }
  if (n_in < 4u) return false;
  if (n_in != n_fit && !solve_homography_dlt(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_in, H_out)) {
    return false;
  }
  if (n_in >= 12u) {
    uint32_t tight_cnt = 0u;
    for (uint32_t i = 0u; i < n_in; ++i) {
      const IndexedHub &ih = tr.clean_nodes[i];
      float px = 0.0f, py = 0.0f;
      project_disp_raw(H_out, static_cast<float>(64 + 128 * ih.u), static_cast<float>(64 + 128 * ih.v), px, py);
      if (std::hypot(px - ih.cx, py - ih.cy) < 2.5f) ++tight_cnt;
    }
    if (tight_cnt >= (n_in * 3u) / 4u && tight_cnt >= 6u) {
      uint32_t n_tight = 0u;
      for (uint32_t i = 0u; i < n_in; ++i) {
        const IndexedHub &ih = tr.clean_nodes[i];
        float px = 0.0f, py = 0.0f;
        project_disp_raw(H_out, static_cast<float>(64 + 128 * ih.u), static_cast<float>(64 + 128 * ih.v), px, py);
        if (std::hypot(px - ih.cx, py - ih.cy) < 3.2f) {
          tr.clean_nodes[n_tight] = ih;
          tr.fit_dx[n_tight] = static_cast<float>(64 + 128 * ih.u);
          tr.fit_dy[n_tight] = static_cast<float>(64 + 128 * ih.v);
          tr.fit_cx[n_tight] = ih.cx;
          tr.fit_cy[n_tight] = ih.cy;
          ++n_tight;
        }
      }
      if (n_tight >= 6u && n_tight != n_in) {
        double H_tight[9];
        if (solve_homography_dlt(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_tight, H_tight)) {
          std::memcpy(H_out, H_tight, sizeof(H_tight));
          n_in = n_tight;
        }
      }
    }
  }
  std::memcpy(tr.idx_nodes, tr.clean_nodes, n_in * sizeof(IndexedHub));
  prune_homography_outliers(tr.idx_nodes, tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_in, H_out);
  diffuse_hub_residuals(tr, n_in, H_out, res_dx_out, res_dy_out);

  double rms_sq = 0.0;
  float mean_X = 0.0f, mean_Y = 0.0f;
  for (uint32_t i = 0u; i < n_in; ++i) {
    const IndexedHub &ih = tr.idx_nodes[i];
    const float X = static_cast<float>(64 + 128 * ih.u);
    const float Y = static_cast<float>(64 + 128 * ih.v);
    mean_X += X;
    mean_Y += Y;
    float rpx = 0.0f, rpy = 0.0f;
    project_disp_raw(H_out, X, Y, rpx, rpy);
    rms_sq += static_cast<double>((ih.cx - rpx) * (ih.cx - rpx) + (ih.cy - rpy) * (ih.cy - rpy));
  }
  mean_X /= static_cast<float>(n_in);
  mean_Y /= static_cast<float>(n_in);
  float p0x, p0y, p1x, p1y, p2x, p2y;
  project_disp_mesh(H_out, res_dx_out, res_dy_out, mean_X, mean_Y, p0x, p0y);
  project_disp_mesh(H_out, res_dx_out, res_dy_out, mean_X + 64.0f, mean_Y, p1x, p1y);
  project_disp_mesh(H_out, res_dx_out, res_dy_out, mean_X, mean_Y + 64.0f, p2x, p2y);
  out_est_tile = 0.5f * (std::hypot(p1x - p0x, p1y - p0y) + std::hypot(p2x - p0x, p2y - p0y));
  if (!(out_est_tile >= 6.0f && out_est_tile <= 260.0f)) return false;

  // True-scale homography-guided re-refinement & completion across all visible hubs (0..90)
  {
    const float rad_est = std::clamp(out_est_tile * 0.25f, 2.2f, 56.0f);
    const float em      = rad_est * 0.90f + 3.0f;
    const int search_r  = std::clamp(static_cast<int>(std::ceil(out_est_tile * 0.20f)), 2, 16);
    const float add_tol = std::max(2.6f, rad_est * 0.72f);
    uint32_t n_ref = 0u;
    for (uint32_t hv = 0u; hv < kHubsY && n_ref < 128u; ++hv) {
      for (uint32_t hu = 0u; hu < kHubsX && n_ref < 128u; ++hu) {
        const float X = static_cast<float>(64u + 128u * hu);
        const float Y = static_cast<float>(64u + 128u * hv);
        float px = 0.0f, py = 0.0f;
        project_disp_mesh(H_out, res_dx_out, res_dy_out, X, Y, px, py);
        if (!std::isfinite(px) || !std::isfinite(py) ||
            px < em || py < em ||
            px >= static_cast<float>(w) - em || py >= static_cast<float>(h) - em) {
          continue;
        }
        float tx = px, ty = py, r_tr = rad_est, lb = 0.0f, lw = 0.0f;
        bool ok_h = false;
        if (rad_est >= 5.0f) {
          ok_h = refine_bullseye_fullres(lin_q12, w, h, tx, ty, r_tr, lb, lw, low_contrast_blur, 2);
        }
        if (!ok_h) {
          tx = px; ty = py; r_tr = rad_est;
          ok_h = refine_bullseye_fullres(lin_q12, w, h, tx, ty, r_tr, lb, lw, low_contrast_blur, search_r);
        }
        if (ok_h && std::hypot(tx - px, ty - py) < add_tol) {
          IndexedHub ih{};
          ih.u = static_cast<int16_t>(hu);
          ih.v = static_cast<int16_t>(hv);
          ih.cx = tx;
          ih.cy = ty;
          ih.l_black = lb;
          ih.l_white = lw;
          tr.clean_nodes[n_ref] = ih;
          tr.fit_dx[n_ref] = X;
          tr.fit_dy[n_ref] = Y;
          tr.fit_cx[n_ref] = tx;
          tr.fit_cy[n_ref] = ty;
          ++n_ref;
        } else if (tr.hub_detected[hv * kHubsX + hu]) {
          for (uint32_t k = 0u; k < n_in; ++k) {
            if (tr.idx_nodes[k].u == static_cast<int16_t>(hu) &&
                tr.idx_nodes[k].v == static_cast<int16_t>(hv)) {
              tr.clean_nodes[n_ref] = tr.idx_nodes[k];
              tr.fit_dx[n_ref] = X;
              tr.fit_dy[n_ref] = Y;
              tr.fit_cx[n_ref] = tr.idx_nodes[k].cx;
              tr.fit_cy[n_ref] = tr.idx_nodes[k].cy;
              ++n_ref;
              break;
            }
          }
        }
      }
    }
    if (n_ref >= 4u) {
      n_in = n_ref;
      std::memcpy(tr.idx_nodes, tr.clean_nodes, n_in * sizeof(IndexedHub));
      double H_ref[9];
      if (solve_homography_dlt(tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_in, H_ref)) {
        std::memcpy(H_out, H_ref, sizeof(H_ref));
        prune_homography_outliers(tr.idx_nodes, tr.fit_dx, tr.fit_dy, tr.fit_cx, tr.fit_cy, n_in, H_out);
      }
      diffuse_hub_residuals(tr, n_in, H_out, res_dx_out, res_dy_out);
      rms_sq = 0.0;
      for (uint32_t i = 0u; i < n_in; ++i) {
        const IndexedHub &ih = tr.idx_nodes[i];
        float rpx = 0.0f, rpy = 0.0f;
        project_disp_raw(H_out, static_cast<float>(64 + 128 * ih.u), static_cast<float>(64 + 128 * ih.v), rpx, rpy);
        rms_sq += static_cast<double>((ih.cx - rpx) * (ih.cx - rpx) + (ih.cy - rpy) * (ih.cy - rpy));
      }
    }
  }

  out_num_idx = n_in;
  out_rms_px  = std::sqrt(rms_sq / static_cast<double>(n_in));
  // A warped coarse subset must leave the finer pyramid level available.
  if (out_est_tile >= 32.0f && n_in <= 36u && out_rms_px > 2.6) return false;
  return true;
}

// ============================================================================
// Per-Hub H8 Demodulation & Spatially Local Rolling-Shutter Tracking
// ============================================================================
static bool decode_hub_beacons_and_fseq(
    const uint16_t *lin_q12, uint32_t w, uint32_t h,
    bool has_last_fseq, bool epoch_confirmed, uint32_t last_fseq, bool last_used_blob,
    const double H[9], const float res_dx[kNumHubs], const float res_dy[kNumHubs],
    ContinuousTransientHdr &tr, uint32_t num_idx,
    uint32_t &out_dom_fseq, float &out_mean_alpha, float &out_mean_beta,
    double &out_collar_snr_db, uint32_t &out_vis_tiles, uint32_t &out_crop_tiles) noexcept {
  std::memset(tr.hub_P8, 0, sizeof(tr.hub_P8));
  uint32_t valid_beacons = 0u;

  for (uint32_t i = 0u; i < num_idx; ++i) {
    IndexedHub &ih = tr.idx_nodes[i];
    ih.glare_bad = 0u;
    const uint32_t hidx = static_cast<uint32_t>(ih.v) * kHubsX + static_cast<uint32_t>(ih.u);
    const float Xc = static_cast<float>(64 + 128 * ih.u);
    const float Yc = static_cast<float>(64 + 128 * ih.v);

    float sum_pos = 0.0f, sum_neg = 0.0f;
    int cnt_pos = 0, cnt_neg = 0;
    bool in_bounds = true;
    for (int k = 0; k < 8; ++k) {
      float cu = 0.0f, cv = 0.0f;
      project_disp_mesh(H, res_dx, res_dy,
                        Xc + kLatticeTables.beacon_off_dx[k * 2],
                        Yc + kLatticeTables.beacon_off_dy[k * 2], cu, cv);
      if (!(cu >= 2.0f && cv >= 2.0f) ||
          cu >= static_cast<float>(w - 3u) || cv >= static_cast<float>(h - 3u)) {
        in_bounds = false;
        break;
      }
      const float val = bilerp_q12_norm(lin_q12, w, h, cu, cv);
      if (kLatticeTables.static_coord_signs[hidx][k] > 0) { sum_pos += val; ++cnt_pos; }
      else                                                { sum_neg += val; ++cnt_neg; }
    }
    if (!in_bounds || cnt_pos == 0 || cnt_neg == 0) {
      ih.glare_bad = 1u;
      continue;
    }
    const float l_hi = sum_pos / static_cast<float>(cnt_pos);
    const float l_lo = sum_neg / static_cast<float>(cnt_neg);
    if (l_hi - l_lo < (last_used_blob ? 0.006f : 0.022f)) {
      ih.glare_bad = 1u;
      continue;
    }
    ih.l_white = l_hi;
    ih.l_black = l_lo;
    const float mid = 0.5f * (l_hi + l_lo);
    const float half_amp = 0.5f * (l_hi - l_lo) / 0.96f;

    float z[8];
    for (int k = 0; k < 8; ++k) {
      float cu = 0.0f, cv = 0.0f;
      project_disp_mesh(H, res_dx, res_dy,
                        Xc + kLatticeTables.beacon_off_dx[k * 2 + 1],
                        Yc + kLatticeTables.beacon_off_dy[k * 2 + 1], cu, cv);
      if (!(cu >= 2.0f && cv >= 2.0f) ||
          cu >= static_cast<float>(w - 3u) || cv >= static_cast<float>(h - 3u)) {
        in_bounds = false;
        break;
      }
      const float norm_y = (bilerp_q12_norm(lin_q12, w, h, cu, cv) - mid) / half_amp;
      z[k] = norm_y * static_cast<float>(kLatticeTables.dyn_scramble_signs[hidx][k]);
    }
    if (!in_bounds) {
      ih.glare_bad = 1u;
      continue;
    }
    for (int r = 0; r < 8; ++r) {
      float acc = 0.0f;
      for (int k = 0; k < 8; ++k) acc += z[k] * static_cast<float>(kLatticeTables.H8[r][k]);
      tr.hub_P8[i][r] = acc * 0.125f;
    }
    ++valid_beacons;
  }
  if (valid_beacons < 3u) return false;

  const bool try_ep_win = has_last_fseq && epoch_confirmed && (valid_beacons >= 4u);
  const uint32_t last_ep = (last_fseq >> 3u) & 511u;

  uint32_t best_ep = 0u;
  int dom_r = 0;
  float best_coh = -1e9f;

  auto eval_single_ep = [&](uint32_t ep) noexcept {
    const int8_t *ep_signs = kLatticeTables.epoch_hub_signs[ep];
    float coh_r[8] = {};
    for (uint32_t i = 0u; i < num_idx; ++i) {
      if (tr.idx_nodes[i].glare_bad) continue;
      const uint32_t hidx = static_cast<uint32_t>(tr.idx_nodes[i].v) * kHubsX + static_cast<uint32_t>(tr.idx_nodes[i].u);
      const float es = static_cast<float>(ep_signs[hidx]);
      for (int r = 0; r < 8; ++r) coh_r[r] += tr.hub_P8[i][r] * es;
    }
    for (int r = 0; r < 8; ++r) {
      if (coh_r[r] > best_coh) {
        best_coh = coh_r[r];
        best_ep  = ep;
        dom_r    = r;
      }
    }
  };

  auto check_ep_snr = [&](float &out_snr_lin, float min_sigma) noexcept -> bool {
    float coh_best[8] = {};
    float coh_decoy[8] = {};
    const uint32_t decoy_ep = (best_ep + 257u) & 511u;
    for (uint32_t i = 0u; i < num_idx; ++i) {
      if (tr.idx_nodes[i].glare_bad) continue;
      const uint32_t hidx = static_cast<uint32_t>(tr.idx_nodes[i].v) * kHubsX + static_cast<uint32_t>(tr.idx_nodes[i].u);
      const float es = static_cast<float>(kLatticeTables.epoch_hub_signs[best_ep][hidx]);
      const float ds = static_cast<float>(kLatticeTables.epoch_hub_signs[decoy_ep][hidx]);
      for (int r = 0; r < 8; ++r) {
        coh_best[r]  += tr.hub_P8[i][r] * es;
        coh_decoy[r] += tr.hub_P8[i][r] * ds;
      }
    }
    float noise_sq = 1e-6f;
    for (int r = 0; r < 8; ++r) {
      if (r == ((dom_r + 7) & 7) || r == dom_r || r == ((dom_r + 1) & 7)) continue;
      noise_sq += coh_best[r] * coh_best[r] + coh_decoy[r] * coh_decoy[r];
    }
    const float noise_rms = std::sqrt(noise_sq / 10.0f);
    out_snr_lin = (best_coh * best_coh) / std::max(1e-6f, noise_rms * noise_rms);
    return (best_coh > 0.03f && best_coh >= min_sigma * noise_rms);
  };

  float snr_lin = 0.0f;
  bool ep_ok = false;
  if (try_ep_win) {
    if (valid_beacons < 12u) {
      // On tiny crops (4..11 beacons), check immediate [-1, +2] epoch neighborhood first; only widen to [-2, +12]
      // if a candidate outside [-1, +2] is genuinely >= 12% stronger (avoids 5-beacon d=+4/+10 sign-tie jumps).
      for (int d = -1; d <= 2; ++d) {
        eval_single_ep((last_ep + static_cast<uint32_t>(512 + d)) & 511u);
      }
      const uint32_t near_ep = best_ep;
      const int near_r = dom_r;
      const float near_coh = best_coh;
      for (int d = -2; d <= 12; ++d) {
        if (d >= -1 && d <= 2) continue;
        eval_single_ep((last_ep + static_cast<uint32_t>(512 + d)) & 511u);
      }
      if (near_coh > 0.0f && best_coh <= near_coh * 1.12f) {
        best_ep  = near_ep;
        dom_r    = near_r;
        best_coh = near_coh;
      }
    } else {
      for (int d = -2; d <= 12; ++d) {
        eval_single_ep((last_ep + static_cast<uint32_t>(512 + d)) & 511u);
      }
    }
    float dom_sq = 1e-6f;
    for (uint32_t i = 0u; i < num_idx; ++i) {
      if (tr.idx_nodes[i].glare_bad) continue;
      const float pv = tr.hub_P8[i][dom_r];
      dom_sq += pv * pv;
    }
    const float z_dom = best_coh / std::sqrt(dom_sq);
    const float min_z_dom = std::min(4.35f, 0.70f * std::sqrt(static_cast<float>(valid_beacons)));
    const float min_sig = (valid_beacons >= 12u) ? 5.2f : 4.2f;
    float win_snr_lin = 0.0f;
    const bool win_ok = (z_dom >= min_z_dom) && check_ep_snr(win_snr_lin, min_sig);
    if (win_ok && valid_beacons >= 16u) {
      snr_lin = win_snr_lin;
      ep_ok = true;
    } else if (win_ok) {
      // For small crops (4..15 beacons), 8-bit/12-bit sign vectors collide across 512 epochs:
      // prefer the cryptographically confirmed local epoch window unless a true jump peak (>1.22x) exists globally.
      const uint32_t win_ep = best_ep;
      const int win_r = dom_r;
      const float win_coh = best_coh;
      best_coh = -1e9f;
      for (uint32_t ep = 0u; ep < 512u; ++ep) eval_single_ep(ep);
      if (best_coh <= win_coh * 1.22f) {
        best_ep  = win_ep;
        dom_r    = win_r;
        best_coh = win_coh;
        snr_lin  = win_snr_lin;
        ep_ok    = true;
      } else {
        ep_ok = check_ep_snr(snr_lin, 2.85f);
      }
    }
  }
  if (!ep_ok) {
    best_coh = -1e9f;
    for (uint32_t ep = 0u; ep < 512u; ++ep) eval_single_ep(ep);
    ep_ok = check_ep_snr(snr_lin, 2.85f);
  }
  if (!ep_ok) return false;

  out_collar_snr_db = 10.0 * std::log10(std::max(1.0, static_cast<double>(snr_lin)));
  const uint32_t base_q = (best_ep << 3u) | static_cast<uint32_t>(dom_r);
  out_dom_fseq = base_q;

  auto signed_hub_corr = [&](uint32_t idx, uint32_t hidx, uint32_t qc) noexcept -> float {
    const float es = static_cast<float>(kLatticeTables.epoch_hub_signs[(qc >> 3u) & 511u][hidx]);
    return tr.hub_P8[idx][qc & 7u] * es;
  };

  float sum_alpha = 0.0f, sum_beta = 0.0f;
  uint32_t cnt_ab = 0u;
  for (uint32_t i = 0u; i < num_idx; ++i) {
    IndexedHub &ih = tr.idx_nodes[i];
    if (ih.glare_bad) continue;

    auto smooth_corr = [&](uint32_t qc) noexcept -> float {
      float acc = 0.0f, wsum = 0.0f;
      for (uint32_t j = 0u; j < num_idx; ++j) {
        if (tr.idx_nodes[j].glare_bad) continue;
        const int du = ih.u - tr.idx_nodes[j].u;
        const int dv = ih.v - tr.idx_nodes[j].v;
        const int d2 = du * du + dv * dv;
        if (d2 > 2) continue;
        const float wgt = (d2 == 0) ? 2.0f : 1.0f;
        const uint32_t hj = static_cast<uint32_t>(tr.idx_nodes[j].v) * kHubsX + static_cast<uint32_t>(tr.idx_nodes[j].u);
        acc  += wgt * signed_hub_corr(j, hj, qc);
        wsum += wgt;
      }
      return (wsum > 0.0f) ? (acc / wsum) : 0.0f;
    };

    int best_dq = 0;
    float best_m = -1e9f;
    for (int dq = -1; dq <= +1; ++dq) {
      const uint32_t qc = (base_q + static_cast<uint32_t>(4096 + dq)) & 4095u;
      const float m = smooth_corr(qc);
      if (m > best_m) { best_m = m; best_dq = dq; }
    }
    const uint32_t qm   = (base_q + static_cast<uint32_t>(4096 + best_dq)) & 4095u;
    const uint32_t q_nx = (qm + 1u) & 4095u;
    const uint32_t q_pv = (qm + 4095u) & 4095u;
    const float pm   = std::max(0.0f, smooth_corr(qm));
    const float p_nx = std::max(0.0f, smooth_corr(q_nx));
    const float p_pv = std::max(0.0f, smooth_corr(q_pv));

    float n_var = 0.0f;
    for (int r = 0; r < 8; ++r) {
      if (r == static_cast<int>(qm & 7u) ||
          r == static_cast<int>(q_nx & 7u) ||
          r == static_cast<int>(q_pv & 7u)) continue;
      n_var += tr.hub_P8[i][r] * tr.hub_P8[i][r];
    }
    const float n_std = std::max(0.035f, std::sqrt(n_var / 5.0f) * 2.2f);
    const float nf = 0.45f * n_std;

    const float wm = std::max(0.05f, pm);
    const float w_next = std::max(0.0f, p_nx - nf);
    const float w_prev = std::max(0.0f, p_pv - nf);

    if (w_next >= w_prev) {
      const float tot = wm + w_next + w_prev;
      ih.q_main = qm;
      ih.q_alt  = q_nx;
      ih.w_main = wm / tot;
      ih.w_alt  = w_next / tot;
      ih.w_prev = w_prev / tot;
    } else {
      const float tot = wm + w_prev + w_next;
      ih.q_main = qm;
      ih.q_alt  = q_pv;
      ih.w_main = wm / tot;
      ih.w_alt  = w_prev / tot;
      ih.w_prev = w_next / tot;
    }
    ih.noise_std = n_std;
    sum_alpha += ih.w_alt;
    sum_beta  += ih.w_prev;
    ++cnt_ab;
  }
  if (cnt_ab == 0u) return false;
  out_mean_alpha = sum_alpha / static_cast<float>(cnt_ab);
  out_mean_beta  = sum_beta  / static_cast<float>(cnt_ab);

  out_vis_tiles  = 0u;
  out_crop_tiles = 0u;
  // With the full lattice registered, the projected corners below already
  // exclude two display pixels. A second inset rejects every perimeter tile
  // on an edge-to-edge image, leaving large fountain blocks incomplete.
  // Individual fine taps are clamped or checked by the sampling kernels.
  const float guard = num_idx == kNumHubs ? 0.0f : 2.0f;
  for (uint32_t ty = 0u; ty < kTilesY; ++ty) {
    for (uint32_t tx = 0u; tx < kTilesX; ++tx) {
      const uint32_t tidx = ty * kTilesX + tx;
      tr.tile_glared[tidx] = 0u;
      if (!projectable_tile(H, tx * 64u, ty * 64u)) {
        tr.tile_vis[tidx] = 0u;
        ++out_crop_tiles;
        continue;
      }
      const float tcx = static_cast<float>(tx * 64u + 32u);
      const float tcy = static_cast<float>(ty * 64u + 32u);

      float c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y;
      project_disp_mesh(H, res_dx, res_dy, static_cast<float>(tx * 64u + 2u),  static_cast<float>(ty * 64u + 2u),  c0x, c0y);
      project_disp_mesh(H, res_dx, res_dy, static_cast<float>(tx * 64u + 62u), static_cast<float>(ty * 64u + 2u),  c1x, c1y);
      project_disp_mesh(H, res_dx, res_dy, static_cast<float>(tx * 64u + 2u),  static_cast<float>(ty * 64u + 62u), c2x, c2y);
      project_disp_mesh(H, res_dx, res_dy, static_cast<float>(tx * 64u + 62u), static_cast<float>(ty * 64u + 62u), c3x, c3y);

      const float min_cx = std::min({c0x, c1x, c2x, c3x});
      const float max_cx = std::max({c0x, c1x, c2x, c3x});
      const float min_cy = std::min({c0y, c1y, c2y, c3y});
      const float max_cy = std::max({c0y, c1y, c2y, c3y});

      if (!std::isfinite(c0x) || !std::isfinite(c0y) || !std::isfinite(c1x) || !std::isfinite(c1y) ||
          !std::isfinite(c2x) || !std::isfinite(c2y) || !std::isfinite(c3x) || !std::isfinite(c3y) ||
          min_cx < guard || min_cy < guard ||
          max_cx >= static_cast<float>(w - 1u) - guard ||
          max_cy >= static_cast<float>(h - 1u) - guard) {
        tr.tile_vis[tidx] = 0u;
        ++out_crop_tiles;
        continue;
      }

      float best_d2 = 1e30f;
      int nearest_i = -1;
      float sw = 0.0f, s_lb = 0.0f, s_lw = 0.0f, s_ns = 0.0f;
      for (uint32_t i = 0u; i < num_idx; ++i) {
        const IndexedHub &ih = tr.idx_nodes[i];
        if (ih.glare_bad) continue;
        const float dx = tcx - static_cast<float>(64 + 128 * ih.u);
        const float dy = tcy - static_cast<float>(64 + 128 * ih.v);
        const float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) { best_d2 = d2; nearest_i = static_cast<int>(i); }
        if (d2 < 240.0f * 240.0f) {
          const float wgt = 1.0f / (d2 + 1600.0f);
          sw   += wgt;
          s_lb += wgt * ih.l_black;
          s_lw += wgt * ih.l_white;
          s_ns += wgt * ih.noise_std;
        }
      }
      if (nearest_i < 0 || best_d2 > 180.0f * 180.0f || sw <= 1e-9f) {
        tr.tile_vis[tidx] = 0u;
        ++out_crop_tiles;
        continue;
      }

      tr.tile_vis[tidx]    = 1u;
      tr.tile_lblack[tidx] = s_lb / sw;
      tr.tile_lwhite[tidx] = s_lw / sw;
      tr.tile_nstd[tidx]   = s_ns / sw;
      tr.tile_qmain[tidx]  = tr.idx_nodes[nearest_i].q_main;
      tr.tile_qalt[tidx]   = tr.idx_nodes[nearest_i].q_alt;
      tr.tile_wmain[tidx]  = tr.idx_nodes[nearest_i].w_main;
      tr.tile_walt[tidx]   = tr.idx_nodes[nearest_i].w_alt;
      tr.tile_wprev[tidx]  = tr.idx_nodes[nearest_i].w_prev;
      ++out_vis_tiles;
    }
  }
  return out_vis_tiles > 0u;
}

static inline float q7_i8_to_float(int8_t q) noexcept {
  return static_cast<float>(q) * (1.0f / 128.0f);
}

static inline float wiener_llr_weight_exact(float amp, float w_self, float w_interf, float noise_std) noexcept {
  const float sig = amp * w_self;
  const float var = noise_std * noise_std + (amp * w_interf) * (amp * w_interf);
  return 2.0f * sig / std::max(1e-4f, var);
}

static inline void accum_llr_i16(int16_t &dst, float w_llr, float obs) noexcept {
  int32_t delta = fast_round_i32(w_llr * obs * 16.0f);
  if (delta > 8192) delta = 8192;
  if (delta < -8192) delta = -8192;
  int32_t s = static_cast<int32_t>(dst) + delta;
  if (s > 30000) s = 30000;
  if (s < -30000) s = -30000;
  dst = static_cast<int16_t>(s);
}

static inline void accum_llr_s2_i8(int8_t &dst, float w_llr, float obs) noexcept {
  const float w_cap = std::min(180.0f, w_llr);
  int32_t delta = fast_round_i32(w_cap * obs * 6.0f);
  if (delta > 60) delta = 60;
  if (delta < -60) delta = -60;
  int32_t s = static_cast<int32_t>(dst) + delta;
  if (s > 127) s = 127;
  if (s < -127) s = -127;
  dst = static_cast<int8_t>(s);
}

#include "airgap_video.inl"

static void resample_visible_tiles(
    const airgap::kernels::KernelTable *kt,
    const uint16_t *lin_q12, uint32_t w, uint32_t h, bool sample_s2,
    const double H[9], const float res_dx[kNumHubs], const float res_dy[kNumHubs],
    ContinuousTransientHdr &tr, ContinuousPersistent &ps, ContinuousPhase2Scratch &p2,
    uint32_t &io_vis_tiles, uint32_t &out_glared_tiles) noexcept {
  out_glared_tiles = 0u;
  uint32_t dpw_batch_tidx[4];
  uint32_t dpw_batch_n = 0u;

  auto flush_s2_dpw_batch = [&]() noexcept {
    if (dpw_batch_n == 0u) return;
    if (dpw_batch_n >= 2u) {
      kt->dpw_tree64_batch_q12(p2.dpw.in, p2.dpw.modes, dpw_batch_n);
    } else {
      kt->dpw_tree64_q12(p2.dpw.in, p2.dpw.modes);
    }
    for (uint32_t bi = 0u; bi < dpw_batch_n; ++bi) {
      const uint32_t tidx = dpw_batch_tidx[bi];
      const uint32_t ty = tidx / kTilesX;
      const uint32_t tx = tidx % kTilesX;
      const uint32_t qy = (ty < 14u) ? (ty & 1u) : 1u;
      const uint32_t qx = tx & 1u;
      const int16_t *modes = p2.dpw.modes + static_cast<size_t>(bi) * 4096u;
      int8_t *m_dst = p2.tile_m16_q7 + static_cast<size_t>(tidx) * 672u;
      for (uint32_t c = 0u; c < 56u; ++c) {
        const uint32_t cx = kLatticeTables.data_cell_cx[qy][qx][c];
        const uint32_t cy = kLatticeTables.data_cell_cy[qy][qx][c];
        for (uint32_t qv = 0u; qv < 2u; ++qv) {
          for (uint32_t qu = 0u; qu < 2u; ++qu) {
            const uint32_t q16 = (cy * 2u + qv) * 16u + (cx * 2u + qu);
            const int32_t dx0 = static_cast<int32_t>(modes[3072u + q16]);
            const int32_t dx1 = static_cast<int32_t>(modes[3328u + q16]);
            const int32_t dy  = static_cast<int32_t>(modes[3584u + q16]);
            const int32_t w01_q7 = (dy + 4) >> 3;
            const int32_t w10_q7 = (dx0 + dx1 + 4) >> 3;
            const int32_t w11_q7 = (dx0 - dx1 + 4) >> 3;
            const uint32_t q_idx = c * 4u + (qv * 2u + qu);
            m_dst[q_idx * 3u + 0u] = static_cast<int8_t>(std::clamp(w01_q7, -127, 127));
            m_dst[q_idx * 3u + 1u] = static_cast<int8_t>(std::clamp(w10_q7, -127, 127));
            m_dst[q_idx * 3u + 2u] = static_cast<int8_t>(std::clamp(w11_q7, -127, 127));
          }
        }
      }
    }
    dpw_batch_n = 0u;
  };

  for (uint32_t ty = 0u; ty < kTilesY; ++ty) {
    const uint32_t qy = (ty < 14u) ? (ty & 1u) : 1u;
    for (uint32_t tx = 0u; tx < kTilesX; ++tx) {
      const uint32_t qx = tx & 1u;
      const uint32_t tidx = ty * kTilesX + tx;
      if (!tr.tile_vis[tidx]) continue;

      const float mid = 0.5f * (tr.tile_lblack[tidx] + tr.tile_lwhite[tidx]);
      const float half_amp = std::max(0.02f, 0.5f * (tr.tile_lwhite[tidx] - tr.tile_lblack[tidx]));
      const float inv_amp  = 1.0f / half_amp;
      const float glare_thr = (tr.tile_lwhite[tidx] >= 0.972f) ? 1.05f : 0.988f;

      const float X0 = static_cast<float>(tx * 64u);
      const float Y0 = static_cast<float>(ty * 64u);
      float u00, v00, u10, v10, u01, v01, u11, v11;
      project_disp_mesh(H, res_dx, res_dy, X0,         Y0,         u00, v00);
      project_disp_mesh(H, res_dx, res_dy, X0 + 64.0f, Y0,         u10, v10);
      project_disp_mesh(H, res_dx, res_dy, X0,         Y0 + 64.0f, u01, v01);
      project_disp_mesh(H, res_dx, res_dy, X0 + 64.0f, Y0 + 64.0f, u11, v11);

      int8_t *q4_dst = ps.tile_q4_q5 + static_cast<size_t>(tidx) * 224u;
      int16_t *dpw_tile = sample_s2 ? (p2.dpw.in + static_cast<size_t>(dpw_batch_n) * 4096u) : nullptr;
      if (dpw_tile != nullptr) {
        std::memset(dpw_tile, 0, 4096u * sizeof(int16_t));
      }

      const auto q8 = [](float x) {
        return fast_round_i32(std::clamp(x * 256.f, -8388608.f, 8388607.f));
      };
      const int32_t uv_corners_q8[8] = {
          q8(u00), q8(v00), q8(u10), q8(v10), q8(u01), q8(v01), q8(u11), q8(v11)};
      const int32_t mid_q12     = fast_round_i32(mid * 4096.0f);
      const int32_t inv_amp_q10 = fast_round_i32(inv_amp * 1024.0f);
      const int32_t glare_q12   = (glare_thr > 1.0f) ? 4301 : 4047;

      const uint32_t sat_cnt = kt->resample_tile56_q12(
          lin_q12, w, h, uv_corners_q8,
          mid_q12, inv_amp_q10, glare_q12,
          kLatticeTables.data_cell_cx[qy][qx],
          kLatticeTables.data_cell_cy[qy][qx],
          q4_dst, dpw_tile);

      // The collar residual already estimates the noise. Discount weak
      // contrast and partial saturation before adding evidence to a slot.
      if (kVideoAdaptive && sat_cnt && sat_cnt <= 400u) {
        const float loss = 1.f + sat_cnt * (1.f / 180.f);
        tr.tile_nstd[tidx] *= loss * std::clamp(0.35f / half_amp, 1.f, 2.f);
      }
      if (sat_cnt > 400u) {
        tr.tile_vis[tidx] = 0u;
        tr.tile_glared[tidx] = 1u;
        ++out_glared_tiles;
        if (io_vis_tiles > 0u) --io_vis_tiles;
        continue;
      }

      if (sample_s2) {
        dpw_batch_tidx[dpw_batch_n++] = tidx;
        if (dpw_batch_n == 4u) flush_s2_dpw_batch();
      }
    }
  }
  if (sample_s2) flush_s2_dpw_batch();
}

static inline UnitSlotI16 &get_ring_slot_i16(UnitSlotI16 *ring, uint32_t unit_idx, uint32_t q12) noexcept {
  UnitSlotI16 &s = ring[unit_idx * 4u + (q12 & 3u)];
  if (s.fseq != (q12 & 4095u)) {
    s.fseq = q12 & 4095u;
    s.decoded = 0u;
    s.obs_count = 0u;
    s.fail_count = 0u;
    std::memset(s.llr, 0, sizeof(s.llr));
  }
  return s;
}

static inline const UnitSlotI16 *find_decoded_slot_i16(const UnitSlotI16 *ring, uint32_t unit_idx, uint32_t q12) noexcept {
  const UnitSlotI16 &s = ring[unit_idx * 4u + (q12 & 3u)];
  return (s.fseq == (q12 & 4095u) && s.decoded != 0u) ? &s : nullptr;
}

static inline UnitSlotI16 &get_sm1_ring_slot_i16(UnitSlotI16 *ring, uint32_t unit_idx, uint32_t q12_base) noexcept {
  const uint32_t qb = q12_base & 4092u;
  UnitSlotI16 &s = ring[unit_idx * 4u + ((qb >> 2u) & 3u)];
  if (s.fseq != qb) {
    s.fseq = qb;
    s.decoded = 0u;
    s.obs_count = 0u;
    s.fail_count = 0u;
    std::memset(s.llr, 0, sizeof(s.llr));
  }
  return s;
}

static inline const UnitSlotI16 *find_decoded_sm1_slot_i16(const UnitSlotI16 *ring, uint32_t unit_idx, uint32_t q12_base) noexcept {
  const uint32_t qb = q12_base & 4092u;
  const UnitSlotI16 &s = ring[unit_idx * 4u + ((qb >> 2u) & 3u)];
  return (s.fseq == qb && s.decoded != 0u) ? &s : nullptr;
}

static inline UnitSlotI8 &get_s2_ring_slot(UnitSlotI8 *ring, uint32_t unit_idx, uint32_t q12) noexcept {
  UnitSlotI8 &s = ring[(unit_idx << 1u) | (q12 & 1u)];
  if (s.fseq != (q12 & 4095u)) {
    s.fseq = q12 & 4095u;
    s.decoded = 0u;
    s.obs_count = 0u;
    s.fail_count = 0u;
    std::memset(s.llr, 0, sizeof(s.llr));
  }
  return s;
}

static inline const UnitSlotI8 *find_decoded_s2_slot(const UnitSlotI8 *ring, uint32_t unit_idx, uint32_t q12) noexcept {
  const UnitSlotI8 &s = ring[(unit_idx << 1u) | (q12 & 1u)];
  return (s.fseq == (q12 & 4095u) && s.decoded != 0u) ? &s : nullptr;
}

} // namespace

// ============================================================================
// Public Internal Hooks for Sender & Receiver
// ============================================================================
size_t continuous_tx_scratch_bytes() noexcept {
  return sizeof(ContinuousTxScratch);
}

size_t continuous_rx_transient_bytes(uint32_t max_cam_w, uint32_t max_cam_h) noexcept {
  const size_t hdr = align_up_64(sizeof(ContinuousTransientHdr));
  const size_t ph1 = phase1_pyramid_and_ring_bytes(max_cam_w, max_cam_h);
  if (ph1 == 0u) return 0u;
  const size_t ph2 = phase2_tile_m16_bytes();
  const size_t body = (ph1 > ph2) ? ph1 : ph2;
  size_t total = 0u;
  return add_size_checked(hdr, body, total) ? total : 0u;
}

size_t continuous_rx_persistent_bytes(bool support_large_blocks) noexcept {
  size_t sz = align_up_64(sizeof(ContinuousPersistent));
  if (support_large_blocks) {
    sz += align_up_64(static_cast<size_t>(kLargeStageSlots) * sizeof(LargeBlockStage));
  }
  return sz;
}

AIRGAP_NOINLINE airgap_status_t render_continuous_frame(
    airgap_sender_t *sender,
    uint32_t frame_seq,
    uint32_t pixfmt,
    void *pixels_out,
    size_t stride_bytes) noexcept {
  if (sender == nullptr || sender->cont_scratch == nullptr || pixels_out == nullptr) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (sender->cont_scratch_bytes < sizeof(ContinuousTxScratch)) {
    return AIRGAP_ERR_BUFFER_TOO_SMALL;
  }
  auto *tx = reinterpret_cast<ContinuousTxScratch *>(sender->cont_scratch);
  tx->has_cached_wh = false;

  const uint32_t bsz = sender->fountain_block_bytes;
  const uint32_t slices_per_blk = bsz >> 3u;
  uint32_t shift_m = 0u;
  while ((1u << shift_m) < slices_per_blk) ++shift_m;

  const uint8_t tx_epoch8 = static_cast<uint8_t>(sender->cfg.session_epoch & 0xFFu);
  const uint32_t tx_disp_prof = sender->display_profile;

  const bool fine_blocks = (slices_per_blk == 1u);

  auto fetch_wh_slice8 = [&](uint32_t slice_pid, uint8_t dst8[8]) noexcept {
    const uint32_t wh_pid = slice_pid >> shift_m;
    const uint32_t slice_i = slice_pid & (slices_per_blk - 1u);
    if (!tx->has_cached_wh || tx->cached_wh_pid != wh_pid) {
      std::memset(tx->wh_block_buf, 0, bsz);
      uint32_t emitted = 0u;
      (void)wirehair_v3_encoder_emit_packet(
          sender->wh_enc, wh_pid, tx->wh_block_buf, bsz, &emitted);
      tx->cached_wh_pid = wh_pid;
      tx->has_cached_wh = true;
    }
    std::memcpy(dst8, tx->wh_block_buf + slice_i * 8u, 8u);
  };

  auto emit_inner_unit224_at = [&](uint32_t fseq_src, uint32_t shell_kind, uint32_t uidx, int8_t out224[224]) noexcept {
    using namespace airgap::inner;
    const UnitKind uk = classify_unit(fseq_src, shell_kind, uidx, tx_disp_prof);
    if (uk == UnitKind::Boot142) {
      encode_boot142_bpsk224(sender->plans,
          sender->raw_fountain_bytes, sender->eff_session_seed,
          fseq_src, tx_epoch8, tx_disp_prof, static_cast<uint8_t>(shell_kind),
          static_cast<uint16_t>(uidx), out224);
      return;
    }
    if (uk == UnitKind::BootFarA || uk == UnitKind::BootFarB) {
      const uint8_t half_b = (uk == UnitKind::BootFarB) ? 1u : 0u;
      encode_bootfar_bpsk224(sender->plans,
          sender->raw_fountain_bytes, sender->eff_session_seed,
          fseq_src, tx_epoch8, tx_disp_prof, half_b, static_cast<uint8_t>(shell_kind),
          static_cast<uint16_t>(uidx), out224);
      return;
    }
    const uint16_t cq12 = (shell_kind == 4u)
        ? static_cast<uint16_t>((fseq_src & 4095u) & ~3u)
        : static_cast<uint16_t>(fseq_src & 4095u);
    const uint32_t pid0 = alloc_slice_pid0(fseq_src, shell_kind, uidx, slices_per_blk, tx_disp_prof);
    if (uk == UnitKind::Data8B_B8) {
      uint8_t pay8[8];
      fetch_wh_slice8(wrap_slice_pid(pid0), pay8);
      encode_data_bpsk(sender->plans, kProfB8, pay8, tx_epoch8, cq12,
                       static_cast<uint8_t>(shell_kind), static_cast<uint16_t>(uidx), out224);
    } else {
      uint8_t pay16[16];
      fetch_wh_slice8(wrap_slice_pid(pid0), pay16);
      fetch_wh_slice8(wrap_slice_pid(pid0 + 1u), pay16 + 8u);
      encode_data_bpsk(sender->plans, kProfH16, pay16, tx_epoch8, cq12,
                       static_cast<uint8_t>(shell_kind), static_cast<uint16_t>(uidx), out224);
    }
  };

  for (uint32_t t = 0u; t < kNumTiles; ++t) {
    tx->sm1_signs[t * 2u + 0u] = int8_t{+1};
    tx->sm1_signs[t * 2u + 1u] = int8_t{-1};
  }
  {
    const uint32_t sm1_fseq = frame_seq & ~3u;
    int8_t sm1_cw[224];
    for (uint32_t uidx = 0u; uidx < 3u; ++uidx) {
      emit_inner_unit224_at(sm1_fseq, 4u, uidx, sm1_cw);
      const uint32_t tx_base = 1u + uidx * 8u;
      for (uint32_t ty = 0u; ty < 14u; ++ty) {
        for (uint32_t dx = 0u; dx < 8u; ++dx) {
          const uint32_t tidx = ty * kTilesX + (tx_base + dx);
          const uint32_t bi = (ty * 8u + dx) * 2u;
          tx->sm1_signs[tidx * 2u + 0u] = sm1_cw[bi + 0u];
          tx->sm1_signs[tidx * 2u + 1u] = sm1_cw[bi + 1u];
        }
      }
    }
  }

  std::memset(tx->s0_signs, 1, sizeof(tx->s0_signs));
  const uint32_t q12_seq = frame_seq & 4095u;
  const bool is_far_frame = ((q12_seq % 3u) == 0u);
  if (is_far_frame) {
    int8_t cw224[224];
    for (uint32_t q = 0u; q < kNumFarQuads; ++q) {
      emit_inner_unit224_at(frame_seq, 3u, q, cw224);
      for (uint32_t ti = 0u; ti < 16u; ++ti) {
        const uint32_t tidx = static_cast<uint32_t>(kLatticeTables.far_quad_ty[q][ti]) * kTilesX +
                              kLatticeTables.far_quad_tx[q][ti];
        int8_t *dst = tx->s0_signs + tidx * 56u;
        for (uint32_t g = 0u; g < 14u; ++g) {
          const int8_t s = cw224[ti * 14u + g];
          dst[g * 4u + 0u] = s;
          dst[g * 4u + 1u] = s;
          dst[g * 4u + 2u] = s;
          dst[g * 4u + 3u] = s;
        }
      }
    }
  } else {
    int8_t cw224[224];
    for (uint32_t hv = 0u; hv < kHubsY; ++hv) {
      for (uint32_t hu = 0u; hu < kHubsX; ++hu) {
        const uint32_t hidx = hv * kHubsX + hu;
        emit_inner_unit224_at(frame_seq, 0u, hidx, cw224);
        for (uint32_t qy = 0u; qy < 2u; ++qy) {
          for (uint32_t qx = 0u; qx < 2u; ++qx) {
            const uint32_t tidx = (hv * 2u + qy) * kTilesX + (hu * 2u + qx);
            std::memcpy(tx->s0_signs + tidx * 56u, cw224 + (qy * 2u + qx) * 56u, 56u);
          }
        }
      }
    }
  }

  {
    int8_t cw224[224];
    if ((frame_seq & 1u) == 0u || !fine_blocks) {
      for (uint32_t ty = 0u; ty < kTilesY; ++ty) {
        for (uint32_t d = 0u; d < 13u; ++d) {
          const uint32_t uidx = ty * 13u + d;
          emit_inner_unit224_at(frame_seq, 1u, uidx, cw224);
          const uint32_t t0 = ty * kTilesX + d * 2u;
          std::memcpy(tx->s1_signs + t0 * 112u, cw224, 112u);
          std::memcpy(tx->s1_signs + (t0 + 1u) * 112u, cw224 + 112u, 112u);
        }
      }
    } else {
      uint32_t uidx = 0u;
      for (uint32_t d = 0u; d < 7u; ++d) {
        for (uint32_t tcol = 0u; tcol < kTilesX; ++tcol, ++uidx) {
          emit_inner_unit224_at(frame_seq, 1u, uidx, cw224);
          const uint32_t t0 = (d * 2u) * kTilesX + tcol;
          std::memcpy(tx->s1_signs + t0 * 112u, cw224, 112u);
          std::memcpy(tx->s1_signs + (t0 + kTilesX) * 112u, cw224 + 112u, 112u);
        }
      }
      for (uint32_t d = 0u; d < 13u; ++d, ++uidx) {
        emit_inner_unit224_at(frame_seq, 1u, uidx, cw224);
        const uint32_t t0 = 14u * kTilesX + d * 2u;
        std::memcpy(tx->s1_signs + t0 * 112u, cw224, 112u);
        std::memcpy(tx->s1_signs + (t0 + 1u) * 112u, cw224 + 112u, 112u);
      }
    }
  }

  for (uint32_t tidx = 0u; tidx < kNumTiles; ++tidx) {
    for (uint32_t sub = 0u; sub < 2u; ++sub) {
      const uint32_t uidx = tidx * 2u + sub;
      emit_inner_unit224_at(frame_seq, 2u, uidx, tx->s2_signs + uidx * 224u);
    }
  }

  const bool even_f = ((frame_seq & 1u) == 0u);
  for (uint32_t ty = 0u; ty < kTilesY; ++ty) {
    const uint32_t qy = (ty < 14u) ? (ty & 1u) : 1u;
    for (uint32_t tx_col = 0u; tx_col < kTilesX; ++tx_col) {
      const uint32_t qx = tx_col & 1u;
      const uint32_t tidx = ty * kTilesX + tx_col;
      const int8_t *pm1  = tx->sm1_signs + tidx * 2u;
      const int8_t *p0   = tx->s0_signs  + tidx * 56u;
      const int8_t *p1   = tx->s1_signs  + tidx * 112u;
      const int8_t *p2_0 = tx->s2_signs  + (tidx * 2u + 0u) * 224u;
      const int8_t *p2_1 = tx->s2_signs  + (tidx * 2u + 1u) * 224u;

      int sum_h0 = 0, sum_h1 = 0;
      for (uint32_t c = 0u;  c < 28u; ++c) sum_h0 += static_cast<int>(p0[c]);
      for (uint32_t c = 28u; c < 56u; ++c) sum_h1 += static_cast<int>(p0[c]);
      const float dc_shift0 = kAmpSm1 * static_cast<float>(pm1[0]) - (kAmpS0 * static_cast<float>(sum_h0) * (1.0f / 28.0f));
      const float dc_shift1 = kAmpSm1 * static_cast<float>(pm1[1]) - (kAmpS0 * static_cast<float>(sum_h1) * (1.0f / 28.0f));

      for (uint32_t py = 0u; py < 64u; ++py) {
        int16_t *drow = tx->luma_q12 + static_cast<size_t>(ty * 64u + py) * kDispW + tx_col * 64u;
        std::memset(drow, 0, 64u * sizeof(int16_t));
      }
      if (ty == 14u) {
        for (uint32_t cy = 0u; cy < 3u; ++cy) {
          for (uint32_t cx = 0u; cx < 3u; ++cx) {
            const uint32_t ix = (qx == 0u) ? (7u - cx) : cx;
            if ((ix < 2u && cy < 2u) || (ix == 2u && cy < 2u) || (cy == 2u && ix < 2u)) {
              const int16_t val_q12 = ((cx + cy) & 1u) ? int16_t{3891} : int16_t{-3891};
              for (uint32_t dy = 0u; dy < 8u; ++dy) {
                int16_t *drow = tx->luma_q12 + static_cast<size_t>(ty * 64u + cy * 8u + dy) * kDispW + tx_col * 64u + cx * 8u;
                for (uint32_t dx = 0u; dx < 8u; ++dx) drow[dx] = val_q12;
              }
            }
          }
        }
      }

      for (uint32_t c = 0u; c < 56u; ++c) {
        const uint32_t cx = kLatticeTables.data_cell_cx[qy][qx][c];
        const uint32_t cy = kLatticeTables.data_cell_cy[qy][qx][c];
        const float v0 = kAmpS0 * static_cast<float>(p0[c]) + ((c < 28u) ? dc_shift0 : dc_shift1);
        const float b1 = static_cast<float>(p1[c * 2u + 0u]);
        const float b2 = static_cast<float>(p1[c * 2u + 1u]);
        const float q1[4] = {+kAmpS1 * b1, +kAmpS1 * b2, -kAmpS1 * b2, -kAmpS1 * b1};

        const uint32_t bx0 = tx_col * 64u + cx * 8u;
        const uint32_t by0 = ty * 64u + cy * 8u;

        for (uint32_t qv = 0u; qv < 2u; ++qv) {
          for (uint32_t qu = 0u; qu < 2u; ++qu) {
            const uint32_t q_i = qv * 2u + qu;
            const uint32_t q_idx = c * 4u + q_i;
            const float base01 = v0 + q1[q_i];
            const float u0 = static_cast<float>(p2_0[q_idx]);
            const float u1 = static_cast<float>(p2_1[q_idx]);
            const float dp = 0.5f * kAmpS2 * (u0 + u1);
            const float dm = 0.5f * kAmpS2 * (u0 - u1);
            float mv_arr[4];
            if (even_f) {
              mv_arr[0] = base01 + dp; mv_arr[1] = base01 + dm;
              mv_arr[2] = base01 - dp; mv_arr[3] = base01 - dm;
            } else {
              mv_arr[0] = base01 + dp; mv_arr[1] = base01 - dp;
              mv_arr[2] = base01 + dm; mv_arr[3] = base01 - dm;
            }

            for (uint32_t mv = 0u; mv < 2u; ++mv) {
              for (uint32_t mu = 0u; mu < 2u; ++mu) {
                const float pv = std::clamp(mv_arr[mv * 2u + mu], -1.0f, +1.0f);
                const int16_t pq12 = static_cast<int16_t>(fast_round_i32(pv * 4096.0f));
                const uint32_t px0 = bx0 + qu * 4u + mu * 2u;
                const uint32_t py0 = by0 + qv * 4u + mv * 2u;
                tx->luma_q12[static_cast<size_t>(py0 + 0u) * kDispW + px0 + 0u] = pq12;
                tx->luma_q12[static_cast<size_t>(py0 + 0u) * kDispW + px0 + 1u] = pq12;
                tx->luma_q12[static_cast<size_t>(py0 + 1u) * kDispW + px0 + 0u] = pq12;
                tx->luma_q12[static_cast<size_t>(py0 + 1u) * kDispW + px0 + 1u] = pq12;
              }
            }
          }
        }
      }
    }
  }

  const uint32_t r_mod8 = frame_seq & 7u;
  const uint32_t epoch9 = (frame_seq >> 3u) & 511u;

  for (uint32_t hv = 0u; hv < kHubsY; ++hv) {
    for (uint32_t hu = 0u; hu < kHubsX; ++hu) {
      const uint32_t hidx = hv * kHubsX + hu;
      const int cx_hub = static_cast<int>(64u + 128u * hu);
      const int cy_hub = static_cast<int>(64u + 128u * hv);

      for (int dy = -16; dy < 16; ++dy) {
        int16_t *drow = tx->luma_q12 + static_cast<size_t>(cy_hub + dy) * kDispW + (cx_hub - 16);
        std::memcpy(drow, kLatticeTables.bullseye_q12[dy + 16], 32u * sizeof(int16_t));
      }

      const int8_t ep_s = kLatticeTables.epoch_hub_signs[epoch9][hidx];
      for (int b = 0; b < 16; ++b) {
        int16_t bq12 = 0;
        if ((b & 1) == 0) {
          bq12 = static_cast<int16_t>(3932 * static_cast<int>(kLatticeTables.static_coord_signs[hidx][b >> 1]));
        } else {
          const int k = b >> 1;
          const int s_dyn = static_cast<int>(ep_s) *
                            static_cast<int>(kLatticeTables.dyn_scramble_signs[hidx][k]) *
                            static_cast<int>(kLatticeTables.H8[r_mod8][k]);
          bq12 = static_cast<int16_t>(3932 * s_dyn);
        }
        const int x0 = cx_hub + static_cast<int>(kLatticeTables.beacon_off_dx[b]) - 4;
        const int y0 = cy_hub + static_cast<int>(kLatticeTables.beacon_off_dy[b]) - 4;
        for (int dy = 0; dy < 8; ++dy) {
          int16_t *drow = tx->luma_q12 + static_cast<size_t>(y0 + dy) * kDispW + x0;
          for (int dx = 0; dx < 8; ++dx) drow[dx] = bq12;
        }
      }
    }
  }

  const double md_scale = std::clamp(sender->cfg.modulation_depth / 0.40, 0.25, 1.00);
  const int32_t swing_q12 = fast_round_d32(1946.0 * md_scale);
  auto *out_base = static_cast<uint8_t *>(pixels_out);
  const ptrdiff_t st = static_cast<ptrdiff_t>(stride_bytes);

  for (uint32_t y = 0u; y < kDispH; ++y) {
    const int16_t *srow = tx->luma_q12 + static_cast<size_t>(y) * kDispW;
    uint8_t *drow = out_base + static_cast<ptrdiff_t>(y) * st;
    if (pixfmt == AIRGAP_PIXFMT_RGBA32 || pixfmt == AIRGAP_PIXFMT_BGRA32) {
      for (uint32_t x = 0u; x < kDispW; ++x) {
        int32_t lin_q = 2048 + ((static_cast<int32_t>(srow[x]) * swing_q12) >> 12);
        lin_q = std::clamp(lin_q, 48, 3994);
        const uint8_t u = kGamma22Tables.q12_to_gamma22[lin_q];
        drow[x * 4u + 0u] = u;
        drow[x * 4u + 1u] = u;
        drow[x * 4u + 2u] = u;
        drow[x * 4u + 3u] = 255u;
      }
    } else {
      for (uint32_t x = 0u; x < kDispW; ++x) {
        int32_t lin_q = 2048 + ((static_cast<int32_t>(srow[x]) * swing_q12) >> 12);
        lin_q = std::clamp(lin_q, 48, 3994);
        const uint8_t u = kGamma22Tables.q12_to_gamma22[lin_q];
        write_pixel_any(drow, x, pixfmt, u, u, u);
      }
    }
  }

  sender->frames_rendered++;
  const uint64_t frame_bytes = (tx_disp_prof != 0u)
      ? (is_far_frame ? 15176ULL : 16056ULL)
      : (is_far_frame ? 13688ULL : 14568ULL);
  sender->emitted_payload_bytes += frame_bytes;
  return AIRGAP_OK;
}

// ============================================================================
// Far-Field Heavy-Defocus 728-Chip Static-Collar Homography Matcher (<= 600x360)
// ============================================================================
AIRGAP_NOINLINE static bool acquire_or_track_far_collar_homography(
    const uint16_t *lin_q12, uint32_t w, uint32_t h,
    bool have_seed_H, const double seed_H[9],
    ContinuousTransientHdr &tr,
    double H_out[9], float res_dx_out[kNumHubs], float res_dy_out[kNumHubs],
    float &out_est_tile, uint32_t &out_num_idx, double &out_rms_px,
    uint32_t min_accepted = 20u) noexcept {
  if (w < 160u || h < 120u || w > 600u || h > 360u) return false;

  static constexpr float kDispCX[4] = {0.0f, 1664.0f, 1664.0f, 0.0f};
  static constexpr float kDispCY[4] = {0.0f, 0.0f,    960.0f,  960.0f};

  auto eval_collar_z = [&](const double H[9], uint32_t u_lo, uint32_t u_hi,
                           uint32_t v_lo, uint32_t v_hi, uint32_t &out_valid) noexcept -> float {
    float corr = 0.0f, sq = 0.0f;
    uint32_t valid = 0u;
    const float max_x = static_cast<float>(w) - 2.2f;
    const float max_y = static_cast<float>(h) - 2.2f;
    for (uint32_t hv = v_lo; hv <= v_hi; ++hv) {
      const float Yc = static_cast<float>(64u + 128u * hv);
      for (uint32_t hu = u_lo; hu <= u_hi; ++hu) {
        const float Xc = static_cast<float>(64u + 128u * hu);
        const uint32_t hidx = hv * kHubsX + hu;
        float vals[8];
        float sum8 = 0.0f;
        bool ib = true;
        for (int k = 0; k < 8; ++k) {
          float cu = 0.0f, cv = 0.0f;
          project_disp_raw(H,
                           Xc + static_cast<float>(kLatticeTables.beacon_off_dx[k * 2]),
                           Yc + static_cast<float>(kLatticeTables.beacon_off_dy[k * 2]),
                           cu, cv);
          if (!(cu >= 1.2f && cv >= 1.2f && cu < max_x && cv < max_y)) {
            ib = false;
            break;
          }
          const float v = bilerp_q12_norm(lin_q12, w, h, cu, cv);
          vals[k] = v;
          sum8 += v;
        }
        if (!ib) continue;
        const float mean8 = sum8 * 0.125f;
        const int8_t *signs = kLatticeTables.static_coord_signs[hidx];
        for (int k = 0; k < 8; ++k) {
          const float dv = vals[k] - mean8;
          corr += dv * static_cast<float>(signs[k]);
          sq   += dv * dv;
        }
        ++valid;
      }
    }
    out_valid = valid;
    if (valid < 6u || sq < 1e-6f) return -1e9f;
    return corr / std::sqrt(sq);
  };

  auto refine_corners_8dof = [&](float qx[4], float qy[4], double H_best[9],
                                 uint32_t &out_valid) noexcept -> float {
    static constexpr float kModeX[8][4] = {
        {+1.0f, +1.0f, +1.0f, +1.0f},
        { 0.0f,  0.0f,  0.0f,  0.0f},
        {-1.0f, +1.0f, +1.0f, -1.0f},
        {-1.0f, +1.0f, +1.0f, -1.0f},
        {+0.58f, +0.58f, -0.58f, -0.58f},
        {-1.0f, -1.0f, +1.0f, +1.0f},
        {+1.0f, -1.0f, +1.0f, -1.0f},
        { 0.0f,  0.0f,  0.0f,  0.0f},
    };
    static constexpr float kModeY[8][4] = {
        { 0.0f,  0.0f,  0.0f,  0.0f},
        {+1.0f, +1.0f, +1.0f, +1.0f},
        {-0.58f, -0.58f, +0.58f, +0.58f},
        {+0.58f, +0.58f, -0.58f, -0.58f},
        {-1.0f, +1.0f, +1.0f, -1.0f},
        { 0.0f,  0.0f,  0.0f,  0.0f},
        {-0.35f, -0.35f, -0.35f, -0.35f},
        {-1.0f, +1.0f, -1.0f, +1.0f},
    };

    if (!solve_homography_dlt(kDispCX, kDispCY, qx, qy, 4u, H_best)) return -1e9f;

    struct StageSpec { float step; uint32_t ulo, uhi, vlo, vhi; };
    const StageSpec stages[5] = {
        {2.20f, 3u, 9u,  1u, 5u},
        {1.15f, 2u, 10u, 1u, 5u},
        {1.00f, 0u, 12u, 0u, 6u},
        {0.45f, 0u, 12u, 0u, 6u},
        {0.18f, 0u, 12u, 0u, 6u},
    };
    const int start_st = have_seed_H ? 2 : 0;
    float cur_z = -1e9f;
    uint32_t cur_v = 0u;
    for (int si = start_st; si < 5; ++si) {
      const auto &st = stages[si];
      cur_z = eval_collar_z(H_best, st.ulo, st.uhi, st.vlo, st.vhi, cur_v);
      for (int pass = 0; pass < 2; ++pass) {
        bool improved = false;
        for (int m = 0; m < 8; ++m) {
          for (int sgn = -1; sgn <= +1; sgn += 2) {
            float tx[4], ty[4];
            const float d = st.step * static_cast<float>(sgn);
            for (int c = 0; c < 4; ++c) {
              tx[c] = qx[c] + d * kModeX[m][c];
              ty[c] = qy[c] + d * kModeY[m][c];
            }
            double H_try[9];
            if (!solve_homography_dlt(kDispCX, kDispCY, tx, ty, 4u, H_try)) continue;
            uint32_t tv = 0u;
            const float tz = eval_collar_z(H_try, st.ulo, st.uhi, st.vlo, st.vhi, tv);
            if (tz > cur_z + 1e-4f) {
              cur_z = tz;
              cur_v = tv;
              for (int c = 0; c < 4; ++c) { qx[c] = tx[c]; qy[c] = ty[c]; }
              std::memcpy(H_best, H_try, sizeof(H_try));
              improved = true;
              break;
            }
          }
        }
        if (!improved) break;
      }
    }
    out_valid = cur_v;
    return eval_collar_z(H_best, 0u, 12u, 0u, 6u, out_valid);
  };

  double best_H[9] = {};
  float best_z = -1e9f;
  uint32_t best_valid = 0u;

  if (have_seed_H) {
    float qx[4], qy[4];
    for (int c = 0; c < 4; ++c) {
      project_disp_raw(seed_H, kDispCX[c], kDispCY[c], qx[c], qy[c]);
      if (!std::isfinite(qx[c]) || !std::isfinite(qy[c])) return false;
    }
    best_z = refine_corners_8dof(qx, qy, best_H, best_valid);
  } else {
    static constexpr float kFarScales[16] = {
        0.150f, 0.158f, 0.166f, 0.175f, 0.184f, 0.193f, 0.203f, 0.214f,
        0.225f, 0.236f, 0.249f, 0.262f, 0.275f, 0.290f, 0.305f, 0.320f};
    struct CoarsePeak { float sc, s, cx0, cy0; };
    CoarsePeak peaks[6] = {{-1e9f, 0, 0, 0}, {-1e9f, 0, 0, 0}, {-1e9f, 0, 0, 0},
                           {-1e9f, 0, 0, 0}, {-1e9f, 0, 0, 0}, {-1e9f, 0, 0, 0}};

    // 6 central hubs (u=5..6, v=2..4) around (X0=768, Y0=448): 48 zero-sum integer chips
    int16_t dx_disp[48], dy_disp[48], w_chip[48];
    int n_ch = 0;
    for (uint32_t hv = 2u; hv <= 4u; ++hv) {
      for (uint32_t hu = 5u; hu <= 6u; ++hu) {
        const uint32_t hidx = hv * kHubsX + hu;
        int p_cnt = 0;
        for (int k = 0; k < 8; ++k) if (kLatticeTables.static_coord_signs[hidx][k] > 0) ++p_cnt;
        const int n_cnt = 8 - p_cnt;
        const int hx = static_cast<int>(64u + 128u * hu) - 768;
        const int hy = static_cast<int>(64u + 128u * hv) - 448;
        for (int k = 0; k < 8; ++k) {
          dx_disp[n_ch] = static_cast<int16_t>(hx + kLatticeTables.beacon_off_dx[k * 2]);
          dy_disp[n_ch] = static_cast<int16_t>(hy + kLatticeTables.beacon_off_dy[k * 2]);
          w_chip[n_ch]  = static_cast<int16_t>((kLatticeTables.static_coord_signs[hidx][k] > 0) ? n_cnt : -p_cnt);
          ++n_ch;
        }
      }
    }

    int32_t row_byte_off[48];
    const int iw = static_cast<int>(w);
    const int ih = static_cast<int>(h);
    for (int si = 0; si < 16; ++si) {
      const float s = kFarScales[si];
      int min_ox = 0, max_ox = 0, min_oy = 0, max_oy = 0;
      for (int c = 0; c < 48; ++c) {
        const int ox = fast_round_i32(static_cast<float>(dx_disp[c]) * s);
        const int oy = fast_round_i32(static_cast<float>(dy_disp[c]) * s);
        row_byte_off[c] = oy * iw + ox;
        if (ox < min_ox) min_ox = ox;
        if (ox > max_ox) max_ox = ox;
        if (oy < min_oy) min_oy = oy;
        if (oy > max_oy) max_oy = oy;
      }
      const int x_lo = std::max(2 - min_ox, static_cast<int>(w * 24u / 100u));
      const int x_hi = std::min(iw - 3 - max_ox, static_cast<int>(w * 76u / 100u));
      const int y_lo = std::max(2 - min_oy, static_cast<int>(h * 22u / 100u));
      const int y_hi = std::min(ih - 3 - max_oy, static_cast<int>(h * 78u / 100u));
      if (x_lo > x_hi || y_lo > y_hi) continue;

      for (int cy = y_lo; cy <= y_hi; ++cy) {
        const int base_row = cy * iw;
        for (int cx = x_lo; cx <= x_hi; ++cx) {
          const int center_idx = base_row + cx;
          int64_t acc = 0;
          for (int c = 0; c < 48; ++c) {
            acc += static_cast<int64_t>(w_chip[c]) *
                   static_cast<int64_t>(lin_q12[center_idx + row_byte_off[c]]);
          }
          const float fsc = static_cast<float>(acc);
          if (fsc <= peaks[5].sc) continue;

          bool merged = false;
          for (int p = 0; p < 6; ++p) {
            if (peaks[p].sc > -1e8f &&
                std::abs(peaks[p].s - s) < 0.025f &&
                (static_cast<float>(cx) - peaks[p].cx0) * (static_cast<float>(cx) - peaks[p].cx0) +
                (static_cast<float>(cy) - peaks[p].cy0) * (static_cast<float>(cy) - peaks[p].cy0) < 25.0f) {
              if (fsc > peaks[p].sc) {
                peaks[p] = CoarsePeak{fsc, s, static_cast<float>(cx), static_cast<float>(cy)};
              }
              merged = true;
              break;
            }
          }
          if (!merged) {
            peaks[5] = CoarsePeak{fsc, s, static_cast<float>(cx), static_cast<float>(cy)};
          }
          for (int p = 5; p > 0; --p) {
            if (peaks[p].sc > peaks[p - 1].sc) std::swap(peaks[p], peaks[p - 1]);
          }
        }
      }
    }

    for (int p = 0; p < 6; ++p) {
      if (peaks[p].sc <= 0.0f) break;
      float qx[4], qy[4];
      for (int c = 0; c < 4; ++c) {
        qx[c] = peaks[p].cx0 + (kDispCX[c] - 768.0f) * peaks[p].s;
        qy[c] = peaks[p].cy0 + (kDispCY[c] - 448.0f) * peaks[p].s;
      }
      double H_cand[9];
      uint32_t cand_valid = 0u;
      const float cz = refine_corners_8dof(qx, qy, H_cand, cand_valid);
      if (cz > best_z) {
        best_z = cz;
        best_valid = cand_valid;
        std::memcpy(best_H, H_cand, sizeof(H_cand));
      }
    }
  }

  if (best_valid < 20u || best_z < 8.5f) return false;

  float p0x, p0y, p1x, p1y, p2x, p2y;
  project_disp_raw(best_H, 832.0f, 448.0f, p0x, p0y);
  project_disp_raw(best_H, 896.0f, 448.0f, p1x, p1y);
  project_disp_raw(best_H, 832.0f, 512.0f, p2x, p2y);
  const float est_t = 0.5f * (std::hypot(p1x - p0x, p1y - p0y) + std::hypot(p2x - p0x, p2y - p0y));
  if (!(est_t >= 7.5f && est_t <= 26.0f)) return false;

  // A probe can lose to an existing fit. Keep its hub list and mask intact
  // until we know this projection is acceptable. clean_nodes is scratch.
  static_assert(kNumHubs <= sizeof(tr.clean_nodes) / sizeof(tr.clean_nodes[0]));
  uint32_t n_idx = 0u;
  const float max_x = static_cast<float>(w) - 3.0f;
  const float max_y = static_cast<float>(h) - 3.0f;
  for (uint32_t hv = 0u; hv < kHubsY; ++hv) {
    for (uint32_t hu = 0u; hu < kHubsX; ++hu) {
      const float Xc = static_cast<float>(64u + 128u * hu);
      const float Yc = static_cast<float>(64u + 128u * hv);
      float cu = 0.0f, cv = 0.0f;
      project_disp_raw(best_H, Xc, Yc, cu, cv);
      if (!(cu >= 3.0f && cv >= 3.0f && cu < max_x && cv < max_y)) continue;
      IndexedHub ih{};
      ih.u = static_cast<int16_t>(hu);
      ih.v = static_cast<int16_t>(hv);
      ih.cx = cu;
      ih.cy = cv;
      ih.l_black = 0.35f;
      ih.l_white = 0.65f;
      tr.clean_nodes[n_idx++] = ih;
    }
  }
  if (n_idx < 20u || n_idx < min_accepted) return false;

  std::memset(res_dx_out, 0, kNumHubs * sizeof(float));
  std::memset(res_dy_out, 0, kNumHubs * sizeof(float));
  std::memset(tr.hub_detected, 0, sizeof(tr.hub_detected));
  std::memcpy(tr.idx_nodes, tr.clean_nodes, n_idx * sizeof(IndexedHub));
  for (uint32_t i = 0u; i < n_idx; ++i) {
    const IndexedHub &h_node = tr.idx_nodes[i];
    tr.hub_detected[static_cast<uint32_t>(h_node.v) * kHubsX +
                    static_cast<uint32_t>(h_node.u)] = 1u;
  }

  std::memcpy(H_out, best_H, sizeof(best_H));
  out_est_tile = est_t;
  out_num_idx  = n_idx;
  out_rms_px   = 0.12;
  return true;
}

// ============================================================================
// Production Zero-Allocation Receiver Pipeline (Compact <= 4.8 MiB Arena!)
// ============================================================================
void reset_continuous_receiver(airgap_receiver_t *receiver) noexcept {
  if (receiver == nullptr || receiver->cont_persistent == nullptr ||
      receiver->cont_persistent_bytes < sizeof(ContinuousPersistent)) {
    return;
  }
  std::memset(receiver->cont_persistent, 0, receiver->cont_persistent_bytes);
  auto *ps = reinterpret_cast<ContinuousPersistent *>(receiver->cont_persistent);
  ps->magic = kContPersistMagic;
  // A short optical sequence cannot establish the full fountain packet index.
  ps->require_descriptor = receiver->fountain_initialized;
  for (uint32_t i = 0u; i < kTotalSm1Slots; ++i) ps->sm1_ring[i].fseq = 0xFFFFFFFFu;
  for (uint32_t i = 0u; i < kTotalFarSlots; ++i) ps->far_ring[i].fseq = 0xFFFFFFFFu;
  for (uint32_t i = 0u; i < kTotalS0Slots;  ++i) ps->s0_ring[i].fseq  = 0xFFFFFFFFu;
  for (uint32_t i = 0u; i < kTotalS1Slots;  ++i) ps->s1_ring[i].fseq  = 0xFFFFFFFFu;
  for (uint32_t i = 0u; i < kTotalS2Slots;  ++i) ps->s2_ring[i].fseq  = 0xFFFFFFFFu;
  receiver->continuous_initialized = true;
}

// Gate each BootFar half against pinned or latched session metadata before
// touching bootfar_ring so foreign senders cannot poison or splice slots.
static inline bool accept_bootfar_half_metadata(const airgap_receiver_t *receiver,
                                                uint8_t half_b, uint64_t d51) noexcept {
  const uint32_t expected_seed =
      receiver->fountain_initialized ? receiver->session_seed : receiver->cfg.session_seed;
  if (half_b == 0u) {
    const uint32_t half_fb = static_cast<uint32_t>(d51 & 0x3FFFFFFULL);
    const uint32_t half_seed_lo25 = static_cast<uint32_t>((d51 >> 26u) & 0x1FFFFFFULL);
    if (expected_seed != 0u && half_seed_lo25 != (expected_seed & 0x1FFFFFFu)) return false;
    if (receiver->fountain_initialized && half_fb != receiver->raw_fountain_bytes) return false;
    return true;
  }
  const uint32_t half_seed_hi7 = static_cast<uint32_t>(d51 & 0x7FULL);
  const uint8_t half_ep8 = static_cast<uint8_t>((d51 >> 39u) & 0xFFULL);
  const uint32_t half_marker4 = static_cast<uint32_t>((d51 >> 47u) & 0xFULL);
  if (half_marker4 != 0x5u && half_marker4 != 0x6u) return false;
  const uint32_t half_dprof = (half_marker4 == 0x6u) ? 1u : 0u;
  if (expected_seed != 0u && half_seed_hi7 != ((expected_seed >> 25u) & 0x7Fu)) return false;
  if (receiver->has_latched_epoch && ((half_ep8 ^ receiver->latched_epoch) & 0xFFu) != 0u) return false;
  if (receiver->has_latched_display_profile && receiver->latched_display_profile != half_dprof) return false;
  return true;
}

AIRGAP_NOINLINE airgap_status_t ingest_continuous_frame(
    airgap_receiver_t *receiver,
    uint32_t pixfmt,
    const void *pixels,
    uint32_t width,
    uint32_t height,
    size_t stride_bytes,
    airgap_frame_stats_t *out_stats) noexcept {
  airgap_frame_stats_t stats{};
  stats.unique_blocks_collected = receiver->unique_blocks;
  stats.blocks_needed = receiver->total_blocks;
  stats.transfer_complete = receiver->transfer_complete ? 1u : 0u;
  stats.detected_display_profile = receiver->latched_display_profile;
  stats.measured_px_per_tile = 0.0;
  stats.mean_pilot_snr_db = receiver->ema_pilot_snr_db;

#if !defined(__wasm__)
  const auto t_start = std::chrono::steady_clock::now();
#endif

  uint16_t *lin_q12 = receiver->lin_plane_q12;
  const auto *src_base = static_cast<const uint8_t *>(pixels);
  const ptrdiff_t st_bytes = static_cast<ptrdiff_t>(stride_bytes);

  auto linearize_rows = [&](uint32_t y_begin, uint32_t y_end) noexcept {
    if (y_begin >= y_end) return;
    const uint16_t *AIRGAP_RESTRICT lut = kGamma22Tables.gamma22_to_q12;
    switch (pixfmt) {
      // Red and blue have equal weights. Both layouts share the per-ISA 16-pixel
      // uniform/achromatic fast path and chromatic kernel in KernelTable.
      case AIRGAP_PIXFMT_BGRA32:
      case AIRGAP_PIXFMT_RGBA32:
        receiver->kt->linearize_rgba_q12(
            src_base + static_cast<ptrdiff_t>(y_begin) * st_bytes,
            st_bytes,
            lin_q12 + static_cast<size_t>(y_begin) * width,
            width,
            y_end - y_begin,
            lut);
        break;
      case AIRGAP_PIXFMT_BGR24:
      case AIRGAP_PIXFMT_RGB24:
        for (uint32_t y = y_begin; y < y_end; ++y) {
          const uint8_t *AIRGAP_RESTRICT s = src_base + static_cast<ptrdiff_t>(y) * st_bytes;
          uint16_t *AIRGAP_RESTRICT d = lin_q12 + static_cast<size_t>(y) * width;
          for (uint32_t x = 0u; x < width; ++x) {
            d[x] = static_cast<uint16_t>((static_cast<uint32_t>(lut[s[x * 3u + 0u]]) + 2u * static_cast<uint32_t>(lut[s[x * 3u + 1u]]) + static_cast<uint32_t>(lut[s[x * 3u + 2u]]) + 2u) >> 2u);
          }
        }
        break;
      default:
        for (uint32_t y = y_begin; y < y_end; ++y) {
          const uint8_t *AIRGAP_RESTRICT s = src_base + static_cast<ptrdiff_t>(y) * st_bytes;
          uint16_t *AIRGAP_RESTRICT d = lin_q12 + static_cast<size_t>(y) * width;
          for (uint32_t x = 0u; x < width; ++x) {
            d[x] = lut[s[x]];
          }
        }
        break;
    }
  };

  uint8_t *tr_base = receiver->cont_transient;
  auto &tr = *reinterpret_cast<ContinuousTransientHdr *>(tr_base);
  uint8_t *overlay_base = tr_base + align_up_64(sizeof(ContinuousTransientHdr));

  auto *ps_cand = reinterpret_cast<ContinuousPersistent *>(receiver->cont_persistent);
  const bool have_live_ps = receiver->continuous_initialized && (ps_cand->magic == kContPersistMagic);
  if (have_live_ps && ps_cand->prev_cam_w &&
      (ps_cand->prev_cam_w != width || ps_cand->prev_cam_h != height))
    reset_continuous_receiver(receiver);



  uint32_t lin_y0 = 0u, lin_y1 = height;
  if (have_live_ps && ps_cand->tracked_valid && ps_cand->last_num_idx >= 78u) {
    const double d_ref = std::abs(ps_cand->H[8]);
    const double d0 = ps_cand->H[6] * (-48.0)  + ps_cand->H[7] * (-48.0)  + ps_cand->H[8];
    const double d1 = ps_cand->H[6] * (1712.0) + ps_cand->H[7] * (-48.0)  + ps_cand->H[8];
    const double d2 = ps_cand->H[6] * (1712.0) + ps_cand->H[7] * (1008.0) + ps_cand->H[8];
    const double d3 = ps_cand->H[6] * (-48.0)  + ps_cand->H[7] * (1008.0) + ps_cand->H[8];
    if (d_ref > 1e-6 && d0 > 0.25 * d_ref && d1 > 0.25 * d_ref && d2 > 0.25 * d_ref && d3 > 0.25 * d_ref) {
      float cu0, cv0, cu1, cv1, cu2, cv2, cu3, cv3;
      project_disp_mesh(ps_cand->H, ps_cand->hub_res_dx, ps_cand->hub_res_dy, -48.0f,   -48.0f,  cu0, cv0);
      project_disp_mesh(ps_cand->H, ps_cand->hub_res_dx, ps_cand->hub_res_dy, 1712.0f,  -48.0f,  cu1, cv1);
      project_disp_mesh(ps_cand->H, ps_cand->hub_res_dx, ps_cand->hub_res_dy, 1712.0f, 1008.0f,  cu2, cv2);
      project_disp_mesh(ps_cand->H, ps_cand->hub_res_dx, ps_cand->hub_res_dy, -48.0f,  1008.0f,  cu3, cv3);
      const float min_vy = std::min({cv0, cv1, cv2, cv3});
      const float max_vy = std::max({cv0, cv1, cv2, cv3});
      const float safe_tile = (ps_cand->est_px_per_tile >= 0.0f && ps_cand->est_px_per_tile <= 4096.0f)
          ? ps_cand->est_px_per_tile
          : 64.0f;
      const int margin_y = (ps_cand->last_num_idx >= 88u)
          ? std::max(36, static_cast<int>(std::ceil(safe_tile * 1.15f)))
          : std::max(96, static_cast<int>(std::ceil(safe_tile * 2.5f)));
      if (std::isfinite(min_vy) && std::isfinite(max_vy) && max_vy >= min_vy) {
        const float min_c = std::clamp(min_vy, -65536.0f, 65536.0f);
        const float max_c = std::clamp(max_vy, -65536.0f, 65536.0f);
        lin_y0 = static_cast<uint32_t>(std::clamp(static_cast<int>(std::floor(min_c)) - margin_y, 0, static_cast<int>(height)));
        lin_y1 = static_cast<uint32_t>(std::clamp(static_cast<int>(std::ceil(max_c))  + margin_y, 0, static_cast<int>(height)));
        if (lin_y1 <= lin_y0) { lin_y0 = 0u; lin_y1 = height; }
      }
    }
  }
  linearize_rows(lin_y0, lin_y1);

  bool lattice_ok = false;
  bool used_blob_now = have_live_ps ? ps_cand->last_used_blob : false;
  uint32_t num_idx = 0u;
  double reproj_rms = 0.0;
  double H_loc[9] = {};
  float est_tile_loc = 0.0f;

  if (have_live_ps && ps_cand->tracked_valid) {
    lattice_ok = try_lock_tracked_lattice(lin_q12, width, height, *ps_cand, tr, num_idx, reproj_rms);
    if (lattice_ok) {
      std::memcpy(H_loc, ps_cand->H, sizeof(H_loc));
      std::memcpy(tr.hub_res_dx, ps_cand->hub_res_dx, sizeof(tr.hub_res_dx));
      std::memcpy(tr.hub_res_dy, ps_cand->hub_res_dy, sizeof(tr.hub_res_dy));
      est_tile_loc = ps_cand->est_px_per_tile;
    } else if (ps_cand->last_used_blob && width <= 600u && height <= 360u) {
      if (lin_y0 > 0u) linearize_rows(0u, lin_y0);
      if (lin_y1 < height) linearize_rows(lin_y1, height);
      lin_y0 = 0u;
      lin_y1 = height;
      lattice_ok = acquire_or_track_far_collar_homography(
          lin_q12, width, height, /*have_seed_H=*/true, ps_cand->H,
          tr, H_loc, tr.hub_res_dx, tr.hub_res_dy, est_tile_loc, num_idx, reproj_rms);
      if (lattice_ok) used_blob_now = true;
    }
  }

  if (!lattice_ok) {
    if (lin_y0 > 0u) linearize_rows(0u, lin_y0);
    if (lin_y1 < height) linearize_rows(lin_y1, height);
    used_blob_now = false;
    const uint32_t w2 = width >> 1u, h2 = height >> 1u;
    const uint32_t w4 = w2 >> 1u,    h4 = h2 >> 1u;
    const uint32_t w8 = w4 >> 1u,    h8 = h4 >> 1u;

    auto &p1 = *reinterpret_cast<ContinuousPhase1Scratch *>(overlay_base);
    uint8_t *p1_after = overlay_base + align_up_64(sizeof(ContinuousPhase1Scratch));
    auto *pyr2 = reinterpret_cast<uint16_t *>(p1_after);
    auto *pyr4 = pyr2 + static_cast<size_t>(w2 + 2u) * (h2 + 2u);
    auto *pyr8 = pyr4 + static_cast<size_t>(w4 + 2u) * (h4 + 2u);
    const size_t pyr_bytes = align_up_64(
        (static_cast<size_t>(w2 + 2u) * (h2 + 2u) +
         static_cast<size_t>(w4 + 2u) * (h4 + 2u) +
         static_cast<size_t>(w8 + 2u) * (h8 + 2u)) * sizeof(uint16_t));
    auto *integ_ring32 = reinterpret_cast<uint32_t *>(p1_after + pyr_bytes);

    if (w2 >= 8u && h2 >= 8u) receiver->kt->pyr_downsample_2x_q12(lin_q12, width, pyr2, w2, h2);
    if (w4 >= 8u && h4 >= 8u) receiver->kt->pyr_downsample_2x_q12(pyr2, w2, pyr4, w4, h4);
    if (w8 >= 8u && h8 >= 8u) receiver->kt->pyr_downsample_2x_q12(pyr4, w4, pyr8, w8, h8);

    uint32_t num_cands = 0u;
    uint32_t n_saved_7of8 = 0u;
    detect_bullseyes_on_plane(pyr8, w8, h8, 8.0f, lin_q12, width, height, false, integ_ring32, p1, num_cands);
    const uint32_t n_pyr8 = num_cands;
    detect_bullseyes_on_plane(pyr4, w4, h4, 4.0f, lin_q12, width, height, false, integ_ring32, p1, num_cands, false, false, &n_saved_7of8);
    const uint32_t n_pyr4_only = num_cands - n_pyr8;
    const uint32_t n_saved4 = std::min<uint32_t>(n_pyr4_only, 192u);
    if (n_saved4 > 0u) std::memcpy(p1.saved_coarse, p1.cands + n_pyr8, n_saved4 * sizeof(BullCand));

    dedup_candidates(p1, num_cands);
    if (num_cands >= 4u) {
      lattice_ok = assemble_and_index_lattice(
          lin_q12, width, height, num_cands, p1, tr, H_loc, tr.hub_res_dx, tr.hub_res_dy,
          est_tile_loc, num_idx, reproj_rms);
    }

    if (!lattice_ok) {
      const uint64_t px_area = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
      // Include the mobile 768 x 768 (589,824 px) camera tier in the three-frame fallback schedule.
      const bool time_slice_cold = (px_area >= 768ULL * 768ULL);
      const bool large_frame     = (px_area > 1150000ULL);
      const uint32_t cold_slot   = (receiver->diag.frames_ingested > 0u)
          ? ((receiver->diag.frames_ingested - 1u) % 3u)
          : 0u;

      if (large_frame) {
        // First try saved 7/8-ray near-misses from pyr4 (~0.10 ms, runs every frame before pyr2!).
        if (n_saved_7of8 > 0u) {
          std::memcpy(p1.cands, p1.saved_coarse, n_saved4 * sizeof(BullCand));
          num_cands = n_saved4;
          for (uint32_t si_p = 0u; si_p < n_saved_7of8; ++si_p) {
            const RawPeak &pk = p1.raw_peaks[3840u + si_p];
            const float sc_f = static_cast<float>(pk.pad);
            float full_cx = (static_cast<float>(pk.bx) + 0.5f) * sc_f;
            float full_cy = (static_cast<float>(pk.by) + 0.5f) * sc_f;
            float full_rad = static_cast<float>(pk.r3) * sc_f;
            float lb = 0.0f, lw = 0.0f;
            if (refine_bullseye_fullres(lin_q12, width, height, full_cx, full_cy, full_rad, lb, lw, false, 0, true)) {
              if (num_cands < 512u) {
                const float ctr = std::max(0.01f, lw - lb);
                p1.cands[num_cands++] = BullCand{full_cx, full_cy, full_rad, ctr * ctr * std::sqrt(std::min(full_rad, 24.0f)), lb, lw};
              }
            }
          }
          if (num_cands > n_saved4) {
            dedup_candidates(p1, num_cands);
            if (num_cands >= 4u) {
              lattice_ok = assemble_and_index_lattice(
                  lin_q12, width, height, num_cands, p1, tr, H_loc, tr.hub_res_dx, tr.hub_res_dy,
                  est_tile_loc, num_idx, reproj_rms);
            }
          }
        }
        if (!lattice_ok) {
          if (cold_slot == 0u) {
            // Slot 0: pyr2 normal + saved 7/8-ray fallback (single pyr2 integral pass!)
            std::memcpy(p1.cands, p1.saved_coarse, n_saved4 * sizeof(BullCand));
            num_cands = n_saved4;
            uint32_t n_saved2_7of8 = 0u;
            detect_bullseyes_on_plane(
                pyr2, w2, h2, 2.0f, lin_q12, width, height, false,
                integ_ring32, p1, num_cands, false, false, &n_saved2_7of8);
            dedup_candidates(p1, num_cands);
            if (num_cands >= 4u) {
              lattice_ok = assemble_and_index_lattice(
                  lin_q12, width, height, num_cands, p1, tr, H_loc, tr.hub_res_dx, tr.hub_res_dy,
                  est_tile_loc, num_idx, reproj_rms);
            }
            if (!lattice_ok && n_saved2_7of8 > 0u) {
              const uint32_t base_c = std::min<uint32_t>(num_cands, 192u);
              num_cands = base_c;
              for (uint32_t si_p = 0u; si_p < n_saved2_7of8; ++si_p) {
                const RawPeak &pk = p1.raw_peaks[3840u + si_p];
                const float sc_f = static_cast<float>(pk.pad);
                float full_cx = (static_cast<float>(pk.bx) + 0.5f) * sc_f;
                float full_cy = (static_cast<float>(pk.by) + 0.5f) * sc_f;
                float full_rad = static_cast<float>(pk.r3) * sc_f;
                float lb = 0.0f, lw = 0.0f;
                if (refine_bullseye_fullres(lin_q12, width, height, full_cx, full_cy, full_rad, lb, lw, false, 0, true)) {
                  if (num_cands < 512u) {
                    const float ctr = std::max(0.01f, lw - lb);
                    p1.cands[num_cands++] = BullCand{full_cx, full_cy, full_rad, ctr * ctr * std::sqrt(std::min(full_rad, 24.0f)), lb, lw};
                  }
                }
              }
              if (num_cands > base_c) {
                dedup_candidates(p1, num_cands);
                if (num_cands >= 4u) {
                  lattice_ok = assemble_and_index_lattice(
                      lin_q12, width, height, num_cands, p1, tr, H_loc, tr.hub_res_dx, tr.hub_res_dy,
                      est_tile_loc, num_idx, reproj_rms);
                }
              }
            }
          } else if (cold_slot == 1u) {
            // Slot 1: blob_fallback on pyr4 (fast low-contrast/defocus coarse scan)
            num_cands = 0u;
            detect_bullseyes_on_plane(pyr4, w4, h4, 4.0f, lin_q12, width, height, true, integ_ring32, p1, num_cands);
            dedup_candidates(p1, num_cands);
            if (num_cands >= 6u) {
              lattice_ok = assemble_and_index_lattice(
                  lin_q12, width, height, num_cands, p1, tr, H_loc, tr.hub_res_dx, tr.hub_res_dy,
                  est_tile_loc, num_idx, reproj_rms, /*low_contrast_blur=*/true);
              if (lattice_ok) used_blob_now = true;
            }
          } else {
            // Slot 2: blob_fallback on pyr2 (low-contrast/defocus fine scan)
            num_cands = 0u;
            detect_bullseyes_on_plane(pyr2, w2, h2, 2.0f, lin_q12, width, height, true, integ_ring32, p1, num_cands);
            dedup_candidates(p1, num_cands);
            if (num_cands >= 6u) {
              lattice_ok = assemble_and_index_lattice(
                  lin_q12, width, height, num_cands, p1, tr, H_loc, tr.hub_res_dx, tr.hub_res_dy,
                  est_tile_loc, num_idx, reproj_rms, /*low_contrast_blur=*/true);
              if (lattice_ok) used_blob_now = true;
            }
          }
        }
      } else {
        std::memcpy(p1.cands, p1.saved_coarse, n_saved4 * sizeof(BullCand));
        num_cands = n_saved4;
        detect_bullseyes_on_plane(
            pyr2, w2, h2, 2.0f, lin_q12, width, height, false,
            integ_ring32, p1, num_cands, false, false, &n_saved_7of8);
        const uint32_t n_pyr2_only = num_cands - n_saved4;
        const uint32_t n_saved2 = std::min<uint32_t>(n_pyr2_only, 192u);
        if (n_saved2 > 0u) std::memcpy(p1.saved_coarse, p1.cands + n_saved4, n_saved2 * sizeof(BullCand));

        dedup_candidates(p1, num_cands);
        if (num_cands >= 4u) {
          lattice_ok = assemble_and_index_lattice(
              lin_q12, width, height, num_cands, p1, tr, H_loc, tr.hub_res_dx, tr.hub_res_dy,
              est_tile_loc, num_idx, reproj_rms);
        }

        if (!lattice_ok && (!time_slice_cold || cold_slot == 1u)) {
          std::memcpy(p1.cands, p1.saved_coarse, n_saved2 * sizeof(BullCand));
          num_cands = n_saved2;
          detect_bullseyes_on_plane(
              lin_q12, width, height, 1.0f, lin_q12, width, height, false,
              integ_ring32, p1, num_cands);
          dedup_candidates(p1, num_cands);
          if (num_cands >= 4u) {
            lattice_ok = assemble_and_index_lattice(
                lin_q12, width, height, num_cands, p1, tr, H_loc, tr.hub_res_dx, tr.hub_res_dy,
                est_tile_loc, num_idx, reproj_rms);
          }
        }

        if (!lattice_ok && (!time_slice_cold || cold_slot == 0u) && n_saved_7of8 > 0u) {
          const uint32_t base_c = std::min<uint32_t>(num_cands, 192u);
          num_cands = base_c;
          for (uint32_t si_p = 0u; si_p < n_saved_7of8; ++si_p) {
            const RawPeak &pk = p1.raw_peaks[3840u + si_p];
            const float sc_f = static_cast<float>(pk.pad);
            float full_cx = (static_cast<float>(pk.bx) + 0.5f) * sc_f;
            float full_cy = (static_cast<float>(pk.by) + 0.5f) * sc_f;
            float full_rad = static_cast<float>(pk.r3) * sc_f;
            float lb = 0.0f, lw = 0.0f;
            if (refine_bullseye_fullres(
                    lin_q12, width, height, full_cx, full_cy, full_rad, lb, lw, false, 0, true)) {
              if (num_cands < 512u) {
                const float ctr = std::max(0.01f, lw - lb);
                p1.cands[num_cands++] = BullCand{full_cx, full_cy, full_rad, ctr * ctr * std::sqrt(std::min(full_rad, 24.0f)), lb, lw};
              }
            }
          }
          if (num_cands > base_c) {
            dedup_candidates(p1, num_cands);
            if (num_cands >= 6u) {
              lattice_ok = assemble_and_index_lattice(
                  lin_q12, width, height, num_cands, p1, tr, H_loc, tr.hub_res_dx, tr.hub_res_dy,
                  est_tile_loc, num_idx, reproj_rms);
            }
          }
        }

        if (!lattice_ok && (!time_slice_cold || cold_slot == 2u)) {
          num_cands = 0u;
          detect_bullseyes_on_plane(pyr2, w2, h2, 2.0f, lin_q12, width, height, true, integ_ring32, p1, num_cands);
          detect_bullseyes_on_plane(lin_q12, width, height, 1.0f, lin_q12, width, height, true, integ_ring32, p1, num_cands);
          dedup_candidates(p1, num_cands);
          if (num_cands >= 6u) {
            lattice_ok = assemble_and_index_lattice(
                lin_q12, width, height, num_cands, p1, tr, H_loc, tr.hub_res_dx, tr.hub_res_dy,
                est_tile_loc, num_idx, reproj_rms, /*low_contrast_blur=*/true);
            if (lattice_ok) used_blob_now = true;
          }
        }
      }
    }

    if (!lattice_ok && width <= 600u && height <= 360u) {
      lattice_ok = acquire_or_track_far_collar_homography(
          lin_q12, width, height, /*have_seed_H=*/false, nullptr,
          tr, H_loc, tr.hub_res_dx, tr.hub_res_dy, est_tile_loc, num_idx, reproj_rms);
      if (lattice_ok) used_blob_now = true;
    }
  }

  if (lattice_ok && !used_blob_now && num_idx < 64u && width <= 600u && height <= 360u) {
    if (lin_y0 > 0u) { linearize_rows(0u, lin_y0); lin_y0 = 0u; }
    if (lin_y1 < height) { linearize_rows(lin_y1, height); lin_y1 = height; }
    double H_up[9] = {};
    float res_dx_up[kNumHubs] = {}, res_dy_up[kNumHubs] = {};
    float tile_up = 0.0f;
    uint32_t n_up = 0u;
    double rms_up = 0.0;
    if (acquire_or_track_far_collar_homography(
            lin_q12, width, height, /*have_seed_H=*/true, H_loc,
            tr, H_up, res_dx_up, res_dy_up, tile_up, n_up, rms_up, num_idx + 1u) &&
        n_up > num_idx) {
      std::memcpy(H_loc, H_up, sizeof(H_loc));
      std::memcpy(tr.hub_res_dx, res_dx_up, sizeof(tr.hub_res_dx));
      std::memcpy(tr.hub_res_dy, res_dy_up, sizeof(tr.hub_res_dy));
      est_tile_loc = tile_up;
      num_idx = n_up;
      reproj_rms = rms_up;
      used_blob_now = true;
    }
  }

#if !defined(__wasm__)
  const auto t_after_grid = std::chrono::steady_clock::now();
  const uint32_t grid_us = static_cast<uint32_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(t_after_grid - t_start).count());
#endif

  auto lost_lock = [&]() noexcept -> airgap_status_t {
    if (have_live_ps) {
      ps_cand->tracked_valid = false;
      expire_observations(*ps_cand, receiver->diag.frames_ingested + 9u);
      if (kVideoCombine || kVideoTear) std::memset(ps_cand->prev_tile_valid, 0, sizeof(ps_cand->prev_tile_valid));
    }
    airgap_receiver_diagnostics_t &dg = receiver->diag;
    airgap_receiver_diagnostics_t empty{};
    empty.frames_ingested = dg.frames_ingested;
    empty.frames_locked   = dg.frames_locked;
    std::memcpy(empty.level_decoded_total,  dg.level_decoded_total,  sizeof(dg.level_decoded_total));
    std::memcpy(empty.level_rejected_total, dg.level_rejected_total, sizeof(dg.level_rejected_total));
#if !defined(__wasm__)
    empty.registration_us = grid_us;
#endif
    dg = empty;
    receiver->last_rx_locked = false;
    if (out_stats != nullptr) *out_stats = stats;
    return AIRGAP_NEED_MORE;
  };

  if (!lattice_ok) return lost_lock();

  uint32_t dom_fseq = 0u;
  float mean_alpha = 0.0f, mean_beta = 0.0f;
  double collar_snr_db = 0.0;
  uint32_t vis_tiles = 0u, crop_tiles = 0u;

  const bool hdr_ok = decode_hub_beacons_and_fseq(
      lin_q12, width, height,
      have_live_ps ? ps_cand->has_last_fseq : false,
      have_live_ps ? ps_cand->epoch_confirmed : false,
      have_live_ps ? ps_cand->last_fseq : 0u,
      used_blob_now,
      H_loc, tr.hub_res_dx, tr.hub_res_dy,
      tr, num_idx,
      dom_fseq, mean_alpha, mean_beta, collar_snr_db, vis_tiles, crop_tiles);

  if (!hdr_ok) return lost_lock();

  if (!receiver->continuous_initialized || ps_cand->magic != kContPersistMagic) {
    reset_continuous_receiver(receiver);
  }

  ContinuousPersistent &ps = *ps_cand;
  const uint32_t entry_ref = ps.ref_full_fseq;
  const bool had_reference = ps.has_ref_full_fseq;
  const bool had_fountain = receiver->fountain_initialized;
  std::memcpy(ps.H, H_loc, sizeof(H_loc));
  std::memcpy(ps.hub_res_dx, tr.hub_res_dx, sizeof(ps.hub_res_dx));
  std::memcpy(ps.hub_res_dy, tr.hub_res_dy, sizeof(ps.hub_res_dy));
  ps.est_px_per_tile = est_tile_loc;
  ps.last_used_blob  = used_blob_now;
  ps.tracked_valid   = true;
  ps.prev_cam_w      = width;
  ps.prev_cam_h      = height;
  ps.last_num_idx    = num_idx;
  if (!ps.has_last_fseq || !ps.epoch_confirmed) {
    ps.last_fseq     = dom_fseq;
    ps.has_last_fseq = true;
  } else {
    int dq = static_cast<int>((dom_fseq + 4096u - ps.last_fseq) & 4095u);
    if (dq >= 2048) dq -= 4096;
    if (dq >= -16 && dq <= 1500) {
      ps.last_fseq = dom_fseq;
    } else {
      ps.epoch_confirmed = false;
    }
  }

  const bool support_large = (static_cast<uint64_t>(AIRGAP_MANIFEST_WIRE_BYTES) +
                              receiver->cfg.max_transfer_bytes) > 262208ULL;
  auto *large_stage = support_large
      ? reinterpret_cast<LargeBlockStage *>(
            reinterpret_cast<uint8_t *>(&ps) + align_up_64(sizeof(ContinuousPersistent)))
      : nullptr;

  auto &p2 = *reinterpret_cast<ContinuousPhase2Scratch *>(overlay_base);
  const bool sample_s2 = (est_tile_loc >= 42.5f);
  uint32_t glared_tiles = 0u;
  resample_visible_tiles(
      receiver->kt, lin_q12, width, height, sample_s2,
      ps.H, ps.hub_res_dx, ps.hub_res_dy,
      tr, ps, p2, vis_tiles, glared_tiles);

#if !defined(__wasm__)
  const auto t_after_res = std::chrono::steady_clock::now();
  const uint32_t res_us = static_cast<uint32_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(t_after_res - t_after_grid).count());
#endif

  ScanSplit split{};
  if (kVideoTear && mean_alpha > 0.015f) {
    split = find_split(tr, num_idx, dom_fseq, est_tile_loc);
    if (split.valid) route_split(split, tr, ps, p2, sample_s2);
  }
  const unsigned focus = kVideoFocus && sample_s2 ? focus_mask(lin_q12, width, height, tr, num_idx, ps) : 0u;
  const uint32_t capture = receiver->diag.frames_ingested;
  expire_observations(ps, capture);
  p2.num_conv = 0u;
  p2.num_unver = 0u;
  uint32_t mrc_combines = 0u;
  uint32_t sic_cancels  = 0u;
  uint32_t crc_rej      = 0u;
  uint32_t already_dec_frame = 0u;
  uint32_t dec_per_shell[5] = {};
  uint32_t rej_per_shell[5] = {};
  auto shell_diag_idx = [](uint16_t rk) noexcept -> uint32_t {
    return (rk == 4u) ? 0u : ((rk == 3u) ? 1u : static_cast<uint32_t>(rk + 2u));
  };
  double   shell_sig2[5] = {};
  double   shell_var2[5] = {};
  uint32_t shell_cnt[5]  = {};
  auto accum_shell_snr = [&](uint32_t lv, float sig_amp, float obs_val, float noise_std, float interf_amp) noexcept {
    const float e2 = obs_val * obs_val;
    const float phys_n = noise_std * (1.0f / 2.2f);
    const float n2 = phys_n * phys_n + interf_amp * interf_amp;
    const float emp_s2 = std::max(0.0f, e2 - 0.65f * n2);
    const float eff_s2 = std::min(sig_amp * sig_amp, emp_s2);
    shell_sig2[lv] += static_cast<double>(eff_s2);
    shell_var2[lv] += static_cast<double>(std::max(1e-6f, n2));
    shell_cnt[lv]++;
  };

  // Deterministic per-shell Bobcat Stage-2 escalation compute governor:
  //   - Check hard signs with BOBCAT_FLAG_GREEDY_ONLY before spending escalation tokens.
  //   - Partitioned Stage-2 escalation pools prevent 50/50-blended S0/S1 from starving S2 orthogonal W_01/W_10!
  int32_t tok_core = 8000;  // Sm1 + Sfar + S0 Stage-2 escalation budget
  int32_t tok_s1   = sample_s2 ? 12000 : 4500; // S1 Stage-2 escalation budget (1080x768 has sample_s2==false)
  int32_t tok_s2   = 36000; // S2 Stage-2 escalation budget (S2 only runs @ >=42.5 px/tile; Stage 1 costs 0 esc tokens!)
  auto spend_esc_tokens = [&](int32_t cost, uint16_t shell_kind) noexcept -> bool {
    int32_t &pool = (shell_kind == 2u) ? tok_s2 : ((shell_kind == 1u) ? tok_s1 : tok_core);
    if (pool < cost) return false;
    pool -= cost;
    return true;
  };
  auto refund_esc_tokens = [&](int32_t refund, uint16_t shell_kind) noexcept {
    int32_t &pool = (shell_kind == 2u) ? tok_s2 : ((shell_kind == 1u) ? tok_s1 : tok_core);
    pool += refund;
  };

  // A valid data unit identifies its epoch and cyclic timing slot, but not the
  // complete fountain descriptor. Never mix a known foreign capture into
  // the decoder, including units that converged before its first bootstrap.
  bool descriptor_conflict = false;
  bool distant_reference = false;
  bool descriptor_seen = false;
  int frame_q_shift = 0;
  bool have_frame_ep8 = receiver->has_latched_epoch;
  uint8_t frame_cand_ep8 = static_cast<uint8_t>(
      receiver->has_latched_epoch ? (receiver->latched_epoch & 0xFFu) : (receiver->cfg.session_epoch & 0xFFu));

  auto accept_bootstrap_descriptor = [&](uint32_t raw_fb, uint32_t tx_seed, uint32_t boot_full_fseq,
                                         uint8_t boot_ep8, uint32_t boot_dprof, uint32_t q_raw_unshifted) noexcept -> bool {
    if ((boot_full_fseq & 7u) != (q_raw_unshifted & 7u)) return false;
    if (boot_dprof > AIRGAP_DISPLAY_FAST_IPS_OLED) return false;
    if (descriptor_conflict) return false;
    const bool wrong_profile = receiver->has_latched_display_profile &&
                               receiver->latched_display_profile != boot_dprof;
    const bool wrong_epoch = receiver->has_latched_epoch &&
                             ((boot_ep8 ^ receiver->latched_epoch) & 0xFFu) != 0u;
    const bool wrong_pin = receiver->cfg.session_seed != 0u &&
                           tx_seed != receiver->cfg.session_seed;
    // A repeated q12 can be a completely different frame after a long gap.
    // Use unsigned arithmetic to keep nearby phases valid at UINT32 wrap.
    if (had_reference && (boot_full_fseq - entry_ref + 2048u >= 4096u)) distant_reference = true;
    if (wrong_profile || wrong_epoch || wrong_pin ||
        raw_fb < AIRGAP_MANIFEST_WIRE_BYTES ||
        raw_fb > AIRGAP_MANIFEST_WIRE_BYTES + receiver->cfg.max_transfer_bytes ||
        !ensure_receiver_fountain(receiver, continuous_fountain_block_bytes(raw_fb), raw_fb, tx_seed)) {
      descriptor_conflict = true;
      return false;
    }
    descriptor_seen = true;
    if (!receiver->has_latched_epoch) {
      receiver->has_latched_epoch = true;
      receiver->latched_epoch = boot_ep8;
    }
    if (!receiver->has_latched_display_profile) {
      receiver->has_latched_display_profile = true;
      receiver->latched_display_profile = boot_dprof;
    }
    have_frame_ep8       = true;
    frame_cand_ep8       = boot_ep8;
    frame_q_shift        = static_cast<int>(boot_full_fseq & 4095u) - static_cast<int>(q_raw_unshifted & 4095u);
    ps.ref_full_fseq     = boot_full_fseq;
    ps.has_ref_full_fseq = true;
    ps.epoch_confirmed   = true;
    ps.last_fseq         = boot_full_fseq & 4095u;
    return true;
  };

  auto check_and_apply_inner_cand = [&](uint32_t q_raw_unshifted, uint16_t shell_kind, uint16_t uidx,
                                        airgap::inner::UnitKind uk, const uint8_t raw_cand[38],
                                        airgap::inner::ValidationBudget &budget,
                                        uint8_t out_pay32[32]) noexcept -> bool {
    using namespace airgap::inner;
    const uint32_t q_cand = static_cast<uint32_t>((static_cast<int>(q_raw_unshifted) + frame_q_shift) & 4095);
    if (shell_kind == 4u && (q_raw_unshifted & 3u) != 0u) return false;
    if (uk == UnitKind::Boot142) {
      uint32_t rfb = 0u, txs = 0u, bfseq = 0u, bdprof = 0u;
      uint8_t bep8 = 0u;
      if (!verify_boot142_cand(
              raw_cand, static_cast<uint8_t>(shell_kind), uidx,
              static_cast<uint8_t>(q_raw_unshifted & 7u), budget, rfb, txs, bfseq, bep8, bdprof)) {
        return false;
      }
      if ((shell_kind == 3u && ((bfseq & 4095u) % 3u) != 0u) ||
          (shell_kind == 0u && ((bfseq & 4095u) % 3u) == 0u)) {
        return false;
      }
      return accept_bootstrap_descriptor(rfb, txs, bfseq, bep8, bdprof, q_raw_unshifted);
    }
    if (uk == UnitKind::BootFarA || uk == UnitKind::BootFarB) {
      const uint8_t half_b = (uk == UnitKind::BootFarB) ? 1u : 0u;
      uint64_t d51 = 0ULL;
      uint16_t grp12 = 0u;
      if (!verify_bootfar_cand(
              raw_cand, half_b, static_cast<uint8_t>(shell_kind), uidx,
              static_cast<uint8_t>(q_raw_unshifted & 7u), budget, d51, grp12)) {
        return false;
      }
      if (!accept_bootfar_half_metadata(receiver, half_b, d51)) {
        return false;
      }
      BootFarHalfSlot &bf = ps.bootfar_ring[grp12 & 3u];
      if (bf.valid_mask == 0u || bf.group12 != grp12) {
        bf.valid_mask = 0u;
        bf.group12 = grp12;
      }
      bf.capture = capture;
      if (half_b == 0u) {
        bf.data51_a = d51;
        bf.valid_mask |= 1u;
      } else {
        bf.data51_b = d51;
        bf.valid_mask |= 2u;
      }
      if (bf.valid_mask == 3u) {
        uint32_t rfb = 0u, txs = 0u, bfseq = 0u, bdprof = 0u;
        uint8_t bep8 = 0u;
        if (!assemble_bootfar_pair(
                bf.data51_a, bf.data51_b, grp12,
                static_cast<uint8_t>(q_raw_unshifted & 7u), rfb, txs, bfseq, bep8, bdprof) ||
            !accept_bootstrap_descriptor(rfb, txs, bfseq, bep8, bdprof, q_raw_unshifted)) {
          bf.valid_mask = 0u;
          return false;
        }
      }
      return true;
    }
    if (shell_kind == 3u && (q_cand % 3u) != 0u) return false;
    if (shell_kind == 0u && (q_cand % 3u) == 0u) return false;
    const uint8_t prof = profile_for_kind(uk);
    const uint16_t cq12 = (shell_kind == 4u)
        ? static_cast<uint16_t>(q_cand & ~3u)
        : static_cast<uint16_t>(q_cand);
    if (!verify_data_cand(
            prof, raw_cand, frame_cand_ep8, cq12,
            static_cast<uint8_t>(shell_kind), uidx, budget, out_pay32)) {
      return false;
    }
    ps.epoch_confirmed = true;
    return true;
  };

  auto stage_converged_i16 = [&](UnitSlotI16 &slot, uint16_t shell_kind, uint16_t uidx, uint32_t expected_slot,
                                 bool probe_only = false) noexcept -> bool {
    (void)expected_slot;
    using namespace airgap::inner;
    if (slot.decoded != 0u) return true;
    uint32_t l1_sum = 0u;
    for (uint32_t b = 0u; b < 224u; ++b) {
      const int v = static_cast<int>(slot.llr[b]);
      l1_sum += static_cast<uint32_t>(v < 0 ? -v : v);
      p2.inner_ws.llr_q4[b] = static_cast<int8_t>((v > 0) ? 80 : ((v < 0) ? -80 : 0));
    }
    if (l1_sum < 64u) return false;

    const UnitKind uk = classify_unit(slot.fseq, shell_kind, uidx, receiver->latched_display_profile);
    const uint8_t prof = profile_for_kind(uk);

    ValidationBudget budget{};
    uint8_t win_pay32[32] = {};
    uint8_t win_raw38[38] = {};
    uint32_t n_cands = 0u;
    bool verified_now = false;
    const bool want_unverified = (!is_bootstrap_kind(uk)) && (!ps.epoch_confirmed || !have_frame_ep8);
    struct BcVerifyCtx {
      const decltype(check_and_apply_inner_cand) *chk_fn;
      uint32_t q_fseq;
      uint16_t shell_kind;
      uint16_t uidx;
      UnitKind uk;
      ValidationBudget *budget;
      uint8_t *win_pay32;
      uint8_t *win_raw38;
      uint8_t (*dec_cands)[38];
      uint32_t *n_cands;
      bool capture_unverified;
    } vctx{&check_and_apply_inner_cand, slot.fseq, shell_kind, uidx, uk, &budget,
           win_pay32, win_raw38, p2.inner_ws.dec_cands, &n_cands, want_unverified};
    auto bc_cb = [](const uint8_t *cand_bytes, uint32_t k_bits, void *uctx) noexcept -> bool {
      auto *c = static_cast<BcVerifyCtx *>(uctx);
      const uint32_t kb = (k_bits + 7u) >> 3u;
      uint8_t raw38[38] = {};
      std::memcpy(raw38, cand_bytes, (kb <= 38u) ? kb : 38u);
      if (c->capture_unverified && *(c->n_cands) < 4u) {
        std::memcpy(c->dec_cands[*(c->n_cands)], raw38, 38u);
        *(c->n_cands) += 1u;
      }
      if ((*(c->chk_fn))(c->q_fseq, c->shell_kind, c->uidx, c->uk, raw38, *(c->budget), c->win_pay32)) {
        std::memcpy(c->win_raw38, raw38, 38u);
        return true;
      }
      return false;
    };
    uint8_t bc_msg[38] = {};
    bobcat_decode_opts_t bopts = bobcat_decode_opts_default();
    bopts.effort = BOBCAT_EFFORT_ULTRA_FAST;
    bopts.flags = InnerFecWorkspace::kBobcatDecodeFlags | BOBCAT_FLAG_GREEDY_ONLY;
    bopts.max_verify_calls = 1u;
    bopts.verify_cb = bc_cb;
    bopts.verify_ctx = &vctx;
    const bool stage1_greedy_ok = decode_inner(receiver->plans, p2.inner_ws, prof, bopts, bc_msg, nullptr);
    verified_now = stage1_greedy_ok;
    if (!verified_now) {
      const int32_t esc_cost = 20;
      const bool ready = prep_bobcat_llr_q4_i16(slot.llr, p2.inner_ws.llr_q4);
      if (ready && spend_esc_tokens(esc_cost, shell_kind)) {
        n_cands = 0u;
        bobcat_diag_t bdiag{};
        bopts.effort = BOBCAT_EFFORT_FAST;
        bopts.flags = InnerFecWorkspace::kBobcatDecodeFlags;
        bopts.max_verify_calls = 8u;
        verified_now = decode_inner(receiver->plans, p2.inner_ws, prof, bopts, bc_msg, &bdiag);
        if (verified_now && bdiag.verify_calls <= 1u) {
          refund_esc_tokens(10, shell_kind);
        }
      }
    }

    if (probe_only) return verified_now;  // No new data or per-shell units.
    if (verified_now) {
      slot.decoded = 1u;
      slot.fail_count = 0u;
      if (stage1_greedy_ok) {
        for (uint32_t B = 0u; B < 28u; ++B) {
          const int8_t *q = p2.inner_ws.llr_q4 + B * 8u;
          slot.tx_bits[B] = static_cast<uint8_t>(
              ((q[0] < 0) ? 0x01u : 0u) | ((q[1] < 0) ? 0x02u : 0u) |
              ((q[2] < 0) ? 0x04u : 0u) | ((q[3] < 0) ? 0x08u : 0u) |
              ((q[4] < 0) ? 0x10u : 0u) | ((q[5] < 0) ? 0x20u : 0u) |
              ((q[6] < 0) ? 0x40u : 0u) | ((q[7] < 0) ? 0x80u : 0u));
        }
      } else {
        encode_bobcat_packed_bits28(receiver->plans, prof, win_raw38, slot.tx_bits);
      }
      if (slot.obs_count >= 2u) ++mrc_combines;
    }
    const bool allow_unverified_stage =
        (!verified_now) && (!is_bootstrap_kind(uk)) && (!ps.epoch_confirmed || !have_frame_ep8);
    if (p2.num_conv < 1792u && (verified_now || allow_unverified_stage)) {
      ConvergedUnit &cu = p2.conv[p2.num_conv++];
      cu.ring_kind = shell_kind;
      cu.unit_idx  = uidx;
      cu.q_fseq    = slot.fseq;
      cu.unit_kind = static_cast<uint8_t>(uk);
      cu.verified  = verified_now ? 1u : 0u;
      if (verified_now) {
        cu.num_cands = 1u;
        cu.unver_slot = 0xFFFFu;
        std::memcpy(cu.pay32, win_pay32, 16u);
      } else {
        const uint8_t keep_c = static_cast<uint8_t>(std::min<uint32_t>(n_cands, 4u));
        if (keep_c > 0u && p2.num_unver < 256u) {
          const uint16_t us = static_cast<uint16_t>(p2.num_unver++);
          cu.num_cands = keep_c;
          cu.unver_slot = us;
          for (uint8_t p = 0u; p < keep_c; ++p) std::memcpy(p2.unver_cands[us][p], p2.inner_ws.dec_cands[p], 38u);
        } else {
          cu.num_cands = 0u;
          cu.unver_slot = 0xFFFFu;
        }
      }
    } else if (!verified_now) {
      ++crc_rej;
      ++rej_per_shell[shell_diag_idx(shell_kind)];
      if (slot.fail_count < 250u) ++slot.fail_count;
      const uint8_t max_mrc_obs = (shell_kind >= 3u) ? 4u : 3u;
      if (slot.obs_count >= max_mrc_obs) {
        slot.obs_count = 0u;
        std::memset(slot.llr, 0, sizeof(slot.llr));
      }
    }
    return verified_now;
  };

  uint32_t s2_sub_consec_fail[2] = {};
  uint32_t s2_sub_trellis_fails[2] = {};
  auto stage_converged_s2_224 = [&](UnitSlotI8 &slot, uint16_t uidx) noexcept -> bool {
    using namespace airgap::inner;
    if (slot.decoded != 0u) return true;
    uint32_t l1_sum = 0u;
    for (uint32_t b = 0u; b < 224u; ++b) {
      const int v = static_cast<int>(slot.llr[b]);
      l1_sum += static_cast<uint32_t>(v < 0 ? -v : v);
      p2.inner_ws.llr_q4[b] = static_cast<int8_t>((v > 0) ? 80 : ((v < 0) ? -80 : 0));
    }
    if (l1_sum < 48u) return false;

    const UnitKind uk = classify_unit(slot.fseq, 2u, uidx, receiver->latched_display_profile);
    const uint8_t prof = profile_for_kind(uk);

    ValidationBudget budget{};
    uint8_t win_pay32[32] = {};
    uint8_t win_raw38[38] = {};
    uint32_t n_cands = 0u;
    bool verified_now = false;
    const bool want_unverified = (!is_bootstrap_kind(uk)) && (!ps.epoch_confirmed || !have_frame_ep8);
    struct BcVerifyS2Ctx {
      const decltype(check_and_apply_inner_cand) *chk_fn;
      uint32_t q_fseq;
      uint16_t uidx;
      UnitKind uk;
      ValidationBudget *budget;
      uint8_t *win_pay32;
      uint8_t *win_raw38;
      uint8_t (*dec_cands)[38];
      uint32_t *n_cands;
      bool capture_unverified;
    } vctx{&check_and_apply_inner_cand, slot.fseq, uidx, uk, &budget,
           win_pay32, win_raw38, p2.inner_ws.dec_cands, &n_cands, want_unverified};
    auto bc_cb = [](const uint8_t *cand_bytes, uint32_t k_bits, void *uctx) noexcept -> bool {
      auto *c = static_cast<BcVerifyS2Ctx *>(uctx);
      const uint32_t kb = (k_bits + 7u) >> 3u;
      uint8_t raw38[38] = {};
      std::memcpy(raw38, cand_bytes, (kb <= 38u) ? kb : 38u);
      if (c->capture_unverified && *(c->n_cands) < 4u) {
        std::memcpy(c->dec_cands[*(c->n_cands)], raw38, 38u);
        *(c->n_cands) += 1u;
      }
      if ((*(c->chk_fn))(c->q_fseq, 2u, c->uidx, c->uk, raw38, *(c->budget), c->win_pay32)) {
        std::memcpy(c->win_raw38, raw38, 38u);
        return true;
      }
      return false;
    };
    uint8_t bc_msg[38] = {};
    bobcat_decode_opts_t bopts = bobcat_decode_opts_default();
    bopts.effort = BOBCAT_EFFORT_ULTRA_FAST;
    bopts.flags = InnerFecWorkspace::kBobcatDecodeFlags | BOBCAT_FLAG_GREEDY_ONLY;
    bopts.max_verify_calls = 1u;
    bopts.verify_cb = bc_cb;
    bopts.verify_ctx = &vctx;
    const bool stage1_greedy_ok = decode_inner(receiver->plans, p2.inner_ws, prof, bopts, bc_msg, nullptr);
    verified_now = stage1_greedy_ok;
    if (!verified_now) {
      const int32_t esc_cost = 20;
      const bool ready = (kVideoCombine && slot.obs_count > 1u)
          ? read_combined(slot.llr, p2.inner_ws.llr_q4)
          : prep_bobcat_llr_q4_s2(slot.llr, p2.inner_ws.llr_q4);
      if (ready && spend_esc_tokens(esc_cost, 2u)) {
        n_cands = 0u;
        bobcat_diag_t bdiag{};
        const uint32_t sub = uidx & 1u;
        const bool is_boot = is_bootstrap_kind(uk);
        const bool wide_view = (vis_tiles >= 260u) && !is_boot && !want_unverified;
        const bool osd_only = wide_view && (s2_sub_consec_fail[sub] >= 12u ||
                              (mean_alpha < 0.08f && s2_sub_trellis_fails[sub] >= 8u));
        if (osd_only) {
          // Bounded wide-view tail / hopeless sub-channel: ML-ordered OSD-0/1/2 only (zero trellis burn).
          bopts.effort = BOBCAT_EFFORT_ULTRA_FAST;
          bopts.flags = InnerFecWorkspace::kBobcatDecodeFlags;
          bopts.max_verify_calls = 1u;
        } else if (wide_view && mean_alpha < 0.08f) {
          // Wide single-phase phone view: OSD-0/1/2 + resident WAVA + bounded Engine(0) rescue.
          bopts.effort = BOBCAT_EFFORT_ULTRA_FAST;
          bopts.flags = InnerFecWorkspace::kBobcatDecodeFlags;
          bopts.max_verify_calls = 4u;
        } else if (wide_view) {
          // Active-blend wide phone view: OSD-0/1/2 + resident WAVA + Engine(0) (v=8).
          bopts.effort = BOBCAT_EFFORT_ULTRA_FAST;
          bopts.flags = InnerFecWorkspace::kBobcatDecodeFlags;
          bopts.max_verify_calls = 8u;
        } else {
          // Partial crops, bootstrap, or unverified epoch lock: full OSD-0/1/2 + FAST (v=8).
          bopts.effort = BOBCAT_EFFORT_FAST;
          bopts.flags = InnerFecWorkspace::kBobcatDecodeFlags;
          bopts.max_verify_calls = 8u;
        }
        verified_now = decode_inner(receiver->plans, p2.inner_ws, prof, bopts, bc_msg, &bdiag);
        if (verified_now) {
          if (!is_boot) s2_sub_consec_fail[sub] = 0u;
          if (bdiag.verify_calls <= 1u) refund_esc_tokens(10, 2u);
        } else if (!is_boot) {
          ++s2_sub_consec_fail[sub];
          if (wide_view && !osd_only) ++s2_sub_trellis_fails[sub];
        }
      }
    }

    if (verified_now) {
      slot.decoded = 1u;
      slot.fail_count = 0u;
      if (stage1_greedy_ok) {
        for (uint32_t B = 0u; B < 28u; ++B) {
          const int8_t *q = p2.inner_ws.llr_q4 + B * 8u;
          slot.tx_bits[B] = static_cast<uint8_t>(
              ((q[0] < 0) ? 0x01u : 0u) | ((q[1] < 0) ? 0x02u : 0u) |
              ((q[2] < 0) ? 0x04u : 0u) | ((q[3] < 0) ? 0x08u : 0u) |
              ((q[4] < 0) ? 0x10u : 0u) | ((q[5] < 0) ? 0x20u : 0u) |
              ((q[6] < 0) ? 0x40u : 0u) | ((q[7] < 0) ? 0x80u : 0u));
        }
      } else {
        encode_bobcat_packed_bits28(receiver->plans, prof, win_raw38, slot.tx_bits);
      }
      if (slot.obs_count >= 2u) ++mrc_combines;
    }
    const bool allow_unverified_stage =
        (!verified_now) && (!is_bootstrap_kind(uk)) && (!ps.epoch_confirmed || !have_frame_ep8);
    if (p2.num_conv < 1792u && (verified_now || allow_unverified_stage)) {
      ConvergedUnit &cu = p2.conv[p2.num_conv++];
      cu.ring_kind = 2u;
      cu.unit_idx  = uidx;
      cu.q_fseq    = slot.fseq;
      cu.unit_kind = static_cast<uint8_t>(uk);
      cu.verified  = verified_now ? 1u : 0u;
      if (verified_now) {
        cu.num_cands = 1u;
        cu.unver_slot = 0xFFFFu;
        std::memcpy(cu.pay32, win_pay32, 16u);
      } else {
        const uint8_t keep_c = static_cast<uint8_t>(std::min<uint32_t>(n_cands, 4u));
        if (keep_c > 0u && p2.num_unver < 256u) {
          const uint16_t us = static_cast<uint16_t>(p2.num_unver++);
          cu.num_cands = keep_c;
          cu.unver_slot = us;
          for (uint8_t p = 0u; p < keep_c; ++p) std::memcpy(p2.unver_cands[us][p], p2.inner_ws.dec_cands[p], 38u);
        } else {
          cu.num_cands = 0u;
          cu.unver_slot = 0xFFFFu;
        }
      }
    } else if (!verified_now) {
      ++crc_rej;
      ++rej_per_shell[4];
      if (slot.fail_count < 250u) ++slot.fail_count;
      if (slot.obs_count >= (kVideoCombine ? 4u : 3u)) {
        slot.obs_count = 0u;
        std::memset(slot.llr, 0, sizeof(slot.llr));
      }
    }
    return verified_now;
  };

  for (uint32_t t = 0u; t < kNumTiles; ++t) {
    if (!tr.tile_vis[t]) {
      ps.tile_half_dc_q8[t * 2u + 0u] = 0;
      ps.tile_half_dc_q8[t * 2u + 1u] = 0;
      continue;
    }
    const int8_t *q4 = ps.tile_q4_q5 + static_cast<size_t>(t) * 224u;
    int32_t s_h0 = 0, s_h1 = 0;
    for (uint32_t i = 0u;   i < 112u; ++i) s_h0 += static_cast<int32_t>(q4[i]);
    for (uint32_t i = 112u; i < 224u; ++i) s_h1 += static_cast<int32_t>(q4[i]);
    ps.tile_half_dc_q8[t * 2u + 0u] = static_cast<int16_t>((s_h0 * 8) / 112);
    ps.tile_half_dc_q8[t * 2u + 1u] = static_cast<int16_t>((s_h1 * 8) / 112);
  }

  // Only S2 has sufficient spatial resolution to use both pieces of a
  // bisected tile. A missing coarse tile must not refresh a slot or probe.
  auto coarse_visible = [&](unsigned t) noexcept {
    return tr.tile_vis[t] && (!split.valid || tr.tile_wmain[t] > 0.f);
  };
  auto erased = [&](unsigned t) noexcept {
    return (kVideoAdaptive && tr.tile_glared[t]) ||
           (split.valid && tr.tile_vis[t] && tr.tile_wmain[t] == 0.f);
  };

  for (uint32_t uidx = 0u; uidx < 3u; ++uidx) {
    const uint32_t tx_base = 1u + uidx * 8u;
    uint32_t q_cands[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    uint32_t n_qc = 0u;
    auto push_qc = [&](uint32_t qv) noexcept {
      const uint32_t qb = qv & 4092u;
      for (uint32_t i = 0u; i < n_qc; ++i) if (q_cands[i] == qb) return;
      if (n_qc < 4u) q_cands[n_qc++] = qb;
    };
    for (uint32_t ty = 0u; ty < 14u && n_qc < 4u; ++ty) {
      for (uint32_t dx = 0u; dx < 8u && n_qc < 4u; ++dx) {
        const uint32_t tidx = ty * kTilesX + (tx_base + dx);
        if (!coarse_visible(tidx)) continue;
        push_qc(tr.tile_qmain[tidx]);
        if (tr.tile_walt[tidx] > 0.10f) push_qc(tr.tile_qalt[tidx]);
      }
    }
    for (uint32_t qci = 0u; qci < n_qc; ++qci) {
      const uint32_t q_tar = q_cands[qci];
      UnitSlotI16 &mslot = get_sm1_ring_slot_i16(ps.sm1_ring, uidx, q_tar);
      if (!mslot.decoded) mslot.capture = capture;
      if (mslot.decoded) { ++already_dec_frame; continue; }

      double dc_bias_sum = 0.0;
      uint32_t dc_bias_cnt = 0u;
      for (uint32_t ty = 0u; ty < 14u; ++ty) {
        for (uint32_t dx = 0u; dx < 8u; ++dx) {
          const uint32_t tidx = ty * kTilesX + (tx_base + dx);
          if (!coarse_visible(tidx)) continue;
          const uint32_t qm_b = tr.tile_qmain[tidx] & 4092u;
          const uint32_t qa_b = tr.tile_qalt[tidx] & 4092u;
          const bool is_main = (qm_b == q_tar);
          const bool is_alt  = (qa_b == q_tar && tr.tile_walt[tidx] > 0.10f);
          if (!is_main && !is_alt) continue;
          dc_bias_sum += static_cast<double>(ps.tile_half_dc_q8[tidx * 2u + 0u]) * (1.0 / 256.0) +
                         static_cast<double>(ps.tile_half_dc_q8[tidx * 2u + 1u]) * (1.0 / 256.0);
          dc_bias_cnt += 2u;
        }
      }
      const float band_dc_bias = (dc_bias_cnt >= 32u)
          ? static_cast<float>(dc_bias_sum / static_cast<double>(dc_bias_cnt))
          : 0.0f;

      bool any_added = false;
      for (uint32_t ty = 0u; ty < 14u; ++ty) {
        for (uint32_t dx = 0u; dx < 8u; ++dx) {
          const uint32_t tidx = ty * kTilesX + (tx_base + dx);
          if (!coarse_visible(tidx)) continue;
          const uint32_t qm_b = tr.tile_qmain[tidx] & 4092u;
          const uint32_t qa_b = tr.tile_qalt[tidx] & 4092u;
          const bool is_main = (qm_b == q_tar);
          const bool is_alt  = (qa_b == q_tar && tr.tile_walt[tidx] > 0.10f);
          if (!is_main && !is_alt) continue;
          any_added = true;

          float wm = 0.0f, wa = 0.0f;
          uint32_t q_other_b = q_tar;
          if (is_main && (qa_b == q_tar)) {
            wm = tr.tile_wmain[tidx] + tr.tile_walt[tidx];
            wa = 0.0f;
          } else if (is_main) {
            wm = tr.tile_wmain[tidx];
            wa = tr.tile_walt[tidx];
            q_other_b = qa_b;
          } else {
            wm = tr.tile_walt[tidx];
            wa = tr.tile_wmain[tidx];
            q_other_b = qm_b;
          }
          const UnitSlotI16 *other_dec = (wa > 0.02f && q_other_b != q_tar)
              ? find_decoded_sm1_slot_i16(ps.sm1_ring, uidx, q_other_b)
              : nullptr;
          const float wp = is_main ? tr.tile_wprev[tidx] : 0.0f;
          const float rem_i = (other_dec ? 0.0f : wa) + wp * 0.5f;
          const float w_llr = wiener_llr_weight_exact(kAmpSm1, wm, rem_i, tr.tile_nstd[tidx] * 0.16f);
          const uint32_t bi = (ty * 8u + dx) * 2u;
          float h0 = static_cast<float>(ps.tile_half_dc_q8[tidx * 2u + 0u]) * (1.0f / 256.0f) - band_dc_bias;
          float h1 = static_cast<float>(ps.tile_half_dc_q8[tidx * 2u + 1u]) * (1.0f / 256.0f) - band_dc_bias;
          if (other_dec) {
            h0 -= wa * kAmpSm1 * packed_tx_sign(other_dec->tx_bits, bi + 0u);
            h1 -= wa * kAmpSm1 * packed_tx_sign(other_dec->tx_bits, bi + 1u);
          }
          accum_llr_i16(mslot.llr[bi + 0u], w_llr, h0);
          accum_llr_i16(mslot.llr[bi + 1u], w_llr, h1);
          if (is_main) {
            accum_shell_snr(0u, wm * kAmpSm1, h0, tr.tile_nstd[tidx] * 0.16f, kAmpSm1 * rem_i);
            accum_shell_snr(0u, wm * kAmpSm1, h1, tr.tile_nstd[tidx] * 0.16f, kAmpSm1 * rem_i);
          }
        }
      }
      if (any_added) {
        if (mslot.obs_count < 250u) mslot.obs_count++;
        uint32_t filled = 0u;
        for (uint32_t b = 0u; b < 224u; ++b) if (mslot.llr[b] != 0) ++filled;
        if (filled >= 168u) {
          (void)stage_converged_i16(mslot, 4u, static_cast<uint16_t>(uidx), 1066u + uidx);
        }
      }
    }
  }

  // Decode S_far FIRST so any converged q % 3 == 0 frame can be subtracted from S_0 on 50/50 straddles
  for (uint32_t q = 0u; q < kNumFarQuads; ++q) {
    uint32_t q_cands[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    uint32_t n_qc = 0u;
    auto push_qc = [&](uint32_t qv) noexcept {
      if ((qv % 3u) != 0u) return;
      for (uint32_t i = 0u; i < n_qc; ++i) if (q_cands[i] == qv) return;
      if (n_qc < 4u) q_cands[n_qc++] = qv;
    };
    for (uint32_t ti = 0u; ti < 16u; ++ti) {
      const uint32_t tidx = static_cast<uint32_t>(kLatticeTables.far_quad_ty[q][ti]) * kTilesX +
                            kLatticeTables.far_quad_tx[q][ti];
      if (!coarse_visible(tidx)) continue;
      push_qc(tr.tile_qmain[tidx]);
      if (tr.tile_walt[tidx] > 0.12f) push_qc(tr.tile_qalt[tidx]);
    }
    for (uint32_t qci = 0u; qci < n_qc; ++qci) {
      const uint32_t q_tar = q_cands[qci];
      UnitSlotI16 &fslot = get_ring_slot_i16(ps.far_ring, q, q_tar);
      if (!fslot.decoded) fslot.capture = capture;
      if (fslot.decoded) { ++already_dec_frame; continue; }

      bool any_added = false;
      for (uint32_t ti = 0u; ti < 16u; ++ti) {
        const uint32_t tidx = static_cast<uint32_t>(kLatticeTables.far_quad_ty[q][ti]) * kTilesX +
                              kLatticeTables.far_quad_tx[q][ti];
        if (!coarse_visible(tidx)) continue;
        const bool is_main = (tr.tile_qmain[tidx] == q_tar);
        const bool is_alt  = (tr.tile_qalt[tidx] == q_tar && tr.tile_walt[tidx] > 0.12f);
        if (!is_main && !is_alt) continue;
        any_added = true;

        const float wm = is_main ? tr.tile_wmain[tidx] : tr.tile_walt[tidx];
        const float wa = is_main ? tr.tile_walt[tidx]  : tr.tile_wmain[tidx];
        const float wp = is_main ? tr.tile_wprev[tidx] : 0.0f;
        const int8_t *q4 = ps.tile_q4_q5 + static_cast<size_t>(tidx) * 224u;
        const float hdc0 = static_cast<float>(ps.tile_half_dc_q8[tidx * 2u + 0u]) * (1.0f / 256.0f);
        const float hdc1 = static_cast<float>(ps.tile_half_dc_q8[tidx * 2u + 1u]) * (1.0f / 256.0f);
        const float w_llr = wiener_llr_weight_exact(kAmpS0, wm, (wa + wp) * 0.5f, tr.tile_nstd[tidx] * 0.35f);
        for (uint32_t g = 0u; g < 14u; ++g) {
          int32_t sum16 = 0;
          for (uint32_t s = 0u; s < 16u; ++s) sum16 += static_cast<int32_t>(q4[g * 16u + s]);
          const float y_far = static_cast<float>(sum16) * (1.0f / (16.0f * 32.0f)) - ((g < 7u) ? hdc0 : hdc1);
          accum_llr_i16(fslot.llr[ti * 14u + g], w_llr, y_far);
          if (is_main && g == 0u) {
            accum_shell_snr(1u, wm * kAmpS0, y_far, tr.tile_nstd[tidx] * 0.35f, kAmpS0 * (wa + wp) * 0.5f);
          }
        }
      }
      if (any_added) {
        if (fslot.obs_count < 250u) fslot.obs_count++;
        uint32_t filled = 0u;
        for (uint32_t b = 0u; b < 224u; ++b) if (fslot.llr[b] != 0) ++filled;
        if (filled >= 140u) {
          (void)stage_converged_i16(fslot, 3u, static_cast<uint16_t>(q), q);
        }
      }
    }
  }

  for (uint32_t hv = 0u; hv < kHubsY; ++hv) {
    for (uint32_t hu = 0u; hu < kHubsX; ++hu) {
      const uint32_t hidx = hv * kHubsX + hu;
      const uint32_t t00 = (hv * 2u + 0u) * kTilesX + (hu * 2u + 0u);
      const uint32_t t10 = t00 + 1u;
      const uint32_t t01 = t00 + kTilesX;
      const uint32_t t11 = t01 + 1u;
      const uint32_t t_arr[4] = {t00, t10, t01, t11};
      // A sampled but glared quadrant is an erasure. A cropped quadrant
      // lacks even a timing estimate, so retain the original crop policy.
      const bool partial = !coarse_visible(t00) || !coarse_visible(t10) || !coarse_visible(t01) || !coarse_visible(t11);
      if (partial) {
        if (!kVideoAdaptive && !split.valid) continue;
        unsigned missing = 0;
        for (unsigned t : t_arr) {
          if (!coarse_visible(t)) missing += erased(t) ? 1u : 4u;
        }
        if (missing >= 4u) continue;
      }

      uint32_t q_cands[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
      uint32_t n_qc = 0u;
      auto push_s0_qc = [&](uint32_t qv) noexcept {
        if ((qv % 3u) == 0u) return;
        for (uint32_t i = 0u; i < n_qc; ++i) if (q_cands[i] == qv) return;
        if (n_qc < 4u) q_cands[n_qc++] = qv;
      };
      if (partial) {
        for (unsigned t : t_arr) if (coarse_visible(t)) push_s0_qc(tr.tile_qmain[t]);
      } else {
        push_s0_qc(tr.tile_qmain[t00]);
        push_s0_qc(tr.tile_qmain[t11]);
        if (tr.tile_walt[t00] > 0.16f) push_s0_qc(tr.tile_qalt[t00]);
        if (tr.tile_walt[t11] > 0.16f) push_s0_qc(tr.tile_qalt[t11]);
      }

      for (uint32_t qci = 0u; qci < n_qc; ++qci) {
        const uint32_t qm = q_cands[qci];
        UnitSlotI16 &slot_m = get_ring_slot_i16(ps.s0_ring, hidx, qm);
        if (!slot_m.decoded) slot_m.capture = capture;
        if (slot_m.decoded) { ++already_dec_frame; continue; }

        bool used_sic = false;
        for (uint32_t q_ord = 0u; q_ord < 4u; ++q_ord) {
          const uint32_t tidx = t_arr[q_ord];
          if (partial && !coarse_visible(tidx)) continue;
          const bool is_main = (tr.tile_qmain[tidx] == qm);
          const bool is_alt  = (tr.tile_qalt[tidx] == qm && tr.tile_walt[tidx] > 0.12f);
          if (!is_main && !is_alt) continue;

          const int8_t *q4 = ps.tile_q4_q5 + static_cast<size_t>(tidx) * 224u;
          const float hdc0 = static_cast<float>(ps.tile_half_dc_q8[tidx * 2u + 0u]) * (1.0f / 256.0f);
          const float hdc1 = static_cast<float>(ps.tile_half_dc_q8[tidx * 2u + 1u]) * (1.0f / 256.0f);
          const float wm = is_main ? tr.tile_wmain[tidx] : tr.tile_walt[tidx];
          const float wa = is_main ? tr.tile_walt[tidx]  : tr.tile_wmain[tidx];
          const uint32_t q_other = is_main ? tr.tile_qalt[tidx] : tr.tile_qmain[tidx];
          const float wp = is_main ? tr.tile_wprev[tidx] : 0.0f;
          const uint32_t q_prev = (qm + 4095u) & 4095u;

          const int fq = kLatticeTables.tile_far_q[tidx];
          const uint32_t fti = kLatticeTables.tile_far_ti[tidx];

          const UnitSlotI16 *alt_s0  = (wa > 0.02f && q_other != qm && (q_other % 3u) != 0u)
              ? find_decoded_slot_i16(ps.s0_ring, hidx, q_other) : nullptr;
          const UnitSlotI16 *alt_far = (wa > 0.02f && q_other != qm && (q_other % 3u) == 0u && fq >= 0)
              ? find_decoded_slot_i16(ps.far_ring, static_cast<uint32_t>(fq), q_other) : nullptr;
          const bool alt_far_gap = (wa > 0.02f && q_other != qm && (q_other % 3u) == 0u && fq < 0);
          const bool have_alt_sic = (alt_s0 != nullptr) || (alt_far != nullptr) || alt_far_gap;

          const UnitSlotI16 *prev_s0  = (wp > 0.02f && (q_prev % 3u) != 0u)
              ? find_decoded_slot_i16(ps.s0_ring, hidx, q_prev) : nullptr;
          const UnitSlotI16 *prev_far = (wp > 0.02f && (q_prev % 3u) == 0u && fq >= 0)
              ? find_decoded_slot_i16(ps.far_ring, static_cast<uint32_t>(fq), q_prev) : nullptr;
          const bool prev_far_gap = (wp > 0.02f && (q_prev % 3u) == 0u && fq < 0);
          const bool have_prev_sic = (prev_s0 != nullptr) || (prev_far != nullptr) || prev_far_gap;

          if (have_alt_sic || have_prev_sic) used_sic = true;

          const float rem_i = (have_alt_sic ? 0.0f : wa) + (have_prev_sic ? 0.0f : wp);
          const float w_llr = wiener_llr_weight_exact(kAmpS0, wm, rem_i, tr.tile_nstd[tidx] * 0.5f);

          for (uint32_t c = 0u; c < 56u; ++c) {
            const int32_t sum4 = static_cast<int32_t>(q4[c * 4u + 0u]) + static_cast<int32_t>(q4[c * 4u + 1u]) +
                                 static_cast<int32_t>(q4[c * 4u + 2u]) + static_cast<int32_t>(q4[c * 4u + 3u]);
            float y_dc = static_cast<float>(sum4) * (0.25f / 32.0f) - ((c < 28u) ? hdc0 : hdc1);
            const uint32_t bit_i = q_ord * 56u + c;
            if (alt_s0)        y_dc -= wa * kAmpS0 * packed_tx_sign(alt_s0->tx_bits, bit_i);
            else if (alt_far)  y_dc -= wa * kAmpS0 * packed_tx_sign(alt_far->tx_bits, fti * 14u + (c >> 2u));
            else if (alt_far_gap) y_dc -= wa * kAmpS0;

            if (prev_s0)       y_dc -= wp * kAmpS0 * packed_tx_sign(prev_s0->tx_bits, bit_i);
            else if (prev_far) y_dc -= wp * kAmpS0 * packed_tx_sign(prev_far->tx_bits, fti * 14u + (c >> 2u));
            else if (prev_far_gap) y_dc -= wp * kAmpS0;

            accum_llr_i16(slot_m.llr[bit_i], w_llr, y_dc);
            if (is_main && (c & 7u) == 0u) {
              accum_shell_snr(2u, wm * kAmpS0, y_dc, tr.tile_nstd[tidx] * 0.5f, kAmpS0 * rem_i);
            }
          }
        }
        if (slot_m.obs_count < 250u) slot_m.obs_count++;
        const bool newly_dec = stage_converged_i16(slot_m, 0u, static_cast<uint16_t>(hidx), hidx);
        if (newly_dec && used_sic) ++sic_cancels;

        if (!partial && (newly_dec || slot_m.decoded)) {
          const uint32_t qm_now = slot_m.fseq;
          const uint32_t qa = tr.tile_qalt[t00];
          if (tr.tile_walt[t00] > 0.16f && qa != qm_now && ((qa % 3u) != 0u)) {
            UnitSlotI16 &slot_a = get_ring_slot_i16(ps.s0_ring, hidx, qa);
            if (!slot_a.decoded) slot_a.capture = capture;
            if (!slot_a.decoded) {
              for (uint32_t q_ord = 0u; q_ord < 4u; ++q_ord) {
                const uint32_t tidx = t_arr[q_ord];
                if (tr.tile_qmain[tidx] != qm_now || tr.tile_qalt[tidx] != qa) continue;
                const int8_t *q4 = ps.tile_q4_q5 + static_cast<size_t>(tidx) * 224u;
                const float hdc0 = static_cast<float>(ps.tile_half_dc_q8[tidx * 2u + 0u]) * (1.0f / 256.0f);
                const float hdc1 = static_cast<float>(ps.tile_half_dc_q8[tidx * 2u + 1u]) * (1.0f / 256.0f);
                const float w_llr = wiener_llr_weight_exact(kAmpS0, tr.tile_walt[tidx], tr.tile_wprev[tidx], tr.tile_nstd[tidx] * 0.55f);
                for (uint32_t c = 0u; c < 56u; ++c) {
                  const uint32_t bit_i = q_ord * 56u + c;
                  const int32_t sum4 = static_cast<int32_t>(q4[c * 4u + 0u]) + static_cast<int32_t>(q4[c * 4u + 1u]) +
                                       static_cast<int32_t>(q4[c * 4u + 2u]) + static_cast<int32_t>(q4[c * 4u + 3u]);
                  const float y_dc = static_cast<float>(sum4) * (0.25f / 32.0f) - ((c < 28u) ? hdc0 : hdc1) -
                                     tr.tile_wmain[tidx] * kAmpS0 * packed_tx_sign(slot_m.tx_bits, bit_i);
                  accum_llr_i16(slot_a.llr[bit_i], w_llr, y_dc);
                }
              }
              if (slot_a.obs_count < 250u) slot_a.obs_count++;
              if (stage_converged_i16(slot_a, 0u, static_cast<uint16_t>(hidx), hidx)) ++sic_cancels;
            }
          }
          if (newly_dec && ps.prev_tile_valid[t00] && ps.prev_tile_qalt[t00] == qm_now &&
              (!(kVideoCombine || kVideoTear) || ps.prev_tile_walt_q8[t00])) {
            const uint32_t qp = ps.prev_tile_qmain[t00];
            if (qp != qm_now && ((qp % 3u) != 0u)) {
              UnitSlotI16 &slot_p = get_ring_slot_i16(ps.s0_ring, hidx, qp);
              if (!slot_p.decoded) slot_p.capture = capture;
              if (!slot_p.decoded) {
                for (uint32_t q_ord = 0u; q_ord < 4u; ++q_ord) {
                  const uint32_t tidx = t_arr[q_ord];
                  if (!ps.prev_tile_valid[tidx] || ps.prev_tile_qmain[tidx] != qp || ps.prev_tile_qalt[tidx] != qm_now) continue;
                  if ((kVideoCombine || kVideoTear) && !ps.prev_tile_walt_q8[tidx]) continue;
                  const int8_t *pq4 = ps.prev_tile_q4_q5 + static_cast<size_t>(tidx) * 224u;
                  const float phdc0 = static_cast<float>(ps.prev_tile_half_dc_q8[tidx * 2u + 0u]) * (1.0f / 256.0f);
                  const float phdc1 = static_cast<float>(ps.prev_tile_half_dc_q8[tidx * 2u + 1u]) * (1.0f / 256.0f);
                  const float pwm = static_cast<float>(ps.prev_tile_wmain_q8[tidx]) * (1.0f / 255.0f);
                  const float pwa = static_cast<float>(ps.prev_tile_walt_q8[tidx])  * (1.0f / 255.0f);
                  const float w_llr = wiener_llr_weight_exact(kAmpS0, pwm, 0.0f, tr.tile_nstd[tidx] * 0.55f);
                  for (uint32_t c = 0u; c < 56u; ++c) {
                    const uint32_t bit_i = q_ord * 56u + c;
                    const int32_t sum4 = static_cast<int32_t>(pq4[c * 4u + 0u]) + static_cast<int32_t>(pq4[c * 4u + 1u]) +
                                         static_cast<int32_t>(pq4[c * 4u + 2u]) + static_cast<int32_t>(pq4[c * 4u + 3u]);
                    const float y_dc = static_cast<float>(sum4) * (0.25f / 32.0f) - ((c < 28u) ? phdc0 : phdc1) -
                                       pwa * kAmpS0 * packed_tx_sign(slot_m.tx_bits, bit_i);
                    accum_llr_i16(slot_p.llr[bit_i], w_llr, y_dc);
                  }
                }
                if (slot_p.obs_count < 250u) slot_p.obs_count++;
                if (stage_converged_i16(slot_p, 0u, static_cast<uint16_t>(hidx), hidx)) ++sic_cancels;
              }
            }
          }
        }
      }
    }
  }

  if (!sample_s2 && tok_core > 0) tok_s1 += std::min<int32_t>(tok_core, 4800);
  const bool fine_rx = !receiver->fountain_initialized || (receiver->block_bytes == 8u);
  if (est_tile_loc >= 21.0f) {
    // A loop can return to a cached timing slot after other refreshes. On cache hits,
    // re-read at most two visible Boot142s from fresh observations. Preserve
    // all original MRC state when the observations are too weak.
    unsigned probes_left = had_reference ? 2u : 0u;
    UnitSlotI16 fresh_probe;
    auto process_s1_domino = [&](uint32_t q_target, uint32_t uidx, uint32_t t0, uint32_t t1) noexcept {
      const bool partial = !coarse_visible(t0) || !coarse_visible(t1);
      UnitSlotI16 &cached = get_ring_slot_i16(ps.s1_ring, uidx, q_target);
      if (!cached.decoded) cached.capture = capture;
      const bool probe = cached.decoded != 0u;
      if (probe) {
        ++already_dec_frame;
        if (partial || !probes_left || descriptor_conflict ||
            tr.tile_qmain[t0] != q_target || tr.tile_qmain[t1] != q_target ||
            airgap::inner::classify_unit(q_target, 1u, uidx) != airgap::inner::UnitKind::Boot142) return;
        --probes_left;
        fresh_probe = {};
        fresh_probe.fseq = q_target;
      }
      UnitSlotI16 &slot = probe ? fresh_probe : cached;

      const uint32_t ts[2] = {t0, t1};
      bool any_added = false;
      bool any_main  = false;
      bool any_sic   = false;
      for (uint32_t half = 0u; half < 2u; ++half) {
        const uint32_t tidx = ts[half];
        if (partial && !coarse_visible(tidx)) continue;
        const bool is_main = (tr.tile_qmain[tidx] == q_target);
        const bool is_alt  = (tr.tile_qalt[tidx] == q_target && tr.tile_walt[tidx] > 0.18f);
        if (!is_main && !is_alt) continue;
        if (is_main) any_main = true;

        const int8_t *q4 = ps.tile_q4_q5 + static_cast<size_t>(tidx) * 224u;
        const float w_self   = is_main ? tr.tile_wmain[tidx] : tr.tile_walt[tidx];
        const float w_interf = is_main ? tr.tile_walt[tidx]  : tr.tile_wmain[tidx];
        const float wp       = is_main ? tr.tile_wprev[tidx] : 0.0f;
        const UnitSlotI16 *main_s1 = (!is_main && !fine_rx && w_interf > 0.02f && tr.tile_qmain[tidx] != q_target)
            ? find_decoded_slot_i16(ps.s1_ring, uidx, tr.tile_qmain[tidx])
            : nullptr;
        if (main_s1 != nullptr) any_sic = true;
        const float rem_interf = (main_s1 != nullptr ? 0.0f : w_interf) + wp;
        const float w_llr    = wiener_llr_weight_exact(1.41421356f * kAmpS1, w_self, rem_interf, tr.tile_nstd[tidx]);
        const int32_t w_s1_q10 = fast_round_i32(w_llr * (0.70710678f * 0.5f * 1024.0f));
        const int32_t sic_q5 = (main_s1 != nullptr)
            ? fast_round_i32(w_interf * (2.0f * kAmpS1 * 32.0f))
            : 0;
        int16_t *dst_llr = slot.llr + half * 112u;

        for (uint32_t c = 0u; c < 56u; ++c) {
          int32_t db1_q5 = static_cast<int32_t>(q4[c * 4u + 0u]) - static_cast<int32_t>(q4[c * 4u + 3u]);
          int32_t db2_q5 = static_cast<int32_t>(q4[c * 4u + 1u]) - static_cast<int32_t>(q4[c * 4u + 2u]);
          if (main_s1 != nullptr) {
            const uint32_t bi = half * 112u + c * 2u;
            db1_q5 -= (packed_tx_sign(main_s1->tx_bits, bi + 0u) > 0.0f) ? sic_q5 : -sic_q5;
            db2_q5 -= (packed_tx_sign(main_s1->tx_bits, bi + 1u) > 0.0f) ? sic_q5 : -sic_q5;
          }
          const int32_t p1 = db1_q5 * w_s1_q10;
          const int32_t p2 = db2_q5 * w_s1_q10;
          const int32_t s1 = p1 >> 31, s2 = p2 >> 31;
          int32_t d1 = (((p1 ^ s1) - s1 + 512) >> 10);
          int32_t d2 = (((p2 ^ s2) - s2 + 512) >> 10);
          if (d1 > 8192) d1 = 8192;
          if (d2 > 8192) d2 = 8192;
          d1 = (d1 ^ s1) - s1;
          d2 = (d2 ^ s2) - s2;
          int32_t acc1 = static_cast<int32_t>(dst_llr[c * 2u + 0u]) + d1;
          int32_t acc2 = static_cast<int32_t>(dst_llr[c * 2u + 1u]) + d2;
          if (acc1 > 30000) acc1 = 30000; else if (acc1 < -30000) acc1 = -30000;
          if (acc2 > 30000) acc2 = 30000; else if (acc2 < -30000) acc2 = -30000;
          dst_llr[c * 2u + 0u] = static_cast<int16_t>(acc1);
          dst_llr[c * 2u + 1u] = static_cast<int16_t>(acc2);
          if (is_main && (c & 7u) == 0u) {
            const float d_b1 = static_cast<float>(db1_q5) * (0.70710678f * (1.0f / 32.0f));
            accum_shell_snr(3u, 1.41421356f * kAmpS1 * w_self, d_b1, tr.tile_nstd[tidx], 1.41421356f * kAmpS1 * (w_interf + wp));
          }
        }
        any_added = true;
      }
      if (any_added) {
        if (slot.obs_count < 250u) slot.obs_count++;
        if (slot.obs_count >= 2u || (!partial && (any_main || any_sic))) {
          const uint32_t exp_slot = (fine_rx || uidx >= 128u) ? (91u + uidx) : uidx;
          if (stage_converged_i16(slot, 1u, static_cast<uint16_t>(uidx), exp_slot, probe) && any_sic) {
            ++sic_cancels;
          }
        }
      }
    };

    auto visit_pair = [&](unsigned pass, unsigned unit, unsigned t0, unsigned t1, bool vertical) noexcept {
      const bool partial = !coarse_visible(t0) || !coarse_visible(t1);
      if (partial && !(pass == 0 &&
          ((coarse_visible(t0) && erased(t1)) || (coarse_visible(t1) && erased(t0))))) return;
      const unsigned source = coarse_visible(t0) ? t0 : t1;
      const unsigned q = pass ? tr.tile_qalt[source] : tr.tile_qmain[source];
      if (pass && (tr.tile_walt[source] <= 0.18f || q == tr.tile_qmain[source])) return;
      auto matches = [&](unsigned epoch) noexcept {
        return !fine_rx || ((epoch & 1u) == static_cast<unsigned>(vertical));
      };
      if (matches(q)) process_s1_domino(q, unit, t0, t1);
      if (split.valid && !partial && !pass) {
        const unsigned other = tr.tile_qmain[t1];
        if (other != q && matches(other)) process_s1_domino(other, unit, t0, t1);
      }
    };
    for (unsigned pass = 0; pass < 2; ++pass) {
      for (unsigned t = 0; t < kNumTiles; t += 2) visit_pair(pass, t/2, t, t+1, false);
      if (fine_rx) {
        unsigned unit = 0;
        for (unsigned row = 0; row < 14; row += 2) {
          for (unsigned col = 0; col < kTilesX; ++col) {
            const unsigned t = row*kTilesX + col;
            visit_pair(pass, unit++, t, t+kTilesX, true);
          }
        }
        for (unsigned t = 14*kTilesX; t < kNumTiles; t += 2) visit_pair(pass, unit++, t, t+1, true);
      }
    }
  }

  if (sample_s2) {
    const uint32_t s2_conv_start = p2.num_conv;
    uint32_t s2_vis_seen = 0u;
    const uint32_t n_s2_passes = receiver->has_latched_display_profile ? 1u : 2u;
    for (uint32_t s2_pass = 0u; s2_pass < n_s2_passes; ++s2_pass) {
      for (uint32_t tidx = 0u; tidx < kNumTiles; ++tidx) {
        if (!tr.tile_vis[tidx]) continue;
        if (n_s2_passes == 2u) {
          const uint32_t qm_r3 = tr.tile_qmain[tidx] & 7u;
          const uint32_t qa_r3 = tr.tile_qalt[tidx] & 7u;
          const bool is_boot_t = (((tidx + qm_r3 * 7u) % 23u) == 0u) ||
                                 (tr.tile_walt[tidx] > 0.16f && (((tidx + qa_r3 * 7u) % 23u) == 0u));
          if ((s2_pass == 0u) != is_boot_t) continue;
        }
      if (mean_alpha >= 0.18f && s2_vis_seen == 128u && p2.num_conv == s2_conv_start) {
        break;
      }
      ++s2_vis_seen;
      int8_t *m_src = p2.tile_m16_q7 + static_cast<size_t>(tidx) * 672u;
      uint32_t qm = tr.tile_qmain[tidx];
      const uint32_t qa = tr.tile_qalt[tidx];
      const float wm = split.valid ? 1.f : tr.tile_wmain[tidx];
      const float wa = tr.tile_walt[tidx];
      const float wp = tr.tile_wprev[tidx];

      const uint32_t uidx0 = tidx * 2u + 0u;
      const uint32_t uidx1 = tidx * 2u + 1u;


      if (split.valid && tr.tile_wmain[tidx] == 0.f) {
        // A bisected word may have no usable single-capture decode. Write
        // only the matching spatial samples to each parity slot, including
        // W11 where both epochs otherwise occupy the same basis function.
        uint8_t side[224];
        const unsigned below = split_word(ps, tidx, split, side, qm);
        if (below > 0 && below < 224) {
          const float weight = wiener_llr_weight_exact(kAmpS2, 1.f, 0.f, tr.tile_nstd[tidx] * 1.15f);
          for (unsigned half = 0; half < 2; ++half) {
            const unsigned q = half ? split.bottom : split.top;
            const unsigned gated = focus ? weak_modes(m_src, q & 1u, focus) : 0u;
            for (unsigned sub = 0; sub < 2; ++sub) {
              if (gated & (1u << sub)) continue;
              const unsigned unit = uidx0 + sub;
              UnitSlotI8 &sl = get_s2_ring_slot(ps.s2_ring, unit, q);
              if (sl.decoded) { ++already_dec_frame; continue; }
              sl.capture = capture;
              const unsigned mode = sub ? 2u : q & 1u;
              for (unsigned i = 0; i < 224; ++i) {
                if (side[i] == half)
                  accum_llr_s2_i8(sl.llr[i], weight, q7_i8_to_float(m_src[3*i+mode]));
              }
              if (sl.obs_count < 250u) ++sl.obs_count;
              if (sl.obs_count > 1u || (half ? below : 224-below) >= 160u)
                stage_converged_s2_224(sl, static_cast<uint16_t>(unit));
            }
          }
          continue;
        }
      }
      const unsigned gated = focus && wa < 0.05f ? weak_modes(m_src, qm & 1u, focus) : 0u;

      if (kVideoAdaptive && est_tile_loc >= 60.f && wm > 0.87f && crc_rej && tr.tile_nstd[tidx] > 0.05f) {
        int noise = 0, detail = 0;
        for (unsigned i = 0; i < 224; ++i) {
          noise += std::abs(m_src[3*i+1-(qm&1u)]);
          detail += std::abs(m_src[3*i+2]);
        }
        if (noise > 224 * 8 && detail > 224 * 14) integrate_fine(lin_q12, width, height, tr, ps, tidx, m_src, receiver->kt);
      }
      // 1. Sub-0 (uidx0 = tidx*2+0): W_01 on even fseq, W_10 on odd fseq — 0% cross-talk even on 50/50 straddles!
      if (!(gated & 1u)) {
        auto decode_sub0_phase = [&](uint32_t qt, float w_self, uint32_t q_other, float w_other, float w_ghost) noexcept {
          UnitSlotI8 &slot = get_s2_ring_slot(ps.s2_ring, uidx0, qt);
          if (!slot.decoded) slot.capture = capture;
          if (slot.decoded) { ++already_dec_frame; return; }
          const uint32_t par = qt & 1u;
          const float same_par_interf = (((q_other & 1u) == par) ? w_other : 0.0f);
          const float w_llr = wiener_llr_weight_exact(kAmpS2, w_self, same_par_interf, tr.tile_nstd[tidx] * 1.15f);
          int8_t corrected[224];
          const bool equalize = kVideoAdaptive && w_self > 0.87f && (slot.obs_count || crc_rej > 0);
          if (equalize) cancel_leakage(ps.tile_q4_q5 + tidx*224u, m_src, tidx, par, corrected);
          for (uint32_t q_i = 0u; q_i < 224u; ++q_i) {
            const float obs = q7_i8_to_float(equalize ? corrected[q_i] : m_src[q_i * 3u + par]);
            accum_llr_s2_i8(slot.llr[q_i], w_llr, obs);
            if ((q_i & 31u) == 0u) {
              accum_shell_snr(4u, w_self * kAmpS2, obs, tr.tile_nstd[tidx] * 1.15f, kAmpS2 * same_par_interf);
            }
          }
          if (slot.obs_count < 250u) slot.obs_count++;
          if (stage_converged_s2_224(slot, static_cast<uint16_t>(uidx0)) && w_ghost > 0.12f) {
            ++sic_cancels;
          }
        };
        decode_sub0_phase(qm, wm, qa, wa, wp);
        if (wa > 0.16f && qa != qm) {
          decode_sub0_phase(qa, wa, qm, wm, 0.0f);
        }
      }

      // 2. Sub-1 (uidx1 = tidx*2+1): W_11 (16 B H16 on data tiles, 8 B B8 on boot tiles) with Forward & Ghost Hard SIC!
      if (!(gated & 2u)) {
        UnitSlotI8 &slot1_m = get_s2_ring_slot(ps.s2_ring, uidx1, qm);
        if (!slot1_m.decoded) slot1_m.capture = capture;
        if (slot1_m.decoded) {
          ++already_dec_frame;
        } else {
          const UnitSlotI8 *alt_dec  = (wa > 0.02f && qa != qm) ? find_decoded_s2_slot(ps.s2_ring, uidx1, qa) : nullptr;
          const UnitSlotI8 *prev_dec = (wp > 0.02f) ? find_decoded_s2_slot(ps.s2_ring, uidx1, (qm + 4095u) & 4095u) : nullptr;
          const float rem_i = (alt_dec ? 0.0f : wa) + (prev_dec ? 0.0f : wp);
          const float w_llr = wiener_llr_weight_exact(kAmpS2, wm, rem_i, tr.tile_nstd[tidx] * 1.15f);
          for (uint32_t q_i = 0u; q_i < 224u; ++q_i) {
            float obs = q7_i8_to_float(m_src[q_i * 3u + 2u]);
            if (alt_dec)  obs -= wa * kAmpS2 * packed_tx_sign(alt_dec->tx_bits, q_i);
            if (prev_dec) obs -= wp * kAmpS2 * packed_tx_sign(prev_dec->tx_bits, q_i);
            accum_llr_s2_i8(slot1_m.llr[q_i], w_llr, obs);
          }
          if (slot1_m.obs_count < 250u) slot1_m.obs_count++;
          const bool dec_ok = stage_converged_s2_224(slot1_m, static_cast<uint16_t>(uidx1));
          if (dec_ok && (alt_dec != nullptr || prev_dec != nullptr)) ++sic_cancels;

          if ((dec_ok || slot1_m.decoded) && wa > 0.18f && qa != slot1_m.fseq) {
            UnitSlotI8 &slot1_a = get_s2_ring_slot(ps.s2_ring, uidx1, qa);
            if (!slot1_a.decoded) slot1_a.capture = capture;
            if (!slot1_a.decoded) {
              const float w_llr_a = wiener_llr_weight_exact(kAmpS2, wa, wp, tr.tile_nstd[tidx] * 1.2f);
              for (uint32_t q_i = 0u; q_i < 224u; ++q_i) {
                const float obs = q7_i8_to_float(m_src[q_i * 3u + 2u]) -
                                  wm * kAmpS2 * packed_tx_sign(slot1_m.tx_bits, q_i);
                accum_llr_s2_i8(slot1_a.llr[q_i], w_llr_a, obs);
              }
              if (slot1_a.obs_count < 250u) slot1_a.obs_count++;
              if (stage_converged_s2_224(slot1_a, static_cast<uint16_t>(uidx1))) ++sic_cancels;
            }
          }
        }
      }
      }
    }
  }

  // Cold-start tiny-crop fallback: if 0 bootstrap units were visible on Capture 0, require >= 2 independent
  // data units to agree on the exact same 9-bit collar epoch (P_FA <= 512 * 2^-80 = 4.2e-22!)
  if (!ps.epoch_confirmed && p2.num_conv >= 2u) {
    int ci0 = -1;
    for (uint32_t ci = 0u; ci < p2.num_conv; ++ci) {
      const auto uk = static_cast<airgap::inner::UnitKind>(p2.conv[ci].unit_kind);
      if (!p2.conv[ci].verified && !airgap::inner::is_bootstrap_kind(uk) && p2.conv[ci].num_cands > 0u) {
        ci0 = static_cast<int>(ci);
        break;
      }
    }
    if (ci0 >= 0) {
      const ConvergedUnit &cu0 = p2.conv[ci0];
      if (cu0.unver_slot >= 256u) { ci0 = -1; }
    }
    if (ci0 >= 0) {
      const ConvergedUnit &cu0 = p2.conv[ci0];
      const auto uk0 = static_cast<airgap::inner::UnitKind>(cu0.unit_kind);
      const uint8_t prof0 = airgap::inner::profile_for_kind(uk0);
      const uint32_t r0 = cu0.q_fseq & 7u;
      uint8_t tmp_pay[32];
      for (uint32_t ep_try = 0u; ep_try < 512u; ++ep_try) {
        const uint32_t q_try0 = (ep_try << 3u) | r0;
        if (cu0.ring_kind == 3u && (q_try0 % 3u) != 0u) continue;
        if (cu0.ring_kind == 0u && (q_try0 % 3u) == 0u) continue;
        const uint16_t cq0 = (cu0.ring_kind == 4u) ? static_cast<uint16_t>(q_try0 & ~3u) : static_cast<uint16_t>(q_try0);
        airgap::inner::ValidationBudget b0{};
        if (!airgap::inner::verify_data_cand(
                prof0, p2.unver_cands[cu0.unver_slot][0], frame_cand_ep8, cq0,
                static_cast<uint8_t>(cu0.ring_kind), cu0.unit_idx, b0, tmp_pay)) {
          continue;
        }
        const int cand_shift = static_cast<int>(q_try0) - static_cast<int>(cu0.q_fseq);
        bool peer_agreed = false;
        for (uint32_t ci1 = static_cast<uint32_t>(ci0 + 1); ci1 < p2.num_conv && !peer_agreed; ++ci1) {
          const ConvergedUnit &cu1 = p2.conv[ci1];
          const auto uk1 = static_cast<airgap::inner::UnitKind>(cu1.unit_kind);
          if (cu1.verified || airgap::inner::is_bootstrap_kind(uk1) || cu1.unver_slot >= 256u) continue;
          const uint8_t prof1 = airgap::inner::profile_for_kind(uk1);
          const uint32_t q_try1 = static_cast<uint32_t>((static_cast<int>(cu1.q_fseq) + cand_shift) & 4095);
          if (cu1.ring_kind == 3u && (q_try1 % 3u) != 0u) continue;
          if (cu1.ring_kind == 0u && (q_try1 % 3u) == 0u) continue;
          const uint16_t cq1 = (cu1.ring_kind == 4u) ? static_cast<uint16_t>(q_try1 & ~3u) : static_cast<uint16_t>(q_try1);
          airgap::inner::ValidationBudget b1{};
          for (uint8_t p = 0u; p < cu1.num_cands; ++p) {
            if (airgap::inner::verify_data_cand(
                    prof1, p2.unver_cands[cu1.unver_slot][p], frame_cand_ep8, cq1,
                    static_cast<uint8_t>(cu1.ring_kind), cu1.unit_idx, b1, tmp_pay)) {
              peer_agreed = true;
              break;
            }
          }
        }
        if (peer_agreed) {
          frame_q_shift = cand_shift;
          ps.epoch_confirmed = true;
          break;
        }
      }
    }
  }

  std::memcpy(ps.prev_tile_q4_q5, ps.tile_q4_q5, sizeof(ps.tile_q4_q5));
  std::memcpy(ps.prev_tile_half_dc_q8, ps.tile_half_dc_q8, sizeof(ps.tile_half_dc_q8));
  for (uint32_t t = 0u; t < kNumTiles; ++t) {
    ps.prev_tile_valid[t]    = coarse_visible(t);
    ps.prev_tile_qmain[t]    = static_cast<uint32_t>((static_cast<int>(tr.tile_qmain[t]) + frame_q_shift) & 4095);
    ps.prev_tile_qalt[t]     = static_cast<uint32_t>((static_cast<int>(tr.tile_qalt[t])  + frame_q_shift) & 4095);
    ps.prev_tile_wmain_q8[t] = static_cast<uint8_t>(std::clamp(fast_round_i32(tr.tile_wmain[t] * 255.0f), 0, 255));
    ps.prev_tile_walt_q8[t]  = static_cast<uint8_t>(std::clamp(fast_round_i32(tr.tile_walt[t]  * 255.0f), 0, 255));
  }

  if (frame_q_shift != 0) {
    dom_fseq = static_cast<uint32_t>((static_cast<int>(dom_fseq) + frame_q_shift) & 4095);
    ps.last_fseq = dom_fseq;
    auto shift_ring_i16 = [&](UnitSlotI16 *ring, uint32_t count) noexcept {
      for (uint32_t i = 0u; i < count; ++i) {
        if (ring[i].fseq != 0xFFFFFFFFu) {
          ring[i].fseq = static_cast<uint32_t>((static_cast<int>(ring[i].fseq) + frame_q_shift) & 4095);
        }
      }
    };
    shift_ring_i16(ps.far_ring, kTotalFarSlots);
    shift_ring_i16(ps.s0_ring,  kTotalS0Slots);
    shift_ring_i16(ps.s1_ring,  kTotalS1Slots);
    for (uint32_t i = 0u; i < kTotalS2Slots; ++i) {
      if (ps.s2_ring[i].fseq != 0xFFFFFFFFu) {
        ps.s2_ring[i].fseq = static_cast<uint32_t>((static_cast<int>(ps.s2_ring[i].fseq) + frame_q_shift) & 4095);
      }
    }
    for (uint32_t u = 0u; u < 3u; ++u) {
      UnitSlotI16 tmp[4]{};
      for (uint32_t k = 0u; k < 4u; ++k) tmp[k].fseq = 0xFFFFFFFFu;
      for (uint32_t k = 0u; k < 4u; ++k) {
        UnitSlotI16 &s = ps.sm1_ring[u * 4u + k];
        if (s.fseq != 0xFFFFFFFFu) {
          const uint32_t nq = static_cast<uint32_t>((static_cast<int>(s.fseq) + frame_q_shift) & 4092);
          s.fseq = nq;
          tmp[(nq >> 2u) & 3u] = s;
        }
      }
      for (uint32_t k = 0u; k < 4u; ++k) ps.sm1_ring[u * 4u + k] = tmp[k];
    }
  }

  auto mark_ring_slot_decoded = [&](uint16_t rk, uint16_t uidx, uint32_t qf,
                                    airgap::inner::UnitKind uk, const uint8_t raw38[38]) noexcept {
    const uint8_t prof = airgap::inner::profile_for_kind(uk);
    if (rk == 2u) {
      UnitSlotI8 &sl = get_s2_ring_slot(ps.s2_ring, uidx, qf);
      if (!sl.decoded) {
        sl.capture = capture;
        sl.decoded = 1u;
        airgap::inner::encode_bobcat_packed_bits28(receiver->plans, prof, raw38, sl.tx_bits);
        if (sl.obs_count >= 2u) ++mrc_combines;
      }
    } else if (rk == 4u) {
      UnitSlotI16 &sl = get_sm1_ring_slot_i16(ps.sm1_ring, uidx, qf);
      if (!sl.decoded) {
        sl.capture = capture;
        sl.decoded = 1u;
        airgap::inner::encode_bobcat_packed_bits28(receiver->plans, prof, raw38, sl.tx_bits);
        if (sl.obs_count >= 2u) ++mrc_combines;
      }
    } else {
      UnitSlotI16 *ring = (rk == 0u) ? ps.s0_ring : ((rk == 1u) ? ps.s1_ring : ps.far_ring);
      UnitSlotI16 &sl = get_ring_slot_i16(ring, uidx, qf);
      if (!sl.decoded) {
        sl.capture = capture;
        sl.decoded = 1u;
        airgap::inner::encode_bobcat_packed_bits28(receiver->plans, prof, raw38, sl.tx_bits);
        if (sl.obs_count >= 2u) ++mrc_combines;
      }
    }
  };

  auto resolve_full_fseq = [&](uint32_t q12_val) noexcept -> uint32_t {
    if (!ps.has_ref_full_fseq) return q12_val & 4095u;
    const int ref_q = static_cast<int>(ps.ref_full_fseq & 4095u);
    const int dq = ((static_cast<int>(q12_val & 4095u) - ref_q + 2048) & 4095) - 2048;
    return static_cast<uint32_t>(static_cast<int64_t>(ps.ref_full_fseq) + dq);
  };

  auto push_inner_slice8_raw = [&](uint32_t slice_pid, const uint8_t pay8[8]) noexcept {
    if (receiver->transfer_complete || receiver->corrupt_payload) return;
    const uint32_t bsz = receiver->block_bytes;
    if (bsz == 8u) {
      (void)push_verified_fountain_packets(receiver, slice_pid, 1u, pay8);
      return;
    }
    if (large_stage == nullptr) return;
    const uint32_t slices_m = bsz >> 3u;
    uint32_t shift_m = 0u;
    while ((1u << shift_m) < slices_m) ++shift_m;
    const uint32_t wh_pid = slice_pid >> shift_m;
    const uint32_t sl_idx = slice_pid & (slices_m - 1u);

    const uint32_t set_base = (wh_pid & (kLargeStageSets - 1u)) * kLargeStageWays;
    uint32_t pick = set_base;
    bool found = false;
    bool has_empty = false;
    uint32_t best_age = 0u;
    const uint32_t tick = ++ps.large_stage_tick;
    for (uint32_t way = 0u; way < kLargeStageWays; ++way) {
      const uint32_t idx = set_base + way;
      const LargeBlockStage &cand = large_stage[idx];
      const bool empty = (cand.lo_mask == 0ULL && cand.hi_mask == 0ULL);
      if (!empty && cand.wh_pkt_id == wh_pid) {
        pick = idx;
        found = true;
        break;
      }
      if (empty) {
        if (!has_empty) {
          pick = idx;
          has_empty = true;
        }
      } else if (!has_empty) {
        const uint32_t age = tick - cand.last_touch;
        if (way == 0u || age > best_age) {
          best_age = age;
          pick = idx;
        }
      }
    }
    LargeBlockStage &st = large_stage[pick];
    if (!found) {
      st.wh_pkt_id = wh_pid;
      st.lo_mask = 0ULL;
      st.hi_mask = 0ULL;
    }
    st.last_touch = tick;
    std::memcpy(st.data + sl_idx * 8u, pay8, 8u);
    if (sl_idx < 64u) st.lo_mask |= (uint64_t{1} << sl_idx);
    else              st.hi_mask |= (uint64_t{1} << (sl_idx - 64u));

    const uint64_t want_lo = (slices_m >= 64u) ? ~uint64_t{0} : ((uint64_t{1} << slices_m) - 1ULL);
    const uint64_t want_hi = (slices_m <= 64u) ? 0ULL
        : ((slices_m >= 128u) ? ~uint64_t{0} : ((uint64_t{1} << (slices_m - 64u)) - 1ULL));
    if (st.lo_mask == want_lo && st.hi_mask == want_hi) {
      st.lo_mask = 0ULL;
      st.hi_mask = 0ULL;
      (void)push_verified_fountain_packets(receiver, wh_pid, 1u, st.data);
    }
  };

  auto push_inner_unit_data = [&](uint16_t shell_kind, uint16_t uidx, uint32_t q_eff,
                                  uint8_t n_slices, const uint8_t pay[32]) noexcept {
    if (receiver->transfer_complete || receiver->corrupt_payload) return;
    if (!receiver->fountain_initialized) {
      if (ps.num_early < kMaxEarlyPkts) {
        EarlyUnit &eu = ps.early_units[ps.num_early++];
        eu.ring_kind  = shell_kind;
        eu.unit_idx   = uidx;
        eu.q_fseq     = q_eff;
        eu.num_slices = n_slices;
        // ConvergedUnit::pay32 has 16 bytes. Only one or two slices are valid.
        std::memcpy(eu.data, pay, static_cast<size_t>(n_slices) * 8u);
      }
      return;
    }
    const uint32_t bsz = receiver->block_bytes;
    const uint32_t slices_per_blk = bsz >> 3u;
    const uint32_t full_fseq = resolve_full_fseq(q_eff);
    const uint32_t pid0 = airgap::inner::alloc_slice_pid0(
        full_fseq, shell_kind, uidx, slices_per_blk, receiver->latched_display_profile);
    const bool no_wrap = (pid0 < airgap::inner::kMaxSlicePktId) &&
                         (n_slices <= airgap::inner::kMaxSlicePktId - pid0);
    if (no_wrap && bsz == 8u) {
      (void)push_verified_fountain_packets(receiver, pid0, n_slices, pay);
      return;
    }
    if (no_wrap && bsz == 16u && n_slices == 2u && (pid0 & 1u) == 0u) {
      (void)push_verified_fountain_packets(receiver, pid0 >> 1u, 1u, pay);
      return;
    }
    if (no_wrap && bsz == 16u && n_slices == 4u && (pid0 & 1u) == 0u) {
      (void)push_verified_fountain_packets(receiver, pid0 >> 1u, 2u, pay);
      return;
    }
    for (uint8_t s = 0u; s < n_slices; ++s) {
      push_inner_slice8_raw(airgap::inner::wrap_slice_pid(pid0 + s), pay + s * 8u);
    }
  };

  // A long jump is harmless when no decoded slots were reused. Fresh
  // descriptor plus stale slots requires a clean optical restart.
  if (stale_descriptor(distant_reference, already_dec_frame)) descriptor_conflict = true;
  const bool hold_capture = descriptor_conflict || (ps.require_descriptor && !descriptor_seen);
  if (descriptor_conflict && !had_fountain) {
    // A cold exposure spanning two transfers must not select one by scan order.
    clear_receiver_fountain(receiver);
  }
  if (!hold_capture && receiver->fountain_initialized && ps.num_early > 0u) {
    const uint32_t ne = ps.num_early;
    ps.num_early = 0u;
    for (uint32_t ei = 0u; ei < ne; ++ei) {
      const EarlyUnit &eu = ps.early_units[ei];
      push_inner_unit_data(eu.ring_kind, eu.unit_idx, eu.q_fseq, eu.num_slices, eu.data);
    }
  }

  bool verified_dominant_phase = false;
  for (uint32_t ci = 0u; !hold_capture && ci < p2.num_conv; ++ci) {
    ConvergedUnit &cu = p2.conv[ci];
    const auto uk = static_cast<airgap::inner::UnitKind>(cu.unit_kind);
    const uint32_t q_eff = static_cast<uint32_t>((static_cast<int>(cu.q_fseq) + frame_q_shift) & 4095);
    const uint32_t sh_diag = (cu.ring_kind == 4u) ? 0u : ((cu.ring_kind == 3u) ? 1u : (cu.ring_kind + 2u));

    if (airgap::inner::is_bootstrap_kind(uk)) {
      if (cu.verified) dec_per_shell[sh_diag]++;
      continue;
    }

    const uint8_t n_slices = (uk == airgap::inner::UnitKind::Data16B_H16) ? 2u : 1u;
    const uint32_t dec_inc = 1u;

    if (cu.verified) {
      dec_per_shell[sh_diag] += dec_inc;
      verified_dominant_phase |= q_eff == dom_fseq;
      push_inner_unit_data(cu.ring_kind, cu.unit_idx, q_eff, n_slices, cu.pay32);
      continue;
    }

    if (!ps.epoch_confirmed) {
      ++crc_rej;
      ++rej_per_shell[sh_diag];
      continue;
    }
    if (cu.ring_kind == 3u && (q_eff % 3u) != 0u) { ++crc_rej; ++rej_per_shell[sh_diag]; continue; }
    if (cu.ring_kind == 0u && (q_eff % 3u) == 0u) { ++crc_rej; ++rej_per_shell[sh_diag]; continue; }

    const uint8_t prof = airgap::inner::profile_for_kind(uk);
    const uint16_t cq12 = (cu.ring_kind == 4u) ? static_cast<uint16_t>(q_eff & ~3u) : static_cast<uint16_t>(q_eff);
    airgap::inner::ValidationBudget budget{};
    uint8_t pay32[32] = {};
    uint8_t win_idx = 0u;
    bool ok = false;
    if (cu.unver_slot < 256u) {
      for (uint8_t p = 0u; p < cu.num_cands; ++p) {
        if (airgap::inner::verify_data_cand(
                prof, p2.unver_cands[cu.unver_slot][p], frame_cand_ep8, cq12,
                static_cast<uint8_t>(cu.ring_kind), cu.unit_idx, budget, pay32)) {
          win_idx = p;
          ok = true;
          break;
        }
      }
    }
    if (!ok) {
      ++crc_rej;
      ++rej_per_shell[sh_diag];
      continue;
    }

    mark_ring_slot_decoded(cu.ring_kind, cu.unit_idx, q_eff, uk, p2.unver_cands[cu.unver_slot][win_idx]);
    dec_per_shell[sh_diag] += dec_inc;
    verified_dominant_phase |= q_eff == dom_fseq;
    push_inner_unit_data(cu.ring_kind, cu.unit_idx, q_eff, n_slices, pay32);
  }

  // Optical timing alone can drift by a full 4096-frame cycle under glare.
  // Advance the fountain reference only on verified data. A full descriptor
  // takes precedence, and all units in this capture use the same reference.
  if (!hold_capture && !descriptor_seen && had_reference && verified_dominant_phase) {
    const int ref_q = static_cast<int>(entry_ref & 4095u);
    const int delta = ((static_cast<int>(dom_fseq & 4095u) - ref_q + 2048) & 4095) - 2048;
    if (delta >= -32 && delta <= 1500)
      ps.ref_full_fseq = entry_ref + static_cast<uint32_t>(delta);
  }

  const uint32_t total_dec_frame =
      dec_per_shell[0] + dec_per_shell[1] + dec_per_shell[2] + dec_per_shell[3] + dec_per_shell[4];
  if (total_dec_frame > 0u || already_dec_frame > 0u) {
    ps.consec_zero_dec = 0u;
  } else {
    if (++ps.consec_zero_dec >= 2u) {
      ps.epoch_confirmed = false;
      ps.has_last_fseq = false;
    }
  }

#if !defined(__wasm__)
  const auto t_end = std::chrono::steady_clock::now();
  const uint32_t fec_us = static_cast<uint32_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(t_end - t_after_res).count());
#endif

  uint32_t region_mask = 0u;
  float min_lb = 1.0f, max_lw = 0.0f;
  int min_det_v = 99, max_det_v = -99;
  bool has_mid_v = false;
  uint32_t phase_mask = 0u;
  bool far_active = false, s0_active = false;
  uint32_t seen_even_q = ((dom_fseq & 1u) == 0u) ? dom_fseq : ((dom_fseq + 1u) & 4095u);
  uint32_t seen_odd_q  = ((dom_fseq & 1u) == 1u) ? dom_fseq : ((dom_fseq + 1u) & 4095u);
  for (uint32_t i = 0u; i < num_idx; ++i) {
    const IndexedHub &ih = tr.idx_nodes[i];
    if (!ih.glare_bad) {
      min_lb = std::min(min_lb, ih.l_black);
      max_lw = std::max(max_lw, ih.l_white);
      auto record_phase = [&](uint32_t raw_q) noexcept {
        const uint32_t q_eff = static_cast<uint32_t>((static_cast<int>(raw_q) + frame_q_shift) & 4095);
        if ((q_eff & 1u) == 0u) { phase_mask |= 0x1u; seen_even_q = q_eff; }
        else                    { phase_mask |= 0x2u; seen_odd_q  = q_eff; }
        if ((q_eff % 3u) == 0u) far_active = true;
        else                    s0_active  = true;
      };
      record_phase(ih.q_main);
      if (ih.w_alt > 0.16f) record_phase(ih.q_alt);
    }
    min_det_v = std::min<int>(min_det_v, ih.v);
    max_det_v = std::max<int>(max_det_v, ih.v);
    if (ih.v >= 2 && ih.v <= 4) has_mid_v = true;

    if (ih.u <= 1 && ih.v <= 1) region_mask |= (1u << 0);
    if (ih.u >= 11 && ih.v <= 1) region_mask |= (1u << 1);
    if (ih.u >= 11 && ih.v >= 5) region_mask |= (1u << 2);
    if (ih.u <= 1 && ih.v >= 5) region_mask |= (1u << 3);
    if (ih.u >= 2 && ih.u <= 3 && ih.v >= 2 && ih.v <= 4) region_mask |= (1u << 4);
    if (ih.u >= 9 && ih.u <= 10 && ih.v >= 2 && ih.v <= 4) region_mask |= (1u << 5);
    if (ih.u >= 5 && ih.u <= 7 && ih.v <= 2) region_mask |= (1u << 6);
    if (ih.u >= 5 && ih.u <= 7 && ih.v >= 4) region_mask |= (1u << 7);
    if (ih.u >= 2 && ih.u <= 5 && ih.v == 3) region_mask |= (1u << 8);
    if (ih.u >= 7 && ih.u <= 10 && ih.v == 3) region_mask |= (1u << 9);
  }

  receiver->last_rx_locked = true;
  receiver->last_measured_px_per_tile = static_cast<double>(est_tile_loc);
  receiver->ema_pilot_snr_db = receiver->has_snr_ema
      ? (0.65 * receiver->ema_pilot_snr_db + 0.35 * collar_snr_db)
      : collar_snr_db;
  receiver->has_snr_ema = true;

  float qx[4], qy_arr[4];
  {
    const float kCornerX[4] = {0.0f, 1664.0f, 1664.0f, 0.0f};
    const float kCornerY[4] = {0.0f, 0.0f,    960.0f,  960.0f};
    const double dc = ps.H[6] * 832.0 + ps.H[7] * 480.0 + ps.H[8];
    float cx_mid = 0.0f, cy_mid = 0.0f;
    project_disp_mesh(ps.H, ps.hub_res_dx, ps.hub_res_dy, 832.0f, 480.0f, cx_mid, cy_mid);
    for (int c = 0; c < 4; ++c) {
      const double dk = ps.H[6] * static_cast<double>(kCornerX[c]) +
                        ps.H[7] * static_cast<double>(kCornerY[c]) + ps.H[8];
      if (std::abs(dc) > 1e-6 && (dk * dc) > 0.08 * (dc * dc)) {
        project_disp_mesh(ps.H, ps.hub_res_dx, ps.hub_res_dy, kCornerX[c], kCornerY[c], qx[c], qy_arr[c]);
      } else {
        float hx = 0.0f, hy = 0.0f;
        project_disp_mesh(ps.H, ps.hub_res_dx, ps.hub_res_dy,
                          0.5f * (832.0f + kCornerX[c]), 0.5f * (480.0f + kCornerY[c]), hx, hy);
        qx[c]     = cx_mid + 4.0f * (hx - cx_mid);
        qy_arr[c] = cy_mid + 4.0f * (hy - cy_mid);
      }
    }
  }

  stats.anchors_detected = num_idx;
  stats.tiles_visible = vis_tiles;
  stats.units_decoded_this_frame = total_dec_frame;
  stats.units_mrc_combined = mrc_combines;
  stats.units_sic_assisted = sic_cancels;
  stats.units_mac_rejected = crc_rej;
  stats.unique_blocks_collected = receiver->unique_blocks;
  stats.blocks_needed = receiver->total_blocks;
  stats.transfer_complete = receiver->transfer_complete ? 1u : 0u;
  stats.detected_display_profile = receiver->latched_display_profile;
  stats.estimated_blend_alpha = static_cast<double>(mean_alpha);
  stats.estimated_ghost_beta  = static_cast<double>(mean_beta);
  stats.mean_pilot_snr_db     = collar_snr_db;
  stats.measured_px_per_tile  = static_cast<double>(est_tile_loc);
  for (int c = 0; c < 4; ++c) {
    stats.corners_xy[c * 2 + 0] = static_cast<double>(qx[c]);
    stats.corners_xy[c * 2 + 1] = static_cast<double>(qy_arr[c]);
  }

  airgap_receiver_diagnostics_t &dg = receiver->diag;
  dg.corner_mask   = region_mask;
  dg.lock_mode     = (num_idx >= 4u) ? AIRGAP_LOCK_MULTI_ANC : AIRGAP_LOCK_2_ANCHOR;
  dg.reproj_rms_px = reproj_rms;
  dg.tiles_total   = kNumTiles;
  dg.tiles_visible = vis_tiles;
  dg.tiles_cropped = crop_tiles;
  dg.tiles_glared  = glared_tiles;
  dg.hdr_band_mask = 0u;
  dg.hdr_top_ok    = (min_det_v == 0) ? 1u : 0u;
  dg.hdr_mid_ok    = has_mid_v ? 1u : 0u;
  dg.hdr_bot_ok    = (max_det_v == 6) ? 1u : 0u;
  dg.hdr_phases_valid = (mean_alpha > 0.16f) ? 0x3u : (phase_mask != 0u ? phase_mask : ((dom_fseq & 1u) ? 0x2u : 0x1u));
  dg.hdr_phase0_fseq  = seen_even_q;
  dg.hdr_phase1_fseq  = seen_odd_q;
  dg.fseq_delta       = receiver->has_last_diag_fseq
      ? static_cast<int32_t>(dom_fseq) - static_cast<int32_t>(receiver->last_diag_fseq)
      : 0;
  receiver->last_diag_fseq = dom_fseq;
  receiver->has_last_diag_fseq = true;
  dg.active_resample_grid = (est_tile_loc >= 42.5f) ? 64u : ((est_tile_loc >= 21.0f) ? 32u : 16u);
  dg.stair_min_dn = static_cast<double>(kGamma22Tables.q12_to_gamma22[std::clamp(static_cast<int>(min_lb * 4096.0f), 0, 4096)]);
  dg.stair_max_dn = static_cast<double>(kGamma22Tables.q12_to_gamma22[std::clamp(static_cast<int>(max_lw * 4096.0f), 0, 4096)]);
  dg.glare_pct    = (vis_tiles + glared_tiles > 0u)
      ? (100.0 * static_cast<double>(glared_tiles) / static_cast<double>(vis_tiles + glared_tiles))
      : 0.0;
  for (int b = 0; b < 4; ++b) dg.band_snr_db[b] = collar_snr_db;
  if (!far_active && !s0_active) {
    if ((dom_fseq % 3u) == 0u) far_active = true;
    else                       s0_active  = true;
  }
  const bool shell_scale_active[5] = {
      true, far_active, s0_active, (est_tile_loc >= 21.0f), sample_s2
  };
  for (int lv = 0; lv < 5; ++lv) {
    if (!shell_scale_active[lv]) {
      ps.has_shell_snr_ema[lv] = 0u;
      ps.ema_shell_snr_db[lv]  = 0.0;
      dg.level_snr_db[lv]      = 0.0;
    } else if (shell_cnt[lv] > 0u) {
      const double snr_lin_lv = shell_sig2[lv] / std::max(1e-9, shell_var2[lv]);
      const double snr_db_lv  = (snr_lin_lv > 0.05)
          ? std::clamp(10.0 * std::log10(snr_lin_lv), 0.1, 38.0)
          : 0.0;
      ps.ema_shell_snr_db[lv] = ps.has_shell_snr_ema[lv]
          ? (0.65 * ps.ema_shell_snr_db[lv] + 0.35 * snr_db_lv)
          : snr_db_lv;
      ps.has_shell_snr_ema[lv] = 1u;
      dg.level_snr_db[lv]      = ps.ema_shell_snr_db[lv];
    } else {
      dg.level_snr_db[lv] = ps.has_shell_snr_ema[lv] ? ps.ema_shell_snr_db[lv] : 0.0;
    }
    dg.level_decoded_frame[lv]      = dec_per_shell[lv];
    dg.level_decoded_total[lv]     += dec_per_shell[lv];
    dg.level_rejected_total[lv + 1] += rej_per_shell[lv];
  }
  dg.level_snr_db[5] = 0.0;
  dg.level_decoded_frame[5] = 0u;
  dg.level_rejected_total[0] += crc_rej;
#if !defined(__wasm__)
  dg.registration_us = grid_us;
  dg.resample_dpw_us = res_us;
  dg.fec_decode_us   = fec_us;
#endif
  dg.frames_locked++;

  finish_optical_capture(receiver, ps, hold_capture, descriptor_conflict);
  if (out_stats != nullptr) *out_stats = stats;
  if (receiver->corrupt_payload) return AIRGAP_ERR_CORRUPT_PAYLOAD;
  return receiver->transfer_complete ? AIRGAP_COMPLETE : AIRGAP_NEED_MORE;
}

} // namespace airgap::internal
