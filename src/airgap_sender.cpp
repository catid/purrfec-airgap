/*
 * purrfec-airgap (AIRGAP_1.0) — Zero-Allocation Multi-Grid Optical Sender & Return-Beacon Controller
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_state.hpp"
#include <algorithm>

namespace airgap::internal {
namespace {

static bool query_sender_bobcat_ws(uint32_t preset, bool all_presets, size_t *out_ws) noexcept {
  size_t max_ws = 0u;
  {
    bobcat_golay_short_params_t gp{};
    gp.profile = BOBCAT_SHORT_M17;
    gp.algorithm = BOBCAT_SHORT_ML;
    size_t g_ws = 0u;
    if (bobcat_golay_short_workspace_bytes(&gp, &g_ws) != BOBCAT_OK) return false;
    if (g_ws > max_ws) max_ws = g_ws;
  }
  if (all_presets || preset == AIRGAP_PRESET_SAFE) {
    bobcat_ldpc_hf_params_t lp{};
    lp.graph = BOBCAT_LDPC_C2_1024_2048;
    lp.iterations = 25u;
    size_t l_ws = 0u;
    if (bobcat_ldpc_hf_workspace_bytes(&lp, &l_ws) != BOBCAT_OK) return false;
    if (l_ws > max_ws) max_ws = l_ws;
  }
  if (all_presets || preset == AIRGAP_PRESET_TURBO) {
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
  }
  if (all_presets || (preset != AIRGAP_PRESET_SAFE && preset != AIRGAP_PRESET_TURBO)) {
    bobcat_tpc_params_t tp{BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u};
    size_t t_ws = 0u;
    if (bobcat_tpc_workspace_bytes(&tp, &t_ws) != BOBCAT_OK) return false;
    if (t_ws > max_ws) max_ws = t_ws;
  }
  *out_ws = align_up_64(max_ws);
  return true;
}

struct SenderArenaLayout {
  uint32_t fountain_block_bytes;
  uint32_t raw_fbytes;
  uint32_t padded_fbytes;
  bool adaptive_subblocks;
  bool beacon_rx;
  WirehairV3Descriptor wh_desc;
  WirehairV3Requirements wh_req;
  size_t off_hdr;
  size_t off_msg;
  size_t off_wh;
  size_t off_bws;
  size_t bobcat_ws_bytes;
  size_t off_cont;
  size_t cont_bytes;
  size_t off_luma;
  size_t luma_bytes;
  size_t off_caracal;
  size_t caracal_bytes;
  size_t off_dets;
  size_t dets_bytes;
  size_t total_ws;
};

static bool compute_sender_layout(
    const airgap_config_t *cfg,
    size_t payload_bytes,
    SenderArenaLayout *L) noexcept {
  std::memset(L, 0, sizeof(*L));
  airgap_preset_info_t pinfo{};
  if (airgap_preset_info(cfg->preset, &pinfo) != AIRGAP_OK) return false;
  if (payload_bytes > cfg->max_transfer_bytes || payload_bytes > AIRGAP_MAX_TRANSFER_BYTES) {
    return false;
  }

  const uint64_t raw_fb = static_cast<uint64_t>(AIRGAP_MANIFEST_WIRE_BYTES) + payload_bytes;
  L->adaptive_subblocks = (cfg->flags & AIRGAP_FLAG_ADAPTIVE_STREAM) != 0u;
  L->beacon_rx = L->adaptive_subblocks || ((cfg->flags & AIRGAP_FLAG_ENABLE_BEACON_RX) != 0u);
  if (cfg->preset == AIRGAP_PRESET_CONTINUOUS) {
    L->fountain_block_bytes = continuous_fountain_block_bytes(raw_fb);
  } else {
    L->fountain_block_bytes = L->adaptive_subblocks ? kSafePayloadBytes : pinfo.strip_payload_bytes;
  }
  const uint64_t min_fb = static_cast<uint64_t>(L->fountain_block_bytes) * 2ULL;
  const uint64_t padded_fb = (raw_fb < min_fb) ? min_fb : raw_fb;
  if (padded_fb > UINT32_MAX) return false;

  L->raw_fbytes = static_cast<uint32_t>(raw_fb);
  L->padded_fbytes = static_cast<uint32_t>(padded_fb);

  if (wirehair_v3_descriptor_init(
          &L->wh_desc, WIREHAIR_V3_PROFILE_DEFAULT, padded_fb,
          L->fountain_block_bytes, cfg->session_seed) != WirehairV3_Success) {
    return false;
  }
  WirehairV3EncoderOptions eopt{};
  eopt.isa_override = WirehairV3Isa_Auto;
  if (wirehair_v3_encoder_requirements(&L->wh_desc, &eopt, &L->wh_req) != WirehairV3_Success) {
    return false;
  }
  if (cfg->preset == AIRGAP_PRESET_CONTINUOUS && !L->adaptive_subblocks) {
    L->bobcat_ws_bytes = 64u;
  } else {
    const bool need_all_codecs = L->adaptive_subblocks;
    if (!query_sender_bobcat_ws(cfg->preset, need_all_codecs, &L->bobcat_ws_bytes)) {
      return false;
    }
  }

  size_t cur = 0u;
  L->off_hdr = cur;
  cur += align_up_64(sizeof(airgap_sender_t));

  L->off_msg = cur;
  cur += align_up_64(static_cast<size_t>(padded_fb));

  L->off_wh = cur;
  cur += align_up_64(static_cast<size_t>(L->wh_req.arena_bytes));

  L->off_bws = cur;
  cur += L->bobcat_ws_bytes;

  if (cfg->preset == AIRGAP_PRESET_CONTINUOUS) {
    L->off_cont = cur;
    L->cont_bytes = align_up_64(continuous_tx_scratch_bytes());
    cur += L->cont_bytes;
  }

  if (L->beacon_rx) {
    L->off_luma = cur;
    L->luma_bytes = align_up_64(static_cast<size_t>(cfg->max_camera_width) *
                                static_cast<size_t>(cfg->max_camera_height));
    cur += L->luma_bytes;

    const size_t cws = caracal_workspace_size(
        static_cast<int>(cfg->max_camera_width), static_cast<int>(cfg->max_camera_height));
    if (cws == 0u) return false;
    L->off_caracal = cur;
    L->caracal_bytes = align_up_64(cws);
    cur += L->caracal_bytes;

    L->off_dets = cur;
    L->dets_bytes = align_up_64(16u * sizeof(caracal_detection_t));
    cur += L->dets_bytes;
  }

  L->total_ws = cur;
  return true;
}

static bool refresh_sender_anchors(airgap_sender_t *s) noexcept {
  const bool is_cont = (s->active_preset == AIRGAP_PRESET_CONTINUOUS);
  if (is_cont) {
    const bool far_p = (s->cfg.flags & AIRGAP_FLAG_CONTINUOUS_FAR) != 0u;
    const bool large_blk = (s->fountain_block_bytes != kContinuousFineBlockBytes);
    s->mode_word7 = pack_continuous_word6(far_p, large_blk, s->cfg.session_epoch);
  } else {
    s->mode_word7 = pack_mode_word7(
        s->active_preset, s->active_grid, s->adaptive_subblocks, s->cfg.session_epoch);
  }
  const GridSpec &gsp = grid_spec(s->active_grid);
  const uint32_t apx = is_cont ? kContinuousAnchorPx : gsp.anchor_px;
  const int32_t bl_id = is_cont
      ? (kContinuousBlBaseId + static_cast<int32_t>(s->mode_word7))
      : (kCornerBlBaseId + static_cast<int32_t>(s->mode_word7));
  const int32_t anchor_ids[4] = {0, 1, 2, bl_id};
  for (uint32_t a = 0u; a < 4u; ++a) {
    caracal_render_options_t ro{};
    caracal_render_options_init(&ro);
    ro.profile = CARACAL_FAR;
    ro.id = anchor_ids[a];
    ro.pixels = static_cast<int>(apx);
    ro.black = 12u;
    ro.white = 235u;
    ro.quiet = 0.125;
    if (caracal_render_gray(
            &ro, s->corner_anchors[a], static_cast<int>(apx),
            sizeof(s->corner_anchors[a])) != CARACAL_OK) {
      return false;
    }
  }
  if (is_cont) {
    const int32_t int_ids[2] = {
        kContinuousClId,
        kContinuousCrBaseId + static_cast<int32_t>(s->mode_word7),
    };
    for (uint32_t ia = 0u; ia < 2u; ++ia) {
      caracal_render_options_t ro{};
      caracal_render_options_init(&ro);
      ro.profile = CARACAL_FAR;
      ro.id = int_ids[ia];
      ro.pixels = static_cast<int>(kContinuousInteriorAnchorPx);
      ro.black = 12u;
      ro.white = 235u;
      ro.quiet = 0.125;
      if (caracal_render_gray(
              &ro, s->interior_anchors[ia], static_cast<int>(kContinuousInteriorAnchorPx),
              sizeof(s->interior_anchors[ia])) != CARACAL_OK) {
        return false;
      }
    }
    const int32_t mic_ids[4] = {
        kContinuousCtBaseId + static_cast<int32_t>(s->mode_word7),
        kContinuousCbBaseId + static_cast<int32_t>(s->mode_word7),
        kContinuousQlId,
        kContinuousQrId,
    };
    for (uint32_t ma = 0u; ma < 4u; ++ma) {
      caracal_render_options_t ro{};
      caracal_render_options_init(&ro);
      ro.profile = CARACAL_FAR;
      ro.id = mic_ids[ma];
      ro.pixels = static_cast<int>(kContinuousMicroAnchorPx);
      ro.black = 16u;
      ro.white = 214u;
      ro.quiet = 0.125;
      if (caracal_render_gray(
              &ro, s->micro_anchors[ma], static_cast<int>(kContinuousMicroAnchorPx),
              sizeof(s->micro_anchors[ma])) != CARACAL_OK) {
        return false;
      }
    }
  }
  return true;
}

static void fill_rect_solid_q12(
    uint8_t *fb_base, ptrdiff_t stride, uint32_t pixfmt,
    uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, int32_t lin_q12) noexcept {
  const uint8_t v = airgap_srgb_encode_q12(lin_q12);
  for (uint32_t dy = 0u; dy < h; ++dy) {
    uint8_t *row_ptr = fb_base + static_cast<ptrdiff_t>(y0 + dy) * stride;
    for (uint32_t dx = 0u; dx < w; ++dx) {
      write_pixel_any(row_ptr, x0 + dx, pixfmt, v, v, v);
    }
  }
}

static void render_cell_solid_q12(
    uint8_t *fb_base, ptrdiff_t stride, uint32_t pixfmt,
    const GridSpec &sp, uint32_t cell_col, uint32_t cell_row, int32_t lin_q12) noexcept {
  const uint32_t px0 = sp.x_margin + cell_col * sp.cell_px;
  const uint32_t py0 = sp.y_margin + cell_row * sp.cell_px;
  fill_rect_solid_q12(fb_base, stride, pixfmt, px0, py0, sp.cell_px, sp.cell_px, lin_q12);
}

// Renders one 8x8 Walsh Q12 delta block onto a (cell_px x cell_px) display cell with ZERO resampling moire:
// - cell_px == 8, 16, 24: exact 1x1, 2x2, 3x3 integer pixel blocks per Walsh sample.
// - cell_px == 12: exact photon-domain Q12 box integration (3x3 exact integer blocks on all Safe/Balanced modes!).
static void render_cell_rgb_delta_q12(
    uint8_t *fb_base, ptrdiff_t stride, uint32_t pixfmt,
    const GridSpec &sp, uint32_t cell_col, uint32_t cell_row,
    const int16_t dr[64], const int16_t dg[64], const int16_t db[64]) noexcept {
  const uint8_t *lut = srgb_lut_q12();
  const uint32_t px0 = sp.x_margin + cell_col * sp.cell_px;
  const uint32_t py0 = sp.y_margin + cell_row * sp.cell_px;
  const uint32_t cpx = sp.cell_px;

  if (cpx == 8u) {
    if (pixfmt == AIRGAP_PIXFMT_RGBA8 || pixfmt == AIRGAP_PIXFMT_BGRA8) {
      const bool bgra = (pixfmt == AIRGAP_PIXFMT_BGRA8);
      for (uint32_t dy = 0u; dy < 8u; ++dy) {
        uint8_t *p = fb_base + static_cast<ptrdiff_t>(py0 + dy) * stride + static_cast<size_t>(px0) * 4u;
        const uint32_t base_i = dy * 8u;
        for (uint32_t dx = 0u; dx < 8u; ++dx) {
          const uint32_t idx = base_i + dx;
          const uint8_t sr = lut[std::clamp(kMidLinearQ12 + static_cast<int32_t>(dr[idx]), 0, 3960)];
          const uint8_t sg = lut[std::clamp(kMidLinearQ12 + static_cast<int32_t>(dg[idx]), 0, 3960)];
          const uint8_t sb = lut[std::clamp(kMidLinearQ12 + static_cast<int32_t>(db[idx]), 0, 3960)];
          p[dx * 4u + 0u] = bgra ? sb : sr;
          p[dx * 4u + 1u] = sg;
          p[dx * 4u + 2u] = bgra ? sr : sb;
          p[dx * 4u + 3u] = 255u;
        }
      }
      return;
    }
    for (uint32_t dy = 0u; dy < 8u; ++dy) {
      uint8_t *row_ptr = fb_base + static_cast<ptrdiff_t>(py0 + dy) * stride;
      for (uint32_t dx = 0u; dx < 8u; ++dx) {
        const uint32_t idx = dy * 8u + dx;
        const int32_t lr = std::clamp(kMidLinearQ12 + static_cast<int32_t>(dr[idx]), 0, 3960);
        const int32_t lg = std::clamp(kMidLinearQ12 + static_cast<int32_t>(dg[idx]), 0, 3960);
        const int32_t lb = std::clamp(kMidLinearQ12 + static_cast<int32_t>(db[idx]), 0, 3960);
        write_pixel_any(row_ptr, px0 + dx, pixfmt, lut[lr], lut[lg], lut[lb]);
      }
    }
    return;
  }

  if (cpx == 16u || cpx == 24u) {
    const uint32_t rep = cpx >> 3u; // 2 or 3 exact integer pixels per Walsh sample
    if (pixfmt == AIRGAP_PIXFMT_RGBA8 || pixfmt == AIRGAP_PIXFMT_BGRA8) {
      const bool bgra = (pixfmt == AIRGAP_PIXFMT_BGRA8);
      for (uint32_t wy = 0u; wy < 8u; ++wy) {
        uint8_t *row0 = fb_base + static_cast<ptrdiff_t>(py0 + wy * rep) * stride + static_cast<size_t>(px0) * 4u;
        for (uint32_t wx = 0u; wx < 8u; ++wx) {
          const uint32_t idx = wy * 8u + wx;
          const uint8_t sr = lut[std::clamp(kMidLinearQ12 + static_cast<int32_t>(dr[idx]), 0, 3960)];
          const uint8_t sg = lut[std::clamp(kMidLinearQ12 + static_cast<int32_t>(dg[idx]), 0, 3960)];
          const uint8_t sb = lut[std::clamp(kMidLinearQ12 + static_cast<int32_t>(db[idx]), 0, 3960)];
          uint8_t px4[4] = {bgra ? sb : sr, sg, bgra ? sr : sb, 255u};
          for (uint32_t rx = 0u; rx < rep; ++rx) {
            std::memcpy(row0 + static_cast<size_t>(wx * rep + rx) * 4u, px4, 4u);
          }
        }
        const size_t cell_row_bytes = static_cast<size_t>(cpx) * 4u;
        for (uint32_t ry = 1u; ry < rep; ++ry) {
          std::memcpy(row0 + static_cast<ptrdiff_t>(ry) * stride, row0, cell_row_bytes);
        }
      }
      return;
    }
    for (uint32_t wy = 0u; wy < 8u; ++wy) {
      for (uint32_t wx = 0u; wx < 8u; ++wx) {
        const uint32_t idx = wy * 8u + wx;
        const uint8_t sr = lut[std::clamp(kMidLinearQ12 + static_cast<int32_t>(dr[idx]), 0, 3960)];
        const uint8_t sg = lut[std::clamp(kMidLinearQ12 + static_cast<int32_t>(dg[idx]), 0, 3960)];
        const uint8_t sb = lut[std::clamp(kMidLinearQ12 + static_cast<int32_t>(db[idx]), 0, 3960)];
        for (uint32_t ry = 0u; ry < rep; ++ry) {
          uint8_t *row_ptr = fb_base + static_cast<ptrdiff_t>(py0 + wy * rep + ry) * stride;
          const uint32_t bx = px0 + wx * rep;
          for (uint32_t rx = 0u; rx < rep; ++rx) {
            write_pixel_any(row_ptr, bx + rx, pixfmt, sr, sg, sb);
          }
        }
      }
    }
    return;
  }

  // cpx == 12: exact 1/3-unit box integration across [px * 2/3, (px+1) * 2/3] in [0..8]:
  // For each display pixel p in 0..11: q = p / 3 (0..3), r = p % 3:
  //   r == 0 -> 100% sample (2*q)       [weights 2, 0]
  //   r == 1 -> 50% (2*q) + 50% (2*q+1) [weights 1, 1]
  //   r == 2 -> 100% sample (2*q+1)     [weights 0, 2]
  // Notice: [0..2/3], [2/3..4/3], [4/3..2] has exact midpoint split at 1.0 on r==1 -> weights (1/2, 1/2)!
  for (uint32_t py = 0u; py < 12u; ++py) {
    uint8_t *row_ptr = fb_base + static_cast<ptrdiff_t>(py0 + py) * stride;
    const uint32_t qy = py / 3u;
    const uint32_t ry = py % 3u;
    const uint32_t wy0 = 2u * qy, wy1 = 2u * qy + 1u;
    const int32_t ay0 = (ry == 0u) ? 2 : ((ry == 1u) ? 1 : 0);
    const int32_t ay1 = 2 - ay0;

    for (uint32_t px = 0u; px < 12u; ++px) {
      const uint32_t qx = px / 3u;
      const uint32_t rx = px % 3u;
      const uint32_t wx0 = 2u * qx, wx1 = 2u * qx + 1u;
      const int32_t ax0 = (rx == 0u) ? 2 : ((rx == 1u) ? 1 : 0);
      const int32_t ax1 = 2 - ax0;

      const int32_t w00 = ay0 * ax0, w01 = ay0 * ax1, w10 = ay1 * ax0, w11 = ay1 * ax1;
      const uint32_t i00 = wy0 * 8u + wx0, i01 = wy0 * 8u + wx1;
      const uint32_t i10 = wy1 * 8u + wx0, i11 = wy1 * 8u + wx1;

      const int32_t vr = (w00 * dr[i00] + w01 * dr[i01] + w10 * dr[i10] + w11 * dr[i11] + 2) >> 2;
      const int32_t vg = (w00 * dg[i00] + w01 * dg[i01] + w10 * dg[i10] + w11 * dg[i11] + 2) >> 2;
      const int32_t vb = (w00 * db[i00] + w01 * db[i01] + w10 * db[i10] + w11 * db[i11] + 2) >> 2;

      const int32_t lr = std::clamp(kMidLinearQ12 + vr, 0, 3960);
      const int32_t lg = std::clamp(kMidLinearQ12 + vg, 0, 3960);
      const int32_t lb = std::clamp(kMidLinearQ12 + vb, 0, 3960);
      write_pixel_any(row_ptr, px0 + px, pixfmt, lut[lr], lut[lg], lut[lb]);
    }
  }
}

static bool encode_strip_header_72bits(
    const bobcat_context_t &bctx,
    uint8_t *bws, size_t bws_bytes,
    uint32_t frame_seq, uint32_t strip_id, uint32_t mode_word5,
    uint8_t out_bits72[9]) noexcept {
  const uint32_t hdr24 = ((frame_seq & 0xFFFFu) << 8u) |
                         ((strip_id & 0x7u) << 5u) |
                         (mode_word5 & 0x1Fu);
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
    airgap_sender_t *s, uint32_t preset, uint32_t base_packet_id) noexcept {
  airgap_preset_info_t pinfo{};
  if (airgap_preset_info(preset, &pinfo) != AIRGAP_OK) return false;

  uint8_t *msg = s->strip_msg_buf;
  std::memset(msg, 0, pinfo.inner_data_bytes + 8u);

  const uint32_t n_sub = s->adaptive_subblocks ? subblocks_for_preset_adaptive(preset) : 1u;
  const uint32_t blk_sz = s->fountain_block_bytes;
  for (uint32_t sb = 0u; sb < n_sub; ++sb) {
    uint32_t emitted_bytes = 0u;
    if (wirehair_v3_encoder_emit_packet(
            s->wh_enc, base_packet_id + sb,
            msg + kStripFrameHdrBytes + sb * blk_sz,
            blk_sz, &emitted_bytes) != WirehairV3_Success) {
      return false;
    }
  }

  // Write 16-byte strip framing header + outer CRC-32C over full strip_payload_bytes
  write_le32(msg + 0u, base_packet_id);
  write_le32(msg + 4u, s->raw_fountain_bytes);
  write_le32(msg + 8u, s->eff_session_seed);
  uint32_t crc = airgap_crc32c(0u, msg, 12u);
  crc = airgap_crc32c(crc, msg + kStripFrameHdrBytes, pinfo.strip_payload_bytes);
  write_le32(msg + 12u, crc);
  whiten_strip_bytes(msg, pinfo.inner_data_bytes, base_packet_id, s->eff_session_seed);

  if (preset == AIRGAP_PRESET_SAFE) {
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
    interleave_bits_997_msb(s->strip_cw_buf, s->strip_interleaved_buf, 8192u);
    return true;
  }

  if (preset == AIRGAP_PRESET_TURBO) {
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

  msg[1592] = 0u;
  bobcat_tpc_params_t tp{BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u};
  if (bobcat_tpc_encode(
          &s->bobcat_ctx, &tp,
          {msg, 1593u},
          {s->bobcat_ws, s->bobcat_ws_bytes},
          {s->strip_cw_buf, 2048u}) != BOBCAT_OK) {
    return false;
  }
  interleave_bits_997_msb(s->strip_cw_buf, s->strip_interleaved_buf, 16384u);
  return true;
}

// Compact stack-resident separable 8x8 Walsh delta LUT (5,632 B << 12 KiB stack gate!)
struct WalshFrameLut {
  struct BalLut {
    int16_t y[16][64];
    int16_t c[4][64];
  };
  struct TurLut {
    int16_t y_hi[8][64];
    int16_t y_lo[8][64];
    int16_t c_hi[8][64];
    int16_t c_lo[4][64];
  };
  int16_t safe_y[16][64];
  union {
    BalLut bal;
    TurLut tur;
  };
};

static void init_walsh_frame_lut(
    uint32_t preset, uint32_t sub, double depth_scale, WalshFrameLut *lut) noexcept {
  const auto &W = walsh_basis_8x8();
  const int32_t scale_q10 = std::clamp(static_cast<int32_t>(depth_scale * 1024.0 + 0.5), 128, 1280);
  {
    const int32_t amp_safe = (312 * scale_q10) >> 10;
    for (uint32_t sym = 0u; sym < 16u; ++sym) {
      for (uint32_t px = 0u; px < 64u; ++px) {
        int32_t dy = 0;
        for (uint32_t m = 0u; m < 4u; ++m) {
          const int32_t bsign = ((sym >> (3u - m)) & 1u) ? -1 : +1;
          const uint8_t widx = kCoreWalshIdx[sub][m];
          dy += bsign * ((amp_safe * kPreEmphCoreQ10[m]) >> 10) * static_cast<int32_t>(W[widx][px]);
        }
        lut->safe_y[sym][px] = static_cast<int16_t>(dy);
      }
    }
  }
  if (preset == AIRGAP_PRESET_SAFE) return;

  const uint32_t s2 = sub & 1u;
  if (preset == AIRGAP_PRESET_TURBO) {
    const int32_t amp_y = (180 * scale_q10) >> 10;
    const int32_t amp_c = (172 * scale_q10) >> 10;
    for (uint32_t b3 = 0u; b3 < 8u; ++b3) {
      for (uint32_t px = 0u; px < 64u; ++px) {
        int32_t yh = 0, yl = 0, ch = 0;
        for (uint32_t m = 0u; m < 3u; ++m) {
          const int32_t sgn = ((b3 >> (2u - m)) & 1u) ? -1 : +1;
          yh += sgn * ((amp_y * kPreEmphTurbo6Q10[m]) >> 10) * static_cast<int32_t>(W[kTurbo6WalshIdx[s2][m]][px]);
          yl += sgn * ((amp_y * kPreEmphTurbo6Q10[3u + m]) >> 10) * static_cast<int32_t>(W[kTurbo6WalshIdx[s2][3u + m]][px]);
          ch += sgn * ((amp_c * kPreEmphTurbo6Q10[m]) >> 10) * static_cast<int32_t>(W[kTurbo6WalshIdx[s2][m]][px]);
        }
        lut->tur.y_hi[b3][px] = static_cast<int16_t>(yh);
        lut->tur.y_lo[b3][px] = static_cast<int16_t>(yl);
        lut->tur.c_hi[b3][px] = static_cast<int16_t>(ch);
      }
    }
    for (uint32_t b2 = 0u; b2 < 4u; ++b2) {
      for (uint32_t px = 0u; px < 64u; ++px) {
        int32_t cl = 0;
        for (uint32_t m = 0u; m < 2u; ++m) {
          const int32_t sgn = ((b2 >> (1u - m)) & 1u) ? -1 : +1;
          cl += sgn * ((amp_c * kPreEmphTurbo6Q10[3u + m]) >> 10) * static_cast<int32_t>(W[kTurbo6WalshIdx[s2][3u + m]][px]);
        }
        lut->tur.c_lo[b2][px] = static_cast<int16_t>(cl);
      }
    }
    return;
  }

  const int32_t amp_y = (262 * scale_q10) >> 10;
  const int32_t amp_c = (294 * scale_q10) >> 10;
  for (uint32_t sym4 = 0u; sym4 < 16u; ++sym4) {
    for (uint32_t px = 0u; px < 64u; ++px) {
      int32_t dy = 0;
      for (uint32_t m = 0u; m < 4u; ++m) {
        const int32_t sy = ((sym4 >> (3u - m)) & 1u) ? -1 : +1;
        dy += sy * ((amp_y * kPreEmphCoreQ10[m]) >> 10) * static_cast<int32_t>(W[kCoreWalshIdx[s2][m]][px]);
      }
      lut->bal.y[sym4][px] = static_cast<int16_t>(dy);
    }
  }
  for (uint32_t sym2 = 0u; sym2 < 4u; ++sym2) {
    for (uint32_t px = 0u; px < 64u; ++px) {
      int32_t dc = 0;
      for (uint32_t m = 0u; m < 2u; ++m) {
        const int32_t sc = ((sym2 >> (1u - m)) & 1u) ? -1 : +1;
        dc += sc * ((amp_c * kPreEmphChromaQ10[m]) >> 10) * static_cast<int32_t>(W[kCoreWalshIdx[s2][m]][px]);
      }
      lut->bal.c[sym2][px] = static_cast<int16_t>(dc);
    }
  }
}

static inline void eval_walsh_frame_lut(
    const WalshFrameLut &lut, uint32_t preset, uint32_t symbol_bits,
    int16_t out_dr[64], int16_t out_dg[64], int16_t out_db[64]) noexcept {
  if (preset == AIRGAP_PRESET_SAFE) {
    const int16_t *sy = lut.safe_y[symbol_bits & 0xFu];
    std::memcpy(out_dr, sy, 64u * sizeof(int16_t));
    std::memcpy(out_dg, sy, 64u * sizeof(int16_t));
    std::memcpy(out_db, sy, 64u * sizeof(int16_t));
    return;
  }
  if (preset == AIRGAP_PRESET_TURBO) {
    const int16_t *yh  = lut.tur.y_hi[(symbol_bits >> 13u) & 0x7u];
    const int16_t *yl  = lut.tur.y_lo[(symbol_bits >> 10u) & 0x7u];
    const int16_t *coh = lut.tur.c_hi[(symbol_bits >> 7u)  & 0x7u];
    const int16_t *col = lut.tur.c_lo[(symbol_bits >> 5u)  & 0x3u];
    const int16_t *cgh = lut.tur.c_hi[(symbol_bits >> 2u)  & 0x7u];
    const int16_t *cgl = lut.tur.c_lo[symbol_bits & 0x3u];
    for (uint32_t px = 0u; px < 64u; ++px) {
      const int32_t dy  = static_cast<int32_t>(yh[px])  + static_cast<int32_t>(yl[px]);
      const int32_t dco = static_cast<int32_t>(coh[px]) + static_cast<int32_t>(col[px]);
      const int32_t dcg = static_cast<int32_t>(cgh[px]) + static_cast<int32_t>(cgl[px]);
      const int32_t t  = dy - (dcg >> 1);
      const int32_t dg = dcg + t;
      const int32_t db = t - (dco >> 1);
      const int32_t dr = db + dco;
      out_dr[px] = static_cast<int16_t>(dr);
      out_dg[px] = static_cast<int16_t>(dg);
      out_db[px] = static_cast<int16_t>(db);
    }
    return;
  }
  const int16_t *yv  = lut.bal.y[(symbol_bits >> 4u) & 0xFu];
  const int16_t *cov = lut.bal.c[(symbol_bits >> 2u) & 0x3u];
  const int16_t *cgv = lut.bal.c[symbol_bits & 0x3u];
  for (uint32_t px = 0u; px < 64u; ++px) {
    const int32_t dy  = yv[px];
    const int32_t dco = cov[px];
    const int32_t dcg = cgv[px];
    const int32_t t  = dy - (dcg >> 1);
    const int32_t dg = dcg + t;
    const int32_t db = t - (dco >> 1);
    const int32_t dr = db + dco;
    out_dr[px] = static_cast<int16_t>(dr);
    out_dg[px] = static_cast<int16_t>(dg);
    out_db[px] = static_cast<int16_t>(db);
  }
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
  airgap::internal::SenderArenaLayout L{};
  if (!airgap::internal::compute_sender_layout(cfg, payload_bytes, &L)) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  *out_bytes = L.total_ws;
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

  airgap::internal::SenderArenaLayout L{};
  if (!airgap::internal::compute_sender_layout(cfg, payload_bytes, &L)) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (workspace_bytes < L.total_ws) return AIRGAP_ERR_BUFFER_TOO_SMALL;

  size_t fn_copy_len = 0u;
  if (filename != nullptr) {
    while (fn_copy_len + 1u < AIRGAP_MAX_FILENAME_BYTES && filename[fn_copy_len] != '\0') {
      ++fn_copy_len;
    }
  }
  if (airgap::internal::spans_overlap(workspace, workspace_bytes, cfg, sizeof(*cfg)) ||
      (payload_bytes > 0u &&
       airgap::internal::spans_overlap(workspace, workspace_bytes, payload, payload_bytes)) ||
      (filename != nullptr &&
       airgap::internal::spans_overlap(workspace, workspace_bytes, filename, fn_copy_len + 1u))) {
    return AIRGAP_ERR_INVALID_ARG;
  }

  uint8_t payload_digest[32] = {};
  if (airgap_sha256(payload, payload_bytes, payload_digest) != AIRGAP_OK) {
    return AIRGAP_ERR_INTERNAL;
  }
  const uint32_t eff_seed = (cfg->session_seed != 0u)
      ? cfg->session_seed
      : (airgap::internal::read_le32(payload_digest) | 1u);

  const airgap_config_t cfg_snap = *cfg;
  char fn_snap[AIRGAP_MAX_FILENAME_BYTES] = {};
  if (fn_copy_len > 0u) {
    std::memcpy(fn_snap, filename, fn_copy_len);
  }

  auto *base = static_cast<uint8_t *>(workspace);
  auto *s = reinterpret_cast<airgap_sender_t *>(base + L.off_hdr);
  std::memset(s, 0, sizeof(*s));
  s->cfg = cfg_snap;
  s->eff_session_seed = eff_seed;
  s->active_backend = active;
  s->active_preset = cfg_snap.preset;
  s->active_grid = airgap::internal::resolve_concrete_grid(cfg_snap.grid, cfg_snap.preset);
  s->adaptive_subblocks = L.adaptive_subblocks;
  s->beacon_rx_enabled = L.beacon_rx;
  s->fountain_block_bytes = L.fountain_block_bytes;
  s->raw_fountain_bytes = L.raw_fbytes;
  s->padded_fountain_bytes = L.padded_fbytes;
  s->wh_desc = L.wh_desc;
  if (eff_seed != cfg_snap.session_seed) {
    if (wirehair_v3_descriptor_init(
            &s->wh_desc, WIREHAIR_V3_PROFILE_DEFAULT, L.padded_fbytes,
            L.fountain_block_bytes, eff_seed) != WirehairV3_Success) {
      return AIRGAP_ERR_INTERNAL;
    }
  }
  s->bobcat_ws = base + L.off_bws;
  s->bobcat_ws_bytes = L.bobcat_ws_bytes;
  if (L.cont_bytes > 0u) {
    s->cont_scratch = base + L.off_cont;
    s->cont_scratch_bytes = L.cont_bytes;
    std::memset(s->cont_scratch, 0, L.cont_bytes);
  }

  if (L.beacon_rx) {
    s->cam_luma_buf = base + L.off_luma;
    s->cam_luma_cap = L.luma_bytes;
    s->caracal_ws = base + L.off_caracal;
    s->caracal_ws_bytes = L.caracal_bytes;
    s->det_scratch16 = reinterpret_cast<caracal_detection_t *>(base + L.off_dets);
  }

  s->manifest.file_bytes = payload_bytes;
  s->manifest.total_blocks = L.wh_req.block_count;
  s->manifest.block_bytes = L.fountain_block_bytes;
  s->manifest.session_seed = eff_seed;
  s->manifest.preset = cfg_snap.preset;
  std::memcpy(s->manifest.sha256, payload_digest, 32u);
  std::memcpy(s->manifest.filename, fn_snap, AIRGAP_MAX_FILENAME_BYTES);

  uint8_t *fmsg = base + L.off_msg;
  std::memset(fmsg, 0, L.padded_fbytes);
  fmsg[0] = 'A'; fmsg[1] = 'G'; fmsg[2] = 'P'; fmsg[3] = '1';
  airgap::internal::write_le32(
      fmsg + 4u,
      (1u) | ((cfg_snap.preset & 0xFFu) << 8u) | ((cfg_snap.session_epoch & 0xFFu) << 16u));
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

  if (bobcat_context_init(
          &s->bobcat_ctx, airgap::internal::map_backend_to_bobcat(active), 0u) != BOBCAT_OK) {
    return AIRGAP_ERR_INTERNAL;
  }

  if (!airgap::internal::refresh_sender_anchors(s)) {
    return AIRGAP_ERR_INTERNAL;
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
  size_t req_buf = 0u;
  if (!airgap::internal::validate_image_extent(
          pixfmt, sender->cfg.canvas_width, sender->cfg.canvas_height, stride_bytes, &req_buf)) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (buffer_bytes < req_buf) return AIRGAP_ERR_BUFFER_TOO_SMALL;

  if (sender->active_preset == AIRGAP_PRESET_CONTINUOUS) {
    const airgap_status_t cst =
        airgap::internal::render_continuous_frame(sender, frame_seq, pixfmt, pixels_out, stride_bytes);
    if (cst == AIRGAP_OK) {
      sender->frames_rendered++;
      sender->emitted_payload_bytes += 52710ULL;
    }
    return cst;
  }

  // Determine frame's (grid, preset, base_packet_id)
  uint32_t frame_grid = sender->active_grid;
  uint32_t frame_preset = sender->active_preset;
  uint32_t base_packet_id = 0u;

  if (!sender->adaptive_subblocks && !sender->has_stepped_mode) {
    const auto &gsp0 = airgap::internal::grid_spec(frame_grid);
    base_packet_id = static_cast<uint32_t>(
        (static_cast<uint64_t>(frame_seq) * static_cast<uint64_t>(gsp0.strip_count)) & 0xFFFFFFULL);
    if (base_packet_id + gsp0.strip_count > sender->next_packet_id) {
      sender->next_packet_id = base_packet_id + gsp0.strip_count;
    }
  } else {
    auto &ent = sender->frame_ring[frame_seq & 15u];
    if (ent.valid != 0u && ent.frame_seq == frame_seq) {
      base_packet_id = ent.base_packet_id;
      frame_grid = ent.grid;
      frame_preset = ent.preset;
    } else {
      const auto &gsp_cur = airgap::internal::grid_spec(frame_grid);
      const uint32_t n_sub = sender->adaptive_subblocks
          ? airgap::internal::subblocks_for_preset_adaptive(frame_preset)
          : 1u;
      base_packet_id = sender->next_packet_id;
      sender->next_packet_id += gsp_cur.strip_count * n_sub;
      ent = {1u, frame_seq, base_packet_id, frame_grid, frame_preset};
    }
  }

  // Ensure cached corner anchors match (frame_grid, frame_preset)
  const uint32_t req_word7 = airgap::internal::pack_mode_word7(
      frame_preset, frame_grid, sender->adaptive_subblocks, sender->cfg.session_epoch);
  if (req_word7 != sender->mode_word7) {
    const uint32_t saved_g = sender->active_grid;
    const uint32_t saved_p = sender->active_preset;
    sender->active_grid = frame_grid;
    sender->active_preset = frame_preset;
    const bool ok = airgap::internal::refresh_sender_anchors(sender);
    sender->active_grid = saved_g;
    sender->active_preset = saved_p;
    if (!ok) return AIRGAP_ERR_INTERNAL;
  }

  const auto &sp = airgap::internal::grid_spec(frame_grid);
  const auto &cmap = airgap::internal::strip_cell_map(frame_grid);
  airgap_preset_info_t pinfo{};
  if (airgap_preset_info(frame_preset, &pinfo) != AIRGAP_OK) return AIRGAP_ERR_INTERNAL;
  const uint32_t n_sub = sender->adaptive_subblocks
      ? airgap::internal::subblocks_for_preset_adaptive(frame_preset)
      : 1u;

  auto *fb = static_cast<uint8_t *>(pixels_out);
  const ptrdiff_t stride = static_cast<ptrdiff_t>(stride_bytes);
  const uint32_t sub = airgap::internal::active_subspace_for_frame(frame_preset, frame_seq & 0xFFFFu);
  const double depth_scale = sender->cfg.modulation_depth / 0.40;
  airgap::internal::WalshFrameLut wlut;
  airgap::internal::init_walsh_frame_lut(frame_preset, sub, depth_scale, &wlut);

  // 0. Fill left/right x_margin strips and side/corner bezels with mid-gray before blitting anchors
  if (sp.x_margin > 0u) {
    airgap::internal::fill_rect_solid_q12(fb, stride, pixfmt, 0u, 0u, sp.x_margin, AIRGAP_DEFAULT_HEIGHT,
                                          airgap::internal::kMidLinearQ12);
    airgap::internal::fill_rect_solid_q12(fb, stride, pixfmt, AIRGAP_DEFAULT_WIDTH - sp.x_margin, 0u,
                                          sp.x_margin, AIRGAP_DEFAULT_HEIGHT, airgap::internal::kMidLinearQ12);
  }
  if (sp.bezel_cols > 0u) {
    const uint32_t bw = sp.bezel_cols * sp.cell_px;
    airgap::internal::fill_rect_solid_q12(fb, stride, pixfmt, sp.x_margin, 0u, bw, AIRGAP_DEFAULT_HEIGHT,
                                          airgap::internal::kMidLinearQ12);
    airgap::internal::fill_rect_solid_q12(fb, stride, pixfmt,
                                          AIRGAP_DEFAULT_WIDTH - sp.x_margin - bw, 0u, bw, AIRGAP_DEFAULT_HEIGHT,
                                          airgap::internal::kMidLinearQ12);
  } else {
    const uint32_t cb_px = sp.corner_box_cells * sp.cell_px;
    airgap::internal::fill_rect_solid_q12(fb, stride, pixfmt, sp.x_margin, 0u, cb_px, cb_px,
                                          airgap::internal::kMidLinearQ12);
    airgap::internal::fill_rect_solid_q12(fb, stride, pixfmt, AIRGAP_DEFAULT_WIDTH - sp.x_margin - cb_px, 0u,
                                          cb_px, cb_px, airgap::internal::kMidLinearQ12);
    airgap::internal::fill_rect_solid_q12(fb, stride, pixfmt, AIRGAP_DEFAULT_WIDTH - sp.x_margin - cb_px,
                                          AIRGAP_DEFAULT_HEIGHT - cb_px, cb_px, cb_px,
                                          airgap::internal::kMidLinearQ12);
    airgap::internal::fill_rect_solid_q12(fb, stride, pixfmt, sp.x_margin,
                                          AIRGAP_DEFAULT_HEIGHT - cb_px, cb_px, cb_px,
                                          airgap::internal::kMidLinearQ12);
  }

  // 1. Render side-bezel edge X-saddles when bezel_cols > 0
  if (sp.bezel_cols > 0u) {
    for (uint32_t r = 0u; r < sp.strip_count; ++r) {
      const bool outer = (r == 0u || r + 1u == sp.strip_count);
      if (outer && !sp.edge_saddles_in_outer_strips) continue;
      const uint32_t base_row = r * sp.strip_rows + sp.saddle_local_row;
      for (uint32_t side = 0u; side < 2u; ++side) {
        const uint32_t sc0 = sp.edge_saddle_global_cols[side];
        for (uint32_t dy = 0u; dy < 2u; ++dy) {
          for (uint32_t dx = 0u; dx < 2u; ++dx) {
            const int32_t q12 = (dy == dx) ? 3482 : 287;
            airgap::internal::render_cell_solid_q12(fb, stride, pixfmt, sp, sc0 + dx, base_row + dy, q12);
          }
        }
      }
    }
  }

  // 2. Blit 4 corner CARACAL_FAR anchors (TL=0, TR=1, BR=2, BL=3)
  const uint32_t apx = sp.anchor_px;
  for (uint32_t a = 0u; a < 4u; ++a) {
    for (uint32_t y = 0u; y < apx; ++y) {
      uint8_t *row_ptr = fb + static_cast<ptrdiff_t>(sp.anchor_ay0[a] + y) * stride;
      const uint8_t *src = sender->corner_anchors[a] + y * apx;
      for (uint32_t x = 0u; x < apx; ++x) {
        const uint8_t v = src[x];
        airgap::internal::write_pixel_any(row_ptr, sp.anchor_ax0[a] + x, pixfmt, v, v, v);
      }
    }
  }

  // 3. Render all sp.strip_count self-contained horizontal strips
  int16_t dr[64], dg[64], db[64];
  uint8_t hdr_bits72[9];
  const uint32_t mode_word5 = req_word7 & 0x1Fu;

  for (uint32_t r = 0u; r < sp.strip_count; ++r) {
    const uint32_t strip_pkt_id = base_packet_id + r * n_sub;
    if (!airgap::internal::encode_strip_payload_cells(sender, frame_preset, strip_pkt_id)) {
      return AIRGAP_ERR_INTERNAL;
    }
    if (!airgap::internal::encode_strip_header_72bits(
            sender->bobcat_ctx, sender->bobcat_ws, sender->bobcat_ws_bytes,
            frame_seq & 0xFFFFu, r, mode_word5, hdr_bits72)) {
      return AIRGAP_ERR_INTERNAL;
    }

    const uint32_t base_row = r * sp.strip_rows;
    for (uint32_t lr = 0u; lr < sp.strip_rows; ++lr) {
      for (uint32_t lc = 0u; lc < sp.active_cols; ++lc) {
        const uint32_t idx = lr * sp.active_cols + lc;
        const auto &slot = cmap.slots[idx];
        if (slot.role == airgap::internal::CellRole::kCornerBox) continue;

        const uint32_t gc = sp.active_col_start + lc;
        const uint32_t gr = base_row + lr;

        switch (slot.role) {
          case airgap::internal::CellRole::kGrayPatch: {
            const int32_t q12 = airgap::internal::kGrayPatchLinearQ12[slot.sub_idx & 3u];
            airgap::internal::render_cell_solid_q12(fb, stride, pixfmt, sp, gc, gr, q12);
            break;
          }
          case airgap::internal::CellRole::kSaddle: {
            const bool bright = (slot.sub_idx == 0u || slot.sub_idx == 3u);
            airgap::internal::render_cell_solid_q12(fb, stride, pixfmt, sp, gc, gr, bright ? 3482 : 287);
            break;
          }
          case airgap::internal::CellRole::kHeader: {
            const uint32_t h_ord = static_cast<uint32_t>(slot.role_ord);
            const uint32_t copy_id = h_ord / 18u;
            const uint32_t grp_base = (h_ord % 18u) * 4u;
            uint32_t sym4 = 0u;
            for (uint32_t m = 0u; m < 4u; ++m) {
              const uint32_t bi = grp_base + ((m + copy_id) & 3u);
              sym4 = (sym4 << 1u) | airgap::internal::bit_get_msb(hdr_bits72, bi);
            }
            airgap::internal::eval_walsh_frame_lut(
                wlut, AIRGAP_PRESET_SAFE, sym4, dr, dg, db);
            airgap::internal::render_cell_rgb_delta_q12(fb, stride, pixfmt, sp, gc, gr, dr, dg, db);
            break;
          }
          case airgap::internal::CellRole::kPilot: {
            const uint64_t pbits = airgap::internal::pilot_bits_for_cell(
                frame_seq & 0xFFFFu, r, slot.role_ord);
            const uint32_t sym = static_cast<uint32_t>(pbits) &
                                 ((1u << pinfo.bits_per_cell) - 1u);
            airgap::internal::eval_walsh_frame_lut(
                wlut, frame_preset, sym, dr, dg, db);
            airgap::internal::render_cell_rgb_delta_q12(fb, stride, pixfmt, sp, gc, gr, dr, dg, db);
            break;
          }
          case airgap::internal::CellRole::kData: {
            const uint32_t d_ord = slot.role_ord;
            uint32_t sym = 0u;
            if (pinfo.bits_per_cell == 4u) {
              const uint8_t byte_v = sender->strip_interleaved_buf[d_ord >> 1u];
              sym = ((d_ord & 1u) == 0u) ? ((byte_v >> 4u) & 0xFu) : (byte_v & 0xFu);
            } else if (pinfo.bits_per_cell == 8u) {
              sym = sender->strip_interleaved_buf[d_ord];
            } else {
              sym = (static_cast<uint32_t>(sender->strip_interleaved_buf[d_ord * 2u]) << 8u) |
                    static_cast<uint32_t>(sender->strip_interleaved_buf[d_ord * 2u + 1u]);
            }
            airgap::internal::eval_walsh_frame_lut(
                wlut, frame_preset, sym, dr, dg, db);
            airgap::internal::render_cell_rgb_delta_q12(fb, stride, pixfmt, sp, gc, gr, dr, dg, db);
            break;
          }
          default:
            break;
        }
      }
    }
  }
  sender->frames_rendered++;
  sender->emitted_payload_bytes +=
      static_cast<uint64_t>(sp.strip_count) * static_cast<uint64_t>(n_sub) *
      static_cast<uint64_t>(sender->fountain_block_bytes);
  return AIRGAP_OK;
}

airgap_status_t airgap_sender_ingest_beacon(
    airgap_sender_t *sender,
    uint32_t pixfmt,
    const void *pixels,
    uint32_t width,
    uint32_t height,
    size_t stride_bytes,
    airgap_sender_feedback_result_t *out_result) {
  if (sender == nullptr || pixels == nullptr ||
      sender->magic != airgap::internal::kSenderMagic ||
      !sender->beacon_rx_enabled) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (width < 160u || height < 96u ||
      width > sender->cfg.max_camera_width ||
      height > sender->cfg.max_camera_height ||
      !airgap::internal::validate_image_extent(pixfmt, width, height, stride_bytes)) {
    return AIRGAP_ERR_INVALID_ARG;
  }

  airgap_sender_feedback_result_t res{};
  res.active_grid = sender->active_grid;
  res.active_preset = sender->active_preset;
  res.transfer_complete = sender->transfer_complete ? 1u : 0u;
  if (sender->transfer_complete) {
    if (out_result != nullptr) *out_result = res;
    return AIRGAP_COMPLETE;
  }

  airgap::internal::convert_pixels_to_luma(
      pixels, pixfmt, width, height, stride_bytes, sender->cam_luma_buf);

  caracal_config_t ccfg{};
  caracal_config_init(&ccfg);
  ccfg.profile = CARACAL_FAR;
  ccfg.backend = airgap::internal::map_backend_to_caracal(sender->active_backend);
  ccfg.detect_flags = CARACAL_FLAG_MULTIPLE | CARACAL_FLAG_REFINE;
  ccfg.camera.model = CARACAL_PINHOLE;
  ccfg.camera.fx = 0.5 * std::hypot(static_cast<double>(width), static_cast<double>(height));
  ccfg.camera.fy = ccfg.camera.fx;
  ccfg.camera.cx = (static_cast<double>(width) - 1.0) * 0.5;
  ccfg.camera.cy = (static_cast<double>(height) - 1.0) * 0.5;

  for (int i = 0; i < 16; ++i) {
    caracal_detection_init(&sender->det_scratch16[i]);
  }
  int det_count = 0;
  const caracal_workspace_t cws{sender->caracal_ws, sender->caracal_ws_bytes};
  if (caracal_detect(
          &ccfg, cws, sender->cam_luma_buf,
          static_cast<int>(width), static_cast<int>(height), static_cast<int>(width),
          sender->det_scratch16, 16, &det_count) != CARACAL_OK) {
    if (out_result != nullptr) *out_result = res;
    return AIRGAP_NEED_MORE;
  }

  auto tag_geom = [](const caracal_detection_t &d, double *cx, double *cy,
                     double *side, double *ux, double *uy) noexcept -> bool {
    *cx = 0.25 * (d.corners[0] + d.corners[2] + d.corners[4] + d.corners[6]);
    *cy = 0.25 * (d.corners[1] + d.corners[3] + d.corners[5] + d.corners[7]);
    const double top_dx = d.corners[2] - d.corners[0];
    const double top_dy = d.corners[3] - d.corners[1];
    const double bot_dx = d.corners[4] - d.corners[6];
    const double bot_dy = d.corners[5] - d.corners[7];
    const double s_top = std::hypot(top_dx, top_dy);
    const double s_bot = std::hypot(bot_dx, bot_dy);
    const double s_lft = std::hypot(d.corners[6] - d.corners[0], d.corners[7] - d.corners[1]);
    const double s_rgt = std::hypot(d.corners[4] - d.corners[2], d.corners[5] - d.corners[3]);
    *side = 0.25 * (s_top + s_bot + s_lft + s_rgt);
    if (!(s_top > 4.0 && *side > 6.0)) return false;
    *ux = top_dx / s_top;
    *uy = top_dy / s_top;
    return true;
  };

  uint16_t fb16 = 0u;
  double best_score = -1.0;
  for (int i = 0; i < det_count; ++i) {
    const auto &dlo = sender->det_scratch16[i];
    if (dlo.mirrored || dlo.inverted) continue;
    if (dlo.id < airgap::internal::kBeaconLoBaseId ||
        dlo.id >= airgap::internal::kBeaconLoBaseId + 1024) {
      continue;
    }
    double lx = 0.0, ly = 0.0, lside = 0.0, lux = 0.0, luy = 0.0;
    if (!tag_geom(dlo, &lx, &ly, &lside, &lux, &luy)) continue;
    for (int j = 0; j < det_count; ++j) {
      const auto &dhi = sender->det_scratch16[j];
      if (dhi.mirrored || dhi.inverted) continue;
      if (dhi.id < airgap::internal::kBeaconHiBaseId ||
          dhi.id >= airgap::internal::kBeaconHiBaseId + 1024) {
        continue;
      }
      double hx = 0.0, hy = 0.0, hside = 0.0, hux = 0.0, huy = 0.0;
      if (!tag_geom(dhi, &hx, &hy, &hside, &hux, &huy)) continue;
      const double ratio = hside / lside;
      if (!(ratio >= 0.45 && ratio <= 2.22)) continue;
      const double avg_side = 0.5 * (lside + hside);
      const double vx = hx - lx, vy = hy - ly;
      const double dist = std::hypot(vx, vy);
      if (!(dist >= 0.75 * avg_side && dist <= 4.50 * avg_side)) continue;
      const double orient_dot = lux * hux + luy * huy;
      const double lr_dot = (vx * lux + vy * luy) / dist;
      if (!(orient_dot >= 0.70 && lr_dot >= 0.60)) continue;

      const uint32_t lo10 = static_cast<uint32_t>(dlo.id - airgap::internal::kBeaconLoBaseId);
      const uint32_t hi10 = static_cast<uint32_t>(dhi.id - airgap::internal::kBeaconHiBaseId);
      const uint32_t pkt20 = (hi10 << 10u) | lo10;
      const uint16_t cand_fb16 = static_cast<uint16_t>(pkt20 & 0xFFFFu);
      const uint32_t rx_crc4 = (pkt20 >> 16u) & 0xFu;
      if (airgap::internal::crc4_itu16(cand_fb16) != rx_crc4) continue;

      const double score = static_cast<double>(dlo.confidence) + static_cast<double>(dhi.confidence);
      if (score > best_score) {
        best_score = score;
        fb16 = cand_fb16;
      }
    }
  }

  if (best_score < 0.0) {
    if (out_result != nullptr) *out_result = res;
    return AIRGAP_NEED_MORE;
  }

  uint32_t rec_grid = sender->active_grid;
  uint32_t rec_preset = sender->active_preset;
  bool peer_locked = false;
  bool peer_done = false;
  uint32_t peer_tag10 = 0u;
  airgap::internal::unpack_beacon_feedback16(
      fb16, &rec_grid, &rec_preset, &peer_locked, &peer_done, &peer_tag10);

  res.beacon_detected = 1u;
  res.peer_rx_locked = peer_locked ? 1u : 0u;
  res.peer_sha256_tag = peer_tag10;

  const uint32_t my_tag10 = airgap::internal::sha256_tag10(sender->manifest.sha256);
  const bool can_finish_now =
      (sender->frames_rendered >= 1u) &&
      (sender->emitted_payload_bytes >= sender->manifest.file_bytes);
  if (peer_done && peer_tag10 == my_tag10 && can_finish_now) {
    sender->transfer_complete = true;
    res.transfer_complete = 1u;
    if (out_result != nullptr) *out_result = res;
    return AIRGAP_COMPLETE;
  }

  // In Continuous DPW-Tree mode, all 6 spatial octaves already transmit simultaneously on 1 fountain;
  // keep active_preset == AIRGAP_PRESET_CONTINUOUS and optionally toggle Far/Fast gamma_c tube.
  if (sender->active_preset == AIRGAP_PRESET_CONTINUOUS) {
    if (sender->adaptive_subblocks) {
      const bool want_far = (rec_grid == AIRGAP_GRID_COARSE_69X40);
      const bool cur_far = (sender->cfg.flags & AIRGAP_FLAG_CONTINUOUS_FAR) != 0u;
      if (want_far != cur_far) {
        if (want_far) sender->cfg.flags |= AIRGAP_FLAG_CONTINUOUS_FAR;
        else sender->cfg.flags &= ~static_cast<uint32_t>(AIRGAP_FLAG_CONTINUOUS_FAR);
        if (!airgap::internal::refresh_sender_anchors(sender)) {
          return AIRGAP_ERR_INTERNAL;
        }
        res.grid_or_preset_changed = 1u;
      }
    }
    res.active_grid = sender->active_grid;
    res.active_preset = sender->active_preset;
    if (out_result != nullptr) *out_result = res;
    return AIRGAP_OK;
  }

  // Only allow preset changes when adaptive_subblocks == true (so 1 Wirehair fountain stays continuous)
  const uint32_t target_grid = rec_grid;
  const uint32_t target_preset = sender->adaptive_subblocks ? rec_preset : sender->active_preset;

  uint32_t next_grid = sender->active_grid;
  if (target_grid < sender->active_grid) {
    // Immediate 1-beacon step DOWN on lower camera resolution or stall
    next_grid = target_grid;
    sender->pending_up_grid = 0u;
  } else if (target_grid > sender->active_grid) {
    // 2-beacon confirmation hysteresis before stepping UP in spatial grid density
    if (sender->pending_up_grid > sender->active_grid) {
      next_grid = std::min(sender->pending_up_grid, target_grid);
      sender->pending_up_grid = 0u;
    } else {
      sender->pending_up_grid = target_grid;
    }
  } else {
    sender->pending_up_grid = 0u;
  }

  uint32_t next_preset = sender->active_preset;
  if (target_preset < sender->active_preset) {
    // Immediate 1-beacon step DOWN on lower SNR
    next_preset = target_preset;
    sender->pending_up_preset = 0u;
  } else if (target_preset > sender->active_preset) {
    // 2-beacon confirmation hysteresis before stepping UP in inner FEC rate
    if (sender->pending_up_preset > sender->active_preset) {
      next_preset = std::min(sender->pending_up_preset, target_preset);
      sender->pending_up_preset = 0u;
    } else {
      sender->pending_up_preset = target_preset;
    }
  } else {
    sender->pending_up_preset = 0u;
  }
  sender->pending_up_count = (sender->pending_up_grid > 0u || sender->pending_up_preset > 0u) ? 1u : 0u;

  if (next_grid != sender->active_grid || next_preset != sender->active_preset) {
    sender->active_grid = next_grid;
    sender->active_preset = next_preset;
    sender->has_stepped_mode = true;
    if (!airgap::internal::refresh_sender_anchors(sender)) {
      return AIRGAP_ERR_INTERNAL;
    }
    res.grid_or_preset_changed = 1u;
  }

  res.active_grid = sender->active_grid;
  res.active_preset = sender->active_preset;
  if (out_result != nullptr) *out_result = res;
  return AIRGAP_OK;
}

} // extern "C"
