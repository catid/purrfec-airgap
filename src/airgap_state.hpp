/*
 * purrfec-airgap (AIRGAP_1.0) — Shared Internal Sender & Receiver Arena Structures
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_STATE_HPP
#define PURRFEC_AIRGAP_STATE_HPP

#include "airgap_internal.hpp"

namespace airgap::internal {

static constexpr uint64_t kSenderMagic   = 0x4149524753454E44ULL; // "AIRGSEND"
static constexpr uint64_t kReceiverMagic = 0x4149524752454356ULL; // "AIRGRECV"

struct FrameScheduleEntry {
  uint32_t valid;
  uint32_t frame_seq;
  uint32_t base_packet_id;
  uint32_t grid;
  uint32_t preset;
};

struct MrcRingSlot {
  uint32_t frame_seq;
  uint32_t preset;
  uint32_t grid;
  uint8_t occupied;
  uint8_t committed;
  uint16_t obs_count;
  alignas(64) int16_t accum_llr[kMaxWireBitsPerStrip];
  alignas(64) uint8_t erasure_mask[kMaxWireBytesPerStrip];
  alignas(64) uint8_t committed_syms[kMaxWireBytesPerStrip];
};

struct StripScratch {
  uint32_t cached_map_grid;
  uint16_t active_to_mod[kMaxStripActiveCells];
  uint8_t cell_glare[kMaxModCellsPerStrip];
  struct DiscScratch {
    alignas(64) int16_t cells_y_q12[kMaxModCellsPerStrip * 64u];
    alignas(64) int16_t cells_co_q12[kMaxModCellsPerStrip * 64u];
    alignas(64) int16_t cells_cg_q12[kMaxModCellsPerStrip * 64u];
    alignas(64) int16_t walsh_y[kMaxModCellsPerStrip * 64u];
    alignas(64) int16_t walsh_co[kMaxModCellsPerStrip * 64u];
    alignas(64) int16_t walsh_cg[kMaxModCellsPerStrip * 64u];
  };
  struct ContFineScratch {
    alignas(64) float l4_obs[131072];
    alignas(64) float l4_hb[65536];
    alignas(64) uint8_t l4_bnd[65536];
    alignas(64) int16_t l5_llr[524288];
  };
  union {
    DiscScratch disc;
    ContFineScratch cont_fine;
  };

  alignas(64) int16_t obs_llr[kMaxWireBitsPerStrip];
  alignas(64) uint8_t obs_erasure[kMaxWireBytesPerStrip];
  alignas(64) int16_t deint_llr[kMaxWireBitsPerStrip];
  alignas(64) uint8_t deint_erasure[kMaxWireBytesPerStrip];
  alignas(64) uint8_t dec_wire_buf[kMaxWireBytesPerStrip + 64u];
  alignas(64) uint8_t dec_msg_buf[kMaxInnerDataBytes + 64u];
};

bool ensure_receiver_fountain(
    airgap_receiver_t *r,
    uint32_t preset,
    bool adaptive_subblocks,
    uint32_t blk_sz,
    uint32_t raw_fbytes,
    uint32_t seed) noexcept;

bool push_verified_fountain_packets(
    airgap_receiver_t *r,
    uint32_t base_packet_id,
    uint32_t n_sub,
    const uint8_t *payload_ptr) noexcept;

} // namespace airgap::internal

struct alignas(64) airgap_sender_t {
  uint64_t magic;
  airgap_config_t cfg;
  airgap_backend_t active_backend;
  uint32_t active_preset;
  uint32_t active_grid;
  bool adaptive_subblocks;
  bool beacon_rx_enabled;
  bool has_stepped_mode;
  bool transfer_complete;
  uint32_t mode_word7;
  uint32_t fountain_block_bytes;
  uint32_t raw_fountain_bytes;
  uint32_t padded_fountain_bytes;
  uint32_t eff_session_seed;
  uint32_t next_packet_id;
  uint32_t frames_rendered;
  uint64_t emitted_payload_bytes;

  uint32_t pending_up_grid;
  uint32_t pending_up_preset;
  uint32_t pending_up_count;

  airgap_manifest_t manifest;
  bobcat_context_t bobcat_ctx;
  WirehairV3Descriptor wh_desc;
  WirehairV3Encoder *wh_enc;
  uint8_t *bobcat_ws;
  size_t bobcat_ws_bytes;
  uint8_t *cont_scratch;
  size_t cont_scratch_bytes;

  uint8_t *cam_luma_buf;
  size_t cam_luma_cap;
  uint8_t *caracal_ws;
  size_t caracal_ws_bytes;
  caracal_detection_t *det_scratch16;

  airgap::internal::FrameScheduleEntry frame_ring[16];
  uint8_t corner_anchors[4][airgap::internal::kMaxAnchorPixels * airgap::internal::kMaxAnchorPixels];
  uint8_t interior_anchors[2][airgap::internal::kContinuousInteriorAnchorPx * airgap::internal::kContinuousInteriorAnchorPx];
  uint8_t micro_anchors[4][airgap::internal::kContinuousMicroAnchorPx * airgap::internal::kContinuousMicroAnchorPx];
  alignas(64) uint8_t strip_msg_buf[airgap::internal::kMaxInnerDataBytes + 64u];
  alignas(64) uint8_t strip_cw_buf[airgap::internal::kMaxWireBytesPerStrip + 64u];
  alignas(64) uint8_t strip_interleaved_buf[airgap::internal::kMaxWireBytesPerStrip + 64u];
};

struct alignas(64) airgap_receiver_t {
  uint64_t magic;
  airgap_config_t cfg;
  airgap_backend_t active_backend;
  const airgap::kernels::KernelTable *kt;
  bobcat_context_t bobcat_ctx;

  bool fountain_initialized;
  bool continuous_initialized;
  bool transfer_complete;
  bool corrupt_payload;
  bool active_adaptive_subblocks;
  bool has_latched_epoch;
  uint32_t latched_epoch;
  uint32_t active_preset;
  uint32_t active_grid;
  uint32_t session_seed;
  uint32_t raw_fountain_bytes;
  uint32_t padded_fountain_bytes;
  uint32_t block_bytes;
  uint32_t total_blocks;
  uint32_t final_block_bytes;
  uint32_t unique_blocks;
  airgap_manifest_t manifest;
  WirehairV3Descriptor wh_desc;
  WirehairV3Decoder *wh_dec;

  bool last_rx_locked;
  bool has_snr_ema;
  uint32_t recommended_grid;
  uint32_t recommended_preset;
  uint32_t zero_decode_streak;
  double last_cam_px_per_disp_px;
  double last_measured_px_per_cell;
  double ema_pilot_snr_db;

  uint8_t *cam_luma_buf;
  size_t cam_luma_cap;
  uint8_t *caracal_ws;
  size_t caracal_ws_bytes;
  caracal_detection_t *det_scratch16;
  uint8_t *bobcat_ws;
  size_t bobcat_ws_bytes;
  uint8_t *wh_arena;
  size_t wh_arena_bytes;
  uint8_t *completed_payload;
  size_t completed_payload_cap;
  airgap::internal::StripScratch *scratch;
  airgap::internal::MrcRingSlot *mrc_ring;
  size_t mrc_ring_bytes;
  uint64_t seen_packets_bits[4096];
  uint32_t recent_hi_cursor;
  uint32_t recent_hi_pids[4096];

  bool has_last_diag_fseq;
  bool has_last_good_k1;
  bool has_tracked_roi;
  bool has_last_good_reg;
  uint32_t last_diag_fseq;
  uint32_t tracked_anc_count;
  uint32_t tracked_y0;
  uint32_t tracked_y1;
  uint32_t last_reg_w;
  uint32_t last_reg_h;
  double last_good_k1;
  uint8_t last_anchor_sig[64];
  airgap::internal::ScreenRegistration last_good_reg;
  airgap_receiver_diagnostics_t diag;
};
static_assert(sizeof(airgap_receiver_diagnostics_t) == 256u,
              "airgap_receiver_diagnostics_t must have exact 256-byte ABI layout across x86_64/ARM64/wasm32");

#endif /* PURRFEC_AIRGAP_STATE_HPP */
