/*
 * purrfec-airgap (AIRGAP_1.0) — Zero-Allocation Pure-Continuous Optical Sender & Return-Beacon Controller
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_state.hpp"

namespace airgap::internal {
namespace {

struct SenderArenaLayout {
  uint32_t fountain_block_bytes;
  uint32_t raw_fbytes;
  uint32_t padded_fbytes;
  bool     beacon_rx;
  WirehairV3Descriptor   wh_desc;
  WirehairV3Requirements wh_req;
  size_t off_hdr;
  size_t off_msg;
  size_t off_wh;
  size_t off_cont;
  size_t cont_bytes;
  size_t off_luma;
  size_t luma_bytes;
  size_t off_cands;
  size_t cands_bytes;
  size_t total_ws;
};

static bool compute_sender_layout(
    const airgap_sender_config_t *cfg,
    size_t payload_bytes,
    SenderArenaLayout *L) noexcept {
  std::memset(L, 0, sizeof(*L));
  if (payload_bytes > cfg->max_transfer_bytes || payload_bytes > AIRGAP_MAX_TRANSFER_BYTES) {
    return false;
  }

  const uint64_t raw_fb = static_cast<uint64_t>(AIRGAP_MANIFEST_WIRE_BYTES) + payload_bytes;
  L->beacon_rx = (cfg->flags & AIRGAP_FLAG_ENABLE_BEACON_RX) != 0u;
  L->fountain_block_bytes = continuous_fountain_block_bytes(raw_fb);
  const uint64_t min_fb = static_cast<uint64_t>(L->fountain_block_bytes) * 2ULL;
  const uint64_t padded_fb = (raw_fb < min_fb) ? min_fb : raw_fb;
  if (padded_fb > UINT32_MAX) return false;

  L->raw_fbytes = static_cast<uint32_t>(raw_fb);
  L->padded_fbytes = static_cast<uint32_t>(padded_fb);

  const uint32_t probe_seed = (cfg->session_seed != 0u) ? cfg->session_seed : kDefaultSessionSeed;
  if (wirehair_v3_descriptor_init(
          &L->wh_desc, WIREHAIR_V3_PROFILE_DEFAULT, padded_fb,
          L->fountain_block_bytes, probe_seed) != WirehairV3_Success) {
    return false;
  }
  WirehairV3EncoderOptions eopt{};
  eopt.isa_override = WirehairV3Isa_Auto;
  if (wirehair_v3_encoder_requirements(&L->wh_desc, &eopt, &L->wh_req) != WirehairV3_Success) {
    return false;
  }

  if (L->wh_req.arena_bytes > static_cast<uint64_t>(SIZE_MAX) - 64ULL) {
    return false;
  }

  size_t cur = 0u;
  L->off_hdr = cur;
  if (!add_size_checked(cur, align_up_64(sizeof(airgap_sender_t)), cur)) return false;

  L->off_msg = cur;
  if (!add_size_checked(cur, align_up_64(static_cast<size_t>(padded_fb)), cur)) return false;

  L->off_wh = cur;
  if (!add_size_checked(cur, align_up_64(static_cast<size_t>(L->wh_req.arena_bytes)), cur)) return false;

  L->off_cont = cur;
  L->cont_bytes = align_up_64(continuous_tx_scratch_bytes());
  if (!add_size_checked(cur, L->cont_bytes, cur)) return false;

  if (L->beacon_rx) {
    const uint64_t luma_u64 =
        static_cast<uint64_t>(cfg->max_camera_width) *
        static_cast<uint64_t>(cfg->max_camera_height);
    if (luma_u64 > static_cast<uint64_t>(SIZE_MAX) - 64ULL) return false;
    L->off_luma = cur;
    L->luma_bytes = align_up_64(static_cast<size_t>(luma_u64));
    if (!add_size_checked(cur, L->luma_bytes, cur)) return false;

    L->off_cands = cur;
    L->cands_bytes = align_up_64(kBeaconMaxCands * sizeof(BeaconBullseyeCand));
    if (!add_size_checked(cur, L->cands_bytes, cur)) return false;
  }

  L->total_ws = cur;
  return true;
}

} // namespace
} // namespace airgap::internal

extern "C" {

airgap_status_t airgap_sender_workspace_size(
    const airgap_sender_config_t *cfg, size_t payload_bytes, size_t *out_bytes) {
  if (cfg == nullptr || out_bytes == nullptr ||
      airgap::internal::spans_overlap(cfg, sizeof(*cfg), out_bytes, sizeof(*out_bytes))) return AIRGAP_ERR_INVALID_ARG;
  if (cfg->abi_version != AIRGAP_ABI_VERSION || cfg->struct_size != sizeof(airgap_sender_config_t)) {
    return AIRGAP_ERR_ABI_MISMATCH;
  }
  if (!airgap::internal::validate_config(cfg)) return AIRGAP_ERR_INVALID_ARG;
  if (airgap_active_backend(static_cast<int>(cfg->backend)) == AIRGAP_BACKEND_AUTO) {
    return AIRGAP_ERR_UNSUPPORTED_BACKEND;
  }
  airgap::internal::SenderArenaLayout L{};
  if (!airgap::internal::compute_sender_layout(cfg, payload_bytes, &L)) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  *out_bytes = L.total_ws;
  return AIRGAP_OK;
}

airgap_status_t airgap_sender_init(
    const airgap_sender_config_t *cfg,
    const void *payload,
    size_t payload_bytes,
    const char *filename,
    void *workspace,
    size_t workspace_bytes,
    airgap_sender_t **out_sender) {
  if (cfg == nullptr || workspace == nullptr || out_sender == nullptr ||
      airgap::internal::spans_overlap(cfg, sizeof(*cfg), out_sender, sizeof(*out_sender)) ||
      airgap::internal::spans_overlap(payload, payload_bytes, out_sender, sizeof(*out_sender)) ||
      (payload_bytes > 0u && payload == nullptr) ||
      airgap::internal::spans_overlap(workspace, workspace_bytes, out_sender, sizeof(*out_sender))) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (cfg->abi_version != AIRGAP_ABI_VERSION || cfg->struct_size != sizeof(airgap_sender_config_t)) {
    return AIRGAP_ERR_ABI_MISMATCH;
  }
  if (!airgap::internal::validate_config(cfg)) return AIRGAP_ERR_INVALID_ARG;
  if (!airgap::internal::is_aligned_64(workspace)) return AIRGAP_ERR_UNALIGNED_WORKSPACE;

  const airgap_backend_t active = airgap_active_backend(static_cast<int>(cfg->backend));
  if (active == AIRGAP_BACKEND_AUTO) return AIRGAP_ERR_UNSUPPORTED_BACKEND;

  airgap::internal::SenderArenaLayout L{};
  if (!airgap::internal::compute_sender_layout(cfg, payload_bytes, &L)) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (workspace_bytes < L.total_ws) return AIRGAP_ERR_BUFFER_TOO_SMALL;

  if (airgap::internal::spans_overlap(workspace, workspace_bytes, cfg, sizeof(*cfg)) ||
      airgap::internal::spans_overlap(workspace, workspace_bytes, out_sender, sizeof(*out_sender)) ||
      (payload_bytes > 0u &&
       airgap::internal::spans_overlap(workspace, workspace_bytes, payload, payload_bytes))) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  size_t fn_scan_len = 0u;
  if (filename != nullptr) {
    const uintptr_t ws_lo = reinterpret_cast<uintptr_t>(workspace);
    const uintptr_t ws_hi = ws_lo + workspace_bytes;
    while (fn_scan_len < 4096u) {
      const uintptr_t fp = reinterpret_cast<uintptr_t>(filename + fn_scan_len);
      if ((fp >= ws_lo && fp < ws_hi) ||
          airgap::internal::spans_overlap(filename + fn_scan_len, 1u, out_sender, sizeof(*out_sender))) {
        return AIRGAP_ERR_INVALID_ARG;
      }
      if (filename[fn_scan_len] == '\0') {
        break;
      }
      ++fn_scan_len;
    }
  }

  *out_sender = nullptr;
  uint8_t payload_digest[32] = {};
  airgap::internal::sha256_compute(payload, payload_bytes, payload_digest);
  const uint32_t eff_seed = (cfg->session_seed != 0u)
      ? cfg->session_seed
      : (airgap::internal::read_le32(payload_digest) | 1u);

  const airgap_sender_config_t cfg_snap = *cfg;
  char fn_snap[AIRGAP_MAX_FILENAME_BYTES] = {};
  airgap::internal::sanitize_manifest_filename(filename, fn_scan_len, fn_snap);

  auto *base = static_cast<uint8_t *>(workspace);
  auto *s = reinterpret_cast<airgap_sender_t *>(base + L.off_hdr);
  std::memset(s, 0, sizeof(*s));
  if (!s->plans.init()) return AIRGAP_ERR_ABI_MISMATCH;
  s->ws_bytes = L.total_ws;
  s->cfg = cfg_snap;
  s->active_backend = active;
  s->display_profile = cfg_snap.display_profile;
  s->beacon_rx_enabled = L.beacon_rx;
  s->fountain_block_bytes = L.fountain_block_bytes;
  s->raw_fountain_bytes = L.raw_fbytes;
  s->padded_fountain_bytes = L.padded_fbytes;
  s->eff_session_seed = eff_seed;
  s->wh_desc = L.wh_desc;

  if (wirehair_v3_descriptor_init(
          &s->wh_desc, WIREHAIR_V3_PROFILE_DEFAULT, L.padded_fbytes,
          L.fountain_block_bytes, eff_seed) != WirehairV3_Success) {
    return AIRGAP_ERR_INTERNAL;
  }

  s->cont_scratch = base + L.off_cont;
  s->cont_scratch_bytes = L.cont_bytes;
  std::memset(s->cont_scratch, 0, L.cont_bytes);

  if (L.beacon_rx) {
    s->cam_luma_buf = base + L.off_luma;
    s->cam_luma_cap = L.luma_bytes;
    s->beacon_cands = reinterpret_cast<airgap::internal::BeaconBullseyeCand *>(base + L.off_cands);
    s->beacon_cands_cap = airgap::internal::kBeaconMaxCands;
  }

  s->manifest.file_bytes = payload_bytes;
  s->manifest.total_blocks = L.wh_req.block_count;
  s->manifest.block_bytes = L.fountain_block_bytes;
  s->manifest.session_seed = eff_seed;
  s->manifest.display_profile = cfg_snap.display_profile;
  std::memcpy(s->manifest.sha256, payload_digest, 32u);
  std::memcpy(s->manifest.filename, fn_snap, AIRGAP_MAX_FILENAME_BYTES);

  uint8_t *fmsg = base + L.off_msg;
  std::memset(fmsg, 0, L.padded_fbytes);
  fmsg[0] = 'A'; fmsg[1] = 'G'; fmsg[2] = 'P'; fmsg[3] = '1';
  airgap::internal::write_le32(
      fmsg + 4u,
      (1u) | ((cfg_snap.display_profile & 0xFFu) << 8u) | ((cfg_snap.session_epoch & 0xFFu) << 16u));
  airgap::internal::write_le64(fmsg + 8u, payload_bytes);
  std::memcpy(fmsg + 16u, s->manifest.sha256, 32u);
  std::memcpy(fmsg + 48u, s->manifest.filename, 16u);
  if (payload_bytes > 0u) {
    std::memcpy(fmsg + AIRGAP_MANIFEST_WIRE_BYTES, payload, payload_bytes);
  }

  WirehairV3EncoderOptions eopt{};
  eopt.isa_override = WirehairV3Isa_Auto;
  if (wirehair_v3_encoder_init(
          &s->wh_desc, fmsg, &eopt, base + L.off_wh,
          static_cast<size_t>(L.wh_req.arena_bytes), &s->wh_enc) != WirehairV3_Success) {
    return AIRGAP_ERR_INTERNAL;
  }

  s->magic = airgap::internal::kSenderMagic;
  *out_sender = s;
  return AIRGAP_OK;
}

airgap_status_t airgap_sender_manifest(
    const airgap_sender_t *sender, airgap_manifest_t *out_manifest) {
  if (sender == nullptr || out_manifest == nullptr ||
      sender->magic != airgap::internal::kSenderMagic ||
      airgap::internal::spans_overlap(sender, sender->ws_bytes, out_manifest, sizeof(*out_manifest))) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  *out_manifest = sender->manifest;
  return AIRGAP_OK;
}

airgap_status_t airgap_sender_render_frame(
    airgap_sender_t *sender,
    uint32_t frame_seq, const airgap_target_t *v) {
  if (!sender || sender->magic != airgap::internal::kSenderMagic || !v ||
      v->width != AIRGAP_DEFAULT_WIDTH || v->height != AIRGAP_DEFAULT_HEIGHT)
    return AIRGAP_ERR_INVALID_ARG;
  const auto status = airgap::internal::validate_view(v, {sender,sender->ws_bytes});
  if (status != AIRGAP_OK) return status;
  airgap::internal::neutral_chroma(*v);
  return airgap::internal::render_continuous_frame(sender, frame_seq, v->format, v->data, v->stride_bytes);
}

airgap_status_t airgap_sender_push_beacon(
    airgap_sender_t *sender,
    const airgap_image_t *v,
    airgap_sender_feedback_result_t *out_result) {
  if (sender == nullptr || v == nullptr ||
      sender->magic != airgap::internal::kSenderMagic ||
      !sender->beacon_rx_enabled) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  const auto status = airgap::internal::validate_view(v, {sender,sender->ws_bytes},
      {out_result,sizeof(*out_result)});
  if (status != AIRGAP_OK) return status;
  const uint32_t width=v->width, height=v->height, pixfmt=v->format;
  const auto *pixels=v->data;
  const auto stride_bytes=v->stride_bytes;
  if (width < 160u || height < 96u || width > sender->cfg.max_camera_width ||
      height > sender->cfg.max_camera_height) return AIRGAP_ERR_INVALID_ARG;
  airgap_sender_feedback_result_t res{};
  res.transfer_complete = sender->transfer_complete ? 1u : 0u;
  if (sender->transfer_complete) {
    if (out_result != nullptr) *out_result = res;
    return AIRGAP_COMPLETE;
  }

  airgap::internal::convert_pixels_to_luma_raw(
      pixels, pixfmt, width, height, stride_bytes, sender->cam_luma_buf);

  bool peer_locked = false;
  bool peer_done = false;
  uint32_t peer_profile = 0u;
  uint32_t peer_tag16 = 0u;
  if (!airgap::internal::decode_return_beacon_luma(
          sender->cam_luma_buf, width, height,
          sender->beacon_cands, sender->beacon_cands_cap,
          peer_locked, peer_done, peer_profile, peer_tag16)) {
    if (out_result != nullptr) *out_result = res;
    return AIRGAP_NEED_MORE;
  }

  res.beacon_detected = 1u;
  res.peer_rx_locked = peer_locked ? 1u : 0u;
  res.peer_ack_done = peer_done ? 1u : 0u;
  res.peer_display_profile = peer_profile;
  res.peer_sha256_tag = peer_tag16;

  const uint32_t my_tag16 = airgap::internal::sha256_tag16(sender->manifest.sha256);
  const bool can_finish_now =
      (sender->frames_rendered >= 1u) &&
      (sender->emitted_payload_bytes >= sender->manifest.file_bytes);
  if (peer_done && peer_tag16 == my_tag16 && can_finish_now) {
    sender->transfer_complete = true;
    res.transfer_complete = 1u;
    if (out_result != nullptr) *out_result = res;
    return AIRGAP_COMPLETE;
  }

  if (out_result != nullptr) *out_result = res;
  return AIRGAP_OK;
}

} // extern "C"
