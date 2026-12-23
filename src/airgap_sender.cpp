/*
 * purrfec-airgap (AIRGAP_1.0) — Zero-Allocation Photon-Domain Optical Sender
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_internal.hpp"

struct alignas(64) airgap_sender_t {
  uint64_t magic;
  airgap_config_t cfg;
  airgap_backend_t active_backend;
  airgap_preset_info_t pinfo;
  airgap_manifest_t manifest;
  uint32_t mode_epoch;
  uint32_t raw_fountain_bytes;
  uint32_t padded_fountain_bytes;
  bobcat_context_t bobcat_ctx;
  WirehairV3Descriptor wh_desc;
  WirehairV3Encoder *wh_enc;
  uint8_t *bobcat_ws;
  size_t bobcat_ws_bytes;
  uint8_t corner_anchors[4][airgap::internal::kAnchorPixels * airgap::internal::kAnchorPixels];
  // Scratch buffers in caller arena so render_frame stack frame stays < 2 KiB
  alignas(64) uint8_t strip_msg_buf[airgap::internal::kMaxInnerDataBytes + 64u];
  alignas(64) uint8_t strip_cw_buf[airgap::internal::kMaxWireBytesPerStrip + 64u];
  alignas(64) uint8_t strip_interleaved_buf[airgap::internal::kMaxWireBytesPerStrip + 64u];
};

namespace airgap::internal {
namespace {

static constexpr uint64_t kSenderMagic = 0x4149524753454E44ULL; // "AIRGSEND"

static bool query_sender_bobcat_ws(uint32_t preset, size_t *out_ws) noexcept {
  size_t max_ws = 0u;
  bobcat_golay_short_params_t gp{};
  gp.profile = BOBCAT_SHORT_M17;
  gp.algorithm = BOBCAT_SHORT_ML;
  size_t g_ws = 0u;
  if (bobcat_golay_short_workspace_bytes(&gp, &g_ws) != BOBCAT_OK) return false;
  if (g_ws > max_ws) max_ws = g_ws;

  if (preset == AIRGAP_PRESET_SAFE) {
    bobcat_ldpc_hf_params_t lp{};
    lp.graph = BOBCAT_LDPC_C2_1024_2048;
    lp.iterations = 25u;
    size_t l_ws = 0u;
    if (bobcat_ldpc_hf_workspace_bytes(&lp, &l_ws) != BOBCAT_OK) return false;
    if (l_ws > max_ws) max_ws = l_ws;
  } else if (preset == AIRGAP_PRESET_TURBO) {
    bobcat_rs1b_params_t rp{};
    rp.n = 255u;
    rp.k = 223u;
    rp.polynomial = 0x11Du;
    rp.fcr = 1u;
    rp.prim = 1u;
    rp.basis = BOBCAT_BASIS_POLY;
    rp.soft_mode = BOBCAT_RS_GMD_CHASE;
    size_t r_ws = 0u;
    if (bobcat_rs1b_workspace_bytes(&rp, 16u, &r_ws) != BOBCAT_OK) return false;
    if (r_ws > max_ws) max_ws = r_ws;
  } else {
    bobcat_tpc_params_t tp{BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u};
    size_t t_ws = 0u;
    if (bobcat_tpc_workspace_bytes(&tp, &t_ws) != BOBCAT_OK) return false;
    if (t_ws > max_ws) max_ws = t_ws;
  }
  *out_ws = align_up_64(max_ws);
  return true;
}

static bool compute_sender_layout(
    const airgap_config_t *cfg,
    size_t payload_bytes,
    airgap_preset_info_t *out_pinfo,
    uint32_t *out_raw_fbytes,
    uint32_t *out_padded_fbytes,
    WirehairV3Descriptor *out_desc,
    WirehairV3Requirements *out_wh_req,
    size_t *out_bobcat_ws,
    size_t *out_total_ws) noexcept {
  if (airgap_preset_info(cfg->preset, out_pinfo) != AIRGAP_OK) return false;
  if (payload_bytes > cfg->max_transfer_bytes || payload_bytes > AIRGAP_MAX_TRANSFER_BYTES) {
    return false;
  }
  const uint64_t raw_fb = static_cast<uint64_t>(AIRGAP_MANIFEST_WIRE_BYTES) + payload_bytes;
  const uint64_t min_fb = static_cast<uint64_t>(out_pinfo->strip_payload_bytes) * 2ULL;
  const uint64_t padded_fb = (raw_fb < min_fb) ? min_fb : raw_fb;
  if (padded_fb > UINT32_MAX) return false;

  *out_raw_fbytes = static_cast<uint32_t>(raw_fb);
  *out_padded_fbytes = static_cast<uint32_t>(padded_fb);

  if (wirehair_v3_descriptor_init(
          out_desc, WIREHAIR_V3_PROFILE_DEFAULT, padded_fb,
          out_pinfo->strip_payload_bytes, cfg->session_seed) != WirehairV3_Success) {
    return false;
  }
  WirehairV3EncoderOptions eopt{};
  eopt.isa_override = WirehairV3Isa_Auto;
  if (wirehair_v3_encoder_requirements(out_desc, &eopt, out_wh_req) != WirehairV3_Success) {
    return false;
  }
  if (!query_sender_bobcat_ws(cfg->preset, out_bobcat_ws)) {
    return false;
  }

  const size_t s_hdr = align_up_64(sizeof(airgap_sender_t));
  const size_t s_msg = align_up_64(static_cast<size_t>(padded_fb));
  const size_t s_wh = align_up_64(static_cast<size_t>(out_wh_req->arena_bytes));
  *out_total_ws = s_hdr + s_msg + s_wh + *out_bobcat_ws;
  return true;
}

[[maybe_unused]] static inline void write_pixel(
    uint8_t *row_ptr, uint32_t x, uint32_t pixfmt, uint8_t r, uint8_t g, uint8_t b) noexcept {
  switch (pixfmt) {
    case AIRGAP_PIXFMT_RGBA8: {
      uint8_t *p = row_ptr + static_cast<size_t>(x) * 4u;
      p[0] = r; p[1] = g; p[2] = b; p[3] = 255u;
      break;
    }
    case AIRGAP_PIXFMT_BGRA8: {
      uint8_t *p = row_ptr + static_cast<size_t>(x) * 4u;
      p[0] = b; p[1] = g; p[2] = r; p[3] = 255u;
      break;
    }
    case AIRGAP_PIXFMT_RGB8: {
      uint8_t *p = row_ptr + static_cast<size_t>(x) * 3u;
      p[0] = r; p[1] = g; p[2] = b;
      break;
    }
    case AIRGAP_PIXFMT_GRAY8: {
      row_ptr[x] = static_cast<uint8_t>((static_cast<uint32_t>(r) +
                                         static_cast<uint32_t>(g) * 2u +
                                         static_cast<uint32_t>(b) + 2u) >> 2u);
      break;
    }
    default:
      break;
  }
}

static void render_cell_solid_q12(
    uint8_t *fb_base, ptrdiff_t stride, uint32_t pixfmt,
    uint32_t cell_col, uint32_t cell_row, int32_t lin_q12) noexcept {
  const uint8_t v = airgap_srgb_encode_q12(lin_q12);
  const uint32_t px0 = cell_col * 8u;
  const uint32_t py0 = cell_row * 8u;
  for (uint32_t dy = 0u; dy < 8u; ++dy) {
    uint8_t *row_ptr = fb_base + static_cast<ptrdiff_t>(py0 + dy) * stride;
    for (uint32_t dx = 0u; dx < 8u; ++dx) {
      write_pixel(row_ptr, px0 + dx, pixfmt, v, v, v);
    }
  }
}

static void render_cell_rgb_delta_q12(
    uint8_t *fb_base, ptrdiff_t stride, uint32_t pixfmt,
    uint32_t cell_col, uint32_t cell_row,
    const int16_t dr[64], const int16_t dg[64], const int16_t db[64]) noexcept {
  const uint8_t *lut = srgb_lut_q12();
  const uint32_t px0 = cell_col * 8u;
  const uint32_t py0 = cell_row * 8u;
  for (uint32_t dy = 0u; dy < 8u; ++dy) {
    uint8_t *row_ptr = fb_base + static_cast<ptrdiff_t>(py0 + dy) * stride;
    for (uint32_t dx = 0u; dx < 8u; ++dx) {
      const uint32_t idx = dy * 8u + dx;
      int32_t lr = kMidLinearQ12 + static_cast<int32_t>(dr[idx]);
      int32_t lg = kMidLinearQ12 + static_cast<int32_t>(dg[idx]);
      int32_t lb = kMidLinearQ12 + static_cast<int32_t>(db[idx]);
      if (lr < 0) lr = 0; else if (lr > 4095) lr = 4095;
      if (lg < 0) lg = 0; else if (lg > 4095) lg = 4095;
      if (lb < 0) lb = 0; else if (lb > 4095) lb = 4095;
      write_pixel(row_ptr, px0 + dx, pixfmt, lut[lr], lut[lg], lut[lb]);
    }
  }
}

static bool encode_strip_header_72bits(
    const bobcat_context_t &bctx,
    uint8_t *bws, size_t bws_bytes,
    uint32_t frame_seq, uint32_t strip_id, uint32_t mode_epoch,
    uint8_t out_bits72[9]) noexcept {
  const uint32_t hdr24 = ((frame_seq & 0xFFFFu) << 8u) |
                         ((strip_id & 0x7u) << 5u) |
                         (mode_epoch & 0x1Fu);
  const uint16_t crc12 = crc12_koopman24(hdr24);
  const uint16_t words12[3] = {
      static_cast<uint16_t>((hdr24 >> 12u) & 0xFFFu),
      static_cast<uint16_t>(hdr24 & 0xFFFu),
      crc12,
  };
  bobcat_golay_short_params_t gp{};
  gp.profile = BOBCAT_SHORT_M17;
  gp.algorithm = BOBCAT_SHORT_ML;
  std::memset(out_bits72, 0, 9u);
  for (uint32_t w = 0u; w < 3u; ++w) {
    uint8_t in_msb2[2] = {
        static_cast<uint8_t>((words12[w] >> 4u) & 0xFFu),
        static_cast<uint8_t>((words12[w] & 0xFu) << 4u),
    };
    uint8_t cw3[3] = {};
    if (bobcat_golay_short_encode(
            &bctx, &gp, {in_msb2, 2u}, {bws, bws_bytes}, {cw3, 3u}) != BOBCAT_OK) {
      return false;
    }
    std::memcpy(out_bits72 + w * 3u, cw3, 3u);
  }
  return true;
}

static bool encode_strip_payload_cells(
    airgap_sender_t *s, uint32_t packet_id) noexcept {
  const uint32_t b_strip = s->pinfo.strip_payload_bytes;
  uint8_t *msg = s->strip_msg_buf;
  std::memset(msg, 0, s->pinfo.inner_data_bytes + 8u);

  // 1. Emit fountain block [kStripFrameHdrBytes .. kStripFrameHdrBytes + b_strip - 1]
  uint32_t emitted_bytes = 0u;
  if (wirehair_v3_encoder_emit_packet(
          s->wh_enc, packet_id, msg + kStripFrameHdrBytes,
          b_strip, &emitted_bytes) != WirehairV3_Success) {
    return false;
  }

  // 2. Write 16-byte strip framing header + outer CRC-32C
  write_le32(msg + 0u, packet_id);
  write_le32(msg + 4u, s->raw_fountain_bytes);
  write_le32(msg + 8u, s->cfg.session_seed);
  uint32_t crc = airgap_crc32c(0u, msg, 12u);
  crc = airgap_crc32c(crc, msg + kStripFrameHdrBytes, b_strip);
  write_le32(msg + 12u, crc);
  whiten_strip_bytes(msg, s->pinfo.inner_data_bytes, packet_id, s->cfg.session_seed);

  // 3. Encode inner Bobcat codeword(s) & interleave across 2048 cells
  if (s->cfg.preset == AIRGAP_PRESET_SAFE) {
    bobcat_ldpc_hf_params_t lp{};
    lp.graph = BOBCAT_LDPC_C2_1024_2048;
    lp.iterations = 25u;
    for (uint32_t cw = 0u; cw < 4u; ++cw) {
      if (bobcat_ldpc_hf_encode(
              &s->bobcat_ctx, &lp,
              {msg + cw * 128u, 128u},
              {s->bobcat_ws, s->bobcat_ws_bytes},
              {s->strip_cw_buf + cw * 256u, 256u}) != BOBCAT_OK) {
        return false;
      }
    }
    std::memset(s->strip_interleaved_buf, 0, 1024u);
    for (uint32_t b = 0u; b < 2048u; ++b) {
      for (uint32_t cw = 0u; cw < 4u; ++cw) {
        const uint32_t bit = bit_get_msb(s->strip_cw_buf + cw * 256u, b);
        bit_set_msb(s->strip_interleaved_buf, b * 4u + cw, bit);
      }
    }
    return true;
  }

  if (s->cfg.preset == AIRGAP_PRESET_TURBO) {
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
            {msg, 16u * 223u},
            {s->bobcat_ws, s->bobcat_ws_bytes},
            {s->strip_cw_buf, 16u * 255u}) != BOBCAT_OK) {
      return false;
    }
    for (uint32_t j = 0u; j < 255u; ++j) {
      for (uint32_t cw = 0u; cw < 16u; ++cw) {
        s->strip_interleaved_buf[j * 16u + cw] = s->strip_cw_buf[cw * 255u + j];
      }
    }
    std::memset(s->strip_interleaved_buf + 4080u, 0xA5, 16u);
    return true;
  }

  // Balanced & Naive Control: BOBCAT_TPC_128X128_CRC32C (1593 B input, low 7 bits of byte 1592 == 0)
  msg[1592] = 0u;
  bobcat_tpc_params_t tp{BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u};
  if (bobcat_tpc_encode(
          &s->bobcat_ctx, &tp,
          {msg, 1593u},
          {s->bobcat_ws, s->bobcat_ws_bytes},
          {s->strip_cw_buf, 2048u}) != BOBCAT_OK) {
    return false;
  }
  std::memset(s->strip_interleaved_buf, 0, 2048u);
  for (uint32_t b = 0u; b < 16384u; ++b) {
    const uint32_t dst_b = (b * 997u) & 16383u;
    bit_set_msb(s->strip_interleaved_buf, dst_b, bit_get_msb(s->strip_cw_buf, b));
  }
  return true;
}

} // namespace
} // namespace airgap::internal

extern "C" {

airgap_status_t airgap_sender_workspace_size(
    const airgap_config_t *cfg, size_t payload_bytes, size_t *out_bytes) {
  if (cfg == nullptr || out_bytes == nullptr) return AIRGAP_ERR_INVALID_ARG;
  if (cfg->abi_version != AIRGAP_ABI_VERSION || cfg->struct_size != sizeof(airgap_config_t)) {
    return AIRGAP_ERR_ABI_MISMATCH;
  }
  if (!airgap::internal::validate_config(cfg)) return AIRGAP_ERR_INVALID_ARG;
  if (airgap_active_backend(static_cast<int>(cfg->backend)) == AIRGAP_BACKEND_AUTO) {
    return AIRGAP_ERR_UNSUPPORTED_BACKEND;
  }
  airgap_preset_info_t pinfo{};
  uint32_t raw_fb = 0u, padded_fb = 0u;
  WirehairV3Descriptor desc{};
  WirehairV3Requirements wh_req{};
  size_t bws = 0u, total = 0u;
  if (!airgap::internal::compute_sender_layout(
          cfg, payload_bytes, &pinfo, &raw_fb, &padded_fb, &desc, &wh_req, &bws, &total)) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  *out_bytes = total;
  return AIRGAP_OK;
}

airgap_status_t airgap_sender_init(
    const airgap_config_t *cfg,
    const void *payload,
    size_t payload_bytes,
    const char *filename,
    void *workspace,
    size_t workspace_bytes,
    airgap_sender_t **out_sender) {
  if (cfg == nullptr || workspace == nullptr || out_sender == nullptr ||
      (payload_bytes > 0u && payload == nullptr)) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  *out_sender = nullptr;
  if (cfg->abi_version != AIRGAP_ABI_VERSION || cfg->struct_size != sizeof(airgap_config_t)) {
    return AIRGAP_ERR_ABI_MISMATCH;
  }
  if (!airgap::internal::validate_config(cfg)) return AIRGAP_ERR_INVALID_ARG;
  if (!airgap::internal::is_aligned_64(workspace)) return AIRGAP_ERR_UNALIGNED_WORKSPACE;

  const airgap_backend_t active = airgap_active_backend(static_cast<int>(cfg->backend));
  if (active == AIRGAP_BACKEND_AUTO) return AIRGAP_ERR_UNSUPPORTED_BACKEND;

  airgap_preset_info_t pinfo{};
  uint32_t raw_fb = 0u, padded_fb = 0u;
  WirehairV3Descriptor desc{};
  WirehairV3Requirements wh_req{};
  size_t bws_bytes = 0u, req_total = 0u;
  if (!airgap::internal::compute_sender_layout(
          cfg, payload_bytes, &pinfo, &raw_fb, &padded_fb, &desc, &wh_req, &bws_bytes, &req_total)) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (workspace_bytes < req_total) return AIRGAP_ERR_BUFFER_TOO_SMALL;

  auto *base = static_cast<uint8_t *>(workspace);
  const size_t off_hdr = 0u;
  const size_t off_msg = off_hdr + airgap::internal::align_up_64(sizeof(airgap_sender_t));
  const size_t off_wh = off_msg + airgap::internal::align_up_64(padded_fb);
  const size_t off_bws = off_wh + airgap::internal::align_up_64(static_cast<size_t>(wh_req.arena_bytes));

  auto *s = reinterpret_cast<airgap_sender_t *>(base + off_hdr);
  std::memset(s, 0, sizeof(*s));
  s->cfg = *cfg;
  s->active_backend = active;
  s->pinfo = pinfo;
  s->raw_fountain_bytes = raw_fb;
  s->padded_fountain_bytes = padded_fb;
  s->wh_desc = desc;
  s->bobcat_ws = base + off_bws;
  s->bobcat_ws_bytes = bws_bytes;
  s->mode_epoch = ((cfg->preset & 0x3u) | ((cfg->session_epoch & 0x7u) << 2u)) & 0x1Fu;

  // Populate manifest
  s->manifest.file_bytes = payload_bytes;
  s->manifest.total_blocks = wh_req.block_count;
  s->manifest.block_bytes = pinfo.strip_payload_bytes;
  s->manifest.session_seed = cfg->session_seed;
  s->manifest.preset = cfg->preset;
  if (airgap_sha256(payload, payload_bytes, s->manifest.sha256) != AIRGAP_OK) {
    return AIRGAP_ERR_INTERNAL;
  }
  if (filename != nullptr) {
    for (size_t i = 0u; i + 1u < AIRGAP_MAX_FILENAME_BYTES && filename[i] != '\0'; ++i) {
      s->manifest.filename[i] = filename[i];
    }
  }

  // Stage [64 B wire manifest || payload || zero-pad]
  uint8_t *fmsg = base + off_msg;
  std::memset(fmsg, 0, padded_fb);
  fmsg[0] = 'A'; fmsg[1] = 'G'; fmsg[2] = 'P'; fmsg[3] = '1';
  airgap::internal::write_le32(fmsg + 4u, (1u) | ((cfg->preset & 0xFFu) << 8u));
  airgap::internal::write_le64(fmsg + 8u, payload_bytes);
  std::memcpy(fmsg + 16u, s->manifest.sha256, 32u);
  std::memcpy(fmsg + 48u, s->manifest.filename, 16u);
  if (payload_bytes > 0u) {
    std::memcpy(fmsg + AIRGAP_MANIFEST_WIRE_BYTES, payload, payload_bytes);
  }

  WirehairV3EncoderOptions eopt{};
  eopt.isa_override = WirehairV3Isa_Auto;
  if (wirehair_v3_encoder_init(
          &s->wh_desc, fmsg, &eopt, base + off_wh,
          static_cast<size_t>(wh_req.arena_bytes), &s->wh_enc) != WirehairV3_Success) {
    return AIRGAP_ERR_INTERNAL;
  }

  if (bobcat_context_init(
          &s->bobcat_ctx, airgap::internal::map_backend_to_bobcat(active), 0u) != BOBCAT_OK) {
    return AIRGAP_ERR_INTERNAL;
  }

  // Pre-render 4 corner 120x120 CARACAL_FAR anchors (TL=0, TR=1, BR=2, BL=64+mode_epoch)
  const uint32_t anchor_ids[4] = {0u, 1u, 2u, 64u + s->mode_epoch};
  const uint8_t black_dn = 12u;
  const uint8_t white_dn = 235u;
  for (uint32_t a = 0u; a < 4u; ++a) {
    caracal_render_options_t ro{};
    caracal_render_options_init(&ro);
    ro.profile = CARACAL_FAR;
    ro.id = anchor_ids[a];
    ro.pixels = airgap::internal::kAnchorPixels;
    ro.black = black_dn;
    ro.white = white_dn;
    ro.quiet = 0.125;
    if (caracal_render_gray(
            &ro, s->corner_anchors[a], static_cast<int>(airgap::internal::kAnchorPixels),
            sizeof(s->corner_anchors[a])) != CARACAL_OK) {
      return AIRGAP_ERR_INTERNAL;
    }
  }

  s->magic = airgap::internal::kSenderMagic;
  *out_sender = s;
  return AIRGAP_OK;
}

airgap_status_t airgap_sender_manifest(
    const airgap_sender_t *sender, airgap_manifest_t *out_manifest) {
  if (sender == nullptr || out_manifest == nullptr ||
      sender->magic != airgap::internal::kSenderMagic) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  *out_manifest = sender->manifest;
  return AIRGAP_OK;
}

airgap_status_t airgap_sender_render_frame(
    airgap_sender_t *sender,
    uint32_t frame_seq,
    uint32_t pixfmt,
    void *pixels_out,
    size_t stride_bytes,
    size_t buffer_bytes) {
  if (sender == nullptr || pixels_out == nullptr ||
      sender->magic != airgap::internal::kSenderMagic) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  const uint32_t bpp = airgap::internal::bytes_per_pixel(pixfmt);
  if (bpp == 0u) return AIRGAP_ERR_INVALID_ARG;
  const size_t min_row_bytes = static_cast<size_t>(sender->cfg.canvas_width) * bpp;
  if (stride_bytes < min_row_bytes) return AIRGAP_ERR_INVALID_ARG;
  const size_t req_buf = stride_bytes * static_cast<size_t>(sender->cfg.canvas_height - 1u) + min_row_bytes;
  if (buffer_bytes < req_buf) return AIRGAP_ERR_BUFFER_TOO_SMALL;

  auto *fb = static_cast<uint8_t *>(pixels_out);
  const ptrdiff_t stride = static_cast<ptrdiff_t>(stride_bytes);
  const uint32_t sub = airgap::internal::active_subspace_for_frame(sender->cfg.preset, frame_seq);
  const double depth_scale = sender->cfg.modulation_depth / 0.40;
  const auto &cmap = airgap::internal::strip_cell_map();

  // 1. Blit 4 corner 120x120 CARACAL_FAR anchors (TL=0, TR=1, BR=2, BL=3)
  const uint32_t ax0[4] = {0u, AIRGAP_DEFAULT_WIDTH - 120u, AIRGAP_DEFAULT_WIDTH - 120u, 0u};
  const uint32_t ay0[4] = {0u, 0u, AIRGAP_DEFAULT_HEIGHT - 120u, AIRGAP_DEFAULT_HEIGHT - 120u};
  for (uint32_t a = 0u; a < 4u; ++a) {
    for (uint32_t y = 0u; y < 120u; ++y) {
      uint8_t *row_ptr = fb + static_cast<ptrdiff_t>(ay0[a] + y) * stride;
      const uint8_t *src = sender->corner_anchors[a] + y * 120u;
      for (uint32_t x = 0u; x < 120u; ++x) {
        const uint8_t v = src[x];
        airgap::internal::write_pixel(row_ptr, ax0[a] + x, pixfmt, v, v, v);
      }
    }
  }

  // 2. Render side bezels (cols 0..14 and 193..207) in strips 1..6 + extra edge X-saddles
  for (uint32_t r = 1u; r <= 6u; ++r) {
    const uint32_t base_row = r * AIRGAP_STRIP_CELL_ROWS;
    for (uint32_t lr = 0u; lr < AIRGAP_STRIP_CELL_ROWS; ++lr) {
      for (uint32_t side = 0u; side < 2u; ++side) {
        const uint32_t c_start = (side == 0u) ? 0u : 193u;
        const uint32_t s_col = airgap::internal::kEdgeSaddleGlobalCols[side];
        for (uint32_t c = c_start; c < c_start + 15u; ++c) {
          int32_t q12 = airgap::internal::kMidLinearQ12;
          if ((lr == 6u || lr == 7u) && (c == s_col || c == s_col + 1u)) {
            const bool bright = ((lr - 6u) == (c - s_col));
            q12 = bright ? 3482 : 287;
          }
          airgap::internal::render_cell_solid_q12(fb, stride, pixfmt, c, base_row + lr, q12);
        }
      }
    }
  }

  // 3. Render all 8 self-contained horizontal strips
  int16_t dr[64], dg[64], db[64];
  uint8_t hdr_bits72[9];
  for (uint32_t r = 0u; r < AIRGAP_STRIP_COUNT; ++r) {
    const uint32_t packet_id = (frame_seq & 0xFFFFu) * AIRGAP_STRIP_COUNT + r;
    if (!airgap::internal::encode_strip_payload_cells(sender, packet_id)) {
      return AIRGAP_ERR_INTERNAL;
    }
    if (!airgap::internal::encode_strip_header_72bits(
            sender->bobcat_ctx, sender->bobcat_ws, sender->bobcat_ws_bytes,
            frame_seq & 0xFFFFu, r, sender->mode_epoch, hdr_bits72)) {
      return AIRGAP_ERR_INTERNAL;
    }

    const uint32_t base_row = r * AIRGAP_STRIP_CELL_ROWS;
    for (uint32_t lr = 0u; lr < AIRGAP_STRIP_CELL_ROWS; ++lr) {
      for (uint32_t lc = 0u; lc < airgap::internal::kActiveCols; ++lc) {
        const uint32_t idx = lr * airgap::internal::kActiveCols + lc;
        const auto &slot = cmap.slots[idx];
        const uint32_t gc = airgap::internal::kActiveColStart + lc;
        const uint32_t gr = base_row + lr;

        switch (slot.role) {
          case airgap::internal::CellRole::kGrayPatch: {
            const int32_t q12 = airgap::internal::kGrayPatchLinearQ12[slot.sub_idx & 3u];
            airgap::internal::render_cell_solid_q12(fb, stride, pixfmt, gc, gr, q12);
            break;
          }
          case airgap::internal::CellRole::kSaddle: {
            const bool bright = (slot.sub_idx == 0u || slot.sub_idx == 3u); // TL & BR bright, TR & BL dark
            airgap::internal::render_cell_solid_q12(fb, stride, pixfmt, gc, gr, bright ? 3482 : 287);
            break;
          }
          case airgap::internal::CellRole::kHeader: {
            // Monochrome 4 Y-modes with cyclic mode diversity across copies c = h / 18 (0..3)
            // so EVERY header bit 0..71 is transmitted once on each mode m in {0, 1, 2, 3}!
            const uint32_t h_ord = static_cast<uint32_t>(slot.role_ord);
            const uint32_t copy_id = h_ord / 18u;
            const uint32_t grp_base = (h_ord % 18u) * 4u;
            uint32_t sym4 = 0u;
            for (uint32_t m = 0u; m < 4u; ++m) {
              const uint32_t bi = grp_base + ((m + copy_id) & 3u);
              sym4 = (sym4 << 1u) | airgap::internal::bit_get_msb(hdr_bits72, bi);
            }
            airgap::internal::synthesize_cell_rgb_delta_q12(
                AIRGAP_PRESET_SAFE, sub, sym4, depth_scale, dr, dg, db);
            airgap::internal::render_cell_rgb_delta_q12(fb, stride, pixfmt, gc, gr, dr, dg, db);
            break;
          }
          case airgap::internal::CellRole::kPilot: {
            const uint64_t pbits = airgap::internal::pilot_bits_for_cell(
                frame_seq & 0xFFFFu, r, slot.role_ord);
            const uint32_t sym = static_cast<uint32_t>(pbits) &
                                 ((1u << sender->pinfo.bits_per_cell) - 1u);
            airgap::internal::synthesize_cell_rgb_delta_q12(
                sender->cfg.preset, sub, sym, depth_scale, dr, dg, db);
            airgap::internal::render_cell_rgb_delta_q12(fb, stride, pixfmt, gc, gr, dr, dg, db);
            break;
          }
          case airgap::internal::CellRole::kData: {
            const uint32_t d_ord = slot.role_ord;
            uint32_t sym = 0u;
            if (sender->pinfo.bits_per_cell == 4u) {
              const uint8_t byte_v = sender->strip_interleaved_buf[d_ord >> 1u];
              sym = ((d_ord & 1u) == 0u) ? ((byte_v >> 4u) & 0xFu) : (byte_v & 0xFu);
            } else if (sender->pinfo.bits_per_cell == 8u) {
              sym = sender->strip_interleaved_buf[d_ord];
            } else {
              sym = (static_cast<uint32_t>(sender->strip_interleaved_buf[d_ord * 2u]) << 8u) |
                    static_cast<uint32_t>(sender->strip_interleaved_buf[d_ord * 2u + 1u]);
            }
            airgap::internal::synthesize_cell_rgb_delta_q12(
                sender->cfg.preset, sub, sym, depth_scale, dr, dg, db);
            airgap::internal::render_cell_rgb_delta_q12(fb, stride, pixfmt, gc, gr, dr, dg, db);
            break;
          }
        }
      }
    }
  }
  return AIRGAP_OK;
}

} // extern "C"
