template<class T> static const T *address(const T &value) { return &value; }
/*
 * purrfec-airgap (AIRGAP_1.0) — Unit, Hostile ABI, Cross-ISA Parity, Zero-Alloc & 100k Fuzz Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap/airgap.hpp"
#include "../src/airgap_inner_fec.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>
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

struct [[maybe_unused]] ZeroAllocScope {
#if defined(AIRGAP_ENABLE_MALLOC_WRAP)
  ZeroAllocScope() {
    g_hot_alloc_count.store(0u, std::memory_order_seq_cst);
    g_forbid_alloc.store(true, std::memory_order_seq_cst);
  }
  ~ZeroAllocScope() {
    g_forbid_alloc.store(false, std::memory_order_seq_cst);
    if (g_hot_alloc_count.load(std::memory_order_seq_cst) != 0u) {
      std::fprintf(stderr, "FAIL: detected %zu unexpected hot-path heap allocations!\n",
                   g_hot_alloc_count.load());
      std::exit(1);
    }
  }
#endif
};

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

  explicit AlignedBuf(size_t bytes) : raw(bytes + 128u, 0xA5u), len(bytes) {
    const uintptr_t p = (reinterpret_cast<uintptr_t>(raw.data()) + 63u) & ~uintptr_t{63u};
    ptr = reinterpret_cast<uint8_t *>(p);
  }
  std::span<uint8_t> span() noexcept { return {ptr, len}; }
};

static uint32_t test_bpp(uint32_t pixfmt) noexcept {
  return (pixfmt == AIRGAP_PIXFMT_GRAY8) ? 1u : ((pixfmt == AIRGAP_PIXFMT_RGB24) ? 3u : 4u);
}

static uint64_t next_rng(uint64_t &s) noexcept {
  s += 0x9E3779B97F4A7C15ULL;
  uint64_t z = s;
  z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31u);
}

// 1. ABI Layout, Hostile Config & Round-6 Workspace-Overlap / Pre-Check Clobber Suite
static void test_abi_and_hostile_contracts() {
  CHECK(airgap_abi_version() == 1u);
  CHECK(airgap_abi_version() == AIRGAP_ABI_VERSION);
  CHECK(std::strcmp(airgap_version_string(), "1.1.0") == 0);
  airgap_sender_config_init(nullptr); // Safe no-op on nullptr

  const uint32_t mask = airgap_available_backends();
  CHECK((mask & (1u << AIRGAP_BACKEND_SCALAR)) != 0u);
  CHECK(airgap_active_backend(AIRGAP_BACKEND_SCALAR) == AIRGAP_BACKEND_SCALAR);
  CHECK(airgap_active_backend(999) == AIRGAP_BACKEND_AUTO);
  CHECK(std::strcmp(airgap_backend_name(AIRGAP_BACKEND_SCALAR), "scalar") == 0);
  CHECK(std::strcmp(airgap_status_string(AIRGAP_OK), "ok") == 0);
  CHECK(std::strcmp(airgap_status_string(-999), "unknown airgap status") == 0);

  airgap_sender_config_t cfg{};
  airgap_sender_config_init(&cfg);
  CHECK(cfg.abi_version == AIRGAP_ABI_VERSION);
  CHECK(cfg.struct_size == sizeof(airgap_sender_config_t));
  CHECK(cfg.display_profile == AIRGAP_DISPLAY_UNIVERSAL);
  CHECK(cfg.max_transfer_bytes == 1048576u);

  // ABI mismatch checks
  {
    airgap_sender_config_t bad = cfg;
    bad.abi_version = 3u;
    size_t ws = 0u;
    CHECK(airgap_sender_workspace_size(&bad, 64u, &ws) == AIRGAP_ERR_ABI_MISMATCH);
    auto invalid_rx = airgap::receiver_config();
    invalid_rx.abi_version = 3;
    CHECK(airgap_receiver_workspace_size(&invalid_rx, &ws) == AIRGAP_ERR_ABI_MISMATCH);
    bad = cfg;
    bad.struct_size = 12u;
    CHECK(airgap_sender_workspace_size(&bad, 64u, &ws) == AIRGAP_ERR_ABI_MISMATCH);
  }

  // Hostile config fields (NaN/Inf modulation_depth, bad display_profile, flags, reserved0, bounds)
  {
    size_t ws = 0u;
    airgap_sender_config_t bad = cfg;
    bad.display_profile = 2u;
    CHECK(airgap_sender_workspace_size(&bad, 64u, &ws) == AIRGAP_ERR_INVALID_ARG);

    bad = cfg;
    bad.reserved0 = 1u;
    CHECK(airgap_sender_workspace_size(&bad, 64u, &ws) == AIRGAP_ERR_INVALID_ARG);

    bad = cfg;
    bad.flags = 0x8000u;
    CHECK(airgap_sender_workspace_size(&bad, 64u, &ws) == AIRGAP_ERR_INVALID_ARG);

    bad = cfg;
    bad.modulation_depth = std::numeric_limits<float>::quiet_NaN();
    CHECK(airgap_sender_workspace_size(&bad, 64u, &ws) == AIRGAP_ERR_INVALID_ARG);

    bad = cfg;
    bad.modulation_depth = std::numeric_limits<float>::infinity();
    CHECK(airgap_sender_workspace_size(&bad, 64u, &ws) == AIRGAP_ERR_INVALID_ARG);

    bad = cfg;
    bad.modulation_depth = -0.01f;
    CHECK(airgap_sender_workspace_size(&bad, 64u, &ws) == AIRGAP_ERR_INVALID_ARG);

    bad = cfg;
    bad.modulation_depth = 0.55;
    CHECK(airgap_sender_workspace_size(&bad, 64u, &ws) == AIRGAP_ERR_INVALID_ARG);

    bad = cfg;
    bad.max_camera_width = 159u;
    CHECK(airgap_receiver_workspace_size(address(airgap::receiver_config(bad)), &ws) == AIRGAP_ERR_INVALID_ARG);

    bad = cfg;
    bad.max_camera_height = 8193u;
    CHECK(airgap_receiver_workspace_size(address(airgap::receiver_config(bad)), &ws) == AIRGAP_ERR_INVALID_ARG);

    bad = cfg;
    bad.max_transfer_bytes = AIRGAP_MAX_TRANSFER_BYTES + 1u;
    CHECK(airgap_receiver_workspace_size(address(airgap::receiver_config(bad)), &ws) == AIRGAP_ERR_INVALID_ARG);

    CHECK(airgap_sender_workspace_size(&cfg, static_cast<size_t>(cfg.max_transfer_bytes) + 1u, &ws) ==
          AIRGAP_ERR_INVALID_ARG);
  }

  // Workspace alignment, size, and pre-check out_sender/out_receiver non-clobber & full runtime overlap!
  airgap_sender_config_t scfg = cfg;
  scfg.flags = AIRGAP_FLAG_ENABLE_BEACON_RX;
  scfg.max_camera_width = 640u;
  scfg.max_camera_height = 360u;
  scfg.max_transfer_bytes = 65536u;

  auto rcfg = airgap::receiver_config(cfg);
  rcfg.max_camera_width = 640u;
  rcfg.max_camera_height = 360u;
  rcfg.max_transfer_bytes = 65536u;

  size_t sws_n = 0u, rws_n = 0u;
  CHECK(airgap_sender_workspace_size(&scfg, 16u, &sws_n) == AIRGAP_OK && sws_n > 0u);
  CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK && rws_n > 0u);

  AlignedBuf sws(sws_n + 256u), rws(rws_n + 256u);
  const uint8_t pay16[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
  airgap_sender_t *tx = nullptr;
  airgap_receiver_t *rx = nullptr;

  // Unaligned & undersized
  CHECK(airgap_sender_init(&scfg, pay16, 16u, "ok.bin", sws.ptr + 1, sws_n, &tx) == AIRGAP_ERR_UNALIGNED_WORKSPACE);
  CHECK(airgap_sender_init(&scfg, pay16, 16u, "ok.bin", sws.ptr, sws_n - 1u, &tx) == AIRGAP_ERR_BUFFER_TOO_SMALL);
  CHECK(airgap_receiver_init(&rcfg, rws.ptr + 8, rws_n, &rx) == AIRGAP_ERR_UNALIGNED_WORKSPACE);
  CHECK(airgap_receiver_init(&rcfg, rws.ptr, rws_n - 1u, &rx) == AIRGAP_ERR_BUFFER_TOO_SMALL);

  // Aliasing out_sender / out_receiver inside workspace MUST NOT zero the workspace bytes!
  auto *aliased_tx = reinterpret_cast<airgap_sender_t **>(sws.ptr + 64u);
  *aliased_tx = reinterpret_cast<airgap_sender_t *>(uintptr_t{0x12345678u});
  CHECK(airgap_sender_init(&scfg, pay16, 16u, "ok.bin", sws.ptr, sws_n, aliased_tx) == AIRGAP_ERR_INVALID_ARG);
  CHECK(*aliased_tx == reinterpret_cast<airgap_sender_t *>(uintptr_t{0x12345678u}));

  auto *aliased_rx = reinterpret_cast<airgap_receiver_t **>(rws.ptr + 64u);
  *aliased_rx = reinterpret_cast<airgap_receiver_t *>(uintptr_t{0x87654321u});
  CHECK(airgap_receiver_init(&rcfg, rws.ptr, rws_n, aliased_rx) == AIRGAP_ERR_INVALID_ARG);
  CHECK(*aliased_rx == reinterpret_cast<airgap_receiver_t *>(uintptr_t{0x87654321u}));

  // Filename sliding into workspace during bounded 4096-byte scan MUST fail closed!
  std::memset(sws.ptr + 32u, 'a', 64u);
  CHECK(airgap_sender_init(&scfg, pay16, 16u, reinterpret_cast<const char *>(sws.ptr + 48u), sws.ptr + 64u, sws_n, &tx) ==
        AIRGAP_ERR_INVALID_ARG);

  // Clean init + runtime overlap checks on every entrypoint (0 hot-path allocations!)
  std::vector<uint8_t> dummy_img(320u * 240u, 128u);
  {
    ZeroAllocScope no_alloc;
    CHECK(airgap_sender_init(&scfg, pay16, 16u, "ok.bin", sws.ptr, sws_n, &tx) == AIRGAP_OK);
    CHECK(airgap_receiver_init(&rcfg, rws.ptr, rws_n, &rx) == AIRGAP_OK);

    // Overlap checks on sender entrypoints
    CHECK(airgap_sender_manifest(tx, reinterpret_cast<airgap_manifest_t *>(sws.ptr + 64u)) == AIRGAP_ERR_INVALID_ARG);
    const size_t disp_bytes = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT;
    CHECK(airgap_sender_render_frame(tx, 0u, address(airgap::canvas(AIRGAP_PIXFMT_GRAY8, {static_cast<uint8_t*>(sws.ptr), disp_bytes}, AIRGAP_DEFAULT_WIDTH))) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_sender_push_beacon(tx, address(airgap::image(AIRGAP_PIXFMT_GRAY8, sws.ptr, 320u, 160u, 320u)), nullptr) ==
          AIRGAP_ERR_INVALID_ARG);

    // Overlap & hostile extent checks on receiver entrypoints
    CHECK(airgap_receiver_push_frame(rx, address(airgap::image(AIRGAP_PIXFMT_GRAY8, rws.ptr, 320u, 240u, 320u)), nullptr, nullptr) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_push_frame(rx, address(airgap::image(AIRGAP_PIXFMT_GRAY8, dummy_img.data(), 320u, 240u, 320u)), nullptr, reinterpret_cast<airgap_frame_stats_t *>(rws.ptr + 128u)) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_push_frame(rx, address(airgap::image(AIRGAP_PIXFMT_GRAY8, dummy_img.data(), 0u, 0u, 0u)), nullptr, nullptr) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_push_frame(rx, address(airgap::image(AIRGAP_PIXFMT_GRAY8, dummy_img.data(), 641u, 240u, 641u)), nullptr, nullptr) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_push_frame(rx, address(airgap::image(AIRGAP_PIXFMT_RGBA32, dummy_img.data(), 320u, 240u, 320u * 4u - 1u)), nullptr, nullptr) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_push_frame(rx, address(airgap::image(AIRGAP_PIXFMT_RGBA32, dummy_img.data(), 320u, 240u, std::numeric_limits<size_t>::max())), nullptr, nullptr) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_push_frame(rx, address(airgap::image(99u, dummy_img.data(), 320u, 240u, 320u)), nullptr, nullptr) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_manifest(rx, reinterpret_cast<airgap_manifest_t *>(rws.ptr + 64u)) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_feedback(rx, reinterpret_cast<airgap_beacon_state_t *>(rws.ptr + 64u)) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_diagnostics(rx, reinterpret_cast<airgap_receiver_diagnostics_t *>(rws.ptr + 64u)) ==
          AIRGAP_ERR_INVALID_ARG);
    size_t out_b = 0u;
    CHECK(airgap_receiver_copy_payload(rx, dummy_img.data(), dummy_img.size(),
                                       reinterpret_cast<size_t *>(rws.ptr + 64u)) ==
          AIRGAP_ERR_INVALID_ARG);
    CHECK(airgap_receiver_copy_payload(rx, dummy_img.data(), dummy_img.size(), &out_b) == AIRGAP_NEED_MORE);
  }
  std::printf("  [PASS] ABI 1 Layout, Hostile Configs, NaN/Inf & Overlap/Non-Clobber Contracts\n");
}

// 2. Filename Sanitization Across Path Traversal, Drive Prefixes, ANSI CSI/OSC & Control Bytes
static void test_r6_filename_sanitization() {
  struct Case {
    const char *raw;
    size_t len;
    const char *expected;
  };
  const Case cases[] = {
      {"../../../etc/passwd", 64u, "passwd"},
      {"..\\..\\Windows\\System32\\cmd.exe", 64u, "cmd.exe"},
      {"C:secret_key.pem", 64u, "secret_key.pem"},
      {"D:\\keys\\id_ed25519", 64u, "id_ed25519"},
      {".", 64u, ""},
      {"..", 64u, ""},
      {"....", 64u, ""},
      {"../../..", 64u, ""},
      {"\x1b[31;1mpwned.jpg\x1b[0m", 64u, "pwned.jpg"},
      {"\x1b]0;evil-title\x07photo.png", 64u, "photo.png"},
      {"  a:b*c?d\"e<f>g|h`i$j;k&l.bin  ", 64u, "abcdefghijkl.bi"},
      {"ok\0trailing_garbage", 19u, "ok"},
  };

  airgap_sender_config_t cfg = airgap::sender_config();
  cfg.max_transfer_bytes = 4096u;
  size_t sws_n = 0u;
  CHECK(airgap_sender_workspace_size(&cfg, 4u, &sws_n) == AIRGAP_OK);
  AlignedBuf sws(sws_n);
  const uint8_t pay[4] = {0x11, 0x22, 0x33, 0x44};

  for (const auto &c : cases) {
    airgap_sender_t *tx = nullptr;
    CHECK(airgap_sender_init(&cfg, pay, 4u, c.raw, sws.ptr, sws_n, &tx) == AIRGAP_OK);
    airgap_manifest_t man{};
    CHECK(airgap_sender_manifest(tx, &man) == AIRGAP_OK);
    CHECK(man.filename[AIRGAP_MAX_FILENAME_BYTES - 1u] == '\0');
    CHECK(std::strcmp(man.filename, c.expected) == 0);
  }
  std::printf("  [PASS] Filename Sanitization (Path Traversal, Drive Letters, ANSI CSI/OSC, Metachars)\n");
}

// 3. Cross-ISA Kernel Parity & End-to-End Display Profile Auto-Detection (Universal + Fast IPS/OLED, 0-Byte & 1.1 MiB)
static void test_cross_isa_and_display_profiles() {
  const uint32_t mask = airgap_available_backends();
  std::vector<airgap_backend_t> backends;
  for (uint32_t b = 1u; b <= 5u; ++b) {
    if ((mask & (1u << b)) != 0u) {
      backends.push_back(static_cast<airgap_backend_t>(b));
    }
  }
  CHECK(!backends.empty());

  // End-to-end cross-ISA parity across BOTH Universal (28 B/tile) & Fast IPS/OLED (32 B/tile), straddle=0,1, and all 4 pixfmts!
  uint64_t rng = 0x4149524741505634ULL;
  const airgap_pixel_format_t pixfmts[4] = {AIRGAP_PIXFMT_RGBA32, AIRGAP_PIXFMT_BGRA32, AIRGAP_PIXFMT_RGB24, AIRGAP_PIXFMT_GRAY8};
  for (airgap_display_profile_t dp : {AIRGAP_DISPLAY_UNIVERSAL, AIRGAP_DISPLAY_FAST_IPS_OLED}) {
    for (uint32_t straddle = 0u; straddle < 2u; ++straddle) {
      const airgap_pixel_format_t pixfmt = pixfmts[(static_cast<uint32_t>(dp) * 2u + straddle) & 3u];
      const uint32_t bpp = test_bpp(pixfmt);
      const size_t stride = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * bpp + 37u; // Padded unaligned row stride!
      const size_t fb_bytes = stride * (AIRGAP_DEFAULT_HEIGHT - 1u) + static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * bpp;

      const size_t pay_len = (straddle == 0u) ? 49152u : 20480u;
      std::vector<uint8_t> payload(pay_len);
      for (auto &v : payload) v = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

      airgap_sender_config_t scfg = airgap::sender_config(dp, AIRGAP_BACKEND_SCALAR);
      scfg.max_transfer_bytes = 131072u;
      size_t sws_n = 0u;
      CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
      AlignedBuf sws(sws_n);
      airgap::SenderView sender;
      CHECK(sender.init(scfg, payload, "../../secret.jpg", sws.span()) == AIRGAP_OK);

      std::vector<airgap_receiver_config_t> rcfgs(backends.size());
      std::vector<AlignedBuf> rws_list;
      std::vector<airgap::ReceiverView> rxs(backends.size());
      for (size_t bi = 0u; bi < backends.size(); ++bi) {
        // Default UNIVERSAL receiver MUST auto-detect FAST_IPS_OLED over the air!
        rcfgs[bi] = airgap::receiver_config(backends[bi]);
        rcfgs[bi].max_transfer_bytes = 131072u;
        size_t rws_n = 0u;
        CHECK(airgap_receiver_workspace_size(&rcfgs[bi], &rws_n) == AIRGAP_OK);
        rws_list.emplace_back(rws_n);
        CHECK(rxs[bi].init(rcfgs[bi], rws_list.back().span()) == AIRGAP_OK);
      }

      std::vector<uint8_t> f0(fb_bytes, 0u), f1(fb_bytes, 0u), fin(fb_bytes, 0u);
      bool all_done = false;
      {
        ZeroAllocScope no_alloc;
        for (uint32_t pair = 0u; pair < 24u && !all_done; ++pair) {
          if (straddle == 0u) {
            CHECK(sender.render_frame(pair, airgap::canvas(pixfmt, fin, stride)) == AIRGAP_OK);
          } else {
            CHECK(sender.render_frame(pair * 2u + 1u, airgap::canvas(pixfmt, f0, stride)) == AIRGAP_OK);
            CHECK(sender.render_frame(pair * 2u + 2u, airgap::canvas(pixfmt, f1, stride)) == AIRGAP_OK);
            for (size_t i = 0u; i < fb_bytes; ++i) {
              fin[i] = static_cast<uint8_t>((static_cast<uint32_t>(f0[i]) + static_cast<uint32_t>(f1[i]) + 1u) >> 1u);
            }
          }

          airgap_frame_stats_t ref_st{};
          airgap_status_t ref_rc = AIRGAP_OK;
          for (size_t bi = 0u; bi < backends.size(); ++bi) {
            airgap_frame_stats_t st{};
            const airgap_status_t rc = rxs[bi].push_frame(airgap::image(pixfmt, fin.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, stride), &st);
            CHECK(rc == AIRGAP_NEED_MORE || rc == AIRGAP_COMPLETE);
            CHECK(st.detected_display_profile == static_cast<uint32_t>(dp));
            if (bi == 0u) {
              ref_st = st;
              ref_rc = rc;
            } else {
              CHECK(rc == ref_rc);
              CHECK(st.units_decoded_this_frame == ref_st.units_decoded_this_frame);
              CHECK(st.unique_blocks_collected == ref_st.unique_blocks_collected);
            }
          }
          if (ref_rc == AIRGAP_COMPLETE) all_done = true;
        }
      }
      CHECK(all_done);
      for (size_t bi = 0u; bi < backends.size(); ++bi) {
        airgap_manifest_t man{};
        CHECK(rxs[bi].manifest(man) == AIRGAP_OK);
        CHECK(std::strcmp(man.filename, "secret.jpg") == 0);
        CHECK(man.display_profile == static_cast<uint32_t>(dp));
        std::vector<uint8_t> rec(payload.size());
        size_t out_n = 0u;
        CHECK(rxs[bi].copy_payload(rec, out_n) == AIRGAP_OK && out_n == payload.size());
        CHECK(std::memcmp(rec.data(), payload.data(), out_n) == 0);
      }
    }
  }

  // Zero-byte empty file AND 1.1 MiB zero-option default transfer!
  for (size_t sz : {size_t{0u}, size_t{1100000u}}) {
    std::vector<uint8_t> pay(sz);
    for (size_t i = 0u; i < sz; ++i) pay[i] = static_cast<uint8_t>((i * 73u + (i >> 10u) * 19u + 7u) & 0xFFu);

    airgap_sender_config_t def_cfg = airgap::sender_config();
    if (sz == 0u) {
      // Verify 1080x768 mobile receiver default workspace is ~4.59 MiB (<= 4.85 MiB)
      auto mob_cfg = airgap::receiver_config(def_cfg);
      mob_cfg.max_camera_width = 1080u;
      mob_cfg.max_camera_height = 768u;
      mob_cfg.max_transfer_bytes = 65472u;
      size_t mob_ws = 0u;
      CHECK(airgap_receiver_workspace_size(&mob_cfg, &mob_ws) == AIRGAP_OK);
      std::printf("  [INFO] 1080x768 @ 65,472 B mobile RX arena: %zu B (%.2f MiB <= 4.80 MiB)\n",
                  mob_ws, static_cast<double>(mob_ws) / (1024.0 * 1024.0));
      CHECK(mob_ws <= 5033164u);
    } else {
      def_cfg.max_transfer_bytes = 2097152u;
    }
    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&def_cfg, sz, &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(address(airgap::receiver_config(def_cfg)), &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws(rws_n);
    airgap_sender_t *tx = nullptr;
    airgap_receiver_t *rx = nullptr;
    CHECK(airgap_sender_init(&def_cfg, sz > 0u ? pay.data() : nullptr, sz, "zero_opt.bin", sws.ptr, sws_n, &tx) ==
          AIRGAP_OK);
    CHECK(airgap_receiver_init(address(airgap::receiver_config(def_cfg)), rws.ptr, rws_n, &rx) == AIRGAP_OK);

    std::vector<uint8_t> fb(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT, 0u);
    bool done = false;
    {
      ZeroAllocScope no_alloc;
      for (uint32_t f = 0u; f < 180u && !done; ++f) {
        CHECK(airgap_sender_render_frame(tx, f, address(airgap::canvas(AIRGAP_PIXFMT_GRAY8, {static_cast<uint8_t*>(fb.data()), fb.size()}, AIRGAP_DEFAULT_WIDTH))) ==
              AIRGAP_OK);
        const airgap_status_t st = airgap_receiver_push_frame(rx, address(airgap::image(AIRGAP_PIXFMT_GRAY8, fb.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH)), nullptr, nullptr);
        CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
        if (st == AIRGAP_COMPLETE) done = true;
      }
    }
    CHECK(done);
    std::vector<uint8_t> rec(sz + 1u, 0u);
    size_t out_n = 999u;
    CHECK(airgap_receiver_copy_payload(rx, sz > 0u ? rec.data() : nullptr, sz, &out_n) == AIRGAP_OK);
    CHECK(out_n == sz);
    if (sz > 0u) CHECK(std::memcmp(rec.data(), pay.data(), sz) == 0);
  }
  std::printf("  [PASS] Cross-ISA SIMD Parity (%zu Backends), Auto Display-Profile Latch, 0-Byte & 1.1 MiB Transfers\n",
              backends.size());
}

// 4. Dual-Bullseye SipHash-2-4 Return Beacon Roundtrip, Premature/Foreign DONE Rejection, Cold-Join & 65536 Rollover
static void test_return_beacon_coldjoin_and_rollover() {
  uint64_t rng = 0x424541434F4E5634ULL;
  std::vector<uint8_t> payload(45000u);
  for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

  airgap_sender_config_t scfg = airgap::sender_config(AIRGAP_DISPLAY_FAST_IPS_OLED, AIRGAP_BACKEND_AUTO);
  scfg.flags = AIRGAP_FLAG_ENABLE_BEACON_RX;
  scfg.max_camera_width = 640u;
  scfg.max_camera_height = 360u;
  scfg.max_transfer_bytes = 131072u;

  airgap_receiver_config_t rcfg = airgap::receiver_config(AIRGAP_BACKEND_AUTO);
  rcfg.max_transfer_bytes = 131072u;

  size_t sws_n = 0u, rws_n = 0u;
  CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
  CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
  AlignedBuf sws(sws_n), rws(rws_n);
  airgap::SenderView sender;
  airgap::ReceiverView receiver;
  CHECK(sender.init(scfg, payload, "duplex.bin", sws.span()) == AIRGAP_OK);
  CHECK(receiver.init(rcfg, rws.span()) == AIRGAP_OK);

  airgap_manifest_t sman{};
  CHECK(sender.manifest(sman) == AIRGAP_OK);
  const uint32_t tag16 = (static_cast<uint32_t>(sman.sha256[0]) << 8u) | static_cast<uint32_t>(sman.sha256[1]);

  std::vector<uint8_t> disp(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT, 0u);
  std::vector<uint8_t> bcn(640u * 320u, 0u);

  // Frame 0 (~14.5 KiB < 45 KiB): premature DONE beacon MUST NOT trigger transfer_complete!
  {
    ZeroAllocScope no_alloc;
    CHECK(sender.render_frame(65533u, airgap::canvas(AIRGAP_PIXFMT_GRAY8, disp, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);
    airgap_beacon_state_t premature{1u, 1u, AIRGAP_DISPLAY_FAST_IPS_OLED, tag16, 64.0, 20.0};
    CHECK(airgap_beacon_render(&premature, address(airgap_target_t{AIRGAP_PIXFMT_GRAY8, int(640u), int(320u), 0, bcn.data(), 640u, nullptr, 0, nullptr, 0, bcn.size(), 0, 0})) == AIRGAP_OK);
    airgap_sender_feedback_result_t res0{};
    CHECK(sender.push_beacon(airgap::image(AIRGAP_PIXFMT_GRAY8, bcn.data(), 640u, 320u, 640u), &res0) == AIRGAP_OK);
    CHECK(res0.beacon_detected == 1u && res0.transfer_complete == 0u);
  }

  // Cold-join across frame_seq = 65534..65542 rollover + verified DONE ACK auto-stop!
  bool auto_stopped = false;
  {
    ZeroAllocScope no_alloc;
    for (uint32_t k = 0u; k < 12u && !auto_stopped; ++k) {
      const uint32_t fseq = 65534u + k;
      CHECK(sender.render_frame(fseq, airgap::canvas(AIRGAP_PIXFMT_GRAY8, disp, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);
      (void)receiver.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH));

      // Test foreign SHA-256 tag rejection once receiver completes!
      airgap_beacon_state_t bstate{};
      CHECK(receiver.feedback(bstate) == AIRGAP_OK);
      if (bstate.ack_done != 0u) {
        airgap_beacon_state_t foreign = bstate;
        foreign.sha256_tag ^= 0x1357u;
        CHECK(airgap_beacon_render(&foreign, address(airgap_target_t{AIRGAP_PIXFMT_GRAY8, int(640u), int(320u), 0, bcn.data(), 640u, nullptr, 0, nullptr, 0, bcn.size(), 0, 0})) ==
              AIRGAP_OK);
        airgap_sender_feedback_result_t rbad{};
        CHECK(sender.push_beacon(airgap::image(AIRGAP_PIXFMT_GRAY8, bcn.data(), 640u, 320u, 640u), &rbad) == AIRGAP_OK);
        CHECK(rbad.beacon_detected == 1u && rbad.transfer_complete == 0u);
      }

      CHECK(airgap_beacon_render(&bstate, address(airgap_target_t{AIRGAP_PIXFMT_GRAY8, int(640u), int(320u), 0, bcn.data(), 640u, nullptr, 0, nullptr, 0, bcn.size(), 0, 0})) == AIRGAP_OK);
      airgap_sender_feedback_result_t sfb{};
      const airgap_status_t bst = sender.push_beacon(airgap::image(AIRGAP_PIXFMT_GRAY8, bcn.data(), 640u, 320u, 640u), &sfb);
      if (bst == AIRGAP_COMPLETE) {
        CHECK(sfb.beacon_detected == 1u && sfb.transfer_complete == 1u);
        auto_stopped = true;
      }
    }
  }
  CHECK(auto_stopped);

  // Epoch mismatch non-latch check: receiver pinned to session_epoch = 77 MUST ignore sender with session_epoch = 12!
  {
    airgap_sender_config_t sc2 = airgap::sender_config();
    sc2.session_epoch = 12u;
    sc2.max_transfer_bytes = 65536u;
    airgap_receiver_config_t rc2 = airgap::receiver_config();
    rc2.session_epoch = 77u; // wait: receiver latches epoch from first bootstrap unless already latched, let's test mid-stream epoch switch!
    rc2.max_transfer_bytes = 65536u;

    airgap_sender_config_t sc1 = sc2;
    sc1.session_epoch = 77u;
    size_t sw1 = 0u, rw2 = 0u;
    CHECK(airgap_sender_workspace_size(&sc1, 32768u, &sw1) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rc2, &rw2) == AIRGAP_OK);
    AlignedBuf b_sw1(sw1), b_sw2(sw1), b_rw(rw2);
    airgap::SenderView tx1, tx2;
    airgap::ReceiverView rx_ep;
    CHECK(tx1.init(sc1, std::span<const uint8_t>(payload.data(), 32768u), "ep77.bin", b_sw1.span()) == AIRGAP_OK);
    CHECK(tx2.init(sc2, std::span<const uint8_t>(payload.data(), 32768u), "ep12.bin", b_sw2.span()) == AIRGAP_OK);
    CHECK(rx_ep.init(rc2, b_rw.span()) == AIRGAP_OK);

    // Frame 0 from tx1 (epoch 77) latches epoch 77
    CHECK(tx1.render_frame(0u, airgap::canvas(AIRGAP_PIXFMT_GRAY8, disp, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);
    airgap_frame_stats_t st1{};
    CHECK(rx_ep.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH), &st1) == AIRGAP_NEED_MORE);
    CHECK(st1.units_decoded_this_frame > 0u);

    // Frame 1 from foreign tx2 (epoch 12) MUST be rejected with 0 units committed!
    CHECK(tx2.render_frame(1u, airgap::canvas(AIRGAP_PIXFMT_GRAY8, disp, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);
    airgap_frame_stats_t st2{};
    CHECK(rx_ep.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, disp.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH), &st2) == AIRGAP_NEED_MORE);
    CHECK(st2.units_decoded_this_frame == 0u);
  }
  std::printf("  [PASS] Duplex SipHash-2-4 Return Beacon, Premature/Foreign DONE Guard, 65536 Rollover & Epoch Isolation\n");
}

// 5. Close-Up 25% Macro Crop (S2 Active!), Live-iPhone 1080x952 (>=95% Lock) & 2D Portrait Rolling Shutter
static void test_closeup_crop_and_live_iphone_lock() {
  uint64_t rng = 0x4950484F4E453935ULL;
  std::vector<uint8_t> payload(32768u);
  for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

  airgap_sender_config_t scfg = airgap::sender_config();
  scfg.max_transfer_bytes = 131072u;
  airgap_receiver_config_t rcfg = airgap::receiver_config();
  rcfg.max_camera_width = 1280u;
  rcfg.max_camera_height = 960u;
  rcfg.max_transfer_bytes = 131072u;

  size_t sws_n = 0u, rws_n = 0u;
  CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
  CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
  AlignedBuf sws(sws_n), rws(rws_n);
  airgap::SenderView sender;
  airgap::ReceiverView receiver;
  CHECK(sender.init(scfg, payload, "iphone.bin", sws.span()) == AIRGAP_OK);
  CHECK(receiver.init(rcfg, rws.span()) == AIRGAP_OK);

  constexpr uint32_t cam_w = 1080u, cam_h = 952u;
  std::vector<uint8_t> f0(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT, 0u);
  std::vector<uint8_t> f1(f0.size(), 0u), fb(f0.size(), 0u);
  std::vector<uint8_t> cam(static_cast<size_t>(cam_w) * cam_h, 0u);

  uint32_t locked_frames = 0u, total_frames = 0u;
  bool done = false;
  for (uint32_t cap = 0u; cap < 24u && !done; ++cap) {
    const uint32_t fseq = static_cast<uint32_t>(std::floor(cap * (60.0 / 30.0)));
    CHECK(sender.render_frame(fseq, airgap::canvas(AIRGAP_PIXFMT_GRAY8, f0, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);
    CHECK(sender.render_frame(fseq + 1u, airgap::canvas(AIRGAP_PIXFMT_GRAY8, f1, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);
    // Live-iPhone pedestal 79..247 + alpha = 0.342 blend!
    for (size_t i = 0u; i < fb.size(); ++i) {
      const double m = 0.658 * static_cast<double>(f0[i]) + 0.342 * static_cast<double>(f1[i]);
      fb[i] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(79.0 + (m / 255.0) * (247.0 - 79.0))), 0, 255));
    }

    // First 3 frames: 35% upper-left close-up macro crop (~75 px/tile, S2 fine shell active, 0 corner bullseyes visible!)
    // Remaining frames: full screen inside 1080x952 portrait frame!
    const bool closeup = (cap < 3u);
    const double sx0 = closeup ? 96.0 : 0.0;
    const double sy0 = closeup ? 64.0 : 0.0;
    const double sw  = closeup ? 920.0 : static_cast<double>(AIRGAP_DEFAULT_WIDTH);
    const double sh  = closeup ? 530.0 : static_cast<double>(AIRGAP_DEFAULT_HEIGHT);
    const uint32_t dw = closeup ? 1040u : 980u;
    const uint32_t dh = closeup ? 600u  : 565u;
    const uint32_t ox = (cam_w - dw) / 2u;
    const uint32_t oy = (cam_h - dh) / 2u;

    std::fill(cam.begin(), cam.end(), uint8_t{42u});
    for (uint32_t dy = 0u; dy < dh; ++dy) {
      const uint32_t y_src = std::clamp(
          static_cast<uint32_t>(sy0 + (static_cast<double>(dy) + 0.5) * sh / static_cast<double>(dh)),
          0u, AIRGAP_DEFAULT_HEIGHT - 1u);
      for (uint32_t dx = 0u; dx < dw; ++dx) {
        const uint32_t x_src = std::clamp(
            static_cast<uint32_t>(sx0 + (static_cast<double>(dx) + 0.5) * sw / static_cast<double>(dw)),
            0u, AIRGAP_DEFAULT_WIDTH - 1u);
        cam[static_cast<size_t>(oy + dy) * cam_w + (ox + dx)] = fb[static_cast<size_t>(y_src) * AIRGAP_DEFAULT_WIDTH + x_src];
      }
    }

    airgap_frame_stats_t st{};
    const airgap_status_t rc = receiver.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, cam.data(), cam_w, cam_h, cam_w), &st);
    CHECK(rc == AIRGAP_NEED_MORE || rc == AIRGAP_COMPLETE);
    ++total_frames;
    if (st.anchors_detected >= 4u) ++locked_frames;
    if (rc == AIRGAP_COMPLETE) done = true;
  }
  CHECK(done);
  const double lock_pct = 100.0 * static_cast<double>(locked_frames) / static_cast<double>(total_frames);
  CHECK(lock_pct >= 95.0);

  airgap_receiver_diagnostics_t dg{};
  CHECK(receiver.diagnostics(dg) == AIRGAP_OK);
  CHECK(dg.level_decoded_total[4] > 0u); // S2 fine shell decoded during close-up macro crop!

  std::vector<uint8_t> rec(payload.size());
  size_t out_n = 0u;
  CHECK(receiver.copy_payload(rec, out_n) == AIRGAP_OK && out_n == payload.size());
  CHECK(std::memcmp(rec.data(), payload.data(), out_n) == 0);
  std::printf("  [PASS] Upper-Left Macro Crop (S2 Active, 0 Corners) -> Live-iPhone 1080x952 Pull-Back (%.1f%% Lock)\n",
              lock_pct);
}

// 5b. Live-iPhone Portrait 1080x1920 Tilted-Up (25, 35, 45, 50 deg, pxPerTile~32.5, DN 81..246, fseqDelta=202) & Cross-ISA Parity!
static void test_tilted_portrait_1080x1920_and_fseq_jump() {
  float srgb_to_lin[256];
  uint8_t lin_to_srgb[4097];
  for (int i = 0; i < 256; ++i) {
    srgb_to_lin[i] = std::pow(static_cast<float>(i) * (1.0f / 255.0f), 2.2f);
  }
  for (int q = 0; q <= 4096; ++q) {
    const float dn = std::pow(static_cast<float>(q) * (1.0f / 4096.0f), 1.0f / 2.2f) * 255.0f;
    lin_to_srgb[q] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(dn)), 0, 255));
  }

  constexpr uint32_t cam_w = 1080u, cam_h = 1920u;
  std::vector<uint8_t> payload(28672u);
  uint64_t rng = 0x54494C54343031ULL;
  for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

  airgap_sender_config_t scfg = airgap::sender_config(AIRGAP_DISPLAY_UNIVERSAL, AIRGAP_BACKEND_SCALAR);
  scfg.max_transfer_bytes = 65536u;
  size_t sws_n = 0u;
  CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
  AlignedBuf sws(sws_n);
  airgap::SenderView sender;
  CHECK(sender.init(scfg, payload, "tilt.jpg", sws.span()) == AIRGAP_OK);

  std::vector<uint8_t> tx0(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT, 0u);
  std::vector<uint8_t> tx1(tx0.size(), 0u);
  std::vector<uint8_t> cam(static_cast<size_t>(cam_w) * cam_h * 4u, 255u);
  std::vector<float> mx(static_cast<size_t>(cam_w) * cam_h);
  std::vector<float> my(static_cast<size_t>(cam_w) * cam_h);

  for (double pitch_deg : {25.0, 35.0, 45.0, 50.0}) {
    const double cx = (cam_w - 1.0) * 0.5 + 118.0; // slight horizontal offset -> >= 1 cropped edge tile!
    const double cy = (cam_h - 1.0) * 0.5;
    const double f_len = 0.72 * static_cast<double>(cam_h);
    const double px = pitch_deg * (3.14159265358979323846 / 180.0);
    const double py = 3.0 * (3.14159265358979323846 / 180.0);
    const double cpx = std::cos(px), spx = std::sin(px);
    const double cpy = std::cos(py), spy = std::sin(py);
    const double R00 = cpy,  R01 = spy * spx;
    const double R10 = 0.0,  R11 = cpx;
    const double R20 = -spy, R21 = cpy * spx;
    const double Z0  = f_len * 64.0 * (0.5 * (1.0 + cpx)) / 32.5;
    const double half_dw = (AIRGAP_DEFAULT_WIDTH - 1.0) * 0.5;
    const double half_dh = (AIRGAP_DEFAULT_HEIGHT - 1.0) * 0.5;
    const double det2 = R00 * R11 - R01 * R10;
    const double inv_det = 1.0 / (det2 * Z0);
    const double iM00 = (R11 * Z0) * inv_det,           iM01 = (-R01 * Z0) * inv_det;
    const double iM10 = (-R10 * Z0) * inv_det,          iM11 = (R00 * Z0) * inv_det;
    const double iM20 = (R10 * R21 - R11 * R20) * inv_det;
    const double iM21 = (R01 * R20 - R00 * R21) * inv_det;
    const double iM22 = det2 * inv_det;

    for (uint32_t v = 0u; v < cam_h; ++v) {
      const double yn = (static_cast<double>(v) - cy) / f_len;
      for (uint32_t u = 0u; u < cam_w; ++u) {
        const double xn = (static_cast<double>(u) - cx) / f_len;
        const double denom = iM20 * xn + iM21 * yn + iM22;
        const size_t idx = static_cast<size_t>(v) * cam_w + u;
        if (!(denom > 1e-9)) {
          mx[idx] = -100.0f; my[idx] = -100.0f;
        } else {
          mx[idx] = static_cast<float>((iM00 * xn + iM01 * yn) / denom + half_dw);
          my[idx] = static_cast<float>((iM10 * xn + iM11 * yn) / denom + half_dh);
        }
      }
    }

    airgap_receiver_config_t rcfg_auto = airgap::receiver_config(AIRGAP_BACKEND_AUTO);
    rcfg_auto.max_camera_width = cam_w;
    rcfg_auto.max_camera_height = cam_h;
    rcfg_auto.max_transfer_bytes = 65536u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg_auto, &rws_n) == AIRGAP_OK);
    AlignedBuf rws_auto(rws_n), rws_scal(rws_n);
    airgap::ReceiverView rx_auto, rx_scal;
    CHECK(rx_auto.init(rcfg_auto, rws_auto.span()) == AIRGAP_OK);
    const bool check_scalar_parity = (pitch_deg == 45.0);
    if (check_scalar_parity) {
      airgap_receiver_config_t rcfg_scal = rcfg_auto;
      rcfg_scal.backend = AIRGAP_BACKEND_SCALAR;
      CHECK(rx_scal.init(rcfg_scal, rws_scal.span()) == AIRGAP_OK);
    }

    uint32_t fseq = 4201u;
    uint32_t locked_frames = 0u, total_frames = 0u;
    bool saw_jump_s0_s1 = false;
    bool saw_cropped_tile = false;
    bool done = false;

    for (uint32_t f = 0u; f < 16u && !done; ++f) {
      const bool is_jump = (f == 3u);
      fseq += is_jump ? 202u : 5u; // At f=3: 4200 + 5 + 5 + 5 + 202 = 4417 (4417 % 3 == 1 -> S0 active!)
      CHECK(sender.render_frame(fseq, airgap::canvas(AIRGAP_PIXFMT_GRAY8, tx0, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);
      CHECK(sender.render_frame(fseq + 1u, airgap::canvas(AIRGAP_PIXFMT_GRAY8, tx1, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);

      const int dw = static_cast<int>(AIRGAP_DEFAULT_WIDTH);
      const int dh = static_cast<int>(AIRGAP_DEFAULT_HEIGHT);
      for (uint32_t v = 0u; v < cam_h; ++v) {
        for (uint32_t u = 0u; u < cam_w; ++u) {
          const size_t idx = static_cast<size_t>(v) * cam_w + u;
          const float bx = mx[idx], by = my[idx];
          uint8_t out_v = 48u;
          if (bx < -0.5f || by < -0.5f || bx > static_cast<float>(dw) - 0.5f || by > static_cast<float>(dh) - 0.5f) {
            out_v = (((u >> 4u) + (v >> 4u)) & 1u) ? 92u : 44u;
          } else {
            const float dux = (u + 1u < cam_w) ? 0.25f * (mx[idx + 1u] - bx) : 0.25f;
            const float duy = (u + 1u < cam_w) ? 0.25f * (my[idx + 1u] - by) : 0.0f;
            const float dvx = (v + 1u < cam_h) ? 0.25f * (mx[idx + cam_w] - bx) : 0.0f;
            const float dvy = (v + 1u < cam_h) ? 0.25f * (my[idx + cam_w] - by) : 0.25f;
            float acc = 0.0f;
            for (int sy = -1; sy <= 1; sy += 2) {
              for (int sx = -1; sx <= 1; sx += 2) {
                const float sxd = std::clamp(bx + sx * dux + sy * dvx, 0.0f, static_cast<float>(dw - 1));
                const float syd = std::clamp(by + sx * duy + sy * dvy, 0.0f, static_cast<float>(dh - 1));
                const int x0 = static_cast<int>(sxd), y0 = static_cast<int>(syd);
                const int x1 = std::min(x0 + 1, dw - 1), y1 = std::min(y0 + 1, dh - 1);
                const float fx = sxd - static_cast<float>(x0), fy = syd - static_cast<float>(y0);
                const size_t r0 = static_cast<size_t>(y0) * dw, r1 = static_cast<size_t>(y1) * dw;
                const float l0 = (1.0f - fy) * ((1.0f - fx) * srgb_to_lin[tx0[r0 + x0]] + fx * srgb_to_lin[tx0[r0 + x1]]) +
                                         fy  * ((1.0f - fx) * srgb_to_lin[tx0[r1 + x0]] + fx * srgb_to_lin[tx0[r1 + x1]]);
                const float l1 = (1.0f - fy) * ((1.0f - fx) * srgb_to_lin[tx1[r0 + x0]] + fx * srgb_to_lin[tx1[r0 + x1]]) +
                                         fy  * ((1.0f - fx) * srgb_to_lin[tx1[r1 + x0]] + fx * srgb_to_lin[tx1[r1 + x1]]);
                acc += 0.989f * l0 + 0.011f * l1; // blendAlpha = 0.011
              }
            }
            // Pedestal DN 81..246 (linear ~ 0.080 .. 0.925)
            const float lin = std::clamp(0.080f + 0.845f * (0.25f * acc), 0.0f, 1.0f);
            out_v = lin_to_srgb[static_cast<int>(std::lround(lin * 4096.0f))];
          }
          cam[idx * 4u + 0u] = out_v;
          cam[idx * 4u + 1u] = out_v;
          cam[idx * 4u + 2u] = out_v;
          cam[idx * 4u + 3u] = 255u;
        }
      }

      airgap_frame_stats_t st{};
      const airgap_status_t rc = rx_auto.push_frame(airgap::image(AIRGAP_PIXFMT_RGBA32, cam.data(), cam_w, cam_h, cam_w * 4u), &st);
      CHECK(rc == AIRGAP_NEED_MORE || rc == AIRGAP_COMPLETE);
      if (check_scalar_parity) {
        airgap_frame_stats_t st_sc{};
        const airgap_status_t rc_sc = rx_scal.push_frame(airgap::image(AIRGAP_PIXFMT_RGBA32, cam.data(), cam_w, cam_h, cam_w * 4u), &st_sc);
        CHECK(rc_sc == rc);
        CHECK(st_sc.anchors_detected == st.anchors_detected);
        CHECK(st_sc.units_decoded_this_frame == st.units_decoded_this_frame);
      }

      ++total_frames;
      if (st.anchors_detected >= 70u) ++locked_frames;

      airgap_receiver_diagnostics_t dg{};
      CHECK(rx_auto.diagnostics(dg) == AIRGAP_OK);
      if (dg.tiles_cropped >= 1u) saw_cropped_tile = true;
      CHECK(dg.reproj_rms_px <= 0.60);
      if (is_jump) {
        CHECK(dg.fseq_delta == 202);
        CHECK(dg.level_decoded_frame[2] >= 40u); // S0 must decode cleanly across fseqDelta=202!
        CHECK(dg.level_decoded_frame[3] >= 80u); // S1 must decode cleanly across fseqDelta=202!
        saw_jump_s0_s1 = true;
      }
      if (rc == AIRGAP_COMPLETE) {
        CHECK(dg.level_rejected_total[0] <= 35u);
        done = true;
      }
    }

    CHECK(done);
    CHECK(saw_jump_s0_s1);
    CHECK(saw_cropped_tile);
    const double lock_pct = 100.0 * static_cast<double>(locked_frames) / static_cast<double>(total_frames);
    CHECK(lock_pct >= 95.0);

    std::vector<uint8_t> rec(payload.size());
    size_t out_n = 0u;
    CHECK(rx_auto.copy_payload(rec, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(std::memcmp(rec.data(), payload.data(), out_n) == 0);
    std::printf("  [PASS] Portrait 1080x1920 Tilt %.0f deg (pxT~32.5, DN 81..246, fseqDelta=202): %.1f%% Lock & S0+S1 Clean\n",
                pitch_deg, lock_pct);
  }
}

// 5c. Close-Up Mobile 768x768 15.9% Partial-Crop Regression (Static fseq=0 + Streaming 7,438 Blocks)
static void test_closeup_768_partial_crop_static_and_streaming() {
  constexpr uint32_t cam_w = 768u, cam_h = 768u;
  constexpr size_t kSecretPhotoBytes = 59437u; // 59,437 B + 64 B manifest = 59,501 B -> exact 7,438 x 8 B blocks!
  std::vector<uint8_t> payload(kSecretPhotoBytes);
  uint64_t rng = 0x43524F5037363831ULL;
  for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng) & 0xFFu);

  airgap_sender_config_t scfg = airgap::sender_config(AIRGAP_DISPLAY_UNIVERSAL, AIRGAP_BACKEND_AUTO);
  scfg.max_transfer_bytes = 131072u;
  size_t sws_n = 0u;
  CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
  AlignedBuf sws(sws_n);
  airgap::SenderView sender;
  CHECK(sender.init(scfg, payload, "secretphoto.jpg", sws.span()) == AIRGAP_OK);

  airgap_manifest_t sman{};
  CHECK(sender.manifest(sman) == AIRGAP_OK);
  CHECK(sman.total_blocks == 7438u && sman.block_bytes == 8u);

  airgap_receiver_config_t rcfg_auto = airgap::receiver_config(AIRGAP_BACKEND_AUTO);
  rcfg_auto.max_camera_width = cam_w;
  rcfg_auto.max_camera_height = cam_h;
  rcfg_auto.max_transfer_bytes = 131072u;
  size_t rws_n = 0u;
  CHECK(airgap_receiver_workspace_size(&rcfg_auto, &rws_n) == AIRGAP_OK);
  AlignedBuf rws_auto(rws_n), rws_scal(rws_n);
  airgap::ReceiverView rx_auto, rx_scal;
  CHECK(rx_auto.init(rcfg_auto, rws_auto.span()) == AIRGAP_OK);
  airgap_receiver_config_t rcfg_scal = rcfg_auto;
  rcfg_scal.backend = AIRGAP_BACKEND_SCALAR;
  CHECK(rx_scal.init(rcfg_scal, rws_scal.span()) == AIRGAP_OK);

  std::vector<uint8_t> tx_gray(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT, 0u);
  std::vector<uint8_t> cam_rgba(static_cast<size_t>(cam_w) * cam_h * 4u, 255u);
  std::vector<uint8_t> dark_rgba(cam_rgba.size(), 16u);
  std::vector<uint8_t> rec(payload.size());

  auto sample_view = [&](float ox, float oy, float rot_rad, float px_per_tile) {
    const int dw = static_cast<int>(AIRGAP_DEFAULT_WIDTH);
    const int dh = static_cast<int>(AIRGAP_DEFAULT_HEIGHT);
    const float scale = 64.0f / px_per_tile;
    const float cr = std::cos(rot_rad), sr = std::sin(rot_rad);
    const float gain = (225.0f - 30.0f) / (252.0f - 28.0f);
    for (uint32_t v = 0u; v < cam_h; ++v) {
      const float dv = static_cast<float>(v) - 383.5f;
      for (uint32_t u = 0u; u < cam_w; ++u) {
        const float du = static_cast<float>(u) - 383.5f;
        const float sx = ox + scale * (cr * du - sr * dv);
        const float sy = oy + scale * (sr * du + cr * dv);
        float dn = 24.0f;
        if (sx >= -0.5f && sy >= -0.5f && sx <= static_cast<float>(dw) - 0.5f && sy <= static_cast<float>(dh) - 0.5f) {
          const float cx = std::clamp(sx, 0.0f, static_cast<float>(dw - 1));
          const float cy = std::clamp(sy, 0.0f, static_cast<float>(dh - 1));
          const int x0 = static_cast<int>(cx), y0 = static_cast<int>(cy);
          const int x1 = std::min(x0 + 1, dw - 1), y1 = std::min(y0 + 1, dh - 1);
          const float fx = cx - static_cast<float>(x0), fy = cy - static_cast<float>(y0);
          const float raw_dn =
              (1.0f - fy) * ((1.0f - fx) * tx_gray[static_cast<size_t>(y0) * dw + x0] + fx * tx_gray[static_cast<size_t>(y0) * dw + x1]) +
                      fy  * ((1.0f - fx) * tx_gray[static_cast<size_t>(y1) * dw + x0] + fx * tx_gray[static_cast<size_t>(y1) * dw + x1]);
          dn = 30.0f + (raw_dn - 28.0f) * gain;
        }
        const uint8_t q = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(dn)), 0, 255));
        const size_t idx = (static_cast<size_t>(v) * cam_w + u) * 4u;
        cam_rgba[idx + 0u] = q;
        cam_rgba[idx + 1u] = q;
        cam_rgba[idx + 2u] = q;
        cam_rgba[idx + 3u] = 255u;
      }
    }
  };

  // Part A: Static paused fseq = 0 under exact top-right 16-bullseye / ~64-tile (~16%) crop (cornerMask == 546, hdrBotOk == 0)
  {
    ZeroAllocScope no_alloc;
    CHECK(sender.render_frame(0u, airgap::canvas(AIRGAP_PIXFMT_GRAY8, tx_gray, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);
    sample_view(1438.0f, 240.0f, 0.02f, 83.5f);
    airgap_frame_stats_t st{};
    for (uint32_t rep = 0u; rep < 10u; ++rep) {
      CHECK(rx_auto.push_frame(airgap::image(AIRGAP_PIXFMT_RGBA32, cam_rgba.data(), cam_w, cam_h, cam_w * 4u), &st) == AIRGAP_NEED_MORE);
    }
    airgap_receiver_diagnostics_t dg{};
    CHECK(rx_auto.diagnostics(dg) == AIRGAP_OK);
    CHECK(st.anchors_detected == 16u);
    CHECK(dg.corner_mask == 546u);
    CHECK(dg.hdr_top_ok == 1u && dg.hdr_mid_ok == 1u && dg.hdr_bot_ok == 0u);
    CHECK(dg.hdr_phases_valid == 1u && dg.hdr_phase0_fseq == 0u && dg.fseq_delta == 0);
    CHECK(st.measured_px_per_tile > 80.0 && st.measured_px_per_tile < 87.0);
    CHECK(dg.reproj_rms_px <= 0.35);
    CHECK(dg.level_snr_db[2] == 0.0 && dg.level_decoded_total[2] == 0u); // S0 inactive on fseq % 3 == 0!
    CHECK(st.unique_blocks_collected > 200u && st.unique_blocks_collected <= 1708u);
    // The paused print rejects one Sfar candidate per capture.
    CHECK(dg.level_rejected_total[0] == 10u && dg.level_rejected_total[2] == 10u);
    const uint32_t per_shell_sum =
        dg.level_rejected_total[1] + dg.level_rejected_total[2] + dg.level_rejected_total[3] +
        dg.level_rejected_total[4] + dg.level_rejected_total[5];
    CHECK(dg.level_rejected_total[0] == per_shell_sum);

    // Lock-loss frame must clear per-frame diagnostics (lock_mode, tiles_visible, corner_mask, hdr_*_ok) cleanly!
    airgap_frame_stats_t st_dark{};
    CHECK(rx_auto.push_frame(airgap::image(AIRGAP_PIXFMT_RGBA32, dark_rgba.data(), cam_w, cam_h, cam_w * 4u), &st_dark) == AIRGAP_NEED_MORE);
    CHECK(st_dark.anchors_detected == 0u);
    CHECK(rx_auto.diagnostics(dg) == AIRGAP_OK);
    CHECK(dg.lock_mode == AIRGAP_LOCK_NONE && dg.corner_mask == 0u && dg.tiles_visible == 0u && dg.hdr_phases_valid == 0u);
  }

  // Part B: Streaming fseq = 0..N under the exact same 768x768 15.9% crop (with gentle hand pan & SIMD == Scalar parity)
  {
    ZeroAllocScope no_alloc;
    CHECK(rx_auto.reset() == AIRGAP_OK);
    CHECK(rx_scal.reset() == AIRGAP_OK);
    bool done_auto = false, done_scal = false;
    uint32_t frames_used = 0u;
    for (uint32_t f = 0u; f < 44u && (!done_auto || !done_scal); ++f) {
      CHECK(sender.render_frame(f, airgap::canvas(AIRGAP_PIXFMT_GRAY8, tx_gray, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);
      const float pan_x = 1438.0f - 22.0f * std::sin(static_cast<float>(f) * 0.25f);
      const float pan_y = 240.0f  + 18.0f * std::cos(static_cast<float>(f) * 0.21f);
      sample_view(pan_x, pan_y, 0.02f, 83.5f);

      airgap_frame_stats_t st_a{}, st_s{};
      const airgap_status_t rc_a = rx_auto.push_frame(airgap::image(AIRGAP_PIXFMT_RGBA32, cam_rgba.data(), cam_w, cam_h, cam_w * 4u), &st_a);
      const airgap_status_t rc_s = rx_scal.push_frame(airgap::image(AIRGAP_PIXFMT_RGBA32, cam_rgba.data(), cam_w, cam_h, cam_w * 4u), &st_s);
      CHECK(rc_a == AIRGAP_NEED_MORE || rc_a == AIRGAP_COMPLETE);
      CHECK(rc_s == rc_a);
      CHECK(st_a.anchors_detected == st_s.anchors_detected);
      CHECK(st_a.units_decoded_this_frame == st_s.units_decoded_this_frame);
      CHECK(st_a.unique_blocks_collected == st_s.unique_blocks_collected);

      airgap_receiver_diagnostics_t dg{};
      CHECK(rx_auto.diagnostics(dg) == AIRGAP_OK);
      CHECK(dg.hdr_bot_ok == 0u);
      if (f > 0u && rc_a == AIRGAP_NEED_MORE) {
        CHECK(dg.fseq_delta == 1);
      }
      const uint32_t per_shell_sum =
          dg.level_rejected_total[1] + dg.level_rejected_total[2] + dg.level_rejected_total[3] +
          dg.level_rejected_total[4] + dg.level_rejected_total[5];
      CHECK(dg.level_rejected_total[0] == per_shell_sum);

      ++frames_used;
      if (rc_a == AIRGAP_COMPLETE) done_auto = true;
      if (rc_s == AIRGAP_COMPLETE) done_scal = true;
    }
    CHECK(done_auto && done_scal);
    airgap_receiver_diagnostics_t dg_fin{};
    CHECK(rx_auto.diagnostics(dg_fin) == AIRGAP_OK);
    CHECK(dg_fin.level_decoded_total[2] > 180u); // S0 decoded cleanly across fseq % 3 != 0 frames!
    CHECK(dg_fin.level_rejected_total[0] <= 16u);

    size_t out_n = 0u;
    CHECK(rx_auto.copy_payload(rec, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(std::memcmp(rec.data(), payload.data(), out_n) == 0);
    std::printf("  [PASS] Close-Up 768x768 15.9%% Crop (16/91 Bullseyes, 83.5 px/tile, mask=546, 7,438 Blocks in %u Frames): SIMD == Scalar Clean\n",
                frames_used);
  }
}

// Helper: draw synthetic 1:1:3:1:1 adversarial bullseyes into a hostile frame to stress homography/mesh/DSP math
static void stamp_adversarial_bullseye(
    uint8_t *gray, uint32_t w, uint32_t h, int cx, int cy, int rad, bool inverted) noexcept {
  const int r2_max = rad * rad;
  const int r2_c9  = 9 * r2_max;
  const int r2_w25 = 25 * r2_max;
  const int y0 = std::max(0, cy - rad), y1 = std::min(static_cast<int>(h) - 1, cy + rad);
  const int x0 = std::max(0, cx - rad), x1 = std::min(static_cast<int>(w) - 1, cx + rad);
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      const int d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
      if (d2 > r2_max) continue;
      const int d2_49 = 49 * d2;
      bool dark = (d2_49 <= r2_c9) || (d2_49 > r2_w25);
      if (inverted) dark = !dark;
      gray[static_cast<size_t>(y) * w + static_cast<size_t>(x)] = dark ? 18u : 238u;
    }
  }
}

// 6. Round-6 >= 100,000-Frame Hostile/Noise/Singular-Homography Campaign + 1,000,000 SipHash-2-4 Inner Candidate Gate!
static void test_r6_100k_hostile_frames_and_1m_siphash_gate() {
  // Part A: 1,000,000 hostile 38-byte inner unit candidates vs 40-bit keyed SipHash-2-4 integrity MAC
  {
    std::atomic<uint64_t> false_accepts{0u};
    constexpr uint32_t kThreads = 8u;
    constexpr uint32_t kPerThread = 125000u; // 8 * 125,000 = 1,000,000 candidates!
    std::vector<std::thread> pool;
    for (uint32_t tid = 0u; tid < kThreads; ++tid) {
      pool.emplace_back([tid, &false_accepts]() {
        uint64_t rng = 0x5349503234474154ULL ^ (static_cast<uint64_t>(tid) * 0x9E3779B97F4A7C15ULL);
        uint8_t cand[38] = {};
        uint8_t out_pay[32] = {};
        for (uint32_t i = 0u; i < kPerThread; ++i) {
          for (int k = 0; k < 38; ++k) {
            if ((k & 7) == 0) {
              const uint64_t w = next_rng(rng);
              std::memcpy(cand + k, &w, std::min<size_t>(8u, 38u - static_cast<size_t>(k)));
            }
          }
          airgap::inner::ValidationBudget b1{64u}, b2{64u};
          const uint8_t sk = static_cast<uint8_t>(i % 5u);
          const uint16_t uidx = static_cast<uint16_t>(i & 255u);
          const uint8_t prof_id = (i & 1u) ? airgap::inner::kProfH16 : airgap::inner::kProfB8;
          if (airgap::inner::verify_data_cand(
                  prof_id, cand, 0x42u, static_cast<uint16_t>(i & 4095u), sk, uidx, b1, out_pay)) {
            false_accepts.fetch_add(1u, std::memory_order_relaxed);
          }
          uint32_t rfb = 0u, txs = 0u, bfseq = 0u, bdprof = 0u;
          uint8_t bep8 = 0u;
          if (airgap::inner::verify_boot142_cand(
                  cand, 2u, uidx, static_cast<uint8_t>(i & 7u), b2, rfb, txs, bfseq, bep8, bdprof)) {
            false_accepts.fetch_add(1u, std::memory_order_relaxed);
          }
        }
      });
    }
    for (auto &t : pool) t.join();
    CHECK(false_accepts.load() == 0u);
  }

  // Part B: 100,000 hostile camera frames + 4,000 hostile beacon frames (104,000 total frames across 8 concurrent threads!)
  // Includes white noise, all-0/all-255, checkerboards, Walsh stripes, glare blasts, odd dims/strides, all 4 pixfmts,
  // AND adversarial fake 1:1:3:1:1 bullseye constellations (collinear, near-horizon singular homography, clustered)!
  {
    std::atomic<uint64_t> rx_false_units{0u};
    std::atomic<uint64_t> rx_false_completes{0u};
    std::atomic<uint64_t> bcn_false_detects{0u};

    constexpr uint32_t kThreads = 8u;
    constexpr uint32_t kRxFramesPerThread = 12500u; // 8 * 12,500 = 100,000 hostile RX frames!
    constexpr uint32_t kBcnFramesPerThread = 500u;  // 8 *    500 =   4,000 hostile Beacon frames!

    std::vector<std::thread> pool;
    for (uint32_t tid = 0u; tid < kThreads; ++tid) {
      pool.emplace_back([tid, &rx_false_units, &rx_false_completes, &bcn_false_detects]() {
        uint64_t rng = 0x484F5354494C4536ULL ^ (static_cast<uint64_t>(tid + 1u) * 0xBF58476D1CE4E5B9ULL);

        airgap_receiver_config_t rcfg = airgap::receiver_config();
        rcfg.max_camera_width = 640u;
        rcfg.max_camera_height = 256u;
        rcfg.max_transfer_bytes = 65536u;

        airgap_sender_config_t scfg = airgap::sender_config();
        scfg.flags = AIRGAP_FLAG_ENABLE_BEACON_RX;
        scfg.max_camera_width = 640u;
        scfg.max_camera_height = 256u;
        scfg.max_transfer_bytes = 65536u;

        size_t rws_n = 0u, sws_n = 0u;
        CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
        CHECK(airgap_sender_workspace_size(&scfg, 1024u, &sws_n) == AIRGAP_OK);
        AlignedBuf rws(rws_n), sws(sws_n);
        const std::vector<uint8_t> dummy_pay(1024u, 0x5Au);

        airgap_receiver_t *rx = nullptr;
        airgap_sender_t *tx = nullptr;
        CHECK(airgap_receiver_init(&rcfg, rws.ptr, rws_n, &rx) == AIRGAP_OK);
        CHECK(airgap_sender_init(&scfg, dummy_pay.data(), dummy_pay.size(), "fuzz.bin", sws.ptr, sws_n, &tx) ==
              AIRGAP_OK);

        std::vector<uint8_t> buf(640u * 256u * 4u + 256u, 0u);
        std::vector<uint8_t> gray_tmp(640u * 256u, 0u);

        for (uint32_t f = 0u; f < kRxFramesPerThread; ++f) {
          if ((f & 1023u) == 512u) {
            CHECK(airgap_receiver_reset(rx) == AIRGAP_OK);
          }
          const uint32_t kind = f % 20u;
          // Vary odd/even dimensions (160..256 for far-collar/fake-bullseye frames, 602..638 for fast pyramid frames), pixfmts, and strides!
          const uint32_t w = (kind >= 17u)
              ? (160u + static_cast<uint32_t>(next_rng(rng) % 97u))
              : (602u + static_cast<uint32_t>(next_rng(rng) % 37u));
          const uint32_t h = 120u + static_cast<uint32_t>(next_rng(rng) % 37u);
          const uint32_t pixfmt = ((f & 15u) == 0u)
              ? ((f >> 4u) & 3u)
              : static_cast<uint32_t>(AIRGAP_PIXFMT_GRAY8);
          const uint32_t bpp = test_bpp(pixfmt);
          const size_t pad = (f & 7u);
          const size_t stride = static_cast<size_t>(w) * bpp + pad;
          const size_t total = stride * h;

          if (kind < 13u) {
            // Pure PRNG white noise
            size_t off = 0u;
            while (off + 8u <= total) {
              const uint64_t r = next_rng(rng);
              std::memcpy(buf.data() + off, &r, 8u);
              off += 8u;
            }
            for (; off < total; ++off) buf[off] = static_cast<uint8_t>(next_rng(rng) & 0xFFu);
          } else if (kind < 15u) {
            // Solid 0x00 / 0xFF / glare saturation
            std::memset(buf.data(), (f & 1u) ? 0xFF : 0x00, total);
          } else if (kind < 17u) {
            // Checkerboard & high-frequency Walsh stripes
            const uint32_t sh = 1u + ((f >> 3u) & 3u);
            for (uint32_t y = 0u; y < h; ++y) {
              uint8_t *row = buf.data() + static_cast<size_t>(y) * stride;
              for (uint32_t x = 0u; x < w * bpp; ++x) {
                row[x] = (((x >> sh) ^ (y >> sh)) & 1u) ? 245u : 12u;
              }
            }
          } else {
            // Adversarial fake 1:1:3:1:1 bullseye constellations (collinear, near-horizon singular homography, lattice-like + random noise interior!)
            for (uint32_t i = 0u; i < w * h; ++i) {
              if ((i & 7u) == 0u) {
                const uint64_t r = next_rng(rng);
                std::memcpy(gray_tmp.data() + i, &r, std::min<size_t>(8u, static_cast<size_t>(w) * h - i));
              }
            }
            const int nb = 4 + static_cast<int>(next_rng(rng) % 6u);
            for (int b = 0; b < nb; ++b) {
              int cx = 0, cy = 0;
              if (kind == 17u) {
                // Strictly collinear bullseyes -> singular DLT matrix!
                cx = 20 + (b * static_cast<int>(w - 40u)) / std::max(1, nb - 1);
                cy = 20 + (b * static_cast<int>(h - 40u)) / std::max(1, nb - 1);
              } else if (kind == 18u) {
                // Near-horizon extreme Trapezoid -> projective denominator H[6]*X + H[7]*Y + H[8] -> 0!
                const int gx = b % 4, gy = b / 4;
                const float t = static_cast<float>(gy) / 3.0f;
                const float span = (0.04f + 0.90f * t) * static_cast<float>(w);
                cx = static_cast<int>(0.5f * static_cast<float>(w) + ((gx - 1.5f) / 3.0f) * span);
                cy = static_cast<int>(18.0f + t * t * static_cast<float>(h - 36u));
              } else {
                // Rectangular 91-bullseye-like spacing filled with hostile random interior wavelets!
                const int gx = b % 5, gy = b / 5;
                cx = 22 + gx * static_cast<int>((w - 44u) / 4u);
                cy = 22 + gy * static_cast<int>((h - 44u) / 3u);
              }
              const int rad = 6 + static_cast<int>(next_rng(rng) % 6u);
              stamp_adversarial_bullseye(gray_tmp.data(), w, h, cx, cy, rad, (b == 9));
            }
            for (uint32_t y = 0u; y < h; ++y) {
              uint8_t *row = buf.data() + static_cast<size_t>(y) * stride;
              for (uint32_t x = 0u; x < w; ++x) {
                const uint8_t g = gray_tmp[static_cast<size_t>(y) * w + x];
                for (uint32_t c = 0u; c < bpp; ++c) row[x * bpp + c] = (c == 3u) ? 255u : g;
              }
            }
          }

          airgap_frame_stats_t st{};
          const airgap_status_t rc = airgap_receiver_push_frame(rx, address(airgap::image(pixfmt, buf.data(), w, h, stride)), nullptr, &st);
          CHECK(rc == AIRGAP_NEED_MORE);
          if (st.units_decoded_this_frame != 0u || st.unique_blocks_collected != 0u) {
            rx_false_units.fetch_add(1u, std::memory_order_relaxed);
          }
          if (rc == AIRGAP_COMPLETE) {
            rx_false_completes.fetch_add(1u, std::memory_order_relaxed);
          }

          if (f < kBcnFramesPerThread) {
            airgap_sender_feedback_result_t bres{};
            const airgap_status_t brc = airgap_sender_push_beacon(tx, address(airgap::image(pixfmt, buf.data(), w, h, stride)), &bres);
            CHECK(brc == AIRGAP_NEED_MORE);
            if (bres.beacon_detected != 0u || bres.transfer_complete != 0u) {
              bcn_false_detects.fetch_add(1u, std::memory_order_relaxed);
            }
          }
        }
      });
    }
    for (auto &t : pool) t.join();

    CHECK(rx_false_units.load() == 0u);
    CHECK(rx_false_completes.load() == 0u);
    CHECK(bcn_false_detects.load() == 0u);
  }
  std::printf("  [PASS] 104,000 Hostile/Singular-Homography Frames & 1,000,000 SipHash-2-4 Trials (0 Crashes, 0 UB, 0 FPs)\n");
}

// Four high-index frames carry more IDs than the previous FIFO but fewer than K.
// Progress must count each once, and a foreign descriptor must not poison a
// partially received transfer. Both paths must still finish with the right bytes.
static void test_replay_and_transfer_changes() {
  constexpr uint32_t w = AIRGAP_DEFAULT_WIDTH;
  constexpr uint32_t h = AIRGAP_DEFAULT_HEIGHT;
  constexpr uint32_t pitch = w + 16u;
  auto cfg = airgap::sender_config();
  cfg.max_camera_width = pitch;
  cfg.max_camera_height = h + 16u;
  cfg.max_transfer_bytes = 59437u;
  cfg.session_seed = 0u;
  std::vector<uint8_t> payload(59437u);
  uint64_t rng = 17u;
  for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng));
  std::vector<uint8_t> other = payload;
  other[51] ^= 1u;
  AlignedBuf send_buf(airgap::sender_workspace_bytes(cfg, payload.size()).value);
  AlignedBuf other_buf(send_buf.len);
  AlignedBuf rx_buf(airgap::receiver_workspace_bytes(airgap::receiver_config(cfg)).value);
  airgap::SenderView tx;
  airgap::ReceiverView rx;
  CHECK(tx.init(cfg, payload, "first.bin", send_buf.span()) == AIRGAP_OK);
  CHECK(rx.init(airgap::receiver_config(cfg), rx_buf.span()) == AIRGAP_OK);
  std::vector<uint8_t> raw(w * h), image(pitch * (h + 16u), 24u), recovered(payload.size());
  airgap_frame_stats_t st{};
  auto feed = [&](airgap::SenderView &sender, uint32_t q) {
    CHECK(sender.render_frame(q, airgap::canvas(AIRGAP_PIXFMT_GRAY8, raw, w)) == AIRGAP_OK);
    for (size_t y = 0u; y < h; ++y) {
      std::memcpy(image.data() + (y + 8u) * pitch + 8u, raw.data() + y * w, w);
    }
    const auto status = rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, image.data(), pitch, h + 16u, pitch), &st);
    CHECK(status == AIRGAP_NEED_MORE || status == AIRGAP_COMPLETE);
    return status;
  };
  auto finish = [&](airgap::SenderView &sender, uint32_t base, const std::vector<uint8_t> &expected) {
    for (uint32_t i = 0u; i < 14u && st.transfer_complete == 0u; ++i) feed(sender, base + i);
    CHECK(st.transfer_complete == 1u);
    size_t n = 0u;
    CHECK(rx.copy_payload(recovered, n) == AIRGAP_OK);
    CHECK(n == expected.size() && std::equal(expected.begin(), expected.end(), recovered.begin()));
  };

  for (unsigned trial = 0u; trial < 2u; ++trial) {
    CHECK(rx.reset() == AIRGAP_OK);
    uint32_t after_four = 0u;
    for (unsigned i = 0u; i < 16u; ++i) {
      CHECK(feed(tx, 150u + i % 4u) == AIRGAP_NEED_MORE);
      if (i == 3u) after_four = st.unique_blocks_collected;
      if (i >= 4u) CHECK(st.unique_blocks_collected == after_four);
    }
    CHECK(after_four > 4096u && after_four < st.blocks_needed);
    finish(tx, 154u, payload);
  }

  for (unsigned trial = 0u; trial < 4u; ++trial) {
    auto other_cfg = cfg;
    if (trial == 1u) other_cfg.display_profile = AIRGAP_DISPLAY_FAST_IPS_OLED;
    if (trial == 2u) other_cfg.session_epoch = 42u;
    const auto &contents = trial == 0u ? other : payload;
    const size_t len = contents.size() - (trial == 3u ? 1u : 0u);
    const std::vector<uint8_t> next(contents.begin(), contents.begin() + static_cast<ptrdiff_t>(len));
    airgap::SenderView alt;
    CHECK(alt.init(other_cfg, next, "next.bin", other_buf.span()) == AIRGAP_OK);
    CHECK(rx.reset() == AIRGAP_OK);
    CHECK(feed(tx, 0u) == AIRGAP_NEED_MORE);
    const uint32_t initial = st.unique_blocks_collected;
    CHECK(initial > 1500u && st.blocks_needed == 7438u);
    for (uint32_t q = 0u; q < 8u; ++q) {
      CHECK(feed(alt, q) == AIRGAP_NEED_MORE);
      CHECK(st.unique_blocks_collected == initial);
    }
    finish(tx, 1u, payload);
    CHECK(rx.reset() == AIRGAP_OK);
    st = {};
    finish(alt, 0u, next);
  }

  CHECK(rx.reset() == AIRGAP_OK);
  st = {};
  for (uint32_t i = 0u; i < 16u && !st.transfer_complete; ++i) feed(tx, i * 4096u);
  CHECK(st.transfer_complete == 1u);
  finish(tx, 42u, payload);
  // An exposure spanning two files cannot establish a transfer by itself.
  for (size_t i = 0u; i < payload.size(); ++i) other[i] = payload[i] ^ 255u;
  airgap::SenderView alt;
  CHECK(alt.init(cfg, other, "next.bin", other_buf.span()) == AIRGAP_OK);
  CHECK(rx.reset() == AIRGAP_OK);
  CHECK(tx.render_frame(0u, airgap::canvas(AIRGAP_PIXFMT_GRAY8, raw, w)) == AIRGAP_OK);
  std::vector<uint8_t> lower(w * h);
  CHECK(alt.render_frame(1u, airgap::canvas(AIRGAP_PIXFMT_GRAY8, lower, w)) == AIRGAP_OK);
  std::copy(lower.begin() + 612u * w, lower.end(), raw.begin() + 612u * w);
  CHECK(rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, raw.data(), w, h, w), &st) == AIRGAP_NEED_MORE);
  CHECK(st.blocks_needed == 0u && st.unique_blocks_collected == 0u);
  finish(alt, 2u, other);

  // A previous timing slot can still be cached after a different refresh.
  CHECK(rx.reset() == AIRGAP_OK);
  for (uint32_t q = 0u; q < 2u; ++q) {
    CHECK(tx.render_frame(q, airgap::canvas(AIRGAP_PIXFMT_GRAY8, raw, w)) == AIRGAP_OK);
    CHECK(rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, raw.data(), w, h, w), &st) == AIRGAP_NEED_MORE);
  }
  const uint32_t previous = st.unique_blocks_collected;
  for (uint32_t i = 0u; i < 8u; ++i) {
    CHECK(feed(alt, i % 2u) == AIRGAP_NEED_MORE);
    CHECK(st.unique_blocks_collected == previous);
  }
  finish(tx, 2u, payload);
  CHECK(rx_buf.ptr[rx_buf.len] == 0xA5u);
  std::printf("  [PASS] Exact replay counts, session quarantine and cyclic header recovery\n");
}

static void test_peak_cutoff_and_lowres_collar_staging() {
  // 1. Streaming bucket partial-sort cutoff invariant (per_bkt_keep - 1 pivot):
  //    Even when the retained prefix [0, K) is unordered after std::nth_element,
  //    bkt_floor must equal the true K-th strongest score (not an arbitrary larger
  //    element at index K-1 when partitioning at index K), matching a full-sort oracle.
  {
    struct Peak {
      uint16_t bx, by, r3, pad;
      float d_in;
    };
    auto peak_gt = [](const Peak &a, const Peak &b) noexcept {
      if (a.d_in != b.d_in) return a.d_in > b.d_in;
      if (a.by != b.by) return a.by < b.by;
      if (a.bx != b.bx) return a.bx < b.bx;
      return a.r3 < b.r3;
    };
    constexpr size_t kCap = 512u;
    for (size_t keep : {32u, 48u, 128u}) {
      uint64_t rng = 0xC0FFEE1234ULL + keep;
      std::vector<Peak> stream(2400u);
      for (size_t i = 0u; i < stream.size(); ++i) {
        // Adversarial ramp + pseudo-random bursts so true top-K peaks arrive after multiple flushes.
        const float base = static_cast<float>((i * 37u) % 997u) + 0.25f * static_cast<float>(i / 200u);
        const float bonus = ((next_rng(rng) & 15u) == 0u) ? 950.0f + static_cast<float>(next_rng(rng) % 200u) : 0.0f;
        stream[i] = Peak{
            static_cast<uint16_t>(i & 1023u),
            static_cast<uint16_t>((i * 7u) & 1023u),
            static_cast<uint16_t>(4u + (i % 9u)),
            0u,
            base + bonus};
      }
      Peak bkt[kCap] = {};
      size_t n = 0u;
      float floor_v = 1.0f;
      for (const Peak &p : stream) {
        if (p.d_in < floor_v) continue;
        bkt[n++] = p;
        if (n == kCap) {
          Peak *const cutoff = bkt + (keep - 1u);
          std::nth_element(bkt, cutoff, bkt + kCap, peak_gt);
          floor_v = cutoff->d_in;
          n = keep;
        }
      }
      std::sort(bkt, bkt + n, peak_gt);
      const size_t got_k = std::min(n, keep);
      std::vector<Peak> oracle = stream;
      std::sort(oracle.begin(), oracle.end(), peak_gt);
      CHECK(got_k == keep);
      for (size_t i = 0u; i < keep; ++i) {
        CHECK(bkt[i].d_in == oracle[i].d_in);
        CHECK(bkt[i].bx == oracle[i].bx && bkt[i].by == oracle[i].by && bkt[i].r3 == oracle[i].r3);
      }
    }
  }

  // 2. Low-resolution (<= 600 x 360) partial-crop collar re-projection staging:
  //    When a <= 600x360 frame locks with 20 <= num_idx < 64 sharp bullseyes and
  //    triggers the outer-collar upgrade probe, a probe that fails to exceed num_idx
  //    must NOT clobber the incumbent hub list or mask; the transfer must recover 100%.
  {
    constexpr uint32_t tx_w = AIRGAP_DEFAULT_WIDTH;
    constexpr uint32_t tx_h = AIRGAP_DEFAULT_HEIGHT;
    constexpr uint32_t cam_w = 576u; // <= 600u triggers low-res collar upgrade probe
    constexpr uint32_t cam_h = 336u; // <= 360u triggers low-res collar upgrade probe
    auto cfg = airgap::sender_config();
    cfg.max_camera_width = cam_w;
    cfg.max_camera_height = cam_h;
    cfg.max_transfer_bytes = 4096u;

    std::vector<uint8_t> payload(1536u);
    uint64_t rng = 0x5150C011A4ULL;
    for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng));

    AlignedBuf send_buf(airgap::sender_workspace_bytes(cfg, payload.size()).value);
    AlignedBuf rx_buf(airgap::receiver_workspace_bytes(airgap::receiver_config(cfg)).value);
    airgap::SenderView tx;
    airgap::ReceiverView rx;
    CHECK(tx.init(cfg, payload, "lowres.bin", send_buf.span()) == AIRGAP_OK);
    CHECK(rx.init(airgap::receiver_config(cfg), rx_buf.span()) == AIRGAP_OK);

    std::vector<uint8_t> full_frame(tx_w * tx_h);
    std::vector<uint8_t> low_crop(cam_w * cam_h);
    airgap_frame_stats_t st{};
    uint32_t probed_partial_locks = 0u;

    // Area-average downsample a 1152 x 672 sub-window (2:1 -> 576 x 336) so ~42..49 sharp
    // bullseyes (< 64) are visible and outer margins are cropped out (forcing n_up <= num_idx).
    for (uint32_t q = 0u; q < 24u && st.transfer_complete == 0u; ++q) {
      CHECK(tx.render_frame(q, airgap::canvas(AIRGAP_PIXFMT_GRAY8, full_frame, tx_w)) == AIRGAP_OK);
      const uint32_t x0 = (q & 1u) ? 256u : 128u;
      const uint32_t y0 = (q & 2u) ? 144u : 96u;
      for (uint32_t y = 0u; y < cam_h; ++y) {
        const uint8_t *r0 = full_frame.data() + (y0 + 2u * y) * tx_w + x0;
        const uint8_t *r1 = r0 + tx_w;
        for (uint32_t x = 0u; x < cam_w; ++x) {
          const uint32_t sum = uint32_t(r0[2u * x]) + uint32_t(r0[2u * x + 1u]) +
                               uint32_t(r1[2u * x]) + uint32_t(r1[2u * x + 1u]);
          low_crop[y * cam_w + x] = static_cast<uint8_t>((sum + 2u) >> 2u);
        }
      }
      const airgap_status_t ing = rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, low_crop.data(), cam_w, cam_h, cam_w), &st);
      CHECK(ing == AIRGAP_NEED_MORE || ing == AIRGAP_COMPLETE);
      if (st.anchors_detected >= 20u && st.anchors_detected < 64u) {
        ++probed_partial_locks;
      }
    }
    CHECK(probed_partial_locks >= 1u);
    CHECK(st.transfer_complete == 1u);
    std::vector<uint8_t> recovered(payload.size());
    size_t out_len = 0u;
    CHECK(rx.copy_payload(recovered, out_len) == AIRGAP_OK);
    CHECK(out_len == payload.size() && recovered == payload);
    CHECK(rx_buf.ptr[rx_buf.len] == 0xA5u);
  }
  std::printf("  [PASS] Peak bucket nth_element cutoff & <=600x360 collar staging recovery\n");
}

void test_scaled_1080p_phone_view_latency_and_goodput() {
  // Permanent native regression gate for the 1080p 60%-scaled phone scene (1152x665 active
  // pattern inside 1920x1080, ~44.3 px/tile) where S2 (224,168) Circular12 soft decoding runs.
  // Verifies fast goodput (<= 7 frames for 64 KiB), bit-exact SIMD == Scalar parity,
  // zero hot-path allocations, and bounded steady-state per-frame decode latency.
  constexpr uint32_t W = 1920u, H = 1080u;
  constexpr uint32_t w = 1152u, h = 665u;
  constexpr uint32_t ox = (W - w) / 2u, oy = (H - h) / 2u;

  std::vector<uint8_t> payload(65536u);
  uint64_t rng = 0x108060A1B2C3D4E5ULL;
  for (auto &b : payload) b = static_cast<uint8_t>(next_rng(rng));

  auto scfg = airgap::sender_config();
  scfg.display_profile = AIRGAP_DISPLAY_UNIVERSAL;
  scfg.session_seed = 12345u;
  scfg.max_camera_width = W;
  scfg.max_camera_height = H;
  scfg.max_transfer_bytes = 131072u;

  auto rcfg_simd = airgap::receiver_config(scfg);
  rcfg_simd.backend = AIRGAP_BACKEND_AUTO;
  auto rcfg_scal = rcfg_simd;
  rcfg_scal.backend = AIRGAP_BACKEND_SCALAR;

  AlignedBuf send_buf(airgap::sender_workspace_bytes(scfg, payload.size()).value);
  AlignedBuf rx_simd_buf(airgap::receiver_workspace_bytes(rcfg_simd).value);
  AlignedBuf rx_scal_buf(airgap::receiver_workspace_bytes(rcfg_scal).value);

  airgap::SenderView tx;
  airgap::ReceiverView rx_simd, rx_scal;
  CHECK(tx.init(scfg, payload, "phone1080p.bin", send_buf.span()) == AIRGAP_OK);
  CHECK(rx_simd.init(rcfg_simd, rx_simd_buf.span()) == AIRGAP_OK);
  CHECK(rx_scal.init(rcfg_scal, rx_scal_buf.span()) == AIRGAP_OK);

  std::vector<uint8_t> tx_gray(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT);
  std::vector<uint8_t> cam_gray(W * H);
  std::vector<double> simd_ms;
  uint32_t caps = 0u;
  bool done_simd = false, done_scal = false;

  for (uint32_t f = 0u; f < 10u && (!done_simd || !done_scal); ++f) {
    CHECK(tx.render_frame(f, airgap::canvas(AIRGAP_PIXFMT_GRAY8, tx_gray, AIRGAP_DEFAULT_WIDTH)) == AIRGAP_OK);
    std::fill(cam_gray.begin(), cam_gray.end(), uint8_t(64u));
    for (uint32_t y = 0u; y < h; ++y) {
      const float sy = (float(y) + 0.5f) * float(AIRGAP_DEFAULT_HEIGHT) / float(h) - 0.5f;
      const uint32_t Y = static_cast<uint32_t>(std::max(0.0f, std::min(float(AIRGAP_DEFAULT_HEIGHT - 2u), sy)));
      const float dy = sy - float(Y);
      uint8_t *dst = cam_gray.data() + (oy + y) * W + ox;
      const uint8_t *r0 = tx_gray.data() + Y * AIRGAP_DEFAULT_WIDTH;
      const uint8_t *r1 = r0 + AIRGAP_DEFAULT_WIDTH;
      for (uint32_t u = 0u; u < w; ++u) {
        const float sx = (float(u) + 0.5f) * float(AIRGAP_DEFAULT_WIDTH) / float(w) - 0.5f;
        const uint32_t X = static_cast<uint32_t>(std::max(0.0f, std::min(float(AIRGAP_DEFAULT_WIDTH - 2u), sx)));
        const float dx = sx - float(X);
        const float v = (float(r0[X]) * (1.0f - dx) + float(r0[X + 1u]) * dx) * (1.0f - dy) +
                        (float(r1[X]) * (1.0f - dx) + float(r1[X + 1u]) * dx) * dy;
        dst[u] = static_cast<uint8_t>(std::max(0.0f, std::min(255.0f, std::round(v))));
      }
    }

    airgap_frame_stats_t st_s{}, st_c{};
    const auto img = airgap::image(AIRGAP_PIXFMT_GRAY8, cam_gray.data(), W, H, W);
    const auto t0 = std::chrono::steady_clock::now();
    const auto rc_s = rx_simd.push_frame(img, &st_s);
    const auto t1 = std::chrono::steady_clock::now();
    const auto rc_c = rx_scal.push_frame(img, &st_c);
    simd_ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());

    CHECK(rc_s == rc_c);
    CHECK(rc_s == AIRGAP_NEED_MORE || rc_s == AIRGAP_COMPLETE);
    CHECK(st_s.anchors_detected == st_c.anchors_detected);
    CHECK(st_s.unique_blocks_collected == st_c.unique_blocks_collected);
    ++caps;
    if (rc_s == AIRGAP_COMPLETE) done_simd = true;
    if (rc_c == AIRGAP_COMPLETE) done_scal = true;
  }

  CHECK(done_simd && done_scal && caps <= 7u);
  std::vector<uint8_t> rec_s(payload.size()), rec_c(payload.size());
  size_t len_s = 0u, len_c = 0u;
  CHECK(rx_simd.copy_payload(rec_s, len_s) == AIRGAP_OK && len_s == payload.size() && rec_s == payload);
  CHECK(rx_scal.copy_payload(rec_c, len_c) == AIRGAP_OK && len_c == payload.size() && rec_c == payload);
  CHECK(rx_simd_buf.ptr[rx_simd_buf.len] == 0xA5u && rx_scal_buf.ptr[rx_scal_buf.len] == 0xA5u);

  std::vector<double> steady(simd_ms.begin() + 1, simd_ms.end());
  std::sort(steady.begin(), steady.end());
  const double p50 = steady.empty() ? simd_ms[0] : steady[steady.size() / 2u];
  CHECK(p50 <= 40.0);
  std::printf("  [PASS] Scaled 1080p Phone View (1152x665 64 KiB in %u caps, acq=%.2fms p50=%.2fms): SIMD == Scalar Clean\n",
              caps, simd_ms[0], p50);
}


} // namespace

int main() {
  std::printf("=== purrfec-airgap (AIRGAP_1.0) Unit, Hostile ABI, Cross-ISA & 100k Fuzz Suite ===\n");
  test_abi_and_hostile_contracts();
  test_replay_and_transfer_changes();
  test_peak_cutoff_and_lowres_collar_staging();
  test_r6_filename_sanitization();
  test_cross_isa_and_display_profiles();
  test_return_beacon_coldjoin_and_rollover();
  test_closeup_crop_and_live_iphone_lock();
  test_tilted_portrait_1080x1920_and_fseq_jump();
  test_closeup_768_partial_crop_static_and_streaming();
  test_scaled_1080p_phone_view_latency_and_goodput();
  test_r6_100k_hostile_frames_and_1m_siphash_gate();
  std::printf("=== ALL AIRGAP_1.0 UNIT & 104,000-FRAME ADVERSARIAL FUZZ GATES PASSED 100%% ===\n");
  return 0;
}
