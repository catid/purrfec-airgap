/*
 * purrfec-airgap (AIRGAP_1.0) — Internal Shared Multi-Grid Geometry, LUTs & Arena Structures
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_INTERNAL_HPP
#define PURRFEC_AIRGAP_INTERNAL_HPP

#include "airgap/airgap.h"
#include "kernels/airgap_kernels.hpp"
#include "bobcat/bobcat.h"
#include "caracal/caracal.h"
#include "wirehair/wirehair_v3.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace airgap::internal {

static constexpr uint32_t kNumGrids = 4u;
static constexpr uint32_t kMaxAnchorPixels = 180u;      // COARSE=180, WIDE=150, MED=135, DENSE=120
static constexpr uint32_t kMaxStripActiveCells = 2760u; // COARSE=2760, WIDE=2520, MED=2320, DENSE=2670
static constexpr uint32_t kMaxModCellsPerStrip = 2610u; // 72 + 490 + 2048 (DENSE max)
static constexpr uint32_t kMaxPilotCellsPerStrip = 490u;
static constexpr uint32_t kMaxMeshCols = 13u;           // 11 inner + 2 edge saddles

static constexpr uint32_t kGrayPatchesPerStrip = 4u;    // 4 x (2x2) = 16 cells
static constexpr uint32_t kHeaderCellsPerStrip = 72u;   // 72 cells * 4 Y-modes = 288 bits (4x 72-bit 3*M17)
static constexpr uint32_t kDataCellsPerStrip = 2048u;   // Exact 2048 data cells per strip across ALL 4 grids!

static constexpr uint32_t kHeaderGolayWords = 3u;       // 3 x M17(24,12) = 36 data bits -> 72 wire bits
static constexpr uint32_t kHeaderWireBits = 72u;
static constexpr uint32_t kHeaderCopies = 4u;           // 4x spatial diversity across strip

static constexpr uint32_t kStripFrameHdrBytes = 16u;    // packet_id(4) + total_msg_bytes(4) + seed(4) + crc32c(4)
static constexpr uint32_t kSafePayloadBytes = 496u;     // 4*128 - 16 = 496 B/strip (also canonical adaptive block!)
static constexpr uint32_t kBalancedPayloadBytes = 1576u;// 1592 - 16 = 1576 B/strip (3 * 496 = 1488 B in adaptive)
static constexpr uint32_t kTurboPayloadBytes = 3552u;   // 16*223 - 16 = 3552 B/strip (7 * 496 = 3472 B in adaptive)

static constexpr uint32_t kMaxWireBitsPerStrip = 32768u;// 2048 cells * 16 bits/cell (Turbo)
static constexpr uint32_t kMaxWireBytesPerStrip = 4096u;
static constexpr uint32_t kMaxInnerDataBytes = 3568u;
static constexpr int32_t kMidLinearQ12 = 1884;
static constexpr uint32_t kGlareThresholdDn = 254u;
static constexpr uint32_t kDefaultSessionSeed = 0x50555252u;

// Beacon CARACAL_FAR ID ranges (strictly disjoint from sender corner anchors {0, 1, 2, 64..191}!)
static constexpr int32_t kCornerBlBaseId     = 64;
static constexpr int32_t kCornerBlMaxId      = 191;     // 64 + 7-bit mode_word (0..127)
static constexpr int32_t kContinuousClId     = 3;       // Interior Center-Left 128x128 anchor (tx=7..8, ty=5..6)
static constexpr int32_t kContinuousQlId     = 4;       // Close-up Quad-Left 64x64 anchor (tx=3, ty=6)
static constexpr int32_t kContinuousQrId     = 5;       // Close-up Quad-Right 64x64 anchor (tx=20, ty=6)
static constexpr int32_t kContinuousBlBaseId = 256;     // 256 .. 319 (6-bit continuous DPW-Tree mode word)
static constexpr int32_t kContinuousBlMaxId  = 319;
static constexpr int32_t kContinuousCrBaseId = 320;     // 320 .. 383 (Interior Center-Right 128x128 anchor w/ mode word!)
static constexpr int32_t kContinuousCrMaxId  = 383;
static constexpr int32_t kContinuousCtBaseId = 384;     // 384 .. 447 (Close-up Center-Top 64x64 anchor w/ mode word!)
static constexpr int32_t kContinuousCtMaxId  = 447;
static constexpr int32_t kContinuousCbBaseId = 448;     // 448 .. 511 (Close-up Center-Bot 64x64 anchor w/ mode word!)
static constexpr int32_t kContinuousCbMaxId  = 511;
static constexpr int32_t kBeaconLoBaseId     = 512;     // 512 .. 1535 (10 bits: feedback_bits16[0..9])

// Flagship v2.2 AIRGAP_PRESET_CONTINUOUS (60 Hz 4,095-DoF DPW-Tree + 10-Anchor Any-Zoom Lock + 2D Tear Micro-Chunks)
static constexpr uint32_t kContinuousSuperPx          = 64u;
static constexpr uint32_t kContinuousMarginPx         = 64u;
static constexpr uint32_t kContinuousBorderWhitePx    = 12u;
static constexpr uint32_t kContinuousAnchorPx         = 180u;
static constexpr uint32_t kContinuousInteriorAnchorPx = 128u;
static constexpr uint32_t kContinuousMicroAnchorPx    = 64u;
static constexpr uint32_t kContinuousAnchorAx0[4]     = {12u, 1472u, 1472u, 12u};
static constexpr uint32_t kContinuousAnchorAy0[4]     = {12u, 12u, 768u, 768u};
static constexpr uint32_t kContinuousInteriorAx0[2]   = {512u, 1024u}; // CL (tx=7..8), CR (tx=15..16)
static constexpr uint32_t kContinuousInteriorAy0[2]   = {384u, 384u};  // ty=5..6
static constexpr uint32_t kContinuousMicroTx[4]       = {10u, 12u, 3u, 20u};   // CT, CB, QL, QR
static constexpr uint32_t kContinuousMicroTy[4]       = {2u,  9u,  6u, 6u};
static constexpr uint32_t kContinuousMicroAx0[4]      = {704u, 832u, 256u, 1344u};
static constexpr uint32_t kContinuousMicroAy0[4]      = {192u, 640u, 448u, 448u};
static constexpr uint32_t kContinuousSuperCols        = 24u;  // 24 * 64 = 1536 (x in [64, 1600))
static constexpr uint32_t kContinuousSuperRows        = 13u;  // 13 * 64 = 832  (y in [64, 896))
static constexpr uint32_t kContinuousActiveTiles      = 278u; // 312 - 16 corner - 8 CL/CR - 6 mid hub - 4 micro anchors
static constexpr uint32_t kContinuousDataTiles        = 256u; // Exact 2^8 payload 64x64 super-cells (4x4 patches x 16)
static constexpr uint32_t kContinuousPilotTiles       = 22u;  // 22 2D-distributed pilot 64x64 super-cells (11 Left + 11 Right)
static constexpr uint32_t kContinuousFineBlockBytes   = 112u; // 112 B + 16 B hdr = 128 B = 1 LDPC(2048,1024)
static constexpr uint64_t kContinuousFineCutoffBytes  = 4194304ULL; // Use 112 B micro-blocks up to 4 MiB (K <= 37,450)!
static constexpr int32_t kBeaconHiBaseId = 1536;        // 1536 .. 2559 (10 bits: crc4 << 6 | feedback_bits16[10..15])

// Known linear Q12 radiances [0..4096] for the 4 gray-rail patches: {0.08, 0.36, 0.64, 0.92}
static constexpr int16_t kGrayPatchLinearQ12[4] = {287, 1352, 2417, 3482};

struct GridSpec {
  uint32_t grid_enum;
  uint32_t cell_px;
  uint32_t grid_cols;
  uint32_t grid_rows;
  uint32_t x_margin;
  uint32_t y_margin;
  uint32_t strip_count;
  uint32_t strip_rows;
  uint32_t bezel_cols;
  uint32_t corner_box_cells;
  uint32_t active_col_start;
  uint32_t active_cols;
  uint32_t strip_active_cells;
  uint32_t anchor_px;
  uint32_t anchor_ax0[4];
  uint32_t anchor_ay0[4];
  uint32_t saddle_local_row;
  uint32_t inner_saddle_count;
  uint16_t inner_saddle_local_cols[11];
  uint16_t gray_patch_local_cols[4];
  uint16_t edge_saddle_global_cols[2];
  bool edge_saddles_in_outer_strips;
  uint32_t pilot_cells_per_strip;
  uint32_t mod_cells_per_strip;
};

enum class CellRole : uint8_t {
  kGrayPatch = 0,
  kSaddle    = 1,
  kHeader    = 2,
  kPilot     = 3,
  kData      = 4,
  kCornerBox = 5,
};

struct CellSlot {
  CellRole role;
  uint8_t sub_idx;
  uint16_t role_ord;
};

struct StripCellMap {
  CellSlot slots[kMaxStripActiveCells];
  uint16_t header_cells[kHeaderCellsPerStrip];
  uint16_t pilot_cells[kMaxPilotCellsPerStrip];
  uint16_t data_cells[kDataCellsPerStrip];
};

// Low-sequency 8x8 Walsh linear indices (v * 8 + u):
static constexpr uint8_t kCoreWalshIdx[3][4] = {
    {4u, 52u, 2u, 50u},   // B_{1,0}: (4,0), (4,6), (2,0), (2,6)
    {32u, 38u, 16u, 22u}, // B_{0,1}: (0,4), (6,4), (0,2), (6,2)
    {36u, 20u, 34u, 18u}, // B_{1,1}: (4,4), (4,2), (2,4), (2,2)
};

static constexpr uint8_t kTurbo6WalshIdx[2][6] = {
    {4u, 52u, 2u, 50u, 28u, 26u},   // V_{1,0}
    {32u, 38u, 16u, 22u, 35u, 19u}, // V_{0,1}
};

static constexpr int32_t kPreEmphCoreQ10[4] = {573, 942, 942, 1454};
static constexpr int32_t kPreEmphChromaQ10[2] = {819, 1188};
static constexpr int32_t kPreEmphTurbo6Q10[6] = {560, 820, 820, 1080, 1080, 1320};

[[maybe_unused]] static inline size_t align_up_64(size_t n) noexcept {
  return (n + 63u) & ~static_cast<size_t>(63u);
}

[[maybe_unused]] static inline bool is_aligned_64(const void *p) noexcept {
  return (reinterpret_cast<uintptr_t>(p) & 63u) == 0u;
}

[[maybe_unused]] static inline uint32_t resolve_concrete_grid(uint32_t grid, uint32_t preset) noexcept {
  if (grid >= AIRGAP_GRID_COARSE_69X40 && grid <= AIRGAP_GRID_DENSE_208X120) {
    return grid;
  }
  // AIRGAP_GRID_AUTO: Safe defaults to WIDE_104X60 (16x16 px, 2x range / 720p friendly);
  // Balanced & Turbo default to DENSE_208X120 (8x8 px max goodput).
  if (preset == AIRGAP_PRESET_SAFE) {
    return AIRGAP_GRID_WIDE_104X60;
  }
  return AIRGAP_GRID_DENSE_208X120;
}

[[maybe_unused]] static inline uint32_t grid_enum_to_index(uint32_t concrete_grid) noexcept {
  if (concrete_grid >= AIRGAP_GRID_COARSE_69X40 && concrete_grid <= AIRGAP_GRID_DENSE_208X120) {
    return concrete_grid - 1u;
  }
  return 3u; // DENSE_208X120
}

[[maybe_unused]] static inline uint32_t subblocks_for_preset_adaptive(uint32_t preset) noexcept {
  if (preset == AIRGAP_PRESET_SAFE) return 1u;     // 1 * 496 = 496 B <= 496 B
  if (preset == AIRGAP_PRESET_TURBO) return 7u;    // 7 * 496 = 3472 B <= 3552 B
  return 3u;                                       // 3 * 496 = 1488 B <= 1576 B
}

// Mode word encoding:
// bits 0..1 = preset (0..3)
// bits 2..3 = grid_idx (0=COARSE, 1=WIDE, 2=MED, 3=DENSE)
// bit  4    = adaptive_subblocks (0=native 1-block/strip, 1=canonical 496B sub-blocks)
// bits 5..6 = session_epoch (0..3, carried in BL anchor ID 64..191; low 5 bits carried in strip Golay hdr24)
[[maybe_unused]] static inline uint32_t continuous_fountain_block_bytes(uint64_t raw_fbytes) noexcept {
  uint32_t bsz = 8u;
  while (bsz < 1024u && ((raw_fbytes + static_cast<uint64_t>(bsz) - 1ULL) / static_cast<uint64_t>(bsz)) > 32776ULL) {
    bsz <<= 1u;
  }
  return bsz;
}

[[maybe_unused]] static inline uint32_t pack_continuous_word6(
    bool far_profile, bool adaptive_subblocks, uint32_t epoch) noexcept {
  return (far_profile ? 1u : 0u) |
         ((adaptive_subblocks ? 1u : 0u) << 1u) |
         ((epoch & 0xFu) << 2u);
}

[[maybe_unused]] static inline uint32_t pack_mode_word7(
    uint32_t preset, uint32_t concrete_grid, bool adaptive_subblocks, uint32_t epoch) noexcept {
  const uint32_t g_idx = grid_enum_to_index(concrete_grid) & 0x3u;
  return (preset & 0x3u) |
         (g_idx << 2u) |
         ((adaptive_subblocks ? 1u : 0u) << 4u) |
         ((epoch & 0x3u) << 5u);
}

[[maybe_unused]] static inline uint32_t sha256_tag10(const uint8_t sha256[32]) noexcept {
  return ((static_cast<uint32_t>(sha256[0]) << 2u) |
          (static_cast<uint32_t>(sha256[1]) >> 6u)) & 0x3FFu;
}

[[maybe_unused]] static inline uint16_t pack_beacon_feedback16(
    uint32_t rec_grid, uint32_t rec_preset, bool rx_locked, bool ack_done, uint32_t tag10) noexcept {
  const uint32_t g_idx = grid_enum_to_index(rec_grid) & 0x3u;
  const uint32_t p_idx = (rec_preset <= AIRGAP_PRESET_TURBO) ? rec_preset : static_cast<uint32_t>(AIRGAP_PRESET_BALANCED);
  const uint32_t w = g_idx |
                     (p_idx << 2u) |
                     ((rx_locked ? 1u : 0u) << 4u) |
                     ((ack_done ? 1u : 0u) << 5u) |
                     ((tag10 & 0x3FFu) << 6u);
  return static_cast<uint16_t>(w & 0xFFFFu);
}

[[maybe_unused]] static inline void unpack_beacon_feedback16(
    uint16_t w, uint32_t *out_grid, uint32_t *out_preset,
    bool *out_locked, bool *out_done, uint32_t *out_tag10) noexcept {
  *out_grid = (w & 0x3u) + 1u; // 1..4
  *out_preset = (w >> 2u) & 0x3u;
  if (*out_preset > AIRGAP_PRESET_TURBO) *out_preset = AIRGAP_PRESET_BALANCED;
  *out_locked = ((w >> 4u) & 1u) != 0u;
  *out_done = ((w >> 5u) & 1u) != 0u;
  *out_tag10 = (w >> 6u) & 0x3FFu;
}

[[maybe_unused]] static inline uint32_t crc4_itu16(uint16_t data16) noexcept {
  // Polynomial x^4 + x + 1 (0x3) over 16 bits, non-zero seed 0x9 to reject all-zero
  uint32_t crc = 0x9u;
  for (int b = 15; b >= 0; --b) {
    const uint32_t bit = (static_cast<uint32_t>(data16) >> static_cast<uint32_t>(b)) & 1u;
    const uint32_t msb = (crc >> 3u) & 1u;
    crc = ((crc << 1u) & 0xFu) ^ ((bit ^ msb) ? 0x3u : 0u);
  }
  return crc & 0xFu;
}

[[maybe_unused]] static inline uint32_t phase_count_for_preset(uint32_t preset) noexcept {
  if (preset == AIRGAP_PRESET_SAFE) return 3u;
  if (preset == AIRGAP_PRESET_NAIVE_CONTROL) return 1u;
  return 2u;
}

[[maybe_unused]] static inline uint32_t active_subspace_for_frame(uint32_t preset, uint32_t frame_seq) noexcept {
  if (preset == AIRGAP_PRESET_SAFE) return frame_seq % 3u;
  if (preset == AIRGAP_PRESET_NAIVE_CONTROL) return 0u;
  return frame_seq & 1u;
}

[[maybe_unused]] static inline bool spans_overlap(
    const void *a, size_t a_bytes, const void *b, size_t b_bytes) noexcept {
  if (a == nullptr || b == nullptr || a_bytes == 0u || b_bytes == 0u) return false;
  const uintptr_t a0 = reinterpret_cast<uintptr_t>(a);
  const uintptr_t b0 = reinterpret_cast<uintptr_t>(b);
  if (a0 <= b0) return (b0 - a0) < a_bytes;
  return (a0 - b0) < b_bytes;
}

[[maybe_unused]] static inline uint32_t bytes_per_pixel(uint32_t pixfmt) noexcept {
  switch (pixfmt) {
    case AIRGAP_PIXFMT_RGBA8:
    case AIRGAP_PIXFMT_BGRA8:
      return 4u;
    case AIRGAP_PIXFMT_RGB8:
      return 3u;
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

[[maybe_unused]] static inline void write_pixel_any(
    uint8_t *row_ptr, uint32_t x, uint32_t pixfmt, uint8_t r, uint8_t g, uint8_t b) noexcept {
  switch (pixfmt) {
    case AIRGAP_PIXFMT_RGBA8: {
      uint8_t *p = row_ptr + static_cast<size_t>(x) * 4u;
      p[0] = r; p[1] = g; p[2] = b; p[3] = 255u;
      break;
    }
    case AIRGAP_PIXFMT_BGRA8: {
      uint8_t *p = row_ptr + static_cast<size_t>(x) * 4u;
      p[0] = b; p[1] = g; p[2] = r; p[3] = 255u;
      break;
    }
    case AIRGAP_PIXFMT_RGB8: {
      uint8_t *p = row_ptr + static_cast<size_t>(x) * 3u;
      p[0] = r; p[1] = g; p[2] = b;
      break;
    }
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

consteval std::array<uint8_t, 256> build_caracal_luma_knee_lut() noexcept {
  // Caracal erases tag modules with luma >= 246 as specular glare. Map unclipped bright
  // auto-exposure highlights [216..254] smoothly into [216..244] while keeping hard-clipped
  // sensor saturation (255 -> 255) above 246 so true specular glare still erases cleanly.
  std::array<uint8_t, 256> lut{};
  for (uint32_t i = 0u; i < 256u; ++i) {
    if (i <= 216u || i == 255u) {
      lut[i] = static_cast<uint8_t>(i);
    } else {
      lut[i] = static_cast<uint8_t>(216u + ((i - 216u) * 28u + 19u) / 38u);
    }
  }
  return lut;
}

inline constexpr std::array<uint8_t, 256> kCaracalLumaKnee = build_caracal_luma_knee_lut();

[[maybe_unused]] static inline void convert_pixels_to_luma(
    const void *pixels, uint32_t pixfmt, uint32_t w, uint32_t h, size_t stride,
    uint8_t *out_luma) noexcept {
  const auto *base = static_cast<const uint8_t *>(pixels);
  const ptrdiff_t st = static_cast<ptrdiff_t>(stride);
  for (uint32_t y = 0u; y < h; ++y) {
    const uint8_t *row = base + static_cast<ptrdiff_t>(y) * st;
    uint8_t *dst = out_luma + static_cast<size_t>(y) * w;
    switch (pixfmt) {
      case AIRGAP_PIXFMT_RGBA8:
        for (uint32_t x = 0u; x < w; ++x) {
          const uint8_t *p = row + static_cast<size_t>(x) * 4u;
          const uint32_t lum = (static_cast<uint32_t>(p[0]) +
                                static_cast<uint32_t>(p[1]) * 2u +
                                static_cast<uint32_t>(p[2]) + 2u) >> 2u;
          dst[x] = kCaracalLumaKnee[lum];
        }
        break;
      case AIRGAP_PIXFMT_BGRA8:
        for (uint32_t x = 0u; x < w; ++x) {
          const uint8_t *p = row + static_cast<size_t>(x) * 4u;
          const uint32_t lum = (static_cast<uint32_t>(p[2]) +
                                static_cast<uint32_t>(p[1]) * 2u +
                                static_cast<uint32_t>(p[0]) + 2u) >> 2u;
          dst[x] = kCaracalLumaKnee[lum];
        }
        break;
      case AIRGAP_PIXFMT_RGB8:
        for (uint32_t x = 0u; x < w; ++x) {
          const uint8_t *p = row + static_cast<size_t>(x) * 3u;
          const uint32_t lum = (static_cast<uint32_t>(p[0]) +
                                static_cast<uint32_t>(p[1]) * 2u +
                                static_cast<uint32_t>(p[2]) + 2u) >> 2u;
          dst[x] = kCaracalLumaKnee[lum];
        }
        break;
      case AIRGAP_PIXFMT_GRAY8:
        for (uint32_t x = 0u; x < w; ++x) {
          dst[x] = kCaracalLumaKnee[row[x]];
        }
        break;
      default:
        break;
    }
  }
}

[[maybe_unused]] static inline uint32_t bit_get_msb(const uint8_t *buf, size_t bit_idx) noexcept {
  return (static_cast<uint32_t>(buf[bit_idx >> 3u]) >> (7u - (bit_idx & 7u))) & 1u;
}

[[maybe_unused]] static inline void bit_set_msb(uint8_t *buf, size_t bit_idx, uint32_t val) noexcept {
  const uint8_t mask = static_cast<uint8_t>(1u << (7u - (bit_idx & 7u)));
  if (val != 0u) {
    buf[bit_idx >> 3u] = static_cast<uint8_t>(buf[bit_idx >> 3u] | mask);
  } else {
    buf[bit_idx >> 3u] = static_cast<uint8_t>(buf[bit_idx >> 3u] & static_cast<uint8_t>(~mask));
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

[[maybe_unused]] static inline uint64_t splitmix64(uint64_t x) noexcept {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27u)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31u);
}

[[maybe_unused]] static inline uint64_t pilot_bits_for_cell(
    uint32_t frame_seq, uint32_t strip_id, uint32_t pilot_ord) noexcept {
  const uint64_t key = (static_cast<uint64_t>(frame_seq) << 32u) |
                       (static_cast<uint64_t>(strip_id & 0xFFu) << 16u) |
                       static_cast<uint64_t>(pilot_ord & 0xFFFFu);
  return splitmix64(key ^ 0x4149524741505049ULL);
}

[[maybe_unused]] static inline void whiten_strip_bytes(
    uint8_t *buf, size_t len, uint32_t packet_id, uint32_t session_seed) noexcept {
  uint64_t st = (static_cast<uint64_t>(session_seed) << 32u) ^
                static_cast<uint64_t>(packet_id) ^ 0x57484954454E3236ULL;
  for (size_t off = 12u; off < len; off += 8u) {
    const uint64_t ks = splitmix64(st);
    st += 0x9E3779B97F4A7C15ULL;
    const size_t rem = (len - off < 8u) ? (len - off) : 8u;
    for (size_t b = 0u; b < rem; ++b) {
      buf[off + b] ^= static_cast<uint8_t>((ks >> (b * 8u)) & 0xFFu);
    }
  }
}

static constexpr uint32_t kInv997Mod2_20 = 950765u;
static_assert(((997ULL * kInv997Mod2_20) & ((1ULL << 20u) - 1ULL)) == 1ULL,
              "kInv997Mod2_20 must be exact modular inverse of 997 mod 2^20");

[[maybe_unused]] static inline void interleave_bits_997_msb(
    const uint8_t *src, uint8_t *dst, uint32_t total_bits) noexcept {
  const uint32_t mask = total_bits - 1u;
  const uint32_t total_bytes = total_bits >> 3u;
  uint32_t s_idx = 0u;
  for (uint32_t byte_i = 0u; byte_i < total_bytes; ++byte_i) {
    uint32_t out_b = 0u;
    for (uint32_t k = 0u; k < 8u; ++k) {
      const uint32_t bit = (src[s_idx >> 3u] >> (7u - (s_idx & 7u))) & 1u;
      out_b = (out_b << 1u) | bit;
      s_idx = (s_idx + kInv997Mod2_20) & mask;
    }
    dst[byte_i] = static_cast<uint8_t>(out_b);
  }
}

const uint8_t *srgb_lut_q12() noexcept;
const int16_t *nominal_srgb_to_centered_q12_lut() noexcept;
const GridSpec &grid_spec(uint32_t concrete_grid) noexcept;
const StripCellMap &strip_cell_map(uint32_t concrete_grid) noexcept;
const int8_t (&walsh_basis_8x8() noexcept)[64][64];
uint16_t crc12_koopman24(uint32_t data24) noexcept;
bobcat_isa_t map_backend_to_bobcat(airgap_backend_t backend) noexcept;
caracal_backend_t map_backend_to_caracal(airgap_backend_t backend) noexcept;
bool validate_config(const airgap_config_t *cfg) noexcept;

void synthesize_cell_rgb_delta_q12(
    uint32_t preset,
    uint32_t sub,
    uint32_t symbol_bits,
    double depth_scale,
    int16_t out_dr[64],
    int16_t out_dg[64],
    int16_t out_db[64]) noexcept;

struct ScreenRegistration {
  bool valid;
  uint32_t anchors_detected;
  uint32_t corner_mask;
  uint32_t lock_mode;
  double reproj_rms_px;
  uint32_t saddles_tracked;
  uint32_t detected_mode_word7;
  uint32_t detected_preset;
  uint32_t detected_grid;
  bool detected_adaptive_subblocks;
  bool detected_continuous_far;
  bool border_fallback_used;
  bool mode_from_anchor;
  bool epoch_from_anchor;
  uint32_t detected_epoch;
  double radial_k1;
  double cam_cx;
  double cam_cy;
  double cam_f;
  double cam_px_per_disp_px;
  double measured_px_per_cell;
  double H[9];
  double screen_quad[8];
  uint32_t mesh_rows;
  uint32_t mesh_cols;
  double mesh_x[kMaxMeshCols];
  double mesh_y[AIRGAP_MAX_STRIPS];
  double mesh_du[AIRGAP_MAX_STRIPS][kMaxMeshCols];
  double mesh_dv[AIRGAP_MAX_STRIPS][kMaxMeshCols];
};

bool register_camera_frame(
    const airgap_config_t &cfg,
    uint32_t fallback_grid,
    uint32_t fallback_preset,
    airgap_backend_t active_backend,
    const uint8_t *cam_luma,
    const void *cam_pixels,
    uint32_t cam_pixfmt,
    uint32_t cam_w,
    uint32_t cam_h,
    size_t cam_stride,
    caracal_workspace_t caracal_ws,
    caracal_detection_t *det_scratch16,
    ScreenRegistration *out_reg,
    uint8_t *half_luma_scratch = nullptr,
    size_t half_luma_cap = 0u,
    double prev_k1 = 0.0,
    uint32_t tracked_prev_anchors = 0u,
    uint32_t tracked_y0 = 0u,
    uint32_t tracked_y1 = 0u) noexcept;

void map_display_to_camera(
    const ScreenRegistration &reg, double disp_x, double disp_y,
    double *out_u, double *out_v) noexcept;

size_t continuous_tx_scratch_bytes() noexcept;
size_t continuous_rx_transient_bytes(uint32_t max_cam_w, uint32_t max_cam_h) noexcept;
size_t continuous_rx_persistent_bytes(bool support_large_blocks) noexcept;

airgap_status_t render_continuous_frame(
    airgap_sender_t *sender,
    uint32_t frame_seq,
    uint32_t pixfmt,
    void *pixels_out,
    size_t stride_bytes) noexcept;

airgap_status_t try_ingest_continuous_frame(
    airgap_receiver_t *receiver,
    bool force_continuous,
    uint32_t pixfmt,
    const void *pixels,
    uint32_t width,
    uint32_t height,
    size_t stride_bytes,
    airgap_frame_stats_t *out_stats,
    bool *out_matched) noexcept;

} // namespace airgap::internal

#endif /* PURRFEC_AIRGAP_INTERNAL_HPP */
