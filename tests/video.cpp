// Exercise the private receiver paths without exporting test entry points.
#include "../src/airgap_continuous.cpp"
#include <airgap/airgap.hpp>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace airgap::internal;
#define CHECK(c)                                                                                   \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      std::fprintf(stderr, "%d %s\n", __LINE__, #c);                                               \
      std::abort();                                                                                \
    }                                                                                              \
  } while (0)

static void continuation() {
  UnitSlotI16 ring[4]{};
  auto &s = get_ring_slot_i16(ring, 0, 10);
  s.obs_count = 1;
  s.capture = UINT32_MAX;
  s.llr[0] = 42;
  expire_slots(ring, 0);
  CHECK(s.fseq == 10 && s.llr[0] == 42);
  CHECK(!stale_descriptor(true, s.decoded));
  CHECK(stale_descriptor(true, 1));
  expire_slots(ring, 1);
  CHECK(get_ring_slot_i16(ring, 0, 10).obs_count == 0);
  int8_t empty[224]{}, output[224]{};
  CHECK(!read_combined(empty, output));
}

static void cyclic_slots() {
  UnitSlotI16 coarse[4]{};
  UnitSlotI8 fine[2]{};
  for (uint32_t frame = 0; frame < 8193; ++frame) {
    expire_slots(coarse, frame);
    expire_slots(fine, frame);
    if (frame % 4096 == 0) {
      CHECK(!find_decoded_slot_i16(coarse, 0, 0) && !find_decoded_s2_slot(fine, 0, 0));
      auto &x = get_ring_slot_i16(coarse, 0, 0);
      auto &y = get_s2_ring_slot(fine, 0, 0);
      CHECK(!x.decoded && !y.decoded);
      x.decoded = y.decoded = 1;
      x.capture = y.capture = frame;
    } else if (frame % 4096 == 1) {
      CHECK(find_decoded_slot_i16(coarse, 0, 0) && find_decoded_s2_slot(fine, 0, 0));
    }
  }
}

static void straddling_tile() {
  ScanSplit split{4095, 0, 32.f, true};
  static ContinuousPersistent ps{};
  ps.H[0] = ps.H[4] = ps.H[8] = 1;
  uint8_t side[224]{};
  uint32_t epoch = 17;
  split.y = 1;
  CHECK(split_word(ps, 0, split, side, epoch) == 224 && epoch == 0);
  split.y = 63;
  CHECK(split_word(ps, 0, split, side, epoch) == 0 && epoch == 4095);
  split.y = 32;
  auto below = split_word(ps, 0, split, side, epoch);
  CHECK(below && below < 224 && epoch == 4095);
  CHECK(fine_epoch(split, 0) == 4095);
  CHECK(fine_epoch(split, 224) == 0);
  std::swap(split.top, split.bottom);
  CHECK(fine_epoch(split, 0) == 0 && fine_epoch(split, 224) == 4095);
}

static void clipped_taps() {
  static ContinuousTransientHdr tr{};
  static ContinuousPersistent ps{};
  ps.H[0] = ps.H[4] = ps.H[8] = 1;
  ps.H[2] = -22;
  ps.est_px_per_tile = 64;
  int8_t m[672];
  std::memset(m, 9, sizeof(m));
  uint16_t lin[72 * 72]{};
  integrate_fine(lin, 72, 72, tr, ps, 0, m);
  for (auto x : m)
    CHECK(x == 0);
}

static uint64_t pack_bootfar_half51(uint32_t raw_fb, uint32_t tx_seed, uint32_t full_fseq,
                                    uint8_t ep8, uint32_t dprof, uint8_t half_b) {
  uint8_t d13[13];
  airgap::inner::serialize_desc102(raw_fb, tx_seed, full_fseq & ~7u, ep8, dprof, d13);
  uint64_t d51 = 0ULL;
  const int base_bit = half_b ? 51 : 0;
  for (int b = 0; b < 51; ++b) {
    const int pos = base_bit + b;
    if ((d13[pos >> 3] >> (pos & 7)) & 1u) d51 |= (1ULL << b);
  }
  return d51;
}

static void bootfar_security_and_seed_pin() {
  auto arena = [](auto &v) { return std::span(v).subspan((-uintptr_t(v.data())) & 63); };
  auto rc = airgap::receiver_config();
  rc.session_seed = kDefaultSessionSeed;
  std::vector<uint8_t> rb(airgap::receiver_workspace_bytes(rc).value + 64);
  airgap::ReceiverView rx;
  CHECK(rx.init(rc, arena(rb)) == AIRGAP_OK);
  const uint32_t fb_a = AIRGAP_MANIFEST_WIRE_BYTES + 4096u;
  const uint32_t fb_b = AIRGAP_MANIFEST_WIRE_BYTES + 8192u;
  CHECK(!ensure_receiver_fountain(rx.raw(), continuous_fountain_block_bytes(fb_a), fb_a, 0x13572468u));

  // End-to-end rendered frame from foreign sender must not latch pinned receiver.
  constexpr int w = AIRGAP_DEFAULT_WIDTH, h = AIRGAP_DEFAULT_HEIGHT;
  uint8_t payload[512] = {3, 1, 4, 1, 5};
  auto sc_foreign = airgap::sender_config();
  sc_foreign.session_seed = 0x13572468u;
  std::vector<uint8_t> sa(airgap::sender_workspace_bytes(sc_foreign, sizeof(payload)).value + 64);
  airgap::SenderView tx_foreign;
  CHECK(tx_foreign.init(sc_foreign, payload, "foreign.bin", arena(sa)) == AIRGAP_OK);
  std::vector<uint8_t> frame(w * h);
  CHECK(tx_foreign.render_frame(0, airgap::canvas(AIRGAP_PIXFMT_GRAY8, frame, w)) == AIRGAP_OK);
  airgap_frame_stats_t st{};
  CHECK(rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, frame.data(), w, h, w), &st) == AIRGAP_NEED_MORE);
  CHECK(!rx.raw()->fountain_initialized && st.unique_blocks_collected == 0);

  // Matching sender (kDefaultSessionSeed) must latch cleanly.
  auto sc_match = airgap::sender_config();
  sc_match.session_seed = kDefaultSessionSeed;
  airgap::SenderView tx_match;
  CHECK(tx_match.init(sc_match, payload, "match.bin", arena(sa)) == AIRGAP_OK);
  CHECK(tx_match.render_frame(0, airgap::canvas(AIRGAP_PIXFMT_GRAY8, frame, w)) == AIRGAP_OK);
  CHECK(rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, frame.data(), w, h, w), &st) >= 0);
  CHECK(rx.raw()->fountain_initialized && rx.raw()->session_seed == kDefaultSessionSeed);

  // BootFar cross-sender half gating: pinned & latched receivers reject foreign halves.
  const uint32_t seed_a = 0x11223344u;
  const uint32_t seed_b = 0xAABBCCDDu;
  const uint64_t a0 = pack_bootfar_half51(fb_a, seed_a, 0u, 1u, 0u, 0u);
  const uint64_t a1 = pack_bootfar_half51(fb_a, seed_a, 0u, 1u, 0u, 1u);
  const uint64_t b0 = pack_bootfar_half51(fb_b, seed_b, 0u, 2u, 0u, 0u);
  const uint64_t b1 = pack_bootfar_half51(fb_b, seed_b, 0u, 2u, 0u, 1u);
  const uint64_t a1_bad_ep = pack_bootfar_half51(fb_a, seed_a, 0u, 9u, 0u, 1u);
  const uint64_t a1_bad_dp = pack_bootfar_half51(fb_a, seed_a, 0u, 1u, 1u, 1u);
  const uint64_t a0_bad_fb = pack_bootfar_half51(fb_b, seed_a, 0u, 1u, 0u, 0u);
  const uint64_t a1_bad_mk = (a1 & ~(0xFULL << 47u)) | (0x7ULL << 47u);

  rc.session_seed = seed_a;
  CHECK(rx.init(rc, arena(rb)) == AIRGAP_OK);
  CHECK(accept_bootfar_half_metadata(rx.raw(), 0u, a0));
  CHECK(accept_bootfar_half_metadata(rx.raw(), 1u, a1));
  CHECK(!accept_bootfar_half_metadata(rx.raw(), 0u, b0));
  CHECK(!accept_bootfar_half_metadata(rx.raw(), 1u, b1));
  CHECK(!accept_bootfar_half_metadata(rx.raw(), 1u, a1_bad_mk));

  CHECK(ensure_receiver_fountain(rx.raw(), continuous_fountain_block_bytes(fb_a), fb_a, seed_a));
  rx.raw()->has_latched_epoch = true;
  rx.raw()->latched_epoch = 1u;
  rx.raw()->has_latched_display_profile = true;
  rx.raw()->latched_display_profile = 0u;
  CHECK(accept_bootfar_half_metadata(rx.raw(), 0u, a0));
  CHECK(accept_bootfar_half_metadata(rx.raw(), 1u, a1));
  CHECK(!accept_bootfar_half_metadata(rx.raw(), 0u, a0_bad_fb));
  CHECK(!accept_bootfar_half_metadata(rx.raw(), 1u, a1_bad_ep));
  CHECK(!accept_bootfar_half_metadata(rx.raw(), 1u, a1_bad_dp));
}

static void formats() {
  const int w = 1664, h = 960;
  auto sc = airgap::sender_config();
  auto rc = airgap::receiver_config();
  alignas(8) uint8_t payload[512] = {9, 1, 6};
  std::vector<uint8_t> a(airgap::sender_workspace_bytes(sc, sizeof(payload)).value + 64);
  std::vector<uint8_t> b(airgap::receiver_workspace_bytes(rc).value + 64);
  auto arena = [](auto &v) { return std::span(v).subspan((-uintptr_t(v.data())) & 63); };
  airgap::SenderView tx;
  airgap::ReceiverView rx;
  auto sender_slot = [](void *p) { return reinterpret_cast<airgap_sender_t **>(p); };
  alignas(8) char name[16] = "sample";
  CHECK(airgap_sender_init(&sc, payload, sizeof(payload), name, arena(a).data(), arena(a).size(),
                           sender_slot(payload)) == AIRGAP_ERR_INVALID_ARG);
  CHECK(airgap_sender_init(&sc, payload, sizeof(payload), name, arena(a).data(), arena(a).size(),
                           sender_slot(name)) == AIRGAP_ERR_INVALID_ARG);
  CHECK(payload[0] == 9 && !std::strcmp(name, "sample"));
  CHECK(airgap_receiver_init(&rc, arena(b).data(), arena(b).size(),
                             reinterpret_cast<airgap_receiver_t **>(&rc)) ==
        AIRGAP_ERR_INVALID_ARG);
  CHECK(tx.init(sc, payload, "sample", arena(a)) == AIRGAP_OK);
  CHECK(rx.init(rc, arena(b)) == AIRGAP_OK);
  std::vector<uint8_t> ref(w * h);
  CHECK(tx.render_frame(0, airgap::canvas(0, ref, w)) == AIRGAP_OK);
  // An adjacent registered capture without a descriptor keeps its half.
  // Losing registration invalidates that half and retains the guard.
  auto *raw = rx.raw();
  auto &ps = *reinterpret_cast<ContinuousPersistent *>(raw->cont_persistent);
  raw->fountain_initialized = true;
  reset_continuous_receiver(raw);
  CHECK(ps.require_descriptor && !ps.prev_cam_w);
  ps.bootfar_ring[0].valid_mask = 1;
  ps.bootfar_ring[0].capture = raw->diag.frames_ingested;
  finish_optical_capture(raw, ps, true, false);
  CHECK(ps.require_descriptor && ps.bootfar_ring[0].valid_mask == 1);
  expire_observations(ps, raw->diag.frames_ingested + 1);
  CHECK(ps.bootfar_ring[0].valid_mask == 1);
  std::vector<uint8_t> blank(w * h, 255);
  auto empty = airgap::image(0, blank.data(), w, h, w);
  CHECK(rx.push_frame(empty, nullptr) == AIRGAP_NEED_MORE);
  CHECK(ps.require_descriptor && !ps.bootfar_ring[0].valid_mask && raw->unique_blocks == 0);
  CHECK(airgap_receiver_copy_payload(raw, payload, sizeof(payload),
                                     reinterpret_cast<size_t *>(payload)) ==
        AIRGAP_ERR_INVALID_ARG);
  CHECK(payload[0] == 9);
  CHECK(rx.reset() == AIRGAP_OK && !ps.require_descriptor);
  // Exercise the packed luma loop and its three-pixel tail on unaligned rows.
  constexpr int cw = 163, ch = 121, stride = cw * 4 + 3;
  std::vector<uint8_t> color(stride * ch);
  for (size_t i = 0; i < color.size(); ++i)
    color[i] = static_cast<uint8_t>(i * 73 + i / 5);
  for (auto format : {AIRGAP_PIXFMT_BGRA32, AIRGAP_PIXFMT_RGBA32}) {
    CHECK(rx.reset() == AIRGAP_OK);
    CHECK(rx.push_frame(airgap::image(format, color.data(), cw, ch, stride)) == AIRGAP_NEED_MORE);
    const auto &lut = kGamma22Tables.gamma22_to_q12;
    for (int y = 0; y < ch; ++y) {
      for (int x = 0; x < cw; ++x) {
        const auto *p = color.data() + y * stride + x * 4;
        const int expected = (lut[p[0]] + 2 * lut[p[1]] + lut[p[2]] + 2) / 4;
        CHECK(raw->lin_plane_q12[y * cw + x] == expected);
      }
    }
  }
  uint32_t units = 0;
  for (uint32_t f = 0; f <= 7; ++f) {
    unsigned channels = f == 0 || f >= 5 ? 1 : (f <= 2 ? 3 : 4);
    size_t pitch = w * channels + 3;
    std::vector<uint8_t> dst(pitch * h - 3), u, v;
    auto t = airgap::canvas(f, dst, pitch);
    if (f >= 5) {
      t.uv_stride_bytes = f == 7 ? w / 2 : w;
      t.uv_bytes = t.uv_stride_bytes * h / 2;
      u.resize(t.uv_bytes);
      t.uv_data = u.data();
      if (f == 7) {
        v.resize(u.size());
        t.v_stride_bytes = w / 2;
        t.v_data = v.data();
        t.v_bytes = v.size();
      }
    }
    --t.data_bytes;
    CHECK(tx.render_frame(0, t) == AIRGAP_ERR_BUFFER_TOO_SMALL);
    ++t.data_bytes;
    CHECK(tx.render_frame(0, t) == AIRGAP_OK);
    for (auto x : u)
      CHECK(x == 128);
    for (auto x : v)
      CHECK(x == 128);
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x)
        for (unsigned c = 0; c < channels; ++c)
          CHECK(dst[y * pitch + x * channels + c] == (c == 3 ? 255 : ref[y * w + x]));
    airgap_image_t image{
        f, w, h, 0, dst.data(), pitch, t.uv_data, t.uv_stride_bytes, t.v_data, t.v_stride_bytes};
    airgap_frame_meta_t gap{0, AIRGAP_FRAME_DISCONTINUITY, 0};
    airgap_frame_stats_t stats{};
    CHECK(rx.reset() == AIRGAP_OK);
    CHECK(rx.push_frame(image, &stats, &gap) >= 0);
    if (!f)
      units = stats.units_decoded_this_frame;
    CHECK(units && stats.units_decoded_this_frame == units);
  }
}

// A 1024-byte fountain packet needs all 128 slices. Dropping every outer
// tile can leave every packet incomplete even on pristine sender frames.
static void full_grid_progress() {
  constexpr int w = AIRGAP_DEFAULT_WIDTH, h = AIRGAP_DEFAULT_HEIGHT;
  auto sc = airgap::sender_config();
  sc.max_transfer_bytes = AIRGAP_MAX_TRANSFER_BYTES;
  sc.max_camera_width = w + 16;
  sc.max_camera_height = h + 16;
  auto rc = airgap::receiver_config(sc);
  std::vector<uint8_t> payload(sc.max_transfer_bytes, 17);
  std::vector<uint8_t> a(airgap::sender_workspace_bytes(sc, payload.size()).value + 64);
  std::vector<uint8_t> b(airgap::receiver_workspace_bytes(rc).value + 64);
  auto arena = [](auto &v) { return std::span(v).subspan((-uintptr_t(v.data())) & 63); };
  airgap::SenderView tx;
  airgap::ReceiverView rx;
  CHECK(tx.init(sc, payload, "max.bin", arena(a)) == AIRGAP_OK);
  CHECK(rx.init(rc, arena(b)) == AIRGAP_OK);
  std::vector<uint8_t> frame(w * h), padded((w + 16) * (h + 16), 24);
  CHECK(tx.render_frame(0x1ffff4u, airgap::canvas(AIRGAP_PIXFMT_GRAY8, frame, w)) == AIRGAP_OK);
  for (int y = 0; y < h; ++y)
    std::memcpy(padded.data() + (y + 8) * (w + 16) + 8, frame.data() + y * w, w);
  auto feed = [&](const uint8_t *data, int width, int height, int pitch) {
    airgap_frame_stats_t stats{};
    CHECK(rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, data, width, height, pitch), &stats)
          == AIRGAP_NEED_MORE);
    CHECK(stats.anchors_detected == AIRGAP_BULLSEYES_TOTAL);
    return stats;
  };
  const auto full = feed(frame.data(), w, h, w);
  CHECK(full.tiles_visible == AIRGAP_TILES_TOTAL && full.unique_blocks_collected > 0);
  CHECK(feed(frame.data(), w, h, w).unique_blocks_collected == full.unique_blocks_collected);
  CHECK(rx.reset() == AIRGAP_OK);
  CHECK(feed(padded.data(), w + 16, h + 16, w + 16).unique_blocks_collected == full.unique_blocks_collected);
  CHECK(rx.reset() == AIRGAP_OK);
  CHECK(feed(frame.data() + 8, w - 8, h, w).tiles_visible == AIRGAP_TILES_TOTAL - 15);
}

static void singular_tiles() {
  double H[9] = {1, 0, 20, 0, 1, 30, 0, 0, 1};
  CHECK(projectable_tile(H, 0, 0));
  H[8] = -1;
  CHECK(projectable_tile(H, 0, 0));
  for (double d : {0., 1e-9, -1e-9, double(NAN), double(INFINITY)}) {
    H[8] = d;
    CHECK(!projectable_tile(H, 0, 0));
    float x, y;
    project_disp_raw(H, 0, 0, x, y);
    CHECK(x < 0 && y < 0);
  }
  H[6] = 1;
  for (double pole : {0., 1., 32., 64.}) {
    H[8] = -pole;
    CHECK(!projectable_tile(H, 0, 0));
    CHECK(projectable_tile(H, 128, 0));
  }
}

static void r3_bilerp_4k_and_beacon_edge() {
  // Grok-R3 #1 P1 regression: float(w-1) - 1e-4f rounds to w-1 for w >= 2050,
  // causing r0[1] / r1 OOB reads on 4K images in both bilerp_q12_norm and sample_luma_bilerp.
  for (uint32_t dim : {2048u, 2049u, 2050u, 3840u}) {
    const uint32_t w = dim, h = (dim == 3840u) ? 2160u : dim;
    std::vector<uint16_t> lin(static_cast<size_t>(w) * h, 1024u);
    lin[static_cast<size_t>(h - 1u) * w + (w - 1u)] = 4096u;
    const float v_corner = bilerp_q12_norm(lin.data(), w, h, static_cast<float>(w - 1u), static_cast<float>(h - 1u));
    const float v_over   = bilerp_q12_norm(lin.data(), w, h, static_cast<float>(w + 50u), static_cast<float>(h + 50u));
    const float v_neg    = bilerp_q12_norm(lin.data(), w, h, -10.0f, -10.0f);
    const float v_nan    = bilerp_q12_norm(lin.data(), w, h, NAN, NAN);
    CHECK(v_corner >= 0.999f && v_corner <= 1.0001f);
    CHECK(v_over >= 0.999f && v_over <= 1.0001f);
    CHECK(v_neg == 0.25f && v_nan == 0.25f);
  }
  // Twin 4K beacon decoder edge test (exercises sample_luma_bilerp at 3840x2160)
  constexpr uint32_t bw = 3840u, bh = 2160u;
  std::vector<uint8_t> bimg(static_cast<size_t>(bw) * bh, 240u);
  airgap_beacon_state_t bstate{};
  bstate.rx_locked = 1u;
  bstate.ack_done = 1u;
  bstate.detected_display_profile = AIRGAP_DISPLAY_UNIVERSAL;
  bstate.sha256_tag = 0x5A3Cu;
  std::vector<uint8_t> card(480u * 240u);
  airgap_target_t card_target{
      AIRGAP_PIXFMT_GRAY8, 480, 240, 0u, card.data(), 480u, nullptr, 0u, nullptr, 0u, card.size(), 0u, 0u};
  CHECK(airgap_beacon_render(&bstate, &card_target) == AIRGAP_OK);
  // Place beacon card flush against bottom-right corner of 3840x2160 frame
  for (uint32_t y = 0; y < 240u; ++y) {
    std::memcpy(bimg.data() + static_cast<size_t>(bh - 240u + y) * bw + (bw - 480u),
                card.data() + static_cast<size_t>(y) * 480u, 480u);
  }
  BeaconBullseyeCand cands[kBeaconMaxCands]{};
  bool locked = false, done = false;
  uint32_t dprof = 99u, tag16 = 0u;
  CHECK(decode_return_beacon_luma(bimg.data(), bw, bh, cands, kBeaconMaxCands, locked, done, dprof, tag16));
  CHECK(locked && done && dprof == AIRGAP_DISPLAY_UNIVERSAL && tag16 == 0x5A3Cu);
}

static void r3_ilp32_pyramid_overflow() {
  // ILP32 & uint32_t wrap safety in phase1_pyramid_and_ring_bytes / continuous_rx_transient_bytes
  const size_t max_ok = phase1_pyramid_and_ring_bytes(8192u, 8192u);
  CHECK(max_ok > 2ULL * (4098ULL * 4098ULL + 2050ULL * 2050ULL + 1026ULL * 1026ULL));
  CHECK(continuous_rx_transient_bytes(8192u, 8192u) > max_ok);
  // max_w + 2u must never wrap in uint32_t, and ILP32 overflow must return 0u!
  const size_t huge_w = phase1_pyramid_and_ring_bytes(UINT32_MAX, 8192u);
  const size_t huge_wh = phase1_pyramid_and_ring_bytes(UINT32_MAX, UINT32_MAX);
  if constexpr (sizeof(size_t) == 4u) {
    CHECK(huge_w == 0u && huge_wh == 0u);
    CHECK(continuous_rx_transient_bytes(UINT32_MAX, UINT32_MAX) == 0u);
  } else {
    CHECK(huge_w > 32ULL * (static_cast<uint64_t>(UINT32_MAX) + 2ULL) * sizeof(uint32_t));
    CHECK(huge_wh > huge_w);
  }
}

static void r3_large_block_stage_associativity_and_high_pid_full() {
  auto arena = [](auto &v) { return std::span(v).subspan((-uintptr_t(v.data())) & 63); };
  // 1. LargeBlockStage 64-slot 8-way LRU regression (Grok-R3 #7):
  //    With bsz = 32 (4 slices/packet), interleave slices of wh_pid = 0, 32, 64, 96, 128
  //    (all colliding mod 32) and verify zero thrashing!
  auto rc = airgap::receiver_config();
  rc.max_transfer_bytes = 262144u * 4u; // triggers large_cont (LargeBlockStage allocated)
  std::vector<uint8_t> rws(airgap::receiver_workspace_bytes(rc).value + 64u);
  airgap::ReceiverView rx;
  CHECK(rx.init(rc, arena(rws)) == AIRGAP_OK);

  const uint32_t raw_fb = AIRGAP_MANIFEST_WIRE_BYTES + 600000u; // > 32776*16 -> bsz = 32 B
  const uint32_t bsz = continuous_fountain_block_bytes(raw_fb);
  CHECK(bsz == 32u);
  CHECK(ensure_receiver_fountain(rx.raw(), bsz, raw_fb, 0x55AA1234u));

  auto &ps = *reinterpret_cast<ContinuousPersistent *>(rx.raw()->cont_persistent);
  auto *large_stage = reinterpret_cast<LargeBlockStage *>(
      reinterpret_cast<uint8_t *>(&ps) + align_up_64(sizeof(ContinuousPersistent)));
  auto stage_slice = [&](uint32_t slice_pid, const uint8_t pay8[8]) {
    const uint32_t wh_pid = slice_pid >> 2u;
    const uint32_t sl_idx = slice_pid & 3u;
    const uint32_t set_base = (wh_pid & (kLargeStageSets - 1u)) * kLargeStageWays;
    uint32_t pick = set_base;
    bool found = false, has_empty = false;
    uint32_t best_age = 0u;
    const uint32_t tick = ++ps.large_stage_tick;
    for (uint32_t way = 0u; way < kLargeStageWays; ++way) {
      const uint32_t idx = set_base + way;
      const LargeBlockStage &cand = large_stage[idx];
      const bool empty = (cand.lo_mask == 0ULL && cand.hi_mask == 0ULL);
      if (!empty && cand.wh_pkt_id == wh_pid) { pick = idx; found = true; break; }
      if (empty) { if (!has_empty) { pick = idx; has_empty = true; } }
      else if (!has_empty) {
        const uint32_t age = tick - cand.last_touch;
        if (way == 0u || age > best_age) { best_age = age; pick = idx; }
      }
    }
    LargeBlockStage &st = large_stage[pick];
    if (!found) { st.wh_pkt_id = wh_pid; st.lo_mask = 0ULL; st.hi_mask = 0ULL; }
    st.last_touch = tick;
    std::memcpy(st.data + sl_idx * 8u, pay8, 8u);
    st.lo_mask |= (uint64_t{1} << sl_idx);
    if (st.lo_mask == 0xFULL) {
      st.lo_mask = 0ULL;
      CHECK(push_verified_fountain_packets(rx.raw(), wh_pid, 1u, st.data));
    }
  };
  const uint32_t colliding_pids[5] = {0u, 32u, 64u, 96u, 128u};
  uint8_t slice_buf[8];
  for (uint32_t sl = 0u; sl < 4u; ++sl) {
    for (uint32_t pid : colliding_pids) {
      std::memset(slice_buf, static_cast<int>((pid + sl) & 0xFFu), 8u);
      stage_slice(pid * 4u + sl, slice_buf);
    }
  }
  CHECK(rx.raw()->unique_blocks == 5u && !rx.raw()->corrupt_payload);

  // 2. High-PID seen-hash table full regression (Grok-R3 #4):
  //    Fill every slot in completed_payload hash table with superseded high IDs >= 262144,
  //    then push another high ID -> must drop cleanly WITHOUT setting corrupt_payload!
  const uint32_t hslots = 2u * (rx.raw()->total_blocks + 64u);
  for (uint32_t i = 0u; i < hslots; ++i) {
    const uint32_t dummy_id = 300000u + i;
    std::memcpy(rx.raw()->completed_payload + sizeof(uint32_t) * i, &dummy_id, sizeof(dummy_id));
  }
  uint8_t pkt32[32] = {};
  CHECK(push_verified_fountain_packets(rx.raw(), 900000u, 1u, pkt32));
  CHECK(!rx.raw()->corrupt_payload && rx.raw()->unique_blocks == 5u);
}

static void r3_integrate_fine_oracle_and_slice_bound() {
  // Verify integrate_fine with tile-invariant mesh hoisting matches naive project_disp_mesh +
  // 4x bilerp_q12_norm oracle bit-for-bit across all boundary & interior tiles.
  static ContinuousTransientHdr tr{};
  static ContinuousPersistent ps{};
  ps.H[0] = 1.0; ps.H[1] = 0.002; ps.H[2] = 4.5;
  ps.H[3] = -0.002; ps.H[4] = 1.0; ps.H[5] = 3.5;
  ps.H[6] = 1e-6; ps.H[7] = -1e-6; ps.H[8] = 1.0;
  ps.est_px_per_tile = 64.0f;
  for (uint32_t i = 0; i < kNumHubs; ++i) {
    ps.hub_res_dx[i] = 0.25f * std::sin(static_cast<float>(i * 3u + 1u));
    ps.hub_res_dy[i] = -0.20f * std::cos(static_cast<float>(i * 5u + 2u));
  }
  std::vector<uint16_t> lin(1664u * 960u);
  for (size_t i = 0; i < lin.size(); ++i) lin[i] = static_cast<uint16_t>((i * 257u + 13u) & 4095u);

  const uint32_t tiles[] = {0u, 1u, 2u, 24u, 25u, 26u, 52u, 13u * 26u, 14u * 26u + 25u};
  for (uint32_t t : tiles) {
    tr.tile_lblack[t] = 0.05f;
    tr.tile_lwhite[t] = 0.95f;
    int8_t m_opt[672], m_ref[672];
    std::memset(m_opt, 11, sizeof(m_opt));
    std::memset(m_ref, 11, sizeof(m_ref));

    // Naive oracle
    const unsigned qx = t & 1u, ty = t / kTilesX, qy = ty < 14u ? ty & 1u : 1u;
    const float amp = std::max(0.02f, 0.5f * (tr.tile_lwhite[t] - tr.tile_lblack[t]));
    const float delta = std::min(1.f, ps.est_px_per_tile * (0.44f / 64));
    for (unsigned i = 0; i < 224; ++i) {
      const float x = 64 * (t % kTilesX) + 8 * kLatticeTables.data_cell_cx[qy][qx][i / 4] + 4 * (i & 1u) + 1;
      const float y = 64 * ty + 8 * kLatticeTables.data_cell_cy[qy][qx][i / 4] + 2 * (i & 2u) + 1;
      float v[4];
      bool valid = true;
      for (unsigned j = 0; j < 4; ++j) {
        float a, b;
        project_disp_mesh(ps.H, ps.hub_res_dx, ps.hub_res_dy, x + 2 * (j & 1u), y + (j & 2u), a, b);
        if (!(a >= 1 && b >= 1 && a < 1664 - 2.f && b < 960 - 2.f)) { valid = false; break; }
        v[j] = bilerp_q12_norm(lin.data(), 1664u, 960u, a - delta, b - delta) +
               bilerp_q12_norm(lin.data(), 1664u, 960u, a + delta, b - delta) +
               bilerp_q12_norm(lin.data(), 1664u, 960u, a - delta, b + delta) +
               bilerp_q12_norm(lin.data(), 1664u, 960u, a + delta, b + delta);
      }
      if (!valid) { m_ref[3 * i] = m_ref[3 * i + 1] = m_ref[3 * i + 2] = 0; continue; }
      auto quant = [amp](float s) { return static_cast<int8_t>(std::clamp(fast_round_i32(s * (16.f / amp)), -127, 127)); };
      m_ref[3 * i] = quant(v[0] + v[1] - v[2] - v[3]);
      m_ref[3 * i + 1] = quant(v[0] - v[1] + v[2] - v[3]);
      m_ref[3 * i + 2] = quant(v[0] - v[1] - v[2] + v[3]);
    }

    integrate_fine(lin.data(), 1664u, 960u, tr, ps, t, m_opt);
    CHECK(std::memcmp(m_opt, m_ref, sizeof(m_opt)) == 0);
  }

  // Verify alloc_slice_pid0 never reaches kMaxSlicePktId across all profiles/shells/fseq21
  for (uint32_t dp = 0u; dp <= 1u; ++dp) {
    for (uint32_t f = 0x1FFFF8u; f <= 0x1FFFFFu; ++f) {
      for (uint32_t u = 0u; u < 780u; ++u) {
        const uint32_t pid0 = airgap::inner::alloc_slice_pid0(f, 2u, u, 2u, dp);
        CHECK(pid0 + 2u <= airgap::inner::kMaxSlicePktId);
      }
    }
  }
}

int main() {
  singular_tiles();
  full_grid_progress();
  continuation();
  cyclic_slots();
  straddling_tile();
  clipped_taps();
  formats();
  bootfar_security_and_seed_pin();
  r3_bilerp_4k_and_beacon_edge();
  r3_ilp32_pyramid_overflow();
  r3_large_block_stage_associativity_and_high_pid_full();
  r3_integrate_fine_oracle_and_slice_bound();
}
