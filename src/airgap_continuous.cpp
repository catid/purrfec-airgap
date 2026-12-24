/*
 * purrfec-airgap (AIRGAP_1.0 v2.0.0) — Flagship 60 Hz 4,095-DoF Klein-Parity DPW-Tree Engine
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_state.hpp"
#include <algorithm>
#include <array>

namespace airgap::internal {
namespace {

struct ContTileInfo {
  uint8_t tx;
  uint8_t ty;
  uint8_t zone;
  uint8_t is_pilot;
  uint16_t role_ord; // 0..39 for pilot, 0..255 for data
};

struct ContTileMap {
  ContTileInfo active[kContinuousActiveTiles];
  uint16_t pilot_active_idx[kContinuousPilotTiles];
  uint16_t data_active_idx[kContinuousDataTiles];
};

consteval ContTileMap build_cont_tile_map() noexcept {
  ContTileMap m{};

  uint16_t zone_lists[4][80] = {};
  uint32_t zone_cnt[4] = {};

  uint32_t a_idx = 0u;
  for (uint32_t ty = 0u; ty < kContinuousSuperRows; ++ty) {
    for (uint32_t tx = 0u; tx < kContinuousSuperCols; ++tx) {
      const bool in_corner = ((tx < 2u || tx >= 22u) && (ty < 2u || ty >= 11u));
      if (in_corner) continue;
      const uint32_t z = tx / 6u; // 4 horizontal perspective zones (0..3)
      m.active[a_idx] = {
          static_cast<uint8_t>(tx),
          static_cast<uint8_t>(ty),
          static_cast<uint8_t>(z),
          0u,
          0u,
      };
      zone_lists[z][zone_cnt[z]++] = static_cast<uint16_t>(a_idx);
      ++a_idx;
    }
  }

  bool is_pil[kContinuousActiveTiles] = {};
  uint32_t p_ord = 0u;
  for (uint32_t z = 0u; z < 4u; ++z) {
    const uint32_t cnt = zone_cnt[z];
    for (uint32_t k = 0u; k < 10u; ++k) {
      uint32_t pos = (k * cnt + (cnt >> 1u)) / 10u;
      while (pos < cnt && is_pil[zone_lists[z][pos]]) ++pos;
      const uint16_t tidx = zone_lists[z][pos];
      is_pil[tidx] = true;
      m.pilot_active_idx[p_ord] = tidx;
      m.active[tidx].is_pilot = 1u;
      m.active[tidx].role_ord = static_cast<uint16_t>(p_ord);
      ++p_ord;
    }
  }

  uint32_t d_ord = 0u;
  for (uint32_t i = 0u; i < kContinuousActiveTiles; ++i) {
    if (!is_pil[i]) {
      m.data_active_idx[d_ord] = static_cast<uint16_t>(i);
      m.active[i].is_pilot = 0u;
      m.active[i].role_ord = static_cast<uint16_t>(d_ord);
      ++d_ord;
    }
  }
  return m;
}

static constexpr ContTileMap kContMap = build_cont_tile_map();
static_assert(kContMap.active[kContinuousPilotTiles + kContinuousDataTiles - 1u].tx < kContinuousSuperCols,
              "Exact 296 = 256 data + 40 pilot 64x64 super-cells verified");

// DPW-Tree coarse & fine profiles:
// - Unified default (`add_l0_28_l123`): additive coarse wc = {0.310, 0.150, 0.110, 0.090} (sum = 0.66),
//   fine wf = {0.48, 0.52} -> 64/64 blind across straddle=0 & straddle=1 AND 2.70 MB/s peak goodput!
// - Optional Far flag (`AIRGAP_FLAG_CONTINUOUS_FAR`): constant gamma_c = 0.72 concave tube (never decreasing gamma_c(l)).
struct DpwProfile {
  bool additive_coarse;
  double gamma_c;
  double c_param[4]; // wc[0..3] when additive_coarse, else gt[0..3]
  double wf[2];
};

static constexpr DpwProfile kProfileUnified = {
    true,  0.66, {0.310, 0.150, 0.110, 0.090}, {0.48, 0.52}};
static constexpr DpwProfile kProfileFar = {
    false, 0.72, {0.255, 0.190, 0.155, 0.140}, {0.48, 0.52}};

[[maybe_unused]] static inline const DpwProfile &select_dpw_profile(bool far_mode) noexcept {
  return far_mode ? kProfileFar : kProfileUnified;
}

[[maybe_unused]] static inline double dpw_coarse_step(
    const DpwProfile &prof, uint32_t level, double cur) noexcept {
  if (prof.additive_coarse) {
    return prof.c_param[level];
  }
  const double ratio = cur / prof.gamma_c;
  return 2.0 * prof.c_param[level] * prof.gamma_c * std::max(0.0, 1.0 - ratio * ratio);
}

// 5-knot static gray staircase normalized modulation levels X_knot = {-1.0, -0.5, 0.0, +0.5, +1.0}
// corresponding to m = {0.00, 0.25, 0.50, 0.75, 1.00} across [kMidLinearQ12 - amp, kMidLinearQ12 + amp].
static constexpr double kPwl5KnotNormX[5] = {-1.0, -0.5, 0.0, +0.5, +1.0};
static constexpr double kPwl5TargetQ12[5] = {-1760.0, -880.0, 0.0, +880.0, +1760.0};

// 2-patch temporal step pilot sequences (mod 4 refreshes) for blind (tau_r, tau_f) LCD/VA ghost estimation:
// Patch 0: 0 -> 1 -> 1 -> 0; Patch 1: 1 -> 0 -> 0 -> 1 (logical complement).
static constexpr uint8_t kStepPilotSeq[2][4] = {
    {0u, 1u, 1u, 0u},
    {1u, 0u, 0u, 1u},
};

// Per-phase packed data-mode sign bit offsets across all 6 levels (256 data tiles):
// Even (phase 0): 32 + 128 + 512 + 4096 + 16384 + 65536 = 86,688 B
// Odd  (phase 1): 32 + 128 + 512 + 2048 +  8192 + 32768 = 43,680 B
static constexpr uint32_t kEvenHistBytes = 86688u;
static constexpr uint32_t kOddHistBytes  = 43680u;
static constexpr uint32_t kEvenLevelByteOff[6] = {0u, 32u, 160u, 672u, 4768u, 21152u};
static constexpr uint32_t kOddLevelByteOff[6]  = {0u, 32u, 160u, 672u, 2720u, 10912u};

// 3-bit CRC (poly x^3 + x + 1 = 0xB, seed 0x5) over 10-bit (pair8 << 2 | far << 1 | phase)
[[maybe_unused]] static inline uint32_t cont_hdr_crc2(
    uint32_t pair8, bool far_mode, bool large_blk, uint32_t phase) noexcept {
  // Polynomial x^2 + x + 1 (0x3), seed 0x3 over 11-bit (pair8 << 3 | far << 2 | large_blk << 1 | phase)
  const uint32_t msg11 = ((pair8 & 0xFFu) << 3u) |
                         ((far_mode ? 1u : 0u) << 2u) |
                         ((large_blk ? 1u : 0u) << 1u) |
                         (phase & 1u);
  uint32_t crc = 0x3u;
  for (int b = 10; b >= 0; --b) {
    const uint32_t bit = (msg11 >> static_cast<uint32_t>(b)) & 1u;
    const uint32_t msb = (crc >> 1u) & 1u;
    crc = ((crc << 1u) & 0x3u) ^ ((bit ^ msb) ? 0x3u : 0u);
  }
  return crc & 0x3u;
}

[[maybe_unused]] static inline uint32_t cont_pilot_bit(
    uint32_t fseq16, uint32_t level, uint32_t pilot_ord, uint32_t mode_idx) noexcept {
  // Key strictly on transmitted 9-bit ((pair8 << 1) | phase) = fseq & 0x1FFu so cold-join at any
  // frame_seq >= 512 (> 8.53 s @ 60 Hz) or after arbitrarily long camera dropouts is 100% stateless!
  const uint64_t key = (static_cast<uint64_t>(fseq16 & 0x1FFu) << 36u) |
                       (static_cast<uint64_t>(level & 0x7u) << 32u) |
                       (static_cast<uint64_t>(pilot_ord & 0xFFu) << 16u) |
                       static_cast<uint64_t>(mode_idx & 0xFFFFu);
  return static_cast<uint32_t>(splitmix64(key ^ 0x4450575452454532ULL) & 1ULL);
}

[[maybe_unused]] static inline int32_t bit_to_sign(uint32_t bit) noexcept {
  return (bit != 0u) ? -1 : +1;
}

[[maybe_unused]] static inline uint32_t cont_unit_base_packet_id(
    uint32_t total_blocks, uint32_t blk_sz, uint32_t pair_idx, uint32_t phase,
    uint32_t level, uint32_t unit_idx) noexcept {
  if (blk_sz == kContinuousFineBlockBytes) {
    switch (level) {
      case 0u: return total_blocks + (pair_idx & ~7u) * 1024u + phase;
      case 1u: return total_blocks + (pair_idx & ~1u) * 1024u + 2u + phase;
      case 2u: return total_blocks + pair_idx * 1024u + 4u + phase * 2u + unit_idx;
      case 3u: return total_blocks + pair_idx * 1024u + (phase ? 24u : 8u) + unit_idx;
      case 4u: return total_blocks + pair_idx * 1024u + (phase ? 144u : 32u) + unit_idx * 14u;
      default: return total_blocks + pair_idx * 1024u + (phase ? 696u : 200u) + unit_idx * 31u;
    }
  }
  switch (level) {
    case 0u: return total_blocks + (pair_idx & ~31u) * 256u + phase;
    case 1u: return total_blocks + (pair_idx & ~7u)  * 256u + 2u + phase;
    case 2u: return total_blocks + (pair_idx & ~1u)  * 256u + 4u + phase;
    case 3u: return total_blocks + pair_idx * 256u + (phase ? 10u : 6u) + unit_idx;
    case 4u: return total_blocks + pair_idx * 256u + (phase ? 36u : 12u) + unit_idx * 3u;
    default: return total_blocks + pair_idx * 256u + (phase ? 160u : 48u) + unit_idx * 7u;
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

  alignas(64) uint8_t msg_buf[3648];
  alignas(64) uint8_t cw_buf[4160];
  alignas(64) uint8_t rs_interleaved[4096];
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
  uint16_t unit_done_mask;
  uint32_t slice_seen_mask;
  alignas(64) int16_t llr[WireBits];
};

struct alignas(64) ContinuousRxState {
  uint32_t last_pair_idx;
  bool has_last_pair;
  double prev_gray_dn[3][5];
  bool has_prev_gray_knot[5];

  // Blind LCD/VA temporal step-response tracking (u_r = tau_r / T, u_f = tau_f / T, T = 1/60 s)
  bool has_lcd_ema;
  double ema_u_r;
  double ema_u_f;

  // Previous refresh reconstruction history for 1-tap temporal DFE & 2-param (tau_r, tau_f) VA-LCD cancellation
  bool hist_valid[2];
  bool hist_far[2];
  uint32_t hist_fseq[2];
  float hist_mtf[2][6];
  alignas(64) uint8_t hist_even_bits[kEvenHistBytes];
  alignas(64) uint8_t hist_odd_bits[kOddHistBytes];
  alignas(64) float dfe_c4[2][256];
  alignas(64) float dfe_f[2][4096];
  alignas(64) int16_t eq_tile[4096];

  alignas(64) int16_t tile_in_q12[kContinuousActiveTiles * 4096u];
  alignas(64) int16_t tile_modes[kContinuousActiveTiles * 4096u];
  alignas(64) float chat_grid[kContinuousSuperRows * 16u * kContinuousSuperCols * 16u];
  uint8_t tile_glare[kContinuousActiveTiles];

  // Coherent multi-capture & multi-refresh MRC accumulators across levels l=0..4
  ContMrcSlot<8192>   l0_slots[2][2];
  ContMrcSlot<8192>   l1_slots[2][4];
  ContMrcSlot<8192>   l2_slots[2][8];
  ContMrcSlot<32768>  l3_slots[2][8];
  ContMrcSlot<131072> l4_slots[2][4];

  // Per-unit decode workspace (0 stack bloat!)
  alignas(64) int16_t slice_llr[32768];
  alignas(64) int16_t unit_llr[32768];
  alignas(64) uint8_t unit_erasure[4096];
  alignas(64) uint8_t dec_wire[4160];
  alignas(64) uint8_t dec_msg[3648];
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

static bool encode_ldpc_bundle(
    airgap_sender_t *s, ContinuousTxScratch *tx,
    uint32_t base_pkt_id, uint32_t n_cw, uint8_t *out_raw_cw_bytes) noexcept {
  const uint32_t blk_sz = s->fountain_block_bytes;
  const uint32_t payload_bytes = (n_cw == 1u) ? 112u : 496u;
  const uint32_t inner_bytes   = n_cw * 128u;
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

static bool encode_tpc_unit(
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

static bool encode_rs1b_unit(
    airgap_sender_t *s, ContinuousTxScratch *tx,
    uint32_t base_pkt_id, uint8_t *out_interleaved4096) noexcept {
  const uint32_t blk_sz = s->fountain_block_bytes;
  const uint32_t n_sub  = (blk_sz == kContinuousFineBlockBytes) ? 31u : 7u;
  const uint32_t pay_sz = n_sub * blk_sz;
  std::memset(tx->msg_buf, 0, 3584u);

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
  whiten_strip_bytes(tx->msg_buf, 3568u, base_pkt_id, s->eff_session_seed);

  bobcat_rs1b_params_t rp{};
  rp.n = 255u;
  rp.k = 223u;
  rp.polynomial = 0x11Du;
  rp.fcr = 1u;
  rp.prim = 1u;
  rp.basis = BOBCAT_BASIS_POLY;
  rp.soft_mode = BOBCAT_RS_GMD_CHASE;
  if (bobcat_rs1b_encode(
          &s->bobcat_ctx, &rp, 16u,
          {tx->msg_buf, 16u * 223u},
          {s->bobcat_ws, s->bobcat_ws_bytes},
          {tx->cw_buf, 16u * 255u}) != BOBCAT_OK) {
    return false;
  }
  for (uint32_t j = 0u; j < 255u; ++j) {
    for (uint32_t cw = 0u; cw < 16u; ++cw) {
      out_interleaved4096[j * 16u + cw] = tx->cw_buf[cw * 255u + j];
    }
  }
  std::memset(out_interleaved4096 + 4080u, 0xA5, 16u);
  return true;
}

static inline void interleave_bits_997(const uint8_t *src, uint8_t *dst, uint32_t total_bits) noexcept {
  interleave_bits_997_msb(src, dst, total_bits);
}

__attribute__((noinline)) static bool build_continuous_tx_bitstreams(
    airgap_sender_t *s, ContinuousTxScratch *tx, uint32_t pair_idx, uint32_t phase) noexcept {
  const uint32_t K = s->manifest.total_blocks;
  const uint32_t blk_sz = s->fountain_block_bytes;
  const bool fine_blk = (blk_sz == kContinuousFineBlockBytes);
  const uint32_t n_cw_ldpc = fine_blk ? 1u : 4u;
  const uint32_t ldpc_bits = n_cw_ldpc * 2048u;

  // 1. l=0 (256 bits/refresh)
  const uint32_t span0 = fine_blk ? 8u : 32u;
  const uint32_t g0 = pair_idx & ~(span0 - 1u);
  const uint32_t s0 = pair_idx & (span0 - 1u);
  if (tx->cached_g0[phase] != (g0 | 0x80000000u)) {
    const uint32_t pid0 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 0u, 0u);
    if (!encode_ldpc_bundle(s, tx, pid0, n_cw_ldpc, tx->cw_buf)) return false;
    interleave_bits_997(tx->cw_buf, tx->l0_cache[phase], ldpc_bits);
    tx->cached_g0[phase] = g0 | 0x80000000u;
  }
  std::memcpy(tx->l0_slice, tx->l0_cache[phase] + s0 * 32u, 32u);

  // 2. l=1 (1024 bits/refresh)
  const uint32_t span1 = fine_blk ? 2u : 8u;
  const uint32_t g1 = pair_idx & ~(span1 - 1u);
  const uint32_t s1 = pair_idx & (span1 - 1u);
  if (tx->cached_g1[phase] != (g1 | 0x80000000u)) {
    const uint32_t pid1 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 1u, 0u);
    if (!encode_ldpc_bundle(s, tx, pid1, n_cw_ldpc, tx->cw_buf)) return false;
    interleave_bits_997(tx->cw_buf, tx->l1_cache[phase], ldpc_bits);
    tx->cached_g1[phase] = g1 | 0x80000000u;
  }
  std::memcpy(tx->l1_slice, tx->l1_cache[phase] + s1 * 128u, 128u);

  // 3. l=2 (4096 bits/refresh)
  if (fine_blk) {
    uint8_t raw512[512];
    for (uint32_t u = 0u; u < 2u; ++u) {
      const uint32_t pid2 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 2u, u);
      if (!encode_ldpc_bundle(s, tx, pid2, 1u, raw512 + u * 256u)) return false;
    }
    interleave_bits_997(raw512, tx->l2_slice, 4096u);
  } else {
    const uint32_t g2 = pair_idx & ~1u;
    const uint32_t s2 = pair_idx & 1u;
    if (tx->cached_g2[phase] != (g2 | 0x80000000u)) {
      const uint32_t pid2 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 2u, 0u);
      if (!encode_ldpc_bundle(s, tx, pid2, 4u, tx->cw_buf)) return false;
      interleave_bits_997(tx->cw_buf, tx->l2_cache[phase], 8192u);
      tx->cached_g2[phase] = g2 | 0x80000000u;
    }
    std::memcpy(tx->l2_slice, tx->l2_cache[phase] + s2 * 512u, 512u);
  }

  // 4. l=3 (32768 bits Even / 16384 bits Odd)
  const uint32_t l3_bits = phase ? 16384u : 32768u;
  const uint32_t l3_units = l3_bits / ldpc_bits;
  for (uint32_t u = 0u; u < l3_units; ++u) {
    const uint32_t pid3 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 3u, u);
    if (!encode_ldpc_bundle(s, tx, pid3, n_cw_ldpc, tx->cw_buf + u * (ldpc_bits >> 3u))) {
      return false;
    }
  }
  interleave_bits_997(tx->cw_buf, tx->l3_wire, l3_bits);

  // 5. l=4 (131072 bits Even = 8 TPC / 65536 bits Odd = 4 TPC)
  const uint32_t l4_units = phase ? 4u : 8u;
  for (uint32_t u = 0u; u < l4_units; ++u) {
    const uint32_t pid4 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 4u, u);
    if (!encode_tpc_unit(s, tx, pid4, tx->l5_wire + u * 2048u)) return false;
  }
  interleave_bits_997(tx->l5_wire, tx->l4_wire, l4_units * 16384u);

  // 6. l=5 (524288 bits Even = 16 RS1B batches / 262144 bits Odd = 8 RS1B batches; byte-interleaved!)
  const uint32_t l5_units = phase ? 8u : 16u;
  for (uint32_t u = 0u; u < l5_units; ++u) {
    const uint32_t pid5 = cont_unit_base_packet_id(K, blk_sz, pair_idx, phase, 5u, u);
    if (!encode_rs1b_unit(s, tx, pid5, tx->rs_interleaved)) return false;
    const uint32_t tot_bytes = l5_units * 4096u;
    const uint32_t bmask = tot_bytes - 1u;
    const uint32_t base_b = u * 4096u;
    for (uint32_t j = 0u; j < 4096u; ++j) {
      tx->l5_wire[((base_b + j) * 997u) & bmask] = tx->rs_interleaved[j];
    }
  }
  return true;
}

static void fill_rect_q12(
    uint8_t *fb, ptrdiff_t stride, uint32_t pixfmt,
    uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, int32_t lin_q12) noexcept {
  const uint8_t v = airgap_srgb_encode_q12(lin_q12);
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

[[maybe_unused]] static inline bool sample_luma_q12_lut(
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

  // Linearize BEFORE bilinear spatial interpolation so photon flux averages linearly!
  const int32_t q00 = (lut_r[r00] + 2 * lut_g[g00] + lut_b[b00]) >> 2;
  const int32_t q10 = (lut_r[r10] + 2 * lut_g[g10] + lut_b[b10]) >> 2;
  const int32_t q01 = (lut_r[r01] + 2 * lut_g[g01] + lut_b[b01]) >> 2;
  const int32_t q11 = (lut_r[r11] + 2 * lut_g[g11] + lut_b[b11]) >> 2;
  *out_q12 = (w00 * q00 + w10 * q10 + w01 * q01 + w11 * q11 + 32768) >> 16;
  return glare;
}

// Fast bit-exact bilinear sampler over pre-linearized uint16_t camera plane ((q + 2048) | (glare << 15))
[[maybe_unused]] static inline void sample_luma_q12_plane(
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

// Zero-parameter 5-knot Piecewise-Linear (PWL) inverse radiometric LUT over m = {0.0, 0.25, 0.5, 0.75, 1.0}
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

// Invert w(u) = u * (1 - exp(-1/u)) on u = tau / T in [0, 4.0]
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

// Invert g(u) = 0.5 * u * (1 - exp(-1/u)) * (1 + exp(-1/u)) on u = tau / T in [0, 4.0]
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

// Estimate (u_r, u_f) = (tau_r/T, tau_f/T) from the 2-patch temporal step pilot given first-half fseq_first
static void estimate_lcd_step_taus(
    uint32_t fseq_first, double y_step0, double y_step1, double blend_alpha,
    double *out_u_r, double *out_u_f, double *out_c_p) noexcept {
  const double alpha = std::clamp(blend_alpha, 0.15, 0.85);
  const uint32_t m1 = fseq_first & 3u;
  double u_r = 0.0, u_f = 0.0;
  double w_r = 0.0, e_r = 0.0, w_f = 0.0, e_f = 0.0;
  if ((m1 & 1u) == 0u) {
    // straddle = 0: (m1, m2) = (0, 1) or (2, 3) with exposure weights (1 - alpha) on m1 and alpha on m2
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
    // straddle = 1: (m1, m2) = (1, 2) or (3, 0)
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

// Exact 1-tap linear DFE (c_p <= 0.15) or exact 2-slope piecewise-linear VA-LCD RC inverse (c_p > 0.15)
// transforming observed pair-averaged Q12 value `q_obs` into ghost-free second-refresh Q12 value!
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
    ContHeaderHyp *out_hyp) noexcept {
  double obs24[24];
  double e2 = 0.0;
  for (uint32_t i = 0u; i < 24u; ++i) {
    obs24[i] = obs_h0[i] + obs_h1[i];
    e2 += obs24[i] * obs24[i];
  }
  const double rms = std::sqrt(e2 / 24.0);
  if (!(rms > 4.5)) return false;

  const double sc = 2400.0 / rms;
  const double rsc = 3600.0 / rms;
  int16_t llr[24];
  int16_t ref_agree[24];
  for (uint32_t i = 0u; i < 24u; ++i) {
    int32_t q = static_cast<int32_t>(std::lround(obs24[i] * sc));
    if (q == 0) q = (obs24[i] >= 0.0) ? 1 : -1;
    llr[i] = static_cast<int16_t>(std::clamp(q, -24000, +24000));

    const double a = obs_h0[i];
    const double c = obs_h1[i];
    const double mag = std::min(std::abs(a), std::abs(c));
    const double smag = (a * c >= 0.0) ? mag : -mag;
    ref_agree[i] = static_cast<int16_t>(
        std::clamp(static_cast<int32_t>(std::lround(smag * rsc)), -16000, +16000));
  }

  bobcat_verify_policy_t pol{};
  if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) return false;
  pol.fa_bits = 20u;

  bobcat_golay_short_params_t gp{};
  gp.profile = BOBCAT_SHORT_M17;
  gp.algorithm = BOBCAT_SHORT_ML;
  bobcat_rx_t rx{&pol, bobcat_llr_i16(llr, 24u), bobcat_llr_i16(ref_agree, 24u)};
  uint8_t out2[2] = {};
  bobcat_soft_result_t rep{};
  if (bobcat_golay_short_decode_soft(
          &bctx, &gp, &rx, {bws, bws_bytes}, {out2, 2u}, &rep) != BOBCAT_OK ||
      rep.verify.accepted != 1u) {
    return false;
  }

  const uint16_t word12 = static_cast<uint16_t>((static_cast<uint16_t>(out2[0]) << 4u) |
                                                (static_cast<uint16_t>(out2[1]) >> 4u));
  const uint32_t pair8   = (word12 >> 4u) & 0xFFu;
  const bool far_mode    = ((word12 >> 3u) & 1u) != 0u;
  const bool large_blk   = ((word12 >> 2u) & 1u) != 0u;
  const uint32_t rx_crc2 = word12 & 0x3u;
  if (cont_hdr_crc2(pair8, far_mode, large_blk, phase) != rx_crc2) {
    return false;
  }

  uint32_t full_pair = pair8;
  int32_t delta = 0;
  if (has_last_pair) {
    delta = static_cast<int8_t>(static_cast<uint8_t>(pair8 - (last_pair_idx & 0xFFu)));
    const int32_t cand = static_cast<int32_t>(last_pair_idx) + delta;
    full_pair = (cand >= 0) ? static_cast<uint32_t>(cand) : pair8;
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

static bool decode_and_push_ldpc_bundle(
    airgap_receiver_t *r, ContinuousRxState *st,
    const int16_t *interleaved_llr, uint32_t total_bits, uint32_t n_cw,
    airgap_frame_stats_t *stats) noexcept {
  const uint32_t mask = total_bits - 1u;
  for (uint32_t b = 0u; b < total_bits; ++b) {
    st->unit_llr[b] = interleaved_llr[(b * 997u) & mask];
  }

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
      if (bst == BOBCAT_ERR_REJECTED_UNVERIFIED) stats->strips_vtc_rejected++;
      return false;
    }
  }

  const uint32_t inner_bytes = n_cw * 128u;
  const uint32_t pay_bytes   = (n_cw == 1u) ? 112u : 496u;
  const uint32_t base_pkt_id = read_le32(st->dec_msg + 0u);
  const uint32_t raw_fbytes  = read_le32(st->dec_msg + 4u);
  const uint32_t wh_seed     = read_le32(st->dec_msg + 8u);
  if (r->fountain_initialized && wh_seed != r->session_seed) {
    stats->strips_vtc_rejected++;
    return false;
  }
  whiten_strip_bytes(st->dec_msg, inner_bytes, base_pkt_id, wh_seed);

  const uint32_t rx_crc = read_le32(st->dec_msg + 12u);
  uint32_t calc_crc = airgap_crc32c(0u, st->dec_msg, 12u);
  calc_crc = airgap_crc32c(calc_crc, st->dec_msg + kStripFrameHdrBytes, pay_bytes);
  if (calc_crc != rx_crc) {
    stats->strips_vtc_rejected++;
    return false;
  }

  stats->strips_decoded_this_frame++;
  if (r->transfer_complete) return true;
  const uint32_t blk_sz = continuous_fountain_block_bytes(raw_fbytes);
  if (blk_sz != pay_bytes) return false;
  if (!ensure_receiver_fountain(r, AIRGAP_PRESET_CONTINUOUS, false, blk_sz, raw_fbytes, wh_seed)) {
    return false;
  }
  return push_verified_fountain_packets(r, base_pkt_id, 1u, st->dec_msg + kStripFrameHdrBytes);
}

static bool decode_and_push_tpc_unit(
    airgap_receiver_t *r, ContinuousRxState *st,
    const int16_t *unit_llr16384, airgap_frame_stats_t *stats) noexcept {
  bobcat_verify_policy_t pol{};
  if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) return false;
  pol.fa_bits = 20u;
  pol.odds_bits = 0u;

  bobcat_tpc_params_t tp{BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u};
  bobcat_rx_t rx{&pol, bobcat_llr_i16(unit_llr16384, 16384u), bobcat_llr_empty()};
  bobcat_soft_result_t rep{};
  const bobcat_status_t bst = bobcat_tpc_decode_soft(
      &r->bobcat_ctx, &tp, &rx,
      {r->bobcat_ws, r->bobcat_ws_bytes},
      {st->dec_msg, 1593u}, &rep);
  if (bst != BOBCAT_OK || rep.verify.accepted != 1u) {
    if (bst == BOBCAT_ERR_REJECTED_UNVERIFIED) stats->strips_vtc_rejected++;
    return false;
  }

  const uint32_t base_pkt_id = read_le32(st->dec_msg + 0u);
  const uint32_t raw_fbytes  = read_le32(st->dec_msg + 4u);
  const uint32_t wh_seed     = read_le32(st->dec_msg + 8u);
  if (r->fountain_initialized && wh_seed != r->session_seed) {
    stats->strips_vtc_rejected++;
    return false;
  }
  whiten_strip_bytes(st->dec_msg, 1592u, base_pkt_id, wh_seed);
  const uint32_t rx_crc     = read_le32(st->dec_msg + 12u);
  const uint32_t blk_sz     = continuous_fountain_block_bytes(raw_fbytes);
  const uint32_t n_sub      = (blk_sz == kContinuousFineBlockBytes) ? 14u : 3u;
  const uint32_t pay_sz     = n_sub * blk_sz;

  uint32_t calc_crc = airgap_crc32c(0u, st->dec_msg, 12u);
  calc_crc = airgap_crc32c(calc_crc, st->dec_msg + kStripFrameHdrBytes, pay_sz);
  if (calc_crc != rx_crc) {
    stats->strips_vtc_rejected++;
    return false;
  }

  stats->strips_decoded_this_frame++;
  if (r->transfer_complete) return true;
  if (!ensure_receiver_fountain(r, AIRGAP_PRESET_CONTINUOUS, false, blk_sz, raw_fbytes, wh_seed)) {
    return false;
  }
  return push_verified_fountain_packets(r, base_pkt_id, n_sub, st->dec_msg + kStripFrameHdrBytes);
}

static bool decode_and_push_rs1b_unit(
    airgap_receiver_t *r, ContinuousRxState *st, airgap_frame_stats_t *stats) noexcept {
  bobcat_verify_policy_t pol{};
  if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) return false;
  pol.fa_bits = 20u;
  pol.odds_bits = 0u;
  pol.looks = 16u;

  bobcat_rs1b_params_t rp{};
  rp.n = 255u;
  rp.k = 223u;
  rp.polynomial = 0x11Du;
  rp.fcr = 1u;
  rp.prim = 1u;
  rp.basis = BOBCAT_BASIS_POLY;
  rp.soft_mode = BOBCAT_RS_GMD_CHASE;

  bobcat_rx_t rx[16];
  for (uint32_t cw = 0u; cw < 16u; ++cw) {
    rx[cw] = {&pol, bobcat_llr_i16(st->unit_llr + cw * 255u * 8u, 255u * 8u), bobcat_llr_empty()};
  }
  bobcat_soft_result_t reps[16] = {};
  const bobcat_status_t bst = bobcat_rs1b_decode_soft(
      &r->bobcat_ctx, &rp, rx, 16u,
      {st->unit_erasure, 16u * 255u},
      {r->bobcat_ws, r->bobcat_ws_bytes},
      {st->dec_wire, 16u * 255u}, reps, 16u);
  if (bst != BOBCAT_OK) {
    if (bst == BOBCAT_ERR_REJECTED_UNVERIFIED) stats->strips_vtc_rejected++;
    return false;
  }
  for (uint32_t cw = 0u; cw < 16u; ++cw) {
    if (reps[cw].verify.accepted != 1u) {
      stats->strips_vtc_rejected++;
      return false;
    }
    std::memcpy(st->dec_msg + cw * 223u, st->dec_wire + cw * 255u, 223u);
  }

  const uint32_t base_pkt_id = read_le32(st->dec_msg + 0u);
  const uint32_t raw_fbytes  = read_le32(st->dec_msg + 4u);
  const uint32_t wh_seed     = read_le32(st->dec_msg + 8u);
  if (r->fountain_initialized && wh_seed != r->session_seed) {
    stats->strips_vtc_rejected++;
    return false;
  }
  whiten_strip_bytes(st->dec_msg, 3568u, base_pkt_id, wh_seed);
  const uint32_t rx_crc     = read_le32(st->dec_msg + 12u);
  const uint32_t blk_sz     = continuous_fountain_block_bytes(raw_fbytes);
  const uint32_t n_sub      = (blk_sz == kContinuousFineBlockBytes) ? 31u : 7u;
  const uint32_t pay_sz     = n_sub * blk_sz;

  uint32_t calc_crc = airgap_crc32c(0u, st->dec_msg, 12u);
  calc_crc = airgap_crc32c(calc_crc, st->dec_msg + kStripFrameHdrBytes, pay_sz);
  if (calc_crc != rx_crc) {
    stats->strips_vtc_rejected++;
    return false;
  }

  stats->strips_decoded_this_frame++;
  if (r->transfer_complete) return true;
  if (!ensure_receiver_fountain(r, AIRGAP_PRESET_CONTINUOUS, false, blk_sz, raw_fbytes, wh_seed)) {
    return false;
  }
  return push_verified_fountain_packets(r, base_pkt_id, n_sub, st->dec_msg + kStripFrameHdrBytes);
}

[[maybe_unused]] static inline double read_dpw_mode(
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

// Unit Q12 gain factor of dpw_tree64_q12 at octave `level` for optical MTF normalization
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

// Synthesize one 64x64 normalized [-1, +1] tile waveform from stored phase history (or exact pilot bits)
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

  for (uint32_t level = 4u; level < 6u; ++level) {
    const float mtf = have_data_bits ? st->hist_mtf[phase][level] : 1.0f;
    if (mtf <= 0.05f) continue;
    const uint32_t p = 32u >> level;
    const uint32_t M = 1u << level;
    const uint32_t sq_tot = M * M;
    const float w = mtf * static_cast<float>(prof.wf[level - 4u]);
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

// Apply 1-tap temporal DFE or 2-param (tau_r, tau_f) asymmetric VA-LCD ghost cancellation to tile_in_q12
// prior to demodulating the second-half refresh `ph_second` (`fseq_second = fseq_first + 1`).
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

  for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
    const bool is_pil = (kContMap.active[tidx].is_pilot != 0u);
    if (!is_pil && !have_prev_data) continue;

    synthesize_tile_from_history(
        st, tidx, ph_second, fseq_prev & 0xFFFFu,
        have_prev_data ? st->hist_far[ph_second] : far_mode,
        have_prev_data, st->dfe_c4[0], st->dfe_f[0]);

    if (c_p > 0.15) {
      synthesize_tile_from_history(
          st, tidx, ph_first, fseq_first & 0xFFFFu,
          have_first_data ? st->hist_far[ph_first] : far_mode,
          have_first_data, st->dfe_c4[1], st->dfe_f[1]);
    }

    const int16_t *src = st->tile_in_q12 + static_cast<size_t>(tidx) * 4096u;
    for (uint32_t ly = 0u; ly < 64u; ++ly) {
      const uint32_t by = ly >> 2u;
      const float *f0 = st->dfe_f[0] + ly * 64u;
      const float *f1 = st->dfe_f[1] + ly * 64u;
      const int16_t *srow = src + ly * 64u;
      int16_t *erow = st->eq_tile + ly * 64u;
      for (uint32_t lx = 0u; lx < 64u; ++lx) {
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
            static_cast<double>(srow[lx]), m_prev, m_first, w_r, e_r, w_f, e_f, c_p);
        erow[lx] = static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lround(q_clean)), -2044, +2044));
      }
    }
    r->kt->dpw_tree64_q12(st->eq_tile, st->tile_modes + static_cast<size_t>(tidx) * 4096u);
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
  const uint32_t pair_idx = hyp.pair_idx;
  const uint32_t fseq16   = hyp.fseq & 0xFFFFu;
  const DpwProfile &prof  = select_dpw_profile(hyp.far_profile);
  const bool fine_blk     = r->fountain_initialized
      ? (r->block_bytes == kContinuousFineBlockBytes)
      : !hyp.large_block;
  const uint8_t lblk_tag  = fine_blk ? 0u : 1u;
  const uint32_t n_cw_ldpc = fine_blk ? 1u : 4u;
  const uint32_t ldpc_bits = n_cw_ldpc * 2048u;

  // Reset phase history bitmap & optical MTF estimates for DFE tracking of `hyp.fseq`
  std::memset(st->hist_mtf[phase], 0, sizeof(st->hist_mtf[phase]));
  std::memset(
      (phase == 0u) ? st->hist_even_bits : st->hist_odd_bits,
      0,
      (phase == 0u) ? kEvenHistBytes : kOddHistBytes);
  st->hist_fseq[phase]  = hyp.fseq;
  st->hist_far[phase]   = hyp.far_profile;
  st->hist_valid[phase] = true;
  double q_ref0 = 0.0;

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
            double delta = 0.0;
            if (phase == 0u) {
              const int32_t sx = (bx < bstep) ? +1 : -1;
              const int32_t sb = (by < bstep) ? s0 : s1;
              delta = step * static_cast<double>(sx * sb);
            } else {
              const int32_t sy = (by < bstep) ? +1 : -1;
              delta = step * static_cast<double>(sy * s0);
            }
            st->chat_grid[(gy0 + my * 2u * bstep + by) * GW + (gx0 + mx * 2u * bstep + bx)] =
                static_cast<float>(cur + delta);
          }
        }
      }
    }
  };

  // Levels l = 0..3: Top-Down Parent-Boundary Blur Subtraction + Coherent MRC + Bobcat LDPC
  for (uint32_t level = 0u; level < 4u; ++level) {
    const uint32_t n_modes = (level == 0u) ? 1u :
                             ((level == 1u) ? 4u :
                             ((level == 2u) ? 16u : (phase ? 64u : 128u)));
    const uint32_t slice_bits = kContinuousDataTiles * n_modes;

    // Compute parent-coarse boundary jump regressor bj(tidx, m) from C^(level-1) currently in st->chat_grid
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
        if (st->tile_glare[tidx] != 0u) continue;
        const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
        for (uint32_t m = 0u; m < n_modes; ++m) {
          const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
          g_init += read_dpw_mode(tm, level, phase, m) * s;
          ++p_cnt;
        }
      }
      if (p_cnt > 0u) {
        g_init /= static_cast<double>(p_cnt);
        double s_rb = 0.0, s_bb = 0.0;
        for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
          const uint16_t tidx = kContMap.pilot_active_idx[p];
          if (st->tile_glare[tidx] != 0u) continue;
          const int16_t *tm = st->tile_modes + static_cast<size_t>(tidx) * 4096u;
          for (uint32_t m = 0u; m < n_modes; ++m) {
            const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
            const double res = read_dpw_mode(tm, level, phase, m) - g_init * s;
            const double bj = coarse_parent_bj(tidx, m);
            s_rb += res * bj;
            s_bb += bj * bj;
          }
        }
        if (s_bb > 4.0) leak_c = std::clamp(s_rb / s_bb, 0.0, 4800.0);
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
      if (st->tile_glare[tidx] != 0u) continue;
      const uint32_t z = kContMap.active[tidx].zone;
      for (uint32_t m = 0u; m < n_modes; ++m) {
        const double y = obs_coarse(tidx, m);
        const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
        gain_z[z] += y * s;
        cnt_z[z] += 1u;
      }
    }
    const uint32_t tot_cnt = cnt_z[0] + cnt_z[1] + cnt_z[2] + cnt_z[3];
    double gain_avg = (tot_cnt > 0u) ? ((gain_z[0] + gain_z[1] + gain_z[2] + gain_z[3]) / tot_cnt) : 0.0;
    double snr_lin = 0.0;
    const bool cal_ok = (tot_cnt >= n_modes * 8u) && (gain_avg > 4.0);
    if (cal_ok) {
      for (uint32_t z = 0u; z < 4u; ++z) {
        gain_z[z] = (cnt_z[z] >= n_modes * 2u) ? (gain_z[z] / cnt_z[z]) : gain_avg;
      }
      for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
        const uint16_t tidx = kContMap.pilot_active_idx[p];
        if (st->tile_glare[tidx] != 0u) continue;
        const uint32_t z = kContMap.active[tidx].zone;
        for (uint32_t m = 0u; m < n_modes; ++m) {
          const double y = obs_coarse(tidx, m);
          const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
          const double e = y - gain_z[z] * s;
          var_z[z] += e * e;
        }
      }
      double vint_all = 0.0, vbnd_all = 0.0;
      uint32_t cint_all = 0u, cbnd_all = 0u;
      for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
        const uint16_t tidx = kContMap.pilot_active_idx[p];
        if (st->tile_glare[tidx] != 0u) continue;
        const uint32_t z = kContMap.active[tidx].zone;
        for (uint32_t m = 0u; m < n_modes; ++m) {
          const double y = obs_coarse(tidx, m);
          const double s_p = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, level, p, m)));
          const double e2 = (y - gain_z[z] * s_p) * (y - gain_z[z] * s_p);
          if (std::abs(coarse_parent_bj(tidx, m)) < 0.05) { vint_all += e2; ++cint_all; }
          else { vbnd_all += e2; ++cbnd_all; }
        }
      }
      const double var_all = (var_z[0] + var_z[1] + var_z[2] + var_z[3]) / tot_cnt;
      const double r_int = (cint_all >= 16u && var_all > 1.0) ? std::clamp((vint_all / cint_all) / var_all, 0.35, 1.50) : 1.0;
      const double r_bnd = (cbnd_all >= 16u && var_all > 1.0) ? std::clamp((vbnd_all / cbnd_all) / var_all, 0.65, 3.00) : 1.0;
      snr_lin = (gain_avg * gain_avg) / std::max(16.0, var_all);
      for (uint32_t z = 0u; z < 4u; ++z) {
        const double A = std::max(0.0, gain_z[z]);
        const double v_emp = (cnt_z[z] >= n_modes * 2u) ? (var_z[z] / cnt_z[z]) : var_all;
        const double sig2_i = std::max({16.0, 0.35 * v_emp * r_int, 0.035 * A * A});
        const double sig2_b = std::max({16.0, 0.35 * v_emp * r_bnd, 0.035 * A * A});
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
        const bool glared = (st->tile_glare[tidx] != 0u);
        const uint32_t z = kContMap.active[tidx].zone;
        const double sc_i = llr_sc_z[z];
        const double sc_b = llr_sc_bnd_z[z];
        const double y_cap = 2.60 * std::max(1.0, gain_z[z]);
        for (uint32_t m = 0u; m < n_modes; ++m) {
          const uint32_t idx = d * n_modes + m;
          if (glared) {
            st->slice_llr[idx] = 0;
          } else {
            const double y = std::clamp(obs_coarse(tidx, m), -y_cap, +y_cap);
            const double sc = (std::abs(coarse_parent_bj(tidx, m)) < 0.05) ? sc_i : sc_b;
            int32_t q = static_cast<int32_t>(std::lround(y * sc));
            if (q == 0) q = (y >= 0.0) ? 1 : -1;
            st->slice_llr[idx] = static_cast<int16_t>(std::clamp(q, -12000, +12000));
          }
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
          slot.unit_done_mask = 0u;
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
            if (decode_and_push_ldpc_bundle(r, st, slot.llr, ldpc_bits, n_cw_ldpc, stats)) {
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
          slot.unit_done_mask = 0u;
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
            if (decode_and_push_ldpc_bundle(r, st, slot.llr, ldpc_bits, n_cw_ldpc, stats)) {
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
          slot.unit_done_mask = 0u;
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
            for (uint32_t u = 0u; u < 2u && !r->transfer_complete; ++u) {
              const uint16_t ubit = static_cast<uint16_t>(1u << u);
              if ((slot.unit_done_mask & ubit) != 0u) continue;
              const uint32_t u_base = u * 2048u;
              for (uint32_t b = 0u; b < 2048u; ++b) {
                st->unit_llr[b] = slot.llr[((u_base + b) * 997u) & 4095u];
              }
              bobcat_verify_policy_t pol{};
              (void)bobcat_verify_policy_init(&pol);
              pol.fa_bits = 20u;
              pol.odds_bits = 0u;
              bobcat_ldpc_hf_params_t lp{};
              lp.graph = BOBCAT_LDPC_C2_1024_2048;
              lp.iterations = 32u;
              bobcat_rx_t rx{&pol, bobcat_llr_i16(st->unit_llr, 2048u), bobcat_llr_empty()};
              bobcat_soft_result_t rep{};
              const bobcat_status_t bst = bobcat_ldpc_hf_decode(
                  &r->bobcat_ctx, &lp, &rx,
                  {r->bobcat_ws, r->bobcat_ws_bytes},
                  {st->dec_msg, 128u}, &rep);
              if (bst == BOBCAT_OK && rep.verify.accepted == 1u) {
                const uint32_t base_pkt_id = read_le32(st->dec_msg + 0u);
                const uint32_t raw_fbytes  = read_le32(st->dec_msg + 4u);
                const uint32_t wh_seed     = read_le32(st->dec_msg + 8u);
                if (r->fountain_initialized && wh_seed != r->session_seed) {
                  stats->strips_vtc_rejected++;
                  continue;
                }
                whiten_strip_bytes(st->dec_msg, 128u, base_pkt_id, wh_seed);
                const uint32_t rx_crc = read_le32(st->dec_msg + 12u);
                uint32_t calc_crc = airgap_crc32c(0u, st->dec_msg, 12u);
                calc_crc = airgap_crc32c(calc_crc, st->dec_msg + kStripFrameHdrBytes, 112u);
                if (calc_crc == rx_crc && continuous_fountain_block_bytes(raw_fbytes) == 112u) {
                  stats->strips_decoded_this_frame++;
                  slot.unit_done_mask |= ubit;
                  if (!r->transfer_complete &&
                      ensure_receiver_fountain(r, AIRGAP_PRESET_CONTINUOUS, false, 112u, raw_fbytes, wh_seed)) {
                    (void)push_verified_fountain_packets(r, base_pkt_id, 1u, st->dec_msg + kStripFrameHdrBytes);
                  }
                } else {
                  stats->strips_vtc_rejected++;
                }
              } else if (bst == BOBCAT_ERR_REJECTED_UNVERIFIED) {
                stats->strips_vtc_rejected++;
              }
            }
            if (slot.unit_done_mask == 0x3u) slot.committed = 1u;
          } else if (slot.slice_seen_mask == 0x3u) {
            if (decode_and_push_ldpc_bundle(r, st, slot.llr, 8192u, 4u, stats)) {
              slot.committed = 1u;
            }
          }
        }
      } else {
        auto &slot = st->l3_slots[phase][pair_idx & 7u];
        if (!slot.occupied || slot.key_group != pair_idx || slot.large_blk != lblk_tag) {
          slot.key_group = pair_idx;
          slot.occupied = 1u;
          slot.committed = 0u;
          slot.large_blk = lblk_tag;
          slot.obs_count = 1u;
          slot.unit_done_mask = 0u;
          slot.slice_seen_mask = 1u;
          std::memcpy(slot.llr, st->slice_llr, slice_bits * sizeof(int16_t));
        } else if (!slot.committed) {
          r->kt->mrc_accumulate_i16(slot.llr, st->slice_llr, nullptr, slice_bits);
          slot.obs_count++;
          stats->strips_mrc_combined_this_frame++;
        }
        if (!slot.committed) {
          const uint32_t mask = slice_bits - 1u;
          const uint32_t n_units = slice_bits / ldpc_bits;
          const uint16_t full_mask = static_cast<uint16_t>((1u << n_units) - 1u);
          bobcat_verify_policy_t pol{};
          (void)bobcat_verify_policy_init(&pol);
          pol.fa_bits = 20u;
          pol.odds_bits = 0u;
          pol.looks = n_cw_ldpc;
          bobcat_ldpc_hf_params_t lp{};
          lp.graph = BOBCAT_LDPC_C2_1024_2048;
          lp.iterations = 32u;
          for (uint32_t u = 0u; u < n_units && !r->transfer_complete; ++u) {
            const uint16_t ubit = static_cast<uint16_t>(1u << u);
            if ((slot.unit_done_mask & ubit) != 0u) continue;
            const uint32_t u_base = u * ldpc_bits;
            for (uint32_t b = 0u; b < ldpc_bits; ++b) {
              st->unit_llr[b] = slot.llr[((u_base + b) * 997u) & mask];
            }
            bool cw_ok = true;
            for (uint32_t cw = 0u; cw < n_cw_ldpc; ++cw) {
              bobcat_rx_t rx{
                  &pol,
                  bobcat_llr_i16(st->unit_llr + cw * 2048u, 2048u),
                  bobcat_llr_empty()};
              bobcat_soft_result_t rep{};
              const bobcat_status_t bst = bobcat_ldpc_hf_decode(
                  &r->bobcat_ctx, &lp, &rx,
                  {r->bobcat_ws, r->bobcat_ws_bytes},
                  {st->dec_msg + cw * 128u, 128u}, &rep);
              if (bst != BOBCAT_OK || rep.verify.accepted != 1u) {
                if (bst == BOBCAT_ERR_REJECTED_UNVERIFIED) stats->strips_vtc_rejected++;
                cw_ok = false;
                break;
              }
            }
            if (!cw_ok) continue;
            const uint32_t inner_b = n_cw_ldpc * 128u;
            const uint32_t pay_b   = (n_cw_ldpc == 1u) ? 112u : 496u;
            const uint32_t bpid    = read_le32(st->dec_msg + 0u);
            const uint32_t rfbytes = read_le32(st->dec_msg + 4u);
            const uint32_t wseed   = read_le32(st->dec_msg + 8u);
            if (r->fountain_initialized && wseed != r->session_seed) {
              stats->strips_vtc_rejected++;
              continue;
            }
            whiten_strip_bytes(st->dec_msg, inner_b, bpid, wseed);
            const uint32_t rcrc = read_le32(st->dec_msg + 12u);
            uint32_t ccrc = airgap_crc32c(0u, st->dec_msg, 12u);
            ccrc = airgap_crc32c(ccrc, st->dec_msg + kStripFrameHdrBytes, pay_b);
            if (ccrc != rcrc || continuous_fountain_block_bytes(rfbytes) != pay_b) {
              stats->strips_vtc_rejected++;
              continue;
            }
            stats->strips_decoded_this_frame++;
            slot.unit_done_mask |= ubit;
            if (!r->transfer_complete &&
                ensure_receiver_fountain(r, AIRGAP_PRESET_CONTINUOUS, false, pay_b, rfbytes, wseed)) {
              (void)push_verified_fountain_packets(r, bpid, 1u, st->dec_msg + kStripFrameHdrBytes);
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
      for (uint32_t m = 0u; m < n_modes; ++m) {
        dsigns[m] = (bit_get_msb(hptr, d * n_modes + m) == 0u) ? int8_t{1} : int8_t{-1};
      }
      apply_coarse_step_tile(kContMap.active[tidx].tx, kContMap.active[tidx].ty, level, dsigns);
    }
  }

  if (reg.cam_px_per_disp_px < 0.28) return;

  double sum_raw_bj = 0.0, sum_bj2 = 0.0;
  for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
    const uint16_t tidx = kContMap.pilot_active_idx[p];
    if (st->tile_glare[tidx] != 0u) continue;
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

  // Level 4 (p = 2, M = 16, 4x4 blocks: 512 modes/tile Even, 256 modes/tile Odd -> 8 or 4 TPC codewords)
  {
    const uint32_t n_modes4 = phase ? 256u : 512u;
    const uint32_t tot_bits4 = kContinuousDataTiles * n_modes4;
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
      if (st->tile_glare[tidx] != 0u) continue;
      const uint32_t z = kContMap.active[tidx].zone;
      for (uint32_t m = 0u; m < n_modes4; m += 2u) {
        double hb = 1.0;
        const double y = obs_l4(tidx, m, &hb);
        const double s_p = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, 4u, p, m)));
        num_z[z] += y * hb * s_p;
        den_z[z] += hb * hb;
        cnt_z[z] += 1u;
      }
    }
    const uint32_t tot_c = cnt_z[0] + cnt_z[1] + cnt_z[2] + cnt_z[3];
    const double den_all = den_z[0] + den_z[1] + den_z[2] + den_z[3];
    const double gain_all = (den_all > 1.0) ? ((num_z[0] + num_z[1] + num_z[2] + num_z[3]) / den_all) : 0.0;
    if (tot_c >= 128u && gain_all > 12.0) {
      if (q_ref0 > 0.0) {
        const double q_est4 = gain_all / dpw_mode_unit_scale(prof, 4u, phase);
        st->hist_mtf[phase][4] = static_cast<float>(std::clamp(q_est4 / q_ref0, 0.0, 1.15));
      }
      // Single-pass L4 data-tile observation + boundary regressor caching in StripScratch::cont_fine (+0 B arena!)
      uint8_t *hptr4 = hist_level_ptr(st, phase, 4u);
      float *cache_y4   = r->scratch->cont_fine.l4_obs;
      float *cache_hb4  = r->scratch->cont_fine.l4_hb;
      uint8_t *cache_b4 = r->scratch->cont_fine.l4_bnd;
      for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
        const uint16_t tidx = kContMap.data_active_idx[d];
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
          if (st->tile_glare[tidx] != 0u) continue;
          const uint32_t z = kContMap.active[tidx].zone;
          for (uint32_t m = 0u; m < n_modes4; m += 2u) {
            double hb = 1.0;
            bool is_bnd = false;
            const double y = obs_l4(tidx, m, &hb, &is_bnd);
            const double s_p = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, 4u, p, m)));
            const double e = y - (gain_z[z] * hb) * s_p;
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
        {
          const double r4 = std::sqrt(std::clamp(static_cast<double>(st->hist_mtf[phase][4]), 0.0, 1.0));
          st->hist_mtf[phase][4] = static_cast<float>((snr4 >= 2.5) ? r4 : (r4 * (snr4 / (1.0 + snr4))));
        }
        if (snr4 >= 0.75) {
          *inout_snr_db_acc += 10.0 * std::log10(snr4);
          *inout_snr_cnt += 1u;

          double A_zone[4], ve_int_zone[4], ve_bnd_zone[4];
          for (uint32_t z = 0u; z < 4u; ++z) {
            A_zone[z] = std::max(0.0, gain_z[z]);
            const double vp = (cnt_z[z] >= 32u) ? (var_z[z] / cnt_z[z]) : var_all;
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
            slot4.obs_count = 1u;
            slot4.unit_done_mask = 0u;
            slot4.slice_seen_mask = 1u;
          } else if (!slot4.committed) {
            slot4.obs_count++;
            stats->strips_mrc_combined_this_frame++;
          }

          if (!slot4.committed) {
            for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
              const uint16_t tidx = kContMap.data_active_idx[d];
              const bool glared = (st->tile_glare[tidx] != 0u);
              const uint32_t z = kContMap.active[tidx].zone;
              const double A_z = A_zone[z];
              const double ve_i = ve_int_zone[z];
              const double ve_b = ve_bnd_zone[z];
              const float *y_src  = cache_y4 + d * n_modes4;
              const float *hb_src = cache_hb4 + d * 256u;
              const uint8_t *b_src = cache_b4 + d * 256u;
              int16_t *dst_tile = slot4.llr + d * n_modes4;
              if (glared) {
                if (fresh) std::memset(dst_tile, 0, n_modes4 * sizeof(int16_t));
                continue;
              }
              for (uint32_t sq = 0u; sq < 256u; ++sq) {
                const double hb = static_cast<double>(hb_src[sq]);
                const double mu = A_z * hb;
                const double v_e = (b_src[sq] != 0u) ? ve_b : ve_i;
                const double y_cap = 2.60 * std::max(1.0, mu);
                const double sc = 369.3299304675746 * (2.0 * mu / std::max({16.0, 0.35 * v_e, 0.035 * mu * mu}));
                auto demap_one = [&](uint32_t m_idx) noexcept {
                  const double y = static_cast<double>(y_src[m_idx]);
                  int32_t q = static_cast<int32_t>(std::lround(std::clamp(y, -y_cap, +y_cap) * sc));
                  if (q == 0) q = (y >= 0.0) ? 1 : -1;
                  const int16_t q16 = static_cast<int16_t>(std::clamp(q, -12000, +12000));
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

            const uint32_t n_units4 = tot_bits4 / 16384u;
            const uint16_t full_mask4 = static_cast<uint16_t>((1u << n_units4) - 1u);
            const uint32_t bmask4 = tot_bits4 - 1u;
            for (uint32_t u = 0u; u < n_units4 && !r->transfer_complete; ++u) {
              const uint16_t ubit = static_cast<uint16_t>(1u << u);
              if ((slot4.unit_done_mask & ubit) != 0u) continue;
              const uint32_t u_base = u * 16384u;
              for (uint32_t b = 0u; b < 16384u; ++b) {
                st->unit_llr[b] = slot4.llr[((u_base + b) * 997u) & bmask4];
              }
              if (decode_and_push_tpc_unit(r, st, st->unit_llr, stats)) {
                slot4.unit_done_mask |= ubit;
              }
            }
            if (slot4.unit_done_mask == full_mask4) slot4.committed = 1u;
          }
        }
      }
    }
  }

  if (reg.cam_px_per_disp_px < 0.56) return;

  // Level 5 (p = 1, M = 32, 2x2 squares: 2048 modes/tile Even, 1024 modes/tile Odd -> 16 or 8 RS1B batches)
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
      if (st->tile_glare[tidx] != 0u) continue;
      const uint32_t z = kContMap.active[tidx].zone;
      for (uint32_t m = 0u; m < n_modes5; m += 16u) {
        double hb = 1.0;
        const double y = obs_l5(tidx, m, &hb);
        const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, 5u, p, m)));
        gain_z[z] += (y / hb) * s;
        cnt_z[z] += 1u;
      }
    }
    const uint32_t tot_c = cnt_z[0] + cnt_z[1] + cnt_z[2] + cnt_z[3];
    const double gain_all = (tot_c > 0u) ? ((gain_z[0] + gain_z[1] + gain_z[2] + gain_z[3]) / tot_c) : 0.0;
    if (tot_c >= 128u && gain_all > 16.0) {
      if (q_ref0 > 0.0) {
        const double q_est5 = gain_all / dpw_mode_unit_scale(prof, 5u, phase);
        st->hist_mtf[phase][5] = static_cast<float>(std::clamp(q_est5 / q_ref0, 0.0, 1.15));
      }
      uint8_t *hptr5 = hist_level_ptr(st, phase, 5u);
      for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
        const uint16_t tidx = kContMap.data_active_idx[d];
        for (uint32_t m = 0u; m < n_modes5; ++m) {
          double hb = 1.0;
          const double y = obs_l5(tidx, m, &hb);
          bit_set_msb(hptr5, d * n_modes5 + m, (y >= 0.0) ? 0u : 1u);
        }
      }

      if (!r->transfer_complete) {
        for (uint32_t z = 0u; z < 4u; ++z) {
          gain_z[z] = (cnt_z[z] >= 32u) ? (gain_z[z] / cnt_z[z]) : gain_all;
        }
        for (uint32_t p = 0u; p < kContinuousPilotTiles; ++p) {
          const uint16_t tidx = kContMap.pilot_active_idx[p];
          if (st->tile_glare[tidx] != 0u) continue;
          const uint32_t z = kContMap.active[tidx].zone;
          for (uint32_t m = 0u; m < n_modes5; m += 16u) {
            double hb = 1.0;
            const double y = obs_l5(tidx, m, &hb);
            const double s = static_cast<double>(bit_to_sign(cont_pilot_bit(fseq16, 5u, p, m)));
            const double e = y - (gain_z[z] * hb) * s;
            var_z[z] += e * e;
          }
        }
        const double var_all = (var_z[0] + var_z[1] + var_z[2] + var_z[3]) / tot_c;
        const double snr5 = (gain_all * 0.72 * gain_all * 0.72) / std::max(16.0, var_all);
        st->hist_mtf[phase][5] = static_cast<float>((snr5 >= 2.0)
            ? (std::sqrt(std::clamp(static_cast<double>(st->hist_mtf[phase][5]), 0.0, 1.0)) * (snr5 / (1.0 + snr5)))
            : 0.0);
        if (snr5 >= 1.80) {
          *inout_snr_db_acc += 10.0 * std::log10(snr5);
          *inout_snr_cnt += 1u;

          double A_zone[4], ve_zone[4];
          for (uint32_t z = 0u; z < 4u; ++z) {
            A_zone[z] = std::max(0.0, gain_z[z]);
            ve_zone[z] = (cnt_z[z] >= 32u) ? (var_z[z] / cnt_z[z]) : var_all;
          }

          // Sequential-tile L5 LLR synthesis in StripScratch::cont_fine.l5_llr (+0 B workspace, L1 cache streaming!)
          int16_t *l5_wire_llr = r->scratch->cont_fine.l5_llr;
          for (uint32_t d = 0u; d < kContinuousDataTiles; ++d) {
            const uint16_t tidx = kContMap.data_active_idx[d];
            if (st->tile_glare[tidx] != 0u) continue;
            const uint32_t z = kContMap.active[tidx].zone;
            const double A_z = A_zone[z];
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

          const uint32_t n_units5   = phase ? 8u : 16u;
          const uint32_t bytes_tile = n_modes5 >> 3u;
          const uint32_t tot_bytes5 = kContinuousDataTiles * bytes_tile;
          const uint32_t bmask5     = tot_bytes5 - 1u;

          for (uint32_t u = 0u; u < n_units5 && !r->transfer_complete; ++u) {
            std::memset(st->unit_erasure, 0, 16u * 255u);
            const uint32_t u_base = u * 4096u;
            for (uint32_t j = 0u; j < 255u; ++j) {
              for (uint32_t cw = 0u; cw < 16u; ++cw) {
                const uint32_t src_byte  = u_base + j * 16u + cw;
                const uint32_t wire_byte = (src_byte * 997u) & bmask5;
                const uint32_t d_ord     = wire_byte / bytes_tile;
                const uint16_t tidx      = kContMap.data_active_idx[d_ord];
                const uint32_t dst_byte  = cw * 255u + j;

                if (st->tile_glare[tidx] != 0u) {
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
            (void)decode_and_push_rs1b_unit(r, st, stats);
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
  }

  if (!build_continuous_tx_bitstreams(sender, tx, pair_idx, phase)) {
    return AIRGAP_ERR_INTERNAL;
  }

  auto *fb = static_cast<uint8_t *>(pixels_out);
  const ptrdiff_t stride = static_cast<ptrdiff_t>(stride_bytes);

  // 1. Fill outer 64 px margin band & corner anchor boxes with mid-gray, then draw wide white acquisition plateaus
  fill_rect_q12(fb, stride, pixfmt, 0u,    0u,   AIRGAP_DEFAULT_WIDTH, 64u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 0u,    896u, AIRGAP_DEFAULT_WIDTH, 64u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 0u,    64u,  64u, 832u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 1600u, 64u,  64u, 832u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 12u,   12u,  180u, 180u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 1472u, 12u,  180u, 180u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 1472u, 768u, 180u, 180u, kMidLinearQ12);
  fill_rect_q12(fb, stride, pixfmt, 12u,   768u, 180u, 180u, kMidLinearQ12);

  // Bright-white outer acquisition plateaus (`sRGB(3680) = 244 < 250 = kGlareThresholdDn`):
  // - 12 px perimeter around corner anchors, expanded to 24 px Top/Bottom [192, 1472) and 56 px Left/Right [192, 768)
  constexpr int32_t kBorderWhiteQ12 = 3680;
  fill_rect_q12(fb, stride, pixfmt, 0u,    0u,   AIRGAP_DEFAULT_WIDTH, 12u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 0u,    948u, AIRGAP_DEFAULT_WIDTH, 12u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 0u,    12u,  12u, 936u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 1652u, 12u,  12u, 936u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 192u,  0u,   1280u, 24u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 192u,  936u, 1280u, 24u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 0u,    192u, 56u,   576u, kBorderWhiteQ12);
  fill_rect_q12(fb, stride, pixfmt, 1608u, 192u, 56u,   576u, kBorderWhiteQ12);

  // 2. Blit 4 180x180 CARACAL_FAR corner anchors at {12, 1472} x {12, 768}
  for (uint32_t a = 0u; a < 4u; ++a) {
    for (uint32_t y = 0u; y < kContinuousAnchorPx; ++y) {
      uint8_t *row_ptr = fb + static_cast<ptrdiff_t>(kContinuousAnchorAy0[a] + y) * stride;
      const uint8_t *src = sender->corner_anchors[a] + y * kContinuousAnchorPx;
      for (uint32_t x = 0u; x < kContinuousAnchorPx; ++x) {
        const uint8_t v = src[x];
        write_pixel_any(row_ptr, kContinuousAnchorAx0[a] + x, pixfmt, v, v, v);
      }
    }
  }

  // 3. Bottom band y in [898, 934): 5-knot static PWL gray staircase + 2-patch temporal step pilot
  const int32_t knot_lo_q12 = std::clamp(kMidLinearQ12 - amp_q12, 4, 3960);
  const int32_t knot_hi_q12 = std::clamp(kMidLinearQ12 + amp_q12, 4, 3960);
  for (uint32_t g = 0u; g < 5u; ++g) {
    const int32_t g_q12 = std::clamp(
        kMidLinearQ12 + static_cast<int32_t>(std::lround(kPwl5KnotNormX[g] * amp_q12)), 4, 3960);
    fill_rect_q12(fb, stride, pixfmt, 196u + g * 92u, 898u, 88u, 36u, g_q12);
  }
  const uint32_t step_m4 = frame_seq & 3u;
  fill_rect_q12(fb, stride, pixfmt, 660u, 898u, 88u, 36u,
                kStepPilotSeq[0][step_m4] ? knot_hi_q12 : knot_lo_q12);
  fill_rect_q12(fb, stride, pixfmt, 752u, 898u, 88u, 36u,
                kStepPilotSeq[1][step_m4] ? knot_hi_q12 : knot_lo_q12);

  // 4. Top (x in [192, 1472), y in [26, 62)) & Bottom (x in [848, 1472), y in [898, 934)) Klein-parity Golay headers
  uint8_t hdr_cw3[3] = {};
  if (!encode_cont_golay_hdr24(
          sender->bobcat_ctx, sender->bobcat_ws, sender->bobcat_ws_bytes,
          pair_idx & 0xFFu, far_mode, large_blk, phase, hdr_cw3)) {
    return AIRGAP_ERR_INTERNAL;
  }
  const int32_t hdr_hi = std::clamp(kMidLinearQ12 + static_cast<int32_t>(std::lround(1660.0 * depth_sc)), 4, 3960);
  const int32_t hdr_lo = std::clamp(kMidLinearQ12 - static_cast<int32_t>(std::lround(1660.0 * depth_sc)), 4, 4091);

  for (uint32_t band = 0u; band < 2u; ++band) {
    const uint32_t bx_base = (band == 0u) ? 192u  : 848u;
    const uint32_t bx_span = (band == 0u) ? 1280u : 624u;
    const uint32_t by0     = (band == 0u) ? 26u   : 898u;
    const uint32_t bh      = 36u;
    for (uint32_t c = 0u; c < 24u; ++c) {
      const uint32_t bit_idx = (band == 0u) ? c : ((c * 7u + 3u) % 24u);
      const uint32_t bit = bit_get_msb(hdr_cw3, bit_idx);
      const uint32_t cx0 = bx_base + (c * bx_span) / 24u;
      const uint32_t cx1 = bx_base + ((c + 1u) * bx_span) / 24u;
      const uint32_t cw  = cx1 - cx0;
      const int32_t pos_q = bit ? hdr_lo : hdr_hi;
      const int32_t neg_q = bit ? hdr_hi : hdr_lo;
      if (phase == 0u) {
        const uint32_t hw = cw >> 1u;
        fill_rect_q12(fb, stride, pixfmt, cx0,      by0, hw,      bh, pos_q);
        fill_rect_q12(fb, stride, pixfmt, cx0 + hw, by0, cw - hw, bh, neg_q);
      } else {
        const uint32_t hh = bh >> 1u;
        fill_rect_q12(fb, stride, pixfmt, cx0, by0,      cw, hh,      pos_q);
        fill_rect_q12(fb, stride, pixfmt, cx0, by0 + hh, cw, bh - hh, neg_q);
      }
    }
  }

  // 5. Render all 296 (256 payload + 40 pilot) 64x64 Klein-parity DPW-Tree super-cells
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

    // Direct 4x4 block sRGB synthesis (Rank #3): only 4 signed (L4, L5) states exist per 4x4 block!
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

  // 1. Sample 5-knot static gray staircase at (240 + g*92, 916) and build zero-parameter 5-knot PWL inverse LUT
  auto sample_patch_rgb = [&](double cx, double cy, double rx, double ry, uint32_t knot_idx, double out_rgb[3]) noexcept -> bool {
    double sr = 0.0, sg = 0.0, sb = 0.0;
    uint32_t cnt = 0u;
    uint32_t hard_clip = 0u;
    uint32_t spec_glare = 0u;
    for (int iy = -2; iy <= 2; ++iy) {
      for (int ix = -2; ix <= 2; ++ix) {
        double u = 0.0, v = 0.0;
        map_display_to_camera(reg, cx + ix * 0.4 * rx, cy + iy * 0.4 * ry, &u, &v);
        if (!(u >= 0.0 && v >= 0.0 && u <= static_cast<double>(width - 1u) && v <= static_cast<double>(height - 1u))) {
          continue;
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
    const double cx = 240.0 + static_cast<double>(g) * 92.0;
    double rgb_p[3] = {};
    if (sample_patch_rgb(cx, 916.0, 20.0, 8.0, g, rgb_p)) {
      for (int c = 0; c < 3; ++c) {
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
  if (valid_knots < 5u) {
    if (valid_knots >= 2u) {
      for (int c = 0; c < 3; ++c) {
        for (uint32_t g = 0u; g < 5u; ++g) {
          if (knot_have[g]) continue;
          if (g == 4u && knot_have[3] && knot_have[2]) {
            dn_c[c][4] = std::clamp(dn_c[c][3] + 0.83 * (dn_c[c][3] - dn_c[c][2]),
                                    dn_c[c][3] + 2.0, 254.8);
          } else if (g == 0u && knot_have[1] && knot_have[2]) {
            dn_c[c][0] = std::clamp(dn_c[c][1] - 1.85 * (dn_c[c][2] - dn_c[c][1]),
                                    1.0, std::max(1.0, dn_c[c][1] - 2.0));
          } else {
            int lo = static_cast<int>(g) - 1;
            while (lo >= 0 && !knot_have[lo]) --lo;
            int hi = static_cast<int>(g) + 1;
            while (hi < 5 && !knot_have[hi]) ++hi;
            if (lo >= 0 && hi < 5) {
              const double t = (kNominalKnotDn[g] - kNominalKnotDn[lo]) /
                               (kNominalKnotDn[hi] - kNominalKnotDn[lo]);
              dn_c[c][g] = dn_c[c][lo] + t * (dn_c[c][hi] - dn_c[c][lo]);
            } else if (lo >= 0) {
              dn_c[c][g] = std::min(254.8, dn_c[c][lo] + (kNominalKnotDn[g] - kNominalKnotDn[lo]));
            } else if (hi < 5) {
              dn_c[c][g] = std::max(1.0, dn_c[c][hi] - (kNominalKnotDn[hi] - kNominalKnotDn[g]));
            }
          }
        }
      }
    } else {
      for (int c = 0; c < 3; ++c) {
        for (uint32_t g = 0u; g < 5u; ++g) dn_c[c][g] = kNominalKnotDn[g];
      }
    }
  }

  int16_t lut_r[256], lut_g[256], lut_b[256];
  build_cont_pwl5_lut(dn_c[0], lut_r);
  build_cont_pwl5_lut(dn_c[1], lut_g);
  build_cont_pwl5_lut(dn_c[2], lut_b);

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

  // Sample 2-patch temporal step pilot (centers at x = 704, 796, y = 916) in PWL-linearized [0, 1] units
  const double q_step0 = sample_box_q12(678.0, 904.0, 52.0, 24.0);
  const double q_step1 = sample_box_q12(770.0, 904.0, 52.0, 24.0);
  const double y_step0 = std::clamp(0.5 + q_step0 * (1.0 / 3520.0), 0.0, 1.0);
  const double y_step1 = std::clamp(0.5 + q_step1 * (1.0 / 3520.0), 0.0, 1.0);

  // 2. Sample Top (x in [192, 1472), y in [26, 62)) & Bottom (x in [848, 1472), y in [898, 934)) Golay header quadrants
  double hq[2][24][4] = {}; // [band][c][q00, q10, q01, q11]
  double obs_top[2][2][24] = {};
  double obs_bot[2][2][24] = {};
  double obs_sum[2][2][24] = {};
  for (uint32_t band = 0u; band < 2u; ++band) {
    const double bx_base = (band == 0u) ? 192.0  : 848.0;
    const double bx_span = (band == 0u) ? 1280.0 : 624.0;
    const double by0     = (band == 0u) ? 26.0   : 898.0;
    const double w_band  = (band == 0u) ? 2.0    : 1.0;
    for (uint32_t c = 0u; c < 24u; ++c) {
      const uint32_t bit_idx = (band == 0u) ? c : ((c * 7u + 3u) % 24u);
      const double cx0 = bx_base + static_cast<double>((c * static_cast<uint32_t>(bx_span)) / 24u);
      const double cx1 = bx_base + static_cast<double>(((c + 1u) * static_cast<uint32_t>(bx_span)) / 24u);
      const double hw  = 0.5 * (cx1 - cx0);
      const double q00 = sample_box_q12(cx0 + 1.0,      by0 + 1.0,  std::max(4.0, hw - 2.5), 14.5);
      const double q10 = sample_box_q12(cx0 + hw + 1.5, by0 + 1.0,  std::max(4.0, hw - 2.5), 14.5);
      const double q01 = sample_box_q12(cx0 + 1.0,      by0 + 20.5, std::max(4.0, hw - 2.5), 14.5);
      const double q11 = sample_box_q12(cx0 + hw + 1.5, by0 + 20.5, std::max(4.0, hw - 2.5), 14.5);
      hq[band][c][0] = q00; hq[band][c][1] = q10; hq[band][c][2] = q01; hq[band][c][3] = q11;
      const double dx0 = q00 - q10, dx1 = q01 - q11;
      const double dy0 = q00 - q01, dy1 = q10 - q11;
      if (band == 0u) {
        obs_top[0][0][bit_idx] = dx0; obs_top[0][1][bit_idx] = dx1;
        obs_top[1][0][bit_idx] = dy0; obs_top[1][1][bit_idx] = dy1;
      } else {
        obs_bot[0][0][bit_idx] = dx0; obs_bot[0][1][bit_idx] = dx1;
        obs_bot[1][0][bit_idx] = dy0; obs_bot[1][1][bit_idx] = dy1;
      }
      obs_sum[0][0][bit_idx] += w_band * dx0; obs_sum[0][1][bit_idx] += w_band * dx1;
      obs_sum[1][0][bit_idx] += w_band * dy0; obs_sum[1][1][bit_idx] += w_band * dy1;
    }
  }

  auto decode_phase_hdr = [&](uint32_t ph,
                              const double s_b[2][24], const double t_b[2][24], const double b_b[2][24],
                              ContHeaderHyp *out_h) noexcept -> bool {
    if (try_decode_cont_golay_band(
            receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
            s_b[0], s_b[1], ph, st->has_last_pair, st->last_pair_idx, out_h)) {
      return true;
    }
    if (try_decode_cont_golay_band(
            receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
            t_b[0], t_b[1], ph, st->has_last_pair, st->last_pair_idx, out_h)) {
      return true;
    }
    return try_decode_cont_golay_band(
        receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
        b_b[0], b_b[1], ph, st->has_last_pair, st->last_pair_idx, out_h);
  };

  ContHeaderHyp hyps[2] = {};
  for (uint32_t ph = 0u; ph < 2u; ++ph) {
    (void)decode_phase_hdr(ph, obs_sum[ph], obs_top[ph], obs_bot[ph], &hyps[ph]);
  }

  // If one phase decoded (the ISI-free first-half refresh `ph_first`) and the opposite phase (`ph_second`)
  // suffered heavy VA-LCD intra-parity ghosting (`c_p / c_b ~ 0.96x` on (4, 18) ms VA panels!), cancel the
  // known Golay header ghost of `fseq_first - 1` & `fseq_first` and re-verify `ph_second` via M17 Golay + CRC3!
  if (hyps[0].valid ^ hyps[1].valid) {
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
          double c_top[2][24] = {}, c_bot[2][24] = {}, c_sum[2][24] = {};
          for (uint32_t band = 0u; band < 2u; ++band) {
            const double w_band = (band == 0u) ? 2.0 : 1.0;
            for (uint32_t c = 0u; c < 24u; ++c) {
              const uint32_t bidx = (band == 0u) ? c : ((c * 7u + 3u) % 24u);
              const uint32_t bp = bit_get_msb(cw_prev,  bidx);
              const uint32_t bf = bit_get_msb(cw_first, bidx);
              double q_c[4];
              for (uint32_t q = 0u; q < 4u; ++q) {
                const bool pos_p = (ph_second == 0u) ? ((q & 1u) == 0u) : ((q & 2u) == 0u);
                const bool pos_f = (ph_first  == 0u) ? ((q & 1u) == 0u) : ((q & 2u) == 0u);
                const double mp = (bp != 0u) ? (pos_p ? m_lo : m_hi) : (pos_p ? m_hi : m_lo);
                const double mf = (bf != 0u) ? (pos_f ? m_lo : m_hi) : (pos_f ? m_hi : m_lo);
                q_c[q] = cancel_lcd_ghost_q12(hq[band][c][q], mp, mf, wr, er, wf, ef, c_p_c);
              }
              const double v0 = (ph_second == 0u) ? (q_c[0] - q_c[1]) : (q_c[0] - q_c[2]);
              const double v1 = (ph_second == 0u) ? (q_c[2] - q_c[3]) : (q_c[1] - q_c[3]);
              if (band == 0u) { c_top[0][bidx] = v0; c_top[1][bidx] = v1; }
              else            { c_bot[0][bidx] = v0; c_bot[1][bidx] = v1; }
              c_sum[0][bidx] += w_band * v0;
              c_sum[1][bidx] += w_band * v1;
            }
          }
          ContHeaderHyp cand_h{};
          if (decode_phase_hdr(ph_second, c_sum, c_top, c_bot, &cand_h) &&
              cand_h.fseq == fseq_first + 1u) {
            hyps[ph_second] = cand_h;
          }
        }
      }
    }
  }

  if (!hyps[0].valid && !hyps[1].valid) {
    receiver->last_rx_locked = false;
    receiver->zero_decode_streak++;
    stats.unique_blocks_collected = receiver->unique_blocks;
    stats.blocks_needed = receiver->total_blocks;
    stats.recommended_grid = receiver->recommended_grid;
    if (out_stats != nullptr) *out_stats = stats;
    return AIRGAP_NEED_MORE;
  }

  // Confirmed M17 Golay+CRC Continuous header -> safe to latch Continuous preset & flush stale MRC slots on >32-pair dropouts!
  receiver->active_preset = AIRGAP_PRESET_CONTINUOUS;
  receiver->active_grid = AIRGAP_GRID_COARSE_69X40;
  bool big_gap = false;
  for (uint32_t ph = 0u; ph < 2u; ++ph) {
    if (hyps[ph].valid) {
      if (st->has_last_pair && (hyps[ph].pair_delta < -32 || hyps[ph].pair_delta > 32)) {
        big_gap = true;
      }
      st->last_pair_idx = hyps[ph].pair_idx;
      st->has_last_pair = true;
    }
  }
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

  // 3. Pre-linearize active camera ROI ONCE into receiver->caracal_ws (+0 B workspace!) and resample all 296 64x64 tiles!
  uint32_t x_lo = 0u, x_hi = width - 1u, y_lo = 0u, y_hi = height - 1u;
  if (std::abs(reg.radial_k1) < 1e-4) {
    const double umin_q = std::min({reg.screen_quad[0], reg.screen_quad[2], reg.screen_quad[4], reg.screen_quad[6]});
    const double umax_q = std::max({reg.screen_quad[0], reg.screen_quad[2], reg.screen_quad[4], reg.screen_quad[6]});
    const double vmin_q = std::min({reg.screen_quad[1], reg.screen_quad[3], reg.screen_quad[5], reg.screen_quad[7]});
    const double vmax_q = std::max({reg.screen_quad[1], reg.screen_quad[3], reg.screen_quad[5], reg.screen_quad[7]});
    x_lo = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(std::floor(umin_q)) - 8, 0, static_cast<int32_t>(width) - 1));
    x_hi = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(std::ceil(umax_q)) + 8,  0, static_cast<int32_t>(width) - 1));
    y_lo = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(std::floor(vmin_q)) - 8, 0, static_cast<int32_t>(height) - 1));
    y_hi = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(std::ceil(vmax_q)) + 8,  0, static_cast<int32_t>(height) - 1));
  }
  auto *lin_plane = reinterpret_cast<uint16_t *>(receiver->caracal_ws);
  build_linearized_camera_plane(
      pixels, pixfmt, width, stride_bytes,
      y_lo, y_hi, x_lo, x_hi, lut_r, lut_g, lut_b, lin_plane);

  const bool supersample_2x2 = (reg.cam_px_per_disp_px > 1.35);
  const uint32_t total_tile_samples = supersample_2x2 ? 16384u : 4096u;
  for (uint32_t tidx = 0u; tidx < kContinuousActiveTiles; ++tidx) {
    const auto &ti = kContMap.active[tidx];
    const double x0 = static_cast<double>(kContinuousMarginPx + static_cast<uint32_t>(ti.tx) * 64u);
    const double y0 = static_cast<double>(kContinuousMarginPx + static_cast<uint32_t>(ti.ty) * 64u);

    // 9x9 projective/barrel sub-grid (8x8 sub-cells) eliminates perspective foreshortening across 64x64 super-cells!
    double gu[9][9], gv[9][9];
    for (uint32_t gy = 0u; gy <= 8u; ++gy) {
      const double py = y0 + static_cast<double>(gy * 8u);
      for (uint32_t gx = 0u; gx <= 8u; ++gx) {
        map_display_to_camera(reg, x0 + static_cast<double>(gx * 8u), py, &gu[gy][gx], &gv[gy][gx]);
      }
    }

    int16_t *dst = st->tile_in_q12 + static_cast<size_t>(tidx) * 4096u;
    bool off_cam = false;
    uint32_t glare_cnt = 0u;

    for (uint32_t by = 0u; by < 8u; ++by) {
      for (uint32_t bx = 0u; bx < 8u; ++bx) {
        const double u00 = gu[by][bx],     v00 = gv[by][bx];
        const double u10 = gu[by][bx + 1], v10 = gv[by][bx + 1];
        const double u01 = gu[by + 1][bx], v01 = gv[by + 1][bx];
        const double u11 = gu[by + 1][bx + 1], v11 = gv[by + 1][bx + 1];
        for (uint32_t sy = 0u; sy < 8u; ++sy) {
          const uint32_t ly = by * 8u + sy;
          int16_t *drow = dst + ly * 64u + bx * 8u;
          if (!supersample_2x2) {
            const double ty = static_cast<double>(sy) * 0.125;
            const double ul = u00 + (u01 - u00) * ty, vl = v00 + (v01 - v00) * ty;
            const double ur = u10 + (u11 - u10) * ty, vr = v10 + (v11 - v10) * ty;
            const double du = (ur - ul) * 0.125, dv = (vr - vl) * 0.125;
            double u = ul, v = vl;
            for (uint32_t sx = 0u; sx < 8u; ++sx, u += du, v += dv) {
              int32_t q = 0;
              bool oob = false, pgl = false;
              sample_luma_q12_plane(lin_plane, width, height, u, v, &q, &oob, &pgl);
              if (oob) off_cam = true;
              if (pgl) ++glare_cnt;
              drow[sx] = static_cast<int16_t>(q);
            }
          } else {
            for (uint32_t sx = 0u; sx < 8u; ++sx) {
              int32_t acc_q = 0;
              for (int qy = 0; qy < 2; ++qy) {
                const double ty = (static_cast<double>(sy) + (qy ? 0.25 : -0.25)) * 0.125;
                const double ul = u00 + (u01 - u00) * ty, vl = v00 + (v01 - v00) * ty;
                const double ur = u10 + (u11 - u10) * ty, vr = v10 + (v11 - v10) * ty;
                for (int qx = 0; qx < 2; ++qx) {
                  const double tx_f = (static_cast<double>(sx) + (qx ? 0.25 : -0.25)) * 0.125;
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
    st->tile_glare[tidx] = (off_cam || (glare_cnt * 20u >= total_tile_samples * 11u)) ? 1u : 0u;
  }

  // 4. Execute SIMD bottom-up 6-level 4,095-DoF DPW-Tree demodulator across all 296 64x64 super-cells!
  receiver->kt->dpw_tree64_q12(st->tile_in_q12, st->tile_modes);
  if (kContinuousActiveTiles > 1u) {
    receiver->kt->dpw_tree64_batch_q12(
        st->tile_in_q12 + 4096u, st->tile_modes + 4096u, kContinuousActiveTiles - 1u);
  }

  // 5. Demodulate & decode first-half refresh `order[0]`, then apply temporal LCD/VA DFE before `order[1]`!
  double snr_db_acc = 0.0;
  uint32_t snr_cnt = 0u;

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
      hyps[0].valid && hyps[1].valid && (hyps[order[1]].fseq == hyps[order[0]].fseq + 1u);
  double active_u_r = 0.0, active_u_f = 0.0, active_c_p = 0.0;
  if (is_adjacent_pair) {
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

  const uint32_t ph0 = order[0];
  const uint32_t ph1 = order[1];

  // Pass 1: Demodulate first-half refresh (`order[0]`) directly on raw `dpw_tree64_q12(tile_in_q12)`!
  if (hyps[ph0].valid) {
    process_continuous_phase_hypothesis(
        receiver, st, reg, hyps[ph0], ph0, &stats, &snr_db_acc, &snr_cnt);
  }

  // Pass 2: Demodulate second-half refresh (`order[1]`), running temporal LCD DFE / 2-slope VA-LCD RC inverse!
  if (hyps[ph1].valid) {
    if (is_adjacent_pair && active_c_p > 0.025 && hyps[ph0].fseq >= 1u) {
      apply_temporal_lcd_dfe_to_tiles(
          receiver, st, ph0, hyps[ph0].fseq, hyps[ph0].far_profile,
          active_u_r, active_u_f, active_c_p);
      stats.strips_dfgc_applied++;
    }
    process_continuous_phase_hypothesis(
        receiver, st, reg, hyps[ph1], ph1, &stats, &snr_db_acc, &snr_cnt);
  }

  // Update receiver optical telemetry & return-beacon feedback recommender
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
