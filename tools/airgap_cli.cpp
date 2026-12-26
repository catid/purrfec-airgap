/*
 * purrfec-airgap (AIRGAP_1.0 v3.0.0) — Command-Line Optical File Sender, Receiver & Benchmark Tool
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap/airgap.hpp"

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

static airgap_preset_t parse_preset(const char *s) {
  if (std::strcmp(s, "safe") == 0) return AIRGAP_PRESET_SAFE;
  if (std::strcmp(s, "balanced") == 0) return AIRGAP_PRESET_BALANCED;
  if (std::strcmp(s, "turbo") == 0) return AIRGAP_PRESET_TURBO;
  if (std::strcmp(s, "continuous") == 0) return AIRGAP_PRESET_CONTINUOUS;
  std::fprintf(stderr, "Unknown preset '%s' (expected safe, balanced, turbo, or continuous)\n", s);
  std::exit(1);
}

static airgap_grid_t parse_grid(const char *s) {
  if (std::strcmp(s, "auto") == 0) return AIRGAP_GRID_AUTO;
  if (std::strcmp(s, "coarse") == 0) return AIRGAP_GRID_COARSE_69X40;
  if (std::strcmp(s, "wide") == 0) return AIRGAP_GRID_WIDE_104X60;
  if (std::strcmp(s, "med") == 0) return AIRGAP_GRID_MED_138X80;
  if (std::strcmp(s, "dense") == 0) return AIRGAP_GRID_DENSE_208X120;
  std::fprintf(stderr, "Unknown grid '%s' (expected auto, coarse, wide, med, or dense)\n", s);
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
  if (w == 0u || h == 0u || w > 3840u || h > 3840u) return false;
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
  const uint32_t presets[4] = {
      AIRGAP_PRESET_SAFE,
      AIRGAP_PRESET_BALANCED,
      AIRGAP_PRESET_TURBO,
      AIRGAP_PRESET_CONTINUOUS,
  };
  const char *names[4] = {"safe", "balanced", "turbo", "continuous"};
  for (uint32_t i = 0u; i < 4u; ++i) {
    airgap_preset_info_t info{};
    airgap_preset_info(presets[i], &info);
    std::printf("  preset %-10s: K=%u phases, %4u bits/cell, %5u B/strip, %5u B/frame (%.2f MB/s @ 60 Hz)\n",
                names[i], info.phase_count, info.bits_per_cell,
                info.strip_payload_bytes, info.frame_payload_bytes,
                (info.frame_payload_bytes * 60.0) / 1e6);
  }
  return 0;
}

static int run_bench() {
  run_info();
  const size_t file_bytes = 262144u; // 256 KiB benchmark payload
  std::vector<uint8_t> payload(file_bytes);
  for (size_t i = 0; i < file_bytes; ++i) payload[i] = static_cast<uint8_t>((i * 131u + 17u) & 0xFFu);

  const airgap_preset_t presets[4] = {
      AIRGAP_PRESET_SAFE,
      AIRGAP_PRESET_BALANCED,
      AIRGAP_PRESET_TURBO,
      AIRGAP_PRESET_CONTINUOUS,
  };
  const char *pnames[4] = {
      "Safe (K=3 LDPC-1/2)",
      "Balanced (K=2 TPC-128x128)",
      "Turbo (K=2 RS1B-255,223)",
      "Continuous (91-Hub 5-Shell)",
  };
  for (uint32_t i = 0u; i < 4u; ++i) {
    airgap_config_t cfg = airgap::default_config(presets[i], AIRGAP_BACKEND_AUTO);
    cfg.max_camera_width = AIRGAP_DEFAULT_WIDTH;
    cfg.max_camera_height = AIRGAP_DEFAULT_HEIGHT;
    cfg.max_transfer_bytes = 524288u;

    size_t sws_n = 0u, rws_n = 0u;
    if (airgap_sender_workspace_size(&cfg, payload.size(), &sws_n) != AIRGAP_OK) return 1;
    if (airgap_receiver_workspace_size(&cfg, &rws_n) != AIRGAP_OK) return 1;
    AlignedBuf sws(sws_n), rws(rws_n);

    airgap::SenderView sender;
    airgap::ReceiverView receiver;
    if (sender.init(cfg, payload, "bench.bin", sws.span()) != AIRGAP_OK) return 1;
    if (receiver.init(cfg, rws.span()) != AIRGAP_OK) return 1;

    std::vector<uint8_t> frame(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 4u);
    const uint32_t n_render = 24u;
    const auto t0 = std::chrono::steady_clock::now();
    for (uint32_t f = 0u; f < n_render; ++f) {
      if (sender.render_frame(f, AIRGAP_PIXFMT_RGBA8, frame, AIRGAP_DEFAULT_WIDTH * 4u) != AIRGAP_OK) return 1;
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double tx_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / n_render;

    airgap_manifest_t man{};
    if (sender.manifest(man) != AIRGAP_OK) return 1;
    airgap_preset_info_t pinfo{};
    if (airgap_preset_info(presets[i], &pinfo) != AIRGAP_OK) return 1;
    const uint32_t blks_per_frm = std::max(1u, (presets[i] == AIRGAP_PRESET_CONTINUOUS) ? (pinfo.frame_payload_bytes / std::max(1u, man.block_bytes)) : pinfo.strip_count);
    const uint32_t max_frames = (man.total_blocks + blks_per_frm - 1u) / blks_per_frm + 32u;
    uint32_t rx_frames = 0u;
    bool completed = false;
    double rx_sum_ms = 0.0;
    for (uint32_t f = 0u; f < max_frames; ++f) {
      if (sender.render_frame(f, AIRGAP_PIXFMT_RGBA8, frame, AIRGAP_DEFAULT_WIDTH * 4u) != AIRGAP_OK) return 1;
      ++rx_frames;
      const auto r0 = std::chrono::steady_clock::now();
      const airgap_status_t st = receiver.ingest_frame(
          AIRGAP_PIXFMT_RGBA8, frame.data(),
          AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT,
          AIRGAP_DEFAULT_WIDTH * 4u);
      const auto r1 = std::chrono::steady_clock::now();
      rx_sum_ms += std::chrono::duration<double, std::milli>(r1 - r0).count();
      if (st == AIRGAP_COMPLETE) {
        completed = true;
        break;
      }
      if (st < 0) return 1;
    }
    if (!completed) {
      std::fprintf(stderr, "Benchmark failed to complete preset %s\n", pnames[i]);
      return 1;
    }
    std::vector<uint8_t> recovered(payload.size());
    size_t out_n = 0u;
    if (receiver.copy_payload(recovered, out_n) != AIRGAP_OK ||
        out_n != payload.size() ||
        std::memcmp(recovered.data(), payload.data(), out_n) != 0) {
      return 1;
    }
    const double rx_ms = std::max(0.01, rx_sum_ms / rx_frames);
    std::printf("  %-26s: render=%5.2f ms (%6.1f FPS), ingest=%5.2f ms (%6.1f FPS), completed 256 KiB in %u frames\n",
                pnames[i], tx_ms, 1000.0 / tx_ms, rx_ms, 1000.0 / rx_ms, rx_frames);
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
    airgap_preset_t preset = AIRGAP_PRESET_CONTINUOUS;
    airgap_grid_t grid = AIRGAP_GRID_AUTO;
    uint32_t extra_frames = 4u;
    uint32_t flags = AIRGAP_FLAG_NONE;
    for (int i = 4; i < argc; ++i) {
      if (std::strcmp(argv[i], "--far") == 0) {
        flags |= AIRGAP_FLAG_CONTINUOUS_FAR;
      } else if (i + 1 < argc && std::strcmp(argv[i], "--preset") == 0) {
        preset = parse_preset(argv[++i]);
      } else if (i + 1 < argc && std::strcmp(argv[i], "--grid") == 0) {
        grid = parse_grid(argv[++i]);
      } else if (i + 1 < argc && std::strcmp(argv[i], "--extra-frames") == 0) {
        extra_frames = static_cast<uint32_t>(std::atoi(argv[++i]));
      }
    }
    std::ifstream ifs(in_path, std::ios::binary);
    if (!ifs) {
      std::fprintf(stderr, "Failed to open input file '%s'\n", in_path.c_str());
      return 1;
    }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    airgap_config_t cfg = airgap::default_config(preset, AIRGAP_BACKEND_AUTO, grid);
    cfg.flags = flags;
    cfg.max_transfer_bytes = std::min<uint64_t>(AIRGAP_MAX_TRANSFER_BYTES, std::max<uint64_t>(1048576ULL, data.size()));

    size_t sws_n = 0u;
    if (airgap_sender_workspace_size(&cfg, data.size(), &sws_n) != AIRGAP_OK) return 1;
    AlignedBuf sws(sws_n);
    airgap::SenderView sender;
    const std::string base_name = std::filesystem::path(in_path).filename().string();
    if (sender.init(cfg, data, base_name.c_str(), sws.span()) != AIRGAP_OK) return 1;

    airgap_manifest_t man{};
    if (sender.manifest(man) != AIRGAP_OK) return 1;
    uint32_t min_frames = 1u;
    if (preset == AIRGAP_PRESET_CONTINUOUS) {
      airgap_preset_info_t pinfo{};
      if (airgap_preset_info(preset, &pinfo) != AIRGAP_OK) return 1;
      const uint32_t blks_per_frame = std::max(1u, pinfo.frame_payload_bytes / std::max(1u, man.block_bytes));
      min_frames = (man.total_blocks + blks_per_frame - 1u) / blks_per_frame + 2u;
    } else {
      const uint32_t eff_grid = (grid == AIRGAP_GRID_AUTO)
          ? static_cast<uint32_t>(preset == AIRGAP_PRESET_SAFE ? AIRGAP_GRID_WIDE_104X60 : AIRGAP_GRID_DENSE_208X120)
          : static_cast<uint32_t>(grid);
      airgap_grid_info_t ginfo{};
      if (airgap_grid_info(eff_grid, &ginfo) != AIRGAP_OK) return 1;
      min_frames = (man.total_blocks + ginfo.strip_count - 1u) / ginfo.strip_count;
    }
    const uint32_t total_frames = min_frames + extra_frames;

    std::filesystem::create_directories(out_dir);
    std::vector<uint8_t> rgb(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 3u);
    for (uint32_t f = 0u; f < total_frames; ++f) {
      if (sender.render_frame(f, AIRGAP_PIXFMT_RGB8, rgb, AIRGAP_DEFAULT_WIDTH * 3u) != AIRGAP_OK) return 1;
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
    airgap_preset_t preset = AIRGAP_PRESET_CONTINUOUS;
    for (int i = 4; i < argc; ++i) {
      if (i + 1 < argc && std::strcmp(argv[i], "--preset") == 0) {
        preset = parse_preset(argv[++i]);
      }
    }
    std::vector<std::string> files;
    for (const auto &ent : std::filesystem::directory_iterator(in_dir)) {
      if (ent.path().extension() == ".ppm") files.push_back(ent.path().string());
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
      std::fprintf(stderr, "No .ppm frames found in '%s'\n", in_dir.c_str());
      return 1;
    }

    airgap_config_t cfg = airgap::default_config(preset, AIRGAP_BACKEND_AUTO);
    cfg.max_camera_width = 3840u;
    cfg.max_camera_height = 3840u;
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
      st = receiver.ingest_frame(AIRGAP_PIXFMT_RGB8, rgb.data(), w, h, static_cast<size_t>(w) * 3u);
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
    if (!ofs.is_open()) {
      std::fprintf(stderr, "Failed to open output file '%s' for writing\n", out_path.c_str());
      return 1;
    }
    if (out_n > 0u) {
      ofs.write(reinterpret_cast<const char *>(out.data()), static_cast<std::streamsize>(out_n));
    }
    ofs.flush();
    ofs.close();
    if (!ofs) {
      std::fprintf(stderr, "Failed to write/flush %zu bytes to '%s'\n", out_n, out_path.c_str());
      return 1;
    }
    std::printf("Recovered '%s' (%zu B, SHA-256 verified) -> %s\n",
                man.filename, out_n, out_path.c_str());
    return 0;
  }

  std::fprintf(stderr, "Usage: %s [info | bench | send <in_file> <out_ppm_dir> [--preset continuous|safe|balanced|turbo] [--grid auto|coarse|wide|med|dense] [--extra-frames N] | recv <in_ppm_dir> <out_file> [--preset continuous|safe|balanced|turbo]]\n", argv[0]);
  return 1;
}
