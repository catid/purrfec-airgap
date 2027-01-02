/*
 * purrfec-airgap (AIRGAP_1.0) — Internal Shared Helpers, Filename Sanitizer & Arena Structures
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_INTERNAL_HPP
#define PURRFEC_AIRGAP_INTERNAL_HPP

#include "airgap/airgap.h"
#include "airgap_inner_fec.hpp"
#include "kernels/airgap_kernels.hpp"
#include "wirehair/wirehair_v3.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(_MSC_VER) && !defined(__clang__)
#  define AIRGAP_RESTRICT __restrict
#  ifndef AIRGAP_NOINLINE
#    define AIRGAP_NOINLINE __declspec(noinline)
#  endif
#  define AIRGAP_TRAP() __fastfail(7)
#else
#  define AIRGAP_RESTRICT __restrict__
#  ifndef AIRGAP_NOINLINE
#    define AIRGAP_NOINLINE __attribute__((noinline))
#  endif
#  define AIRGAP_TRAP() __builtin_trap()
#endif

namespace airgap::internal {

inline constexpr uint32_t kDefaultSessionSeed = 0x50555252u;
inline constexpr uint32_t kBeaconMaxCands     = 48u;

[[maybe_unused]] static inline size_t align_up_64(size_t n) noexcept {
  return (n + 63u) & ~size_t{63u};
}

[[maybe_unused]] static inline bool add_size_checked(size_t a, size_t b, size_t &out) noexcept {
  if (b > SIZE_MAX - a) return false;
  out = a + b;
  return true;
}

[[maybe_unused]] static inline bool is_aligned_64(const void *p) noexcept {
  return (reinterpret_cast<uintptr_t>(p) & 63u) == 0u;
}

[[maybe_unused]] static inline uint32_t continuous_fountain_block_bytes(uint64_t raw_fbytes) noexcept {
  uint32_t bsz = 8u;
  while (bsz < 1024u &&
         ((raw_fbytes + static_cast<uint64_t>(bsz) - 1ULL) / static_cast<uint64_t>(bsz)) > 32776ULL) {
    bsz <<= 1u;
  }
  return bsz;
}

[[maybe_unused]] static inline uint32_t sha256_tag16(const uint8_t sha256[32]) noexcept {
  return (static_cast<uint32_t>(sha256[0]) << 8u) | static_cast<uint32_t>(sha256[1]);
}

[[maybe_unused]] static inline bool spans_overlap(
    const void *a, size_t a_bytes, const void *b, size_t b_bytes) noexcept {
  if (a == nullptr || b == nullptr || a_bytes == 0u || b_bytes == 0u) return false;
  const uintptr_t a0 = reinterpret_cast<uintptr_t>(a);
  const uintptr_t b0 = reinterpret_cast<uintptr_t>(b);
  if (a0 <= b0) return (b0 - a0) < a_bytes;
  return (a0 - b0) < b_bytes;
}

// Sanitize caller or untrusted on-wire manifest filename into <= 15 safe ASCII basename bytes + NUL.
// Strips directory prefixes (/ and \), Windows drive prefixes, ANSI CSI/OSC escapes, C0/DEL/non-ASCII
// bytes, shell/filesystem metacharacters, and dot-only traversal tokens ("." / "..").
[[maybe_unused]] static inline void sanitize_manifest_filename(
    const char *src,
    size_t max_scan_bytes,
    char out_fn[AIRGAP_MAX_FILENAME_BYTES]) noexcept {
  std::memset(out_fn, 0, AIRGAP_MAX_FILENAME_BYTES);
  if (src == nullptr || max_scan_bytes == 0u) return;

  size_t raw_len = 0u;
  while (raw_len < max_scan_bytes && src[raw_len] != '\0') {
    ++raw_len;
  }

  size_t base_start = 0u;
  for (size_t i = 0u; i < raw_len; ++i) {
    if (src[i] == '/' || src[i] == '\\') {
      base_start = i + 1u;
    }
  }
  if (raw_len - base_start >= 2u) {
    const char c0 = src[base_start];
    const bool is_alpha = (c0 >= 'A' && c0 <= 'Z') || (c0 >= 'a' && c0 <= 'z');
    if (is_alpha && src[base_start + 1u] == ':') {
      base_start += 2u;
    }
  }

  size_t out_len = 0u;
  for (size_t i = base_start; i < raw_len && out_len + 1u < AIRGAP_MAX_FILENAME_BYTES;) {
    const uint8_t ch = static_cast<uint8_t>(src[i]);
    if (ch == 0x1Bu) {
      ++i;
      if (i < raw_len && src[i] == '[') {
        ++i;
        while (i < raw_len) {
          const uint8_t cb = static_cast<uint8_t>(src[i]);
          if (cb >= 0x20u && cb <= 0x3Fu) {
            ++i;
          } else {
            if (cb >= 0x40u && cb <= 0x7Eu) ++i;
            break;
          }
        }
      } else if (i < raw_len && src[i] == ']') {
        ++i;
        while (i < raw_len) {
          const uint8_t cb = static_cast<uint8_t>(src[i]);
          if (cb == 0x07u) { ++i; break; }
          if (cb == 0x1Bu && i + 1u < raw_len && src[i + 1u] == '\\') { i += 2u; break; }
          ++i;
        }
      } else if (i < raw_len) {
        const uint8_t cb = static_cast<uint8_t>(src[i]);
        if (cb >= 0x40u && cb <= 0x5Fu) ++i;
      }
      continue;
    }
    ++i;
    if (ch < 0x20u || ch >= 0x7Fu) continue;
    if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' ||
        ch == '"' || ch == '<' || ch == '>' || ch == '|' || ch == '`' ||
        ch == '$' || ch == ';' || ch == '&') {
      continue;
    }
    if (ch == ' ' && out_len == 0u) continue;
    out_fn[out_len++] = static_cast<char>(ch);
  }

  while (out_len > 0u && out_fn[out_len - 1u] == ' ') {
    out_fn[--out_len] = '\0';
  }

  bool all_dots = (out_len > 0u);
  for (size_t i = 0u; i < out_len; ++i) {
    if (out_fn[i] != '.') {
      all_dots = false;
      break;
    }
  }
  if (all_dots) {
    std::memset(out_fn, 0, AIRGAP_MAX_FILENAME_BYTES);
  }
}

[[maybe_unused]] static inline uint32_t bytes_per_pixel(uint32_t pixfmt) noexcept {
  switch (pixfmt) {
    case AIRGAP_PIXFMT_RGBA32:
    case AIRGAP_PIXFMT_BGRA32:
      return 4u;
    case AIRGAP_PIXFMT_BGR24:
    case AIRGAP_PIXFMT_RGB24:
      return 3u;
    case AIRGAP_PIXFMT_I420: case AIRGAP_PIXFMT_NV21: case AIRGAP_PIXFMT_NV12:
    case AIRGAP_PIXFMT_GRAY8:
      return 1u;
    default:
      return 0u;
  }
}

[[maybe_unused]] static inline bool validate_image_extent(
    uint32_t pixfmt,
    uint32_t width,
    uint32_t height,
    size_t stride_bytes,
    size_t *out_req_bytes = nullptr) noexcept {
  if (width == 0u || height == 0u) return false;
  const size_t bpp = bytes_per_pixel(pixfmt);
  if (bpp == 0u) return false;
  if (static_cast<size_t>(width) > SIZE_MAX / bpp) return false;
  const size_t min_row = static_cast<size_t>(width) * bpp;
  if (stride_bytes < min_row) return false;
  const size_t max_off = static_cast<size_t>(PTRDIFF_MAX);
  if (stride_bytes > max_off || min_row > max_off) return false;
  const size_t hm1 = static_cast<size_t>(height - 1u);
  if (hm1 > 0u && stride_bytes > (max_off - min_row) / hm1) return false;
  if (out_req_bytes != nullptr) {
    *out_req_bytes = hm1 * stride_bytes + min_row;
  }
  return true;
}

struct Span { const void *ptr; size_t bytes; };

template<class View>
static inline airgap_status_t validate_view(const View *v, Span arena, Span out = {},
                                            const airgap_frame_meta_t *meta = nullptr) noexcept {
  if (!v || v->reserved || !v->data || v->width <= 0 || v->height <= 0 ||
      v->width > 8192 || v->height > 8192 ||
      (meta && (meta->reserved || (meta->flags & ~uint32_t(AIRGAP_FRAME_DISCONTINUITY)))))
    return AIRGAP_ERR_INVALID_ARG;
  size_t y = 0, uv = 0;
  if (!validate_image_extent(v->format, v->width, v->height, v->stride_bytes, &y))
    return AIRGAP_ERR_INVALID_ARG;
  const bool planar = v->format == AIRGAP_PIXFMT_I420;
  size_t cr = 0;
  if (v->format >= AIRGAP_PIXFMT_NV12) {
    if (!v->uv_data || ((v->width | v->height) & 1) ||
        !validate_image_extent(AIRGAP_PIXFMT_GRAY8, planar ? v->width/2 : v->width,
                               v->height/2, v->uv_stride_bytes, &uv)) return AIRGAP_ERR_INVALID_ARG;
  } else if (v->uv_data || v->uv_stride_bytes) return AIRGAP_ERR_INVALID_ARG;
  if (planar) {
    if (!v->v_data || !validate_image_extent(AIRGAP_PIXFMT_GRAY8, v->width/2, v->height/2,
                                            v->v_stride_bytes, &cr)) return AIRGAP_ERR_INVALID_ARG;
  } else if (v->v_data || v->v_stride_bytes) return AIRGAP_ERR_INVALID_ARG;
  if constexpr (requires { v->data_bytes; }) {
    if (v->data_bytes < y || v->uv_bytes < uv || v->v_bytes < cr) return AIRGAP_ERR_BUFFER_TOO_SMALL;
    if ((!uv && v->uv_bytes) || (!cr && v->v_bytes)) return AIRGAP_ERR_INVALID_ARG;
  }
  const Span ranges[] = {{v,sizeof(*v)}, {v->data,y}, {v->uv_data,uv}, {v->v_data,cr},
                         arena, out, {meta,sizeof(*meta)}};
  for (unsigned i=0; i<7; ++i) {
    auto a = ranges[i];
    if (a.bytes > UINTPTR_MAX - uintptr_t(a.ptr)) return AIRGAP_ERR_INVALID_ARG;
    for (unsigned j=0; j<i; ++j)
      if (spans_overlap(a.ptr,a.bytes,ranges[j].ptr,ranges[j].bytes)) return AIRGAP_ERR_INVALID_ARG;
  }
  return AIRGAP_OK;
}

static inline void neutral_chroma(const airgap_target_t &v) noexcept {
  if (v.uv_data)
    for (int y=0; y<v.height/2; ++y) {
      std::memset(v.uv_data + y*v.uv_stride_bytes, 128, v.v_data ? v.width/2 : v.width);
      if (v.v_data) std::memset(v.v_data + y*v.v_stride_bytes, 128, v.width/2);
    }
}

[[maybe_unused]] static inline void write_pixel_any(
    uint8_t *row_ptr, uint32_t x, uint32_t pixfmt, uint8_t r, uint8_t g, uint8_t b) noexcept {
  switch (pixfmt) {
    case AIRGAP_PIXFMT_RGBA32: {
      uint8_t *p = row_ptr + static_cast<size_t>(x) * 4u;
      p[0] = r; p[1] = g; p[2] = b; p[3] = 255u;
      break;
    }
    case AIRGAP_PIXFMT_BGRA32: {
      uint8_t *p = row_ptr + static_cast<size_t>(x) * 4u;
      p[0] = b; p[1] = g; p[2] = r; p[3] = 255u;
      break;
    }
    case AIRGAP_PIXFMT_BGR24:
    case AIRGAP_PIXFMT_RGB24: {
      uint8_t *p = row_ptr + static_cast<size_t>(x) * 3u;
      p[0] = pixfmt == AIRGAP_PIXFMT_BGR24 ? b : r; p[1] = g;
      p[2] = pixfmt == AIRGAP_PIXFMT_BGR24 ? r : b;
      break;
    }
    case AIRGAP_PIXFMT_I420: case AIRGAP_PIXFMT_NV21: case AIRGAP_PIXFMT_NV12:
    case AIRGAP_PIXFMT_GRAY8: {
      row_ptr[x] = static_cast<uint8_t>((static_cast<uint32_t>(r) +
                                         static_cast<uint32_t>(g) * 2u +
                                         static_cast<uint32_t>(b) + 2u) >> 2u);
      break;
    }
    default:
      break;
  }
}

[[maybe_unused]] static inline void convert_pixels_to_luma_raw(
    const void *pixels, uint32_t pixfmt, uint32_t w, uint32_t h, size_t stride,
    uint8_t *out_luma) noexcept {
  const auto *base = static_cast<const uint8_t *>(pixels);
  const ptrdiff_t st = static_cast<ptrdiff_t>(stride);
  for (uint32_t y = 0u; y < h; ++y) {
    const uint8_t *row = base + static_cast<ptrdiff_t>(y) * st;
    uint8_t *dst = out_luma + static_cast<size_t>(y) * w;
    switch (pixfmt) {
      case AIRGAP_PIXFMT_RGBA32:
        for (uint32_t x = 0u; x < w; ++x) {
          const uint8_t *p = row + static_cast<size_t>(x) * 4u;
          dst[x] = static_cast<uint8_t>((static_cast<uint32_t>(p[0]) +
                                         static_cast<uint32_t>(p[1]) * 2u +
                                         static_cast<uint32_t>(p[2]) + 2u) >> 2u);
        }
        break;
      case AIRGAP_PIXFMT_BGRA32:
        for (uint32_t x = 0u; x < w; ++x) {
          const uint8_t *p = row + static_cast<size_t>(x) * 4u;
          dst[x] = static_cast<uint8_t>((static_cast<uint32_t>(p[2]) +
                                         static_cast<uint32_t>(p[1]) * 2u +
                                         static_cast<uint32_t>(p[0]) + 2u) >> 2u);
        }
        break;
      case AIRGAP_PIXFMT_BGR24:
      case AIRGAP_PIXFMT_RGB24:
        for (uint32_t x = 0u; x < w; ++x) {
          const uint8_t *p = row + static_cast<size_t>(x) * 3u;
          dst[x] = static_cast<uint8_t>((static_cast<uint32_t>(p[0]) +
                                         static_cast<uint32_t>(p[1]) * 2u +
                                         static_cast<uint32_t>(p[2]) + 2u) >> 2u);
        }
        break;
      case AIRGAP_PIXFMT_I420: case AIRGAP_PIXFMT_NV21: case AIRGAP_PIXFMT_NV12:
      case AIRGAP_PIXFMT_GRAY8:
        std::memcpy(dst, row, w);
        break;
      default:
        break;
    }
  }
}

[[maybe_unused]] static inline void write_le32(uint8_t *p, uint32_t v) noexcept {
  p[0] = static_cast<uint8_t>(v & 0xFFu);
  p[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
  p[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
  p[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
}

[[maybe_unused]] static inline uint32_t read_le32(const uint8_t *p) noexcept {
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8u) |
         (static_cast<uint32_t>(p[2]) << 16u) |
         (static_cast<uint32_t>(p[3]) << 24u);
}

[[maybe_unused]] static inline void write_le64(uint8_t *p, uint64_t v) noexcept {
  write_le32(p, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
  write_le32(p + 4, static_cast<uint32_t>(v >> 32u));
}

[[maybe_unused]] static inline uint64_t read_le64(const uint8_t *p) noexcept {
  return static_cast<uint64_t>(read_le32(p)) |
         (static_cast<uint64_t>(read_le32(p + 4)) << 32u);
}

struct BeaconBullseyeCand {
  float cx;
  float cy;
  float rad;
  float contrast;
};

void sha256_compute(const void *data, size_t bytes, uint8_t out_digest[32]) noexcept;
bool validate_config(const airgap_sender_config_t *cfg) noexcept;
bool validate_config(const airgap_receiver_config_t *cfg) noexcept;

bool decode_return_beacon_luma(
    const uint8_t *luma,
    uint32_t width,
    uint32_t height,
    BeaconBullseyeCand *cand_scratch,
    uint32_t max_cands,
    bool &out_locked,
    bool &out_done,
    uint32_t &out_display_profile,
    uint32_t &out_tag16) noexcept;

size_t continuous_tx_scratch_bytes() noexcept;
size_t continuous_rx_transient_bytes(uint32_t max_cam_w, uint32_t max_cam_h) noexcept;
size_t continuous_rx_persistent_bytes(bool support_large_blocks) noexcept;

airgap_status_t render_continuous_frame(
    airgap_sender_t *sender,
    uint32_t frame_seq,
    uint32_t pixfmt,
    void *pixels_out,
    size_t stride_bytes) noexcept;

void reset_continuous_receiver(airgap_receiver_t *receiver) noexcept;

airgap_status_t ingest_continuous_frame(
    airgap_receiver_t *receiver,
    uint32_t pixfmt,
    const void *pixels,
    uint32_t width,
    uint32_t height,
    size_t stride_bytes,
    airgap_frame_stats_t *out_stats) noexcept;

} // namespace airgap::internal

#endif /* PURRFEC_AIRGAP_INTERNAL_HPP */
