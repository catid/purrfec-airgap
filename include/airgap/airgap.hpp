/*
 * purrfec-airgap (AIRGAP_1.0) — Header-Only C++20 Wrapper Over Strict C99 ABI
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_HPP
#define PURRFEC_AIRGAP_HPP

#include "airgap/airgap.h"
#include <cstddef>
#include <cstdint>
#include <span>

namespace airgap {

/* Value-or-status return for workspace sizing queries where AIRGAP_OK (0) is the sole success state.
   Streaming ingest_* methods return airgap_status_t directly because AIRGAP_NEED_MORE (1) and
   AIRGAP_COMPLETE (2) are positive progress states. */
template <typename T>
struct Result {
  airgap_status_t status = AIRGAP_OK;
  T value{};

  [[nodiscard]] constexpr bool ok() const noexcept { return status == AIRGAP_OK; }
  [[nodiscard]] constexpr explicit operator bool() const noexcept { return ok(); }
};

[[nodiscard]] inline Result<size_t> sender_workspace_bytes(
    const airgap_config_t &cfg, size_t payload_bytes) noexcept {
  size_t bytes = 0u;
  const airgap_status_t st = airgap_sender_workspace_size(&cfg, payload_bytes, &bytes);
  return {st, bytes};
}

[[nodiscard]] inline Result<size_t> receiver_workspace_bytes(
    const airgap_config_t &cfg) noexcept {
  size_t bytes = 0u;
  const airgap_status_t st = airgap_receiver_workspace_size(&cfg, &bytes);
  return {st, bytes};
}

[[nodiscard]] inline airgap_config_t default_config() noexcept {
  airgap_config_t cfg{};
  airgap_config_init(&cfg);
  return cfg;
}

[[nodiscard]] inline airgap_config_t default_config(
    airgap_preset_t preset,
    airgap_backend_t backend = AIRGAP_BACKEND_AUTO,
    airgap_grid_t grid = AIRGAP_GRID_AUTO) noexcept {
  airgap_config_t cfg{};
  airgap_config_init(&cfg);
  cfg.preset = static_cast<uint32_t>(preset);
  cfg.backend = static_cast<uint32_t>(backend);
  cfg.grid = static_cast<uint32_t>(grid);
  return cfg;
}

[[nodiscard]] inline airgap_status_t render_beacon(
    const airgap_beacon_state_t &beacon,
    airgap_pixel_format_t fmt,
    uint32_t width,
    uint32_t height,
    std::span<uint8_t> framebuffer,
    size_t stride_bytes) noexcept {
  return airgap_beacon_render(
      &beacon, static_cast<uint32_t>(fmt), width, height,
      framebuffer.data(), stride_bytes, framebuffer.size());
}

class SenderView {
public:
  SenderView() noexcept = default;

  airgap_status_t init(
      const airgap_config_t &cfg,
      std::span<const uint8_t> payload,
      const char *filename,
      std::span<uint8_t> workspace64) noexcept {
    handle_ = nullptr;
    return airgap_sender_init(
        &cfg, payload.data(), payload.size(), filename,
        workspace64.data(), workspace64.size(), &handle_);
  }

  [[nodiscard]] airgap_status_t manifest(airgap_manifest_t &out) const noexcept {
    return airgap_sender_manifest(handle_, &out);
  }

  [[nodiscard]] airgap_status_t render_frame(
      uint32_t frame_seq,
      airgap_pixel_format_t fmt,
      std::span<uint8_t> framebuffer,
      size_t stride_bytes) noexcept {
    return airgap_sender_render_frame(
        handle_, frame_seq, static_cast<uint32_t>(fmt),
        framebuffer.data(), stride_bytes, framebuffer.size());
  }

  [[nodiscard]] airgap_status_t ingest_beacon(
      airgap_pixel_format_t fmt,
      const void *pixels,
      uint32_t width,
      uint32_t height,
      size_t stride_bytes,
      airgap_sender_feedback_result_t *out_result = nullptr) noexcept {
    return airgap_sender_ingest_beacon(
        handle_, static_cast<uint32_t>(fmt), pixels,
        width, height, stride_bytes, out_result);
  }

  [[nodiscard]] airgap_sender_t *raw() noexcept { return handle_; }
  [[nodiscard]] const airgap_sender_t *raw() const noexcept { return handle_; }

private:
  airgap_sender_t *handle_ = nullptr;
};

class ReceiverView {
public:
  ReceiverView() noexcept = default;

  airgap_status_t init(
      const airgap_config_t &cfg,
      std::span<uint8_t> workspace64) noexcept {
    handle_ = nullptr;
    return airgap_receiver_init(
        &cfg, workspace64.data(), workspace64.size(), &handle_);
  }

  airgap_status_t reset() noexcept {
    return airgap_receiver_reset(handle_);
  }

  [[nodiscard]] airgap_status_t ingest_frame(
      airgap_pixel_format_t fmt,
      const void *pixels,
      uint32_t width,
      uint32_t height,
      size_t stride_bytes,
      airgap_frame_stats_t *out_stats = nullptr) noexcept {
    return airgap_receiver_ingest_frame(
        handle_, static_cast<uint32_t>(fmt), pixels,
        width, height, stride_bytes, out_stats);
  }

  [[nodiscard]] airgap_status_t manifest(airgap_manifest_t &out) const noexcept {
    return airgap_receiver_manifest(handle_, &out);
  }

  [[nodiscard]] airgap_status_t copy_payload(
      std::span<uint8_t> out_buf, size_t &out_bytes) const noexcept {
    return airgap_receiver_copy_payload(
        handle_, out_buf.data(), out_buf.size(), &out_bytes);
  }

  [[nodiscard]] airgap_status_t feedback(airgap_beacon_state_t &out) const noexcept {
    return airgap_receiver_feedback(handle_, &out);
  }

  [[nodiscard]] airgap_status_t diagnostics(airgap_receiver_diagnostics_t &out) const noexcept {
    return airgap_receiver_diagnostics(handle_, &out);
  }

  [[nodiscard]] airgap_receiver_t *raw() noexcept { return handle_; }
  [[nodiscard]] const airgap_receiver_t *raw() const noexcept { return handle_; }

private:
  airgap_receiver_t *handle_ = nullptr;
};

} // namespace airgap

#endif /* PURRFEC_AIRGAP_HPP */
