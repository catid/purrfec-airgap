/*
 * purrfec-airgap (AIRGAP_1.0) — Unit, Hostile ABI, Cross-ISA Parity & Zero-Alloc Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap/airgap.hpp"

#include <algorithm>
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
#if UINTPTR_MAX > 0xFFFFFFFFu
void *__real__Znwm(size_t n);
void *__real__Znam(size_t n);
#else
void *__real__Znwj(size_t n);
void *__real__Znaj(size_t n);
#endif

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
#if UINTPTR_MAX > 0xFFFFFFFFu
void *__wrap__Znwm(size_t n) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real__Znwm(n);
}
void *__wrap__Znam(size_t n) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real__Znam(n);
}
#else
void *__wrap__Znwj(size_t n) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real__Znwj(n);
}
void *__wrap__Znaj(size_t n) {
  if (g_forbid_alloc.load(std::memory_order_relaxed)) g_hot_alloc_count.fetch_add(1);
  return __real__Znaj(n);
}
#endif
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
  CHECK(cfg.preset == AIRGAP_PRESET_CONTINUOUS);
  CHECK(airgap::default_config().preset == AIRGAP_PRESET_CONTINUOUS);
  CHECK(airgap_abi_version() == AIRGAP_ABI_VERSION);
  CHECK(std::strcmp(airgap_version_string(), "3.0.0") == 0);
  airgap_preset_info_t cinfo{};
  CHECK(airgap_preset_info(AIRGAP_PRESET_CONTINUOUS, &cinfo) == AIRGAP_OK);
  CHECK(cinfo.phase_count == 2u && cinfo.bits_per_cell == 618u && cinfo.strip_count == 1069u && cinfo.strip_payload_bytes == 8u && cinfo.frame_payload_bytes == 8552u);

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

  uint8_t msg[64] = {1, 2, 3};
  CHECK(airgap_sender_workspace_size(&cfg, sizeof(msg), &ws_bytes) == AIRGAP_OK);
  AlignedBuf ws(ws_bytes);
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
      CHECK(stats.anchors_detected == ((tc.tx_preset == AIRGAP_PRESET_CONTINUOUS) ? 91u : 4u));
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


// Helper: sRGB -> linear Q12 -> gain/offset -> sRGB LUT for bright laptop auto-exposure simulation
static void build_bright_autoexp_lut(double gain, double lift_q12, uint8_t out_lut[256]) noexcept {
  for (int i = 0; i < 256; ++i) {
    const double s = static_cast<double>(i) / 255.0;
    const double L = (s <= 0.04045) ? (s / 12.92) : std::pow((s + 0.055) / 1.055, 2.4);
    const int32_t q12 = static_cast<int32_t>(std::lround(L * 4096.0 * gain + lift_q12));
    out_lut[i] = airgap_srgb_encode_q12(q12);
  }
}

// Helper: Project 1664x960 RGBA display into an arbitrary portrait/landscape camera buffer with area/bilinear sampling
static void project_display_into_camera(
    const uint8_t *disp_rgba,
    uint32_t disp_w,
    uint32_t disp_h,
    uint8_t *cam_rgba,
    uint32_t cam_w,
    uint32_t cam_h,
    uint32_t dst_x0,
    uint32_t dst_y0,
    uint32_t dst_w,
    uint32_t dst_h,
    bool rotate90_cw,
    const uint8_t *autoexp_lut,
    uint8_t bg_dn = 18u) noexcept {
  const size_t cam_px = static_cast<size_t>(cam_w) * static_cast<size_t>(cam_h);
  for (size_t i = 0u; i < cam_px; ++i) {
    cam_rgba[i * 4u + 0u] = bg_dn;
    cam_rgba[i * 4u + 1u] = bg_dn;
    cam_rgba[i * 4u + 2u] = bg_dn;
    cam_rgba[i * 4u + 3u] = 255u;
  }

  for (uint32_t dy = 0u; dy < dst_h; ++dy) {
    const uint32_t cy = dst_y0 + dy;
    if (cy >= cam_h) continue;
    for (uint32_t dx = 0u; dx < dst_w; ++dx) {
      const uint32_t cx = dst_x0 + dx;
      if (cx >= cam_w) continue;

      double sx0 = 0.0, sx1 = 0.0, sy0 = 0.0, sy1 = 0.0;
      if (!rotate90_cw) {
        sx0 = (static_cast<double>(dx) * static_cast<double>(disp_w)) / static_cast<double>(dst_w);
        sx1 = (static_cast<double>(dx + 1u) * static_cast<double>(disp_w)) / static_cast<double>(dst_w);
        sy0 = (static_cast<double>(dy) * static_cast<double>(disp_h)) / static_cast<double>(dst_h);
        sy1 = (static_cast<double>(dy + 1u) * static_cast<double>(disp_h)) / static_cast<double>(dst_h);
      } else {
        // 90 deg CW: display x maps along camera +y (dy), display y maps along camera -x (dst_w - 1 - dx)
        sx0 = (static_cast<double>(dy) * static_cast<double>(disp_w)) / static_cast<double>(dst_h);
        sx1 = (static_cast<double>(dy + 1u) * static_cast<double>(disp_w)) / static_cast<double>(dst_h);
        sy0 = (static_cast<double>(dst_w - 1u - dx) * static_cast<double>(disp_h)) / static_cast<double>(dst_w);
        sy1 = (static_cast<double>(dst_w - dx) * static_cast<double>(disp_h)) / static_cast<double>(dst_w);
      }

      const uint32_t ix0 = static_cast<uint32_t>(std::max(0.0, std::floor(sx0)));
      const uint32_t ix1 = std::min(disp_w, static_cast<uint32_t>(std::ceil(sx1)));
      const uint32_t iy0 = static_cast<uint32_t>(std::max(0.0, std::floor(sy0)));
      const uint32_t iy1 = std::min(disp_h, static_cast<uint32_t>(std::ceil(sy1)));

      double r_acc = 0.0, g_acc = 0.0, b_acc = 0.0, w_acc = 0.0;
      for (uint32_t sy = iy0; sy < iy1; ++sy) {
        const double wy = std::min(sy1, static_cast<double>(sy + 1u)) - std::max(sy0, static_cast<double>(sy));
        if (wy <= 0.0) continue;
        for (uint32_t sx = ix0; sx < ix1; ++sx) {
          const double wx = std::min(sx1, static_cast<double>(sx + 1u)) - std::max(sx0, static_cast<double>(sx));
          if (wx <= 0.0) continue;
          const double w = wx * wy;
          const uint8_t *sp = disp_rgba + (static_cast<size_t>(sy) * disp_w + sx) * 4u;
          r_acc += w * static_cast<double>(sp[0]);
          g_acc += w * static_cast<double>(sp[1]);
          b_acc += w * static_cast<double>(sp[2]);
          w_acc += w;
        }
      }
      uint8_t r8 = (w_acc > 0.0) ? static_cast<uint8_t>(std::clamp(std::lround(r_acc / w_acc), 0L, 255L)) : bg_dn;
      uint8_t g8 = (w_acc > 0.0) ? static_cast<uint8_t>(std::clamp(std::lround(g_acc / w_acc), 0L, 255L)) : bg_dn;
      uint8_t b8 = (w_acc > 0.0) ? static_cast<uint8_t>(std::clamp(std::lround(b_acc / w_acc), 0L, 255L)) : bg_dn;
      if (autoexp_lut != nullptr) {
        r8 = autoexp_lut[r8];
        g8 = autoexp_lut[g8];
        b8 = autoexp_lut[b8];
      }
      uint8_t *dp = cam_rgba + (static_cast<size_t>(cy) * cam_w + cx) * 4u;
      dp[0] = r8;
      dp[1] = g8;
      dp[2] = b8;
      dp[3] = 255u;
    }
  }
}

static void blend_frames_srgb(
    const uint8_t *f0, const uint8_t *f1, size_t nbytes, int w0_q8, uint8_t *out) noexcept {
  // Physical CMOS shutter exposure blends linear photon luminance across the shutter interval!
  int32_t srgb_to_q12[256];
  for (int i = 0; i < 256; ++i) {
    const double s = static_cast<double>(i) / 255.0;
    const double L = (s <= 0.04045) ? (s / 12.92) : std::pow((s + 0.055) / 1.055, 2.4);
    srgb_to_q12[i] = static_cast<int32_t>(std::lround(L * 4096.0));
  }
  const int w1_q8 = 256 - w0_q8;
  for (size_t i = 0u; i < nbytes; ++i) {
    if ((i & 3u) == 3u) {
      out[i] = 255u;
    } else {
      const int32_t q_mix = (w0_q8 * srgb_to_q12[f0[i]] + w1_q8 * srgb_to_q12[f1[i]] + 128) >> 8;
      out[i] = airgap_srgb_encode_q12(q_mix);
    }
  }
}

static void test_r3_live_iphone_portrait_coldjoin_30fps_bright_autoexp() {
  uint64_t rng = 0x4950484F4E453236ULL;
  std::vector<uint8_t> payload(8192u);
  for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

  // Use legal high-contrast modulation_depth = 0.46 ([R4-AIR-P1-01]) + Continuous DPW-Tree
  airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
  scfg.max_transfer_bytes = 65536u;
  scfg.modulation_depth = 0.46;

  size_t sws_n = 0u;
  CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
  AlignedBuf sws(sws_n);
  airgap::SenderView tx;
  CHECK(tx.init(scfg, payload, "iphone.bin", sws.span()) == AIRGAP_OK);

  // Portrait iPhone receiver: 1080x1920 camera frame inside 1920x1920 max_camera cap (#4835 item 1)
  constexpr uint32_t kCamW = 1080u;
  constexpr uint32_t kCamH = 1920u;
  airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
  rcfg.max_camera_width = 1920u;
  rcfg.max_camera_height = 1920u;
  rcfg.max_transfer_bytes = 65536u;

  size_t rws_n = 0u;
  CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
  AlignedBuf rws(rws_n);
  airgap::ReceiverView rx;
  CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

  uint8_t bright_lut[256];
  // +15% bright laptop auto-exposure + ambient lift: pushes bright staircase & peaks into 252..255 DN!
  build_bright_autoexp_lut(1.15, 72.0, bright_lut);
  CHECK(bright_lut[245] >= 252u && bright_lut[255] == 255u);

  const size_t disp_bytes = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u;
  std::vector<uint8_t> f_a(disp_bytes), f_b(disp_bytes), f_mix(disp_bytes);
  std::vector<uint8_t> cam_portrait(static_cast<size_t>(kCamW) * kCamH * 4u);

  // Verify [R4-AIR-P1-01]: inside super-cell payload tiles (e.g. y in [224..736], x in [224..1440]),
  // modulated Continuous pixels at depth=0.46 stay strictly below kGlareThresholdDn (254)!
  CHECK(tx.render_frame(600u, AIRGAP_PIXFMT_RGBA8, f_a, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
  for (uint32_t y = 256u; y < 704u; ++y) {
    for (uint32_t x = 256u; x < 1408u; ++x) {
      const uint8_t v = f_a[(static_cast<size_t>(y) * AIRGAP_DEFAULT_WIDTH + x) * 4u];
      CHECK(v <= 253u);
    }
  }

  // Sub-case 1: Portrait 1080x1920 viewing letterboxed 998x576 laptop screen, cold-join at frame_seq = 600 (> 8.53 s!),
  // 30 FPS 50/50 exposure blend, +15% bright auto-exposure, PLUS 300-frame (>32-pair) mid-transfer dropout jump to 920!
  {
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t step = 0u; step < 32u && st != AIRGAP_COMPLETE; ++step) {
      // After 2 pairs (partial MRC/fountain progress), jump +320 frames to 920+ to verify >32-pair dropout MRC flush!
      const uint32_t base_f = (step < 2u) ? (600u + step * 2u) : (920u + (step - 2u) * 2u);
      CHECK(tx.render_frame(base_f, AIRGAP_PIXFMT_RGBA8, f_a, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      CHECK(tx.render_frame(base_f + 1u, AIRGAP_PIXFMT_RGBA8, f_b, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      blend_frames_srgb(f_a.data(), f_b.data(), disp_bytes, 128, f_mix.data());
      project_display_into_camera(
          f_mix.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          cam_portrait.data(), kCamW, kCamH,
          41u, 672u, 998u, 576u, /*rotate90_cw=*/false, bright_lut);

      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam_portrait.data(), kCamW, kCamH, kCamW * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      CHECK(fst.detected_preset == AIRGAP_PRESET_CONTINUOUS);
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }

  // Sub-case 2: 30 FPS asymmetric 75/25 exposure blend with ZERO LCD lag ([R4-AIR-P2-01]) + cold-join at frame_seq = 1200
  {
    CHECK(rx.reset() == AIRGAP_OK);
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t step = 0u; step < 32u && st != AIRGAP_COMPLETE; ++step) {
      const uint32_t base_f = 1200u + step * 2u;
      CHECK(tx.render_frame(base_f, AIRGAP_PIXFMT_RGBA8, f_a, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      CHECK(tx.render_frame(base_f + 1u, AIRGAP_PIXFMT_RGBA8, f_b, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      blend_frames_srgb(f_a.data(), f_b.data(), disp_bytes, 192 /* 75% */, f_mix.data());
      project_display_into_camera(
          f_mix.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          cam_portrait.data(), kCamW, kCamH,
          41u, 672u, 998u, 576u, /*rotate90_cw=*/false, bright_lut);

      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam_portrait.data(), kCamW, kCamH, kCamW * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      CHECK(fst.estimated_ghost_beta < 0.05);
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }

  // Sub-case 3: 30 FPS short-shutter phase=0-only subsampling (every odd frame skipped!) + 90-deg rotated portrait camera
  {
    CHECK(rx.reset() == AIRGAP_OK);
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t step = 0u; step < 32u && st != AIRGAP_COMPLETE; ++step) {
      const uint32_t even_f = 2048u + step * 2u; // strictly even phase=0 frames (> 34 seconds cold-join!)
      CHECK(tx.render_frame(even_f, AIRGAP_PIXFMT_RGBA8, f_a, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      uint8_t rot_bright_lut[256];
      build_bright_autoexp_lut(1.15, 72.0, rot_bright_lut);
      CHECK(rot_bright_lut[245] >= 252u && rot_bright_lut[255] == 255u);
      project_display_into_camera(
          f_a.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          cam_portrait.data(), kCamW, kCamH,
          108u, 211u, 864u, 1498u, /*rotate90_cw=*/true, rot_bright_lut);

      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam_portrait.data(), kCamW, kCamH, kCamW * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      CHECK(fst.detected_preset == AIRGAP_PRESET_CONTINUOUS);
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }
}

static void mask_rect_rgba(
    uint8_t *rgba, uint32_t w, uint32_t h, uint32_t x0, uint32_t y0, uint32_t rw, uint32_t rh, uint8_t dn) noexcept {
  for (uint32_t y = y0; y < std::min(h, y0 + rh); ++y) {
    for (uint32_t x = x0; x < std::min(w, x0 + rw); ++x) {
      uint8_t *p = rgba + (static_cast<size_t>(y) * w + x) * 4u;
      p[0] = p[1] = p[2] = dn;
      p[3] = 255u;
    }
  }
}

static void test_r3_continuous_dirty_arena_large_payload_and_occluded_anchors() {
  uint64_t rng = 0x4449525459353132ULL;

  // 1. B-BUG-P1-07: 0x80-poisoned sender arena + back-to-back file_A -> file_B same-arena reuse
  {
    std::vector<uint8_t> file_a(4096u), file_b(5000u);
    for (auto &b : file_a) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);
    for (auto &b : file_b) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_SCALAR);
    scfg.max_transfer_bytes = 32768u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, file_b.size(), &sws_n) == AIRGAP_OK);

    AlignedBuf ws_clean(sws_n), ws_dirty(sws_n);
    std::memset(ws_dirty.ptr, 0x80, sws_n);

    const size_t fb_bytes = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u;
    std::vector<uint8_t> fb_clean(fb_bytes), fb_dirty(fb_bytes);

    airgap::SenderView tx_clean, tx_dirty;
    CHECK(tx_clean.init(scfg, file_a, "a.bin", ws_clean.span()) == AIRGAP_OK);
    CHECK(tx_dirty.init(scfg, file_a, "a.bin", ws_dirty.span()) == AIRGAP_OK);
    CHECK(tx_clean.render_frame(0u, AIRGAP_PIXFMT_RGBA8, fb_clean, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(tx_dirty.render_frame(0u, AIRGAP_PIXFMT_RGBA8, fb_dirty, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(fb_clean == fb_dirty);

    // Advance tx_dirty through several frames so prev_odd_q12 / have_prev are live, then re-init for file_b in-place!
    CHECK(tx_dirty.render_frame(1u, AIRGAP_PIXFMT_RGBA8, fb_dirty, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(tx_dirty.render_frame(2u, AIRGAP_PIXFMT_RGBA8, fb_dirty, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);

    std::memset(ws_clean.ptr, 0x00, sws_n);
    CHECK(tx_clean.init(scfg, file_b, "b.bin", ws_clean.span()) == AIRGAP_OK);
    CHECK(tx_dirty.init(scfg, file_b, "b.bin", ws_dirty.span()) == AIRGAP_OK);
    CHECK(tx_clean.render_frame(0u, AIRGAP_PIXFMT_RGBA8, fb_clean, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(tx_dirty.render_frame(0u, AIRGAP_PIXFMT_RGBA8, fb_dirty, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(fb_clean == fb_dirty);
  }

  // 2. B-BUG-P1-08 + #4835: > 512 KiB (540,000 B -> 496 B blocks, large_blk = 1) Continuous transfer
  //    into a default BALANCED/AUTO receiver with (a) BL anchor occluded (3 anchors) and (b) ALL 4 anchors occluded!
  {
    std::vector<uint8_t> big_payload(540000u);
    for (auto &b : big_payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 1048576u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, big_payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, big_payload, "big540k.bin", sws.span()) == AIRGAP_OK);
    airgap_manifest_t sman{};
    CHECK(tx.manifest(sman) == AIRGAP_OK && sman.block_bytes == 32u);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 1920u;
    rcfg.max_camera_height = 1080u;
    rcfg.max_transfer_bytes = 1048576u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> frame(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> cam1080(1920u * 1080u * 4u);
    for (int occlude_mode = 0; occlude_mode < 2; ++occlude_mode) {
      CHECK(rx.reset() == AIRGAP_OK);
      airgap_status_t st = AIRGAP_NEED_MORE;
      for (uint32_t f = 0u; f < 140u && st != AIRGAP_COMPLETE; ++f) {
        CHECK(tx.render_frame(512u + f, AIRGAP_PIXFMT_RGBA8, frame, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
        if (occlude_mode == 0) {
          // Occlude ONLY Bottom-Left Caracal anchor (3 anchors TL, TR, BR visible; BL gone!)
          mask_rect_rgba(frame.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 12u, 768u, 180u, 180u, 128u);
        } else {
          // Occlude ALL 4 corner Caracal anchors (leaving outer 12px Continuous border plateau intact!)
          mask_rect_rgba(frame.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 12u,   12u,  180u, 180u, 128u);
          mask_rect_rgba(frame.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 1472u, 12u,  180u, 180u, 128u);
          mask_rect_rgba(frame.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 1472u, 768u, 180u, 180u, 128u);
          mask_rect_rgba(frame.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 12u,   768u, 180u, 180u, 128u);
          mask_rect_rgba(frame.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 512u,  384u, 128u, 128u, 128u);
          mask_rect_rgba(frame.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 1024u, 384u, 128u, 128u, 128u);
        }
        project_display_into_camera(
            frame.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
            cam1080.data(), 1920u, 1080u,
            128u, 60u, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, /*rotate90_cw=*/false, nullptr, /*bg_dn=*/16u);
        airgap_frame_stats_t fst{};
        st = rx.ingest_frame(
            AIRGAP_PIXFMT_RGBA8, cam1080.data(),
            1920u, 1080u, 1920u * 4u, &fst);
        CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
        CHECK(fst.detected_preset == AIRGAP_PRESET_CONTINUOUS);
      }
      CHECK(st == AIRGAP_COMPLETE);
      std::vector<uint8_t> out(big_payload.size());
      size_t out_n = 0u;
      CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == big_payload.size());
      CHECK(out == big_payload);
    }
  }

  // 3. [R4-AIR-P1-06]: Small distant Continuous screen (332x192 = 3.07% of 1920x1080 frame, 0 Caracal anchors!)
  {
    std::vector<uint8_t> tiny_payload(512u);
    for (auto &b : tiny_payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.flags = AIRGAP_FLAG_CONTINUOUS_FAR;
    scfg.max_transfer_bytes = 16384u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, tiny_payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, tiny_payload, "far.bin", sws.span()) == AIRGAP_OK);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 1920u;
    rcfg.max_camera_height = 1080u;
    rcfg.max_transfer_bytes = 16384u;
    airgap_config_t rcfg_sc = rcfg;
    rcfg_sc.backend = AIRGAP_BACKEND_SCALAR;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n), rws_sc(rws_n);
    airgap::ReceiverView rx, rx_sc;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);
    CHECK(rx_sc.init(rcfg_sc, rws_sc.span()) == AIRGAP_OK);

    std::vector<uint8_t> disp(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> cam_far(1920u * 1080u * 4u);
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t f = 0u; f < 120u && st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx.render_frame(f, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      // Mask all 4 Caracal tags so ONLY 4-edge 99.7th-percentile border acquisition can find the 332x192 screen!
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 12u,   12u,  180u, 180u, 128u);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 1472u, 12u,  180u, 180u, 128u);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 1472u, 768u, 180u, 180u, 128u);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 12u,   768u, 180u, 180u, 128u);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 512u,  384u, 128u, 128u, 128u);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 1024u, 384u, 128u, 128u, 128u);
      project_display_into_camera(
          disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          cam_far.data(), 1920u, 1080u,
          794u, 444u, 332u, 192u, /*rotate90_cw=*/false, nullptr, /*bg_dn=*/16u);
      airgap_frame_stats_t fst{}, fst_sc{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam_far.data(), 1920u, 1080u, 1920u * 4u, &fst);
      const airgap_status_t st_sc = rx_sc.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam_far.data(), 1920u, 1080u, 1920u * 4u, &fst_sc);
      CHECK(st == st_sc && fst.strips_decoded_this_frame == fst_sc.strips_decoded_this_frame);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      CHECK(fst.measured_px_per_cell > 6.0);
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(tiny_payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == tiny_payload.size());
    CHECK(out == tiny_payload);
  }
}

static void box_blur_rgba(const uint8_t *src, uint8_t *dst, uint32_t w, uint32_t h, int radius) {
  std::vector<uint8_t> tmp(static_cast<size_t>(w) * h * 4u, 255u);
  const int denom = 2 * radius + 1;
  for (uint32_t y = 0u; y < h; ++y) {
    for (uint32_t x = 0u; x < w; ++x) {
      int sr = 0, sg = 0, sb = 0;
      for (int dx = -radius; dx <= radius; ++dx) {
        const uint32_t sx = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(x) + dx, 0, static_cast<int>(w) - 1));
        const uint8_t *p = src + (static_cast<size_t>(y) * w + sx) * 4u;
        sr += p[0]; sg += p[1]; sb += p[2];
      }
      uint8_t *q = tmp.data() + (static_cast<size_t>(y) * w + x) * 4u;
      q[0] = static_cast<uint8_t>(sr / denom);
      q[1] = static_cast<uint8_t>(sg / denom);
      q[2] = static_cast<uint8_t>(sb / denom);
    }
  }
  for (uint32_t y = 0u; y < h; ++y) {
    for (uint32_t x = 0u; x < w; ++x) {
      int sr = 0, sg = 0, sb = 0;
      for (int dy = -radius; dy <= radius; ++dy) {
        const uint32_t sy = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(y) + dy, 0, static_cast<int>(h) - 1));
        const uint8_t *p = tmp.data() + (static_cast<size_t>(sy) * w + x) * 4u;
        sr += p[0]; sg += p[1]; sb += p[2];
      }
      uint8_t *q = dst + (static_cast<size_t>(y) * w + x) * 4u;
      q[0] = static_cast<uint8_t>(sr / denom);
      q[1] = static_cast<uint8_t>(sg / denom);
      q[2] = static_cast<uint8_t>(sb / denom);
      q[3] = 255u;
    }
  }
}

static void test_r3_non_latch_epoch_corrupt_payload_and_wh_monotonic() {
  uint64_t rng = 0x4E4F4E4C41544348ULL;

  // 1. [R4-AIR-P0-01]: Monotonic airgap_receiver_workspace_size across Wirehair V3 K-regime boundaries
  //    (K = 512 -> 513, K = 4096 -> 4097) + 512-block transfer under 513-block cap!
  {
    const uint64_t probes[] = {
        1024ULL,
        512ULL * 112ULL - 64ULL,  513ULL * 112ULL - 64ULL,
        512ULL * 496ULL - 64ULL,  513ULL * 496ULL - 64ULL,
        524224ULL,                524288ULL,
        512ULL * 1576ULL - 64ULL, 513ULL * 1576ULL - 64ULL,
        512ULL * 3552ULL - 64ULL, 513ULL * 3552ULL - 64ULL,
        4096ULL * 496ULL - 64ULL, 4097ULL * 496ULL - 64ULL,
        4096ULL * 1576ULL - 64ULL, 4097ULL * 1576ULL - 64ULL,
        4096ULL * 3552ULL - 64ULL, 4097ULL * 3552ULL - 64ULL,
        AIRGAP_MAX_TRANSFER_BYTES,
    };
    size_t prev_ws = 0u;
    uint64_t prev_cap = 0u;
    for (uint64_t cap : probes) {
      CHECK(cap >= prev_cap);
      airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO);
      rcfg.max_transfer_bytes = cap;
      size_t ws = 0u;
      CHECK(airgap_receiver_workspace_size(&rcfg, &ws) == AIRGAP_OK);
      CHECK(ws >= prev_ws);
      prev_ws = ws;
      prev_cap = cap;
    }

    // Decode a K=512 (806,848 B payload + 64 B manifest = 512 * 1,576 B) Balanced transfer
    // inside a receiver configured with max_transfer_bytes = 513 * 1,576 - 64 (K_max = 513)!
    std::vector<uint8_t> k512_payload(512u * 1576u - AIRGAP_MANIFEST_WIRE_BYTES);
    for (auto &b : k512_payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);
    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 513u * 1576u;
    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO);
    rcfg.max_transfer_bytes = 513u * 1576u - AIRGAP_MANIFEST_WIRE_BYTES;

    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, k512_payload.size(), &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws(rws_n);
    airgap::SenderView tx;
    airgap::ReceiverView rx;
    CHECK(tx.init(scfg, k512_payload, "k512.bin", sws.span()) == AIRGAP_OK);
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> fb(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t f = 0u; f < 80u && st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx.render_frame(f, AIRGAP_PIXFMT_RGBA8, fb, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
    }
    CHECK(st == AIRGAP_COMPLETE);
  }

  // 2. B-BUG-P1-09: False bright Continuous rectangle on frame 0 MUST NOT permanently latch receiver away from Discrete Safe!
  {
    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_transfer_bytes = 32768u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    // Construct a synthetic bright white screen rectangle in a dark room (triggers 4-edge trapezoid fallback, 0 Golay)
    std::vector<uint8_t> fake_rect(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u, 12u);
    for (size_t i = 3u; i < fake_rect.size(); i += 4u) fake_rect[i] = 255u;
    mask_rect_rgba(fake_rect.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 200u, 120u, 1264u, 720u, 235u);
    CHECK(rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fake_rect.data(),
                          AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_NEED_MORE);

    // Now feed genuine Discrete SAFE frames WITHOUT calling rx.reset() -> MUST decode to AIRGAP_COMPLETE!
    std::vector<uint8_t> safe_msg(1800u, 0x5Au);
    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_SAFE, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 32768u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, safe_msg.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, safe_msg, "safe.bin", sws.span()) == AIRGAP_OK);

    std::vector<uint8_t> fb(fake_rect.size());
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t f = 0u; f < 16u && st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx.render_frame(f, AIRGAP_PIXFMT_RGBA8, fb, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u);
    }
    CHECK(st == AIRGAP_COMPLETE);
  }

  // 3. B-BUG-P2-30 (session_epoch isolation) & B-BUG-P2-29 (AIRGAP_ERR_CORRUPT_PAYLOAD reachability)
  {
    std::vector<uint8_t> msg1(20000u), msg2(20000u);
    for (auto &b : msg1) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);
    for (auto &b : msg2) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t c1 = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO);
    c1.max_transfer_bytes = 32768u;
    c1.session_seed = 0x13572468u;
    c1.session_epoch = 1u;

    airgap_config_t c2 = c1;
    c2.session_epoch = 2u; // Different session_epoch, identical seed & length!

    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&c1, msg1.size(), &sws_n) == AIRGAP_OK);
    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO);
    rcfg.max_transfer_bytes = 32768u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);

    AlignedBuf sws1(sws_n), sws2(sws_n), rws(rws_n);
    airgap::SenderView tx1, tx2;
    airgap::ReceiverView rx;
    CHECK(tx1.init(c1, msg1, "ep1.bin", sws1.span()) == AIRGAP_OK);
    CHECK(tx2.init(c2, msg2, "ep2.bin", sws2.span()) == AIRGAP_OK);
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> fb(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    airgap_frame_stats_t st_ep{};
    // Latch epoch 1 on frame 0
    CHECK(tx1.render_frame(0u, AIRGAP_PIXFMT_RGBA8, fb, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u, &st_ep) == AIRGAP_NEED_MORE);
    const uint32_t blks_after_ep1 = st_ep.unique_blocks_collected;
    CHECK(blks_after_ep1 > 0u);

    // Frame from epoch 2 MUST be rejected without corrupting epoch 1's fountain!
    CHECK(tx2.render_frame(1u, AIRGAP_PIXFMT_RGBA8, fb, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u, &st_ep) == AIRGAP_NEED_MORE);
    CHECK(st_ep.unique_blocks_collected == blks_after_ep1);

    // Epoch 1 finishes cleanly!
    airgap_status_t ep1_st = AIRGAP_NEED_MORE;
    for (uint32_t f = 1u; f < 5u && ep1_st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx1.render_frame(f, AIRGAP_PIXFMT_RGBA8, fb, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      ep1_st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u, &st_ep);
    }
    CHECK(ep1_st == AIRGAP_COMPLETE);

    // Now force genuine inconsistent fountain equations (same seed AND same epoch=1, different payload) -> AIRGAP_ERR_CORRUPT_PAYLOAD!
    CHECK(rx.reset() == AIRGAP_OK);
    c2.session_epoch = 1u;
    CHECK(tx2.init(c2, msg2, "ep1_bad.bin", sws2.span()) == AIRGAP_OK);
    CHECK(tx1.render_frame(0u, AIRGAP_PIXFMT_RGBA8, fb, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_NEED_MORE);
    airgap_status_t bad_st = AIRGAP_NEED_MORE;
    for (uint32_t f = 1u; f < 8u && bad_st == AIRGAP_NEED_MORE; ++f) {
      CHECK(tx2.render_frame(f, AIRGAP_PIXFMT_RGBA8, fb, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      bad_st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u);
    }
    CHECK(bad_st == AIRGAP_ERR_CORRUPT_PAYLOAD);
    // Sticky until reset(), cleared by reset()
    CHECK(rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_ERR_CORRUPT_PAYLOAD);
    CHECK(rx.reset() == AIRGAP_OK);
  }

  // 4. [R4-AIR-P1-05]: Cumulative defocus blur backoff steps recommender all the way DENSE -> MED -> WIDE -> COARSE
  {
    std::vector<uint8_t> msg(8192u, 0x33u);
    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_DENSE_208X120);
    scfg.max_transfer_bytes = 32768u;
    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_transfer_bytes = 32768u;

    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, msg.size(), &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws(rws_n);
    airgap::SenderView tx;
    airgap::ReceiverView rx;
    CHECK(tx.init(scfg, msg, "blur.bin", sws.span()) == AIRGAP_OK);
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    const size_t nbytes = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u;
    std::vector<uint8_t> sharp(nbytes), blurred(nbytes);
    CHECK(tx.render_frame(0u, AIRGAP_PIXFMT_RGBA8, sharp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    // Radius-5 box blur (11x11): 120px Caracal corner anchors still resolve at 1:1 scale, while 8px Walsh cells blur out
    box_blur_rgba(sharp.data(), blurred.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 5);

    airgap_frame_stats_t fst{};
    for (uint32_t k = 0u; k < 7u; ++k) {
      CHECK(rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, blurred.data(),
                            AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
                            AIRGAP_DEFAULT_WIDTH * 4u, &fst) == AIRGAP_NEED_MORE);
      CHECK(fst.anchors_detected == 4u && fst.strips_decoded_this_frame == 0u);
    }
    CHECK(fst.recommended_grid == AIRGAP_GRID_COARSE_69X40);
    airgap_beacon_state_t bst{};
    CHECK(rx.feedback(bst) == AIRGAP_OK);
    CHECK(bst.recommended_grid == AIRGAP_GRID_COARSE_69X40 && bst.recommended_preset == AIRGAP_PRESET_SAFE);
  }
}

static void test_r3_session_seed_and_frame_65536_rollover() {
  uint64_t rng = 0x524F4C4C36353533ULL;
  std::vector<uint8_t> payload(3600u);
  for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

  // 1. B-BUG-P1-10: session_seed = 0 auto-derives payload-dependent seed, AND custom 0xCAFEBABEu works on blind receiver!
  for (uint32_t tx_seed : {0u, 0xCAFEBABEu}) {
    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_SAFE, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 32768u;
    scfg.session_seed = tx_seed;

    // Default blind receiver (session_seed == 0x50555252u)
    airgap_config_t rcfg_blind = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO);
    rcfg_blind.max_transfer_bytes = 32768u;

    // Explicitly pinned receiver with wrong seed -> MUST reject!
    airgap_config_t rcfg_pinned = rcfg_blind;
    rcfg_pinned.session_seed = 0xDEADBEEFu;

    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rcfg_blind, &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws_blind(rws_n), rws_pin(rws_n);
    airgap::SenderView tx;
    airgap::ReceiverView rx_blind, rx_pin;
    CHECK(tx.init(scfg, payload, "seed.bin", sws.span()) == AIRGAP_OK);
    CHECK(rx_blind.init(rcfg_blind, rws_blind.span()) == AIRGAP_OK);
    CHECK(rx_pin.init(rcfg_pinned, rws_pin.span()) == AIRGAP_OK);

    airgap_manifest_t sman{};
    CHECK(tx.manifest(sman) == AIRGAP_OK);
    if (tx_seed == 0u) {
      CHECK(sman.session_seed != 0u && sman.session_seed != 0x50555252u);
    } else {
      CHECK(sman.session_seed == tx_seed);
    }

    std::vector<uint8_t> fb(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    airgap_status_t st = AIRGAP_NEED_MORE;
    // Start right across the 16-bit rollover boundary (frame_seq = 65535, 65536, 65537, ...)
    // to verify B-BUG-P1-11 + [R4-AIR-P0-02] simultaneously!
    for (uint32_t f = 65535u; f < 65550u && st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx.render_frame(f, AIRGAP_PIXFMT_RGBA8, fb, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      airgap_frame_stats_t fst_b{}, fst_p{};
      st = rx_blind.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u, &fst_b);
      CHECK(fst_b.strips_vtc_rejected == 0u && fst_b.strips_decoded_this_frame == 2u);
      CHECK(rx_pin.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u, &fst_p) == AIRGAP_NEED_MORE);
      CHECK(fst_p.unique_blocks_collected == 0u);
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx_blind.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size() && out == payload);
  }

  // 2. Verify frame_seq = 0 and frame_seq = 65536 carry distinct 24-bit fountain packet IDs
  //    AND B-BUG-P2-33 high packet_id >= 262,144 deduplication on duplicate Continuous frames!
  {
    std::vector<uint8_t> big(96000u, 0x77u);
    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 131072u;
    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO);
    rcfg.max_transfer_bytes = 131072u;

    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, big.size(), &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws(rws_n);
    airgap::SenderView tx;
    airgap::ReceiverView rx;
    CHECK(tx.init(scfg, big, "hi_pid.bin", sws.span()) == AIRGAP_OK);
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    // pair_idx = 300 (frame_seq = 600) -> base_packet_id = 307,200 >= 262,144!
    std::vector<uint8_t> fb(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    CHECK(tx.render_frame(600u, AIRGAP_PIXFMT_RGBA8, fb, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    airgap_frame_stats_t st1{}, st2{};
    CHECK(rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u, &st1) == AIRGAP_NEED_MORE);
    CHECK(st1.unique_blocks_collected > 0u);
    // Re-ingesting the identical frame MUST deduplicate every packet_id >= 262,144!
    CHECK(rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u, &st2) == AIRGAP_NEED_MORE);
    CHECK(st2.unique_blocks_collected == st1.unique_blocks_collected);
  }
}

static void test_r3_p2_bounds_overlap_glare_and_beacon_freshness() {
  // 1. B-BUG-P2-28: airgap.hpp Result<size_t>, flag orthogonalization, and inner_wire_bits == 521,472
  CHECK(AIRGAP_FLAG_CONTINUOUS_FAR == 4u);
  CHECK((AIRGAP_FLAG_ADAPTIVE_STREAM & AIRGAP_FLAG_CONTINUOUS_FAR) == 0u);

  airgap_preset_info_t pi{};
  CHECK(airgap_preset_info(AIRGAP_PRESET_CONTINUOUS, &pi) == AIRGAP_OK);
  CHECK(pi.inner_wire_bits == 239456u);

  airgap_config_t bad_cfg = airgap::default_config();
  bad_cfg.abi_version = 999u;
  const auto bad_s_res = airgap::sender_workspace_bytes(bad_cfg, 128u);
  const auto bad_r_res = airgap::receiver_workspace_bytes(bad_cfg);
  CHECK(!bad_s_res.ok() && bad_s_res.status == AIRGAP_ERR_ABI_MISMATCH && bad_s_res.value == 0u);
  CHECK(!bad_r_res.ok() && bad_r_res.status == AIRGAP_ERR_ABI_MISMATCH && bad_r_res.value == 0u);

  const airgap_config_t ok_cfg = airgap::default_config(AIRGAP_PRESET_SAFE);
  const auto ok_s_res = airgap::sender_workspace_bytes(ok_cfg, 128u);
  const auto ok_r_res = airgap::receiver_workspace_bytes(ok_cfg);
  CHECK(ok_s_res.ok() && ok_s_res.value > 0u);
  CHECK(ok_r_res.ok() && ok_r_res.value > 0u);

  // 2. P2-49: airgap_mrc_accumulate_i16 partial buffer overlap rejection
  {
    int16_t buf[32] = {};
    uint8_t mask[4] = {};
    CHECK(airgap_mrc_accumulate_i16(AIRGAP_BACKEND_SCALAR, buf, buf + 1, mask, 16u) == AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_mrc_accumulate_i16(AIRGAP_BACKEND_SCALAR, buf + 1, buf, mask, 16u) == AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_mrc_accumulate_i16(AIRGAP_BACKEND_SCALAR, buf, buf + 16, reinterpret_cast<const uint8_t *>(buf), 16u) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_mrc_accumulate_i16(AIRGAP_BACKEND_SCALAR, buf, buf + 16, mask, 16u) == AIRGAP_OK);
  }

  // 3. P2-50 & B-BUG-P1-27: workspace aliasing rejection + PTRDIFF_MAX / SIZE_MAX stride overflow rejection
  {
    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_SAFE, AIRGAP_BACKEND_SCALAR);
    scfg.flags = AIRGAP_FLAG_ENABLE_BEACON_RX;
    scfg.max_camera_width = 640u;
    scfg.max_camera_height = 360u;
    scfg.max_transfer_bytes = 32768u;
    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, 128u, &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&scfg, &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws(rws_n);

    // Payload, cfg, or filename aliasing sender/receiver workspace MUST fail closed with AIRGAP_ERR_INVALID_ARG
    airgap_sender_t *raw_s = nullptr;
    CHECK(airgap_sender_init(&scfg, sws.ptr + 64, 128u, "ok.bin", sws.ptr, sws_n, &raw_s) == AIRGAP_ERR_INVALID_ARG);
    std::memcpy(sws.ptr + 128, "alias.bin", 10u);
    uint8_t ext_payload[128] = {1, 2, 3};
    CHECK(airgap_sender_init(&scfg, ext_payload, 128u, reinterpret_cast<const char *>(sws.ptr + 128),
                             sws.ptr, sws_n, &raw_s) == AIRGAP_ERR_INVALID_ARG);
    std::memcpy(sws.ptr, &scfg, sizeof(scfg));
    CHECK(airgap_sender_init(reinterpret_cast<const airgap_config_t *>(sws.ptr),
                             ext_payload, 128u, "ok.bin", sws.ptr, sws_n, &raw_s) == AIRGAP_ERR_INVALID_ARG);

    airgap_receiver_t *raw_r = nullptr;
    std::memcpy(rws.ptr, &scfg, sizeof(scfg));
    CHECK(airgap_receiver_init(reinterpret_cast<const airgap_config_t *>(rws.ptr),
                               rws.ptr, rws_n, &raw_r) == AIRGAP_ERR_INVALID_ARG);

    // Valid init, then test huge overflowing stride_bytes > PTRDIFF_MAX across all 4 image entry points
    CHECK(airgap_sender_init(&scfg, ext_payload, 128u, "ok.bin", sws.ptr, sws_n, &raw_s) == AIRGAP_OK);
    CHECK(airgap_receiver_init(&scfg, rws.ptr, rws_n, &raw_r) == AIRGAP_OK);
    uint8_t dummy_px[1024] = {};
    const size_t huge_stride = static_cast<size_t>(std::numeric_limits<ptrdiff_t>::max()) + 64u;
    CHECK(airgap_sender_render_frame(raw_s, 0u, AIRGAP_PIXFMT_RGBA8, dummy_px, huge_stride, std::numeric_limits<size_t>::max()) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_sender_ingest_beacon(raw_s, AIRGAP_PIXFMT_RGBA8, dummy_px, 640u, 360u, huge_stride, nullptr) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_ingest_frame(raw_r, AIRGAP_PIXFMT_RGBA8, dummy_px, 640u, 360u, huge_stride, nullptr) ==
          AIRGAP_ERR_INVALID_ARG);
    airgap_beacon_state_t bst{};
    bst.recommended_grid = AIRGAP_GRID_WIDE_104X60;
    bst.recommended_preset = AIRGAP_PRESET_SAFE;
    CHECK(airgap_beacon_render(&bst, AIRGAP_PIXFMT_RGBA8, 640u, 360u, dummy_px, huge_stride, std::numeric_limits<size_t>::max()) ==
          AIRGAP_ERR_INVALID_ARG);
  }

  // 4. B-BUG-P1-28: Stale frame-0 DONE beacon freshness guard (must NOT complete before emitting >= file_bytes!)
  {
    std::vector<uint8_t> payload(4096u, 0xA5u); // Safe Wide emits 992 B/frame -> requires >= 5 frames (4,960 B >= 4,096 B)
    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_SAFE, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_WIDE_104X60);
    scfg.flags = AIRGAP_FLAG_ADAPTIVE_STREAM;
    scfg.max_camera_width = 640u;
    scfg.max_camera_height = 360u;
    scfg.max_transfer_bytes = 32768u;

    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, payload, "fresh.bin", sws.span()) == AIRGAP_OK);
    airgap_manifest_t man{};
    CHECK(tx.manifest(man) == AIRGAP_OK);
    const uint32_t tag10 = ((static_cast<uint32_t>(man.sha256[0]) << 2u) | (static_cast<uint32_t>(man.sha256[1]) >> 6u)) & 0x3FFu;

    airgap_beacon_state_t stale_done{};
    stale_done.recommended_grid = AIRGAP_GRID_WIDE_104X60;
    stale_done.recommended_preset = AIRGAP_PRESET_SAFE;
    stale_done.rx_locked = 1u;
    stale_done.ack_done = 1u;
    stale_done.sha256_tag = tag10;
    std::vector<uint8_t> bcn(640u * 360u * 4u);
    CHECK(airgap_beacon_render(&stale_done, AIRGAP_PIXFMT_RGBA8, 640u, 360u, bcn.data(), 640u * 4u, bcn.size()) == AIRGAP_OK);

    // Before rendering any frames (0 B emitted) AND after 1 frame (992 B < 4,096 B), stale DONE beacon MUST NOT stop sender!
    airgap_sender_feedback_result_t sfb{};
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, bcn.data(), 640u, 360u, 640u * 4u, &sfb) == AIRGAP_OK);
    CHECK(sfb.beacon_detected == 1u && sfb.transfer_complete == 0u);

    std::vector<uint8_t> disp(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    CHECK(tx.render_frame(0u, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, bcn.data(), 640u, 360u, 640u * 4u, &sfb) == AIRGAP_OK);
    CHECK(sfb.transfer_complete == 0u);

    // Emit frames 1..4 (total 5 * 992 = 4,960 B >= 4,096 B), then DONE beacon completes cleanly!
    for (uint32_t f = 1u; f <= 4u; ++f) {
      CHECK(tx.render_frame(f, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    }
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, bcn.data(), 640u, 360u, 640u * 4u, &sfb) == AIRGAP_COMPLETE);
    CHECK(sfb.transfer_complete == 1u);
  }
}


// Project an arbitrary cropped sub-window [crop_x0..crop_x0+crop_w) x [crop_y0..crop_y0+crop_h)
// of the 1664x960 display so that ONLY that sub-window fills the camera frame (the rest is off-camera!).
static void project_cropped_display_into_camera(
    const uint8_t *disp_rgba, uint32_t disp_w, uint32_t disp_h,
    double crop_x0, double crop_y0, double crop_w, double crop_h,
    uint8_t *cam_rgba, uint32_t cam_w, uint32_t cam_h) {
  for (uint32_t cy = 0u; cy < cam_h; ++cy) {
    const double sy_f = crop_y0 + (static_cast<double>(cy) + 0.5) * (crop_h / static_cast<double>(cam_h)) - 0.5;
    for (uint32_t cx = 0u; cx < cam_w; ++cx) {
      const double sx_f = crop_x0 + (static_cast<double>(cx) + 0.5) * (crop_w / static_cast<double>(cam_w)) - 0.5;
      uint8_t *dst = cam_rgba + (static_cast<size_t>(cy) * cam_w + cx) * 4u;
      if (!(sx_f >= 0.0 && sy_f >= 0.0 &&
            sx_f <= static_cast<double>(disp_w - 1u) &&
            sy_f <= static_cast<double>(disp_h - 1u))) {
        dst[0] = 18u; dst[1] = 18u; dst[2] = 18u; dst[3] = 255u;
        continue;
      }
      int32_t x0 = static_cast<int32_t>(sx_f);
      int32_t y0 = static_cast<int32_t>(sy_f);
      if (x0 >= static_cast<int32_t>(disp_w) - 1) x0 = static_cast<int32_t>(disp_w) - 2;
      if (y0 >= static_cast<int32_t>(disp_h) - 1) y0 = static_cast<int32_t>(disp_h) - 2;
      const double fx = sx_f - static_cast<double>(x0);
      const double fy = sy_f - static_cast<double>(y0);
      const uint8_t *p00 = disp_rgba + (static_cast<size_t>(y0) * disp_w + static_cast<size_t>(x0)) * 4u;
      const uint8_t *p10 = p00 + 4u;
      const uint8_t *p01 = p00 + static_cast<size_t>(disp_w) * 4u;
      const uint8_t *p11 = p01 + 4u;
      for (int c = 0; c < 3; ++c) {
        const double v = (1.0 - fy) * ((1.0 - fx) * p00[c] + fx * p10[c]) +
                         fy         * ((1.0 - fx) * p01[c] + fx * p11[c]);
        dst[c] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(v)), 0, 255));
      }
      dst[3] = 255u;
    }
  }
}

static void test_v21_rolling_shutter_60fps_any_crop_and_diagnostics() {
  uint64_t rng = 0x5632314D4F42494CULL;

  // 1. Native 60 FPS CMOS Rolling-Shutter Tear Torture (12.5 ms vertical readout + 2.5 ms shutter across 16.67 ms frames,
  //    sampled asynchronously at ~59.0 FPS inside portrait 1080x1920 at ~40 px/tile -> active_resample_grid == 32!)
  {
    std::vector<uint8_t> payload(12288u);
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 131072u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, payload, "rs60.bin", sws.span()) == AIRGAP_OK);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 1920u;
    rcfg.max_camera_height = 1920u;
    rcfg.max_transfer_bytes = 131072u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    const size_t disp_bytes = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u;
    std::vector<uint8_t> f_cur(disp_bytes), f_nxt(disp_bytes), f_torn(disp_bytes);
    std::vector<uint8_t> cam_portrait(1080u * 1920u * 4u);

    constexpr double kDispPeriodMs = 1000.0 / 60.0; // 16.667 ms
    constexpr double kCamPeriodMs  = 16.95;         // Asynchronous ~59.00 fps native 60 FPS mobile camera (sweeps tear across ALL rows!)
    constexpr double kReadoutMs    = 12.5;          // iPhone vertical CMOS line scan across camera frame
    constexpr double kExposureMs   = 2.5;           // Fast mobile shutter -> sharp horizontal tear line!

    airgap_status_t st = AIRGAP_NEED_MORE;
    uint32_t frames_used = 0u;
    uint32_t sum_total_us = 0u;
    bool saw_torn_dual_phase = false;

    for (uint32_t cap = 0u; cap < 56u && st != AIRGAP_COMPLETE; ++cap) {
      // Screen occupies y_cam in [660..1268) inside 1080x1920 portrait (1040x601 -> ~40.0 px/tile!)
      const double t_cam_start = 426.5 + static_cast<double>(cap) * kCamPeriodMs;
      // Determine base display frame at top of screen
      const uint32_t base_f = static_cast<uint32_t>(std::floor((t_cam_start + kReadoutMs * (660.0 / 1920.0)) / kDispPeriodMs));
      CHECK(tx.render_frame(base_f,      AIRGAP_PIXFMT_RGBA8, f_cur, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      CHECK(tx.render_frame(base_f + 1u, AIRGAP_PIXFMT_RGBA8, f_nxt, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);

      // Synthesize row-by-row CMOS rolling-shutter scan across the 960 display rows!
      for (uint32_t dy = 0u; dy < AIRGAP_DEFAULT_HEIGHT; ++dy) {
        const double cam_y = 660.0 + (static_cast<double>(dy) / static_cast<double>(AIRGAP_DEFAULT_HEIGHT)) * 601.0;
        const double t_row0 = t_cam_start + kReadoutMs * (cam_y / 1920.0);
        const double t_row1 = t_row0 + kExposureMs;
        const double t_flip = static_cast<double>(base_f + 1u) * kDispPeriodMs;
        double w_nxt = 0.0;
        if (t_row0 >= t_flip) w_nxt = 1.0;
        else if (t_row1 > t_flip) w_nxt = (t_row1 - t_flip) / kExposureMs;
        const int w1_q8 = std::clamp(static_cast<int>(std::lround(w_nxt * 256.0)), 0, 256);
        const size_t roff = static_cast<size_t>(dy) * AIRGAP_DEFAULT_WIDTH * 4u;
        blend_frames_srgb(f_cur.data() + roff, f_nxt.data() + roff, AIRGAP_DEFAULT_WIDTH * 4u, 256 - w1_q8, f_torn.data() + roff);
      }

      project_display_into_camera(
          f_torn.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          cam_portrait.data(), 1080u, 1920u,
          20u, 660u, 1040u, 601u, /*rotate90_cw=*/false, nullptr, /*bg_dn=*/18u);

      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam_portrait.data(), 1080u, 1920u, 1080u * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      frames_used = cap + 1u;

      airgap_receiver_diagnostics_t diag{};
      CHECK(rx.diagnostics(diag) == AIRGAP_OK);
      CHECK(diag.active_resample_grid == 32u);
      CHECK((diag.corner_mask & 0x3Fu) == 0x3Fu && diag.lock_mode == AIRGAP_LOCK_MULTI_ANC);
      if (diag.hdr_phases_valid == 0x3u) saw_torn_dual_phase = true;
      sum_total_us += (diag.caracal_us + diag.resample_dpw_us + diag.fec_decode_us);
    }
    CHECK(st == AIRGAP_COMPLETE);
    CHECK(saw_torn_dual_phase);
    const double mean_ms = (static_cast<double>(sum_total_us) / std::max(1u, frames_used)) * 1e-3;
    // Mobile 1080x1920 @ 40 px/tile latency gate: confirm fast < 25 ms/frame native ingest!
    CHECK(mean_ms < 25.0);

    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }

  // 2. True "Point-Anywhere" Partial-View Crop Matrix:
  //    (a) Dead-Center 55% crop (0 / 4 outer corners visible — ONLY interior CL + CR + Mid Golay header!)
  //    (b) Left-Half 55% crop   (TL + BL + CL visible, right 45% cropped off-camera!)
  //    (c) Top-Half 55% crop    (TL + TR visible, bottom 45% cropped off-camera!)
  //    (d) Single-Anchor Close-Up Quadrant crop (ONLY TL visible, ~60% of display cropped off-camera!)
  struct CropCase {
    const char *name;
    double x0, y0, cw, ch;
    uint32_t expected_lock_min;
    uint32_t expected_lock_max;
    bool require_zero_outer_corners;
  };
  const CropCase crops[4] = {
      {"dead_center_0_outer", 360.0, 200.0, 944.0, 560.0, AIRGAP_LOCK_2_ANCHOR,  AIRGAP_LOCK_MULTI_ANC, true},
      {"left_half_crop",        0.0,   0.0, 920.0, 960.0, AIRGAP_LOCK_2_ANCHOR,  AIRGAP_LOCK_MULTI_ANC, false},
      {"top_half_crop",         0.0,   0.0, 1664.0, 540.0, AIRGAP_LOCK_2_ANCHOR, AIRGAP_LOCK_MULTI_ANC, false},
      {"single_tl_closeup",     0.0,   0.0, 845.0, 440.0, AIRGAP_LOCK_1_ANCHOR,  AIRGAP_LOCK_MULTI_ANC, false},
  };

  for (const auto &cc : crops) {
    std::vector<uint8_t> payload(16384u);
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 65536u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, payload, "crop.bin", sws.span()) == AIRGAP_OK);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 1280u;
    rcfg.max_camera_height = 960u;
    rcfg.max_transfer_bytes = 65536u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> disp(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> cam(1280u * 720u * 4u);
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t f = 0u; f < 64u && st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx.render_frame(700u + f, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      project_cropped_display_into_camera(
          disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          cc.x0, cc.y0, cc.cw, cc.ch, cam.data(), 1280u, 720u);
      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam.data(), 1280u, 720u, 1280u * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      airgap_receiver_diagnostics_t diag{};
      CHECK(rx.diagnostics(diag) == AIRGAP_OK);
      CHECK(diag.lock_mode >= cc.expected_lock_min && diag.lock_mode <= cc.expected_lock_max);
      CHECK(diag.tiles_cropped > 40u && diag.tiles_visible > 30u);
      if (cc.require_zero_outer_corners) {
        // Bits 0..3 (TL,TR,BR,BL) MUST all be 0; Bits 4..5 (CL,CR) MUST both be 1 (0x30)!
        CHECK((diag.corner_mask & 0x0Fu) == 0u);
        CHECK((diag.corner_mask & 0x30u) == 0x30u);
        CHECK(diag.hdr_mid_ok == 1u && diag.hdr_top_ok == 0u && diag.hdr_bot_ok == 0u);
      }
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }

  // 3. Discrete Balanced 2-Anchor Partial-Frame Top-Half Crop (TL + TR visible, bottom 3 strips cropped off!)
  {
    std::vector<uint8_t> payload(9216u);
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_WIDE_104X60);
    scfg.max_transfer_bytes = 65536u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, payload, "disc2a.bin", sws.span()) == AIRGAP_OK);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 1664u;
    rcfg.max_camera_height = 960u;
    rcfg.max_transfer_bytes = 65536u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> disp(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> cam(1664u * 560u * 4u);
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t f = 0u; f < 32u && st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx.render_frame(f, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      project_cropped_display_into_camera(
          disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          0.0, 0.0, 1664.0, 560.0, cam.data(), 1664u, 560u);
      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam.data(), 1664u, 560u, 1664u * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      CHECK(fst.anchors_detected == 2u);
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }

  // 4. > 4 MiB (4,210,000 B -> 256 B blocks) manifest sizing + > 256 KiB multi-slice Continuous transfer with 4 occluded patches!
  {
    std::vector<uint8_t> probe_4m(4210000u, 0x5Au);
    airgap_config_t scfg4 = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg4.max_transfer_bytes = 5242880u;
    size_t sws4_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg4, probe_4m.size(), &sws4_n) == AIRGAP_OK);
    AlignedBuf sws4(sws4_n);
    airgap::SenderView tx4;
    CHECK(tx4.init(scfg4, probe_4m, "probe4m.bin", sws4.span()) == AIRGAP_OK);
    airgap_manifest_t sman4{};
    CHECK(tx4.manifest(sman4) == AIRGAP_OK && sman4.block_bytes == 256u);

    std::vector<uint8_t> huge_payload(280000u);
    for (auto &b : huge_payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 1048576u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, huge_payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, huge_payload, "huge280k.bin", sws.span()) == AIRGAP_OK);
    airgap_manifest_t sman{};
    CHECK(tx.manifest(sman) == AIRGAP_OK && sman.block_bytes == 16u);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 1664u;
    rcfg.max_camera_height = 960u;
    rcfg.max_transfer_bytes = 1048576u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> disp(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t f = 0u; f < 96u && st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx.render_frame(520u + f, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 12u,   768u, 180u, 180u, 128u);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 1024u, 384u, 128u, 128u, 128u);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 704u,  192u,  64u,  64u, 128u);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 832u,  640u,  64u,  64u, 128u);
      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      CHECK(fst.anchors_detected >= 80u);
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(huge_payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == huge_payload.size());
    CHECK(out == huge_payload);
  }
}

static void test_v22_closeup_micro_anchors_headerless_sync_and_2d_portrait_rs() {
  uint64_t rng = 0x20260422A176A220ULL;

  // (a) 3.0x+ Close-Up Center Keyhole: 0 outer anchors, 0 mid 128x128 anchors (ONLY 64x64 CT + CB micro-anchors = 0xC0),
  //     AND Mid Golay header bar occluded -> exercises headerless Pilot fseq Auto-Sync + 4-tile L4 micro-units!
  {
    std::vector<uint8_t> payload(2048u);
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 65536u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, payload, "closeup_v22.bin", sws.span()) == AIRGAP_OK);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 720u;
    rcfg.max_camera_height = 1280u;
    rcfg.max_transfer_bytes = 65536u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> disp(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> cam(720u * 1280u * 4u);
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t f = 0u; f < 64u && st != AIRGAP_COMPLETE; ++f) {
      CHECK(tx.render_frame(1400u + f, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      // Occlude Mid Golay bar + CL/CR so 0 Golay headers and 0 large anchors exist in the close-up crop (ONLY CT + CB = 0xC0)!
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 640u, 448u, 384u, 32u, 128u);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 512u, 384u, 128u, 128u, 128u);
      mask_rect_rgba(disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 1024u, 384u, 128u, 128u, 128u);
      project_cropped_display_into_camera(
          disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          540.0, 64.0, 576.0, 832.0, cam.data(), 720u, 1040u);
      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam.data(), 720u, 1040u, 720u * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      airgap_receiver_diagnostics_t diag{};
      CHECK(rx.diagnostics(diag) == AIRGAP_OK);
      CHECK((diag.corner_mask & 0x3Fu) == 0u);
      CHECK((diag.corner_mask & 0xC0u) == 0xC0u);
      CHECK(diag.hdr_band_mask == 0u && diag.hdr_phases_valid != 0u);
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }

  // (b) 2D Diagonal Rolling-Shutter Tear (Portrait CMOS left-to-right x 60Hz monitor top-to-bottom -> 3 frames f, f+1, f+2!)
  {
    std::vector<uint8_t> payload(8192u);
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 65536u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, payload, "rs2d_v22.bin", sws.span()) == AIRGAP_OK);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 1344u;
    rcfg.max_camera_height = 1080u;
    rcfg.max_transfer_bytes = 65536u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> f0(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> f1(f0.size()), f2(f0.size()), ftorn(f0.size());
    std::vector<uint8_t> cam(1248u * 760u * 4u);

    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t cap = 0u; cap < 48u && st != AIRGAP_COMPLETE; ++cap) {
      const uint32_t base_f = 900u + static_cast<uint32_t>(std::floor(cap * 1.863));
      CHECK(tx.render_frame(base_f,      AIRGAP_PIXFMT_RGBA8, f0, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      CHECK(tx.render_frame(base_f + 1u, AIRGAP_PIXFMT_RGBA8, f1, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      CHECK(tx.render_frame(base_f + 2u, AIRGAP_PIXFMT_RGBA8, f2, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      // 2D diagonal tear: t_px = phase + 0.88 * (x / W) - 0.94 * (y / H) spanning 3 consecutive 60Hz frames!
      const double ph = std::fmod(0.35 + cap * 1.863, 1.0);
      for (uint32_t y = 0u; y < AIRGAP_DEFAULT_HEIGHT; ++y) {
        const double ty = static_cast<double>(y) / static_cast<double>(AIRGAP_DEFAULT_HEIGHT);
        for (uint32_t x = 0u; x < AIRGAP_DEFAULT_WIDTH; ++x) {
          const double tx_n = static_cast<double>(x) / static_cast<double>(AIRGAP_DEFAULT_WIDTH);
          const double tau = ph + 0.88 * tx_n - 0.94 * ty + 1.0; // in [0.06 .. 2.23] -> frames 0, 1, 2!
          const size_t idx = (static_cast<size_t>(y) * AIRGAP_DEFAULT_WIDTH + x) * 4u;
          const uint8_t *src = (tau < 1.0) ? f0.data() : ((tau < 2.0) ? f1.data() : f2.data());
          std::memcpy(ftorn.data() + idx, src + idx, 4u);
        }
      }
      project_display_into_camera(
          ftorn.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          cam.data(), 1248u, 760u, 24u, 34u, 1200u, 692u, false, nullptr, 18u);
      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam.data(), 1248u, 760u, 1248u * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }
}

static void test_v31_zoomout_pullback_multifps_and_iphone_lock() {
  uint64_t rng = 0x20261226A176A310ULL;

  // 1. Upper-Left Close-Up -> Smooth & Abrupt Pull-Back to Full-Screen + Blank/Epoch-Jump + ROI Resize (#5075)
  for (int mode = 0; mode < 3; ++mode) {
    std::vector<uint8_t> payload(49152u);
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 65536u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, payload, "zoomout_v31.bin", sws.span()) == AIRGAP_OK);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 1344u;
    rcfg.max_camera_height = 1080u;
    rcfg.max_transfer_bytes = 65536u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> disp(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> cam(1344u * 1080u * 4u);

    airgap_status_t st = AIRGAP_NEED_MORE;
    uint32_t tx_fseq = 4088u; // crosses 4095 -> 4096 mod-3 boundary during zoom-out!
    bool saw_closeup_partial = false;
    bool saw_full_91 = false;

    for (uint32_t f = 0u; f < 64u && st != AIRGAP_COMPLETE; ++f) {
      if (mode == 1 && (f == 5u || f == 6u)) {
        std::fill(cam.begin(), cam.begin() + 1080u * 952u * 4u, uint8_t{18});
        for (size_t i = 3u; i < 1080u * 952u * 4u; i += 4u) cam[i] = 255u;
        airgap_frame_stats_t blank_st{};
        CHECK(rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam.data(), 1080u, 952u, 1080u * 4u, &blank_st) == AIRGAP_NEED_MORE);
        CHECK(blank_st.anchors_detected == 0u && blank_st.measured_px_per_cell == 0.0);
        if (f == 6u) tx_fseq += 360u;
        continue;
      }

      CHECK(tx.render_frame(tx_fseq++, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);

      uint32_t cw = 1080u, ch = 952u;
      if (mode == 0) {
        if (f < 5u) {
          project_cropped_display_into_camera(
              disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
              0.0, 0.0, 560.0, 340.0, cam.data(), cw, ch);
        } else if (f < 13u) {
          const double t = static_cast<double>(f - 4u) / 8.0;
          const double sub_w = 560.0 + t * (1664.0 - 560.0);
          const double sub_h = 340.0 + t * (960.0 - 340.0);
          if (t < 0.99) {
            project_cropped_display_into_camera(
                disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
                0.0, 0.0, sub_w, sub_h, cam.data(), cw, ch);
          } else {
            project_display_into_camera(
                disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
                cam.data(), cw, ch, 68u, 203u, 944u, 545u, false, nullptr, 24u);
          }
        } else {
          project_display_into_camera(
              disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
              cam.data(), cw, ch, 68u, 203u, 944u, 545u, false, nullptr, 24u);
        }
      } else if (mode == 1) {
        if (f < 5u) {
          cw = 1280u; ch = 720u;
          project_cropped_display_into_camera(
              disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
              0.0, 0.0, 580.0, 330.0, cam.data(), cw, ch);
        } else {
          cw = 1080u; ch = 952u;
          project_display_into_camera(
              disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
              cam.data(), cw, ch, 68u, 203u, 944u, 545u, false, nullptr, 24u);
        }
      } else {
        if (f < 4u) {
          project_cropped_display_into_camera(
              disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
              1040.0, 560.0, 624.0, 400.0, cam.data(), cw, ch);
        } else if (f < 8u) {
          project_display_into_camera(
              disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
              cam.data(), cw, ch, 68u, 203u, 944u, 545u, false, nullptr, 24u);
        } else if (f < 11u) {
          project_cropped_display_into_camera(
              disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
              460.0, 260.0, 744.0, 440.0, cam.data(), cw, ch);
        } else {
          project_display_into_camera(
              disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
              cam.data(), cw, ch, 68u, 203u, 944u, 545u, false, nullptr, 24u);
        }
      }

      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam.data(), cw, ch, cw * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      CHECK(fst.anchors_detected >= 4u);
      for (int c = 0; c < 8; ++c) {
        CHECK(std::isfinite(fst.corners_xy[c]) && std::abs(fst.corners_xy[c]) < 20000.0);
      }
      airgap_receiver_diagnostics_t dg{};
      CHECK(rx.diagnostics(dg) == AIRGAP_OK);
      if (dg.tiles_cropped > 150u) saw_closeup_partial = true;
      if (fst.anchors_detected >= 88u && dg.tiles_cropped == 0u) saw_full_91 = true;
    }
    CHECK(st == AIRGAP_COMPLETE);
    CHECK(saw_closeup_partial && saw_full_91);
    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }

  // 2. Multi-FPS Asynchronous RX Sweep (10 / 15 / 18 / 20 / 24 / 30 / 60 FPS RX vs 60 Hz TX across 4096 wrap, #5076)
  const double kRxFpsList[7] = {10.0, 15.0, 18.0, 20.0, 24.0, 30.0, 60.0};
  for (double rx_fps : kRxFpsList) {
    std::vector<uint8_t> payload(16384u);
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 65536u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, payload, "fps_v31.bin", sws.span()) == AIRGAP_OK);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 1080u;
    rcfg.max_camera_height = 952u;
    rcfg.max_transfer_bytes = 65536u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> f0(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> f1(f0.size()), fblend(f0.size());
    std::vector<uint8_t> cam(1080u * 768u * 4u);

    const double step_tx = 60.0 / rx_fps;
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t cap = 0u; cap < 64u && st != AIRGAP_COMPLETE; ++cap) {
      const double t_tx = 4091.23 + cap * (step_tx + 0.017);
      const uint32_t b_f = static_cast<uint32_t>(std::floor(t_tx));
      const double alpha = 0.34 * std::fmod(t_tx, 1.0);
      CHECK(tx.render_frame(b_f,      AIRGAP_PIXFMT_RGBA8, f0, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      CHECK(tx.render_frame(b_f + 1u, AIRGAP_PIXFMT_RGBA8, f1, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      const int w1 = static_cast<int>(std::round(alpha * 256.0));
      const int w0 = 256 - w1;
      for (size_t i = 0u; i < f0.size(); i += 4u) {
        fblend[i + 0u] = static_cast<uint8_t>((w0 * f0[i + 0u] + w1 * f1[i + 0u] + 128) >> 8);
        fblend[i + 1u] = static_cast<uint8_t>((w0 * f0[i + 1u] + w1 * f1[i + 1u] + 128) >> 8);
        fblend[i + 2u] = static_cast<uint8_t>((w0 * f0[i + 2u] + w1 * f1[i + 2u] + 128) >> 8);
        fblend[i + 3u] = 255u;
      }
      project_display_into_camera(
          fblend.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          cam.data(), 1080u, 768u, 78u, 118u, 924u, 533u, false, nullptr, 22u);
      airgap_frame_stats_t fst{};
      st = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam.data(), 1080u, 768u, 1080u * 4u, &fst);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      CHECK(fst.anchors_detected >= 85u);
    }
    CHECK(st == AIRGAP_COMPLETE);
    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }

  // 3. Live-iPhone-Matched 1080x952 (DN 79..247, blendAlpha=0.342, ~36.3 px/tile) >= 95% Lock Rate & Distinct Shell SNRs (#5077)
  {
    std::vector<uint8_t> payload(32768u);
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 65536u;
    size_t sws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, payload, "iphone_v31.bin", sws.span()) == AIRGAP_OK);

    airgap_config_t rcfg = airgap::default_config(AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_AUTO);
    rcfg.max_camera_width = 1080u;
    rcfg.max_camera_height = 952u;
    rcfg.max_transfer_bytes = 65536u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView rx;
    CHECK(rx.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> f0(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    std::vector<uint8_t> f1(f0.size()), fblend(f0.size());
    std::vector<uint8_t> cam(1080u * 952u * 4u);

    uint32_t total_ingested = 0u;
    uint32_t total_locked = 0u;
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t cap = 0u; cap < 64u && st != AIRGAP_COMPLETE; ++cap) {
      const uint32_t bf = 300u + static_cast<uint32_t>(std::floor(cap * 3.31));
      CHECK(tx.render_frame(bf,      AIRGAP_PIXFMT_RGBA8, f0, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      CHECK(tx.render_frame(bf + 1u, AIRGAP_PIXFMT_RGBA8, f1, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
      for (size_t i = 0u; i < f0.size(); i += 4u) {
        for (size_t c = 0u; c < 3u; ++c) {
          const double v = (1.0 - 0.342) * static_cast<double>(f0[i + c]) + 0.342 * static_cast<double>(f1[i + c]);
          const int dn = std::clamp(static_cast<int>(std::round(79.0 + (v / 255.0) * (247.0 - 79.0))), 0, 255);
          fblend[i + c] = static_cast<uint8_t>(dn);
        }
        fblend[i + 3u] = 255u;
      }
      const uint32_t jx = 68u + (cap % 5u) * 2u;
      const uint32_t jy = 200u + ((cap * 3u) % 7u) * 2u;
      project_display_into_camera(
          fblend.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          cam.data(), 1080u, 952u, jx, jy, 944u, 545u, false, nullptr, 38u);
      airgap_frame_stats_t fst{};
      const airgap_status_t cur = rx.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam.data(), 1080u, 952u, 1080u * 4u, &fst);
      if (cur == AIRGAP_COMPLETE) st = AIRGAP_COMPLETE;
      ++total_ingested;
      if (fst.anchors_detected >= 80u) ++total_locked;
    }
    CHECK(st == AIRGAP_COMPLETE);
    CHECK(total_locked * 100u >= 95u * total_ingested);

    airgap_receiver_diagnostics_t dg{};
    CHECK(rx.diagnostics(dg) == AIRGAP_OK);
    CHECK(dg.level_snr_db[0] > dg.level_snr_db[2]);
    CHECK(dg.level_snr_db[1] > 0.5);
    CHECK(dg.level_snr_db[2] > dg.level_snr_db[3]);
    CHECK(dg.level_snr_db[3] > 0.5);
    CHECK(dg.level_snr_db[4] == 0.0);

    std::vector<uint8_t> out(payload.size());
    size_t out_n = 0u;
    CHECK(rx.copy_payload(out, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(out == payload);
  }
}

static void test_r5_default_preset_adaptive_ws_premature_done_and_cpp20_wrappers() {
  // 1. [AG-P0-01]: airgap_config_init & airgap::default_config() default to AIRGAP_PRESET_CONTINUOUS (4)
  //    with compact 4.59 MiB mobile workspace at 1080x768 @ 65,472 B, and CONTINUOUS + ADAPTIVE_STREAM
  //    sender does NOT allocate multi-codec discrete Bobcat workspace!
  {
    airgap_config_t c_cfg{};
    airgap_config_init(&c_cfg);
    const airgap_config_t cpp_cfg = airgap::default_config();
    CHECK(c_cfg.preset == AIRGAP_PRESET_CONTINUOUS);
    CHECK(cpp_cfg.preset == AIRGAP_PRESET_CONTINUOUS);
    CHECK(std::memcmp(&c_cfg, &cpp_cfg, sizeof(c_cfg)) == 0);

    airgap_config_t rx_mob = airgap::default_config();
    rx_mob.max_camera_width = 1080u;
    rx_mob.max_camera_height = 768u;
    rx_mob.max_transfer_bytes = 65472u;
    const auto rx_mob_ws = airgap::receiver_workspace_bytes(rx_mob);
    std::printf("  [R5] Continuous mobile RX arena (1080x768 @ 65,472 B): %zu B (%.2f MiB)\n",
                rx_mob_ws.value, static_cast<double>(rx_mob_ws.value) / (1024.0 * 1024.0));
    CHECK(rx_mob_ws.ok() && rx_mob_ws.value <= 5033164u); // <= 4.80 MiB budget

    airgap_config_t rx_univ = airgap::default_config(AIRGAP_PRESET_BALANCED);
    rx_univ.max_camera_width = 1080u;
    rx_univ.max_camera_height = 768u;
    rx_univ.max_transfer_bytes = 65472u;
    const auto rx_univ_ws = airgap::receiver_workspace_bytes(rx_univ);
    std::printf("  [R5] Universal (BALANCED) RX arena (1080x768 @ 65,472 B): %zu B (%.2f MiB)\n",
                rx_univ_ws.value, static_cast<double>(rx_univ_ws.value) / (1024.0 * 1024.0));
    CHECK(rx_univ_ws.ok() && rx_univ_ws.value > rx_mob_ws.value + 6u * 1024u * 1024u);

    airgap_config_t rx_32_cont = airgap::default_config();
    rx_32_cont.max_camera_width = 1920u;
    rx_32_cont.max_camera_height = 1920u;
    rx_32_cont.max_transfer_bytes = AIRGAP_MAX_TRANSFER_BYTES;
    airgap_config_t rx_32_univ = rx_32_cont;
    rx_32_univ.preset = AIRGAP_PRESET_BALANCED;
    const auto ws_32_cont = airgap::receiver_workspace_bytes(rx_32_cont);
    const auto ws_32_univ = airgap::receiver_workspace_bytes(rx_32_univ);
    std::printf("  [R5] 1920x1920 @ 32 MiB RX arena: Continuous=%.2f MiB vs Universal=%.2f MiB (saved %.2f MiB)\n",
                static_cast<double>(ws_32_cont.value) / (1024.0 * 1024.0),
                static_cast<double>(ws_32_univ.value) / (1024.0 * 1024.0),
                static_cast<double>(ws_32_univ.value - ws_32_cont.value) / (1024.0 * 1024.0));
    CHECK(ws_32_cont.ok() && ws_32_univ.ok() && ws_32_univ.value > ws_32_cont.value + 28u * 1024u * 1024u);

    // CONTINUOUS + ENABLE_BEACON_RX vs CONTINUOUS + ADAPTIVE_STREAM must reserve identical lean Bobcat 64 B slot!
    airgap_config_t tx_bcn = airgap::default_config();
    tx_bcn.flags = AIRGAP_FLAG_ENABLE_BEACON_RX;
    tx_bcn.max_camera_width = 640u;
    tx_bcn.max_camera_height = 360u;
    airgap_config_t tx_ada = tx_bcn;
    tx_ada.flags = AIRGAP_FLAG_ADAPTIVE_STREAM;
    const auto sws_bcn = airgap::sender_workspace_bytes(tx_bcn, 16384u);
    const auto sws_ada = airgap::sender_workspace_bytes(tx_ada, 16384u);
    CHECK(sws_bcn.ok() && sws_ada.ok() && sws_bcn.value == sws_ada.value);

    // Unaligned C++20 std::span workspace rejection
    AlignedBuf raw_ws(rx_mob_ws.value + 64u);
    airgap::ReceiverView rx_unaligned;
    CHECK(rx_unaligned.init(rx_mob, std::span<uint8_t>(raw_ws.ptr + 1u, rx_mob_ws.value)) ==
          AIRGAP_ERR_UNALIGNED_WORKSPACE);
  }

  // 2. [AG-P0-02] & [AG-P1-03]: 50,000 B Continuous sender MUST NOT prematurely halt with AIRGAP_COMPLETE
  //    after 1 frame (8,552 B < 50,000 B) on a colliding/stale DONE beacon, MUST NOT falsely report
  //    grid_or_preset_changed == 1 under ADAPTIVE_STREAM, and MUST halt once >= 6 frames (51,312 B >= 50,000 B) emit!
  {
    uint64_t rng = 0x5235414750303032ULL;
    std::vector<uint8_t> payload(50000u);
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

    airgap_config_t scfg = airgap::default_config();
    scfg.flags = AIRGAP_FLAG_ADAPTIVE_STREAM;
    scfg.max_camera_width = 640u;
    scfg.max_camera_height = 360u;
    scfg.max_transfer_bytes = 65536u;

    const auto sws_res = airgap::sender_workspace_bytes(scfg, payload.size());
    CHECK(sws_res.ok());
    AlignedBuf sws(sws_res.value);
    airgap::SenderView tx;
    CHECK(tx.init(scfg, payload, "premature.bin", sws.span()) == AIRGAP_OK);

    airgap_manifest_t man{};
    CHECK(tx.manifest(man) == AIRGAP_OK && man.preset == AIRGAP_PRESET_CONTINUOUS);
    const uint32_t tag10 =
        ((static_cast<uint32_t>(man.sha256[0]) << 2u) |
         (static_cast<uint32_t>(man.sha256[1]) >> 6u)) & 0x3FFu;

    // Build colliding/stale DONE return beacon with coarse grid recommendation (tests AG-P1-03 no-op too!)
    airgap_beacon_state_t done_bcn{};
    done_bcn.recommended_grid = AIRGAP_GRID_COARSE_69X40;
    done_bcn.recommended_preset = AIRGAP_PRESET_SAFE;
    done_bcn.rx_locked = 1u;
    done_bcn.ack_done = 1u;
    done_bcn.sha256_tag = tag10;

    std::vector<uint8_t> bcn_rgba(640u * 360u * 4u);
    CHECK(airgap::render_beacon(done_bcn, AIRGAP_PIXFMT_RGBA8, 640u, 360u, bcn_rgba, 640u * 4u) == AIRGAP_OK);

    std::vector<uint8_t> disp(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    // Render frame 0 -> 8,552 B emitted (< 50,000 B): colliding DONE beacon MUST NOT stop transfer!
    CHECK(tx.render_frame(0u, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    airgap_sender_feedback_result_t sfb{};
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, bcn_rgba.data(), 640u, 360u, 640u * 4u, &sfb) == AIRGAP_OK);
    CHECK(sfb.beacon_detected == 1u);
    CHECK(sfb.transfer_complete == 0u);
    CHECK(sfb.grid_or_preset_changed == 0u);
    CHECK(sfb.active_preset == AIRGAP_PRESET_CONTINUOUS);

    // Render frames 1..4 -> 5 * 8,552 = 42,760 B emitted (< 50,000 B): still MUST NOT stop!
    for (uint32_t f = 1u; f <= 4u; ++f) {
      CHECK(tx.render_frame(f, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    }
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, bcn_rgba.data(), 640u, 360u, 640u * 4u, &sfb) == AIRGAP_OK);
    CHECK(sfb.transfer_complete == 0u);

    // Render frame 5 -> 6 * 8,552 = 51,312 B emitted (>= 50,000 B): DONE beacon MUST now complete!
    CHECK(tx.render_frame(5u, AIRGAP_PIXFMT_RGBA8, disp, AIRGAP_DEFAULT_WIDTH * 4u) == AIRGAP_OK);
    CHECK(tx.ingest_beacon(AIRGAP_PIXFMT_RGBA8, bcn_rgba.data(), 640u, 360u, 640u * 4u, &sfb) == AIRGAP_COMPLETE);
    CHECK(sfb.transfer_complete == 1u);
    CHECK(sfb.grid_or_preset_changed == 0u);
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
  test_r3_live_iphone_portrait_coldjoin_30fps_bright_autoexp();
  test_r3_continuous_dirty_arena_large_payload_and_occluded_anchors();
  test_r3_non_latch_epoch_corrupt_payload_and_wh_monotonic();
  test_r3_session_seed_and_frame_65536_rollover();
  test_r3_p2_bounds_overlap_glare_and_beacon_freshness();
  test_v21_rolling_shutter_60fps_any_crop_and_diagnostics();
  test_v22_closeup_micro_anchors_headerless_sync_and_2d_portrait_rs();
  test_v31_zoomout_pullback_multifps_and_iphone_lock();
  test_r5_default_preset_adaptive_ws_premature_done_and_cpp20_wrappers();
  std::printf("airgap_tests: ALL UNIT, CROSS-ISA, ABI & ZERO-ALLOC GATES PASSED (active=%s)\n",
              airgap_backend_name(airgap_active_backend(AIRGAP_BACKEND_AUTO)));
  return 0;
}
