/*
 * purrfec-airgap (AIRGAP_1.0) — Zero-Allocation Multi-Grid MRC + DFGC + VTC Receiver & Beacon Recommender
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_state.hpp"
#if !defined(__wasm__)
#include <chrono>
#endif
#include <algorithm>

namespace airgap::internal {
namespace {

static void ensure_active_to_mod_map(StripScratch &sc, uint32_t concrete_grid) noexcept {
  if (sc.cached_map_grid == concrete_grid) return;
  const GridSpec &sp = grid_spec(concrete_grid);
  const StripCellMap &cmap = strip_cell_map(concrete_grid);
  std::memset(sc.active_to_mod, 0xFF, sizeof(sc.active_to_mod));
  for (uint32_t h = 0u; h < kHeaderCellsPerStrip; ++h) {
    sc.active_to_mod[cmap.header_cells[h]] = static_cast<uint16_t>(h);
  }
  for (uint32_t p = 0u; p < sp.pilot_cells_per_strip; ++p) {
    sc.active_to_mod[cmap.pilot_cells[p]] = static_cast<uint16_t>(kHeaderCellsPerStrip + p);
  }
  const uint32_t d_base = kHeaderCellsPerStrip + sp.pilot_cells_per_strip;
  for (uint32_t d = 0u; d < kDataCellsPerStrip; ++d) {
    sc.active_to_mod[cmap.data_cells[d]] = static_cast<uint16_t>(d_base + d);
  }
  sc.cached_map_grid = concrete_grid;
}

static bool query_max_receiver_bobcat_ws(size_t *out_ws) noexcept {
  size_t max_ws = 0u;
  {
    bobcat_golay_short_params_t gp{};
    gp.profile = BOBCAT_SHORT_M17;
    gp.algorithm = BOBCAT_SHORT_ML;
    size_t w = 0u;
    if (bobcat_golay_short_workspace_bytes(&gp, &w) != BOBCAT_OK) return false;
    if (w > max_ws) max_ws = w;
  }
  {
    bobcat_ldpc_hf_params_t lp{};
    lp.graph = BOBCAT_LDPC_C2_1024_2048;
    lp.iterations = 32u;
    lp.order = 0u;
    size_t w = 0u;
    if (bobcat_ldpc_hf_workspace_bytes(&lp, &w) != BOBCAT_OK) return false;
    if (w > max_ws) max_ws = w;
  }
  {
    bobcat_tpc_params_t tp{BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u};
    size_t w = 0u;
    if (bobcat_tpc_workspace_bytes(&tp, &w) != BOBCAT_OK) return false;
    if (w > max_ws) max_ws = w;
  }
  {
    bobcat_rs1b_params_t rp{};
    rp.n = 255u;
    rp.k = 223u;
    rp.polynomial = 0x11Du;
    rp.fcr = 1u;
    rp.prim = 1u;
    rp.basis = BOBCAT_BASIS_POLY;
    rp.soft_mode = BOBCAT_RS_GMD_CHASE;
    size_t w = 0u;
    if (bobcat_rs1b_workspace_bytes(&rp, 16u, &w) != BOBCAT_OK) return false;
    if (w > max_ws) max_ws = w;
  }
  *out_ws = align_up_64(max_ws);
  return true;
}

static bool query_max_receiver_wh_arena(
    uint64_t max_transfer_bytes, bool continuous_only, size_t *out_wh_bytes) noexcept {
  static constexpr uint32_t kWhRegimePeaks[] = {
      2u, 3u, 8u, 16u, 32u, 48u, 57u, 63u, 68u, 96u, 128u, 192u, 256u,
      512u, 1024u, 2048u, 3840u, 4096u, 4352u, 6144u, 8192u, 16384u,
      32768u, 58368u, 65536u, 131072u, 262144u,
  };
  size_t max_arena = 0u;
  WirehairV3DecoderOptions dopt{};
  dopt.isa_override = WirehairV3Isa_Auto;
  dopt.max_extra_repairs = 64u;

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

  // Continuous v3.0.0 power-of-two block sizes (8 B up to 64 KiB, stepping to 1024 B up to 32 MiB)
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

  if (!continuous_only) {
    const uint32_t disc_bsz[3] = {kSafePayloadBytes, kBalancedPayloadBytes, kTurboPayloadBytes};
    const uint64_t full_hi = static_cast<uint64_t>(AIRGAP_MAX_TRANSFER_BYTES) + AIRGAP_MANIFEST_WIRE_BYTES;
    for (uint32_t bsz : disc_bsz) {
      if (!eval_band(bsz, full_hi)) return false;
    }
  }

  *out_wh_bytes = align_up_64(max_arena);
  return true;
}

struct ReceiverLayout {
  size_t off_hdr;
  size_t off_luma;
  size_t luma_bytes;
  size_t off_caracal;
  size_t caracal_bytes;
  size_t off_dets;
  size_t dets_bytes;
  size_t off_bobcat;
  size_t bobcat_bytes;
  size_t off_wh;
  size_t wh_bytes;
  size_t off_payload;
  size_t payload_bytes;
  size_t off_scratch;
  size_t scratch_bytes;
  size_t off_ring;
  size_t ring_bytes;
  size_t total_bytes;
};

static bool compute_receiver_layout(const airgap_config_t *cfg, ReceiverLayout *L) noexcept {
  std::memset(L, 0, sizeof(*L));
  L->off_hdr = 0u;
  size_t cur = align_up_64(sizeof(airgap_receiver_t));

  const bool cont_only = (cfg->preset == AIRGAP_PRESET_CONTINUOUS);
  const bool large_cont = (static_cast<uint64_t>(AIRGAP_MANIFEST_WIRE_BYTES) + cfg->max_transfer_bytes) > 262208ULL;
  const size_t lin_plane_bytes =
      static_cast<size_t>(cfg->max_camera_width) *
      static_cast<size_t>(cfg->max_camera_height) * sizeof(uint16_t);

  if (cont_only) {
    // Validate camera bounds identically to caracal_workspace_size
    if (cfg->max_camera_width < 160u || cfg->max_camera_height < 120u ||
        cfg->max_camera_width > 8192u || cfg->max_camera_height > 8192u) {
      return false;
    }
    L->off_luma = cur;
    L->luma_bytes = 0u;

    L->off_caracal = cur;
    L->caracal_bytes = align_up_64(lin_plane_bytes);
    cur += L->caracal_bytes;

    L->off_dets = cur;
    L->dets_bytes = 0u;

    L->off_bobcat = cur;
    L->bobcat_bytes = 64u;
    cur += L->bobcat_bytes;

    if (!query_max_receiver_wh_arena(cfg->max_transfer_bytes, /*continuous_only=*/true, &L->wh_bytes)) {
      return false;
    }
    L->off_wh = cur;
    cur += L->wh_bytes;

    L->off_payload = cur;
    L->payload_bytes = align_up_64(static_cast<size_t>(cfg->max_transfer_bytes));
    cur += L->payload_bytes;

    L->off_scratch = cur;
    L->scratch_bytes = align_up_64(continuous_rx_transient_bytes(
        cfg->max_camera_width, cfg->max_camera_height));
    cur += L->scratch_bytes;

    L->off_ring = cur;
    L->ring_bytes = align_up_64(continuous_rx_persistent_bytes(large_cont));
    cur += L->ring_bytes;

    L->total_bytes = cur;
    return true;
  }

  L->off_luma = cur;
  L->luma_bytes = align_up_64(static_cast<size_t>(cfg->max_camera_width) *
                              static_cast<size_t>(cfg->max_camera_height));
  cur += L->luma_bytes;

  const size_t cws = caracal_workspace_size(
      static_cast<int>(cfg->max_camera_width), static_cast<int>(cfg->max_camera_height));
  if (cws == 0u) return false;
  L->off_caracal = cur;
  L->caracal_bytes = align_up_64(std::max(cws, lin_plane_bytes));
  cur += L->caracal_bytes;

  L->off_dets = cur;
  L->dets_bytes = align_up_64(16u * sizeof(caracal_detection_t));
  cur += L->dets_bytes;

  if (!query_max_receiver_bobcat_ws(&L->bobcat_bytes)) return false;
  L->off_bobcat = cur;
  cur += L->bobcat_bytes;

  if (!query_max_receiver_wh_arena(cfg->max_transfer_bytes, /*continuous_only=*/false, &L->wh_bytes)) {
    return false;
  }
  L->off_wh = cur;
  cur += L->wh_bytes;

  L->off_payload = cur;
  L->payload_bytes = align_up_64(static_cast<size_t>(cfg->max_transfer_bytes));
  cur += L->payload_bytes;

  L->off_scratch = cur;
  const size_t disc_scratch = align_up_64(sizeof(StripScratch));
  const size_t cont_scratch = align_up_64(continuous_rx_transient_bytes(
      cfg->max_camera_width, cfg->max_camera_height));
  L->scratch_bytes = (cont_scratch > disc_scratch) ? cont_scratch : disc_scratch;
  cur += L->scratch_bytes;

  L->off_ring = cur;
  const size_t disc_ring = align_up_64(
      static_cast<size_t>(AIRGAP_MRC_RING_SLOTS) * AIRGAP_MAX_STRIPS * sizeof(MrcRingSlot));
  const size_t cont_ring = align_up_64(continuous_rx_persistent_bytes(large_cont));
  L->ring_bytes = (cont_ring > disc_ring) ? cont_ring : disc_ring;
  cur += L->ring_bytes;

  L->total_bytes = cur;
  return true;
}

[[maybe_unused]] static inline bool sample_rgb_bilinear(
    const void *pixels, uint32_t pixfmt, uint32_t w, uint32_t h, size_t stride,
    double u, double v, uint8_t *out_r, uint8_t *out_g, uint8_t *out_b) noexcept {
  if (!(u >= -0.75 && v >= -0.75 &&
        u <= static_cast<double>(w) - 0.25 && v <= static_cast<double>(h) - 0.25)) {
    *out_r = *out_g = *out_b = 128u;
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
  *out_r = static_cast<uint8_t>((w00 * r00 + w10 * r10 + w01 * r01 + w11 * r11 + 32768) >> 16);
  *out_g = static_cast<uint8_t>((w00 * g00 + w10 * g10 + w01 * g01 + w11 * g11 + 32768) >> 16);
  *out_b = static_cast<uint8_t>((w00 * b00 + w10 * b10 + w01 * b01 + w11 * b11 + 32768) >> 16);
  return glare;
}

static void build_pchip_gray_lut(const double dn_anchors[4], int16_t out_lut[256]) noexcept {
  const double y_anc[4] = {-1597.0, -532.0, +533.0, +1598.0};

  if (!(dn_anchors[0] >= 1.0 &&
        dn_anchors[1] > dn_anchors[0] + 4.0 &&
        dn_anchors[2] > dn_anchors[1] + 4.0 &&
        dn_anchors[3] > dn_anchors[2] + 4.0 &&
        dn_anchors[3] < 254.0)) {
    const int16_t *nom = nominal_srgb_to_centered_q12_lut();
    for (int i = 0; i < 256; ++i) {
      out_lut[i] = static_cast<int16_t>(std::clamp<int32_t>(nom[i], -2048, 2048));
    }
    return;
  }

  double xk[6] = {0.0, dn_anchors[0], dn_anchors[1], dn_anchors[2], dn_anchors[3], 255.0};
  const double s_lo = (y_anc[1] - y_anc[0]) / (dn_anchors[1] - dn_anchors[0]);
  const double s_hi = (y_anc[3] - y_anc[2]) / (dn_anchors[3] - dn_anchors[2]);
  double yk[6] = {
      std::max(-2048.0, y_anc[0] - s_lo * dn_anchors[0]),
      y_anc[0], y_anc[1], y_anc[2], y_anc[3],
      std::min(+2048.0, y_anc[3] + s_hi * (255.0 - dn_anchors[3])),
  };

  double hk[5], dk[5];
  for (int k = 0; k < 5; ++k) {
    hk[k] = xk[k + 1] - xk[k];
    dk[k] = (yk[k + 1] - yk[k]) / hk[k];
  }
  double mk[6];
  mk[0] = dk[0];
  mk[5] = dk[4];
  for (int k = 1; k < 5; ++k) {
    if (dk[k - 1] * dk[k] <= 0.0) {
      mk[k] = 0.0;
    } else {
      const double w1 = 2.0 * hk[k] + hk[k - 1];
      const double w2 = hk[k] + 2.0 * hk[k - 1];
      mk[k] = (w1 + w2) / (w1 / dk[k - 1] + w2 / dk[k]);
    }
  }

  int seg = 0;
  for (int dn = 0; dn < 256; ++dn) {
    const double x = static_cast<double>(dn);
    while (seg < 4 && x > xk[seg + 1]) ++seg;
    const double h = hk[seg];
    const double t = (h > 1e-6) ? std::clamp((x - xk[seg]) / h, 0.0, 1.0) : 0.0;
    const double t2 = t * t, t3 = t2 * t;
    const double h00 = 2.0 * t3 - 3.0 * t2 + 1.0;
    const double h10 = t3 - 2.0 * t2 + t;
    const double h01 = -2.0 * t3 + 3.0 * t2;
    const double h11 = t3 - t2;
    const double val = h00 * yk[seg] + h10 * h * mk[seg] +
                       h01 * yk[seg + 1] + h11 * h * mk[seg + 1];
    int32_t q = static_cast<int32_t>(std::lround(val));
    if (q < -2048) q = -2048;
    if (q > 2048) q = 2048;
    out_lut[dn] = static_cast<int16_t>(q);
  }
}

static void measure_strip_gray_luts(
    const ScreenRegistration &reg,
    const GridSpec &sp,
    const void *pixels, uint32_t pixfmt, uint32_t cam_w, uint32_t cam_h, size_t stride,
    uint32_t strip_id,
    double prev_anchors[3][4],
    bool *inout_has_prev,
    int16_t lut_r[256], int16_t lut_g[256], int16_t lut_b[256]) noexcept {
  double dn_c[3][4] = {};
  bool patch_ok[4] = {};
  const uint32_t base_row = strip_id * sp.strip_rows;
  const double cell_scale = static_cast<double>(sp.cell_px) / 8.0;
  const double step_xy = 1.5 * cell_scale;

  for (uint32_t g = 0u; g < kGrayPatchesPerStrip; ++g) {
    const uint32_t gc = sp.active_col_start + sp.gray_patch_local_cols[g];
    const uint32_t gr = base_row + sp.saddle_local_row;
    const double cx = static_cast<double>(sp.x_margin + (gc + 1u) * sp.cell_px) - 0.5;
    const double cy = static_cast<double>(sp.y_margin + (gr + 1u) * sp.cell_px) - 0.5;
    double sr = 0.0, sg = 0.0, sb = 0.0;
    uint32_t cnt = 0u;
    bool hit_glare = false;
    for (int iy = -2; iy <= 2; ++iy) {
      for (int ix = -2; ix <= 2; ++ix) {
        double u = 0.0, v = 0.0;
        map_display_to_camera(reg, cx + ix * step_xy, cy + iy * step_xy, &u, &v);
        uint8_t pr = 0u, pg = 0u, pb = 0u;
        if (sample_rgb_bilinear(pixels, pixfmt, cam_w, cam_h, stride, u, v, &pr, &pg, &pb)) {
          hit_glare = true;
        } else {
          sr += pr; sg += pg; sb += pb;
          ++cnt;
        }
      }
    }
    if (!hit_glare && cnt >= 16u) {
      const double inv = 1.0 / static_cast<double>(cnt);
      dn_c[0][g] = sr * inv;
      dn_c[1][g] = sg * inv;
      dn_c[2][g] = sb * inv;
      patch_ok[g] = true;
    } else if (*inout_has_prev) {
      dn_c[0][g] = prev_anchors[0][g];
      dn_c[1][g] = prev_anchors[1][g];
      dn_c[2][g] = prev_anchors[2][g];
      patch_ok[g] = true;
    }
  }

  if (patch_ok[0] && patch_ok[1] && patch_ok[2] && patch_ok[3]) {
    for (int ch = 0; ch < 3; ++ch) {
      for (int g = 0; g < 4; ++g) prev_anchors[ch][g] = dn_c[ch][g];
    }
    *inout_has_prev = true;
  }

  build_pchip_gray_lut(dn_c[0], lut_r);
  build_pchip_gray_lut(dn_c[1], lut_g);
  build_pchip_gray_lut(dn_c[2], lut_b);
}

struct StripHypothesis {
  uint32_t frame_seq;
  uint32_t mode_word5;
  uint32_t subspace;
};

static bool try_decode_strip_header_subspace(
    const bobcat_context_t &bctx,
    uint8_t *bws, size_t bws_bytes,
    const StripScratch &sc,
    uint32_t strip_id,
    uint32_t expected_preset,
    uint32_t expected_grid,
    uint32_t sub,
    StripHypothesis *out_hyp) noexcept {
  double mode_e2[4] = {};
  uint32_t valid_cells = 0u;
  for (uint32_t h = 0u; h < kHeaderCellsPerStrip; ++h) {
    if (sc.cell_glare[h] != 0u) continue;
    const int16_t *w64 = sc.disc.walsh_y + static_cast<size_t>(h) * 64u;
    for (uint32_t m = 0u; m < 4u; ++m) {
      const double v = static_cast<double>(w64[kCoreWalshIdx[sub][m]]);
      mode_e2[m] += v * v;
    }
    ++valid_cells;
  }
  if (valid_cells < 24u) return false;

  double mode_rms[4] = {};
  double max_rms = 0.0;
  for (uint32_t m = 0u; m < 4u; ++m) {
    mode_rms[m] = std::sqrt(mode_e2[m] / static_cast<double>(valid_cells));
    if (mode_rms[m] > max_rms) max_rms = mode_rms[m];
  }
  if (!(max_rms > 24.0)) return false;

  double sum_obs[72] = {};
  double obs_m0[72] = {};
  double obs_m12[72] = {};
  uint32_t cnt_obs[72] = {};
  for (uint32_t h = 0u; h < kHeaderCellsPerStrip; ++h) {
    if (sc.cell_glare[h] != 0u) continue;
    const int16_t *w64 = sc.disc.walsh_y + static_cast<size_t>(h) * 64u;
    const uint32_t copy_id = h / 18u;
    const uint32_t grp_base = (h % 18u) * 4u;
    for (uint32_t m = 0u; m < 4u; ++m) {
      const uint32_t bi = grp_base + ((m + copy_id) & 3u);
      const double v = static_cast<double>(w64[kCoreWalshIdx[sub][m]]);
      const double wt = mode_rms[m] / max_rms;
      sum_obs[bi] += wt * v;
      if (m == 0u) obs_m0[bi] = v;
      else if (m == 1u || m == 2u) obs_m12[bi] += 0.5 * v;
      cnt_obs[bi] += 1u;
    }
  }

  double comb_e2 = 0.0;
  for (uint32_t b = 0u; b < 72u; ++b) comb_e2 += sum_obs[b] * sum_obs[b];
  const double comb_rms = std::sqrt(comb_e2 / 72.0);
  if (!(comb_rms > 24.0)) return false;

  const double scale_q8 = 2400.0 / comb_rms;
  int16_t hdr_llr[72];
  for (uint32_t b = 0u; b < 72u; ++b) {
    if (cnt_obs[b] == 0u) {
      hdr_llr[b] = 0;
    } else {
      const int32_t q = static_cast<int32_t>(std::lround(sum_obs[b] * scale_q8));
      hdr_llr[b] = static_cast<int16_t>(std::clamp(q, -24000, +24000));
    }
  }

  bobcat_verify_policy_t pol{};
  if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) return false;
  pol.fa_bits = 20u;

  int16_t ref_agree[24] = {};
  const double ref_scale = 1800.0 / max_rms;
  for (uint32_t b = 0u; b < 24u; ++b) {
    const double a = obs_m0[b * 3u];
    const double c = obs_m12[b * 3u];
    const double mag = std::min(std::abs(a), std::abs(c));
    const double signed_mag = (a * c >= 0.0) ? mag : -mag;
    ref_agree[b] = static_cast<int16_t>(
        std::clamp(static_cast<int32_t>(std::lround(signed_mag * ref_scale)), -16000, +16000));
  }

  bobcat_golay_short_params_t gp{};
  gp.profile = BOBCAT_SHORT_M17;
  gp.algorithm = BOBCAT_SHORT_ML;

  uint16_t words12[3] = {};
  for (uint32_t w = 0u; w < 3u; ++w) {
    bobcat_rx_t rx{&pol, bobcat_llr_i16(hdr_llr + w * 24u, 24u), bobcat_llr_i16(ref_agree, 24u)};
    uint8_t out2[2] = {};
    bobcat_soft_result_t rep{};
    if (bobcat_golay_short_decode_soft(
            &bctx, &gp, &rx, {bws, bws_bytes}, {out2, 2u}, &rep) != BOBCAT_OK ||
        rep.verify.accepted != 1u) {
      return false;
    }
    words12[w] = static_cast<uint16_t>((static_cast<uint16_t>(out2[0]) << 4u) |
                                       (static_cast<uint16_t>(out2[1]) >> 4u));
  }

  const uint32_t hdr24 = (static_cast<uint32_t>(words12[0]) << 12u) |
                         static_cast<uint32_t>(words12[1]);
  if (crc12_koopman24(hdr24) != words12[2]) {
    return false;
  }

  const uint32_t dec_seq = (hdr24 >> 8u) & 0xFFFFu;
  const uint32_t dec_strip = (hdr24 >> 5u) & 0x7u;
  const uint32_t dec_word5 = hdr24 & 0x1Fu;
  const uint32_t dec_preset = dec_word5 & 0x3u;
  const uint32_t dec_grid = ((dec_word5 >> 2u) & 0x3u) + 1u;

  if (dec_strip != strip_id || dec_preset != expected_preset || dec_grid != expected_grid) {
    return false;
  }
  if (active_subspace_for_frame(dec_preset, dec_seq) != sub) {
    return false;
  }

  out_hyp->frame_seq = dec_seq;
  out_hyp->mode_word5 = dec_word5;
  out_hyp->subspace = sub;
  return true;
}

[[maybe_unused]] static inline void read_cell_modes(
    uint32_t preset, uint32_t sub,
    const int16_t *wy, const int16_t *wco, const int16_t *wcg,
    double out_modes[16]) noexcept {
  if (preset == AIRGAP_PRESET_SAFE) {
    for (uint32_t m = 0u; m < 4u; ++m) {
      out_modes[m] = static_cast<double>(wy[kCoreWalshIdx[sub][m]]);
    }
    return;
  }
  const uint32_t s2 = sub & 1u;
  if (preset == AIRGAP_PRESET_TURBO) {
    for (uint32_t m = 0u; m < 6u; ++m) {
      out_modes[m] = static_cast<double>(wy[kTurbo6WalshIdx[s2][m]]);
    }
    for (uint32_t m = 0u; m < 5u; ++m) {
      out_modes[6u + m]  = static_cast<double>(wco[kTurbo6WalshIdx[s2][m]]);
      out_modes[11u + m] = static_cast<double>(wcg[kTurbo6WalshIdx[s2][m]]);
    }
    return;
  }
  for (uint32_t m = 0u; m < 4u; ++m) {
    out_modes[m] = static_cast<double>(wy[kCoreWalshIdx[s2][m]]);
  }
  for (uint32_t m = 0u; m < 2u; ++m) {
    out_modes[4u + m] = static_cast<double>(wco[kCoreWalshIdx[s2][m]]);
    out_modes[6u + m] = static_cast<double>(wcg[kCoreWalshIdx[s2][m]]);
  }
}

[[maybe_unused]] static inline int32_t sym_bit_sign(uint32_t sym, uint32_t bits_per_cell, uint32_t m) noexcept {
  return ((sym >> (bits_per_cell - 1u - m)) & 1u) ? -1 : +1;
}

static MrcRingSlot *find_committed_ring_slot(
    airgap_receiver_t *r, uint32_t strip_id, uint32_t target_frame_seq) noexcept {
  MrcRingSlot *slot = &r->mrc_ring[(target_frame_seq % AIRGAP_MRC_RING_SLOTS) * AIRGAP_MAX_STRIPS + strip_id];
  if (slot->occupied && slot->committed &&
      slot->frame_seq == target_frame_seq &&
      slot->preset == r->active_preset &&
      slot->grid == r->active_grid) {
    return slot;
  }
  return nullptr;
}

static bool ensure_fountain_decoder(
    airgap_receiver_t *r, uint32_t preset, bool adaptive_subblocks,
    uint32_t raw_fbytes, uint32_t seed) noexcept {
  airgap_preset_info_t pinfo{};
  if (airgap_preset_info(preset, &pinfo) != AIRGAP_OK) return false;
  const uint32_t blk_sz = (preset == AIRGAP_PRESET_CONTINUOUS)
      ? continuous_fountain_block_bytes(raw_fbytes)
      : (adaptive_subblocks ? kSafePayloadBytes : pinfo.strip_payload_bytes);
  return ensure_receiver_fountain(r, preset, adaptive_subblocks, blk_sz, raw_fbytes, seed);
}

static bool ensure_receiver_fountain_impl(
    airgap_receiver_t *r, uint32_t preset, bool adaptive_subblocks,
    uint32_t blk_sz, uint32_t raw_fbytes, uint32_t seed) noexcept {
  if (raw_fbytes < AIRGAP_MANIFEST_WIRE_BYTES) return false;
  const uint64_t file_est = static_cast<uint64_t>(raw_fbytes) - AIRGAP_MANIFEST_WIRE_BYTES;
  if (file_est > r->cfg.max_transfer_bytes) return false;
  const uint64_t min_fb = static_cast<uint64_t>(blk_sz) * 2ULL;
  const uint64_t padded_fb = (static_cast<uint64_t>(raw_fbytes) < min_fb)
      ? min_fb : static_cast<uint64_t>(raw_fbytes);

  if (r->fountain_initialized) {
    return (r->block_bytes == blk_sz &&
            r->active_adaptive_subblocks == adaptive_subblocks &&
            (adaptive_subblocks || r->active_preset == preset) &&
            r->raw_fountain_bytes == raw_fbytes &&
            r->session_seed == seed);
  }

  if (r->cfg.session_seed != 0u &&
      r->cfg.session_seed != kDefaultSessionSeed &&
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
  dopt.max_extra_repairs = 64u;
  WirehairV3Requirements req{};
  if (wirehair_v3_decoder_requirements(&desc, &dopt, &req) != WirehairV3_Success) {
    return false;
  }
  if (req.arena_bytes > r->wh_arena_bytes) {
    return false;
  }
  WirehairV3Decoder *dec = nullptr;
  if (wirehair_v3_decoder_init(&desc, &dopt, r->wh_arena, r->wh_arena_bytes, &dec) != WirehairV3_Success) {
    return false;
  }

  r->fountain_initialized = true;
  r->active_adaptive_subblocks = adaptive_subblocks;
  r->active_preset = preset;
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
  r->recent_hi_cursor = 0u;
  std::memset(r->recent_hi_pids, 0xFF, sizeof(r->recent_hi_pids));
  return true;
}

static bool decode_and_ingest_strip_slot(
    airgap_receiver_t *r,
    uint32_t strip_id,
    bool adaptive_subblocks,
    MrcRingSlot *slot,
    airgap_frame_stats_t *stats) noexcept {
  airgap_preset_info_t pinfo{};
  if (airgap_preset_info(r->active_preset, &pinfo) != AIRGAP_OK) return false;
  StripScratch &sc = *r->scratch;

  bobcat_verify_policy_t pol{};
  if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) return false;
  pol.fa_bits = 24u;

  if (r->active_preset == AIRGAP_PRESET_SAFE) {
    for (uint32_t b = 0u; b < 2048u; ++b) {
      for (uint32_t cw = 0u; cw < 4u; ++cw) {
        const uint32_t wire_b = ((cw * 2048u + b) * 997u) & 8191u;
        sc.deint_llr[cw * 2048u + b] = slot->accum_llr[wire_b];
      }
    }
    pol.looks = 4u;
    bobcat_ldpc_hf_params_t lp{};
    lp.graph = BOBCAT_LDPC_C2_1024_2048;
    lp.iterations = 32u;
    lp.order = 0u;
    for (uint32_t cw = 0u; cw < 4u; ++cw) {
      bobcat_rx_t rx{&pol, bobcat_llr_i16(sc.deint_llr + cw * 2048u, 2048u), bobcat_llr_empty()};
      bobcat_soft_result_t rep{};
      const bobcat_status_t st = bobcat_ldpc_hf_decode(
          &r->bobcat_ctx, &lp, &rx,
          {r->bobcat_ws, r->bobcat_ws_bytes},
          {sc.dec_msg_buf + cw * 128u, 128u}, &rep);
      if (st != BOBCAT_OK || rep.verify.accepted != 1u) {
        if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) stats->strips_vtc_rejected++;
        return false;
      }
    }
  } else if (r->active_preset == AIRGAP_PRESET_TURBO) {
    std::memset(sc.deint_erasure, 0, 4080u);
    for (uint32_t j = 0u; j < 255u; ++j) {
      for (uint32_t cw = 0u; cw < 16u; ++cw) {
        const uint32_t src_byte = j * 16u + cw;
        const uint32_t dst_byte = cw * 255u + j;
        std::memcpy(sc.deint_llr + dst_byte * 8u, slot->accum_llr + src_byte * 8u, 8u * sizeof(int16_t));
        sc.deint_erasure[dst_byte] = slot->erasure_mask[src_byte];
      }
    }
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
      rx[cw] = {&pol, bobcat_llr_i16(sc.deint_llr + cw * 255u * 8u, 255u * 8u), bobcat_llr_empty()};
    }
    bobcat_soft_result_t reps[16] = {};
    const bobcat_status_t st = bobcat_rs1b_decode_soft(
        &r->bobcat_ctx, &rp, rx, 16u,
        {sc.deint_erasure, 16u * 255u},
        {r->bobcat_ws, r->bobcat_ws_bytes},
        {sc.dec_wire_buf, 16u * 255u}, reps, 16u);
    if (st != BOBCAT_OK) {
      if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) stats->strips_vtc_rejected++;
      return false;
    }
    for (uint32_t cw = 0u; cw < 16u; ++cw) {
      if (reps[cw].verify.accepted != 1u) {
        stats->strips_vtc_rejected++;
        return false;
      }
      std::memcpy(sc.dec_msg_buf + cw * 223u, sc.dec_wire_buf + cw * 255u, 223u);
    }
  } else {
    for (uint32_t b = 0u; b < 16384u; ++b) {
      const uint32_t src_b = (b * 997u) & 16383u;
      sc.deint_llr[b] = slot->accum_llr[src_b];
    }
    bobcat_tpc_params_t tp{BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u};
    bobcat_rx_t rx{&pol, bobcat_llr_i16(sc.deint_llr, 16384u), bobcat_llr_empty()};
    bobcat_soft_result_t rep{};
    const bobcat_status_t st = bobcat_tpc_decode_soft(
        &r->bobcat_ctx, &tp, &rx,
        {r->bobcat_ws, r->bobcat_ws_bytes},
        {sc.dec_msg_buf, 1593u}, &rep);
    if (st != BOBCAT_OK || rep.verify.accepted != 1u) {
      if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) stats->strips_vtc_rejected++;
      return false;
    }
  }

  const uint32_t base_packet_id = read_le32(sc.dec_msg_buf + 0u);
  const uint32_t raw_fbytes     = read_le32(sc.dec_msg_buf + 4u);
  const uint32_t wh_seed        = read_le32(sc.dec_msg_buf + 8u);
  if (r->fountain_initialized && wh_seed != r->session_seed) {
    stats->strips_vtc_rejected++;
    return false;
  }
  whiten_strip_bytes(sc.dec_msg_buf, pinfo.inner_data_bytes, base_packet_id, wh_seed);
  const uint32_t rx_crc = read_le32(sc.dec_msg_buf + 12u);

  uint32_t calc_crc = airgap_crc32c(0u, sc.dec_msg_buf, 12u);
  calc_crc = airgap_crc32c(calc_crc, sc.dec_msg_buf + kStripFrameHdrBytes, pinfo.strip_payload_bytes);
  if (calc_crc != rx_crc) {
    stats->strips_vtc_rejected++;
    return false;
  }

  if (r->active_preset == AIRGAP_PRESET_TURBO) {
    for (uint32_t j = 0u; j < 255u; ++j) {
      for (uint32_t cw = 0u; cw < 16u; ++cw) {
        slot->committed_syms[j * 16u + cw] = sc.dec_wire_buf[cw * 255u + j];
      }
    }
    std::memset(slot->committed_syms + 4080u, 0xA5, 16u);
  } else if (r->active_preset == AIRGAP_PRESET_BALANCED ||
             r->active_preset == AIRGAP_PRESET_NAIVE_CONTROL) {
    whiten_strip_bytes(sc.dec_msg_buf, pinfo.inner_data_bytes, base_packet_id, wh_seed);
    sc.dec_msg_buf[1592] = 0u;
    bobcat_tpc_params_t tp{BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u};
    const bobcat_status_t est = bobcat_tpc_encode(
            &r->bobcat_ctx, &tp,
            {sc.dec_msg_buf, 1593u},
            {r->bobcat_ws, r->bobcat_ws_bytes},
            {sc.dec_wire_buf, 2048u});
    whiten_strip_bytes(sc.dec_msg_buf, pinfo.inner_data_bytes, base_packet_id, wh_seed);
    if (est == BOBCAT_OK) {
      interleave_bits_997_msb(sc.dec_wire_buf, slot->committed_syms, 16384u);
    }
  }
  slot->committed = 1u;
  stats->strips_decoded_this_frame++;
  (void)strip_id;

  if (r->transfer_complete) return true;

  if (!ensure_fountain_decoder(r, r->active_preset, adaptive_subblocks, raw_fbytes, wh_seed)) {
    return false;
  }

  const uint32_t n_sub = adaptive_subblocks ? subblocks_for_preset_adaptive(r->active_preset) : 1u;
  return push_verified_fountain_packets(
      r, base_packet_id, n_sub, sc.dec_msg_buf + kStripFrameHdrBytes);
}

static void update_receiver_recommender(
    airgap_receiver_t *r,
    bool locked,
    double cam_px_per_disp_px,
    double measured_px_per_cell,
    bool got_snr,
    double frame_snr_db,
    uint32_t strips_decoded,
    uint32_t active_strips) noexcept {
  r->last_rx_locked = locked;
  if (!locked) {
    // Lost screen lock -> invite sender to use wide-angle acquisition grid
    r->zero_decode_streak++;
    if (r->zero_decode_streak >= 2u) {
      r->recommended_grid = AIRGAP_GRID_WIDE_104X60;
      r->recommended_preset = AIRGAP_PRESET_SAFE;
    }
    return;
  }

  r->last_cam_px_per_disp_px = cam_px_per_disp_px;
  r->last_measured_px_per_cell = measured_px_per_cell;
  if (got_snr) {
    if (!r->has_snr_ema) {
      r->ema_pilot_snr_db = frame_snr_db;
      r->has_snr_ema = true;
    } else {
      r->ema_pilot_snr_db = 0.65 * r->ema_pilot_snr_db + 0.35 * frame_snr_db;
    }
  }

  // 1. Resolution ceiling with 12% upward hysteresis over cam_px_per_disp_px
  // Require >= ~6.2 camera pixels per cell to step UP into a grid, drop below ~5.4 cam px/cell to step DOWN.
  uint32_t res_grid = r->recommended_grid;
  if (res_grid < AIRGAP_GRID_COARSE_69X40 || res_grid > AIRGAP_GRID_DENSE_208X120) {
    res_grid = AIRGAP_GRID_WIDE_104X60;
  }
  // Upward transitions
  if (cam_px_per_disp_px >= 0.78) {
    res_grid = AIRGAP_GRID_DENSE_208X120;
  } else if (cam_px_per_disp_px >= 0.52) {
    if (res_grid < AIRGAP_GRID_MED_138X80) res_grid = AIRGAP_GRID_MED_138X80;
    else if (res_grid == AIRGAP_GRID_DENSE_208X120 && cam_px_per_disp_px < 0.68) res_grid = AIRGAP_GRID_MED_138X80;
  } else if (cam_px_per_disp_px >= 0.38) {
    if (res_grid < AIRGAP_GRID_WIDE_104X60) res_grid = AIRGAP_GRID_WIDE_104X60;
    else if (res_grid > AIRGAP_GRID_WIDE_104X60 && cam_px_per_disp_px < 0.45) res_grid = AIRGAP_GRID_WIDE_104X60;
  } else {
    if (cam_px_per_disp_px < 0.33) res_grid = AIRGAP_GRID_COARSE_69X40;
  }

  // 2. Defocus/blur stall backoff & inner FEC preset selection
  if (strips_decoded == 0u) {
    r->zero_decode_streak++;
    const uint32_t backoff = r->zero_decode_streak / 2u;
    const uint32_t max_down = res_grid - AIRGAP_GRID_COARSE_69X40;
    res_grid -= std::min(backoff, max_down);
    r->recommended_grid = res_grid;
    r->recommended_preset = AIRGAP_PRESET_SAFE;
    return;
  }

  r->zero_decode_streak = 0u;
  r->recommended_grid = res_grid;

  const double snr = r->has_snr_ema ? r->ema_pilot_snr_db : 8.0;
  const double rate = (active_strips > 0u)
      ? (static_cast<double>(strips_decoded) / static_cast<double>(active_strips))
      : 0.0;

  uint32_t rec_p = r->recommended_preset;
  if (rec_p > AIRGAP_PRESET_TURBO) rec_p = AIRGAP_PRESET_BALANCED;

  if (snr >= 17.5 && rate >= 0.75 && res_grid >= AIRGAP_GRID_WIDE_104X60) {
    rec_p = AIRGAP_PRESET_TURBO;
  } else if (rec_p == AIRGAP_PRESET_TURBO && snr >= 15.0 && rate >= 0.50) {
    rec_p = AIRGAP_PRESET_TURBO;
  } else if (snr >= 11.5 && rate >= 0.50) {
    rec_p = AIRGAP_PRESET_BALANCED;
  } else if (rec_p >= AIRGAP_PRESET_BALANCED && snr >= 9.5 && rate >= 0.25) {
    rec_p = AIRGAP_PRESET_BALANCED;
  } else {
    rec_p = AIRGAP_PRESET_SAFE;
  }
  r->recommended_preset = rec_p;
}


} // namespace

bool ensure_receiver_fountain(
    airgap_receiver_t *r,
    uint32_t preset,
    bool adaptive_subblocks,
    uint32_t blk_sz,
    uint32_t raw_fbytes,
    uint32_t seed) noexcept {
  return ensure_receiver_fountain_impl(r, preset, adaptive_subblocks, blk_sz, raw_fbytes, seed);
}

bool push_verified_fountain_packets(
    airgap_receiver_t *r,
    uint32_t base_packet_id,
    uint32_t n_sub,
    const uint8_t *payload_ptr) noexcept {
  if (r->corrupt_payload) return false;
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
    } else if (packet_id != 0xFFFFFFFFu) {
      for (uint32_t k = 0u; k < 4096u; ++k) {
        if (r->recent_hi_pids[k] == packet_id) {
          is_new_pkt = false;
          break;
        }
      }
      if (is_new_pkt) {
        r->recent_hi_pids[r->recent_hi_cursor & 4095u] = packet_id;
        r->recent_hi_cursor++;
      }
    }
    if (!is_new_pkt) {
      continue;
    }
    r->unique_blocks++;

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

    if (wr == WirehairV3_Success) {
      const void *msg_view = nullptr;
      uint64_t msg_bytes = 0u;
      if (wirehair_v3_decoder_message_view(r->wh_dec, &msg_view, &msg_bytes) != WirehairV3_Success ||
          msg_view == nullptr || msg_bytes < r->raw_fountain_bytes) {
        r->corrupt_payload = true;
        return false;
      }
      const auto *fmsg = static_cast<const uint8_t *>(msg_view);
      if (fmsg[0] != 'A' || fmsg[1] != 'G' || fmsg[2] != 'P' || fmsg[3] != '1' ||
          fmsg[4] != 1u || fmsg[5] > AIRGAP_PRESET_CONTINUOUS) {
        r->corrupt_payload = true;
        return false;
      }
      if (r->has_latched_epoch) {
        const uint32_t fmsg_epoch = fmsg[6];
        const uint32_t ep_mask = (r->active_preset == AIRGAP_PRESET_CONTINUOUS) ? 0xFu : 0x3u;
        if (((fmsg_epoch ^ r->latched_epoch) & ep_mask) != 0u) {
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
      if (airgap_sha256(fmsg + AIRGAP_MANIFEST_WIRE_BYTES,
                        static_cast<size_t>(file_bytes), digest) != AIRGAP_OK ||
          std::memcmp(digest, fmsg + 16u, 32u) != 0) {
        r->corrupt_payload = true;
        return false;
      }

      r->manifest.file_bytes = file_bytes;
      r->manifest.total_blocks = r->total_blocks;
      r->manifest.block_bytes = r->block_bytes;
      r->manifest.session_seed = r->session_seed;
      r->manifest.preset = fmsg[5];
      if (r->manifest.preset > AIRGAP_PRESET_CONTINUOUS) r->manifest.preset = r->active_preset;
      std::memcpy(r->manifest.sha256, fmsg + 16u, 32u);
      std::memcpy(r->manifest.filename, fmsg + 48u, 16u);
      r->manifest.filename[15] = '\0';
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
    const airgap_config_t *cfg, size_t *out_bytes) {
  if (cfg == nullptr || out_bytes == nullptr) return AIRGAP_ERR_INVALID_ARG;
  if (cfg->abi_version != AIRGAP_ABI_VERSION || cfg->struct_size != sizeof(airgap_config_t)) {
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
    const airgap_config_t *cfg,
    void *workspace,
    size_t workspace_bytes,
    airgap_receiver_t **out_receiver) {
  if (cfg == nullptr || workspace == nullptr || out_receiver == nullptr) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  *out_receiver = nullptr;
  if (cfg->abi_version != AIRGAP_ABI_VERSION || cfg->struct_size != sizeof(airgap_config_t)) {
    return AIRGAP_ERR_ABI_MISMATCH;
  }
  if (!airgap::internal::validate_config(cfg)) return AIRGAP_ERR_INVALID_ARG;
  if (!airgap::internal::is_aligned_64(workspace)) return AIRGAP_ERR_UNALIGNED_WORKSPACE;

  const auto *kt = airgap::kernels::get_kernel_table(static_cast<int>(cfg->backend));
  if (kt == nullptr) return AIRGAP_ERR_UNSUPPORTED_BACKEND;

  airgap::internal::ReceiverLayout L{};
  if (!airgap::internal::compute_receiver_layout(cfg, &L)) return AIRGAP_ERR_INVALID_ARG;
  if (workspace_bytes < L.total_bytes) return AIRGAP_ERR_BUFFER_TOO_SMALL;
  if (airgap::internal::spans_overlap(workspace, workspace_bytes, cfg, sizeof(*cfg))) {
    return AIRGAP_ERR_INVALID_ARG;
  }

  const airgap_config_t cfg_snap = *cfg;
  auto *base = static_cast<uint8_t *>(workspace);
  auto *r = reinterpret_cast<airgap_receiver_t *>(base + L.off_hdr);
  std::memset(r, 0, sizeof(*r));
  r->cfg = cfg_snap;
  r->active_backend = kt->backend;
  r->kt = kt;
  r->active_preset = cfg->preset;
  r->active_grid = airgap::internal::resolve_concrete_grid(cfg->grid, cfg->preset);
  r->recommended_grid = AIRGAP_GRID_WIDE_104X60;
  r->recommended_preset = AIRGAP_PRESET_SAFE;

  r->cam_luma_buf = base + L.off_luma;
  r->cam_luma_cap = L.luma_bytes;
  r->caracal_ws = base + L.off_caracal;
  r->caracal_ws_bytes = L.caracal_bytes;
  r->det_scratch16 = reinterpret_cast<caracal_detection_t *>(base + L.off_dets);
  r->bobcat_ws = base + L.off_bobcat;
  r->bobcat_ws_bytes = L.bobcat_bytes;
  r->wh_arena = base + L.off_wh;
  r->wh_arena_bytes = L.wh_bytes;
  r->completed_payload = base + L.off_payload;
  r->completed_payload_cap = static_cast<size_t>(cfg->max_transfer_bytes);
  r->scratch = reinterpret_cast<airgap::internal::StripScratch *>(base + L.off_scratch);
  r->mrc_ring = reinterpret_cast<airgap::internal::MrcRingSlot *>(base + L.off_ring);
  r->mrc_ring_bytes = L.ring_bytes;

  if (bobcat_context_init(
          &r->bobcat_ctx, airgap::internal::map_backend_to_bobcat(kt->backend), 0u) != BOBCAT_OK) {
    return AIRGAP_ERR_INTERNAL;
  }

  if (cfg_snap.preset != AIRGAP_PRESET_CONTINUOUS) {
    r->scratch->cached_map_grid = 0u;
    airgap::internal::ensure_active_to_mod_map(*r->scratch, r->active_grid);
  }

  std::memset(r->mrc_ring, 0, L.ring_bytes);
  std::memset(r->recent_hi_pids, 0xFF, sizeof(r->recent_hi_pids));
  r->magic = airgap::internal::kReceiverMagic;
  *out_receiver = r;
  return AIRGAP_OK;
}

airgap_status_t airgap_receiver_reset(airgap_receiver_t *receiver) {
  if (receiver == nullptr || receiver->magic != airgap::internal::kReceiverMagic) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  receiver->fountain_initialized = false;
  receiver->continuous_initialized = false;
  receiver->transfer_complete = false;
  receiver->corrupt_payload = false;
  receiver->active_adaptive_subblocks = false;
  receiver->has_latched_epoch = false;
  receiver->latched_epoch = 0u;
  receiver->active_preset = receiver->cfg.preset;
  receiver->active_grid = airgap::internal::resolve_concrete_grid(receiver->cfg.grid, receiver->cfg.preset);
  receiver->recommended_grid = AIRGAP_GRID_WIDE_104X60;
  receiver->recommended_preset = AIRGAP_PRESET_SAFE;
  receiver->last_rx_locked = false;
  receiver->has_snr_ema = false;
  receiver->zero_decode_streak = 0u;
  receiver->last_cam_px_per_disp_px = 0.0;
  receiver->last_measured_px_per_cell = 0.0;
  receiver->ema_pilot_snr_db = 0.0;
  receiver->unique_blocks = 0u;
  receiver->total_blocks = 0u;
  receiver->wh_dec = nullptr;
  std::memset(&receiver->manifest, 0, sizeof(receiver->manifest));
  std::memset(receiver->seen_packets_bits, 0, sizeof(receiver->seen_packets_bits));
  receiver->recent_hi_cursor = 0u;
  std::memset(receiver->recent_hi_pids, 0xFF, sizeof(receiver->recent_hi_pids));
  receiver->has_last_diag_fseq = false;
  receiver->has_last_good_k1 = false;
  receiver->has_tracked_roi = false;
  receiver->has_last_good_reg = false;
  receiver->last_diag_fseq = 0u;
  receiver->tracked_anc_count = 0u;
  receiver->tracked_y0 = 0u;
  receiver->tracked_y1 = 0u;
  receiver->last_reg_w = 0u;
  receiver->last_reg_h = 0u;
  receiver->last_good_k1 = 0.0;
  std::memset(&receiver->diag, 0, sizeof(receiver->diag));
  std::memset(receiver->mrc_ring, 0, receiver->mrc_ring_bytes);
  return AIRGAP_OK;
}

airgap_status_t airgap_receiver_ingest_frame(
    airgap_receiver_t *receiver,
    uint32_t pixfmt,
    const void *pixels,
    uint32_t width,
    uint32_t height,
    size_t stride_bytes,
    airgap_frame_stats_t *out_stats) {
  if (receiver == nullptr || pixels == nullptr ||
      receiver->magic != airgap::internal::kReceiverMagic) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (width < 160u || height < 120u ||
      width > receiver->cfg.max_camera_width ||
      height > receiver->cfg.max_camera_height ||
      !airgap::internal::validate_image_extent(pixfmt, width, height, stride_bytes)) {
    return AIRGAP_ERR_INVALID_ARG;
  }

  airgap_frame_stats_t stats{};
  stats.detected_preset = receiver->active_preset;
  stats.detected_grid = receiver->active_grid;
  stats.recommended_grid = receiver->recommended_grid;
  stats.unique_blocks_collected = receiver->unique_blocks;
  stats.blocks_needed = receiver->total_blocks;
  stats.transfer_complete = receiver->transfer_complete ? 1u : 0u;
  stats.measured_px_per_cell = receiver->last_measured_px_per_cell;
  stats.mean_pilot_snr_db = receiver->ema_pilot_snr_db;

  if (receiver->corrupt_payload) {
    if (out_stats != nullptr) *out_stats = stats;
    return AIRGAP_ERR_CORRUPT_PAYLOAD;
  }
  if (receiver->transfer_complete) {
    if (out_stats != nullptr) *out_stats = stats;
    return AIRGAP_COMPLETE;
  }

  receiver->diag.frames_ingested++;
  receiver->diag.corner_mask = 0u;
  receiver->diag.lock_mode = AIRGAP_LOCK_NONE;
  receiver->diag.reproj_rms_px = 0.0;
  receiver->diag.hdr_band_mask = 0u;
  receiver->diag.hdr_top_ok = 0u;
  receiver->diag.hdr_mid_ok = 0u;
  receiver->diag.hdr_bot_ok = 0u;
  receiver->diag.hdr_phases_valid = 0u;
  for (uint32_t lv = 0u; lv < 6u; ++lv) receiver->diag.level_decoded_frame[lv] = 0u;

  const bool force_cont =
      (receiver->cfg.preset == AIRGAP_PRESET_CONTINUOUS) ||
      (receiver->fountain_initialized && receiver->active_preset == AIRGAP_PRESET_CONTINUOUS);
  if (force_cont || !receiver->fountain_initialized) {
    bool matched_cont = false;
    const airgap_status_t cst = airgap::internal::try_ingest_continuous_frame(
        receiver, force_cont, pixfmt, pixels, width, height, stride_bytes, out_stats, &matched_cont);
    if (force_cont || matched_cont) {
      return cst;
    }
  }

#if !defined(__wasm__)
  const auto t_reg0 = std::chrono::steady_clock::now();
#endif
  airgap::internal::convert_pixels_to_luma(
      pixels, pixfmt, width, height, stride_bytes, receiver->cam_luma_buf);

  auto compute_outer_anchor_sig = [&](const airgap::internal::ScreenRegistration &sr, uint8_t out_sig[64]) noexcept -> bool {
    if (sr.detected_preset != AIRGAP_PRESET_CONTINUOUS || (sr.corner_mask & 0xFu) != 0xFu) return false;
    const bool is_c = (sr.detected_preset == AIRGAP_PRESET_CONTINUOUS);
    const auto &gsp = airgap::internal::grid_spec(sr.detected_grid);
    const double apx = static_cast<double>(is_c ? airgap::internal::kContinuousAnchorPx : gsp.anchor_px);
    static constexpr double kRel[4] = {0.10, 0.37, 0.63, 0.90};
    uint8_t vmin = 255u, vmax = 0u;
    uint32_t idx = 0u;
    for (uint32_t a = 0u; a < 4u; ++a) {
      const double ax = static_cast<double>(is_c ? airgap::internal::kContinuousAnchorAx0[a] : gsp.anchor_ax0[a]);
      const double ay = static_cast<double>(is_c ? airgap::internal::kContinuousAnchorAy0[a] : gsp.anchor_ay0[a]);
      for (uint32_t ry = 0u; ry < 4u; ++ry) {
        for (uint32_t rx = 0u; rx < 4u; ++rx) {
          double u = 0.0, v = 0.0;
          airgap::internal::map_display_to_camera(sr, ax + kRel[rx] * apx - 0.5, ay + kRel[ry] * apx - 0.5, &u, &v);
          if (!(u >= 1.0 && v >= 1.0 &&
                u <= static_cast<double>(width) - 2.0 &&
                v <= static_cast<double>(height) - 2.0)) {
            return false;
          }
          const int32_t x0 = static_cast<int32_t>(u);
          const int32_t y0 = static_cast<int32_t>(v);
          const int32_t fx = static_cast<int32_t>((u - static_cast<double>(x0)) * 256.0 + 0.5);
          const int32_t fy = static_cast<int32_t>((v - static_cast<double>(y0)) * 256.0 + 0.5);
          const uint8_t *r0 = receiver->cam_luma_buf + static_cast<size_t>(y0) * width + static_cast<size_t>(x0);
          const uint8_t *r1 = r0 + width;
          const int32_t val = ((256 - fy) * ((256 - fx) * r0[0] + fx * r0[1]) +
                               fy         * ((256 - fx) * r1[0] + fx * r1[1]) + 32768) >> 16;
          const uint8_t b = static_cast<uint8_t>(std::clamp(val, 0, 255));
          vmin = std::min(vmin, b);
          vmax = std::max(vmax, b);
          out_sig[idx++] = b;
        }
      }
    }
    return (vmax >= vmin + 80u);
  };

  airgap::internal::ScreenRegistration reg{};
  bool reused_static_reg = false;
  if (receiver->has_last_good_reg &&
      receiver->last_reg_w == width &&
      receiver->last_reg_h == height &&
      (receiver->diag.frames_ingested & 7ULL) != 0ULL) {
    uint8_t cur_sig[64];
    if (compute_outer_anchor_sig(receiver->last_good_reg, cur_sig)) {
      uint32_t sum_diff = 0u, max_diff = 0u;
      for (uint32_t i = 0u; i < 64u; ++i) {
        const uint32_t d = (cur_sig[i] >= receiver->last_anchor_sig[i])
            ? (cur_sig[i] - receiver->last_anchor_sig[i])
            : (receiver->last_anchor_sig[i] - cur_sig[i]);
        sum_diff += d;
        max_diff = std::max(max_diff, d);
      }
      if (max_diff <= 4u && sum_diff <= 64u) {
        reg = receiver->last_good_reg;
        reused_static_reg = true;
      }
    }
  }

  if (!reused_static_reg) {
    const caracal_workspace_t cws{receiver->caracal_ws, receiver->caracal_ws_bytes};
    const uint32_t fb_grid = receiver->fountain_initialized ? receiver->active_grid : receiver->cfg.grid;
    uint8_t *half_scratch = reinterpret_cast<uint8_t *>(receiver->scratch->cont_fine.l5_llr);
    const size_t half_cap = sizeof(receiver->scratch->cont_fine.l5_llr);
    const double prev_k1  = receiver->has_last_good_k1 ? receiver->last_good_k1 : 0.0;
    const bool use_trk    = receiver->has_tracked_roi &&
                            (receiver->tracked_anc_count == 6u || (receiver->diag.frames_ingested & 15ULL) != 0ULL);
    const uint32_t trk_n  = use_trk ? receiver->tracked_anc_count : 0u;
    if (!airgap::internal::register_camera_frame(
            receiver->cfg, fb_grid, receiver->active_preset, receiver->active_backend,
            receiver->cam_luma_buf, pixels, pixfmt, width, height, stride_bytes,
            cws, receiver->det_scratch16, &reg, half_scratch, half_cap, prev_k1,
            trk_n, receiver->tracked_y0, receiver->tracked_y1)) {
#if !defined(__wasm__)
      receiver->diag.caracal_us = static_cast<uint32_t>(
          std::chrono::duration_cast<std::chrono::microseconds>(
              std::chrono::steady_clock::now() - t_reg0).count());
#endif
      receiver->has_tracked_roi = false;
      receiver->has_last_good_reg = false;
      receiver->diag.corner_mask = reg.corner_mask;
      stats.anchors_detected = reg.anchors_detected;
      airgap::internal::update_receiver_recommender(receiver, false, 0.0, 0.0, false, 0.0, 0u, 0u);
      stats.recommended_grid = receiver->recommended_grid;
      if (out_stats != nullptr) *out_stats = stats;
      return AIRGAP_NEED_MORE;
    }
    uint8_t fresh_sig[64];
    if (!reg.border_fallback_used && compute_outer_anchor_sig(reg, fresh_sig)) {
      receiver->last_good_reg = reg;
      std::memcpy(receiver->last_anchor_sig, fresh_sig, 64u);
      receiver->last_reg_w = width;
      receiver->last_reg_h = height;
      receiver->has_last_good_reg = true;
    } else {
      receiver->has_last_good_reg = false;
    }
  }
#if !defined(__wasm__)
  receiver->diag.caracal_us = static_cast<uint32_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now() - t_reg0).count());
#endif
  receiver->diag.corner_mask = reg.corner_mask;
  receiver->diag.lock_mode = reg.lock_mode;
  receiver->diag.reproj_rms_px = reg.reproj_rms_px;
  if ((reg.corner_mask & 0xFu) == 0xFu) {
    receiver->last_good_k1 = reg.radial_k1;
    receiver->has_last_good_k1 = true;
  }
  if (reg.anchors_detected >= 4u) {
    const double vmin_q = std::min({reg.screen_quad[1], reg.screen_quad[3], reg.screen_quad[5], reg.screen_quad[7]});
    const double vmax_q = std::max({reg.screen_quad[1], reg.screen_quad[3], reg.screen_quad[5], reg.screen_quad[7]});
    if (std::isfinite(vmin_q) && std::isfinite(vmax_q) && vmax_q > 0.0 && vmin_q < static_cast<double>(height)) {
      const int32_t y0_i = std::max<int32_t>(0, static_cast<int32_t>(std::floor(vmin_q)) - 112);
      const int32_t y1_i = std::min<int32_t>(static_cast<int32_t>(height), static_cast<int32_t>(std::ceil(vmax_q)) + 112);
      if (y1_i > y0_i + 96) {
        receiver->has_tracked_roi = true;
        receiver->tracked_anc_count = reg.anchors_detected;
        receiver->tracked_y0 = static_cast<uint32_t>(y0_i);
        receiver->tracked_y1 = static_cast<uint32_t>(y1_i);
      }
    }
  } else {
    receiver->has_tracked_roi = false;
  }

  if (reg.epoch_from_anchor && receiver->has_latched_epoch) {
    const uint32_t ep_mask =
        (receiver->active_preset == AIRGAP_PRESET_CONTINUOUS &&
         reg.detected_preset == AIRGAP_PRESET_CONTINUOUS)
            ? 0xFu
            : 0x3u;
    if (((reg.detected_epoch ^ receiver->latched_epoch) & ep_mask) != 0u) {
      if (out_stats != nullptr) *out_stats = stats;
      return AIRGAP_NEED_MORE;
    }
  }

  if (!receiver->fountain_initialized && receiver->continuous_initialized) {
    receiver->continuous_initialized = false;
    std::memset(receiver->mrc_ring, 0, receiver->mrc_ring_bytes);
  }

  // Update active_grid (always allowed across frames!) and active_preset (allowed pre-latch or in adaptive stream!)
  receiver->active_grid = reg.detected_grid;
  bool frame_adaptive = receiver->fountain_initialized
      ? receiver->active_adaptive_subblocks
      : reg.detected_adaptive_subblocks;
  if (reg.mode_from_anchor && reg.detected_preset <= AIRGAP_PRESET_NAIVE_CONTROL) {
    if (!receiver->fountain_initialized) {
      receiver->active_preset = reg.detected_preset;
      frame_adaptive = reg.detected_adaptive_subblocks;
    } else if (receiver->active_adaptive_subblocks && reg.detected_adaptive_subblocks) {
      receiver->active_preset = reg.detected_preset;
    }
  }

  const auto &sp = airgap::internal::grid_spec(receiver->active_grid);
  const auto &cmap = airgap::internal::strip_cell_map(receiver->active_grid);
  airgap_preset_info_t pinfo{};
  if (airgap_preset_info(receiver->active_preset, &pinfo) != AIRGAP_OK) {
    return AIRGAP_ERR_INTERNAL;
  }

  stats.anchors_detected = reg.anchors_detected;
  stats.saddles_tracked = reg.saddles_tracked;
  stats.detected_preset = receiver->active_preset;
  stats.detected_grid = receiver->active_grid;
  stats.estimated_radial_k1 = reg.radial_k1;
  stats.measured_px_per_cell = reg.measured_px_per_cell;
  std::memcpy(stats.corners_xy, reg.screen_quad, sizeof(stats.corners_xy));

  const bool use_color = (receiver->active_preset != AIRGAP_PRESET_SAFE);
  const uint32_t n_phases = pinfo.phase_count;
  const uint32_t bits_per_cell = pinfo.bits_per_cell;
  airgap::internal::StripScratch &sc = *receiver->scratch;
  airgap::internal::ensure_active_to_mod_map(sc, receiver->active_grid);

  double prev_gray_anchors[3][4] = {};
  bool has_prev_gray = false;
  int16_t lut_r[256], lut_g[256], lut_b[256];

  double alpha_acc = 0.0, beta_acc = 0.0, snr_db_acc = 0.0;
  uint32_t alpha_cnt = 0u, snr_cnt = 0u;

  const double sample_step = static_cast<double>(sp.cell_px) / 8.0;
  const double half_off = 0.5 * (sample_step - 1.0);
  const double span7 = 7.0 * sample_step;

  for (uint32_t strip_id = 0u; strip_id < sp.strip_count; ++strip_id) {
    airgap::internal::measure_strip_gray_luts(
        reg, sp, pixels, pixfmt, width, height, stride_bytes,
        strip_id, prev_gray_anchors, &has_prev_gray, lut_r, lut_g, lut_b);

    const uint32_t base_row = strip_id * sp.strip_rows;
    auto sample_mod_cell_rc = [&](uint32_t lr, uint32_t lc, uint16_t midx, bool want_chroma) noexcept {
      const double cell_x0 = static_cast<double>(sp.x_margin + (sp.active_col_start + lc) * sp.cell_px) + half_off;
      const double cell_y0 = static_cast<double>(sp.y_margin + (base_row + lr) * sp.cell_px) + half_off;
      int16_t *cy = sc.disc.cells_y_q12 + static_cast<size_t>(midx) * 64u;
      int16_t *cco = sc.disc.cells_co_q12 + static_cast<size_t>(midx) * 64u;
      int16_t *ccg = sc.disc.cells_cg_q12 + static_cast<size_t>(midx) * 64u;
      bool glare = false;

      double u00 = 0.0, v00 = 0.0, u70 = 0.0, v70 = 0.0, u07 = 0.0, v07 = 0.0;
      airgap::internal::map_display_to_camera(reg, cell_x0,         cell_y0,         &u00, &v00);
      airgap::internal::map_display_to_camera(reg, cell_x0 + span7, cell_y0,         &u70, &v70);
      airgap::internal::map_display_to_camera(reg, cell_x0,         cell_y0 + span7, &u07, &v07);
      const double dudx = (u70 - u00) * (1.0 / 7.0);
      const double dvdx = (v70 - v00) * (1.0 / 7.0);
      const double dudy = (u07 - u00) * (1.0 / 7.0);
      const double dvdy = (v07 - v00) * (1.0 / 7.0);

      for (uint32_t dy = 0u; dy < 8u; ++dy) {
        double u = u00 + dudy * static_cast<double>(dy);
        double v = v00 + dvdy * static_cast<double>(dy);
        for (uint32_t dx = 0u; dx < 8u; ++dx, u += dudx, v += dvdx) {
          uint8_t pr = 0u, pg = 0u, pb = 0u;
          if (airgap::internal::sample_rgb_bilinear(
                  pixels, pixfmt, width, height, stride_bytes, u, v, &pr, &pg, &pb)) {
            glare = true;
          }
          const int32_t lr_q = lut_r[pr];
          const int32_t lg_q = lut_g[pg];
          const int32_t lb_q = lut_b[pb];
          const int32_t co = lr_q - lb_q;
          const int32_t t = lb_q + (co >> 1);
          const int32_t cg = lg_q - t;
          const int32_t yv = t + (cg >> 1);
          const uint32_t pidx = dy * 8u + dx;
          cy[pidx] = static_cast<int16_t>(yv);
          if (want_chroma) {
            cco[pidx] = static_cast<int16_t>(co);
            ccg[pidx] = static_cast<int16_t>(cg);
          }
        }
      }
      sc.cell_glare[midx] = glare ? 1u : 0u;
    };

    // Pass 1: Sample & FWHT-transform ONLY the 72 header luma cells first!
    for (uint32_t h = 0u; h < airgap::internal::kHeaderCellsPerStrip; ++h) {
      const uint32_t aidx = cmap.header_cells[h];
      sample_mod_cell_rc(aidx / sp.active_cols, aidx % sp.active_cols, static_cast<uint16_t>(h), false);
    }
    receiver->kt->fwht8x8_batch_q12(
        sc.disc.cells_y_q12, sc.disc.walsh_y, airgap::internal::kHeaderCellsPerStrip);

    airgap::internal::StripHypothesis hyps[3];
    uint32_t n_hyps = 0u;
    for (uint32_t sub = 0u; sub < n_phases; ++sub) {
      if (airgap::internal::try_decode_strip_header_subspace(
              receiver->bobcat_ctx, receiver->bobcat_ws, receiver->bobcat_ws_bytes,
              sc, strip_id, receiver->active_preset, receiver->active_grid, sub, &hyps[n_hyps])) {
        ++n_hyps;
      }
    }
    if (n_hyps == 0u) continue;

    for (uint32_t i = 0u; i + 1u < n_hyps; ++i) {
      for (uint32_t j = i + 1u; j < n_hyps; ++j) {
        const int16_t diff = static_cast<int16_t>(hyps[j].frame_seq - hyps[i].frame_seq);
        if (diff < 0) {
          std::swap(hyps[i], hyps[j]);
        }
      }
    }

    bool any_uncommitted = false;
    for (uint32_t hi = 0u; hi < n_hyps; ++hi) {
      const uint32_t fseq = hyps[hi].frame_seq;
      const auto *slot = &receiver->mrc_ring[(fseq % AIRGAP_MRC_RING_SLOTS) * AIRGAP_MAX_STRIPS + strip_id];
      if (!(slot->occupied && slot->committed &&
            slot->frame_seq == fseq &&
            slot->preset == receiver->active_preset &&
            slot->grid == receiver->active_grid)) {
        any_uncommitted = true;
        break;
      }
    }
    if (!any_uncommitted) continue;

    // Pass 2: Header accepted & uncommitted -> sample remaining pilot + data cells in sequential row-major order!
    for (uint32_t lr = 0u; lr < sp.strip_rows; ++lr) {
      const uint32_t row_off = lr * sp.active_cols;
      for (uint32_t lc = 0u; lc < sp.active_cols; ++lc) {
        const uint16_t midx = sc.active_to_mod[row_off + lc];
        if (midx == 0xFFFFu || midx < airgap::internal::kHeaderCellsPerStrip) continue;
        sample_mod_cell_rc(lr, lc, midx, use_color);
      }
    }
    const uint32_t rem_cells = sp.mod_cells_per_strip - airgap::internal::kHeaderCellsPerStrip;
    const size_t rem_off = static_cast<size_t>(airgap::internal::kHeaderCellsPerStrip) * 64u;
    receiver->kt->fwht8x8_batch_q12(sc.disc.cells_y_q12 + rem_off, sc.disc.walsh_y + rem_off, rem_cells);
    if (use_color) {
      receiver->kt->fwht8x8_batch_q12(sc.disc.cells_co_q12 + rem_off, sc.disc.walsh_co + rem_off, rem_cells);
      receiver->kt->fwht8x8_batch_q12(sc.disc.cells_cg_q12 + rem_off, sc.disc.walsh_cg + rem_off, rem_cells);
    }

    double hyp_gain_sum[3] = {};
    for (uint32_t hi = 0u; hi < n_hyps; ++hi) {
      const uint32_t fseq = hyps[hi].frame_seq;
      const uint32_t sub = hyps[hi].subspace;
      const bool hyp_adaptive = ((hyps[hi].mode_word5 >> 4u) & 1u) != 0u;
      auto *slot = &receiver->mrc_ring[(fseq % AIRGAP_MRC_RING_SLOTS) * AIRGAP_MAX_STRIPS + strip_id];
      if (slot->occupied && slot->committed &&
          slot->frame_seq == fseq &&
          slot->preset == receiver->active_preset &&
          slot->grid == receiver->active_grid) {
        continue;
      }

      double ghost_beta[16] = {};
      const airgap::internal::MrcRingSlot *ghost_slot = nullptr;
      bool use_dfgc = false;
      if (n_phases == 2u) {
        const uint32_t ghost_seq = (fseq - 2u) & 0xFFFFu;
        double corr_sig[16] = {}, corr_gh[16] = {};
        uint32_t n_pil = 0u;
        for (uint32_t p = 0u; p < sp.pilot_cells_per_strip; ++p) {
          const uint32_t midx = airgap::internal::kHeaderCellsPerStrip + p;
          if (sc.cell_glare[midx] != 0u) continue;
          double modes[16];
          airgap::internal::read_cell_modes(
              receiver->active_preset, sub,
              sc.disc.walsh_y + static_cast<size_t>(midx) * 64u,
              sc.disc.walsh_co + static_cast<size_t>(midx) * 64u,
              sc.disc.walsh_cg + static_cast<size_t>(midx) * 64u, modes);
          const uint32_t mask = (1u << bits_per_cell) - 1u;
          const uint32_t ps_sig = static_cast<uint32_t>(
              airgap::internal::pilot_bits_for_cell(fseq, strip_id, p)) & mask;
          const uint32_t ps_gh = static_cast<uint32_t>(
              airgap::internal::pilot_bits_for_cell(ghost_seq, strip_id, p)) & mask;
          for (uint32_t m = 0u; m < bits_per_cell; ++m) {
            corr_sig[m] += modes[m] * static_cast<double>(airgap::internal::sym_bit_sign(ps_sig, bits_per_cell, m));
            corr_gh[m]  += modes[m] * static_cast<double>(airgap::internal::sym_bit_sign(ps_gh, bits_per_cell, m));
          }
          ++n_pil;
        }
        if (n_pil >= 48u) {
          const double inv_p = 1.0 / static_cast<double>(n_pil);
          double g_ratio_sum = 0.0;
          for (uint32_t m = 0u; m < bits_per_cell; ++m) {
            ghost_beta[m] = corr_gh[m] * inv_p;
            if (corr_sig[m] * inv_p > 10.0) {
              g_ratio_sum += std::max(0.0, ghost_beta[m]) / (corr_sig[m] * inv_p);
            }
          }
          beta_acc += g_ratio_sum / static_cast<double>(bits_per_cell);
          ghost_slot = airgap::internal::find_committed_ring_slot(receiver, strip_id, ghost_seq);
          if (ghost_slot != nullptr) {
            use_dfgc = true;
            stats.strips_dfgc_applied++;
          }
        }
      }

      double gain_all[16] = {};
      double var_all[16] = {};
      double gain_zm[4][16] = {};
      double var_zm[4][16] = {};
      uint32_t cnt_z[4] = {};
      uint32_t valid_pilots = 0u;
      const uint32_t sym_mask = (1u << bits_per_cell) - 1u;

      for (uint32_t p = 0u; p < sp.pilot_cells_per_strip; ++p) {
        const uint32_t midx = airgap::internal::kHeaderCellsPerStrip + p;
        if (sc.cell_glare[midx] != 0u) continue;
        const uint32_t z = ((cmap.pilot_cells[p] % sp.active_cols) * 4u) / sp.active_cols;
        double modes[16];
        airgap::internal::read_cell_modes(
            receiver->active_preset, sub,
            sc.disc.walsh_y + static_cast<size_t>(midx) * 64u,
            sc.disc.walsh_co + static_cast<size_t>(midx) * 64u,
            sc.disc.walsh_cg + static_cast<size_t>(midx) * 64u, modes);
        if (use_dfgc) {
          const uint32_t ghost_seq = (fseq - 2u) & 0xFFFFu;
          const uint32_t ps_gh = static_cast<uint32_t>(
              airgap::internal::pilot_bits_for_cell(ghost_seq, strip_id, p)) & sym_mask;
          for (uint32_t m = 0u; m < bits_per_cell; ++m) {
            modes[m] -= ghost_beta[m] * static_cast<double>(
                airgap::internal::sym_bit_sign(ps_gh, bits_per_cell, m));
          }
        }
        const uint32_t ps_sig = static_cast<uint32_t>(
            airgap::internal::pilot_bits_for_cell(fseq, strip_id, p)) & sym_mask;
        for (uint32_t m = 0u; m < bits_per_cell; ++m) {
          const double g = modes[m] * static_cast<double>(
              airgap::internal::sym_bit_sign(ps_sig, bits_per_cell, m));
          gain_all[m] += g;
          gain_zm[z][m] += g;
        }
        ++cnt_z[z];
        ++valid_pilots;
      }
      if (valid_pilots < 48u) continue;

      const double inv_vp = 1.0 / static_cast<double>(valid_pilots);
      for (uint32_t m = 0u; m < bits_per_cell; ++m) {
        gain_all[m] *= inv_vp;
      }
      for (uint32_t z = 0u; z < 4u; ++z) {
        if (cnt_z[z] >= 16u) {
          const double inv_z = 1.0 / static_cast<double>(cnt_z[z]);
          for (uint32_t m = 0u; m < bits_per_cell; ++m) gain_zm[z][m] *= inv_z;
        } else {
          for (uint32_t m = 0u; m < bits_per_cell; ++m) gain_zm[z][m] = gain_all[m];
        }
      }

      for (uint32_t p = 0u; p < sp.pilot_cells_per_strip; ++p) {
        const uint32_t midx = airgap::internal::kHeaderCellsPerStrip + p;
        if (sc.cell_glare[midx] != 0u) continue;
        const uint32_t z = ((cmap.pilot_cells[p] % sp.active_cols) * 4u) / sp.active_cols;
        double modes[16];
        airgap::internal::read_cell_modes(
            receiver->active_preset, sub,
            sc.disc.walsh_y + static_cast<size_t>(midx) * 64u,
            sc.disc.walsh_co + static_cast<size_t>(midx) * 64u,
            sc.disc.walsh_cg + static_cast<size_t>(midx) * 64u, modes);
        if (use_dfgc) {
          const uint32_t ghost_seq = (fseq - 2u) & 0xFFFFu;
          const uint32_t ps_gh = static_cast<uint32_t>(
              airgap::internal::pilot_bits_for_cell(ghost_seq, strip_id, p)) & sym_mask;
          for (uint32_t m = 0u; m < bits_per_cell; ++m) {
            modes[m] -= ghost_beta[m] * static_cast<double>(
                airgap::internal::sym_bit_sign(ps_gh, bits_per_cell, m));
          }
        }
        const uint32_t ps_sig = static_cast<uint32_t>(
            airgap::internal::pilot_bits_for_cell(fseq, strip_id, p)) & sym_mask;
        for (uint32_t m = 0u; m < bits_per_cell; ++m) {
          const double sgn = static_cast<double>(
              airgap::internal::sym_bit_sign(ps_sig, bits_per_cell, m));
          const double err_all = modes[m] - gain_all[m] * sgn;
          const double err_z   = modes[m] - gain_zm[z][m] * sgn;
          var_all[m] += err_all * err_all;
          var_zm[z][m] += err_z * err_z;
        }
      }

      double llr_scale_zm[4][16] = {};
      double mean_snr_lin = 0.0;
      for (uint32_t m = 0u; m < bits_per_cell; ++m) {
        const double A_strip = std::max(0.0, gain_all[m]);
        hyp_gain_sum[hi] += A_strip;
        const double sig2_strip = var_all[m] * inv_vp;
        mean_snr_lin += (A_strip * A_strip) / std::max(16.0, sig2_strip);
        for (uint32_t z = 0u; z < 4u; ++z) {
          const double A = std::max(0.0, gain_zm[z][m]);
          const double sig2_emp = (cnt_z[z] >= 16u)
              ? (var_zm[z][m] / static_cast<double>(cnt_z[z]))
              : sig2_strip;
          const double sig2 = std::max({16.0, sig2_emp, 0.055 * A * A});
          llr_scale_zm[z][m] = 369.3299304675746 * (2.0 * A / sig2);
        }
      }
      mean_snr_lin /= static_cast<double>(bits_per_cell);
      if (mean_snr_lin < 0.25) continue;

      snr_db_acc += 10.0 * std::log10(std::max(1e-6, mean_snr_lin));
      ++snr_cnt;

      const uint32_t total_cell_bits = airgap::internal::kDataCellsPerStrip * bits_per_cell;
      const uint32_t total_cell_bytes = total_cell_bits >> 3u;
      std::memset(sc.obs_erasure, 0, total_cell_bytes);

      const uint32_t data_midx0 = airgap::internal::kHeaderCellsPerStrip + sp.pilot_cells_per_strip;
      for (uint32_t d = 0u; d < airgap::internal::kDataCellsPerStrip; ++d) {
        const uint32_t midx = data_midx0 + d;
        const uint32_t bit_base = d * bits_per_cell;
        if (sc.cell_glare[midx] != 0u) {
          for (uint32_t m = 0u; m < bits_per_cell; ++m) {
            sc.obs_llr[bit_base + m] = 0;
            airgap::internal::bit_set_msb(sc.obs_erasure, bit_base + m, 1u);
          }
          continue;
        }
        const uint32_t z = ((cmap.data_cells[d] % sp.active_cols) * 4u) / sp.active_cols;
        double modes[16];
        airgap::internal::read_cell_modes(
            receiver->active_preset, sub,
            sc.disc.walsh_y + static_cast<size_t>(midx) * 64u,
            sc.disc.walsh_co + static_cast<size_t>(midx) * 64u,
            sc.disc.walsh_cg + static_cast<size_t>(midx) * 64u, modes);
        if (use_dfgc) {
          uint32_t gh_sym = 0u;
          if (bits_per_cell == 8u) {
            gh_sym = ghost_slot->committed_syms[d];
          } else if (bits_per_cell == 16u) {
            gh_sym = (static_cast<uint32_t>(ghost_slot->committed_syms[d * 2u]) << 8u) |
                     static_cast<uint32_t>(ghost_slot->committed_syms[d * 2u + 1u]);
          }
          for (uint32_t m = 0u; m < bits_per_cell; ++m) {
            modes[m] -= ghost_beta[m] * static_cast<double>(
                airgap::internal::sym_bit_sign(gh_sym, bits_per_cell, m));
          }
        }
        for (uint32_t m = 0u; m < bits_per_cell; ++m) {
          int32_t q = static_cast<int32_t>(std::lround(modes[m] * llr_scale_zm[z][m]));
          if (q == 0) q = (modes[m] >= 0.0) ? 1 : -1;
          sc.obs_llr[bit_base + m] = static_cast<int16_t>(std::clamp(q, -14000, +14000));
        }
      }

      if (!slot->occupied || slot->frame_seq != fseq ||
          slot->preset != receiver->active_preset ||
          slot->grid != receiver->active_grid) {
        slot->frame_seq = fseq;
        slot->preset = receiver->active_preset;
        slot->grid = receiver->active_grid;
        slot->occupied = 1u;
        slot->committed = 0u;
        slot->obs_count = 1u;
        std::memcpy(slot->accum_llr, sc.obs_llr, total_cell_bits * sizeof(int16_t));
        std::memcpy(slot->erasure_mask, sc.obs_erasure, total_cell_bytes);
      } else {
        receiver->kt->mrc_accumulate_i16(
            slot->accum_llr, sc.obs_llr, sc.obs_erasure, total_cell_bits);
        for (uint32_t b = 0u; b < total_cell_bytes; ++b) {
          slot->erasure_mask[b] = static_cast<uint8_t>(slot->erasure_mask[b] & sc.obs_erasure[b]);
        }
        slot->obs_count++;
        stats.strips_mrc_combined_this_frame++;
      }

      airgap::internal::decode_and_ingest_strip_slot(
          receiver, strip_id, frame_adaptive || hyp_adaptive, slot, &stats);
    }

    if (n_hyps >= 2u && (hyp_gain_sum[0] + hyp_gain_sum[1]) > 1e-3) {
      alpha_acc += hyp_gain_sum[1] / (hyp_gain_sum[0] + hyp_gain_sum[1]);
      ++alpha_cnt;
    }
  }

  const double mean_snr_db = (snr_cnt > 0u) ? (snr_db_acc / static_cast<double>(snr_cnt)) : 0.0;
  airgap::internal::update_receiver_recommender(
      receiver, true, reg.cam_px_per_disp_px, reg.measured_px_per_cell,
      snr_cnt > 0u, mean_snr_db, stats.strips_decoded_this_frame, sp.strip_count);

  stats.recommended_grid = receiver->recommended_grid;
  stats.unique_blocks_collected = receiver->unique_blocks;
  stats.blocks_needed = receiver->total_blocks;
  stats.transfer_complete = receiver->transfer_complete ? 1u : 0u;
  stats.estimated_blend_alpha = (alpha_cnt > 0u) ? (alpha_acc / static_cast<double>(alpha_cnt)) : 0.0;
  stats.estimated_ghost_beta = (snr_cnt > 0u) ? (beta_acc / static_cast<double>(snr_cnt)) : 0.0;
  stats.mean_pilot_snr_db = mean_snr_db;

  receiver->diag.frames_locked++;
  receiver->diag.active_resample_grid = 0u;
  receiver->diag.tiles_total = sp.strip_count * airgap::internal::kDataCellsPerStrip;
  receiver->diag.tiles_visible = receiver->diag.tiles_total;
  receiver->diag.tiles_cropped = 0u;
  receiver->diag.level_snr_db[0] = mean_snr_db;
  receiver->diag.level_decoded_frame[0] = stats.strips_decoded_this_frame;
  receiver->diag.level_decoded_total[0] += stats.strips_decoded_this_frame;
  receiver->diag.level_rejected_total[0] += stats.strips_vtc_rejected;

  if (reg.epoch_from_anchor && receiver->fountain_initialized && !receiver->has_latched_epoch) {
    receiver->has_latched_epoch = true;
    receiver->latched_epoch = reg.detected_epoch;
  }
  if (out_stats != nullptr) *out_stats = stats;
  if (receiver->corrupt_payload) return AIRGAP_ERR_CORRUPT_PAYLOAD;
  return receiver->transfer_complete ? AIRGAP_COMPLETE : AIRGAP_NEED_MORE;
}

airgap_status_t airgap_receiver_manifest(
    const airgap_receiver_t *receiver, airgap_manifest_t *out_manifest) {
  if (receiver == nullptr || out_manifest == nullptr ||
      receiver->magic != airgap::internal::kReceiverMagic) {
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
      receiver->magic != airgap::internal::kReceiverMagic) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (!receiver->transfer_complete) {
    return AIRGAP_NEED_MORE;
  }
  const size_t n = static_cast<size_t>(receiver->manifest.file_bytes);
  *out_bytes = n;
  if (n == 0u) return AIRGAP_OK;
  if (out_payload == nullptr) return AIRGAP_ERR_INVALID_ARG;
  if (capacity_bytes < n) return AIRGAP_ERR_BUFFER_TOO_SMALL;
  std::memcpy(out_payload, receiver->completed_payload, n);
  return AIRGAP_OK;
}

airgap_status_t airgap_receiver_feedback(
    const airgap_receiver_t *receiver,
    airgap_beacon_state_t *out_beacon) {
  if (receiver == nullptr || out_beacon == nullptr ||
      receiver->magic != airgap::internal::kReceiverMagic) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  airgap_beacon_state_t b{};
  b.recommended_grid = (receiver->recommended_grid >= AIRGAP_GRID_COARSE_69X40 &&
                        receiver->recommended_grid <= AIRGAP_GRID_DENSE_208X120)
      ? receiver->recommended_grid
      : static_cast<uint32_t>(AIRGAP_GRID_WIDE_104X60);
  b.recommended_preset = (receiver->recommended_preset <= AIRGAP_PRESET_TURBO)
      ? receiver->recommended_preset
      : static_cast<uint32_t>(AIRGAP_PRESET_SAFE);
  b.rx_locked = receiver->last_rx_locked ? 1u : 0u;
  b.ack_done = receiver->transfer_complete ? 1u : 0u;
  b.sha256_tag = receiver->transfer_complete
      ? airgap::internal::sha256_tag10(receiver->manifest.sha256)
      : (receiver->fountain_initialized ? (receiver->session_seed & 0x3FFu) : 0u);
  b.feedback_bits16 = airgap::internal::pack_beacon_feedback16(
      b.recommended_grid, b.recommended_preset,
      b.rx_locked != 0u, b.ack_done != 0u, b.sha256_tag);
  b.measured_px_per_cell = receiver->last_measured_px_per_cell;
  b.mean_pilot_snr_db = receiver->ema_pilot_snr_db;
  *out_beacon = b;
  return AIRGAP_OK;
}

airgap_status_t airgap_receiver_diagnostics(
    const airgap_receiver_t *receiver,
    airgap_receiver_diagnostics_t *out_diag) {
  if (receiver == nullptr || out_diag == nullptr ||
      receiver->magic != airgap::internal::kReceiverMagic) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  *out_diag = receiver->diag;
  return AIRGAP_OK;
}

} // extern "C"
