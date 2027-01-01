/*
 * purrfec-airgap (AIRGAP_1.0) — Shared Internal Sender & Receiver Arena Structures
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_STATE_HPP
#define PURRFEC_AIRGAP_STATE_HPP

#include "airgap_internal.hpp"

namespace airgap::internal {

static constexpr uint64_t kSenderMagic   = 0x41495247534E4431ULL; // "AIRGSND1"
static constexpr uint64_t kReceiverMagic = 0x4149524752435631ULL; // "AIRGRCV1"

void clear_receiver_fountain(airgap_receiver_t *receiver) noexcept;

bool ensure_receiver_fountain(
    airgap_receiver_t *r,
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
  size_t   ws_bytes;
  airgap_sender_config_t cfg;
  airgap_backend_t active_backend;
  uint32_t display_profile;
  bool     beacon_rx_enabled;
  bool     transfer_complete;
  uint32_t fountain_block_bytes;
  uint32_t raw_fountain_bytes;
  uint32_t padded_fountain_bytes;
  uint32_t eff_session_seed;
  uint32_t frames_rendered;
  uint64_t emitted_payload_bytes;

  airgap_manifest_t manifest;
  WirehairV3Descriptor wh_desc;
  WirehairV3Encoder *wh_enc;

  uint8_t *cont_scratch;
  size_t   cont_scratch_bytes;

  uint8_t *cam_luma_buf;
  size_t   cam_luma_cap;
  airgap::internal::BeaconBullseyeCand *beacon_cands;
  uint32_t beacon_cands_cap;
  airgap::inner::InnerPlans plans;
};

struct alignas(64) airgap_receiver_t {
  uint64_t magic;
  size_t   ws_bytes;
  airgap_receiver_config_t cfg;
  airgap_backend_t active_backend;
  const airgap::kernels::KernelTable *kt;

  bool     fountain_initialized;
  bool     continuous_initialized;
  bool     transfer_complete;
  bool     corrupt_payload;
  bool     has_latched_epoch;
  bool     has_latched_display_profile;
  uint32_t latched_epoch;
  uint32_t latched_display_profile;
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

  bool     last_rx_locked;
  bool     has_snr_ema;
  double   last_measured_px_per_tile;
  double   ema_pilot_snr_db;

  uint16_t *lin_plane_q12;
  size_t    lin_plane_bytes;
  uint8_t  *wh_arena;
  size_t    wh_arena_bytes;
  uint8_t  *completed_payload;
  size_t    completed_payload_cap;
  uint8_t  *cont_transient;
  size_t    cont_transient_bytes;
  uint8_t  *cont_persistent;
  size_t    cont_persistent_bytes;

  uint64_t seen_packets_bits[4096];

  bool     has_last_diag_fseq;
  uint32_t last_diag_fseq;
  airgap_receiver_diagnostics_t diag;
  airgap::inner::InnerPlans plans;
};

static_assert(sizeof(airgap_receiver_diagnostics_t) == 256u,
              "airgap_receiver_diagnostics_t must have exact 256-byte ABI layout across x86_64/ARM64/wasm32");

#endif /* PURRFEC_AIRGAP_STATE_HPP */
