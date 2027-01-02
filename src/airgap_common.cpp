/*
 * purrfec-airgap (AIRGAP_1.0) — Internal SHA-256, Dual-Bullseye SipHash-2-4 Return Beacon & Core API
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_internal.hpp"
#include <algorithm>

namespace airgap::internal {
namespace {

static constexpr uint32_t kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcU, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffaU, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static inline uint32_t rotr32(uint32_t x, unsigned n) noexcept {
  return (x >> n) | (x << (32u - n));
}

static void sha256_transform(uint32_t state[8], const uint8_t block[64]) noexcept {
  uint32_t w[64];
  for (uint32_t i = 0u; i < 16u; ++i) {
    w[i] = (static_cast<uint32_t>(block[i * 4u + 0u]) << 24u) |
           (static_cast<uint32_t>(block[i * 4u + 1u]) << 16u) |
           (static_cast<uint32_t>(block[i * 4u + 2u]) << 8u) |
           static_cast<uint32_t>(block[i * 4u + 3u]);
  }
  for (uint32_t i = 16u; i < 64u; ++i) {
    const uint32_t s0 = rotr32(w[i - 15u], 7u) ^ rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
    const uint32_t s1 = rotr32(w[i - 2u], 17u) ^ rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
    w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
  }

  uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
  uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
  for (uint32_t i = 0u; i < 64u; ++i) {
    const uint32_t S1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
    const uint32_t ch = (e & f) ^ ((~e) & g);
    const uint32_t temp1 = h + S1 + ch + kSha256K[i] + w[i];
    const uint32_t S0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
    const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    const uint32_t temp2 = S0 + maj;
    h = g; g = f; f = e; e = d + temp1;
    d = c; c = b; b = a; a = temp1 + temp2;
  }
  state[0] += a; state[1] += b; state[2] += c; state[3] += d;
  state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

// "AG1BCNRETURNMAC!"
inline constexpr uint8_t kBeaconSipKey[16] = {
    0x41, 0x47, 0x31, 0x42, 0x43, 0x4e, 0x52, 0x45,
    0x54, 0x55, 0x52, 0x4e, 0x4d, 0x41, 0x43, 0x21
};

static inline uint32_t compute_beacon_mac32(uint32_t w32) noexcept {
  uint8_t msg[4];
  write_le32(msg, w32);
  return static_cast<uint32_t>(airgap::inner::siphash24(kBeaconSipKey, msg, 4u) & 0xFFFFFFFFULL);
}

static inline uint64_t pack_beacon_word64(
    bool rx_locked, bool ack_done, uint32_t display_profile, uint32_t sha256_tag16_val) noexcept {
  const uint32_t w32 =
      0x1u |
      ((rx_locked ? 1u : 0u) << 4u) |
      ((ack_done ? 1u : 0u) << 5u) |
      (((display_profile != 0u) ? 1u : 0u) << 6u) |
      (0xA5u << 8u) |
      ((sha256_tag16_val & 0xFFFFu) << 16u);
  const uint32_t mac32 = compute_beacon_mac32(w32);
  return (static_cast<uint64_t>(mac32) << 32u) | static_cast<uint64_t>(w32);
}

static inline bool verify_beacon_word64(
    uint64_t word64, bool &out_locked, bool &out_done,
    uint32_t &out_display_profile, uint32_t &out_tag16) noexcept {
  const uint32_t w32 = static_cast<uint32_t>(word64 & 0xFFFFFFFFULL);
  if ((w32 & 0xFu) != 0x1u) return false;
  if (((w32 >> 8u) & 0xFFu) != 0xA5u) return false;
  if (((w32 >> 6u) & 0x3u) > 1u) return false;
  const uint32_t mac32 = static_cast<uint32_t>(word64 >> 32u);
  if (mac32 != compute_beacon_mac32(w32)) return false;
  out_locked = ((w32 >> 4u) & 1u) != 0u;
  out_done = ((w32 >> 5u) & 1u) != 0u;
  out_display_profile = (w32 >> 6u) & 1u;
  out_tag16 = (w32 >> 16u) & 0xFFFFu;
  return true;
}

static inline bool check_ratio_11311(const uint32_t r[5], float &out_span) noexcept {
  const uint32_t total = r[0] + r[1] + r[2] + r[3] + r[4];
  if (total < 10u) return false;
  const float u = static_cast<float>(total) * (1.0f / 7.0f);
  if (u < 1.1f) return false;
  const float tol = 0.62f * u;
  const float tol_c = 1.35f * u;
  if (std::fabs(static_cast<float>(r[0]) - u) > tol) return false;
  if (std::fabs(static_cast<float>(r[1]) - u) > tol) return false;
  if (std::fabs(static_cast<float>(r[2]) - 3.0f * u) > tol_c) return false;
  if (std::fabs(static_cast<float>(r[3]) - u) > tol) return false;
  if (std::fabs(static_cast<float>(r[4]) - u) > tol) return false;
  out_span = static_cast<float>(total);
  return true;
}

static inline float sample_luma_bilerp(
    const uint8_t *luma, uint32_t w, uint32_t h, float u, float v) noexcept {
  const float max_u = static_cast<float>(w - 1u) - 1e-4f;
  const float max_v = static_cast<float>(h - 1u) - 1e-4f;
  u = (u >= 0.0f) ? ((u <= max_u) ? u : max_u) : 0.0f;
  v = (v >= 0.0f) ? ((v <= max_v) ? v : max_v) : 0.0f;
  const uint32_t x0 = std::min<uint32_t>(static_cast<uint32_t>(u), w - 2u);
  const uint32_t y0 = std::min<uint32_t>(static_cast<uint32_t>(v), h - 2u);
  const float fx = u - static_cast<float>(x0);
  const float fy = v - static_cast<float>(y0);
  const uint8_t *r0 = luma + static_cast<size_t>(y0) * w + x0;
  const uint8_t *r1 = r0 + w;
  const float row0 = (1.0f - fx) * static_cast<float>(r0[0]) + fx * static_cast<float>(r0[1]);
  const float row1 = (1.0f - fx) * static_cast<float>(r1[0]) + fx * static_cast<float>(r1[1]);
  return (1.0f - fy) * row0 + fy * row1;
}

} // namespace

void sha256_compute(const void *data, size_t bytes, uint8_t out_digest[32]) noexcept {
  uint32_t state[8] = {
      0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
      0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
  };
  const auto *ptr = static_cast<const uint8_t *>(data);
  size_t off = 0u;
  while (off + 64u <= bytes) {
    sha256_transform(state, ptr + off);
    off += 64u;
  }
  uint8_t tail[128] = {};
  const size_t rem = bytes - off;
  if (rem > 0u && ptr != nullptr) {
    std::memcpy(tail, ptr + off, rem);
  }
  tail[rem] = 0x80u;
  const size_t pad_blocks = (rem < 56u) ? 1u : 2u;
  const uint64_t bit_len = static_cast<uint64_t>(bytes) * 8ULL;
  uint8_t *len_dst = tail + pad_blocks * 64u - 8u;
  for (int i = 0; i < 8; ++i) {
    len_dst[i] = static_cast<uint8_t>((bit_len >> ((7 - i) * 8)) & 0xFFu);
  }
  sha256_transform(state, tail);
  if (pad_blocks == 2u) {
    sha256_transform(state, tail + 64u);
  }
  for (uint32_t i = 0u; i < 8u; ++i) {
    out_digest[i * 4u + 0u] = static_cast<uint8_t>((state[i] >> 24u) & 0xFFu);
    out_digest[i * 4u + 1u] = static_cast<uint8_t>((state[i] >> 16u) & 0xFFu);
    out_digest[i * 4u + 2u] = static_cast<uint8_t>((state[i] >> 8u) & 0xFFu);
    out_digest[i * 4u + 3u] = static_cast<uint8_t>(state[i] & 0xFFu);
  }
}

bool validate_config(const airgap_receiver_config_t *cfg) noexcept {
  return cfg && cfg->abi_version == AIRGAP_ABI_VERSION && cfg->struct_size == sizeof(*cfg) &&
      cfg->backend <= AIRGAP_BACKEND_WASM_SIMD128 && !cfg->reserved0 && cfg->session_epoch <= 255u &&
      cfg->max_camera_width >= 160 && cfg->max_camera_width <= 8192 &&
      cfg->max_camera_height >= 120 && cfg->max_camera_height <= 8192 &&
      cfg->max_transfer_bytes && cfg->max_transfer_bytes <= AIRGAP_MAX_TRANSFER_BYTES;
}

bool validate_config(const airgap_sender_config_t *cfg) noexcept {
  if (cfg == nullptr) return false;
  if (cfg->abi_version != AIRGAP_ABI_VERSION || cfg->struct_size != sizeof(airgap_sender_config_t)) {
    return false;
  }
  if (cfg->display_profile > AIRGAP_DISPLAY_FAST_IPS_OLED) return false;
  if (cfg->backend > AIRGAP_BACKEND_WASM_SIMD128) return false;
  if (cfg->max_camera_width < 160u || cfg->max_camera_width > 8192u ||
      cfg->max_camera_height < 120u || cfg->max_camera_height > 8192u) {
    return false;
  }
  if (cfg->max_transfer_bytes == 0u || cfg->max_transfer_bytes > AIRGAP_MAX_TRANSFER_BYTES) {
    return false;
  }
  if (cfg->session_epoch > 255u) return false;
  if ((cfg->flags & ~static_cast<uint32_t>(AIRGAP_FLAG_ENABLE_BEACON_RX)) != 0u) return false;
  if (cfg->reserved0 != 0u) return false;
  if (!std::isfinite(cfg->modulation_depth) ||
      !(cfg->modulation_depth >= 0.10 && cfg->modulation_depth <= 0.46)) {
    return false;
  }
  return true;
}

bool decode_return_beacon_luma(
    const uint8_t *luma,
    uint32_t width,
    uint32_t height,
    BeaconBullseyeCand *cand_scratch,
    uint32_t max_cands,
    bool &out_locked,
    bool &out_done,
    uint32_t &out_display_profile,
    uint32_t &out_tag16) noexcept {
  if (luma == nullptr || cand_scratch == nullptr || max_cands < 4u ||
      width < 160u || height < 96u) {
    return false;
  }

  // Compute global frame dynamic range to pick local midpoint thresholds robustly
  uint64_t sum_all = 0ULL;
  uint8_t min_all = 255u, max_all = 0u;
  const uint32_t step_y = (height >= 480u) ? 2u : 1u;
  uint32_t samp_n = 0u;
  for (uint32_t y = 0u; y < height; y += step_y) {
    const uint8_t *row = luma + static_cast<size_t>(y) * width;
    for (uint32_t x = 0u; x < width; x += 2u) {
      const uint8_t v = row[x];
      sum_all += v;
      if (v < min_all) min_all = v;
      if (v > max_all) max_all = v;
      ++samp_n;
    }
  }
  if (samp_n == 0u || static_cast<int>(max_all) - static_cast<int>(min_all) < 32) {
    return false;
  }
  const uint8_t global_thr = static_cast<uint8_t>(
      (static_cast<uint32_t>(min_all) + static_cast<uint32_t>(max_all) +
       static_cast<uint32_t>(sum_all / samp_n)) / 3u);

  uint32_t num_cands = 0u;
  auto verify_vertical_and_add = [&](float cx_est, uint32_t y_row, float span_x, uint8_t thr) noexcept {
    const int xi = std::clamp(static_cast<int>(cx_est + 0.5f), 0, static_cast<int>(width) - 1);
    const int yi = static_cast<int>(y_row);
    if (luma[static_cast<size_t>(yi) * width + static_cast<size_t>(xi)] >= thr) return;

    const int max_r = std::min(static_cast<int>(height), static_cast<int>(span_x * 1.6f) + 6);
    int y0 = yi, y1 = yi;
    while (y0 > 0 && (yi - y0) < max_r &&
           luma[static_cast<size_t>(y0 - 1) * width + static_cast<size_t>(xi)] < thr) --y0;
    while (y1 + 1 < static_cast<int>(height) && (y1 - yi) < max_r &&
           luma[static_cast<size_t>(y1 + 1) * width + static_cast<size_t>(xi)] < thr) ++y1;

    int wy0 = y0;
    while (wy0 > 0 && (y0 - wy0) < max_r &&
           luma[static_cast<size_t>(wy0 - 1) * width + static_cast<size_t>(xi)] >= thr) --wy0;
    int dy0 = wy0;
    while (dy0 > 0 && (wy0 - dy0) < max_r &&
           luma[static_cast<size_t>(dy0 - 1) * width + static_cast<size_t>(xi)] < thr) --dy0;

    int wy1 = y1;
    while (wy1 + 1 < static_cast<int>(height) && (wy1 - y1) < max_r &&
           luma[static_cast<size_t>(wy1 + 1) * width + static_cast<size_t>(xi)] >= thr) ++wy1;
    int dy1 = wy1;
    while (dy1 + 1 < static_cast<int>(height) && (dy1 - wy1) < max_r &&
           luma[static_cast<size_t>(dy1 + 1) * width + static_cast<size_t>(xi)] < thr) ++dy1;

    const uint32_t vr[5] = {
        static_cast<uint32_t>(wy0 - dy0),
        static_cast<uint32_t>(y0 - wy0),
        static_cast<uint32_t>(y1 - y0 + 1),
        static_cast<uint32_t>(wy1 - y1),
        static_cast<uint32_t>(dy1 - wy1),
    };
    float span_y = 0.0f;
    if (!check_ratio_11311(vr, span_y)) return;
    if (!(span_y >= 0.50f * span_x && span_y <= 2.00f * span_x)) return;

    const float cy_est = 0.5f * static_cast<float>(dy0 + dy1);
    const float rad_est = 0.25f * (span_x + span_y);

    // Subpixel 2D centroid refinement of the center dark disk
    const int cr = std::max(2, static_cast<int>(rad_est * 0.45f));
    const int rx0 = std::max(0, static_cast<int>(cx_est) - cr);
    const int rx1 = std::min(static_cast<int>(width) - 1, static_cast<int>(cx_est) + cr);
    const int ry0 = std::max(0, static_cast<int>(cy_est) - cr);
    const int ry1 = std::min(static_cast<int>(height) - 1, static_cast<int>(cy_est) + cr);
    float wsum = 0.0f, wx = 0.0f, wy = 0.0f;
    uint8_t loc_min = 255u, loc_max = 0u;
    for (int py = ry0; py <= ry1; ++py) {
      const uint8_t *prow = luma + static_cast<size_t>(py) * width;
      for (int px = rx0; px <= rx1; ++px) {
        const uint8_t pv = prow[px];
        if (pv < loc_min) loc_min = pv;
        if (pv > loc_max) loc_max = pv;
        if (pv < thr) {
          const float wt = static_cast<float>(thr - pv);
          wsum += wt;
          wx += wt * static_cast<float>(px);
          wy += wt * static_cast<float>(py);
        }
      }
    }
    const float cx_ref = (wsum > 1.0f) ? (wx / wsum) : cx_est;
    const float cy_ref = (wsum > 1.0f) ? (wy / wsum) : cy_est;
    const float ctr = static_cast<float>(static_cast<int>(loc_max) - static_cast<int>(loc_min));
    if (ctr < 28.0f) return;

    for (uint32_t k = 0u; k < num_cands; ++k) {
      const float dx = cand_scratch[k].cx - cx_ref;
      const float dy = cand_scratch[k].cy - cy_ref;
      const float mr = 0.5f * (cand_scratch[k].rad + rad_est);
      if (dx * dx + dy * dy <= (0.45f * mr) * (0.45f * mr)) {
        if (ctr > cand_scratch[k].contrast) {
          cand_scratch[k] = {cx_ref, cy_ref, rad_est, ctr};
        }
        return;
      }
    }
    if (num_cands < max_cands) {
      cand_scratch[num_cands++] = {cx_ref, cy_ref, rad_est, ctr};
    }
  };

  // Scan horizontal lines with both global threshold and local 128-px sliding average threshold
  for (int pass = 0; pass < 2; ++pass) {
    for (uint32_t y = 2u; y + 2u < height; y += 2u) {
      const uint8_t *row = luma + static_cast<size_t>(y) * width;
      uint32_t runs[5] = {0u, 0u, 0u, 0u, 0u};
      uint32_t state = 0u; // even states (0,2,4) = dark, odd states (1,3) = white
      uint32_t win_sum = 0u;
      const uint32_t win_w = std::min<uint32_t>(width, 96u);
      for (uint32_t k = 0u; k < win_w; ++k) win_sum += row[k];

      for (uint32_t x = 0u; x < width; ++x) {
        uint8_t thr = global_thr;
        if (pass == 1) {
          if (x >= 48u && x + 48u < width) {
            win_sum += row[x + 48u];
            win_sum -= row[x - 48u];
          }
          thr = static_cast<uint8_t>(win_sum / win_w);
        }
        const bool is_dark = (row[x] < thr);
        const bool state_dark = ((state & 1u) == 0u);
        if (is_dark == state_dark) {
          runs[state]++;
        } else {
          if (state == 4u) {
            float span_x = 0.0f;
            if (check_ratio_11311(runs, span_x)) {
              const float cx_est = static_cast<float>(x) - 0.5f * span_x;
              verify_vertical_and_add(cx_est, y, span_x, thr);
            }
            runs[0] = runs[2];
            runs[1] = runs[3];
            runs[2] = runs[4];
            runs[3] = 1u;
            runs[4] = 0u;
            state = 3u;
          } else {
            ++state;
            runs[state] = 1u;
          }
        }
      }
      if (state == 4u) {
        float span_x = 0.0f;
        if (check_ratio_11311(runs, span_x)) {
          const float cx_est = static_cast<float>(width) - 0.5f * span_x;
          verify_vertical_and_add(cx_est, y, span_x, global_thr);
        }
      }
    }
    if (num_cands >= 2u) {
      // Check candidate pairs before running pass 1 if pass 0 already found the beacon
      for (uint32_t i = 0u; i < num_cands; ++i) {
        for (uint32_t j = 0u; j < num_cands; ++j) {
          if (i == j) continue;
          const float r_ratio = cand_scratch[j].rad / std::max(1.0f, cand_scratch[i].rad);
          if (!(r_ratio >= 0.50f && r_ratio <= 2.00f)) continue;
          const float avg_rad = 0.5f * (cand_scratch[i].rad + cand_scratch[j].rad);
          const float vx = cand_scratch[j].cx - cand_scratch[i].cx;
          const float vy = cand_scratch[j].cy - cand_scratch[i].cy;
          const float dist = std::hypot(vx, vy);
          if (!(dist >= 3.8f * avg_rad && dist <= 11.2f * avg_rad)) continue;

          const float ex = vx * (1.0f / 168.0f);
          const float ey = vy * (1.0f / 168.0f);
          const float nx = -ey;
          const float ny = ex;

          uint64_t hard_w64 = 0ULL;
          uint8_t lrb[4] = {0u, 1u, 2u, 3u};
          float lrv[4] = {1e9f, 1e9f, 1e9f, 1e9f};
          bool oob = false;

          for (uint32_t b = 0u; b < 64u; ++b) {
            const uint32_t r = b >> 3u;
            const uint32_t c = b & 7u;
            const float X0 = 68.0f + 13.0f * static_cast<float>(c) + 3.0f - 36.0f;
            const float X1 = 68.0f + 13.0f * static_cast<float>(c) + 10.0f - 36.0f;
            const float Yc = 12.0f + 12.0f * static_cast<float>(r) + 6.0f - 60.0f;

            float s0 = 0.0f, s1 = 0.0f;
            for (int sy = -1; sy <= 1; ++sy) {
              const float Ys = Yc + 2.0f * static_cast<float>(sy);
              const float u0 = cand_scratch[i].cx + X0 * ex + Ys * nx;
              const float row0 = cand_scratch[i].cy + X0 * ey + Ys * ny;
              const float u1 = cand_scratch[i].cx + X1 * ex + Ys * nx;
              const float row1 = cand_scratch[i].cy + X1 * ey + Ys * ny;
              if (u0 < 0.5f || row0 < 0.5f || u0 >= static_cast<float>(width) - 1.5f ||
                  row0 >= static_cast<float>(height) - 1.5f ||
                  u1 < 0.5f || row1 < 0.5f || u1 >= static_cast<float>(width) - 1.5f ||
                  row1 >= static_cast<float>(height) - 1.5f) {
                oob = true;
                break;
              }
              s0 += sample_luma_bilerp(luma, width, height, u0, row0);
              s1 += sample_luma_bilerp(luma, width, height, u1, row1);
            }
            if (oob) break;
            const float d = s0 - s1;
            if (d > 0.0f) hard_w64 |= (uint64_t{1} << b);
            const float ad = std::fabs(d);
            if (ad < lrv[0]) {
              lrv[3] = lrv[2]; lrb[3] = lrb[2];
              lrv[2] = lrv[1]; lrb[2] = lrb[1];
              lrv[1] = lrv[0]; lrb[1] = lrb[0];
              lrv[0] = ad;     lrb[0] = static_cast<uint8_t>(b);
            } else if (ad < lrv[1]) {
              lrv[3] = lrv[2]; lrb[3] = lrb[2];
              lrv[2] = lrv[1]; lrb[2] = lrb[1];
              lrv[1] = ad;     lrb[1] = static_cast<uint8_t>(b);
            } else if (ad < lrv[2]) {
              lrv[3] = lrv[2]; lrb[3] = lrb[2];
              lrv[2] = ad;     lrb[2] = static_cast<uint8_t>(b);
            } else if (ad < lrv[3]) {
              lrv[3] = ad;     lrb[3] = static_cast<uint8_t>(b);
            }
          }
          if (oob) continue;

          for (uint32_t mask = 0u; mask < 16u; ++mask) {
            uint64_t cand_w64 = hard_w64;
            if (mask & 1u) cand_w64 ^= (uint64_t{1} << lrb[0]);
            if (mask & 2u) cand_w64 ^= (uint64_t{1} << lrb[1]);
            if (mask & 4u) cand_w64 ^= (uint64_t{1} << lrb[2]);
            if (mask & 8u) cand_w64 ^= (uint64_t{1} << lrb[3]);
            if (verify_beacon_word64(cand_w64, out_locked, out_done, out_display_profile, out_tag16)) {
              return true;
            }
          }
        }
      }
    }
  }
  return false;
}

} // namespace airgap::internal

extern "C" {

uint32_t airgap_abi_version(void) {
  return AIRGAP_ABI_VERSION;
}

const char *airgap_version_string(void) {
  return "1.1.0";
}

const char *airgap_status_string(int status) {
  switch (status) {
    case AIRGAP_OK:                      return "ok";
    case AIRGAP_NEED_MORE:               return "need more frames";
    case AIRGAP_COMPLETE:                return "transfer complete";
    case AIRGAP_ERR_INVALID_ARG:         return "invalid argument";
    case AIRGAP_ERR_ABI_MISMATCH:        return "ABI version or struct size mismatch";
    case AIRGAP_ERR_BUFFER_TOO_SMALL:    return "buffer or workspace too small";
    case AIRGAP_ERR_UNALIGNED_WORKSPACE: return "workspace must be 64-byte aligned";
    case AIRGAP_ERR_UNSUPPORTED_BACKEND: return "unsupported SIMD backend";
    case AIRGAP_ERR_CORRUPT_PAYLOAD:     return "corrupt payload or digest mismatch";
    case AIRGAP_ERR_INTERNAL:            return "internal codec failure";
    default:                             return "unknown airgap status";
  }
}

uint32_t airgap_available_backends(void) {
  return airgap::kernels::detect_available_backends();
}

airgap_backend_t airgap_active_backend(int requested) {
  return airgap::kernels::resolve_backend(requested);
}

const char *airgap_backend_name(int backend) {
  switch (backend) {
    case AIRGAP_BACKEND_AUTO:         return "auto";
    case AIRGAP_BACKEND_SCALAR:       return "scalar";
    case AIRGAP_BACKEND_AVX2:         return "avx2";
    case AIRGAP_BACKEND_AVX512BW:     return "avx512bw";
    case AIRGAP_BACKEND_NEON:         return "neon";
    case AIRGAP_BACKEND_WASM_SIMD128: return "wasm_simd128";
    default:                          return "unknown";
  }
}

int airgap_backend_available(int backend) {
  if (backend == static_cast<int>(AIRGAP_BACKEND_AUTO)) return 1;
  if (backend < static_cast<int>(AIRGAP_BACKEND_SCALAR) ||
      backend > static_cast<int>(AIRGAP_BACKEND_WASM_SIMD128)) {
    return 0;
  }
  const uint32_t mask = airgap::kernels::detect_available_backends();
  return ((mask >> static_cast<uint32_t>(backend)) & 1u) != 0u ? 1 : 0;
}

void airgap_receiver_config_init(airgap_receiver_config_t *cfg) {
  if (!cfg) return;
  *cfg = {};
  cfg->abi_version = AIRGAP_ABI_VERSION;
  cfg->struct_size = sizeof(*cfg);
  cfg->max_camera_width = 1920;
  cfg->max_camera_height = 1080;
  cfg->max_transfer_bytes = 1048576;
}

void airgap_sender_config_init(airgap_sender_config_t *cfg) {
  if (cfg == nullptr) return;
  std::memset(cfg, 0, sizeof(*cfg));
  cfg->abi_version = AIRGAP_ABI_VERSION;
  cfg->struct_size = sizeof(airgap_sender_config_t);
  cfg->display_profile = AIRGAP_DISPLAY_UNIVERSAL;
  cfg->backend = AIRGAP_BACKEND_AUTO;
  cfg->max_camera_width = 1920u;
  cfg->max_camera_height = 1080u;
  cfg->max_transfer_bytes = 1048576u;
  cfg->session_seed = 0x50555252u;
  cfg->session_epoch = 0u;
  cfg->flags = AIRGAP_FLAG_NONE;
  cfg->reserved0 = 0u;
  cfg->modulation_depth = 0.40;
}

// Self-contained zero-allocation dual-bullseye + 64-bit SipHash-2-4 Manchester return beacon (< 256 B stack)
airgap_status_t airgap_beacon_render(
    const airgap_beacon_state_t *beacon,
    const airgap_target_t *v) {
  if (!beacon) return AIRGAP_ERR_INVALID_ARG;
  const auto status = airgap::internal::validate_view(v, {beacon,sizeof(*beacon)});
  if (status != AIRGAP_OK) return status;
  const uint32_t width=v->width, height=v->height, pixfmt=v->format;
  auto *pixels_out=v->data;
  const auto stride_bytes=v->stride_bytes;
  if (beacon->detected_display_profile > AIRGAP_DISPLAY_FAST_IPS_OLED ||
      beacon->sha256_tag > 0xFFFFu) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (width < 180u || height < 96u) return AIRGAP_ERR_INVALID_ARG;
  airgap::internal::neutral_chroma(*v);
  const uint64_t word64 = airgap::internal::pack_beacon_word64(
      beacon->rx_locked != 0u,
      beacon->ack_done != 0u,
      beacon->detected_display_profile,
      beacon->sha256_tag);

  const uint32_t card_w = std::min<uint32_t>(width, height * 2u);
  const uint32_t card_h = card_w / 2u;
  const uint32_t ox = (width - card_w) / 2u;
  const uint32_t oy = (height - card_h) / 2u;
  const float inv_cw = 240.0f / static_cast<float>(card_w);
  const float inv_ch = 120.0f / static_cast<float>(card_h);

  const uint8_t bg_r = (beacon->ack_done != 0u) ? 226u : 240u;
  const uint8_t bg_g = 240u;
  const uint8_t bg_b = (beacon->ack_done != 0u) ? 232u : 240u;

  auto *fb = static_cast<uint8_t *>(pixels_out);
  const ptrdiff_t st = static_cast<ptrdiff_t>(stride_bytes);

  for (uint32_t y = 0u; y < height; ++y) {
    uint8_t *row = fb + static_cast<ptrdiff_t>(y) * st;
    if (y < oy || y >= oy + card_h) {
      for (uint32_t x = 0u; x < width; ++x) {
        airgap::internal::write_pixel_any(row, x, pixfmt, bg_r, bg_g, bg_b);
      }
      continue;
    }
    const float Y = (static_cast<float>(y - oy) + 0.5f) * inv_ch;
    for (uint32_t x = 0u; x < width; ++x) {
      if (x < ox || x >= ox + card_w) {
        airgap::internal::write_pixel_any(row, x, pixfmt, bg_r, bg_g, bg_b);
        continue;
      }
      const float X = (static_cast<float>(x - ox) + 0.5f) * inv_cw;
      uint8_t pr = bg_r, pg = bg_g, pb = bg_b;

      // Left (36, 60) and Right (204, 60) 1:1:3:1:1 circular bullseyes (R = 24)
      const float dxL = X - 36.0f, dyL = Y - 60.0f;
      const float dxR = X - 204.0f, dyR = Y - 60.0f;
      const float d2 = std::min(dxL * dxL + dyL * dyL, dxR * dxR + dyR * dyR);
      if (d2 <= 24.0f * 24.0f) {
        const float r = std::sqrt(d2);
        const bool dark = (r < (24.0f * 3.0f / 7.0f)) || (r >= (24.0f * 5.0f / 7.0f));
        const uint8_t v = dark ? 14u : 240u;
        pr = v; pg = v; pb = v;
      } else if (X >= 68.0f && X < 172.0f && Y >= 12.0f && Y < 108.0f) {
        const uint32_t c = std::min<uint32_t>(7u, static_cast<uint32_t>((X - 68.0f) / 13.0f));
        const uint32_t r = std::min<uint32_t>(7u, static_cast<uint32_t>((Y - 12.0f) / 12.0f));
        const float lx = (X - 68.0f) - 13.0f * static_cast<float>(c);
        const float ly = (Y - 12.0f) - 12.0f * static_cast<float>(r);
        if (ly >= 1.0f && ly < 11.0f && (lx < 6.0f || lx >= 7.0f)) {
          const uint32_t bit = static_cast<uint32_t>((word64 >> (r * 8u + c)) & 1ULL);
          const bool right_half = (lx >= 7.0f);
          const bool lobe_white = (bit != 0u) ? (!right_half) : right_half;
          const uint8_t v = lobe_white ? 240u : 14u;
          pr = v; pg = v; pb = v;
        }
      }
      airgap::internal::write_pixel_any(row, x, pixfmt, pr, pg, pb);
    }
  }
  return AIRGAP_OK;
}

} // extern "C"
