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

template <typename T>
struct Result {
  airgap_status_t status = AIRGAP_OK;
  T value{};

  [[nodiscard]] constexpr bool ok() const noexcept { return status == AIRGAP_OK; }
  [[nodiscard]] constexpr explicit operator bool() const noexcept { return ok(); }
};

[[nodiscard]] inline Result<size_t> sender_workspace_bytes(
    const airgap_sender_config_t &cfg, size_t payload_bytes) noexcept {
  size_t bytes = 0u;
  const airgap_status_t st = airgap_sender_workspace_size(&cfg, payload_bytes, &bytes);
  return {st, bytes};
}

[[nodiscard]] inline Result<size_t> receiver_workspace_bytes(
    const airgap_receiver_config_t &cfg) noexcept {
  size_t bytes = 0u;
  const airgap_status_t st = airgap_receiver_workspace_size(&cfg, &bytes);
  return {st, bytes};
}

[[nodiscard]] inline airgap_sender_config_t sender_config(
    airgap_display_profile_t profile = AIRGAP_DISPLAY_UNIVERSAL,
    airgap_backend_t backend = AIRGAP_BACKEND_AUTO) noexcept {
  airgap_sender_config_t cfg;
  airgap_sender_config_init(&cfg);
  cfg.display_profile = profile;
  cfg.backend = backend;
  return cfg;
}

[[nodiscard]] inline airgap_receiver_config_t receiver_config(
    airgap_backend_t backend = AIRGAP_BACKEND_AUTO) noexcept {
  airgap_receiver_config_t cfg;
  airgap_receiver_config_init(&cfg);
  cfg.backend = backend;
  return cfg;
}

inline airgap_receiver_config_t receiver_config(const airgap_sender_config_t &tx) noexcept {
  auto cfg = receiver_config(static_cast<airgap_backend_t>(tx.backend));
  cfg.max_camera_width = tx.max_camera_width;
  cfg.max_camera_height = tx.max_camera_height;
  cfg.max_transfer_bytes = tx.max_transfer_bytes;
  return cfg;
}

inline airgap_image_t image(uint32_t format, const void *data, int width, int height,
                             size_t stride) noexcept {
  return {format, width, height, 0, static_cast<const uint8_t *>(data), stride, nullptr, 0, nullptr, 0};
}
inline airgap_target_t canvas(uint32_t format, std::span<uint8_t> dst, size_t stride) noexcept {
  return {format, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, 0,
          dst.data(), stride, nullptr, 0, nullptr, 0, dst.size(), 0, 0};
}

class SenderView {
public:
  SenderView() noexcept = default;
  SenderView(const SenderView&) = delete;
  SenderView& operator=(const SenderView&) = delete;
  SenderView(SenderView&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
  SenderView& operator=(SenderView&& other) noexcept {
    if (this != &other) { handle_ = other.handle_; other.handle_ = nullptr; }
    return *this;
  }

  airgap_status_t init(
      const airgap_sender_config_t &cfg,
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

  [[nodiscard]] airgap_status_t render_frame(uint32_t seq, const airgap_target_t &target) noexcept {
    return airgap_sender_render_frame(handle_, seq, &target);
  }

  [[nodiscard]] airgap_status_t push_beacon(const airgap_image_t &view,
      airgap_sender_feedback_result_t *result = nullptr) noexcept {
    return airgap_sender_push_beacon(handle_, &view, result);
  }

  [[nodiscard]] airgap_sender_t *raw() noexcept { return handle_; }
  [[nodiscard]] const airgap_sender_t *raw() const noexcept { return handle_; }

private:
  airgap_sender_t *handle_ = nullptr;
};

class ReceiverView {
public:
  ReceiverView() noexcept = default;
  ReceiverView(const ReceiverView&) = delete;
  ReceiverView& operator=(const ReceiverView&) = delete;
  ReceiverView(ReceiverView&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
  ReceiverView& operator=(ReceiverView&& other) noexcept {
    if (this != &other) { handle_ = other.handle_; other.handle_ = nullptr; }
    return *this;
  }

  airgap_status_t init(
      const airgap_receiver_config_t &cfg,
      std::span<uint8_t> workspace64) noexcept {
    handle_ = nullptr;
    return airgap_receiver_init(
        &cfg, workspace64.data(), workspace64.size(), &handle_);
  }

  airgap_status_t reset() noexcept {
    return airgap_receiver_reset(handle_);
  }

  [[nodiscard]] airgap_status_t push_frame(const airgap_image_t &view,
      airgap_frame_stats_t *stats = nullptr, const airgap_frame_meta_t *meta = nullptr) noexcept {
    return airgap_receiver_push_frame(handle_, &view, meta, stats);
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
