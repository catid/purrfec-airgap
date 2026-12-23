/*
 * purrfec-airgap (AIRGAP_1.0) — Internal Shared Geometry, LUTs & Arena Structures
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

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace airgap::internal {

static constexpr uint32_t kAnchorCells = 15u;          // 15x15 cells = 120x120 px per corner FAR anchor
static constexpr uint32_t kAnchorPixels = 120u;        // 12 print modules * 8 px * (1 + 2*0.125) = 120 px
static constexpr uint32_t kActiveColStart = 15u;       // Cols 15..192 (178 cols) uniform across all 8 strips
static constexpr uint32_t kActiveCols = 178u;          // 178 * 15 = 2670 cells per strip
static constexpr uint32_t kStripActiveCells = kActiveCols * AIRGAP_STRIP_CELL_ROWS; // 2670

static constexpr uint32_t kGrayPatchesPerStrip = 4u;   // 4 x (2x2) = 16 cells
static constexpr uint32_t kInnerSaddlesPerStrip = 11u; // 11 x (2x2) = 44 cells
static constexpr uint32_t kHeaderCellsPerStrip = 72u;  // 72 cells * 4 Y-modes = 288 bits (4x 72-bit 3*M17)
static constexpr uint32_t kPilotCellsPerStrip = 490u;  // 490 multi-subspace BPSK pilot cells
static constexpr uint32_t kDataCellsPerStrip = 2048u;  // 2670 - 16 - 44 - 72 - 490 = 2048 exact

static constexpr uint32_t kHeaderGolayWords = 3u;      // 3 x M17(24,12) = 36 data bits -> 72 wire bits
static constexpr uint32_t kHeaderWireBits = 72u;
static constexpr uint32_t kHeaderCopies = 4u;          // 4x spatial diversity across strip

static constexpr uint32_t kStripFrameHdrBytes = 16u;   // packet_id(4) + total_msg_bytes(4) + seed(4) + crc32c(4)
static constexpr uint32_t kSafePayloadBytes = 496u;    // 4*128 - 16 = 496 B/strip
static constexpr uint32_t kBalancedPayloadBytes = 1576u; // 1592 - 16 = 1576 B/strip
static constexpr uint32_t kTurboPayloadBytes = 3552u;  // 16*223 - 16 = 3552 B/strip

static constexpr uint32_t kMaxWireBitsPerStrip = 32768u; // 2048 cells * 16 bits/cell (Turbo)
static constexpr uint32_t kMaxWireBytesPerStrip = 4096u;
static constexpr uint32_t kMaxInnerDataBytes = 3568u;
static constexpr int32_t kMidLinearQ12 = 1884;
static constexpr uint32_t kGlareThresholdDn = 250u;    // DN >= 246 -> specular glare erasure

// Known linear Q12 radiances [0..4096] for the 4 gray-rail patches: {0.08, 0.36, 0.64, 0.92}
static constexpr int16_t kGrayPatchLinearQ12[4] = {287, 1352, 2417, 3482};
static constexpr uint16_t kGrayPatchLocalCols[4] = {2u, 50u, 126u, 174u};
static constexpr uint16_t kInnerSaddleLocalCols[kInnerSaddlesPerStrip] = {
    8u, 24u, 40u, 56u, 72u, 88u, 104u, 120u, 136u, 152u, 168u};
// Extra edge saddles in strips 1..6 (global cols {6,7} and {200,201}, local_row {6,7})
static constexpr uint16_t kEdgeSaddleGlobalCols[2] = {6u, 200u};

enum class CellRole : uint8_t {
  kGrayPatch = 0,
  kSaddle    = 1,
  kHeader    = 2,
  kPilot     = 3,
  kData      = 4,
};

struct CellSlot {
  CellRole role;
  uint8_t sub_idx;   // quadrant/patch id
  uint16_t role_ord; // 0..71 for header, 0..489 for pilot, 0..2047 for data
};

struct StripCellMap {
  CellSlot slots[kStripActiveCells];
  uint16_t header_cells[kHeaderCellsPerStrip];
  uint16_t pilot_cells[kPilotCellsPerStrip];
  uint16_t data_cells[kDataCellsPerStrip];
};

// Low-sequency 8x8 Walsh linear indices (v * 8 + u):
// Subspace 0 = V_{1,0} (odd_x, even_y)
// Subspace 1 = V_{0,1} (even_x, odd_y)
// Subspace 2 = V_{1,1} (odd_x, odd_y)
static constexpr uint8_t kCoreWalshIdx[3][4] = {
    {4u, 52u, 2u, 50u},   // B_{1,0}: (4,0), (4,6), (2,0), (2,6)
    {32u, 38u, 16u, 22u}, // B_{0,1}: (0,4), (6,4), (0,2), (6,2)
    {36u, 20u, 34u, 18u}, // B_{1,1}: (4,4), (4,2), (2,4), (2,2)
};

// 6 lowest-sequency >=2-px-bar Walsh modes strictly inside V_{1,0} and V_{0,1} for Turbo (6 Y + 5 Co + 5 Cg = 16 bits/cell)
static constexpr uint8_t kTurbo6WalshIdx[2][6] = {
    {4u, 52u, 2u, 50u, 28u, 26u},   // V_{1,0}: (4,0), (4,6), (2,0), (2,6), (4,3), (2,3)
    {32u, 38u, 16u, 22u, 35u, 19u}, // V_{0,1}: (0,4), (6,4), (0,2), (6,2), (3,4), (3,2)
};

// MTF pre-emphasis weights in Q10 (1.0 == 1024)
static constexpr int32_t kPreEmphCoreQ10[4] = {573, 942, 942, 1454};
static constexpr int32_t kPreEmphChromaQ10[2] = {819, 1188};
static constexpr int32_t kPreEmphTurbo6Q10[6] = {560, 820, 820, 1080, 1080, 1320};

[[maybe_unused]] static inline size_t align_up_64(size_t n) noexcept {
  return (n + 63u) & ~static_cast<size_t>(63u);
}

[[maybe_unused]] static inline bool is_aligned_64(const void *p) noexcept {
  return (reinterpret_cast<uintptr_t>(p) & 63u) == 0u;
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

// Deterministic pilot BPSK sign (+1 for bit 0, -1 for bit 1) keyed by (frame_seq, strip_id, pilot_ord)
[[maybe_unused]] static inline uint64_t pilot_bits_for_cell(
    uint32_t frame_seq, uint32_t strip_id, uint32_t pilot_ord) noexcept {
  const uint64_t key = (static_cast<uint64_t>(frame_seq) << 32u) |
                       (static_cast<uint64_t>(strip_id & 0xFFu) << 16u) |
                       static_cast<uint64_t>(pilot_ord & 0xFFFFu);
  return splitmix64(key ^ 0x4149524741505049ULL);
}


// Deterministic stream whitening over [4 .. len-1] keyed by packet_id (bytes 0..3) & session_seed
[[maybe_unused]] static inline void whiten_strip_bytes(
    uint8_t *buf, size_t len, uint32_t packet_id, uint32_t session_seed) noexcept {
  uint64_t st = (static_cast<uint64_t>(session_seed) << 32u) ^
                static_cast<uint64_t>(packet_id) ^ 0x57484954454E3236ULL;
  for (size_t off = 4u; off < len; off += 8u) {
    const uint64_t ks = splitmix64(st);
    st += 0x9E3779B97F4A7C15ULL;
    const size_t rem = (len - off < 8u) ? (len - off) : 8u;
    for (size_t b = 0u; b < rem; ++b) {
      buf[off + b] ^= static_cast<uint8_t>((ks >> (b * 8u)) & 0xFFu);
    }
  }
}

const uint8_t *srgb_lut_q12() noexcept;
const StripCellMap &strip_cell_map() noexcept;
const int8_t (&walsh_basis_8x8() noexcept)[64][64];
uint16_t crc12_koopman24(uint32_t data24) noexcept;
bobcat_isa_t map_backend_to_bobcat(airgap_backend_t backend) noexcept;
caracal_backend_t map_backend_to_caracal(airgap_backend_t backend) noexcept;
bool validate_config(const airgap_config_t *cfg) noexcept;

// Synthesizes centered Q12 linear (dR, dG, dB) for one 8x8 data/pilot cell in subspace `sub`
void synthesize_cell_rgb_delta_q12(
    uint32_t preset,
    uint32_t sub,
    uint32_t symbol_bits,
    double depth_scale,
    int16_t out_dr[64],
    int16_t out_dg[64],
    int16_t out_db[64]) noexcept;

// Geometric registration model mapping display pixels (0..1664, 0..960) -> camera pixels (u, v)
struct ScreenRegistration {
  bool valid;
  uint32_t anchors_detected;
  uint32_t saddles_tracked;
  uint32_t detected_mode_epoch;
  uint32_t detected_preset;
  bool preset_from_anchor;
  double radial_k1;
  double cam_cx;
  double cam_cy;
  double cam_f;
  double H[9];           // Display pixel (X, Y, 1) -> normalized pinhole (x_n, y_n)
  double screen_quad[8]; // 4 outer screen corners in camera pixels
  // Piecewise residual mesh: 8 strips (rows) x 13 control columns across X in [0..1664]
  double mesh_x[13];
  double mesh_y[AIRGAP_STRIP_COUNT];
  double mesh_du[AIRGAP_STRIP_COUNT][13];
  double mesh_dv[AIRGAP_STRIP_COUNT][13];
};

bool register_camera_frame(
    const airgap_config_t &cfg,
    airgap_backend_t active_backend,
    const uint8_t *cam_luma,
    const void *cam_pixels,
    uint32_t cam_pixfmt,
    uint32_t cam_w,
    uint32_t cam_h,
    size_t cam_stride,
    caracal_workspace_t caracal_ws,
    caracal_detection_t *det_scratch16,
    ScreenRegistration *out_reg) noexcept;

void map_display_to_camera(
    const ScreenRegistration &reg, double disp_x, double disp_y,
    double *out_u, double *out_v) noexcept;

} // namespace airgap::internal

#endif /* PURRFEC_AIRGAP_INTERNAL_HPP */
