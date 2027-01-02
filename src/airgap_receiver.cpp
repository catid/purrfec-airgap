/*
 * purrfec-airgap (AIRGAP_1.0) — Zero-Allocation Pure-Continuous Receiver & Fountain Coordinator
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_state.hpp"
#include <algorithm>

namespace airgap::internal {
namespace {

// Before verification there is no output to copy. Reuse its storage for an
// exact set of high packet IDs. Wirehair admits at most K + extra repairs.
// A short FIFO loses duplicates in a loop of just a few large frames.
static constexpr uint32_t kReceiverExtraRepairs = 64u;
static constexpr uint32_t high_pid_slots(uint32_t blocks) noexcept {
  return 2u * (blocks + kReceiverExtraRepairs);
}

static uint32_t max_receiver_blocks(uint64_t cap) noexcept {
  // continuous_fountain_block_bytes keeps K <= 32776 through the 32 MiB cap.
  static_assert(AIRGAP_MAX_TRANSFER_BYTES + AIRGAP_MANIFEST_WIRE_BYTES <= 32776u * 1024u);
  return static_cast<uint32_t>(std::min<uint64_t>(
      32776u, (cap + AIRGAP_MANIFEST_WIRE_BYTES + 7u) / 8u));
}

static bool query_max_receiver_wh_arena(
    uint64_t max_transfer_bytes, size_t *out_wh_bytes) noexcept {
  static constexpr uint32_t kWhRegimePeaks[] = {
      2u, 3u, 8u, 16u, 32u, 48u, 57u, 63u, 68u, 96u, 128u, 192u, 256u,
      512u, 1024u, 2048u, 3840u, 4096u, 4352u, 6144u, 8192u, 16384u,
      32768u, 58368u, 65536u, 131072u, 262144u,
  };
  size_t max_arena = 0u;
  WirehairV3DecoderOptions dopt{};
  dopt.isa_override = WirehairV3Isa_Auto;
  dopt.max_extra_repairs = kReceiverExtraRepairs;

  auto eval_fb = [&](uint64_t fb, uint32_t bsz) noexcept -> bool {
    WirehairV3Descriptor desc{};
    if (wirehair_v3_descriptor_init(
            &desc, WIREHAIR_V3_PROFILE_DEFAULT, fb, bsz, kDefaultSessionSeed) != WirehairV3_Success) {
      return false;
    }
    WirehairV3Requirements req{};
    if (wirehair_v3_decoder_requirements(&desc, &dopt, &req) != WirehairV3_Success) {
      return false;
    }
    if (req.arena_bytes > static_cast<uint64_t>(SIZE_MAX) - 64ULL) {
      return false;
    }
    if (req.arena_bytes > max_arena) {
      max_arena = static_cast<size_t>(req.arena_bytes);
    }
    return true;
  };

  auto eval_band = [&](uint32_t bsz, uint64_t band_max_raw_fb) noexcept -> bool {
    const uint64_t max_raw_fb = static_cast<uint64_t>(AIRGAP_MANIFEST_WIRE_BYTES) + max_transfer_bytes;
    const uint64_t raw_fb = std::min<uint64_t>(max_raw_fb, band_max_raw_fb);
    const uint64_t min_fb = static_cast<uint64_t>(bsz) * 2ULL;
    const uint64_t padded_fb = (raw_fb < min_fb) ? min_fb : raw_fb;
    if (!eval_fb(padded_fb, bsz)) return false;
    const uint64_t max_k = (padded_fb + static_cast<uint64_t>(bsz) - 1ULL) / static_cast<uint64_t>(bsz);
    for (uint32_t kp : kWhRegimePeaks) {
      if (static_cast<uint64_t>(kp) >= max_k) break;
      if (!eval_fb(static_cast<uint64_t>(kp) * static_cast<uint64_t>(bsz), bsz)) return false;
    }
    return true;
  };

  static constexpr uint32_t kContBsz[8] = {8u, 16u, 32u, 64u, 128u, 256u, 512u, 1024u};
  const uint64_t max_raw_fb = static_cast<uint64_t>(AIRGAP_MANIFEST_WIRE_BYTES) + max_transfer_bytes;
  for (uint32_t i = 0u; i < 8u; ++i) {
    const uint32_t bsz = kContBsz[i];
    const uint64_t band_lo = (i == 0u) ? 0ULL : (static_cast<uint64_t>(kContBsz[i - 1u]) * 32776ULL + 1ULL);
    if (i > 0u && max_raw_fb < band_lo) break;
    const uint64_t band_hi = (bsz < 1024u)
        ? (static_cast<uint64_t>(bsz) * 32776ULL)
        : (static_cast<uint64_t>(AIRGAP_MAX_TRANSFER_BYTES) + AIRGAP_MANIFEST_WIRE_BYTES);
    if (!eval_band(bsz, band_hi)) return false;
  }

  *out_wh_bytes = align_up_64(max_arena);
  return true;
}

struct ReceiverLayout {
  size_t off_hdr;
  size_t off_lin;
  size_t lin_bytes;
  size_t off_wh;
  size_t wh_bytes;
  size_t off_payload;
  size_t payload_bytes;
  size_t off_transient;
  size_t transient_bytes;
  size_t off_persistent;
  size_t persistent_bytes;
  size_t total_bytes;
};

static bool compute_receiver_layout(const airgap_receiver_config_t *cfg, ReceiverLayout *L) noexcept {
  std::memset(L, 0, sizeof(*L));
  L->off_hdr = 0u;
  size_t cur = align_up_64(sizeof(airgap_receiver_t));

  const bool large_cont =
      (static_cast<uint64_t>(AIRGAP_MANIFEST_WIRE_BYTES) + cfg->max_transfer_bytes) > 262208ULL;
  const uint64_t lin_plane_u64 =
      static_cast<uint64_t>(cfg->max_camera_width) *
      static_cast<uint64_t>(cfg->max_camera_height) * sizeof(uint16_t);
  if (lin_plane_u64 > static_cast<uint64_t>(SIZE_MAX) - 64ULL) return false;
  const size_t lin_plane_bytes = static_cast<size_t>(lin_plane_u64);

  L->off_lin = cur;
  L->lin_bytes = align_up_64(lin_plane_bytes);
  if (!add_size_checked(cur, L->lin_bytes, cur)) return false;

  if (!query_max_receiver_wh_arena(cfg->max_transfer_bytes, &L->wh_bytes)) {
    return false;
  }
  L->off_wh = cur;
  if (!add_size_checked(cur, L->wh_bytes, cur)) return false;

  L->off_payload = cur;
  const size_t id_bytes = sizeof(uint32_t) * high_pid_slots(max_receiver_blocks(cfg->max_transfer_bytes));
  const size_t pay_raw = std::max(id_bytes, static_cast<size_t>(cfg->max_transfer_bytes));
  if (pay_raw > SIZE_MAX - 64u) return false;
  L->payload_bytes = align_up_64(pay_raw);
  if (!add_size_checked(cur, L->payload_bytes, cur)) return false;

  const size_t raw_transient = continuous_rx_transient_bytes(
      cfg->max_camera_width, cfg->max_camera_height);
  if (raw_transient == 0u || raw_transient > SIZE_MAX - 64u) return false;
  L->off_transient = cur;
  L->transient_bytes = align_up_64(raw_transient);
  if (!add_size_checked(cur, L->transient_bytes, cur)) return false;

  const size_t raw_persistent = continuous_rx_persistent_bytes(large_cont);
  if (raw_persistent == 0u || raw_persistent > SIZE_MAX - 64u) return false;
  L->off_persistent = cur;
  L->persistent_bytes = align_up_64(raw_persistent);
  if (!add_size_checked(cur, L->persistent_bytes, cur)) return false;

  L->total_bytes = cur;
  return true;
}

} // namespace

void clear_receiver_fountain(airgap_receiver_t *receiver) noexcept {
  receiver->fountain_initialized = false;
  receiver->transfer_complete = false;
  receiver->corrupt_payload = false;
  receiver->has_latched_epoch = false;
  receiver->has_latched_display_profile = false;
  receiver->latched_epoch = 0u;
  receiver->latched_display_profile = 0u;
  receiver->session_seed = 0u;
  receiver->raw_fountain_bytes = 0u;
  receiver->padded_fountain_bytes = 0u;
  receiver->block_bytes = 0u;
  receiver->total_blocks = 0u;
  receiver->final_block_bytes = 0u;
  receiver->unique_blocks = 0u;
  receiver->wh_dec = nullptr;
  std::memset(&receiver->manifest, 0, sizeof(receiver->manifest));
}

bool ensure_receiver_fountain(
    airgap_receiver_t *r,
    uint32_t blk_sz,
    uint32_t raw_fbytes,
    uint32_t seed) noexcept {
  if (raw_fbytes < AIRGAP_MANIFEST_WIRE_BYTES) return false;
  const uint64_t file_est = static_cast<uint64_t>(raw_fbytes) - AIRGAP_MANIFEST_WIRE_BYTES;
  if (file_est > r->cfg.max_transfer_bytes) return false;
  const uint64_t min_fb = static_cast<uint64_t>(blk_sz) * 2ULL;
  const uint64_t padded_fb = (static_cast<uint64_t>(raw_fbytes) < min_fb)
      ? min_fb : static_cast<uint64_t>(raw_fbytes);

  if (r->fountain_initialized) {
    return (r->block_bytes == blk_sz &&
            r->raw_fountain_bytes == raw_fbytes &&
            r->session_seed == seed);
  }

  if (r->cfg.session_seed != 0u &&
      seed != r->cfg.session_seed) {
    return false;
  }

  WirehairV3Descriptor desc{};
  if (wirehair_v3_descriptor_init(
          &desc, WIREHAIR_V3_PROFILE_DEFAULT, padded_fb,
          blk_sz, seed) != WirehairV3_Success) {
    return false;
  }
  WirehairV3DecoderOptions dopt{};
  dopt.isa_override = WirehairV3Isa_Auto;
  dopt.max_extra_repairs = kReceiverExtraRepairs;
  WirehairV3Requirements req{};
  if (wirehair_v3_decoder_requirements(&desc, &dopt, &req) != WirehairV3_Success) {
    return false;
  }
  if (req.arena_bytes > r->wh_arena_bytes || req.block_count > max_receiver_blocks(r->cfg.max_transfer_bytes)) {
    return false;
  }
  WirehairV3Decoder *dec = nullptr;
  if (wirehair_v3_decoder_init(&desc, &dopt, r->wh_arena, r->wh_arena_bytes, &dec) != WirehairV3_Success) {
    return false;
  }

  r->fountain_initialized = true;
  r->session_seed = seed;
  r->raw_fountain_bytes = raw_fbytes;
  r->padded_fountain_bytes = static_cast<uint32_t>(padded_fb);
  r->block_bytes = blk_sz;
  r->total_blocks = req.block_count;
  r->final_block_bytes = req.final_block_bytes;
  r->unique_blocks = 0u;
  r->wh_desc = desc;
  r->wh_dec = dec;
  std::memset(r->seen_packets_bits, 0, sizeof(r->seen_packets_bits));
  std::memset(r->completed_payload, 0xFF, sizeof(uint32_t) * high_pid_slots(r->total_blocks));
  return true;
}

bool push_verified_fountain_packets(
    airgap_receiver_t *r,
    uint32_t base_packet_id,
    uint32_t n_sub,
    const uint8_t *payload_ptr) noexcept {
  if (r->corrupt_payload || payload_ptr == nullptr ||
      n_sub == 0u || n_sub > 8u || base_packet_id >= 0xFFFFFFFFu - n_sub) {
    return false;
  }
  for (uint32_t sb = 0u; sb < n_sub && !r->transfer_complete; ++sb) {
    const uint32_t packet_id = base_packet_id + sb;
    bool is_new_pkt = true;
    if (packet_id < 262144u) {
      const uint64_t bit = uint64_t{1} << (packet_id & 63u);
      if ((r->seen_packets_bits[packet_id >> 6u] & bit) != 0ULL) {
        is_new_pkt = false;
      } else {
        r->seen_packets_bits[packet_id >> 6u] |= bit;
      }
    } else {
      // Multiplicative hashing and linear probing. The reserved sentinel is
      // outside the valid packet range. Do not evict IDs before completion.
      const uint32_t count = high_pid_slots(r->total_blocks);
      const uint32_t hash = packet_id * 2654435761u;
      uint32_t i = static_cast<uint32_t>((static_cast<uint64_t>(hash) * count) >> 32u);
      for (uint32_t probes = 0u; ; ++probes) {
        if (probes == count) {
          // Table full of previously seen high packet IDs: drop cleanly rather
          // than permanently poisoning the session with corrupt_payload.
          is_new_pkt = false;
          break;
        }
        uint8_t *slot = r->completed_payload + sizeof(uint32_t) * i;
        uint32_t key = 0u;
        std::memcpy(&key, slot, sizeof(key));
        if (key == packet_id) {
          is_new_pkt = false;
          break;
        }
        if (key == 0xFFFFFFFFu) {
          std::memcpy(slot, &packet_id, sizeof(packet_id));
          break;
        }
        if (++i == count) i = 0u;
      }
    }
    if (!is_new_pkt) {
      continue;
    }
    const uint32_t pkt_len = (packet_id + 1u == r->total_blocks)
        ? r->final_block_bytes
        : r->block_bytes;
    const WirehairV3Result wr = wirehair_v3_decoder_push_packet(
        r->wh_dec, packet_id,
        payload_ptr + sb * r->block_bytes,
        pkt_len);

    if (wr != WirehairV3_Success && wr != WirehairV3_NeedMore) {
      r->corrupt_payload = true;
      return false;
    }

    ++r->unique_blocks;
    if (wr == WirehairV3_Success) {
      const void *msg_view = nullptr;
      uint64_t msg_bytes = 0u;
      if (wirehair_v3_decoder_message_view(r->wh_dec, &msg_view, &msg_bytes) != WirehairV3_Success ||
          msg_view == nullptr || msg_bytes < r->raw_fountain_bytes) {
        r->corrupt_payload = true;
        return false;
      }
      const auto *fmsg = static_cast<const uint8_t *>(msg_view);
      const uint32_t wire_profile = fmsg[5];
      if (fmsg[0] != 'A' || fmsg[1] != 'G' || fmsg[2] != 'P' || fmsg[3] != '1' ||
          fmsg[4] != 1u || wire_profile > AIRGAP_DISPLAY_FAST_IPS_OLED || fmsg[7] != 0u) {
        r->corrupt_payload = true;
        return false;
      }
      if (r->has_latched_display_profile && wire_profile != r->latched_display_profile) {
        r->corrupt_payload = true;
        return false;
      }
      if (r->has_latched_epoch) {
        const uint32_t fmsg_epoch = fmsg[6];
        if (((fmsg_epoch ^ r->latched_epoch) & 0xFFu) != 0u) {
          r->corrupt_payload = true;
          return false;
        }
      }
      const uint64_t file_bytes = read_le64(fmsg + 8u);
      if (file_bytes > r->completed_payload_cap ||
          AIRGAP_MANIFEST_WIRE_BYTES + file_bytes != r->raw_fountain_bytes) {
        r->corrupt_payload = true;
        return false;
      }
      uint8_t digest[32] = {};
      sha256_compute(fmsg + AIRGAP_MANIFEST_WIRE_BYTES, static_cast<size_t>(file_bytes), digest);
      if (std::memcmp(digest, fmsg + 16u, 32u) != 0) {
        r->corrupt_payload = true;
        return false;
      }

      r->manifest.file_bytes = file_bytes;
      r->manifest.total_blocks = r->total_blocks;
      r->manifest.block_bytes = r->block_bytes;
      r->manifest.session_seed = r->session_seed;
      r->manifest.display_profile = wire_profile;
      std::memcpy(r->manifest.sha256, fmsg + 16u, 32u);
      sanitize_manifest_filename(
          reinterpret_cast<const char *>(fmsg + 48u),
          AIRGAP_MAX_FILENAME_BYTES,
          r->manifest.filename);
      if (file_bytes > 0u) {
        std::memcpy(r->completed_payload, fmsg + AIRGAP_MANIFEST_WIRE_BYTES, static_cast<size_t>(file_bytes));
      }
      r->transfer_complete = true;
    }
  }
  return true;
}

} // namespace airgap::internal

extern "C" {

airgap_status_t airgap_receiver_workspace_size(
    const airgap_receiver_config_t *cfg, size_t *out_bytes) {
  if (cfg == nullptr || out_bytes == nullptr ||
      airgap::internal::spans_overlap(cfg, sizeof(*cfg), out_bytes, sizeof(*out_bytes))) return AIRGAP_ERR_INVALID_ARG;
  if (cfg->abi_version != AIRGAP_ABI_VERSION || cfg->struct_size != sizeof(airgap_receiver_config_t)) {
    return AIRGAP_ERR_ABI_MISMATCH;
  }
  if (!airgap::internal::validate_config(cfg)) return AIRGAP_ERR_INVALID_ARG;
  if (airgap_active_backend(static_cast<int>(cfg->backend)) == AIRGAP_BACKEND_AUTO) {
    return AIRGAP_ERR_UNSUPPORTED_BACKEND;
  }
  airgap::internal::ReceiverLayout L{};
  if (!airgap::internal::compute_receiver_layout(cfg, &L)) return AIRGAP_ERR_INVALID_ARG;
  *out_bytes = L.total_bytes;
  return AIRGAP_OK;
}

airgap_status_t airgap_receiver_init(
    const airgap_receiver_config_t *cfg,
    void *workspace,
    size_t workspace_bytes,
    airgap_receiver_t **out_receiver) {
  if (cfg == nullptr || workspace == nullptr || out_receiver == nullptr ||
      airgap::internal::spans_overlap(cfg, sizeof(*cfg), out_receiver, sizeof(*out_receiver)) ||

      airgap::internal::spans_overlap(workspace, workspace_bytes, out_receiver, sizeof(*out_receiver))) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  *out_receiver = nullptr;
  if (cfg->abi_version != AIRGAP_ABI_VERSION || cfg->struct_size != sizeof(airgap_receiver_config_t)) {
    return AIRGAP_ERR_ABI_MISMATCH;
  }
  if (!airgap::internal::validate_config(cfg)) return AIRGAP_ERR_INVALID_ARG;
  if (!airgap::internal::is_aligned_64(workspace)) return AIRGAP_ERR_UNALIGNED_WORKSPACE;

  const auto *kt = airgap::kernels::get_kernel_table(static_cast<int>(cfg->backend));
  if (kt == nullptr) return AIRGAP_ERR_UNSUPPORTED_BACKEND;

  airgap::internal::ReceiverLayout L{};
  if (!airgap::internal::compute_receiver_layout(cfg, &L)) return AIRGAP_ERR_INVALID_ARG;
  if (workspace_bytes < L.total_bytes) return AIRGAP_ERR_BUFFER_TOO_SMALL;
  if (airgap::internal::spans_overlap(workspace, workspace_bytes, cfg, sizeof(*cfg)) ||
      airgap::internal::spans_overlap(workspace, workspace_bytes, out_receiver, sizeof(*out_receiver))) {
    return AIRGAP_ERR_INVALID_ARG;
  }

  if (!airgap::inner::inner_workspace_supported()) return AIRGAP_ERR_ABI_MISMATCH;

  const airgap_receiver_config_t cfg_snap = *cfg;
  auto *base = static_cast<uint8_t *>(workspace);
  auto *r = reinterpret_cast<airgap_receiver_t *>(base + L.off_hdr);
  std::memset(r, 0, sizeof(*r));
  if (!r->plans.init()) return AIRGAP_ERR_ABI_MISMATCH;
  r->ws_bytes = L.total_bytes;
  r->cfg = cfg_snap;
  r->active_backend = kt->backend;
  r->kt = kt;

  r->lin_plane_q12 = reinterpret_cast<uint16_t *>(base + L.off_lin);
  r->lin_plane_bytes = L.lin_bytes;
  r->wh_arena = base + L.off_wh;
  r->wh_arena_bytes = L.wh_bytes;
  r->completed_payload = base + L.off_payload;
  r->completed_payload_cap = static_cast<size_t>(cfg_snap.max_transfer_bytes);
  r->cont_transient = base + L.off_transient;
  r->cont_transient_bytes = L.transient_bytes;
  r->cont_persistent = base + L.off_persistent;
  r->cont_persistent_bytes = L.persistent_bytes;

  airgap::internal::reset_continuous_receiver(r);
  r->magic = airgap::internal::kReceiverMagic;
  *out_receiver = r;
  return AIRGAP_OK;
}

airgap_status_t airgap_receiver_reset(airgap_receiver_t *receiver) {
  if (receiver == nullptr || receiver->magic != airgap::internal::kReceiverMagic) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  airgap::internal::clear_receiver_fountain(receiver);
  receiver->continuous_initialized = false;
  receiver->last_rx_locked = false;
  receiver->has_snr_ema = false;
  receiver->last_measured_px_per_tile = 0.0;
  receiver->ema_pilot_snr_db = 0.0;
  receiver->has_last_diag_fseq = false;
  receiver->last_diag_fseq = 0u;
  std::memset(&receiver->diag, 0, sizeof(receiver->diag));
  airgap::internal::reset_continuous_receiver(receiver);
  return AIRGAP_OK;
}

airgap_status_t airgap_receiver_push_frame(
    airgap_receiver_t *receiver,
    const airgap_image_t *v, const airgap_frame_meta_t *meta,
    airgap_frame_stats_t *out_stats) {
  if (receiver == nullptr || v == nullptr ||
      receiver->magic != airgap::internal::kReceiverMagic) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  const auto status = airgap::internal::validate_view(v, {receiver,receiver->ws_bytes},
      {out_stats,sizeof(*out_stats)}, meta);
  if (status != AIRGAP_OK) return status;
  const uint32_t width=v->width, height=v->height, pixfmt=v->format;
  const auto *pixels=v->data;
  const auto stride_bytes=v->stride_bytes;
  if (width < 160u || height < 120u || width > receiver->cfg.max_camera_width ||
      height > receiver->cfg.max_camera_height) return AIRGAP_ERR_INVALID_ARG;
  if (meta && (meta->flags & AIRGAP_FRAME_DISCONTINUITY)) {
    airgap::internal::reset_continuous_receiver(receiver);
    receiver->last_rx_locked = receiver->has_last_diag_fseq = receiver->has_snr_ema = false;
  }
  receiver->diag.frames_ingested++;
  if (receiver->corrupt_payload) return AIRGAP_ERR_CORRUPT_PAYLOAD;
  if (receiver->transfer_complete) {
    if (out_stats != nullptr) {
      airgap_frame_stats_t st{};
      st.unique_blocks_collected = receiver->unique_blocks;
      st.blocks_needed = receiver->total_blocks;
      st.manifest_ready = st.transfer_complete = 1u;
      st.detected_display_profile = receiver->latched_display_profile;
      st.measured_px_per_tile = receiver->last_measured_px_per_tile;
      st.mean_pilot_snr_db = receiver->ema_pilot_snr_db;
      *out_stats = st;
    }
    return AIRGAP_COMPLETE;
  }

  const auto result = airgap::internal::ingest_continuous_frame(
      receiver, pixfmt, pixels, width, height, stride_bytes, out_stats);
  if (out_stats && result >= 0) {
    out_stats->manifest_ready = receiver->transfer_complete;
    const auto &d = receiver->diag;
    uint32_t hints = 0;
    if (!receiver->last_rx_locked) hints |= AIRGAP_GUIDANCE_NO_LOCK;
    else {
      if (out_stats->measured_px_per_tile < 16) hints |= AIRGAP_GUIDANCE_TOO_FAR;
      if (d.tiles_glared) hints |= AIRGAP_GUIDANCE_GLARE;
      if (d.tiles_cropped) hints |= AIRGAP_GUIDANCE_CROPPED;
      if (!out_stats->units_decoded_this_frame) hints |= AIRGAP_GUIDANCE_HOLD_STEADY;
    }
    out_stats->guidance_flags = receiver->transfer_complete ? 0 : hints;
  }
  return result;
}

airgap_status_t airgap_receiver_manifest(
    const airgap_receiver_t *receiver, airgap_manifest_t *out_manifest) {
  if (receiver == nullptr || out_manifest == nullptr ||
      receiver->magic != airgap::internal::kReceiverMagic ||
      airgap::internal::spans_overlap(receiver, receiver->ws_bytes, out_manifest, sizeof(*out_manifest))) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (!receiver->transfer_complete) {
    return AIRGAP_NEED_MORE;
  }
  *out_manifest = receiver->manifest;
  return AIRGAP_OK;
}

airgap_status_t airgap_receiver_copy_payload(
    const airgap_receiver_t *receiver,
    void *out_payload,
    size_t capacity_bytes,
    size_t *out_bytes) {
  if (receiver == nullptr || out_bytes == nullptr ||
      receiver->magic != airgap::internal::kReceiverMagic ||
      airgap::internal::spans_overlap(out_payload, capacity_bytes, out_bytes, sizeof(*out_bytes)) ||
      airgap::internal::spans_overlap(receiver, receiver->ws_bytes, out_bytes, sizeof(*out_bytes))) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (!receiver->transfer_complete) {
    return AIRGAP_NEED_MORE;
  }
  const size_t n = static_cast<size_t>(receiver->manifest.file_bytes);
  if (n > 0u) {
    if (out_payload == nullptr ||
        airgap::internal::spans_overlap(
            receiver, receiver->ws_bytes, out_payload,
            capacity_bytes > n ? capacity_bytes : n)) {
      return AIRGAP_ERR_INVALID_ARG;
    }
    if (capacity_bytes < n) {
      *out_bytes = n;
      return AIRGAP_ERR_BUFFER_TOO_SMALL;
    }
  }
  *out_bytes = n;
  if (n == 0u) return AIRGAP_OK;
  std::memcpy(out_payload, receiver->completed_payload, n);
  return AIRGAP_OK;
}

airgap_status_t airgap_receiver_feedback(
    const airgap_receiver_t *receiver,
    airgap_beacon_state_t *out_beacon) {
  if (receiver == nullptr || out_beacon == nullptr ||
      receiver->magic != airgap::internal::kReceiverMagic ||
      airgap::internal::spans_overlap(receiver, receiver->ws_bytes, out_beacon, sizeof(*out_beacon))) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  airgap_beacon_state_t b{};
  b.rx_locked = receiver->last_rx_locked ? 1u : 0u;
  b.ack_done = receiver->transfer_complete ? 1u : 0u;
  b.detected_display_profile = receiver->latched_display_profile;
  b.sha256_tag = receiver->transfer_complete
      ? airgap::internal::sha256_tag16(receiver->manifest.sha256)
      : (receiver->fountain_initialized ? (receiver->session_seed & 0xFFFFu) : 0u);
  b.measured_px_per_tile = receiver->last_measured_px_per_tile;
  b.mean_pilot_snr_db = receiver->ema_pilot_snr_db;
  *out_beacon = b;
  return AIRGAP_OK;
}

airgap_status_t airgap_receiver_diagnostics(
    const airgap_receiver_t *receiver,
    airgap_receiver_diagnostics_t *out_diag) {
  if (receiver == nullptr || out_diag == nullptr ||
      receiver->magic != airgap::internal::kReceiverMagic ||
      airgap::internal::spans_overlap(receiver, receiver->ws_bytes, out_diag, sizeof(*out_diag))) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  *out_diag = receiver->diag;
  return AIRGAP_OK;
}

} // extern "C"
