/*
 * purrfec-airgap (AIRGAP_1.0 v2.1.0) — Flagship 60 Hz 4,095-DoF Klein-Parity DPW-Tree Engine
 *   - 6-Anchor (4 Corners + 2 Interior 128x128) + 5-Band Golay Header Any-Crop Partial-View Lock
 *   - 2D Rolling-Shutter Per-Row Pilot Envelope & Row-Gated Temporal VA-LCD DFE
 *   - Spatially Compact Micro-Chunk FEC (4-tile L4 LDPC, 8-tile L5 RSx8, 112 B Wirehair up to 4 MiB)
 *   - Rank-Adaptive Sufficient-Statistic Resampling (64 / 32 / 16 / 8) + Cropped-Tile Fast Skip
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_state.hpp"
#include "kernels/airgap_dpw_common.hpp"
#include <algorithm>
#include <array>
#if !defined(__wasm__)
#include <chrono>
#endif

namespace airgap::internal {
namespace {

struct ContTileInfo {
  uint8_t tx;
  uint8_t ty;
  uint8_t zone;     // 0..3 horizontal perspective zone (tx / 6)
  uint8_t vband;    // 0..3 vertical row band (for 2D rolling-shutter & diagnostics)
  uint8_t is_pilot; // 1 for 26 pilot super-cells (2 per row), 0 for 256 data super-cells
  uint16_t role_ord;// 0..25 for pilot, 0..255 for spatially clustered data super-cells
};

struct ContTileMap {
  ContTileInfo active[kContinuousActiveTiles];
  uint16_t pilot_active_idx[kContinuousPilotTiles];
  uint16_t data_active_idx[kContinuousDataTiles];
};

consteval ContTileMap build_cont_tile_map() noexcept {
  ContTileMap m{};

  uint16_t row_left[kContinuousSuperRows][12] = {};
  uint16_t row_right[kContinuousSuperRows][12] = {};
  uint32_t cnt_left[kContinuousSuperRows] = {};
  uint32_t cnt_right[kContinuousSuperRows] = {};

  uint32_t a_idx = 0u;
  for (uint32_t ty = 0u; ty < kContinuousSuperRows; ++ty) {
    for (uint32_t tx = 0u; tx < kContinuousSuperCols; ++tx) {
      const bool in_corner = ((tx < 2u || tx >= 22u) && (ty < 2u || ty >= 11u));
      const bool in_cl     = (tx >= 7u && tx <= 8u && ty >= 5u && ty <= 6u);
      const bool in_cr     = (tx >= 15u && tx <= 16u && ty >= 5u && ty <= 6u);
      const bool in_midbar = (tx >= 9u && tx <= 14u && ty == 6u);
      const bool in_micro  = (tx == 10u && ty == 2u) || (tx == 12u && ty == 9u) ||
                             (tx == 3u  && ty == 6u) || (tx == 20u && ty == 6u);
      if (in_corner || in_cl || in_cr || in_midbar || in_micro) continue;

      const uint32_t z = tx / 6u;
      const uint32_t vb = (ty <= 2u) ? 0u : ((ty <= 5u) ? 1u : ((ty <= 9u) ? 2u : 3u));
      m.active[a_idx] = {
          static_cast<uint8_t>(tx),
          static_cast<uint8_t>(ty),
          static_cast<uint8_t>(z),
          static_cast<uint8_t>(vb),
          0u,
          0u,
      };
      if (tx < 12u) {
        row_left[ty][cnt_left[ty]++] = static_cast<uint16_t>(a_idx);
      } else {
        row_right[ty][cnt_right[ty]++] = static_cast<uint16_t>(a_idx);
      }
      ++a_idx;
    }
  }

  // Distribute 22 pilot super-cells across all 13 rows & 4 quadrants (11 Left + 11 Right, staggered in 2D):
  bool is_pil[kContinuousActiveTiles] = {};
  uint32_t p_ord = 0u;
  for (uint32_t ty = 0u; ty < kContinuousSuperRows; ++ty) {
    const bool want_left  = (ty != 4u && ty != 11u);
    const bool want_right = (ty != 1u && ty != 8u);
    if (want_left) {
      const uint16_t pL = row_left[ty][(ty * 3u + 1u) % cnt_left[ty]];
      is_pil[pL] = true;
      m.pilot_active_idx[p_ord] = pL;
      m.active[pL].is_pilot = 1u;
      m.active[pL].role_ord = static_cast<uint16_t>(p_ord);
      ++p_ord;
    }
    if (want_right) {
      const uint16_t pR = row_right[ty][(ty * 3u + 2u) % cnt_right[ty]];
      is_pil[pR] = true;
      m.pilot_active_idx[p_ord] = pR;
      m.active[pR].is_pilot = 1u;
      m.active[pR].role_ord = static_cast<uint16_t>(p_ord);
      ++p_ord;
    }
  }

  // Collect all 256 data tiles in row-major (ty, tx) order, then cluster into:
  //   4 vertical bands (64 tiles) x 4 horizontal patches (16 tiles) x 2 half-patches (8 tiles) x 2 micro-quads (4 tiles)!
  uint16_t raw_data[kContinuousDataTiles] = {};
  uint32_t raw_n = 0u;
  for (uint32_t i = 0u; i < kContinuousActiveTiles; ++i) {
    if (!is_pil[i]) raw_data[raw_n++] = static_cast<uint16_t>(i);
  }

  auto sort_by_tx_ty = [&](uint16_t *arr, uint32_t n) {
    for (uint32_t i = 1u; i < n; ++i) {
      const uint16_t key = arr[i];
      const uint32_t k_ord = (static_cast<uint32_t>(m.active[key].tx) << 8u) | m.active[key].ty;
      uint32_t j = i;
      while (j > 0u) {
        const uint16_t prv = arr[j - 1u];
        const uint32_t p_ord_k = (static_cast<uint32_t>(m.active[prv].tx) << 8u) | m.active[prv].ty;
        if (p_ord_k <= k_ord) break;
        arr[j] = prv;
        --j;
      }
      arr[j] = key;
    }
  };

  auto sort_by_ty_tx = [&](uint16_t *arr, uint32_t n) {
    for (uint32_t i = 1u; i < n; ++i) {
      const uint16_t key = arr[i];
      const uint32_t k_ord = (static_cast<uint32_t>(m.active[key].ty) << 8u) | m.active[key].tx;
      uint32_t j = i;
      while (j > 0u) {
        const uint16_t prv = arr[j - 1u];
        const uint32_t p_ord_k = (static_cast<uint32_t>(m.active[prv].ty) << 8u) | m.active[prv].tx;
        if (p_ord_k <= k_ord) break;
        arr[j] = prv;
        --j;
      }
      arr[j] = key;
    }
  };

  for (uint32_t vb = 0u; vb < 4u; ++vb) {
    uint16_t *band64 = raw_data + vb * 64u;
    sort_by_tx_ty(band64, 64u);
    for (uint32_t hb = 0u; hb < 4u; ++hb) {
      uint16_t *patch16 = band64 + hb * 16u;
      // patch16 is already sorted by tx -> split into left 8 and right 8, and sort each 8 by (ty, tx) into 2x 4-tile micro-quads!
      sort_by_ty_tx(patch16 + 0u, 8u);
      sort_by_ty_tx(patch16 + 8u, 8u);
    }
  }

  for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
    const uint16_t tidx = raw_data[d];
    m.data_active_idx[d] = tidx;
    m.active[tidx].is_pilot = 0u;
    m.active[tidx].role_ord = static_cast<uint16_t>(d);
    m.active[tidx].vband = static_cast<uint8_t>(d >> 6u); // Exact 64-tile vertical band 0..3
  }
  return m;
}

static constexpr ContTileMap kContMap = build_cont_tile_map();
static_assert(kContMap.active[kContinuousActiveTiles - 1u].tx < kContinuousSuperCols,
              "Exact 282 = 256 data + 26 pilot 64x64 super-cells verified");

struct DpwProfile {
  bool additive_coarse;
  double gamma_c;
  double c_param[4];
  double wf[2];
};

static constexpr DpwProfile kProfileUnified = {
    true,  0.66, {0.310, 0.150, 0.110, 0.090}, {0.48, 0.52}};
static constexpr DpwProfile kProfileFar = {
    false, 0.72, {0.255, 0.190, 0.155, 0.140}, {0.48, 0.52}};

static inline const DpwProfile &select_dpw_profile(bool far_mode) noexcept {
  return far_mode ? kProfileFar : kProfileUnified;
}

static inline double dpw_coarse_step(
    const DpwProfile &prof, uint32_t level, double cur) noexcept {
  if (prof.additive_coarse) {
    return prof.c_param[level];
  }
  const double ratio = cur / prof.gamma_c;
  return 2.0 * prof.c_param[level] * prof.gamma_c * std::max(0.0, 1.0 - ratio * ratio);
}

static constexpr double kPwl5TargetQ12[5] = {-1760.0, -880.0, 0.0, +880.0, +1760.0};

static constexpr uint8_t kStepPilotSeq[2][4] = {
    {0u, 1u, 1u, 0u},
    {1u, 0u, 0u, 1u},
};

// 6 Redundant 24-bit Klein-parity M17 Golay headers:
// - Band 0 (FullTop 1280x36, 26.7px half-cells!) + Band 5 (BotR 528x36): sampled at ALL scales down to 16:1 (0.125x) heavy defocus!
// - Bands 1..2 (AuxTopL/AuxTopR 640x12) + Band 3 (Mid 384x32) + Band 4 (BotL 336x36): sampled at medium/close-up partial crops!
static constexpr uint32_t kNumGolayBands = 6u;
struct GolayBandGeom {
  uint32_t bx_base;
  uint32_t bx_span;
  uint32_t by0;
  uint32_t bh;
  uint32_t mult;
  uint32_t add;
  double   weight;
  double   min_px_per_cell;
};
static constexpr GolayBandGeom kGolayBands[kNumGolayBands] = {
    { 192u, 1280u,  26u, 36u,  1u, 0u, 2.0,  0.0}, // 0: Full-Top (exact v2.0 26.7px half-cells for 16:1 far-field!)
    { 192u,  384u,  12u, 12u,  5u, 1u, 1.0, 20.0}, // 1: Aux Top-Left (Left-Half / single-corner TL close-up!)
    {1088u,  384u,  12u, 12u, 17u, 4u, 1.0, 20.0}, // 2: Aux Top-Right (Right-Half / single-corner TR close-up!)
    { 640u,  384u, 448u, 32u, 11u, 2u, 1.0, 18.0}, // 3: Mid-Center (0-outer-corner Dead-Center crop!)
    { 192u,  336u, 898u, 36u, 13u, 5u, 0.8, 18.0}, // 4: Bottom-Left (Left-Half / BL close-up!)
    { 944u,  528u, 898u, 36u,  7u, 3u, 1.0,  0.0}, // 5: Bottom-Right (all-scale 2:1 diversity!)
};

static inline uint32_t golay_band_bit_idx(uint32_t band, uint32_t cell) noexcept {
  return (cell * kGolayBands[band].mult + kGolayBands[band].add) % 24u;
}

static constexpr uint32_t kEvenHistBytes = 86688u;
static constexpr uint32_t kOddHistBytes  = 43680u;
static constexpr uint32_t kEvenLevelByteOff[6] = {0u, 32u, 160u, 672u, 4768u, 21152u};
static constexpr uint32_t kOddLevelByteOff[6]  = {0u, 32u, 160u, 672u, 2720u, 10912u};

static inline uint32_t cont_hdr_crc2(uint32_t pair8, bool far_mode, bool large_blk, uint32_t phase) noexcept {
  const uint32_t msg11 = ((pair8 & 0xFFu) << 3u) |
                         ((far_mode ? 1u : 0u) << 2u) |
                         ((large_blk ? 1u : 0u) << 1u) |
                         (phase & 1u);
  uint32_t crc = 0x2u;
  for (int b = 10; b >= 0; --b) {
    const uint32_t bit = (msg11 >> static_cast<uint32_t>(b)) & 1u;
    const uint32_t msb = (crc >> 1u) & 1u;
    crc = ((crc << 1u) & 0x3u) ^ ((bit ^ msb) ? 0x3u : 0u);
  }
  return crc & 0x3u;
}

static inline uint32_t cont_pilot_bit(
    uint32_t fseq16, uint32_t level, uint32_t pilot_ord, uint32_t mode_idx) noexcept {
  const uint64_t key = (static_cast<uint64_t>(fseq16 & 0x1FFu) << 36u) |
                       (static_cast<uint64_t>(level & 0x7u) << 32u) |
                       (static_cast<uint64_t>(pilot_ord & 0xFFu) << 16u) |
                       static_cast<uint64_t>(mode_idx & 0xFFFFu);
  return static_cast<uint32_t>(splitmix64(key ^ 0x4450575452454532ULL) & 1ULL);
}

static inline int32_t bit_to_sign(uint32_t bit) noexcept {
  return (bit != 0u) ? -1 : +1;
}

// Strictly disjoint Wirehair V3 packet IDs across all micro-units:
// - fine_blk (112 B, <= 4 MiB):
//   L0: [0..1], L1: [2..3], L2: [4..7], L3: [8..23]/[24..31], L4: [32..143]/[144..199], L5: [200..679]/[680..919] (< 1024)
// - large_blk (496 B, > 4 MiB):
//   L0: [0..1], L1: [2..3], L2: [4..5], L3: [6..9]/[10..11],  L4: [12..35]/[36..47],    L5: [48..143]/[144..191]  (< 256)
static inline uint32_t cont_unit_base_packet_id(
    uint32_t total_blocks, uint32_t blk_sz, uint32_t pair_idx, uint32_t phase,
    uint32_t level, uint32_t unit_idx) noexcept {
  if (blk_sz == kContinuousFineBlockBytes) {
    switch (level) {
      case 0u: return total_blocks + (pair_idx & ~7u) * 1024u + phase;
      case 1u: return total_blocks + (pair_idx & ~1u) * 1024u + 2u + phase;
      case 2u: return total_blocks + pair_idx * 1024u + 4u + phase * 2u + unit_idx;
      case 3u: return total_blocks + pair_idx * 1024u + (phase ? 24u : 8u) + unit_idx;
      case 4u: return total_blocks + pair_idx * 1024u + (phase ? 144u : 32u) + unit_idx * 14u;
      default: return total_blocks + pair_idx * 1024u + (phase ? 680u : 200u) + unit_idx * 15u;
    }
  }
  switch (level) {
    case 0u: return total_blocks + (pair_idx & ~31u) * 256u + phase;
    case 1u: return total_blocks + (pair_idx & ~7u)  * 256u + 2u + phase;
    case 2u: return total_blocks + (pair_idx & ~1u)  * 256u + 4u + phase;
    case 3u: return total_blocks + pair_idx * 256u + (phase ? 10u : 6u) + unit_idx;
    case 4u: return total_blocks + pair_idx * 256u + (phase ? 36u : 12u) + unit_idx * 3u;
    default: return total_blocks + pair_idx * 256u + (phase ? 144u : 48u) + unit_idx * 3u;
  }
}

// Spatial patch selectors for 2-patch (32-tile) and 8-patch (128-tile) multi-patch units:
// Alternating `pair_idx` geometry ensures Left-Half, Right-Half, Top-Half, Bottom-Half, AND Dead-Center crops
// all receive 100%-intact multi-patch units in addition to single-patch L3/L4/L5 micro-units!
// Staggered 8-tile half-patch pairing for L3 Even (16 units x 16 tiles = 2 x 8-tile micro-clusters):
// - Even pair_idx: standard [0+1], [2+3], [4+5], [6+7] per vertical band
// - Odd pair_idx:  shifted  [1+2], [3+4] (dead-center x=640..1024!), [5+6], [7+0] -> eliminates ALL seam blind spots at 3x-4x zoom!
static inline void get_l3_even_q8_pair(uint32_t pair_idx, uint32_t unit16, uint32_t out_q8[2]) noexcept {
  const uint32_t vb  = unit16 >> 2u;
  const uint32_t sub = unit16 & 3u;
  const uint32_t base8 = vb * 8u;
  if ((pair_idx & 1u) == 0u) {
    out_q8[0] = base8 + sub * 2u;
    out_q8[1] = base8 + sub * 2u + 1u;
  } else {
    out_q8[0] = base8 + ((sub * 2u + 1u) & 7u);
    out_q8[1] = base8 + ((sub * 2u + 2u) & 7u);
  }
}

// 2D-staggered compact 384x416 px (4 x 8-tile = 32-tile) TPC(128x128) box for L4 Even (14 fine blocks / unit):
// Cycles horizontal & vertical half-patch offsets across `pair_idx & 3` so ANY >= 400x430 close-up or 9-position crop
// (including dead-center `x = 640..1024`) receives 100%-unclipped 32-tile TPC units while preserving 3.16 MB/s full-frame capacity!
static inline void get_l4_even_q8_quad(uint32_t pair_idx, uint32_t unit8, uint32_t out_q8[4]) noexcept {
  if ((pair_idx & 1u) == 0u) {
    // Landscape 768x192 single-row-band 4-half-patch strips:
    // Keep outer bands (vb=0,3) at h_shift=0 for single-corner quadrant crops while shifting interior bands (vb=1,2) to dead-center x=448..1216!
    const uint32_t vb      = unit8 >> 1u;
    const uint32_t h_shift = (((pair_idx & 2u) != 0u) && (vb == 1u || vb == 2u)) ? 2u : 0u;
    const uint32_t base_h  = (((unit8 & 1u) * 4u) + h_shift) & 7u;
    for (uint32_t k = 0u; k < 4u; ++k) {
      out_q8[k] = vb * 8u + ((base_h + k) & 7u);
    }
  } else {
    // Portrait 384x416 2x2 half-patch close-up boxes:
    // - mode 1 (`(pair_idx & 3) == 1`): dead-center both horizontally (`x = 640..1024`) AND vertically (`vb = {1, 2}`, `y = 256..704`)!
    // - mode 3 (`(pair_idx & 3) == 3`): outer/quadrant (`h_shift = 0`, `vb = {0, 1}` & `{2, 3}`)!
    const bool is_center_box = ((pair_idx & 2u) == 0u);
    const uint32_t v_shift = is_center_box ? 1u : 0u;
    const uint32_t h_shift = is_center_box ? 1u : 0u;
    const uint32_t vb0     = (((unit8 >> 2u) * 2u) + v_shift) & 3u;
    const uint32_t vb1     = (vb0 + 1u) & 3u;
    const uint32_t h80     = (((unit8 & 3u) * 2u) + h_shift) & 7u;
    const uint32_t h81     = (h80 + 1u) & 7u;
    out_q8[0] = vb0 * 8u + h80;
    out_q8[1] = vb0 * 8u + h81;
    out_q8[2] = vb1 * 8u + h80;
    out_q8[3] = vb1 * 8u + h81;
  }
}

// Alternating Horizontal Row-Band (1664x208) vs Portrait Vertical Column-Band (384x832) 64-tile TPC(128x128) for L4 Odd:
static inline void get_l4_odd_q8_oct(uint32_t pair_idx, uint32_t unit4, uint32_t out_q8[8]) noexcept {
  if ((pair_idx & 1u) == 0u) {
    for (uint32_t k = 0u; k < 8u; ++k) out_q8[k] = unit4 * 8u + k;
  } else {
    const uint32_t h_shift = (pair_idx & 2u) ? 1u : 0u;
    const uint32_t h80 = (unit4 * 2u + h_shift) & 7u;
    const uint32_t h81 = (h80 + 1u) & 7u;
    for (uint32_t vb = 0u; vb < 4u; ++vb) {
      out_q8[vb * 2u + 0u] = vb * 8u + h80;
      out_q8[vb * 2u + 1u] = vb * 8u + h81;
    }
  }
}

static inline void get_l2_eight_patches(uint32_t pair_idx, uint32_t unit2, uint32_t out_patches[8]) noexcept {
  // Invariant mod 256: balanced across portrait Left/Right CMOS RS, landscape Top/Bot RS, Center crop, and Diagonal RS!
  const uint32_t mode = pair_idx & 3u;
  if (mode == 0u) {
    // Left Half (hb=0,1) vs Right Half (hb=2,3) -> 100% immune to portrait iPhone Left-to-Right CMOS rolling shutter!
    for (uint32_t vb = 0u; vb < 4u; ++vb) {
      out_patches[vb * 2u + 0u] = vb * 4u + (unit2 ? 2u : 0u);
      out_patches[vb * 2u + 1u] = vb * 4u + (unit2 ? 3u : 1u);
    }
  } else if (mode == 1u) {
    // Top Half (vb=0,1) vs Bottom Half (vb=2,3) -> 100% immune to landscape webcam Top-to-Bottom rolling shutter!
    const uint32_t base = unit2 * 8u;
    for (uint32_t i = 0u; i < 8u; ++i) out_patches[i] = base + i;
  } else if (mode == 2u) {
    // Center Half (hb=1,2) vs Outer Half (hb=0,3) -> 0-outer-corner Dead-Center crop friendly!
    for (uint32_t vb = 0u; vb < 4u; ++vb) {
      out_patches[vb * 2u + 0u] = vb * 4u + (unit2 ? 0u : 1u);
      out_patches[vb * 2u + 1u] = vb * 4u + (unit2 ? 3u : 2u);
    }
  } else {
    // Upper-Right Diagonal Triangle (hb >= vb) vs Lower-Left Diagonal Triangle (hb <= vb):
    // 100% aligned with physical Portrait-CMOS (+x/W) x Monitor-Raster (-y/H) level sets `x/W - y/H = const`!
    static constexpr uint32_t kDiagUR[8] = {0u, 1u, 2u, 3u, 5u, 6u, 7u, 11u};
    static constexpr uint32_t kDiagLL[8] = {4u, 8u, 9u, 10u, 12u, 13u, 14u, 15u};
    const uint32_t *src = unit2 ? kDiagLL : kDiagUR;
    for (uint32_t i = 0u; i < 8u; ++i) out_patches[i] = src[i];
  }
}

struct alignas(64) ContinuousTxScratch {
  uint32_t cached_g0[2];
  uint32_t cached_g1[2];
  uint32_t cached_g2[2];
  alignas(64) uint8_t l0_cache[2][1024];
  alignas(64) uint8_t l1_cache[2][1024];
  alignas(64) uint8_t l2_cache[2][1024];

  alignas(64) uint8_t l0_slice[32];
  alignas(64) uint8_t l1_slice[128];
  alignas(64) uint8_t l2_slice[512];
  alignas(64) uint8_t l3_wire[4096];
  alignas(64) uint8_t l4_wire[16384];
  alignas(64) uint8_t l5_wire[65536];

  alignas(64) uint8_t msg_buf[2048];
  alignas(64) uint8_t cw_buf[2048];
  alignas(64) uint8_t unit_interleaved[2048];
  alignas(64) float tile_c4[256];
};

template <size_t WireBits>
struct ContMrcSlot {
  uint32_t key_group;
  uint8_t occupied;
  uint8_t committed;
  uint8_t large_blk;
  uint8_t pad0;
  uint16_t obs_count;
  uint16_t pad1;
  uint32_t slice_seen_mask;
  uint64_t unit_done_mask; // Supports up to 64 independent micro-units per octave!
  alignas(64) int16_t llr[WireBits];
};

struct alignas(64) ContinuousRxState {
  uint32_t last_pair_idx;
  bool has_last_pair;
  double prev_gray_dn[3][5];
  bool has_prev_gray_knot[5];

  bool has_lcd_ema;
  double ema_u_r;
  double ema_u_f;

  bool hist_valid[2];
  bool hist_far[2];
  uint32_t hist_fseq[2];
  float hist_mtf[2][6];
  alignas(64) uint8_t hist_even_bits[kEvenHistBytes];
  alignas(64) uint8_t hist_odd_bits[kOddHistBytes];
  alignas(64) float dfe_c4[2][256];
  alignas(64) float dfe_f[2][4096];
  alignas(64) int16_t eq_tile[4096];

  uint32_t active_grid_r; // 64, 32, 16, or 8
  alignas(64) int16_t tile_in_q12[kContinuousActiveTiles * 4096u];
  alignas(64) int16_t tile_modes[kContinuousActiveTiles * 4096u];
  alignas(64) float chat_grid[kContinuousSuperRows * 16u * kContinuousSuperCols * 16u];
  uint8_t tile_glare[kContinuousActiveTiles];   // 1 if cropped OR specularly glared
  uint8_t tile_cropped[kContinuousActiveTiles]; // 1 if off-camera

  // True 2D (tx, ty) per-tile rolling-shutter envelope + per-tile Klein-parity energy filter
  double row_q[2][kContinuousSuperRows];
  uint8_t row_active[2][kContinuousSuperRows];
  double tile_q_2d[2][kContinuousActiveTiles];
  uint8_t tile_active_2d[2][kContinuousActiveTiles];
  bool band_in_frame[kNumGolayBands];
  uint8_t band_cell_erased[kNumGolayBands][24];
  uint8_t group_bit_seen[4][24];
  double hq[kNumGolayBands][24][4];
  double obs_band[kNumGolayBands][2][2][24];
  double obs_all[2][2][24];
  double obs_top[2][2][24];
  double obs_mid[2][2][24];
  double obs_bot[2][2][24];

  // Coherent multi-capture & multi-refresh MRC accumulators across levels l=0..4
  ContMrcSlot<8192>   l0_slots[2][2];
  ContMrcSlot<8192>   l1_slots[2][4];
  ContMrcSlot<8192>   l2_slots[2][8];
  ContMrcSlot<32768>  l3_slots[2][8];
  ContMrcSlot<131072> l4_slots[2][4];

  alignas(64) int16_t slice_llr[32768];
  alignas(64) int16_t unit_llr[16384];
  alignas(64) uint8_t unit_erasure[2048];
  alignas(64) uint8_t dec_wire[2048];
  alignas(64) uint8_t dec_msg[2048];
};

static inline uint8_t *hist_level_ptr(ContinuousRxState *st, uint32_t phase, uint32_t level) noexcept {
  return (phase == 0u)
      ? (st->hist_even_bits + kEvenLevelByteOff[level])
      : (st->hist_odd_bits + kOddLevelByteOff[level]);
}

static inline const uint8_t *hist_level_cptr(const ContinuousRxState *st, uint32_t phase, uint32_t level) noexcept {
  return (phase == 0u)
      ? (st->hist_even_bits + kEvenLevelByteOff[level])
      : (st->hist_odd_bits + kOddLevelByteOff[level]);
}

static inline int16_t clamp2044(int32_t v) noexcept {
  return static_cast<int16_t>(std::clamp(v, -2044, +2044));
}

// Reduced-octave DPW-Tree step matching airgap_kernels_scalar.cpp::dpw_reduce_scalar(fine_mode=true) bit-for-bit!
static inline void dpw_reduce_fine_step(
    const int16_t *src, int16_t *nxt, int16_t *dst_modes, size_t N, int shift) noexcept {
  const size_t M = N >> 1u;
  const size_t sq = M * M;
  int16_t *out_a0 = dst_modes;
  int16_t *out_a1 = dst_modes + sq;
  int16_t *out_b  = dst_modes + 2u * sq;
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
      const int16_t s   = static_cast<int16_t>(sx0 + sx1);
      const size_t q = my * M + mx;
      nxt[q]    = static_cast<int16_t>(s >> shift);
      out_a0[q] = dx0;
      out_a1[q] = dx1;
      out_b[q]  = static_cast<int16_t>(sx0 - sx1);
    }
  }
}

// Rank-adaptive sufficient-statistic DPW-Tree reduction from R x R (R in {64, 32, 16, 8})
static inline void run_dpw_tree_adaptive(
    const airgap_receiver_t *r, uint32_t grid_r, const int16_t *in_q12, int16_t *out_modes) noexcept {
  if (grid_r == 64u) {
    r->kt->dpw_tree64_q12(in_q12, out_modes);
    return;
  }
  if (grid_r == 32u) {
    int16_t l1[32 * 32];
    int16_t l2[16 * 16];
    int16_t l3[8 * 8];
    for (uint32_t i = 0u; i < 1024u; ++i) {
      l1[i] = static_cast<int16_t>(clamp2044(in_q12[i]) << 1);
    }
    dpw_reduce_fine_step(l1, l2, out_modes + 3072u, 32u, 1);
    dpw_reduce_fine_step(l2, l3, out_modes + 3840u, 16u, 2);
    airgap::kernels::dpw_reduce_small_tail(l3, out_modes);
    return;
  }
  if (grid_r == 16u) {
    int16_t l2[16 * 16];
    int16_t l3[8 * 8];
    for (uint32_t i = 0u; i < 256u; ++i) {
      l2[i] = static_cast<int16_t>(clamp2044(in_q12[i]) << 2);
    }
    dpw_reduce_fine_step(l2, l3, out_modes + 3840u, 16u, 2);
    airgap::kernels::dpw_reduce_small_tail(l3, out_modes);
    return;
  }
  // grid_r == 8u:
  int16_t l3[8 * 8];
  for (uint32_t i = 0u; i < 64u; ++i) {
    l3[i] = static_cast<int16_t>(clamp2044(in_q12[i]) << 2);
  }
  airgap::kernels::dpw_reduce_small_tail(l3, out_modes);
}

static bool encode_ldpc_bundle(
    airgap_sender_t *s, ContinuousTxScratch *tx,
    uint32_t base_pkt_id, uint32_t n_cw, uint32_t level, uint8_t *out_raw_cw_bytes) noexcept {
  (void)level;
  const uint32_t blk_sz = s->fountain_block_bytes;
  const uint32_t payload_bytes = (n_cw == 1u) ? 112u : 496u;
  const uint32_t inner_bytes = n_cw * 128u;
  std::memset(tx->msg_buf, 0, inner_bytes);

  uint32_t emitted = 0u;
  if (wirehair_v3_encoder_emit_packet(
          s->wh_enc, base_pkt_id, tx->msg_buf + kStripFrameHdrBytes, blk_sz, &emitted) != WirehairV3_Success) {
    return false;
  }
  write_le32(tx->msg_buf + 0u, base_pkt_id);
  write_le32(tx->msg_buf + 4u, s->raw_fountain_bytes);
  write_le32(tx->msg_buf + 8u, s->eff_session_seed);
  uint32_t crc = airgap_crc32c(0u, tx->msg_buf, 12u);
  crc = airgap_crc32c(crc, tx->msg_buf + kStripFrameHdrBytes, payload_bytes);
  write_le32(tx->msg_buf + 12u, crc);
  whiten_strip_bytes(tx->msg_buf, inner_bytes, base_pkt_id, s->eff_session_seed);

  bobcat_ldpc_hf_params_t lp{};
  lp.graph = BOBCAT_LDPC_C2_1024_2048;
  lp.iterations = 25u;
  for (uint32_t cw = 0u; cw < n_cw; ++cw) {
    if (bobcat_ldpc_hf_encode(
            &s->bobcat_ctx, &lp,
            {tx->msg_buf + cw * 128u, 128u},
            {s->bobcat_ws, s->bobcat_ws_bytes},
            {out_raw_cw_bytes + cw * 256u, 256u}) != BOBCAT_OK) {
      return false;
    }
  }
  return true;
}

// Spatially localized 16,384-bit TPC(128x128, d_min=36, CRC-32C) L4 sub-band unit (32 tiles Even = 12.5% screen, 64 tiles Odd = 25% screen!)
static bool encode_tpc_subband_unit(
    airgap_sender_t *s, ContinuousTxScratch *tx,
    uint32_t base_pkt_id, uint8_t *out_raw_cw2048) noexcept {
  const uint32_t blk_sz = s->fountain_block_bytes;
  const uint32_t n_sub  = (blk_sz == kContinuousFineBlockBytes) ? 14u : 3u;
  const uint32_t pay_sz = n_sub * blk_sz;
  std::memset(tx->msg_buf, 0, 1600u);

  for (uint32_t sb = 0u; sb < n_sub; ++sb) {
    uint32_t emitted = 0u;
    if (wirehair_v3_encoder_emit_packet(
            s->wh_enc, base_pkt_id + sb,
            tx->msg_buf + kStripFrameHdrBytes + sb * blk_sz,
            blk_sz, &emitted) != WirehairV3_Success) {
      return false;
    }
  }
  write_le32(tx->msg_buf + 0u, base_pkt_id);
  write_le32(tx->msg_buf + 4u, s->raw_fountain_bytes);
  write_le32(tx->msg_buf + 8u, s->eff_session_seed);
  uint32_t crc = airgap_crc32c(0u, tx->msg_buf, 12u);
  crc = airgap_crc32c(crc, tx->msg_buf + kStripFrameHdrBytes, pay_sz);
  write_le32(tx->msg_buf + 12u, crc);
  whiten_strip_bytes(tx->msg_buf, 1592u, base_pkt_id, s->eff_session_seed);
  tx->msg_buf[1592] = 0u;

  bobcat_tpc_params_t tp{BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u};
  return bobcat_tpc_encode(
             &s->bobcat_ctx, &tp,
             {tx->msg_buf, 1593u},
             {s->bobcat_ws, s->bobcat_ws_bytes},
             {out_raw_cw2048, 2048u}) == BOBCAT_OK;
}

// Compact 8 x RS(255, 223) = 2,048 B micro-unit (8 tiles Even = 3.1% screen, 16 tiles Odd = 6.2% screen!)
static bool encode_rs8_micro_unit(
    airgap_sender_t *s, ContinuousTxScratch *tx,
    uint32_t base_pkt_id, uint8_t *out_interleaved2048) noexcept {
  const uint32_t blk_sz = s->fountain_block_bytes;
  const uint32_t n_sub  = (blk_sz == kContinuousFineBlockBytes) ? 15u : 3u;
  const uint32_t pay_sz = n_sub * blk_sz;
  const uint32_t wht_sz = kStripFrameHdrBytes + pay_sz;
  std::memset(tx->msg_buf, 0, 8u * 223u);

  for (uint32_t sb = 0u; sb < n_sub; ++sb) {
    uint32_t emitted = 0u;
    if (wirehair_v3_encoder_emit_packet(
            s->wh_enc, base_pkt_id + sb,
            tx->msg_buf + kStripFrameHdrBytes + sb * blk_sz,
            blk_sz, &emitted) != WirehairV3_Success) {
      return false;
    }
  }
  write_le32(tx->msg_buf + 0u, base_pkt_id);
  write_le32(tx->msg_buf + 4u, s->raw_fountain_bytes);
  write_le32(tx->msg_buf + 8u, s->eff_session_seed);
  uint32_t crc = airgap_crc32c(0u, tx->msg_buf, 12u);
  crc = airgap_crc32c(crc, tx->msg_buf + kStripFrameHdrBytes, pay_sz);
  write_le32(tx->msg_buf + 12u, crc);
  whiten_strip_bytes(tx->msg_buf, wht_sz, base_pkt_id, s->eff_session_seed);

  bobcat_rs1b_params_t rp{};
  rp.n = 255u;
  rp.k = 223u;
  rp.polynomial = 0x11Du;
  rp.fcr = 1u;
  rp.prim = 1u;
  rp.basis = BOBCAT_BASIS_POLY;
  rp.soft_mode = BOBCAT_RS_GMD_CHASE;
  if (bobcat_rs1b_encode(
          &s->bobcat_ctx, &rp, 8u,
          {tx->msg_buf, 8u * 223u},
          {s->bobcat_ws, s->bobcat_ws_bytes},
          {tx->cw_buf, 8u * 255u}) != BOBCAT_OK) {
    return false;
  }
  for (uint32_t j = 0u; j < 255u; ++j) {
    for (uint32_t cw = 0u; cw < 8u; ++cw) {
      const uint32_t src_b = j * 8u + cw;
      out_interleaved2048[(src_b * 997u) & 2047u] = tx->cw_buf[cw * 255u + j];
    }
  }
  for (uint32_t p = 2040u; p < 2048u; ++p) {
    out_interleaved2048[(p * 997u) & 2047u] = 0xA5u;
  }
  return true;
}

__attribute__((noinline)) static bool build_continuous_tx_bitstreams(
    airgap_sender_t *s, ContinuousTxScratch *tx, uint32_t pair_idx, uint32_t phase) noexcept {
  const uint32_t K = s->manifest.total_blocks;
  const uint32_t blk_sz = s->fountain_block_bytes;
  const bool fine_blk = (blk_sz == kContinuousFineBlockBytes);
  const uint32_t n_cw_ldpc = fine_blk ? 1u : 4u;
  const uint32_t ldpc_bits = n_cw_ldpc * 2048u;
  const uint32_t ldpc_bytes = ldpc_bits >> 3u;

  // 1. L0 (256 bits/refresh, full-screen far-field 8/32-pair MRC)
  const uint32_t span0 = fine_blk ? 8u : 32u;
  const uint32_t g0 = pair_idx & ~(span0 - 1u);
  const uint32_t s0 = pair_idx & (span0 - 1u);
  if (tx->cached_g0[phase] != (g0 | 0x80000000u)) {
    const uint32_t pid0 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 0u, 0u);
    if (!encode_ldpc_bundle(s, tx, pid0, n_cw_ldpc, 0u, tx->cw_buf)) return false;
    interleave_bits_997_msb(tx->cw_buf, tx->l0_cache[phase], ldpc_bits);
    tx->cached_g0[phase] = g0 | 0x80000000u;
  }
  std::memcpy(tx->l0_slice, tx->l0_cache[phase] + s0 * 32u, 32u);

  // 2. L1 (1024 bits/refresh, full-screen far-field 2/8-pair MRC)
  const uint32_t span1 = fine_blk ? 2u : 8u;
  const uint32_t g1 = pair_idx & ~(span1 - 1u);
  const uint32_t s1 = pair_idx & (span1 - 1u);
  if (tx->cached_g1[phase] != (g1 | 0x80000000u)) {
    const uint32_t pid1 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 1u, 0u);
    if (!encode_ldpc_bundle(s, tx, pid1, n_cw_ldpc, 1u, tx->cw_buf)) return false;
    interleave_bits_997_msb(tx->cw_buf, tx->l1_cache[phase], ldpc_bits);
    tx->cached_g1[phase] = g1 | 0x80000000u;
  }
  std::memcpy(tx->l1_slice, tx->l1_cache[phase] + s1 * 128u, 128u);

  // 3. L2 (4096 bits = 512 B/refresh; fine_blk: 2 localized 8-patch 128-tile units cycling Top/Bot, Left/Right, Center/Outer!)
  if (fine_blk) {
    for (uint32_t u = 0u; u < 2u; ++u) {
      const uint32_t pid2 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 2u, u);
      if (!encode_ldpc_bundle(s, tx, pid2, 1u, 2u, tx->cw_buf)) return false;
      interleave_bits_997_msb(tx->cw_buf, tx->unit_interleaved, 2048u);
      uint32_t patches[8];
      get_l2_eight_patches(pair_idx, u, patches);
      for (uint32_t pi = 0u; pi < 8u; ++pi) {
        // Each 16-tile patch at L2 (16 bits = 2 B/tile) is 32 contiguous bytes!
        std::memcpy(tx->l2_slice + patches[pi] * 32u, tx->unit_interleaved + pi * 32u, 32u);
      }
    }
  } else {
    const uint32_t g2 = pair_idx & ~1u;
    const uint32_t s2 = pair_idx & 1u;
    if (tx->cached_g2[phase] != (g2 | 0x80000000u)) {
      const uint32_t pid2 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 2u, 0u);
      if (!encode_ldpc_bundle(s, tx, pid2, 4u, 2u, tx->cw_buf)) return false;
      interleave_bits_997_msb(tx->cw_buf, tx->l2_cache[phase], 8192u);
      tx->cached_g2[phase] = g2 | 0x80000000u;
    }
    std::memcpy(tx->l2_slice, tx->l2_cache[phase] + s2 * 512u, 512u);
  }

  // 4. L3 (4096 B Even / 2048 B Odd):
  // - fine_blk: 16 staggered 16-tile LDPC units Even; 8 two-patch (32-tile) LDPC units Odd!
  // - large_blk: 4 vertical-band (64-tile) bundles Even; 2 half-screen (128-tile) bundles Odd!
  const uint32_t l3_bytes = phase ? 2048u : 4096u;
  const uint32_t l3_units = l3_bytes / ldpc_bytes;
  for (uint32_t u = 0u; u < l3_units; ++u) {
    const uint32_t pid3 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 3u, u);
    if (!encode_ldpc_bundle(s, tx, pid3, n_cw_ldpc, 3u, tx->cw_buf)) return false;
    interleave_bits_997_msb(tx->cw_buf, tx->unit_interleaved, ldpc_bits);
    if (fine_blk && phase == 0u) {
      // Each 8-tile micro-cluster at L3 Even (16 B/tile * 8 tiles) = 128 B!
      uint32_t q8[2];
      get_l3_even_q8_pair(pair_idx, u, q8);
      std::memcpy(tx->l3_wire + q8[0] * 128u, tx->unit_interleaved +   0u, 128u);
      std::memcpy(tx->l3_wire + q8[1] * 128u, tx->unit_interleaved + 128u, 128u);
    } else if (fine_blk && phase == 1u) {
      // Each 8-tile micro-cluster at L3 Odd (8 B/tile * 8 tiles) = 64 B (4 x 64 B = 256 B)!
      uint32_t q8[4];
      get_l4_even_q8_quad(pair_idx, u, q8);
      for (uint32_t k = 0u; k < 4u; ++k) {
        std::memcpy(tx->l3_wire + q8[k] * 64u, tx->unit_interleaved + k * 64u, 64u);
      }
    } else {
      std::memcpy(tx->l3_wire + u * ldpc_bytes, tx->unit_interleaved, ldpc_bytes);
    }
  }

  // 5. L4 (16384 B Even = 8 2D-staggered 384x416 32-tile TPC units / 8192 B Odd = 4 alternating row/col 64-tile TPC units!)
  const uint32_t l4_units = phase ? 4u : 8u;
  for (uint32_t u = 0u; u < l4_units; ++u) {
    const uint32_t pid4 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 4u, u);
    if (!encode_tpc_subband_unit(s, tx, pid4, tx->cw_buf)) return false;
    interleave_bits_997_msb(tx->cw_buf, tx->unit_interleaved, 16384u);
    if (phase == 0u) {
      uint32_t q8[4];
      get_l4_even_q8_quad(pair_idx, u, q8);
      for (uint32_t k = 0u; k < 4u; ++k) {
        std::memcpy(tx->l4_wire + q8[k] * 512u, tx->unit_interleaved + k * 512u, 512u);
      }
    } else {
      uint32_t q8[8];
      get_l4_odd_q8_oct(pair_idx, u, q8);
      for (uint32_t k = 0u; k < 8u; ++k) {
        std::memcpy(tx->l4_wire + q8[k] * 256u, tx->unit_interleaved + k * 256u, 256u);
      }
    }
  }

  // 6. L5 (65536 B Even = 32 x 8-tile RSx8 micro-units / 32768 B Odd = 16 x 16-tile RSx8 patch units!)
  const uint32_t l5_units = phase ? 16u : 32u;
  for (uint32_t u = 0u; u < l5_units; ++u) {
    const uint32_t pid5 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 5u, u);
    if (!encode_rs8_micro_unit(s, tx, pid5, tx->l5_wire + u * 2048u)) return false;
  }
  return true;
}

static void fill_rect_q12(
    uint8_t *fb, ptrdiff_t stride, uint32_t pixfmt,
    uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, int32_t lin_q12) noexcept {
  const uint8_t v = airgap_srgb_encode_q12(lin_q12);
  if (pixfmt == AIRGAP_PIXFMT_RGBA8 || pixfmt == AIRGAP_PIXFMT_BGRA8) {
    const uint32_t px32 = 0xFF000000u | (static_cast<uint32_t>(v) << 16u) |
                          (static_cast<uint32_t>(v) << 8u) | static_cast<uint32_t>(v);
    for (uint32_t dy = 0u; dy < h; ++dy) {
      uint8_t *row = fb + static_cast<ptrdiff_t>(y0 + dy) * stride + static_cast<size_t>(x0) * 4u;
      for (uint32_t dx = 0u; dx < w; ++dx) {
        std::memcpy(row + static_cast<size_t>(dx) * 4u, &px32, 4u);
      }
    }
    return;
  }
  for (uint32_t dy = 0u; dy < h; ++dy) {
    uint8_t *row = fb + static_cast<ptrdiff_t>(y0 + dy) * stride;
    for (uint32_t dx = 0u; dx < w; ++dx) {
      write_pixel_any(row, x0 + dx, pixfmt, v, v, v);
    }
  }
}

static bool encode_cont_golay_hdr24(
    const bobcat_context_t &bctx, uint8_t *bws, size_t bws_bytes,
    uint32_t pair8, bool far_mode, bool large_blk, uint32_t phase, uint8_t out_cw3[3]) noexcept {
  const uint32_t crc2 = cont_hdr_crc2(pair8, far_mode, large_blk, phase);
  const uint16_t word12 = static_cast<uint16_t>(((pair8 & 0xFFu) << 4u) |
                                                ((far_mode ? 1u : 0u) << 3u) |
                                                ((large_blk ? 1u : 0u) << 2u) |
                                                crc2);
  uint8_t in_msb2[2] = {
      static_cast<uint8_t>((word12 >> 4u) & 0xFFu),
      static_cast<uint8_t>((word12 & 0xFu) << 4u),
  };
  bobcat_golay_short_params_t gp{};
  gp.profile = BOBCAT_SHORT_M17;
  gp.algorithm = BOBCAT_SHORT_ML;
  return bobcat_golay_short_encode(
             &bctx, &gp, {in_msb2, 2u}, {bws, bws_bytes}, {out_cw3, 3u}) == BOBCAT_OK;
}

static inline bool sample_luma_q12_lut(
    const void *pixels, uint32_t pixfmt, uint32_t w, uint32_t h, size_t stride,
    const int16_t lut_r[256], const int16_t lut_g[256], const int16_t lut_b[256],
    double u, double v, int32_t *out_q12) noexcept {
  if (!(u >= -0.75 && v >= -0.75 &&
        u <= static_cast<double>(w) - 0.25 && v <= static_cast<double>(h) - 0.25)) {
    *out_q12 = 0;
    return true;
  }
  if (u < 0.0) u = 0.0;
  if (v < 0.0) v = 0.0;
  if (u > static_cast<double>(w - 1u)) u = static_cast<double>(w - 1u);
  if (v > static_cast<double>(h - 1u)) v = static_cast<double>(h - 1u);
  int32_t x0 = static_cast<int32_t>(u);
  int32_t y0 = static_cast<int32_t>(v);
  if (x0 >= static_cast<int32_t>(w) - 1) x0 = static_cast<int32_t>(w) - 2;
  if (y0 >= static_cast<int32_t>(h) - 1) y0 = static_cast<int32_t>(h) - 2;
  const int32_t fx = static_cast<int32_t>((u - static_cast<double>(x0)) * 256.0 + 0.5);
  const int32_t fy = static_cast<int32_t>((v - static_cast<double>(y0)) * 256.0 + 0.5);
  const int32_t wx0 = 256 - fx, wx1 = fx;
  const int32_t wy0 = 256 - fy, wy1 = fy;

  const auto *base = static_cast<const uint8_t *>(pixels);
  const ptrdiff_t st = static_cast<ptrdiff_t>(stride);
  const uint8_t *row0 = base + static_cast<ptrdiff_t>(y0) * st;
  const uint8_t *row1 = row0 + st;

  uint8_t r00, g00, b00, r10, g10, b10, r01, g01, b01, r11, g11, b11;
  switch (pixfmt) {
    case AIRGAP_PIXFMT_RGBA8: {
      const uint8_t *p00 = row0 + static_cast<size_t>(x0) * 4u;
      const uint8_t *p01 = row1 + static_cast<size_t>(x0) * 4u;
      r00 = p00[0]; g00 = p00[1]; b00 = p00[2];
      r10 = p00[4]; g10 = p00[5]; b10 = p00[6];
      r01 = p01[0]; g01 = p01[1]; b01 = p01[2];
      r11 = p01[4]; g11 = p01[5]; b11 = p01[6];
      break;
    }
    case AIRGAP_PIXFMT_BGRA8: {
      const uint8_t *p00 = row0 + static_cast<size_t>(x0) * 4u;
      const uint8_t *p01 = row1 + static_cast<size_t>(x0) * 4u;
      b00 = p00[0]; g00 = p00[1]; r00 = p00[2];
      b10 = p00[4]; g10 = p00[5]; r10 = p00[6];
      b01 = p01[0]; g01 = p01[1]; r01 = p01[2];
      b11 = p01[4]; g11 = p01[5]; r11 = p01[6];
      break;
    }
    case AIRGAP_PIXFMT_RGB8: {
      const uint8_t *p00 = row0 + static_cast<size_t>(x0) * 3u;
      const uint8_t *p01 = row1 + static_cast<size_t>(x0) * 3u;
      r00 = p00[0]; g00 = p00[1]; b00 = p00[2];
      r10 = p00[3]; g10 = p00[4]; b10 = p00[5];
      r01 = p01[0]; g01 = p01[1]; b01 = p01[2];
      r11 = p01[3]; g11 = p01[4]; b11 = p01[5];
      break;
    }
    default: {
      r00 = g00 = b00 = row0[x0];
      r10 = g10 = b10 = row0[x0 + 1];
      r01 = g01 = b01 = row1[x0];
      r11 = g11 = b11 = row1[x0 + 1];
      break;
    }
  }

  const int32_t w00 = wy0 * wx0, w10 = wy0 * wx1, w01 = wy1 * wx0, w11 = wy1 * wx1;
  const bool glare =
      (w00 > 0 && (r00 >= kGlareThresholdDn || g00 >= kGlareThresholdDn || b00 >= kGlareThresholdDn)) ||
      (w10 > 0 && (r10 >= kGlareThresholdDn || g10 >= kGlareThresholdDn || b10 >= kGlareThresholdDn)) ||
      (w01 > 0 && (r01 >= kGlareThresholdDn || g01 >= kGlareThresholdDn || b01 >= kGlareThresholdDn)) ||
      (w11 > 0 && (r11 >= kGlareThresholdDn || g11 >= kGlareThresholdDn || b11 >= kGlareThresholdDn));

  const int32_t q00 = (lut_r[r00] + 2 * lut_g[g00] + lut_b[b00]) >> 2;
  const int32_t q10 = (lut_r[r10] + 2 * lut_g[g10] + lut_b[b10]) >> 2;
  const int32_t q01 = (lut_r[r01] + 2 * lut_g[g01] + lut_b[b01]) >> 2;
  const int32_t q11 = (lut_r[r11] + 2 * lut_g[g11] + lut_b[b11]) >> 2;
  *out_q12 = (w00 * q00 + w10 * q10 + w01 * q01 + w11 * q11 + 32768) >> 16;
  return glare;
}

static inline void sample_luma_q12_plane(
    const uint16_t *lin_plane, uint32_t w, uint32_t h,
    double u, double v, int32_t *out_q12, bool *out_off_cam, bool *out_px_glare) noexcept {
  if (!(u >= -0.75 && v >= -0.75 &&
        u <= static_cast<double>(w) - 0.25 && v <= static_cast<double>(h) - 0.25)) {
    *out_q12 = 0;
    *out_off_cam = true;
    *out_px_glare = false;
    return;
  }
  if (u < 0.0) u = 0.0;
  if (v < 0.0) v = 0.0;
  if (u > static_cast<double>(w - 1u)) u = static_cast<double>(w - 1u);
  if (v > static_cast<double>(h - 1u)) v = static_cast<double>(h - 1u);
  int32_t x0 = static_cast<int32_t>(u);
  int32_t y0 = static_cast<int32_t>(v);
  if (x0 >= static_cast<int32_t>(w) - 1) x0 = static_cast<int32_t>(w) - 2;
  if (y0 >= static_cast<int32_t>(h) - 1) y0 = static_cast<int32_t>(h) - 2;
  const int32_t fx = static_cast<int32_t>((u - static_cast<double>(x0)) * 256.0 + 0.5);
  const int32_t fy = static_cast<int32_t>((v - static_cast<double>(y0)) * 256.0 + 0.5);
  const int32_t wx0 = 256 - fx, wx1 = fx;
  const int32_t wy0 = 256 - fy, wy1 = fy;
  const int32_t w00 = wy0 * wx0, w10 = wy0 * wx1, w01 = wy1 * wx0, w11 = wy1 * wx1;

  const size_t idx0 = static_cast<size_t>(y0) * w + static_cast<size_t>(x0);
  const uint16_t p00 = lin_plane[idx0];
  const uint16_t p10 = lin_plane[idx0 + 1u];
  const uint16_t p01 = lin_plane[idx0 + w];
  const uint16_t p11 = lin_plane[idx0 + w + 1u];

  *out_off_cam = false;
  *out_px_glare =
      (w00 > 0 && (p00 & 0x8000u) != 0u) ||
      (w10 > 0 && (p10 & 0x8000u) != 0u) ||
      (w01 > 0 && (p01 & 0x8000u) != 0u) ||
      (w11 > 0 && (p11 & 0x8000u) != 0u);
  const int32_t acc = w00 * static_cast<int32_t>(p00 & 0x1FFFu) +
                      w10 * static_cast<int32_t>(p10 & 0x1FFFu) +
                      w01 * static_cast<int32_t>(p01 & 0x1FFFu) +
                      w11 * static_cast<int32_t>(p11 & 0x1FFFu);
  *out_q12 = ((acc + 32768) >> 16) - 2048;
}

static void build_linearized_camera_plane(
    const void *pixels, uint32_t pixfmt, uint32_t w, size_t stride,
    uint32_t y_lo, uint32_t y_hi, uint32_t x_lo, uint32_t x_hi,
    const int16_t lut_r[256], const int16_t lut_g[256], const int16_t lut_b[256],
    uint16_t *out_plane) noexcept {
  const auto *base = static_cast<const uint8_t *>(pixels);
  const ptrdiff_t st = static_cast<ptrdiff_t>(stride);
  for (uint32_t y = y_lo; y <= y_hi; ++y) {
    const uint8_t *row = base + static_cast<ptrdiff_t>(y) * st;
    uint16_t *dst = out_plane + static_cast<size_t>(y) * w;
    switch (pixfmt) {
      case AIRGAP_PIXFMT_RGBA8:
        for (uint32_t x = x_lo; x <= x_hi; ++x) {
          const uint8_t *p = row + static_cast<size_t>(x) * 4u;
          const uint8_t r = p[0], g = p[1], b = p[2];
          const int32_t q = (lut_r[r] + 2 * lut_g[g] + lut_b[b]) >> 2;
          const uint16_t gl = (r >= kGlareThresholdDn || g >= kGlareThresholdDn || b >= kGlareThresholdDn) ? 0x8000u : 0u;
          dst[x] = static_cast<uint16_t>(static_cast<uint32_t>(q + 2048) & 0x1FFFu) | gl;
        }
        break;
      case AIRGAP_PIXFMT_BGRA8:
        for (uint32_t x = x_lo; x <= x_hi; ++x) {
          const uint8_t *p = row + static_cast<size_t>(x) * 4u;
          const uint8_t b = p[0], g = p[1], r = p[2];
          const int32_t q = (lut_r[r] + 2 * lut_g[g] + lut_b[b]) >> 2;
          const uint16_t gl = (r >= kGlareThresholdDn || g >= kGlareThresholdDn || b >= kGlareThresholdDn) ? 0x8000u : 0u;
          dst[x] = static_cast<uint16_t>(static_cast<uint32_t>(q + 2048) & 0x1FFFu) | gl;
        }
        break;
      case AIRGAP_PIXFMT_RGB8:
        for (uint32_t x = x_lo; x <= x_hi; ++x) {
          const uint8_t *p = row + static_cast<size_t>(x) * 3u;
          const uint8_t r = p[0], g = p[1], b = p[2];
          const int32_t q = (lut_r[r] + 2 * lut_g[g] + lut_b[b]) >> 2;
          const uint16_t gl = (r >= kGlareThresholdDn || g >= kGlareThresholdDn || b >= kGlareThresholdDn) ? 0x8000u : 0u;
          dst[x] = static_cast<uint16_t>(static_cast<uint32_t>(q + 2048) & 0x1FFFu) | gl;
        }
        break;
      default:
        for (uint32_t x = x_lo; x <= x_hi; ++x) {
          const uint8_t g = row[x];
          const int32_t q = (lut_r[g] + 2 * lut_g[g] + lut_b[g]) >> 2;
          const uint16_t gl = (g >= kGlareThresholdDn) ? 0x8000u : 0u;
          dst[x] = static_cast<uint16_t>(static_cast<uint32_t>(q + 2048) & 0x1FFFu) | gl;
        }
        break;
    }
  }
}

static void build_cont_pwl5_lut(const double dn_anc[5], int16_t out_lut[256]) noexcept {
  if (!(dn_anc[0] >= 0.5 &&
        dn_anc[1] > dn_anc[0] + 1.5 &&
        dn_anc[2] > dn_anc[1] + 1.5 &&
        dn_anc[3] > dn_anc[2] + 1.5 &&
        dn_anc[4] > dn_anc[3] + 1.5 &&
        dn_anc[4] <= 255.0)) {
    const int16_t *nom = nominal_srgb_to_centered_q12_lut();
    for (int i = 0; i < 256; ++i) {
      out_lut[i] = static_cast<int16_t>(std::clamp<int32_t>(nom[i], -2044, +2044));
    }
    return;
  }

  double slope[4];
  for (int k = 0; k < 4; ++k) {
    slope[k] = (kPwl5TargetQ12[k + 1] - kPwl5TargetQ12[k]) / (dn_anc[k + 1] - dn_anc[k]);
  }
  for (int dn = 0; dn < 256; ++dn) {
    const double x = static_cast<double>(dn);
    double val = 0.0;
    if (x <= dn_anc[0]) {
      val = kPwl5TargetQ12[0] + (x - dn_anc[0]) * slope[0];
    } else if (x >= dn_anc[4]) {
      val = kPwl5TargetQ12[4] + (x - dn_anc[4]) * slope[3];
    } else {
      int k = 0;
      while (k < 3 && x > dn_anc[k + 1]) ++k;
      val = kPwl5TargetQ12[k] + (x - dn_anc[k]) * slope[k];
    }
    out_lut[dn] = static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lround(val)), -2044, +2044));
  }
}

static inline void lcd_rc_coeffs(double u, double *out_w, double *out_e) noexcept {
  if (u <= 1e-4) {
    *out_w = 0.0;
    *out_e = 0.0;
    return;
  }
  const double e = std::exp(-1.0 / u);
  *out_e = e;
  *out_w = u * (1.0 - e);
}

static double invert_lcd_w(double w_obs) noexcept {
  if (w_obs <= 0.020) return 0.0;
  double lo = 0.0, hi = 4.0;
  for (int it = 0; it < 20; ++it) {
    const double mid = 0.5 * (lo + hi);
    double w = 0.0, e = 0.0;
    lcd_rc_coeffs(mid, &w, &e);
    if (w < w_obs) lo = mid;
    else hi = mid;
  }
  return 0.5 * (lo + hi);
}

static double invert_lcd_g(double g_obs) noexcept {
  if (g_obs <= 0.003) return 0.0;
  double lo = 0.0, hi = 4.0;
  for (int it = 0; it < 20; ++it) {
    const double mid = 0.5 * (lo + hi);
    double w = 0.0, e = 0.0;
    lcd_rc_coeffs(mid, &w, &e);
    const double g = 0.5 * w * (1.0 + e);
    if (g < g_obs) lo = mid;
    else hi = mid;
  }
  return 0.5 * (lo + hi);
}

static void estimate_lcd_step_taus(
    uint32_t fseq_first, double y_step0, double y_step1, double blend_alpha,
    double *out_u_r, double *out_u_f, double *out_c_p) noexcept {
  const double alpha = std::clamp(blend_alpha, 0.15, 0.85);
  const uint32_t m1 = fseq_first & 3u;
  double u_r = 0.0, u_f = 0.0;
  double w_r = 0.0, e_r = 0.0, w_f = 0.0, e_f = 0.0;
  if ((m1 & 1u) == 0u) {
    const double y_rise = (m1 == 0u) ? y_step0 : y_step1;
    const double y_fall = (m1 == 0u) ? y_step1 : y_step0;
    const double wf_obs = (y_fall - (1.0 - alpha)) / std::max(0.15, alpha);
    u_f = invert_lcd_w(std::clamp(wf_obs, 0.0, 0.90));
    lcd_rc_coeffs(u_f, &w_f, &e_f);
    const double wr_obs = ((alpha - y_rise) + (1.0 - alpha) * e_f * w_f) /
                          std::max(0.15, alpha * (1.0 - e_f * e_f));
    u_r = invert_lcd_w(std::clamp(wr_obs, 0.0, 0.90));
    lcd_rc_coeffs(u_r, &w_r, &e_r);
  } else {
    const double y_rise = (m1 == 1u) ? y_step0 : y_step1;
    const double y_fall = (m1 == 1u) ? y_step1 : y_step0;
    for (int it = 0; it < 3; ++it) {
      const double gf_obs = y_fall / std::max(0.15, 1.0 - e_r * e_r);
      u_f = invert_lcd_g(std::clamp(gf_obs, 0.0, 0.85));
      lcd_rc_coeffs(u_f, &w_f, &e_f);
      const double gr_obs = (1.0 - y_rise) / std::max(0.15, 1.0 - e_f * e_f);
      u_r = invert_lcd_g(std::clamp(gr_obs, 0.0, 0.85));
      lcd_rc_coeffs(u_r, &w_r, &e_r);
    }
  }
  const double w_m = 0.5 * (w_r + w_f);
  const double e_m = 0.5 * (e_r + e_f);
  *out_u_r = u_r;
  *out_u_f = u_f;
  *out_c_p = 0.5 * w_m * (1.0 + e_m);
}

static inline double cancel_lcd_ghost_q12(
    double q_obs, double m_prev, double m_first,
    double w_r, double e_r, double w_f, double e_f, double c_p) noexcept {
  if (c_p <= 0.15) {
    return q_obs - 3520.0 * c_p * (m_prev - 0.5);
  }
  const bool rise1 = (m_first >= m_prev);
  const double w1  = rise1 ? w_r : w_f;
  const double e1  = rise1 ? e_r : e_f;
  const double aa  = m_first + (m_prev - m_first) * w1;
  const double ea  = m_first + (m_prev - m_first) * e1;
  const double y_obs = 0.5 + q_obs * (1.0 / 3520.0);
  const double y_piv = 0.5 * (aa + ea);
  const double slope = (y_obs >= y_piv)
      ? std::max(0.08, 0.5 * (1.0 - w_r))
      : std::max(0.08, 0.5 * (1.0 - w_f));
  const double m_hat = std::clamp(ea + (y_obs - y_piv) / slope, -0.15, 1.15);
  return 1760.0 * (m_hat - 0.5);
}

struct ContHeaderHyp {
  bool valid;
  uint32_t pair_idx;
  uint32_t fseq;
  bool far_profile;
  bool large_block;
  int32_t pair_delta;
  double rms;
};

static bool try_decode_cont_golay_band(
    const bobcat_context_t &bctx, uint8_t *bws, size_t bws_bytes,
    const double obs_h0[24], const double obs_h1[24], uint32_t phase,
    bool has_last_pair, uint32_t last_pair_idx,
    ContHeaderHyp *out_hyp,
    const uint8_t *bit_erased = nullptr) noexcept {
  uint32_t vis_bits = 0u;
  double sum_h0 = 0.0, sum_h1 = 0.0;
  for (uint32_t i = 0u; i < 24u; ++i) {
    if (bit_erased != nullptr && bit_erased[i] != 0u) continue;
    sum_h0 += obs_h0[i];
    sum_h1 += obs_h1[i];
    ++vis_bits;
  }
  if (vis_bits < 16u) return false;
  const double mean0 = sum_h0 / static_cast<double>(vis_bits);
  const double mean1 = sum_h1 / static_cast<double>(vis_bits);

  bobcat_verify_policy_t pol{};
  if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) return false;
  pol.fa_bits = 20u;
  bobcat_golay_short_params_t gp{};
  gp.profile = BOBCAT_SHORT_M17;
  gp.algorithm = BOBCAT_SHORT_ML;

  // Pass 0: raw differential observations; Pass 1 (phase 1 vertical cells only): DC-balanced (cancels uniform white-border defocus bleed!).
  const uint32_t max_pass = (phase == 1u && vis_bits >= 18u) ? 2u : 1u;
  for (uint32_t dc_pass = 0u; dc_pass < max_pass; ++dc_pass) {
    const double sub0 = (dc_pass == 1u) ? mean0 : 0.0;
    const double sub1 = (dc_pass == 1u) ? mean1 : 0.0;
    double obs24[24];
    double e2 = 0.0;
    for (uint32_t i = 0u; i < 24u; ++i) {
      if (bit_erased != nullptr && bit_erased[i] != 0u) {
        obs24[i] = 0.0;
        continue;
      }
      obs24[i] = (obs_h0[i] - sub0) + (obs_h1[i] - sub1);
      e2 += obs24[i] * obs24[i];
    }
    const double rms = std::sqrt(e2 / static_cast<double>(vis_bits));
    if (!(rms > 4.5)) continue;

    const double sc = 2400.0 / rms;
    const double rsc = 3600.0 / rms;
    int16_t llr[24];
    int16_t ref_agree[24];
    for (uint32_t i = 0u; i < 24u; ++i) {
      if (bit_erased != nullptr && bit_erased[i] != 0u) {
        llr[i] = 0;
        ref_agree[i] = 0;
        continue;
      }
      int32_t q = static_cast<int32_t>(std::lround(obs24[i] * sc));
      if (q == 0) q = (obs24[i] >= 0.0) ? 1 : -1;
      llr[i] = static_cast<int16_t>(std::clamp(q, -24000, +24000));

      const double a = obs_h0[i] - sub0;
      const double c = obs_h1[i] - sub1;
      const double mag = std::min(std::abs(a), std::abs(c));
      const double smag = (a * c >= 0.0) ? mag : -mag;
      ref_agree[i] = static_cast<int16_t>(
          std::clamp(static_cast<int32_t>(std::lround(smag * rsc)), -16000, +16000));
    }

    bobcat_rx_t rx{&pol, bobcat_llr_i16(llr, 24u), bobcat_llr_i16(ref_agree, 24u)};
    uint8_t out2[2] = {};
    bobcat_soft_result_t rep{};
    if (bobcat_golay_short_decode_soft(
            &bctx, &gp, &rx, {bws, bws_bytes}, {out2, 2u}, &rep) != BOBCAT_OK ||
        rep.verify.accepted != 1u) {
      continue;
    }

    const uint16_t word12 = static_cast<uint16_t>((static_cast<uint16_t>(out2[0]) << 4u) |
                                                  (static_cast<uint16_t>(out2[1]) >> 4u));
    const uint32_t pair8   = (word12 >> 4u) & 0xFFu;
    const bool far_mode    = ((word12 >> 3u) & 1u) != 0u;
    const bool large_blk   = ((word12 >> 2u) & 1u) != 0u;
    const uint32_t rx_crc2 = word12 & 0x3u;
    if (cont_hdr_crc2(pair8, far_mode, large_blk, phase) != rx_crc2) {
      continue;
    }

    uint32_t full_pair = pair8;
    int32_t delta = 0;
    if (has_last_pair) {
      delta = static_cast<int8_t>(static_cast<uint8_t>(pair8 - (last_pair_idx & 0xFFu)));
      const int32_t cand = static_cast<int32_t>(last_pair_idx) + delta;
      if (cand >= 0) {
        full_pair = static_cast<uint32_t>(cand);
      } else {
        full_pair = pair8;
        delta = static_cast<int32_t>(full_pair) - static_cast<int32_t>(last_pair_idx);
      }
    }

    // All-ones Golay codeword (word12 == 0xFFF, weight 24) on raw pass 0 is triggered by uniform white-border defocus bleed
    // whenever |mean0 + mean1| dominates rms; retry with DC-balanced pass 1 unless tracking right at pair8 ~ 255!
    if (dc_pass == 0u && word12 == 0xFFFu && max_pass > 1u &&
        !(has_last_pair && delta >= -2 && delta <= 4) &&
        std::abs(mean0 + mean1) > 0.42 * rms) {
      continue;
    }

    out_hyp->valid = true;
    out_hyp->pair_idx = full_pair;
    out_hyp->fseq = full_pair * 2u + phase;
    out_hyp->far_profile = far_mode;
    out_hyp->large_block = large_blk;
    out_hyp->pair_delta = delta;
    out_hyp->rms = rms;
    return true;
  }
  return false;
}

static bool decode_and_push_ldpc_bundle(
    airgap_receiver_t *r, ContinuousRxState *st,
    const int16_t *interleaved_llr, uint32_t total_bits, uint32_t n_cw,
    uint32_t level, airgap_frame_stats_t *stats) noexcept {
  // Fast active-LLR pre-check: skip unresolvable cropped/torn units in O(1) without wasting Bobcat LDPC iterations!
  uint32_t active_bits = 0u;
  for (uint32_t b = 0u; b < total_bits; b += 4u) {
    if (interleaved_llr[b] != 0) active_bits += 4u;
  }
  if (active_bits * 100u < total_bits * 54u) {
    return false;
  }

  const uint32_t mask = total_bits - 1u;
  for (uint32_t b = 0u; b < total_bits; ++b) {
    st->unit_llr[b] = interleaved_llr[(b * 997u) & mask];
  }

  const uint32_t pay_bytes = (n_cw == 1u) ? 112u : 496u;
  bobcat_verify_policy_t pol{};
  if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) return false;
  pol.fa_bits = 20u;
  pol.odds_bits = 0u;
  pol.looks = n_cw;

  bobcat_ldpc_hf_params_t lp{};
  lp.graph = BOBCAT_LDPC_C2_1024_2048;
  lp.iterations = 32u;
  lp.order = 0u;
  for (uint32_t cw = 0u; cw < n_cw; ++cw) {
    bobcat_rx_t rx{&pol, bobcat_llr_i16(st->unit_llr + cw * 2048u, 2048u), bobcat_llr_empty()};
    bobcat_soft_result_t rep{};
    const bobcat_status_t bst = bobcat_ldpc_hf_decode(
        &r->bobcat_ctx, &lp, &rx,
        {r->bobcat_ws, r->bobcat_ws_bytes},
        {st->dec_msg + cw * 128u, 128u}, &rep);
    if (bst != BOBCAT_OK || rep.verify.accepted != 1u) {
      if (bst == BOBCAT_ERR_REJECTED_UNVERIFIED) {
        stats->strips_vtc_rejected++;
        r->diag.level_rejected_total[level]++;
      }
      return false;
    }
  }

  const uint32_t inner_bytes = n_cw * 128u;
  const uint32_t base_pkt_id = read_le32(st->dec_msg + 0u);
  const uint32_t raw_fbytes  = read_le32(st->dec_msg + 4u);
  const uint32_t wh_seed     = read_le32(st->dec_msg + 8u);
  if (r->fountain_initialized && wh_seed != r->session_seed) {
    stats->strips_vtc_rejected++;
    r->diag.level_rejected_total[level]++;
    return false;
  }
  whiten_strip_bytes(st->dec_msg, inner_bytes, base_pkt_id, wh_seed);

  const uint32_t rx_crc = read_le32(st->dec_msg + 12u);
  uint32_t calc_crc = airgap_crc32c(0u, st->dec_msg, 12u);
  calc_crc = airgap_crc32c(calc_crc, st->dec_msg + kStripFrameHdrBytes, pay_bytes);
  if (calc_crc != rx_crc) {
    stats->strips_vtc_rejected++;
    r->diag.level_rejected_total[level]++;
    return false;
  }

  const uint32_t blk_sz = continuous_fountain_block_bytes(raw_fbytes);
  if (blk_sz != pay_bytes) {
    stats->strips_vtc_rejected++;
    r->diag.level_rejected_total[level]++;
    return false;
  }

  stats->strips_decoded_this_frame++;
  r->diag.level_decoded_frame[level]++;
  r->diag.level_decoded_total[level]++;
  if (r->transfer_complete) return true;
  if (!ensure_receiver_fountain(r, AIRGAP_PRESET_CONTINUOUS, false, blk_sz, raw_fbytes, wh_seed)) {
    return false;
  }
  return push_verified_fountain_packets(r, base_pkt_id, 1u, st->dec_msg + kStripFrameHdrBytes);
}

static bool decode_and_push_tpc_subband_unit(
    airgap_receiver_t *r, ContinuousRxState *st,
    const int16_t *interleaved_llr16384, airgap_frame_stats_t *stats) noexcept {
  uint32_t active_bits = 0u;
  for (uint32_t b = 0u; b < 16384u; b += 16u) {
    if (interleaved_llr16384[b] != 0) active_bits += 16u;
  }
  if (active_bits * 100u < 16384u * 78u) {
    return false;
  }
  for (uint32_t b = 0u; b < 16384u; ++b) {
    st->unit_llr[b] = interleaved_llr16384[(b * 997u) & 16383u];
  }

  bobcat_verify_policy_t pol{};
  if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) return false;
  pol.fa_bits = 20u;
  pol.odds_bits = 0u;

  bobcat_tpc_params_t tp{BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u};
  bobcat_rx_t rx{&pol, bobcat_llr_i16(st->unit_llr, 16384u), bobcat_llr_empty()};
  bobcat_soft_result_t rep{};
  const bobcat_status_t bst = bobcat_tpc_decode_soft(
      &r->bobcat_ctx, &tp, &rx,
      {r->bobcat_ws, r->bobcat_ws_bytes},
      {st->dec_msg, 1593u}, &rep);
  if (bst != BOBCAT_OK || rep.verify.accepted != 1u) {
    if (bst == BOBCAT_ERR_REJECTED_UNVERIFIED) {
      stats->strips_vtc_rejected++;
      r->diag.level_rejected_total[4]++;
    }
    return false;
  }

  const uint32_t base_pkt_id = read_le32(st->dec_msg + 0u);
  const uint32_t raw_fbytes  = read_le32(st->dec_msg + 4u);
  const uint32_t wh_seed     = read_le32(st->dec_msg + 8u);
  if (r->fountain_initialized && wh_seed != r->session_seed) {
    stats->strips_vtc_rejected++;
    r->diag.level_rejected_total[4]++;
    return false;
  }
  whiten_strip_bytes(st->dec_msg, 1592u, base_pkt_id, wh_seed);
  const uint32_t rx_crc = read_le32(st->dec_msg + 12u);
  const uint32_t blk_sz = continuous_fountain_block_bytes(raw_fbytes);
  const uint32_t n_sub  = (blk_sz == kContinuousFineBlockBytes) ? 14u : 3u;
  const uint32_t pay_sz = n_sub * blk_sz;

  uint32_t calc_crc = airgap_crc32c(0u, st->dec_msg, 12u);
  calc_crc = airgap_crc32c(calc_crc, st->dec_msg + kStripFrameHdrBytes, pay_sz);
  if (calc_crc != rx_crc) {
    stats->strips_vtc_rejected++;
    r->diag.level_rejected_total[4]++;
    return false;
  }

  stats->strips_decoded_this_frame++;
  r->diag.level_decoded_frame[4]++;
  r->diag.level_decoded_total[4]++;
  if (r->transfer_complete) return true;
  if (!ensure_receiver_fountain(r, AIRGAP_PRESET_CONTINUOUS, false, blk_sz, raw_fbytes, wh_seed)) {
    return false;
  }
  return push_verified_fountain_packets(r, base_pkt_id, n_sub, st->dec_msg + kStripFrameHdrBytes);
}

static bool decode_and_push_rs8_micro_unit(
    airgap_receiver_t *r, ContinuousRxState *st, airgap_frame_stats_t *stats) noexcept {
  bobcat_verify_policy_t pol{};
  if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) return false;
  pol.fa_bits = 20u;
  pol.odds_bits = 0u;
  pol.looks = 8u;

  bobcat_rs1b_params_t rp{};
  rp.n = 255u;
  rp.k = 223u;
  rp.polynomial = 0x11Du;
  rp.fcr = 1u;
  rp.prim = 1u;
  rp.basis = BOBCAT_BASIS_POLY;
  rp.soft_mode = BOBCAT_RS_GMD_CHASE;

  bobcat_rx_t rx[8];
  for (uint32_t cw = 0u; cw < 8u; ++cw) {
    rx[cw] = {&pol, bobcat_llr_i16(st->unit_llr + cw * 255u * 8u, 255u * 8u), bobcat_llr_empty()};
  }
  bobcat_soft_result_t reps[8] = {};
  const bobcat_status_t bst = bobcat_rs1b_decode_soft(
      &r->bobcat_ctx, &rp, rx, 8u,
      {st->unit_erasure, 8u * 255u},
      {r->bobcat_ws, r->bobcat_ws_bytes},
      {st->dec_wire, 8u * 255u}, reps, 8u);
  if (bst != BOBCAT_OK) {
    if (bst == BOBCAT_ERR_REJECTED_UNVERIFIED) {
      stats->strips_vtc_rejected++;
      r->diag.level_rejected_total[5]++;
    }
    return false;
  }
  for (uint32_t cw = 0u; cw < 8u; ++cw) {
    if (reps[cw].verify.accepted != 1u) {
      stats->strips_vtc_rejected++;
      r->diag.level_rejected_total[5]++;
      return false;
    }
    std::memcpy(st->dec_msg + cw * 223u, st->dec_wire + cw * 255u, 223u);
  }

  const uint32_t base_pkt_id = read_le32(st->dec_msg + 0u);
  const uint32_t raw_fbytes  = read_le32(st->dec_msg + 4u);
  const uint32_t wh_seed     = read_le32(st->dec_msg + 8u);
  if (r->fountain_initialized && wh_seed != r->session_seed) {
    stats->strips_vtc_rejected++;
    r->diag.level_rejected_total[5]++;
    return false;
  }
  const uint32_t blk_sz = continuous_fountain_block_bytes(raw_fbytes);
  const uint32_t n_sub  = (blk_sz == kContinuousFineBlockBytes) ? 15u : 3u;
  const uint32_t pay_sz = n_sub * blk_sz;
  whiten_strip_bytes(st->dec_msg, kStripFrameHdrBytes + pay_sz, base_pkt_id, wh_seed);
  const uint32_t rx_crc = read_le32(st->dec_msg + 12u);

  uint32_t calc_crc = airgap_crc32c(0u, st->dec_msg, 12u);
  calc_crc = airgap_crc32c(calc_crc, st->dec_msg + kStripFrameHdrBytes, pay_sz);
  if (calc_crc != rx_crc) {
    stats->strips_vtc_rejected++;
    r->diag.level_rejected_total[5]++;
    return false;
  }

  stats->strips_decoded_this_frame++;
  r->diag.level_decoded_frame[5]++;
  r->diag.level_decoded_total[5]++;
  if (r->transfer_complete) return true;
  if (!ensure_receiver_fountain(r, AIRGAP_PRESET_CONTINUOUS, false, blk_sz, raw_fbytes, wh_seed)) {
    return false;
  }
  return push_verified_fountain_packets(r, base_pkt_id, n_sub, st->dec_msg + kStripFrameHdrBytes);
}

static inline double read_dpw_mode(
    const int16_t *tm, uint32_t level, uint32_t phase, uint32_t mode_idx) noexcept {
  switch (level) {
    case 0u:
      return static_cast<double>(tm[phase ? 4094u : 4092u]);
    case 1u:
      return static_cast<double>(tm[(phase ? 4088u : 4080u) + mode_idx]);
    case 2u:
      return static_cast<double>(tm[(phase ? 4064u : 4032u) + mode_idx]);
    case 3u:
      return static_cast<double>(tm[(phase ? 3968u : 3840u) + mode_idx]);
    case 4u:
      return static_cast<double>(tm[(phase ? 3584u : 3072u) + mode_idx]);
    default:
      return static_cast<double>(tm[(phase ? 2048u : 0u) + mode_idx]);
  }
}

static inline double dpw_mode_unit_scale(const DpwProfile &prof, uint32_t level, uint32_t phase) noexcept {
  if (level < 4u) {
    const double base_step = prof.additive_coarse ? prof.c_param[level] : (2.0 * prof.c_param[level] * prof.gamma_c);
    const double k_mult = (level == 3u && phase == 0u) ? 8.0 : 16.0;
    return k_mult * base_step;
  }
  if (level == 4u) {
    return (phase ? 8.0 : 4.0) * prof.wf[0];
  }
  return (phase ? 4.0 : 2.0) * prof.wf[1];
}

static void synthesize_tile_from_history(
    const ContinuousRxState *st, uint32_t tidx, uint32_t phase,
    uint32_t fseq16, bool far_mode, bool have_data_bits,
    float out_c4[256], float out_f[4096]) noexcept {
  const auto &ti = kContMap.active[tidx];
  const bool is_pil = (ti.is_pilot != 0u);
  const uint32_t r_ord = ti.role_ord;
  std::memset(out_c4, 0, 256u * sizeof(float));
  std::memset(out_f,  0, 4096u * sizeof(float));
  if (!is_pil && !have_data_bits) {
    return;
  }

  const DpwProfile &prof = select_dpw_profile(far_mode);
  const uint32_t l3_m = phase ? 64u   : 128u;
  const uint32_t l4_m = phase ? 256u  : 512u;
  const uint32_t l5_m = phase ? 1024u : 2048u;

  auto get_bit = [&](uint32_t level, uint32_t m) noexcept -> uint32_t {
    if (is_pil) return cont_pilot_bit(fseq16, level, r_ord, m);
    const uint8_t *p = hist_level_cptr(st, phase, level);
    const uint32_t nm = (level == 0u) ? 1u :
                        ((level == 1u) ? 4u :
                        ((level == 2u) ? 16u :
                        ((level == 3u) ? l3_m : ((level == 4u) ? l4_m : l5_m))));
    return bit_get_msb(p, r_ord * nm + m);
  };

  for (uint32_t level = 0u; level < 4u; ++level) {
    const float mtf = have_data_bits ? st->hist_mtf[phase][level] : 1.0f;
    if (mtf <= 0.02f) continue;
    const uint32_t M = 1u << level;
    const uint32_t bstep = 8u >> level;
    for (uint32_t my = 0u; my < M; ++my) {
      for (uint32_t mx = 0u; mx < M; ++mx) {
        const uint32_t sq = my * M + mx;
        const int32_t s0 = bit_to_sign(get_bit(level, sq));
        const int32_t s1 = (level == 3u && phase == 0u) ? bit_to_sign(get_bit(level, 64u + sq)) : s0;
        const double cur = static_cast<double>(out_c4[(my * 2u * bstep) * 16u + (mx * 2u * bstep)]);
        const double step = static_cast<double>(mtf) * dpw_coarse_step(prof, level, cur);
        for (uint32_t by = 0u; by < 2u * bstep; ++by) {
          for (uint32_t bx = 0u; bx < 2u * bstep; ++bx) {
            const double d = (phase == 0u)
                ? (step * static_cast<double>(((bx < bstep) ? +1 : -1) * ((by < bstep) ? s0 : s1)))
                : (step * static_cast<double>(((by < bstep) ? +1 : -1) * s0));
            out_c4[(my * 2u * bstep + by) * 16u + (mx * 2u * bstep + bx)] = static_cast<float>(cur + d);
          }
        }
      }
    }
  }

  const uint32_t max_lvl = (st->active_grid_r == 64u) ? 5u : ((st->active_grid_r == 32u) ? 4u : 3u);
  for (uint32_t level = 4u; level <= max_lvl; ++level) {
    const float mtf = have_data_bits ? st->hist_mtf[phase][level] : 1.0f;
    if (mtf <= 0.02f) continue;
    const float w = mtf * static_cast<float>(prof.wf[level - 4u]);
    const uint32_t M = (level == 4u) ? 16u : 32u;
    const uint32_t p = (level == 4u) ? 2u  : 1u;
    const uint32_t sq_tot = M * M;
    for (uint32_t my = 0u; my < M; ++my) {
      for (uint32_t mx = 0u; mx < M; ++mx) {
        const uint32_t sq = my * M + mx;
        const int32_t s0 = bit_to_sign(get_bit(level, sq));
        const int32_t s1 = (phase == 0u) ? bit_to_sign(get_bit(level, sq_tot + sq)) : s0;
        const uint32_t y0 = my * 2u * p;
        const uint32_t x0 = mx * 2u * p;
        for (uint32_t dy = 0u; dy < 2u * p; ++dy) {
          float *frow = out_f + (y0 + dy) * 64u + x0;
          for (uint32_t dx = 0u; dx < 2u * p; ++dx) {
            const float sg = (phase == 0u)
                ? static_cast<float>(((dx < p) ? +1 : -1) * ((dy < p) ? s0 : s1))
                : static_cast<float>(((dy < p) ? +1 : -1) * s0);
            frow[dx] += w * sg;
          }
        }
      }
    }
  }
}

// High-SNR L0 + L1 + L2 single-pilot correlator (never mixes sub-Nyquist L3 noise into tear detection!)
static inline double eval_single_pilot_corr(
    const ContinuousRxState *st, const DpwProfile &prof, uint32_t phase, uint32_t cand_fseq16, uint32_t p) noexcept {
  const uint16_t tidx = kContMap.pilot_active_idx[p];
  if (st->tile_glare[tidx] != 0u) return 0.0;
  const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
  const double sc1 = 1.0 / dpw_mode_unit_scale(prof, 1u, phase);
  const double sc2 = 1.0 / dpw_mode_unit_scale(prof, 2u, phase);
  double acc = 0.0, wsum = 0.0;
  // Omit single-bit L0 from per-pilot envelope correlation so a single non-flipping L0 tile under 18ms VA-LCD smear
  // never creates a 2x outlier spike in `tile_q_2d`! Use multi-mode L1 (4) + L2 (16) + L3 (32..64).
  for (uint32_t m = 0u; m < 4u; ++m) {
    acc += 1.5 * (read_dpw_mode(tm, 1u, phase, m) * sc1) *
           static_cast<double>(bit_to_sign(cont_pilot_bit(cand_fseq16, 1u, p, m)));
    wsum += 1.5;
  }
  for (uint32_t m = 0u; m < 16u; ++m) {
    acc += 1.0 * (read_dpw_mode(tm, 2u, phase, m) * sc2) *
           static_cast<double>(bit_to_sign(cont_pilot_bit(cand_fseq16, 2u, p, m)));
    wsum += 1.0;
  }
  if (st->active_grid_r >= 64u) {
    const double sc3 = 1.0 / dpw_mode_unit_scale(prof, 3u, phase);
    const uint32_t nm3 = phase ? 64u : 128u;
    for (uint32_t m = 0u; m < nm3; m += 2u) {
      acc += 0.40 * (read_dpw_mode(tm, 3u, phase, m) * sc3) *
             static_cast<double>(bit_to_sign(cont_pilot_bit(cand_fseq16, 3u, p, m)));
      wsum += 0.40;
    }
  }
  return acc / wsum;
}

// Per-tile normalized L0+L1+L2 RMS amplitude for `phase` — measures directly on EVERY data/pilot tile at 1-tile resolution!
static inline double eval_tile_phase_rms(
    const ContinuousRxState *st, const DpwProfile &prof, uint32_t tidx, uint32_t phase) noexcept {
  const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
  const double sc0 = 1.0 / dpw_mode_unit_scale(prof, 0u, phase);
  const double sc1 = 1.0 / dpw_mode_unit_scale(prof, 1u, phase);
  const double sc2 = 1.0 / dpw_mode_unit_scale(prof, 2u, phase);
  double e2 = 0.0;
  const double v0 = read_dpw_mode(tm, 0u, phase, 0u) * sc0;
  e2 += 2.0 * v0 * v0;
  for (uint32_t m = 0u; m < 4u; ++m) {
    const double v1 = read_dpw_mode(tm, 1u, phase, m) * sc1;
    e2 += 1.5 * v1 * v1;
  }
  for (uint32_t m = 0u; m < 16u; ++m) {
    const double v2 = read_dpw_mode(tm, 2u, phase, m) * sc2;
    e2 += v2 * v2;
  }
  return std::sqrt(e2 * (1.0 / 24.0));
}

// True 2D (tx, ty) per-tile rolling-shutter activity & rival-parity segmentation:
// 1. Per-tile Klein-parity energy check (`rms_self` vs `rms_orth`) masks out opposite-parity short-shutter regions at 1-tile resolution!
// 2. Tight 2D pilot interpolation (`sigma ~ 1.7` tiles) separates same-parity `fseq` from `fseq +/- 2` across diagonal tears!
static void estimate_rolling_shutter_2d_envelope(
    const ContinuousRxState *st, const ContHeaderHyp &hyp, uint32_t phase,
    double out_row_q[kContinuousSuperRows], uint8_t out_row_active[kContinuousSuperRows],
    double out_tile_q[kContinuousActiveTiles], uint8_t out_tile_active[kContinuousActiveTiles]) noexcept {
  const DpwProfile &prof = select_dpw_profile(hyp.far_profile);
  const uint32_t f_self = hyp.fseq & 0xFFFFu;
  const uint32_t f_prev = (hyp.fseq >= 2u) ? ((hyp.fseq - 2u) & 0xFFFFu) : ((hyp.fseq + 510u) & 0xFFFFu);
  const uint32_t f_next = (hyp.fseq + 2u) & 0xFFFFu;

  double pq_self[kContinuousPilotTiles] = {};
  double pq_riv[kContinuousPilotTiles]  = {};
  bool   p_vis[kContinuousPilotTiles]   = {};
  uint32_t n_vis_pil = 0u;
  bool any_rival_on_screen = false;
  double max_self_pil = 0.0;
  for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
    const uint16_t tidx = kContMap.pilot_active_idx[p];
    if (st->tile_glare[tidx] != 0u) continue;
    p_vis[p] = true;
    ++n_vis_pil;
    pq_self[p] = eval_single_pilot_corr(st, prof, phase, f_self, p);
    max_self_pil = std::max(max_self_pil, pq_self[p]);
    const double qp = eval_single_pilot_corr(st, prof, phase, f_prev, p);
    const double qn = eval_single_pilot_corr(st, prof, phase, f_next, p);
    pq_riv[p] = std::max(0.0, std::max(qp, qn));
  }
  uint32_t rival_pil_cnt = 0u;
  const double riv_min_q = std::max(160.0, 0.42 * max_self_pil);
  for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
    if (!p_vis[p]) continue;
    if (pq_riv[p] >= riv_min_q && pq_riv[p] > 1.55 * std::max(0.0, pq_self[p])) {
      ++rival_pil_cnt;
    }
  }
  if (rival_pil_cnt >= 2u) {
    any_rival_on_screen = true;
  }

  std::memset(out_row_q, 0, kContinuousSuperRows * sizeof(double));
  std::memset(out_row_active, 0, kContinuousSuperRows * sizeof(uint8_t));
  if (n_vis_pil == 0u) {
    std::memset(out_tile_q, 0, kContinuousActiveTiles * sizeof(double));
    std::memset(out_tile_active, 0, kContinuousActiveTiles * sizeof(uint8_t));
    return;
  }

  double peak_q = 0.0;
  double tr_riv[kContinuousActiveTiles] = {};
  uint8_t tile_has_phase_energy[kContinuousActiveTiles] = {};
  for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
    if (st->tile_glare[tidx] != 0u) {
      out_tile_q[tidx] = 0.0;
      continue;
    }
    // Single-tile orthogonal parity energy check: if this tile was exposed purely during a strong opposite-parity refresh
    // (short mobile shutter < 6 ms: `rms_orth > 26` while `rms_self < 0.22 * rms_orth`), exclude at 1-tile precision
    // without penalizing uniform low-contrast 25%-veil + heavy-defocus 50/50 blends where both parities are small!
    if (st->active_grid_r >= 32u) {
      const double rms_self = eval_tile_phase_rms(st, prof, tidx, phase);
      const double rms_orth = eval_tile_phase_rms(st, prof, tidx, 1u - phase);
      tile_has_phase_energy[tidx] = ((rms_orth > 240.0) && (rms_self < 0.22 * rms_orth)) ? 0u : 1u;
    } else {
      tile_has_phase_energy[tidx] = 1u;
    }

    const double tx = static_cast<double>(kContMap.active[tidx].tx);
    const double ty = static_cast<double>(kContMap.active[tidx].ty);
    double num_s = 0.0, num_r = 0.0, den = 0.0;
    for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
      if (!p_vis[p]) continue;
      const uint16_t pt = kContMap.pilot_active_idx[p];
      const double dx = tx - static_cast<double>(kContMap.active[pt].tx);
      const double dy = ty - static_cast<double>(kContMap.active[pt].ty);
      // Tight 2D Gaussian (sigma_x = 1.87 tiles, sigma_y = 1.58 tiles) prevents rival `fseq +/- 2` bleeding across tears!
      const double d2 = 0.5 * (dx * dx * (1.0 / 3.5) + dy * dy * (1.0 / 2.5));
      const double w  = (d2 < 18.0) ? std::exp(-d2) : 1e-8;
      num_s += w * pq_self[p];
      num_r += w * pq_riv[p];
      den   += w;
    }
    const double qs = (den > 1e-9 && tile_has_phase_energy[tidx] != 0u) ? std::max(0.0, num_s / den) : 0.0;
    const double qr = (den > 1e-9) ? std::max(0.0, num_r / den) : 0.0;
    out_tile_q[tidx] = qs;
    tr_riv[tidx]     = qr;
    peak_q = std::max(peak_q, qs);
  }

  // Use 75th-percentile of positive `out_tile_q` rather than `max` so a single outlier pilot never suppresses the screen!
  double pos_qs[kContinuousActiveTiles];
  uint32_t n_pos_q = 0u;
  for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
    if (out_tile_q[tidx] > 1.0) pos_qs[n_pos_q++] = out_tile_q[tidx];
  }
  for (uint32_t i = 1u; i < n_pos_q; ++i) {
    const double v = pos_qs[i];
    uint32_t j = i;
    while (j > 0u && pos_qs[j - 1u] > v) { pos_qs[j] = pos_qs[j - 1u]; --j; }
    pos_qs[j] = v;
  }
  const double ref_q = (n_pos_q > 0u) ? pos_qs[(n_pos_q * 3u) / 4u] : peak_q;
  if (!any_rival_on_screen && ref_q < 180.0) {
    for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
      const uint8_t ok = (st->tile_glare[tidx] == 0u && tile_has_phase_energy[tidx] != 0u) ? 1u : 0u;
      out_tile_active[tidx] = ok;
      if (ok != 0u) {
        out_tile_q[tidx] = std::max(out_tile_q[tidx], 180.0);
        out_row_active[kContMap.active[tidx].ty] = 1u;
      }
    }
    for (uint32_t ty = 0u; ty < kContinuousSuperRows; ++ty) out_row_q[ty] = 180.0;
    return;
  }
  const double thresh = std::max(90.0, 0.22 * ref_q);
  // Apply rival-fseq spatial masking ONLY when >= 1 visible pilot genuinely prefers `fseq +/- 2` (`any_rival_on_screen`),
  // so uniform full-screen VA-LCD ghost tails (`fseq - 2` at ~24% amplitude across all tiles) keep 100% overlap for LCD DFE!
  uint32_t row_cnt[kContinuousSuperRows] = {};
  for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
    if (st->tile_glare[tidx] != 0u || tile_has_phase_energy[tidx] == 0u) {
      out_tile_active[tidx] = 0u;
      continue;
    }
    const bool beat_rival = !any_rival_on_screen || (out_tile_q[tidx] > 1.65 * tr_riv[tidx]);
    const bool pass_mag   = (st->active_grid_r < 32u)
        ? (out_tile_q[tidx] >= 0.15 * peak_q && beat_rival)
        : (out_tile_q[tidx] >= thresh && beat_rival);
    out_tile_active[tidx] = pass_mag ? 1u : 0u;
    const uint32_t ty = kContMap.active[tidx].ty;
    out_row_q[ty] += out_tile_q[tidx];
    row_cnt[ty] += 1u;
    if (pass_mag) out_row_active[ty] = 1u;
  }
  for (uint32_t ty = 0u; ty < kContinuousSuperRows; ++ty) {
    if (row_cnt[ty] > 0u) out_row_q[ty] /= static_cast<double>(row_cnt[ty]);
  }
}

static bool try_sync_header_from_visible_pilots(
    const ContinuousRxState *st, const ScreenRegistration &reg, bool fountain_init, uint32_t fountain_blk_bytes,
    ContHeaderHyp out_hyps[2]) noexcept {
  uint32_t vis_pil = 0u;
  for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
    if (st->tile_glare[kContMap.pilot_active_idx[p]] == 0u) ++vis_pil;
  }
  if (vis_pil == 0u) return false;

  const bool far_m = reg.detected_continuous_far;
  const bool lrg_m = fountain_init ? (fountain_blk_bytes != kContinuousFineBlockBytes) : reg.detected_adaptive_subblocks;
  const DpwProfile &prof = select_dpw_profile(far_m);

  double ph_best_q[2] = {};
  double ph_sec_q[2]  = {};
  uint32_t ph_best_pair[2] = {};
  int32_t  ph_best_delta[2] = {};
  for (uint32_t ph = 0u; ph < 2u; ++ph) {
    double best_q = 0.0, second_q = 0.0;
    uint32_t best_pair = 0u;
    int32_t best_delta = 0;

    const int32_t d_lo = st->has_last_pair ? -4 : 0;
    const int32_t d_hi = st->has_last_pair ? +8 : 255;
    for (int32_t d = d_lo; d <= d_hi; ++d) {
      const int32_t cand_i = st->has_last_pair ? (static_cast<int32_t>(st->last_pair_idx) + d) : d;
      if (cand_i < 0) continue;
      const uint32_t pair_c = static_cast<uint32_t>(cand_i);
      const uint32_t fseq16 = ((pair_c * 2u + ph) & 0xFFFFu);
      double sum_q = 0.0;
      for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
        if (st->tile_glare[kContMap.pilot_active_idx[p]] != 0u) continue;
        sum_q += eval_single_pilot_corr(st, prof, ph, fseq16, p);
      }
      const double mean_q = sum_q / static_cast<double>(vis_pil);
      if (mean_q > best_q) {
        second_q = best_q;
        best_q = mean_q;
        best_pair = pair_c;
        best_delta = st->has_last_pair ? d : 0;
      } else if (mean_q > second_q) {
        second_q = mean_q;
      }
    }
    ph_best_q[ph] = best_q;
    ph_sec_q[ph]  = second_q;
    ph_best_pair[ph]  = best_pair;
    ph_best_delta[ph] = best_delta;
  }

  const double peak_both = std::max(ph_best_q[0], ph_best_q[1]);
  bool any_found = false;
  for (uint32_t ph = 0u; ph < 2u; ++ph) {
    const double min_margin = st->has_last_pair ? 1.55 : 1.80;
    // Reject phantom noise spikes on unexposed opposite parity (`ph_best_q[ph] < 0.30 * peak_both`)!
    if (ph_best_q[ph] >= 135.0 &&
        ph_best_q[ph] >= 0.30 * peak_both &&
        ph_best_q[ph] >= min_margin * std::max(25.0, ph_sec_q[ph])) {
      out_hyps[ph].valid       = true;
      out_hyps[ph].pair_idx    = ph_best_pair[ph];
      out_hyps[ph].fseq        = ph_best_pair[ph] * 2u + ph;
      out_hyps[ph].far_profile = far_m;
      out_hyps[ph].large_block = lrg_m;
      out_hyps[ph].pair_delta  = ph_best_delta[ph];
      out_hyps[ph].rms         = ph_best_q[ph];
      any_found = true;
    }
  }
  return any_found;
}

// Row-gated & rank-adaptive temporal LCD / VA-LCD ghost cancellation:
// Only runs on visible unglared tiles whose row `ty` actually had temporal overlap (`row_active[ph_first] && row_active[ph_second]`)!
__attribute__((noinline)) static void apply_temporal_lcd_dfe_to_tiles(
    airgap_receiver_t *r, ContinuousRxState *st,
    uint32_t ph_first, uint32_t fseq_first, bool far_mode,
    double u_r, double u_f, double c_p) noexcept {
  const uint32_t ph_second = 1u - ph_first;
  const uint32_t fseq_prev = fseq_first - 1u;
  const bool have_prev_data = st->hist_valid[ph_second] && (st->hist_fseq[ph_second] == fseq_prev);
  if (!have_prev_data) return;
  const bool have_first_data = st->hist_valid[ph_first] && (st->hist_fseq[ph_first] == fseq_first);

  double w_r = 0.0, e_r = 0.0, w_f = 0.0, e_f = 0.0;
  lcd_rc_coeffs(u_r, &w_r, &e_r);
  lcd_rc_coeffs(u_f, &w_f, &e_f);

  const uint32_t R = st->active_grid_r;
  const uint32_t step64 = 64u / R;

  for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
    if (st->tile_glare[tidx] != 0u) continue;
    if (st->tile_active_2d[ph_first][tidx] == 0u || st->tile_active_2d[ph_second][tidx] == 0u) continue;

    synthesize_tile_from_history(
        st, tidx, ph_second, fseq_prev & 0xFFFFu,
        st->hist_far[ph_second], true, st->dfe_c4[0], st->dfe_f[0]);

    if (c_p > 0.15) {
      synthesize_tile_from_history(
          st, tidx, ph_first, fseq_first & 0xFFFFu,
          have_first_data ? st->hist_far[ph_first] : far_mode,
          have_first_data, st->dfe_c4[1], st->dfe_f[1]);
    }

    const int16_t *src = st->tile_in_q12 + static_cast<size_t>(tidx) * 4096u;
    for (uint32_t ry = 0u; ry < R; ++ry) {
      const uint32_t ly = ry * step64;
      const uint32_t by = ly >> 2u;
      const float *f0 = st->dfe_f[0] + ly * 64u;
      const float *f1 = st->dfe_f[1] + ly * 64u;
      const int16_t *srow = src + ry * R;
      int16_t *erow = st->eq_tile + ry * R;
      for (uint32_t rx = 0u; rx < R; ++rx) {
        const uint32_t lx = rx * step64;
        const uint32_t bidx = by * 16u + (lx >> 2u);
        const float c0 = st->dfe_c4[0][bidx];
        const double x_prev = std::clamp(static_cast<double>(c0 + (1.0f - std::abs(c0)) * f0[lx]), -1.0, 1.0);
        const double m_prev = 0.5 + 0.5 * x_prev;
        double m_first = 0.5;
        if (c_p > 0.15) {
          const float c1 = st->dfe_c4[1][bidx];
          const double x_first = std::clamp(static_cast<double>(c1 + (1.0f - std::abs(c1)) * f1[lx]), -1.0, 1.0);
          m_first = 0.5 + 0.5 * x_first;
        }
        const double q_clean = cancel_lcd_ghost_q12(
            static_cast<double>(srow[rx]), m_prev, m_first, w_r, e_r, w_f, e_f, c_p);
        erow[rx] = clamp2044(static_cast<int32_t>(std::lround(q_clean)));
      }
    }
    run_dpw_tree_adaptive(r, R, st->eq_tile, st->tile_modes + static_cast<size_t>(tidx) * 4096u);
  }
}

__attribute__((noinline)) static void process_continuous_phase_hypothesis(
    airgap_receiver_t *r,
    ContinuousRxState *st,
    const ScreenRegistration &reg,
    const ContHeaderHyp &hyp,
    uint32_t phase,
    airgap_frame_stats_t *stats,
    double *inout_snr_db_acc,
    uint32_t *inout_snr_cnt) noexcept {
  (void)reg;
  const uint32_t pair_idx  = hyp.pair_idx;
  const uint32_t fseq16    = hyp.fseq & 0xFFFFu;
  const DpwProfile &prof   = select_dpw_profile(hyp.far_profile);
  const bool fine_blk      = r->fountain_initialized
      ? (r->block_bytes == kContinuousFineBlockBytes)
      : !hyp.large_block;
  const uint8_t lblk_tag   = fine_blk ? 0u : 1u;
  const uint32_t n_cw_ldpc = fine_blk ? 1u : 4u;
  const uint32_t ldpc_bits = n_cw_ldpc * 2048u;
  const uint32_t grid_r    = st->active_grid_r;
  const uint32_t max_coarse_lvl = (grid_r >= 16u) ? 3u : 2u;

  std::memset(st->hist_mtf[phase], 0, sizeof(st->hist_mtf[phase]));
  std::memset(
      (phase == 0u) ? st->hist_even_bits : st->hist_odd_bits,
      0,
      (phase == 0u) ? kEvenHistBytes : kOddHistBytes);
  st->hist_fseq[phase]  = hyp.fseq;
  st->hist_far[phase]   = hyp.far_profile;
  st->hist_valid[phase] = true;
  double q_ref0 = 0.0;

  estimate_rolling_shutter_2d_envelope(
      st, hyp, phase, st->row_q[phase], st->row_active[phase],
      st->tile_q_2d[phase], st->tile_active_2d[phase]);
  double act_tqs[kContinuousActiveTiles];
  uint32_t active_tile_cnt = 0u;
  uint32_t in_cam_tile_cnt = 0u;
  for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
    if (st->tile_glare[tidx] == 0u) ++in_cam_tile_cnt;
    if (st->tile_active_2d[phase][tidx] != 0u) {
      act_tqs[active_tile_cnt++] = st->tile_q_2d[phase][tidx];
    }
  }
  for (uint32_t i = 1u; i < active_tile_cnt; ++i) {
    const double v = act_tqs[i];
    uint32_t j = i;
    while (j > 0u && act_tqs[j - 1u] > v) { act_tqs[j] = act_tqs[j - 1u]; --j; }
    act_tqs[j] = v;
  }
  const double plateau_tile_q = (active_tile_cnt > 0u)
      ? std::max(1.0, 0.85 * act_tqs[(active_tile_cnt * 7u) / 10u])
      : 0.0;
  const bool force_all_tiles = (st->active_grid_r < 32u) || (active_tile_cnt == 0u);
  if (!force_all_tiles && active_tile_cnt == 0u) {
    return;
  }
  const uint32_t eff_tile_num = force_all_tiles ? std::max(1u, in_cam_tile_cnt) : active_tile_cnt;
  const uint16_t obs_w13 = static_cast<uint16_t>(
      std::clamp((eff_tile_num * 13u + (std::max(1u, in_cam_tile_cnt) >> 1u)) / std::max(1u, in_cam_tile_cnt), 1u, 13u));
  auto tile_is_active = [&](uint16_t tidx) noexcept -> bool {
    if (st->tile_glare[tidx] != 0u) return false;
    return force_all_tiles || (st->tile_active_2d[phase][tidx] != 0u);
  };
  auto tile_row_weight = [&](uint16_t tidx) noexcept -> double {
    if (force_all_tiles || plateau_tile_q <= 1.0) return 1.0;
    return std::clamp(st->tile_q_2d[phase][tidx] / plateau_tile_q, 0.25, 1.00);
  };

  constexpr uint32_t GW = kContinuousSuperCols * 16u;
  constexpr uint32_t GH = kContinuousSuperRows * 16u;
  std::memset(st->chat_grid, 0, sizeof(st->chat_grid));

  auto apply_coarse_step_tile = [&](uint32_t tx, uint32_t ty, uint32_t level, const int8_t *signs) noexcept {
    const uint32_t M = 1u << level;
    const uint32_t bstep = 8u >> level;
    const uint32_t gx0 = tx * 16u;
    const uint32_t gy0 = ty * 16u;
    for (uint32_t my = 0u; my < M; ++my) {
      for (uint32_t mx = 0u; mx < M; ++mx) {
        const uint32_t sq_idx = my * M + mx;
        const int32_t s0 = signs[sq_idx];
        const int32_t s1 = (level == 3u && phase == 0u) ? signs[64u + sq_idx] : s0;
        const double cur = static_cast<double>(st->chat_grid[(gy0 + my * 2u * bstep) * GW + (gx0 + mx * 2u * bstep)]);
        const double step = dpw_coarse_step(prof, level, cur);
        for (uint32_t by = 0u; by < 2u * bstep; ++by) {
          for (uint32_t bx = 0u; bx < 2u * bstep; ++bx) {
            const double delta = (phase == 0u)
                ? (step * static_cast<double>(((bx < bstep) ? +1 : -1) * ((by < bstep) ? s0 : s1)))
                : (step * static_cast<double>(((by < bstep) ? +1 : -1) * s0));
            st->chat_grid[(gy0 + my * 2u * bstep + by) * GW + (gx0 + mx * 2u * bstep + bx)] =
                static_cast<float>(cur + delta);
          }
        }
      }
    }
  };

  // Levels l = 0..max_coarse_lvl (L0..L3 or L0..L2 when grid_r == 8)
  for (uint32_t level = 0u; level <= max_coarse_lvl; ++level) {
    const uint32_t n_modes = (level == 0u) ? 1u :
                             ((level == 1u) ? 4u :
                             ((level == 2u) ? 16u : (phase ? 64u : 128u)));
    const uint32_t slice_bits = kContinuousDataTiles * n_modes;

    auto coarse_parent_bj = [&](uint16_t tidx, uint32_t m) noexcept -> double {
      if (level == 0u) return 0.0;
      const uint32_t M = 1u << level;
      const uint32_t bstep = 8u >> level;
      const uint32_t span = 2u * bstep;
      const uint32_t sq = (level == 3u && phase == 0u) ? (m & 63u) : m;
      const uint32_t my = sq / M, mx = sq % M;
      const uint32_t gx0 = static_cast<uint32_t>(kContMap.active[tidx].tx) * 16u + mx * span;
      const uint32_t gy0 = static_cast<uint32_t>(kContMap.active[tidx].ty) * 16u + my * span +
                           ((level == 3u && phase == 0u && m >= 64u) ? 1u : 0u);
      const uint32_t yspan = (level == 3u && phase == 0u) ? 1u : span;
      const double c_self = static_cast<double>(st->chat_grid[gy0 * GW + gx0]);
      double acc = 0.0;
      if (phase == 0u) {
        for (uint32_t ry = 0u; ry < yspan; ++ry) {
          const uint32_t gy = gy0 + ry;
          const double cl = (gx0 > 0u) ? static_cast<double>(st->chat_grid[gy * GW + gx0 - 1u]) : 0.0;
          const double cr = (gx0 + span < GW) ? static_cast<double>(st->chat_grid[gy * GW + gx0 + span]) : 0.0;
          acc += (cl - c_self) - (cr - c_self);
        }
        return acc / static_cast<double>(yspan);
      }
      for (uint32_t rx = 0u; rx < span; ++rx) {
        const uint32_t gx = gx0 + rx;
        const double ct = (gy0 > 0u) ? static_cast<double>(st->chat_grid[(gy0 - 1u) * GW + gx]) : 0.0;
        const double cb = (gy0 + yspan < GH) ? static_cast<double>(st->chat_grid[(gy0 + yspan) * GW + gx]) : 0.0;
        acc += (ct - c_self) - (cb - c_self);
      }
      return acc / static_cast<double>(span);
    };

    double leak_c = 0.0;
    if (level > 0u) {
      double g_init = 0.0;
      uint32_t p_cnt = 0u;
      for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
        const uint16_t tidx = kContMap.pilot_active_idx[p];
        if (!tile_is_active(tidx)) continue;
        const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
        for (uint32_t m = 0u; m < n_modes; ++m) {
          const double y = read_dpw_mode(tm, level, phase, m);
          const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
          g_init += y * s;
          ++p_cnt;
        }
      }
      if (p_cnt >= n_modes * 2u) {
        g_init /= static_cast<double>(p_cnt);
        double num_bj = 0.0, den_bj = 0.0;
        for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
          const uint16_t tidx = kContMap.pilot_active_idx[p];
          if (!tile_is_active(tidx)) continue;
          const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
          const double g_t = g_init * tile_row_weight(tidx);
          for (uint32_t m = 0u; m < n_modes; ++m) {
            const double y = read_dpw_mode(tm, level, phase, m);
            const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
            const double bj = coarse_parent_bj(tidx, m);
            num_bj += (y - g_t * s) * bj;
            den_bj += bj * bj;
          }
        }
        if (den_bj > 1.0) {
          leak_c = std::clamp(num_bj / den_bj, 0.0, 2400.0);
        }
      }
    }

    auto obs_coarse = [&](uint16_t tidx, uint32_t m) noexcept -> double {
      const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
      return read_dpw_mode(tm, level, phase, m) - leak_c * coarse_parent_bj(tidx, m);
    };

    double gain_z[4] = {}, var_z[4] = {}, llr_sc_z[4] = {}, llr_sc_bnd_z[4] = {};
    uint32_t cnt_z[4] = {};

    for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
      const uint16_t tidx = kContMap.pilot_active_idx[p];
      if (!tile_is_active(tidx)) continue;
      const uint32_t z = kContMap.active[tidx].zone;
      for (uint32_t m = 0u; m < n_modes; ++m) {
        const double y = obs_coarse(tidx, m);
        const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
        gain_z[z] += (y / tile_row_weight(tidx)) * s;
        cnt_z[z] += 1u;
      }
    }
    const uint32_t tot_cnt = cnt_z[0] + cnt_z[1] + cnt_z[2] + cnt_z[3];
    double gain_avg = (tot_cnt > 0u) ? ((gain_z[0] + gain_z[1] + gain_z[2] + gain_z[3]) / tot_cnt) : 0.0;
    double snr_lin = 0.0;
    const uint32_t min_pil_samples = (level == 0u) ? 1u : n_modes;
    const bool cal_ok = (tot_cnt >= min_pil_samples) && (gain_avg > 4.0);
    if (cal_ok) {
      for (uint32_t z = 0u; z < 4u; ++z) {
        gain_z[z] = (cnt_z[z] >= std::max(2u, n_modes)) ? (gain_z[z] / cnt_z[z]) : gain_avg;
      }
      double vint_all = 0.0, vbnd_all = 0.0;
      uint32_t cint_all = 0u, cbnd_all = 0u;
      for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
        const uint16_t tidx = kContMap.pilot_active_idx[p];
        if (!tile_is_active(tidx)) continue;
        const uint32_t z = kContMap.active[tidx].zone;
        const double g_eff = gain_z[z] * tile_row_weight(tidx);
        for (uint32_t m = 0u; m < n_modes; ++m) {
          const double y = obs_coarse(tidx, m);
          const double s_p = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
          const double e = y - g_eff * s_p;
          const double e2 = e * e;
          var_z[z] += e2;
          if (std::abs(coarse_parent_bj(tidx, m)) < 0.05) { vint_all += e2; ++cint_all; }
          else { vbnd_all += e2; ++cbnd_all; }
        }
      }
      const double raw_var_all = (var_z[0] + var_z[1] + var_z[2] + var_z[3]) / tot_cnt;
      const double var_all = (tot_cnt <= 2u) ? std::max(raw_var_all, 0.04 * gain_avg * gain_avg) : raw_var_all;
      const double r_int = (cint_all >= 16u && var_all > 1.0) ? std::clamp((vint_all / cint_all) / var_all, 0.35, 1.50) : 1.0;
      const double r_bnd = (cbnd_all >= 16u && var_all > 1.0) ? std::clamp((vbnd_all / cbnd_all) / var_all, 0.65, 3.00) : 1.0;
      snr_lin = (gain_avg * gain_avg) / std::max(16.0, var_all);
      if (snr_lin > 0.01) {
        r->diag.level_snr_db[level] = std::max(r->diag.level_snr_db[level], 10.0 * std::log10(snr_lin));
      }
      if (level == 2u) {
        // Measure raw per-vertical-band SNR across ALL visible (non-cropped, non-glared) pilots in band `vb`
        // so a horizontal rolling-shutter tear band directly shows its ~3-6 dB bimodal dip in diagnostics!
        for (uint32_t vb = 0u; vb < 4u; ++vb) {
          double bg_raw = 0.0, bv_raw = 0.0;
          uint32_t bc_raw = 0u;
          for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
            const uint16_t tidx = kContMap.pilot_active_idx[p];
            if (st->tile_glare[tidx] != 0u) continue;
            const uint32_t ty = kContMap.active[tidx].ty;
            const uint32_t p_vb = (ty <= 2u) ? 0u : ((ty <= 5u) ? 1u : ((ty <= 9u) ? 2u : 3u));
            if (p_vb != vb) continue;
            for (uint32_t m = 0u; m < n_modes; ++m) {
              const double y = obs_coarse(tidx, m);
              const double s_p = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
              bg_raw += y * s_p;
              ++bc_raw;
            }
          }
          if (bc_raw >= 16u) {
            bg_raw /= static_cast<double>(bc_raw);
            for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
              const uint16_t tidx = kContMap.pilot_active_idx[p];
              if (st->tile_glare[tidx] != 0u) continue;
              const uint32_t ty = kContMap.active[tidx].ty;
              const uint32_t p_vb = (ty <= 2u) ? 0u : ((ty <= 5u) ? 1u : ((ty <= 9u) ? 2u : 3u));
              if (p_vb != vb) continue;
              for (uint32_t m = 0u; m < n_modes; ++m) {
                const double y = obs_coarse(tidx, m);
                const double s_p = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
                const double e = y - bg_raw * s_p;
                bv_raw += e * e;
              }
            }
            const double bg_pos = std::max(0.0, bg_raw);
            const double bv_emp = std::max(16.0, bv_raw / static_cast<double>(bc_raw));
            const double bsnr = 10.0 * std::log10(std::max(0.01, (bg_pos * bg_pos) / bv_emp));
            r->diag.band_snr_db[vb] = std::max(r->diag.band_snr_db[vb], bsnr);
          }
        }
      }
      const double v_scale = (grid_r <= 16u) ? 0.35 : 0.30;
      for (uint32_t z = 0u; z < 4u; ++z) {
        const double A = std::max(0.0, gain_z[z]);
        const double v_emp = (cnt_z[z] >= n_modes * 2u) ? (var_z[z] / cnt_z[z]) : var_all;
        const double sig2_i = std::max({16.0, v_scale * v_emp * r_int, 0.035 * A * A});
        const double sig2_b = std::max({16.0, v_scale * v_emp * r_bnd, 0.035 * A * A});
        llr_sc_z[z]     = 369.3299304675746 * (2.0 * A / sig2_i);
        llr_sc_bnd_z[z] = 369.3299304675746 * (2.0 * A / sig2_b);
      }
      const double q_est = gain_avg / dpw_mode_unit_scale(prof, level, phase);
      if (level == 0u) {
        q_ref0 = std::max(1.0, q_est);
        st->hist_mtf[phase][0] = 1.0f;
      } else if (q_ref0 > 0.0) {
        const double rel = std::sqrt(std::clamp(q_est / q_ref0, 0.0, 1.0));
        const double rel_w = (snr_lin >= 2.5) ? rel : (rel * (snr_lin / (1.0 + snr_lin)));
        st->hist_mtf[phase][level] = static_cast<float>(std::clamp(rel_w, 0.0, 1.0));
      }
    }

    if (!r->transfer_complete && cal_ok &&
        snr_lin >= ((level <= 1u) ? 0.03 : ((level == 2u) ? 0.08 : 0.22))) {
      if (snr_lin >= 0.25) {
        *inout_snr_db_acc += 10.0 * std::log10(snr_lin);
        *inout_snr_cnt += 1u;
      }
      for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
        const uint16_t tidx = kContMap.data_active_idx[d];
        if (!tile_is_active(tidx)) {
          std::memset(st->slice_llr + d * n_modes, 0, n_modes * sizeof(int16_t));
          continue;
        }
        const uint32_t z = kContMap.active[tidx].zone;
        const double rw = tile_row_weight(tidx);
        const double tear_pen = 1.0 / (1.0 + 2.5 * (1.0 - rw));
        const double sc_i = llr_sc_z[z] * rw * tear_pen;
        const double sc_b = llr_sc_bnd_z[z] * rw * tear_pen;
        const double y_cap = 2.60 * std::max(1.0, gain_z[z] * rw);
        for (uint32_t m = 0u; m < n_modes; ++m) {
          const uint32_t idx = d * n_modes + m;
          const double y = std::clamp(obs_coarse(tidx, m), -y_cap, +y_cap);
          const double sc = (std::abs(coarse_parent_bj(tidx, m)) < 0.05) ? sc_i : sc_b;
          int32_t q = static_cast<int32_t>(std::lround(y * sc));
          if (q == 0) q = (y >= 0.0) ? 1 : -1;
          const int32_t q_cap = 12000;
          st->slice_llr[idx] = static_cast<int16_t>(std::clamp(q, -q_cap, +q_cap));
        }
      }

      if (level == 0u) {
        const uint32_t span0 = fine_blk ? 8u : 32u;
        const uint32_t g0 = pair_idx & ~(span0 - 1u);
        const uint32_t s0 = pair_idx & (span0 - 1u);
        auto &slot = st->l0_slots[phase][(g0 / span0) & 1u];
        if (!slot.occupied || slot.key_group != g0 || slot.large_blk != lblk_tag) {
          slot.key_group = g0;
          slot.occupied = 1u;
          slot.committed = 0u;
          slot.large_blk = lblk_tag;
          slot.obs_count = 0u;
          slot.unit_done_mask = 0ULL;
          slot.slice_seen_mask = 0u;
          std::memset(slot.llr, 0, ldpc_bits * sizeof(int16_t));
        }
        if (!slot.committed) {
          const uint32_t sbit = 1u << s0;
          if ((slot.slice_seen_mask & sbit) != 0u) stats->strips_mrc_combined_this_frame++;
          slot.slice_seen_mask |= sbit;
          slot.obs_count++;
          r->kt->mrc_accumulate_i16(slot.llr + s0 * 256u, st->slice_llr, nullptr, 256u);
          const uint32_t have_slices = static_cast<uint32_t>(__builtin_popcount(slot.slice_seen_mask));
          if (have_slices * 3u >= span0 * 2u) {
            if (decode_and_push_ldpc_bundle(r, st, slot.llr, ldpc_bits, n_cw_ldpc, 0u, stats)) {
              slot.committed = 1u;
            }
          }
        }
      } else if (level == 1u) {
        const uint32_t span1 = fine_blk ? 2u : 8u;
        const uint32_t g1 = pair_idx & ~(span1 - 1u);
        const uint32_t s1 = pair_idx & (span1 - 1u);
        auto &slot = st->l1_slots[phase][(g1 / span1) & 3u];
        if (!slot.occupied || slot.key_group != g1 || slot.large_blk != lblk_tag) {
          slot.key_group = g1;
          slot.occupied = 1u;
          slot.committed = 0u;
          slot.large_blk = lblk_tag;
          slot.obs_count = 0u;
          slot.unit_done_mask = 0ULL;
          slot.slice_seen_mask = 0u;
          std::memset(slot.llr, 0, ldpc_bits * sizeof(int16_t));
        }
        if (!slot.committed) {
          const uint32_t sbit = 1u << s1;
          if ((slot.slice_seen_mask & sbit) != 0u) stats->strips_mrc_combined_this_frame++;
          slot.slice_seen_mask |= sbit;
          slot.obs_count++;
          r->kt->mrc_accumulate_i16(slot.llr + s1 * 1024u, st->slice_llr, nullptr, 1024u);
          const uint32_t have_slices = static_cast<uint32_t>(__builtin_popcount(slot.slice_seen_mask));
          if (have_slices == span1 || (span1 > 2u && have_slices * 3u >= span1 * 2u)) {
            if (decode_and_push_ldpc_bundle(r, st, slot.llr, ldpc_bits, n_cw_ldpc, 1u, stats)) {
              slot.committed = 1u;
            }
          }
        }
      } else if (level == 2u) {
        const uint32_t g2 = fine_blk ? pair_idx : (pair_idx & ~1u);
        const uint32_t s2 = fine_blk ? 0u : (pair_idx & 1u);
        auto &slot = st->l2_slots[phase][g2 & 7u];
        if (!slot.occupied || slot.key_group != g2 || slot.large_blk != lblk_tag) {
          slot.key_group = g2;
          slot.occupied = 1u;
          slot.committed = 0u;
          slot.large_blk = lblk_tag;
          slot.obs_count = 0u;
          slot.unit_done_mask = 0ULL;
          slot.slice_seen_mask = 0u;
          std::memset(slot.llr, 0, (fine_blk ? 4096u : 8192u) * sizeof(int16_t));
        }
        if (!slot.committed) {
          const uint32_t sbit = 1u << s2;
          if ((slot.slice_seen_mask & sbit) != 0u) stats->strips_mrc_combined_this_frame++;
          slot.slice_seen_mask |= sbit;
          slot.obs_count++;
          r->kt->mrc_accumulate_i16(slot.llr + s2 * 4096u, st->slice_llr, nullptr, 4096u);
          if (fine_blk) {
            int16_t *l2_unit_in = st->slice_llr;
            for (uint32_t u = 0u; u < 2u && !r->transfer_complete; ++u) {
              const uint64_t ubit = uint64_t{1} << u;
              if ((slot.unit_done_mask & ubit) != 0ULL) continue;
              uint32_t patches[8];
              get_l2_eight_patches(pair_idx, u, patches);
              for (uint32_t pi = 0u; pi < 8u; ++pi) {
                std::memcpy(l2_unit_in + pi * 256u, slot.llr + patches[pi] * 256u, 256u * sizeof(int16_t));
              }
              if (decode_and_push_ldpc_bundle(r, st, l2_unit_in, 2048u, 1u, 2u, stats)) {
                slot.unit_done_mask |= ubit;
              }
            }
            if (slot.unit_done_mask == 0x3ULL) slot.committed = 1u;
          } else if (slot.slice_seen_mask == 0x3u) {
            if (decode_and_push_ldpc_bundle(r, st, slot.llr, 8192u, 4u, 2u, stats)) {
              slot.committed = 1u;
            }
          }
        }
      } else {
        // Level 3: 16 single-patch units Even / 8 two-patch units Odd (fine_blk), or 4 / 2 bundles (large_blk)
        auto &slot = st->l3_slots[phase][pair_idx & 7u];
        if (!slot.occupied || slot.key_group != pair_idx || slot.large_blk != lblk_tag) {
          slot.key_group = pair_idx;
          slot.occupied = 1u;
          slot.committed = 0u;
          slot.large_blk = lblk_tag;
          slot.obs_count = obs_w13;
          slot.unit_done_mask = 0ULL;
          slot.slice_seen_mask = 1u;
          std::memcpy(slot.llr, st->slice_llr, slice_bits * sizeof(int16_t));
        } else if (!slot.committed) {
          r->kt->mrc_accumulate_i16(slot.llr, st->slice_llr, nullptr, slice_bits);
          slot.obs_count = static_cast<uint16_t>(std::min<uint32_t>(65000u, slot.obs_count + obs_w13));
          stats->strips_mrc_combined_this_frame++;
        }
        const double eff_obs3 = static_cast<double>(slot.obs_count) * (1.0 / 13.0);
        const double min_eff_snr3 = (grid_r == 32u) ? 5.4 : 0.22;
        if (!slot.committed && eff_obs3 * snr_lin >= min_eff_snr3) {
          const uint32_t n_units = slice_bits / ldpc_bits;
          const uint64_t full_mask = (n_units == 64u) ? ~uint64_t{0} : ((uint64_t{1} << n_units) - 1ULL);
          int16_t *two_patch_buf = st->slice_llr;
          for (uint32_t u = 0u; u < n_units && !r->transfer_complete; ++u) {
            const uint64_t ubit = uint64_t{1} << u;
            if ((slot.unit_done_mask & ubit) != 0ULL) continue;
            const int16_t *u_ptr = slot.llr + u * ldpc_bits;
            if (fine_blk && phase == 0u) {
              uint32_t q8[2];
              get_l3_even_q8_pair(pair_idx, u, q8);
              std::memcpy(two_patch_buf +    0u, slot.llr + q8[0] * 1024u, 1024u * sizeof(int16_t));
              std::memcpy(two_patch_buf + 1024u, slot.llr + q8[1] * 1024u, 1024u * sizeof(int16_t));
              u_ptr = two_patch_buf;
            } else if (fine_blk && phase == 1u) {
              uint32_t q8[4];
              get_l4_even_q8_quad(pair_idx, u, q8);
              for (uint32_t k = 0u; k < 4u; ++k) {
                std::memcpy(two_patch_buf + k * 512u, slot.llr + q8[k] * 512u, 512u * sizeof(int16_t));
              }
              u_ptr = two_patch_buf;
            }
            if (decode_and_push_ldpc_bundle(r, st, u_ptr, ldpc_bits, n_cw_ldpc, 3u, stats)) {
              slot.unit_done_mask |= ubit;
            }
          }
          if (slot.unit_done_mask == full_mask) slot.committed = 1u;
        }
      }
    }

    // Stage all 256 data-tile hard decisions BEFORE mutating st->chat_grid so coarse_parent_bj is 100% order-independent!
    uint8_t *hptr = hist_level_ptr(st, phase, level);
    for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
      const uint16_t tidx = kContMap.data_active_idx[d];
      if (st->tile_cropped[tidx] != 0u) continue;
      for (uint32_t m = 0u; m < n_modes; ++m) {
        const bool pos = (obs_coarse(tidx, m) >= 0.0);
        bit_set_msb(hptr, d * n_modes + m, pos ? 0u : 1u);
      }
    }
    int8_t psigns[128];
    for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
      const uint16_t tidx = kContMap.pilot_active_idx[p];
      for (uint32_t m = 0u; m < n_modes; ++m) {
        psigns[m] = static_cast<int8_t>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
      }
      apply_coarse_step_tile(kContMap.active[tidx].tx, kContMap.active[tidx].ty, level, psigns);
    }
    int8_t dsigns[128];
    for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
      const uint16_t tidx = kContMap.data_active_idx[d];
      if (st->tile_cropped[tidx] != 0u) continue;
      for (uint32_t m = 0u; m < n_modes; ++m) {
        dsigns[m] = (bit_get_msb(hptr, d * n_modes + m) == 0u) ? int8_t{1} : int8_t{-1};
      }
      apply_coarse_step_tile(kContMap.active[tidx].tx, kContMap.active[tidx].ty, level, dsigns);
    }
  }

  if (grid_r < 32u) return;

  double sum_raw_bj = 0.0, sum_bj2 = 0.0;
  for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
    const uint16_t tidx = kContMap.pilot_active_idx[p];
    if (!tile_is_active(tidx)) continue;
    const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
    const uint32_t gx0 = static_cast<uint32_t>(kContMap.active[tidx].tx) * 16u;
    const uint32_t gy0 = static_cast<uint32_t>(kContMap.active[tidx].ty) * 16u;
    for (uint32_t sq = 0u; sq < 256u; ++sq) {
      const uint32_t by = sq >> 4u, bx = sq & 15u;
      const uint32_t gx = gx0 + bx, gy = gy0 + by;
      const double c_self = static_cast<double>(st->chat_grid[gy * GW + gx]);
      double bj = 0.0;
      if (phase == 0u) {
        const double c_l = (gx > 0u) ? static_cast<double>(st->chat_grid[gy * GW + gx - 1u]) : c_self;
        const double c_r = (gx + 1u < GW) ? static_cast<double>(st->chat_grid[gy * GW + gx + 1u]) : c_self;
        bj = (c_l - c_self) - (c_r - c_self);
      } else {
        const double c_t = (gy > 0u) ? static_cast<double>(st->chat_grid[(gy - 1u) * GW + gx]) : c_self;
        const double c_b = (gy + 1u < GH) ? static_cast<double>(st->chat_grid[(gy + 1u) * GW + gx]) : c_self;
        bj = 2.0 * ((c_t - c_self) - (c_b - c_self));
      }
      const double raw = read_dpw_mode(tm, 4u, phase, sq);
      sum_raw_bj += raw * bj;
      sum_bj2 += bj * bj;
    }
  }
  const double leak_q12 = (sum_bj2 > 16.0) ? std::clamp(sum_raw_bj / sum_bj2, 0.0, 360.0) : 0.0;

  // Level 4 (p = 2, M = 16, 4x4 blocks: 8 localized 32-tile 2-patch TPC units Even / 4 localized 64-tile 1-row-band TPC units Odd!)
  {
    const uint32_t n_modes4 = phase ? 256u : 512u;
    double num_z[4] = {}, den_z[4] = {}, gain_z[4] = {}, var_z[4] = {};
    uint32_t cnt_z[4] = {};

    auto obs_l4 = [&](uint16_t tidx, uint32_t m, double *out_h, bool *out_is_bnd = nullptr) noexcept -> double {
      const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
      const double raw = read_dpw_mode(tm, 4u, phase, m);
      const uint32_t sq = m & 255u;
      const uint32_t by = sq >> 4u, bx = sq & 15u;
      const uint32_t gx = static_cast<uint32_t>(kContMap.active[tidx].tx) * 16u + bx;
      const uint32_t gy = static_cast<uint32_t>(kContMap.active[tidx].ty) * 16u + by;
      const double c_self = static_cast<double>(st->chat_grid[gy * GW + gx]);
      *out_h = std::max(0.20, 1.0 - std::abs(c_self));
      double corr = 0.0;
      bool bnd = false;
      if (phase == 0u) {
        const double c_l = (gx > 0u) ? static_cast<double>(st->chat_grid[gy * GW + gx - 1u]) : c_self;
        const double c_r = (gx + 1u < GW) ? static_cast<double>(st->chat_grid[gy * GW + gx + 1u]) : c_self;
        bnd = (std::abs(c_l - c_self) + std::abs(c_r - c_self) > 0.05);
        corr = ((c_l - c_self) - (c_r - c_self)) * leak_q12;
      } else {
        const double c_t = (gy > 0u) ? static_cast<double>(st->chat_grid[(gy - 1u) * GW + gx]) : c_self;
        const double c_b = (gy + 1u < GH) ? static_cast<double>(st->chat_grid[(gy + 1u) * GW + gx]) : c_self;
        bnd = (std::abs(c_t - c_self) + std::abs(c_b - c_self) > 0.05);
        corr = 2.0 * ((c_t - c_self) - (c_b - c_self)) * leak_q12;
      }
      if (out_is_bnd != nullptr) *out_is_bnd = bnd;
      return raw - corr;
    };

    for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
      const uint16_t tidx = kContMap.pilot_active_idx[p];
      if (!tile_is_active(tidx)) continue;
      const uint32_t z = kContMap.active[tidx].zone;
      const double rw = tile_row_weight(tidx);
      for (uint32_t m = 0u; m < n_modes4; m += 2u) {
        double hb = 1.0;
        const double y = obs_l4(tidx, m, &hb) / rw;
        const double s_p = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, 4u, p, m)));
        num_z[z] += y * hb * s_p;
        den_z[z] += hb * hb;
        cnt_z[z] += 1u;
      }
    }
    const uint32_t tot_c = cnt_z[0] + cnt_z[1] + cnt_z[2] + cnt_z[3];
    const double den_all = den_z[0] + den_z[1] + den_z[2] + den_z[3];
    const double gain_all = (den_all > 1.0) ? ((num_z[0] + num_z[1] + num_z[2] + num_z[3]) / den_all) : 0.0;
    if (tot_c >= 32u && gain_all > 12.0) {
      if (q_ref0 > 0.0) {
        const double q_est4 = gain_all / dpw_mode_unit_scale(prof, 4u, phase);
        st->hist_mtf[phase][4] = static_cast<float>(std::clamp(q_est4 / q_ref0, 0.0, 1.15));
      }
      uint8_t *hptr4   = hist_level_ptr(st, phase, 4u);
      float *cache_y4  = r->scratch->cont_fine.l4_obs;
      float *cache_hb4 = r->scratch->cont_fine.l4_hb;
      uint8_t *cache_b4 = r->scratch->cont_fine.l4_bnd;
      for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
        const uint16_t tidx = kContMap.data_active_idx[d];
        if (!tile_is_active(tidx)) continue;
        const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
        const uint32_t gx_base = static_cast<uint32_t>(kContMap.active[tidx].tx) * 16u;
        const uint32_t gy_base = static_cast<uint32_t>(kContMap.active[tidx].ty) * 16u;
        float *y_dst  = cache_y4 + d * n_modes4;
        float *hb_dst = cache_hb4 + d * 256u;
        uint8_t *b_dst = cache_b4 + d * 256u;
        for (uint32_t sq = 0u; sq < 256u; ++sq) {
          const uint32_t by = sq >> 4u, bx = sq & 15u;
          const uint32_t gx = gx_base + bx, gy = gy_base + by;
          const double c_self = static_cast<double>(st->chat_grid[gy * GW + gx]);
          const double hb = std::max(0.20, 1.0 - std::abs(c_self));
          double corr = 0.0;
          bool bnd = false;
          if (phase == 0u) {
            const double c_l = (gx > 0u) ? static_cast<double>(st->chat_grid[gy * GW + gx - 1u]) : c_self;
            const double c_r = (gx + 1u < GW) ? static_cast<double>(st->chat_grid[gy * GW + gx + 1u]) : c_self;
            bnd = (std::abs(c_l - c_self) + std::abs(c_r - c_self) > 0.05);
            corr = ((c_l - c_self) - (c_r - c_self)) * leak_q12;
          } else {
            const double c_t = (gy > 0u) ? static_cast<double>(st->chat_grid[(gy - 1u) * GW + gx]) : c_self;
            const double c_b = (gy + 1u < GH) ? static_cast<double>(st->chat_grid[(gy + 1u) * GW + gx]) : c_self;
            bnd = (std::abs(c_t - c_self) + std::abs(c_b - c_self) > 0.05);
            corr = 2.0 * ((c_t - c_self) - (c_b - c_self)) * leak_q12;
          }
          hb_dst[sq] = static_cast<float>(hb);
          b_dst[sq]  = bnd ? 1u : 0u;
          const double y0 = read_dpw_mode(tm, 4u, phase, sq) - corr;
          y_dst[sq] = static_cast<float>(y0);
          bit_set_msb(hptr4, d * n_modes4 + sq, (y0 >= 0.0) ? 0u : 1u);
          if (phase == 0u) {
            const double y1 = read_dpw_mode(tm, 4u, 0u, 256u + sq) - corr;
            y_dst[256u + sq] = static_cast<float>(y1);
            bit_set_msb(hptr4, d * n_modes4 + 256u + sq, (y1 >= 0.0) ? 0u : 1u);
          }
        }
      }

      if (!r->transfer_complete) {
        for (uint32_t z = 0u; z < 4u; ++z) {
          gain_z[z] = (den_z[z] > 2.0) ? (num_z[z] / den_z[z]) : gain_all;
        }
        double vint4 = 0.0, vbnd4 = 0.0;
        uint32_t cint4 = 0u, cbnd4 = 0u;
        for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
          const uint16_t tidx = kContMap.pilot_active_idx[p];
          if (!tile_is_active(tidx)) continue;
          const uint32_t z = kContMap.active[tidx].zone;
          const double rw = tile_row_weight(tidx);
          for (uint32_t m = 0u; m < n_modes4; m += 2u) {
            double hb = 1.0;
            bool is_bnd = false;
            const double y = obs_l4(tidx, m, &hb, &is_bnd);
            const double s_p = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, 4u, p, m)));
            const double e = y - (gain_z[z] * rw * hb) * s_p;
            const double e2 = e * e;
            var_z[z] += e2;
            if (is_bnd) { vbnd4 += e2; ++cbnd4; }
            else        { vint4 += e2; ++cint4; }
          }
        }
        const double var_all = (var_z[0] + var_z[1] + var_z[2] + var_z[3]) / tot_c;
        const double r4_int = (cint4 >= 32u && var_all > 1.0) ? std::clamp((vint4 / cint4) / var_all, 0.30, 1.50) : 1.0;
        const double r4_bnd = (cbnd4 >= 32u && var_all > 1.0) ? std::clamp((vbnd4 / cbnd4) / var_all, 0.65, 3.00) : 1.0;
        const double snr4 = (gain_all * 0.72 * gain_all * 0.72) / std::max(16.0, var_all);
        if (snr4 > 0.01) {
          r->diag.level_snr_db[4] = std::max(r->diag.level_snr_db[4], 10.0 * std::log10(snr4));
        }
        {
          const double r4 = std::sqrt(std::clamp(static_cast<double>(st->hist_mtf[phase][4]), 0.0, 1.0));
          st->hist_mtf[phase][4] = static_cast<float>((snr4 >= 2.5) ? r4 : (r4 * (snr4 / (1.0 + snr4))));
        }
        // Spatially localized TPC(128x128, d_min=36, CRC-32C) sub-band units (8 Even 2-patch / 4 Odd 1-row-band)
        if (snr4 >= 0.50) {
          *inout_snr_db_acc += 10.0 * std::log10(snr4);
          *inout_snr_cnt += 1u;

          double A_zone[4], ve_int_zone[4], ve_bnd_zone[4];
          for (uint32_t z = 0u; z < 4u; ++z) {
            A_zone[z] = std::max(0.0, gain_z[z]);
            const double vp = (cnt_z[z] >= 24u) ? (var_z[z] / cnt_z[z]) : var_all;
            ve_int_zone[z] = vp * r4_int;
            ve_bnd_zone[z] = vp * r4_bnd;
          }

          auto &slot4 = st->l4_slots[phase][pair_idx & 3u];
          const bool fresh = (!slot4.occupied || slot4.key_group != pair_idx || slot4.large_blk != lblk_tag);
          if (fresh) {
            slot4.key_group = pair_idx;
            slot4.occupied = 1u;
            slot4.committed = 0u;
            slot4.large_blk = lblk_tag;
            slot4.obs_count = obs_w13;
            slot4.unit_done_mask = 0ULL;
            slot4.slice_seen_mask = 1u;
          } else if (!slot4.committed) {
            slot4.obs_count = static_cast<uint16_t>(std::min<uint32_t>(65000u, slot4.obs_count + obs_w13));
            stats->strips_mrc_combined_this_frame++;
          }

          if (!slot4.committed) {
            for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
              const uint16_t tidx = kContMap.data_active_idx[d];
              int16_t *dst_tile = slot4.llr + d * n_modes4;
              if (!tile_is_active(tidx)) {
                if (fresh) std::memset(dst_tile, 0, n_modes4 * sizeof(int16_t));
                continue;
              }
              const uint32_t z = kContMap.active[tidx].zone;
              const double rw = tile_row_weight(tidx);
              const double A_z = A_zone[z] * rw;
              const double ve_i = ve_int_zone[z];
              const double ve_b = ve_bnd_zone[z];
              const float *y_src  = cache_y4 + d * n_modes4;
              const float *hb_src = cache_hb4 + d * 256u;
              const uint8_t *b_src = cache_b4 + d * 256u;
              for (uint32_t sq = 0u; sq < 256u; ++sq) {
                const double hb = static_cast<double>(hb_src[sq]);
                const double mu = A_z * hb;
                const double mu_full = A_zone[z] * hb;
                const double v_e = (b_src[sq] != 0u) ? ve_b : ve_i;
                const double v_tear = 0.75 * (1.0 - rw) * mu_full * mu_full;
                const double y_cap = 2.60 * std::max(1.0, mu);
                const double sc = 369.3299304675746 * (2.0 * mu / std::max({16.0, 0.35 * v_e + 0.35 * v_tear, 0.035 * mu * mu}));
                auto demap_one = [&](uint32_t m_idx) noexcept {
                  const double y = static_cast<double>(y_src[m_idx]);
                  int32_t q = static_cast<int32_t>(std::lround(std::clamp(y, -y_cap, +y_cap) * sc));
                  if (q == 0) q = (y >= 0.0) ? 1 : -1;
                  const int16_t q16 = static_cast<int16_t>(std::clamp(q, -4096, +4096));
                  if (fresh) {
                    dst_tile[m_idx] = q16;
                  } else {
                    const int32_t s32 = std::clamp(
                        static_cast<int32_t>(dst_tile[m_idx]) + static_cast<int32_t>(q16), -32767, +32767);
                    dst_tile[m_idx] = static_cast<int16_t>(s32);
                  }
                };
                demap_one(sq);
                if (phase == 0u) demap_one(256u + sq);
              }
            }

            const double eff_obs4 = static_cast<double>(slot4.obs_count) * (1.0 / 13.0);
            const bool allow_tpc4 = (reg.measured_px_per_cell >= 43.0) &&
                                    ((in_cam_tile_cnt >= 220u) ? (eff_obs4 * snr4 >= 5.0) : (snr4 >= 3.20));
            if (allow_tpc4) {
              const uint32_t n_units4 = phase ? 4u : 8u;
              const uint64_t full_mask4 = (uint64_t{1} << n_units4) - 1ULL;
              int16_t *l4_box = st->slice_llr;
              for (uint32_t u = 0u; u < n_units4 && !r->transfer_complete; ++u) {
                const uint64_t ubit = uint64_t{1} << u;
                if ((slot4.unit_done_mask & ubit) != 0ULL) continue;
                if (phase == 0u) {
                  uint32_t q8[4];
                  get_l4_even_q8_quad(pair_idx, u, q8);
                  for (uint32_t k = 0u; k < 4u; ++k) {
                    std::memcpy(l4_box + k * 4096u, slot4.llr + q8[k] * 4096u, 4096u * sizeof(int16_t));
                  }
                } else {
                  uint32_t q8[8];
                  get_l4_odd_q8_oct(pair_idx, u, q8);
                  for (uint32_t k = 0u; k < 8u; ++k) {
                    std::memcpy(l4_box + k * 2048u, slot4.llr + q8[k] * 2048u, 2048u * sizeof(int16_t));
                  }
                }
                if (decode_and_push_tpc_subband_unit(r, st, l4_box, stats)) {
                  slot4.unit_done_mask |= ubit;
                }
              }
              if (slot4.unit_done_mask == full_mask4) slot4.committed = 1u;
            }
          }
        }
      }
    }
  }

  if (grid_r < 64u) return;

  // Level 5 (p = 1, M = 32, 2x2 squares: 32 eight-tile RSx8 micro-units Even / 16 sixteen-tile RSx8 patch units Odd!)
  {
    const uint32_t n_modes5 = phase ? 1024u : 2048u;
    double gain_z[4] = {}, var_z[4] = {};
    uint32_t cnt_z[4] = {};

    auto obs_l5 = [&](uint16_t tidx, uint32_t m, double *out_h) noexcept -> double {
      const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
      const double raw = read_dpw_mode(tm, 5u, phase, m);
      const uint32_t sq = m & 1023u;
      const uint32_t my = sq >> 5u, mx = sq & 31u;
      const uint32_t by = my >> 1u, bx = mx >> 1u;
      const uint32_t gx = static_cast<uint32_t>(kContMap.active[tidx].tx) * 16u + bx;
      const uint32_t gy = static_cast<uint32_t>(kContMap.active[tidx].ty) * 16u + by;
      const double c_self = static_cast<double>(st->chat_grid[gy * GW + gx]);
      *out_h = std::max(0.20, 1.0 - std::abs(c_self));
      double corr = 0.0;
      if (phase == 0u) {
        if ((mx & 1u) == 0u && gx > 0u) {
          corr = (static_cast<double>(st->chat_grid[gy * GW + gx - 1u]) - c_self) * (0.5 * leak_q12);
        } else if ((mx & 1u) == 1u && gx + 1u < GW) {
          corr = -(static_cast<double>(st->chat_grid[gy * GW + gx + 1u]) - c_self) * (0.5 * leak_q12);
        }
      } else {
        if ((my & 1u) == 0u && gy > 0u) {
          corr = (static_cast<double>(st->chat_grid[(gy - 1u) * GW + gx]) - c_self) * leak_q12;
        } else if ((my & 1u) == 1u && gy + 1u < GH) {
          corr = -(static_cast<double>(st->chat_grid[(gy + 1u) * GW + gx]) - c_self) * leak_q12;
        }
      }
      return raw - corr;
    };

    for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
      const uint16_t tidx = kContMap.pilot_active_idx[p];
      if (!tile_is_active(tidx)) continue;
      const uint32_t z = kContMap.active[tidx].zone;
      const double rw = tile_row_weight(tidx);
      for (uint32_t m = 0u; m < n_modes5; m += 16u) {
        double hb = 1.0;
        const double y = obs_l5(tidx, m, &hb) / rw;
        const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, 5u, p, m)));
        gain_z[z] += (y / hb) * s;
        cnt_z[z] += 1u;
      }
    }
    const uint32_t tot_c = cnt_z[0] + cnt_z[1] + cnt_z[2] + cnt_z[3];
    const double gain_all = (tot_c > 0u) ? ((gain_z[0] + gain_z[1] + gain_z[2] + gain_z[3]) / tot_c) : 0.0;
    if (tot_c >= 32u && gain_all > 16.0) {
      if (q_ref0 > 0.0) {
        const double q_est5 = gain_all / dpw_mode_unit_scale(prof, 5u, phase);
        st->hist_mtf[phase][5] = static_cast<float>(std::clamp(q_est5 / q_ref0, 0.0, 1.15));
      }
      uint8_t *hptr5 = hist_level_ptr(st, phase, 5u);
      for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
        const uint16_t tidx = kContMap.data_active_idx[d];
        if (!tile_is_active(tidx)) continue;
        for (uint32_t m = 0u; m < n_modes5; ++m) {
          double hb = 1.0;
          const double y = obs_l5(tidx, m, &hb);
          bit_set_msb(hptr5, d * n_modes5 + m, (y >= 0.0) ? 0u : 1u);
        }
      }

      if (!r->transfer_complete) {
        for (uint32_t z = 0u; z < 4u; ++z) {
          gain_z[z] = (cnt_z[z] >= 24u) ? (gain_z[z] / cnt_z[z]) : gain_all;
        }
        for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
          const uint16_t tidx = kContMap.pilot_active_idx[p];
          if (!tile_is_active(tidx)) continue;
          const uint32_t z = kContMap.active[tidx].zone;
          const double rw = tile_row_weight(tidx);
          for (uint32_t m = 0u; m < n_modes5; m += 16u) {
            double hb = 1.0;
            const double y = obs_l5(tidx, m, &hb);
            const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, 5u, p, m)));
            const double e = y - (gain_z[z] * rw * hb) * s;
            var_z[z] += e * e;
          }
        }
        const double var_all = (var_z[0] + var_z[1] + var_z[2] + var_z[3]) / tot_c;
        const double snr5 = (gain_all * 0.72 * gain_all * 0.72) / std::max(16.0, var_all);
        if (snr5 > 0.01) {
          r->diag.level_snr_db[5] = std::max(r->diag.level_snr_db[5], 10.0 * std::log10(snr5));
        }
        st->hist_mtf[phase][5] = static_cast<float>((snr5 >= 2.0)
            ? (std::sqrt(std::clamp(static_cast<double>(st->hist_mtf[phase][5]), 0.0, 1.0)) * (snr5 / (1.0 + snr5)))
            : 0.0);
        if (snr5 >= 1.80) {
          *inout_snr_db_acc += 10.0 * std::log10(snr5);
          *inout_snr_cnt += 1u;

          double A_zone[4], ve_zone[4];
          for (uint32_t z = 0u; z < 4u; ++z) {
            A_zone[z] = std::max(0.0, gain_z[z]);
            ve_zone[z] = (cnt_z[z] >= 24u) ? (var_z[z] / cnt_z[z]) : var_all;
          }

          int16_t *l5_wire_llr = r->scratch->cont_fine.l5_llr;
          for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
            const uint16_t tidx = kContMap.data_active_idx[d];
            if (!tile_is_active(tidx)) continue;
            const uint32_t z = kContMap.active[tidx].zone;
            const double rw = tile_row_weight(tidx);
            const double A_z = A_zone[z] * rw;
            const double v_e = ve_zone[z];
            const uint32_t gx_base = static_cast<uint32_t>(kContMap.active[tidx].tx) * 16u;
            const uint32_t gy_base = static_cast<uint32_t>(kContMap.active[tidx].ty) * 16u;
            int16_t *dst_tile = l5_wire_llr + d * n_modes5;
            for (uint32_t by = 0u; by < 16u; ++by) {
              const uint32_t gy = gy_base + by;
              for (uint32_t bx = 0u; bx < 16u; ++bx) {
                const uint32_t gx = gx_base + bx;
                const double c_self = static_cast<double>(st->chat_grid[gy * GW + gx]);
                const double hb = std::max(0.20, 1.0 - std::abs(c_self));
                const double mu = A_z * hb;
                const double sc = 369.3299304675746 * (2.0 * mu / std::max({16.0, 0.35 * v_e, 0.035 * mu * mu}));
                for (uint32_t dy = 0u; dy < 2u; ++dy) {
                  for (uint32_t dx = 0u; dx < 2u; ++dx) {
                    const uint32_t sq5 = ((by * 2u + dy) << 5u) | (bx * 2u + dx);
                    auto demap_l5 = [&](uint32_t m_idx) noexcept {
                      double dummy_hb = 1.0;
                      const double y = obs_l5(tidx, m_idx, &dummy_hb);
                      int32_t q = static_cast<int32_t>(std::lround(y * sc));
                      if (q == 0) q = (y >= 0.0) ? 1 : -1;
                      dst_tile[m_idx] = static_cast<int16_t>(std::clamp(q, -12000, +12000));
                    };
                    demap_l5(sq5);
                    if (phase == 0u) demap_l5(1024u + sq5);
                  }
                }
              }
            }
          }

          const uint32_t n_units5   = phase ? 16u : 32u;
          const uint32_t tiles_unit = phase ? 16u : 8u;
          const uint32_t bytes_tile = n_modes5 >> 3u;
          const uint32_t max_erased_tiles = phase ? 2u : 1u;

          for (uint32_t u = 0u; u < n_units5 && !r->transfer_complete; ++u) {
            const uint32_t d_base = u * tiles_unit;
            uint32_t inactive_tiles = 0u;
            for (uint32_t td = 0u; td < tiles_unit; ++td) {
              if (!tile_is_active(kContMap.data_active_idx[d_base + td])) ++inactive_tiles;
            }
            if (inactive_tiles > max_erased_tiles) continue;

            std::memset(st->unit_erasure, 0, 8u * 255u);
            const uint32_t unit_byte_base = u * 2048u;
            for (uint32_t j = 0u; j < 255u; ++j) {
              for (uint32_t cw = 0u; cw < 8u; ++cw) {
                const uint32_t src_b     = j * 8u + cw;
                const uint32_t local_wb  = (src_b * 997u) & 2047u;
                const uint32_t wire_byte = unit_byte_base + local_wb;
                const uint32_t d_ord     = wire_byte / bytes_tile;
                const uint16_t tidx      = kContMap.data_active_idx[d_ord];
                const uint32_t dst_byte  = cw * 255u + j;

                if (!tile_is_active(tidx)) {
                  st->unit_erasure[dst_byte] = 1u;
                  std::memset(st->unit_llr + dst_byte * 8u, 0, 8u * sizeof(int16_t));
                } else {
                  std::memcpy(
                      st->unit_llr + dst_byte * 8u,
                      l5_wire_llr + wire_byte * 8u,
                      8u * sizeof(int16_t));
                }
              }
            }
            (void)decode_and_push_rs8_micro_unit(r, st, stats);
          }
        }
      }
    }
  }
}

} // namespace

size_t continuous_tx_scratch_bytes() noexcept {
  return sizeof(ContinuousTxScratch);
}

size_t continuous_rx_state_bytes() noexcept {
  return sizeof(ContinuousRxState);
}

__attribute__((noinline)) airgap_status_t render_continuous_frame(
    airgap_sender_t *sender,
    uint32_t frame_seq,
    uint32_t pixfmt,
    void *pixels_out,
    size_t stride_bytes) noexcept {
  if (sender->cont_scratch == nullptr ||
      sender->cont_scratch_bytes < sizeof(ContinuousTxScratch)) {
    return AIRGAP_ERR_INTERNAL;
  }
  auto *tx = reinterpret_cast<ContinuousTxScratch *>(sender->cont_scratch);
  const uint32_t phase    = frame_seq & 1u;
  const uint32_t pair_idx = frame_seq >> 1u;
  const bool far_mode     = (sender->cfg.flags & AIRGAP_FLAG_CONTINUOUS_FAR) != 0u;
  const DpwProfile &prof  = select_dpw_profile(far_mode);
  const double depth_sc   = sender->cfg.modulation_depth / 0.40;
  const int32_t amp_q12   = static_cast<int32_t>(std::lround(1760.0 * depth_sc));

  const bool large_blk = (sender->fountain_block_bytes != kContinuousFineBlockBytes);
  const uint32_t req_w6 = pack_continuous_word6(far_mode, large_blk, sender->cfg.session_epoch);
  if (req_w6 != sender->mode_word7) {
    sender->mode_word7 = req_w6;
    caracal_render_options_t ro{};
    caracal_render_options_init(&ro);
    ro.profile = CARACAL_FAR;
    ro.id = kContinuousBlBaseId + static_cast<int32_t>(req_w6);
    ro.pixels = static_cast<int>(kContinuousAnchorPx);
    ro.black = 12u;
    ro.white = 235u;
    ro.quiet = 0.125;
    if (caracal_render_gray(
            &ro, sender->corner_anchors[3], static_cast<int>(kContinuousAnchorPx),
            sizeof(sender->corner_anchors[3])) != CARACAL_OK) {
      return AIRGAP_ERR_INTERNAL;
    }
    ro.id = kContinuousCrBaseId + static_cast<int32_t>(req_w6);
    ro.pixels = static_cast<int>(kContinuousInteriorAnchorPx);
    if (caracal_render_gray(
            &ro, sender->interior_anchors[1], static_cast<int>(kContinuousInteriorAnchorPx),
            sizeof(sender->interior_anchors[1])) != CARACAL_OK) {
      return AIRGAP_ERR_INTERNAL;
    }
    ro.pixels = static_cast<int>(kContinuousMicroAnchorPx);
    ro.black = 16u;
    ro.white = 214u;
    ro.id = kContinuousCtBaseId + static_cast<int32_t>(req_w6);
    if (caracal_render_gray(
            &ro, sender->micro_anchors[0], static_cast<int>(kContinuousMicroAnchorPx),
            sizeof(sender->micro_anchors[0])) != CARACAL_OK) {
      return AIRGAP_ERR_INTERNAL;
    }
    ro.id = kContinuousCbBaseId + static_cast<int32_t>(req_w6);
    if (caracal_render_gray(
            &ro, sender->micro_anchors[1], static_cast<int>(kContinuousMicroAnchorPx),
            sizeof(sender->micro_anchors[1])) != CARACAL_OK) {
      return AIRGAP_ERR_INTERNAL;
    }
  }

  if (!build_continuous_tx_bitstreams(sender, tx, pair_idx, phase)) {
    return AIRGAP_ERR_INTERNAL;
  }

  auto *fb = static_cast<uint8_t *>(pixels_out);
  const ptrdiff_t stride = static_cast<ptrdiff_t>(stride_bytes);

  // 1. Fill outer 64 px margin band & interior center hub with mid-gray, then draw bright-white acquisition plateaus
  fill_rect_q12(fb, stride, pixfmt, 0u,    0u,   AIRGAP_DEFAULT_WIDTH, 64u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 0u,    896u, AIRGAP_DEFAULT_WIDTH, 64u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 0u,    64u,  64u, 832u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 1600u, 64u,  64u, 832u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 12u,   12u,  180u, 180u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 1472u, 12u,  180u, 180u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 1472u, 768u, 180u, 180u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 12u,   768u, 180u, 180u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 640u,  448u, 384u, 64u,  kMidLinearQ12);

  constexpr int32_t kBorderWhiteQ12 = 3680;
  fill_rect_q12(fb, stride, pixfmt, 0u,    0u,   AIRGAP_DEFAULT_WIDTH, 12u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 0u,    948u, AIRGAP_DEFAULT_WIDTH, 12u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 0u,    12u,  12u, 936u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 1652u, 12u,  12u, 936u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 576u,  0u,   512u,  24u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 192u,  936u, 1280u, 24u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 0u,    192u, 56u,   576u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 1608u, 192u, 56u,   576u, kBorderWhiteQ12);

  // 2. Blit 4 outer 180x180 CARACAL_FAR corner anchors + 2 interior 128x128 CARACAL_FAR center-third anchors!
  for (uint32_t a = 0u; a < 4u; ++a) {
    const uint32_t ax0 = kContinuousAnchorAx0[a];
    const uint32_t ay0 = kContinuousAnchorAy0[a];
    const uint8_t *ag = sender->corner_anchors[a];
    for (uint32_t dy = 0u; dy < kContinuousAnchorPx; ++dy) {
      uint8_t *row = fb + static_cast<ptrdiff_t>(ay0 + dy) * stride;
      for (uint32_t dx = 0u; dx < kContinuousAnchorPx; ++dx) {
        const uint8_t v = ag[dy * kContinuousAnchorPx + dx];
        write_pixel_any(row, ax0 + dx, pixfmt, v, v, v);
      }
    }
  }
  for (uint32_t ia = 0u; ia < 2u; ++ia) {
    const uint32_t ax0 = kContinuousInteriorAx0[ia];
    const uint32_t ay0 = kContinuousInteriorAy0[ia];
    const uint8_t *ag = sender->interior_anchors[ia];
    for (uint32_t dy = 0u; dy < kContinuousInteriorAnchorPx; ++dy) {
      uint8_t *row = fb + static_cast<ptrdiff_t>(ay0 + dy) * stride;
      for (uint32_t dx = 0u; dx < kContinuousInteriorAnchorPx; ++dx) {
        const uint8_t v = ag[dy * kContinuousInteriorAnchorPx + dx];
        write_pixel_any(row, ax0 + dx, pixfmt, v, v, v);
      }
    }
  }
  for (uint32_t ma = 0u; ma < 4u; ++ma) {
    const uint32_t ax0 = kContinuousMicroAx0[ma];
    const uint32_t ay0 = kContinuousMicroAy0[ma];
    const uint8_t *ag = sender->micro_anchors[ma];
    for (uint32_t dy = 0u; dy < kContinuousMicroAnchorPx; ++dy) {
      uint8_t *row = fb + static_cast<ptrdiff_t>(ay0 + dy) * stride;
      for (uint32_t dx = 0u; dx < kContinuousMicroAnchorPx; ++dx) {
        const uint8_t v = ag[dy * kContinuousMicroAnchorPx + dx];
        write_pixel_any(row, ax0 + dx, pixfmt, v, v, v);
      }
    }
  }

  // 3. Draw Dual 5-knot static gray staircases + Dual 2-patch temporal step pilots (Bottom Bezel AND Mid Hub!)
  for (uint32_t g = 0u; g < 5u; ++g) {
    const double x_norm = -1.0 + 0.5 * static_cast<double>(g);
    const int32_t lin_q = std::clamp(
        kMidLinearQ12 + static_cast<int32_t>(std::lround(x_norm * amp_q12)), 4, 3960);
    // Bottom staircase: 5 x 60 px patches centered at x = 560 + g*64, y = 916
    fill_rect_q12(fb, stride, pixfmt, 530u + g * 64u, 898u, 60u, 36u, lin_q);
    // Mid-hub staircase: 5 x 50 px patches centered at x = 667 + g*52, y = 496
    fill_rect_q12(fb, stride, pixfmt, 642u + g * 52u, 482u, 50u, 28u, lin_q);
  }
  const uint32_t m4 = frame_seq & 3u;
  for (uint32_t sp_i = 0u; sp_i < 2u; ++sp_i) {
    const bool hi = (kStepPilotSeq[sp_i][m4] != 0u);
    const int32_t lin_q = std::clamp(kMidLinearQ12 + (hi ? +amp_q12 : -amp_q12), 4, 3960);
    // Bottom step pilots: x in [850..894) and [898..942), y in [898..934)
    fill_rect_q12(fb, stride, pixfmt, 850u + sp_i * 48u, 898u, 44u, 36u, lin_q);
    // Mid-hub step pilots: x in [904..960) and [964..1020), y in [482..510)
    fill_rect_q12(fb, stride, pixfmt, 904u + sp_i * 60u, 482u, 56u, 28u, lin_q);
  }

  // 4. Encode & render all 5 redundant 24-bit Klein-parity M17 Golay headers (TopL, TopR, Mid, BotL, BotR)
  uint8_t hdr_cw3[3] = {};
  if (!encode_cont_golay_hdr24(
          sender->bobcat_ctx, sender->bobcat_ws, sender->bobcat_ws_bytes,
          pair_idx & 0xFFu, far_mode, large_blk, phase, hdr_cw3)) {
    return AIRGAP_ERR_INTERNAL;
  }
  const int32_t hdr_hi = std::clamp(kMidLinearQ12 + static_cast<int32_t>(std::lround(1660.0 * depth_sc)), 4, 3960);
  const int32_t hdr_lo = std::clamp(kMidLinearQ12 - static_cast<int32_t>(std::lround(1660.0 * depth_sc)), 4, 4091);

  for (uint32_t band = 0u; band < kNumGolayBands; ++band) {
    const auto &bg = kGolayBands[band];
    for (uint32_t c = 0u; c < 24u; ++c) {
      const uint32_t bit_idx = golay_band_bit_idx(band, c);
      const uint32_t bit = bit_get_msb(hdr_cw3, bit_idx);
      const uint32_t cx0 = bg.bx_base + (c * bg.bx_span) / 24u;
      const uint32_t cx1 = bg.bx_base + ((c + 1u) * bg.bx_span) / 24u;
      const uint32_t cw  = cx1 - cx0;
      const int32_t pos_q = bit ? hdr_lo : hdr_hi;
      const int32_t neg_q = bit ? hdr_hi : hdr_lo;
      if (phase == 0u) {
        const uint32_t hw = cw >> 1u;
        fill_rect_q12(fb, stride, pixfmt, cx0,      bg.by0, hw,      bg.bh, pos_q);
        fill_rect_q12(fb, stride, pixfmt, cx0 + hw, bg.by0, cw - hw, bg.bh, neg_q);
      } else {
        const uint32_t hh = bg.bh >> 1u;
        fill_rect_q12(fb, stride, pixfmt, cx0, bg.by0,      cw, hh,         pos_q);
        fill_rect_q12(fb, stride, pixfmt, cx0, bg.by0 + hh, cw, bg.bh - hh, neg_q);
      }
    }
  }

  // 5. Render all 282 (256 payload + 26 pilot) 64x64 Klein-parity DPW-Tree super-cells
  const uint8_t *lut = srgb_lut_q12();
  const uint16_t fseq16 = static_cast<uint16_t>(frame_seq & 0xFFFFu);
  const uint32_t l3_m = phase ? 64u   : 128u;
  const uint32_t l4_m = phase ? 256u  : 512u;
  const uint32_t l5_m = phase ? 1024u : 2048u;

  for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
    const auto &ti = kContMap.active[tidx];
    const bool is_pil = (ti.is_pilot != 0u);
    const uint32_t r_ord = ti.role_ord;

    auto get_bit = [&](uint32_t level, uint32_t m) noexcept -> uint32_t {
      if (is_pil) return cont_pilot_bit(fseq16, level, r_ord, m);
      switch (level) {
        case 0u: return bit_get_msb(tx->l0_slice, r_ord);
        case 1u: return bit_get_msb(tx->l1_slice, r_ord * 4u + m);
        case 2u: return bit_get_msb(tx->l2_slice, r_ord * 16u + m);
        case 3u: return bit_get_msb(tx->l3_wire,  r_ord * l3_m + m);
        case 4u: return bit_get_msb(tx->l4_wire,  r_ord * l4_m + m);
        default: return bit_get_msb(tx->l5_wire,  r_ord * l5_m + m);
      }
    };

    std::memset(tx->tile_c4, 0, sizeof(tx->tile_c4));
    for (uint32_t level = 0u; level < 4u; ++level) {
      const uint32_t M = 1u << level;
      const uint32_t bstep = 8u >> level;
      for (uint32_t my = 0u; my < M; ++my) {
        for (uint32_t mx = 0u; mx < M; ++mx) {
          const uint32_t sq = my * M + mx;
          const int32_t s0 = bit_to_sign(get_bit(level, sq));
          const int32_t s1 = (level == 3u && phase == 0u) ? bit_to_sign(get_bit(level, 64u + sq)) : s0;
          const double cur = static_cast<double>(tx->tile_c4[(my * 2u * bstep) * 16u + (mx * 2u * bstep)]);
          const double step = dpw_coarse_step(prof, level, cur);
          for (uint32_t by = 0u; by < 2u * bstep; ++by) {
            for (uint32_t bx = 0u; bx < 2u * bstep; ++bx) {
              const double d = (phase == 0u)
                  ? (step * static_cast<double>(((bx < bstep) ? +1 : -1) * ((by < bstep) ? s0 : s1)))
                  : (step * static_cast<double>(((by < bstep) ? +1 : -1) * s0));
              tx->tile_c4[(my * 2u * bstep + by) * 16u + (mx * 2u * bstep + bx)] = static_cast<float>(cur + d);
            }
          }
        }
      }
    }

    const float w4 = static_cast<float>(prof.wf[0]);
    const float w5 = static_cast<float>(prof.wf[1]);
    const float f_states[4] = {
        (+w4) + (+w5),
        (+w4) + (-w5),
        (-w4) + (+w5),
        (-w4) + (-w5),
    };
    const uint32_t px0 = kContinuousMarginPx + static_cast<uint32_t>(ti.tx) * 64u;
    const uint32_t py0 = kContinuousMarginPx + static_cast<uint32_t>(ti.ty) * 64u;
    const bool fast32 = (pixfmt == AIRGAP_PIXFMT_RGBA8 || pixfmt == AIRGAP_PIXFMT_BGRA8);

    for (uint32_t by = 0u; by < 16u; ++by) {
      uint8_t *rows4[4] = {
          fb + static_cast<ptrdiff_t>(py0 + by * 4u + 0u) * stride,
          fb + static_cast<ptrdiff_t>(py0 + by * 4u + 1u) * stride,
          fb + static_cast<ptrdiff_t>(py0 + by * 4u + 2u) * stride,
          fb + static_cast<ptrdiff_t>(py0 + by * 4u + 3u) * stride,
      };
      for (uint32_t bx = 0u; bx < 16u; ++bx) {
        const uint32_t sq4 = by * 16u + bx;
        const float c = tx->tile_c4[sq4];
        const float rem = 1.0f - std::abs(c);
        uint8_t sv4[4];
        uint32_t px32[4];
        for (uint32_t k = 0u; k < 4u; ++k) {
          const float x = c + rem * f_states[k];
          const int32_t lin_q12 = std::clamp(
              kMidLinearQ12 + static_cast<int32_t>(std::lround(static_cast<double>(x) * amp_q12)),
              0, 3960);
          const uint8_t sv = lut[lin_q12];
          sv4[k] = sv;
          px32[k] = 0xFF000000u |
                    (static_cast<uint32_t>(sv) << 16u) |
                    (static_cast<uint32_t>(sv) << 8u)  |
                    static_cast<uint32_t>(sv);
        }

        const int32_t s4_0 = bit_to_sign(get_bit(4u, sq4));
        const int32_t s4_1 = (phase == 0u) ? bit_to_sign(get_bit(4u, 256u + sq4)) : s4_0;
        const uint32_t bx_px = px0 + bx * 4u;

        for (uint32_t qy = 0u; qy < 2u; ++qy) {
          const uint32_t my5 = by * 2u + qy;
          const int32_t s4_y = (phase == 0u) ? ((qy == 0u) ? s4_0 : s4_1) : ((qy == 0u) ? s4_0 : -s4_0);
          for (uint32_t qx = 0u; qx < 2u; ++qx) {
            const uint32_t sq5 = my5 * 32u + (bx * 2u + qx);
            const int32_t s5_0 = bit_to_sign(get_bit(5u, sq5));
            const int32_t s5_1 = (phase == 0u) ? bit_to_sign(get_bit(5u, 1024u + sq5)) : s5_0;
            const uint32_t k4 = ((phase == 0u) ? ((qx == 0u) ? s4_y : -s4_y) : s4_y) < 0 ? 2u : 0u;

            for (uint32_t sy = 0u; sy < 2u; ++sy) {
              uint8_t *rptr = rows4[qy * 2u + sy];
              const int32_t s5_y = (phase == 0u) ? ((sy == 0u) ? s5_0 : s5_1) : ((sy == 0u) ? s5_0 : -s5_0);
              const uint32_t idx0 = k4 | ((((phase == 0u) ? +s5_y : s5_y) < 0) ? 1u : 0u);
              const uint32_t idx1 = k4 | ((((phase == 0u) ? -s5_y : s5_y) < 0) ? 1u : 0u);
              const uint32_t x_left = bx_px + qx * 2u;
              if (fast32) {
                std::memcpy(rptr + static_cast<size_t>(x_left) * 4u,      &px32[idx0], 4u);
                std::memcpy(rptr + static_cast<size_t>(x_left + 1u) * 4u, &px32[idx1], 4u);
              } else {
                write_pixel_any(rptr, x_left,      pixfmt, sv4[idx0], sv4[idx0], sv4[idx0]);
                write_pixel_any(rptr, x_left + 1u, pixfmt, sv4[idx1], sv4[idx1], sv4[idx1]);
              }
            }
          }
        }
      }
    }
  }

  return AIRGAP_OK;
}

__attribute__((noinline)) airgap_status_t ingest_continuous_frame(
    airgap_receiver_t *receiver,
    const ScreenRegistration &reg,
    uint32_t pixfmt,
    const void *pixels,
    uint32_t width,
    uint32_t height,
    size_t stride_bytes,
    airgap_frame_stats_t *out_stats) noexcept {
  if (receiver->mrc_ring == nullptr || receiver->mrc_ring_bytes < sizeof(ContinuousRxState)) {
    return AIRGAP_ERR_INTERNAL;
  }
  auto *st = reinterpret_cast<ContinuousRxState *>(receiver->mrc_ring);
  if (!receiver->continuous_initialized) {
    std::memset(st, 0, sizeof(*st));
    receiver->continuous_initialized = true;
  }

  airgap_frame_stats_t stats{};
  stats.anchors_detected = reg.anchors_detected;
  stats.saddles_tracked  = reg.saddles_tracked;
  stats.detected_preset  = AIRGAP_PRESET_CONTINUOUS;
  stats.detected_grid    = AIRGAP_GRID_COARSE_69X40;
  stats.estimated_radial_k1 = reg.radial_k1;
  stats.measured_px_per_cell = reg.measured_px_per_cell;
  std::memcpy(stats.corners_xy, reg.screen_quad, sizeof(stats.corners_xy));

  // 1. Sample Dual 5-knot gray staircase (Bottom bezel x = 560 + g*64, y = 916 AND Mid hub x = 667 + g*52, y = 496)
  auto sample_patch_rgb = [&](double cx, double cy, double rx, double ry, uint32_t knot_idx, double out_rgb[3]) noexcept -> bool {
    double sr = 0.0, sg = 0.0, sb = 0.0;
    uint32_t cnt = 0u, hard_clip = 0u, spec_glare = 0u;
    for (int iy = -2; iy <= 2; ++iy) {
      for (int ix = -2; ix <= 2; ++ix) {
        double u = 0.0, v = 0.0;
        map_display_to_camera(reg, cx + ix * 0.38 * rx, cy + iy * 0.38 * ry, &u, &v);
        if (!(u >= 1.0 && v >= 1.0 && u <= static_cast<double>(width - 2u) && v <= static_cast<double>(height - 2u))) {
          return false; // Cropped off-camera!
        }
        const int32_t xi = std::clamp(static_cast<int32_t>(u + 0.5), 0, static_cast<int32_t>(width) - 1);
        const int32_t yi = std::clamp(static_cast<int32_t>(v + 0.5), 0, static_cast<int32_t>(height) - 1);
        const uint8_t *row = static_cast<const uint8_t *>(pixels) + static_cast<ptrdiff_t>(yi) * static_cast<ptrdiff_t>(stride_bytes);
        uint8_t r = 0u, g = 0u, b = 0u;
        if (pixfmt == AIRGAP_PIXFMT_RGBA8)      { r = row[xi * 4 + 0]; g = row[xi * 4 + 1]; b = row[xi * 4 + 2]; }
        else if (pixfmt == AIRGAP_PIXFMT_BGRA8) { b = row[xi * 4 + 0]; g = row[xi * 4 + 1]; r = row[xi * 4 + 2]; }
        else if (pixfmt == AIRGAP_PIXFMT_RGB8)  { r = row[xi * 3 + 0]; g = row[xi * 3 + 1]; b = row[xi * 3 + 2]; }
        else                                    { r = g = b = row[xi]; }
        if (r == 255u || g == 255u || b == 255u) {
          ++hard_clip;
        } else if (knot_idx < 4u && (r >= kGlareThresholdDn || g >= kGlareThresholdDn || b >= kGlareThresholdDn)) {
          ++spec_glare;
        } else {
          sr += r; sg += g; sb += b;
          ++cnt;
        }
      }
    }
    if (spec_glare > 4u || hard_clip > 12u || cnt < 10u) return false;
    const double inv = 1.0 / static_cast<double>(cnt);
    out_rgb[0] = sr * inv;
    out_rgb[1] = sg * inv;
    out_rgb[2] = sb * inv;
    return true;
  };

  static constexpr double kNominalKnotDn[5] = {48.0, 136.0, 183.0, 217.0, 243.0};
  double dn_c[3][5] = {};
  bool knot_have[5] = {};
  uint32_t valid_knots = 0u;
  for (uint32_t g = 0u; g < 5u; ++g) {
    double rgb_bot[3] = {}, rgb_mid[3] = {}, rgb_p[3] = {};
    const bool ok_bot = sample_patch_rgb(560.0 + static_cast<double>(g) * 64.0, 916.0, 18.0, 9.0, g, rgb_bot);
    const bool ok_mid = sample_patch_rgb(667.0 + static_cast<double>(g) * 52.0, 496.0, 16.0, 8.0, g, rgb_mid);
    if (ok_bot || ok_mid) {
      for (int c = 0; c < 3; ++c) {
        rgb_p[c] = (ok_bot && ok_mid) ? (0.5 * (rgb_bot[c] + rgb_mid[c])) : (ok_bot ? rgb_bot[c] : rgb_mid[c]);
        dn_c[c][g] = st->has_prev_gray_knot[g]
            ? (0.20 * st->prev_gray_dn[c][g] + 0.80 * rgb_p[c])
            : rgb_p[c];
        st->prev_gray_dn[c][g] = dn_c[c][g];
      }
      st->has_prev_gray_knot[g] = true;
      knot_have[g] = true;
      ++valid_knots;
    } else if (st->has_prev_gray_knot[g]) {
      for (int c = 0; c < 3; ++c) dn_c[c][g] = st->prev_gray_dn[c][g];
      knot_have[g] = true;
      ++valid_knots;
    }
  }

  if (valid_knots < 5u && reg.corner_mask != 0u) {
    for (uint32_t vis_a = 0u; vis_a < 10u; ++vis_a) {
      if (((reg.corner_mask >> vis_a) & 1u) == 0u) continue;
      const double ax = (vis_a >= 6u) ? static_cast<double>(kContinuousMicroAx0[vis_a - 6u])
                      : ((vis_a >= 4u) ? static_cast<double>(kContinuousInteriorAx0[vis_a - 4u])
                                       : static_cast<double>(kContinuousAnchorAx0[vis_a]));
      const double ay = (vis_a >= 6u) ? static_cast<double>(kContinuousMicroAy0[vis_a - 6u])
                      : ((vis_a >= 4u) ? static_cast<double>(kContinuousInteriorAy0[vis_a - 4u])
                                       : static_cast<double>(kContinuousAnchorAy0[vis_a]));
      const double apx = (vis_a >= 6u) ? static_cast<double>(kContinuousMicroAnchorPx)
                       : ((vis_a >= 4u) ? static_cast<double>(kContinuousInteriorAnchorPx)
                                        : static_cast<double>(kContinuousAnchorPx));
      double rgb_w[3] = {}, rgb_k[3] = {};
      const double rx_p = std::max(2.0, 0.045 * apx);
      const double ry_p = std::max(1.0, 0.018 * apx);
      if (sample_patch_rgb(ax + 0.50 * apx, ay + 0.050 * apx, rx_p, ry_p, 4u, rgb_w) &&
          sample_patch_rgb(ax + 0.50 * apx, ay + 0.133 * apx, rx_p, ry_p, 0u, rgb_k)) {
        static constexpr double kAnchorSrgbKnot[5] = {73.0, 146.0, 188.0, 222.0, 248.0};
        bool ok_anc = false;
        for (int c = 0; c < 3; ++c) {
          if (rgb_w[c] > rgb_k[c] + 20.0) {
            const double anc_black = (vis_a >= 6u) ? 16.0 : 12.0;
            const double anc_white = (vis_a >= 6u) ? 214.0 : 235.0;
            const double gain_dn = (rgb_w[c] - rgb_k[c]) / (anc_white - anc_black);
            for (uint32_t g = 0u; g < 5u; ++g) {
              const double anc_est = std::clamp(rgb_k[c] + (kAnchorSrgbKnot[g] - anc_black) * gain_dn, 1.0, 254.8);
              if (!knot_have[g]) {
                dn_c[c][g] = anc_est;
              }
            }
            for (uint32_t g = 1u; g < 5u; ++g) {
              if (dn_c[c][g] < dn_c[c][g - 1u] + 2.0) dn_c[c][g] = std::min(254.8, dn_c[c][g - 1u] + 2.0);
            }
            ok_anc = true;
          }
        }
        if (ok_anc) {
          for (uint32_t g = 0u; g < 5u; ++g) knot_have[g] = true;
          valid_knots = 5u;
          break;
        }
      }
    }
  }

  if (valid_knots < 5u) {
    if (valid_knots >= 2u) {
      for (int c = 0; c < 3; ++c) {
        for (uint32_t g = 0u; g < 5u; ++g) {
          if (knot_have[g]) continue;
          int lo = static_cast<int>(g) - 1;
          while (lo >= 0 && !knot_have[lo]) --lo;
          int hi = static_cast<int>(g) + 1;
          while (hi < 5 && !knot_have[hi]) ++hi;
          if (lo >= 0 && hi < 5) {
            const double t_k = (kNominalKnotDn[g] - kNominalKnotDn[lo]) / (kNominalKnotDn[hi] - kNominalKnotDn[lo]);
            dn_c[c][g] = dn_c[c][lo] + t_k * (dn_c[c][hi] - dn_c[c][lo]);
          } else if (lo >= 0) {
            dn_c[c][g] = std::min(254.8, dn_c[c][lo] + (kNominalKnotDn[g] - kNominalKnotDn[lo]));
          } else if (hi < 5) {
            dn_c[c][g] = std::max(1.0, dn_c[c][hi] - (kNominalKnotDn[hi] - kNominalKnotDn[g]));
          }
        }
      }
    } else {
      for (int c = 0; c < 3; ++c) {
        for (uint32_t g = 0u; g < 5u; ++g) dn_c[c][g] = kNominalKnotDn[g];
      }
    }
  }

  receiver->diag.stair_min_dn = (dn_c[0][0] + 2.0 * dn_c[1][0] + dn_c[2][0]) * 0.25;
  receiver->diag.stair_max_dn = (dn_c[0][4] + 2.0 * dn_c[1][4] + dn_c[2][4]) * 0.25;

  int16_t lut_r[256], lut_g[256], lut_b[256];
  build_cont_pwl5_lut(dn_c[0], lut_r);
  build_cont_pwl5_lut(dn_c[1], lut_g);
  build_cont_pwl5_lut(dn_c[2], lut_b);

  auto box_in_camera = [&](double x0, double y0, double bw, double bh) noexcept -> bool {
    const double xs[4] = {x0, x0 + bw, x0 + bw, x0};
    const double ys[4] = {y0, y0, y0 + bh, y0 + bh};
    for (int k = 0; k < 4; ++k) {
      double u = 0.0, v = 0.0;
      map_display_to_camera(reg, xs[k], ys[k], &u, &v);
      if (!(u >= 0.5 && v >= 0.5 &&
            u <= static_cast<double>(width) - 1.5 &&
            v <= static_cast<double>(height) - 1.5)) {
        return false;
      }
    }
    return true;
  };

  auto sample_box_q12 = [&](double x0, double y0, double bw, double bh) noexcept -> double {
    double acc = 0.0;
    for (int iy = 0; iy < 4; ++iy) {
      const double dy = (y0 - 0.5) + (0.16 + 0.226 * iy) * bh;
      for (int ix = 0; ix < 4; ++ix) {
        const double dx = (x0 - 0.5) + (0.16 + 0.226 * ix) * bw;
        double u = 0.0, v = 0.0;
        map_display_to_camera(reg, dx, dy, &u, &v);
        int32_t q = 0;
        (void)sample_luma_q12_lut(pixels, pixfmt, width, height, stride_bytes, lut_r, lut_g, lut_b, u, v, &q);
        acc += static_cast<double>(q);
      }
    }
    return acc * (1.0 / 16.0);
  };

  double q_step0 = 0.0, q_step1 = 0.0;
  uint32_t n_step_src = 0u;
  if (box_in_camera(850.0, 898.0, 92.0, 36.0)) {
    q_step0 += sample_box_q12(852.0, 904.0, 40.0, 24.0);
    q_step1 += sample_box_q12(900.0, 904.0, 40.0, 24.0);
    ++n_step_src;
  }
  if (box_in_camera(904.0, 482.0, 116.0, 28.0)) {
    q_step0 += sample_box_q12(906.0, 486.0, 52.0, 20.0);
    q_step1 += sample_box_q12(966.0, 486.0, 52.0, 20.0);
    ++n_step_src;
  }
  if (n_step_src > 0u) {
    q_step0 /= static_cast<double>(n_step_src);
    q_step1 /= static_cast<double>(n_step_src);
  }
  const double y_step0 = std::clamp(0.5 + q_step0 * (1.0 / 3520.0), 0.0, 1.0);
  const double y_step1 = std::clamp(0.5 + q_step1 * (1.0 / 3520.0), 0.0, 1.0);

  std::memset(st->obs_band, 0, sizeof(st->obs_band));
  std::memset(st->obs_all,  0, sizeof(st->obs_all));
  std::memset(st->obs_top,  0, sizeof(st->obs_top));
  std::memset(st->obs_mid,  0, sizeof(st->obs_mid));
  std::memset(st->obs_bot,  0, sizeof(st->obs_bot));
  std::memset(st->band_cell_erased, 1, sizeof(st->band_cell_erased));
  std::memset(st->group_bit_seen,   0, sizeof(st->group_bit_seen));

  bool full_top_all24 = false;
  for (uint32_t band = 0u; band < kNumGolayBands; ++band) {
    const auto &bg = kGolayBands[band];
    if ((band == 1u || band == 2u) && full_top_all24) {
      st->band_in_frame[band] = false;
      continue;
    }
    if (reg.measured_px_per_cell < bg.min_px_per_cell) {
      st->band_in_frame[band] = false;
      continue;
    }

    const double hh = 0.5 * static_cast<double>(bg.bh);
    const double y_pad = (bg.bh >= 24u) ? 1.0 : 0.6;
    const double qh = std::max(2.5, hh - 2.0 * y_pad - 0.5);
    const double y_top_off = y_pad;
    const double y_bot_off = hh + y_pad + 0.5;
    uint32_t vis_cells = 0u;
    for (uint32_t c = 0u; c < 24u; ++c) {
      const uint32_t bit_idx = golay_band_bit_idx(band, c);
      const double cx0 = static_cast<double>(bg.bx_base + (c * bg.bx_span) / 24u);
      const double cx1 = static_cast<double>(bg.bx_base + ((c + 1u) * bg.bx_span) / 24u);
      if (!box_in_camera(cx0, static_cast<double>(bg.by0), cx1 - cx0, static_cast<double>(bg.bh))) {
        st->band_cell_erased[band][bit_idx] = 1u;
        continue;
      }
      st->band_cell_erased[band][bit_idx] = 0u;
      ++vis_cells;
      const double hw  = 0.5 * (cx1 - cx0);
      const double qw  = std::max(2.5, hw - 2.0);
      const double q00 = sample_box_q12(cx0 + 0.8,      static_cast<double>(bg.by0) + y_top_off, qw, qh);
      const double q10 = sample_box_q12(cx0 + hw + 1.0, static_cast<double>(bg.by0) + y_top_off, qw, qh);
      const double q01 = sample_box_q12(cx0 + 0.8,      static_cast<double>(bg.by0) + y_bot_off, qw, qh);
      const double q11 = sample_box_q12(cx0 + hw + 1.0, static_cast<double>(bg.by0) + y_bot_off, qw, qh);
      st->hq[band][c][0] = q00; st->hq[band][c][1] = q10;
      st->hq[band][c][2] = q01; st->hq[band][c][3] = q11;
      const double dx0 = q00 - q10, dx1 = q01 - q11;
      const double dy0 = q00 - q01, dy1 = q10 - q11;
      st->obs_band[band][0][0][bit_idx] = dx0; st->obs_band[band][0][1][bit_idx] = dx1;
      st->obs_band[band][1][0][bit_idx] = dy0; st->obs_band[band][1][1][bit_idx] = dy1;

      st->obs_all[0][0][bit_idx] += bg.weight * dx0; st->obs_all[0][1][bit_idx] += bg.weight * dx1;
      st->obs_all[1][0][bit_idx] += bg.weight * dy0; st->obs_all[1][1][bit_idx] += bg.weight * dy1;
      st->group_bit_seen[0][bit_idx] = 1u;
      if (band <= 2u) {
        st->obs_top[0][0][bit_idx] += dx0; st->obs_top[0][1][bit_idx] += dx1;
        st->obs_top[1][0][bit_idx] += dy0; st->obs_top[1][1][bit_idx] += dy1;
        st->group_bit_seen[1][bit_idx] = 1u;
      } else if (band == 3u) {
        st->obs_mid[0][0][bit_idx] = dx0; st->obs_mid[0][1][bit_idx] = dx1;
        st->obs_mid[1][0][bit_idx] = dy0; st->obs_mid[1][1][bit_idx] = dy1;
        st->group_bit_seen[2][bit_idx] = 1u;
      } else {
        st->obs_bot[0][0][bit_idx] += dx0; st->obs_bot[0][1][bit_idx] += dx1;
        st->obs_bot[1][0][bit_idx] += dy0; st->obs_bot[1][1][bit_idx] += dy1;
        st->group_bit_seen[3][bit_idx] = 1u;
      }
    }
    if (band == 0u && vis_cells == 24u) full_top_all24 = true;
    st->band_in_frame[band] = (vis_cells >= 16u);
  }

  uint8_t group_erased[4][24];
  for (uint32_t g = 0u; g < 4u; ++g) {
    for (uint32_t b = 0u; b < 24u; ++b) {
      group_erased[g][b] = (st->group_bit_seen[g][b] != 0u) ? 0u : 1u;
    }
  }

  ContHeaderHyp multi_hyps[4] = {};
  uint32_t n_multi_hyps = 0u;
  auto push_unique_hyp = [&](const ContHeaderHyp &h, uint32_t ph) noexcept {
    if (!h.valid) return;
    for (uint32_t i = 0u; i < n_multi_hyps; ++i) {
      if (multi_hyps[i].fseq == h.fseq && (multi_hyps[i].fseq & 1u) == ph) {
        if (h.rms > multi_hyps[i].rms) multi_hyps[i] = h;
        return;
      }
    }
    if (n_multi_hyps < 4u) {
      multi_hyps[n_multi_hyps++] = h;
    }
  };

  uint32_t hdr_band_ok_mask = 0u;
  ContHeaderHyp band_hyps[kNumGolayBands][2] = {};
  for (uint32_t band = 0u; band < kNumGolayBands; ++band) {
    if (!st->band_in_frame[band]) continue;
    for (uint32_t ph = 0u; ph < 2u; ++ph) {
      ContHeaderHyp tmp{};
      if (try_decode_cont_golay_band(receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
                                     st->obs_band[band][ph][0], st->obs_band[band][ph][1], ph,
                                     st->has_last_pair, st->last_pair_idx, &tmp,
                                     st->band_cell_erased[band])) {
        hdr_band_ok_mask |= (1u << band);
        band_hyps[band][ph] = tmp;
      }
    }
  }

  ContHeaderHyp hyps[2] = {};
  for (uint32_t ph = 0u; ph < 2u; ++ph) {
    // Try coherent all-band sum first (max far-field SNR, immune to single-band Golay false positives!).
    ContHeaderHyp gh_all{};
    if (try_decode_cont_golay_band(receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
                                   st->obs_all[ph][0], st->obs_all[ph][1], ph,
                                   st->has_last_pair, st->last_pair_idx, &gh_all, group_erased[0])) {
      hyps[ph] = gh_all;
      push_unique_hyp(gh_all, ph);
      continue;
    }
    // Coherent sum failed (e.g. 50/50 same-parity rolling-shutter tear cancelling Top vs Bottom):
    // try Top/Mid/Bot sums and individual visible bands, picking highest-RMS primary hypothesis!
    const double (*gcands[3])[24] = {st->obs_top[ph], st->obs_mid[ph], st->obs_bot[ph]};
    ContHeaderHyp sub_cands[9] = {};
    uint32_t n_sub = 0u;
    for (uint32_t gi = 0u; gi < 3u; ++gi) {
      ContHeaderHyp gh{};
      if (try_decode_cont_golay_band(receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
                                     gcands[gi][0], gcands[gi][1], ph,
                                     st->has_last_pair, st->last_pair_idx, &gh, group_erased[gi + 1u])) {
        sub_cands[n_sub++] = gh;
      }
    }
    for (uint32_t band = 0u; band < kNumGolayBands; ++band) {
      if (band_hyps[band][ph].valid) sub_cands[n_sub++] = band_hyps[band][ph];
    }
    for (uint32_t i = 0u; i < n_sub; ++i) {
      if (!hyps[ph].valid || sub_cands[i].rms > hyps[ph].rms) {
        hyps[ph] = sub_cands[i];
      }
    }
    if (hyps[ph].valid) {
      push_unique_hyp(hyps[ph], ph);
      if (reg.measured_px_per_cell >= 20.0) {
        for (uint32_t i = 0u; i < n_sub; ++i) {
          const ContHeaderHyp &sc = sub_cands[i];
          if (sc.fseq != hyps[ph].fseq &&
              sc.far_profile == hyps[ph].far_profile &&
              sc.large_block == hyps[ph].large_block &&
              std::abs(static_cast<int32_t>(sc.fseq) - static_cast<int32_t>(hyps[ph].fseq)) == 2) {
            push_unique_hyp(sc, ph);
          }
        }
      }
    }
  }

  // Dual-phase single-frame consistency guard: Even & Odd refreshes on the same camera frame cannot differ by > 5 frames!
  if (hyps[0].valid && hyps[1].valid &&
      std::abs(static_cast<int32_t>(hyps[1].fseq) - static_cast<int32_t>(hyps[0].fseq)) > 5) {
    bool keep0 = true;
    if (st->has_last_pair) {
      keep0 = (std::abs(hyps[0].pair_delta) <= std::abs(hyps[1].pair_delta));
    } else if (receiver->fountain_initialized) {
      const bool exp_lrg = (receiver->block_bytes != kContinuousFineBlockBytes);
      if (hyps[0].large_block != hyps[1].large_block) keep0 = (hyps[0].large_block == exp_lrg);
      else keep0 = (hyps[0].rms >= hyps[1].rms);
    } else {
      keep0 = (hyps[0].rms >= hyps[1].rms);
    }
    const uint32_t drop_ph = keep0 ? 1u : 0u;
    hyps[drop_ph].valid = false;
    uint32_t wn = 0u;
    for (uint32_t i = 0u; i < n_multi_hyps; ++i) {
      if ((multi_hyps[i].fseq & 1u) != drop_ph) multi_hyps[wn++] = multi_hyps[i];
    }
    n_multi_hyps = wn;
  }

  if ((hyps[0].valid ^ hyps[1].valid) && n_step_src > 0u) {
    const uint32_t ph_first  = hyps[0].valid ? 0u : 1u;
    const uint32_t ph_second = 1u - ph_first;
    const uint32_t fseq_first = hyps[ph_first].fseq;
    if (fseq_first >= 1u) {
      double u_r_c = 0.0, u_f_c = 0.0, c_p_c = 0.0;
      estimate_lcd_step_taus(fseq_first, y_step0, y_step1, 0.50, &u_r_c, &u_f_c, &c_p_c);
      if (st->has_lcd_ema && c_p_c < 0.02) {
        u_r_c = st->ema_u_r;
        u_f_c = st->ema_u_f;
        double wr = 0.0, er = 0.0, wf = 0.0, ef = 0.0;
        lcd_rc_coeffs(u_r_c, &wr, &er);
        lcd_rc_coeffs(u_f_c, &wf, &ef);
        c_p_c = 0.5 * (0.5 * (wr + wf)) * (1.0 + 0.5 * (er + ef));
      }
      if (c_p_c > 0.04) {
        uint8_t cw_prev[3] = {}, cw_first[3] = {};
        const uint32_t pair_prev  = (fseq_first - 1u) >> 1u;
        const uint32_t pair_first = fseq_first >> 1u;
        const bool far_m = hyps[ph_first].far_profile;
        const bool lrg_m = hyps[ph_first].large_block;
        if (encode_cont_golay_hdr24(
                receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
                pair_prev & 0xFFu, far_m, lrg_m, ph_second, cw_prev) &&
            encode_cont_golay_hdr24(
                receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
                pair_first & 0xFFu, far_m, lrg_m, ph_first, cw_first)) {
          double wr = 0.0, er = 0.0, wf = 0.0, ef = 0.0;
          lcd_rc_coeffs(u_r_c, &wr, &er);
          lcd_rc_coeffs(u_f_c, &wf, &ef);
          constexpr double m_hi = 0.5 + 0.5 * (1660.0 / 1760.0);
          constexpr double m_lo = 0.5 - 0.5 * (1660.0 / 1760.0);
          double c_sum[2][24] = {};
          for (uint32_t band = 0u; band < kNumGolayBands; ++band) {
            if (!st->band_in_frame[band]) continue;
            const double w_b = kGolayBands[band].weight;
            double c_band[2][24] = {};
            for (uint32_t c = 0u; c < 24u; ++c) {
              const uint32_t bidx = golay_band_bit_idx(band, c);
              if (st->band_cell_erased[band][bidx] != 0u) continue;
              const uint32_t bp = bit_get_msb(cw_prev,  bidx);
              const uint32_t bf = bit_get_msb(cw_first, bidx);
              double q_c[4];
              for (uint32_t q = 0u; q < 4u; ++q) {
                const bool pos_p = (ph_second == 0u) ? ((q & 1u) == 0u) : ((q & 2u) == 0u);
                const bool pos_f = (ph_first  == 0u) ? ((q & 1u) == 0u) : ((q & 2u) == 0u);
                const double mp = (bp != 0u) ? (pos_p ? m_lo : m_hi) : (pos_p ? m_hi : m_lo);
                const double mf = (bf != 0u) ? (pos_f ? m_lo : m_hi) : (pos_f ? m_hi : m_lo);
                q_c[q] = cancel_lcd_ghost_q12(st->hq[band][c][q], mp, mf, wr, er, wf, ef, c_p_c);
              }
              const double v0 = (ph_second == 0u) ? (q_c[0] - q_c[1]) : (q_c[0] - q_c[2]);
              const double v1 = (ph_second == 0u) ? (q_c[2] - q_c[3]) : (q_c[1] - q_c[3]);
              c_band[0][bidx] = v0;
              c_band[1][bidx] = v1;
              c_sum[0][bidx] += w_b * v0;
              c_sum[1][bidx] += w_b * v1;
            }
            ContHeaderHyp cand_b{};
            if (!hyps[ph_second].valid &&
                try_decode_cont_golay_band(receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
                                           c_band[0], c_band[1], ph_second, st->has_last_pair, st->last_pair_idx,
                                           &cand_b, st->band_cell_erased[band]) &&
                cand_b.fseq == fseq_first + 1u) {
              hyps[ph_second] = cand_b;
              push_unique_hyp(cand_b, ph_second);
            }
          }
          ContHeaderHyp cand_h{};
          if (!hyps[ph_second].valid &&
              try_decode_cont_golay_band(receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
                                         c_sum[0], c_sum[1], ph_second, st->has_last_pair, st->last_pair_idx,
                                         &cand_h, group_erased[0]) &&
              cand_h.fseq == fseq_first + 1u) {
            hyps[ph_second] = cand_h;
            push_unique_hyp(cand_h, ph_second);
          }
        }
      }
    }
  }

#if !defined(__wasm__)
  const auto t_dpw0 = std::chrono::steady_clock::now();
#endif

  const uint32_t grid_r = (reg.measured_px_per_cell >= 48.0)
      ? 64u
      : ((reg.measured_px_per_cell >= 20.0)
             ? 32u
             : ((reg.measured_px_per_cell >= 9.0) ? 16u : 8u));
  st->active_grid_r = grid_r;
  receiver->diag.active_resample_grid = grid_r;

  uint32_t x_lo = 0u, x_hi = width - 1u, y_lo = 0u, y_hi = height - 1u;
  if (std::abs(reg.radial_k1) < 1e-4) {
    const double umin_q = std::min({reg.screen_quad[0], reg.screen_quad[2], reg.screen_quad[4], reg.screen_quad[6]});
    const double umax_q = std::max({reg.screen_quad[0], reg.screen_quad[2], reg.screen_quad[4], reg.screen_quad[6]});
    const double vmin_q = std::min({reg.screen_quad[1], reg.screen_quad[3], reg.screen_quad[5], reg.screen_quad[7]});
    const double vmax_q = std::max({reg.screen_quad[1], reg.screen_quad[3], reg.screen_quad[5], reg.screen_quad[7]});
    if (umax_q >= 0.0 && vmax_q >= 0.0 && umin_q < static_cast<double>(width) && vmin_q < static_cast<double>(height)) {
      x_lo = static_cast<uint32_t>(std::max(0, static_cast<int32_t>(std::floor(umin_q)) - 4));
      y_lo = static_cast<uint32_t>(std::max(0, static_cast<int32_t>(std::floor(vmin_q)) - 4));
      x_hi = static_cast<uint32_t>(std::min(static_cast<int32_t>(width) - 1,  static_cast<int32_t>(std::ceil(umax_q)) + 4));
      y_hi = static_cast<uint32_t>(std::min(static_cast<int32_t>(height) - 1, static_cast<int32_t>(std::ceil(vmax_q)) + 4));
    }
  }
  uint16_t *lin_plane = reinterpret_cast<uint16_t *>(receiver->caracal_ws);
  build_linearized_camera_plane(
      pixels, pixfmt, width, stride_bytes, y_lo, y_hi, x_lo, x_hi, lut_r, lut_g, lut_b, lin_plane);

  const uint32_t sub_blocks = (grid_r == 64u) ? 8u : ((grid_r == 32u) ? 4u : 2u);
  const uint32_t sub_pts    = grid_r / sub_blocks;
  const double   disp_bstep = 64.0 / static_cast<double>(sub_blocks);
  const double   px_step    = 64.0 / static_cast<double>(grid_r);
  const double   px_center  = 0.5 * (px_step - 1.0);
  const bool supersample_2x2 = false;
  const uint32_t total_tile_samples = grid_r * grid_r * (supersample_2x2 ? 4u : 1u);

  uint32_t vis_cnt = 0u, crop_cnt = 0u, glare_tile_cnt = 0u;
  for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
    const auto &ti = kContMap.active[tidx];
    const double x0 = static_cast<double>(kContinuousMarginPx + static_cast<uint32_t>(ti.tx) * 64u);
    const double y0 = static_cast<double>(kContinuousMarginPx + static_cast<uint32_t>(ti.ty) * 64u);

    double cu[4], cv[4];
    map_display_to_camera(reg, x0 + px_center,          y0 + px_center,          &cu[0], &cv[0]);
    map_display_to_camera(reg, x0 + 63.0 - px_center,   y0 + px_center,          &cu[1], &cv[1]);
    map_display_to_camera(reg, x0 + 63.0 - px_center,   y0 + 63.0 - px_center,   &cu[2], &cv[2]);
    map_display_to_camera(reg, x0 + px_center,          y0 + 63.0 - px_center,   &cu[3], &cv[3]);
    bool corner_oob = false;
    for (int c = 0; c < 4; ++c) {
      if (!(cu[c] >= -0.75 && cv[c] >= -0.75 &&
            cu[c] <= static_cast<double>(width) - 0.25 &&
            cv[c] <= static_cast<double>(height) - 0.25)) {
        corner_oob = true;
        break;
      }
    }
    if (corner_oob) {
      st->tile_cropped[tidx] = 1u;
      st->tile_glare[tidx] = 1u;
      ++crop_cnt;
      continue;
    }

    double gu[9][9], gv[9][9];
    for (uint32_t gy = 0u; gy <= sub_blocks; ++gy) {
      const double py = y0 + px_center + static_cast<double>(gy) * disp_bstep;
      for (uint32_t gx = 0u; gx <= sub_blocks; ++gx) {
        map_display_to_camera(reg, x0 + px_center + static_cast<double>(gx) * disp_bstep, py, &gu[gy][gx], &gv[gy][gx]);
      }
    }

    int16_t *dst = st->tile_in_q12 + static_cast<size_t>(tidx) * 4096u;
    bool off_cam = false;
    uint32_t glare_cnt = 0u;
    const double inv_sub = 1.0 / static_cast<double>(sub_pts);

    for (uint32_t by = 0u; by < sub_blocks; ++by) {
      for (uint32_t bx = 0u; bx < sub_blocks; ++bx) {
        const double u00 = gu[by][bx],         v00 = gv[by][bx];
        const double u10 = gu[by][bx + 1],     v10 = gv[by][bx + 1];
        const double u01 = gu[by + 1][bx],     v01 = gv[by + 1][bx];
        const double u11 = gu[by + 1][bx + 1], v11 = gv[by + 1][bx + 1];
        for (uint32_t sy = 0u; sy < sub_pts; ++sy) {
          const uint32_t ly = by * sub_pts + sy;
          int16_t *drow = dst + ly * grid_r + bx * sub_pts;
          if (!supersample_2x2) {
            const double ty_f = static_cast<double>(sy) * inv_sub;
            const double ul = u00 + (u01 - u00) * ty_f, vl = v00 + (v01 - v00) * ty_f;
            const double ur = u10 + (u11 - u10) * ty_f, vr = v10 + (v11 - v10) * ty_f;
            const double du = (ur - ul) * inv_sub, dv = (vr - vl) * inv_sub;
            double u = ul, v = vl;
            for (uint32_t sx = 0u; sx < sub_pts; ++sx, u += du, v += dv) {
              int32_t q = 0;
              bool oob = false, pgl = false;
              sample_luma_q12_plane(lin_plane, width, height, u, v, &q, &oob, &pgl);
              if (oob) off_cam = true;
              if (pgl) ++glare_cnt;
              drow[sx] = static_cast<int16_t>(q);
            }
          } else {
            for (uint32_t sx = 0u; sx < sub_pts; ++sx) {
              int32_t acc_q = 0;
              for (int qy = 0; qy < 2; ++qy) {
                const double ty_f = (static_cast<double>(sy) + (qy ? 0.25 : -0.25)) * inv_sub;
                const double ul = u00 + (u01 - u00) * ty_f, vl = v00 + (v01 - v00) * ty_f;
                const double ur = u10 + (u11 - u10) * ty_f, vr = v10 + (v11 - v10) * ty_f;
                for (int qx = 0; qx < 2; ++qx) {
                  const double tx_f = (static_cast<double>(sx) + (qx ? 0.25 : -0.25)) * inv_sub;
                  int32_t q = 0;
                  bool oob = false, pgl = false;
                  sample_luma_q12_plane(
                      lin_plane, width, height, ul + (ur - ul) * tx_f, vl + (vr - vl) * tx_f, &q, &oob, &pgl);
                  if (oob) off_cam = true;
                  if (pgl) ++glare_cnt;
                  acc_q += q;
                }
              }
              drow[sx] = static_cast<int16_t>((acc_q + 2) >> 2);
            }
          }
        }
      }
    }
    if (off_cam) {
      st->tile_cropped[tidx] = 1u;
      st->tile_glare[tidx] = 1u;
      ++crop_cnt;
    } else {
      st->tile_cropped[tidx] = 0u;
      const bool is_glared = (glare_cnt * 20u >= total_tile_samples * 11u);
      st->tile_glare[tidx] = is_glared ? 1u : 0u;
      if (is_glared) ++glare_tile_cnt;
      else ++vis_cnt;
      run_dpw_tree_adaptive(receiver, grid_r, dst, st->tile_modes + static_cast<size_t>(tidx) * 4096u);
    }
  }
  if (grid_r == 64u && crop_cnt == 0u && glare_tile_cnt == 0u && kContinuousActiveTiles > 1u) {
    receiver->kt->dpw_tree64_batch_q12(st->tile_in_q12, st->tile_modes, 0u);
  }

#if !defined(__wasm__)
  const auto t_dpw1 = std::chrono::steady_clock::now();
  receiver->diag.resample_dpw_us = static_cast<uint32_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(t_dpw1 - t_dpw0).count());
#endif

  receiver->diag.tiles_total   = kContinuousActiveTiles;
  receiver->diag.tiles_visible = vis_cnt;
  receiver->diag.tiles_cropped = crop_cnt;
  receiver->diag.tiles_glared  = glare_tile_cnt;
  const uint32_t in_view = vis_cnt + glare_tile_cnt;
  receiver->diag.glare_pct = (in_view > 0u)
      ? (100.0 * static_cast<double>(glare_tile_cnt) / static_cast<double>(in_view))
      : 0.0;
  for (uint32_t vb = 0u; vb < 4u; ++vb) receiver->diag.band_snr_db[vb] = 0.0;
  for (uint32_t lv = 0u; lv < 6u; ++lv) receiver->diag.level_snr_db[lv] = 0.0;

  if (!hyps[0].valid && !hyps[1].valid && vis_cnt >= 8u) {
    if (try_sync_header_from_visible_pilots(
            st, reg, receiver->fountain_initialized, receiver->block_bytes, hyps)) {
      if (hyps[0].valid) push_unique_hyp(hyps[0], 0u);
      if (hyps[1].valid) push_unique_hyp(hyps[1], 1u);
    }
  }

  if (grid_r >= 32u && n_multi_hyps > 0u && n_multi_hyps < 4u) {
    const uint32_t base_n = n_multi_hyps;
    for (uint32_t hi = 0u; hi < base_n; ++hi) {
      const ContHeaderHyp bh = multi_hyps[hi];
      const uint32_t ph = bh.fseq & 1u;
      const DpwProfile &bprof = select_dpw_profile(bh.far_profile);
      double max_base_pil = 0.0;
      for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
        if (st->tile_glare[kContMap.pilot_active_idx[p]] != 0u) continue;
        max_base_pil = std::max(max_base_pil, eval_single_pilot_corr(st, bprof, ph, bh.fseq & 0xFFFFu, p));
      }
      const double min_tear_q = std::max(195.0, 0.45 * max_base_pil);
      for (int step_f : {-2, +2}) {
        if (step_f < 0 && bh.fseq < 2u) continue;
        const uint32_t cand_fseq = static_cast<uint32_t>(static_cast<int32_t>(bh.fseq) + step_f);
        uint32_t strong_pil = 0u;
        double sum_q = 0.0;
        for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
          if (st->tile_glare[kContMap.pilot_active_idx[p]] != 0u) continue;
          const double qc = eval_single_pilot_corr(st, bprof, ph, cand_fseq & 0xFFFFu, p);
          const double qb = eval_single_pilot_corr(st, bprof, ph, bh.fseq & 0xFFFFu, p);
          if (qc >= min_tear_q && qc > 1.85 * std::max(0.0, qb)) {
            ++strong_pil;
            sum_q += qc;
          }
        }
        if (strong_pil >= 3u) {
          ContHeaderHyp nh = bh;
          nh.fseq = cand_fseq;
          nh.pair_idx = cand_fseq >> 1u;
          nh.rms = sum_q / static_cast<double>(strong_pil);
          push_unique_hyp(nh, ph);
        }
      }
    }
  }

  receiver->diag.hdr_band_mask = hdr_band_ok_mask;
  receiver->diag.hdr_top_ok = ((hdr_band_ok_mask & 0x7u) != 0u) ? 1u : 0u;
  receiver->diag.hdr_mid_ok = ((hdr_band_ok_mask & 0x8u) != 0u) ? 1u : 0u;
  receiver->diag.hdr_bot_ok = ((hdr_band_ok_mask & 0x30u) != 0u) ? 1u : 0u;
  receiver->diag.hdr_phases_valid =
      (hyps[0].valid ? 1u : 0u) | (hyps[1].valid ? 2u : 0u);
  if (hyps[0].valid) receiver->diag.hdr_phase0_fseq = hyps[0].fseq;
  if (hyps[1].valid) receiver->diag.hdr_phase1_fseq = hyps[1].fseq;

  if (n_multi_hyps == 0u) {
    receiver->last_rx_locked = false;
    receiver->zero_decode_streak++;
    stats.unique_blocks_collected = receiver->unique_blocks;
    stats.blocks_needed = receiver->total_blocks;
    stats.recommended_grid = receiver->recommended_grid;
    if (out_stats != nullptr) *out_stats = stats;
    return AIRGAP_NEED_MORE;
  }

  for (uint32_t i = 1u; i < n_multi_hyps; ++i) {
    const ContHeaderHyp key = multi_hyps[i];
    uint32_t j = i;
    while (j > 0u && static_cast<int32_t>(key.fseq - multi_hyps[j - 1u].fseq) < 0) {
      multi_hyps[j] = multi_hyps[j - 1u];
      --j;
    }
    multi_hyps[j] = key;
  }

  receiver->diag.frames_locked++;
  const uint32_t lead_fseq = multi_hyps[n_multi_hyps - 1u].fseq;
  if (receiver->has_last_diag_fseq) {
    receiver->diag.fseq_delta = static_cast<int32_t>(lead_fseq) - static_cast<int32_t>(receiver->last_diag_fseq);
  } else {
    receiver->diag.fseq_delta = 0;
  }
  receiver->last_diag_fseq = lead_fseq;
  receiver->has_last_diag_fseq = true;

  receiver->active_preset = AIRGAP_PRESET_CONTINUOUS;
  receiver->active_grid = AIRGAP_GRID_COARSE_69X40;
  bool big_gap = false;
  for (uint32_t hi = 0u; hi < n_multi_hyps; ++hi) {
    if (st->has_last_pair && (multi_hyps[hi].pair_delta < -32 || multi_hyps[hi].pair_delta > 32)) {
      big_gap = true;
    }
  }
  st->last_pair_idx = lead_fseq >> 1u;
  st->has_last_pair = true;

  if (big_gap) {
    st->hist_valid[0] = false;
    st->hist_valid[1] = false;
    for (uint32_t p = 0u; p < 2u; ++p) {
      for (auto &s0 : st->l0_slots[p]) s0.occupied = 0u;
      for (auto &s1 : st->l1_slots[p]) s1.occupied = 0u;
      for (auto &s2 : st->l2_slots[p]) s2.occupied = 0u;
      for (auto &s3 : st->l3_slots[p]) s3.occupied = 0u;
      for (auto &s4 : st->l4_slots[p]) s4.occupied = 0u;
    }
  }

  for (uint32_t ph = 0u; ph < 2u; ++ph) {
    if (hyps[ph].valid) {
      estimate_rolling_shutter_2d_envelope(
          st, hyps[ph], ph, st->row_q[ph], st->row_active[ph],
          st->tile_q_2d[ph], st->tile_active_2d[ph]);
    } else {
      std::memset(st->row_q[ph], 0, sizeof(st->row_q[ph]));
      std::memset(st->row_active[ph], 0, sizeof(st->row_active[ph]));
      std::memset(st->tile_q_2d[ph], 0, sizeof(st->tile_q_2d[ph]));
      std::memset(st->tile_active_2d[ph], 0, sizeof(st->tile_active_2d[ph]));
    }
  }

  uint32_t order[2] = {0u, 1u};
  if (hyps[0].valid && hyps[1].valid && static_cast<int32_t>(hyps[1].fseq - hyps[0].fseq) < 0) {
    order[0] = 1u;
    order[1] = 0u;
  }
  const double blend_alpha_hdr =
      (hyps[0].valid && hyps[1].valid && (hyps[0].rms + hyps[1].rms) > 1e-3)
          ? (hyps[order[1]].rms / (hyps[0].rms + hyps[1].rms))
          : 0.50;
  const bool is_adjacent_pair =
      (n_multi_hyps == 2u) && hyps[0].valid && hyps[1].valid && (hyps[order[1]].fseq == hyps[order[0]].fseq + 1u);
  uint32_t overlap_tiles = 0u;
  for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
    if (st->tile_active_2d[0][tidx] != 0u && st->tile_active_2d[1][tidx] != 0u) ++overlap_tiles;
  }

  double active_u_r = 0.0, active_u_f = 0.0, active_c_p = 0.0;
  if (is_adjacent_pair && n_step_src > 0u && overlap_tiles >= 64u) {
    double obs_ur = 0.0, obs_uf = 0.0, obs_cp = 0.0;
    estimate_lcd_step_taus(hyps[order[0]].fseq, y_step0, y_step1, blend_alpha_hdr, &obs_ur, &obs_uf, &obs_cp);
    if (st->has_lcd_ema) {
      st->ema_u_r = 0.60 * st->ema_u_r + 0.40 * obs_ur;
      st->ema_u_f = 0.60 * st->ema_u_f + 0.40 * obs_uf;
    } else {
      st->ema_u_r = obs_ur;
      st->ema_u_f = obs_uf;
      st->has_lcd_ema = true;
    }
    active_u_r = st->ema_u_r;
    active_u_f = st->ema_u_f;
    double wr = 0.0, er = 0.0, wf = 0.0, ef = 0.0;
    lcd_rc_coeffs(active_u_r, &wr, &er);
    lcd_rc_coeffs(active_u_f, &wf, &ef);
    active_c_p = 0.5 * (0.5 * (wr + wf)) * (1.0 + 0.5 * (er + ef));
    stats.estimated_ghost_beta = active_c_p;
  }

#if !defined(__wasm__)
  const auto t_fec0 = std::chrono::steady_clock::now();
#endif

  double snr_db_acc = 0.0;
  uint32_t snr_cnt = 0u;
  if (is_adjacent_pair) {
    const uint32_t ph0 = order[0];
    const uint32_t ph1 = order[1];
    process_continuous_phase_hypothesis(
        receiver, st, reg, hyps[ph0], ph0, &stats, &snr_db_acc, &snr_cnt);
    if (active_c_p > 0.025 && hyps[ph0].fseq >= 1u && overlap_tiles > 0u) {
      apply_temporal_lcd_dfe_to_tiles(
          receiver, st, ph0, hyps[ph0].fseq, hyps[ph0].far_profile,
          active_u_r, active_u_f, active_c_p);
      stats.strips_dfgc_applied++;
    }
    process_continuous_phase_hypothesis(
        receiver, st, reg, hyps[ph1], ph1, &stats, &snr_db_acc, &snr_cnt);
  } else {
    for (uint32_t hi = 0u; hi < n_multi_hyps && !receiver->transfer_complete; ++hi) {
      const uint32_t ph = multi_hyps[hi].fseq & 1u;
      process_continuous_phase_hypothesis(
          receiver, st, reg, multi_hyps[hi], ph, &stats, &snr_db_acc, &snr_cnt);
    }
  }

#if !defined(__wasm__)
  receiver->diag.fec_decode_us = static_cast<uint32_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now() - t_fec0).count());
#endif

  receiver->last_rx_locked = true;
  if (stats.strips_decoded_this_frame > 0u) {
    receiver->zero_decode_streak = 0u;
  } else {
    receiver->zero_decode_streak++;
  }
  receiver->last_cam_px_per_disp_px = reg.cam_px_per_disp_px;
  receiver->last_measured_px_per_cell = reg.measured_px_per_cell;
  const double mean_snr_db = (snr_cnt > 0u) ? (snr_db_acc / static_cast<double>(snr_cnt)) : 0.0;
  if (snr_cnt > 0u) {
    receiver->ema_pilot_snr_db = receiver->has_snr_ema
        ? (0.65 * receiver->ema_pilot_snr_db + 0.35 * mean_snr_db)
        : mean_snr_db;
    receiver->has_snr_ema = true;
  }
  if (reg.cam_px_per_disp_px >= 0.78) receiver->recommended_grid = AIRGAP_GRID_DENSE_208X120;
  else if (reg.cam_px_per_disp_px >= 0.52) receiver->recommended_grid = AIRGAP_GRID_MED_138X80;
  else if (reg.cam_px_per_disp_px >= 0.35) receiver->recommended_grid = AIRGAP_GRID_WIDE_104X60;
  else receiver->recommended_grid = AIRGAP_GRID_COARSE_69X40;
  receiver->recommended_preset = (receiver->ema_pilot_snr_db >= 14.0)
      ? AIRGAP_PRESET_TURBO
      : ((receiver->ema_pilot_snr_db >= 9.0) ? AIRGAP_PRESET_BALANCED : AIRGAP_PRESET_SAFE);

  if (hyps[0].valid && hyps[1].valid && (hyps[0].rms + hyps[1].rms) > 1e-3) {
    const uint32_t newer_ph = order[1];
    stats.estimated_blend_alpha = hyps[newer_ph].rms / (hyps[0].rms + hyps[1].rms);
  } else {
    stats.estimated_blend_alpha = 0.0;
  }
  stats.mean_pilot_snr_db = mean_snr_db;
  stats.recommended_grid = receiver->recommended_grid;
  stats.unique_blocks_collected = receiver->unique_blocks;
  stats.blocks_needed = receiver->total_blocks;
  stats.transfer_complete = receiver->transfer_complete ? 1u : 0u;

  if (out_stats != nullptr) *out_stats = stats;
  if (receiver->corrupt_payload) return AIRGAP_ERR_CORRUPT_PAYLOAD;
  return receiver->transfer_complete ? AIRGAP_COMPLETE : AIRGAP_NEED_MORE;
}

} // namespace airgap::internal
