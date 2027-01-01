/*
 * purrfec-airgap (AIRGAP_1.0) — Command-Line Optical File Sender, Receiver & Benchmark Tool
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap/airgap.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

struct AlignedBuf {
  std::vector<uint8_t> raw;
  uint8_t *ptr = nullptr;
  size_t len = 0u;
  explicit AlignedBuf(size_t bytes) : raw(bytes + 128u, 0u), len(bytes) {
    ptr = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(raw.data()) + 63u) & ~uintptr_t{63u});
  }
  std::span<uint8_t> span() noexcept { return {ptr, len}; }
};

static airgap_display_profile_t parse_display_profile(const char *s) {
  if (std::strcmp(s, "universal") == 0) return AIRGAP_DISPLAY_UNIVERSAL;
  if (std::strcmp(s, "fast") == 0) return AIRGAP_DISPLAY_FAST_IPS_OLED;
  std::fprintf(stderr, "Unknown display profile '%s' (expected universal or fast)\n", s);
  std::exit(1);
}

static bool write_ppm(const std::string &path, uint32_t w, uint32_t h, const uint8_t *rgb) {
  std::ofstream f(path, std::ios::binary);
  if (!f) return false;
  char hdr[64];
  const int n = std::snprintf(hdr, sizeof(hdr), "P6\n%u %u\n255\n", w, h);
  f.write(hdr, n);
  f.write(reinterpret_cast<const char *>(rgb), static_cast<std::streamsize>(w) * h * 3);
  return static_cast<bool>(f);
}

static bool read_ppm(const std::string &path, uint32_t &w, uint32_t &h, std::vector<uint8_t> &rgb) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::string magic;
  uint32_t maxv = 0u;
  if (!(f >> magic >> w >> h >> maxv) || magic != "P6" || maxv != 255u) return false;
  if (w == 0u || h == 0u || w > 4096u || h > 4096u) return false;
  int sep = f.get();
  if (sep == '\r' && f.peek() == '\n') sep = f.get();
  if (sep == EOF || !std::isspace(static_cast<unsigned char>(sep))) return false;
  const size_t nbytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 3u;
  rgb.resize(nbytes);
  f.read(reinterpret_cast<char *>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
  return f.gcount() == static_cast<std::streamsize>(rgb.size());
}

static int run_info() {
  std::printf("purrfec-airgap v%s (ABI v%u, active SIMD backend: %s)\n",
              airgap_version_string(), airgap_abi_version(),
              airgap_backend_name(airgap_active_backend(AIRGAP_BACKEND_AUTO)));
  std::printf("  display universal: 91 bullseyes, 5 wavelet shells, Period-2 H16/B8 S2 (28 B/tile, VA-LCD safe)\n");
  std::printf("  display fast     : 91 bullseyes, 5 wavelet shells, Dual-H16 S2 (32 B/tile, fast IPS/OLED)\n");
  return 0;
}

static int run_bench() {
  run_info();
  const size_t file_bytes = 131072u;
  std::vector<uint8_t> payload(file_bytes);
  for (size_t i = 0; i < file_bytes; ++i) payload[i] = static_cast<uint8_t>((i * 131u + 17u) & 0xFFu);

  const airgap_display_profile_t profs[2] = {
      AIRGAP_DISPLAY_UNIVERSAL,
      AIRGAP_DISPLAY_FAST_IPS_OLED,
  };
  const char *pnames[2] = {
      "Universal (Period-2 H16/B8, 28 B/tile)",
      "Fast IPS/OLED (Dual-H16, 32 B/tile)",
  };

  for (uint32_t i = 0u; i < 2u; ++i) {
    airgap_sender_config_t cfg = airgap::sender_config(profs[i], AIRGAP_BACKEND_AUTO);
    cfg.max_camera_width = AIRGAP_DEFAULT_WIDTH;
    cfg.max_camera_height = AIRGAP_DEFAULT_HEIGHT;
    cfg.max_transfer_bytes = 262144u;

    auto rcfg = airgap::receiver_config(cfg);
    size_t sws_n = 0u, rws_n = 0u;
    if (airgap_sender_workspace_size(&cfg, payload.size(), &sws_n) != AIRGAP_OK) return 1;
    if (airgap_receiver_workspace_size(&rcfg, &rws_n) != AIRGAP_OK) return 1;
    AlignedBuf sws(sws_n), rws(rws_n);
    airgap::SenderView tx;
    airgap::ReceiverView rx;
    if (tx.init(cfg, payload, "bench.bin", sws.span()) != AIRGAP_OK) return 1;
    if (rx.init(airgap::receiver_config(cfg), rws.span()) != AIRGAP_OK) return 1;

    std::vector<uint8_t> rgba(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    const auto t0 = std::chrono::steady_clock::now();
    uint32_t frames = 0u;
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (uint32_t f = 0u; f < 64u && st != AIRGAP_COMPLETE; ++f) {
      if (tx.render_frame(f, airgap::canvas(AIRGAP_PIXFMT_RGBA32, rgba, AIRGAP_DEFAULT_WIDTH * 4u)) != AIRGAP_OK) return 1;
      st = rx.push_frame(airgap::image(AIRGAP_PIXFMT_RGBA32, rgba.data(), AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AIRGAP_DEFAULT_WIDTH * 4u));
      ++frames;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (st != AIRGAP_COMPLETE) return 1;
    std::printf("  %-40s: %2u frames, %.2f ms/frame total (TX+RX), RX arena %.2f MiB\n",
                pnames[i], frames, ms / frames, rws_n / (1024.0 * 1024.0));
  }
  return 0;
}

} // namespace

int main(int argc, char **argv) {
  if (argc < 2 || std::strcmp(argv[1], "info") == 0) {
    return run_info();
  }
  if (std::strcmp(argv[1], "bench") == 0) {
    return run_bench();
  }
  if (std::strcmp(argv[1], "send") == 0 && argc >= 4) {
    const std::string in_path = argv[2];
    const std::string out_dir = argv[3];
    airgap_display_profile_t prof = AIRGAP_DISPLAY_UNIVERSAL;
    uint32_t extra_frames = 4u;
    for (int i = 4; i < argc; ++i) {
      if (i + 1 < argc && std::strcmp(argv[i], "--display") == 0) {
        prof = parse_display_profile(argv[++i]);
      } else if (i + 1 < argc && std::strcmp(argv[i], "--extra-frames") == 0) {
        extra_frames = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
      }
    }

    std::ifstream ifs(in_path, std::ios::binary);
    if (!ifs) {
      std::fprintf(stderr, "Cannot open input file '%s'\n", in_path.c_str());
      return 1;
    }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    airgap_sender_config_t cfg = airgap::sender_config(prof, AIRGAP_BACKEND_AUTO);
    cfg.max_transfer_bytes = std::max<uint64_t>(1048576ULL, data.size());

    size_t sws_n = 0u;
    if (airgap_sender_workspace_size(&cfg, data.size(), &sws_n) != AIRGAP_OK) return 1;
    AlignedBuf sws(sws_n);
    airgap::SenderView sender;
    const std::string base_name = std::filesystem::path(in_path).filename().string();
    if (sender.init(cfg, data, base_name.c_str(), sws.span()) != AIRGAP_OK) return 1;

    airgap_manifest_t man{};
    if (sender.manifest(man) != AIRGAP_OK) return 1;
    const uint32_t bytes_per_frame = (prof == AIRGAP_DISPLAY_FAST_IPS_OLED) ? 15600u : 14100u;
    const uint32_t blks_per_frame = std::max(1u, bytes_per_frame / std::max(1u, man.block_bytes));
    const uint32_t total_frames = (man.total_blocks + blks_per_frame - 1u) / blks_per_frame + 2u + extra_frames;

    std::filesystem::create_directories(out_dir);
    std::vector<uint8_t> rgb(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 3u);
    for (uint32_t f = 0u; f < total_frames; ++f) {
      if (sender.render_frame(f, airgap::canvas(AIRGAP_PIXFMT_RGB24, rgb, AIRGAP_DEFAULT_WIDTH * 3u)) != AIRGAP_OK) return 1;
      char fname[64];
      std::snprintf(fname, sizeof(fname), "/frame_%05u.ppm", f);
      if (!write_ppm(out_dir + fname, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, rgb.data())) return 1;
    }
    std::printf("Rendered %u frames (%llu B payload) -> %s\n",
                total_frames, static_cast<unsigned long long>(data.size()), out_dir.c_str());
    return 0;
  }
  if (std::strcmp(argv[1], "recv") == 0 && argc >= 4) {
    const std::string in_dir = argv[2];
    const std::string out_path = argv[3];
    std::vector<std::string> files;
    for (const auto &ent : std::filesystem::directory_iterator(in_dir)) {
      if (ent.path().extension() == ".ppm") files.push_back(ent.path().string());
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
      std::fprintf(stderr, "No .ppm frames found in '%s'\n", in_dir.c_str());
      return 1;
    }

    auto cfg = airgap::receiver_config();
    cfg.max_camera_width = 4096u;
    cfg.max_camera_height = 4096u;
    cfg.max_transfer_bytes = AIRGAP_MAX_TRANSFER_BYTES;

    size_t rws_n = 0u;
    if (airgap_receiver_workspace_size(&cfg, &rws_n) != AIRGAP_OK) return 1;
    AlignedBuf rws(rws_n);
    airgap::ReceiverView receiver;
    if (receiver.init(cfg, rws.span()) != AIRGAP_OK) return 1;

    std::vector<uint8_t> rgb;
    airgap_status_t st = AIRGAP_NEED_MORE;
    for (const auto &fp : files) {
      uint32_t w = 0u, h = 0u;
      if (!read_ppm(fp, w, h, rgb)) continue;
      st = receiver.push_frame(airgap::image(AIRGAP_PIXFMT_RGB24, rgb.data(), w, h, static_cast<size_t>(w) * 3u));
      if (st == AIRGAP_COMPLETE || st < 0) break;
    }
    if (st != AIRGAP_COMPLETE) {
      std::fprintf(stderr, "Transfer failed/incomplete after %zu frames (%s)\n",
                  files.size(), airgap_status_string(st));
      return (st == AIRGAP_ERR_CORRUPT_PAYLOAD) ? 3 : 2;
    }
    airgap_manifest_t man{};
    if (receiver.manifest(man) != AIRGAP_OK) return 1;
    std::vector<uint8_t> out(static_cast<size_t>(man.file_bytes));
    size_t out_n = 0u;
    if (receiver.copy_payload(out, out_n) != AIRGAP_OK) return 1;
    std::ofstream ofs(out_path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return 1;
    if (out_n > 0u) {
      ofs.write(reinterpret_cast<const char *>(out.data()), static_cast<std::streamsize>(out_n));
    }
    ofs.flush();
    ofs.close();
    if (!ofs) return 1;
    char safe_fn[AIRGAP_MAX_FILENAME_BYTES] = {};
    size_t sfi = 0u;
    for (size_t i = 0u; i + 1u < AIRGAP_MAX_FILENAME_BYTES && man.filename[i] != '\0'; ++i) {
      const uint8_t ch = static_cast<uint8_t>(man.filename[i]);
      if (ch >= 0x20u && ch < 0x7Fu && ch != '/' && ch != '\\') {
        safe_fn[sfi++] = static_cast<char>(ch);
      }
    }
    std::printf("Recovered '%s' (%zu B, SHA-256 verified) -> %s\n",
                safe_fn, out_n, out_path.c_str());
    return 0;
  }

  std::fprintf(stderr, "Usage: %s [info | bench | send <in_file> <out_ppm_dir> [--display universal|fast] [--extra-frames N] | recv <in_ppm_dir> <out_file>]\n", argv[0]);
  return 1;
}
