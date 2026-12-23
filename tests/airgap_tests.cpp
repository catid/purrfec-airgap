/*
 * purrfec-airgap (AIRGAP_1.0) — Unit, Hostile ABI, Cross-ISA Parity & Zero-Alloc Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap/airgap.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
static std::atomic<bool> g_forbid_alloc{false};
static std::atomic<size_t> g_hot_alloc_count{0};

extern "C" {
void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t s);
void *__real_realloc(void *p, size_t n);
void *__real_aligned_alloc(size_t a, size_t n);
int __real_posix_memalign(void **m, size_t a, size_t n);
void *__real__Znwm(size_t n);
void *__real__Znam(size_t n);

void *__wrap_malloc(size_t n) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real_malloc(n);
}
void *__wrap_calloc(size_t n, size_t s) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real_calloc(n, s);
}
void *__wrap_realloc(void *p, size_t n) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real_realloc(p, n);
}
void *__wrap_aligned_alloc(size_t a, size_t n) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real_aligned_alloc(a, n);
}
int __wrap_posix_memalign(void **m, size_t a, size_t n) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real_posix_memalign(m, a, n);
}
void *__wrap__Znwm(size_t n) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real__Znwm(n);
}
void *__wrap__Znam(size_t n) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real__Znam(n);
}
}
#endif

#define CHECK(cond)                                                               \
  do {                                                                            \
    if (!(cond)) {                                                                \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
      std::exit(1);                                                               \
    }                                                                             \
  } while (0)

namespace {

struct AlignedBuf {
  std::vector<uint8_t> raw;
  uint8_t *ptr = nullptr;
  size_t len = 0u;

  explicit AlignedBuf(size_t bytes) : raw(bytes + 128u, 0u), len(bytes) {
    const uintptr_t p = (reinterpret_cast<uintptr_t>(raw.data()) + 63u) & ~uintptr_t{63u};
    ptr = reinterpret_cast<uint8_t *>(p);
  }
  std::span<uint8_t> span() noexcept { return {ptr, len}; }
};

static uint64_t next_rng(uint64_t &s) noexcept {
  s += 0x9E3779B97F4A7C15ULL;
  uint64_t z = s;
  z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31u);
}

static void test_digests_and_eotf() {
  // Castagnoli CRC-32C standard check value for "123456789" == 0xE3069283
  const char *s = "123456789";
  CHECK(airgap_crc32c(0u, s, 9u) == 0xE3069283u);

  // FIPS 180-4 SHA-256 KAT for "abc"
  const uint8_t exp_abc[32] = {
      0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
      0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
      0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
      0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
  uint8_t dig[32] = {};
  CHECK(airgap_sha256("abc", 3u, dig) == AIRGAP_OK);
  CHECK(std::memcmp(dig, exp_abc, 32u) == 0);

  // IEC 61966-2-1 sRGB LUT monotonicity & boundary checks
  CHECK(airgap_srgb_encode_q12(-10) == 0u);
  CHECK(airgap_srgb_encode_q12(0) == 0u);
  CHECK(airgap_srgb_encode_q12(4095) == 255u);
  CHECK(airgap_srgb_encode_q12(5000) == 255u);
  uint8_t prev = 0u;
  for (int q = 0; q < 4096; ++q) {
    const uint8_t cur = airgap_srgb_encode_q12(q);
    CHECK(cur >= prev);
    prev = cur;
  }
  // L = 0.50 (q12 = 2048) -> sRGB ~ 188
  const uint8_t mid = airgap_srgb_encode_q12(2048);
  CHECK(mid >= 187u && mid <= 189u);
}

static void test_cross_isa_dsp_and_theorems() {
  const uint32_t mask = airgap_available_backends();
  CHECK((mask & (1u << AIRGAP_BACKEND_SCALAR)) != 0u);

  uint64_t rng = 0x4149524741503236ULL;
  for (int trial = 0; trial < 256; ++trial) {
    int16_t in_q12[64];
    for (int i = 0; i < 64; ++i) {
      // Include out-of-range values up to INT16_MIN..INT16_MAX to verify clamp parity
      in_q12[i] = static_cast<int16_t>(next_rng(rng) & 0xFFFFu);
    }
    int16_t ref_w[64] = {};
    CHECK(airgap_fwht8x8_q12(AIRGAP_BACKEND_SCALAR, in_q12, ref_w) == AIRGAP_OK);

    for (int b = AIRGAP_BACKEND_SCALAR + 1; b <= AIRGAP_BACKEND_WASM_SIMD128; ++b) {
      if (!airgap_backend_available(b)) {
        int16_t dummy[64];
        CHECK(airgap_fwht8x8_q12(b, in_q12, dummy) == AIRGAP_ERR_UNSUPPORTED_BACKEND);
        continue;
      }
      int16_t got_w[64] = {};
      CHECK(airgap_fwht8x8_q12(b, in_q12, got_w) == AIRGAP_OK);
      CHECK(std::memcmp(ref_w, got_w, sizeof(ref_w)) == 0);
    }
  }

  // Cross-ISA saturating MRC accumulate + glare erasure bitmask parity
  for (size_t count : {size_t{1}, size_t{7}, size_t{16}, size_t{63}, size_t{257}, size_t{4096}}) {
    std::vector<int16_t> acc_init(count), obs(count);
    std::vector<uint8_t> emask((count + 7u) / 8u);
    for (size_t i = 0; i < count; ++i) {
      acc_init[i] = static_cast<int16_t>(next_rng(rng) & 0xFFFFu);
      obs[i] = static_cast<int16_t>(next_rng(rng) & 0xFFFFu);
    }
    for (auto &eb : emask) eb = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    for (int use_mask = 0; use_mask < 2; ++use_mask) {
      std::vector<int16_t> ref_acc = acc_init;
      CHECK(airgap_mrc_accumulate_i16(
                AIRGAP_BACKEND_SCALAR, ref_acc.data(), obs.data(),
                use_mask ? emask.data() : nullptr, count) == AIRGAP_OK);
      for (size_t i = 0; i < count; ++i) {
        CHECK(ref_acc[i] != -32768);
      }
      for (int b = AIRGAP_BACKEND_SCALAR + 1; b <= AIRGAP_BACKEND_WASM_SIMD128; ++b) {
        if (!airgap_backend_available(b)) continue;
        std::vector<int16_t> got_acc = acc_init;
        CHECK(airgap_mrc_accumulate_i16(
                  b, got_acc.data(), obs.data(),
                  use_mask ? emask.data() : nullptr, count) == AIRGAP_OK);
        CHECK(ref_acc == got_acc);
      }
    }
  }

  // Verify Theorem 2 algebraically on 8x8 cells: u0 in V_{1,0}, u1 in V_{0,1}
  // Under quadratic nonlinearity Phi(z) = c0 + c1*z + c2*z^2, V_{1,0} and V_{0,1} have 0 c0/c2 cross-talk!
  double u0[64] = {}, u1[64] = {};
  for (int y = 0; y < 8; ++y) {
    for (int x = 0; x < 8; ++x) {
      // (4,0) in V_{1,0}: odd in x, even in y; (0,4) in V_{0,1}: even in x, odd in y
      const double wx = (x < 4) ? 1.0 : -1.0;
      const double wy = (y < 4) ? 1.0 : -1.0;
      u0[y * 8 + x] = 0.31 * wx;
      u1[y * 8 + x] = -0.27 * wy;
    }
  }
  int16_t lin_q12[64], quad_q12[64], w_lin[64], w_quad[64];
  for (int i = 0; i < 64; ++i) {
    const double z = 0.5 * u0[i] + 0.5 * u1[i];
    const double phi = 0.15 + 1.0 * z + 0.35 * z * z;
    // Scale by 8 so >> 3 inside fwht8x8_q12 has exact integer fidelity
    lin_q12[i]  = static_cast<int16_t>(std::lround(z * 400.0) * 8);
    quad_q12[i] = static_cast<int16_t>(std::lround(phi * 400.0) * 8);
  }
  CHECK(airgap_fwht8x8_q12(AIRGAP_BACKEND_AUTO, lin_q12, w_lin) == AIRGAP_OK);
  CHECK(airgap_fwht8x8_q12(AIRGAP_BACKEND_AUTO, quad_q12, w_quad) == AIRGAP_OK);
  // Mode (4,0) = offset 4 (V_{1,0}), Mode (0,4) = offset 32 (V_{0,1}) MUST match 100% identically!
  CHECK(w_lin[4] == w_quad[4]);
  CHECK(w_lin[32] == w_quad[32]);
  // Cross-product c2 * 2 * (0.5 u0) * (0.5 u1) lands exclusively in Mode (4,4) = offset 36 (V_{1,1})!
  CHECK(w_lin[36] == 0 && w_quad[36] != 0);
}

static void test_hostile_abi_contracts() {
  airgap_config_t cfg{};
  airgap_config_init(&cfg);
  CHECK(airgap_abi_version() == AIRGAP_ABI_VERSION);
  CHECK(std::strcmp(airgap_version_string(), "2.0.0") == 0);
  airgap_preset_info_t cinfo{};
  CHECK(airgap_preset_info(AIRGAP_PRESET_CONTINUOUS, &cinfo) == AIRGAP_OK);
  CHECK(cinfo.phase_count == 2u && cinfo.bits_per_cell == 4095u && cinfo.strip_count == 6u);

  size_t ws_bytes = 0u;
  CHECK(airgap_sender_workspace_size(nullptr, 100u, &ws_bytes) == AIRGAP_ERR_INVALID_ARG);
  CHECK(airgap_sender_workspace_size(&cfg, 100u, nullptr) == AIRGAP_ERR_INVALID_ARG);

  airgap_config_t bad = cfg;
  bad.abi_version = 99u;
  CHECK(airgap_sender_workspace_size(&bad, 100u, &ws_bytes) == AIRGAP_ERR_ABI_MISMATCH);
  CHECK(airgap_receiver_workspace_size(&bad, &ws_bytes) == AIRGAP_ERR_ABI_MISMATCH);

  bad = cfg;
  bad.struct_size = 12u;
  CHECK(airgap_sender_workspace_size(&bad, 100u, &ws_bytes) == AIRGAP_ERR_ABI_MISMATCH);

  bad = cfg;
  bad.modulation_depth = std::numeric_limits<double>::quiet_NaN();
  CHECK(airgap_sender_workspace_size(&bad, 100u, &ws_bytes) == AIRGAP_ERR_INVALID_ARG);

  bad = cfg;
  bad.preset = 99u;
  CHECK(airgap_sender_workspace_size(&bad, 100u, &ws_bytes) == AIRGAP_ERR_INVALID_ARG);

  CHECK(airgap_sender_workspace_size(&cfg, 1024u, &ws_bytes) == AIRGAP_OK);
  AlignedBuf ws(ws_bytes);
  uint8_t msg[64] = {1, 2, 3};
  airgap_sender_t *snd = nullptr;

  // Unaligned workspace (+1 byte) MUST fail closed with AIRGAP_ERR_UNALIGNED_WORKSPACE
  CHECK(airgap_sender_init(&cfg, msg, 64u, "a.bin", ws.ptr + 1, ws_bytes - 1u, &snd) ==
        AIRGAP_ERR_UNALIGNED_WORKSPACE);
  // 1 byte short MUST fail closed with AIRGAP_ERR_BUFFER_TOO_SMALL
  CHECK(airgap_sender_init(&cfg, msg, 64u, "a.bin", ws.ptr, ws_bytes - 1u, &snd) ==
        AIRGAP_ERR_BUFFER_TOO_SMALL);

  size_t rws_bytes = 0u;
  CHECK(airgap_receiver_workspace_size(&cfg, &rws_bytes) == AIRGAP_OK);
  AlignedBuf rws(rws_bytes);
  airgap_receiver_t *rcv = nullptr;
  CHECK(airgap_receiver_init(&cfg, rws.ptr + 8, rws_bytes - 8u, &rcv) ==
        AIRGAP_ERR_UNALIGNED_WORKSPACE);
  CHECK(airgap_receiver_init(&cfg, rws.ptr, rws_bytes - 1u, &rcv) ==
        AIRGAP_ERR_BUFFER_TOO_SMALL);
}

static void test_zero_alloc_end_to_end_presets() {
  struct Case {
    airgap_preset_t tx_preset;
    airgap_preset_t rx_init_preset; // Test auto-detection from BL CARACAL_FAR ID!
    airgap_pixel_format_t pixfmt;
    size_t payload_bytes;
    size_t extra_stride;
  };
  const Case cases[] = {
      {AIRGAP_PRESET_SAFE,       AIRGAP_PRESET_BALANCED, AIRGAP_PIXFMT_GRAY8, 0u,     19u},
      {AIRGAP_PRESET_SAFE,       AIRGAP_PRESET_BALANCED, AIRGAP_PIXFMT_RGB8,  6123u,  37u},
      {AIRGAP_PRESET_BALANCED,   AIRGAP_PRESET_SAFE,     AIRGAP_PIXFMT_RGBA8, 25000u, 64u},
      {AIRGAP_PRESET_TURBO,      AIRGAP_PRESET_BALANCED, AIRGAP_PIXFMT_BGRA8, 52000u, 13u},
      {AIRGAP_PRESET_CONTINUOUS, AIRGAP_PRESET_BALANCED, AIRGAP_PIXFMT_GRAY8, 0u,     11u},
      {AIRGAP_PRESET_CONTINUOUS, AIRGAP_PRESET_SAFE,     AIRGAP_PIXFMT_RGBA8, 32768u, 29u},
  };

  uint64_t rng = 0xC0FFEE2026ULL;
  for (const auto &tc : cases) {
    std::vector<uint8_t> payload(tc.payload_bytes);
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(tc.tx_preset, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 131072u;
    airgap_config_t rcfg = airgap::default_config(tc.rx_init_preset, AIRGAP_BACKEND_AUTO);
    rcfg.max_transfer_bytes = 131072u;

    size_t sws_bytes = 0u, rws_bytes = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_bytes) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_bytes) == AIRGAP_OK);

    AlignedBuf sws(sws_bytes), rws(rws_bytes);
    const size_t bpp = (tc.pixfmt == AIRGAP_PIXFMT_GRAY8) ? 1u : (tc.pixfmt == AIRGAP_PIXFMT_RGB8 ? 3u : 4u);
    const size_t stride = AIRGAP_DEFAULT_WIDTH * bpp + tc.extra_stride;
    std::vector<uint8_t> fb(stride * AIRGAP_DEFAULT_HEIGHT, 0u);
    std::vector<uint8_t> recovered(payload.size() + 16u, 0u);

#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
    g_hot_alloc_count.store(0);
    g_forbid_alloc.store(true);
#endif

    airgap::SenderView sender;
    airgap::ReceiverView receiver;
    CHECK(sender.init(scfg, payload, "cat.bin", sws.span()) == AIRGAP_OK);
    CHECK(receiver.init(rcfg, rws.span()) == AIRGAP_OK);

    airgap_status_t st = AIRGAP_NEED_MORE;
    airgap_frame_stats_t stats{};
    for (uint32_t f = 0u; f < 32u && st != AIRGAP_COMPLETE; ++f) {
      CHECK(sender.render_frame(f, tc.pixfmt, fb, stride) == AIRGAP_OK);
      st = receiver.ingest_frame(
          tc.pixfmt, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, stride, &stats);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      CHECK(stats.anchors_detected == 4u);
      CHECK(stats.detected_preset == static_cast<uint32_t>(tc.tx_preset));
      CHECK(stats.strips_vtc_rejected == 0u);
    }
    CHECK(st == AIRGAP_COMPLETE);

    airgap_manifest_t rman{};
    CHECK(receiver.manifest(rman) == AIRGAP_OK);
    CHECK(rman.file_bytes == payload.size());
    CHECK(std::strcmp(rman.filename, "cat.bin") == 0);

    size_t out_n = 0u;
    CHECK(receiver.copy_payload({recovered.data(), recovered.size()}, out_n) == AIRGAP_OK);

#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
    g_forbid_alloc.store(false);
    CHECK(g_hot_alloc_count.load() == 0u);
#endif

    CHECK(out_n == payload.size());
    if (out_n > 0u) {
      CHECK(std::memcmp(recovered.data(), payload.data(), out_n) == 0);
    }
  }
}


static void test_multi_grid_and_zero_alloc_beacon_handshake() {
  // 1. Verify airgap_grid_info across all 4 concrete grids + hostile bounds
  airgap_grid_info_t ginfo{};
  CHECK(airgap_grid_info(0u, &ginfo) == AIRGAP_ERR_INVALID_ARG);
  CHECK(airgap_grid_info(5u, &ginfo) == AIRGAP_ERR_INVALID_ARG);
  CHECK(airgap_grid_info(AIRGAP_GRID_DENSE_208X120, nullptr) == AIRGAP_ERR_INVALID_ARG);

  const uint32_t exp_cpx[4]    = {24u, 16u, 12u, 8u};
  const uint32_t exp_strips[4] = {1u,  2u,  4u,  8u};
  const uint32_t exp_apx[4]    = {180u, 150u, 135u, 120u};
  for (uint32_t g = 1u; g <= 4u; ++g) {
    CHECK(airgap_grid_info(g, &ginfo) == AIRGAP_OK);
    CHECK(ginfo.grid == g);
    CHECK(ginfo.cell_pixels == exp_cpx[g - 1u]);
    CHECK(ginfo.strip_count == exp_strips[g - 1u]);
    CHECK(ginfo.anchor_pixels == exp_apx[g - 1u]);
    CHECK(ginfo.data_cells_per_strip == AIRGAP_DATA_CELLS_PER_STRIP);
  }

  // 2. Round-trip every concrete grid (COARSE, WIDE, MED, DENSE) with auto-detection & zero hot-path allocs
  uint64_t rng = 0x4752494432303236ULL;
  std::vector<uint8_t> payload(6000u);
  for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

  for (uint32_t g = AIRGAP_GRID_COARSE_69X40; g <= AIRGAP_GRID_DENSE_208X120; ++g) {
    const airgap_preset_t tx_p = (g == AIRGAP_GRID_COARSE_69X40) ? AIRGAP_PRESET_SAFE : AIRGAP_PRESET_BALANCED;
    airgap_config_t scfg = airgap::default_config(tx_p, AIRGAP_BACKEND_AUTO, static_cast<airgap_grid_t>(g));
    scfg.max_transfer_bytes = 65536u;
    // Receiver starts with wrong preset & AUTO grid to verify BL CARACAL_FAR auto-detection!
    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_TURBO, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_transfer_bytes = 65536u;

    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws(rws_n);
    std::vector<uint8_t> frame(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> out(payload.size());

#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
    g_hot_alloc_count.store(0u);
    g_forbid_alloc.store(true);
#endif

    airgap::SenderView tx;
    airgap::ReceiverView rx;
    CHECK(tx.init(scfg, payload, "grid.bin", sws.span()) == AIRGAP_OK);
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    airgap_status_t st = AIRGAP_NEED_MORE;
    airgap_frame_stats_t fstats{};
    for (uint32_t f = 0u; f < 32u && st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx.render_frame(f, AIRGAP_PIXFMT_RGBA8, frame, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, frame.data(),
                           AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
                           AIRGAP_DEFAULT_WIDTH * 4u, &fstats);
      CHECK(fstats.detected_grid == g);
      CHECK(fstats.detected_preset == static_cast<uint32_t>(tx_p));
      CHECK(fstats.measured_px_per_cell > 0.0);
    }
    CHECK(st == AIRGAP_COMPLETE);
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());

#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
    g_forbid_alloc.store(false);
    CHECK(g_hot_alloc_count.load() == 0u);
#endif
    CHECK(std::memcmp(out.data(), payload.data(), out_n) == 0);
  }

  // 3. Zero-alloc Adaptive 2-Laptop Beacon Handshake (step UP with 2-beacon hysteresis, step DOWN immediately, auto-stop on ACK!)
  {
    std::vector<uint8_t> ada_payload(18000u);
    for (auto &b : ada_payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_SAFE, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_WIDE_104X60);
    scfg.flags = AIRGAP_FLAG_ADAPTIVE_STREAM;
    scfg.max_camera_width = 640u;
    scfg.max_camera_height = 360u;
    scfg.max_transfer_bytes = 65536u;

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_transfer_bytes = 65536u;

    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, ada_payload.size(), &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws(rws_n);

    std::vector<uint8_t> disp_rgba(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> beacon_rgba(640u * 360u * 4u);
    std::vector<uint8_t> out(ada_payload.size());

#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
    g_hot_alloc_count.store(0u);
    g_forbid_alloc.store(true);
#endif

    airgap::SenderView tx;
    airgap::ReceiverView rx;
    CHECK(tx.init(scfg, ada_payload, "adapt.bin", sws.span()) == AIRGAP_OK);
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    // Frame 0: emit in WIDE+Safe, receiver locks at 1:1 resolution & recommends DENSE+Turbo
    CHECK(tx.render_frame(0u, AIRGAP_PIXFMT_RGBA8, disp_rgba, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    airgap_frame_stats_t st0{};
    CHECK(rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, disp_rgba.data(),
                          AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
                          AIRGAP_DEFAULT_WIDTH * 4u, &st0) == AIRGAP_NEED_MORE);
    CHECK(st0.detected_grid == AIRGAP_GRID_WIDE_104X60);

    airgap_beacon_state_t bstate{};
    CHECK(rx.feedback(bstate) == AIRGAP_OK);
    CHECK(bstate.rx_locked == 1u && bstate.ack_done == 0u);
    CHECK(bstate.recommended_grid == AIRGAP_GRID_DENSE_208X120);
    CHECK(airgap_beacon_render(&bstate, AIRGAP_PIXFMT_RGBA8, 640u, 360u,
                               beacon_rgba.data(), 640u * 4u, beacon_rgba.size()) == AIRGAP_OK);

    // Beacon #1: upward hysteresis records pending candidate without stepping yet
    airgap_sender_feedback_result_t sres{};
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, beacon_rgba.data(), 640u, 360u, 640u * 4u, &sres) == AIRGAP_OK);
    CHECK(sres.beacon_detected == 1u && sres.grid_or_preset_changed == 0u);
    // Beacon #2: confirms upward step -> jumps to DENSE + recommended_preset!
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, beacon_rgba.data(), 640u, 360u, 640u * 4u, &sres) == AIRGAP_OK);
    CHECK(sres.beacon_detected == 1u && sres.grid_or_preset_changed == 1u);
    CHECK(sres.active_grid == AIRGAP_GRID_DENSE_208X120);

    // Inject synthetic downward beacon (COARSE + SAFE): MUST step down immediately in 1 beacon!
    airgap_beacon_state_t down_b = bstate;
    down_b.recommended_grid = AIRGAP_GRID_COARSE_69X40;
    down_b.recommended_preset = AIRGAP_PRESET_SAFE;
    CHECK(airgap_beacon_render(&down_b, AIRGAP_PIXFMT_RGBA8, 640u, 360u,
                               beacon_rgba.data(), 640u * 4u, beacon_rgba.size()) == AIRGAP_OK);
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, beacon_rgba.data(), 640u, 360u, 640u * 4u, &sres) == AIRGAP_OK);
    CHECK(sres.grid_or_preset_changed == 1u && sres.active_grid == AIRGAP_GRID_COARSE_69X40 &&
          sres.active_preset == AIRGAP_PRESET_SAFE);

    // Step back up to DENSE and complete the unified Wirehair V3 stream across mixed grids/presets!
    CHECK(airgap_beacon_render(&bstate, AIRGAP_PIXFMT_RGBA8, 640u, 360u,
                               beacon_rgba.data(), 640u * 4u, beacon_rgba.size()) == AIRGAP_OK);
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, beacon_rgba.data(), 640u, 360u, 640u * 4u, &sres) == AIRGAP_OK);
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, beacon_rgba.data(), 640u, 360u, 640u * 4u, &sres) == AIRGAP_OK);
    CHECK(sres.active_grid == AIRGAP_GRID_DENSE_208X120);

    airgap_status_t rx_st = AIRGAP_NEED_MORE;
    for (uint32_t f = 1u; f < 24u && rx_st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx.render_frame(f, AIRGAP_PIXFMT_RGBA8, disp_rgba, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      rx_st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, disp_rgba.data(),
                              AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
                              AIRGAP_DEFAULT_WIDTH * 4u, &st0);
    }
    CHECK(rx_st == AIRGAP_COMPLETE);

    // Wrong SHA-256 tag on ACK beacon MUST NOT trigger sender auto-stop!
    CHECK(rx.feedback(bstate) == AIRGAP_OK);
    CHECK(bstate.ack_done == 1u);
    airgap_beacon_state_t forged = bstate;
    forged.sha256_tag = (bstate.sha256_tag ^ 0x155u) & 0x3FFu;
    CHECK(airgap_beacon_render(&forged, AIRGAP_PIXFMT_RGBA8, 640u, 360u,
                               beacon_rgba.data(), 640u * 4u, beacon_rgba.size()) == AIRGAP_OK);
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, beacon_rgba.data(), 640u, 360u, 640u * 4u, &sres) == AIRGAP_OK);
    CHECK(sres.transfer_complete == 0u);

    // Genuine SHA-256 tag on ACK beacon MUST immediately return AIRGAP_COMPLETE!
    CHECK(airgap_beacon_render(&bstate, AIRGAP_PIXFMT_RGBA8, 640u, 360u,
                               beacon_rgba.data(), 640u * 4u, beacon_rgba.size()) == AIRGAP_OK);
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, beacon_rgba.data(), 640u, 360u, 640u * 4u, &sres) == AIRGAP_COMPLETE);
    CHECK(sres.transfer_complete == 1u);

    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == ada_payload.size());

#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
    g_forbid_alloc.store(false);
    CHECK(g_hot_alloc_count.load() == 0u);
#endif
    CHECK(std::memcmp(out.data(), ada_payload.data(), out_n) == 0);
  }
}

static void test_continuous_dpwtree_cross_isa_and_beacon() {
  uint64_t rng = 0x4450575452454539ULL;
  std::vector<uint8_t> payload(16384u);
  for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

  // Pre-render straddled 50/50 blended + noisy RGBA frames (`straddle = 1`: Odd 2k+1 blended with Even 2k+2)
  airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_SCALAR);
  scfg.flags = AIRGAP_FLAG_ENABLE_BEACON_RX;
  scfg.max_camera_width = 640u;
  scfg.max_camera_height = 360u;
  scfg.max_transfer_bytes = 65536u;

  size_t sws_n = 0u;
  CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
  AlignedBuf sws(sws_n);
  airgap::SenderView tx;
  CHECK(tx.init(scfg, payload, "dpw.bin", sws.span()) == AIRGAP_OK);

  const size_t fb_bytes = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u;
  constexpr uint32_t kPairs = 10u;
  std::vector<uint8_t> f_odd(fb_bytes), f_even(fb_bytes);
  std::vector<std::vector<uint8_t>> blended(kPairs, std::vector<uint8_t>(fb_bytes));
  for (uint32_t p = 0u; p < kPairs; ++p) {
    CHECK(tx.render_frame(p * 2u + 1u, AIRGAP_PIXFMT_RGBA8, f_odd, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(tx.render_frame(p * 2u + 2u, AIRGAP_PIXFMT_RGBA8, f_even, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    for (size_t i = 0u; i < fb_bytes; ++i) {
      if ((i & 3u) == 3u) {
        blended[p][i] = 255u;
      } else {
        const int n = static_cast<int>(next_rng(rng) % 5ULL) - 2;
        const int v = ((static_cast<int>(f_odd[i]) + static_cast<int>(f_even[i]) + 1) >> 1) + n;
        blended[p][i] = static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
      }
    }
  }

  // Run SCALAR reference receiver under zero-alloc guard and record per-frame stats
  airgap_config_t rcfg_ref = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_SCALAR);
  rcfg_ref.max_transfer_bytes = 65536u;
  size_t rws_n = 0u;
  CHECK(airgap_receiver_workspace_size(&rcfg_ref, &rws_n) == AIRGAP_OK);
  AlignedBuf rws_ref(rws_n);
  airgap::ReceiverView rx_ref;
  CHECK(rx_ref.init(rcfg_ref, rws_ref.span()) == AIRGAP_OK);

  std::vector<airgap_frame_stats_t> ref_stats(kPairs);
  std::vector<airgap_status_t> ref_status(kPairs, AIRGAP_NEED_MORE);
  uint32_t ref_used = 0u;

#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
  g_hot_alloc_count.store(0u);
  g_forbid_alloc.store(true);
#endif
  for (uint32_t p = 0u; p < kPairs; ++p) {
    ref_status[p] = rx_ref.ingest_frame(
        AIRGAP_PIXFMT_RGBA8, blended[p].data(),
        AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u, &ref_stats[p]);
    ref_used = p + 1u;
    CHECK(ref_stats[p].detected_preset == AIRGAP_PRESET_CONTINUOUS);
    if (ref_status[p] == AIRGAP_COMPLETE) break;
  }
  CHECK(ref_status[ref_used - 1u] == AIRGAP_COMPLETE);

  // Verify 2-laptop return-beacon ACK auto-stop with AIRGAP_PRESET_CONTINUOUS sender (`0` allocs!)
  airgap_beacon_state_t bstate{};
  CHECK(rx_ref.feedback(bstate) == AIRGAP_OK && bstate.ack_done == 1u);
#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
  g_forbid_alloc.store(false);
  CHECK(g_hot_alloc_count.load() == 0u);
#endif
  std::vector<uint8_t> bcn_rgba(640u * 360u * 4u);
#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
  g_hot_alloc_count.store(0u);
  g_forbid_alloc.store(true);
#endif
  CHECK(airgap_beacon_render(&bstate, AIRGAP_PIXFMT_RGBA8, 640u, 360u,
                             bcn_rgba.data(), 640u * 4u, bcn_rgba.size()) == AIRGAP_OK);
  airgap_sender_feedback_result_t sfb{};
  CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, bcn_rgba.data(), 640u, 360u, 640u * 4u, &sfb) == AIRGAP_COMPLETE);
  CHECK(sfb.transfer_complete == 1u);
#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
  g_forbid_alloc.store(false);
  CHECK(g_hot_alloc_count.load() == 0u);
#endif

  std::vector<uint8_t> ref_out(payload.size());
  size_t out_n = 0u;
  CHECK(rx_ref.copy_payload(ref_out, out_n) == AIRGAP_OK && out_n == payload.size());
  CHECK(std::memcmp(ref_out.data(), payload.data(), out_n) == 0);

  // Verify every available SIMD backend matches SCALAR bit-identically on every frame!
  for (int b = AIRGAP_BACKEND_SCALAR + 1; b <= AIRGAP_BACKEND_WASM_SIMD128; ++b) {
    if (!airgap_backend_available(b)) continue;
    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, static_cast<airgap_backend_t>(b));
    rcfg.max_transfer_bytes = 65536u;
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);
    for (uint32_t p = 0u; p < ref_used; ++p) {
      airgap_frame_stats_t st{};
      const airgap_status_t code = rx.ingest_frame(
          AIRGAP_PIXFMT_RGBA8, blended[p].data(),
          AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u, &st);
      CHECK(code == ref_status[p]);
      CHECK(st.strips_decoded_this_frame == ref_stats[p].strips_decoded_this_frame);
      CHECK(st.unique_blocks_collected == ref_stats[p].unique_blocks_collected);
    }
    std::vector<uint8_t> got_out(payload.size());
    size_t got_n = 0u;
    CHECK(rx.copy_payload(got_out, got_n) == AIRGAP_OK && got_n == payload.size());
    CHECK(got_out == ref_out);
  }
}

} // namespace

int main() {
  test_digests_and_eotf();
  test_cross_isa_dsp_and_theorems();
  test_hostile_abi_contracts();
  test_zero_alloc_end_to_end_presets();
  test_multi_grid_and_zero_alloc_beacon_handshake();
  test_continuous_dpwtree_cross_isa_and_beacon();
  std::printf("airgap_tests: ALL UNIT, CROSS-ISA, ABI & ZERO-ALLOC GATES PASSED (active=%s)\n",
              airgap_backend_name(airgap_active_backend(AIRGAP_BACKEND_AUTO)));
  return 0;
}
