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
  CHECK(std::strcmp(airgap_version_string(), "1.0.0") == 0);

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
      {AIRGAP_PRESET_SAFE,     AIRGAP_PRESET_BALANCED, AIRGAP_PIXFMT_GRAY8, 0u,     19u},
      {AIRGAP_PRESET_SAFE,     AIRGAP_PRESET_BALANCED, AIRGAP_PIXFMT_RGB8,  6123u,  37u},
      {AIRGAP_PRESET_BALANCED, AIRGAP_PRESET_SAFE,     AIRGAP_PIXFMT_RGBA8, 25000u, 64u},
      {AIRGAP_PRESET_TURBO,    AIRGAP_PRESET_BALANCED, AIRGAP_PIXFMT_BGRA8, 52000u, 13u},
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

} // namespace

int main() {
  test_digests_and_eotf();
  test_cross_isa_dsp_and_theorems();
  test_hostile_abi_contracts();
  test_zero_alloc_end_to_end_presets();
  std::printf("airgap_tests: ALL UNIT, CROSS-ISA, ABI & ZERO-ALLOC GATES PASSED (active=%s)\n",
              airgap_backend_name(airgap_active_backend(AIRGAP_BACKEND_AUTO)));
  return 0;
}
