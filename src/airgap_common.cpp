/*
 * purrfec-airgap (AIRGAP_1.0) — Constexpr Multi-Grid/EOTF/Walsh LUTs, Beacon Emitter & Core API
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_internal.hpp"
#include <array>

namespace airgap::internal {
namespace {

// Compile-time exact IEC 61966-2-1 inverse-sRGB LUT (4096 entries in .rodata, 0 .bss!)
consteval std::array<uint8_t, 4096> build_srgb_from_q12() noexcept {
  std::array<uint8_t, 4096> lut{};
  lut[0] = 0u;
  lut[4095] = 255u;
  for (uint32_t i = 1u; i < 4095u; ++i) {
    const double L = static_cast<double>(i) / 4095.0;
    double s = 0.0;
    if (L <= 0.0031308) {
      s = 12.92 * L;
    } else {
      const double L2 = L * L;
      const double L5 = L2 * L2 * L;
      double c = L;
      for (int it = 0; it < 16; ++it) {
        c = (2.0 * c + L5 / (c * c)) / 3.0;
      }
      double q = c;
      for (int it = 0; it < 10; ++it) {
        q = 0.5 * (q + c / q);
      }
      double r = q;
      for (int it = 0; it < 10; ++it) {
        r = 0.5 * (r + q / r);
      }
      s = 1.055 * r - 0.055;
    }
    if (s < 0.0) s = 0.0;
    if (s > 1.0) s = 1.0;
    const int32_t byte_val = static_cast<int32_t>(s * 255.0 + 0.5);
    lut[i] = static_cast<uint8_t>(byte_val < 0 ? 0 : (byte_val > 255 ? 255 : byte_val));
  }
  return lut;
}

static constexpr std::array<uint8_t, 4096> kSrgbFromQ12 = build_srgb_from_q12();

// Compile-time exact IEC 61966-2-1 sRGB EOTF LUT -> centered Q12 (L*4096 - kMidLinearQ12), 0 .bss!
consteval std::array<int16_t, 256> build_nominal_srgb_to_centered_q12() noexcept {
  std::array<int16_t, 256> lut{};
  for (uint32_t i = 0u; i < 256u; ++i) {
    const double s = static_cast<double>(i) / 255.0;
    double L = 0.0;
    if (s <= 0.04045) {
      L = s / 12.92;
    } else {
      const double b = (s + 0.055) / 1.055;
      // b^(12/5): fifth root r = b^(1/5) via Newton-Raphson, then r^12
      double r = b;
      for (int it = 0; it < 24; ++it) {
        const double r2 = r * r;
        const double r4 = r2 * r2;
        r = (4.0 * r + b / r4) * 0.2;
      }
      const double r2 = r * r;
      const double r4 = r2 * r2;
      L = r4 * r4 * r4;
    }
    const int32_t q = static_cast<int32_t>(L * 4096.0 + 0.5) - kMidLinearQ12;
    lut[i] = static_cast<int16_t>(q);
  }
  return lut;
}

static constexpr std::array<int16_t, 256> kNominalSrgbCenteredQ12 =
    build_nominal_srgb_to_centered_q12();

struct WalshBasisTable {
  int8_t w[64][64];
};

consteval uint32_t popcnt3(uint32_t x) noexcept {
  return (x & 1u) + ((x >> 1u) & 1u) + ((x >> 2u) & 1u);
}

consteval WalshBasisTable build_walsh_basis() noexcept {
  WalshBasisTable t{};
  for (uint32_t v = 0u; v < 8u; ++v) {
    for (uint32_t u = 0u; u < 8u; ++u) {
      const uint32_t mode = v * 8u + u;
      for (uint32_t y = 0u; y < 8u; ++y) {
        for (uint32_t x = 0u; x < 8u; ++x) {
          const uint32_t parity = (popcnt3(u & x) + popcnt3(v & y)) & 1u;
          t.w[mode][y * 8u + x] = (parity == 0u) ? int8_t{1} : int8_t{-1};
        }
      }
    }
  }
  return t;
}

static constexpr WalshBasisTable kWalshBasis = build_walsh_basis();

// Four discrete multi-resolution grid geometries on the 1664x960 canvas in .rodata (0 .bss!):
// Every grid uses an exact multiple-of-15 CARACAL_FAR anchor size and exact 2048 data cells/strip.
static constexpr std::array<GridSpec, kNumGrids> kGridSpecs = {{
    // 0: AIRGAP_GRID_COARSE_69X40 (24x24 px/cell = 3x3 px per Walsh sample, 1 strip/frame, 180x180 anchors)
    {
        AIRGAP_GRID_COARSE_69X40,
        24u, 69u, 40u, 4u, 0u,
        1u, 40u,
        0u, 8u, 0u, 69u, 2760u,
        180u,
        {10u, 1474u, 1474u, 10u},
        {6u, 6u, 774u, 774u},
        19u, 7u,
        {10u, 18u, 26u, 34u, 42u, 50u, 58u, 0u, 0u, 0u, 0u},
        {6u, 22u, 46u, 61u},
        {2u, 65u},
        true,
        332u,
        2452u,
    },
    // 1: AIRGAP_GRID_WIDE_104X60 (16x16 px/cell = 2x2 px per Walsh sample, 2 strips/frame, 150x150 anchors)
    {
        AIRGAP_GRID_WIDE_104X60,
        16u, 104u, 60u, 0u, 0u,
        2u, 30u,
        10u, 10u, 10u, 84u, 2520u,
        150u,
        {5u, 1509u, 1509u, 5u},
        {5u, 5u, 805u, 805u},
        14u, 9u,
        {4u, 13u, 22u, 31u, 40u, 49u, 58u, 67u, 76u, 0u, 0u},
        {1u, 26u, 53u, 80u},
        {4u, 98u},
        true,
        348u,
        2468u,
    },
    // 2: AIRGAP_GRID_MED_138X80 (12x12 px/cell = 3x3 px per 4x4 dyadic Walsh chip, 4 strips/frame, 135x135 anchors)
    {
        AIRGAP_GRID_MED_138X80,
        12u, 138u, 80u, 4u, 0u,
        4u, 20u,
        11u, 11u, 11u, 116u, 2320u,
        135u,
        {0u, 1529u, 1529u, 0u},
        {0u, 0u, 825u, 825u},
        9u, 9u,
        {6u, 18u, 31u, 44u, 57u, 70u, 83u, 96u, 108u, 0u, 0u},
        {1u, 37u, 76u, 112u},
        {4u, 132u},
        false,
        148u,
        2268u,
    },
    // 3: AIRGAP_GRID_DENSE_208X120 (8x8 px/cell = 1x1 px per Walsh sample, 8 strips/frame, 120x120 anchors — bit-exact v1.0!)
    {
        AIRGAP_GRID_DENSE_208X120,
        8u, 208u, 120u, 0u, 0u,
        8u, 15u,
        15u, 15u, 15u, 178u, 2670u,
        120u,
        {0u, 1544u, 1544u, 0u},
        {0u, 0u, 840u, 840u},
        6u, 11u,
        {8u, 24u, 40u, 56u, 72u, 88u, 104u, 120u, 136u, 152u, 168u},
        {2u, 50u, 126u, 174u},
        {6u, 200u},
        false,
        490u,
        2610u,
    },
}};

consteval StripCellMap build_strip_cell_map_for_spec(const GridSpec &sp) noexcept {
  StripCellMap m{};
  bool occupied[kMaxStripActiveCells] = {};

  // 0. If bezel_cols == 0 (COARSE 1-strip full-width layout), reserve the 4 corner boxes + 2 edge saddles inside active cells
  if (sp.bezel_cols == 0u) {
    const uint32_t cb = sp.corner_box_cells;
    for (uint32_t r = 0u; r < sp.strip_rows; ++r) {
      const bool top_or_bot = (r < cb) || (r >= sp.strip_rows - cb);
      if (!top_or_bot) continue;
      for (uint32_t c = 0u; c < sp.active_cols; ++c) {
        if (c < cb || c >= sp.active_cols - cb) {
          const uint32_t idx = r * sp.active_cols + c;
          occupied[idx] = true;
          m.slots[idx] = {CellRole::kCornerBox, 0u, 0u};
        }
      }
    }
    for (uint32_t e = 0u; e < 2u; ++e) {
      const uint32_t c0 = sp.edge_saddle_global_cols[e];
      for (uint32_t dy = 0u; dy < 2u; ++dy) {
        for (uint32_t dx = 0u; dx < 2u; ++dx) {
          const uint32_t idx = (sp.saddle_local_row + dy) * sp.active_cols + (c0 + dx);
          occupied[idx] = true;
          const uint8_t quad = static_cast<uint8_t>(dy * 2u + dx);
          m.slots[idx] = {CellRole::kSaddle, quad, static_cast<uint16_t>(100u + e)};
        }
      }
    }
  }

  // 1. Mark 4 gray-rail 2x2 patches at saddle_local_row .. saddle_local_row + 1
  for (uint32_t g = 0u; g < kGrayPatchesPerStrip; ++g) {
    const uint32_t c0 = sp.gray_patch_local_cols[g];
    for (uint32_t dy = 0u; dy < 2u; ++dy) {
      for (uint32_t dx = 0u; dx < 2u; ++dx) {
        const uint32_t idx = (sp.saddle_local_row + dy) * sp.active_cols + (c0 + dx);
        occupied[idx] = true;
        m.slots[idx] = {CellRole::kGrayPatch, static_cast<uint8_t>(g), static_cast<uint16_t>(g)};
      }
    }
  }

  // 2. Mark interior 2x2 X-saddle fiducials
  for (uint32_t s = 0u; s < sp.inner_saddle_count; ++s) {
    const uint32_t c0 = sp.inner_saddle_local_cols[s];
    for (uint32_t dy = 0u; dy < 2u; ++dy) {
      for (uint32_t dx = 0u; dx < 2u; ++dx) {
        const uint32_t idx = (sp.saddle_local_row + dy) * sp.active_cols + (c0 + dx);
        occupied[idx] = true;
        const uint8_t quad = static_cast<uint8_t>(dy * 2u + dx);
        m.slots[idx] = {CellRole::kSaddle, quad, static_cast<uint16_t>(s)};
      }
    }
  }

  uint16_t free_list[kMaxModCellsPerStrip] = {};
  uint32_t free_cnt = 0u;
  for (uint32_t idx = 0u; idx < sp.strip_active_cells; ++idx) {
    if (!occupied[idx]) {
      free_list[free_cnt++] = static_cast<uint16_t>(idx);
    }
  }

  // 3. Select 72 evenly spaced header cells across free_cnt (2610 on DENSE -> exact v1.0 indices!)
  bool used_free[kMaxModCellsPerStrip] = {};
  for (uint32_t h = 0u; h < kHeaderCellsPerStrip; ++h) {
    uint32_t pos = (h * free_cnt + 18u) / kHeaderCellsPerStrip;
    while (pos < free_cnt && used_free[pos]) ++pos;
    used_free[pos] = true;
    const uint16_t cell_idx = free_list[pos];
    m.header_cells[h] = cell_idx;
    m.slots[cell_idx] = {CellRole::kHeader, 0u, static_cast<uint16_t>(h)};
  }

  uint16_t rem_list[kMaxModCellsPerStrip] = {};
  uint32_t rem_cnt = 0u;
  for (uint32_t i = 0u; i < free_cnt; ++i) {
    if (!used_free[i]) {
      rem_list[rem_cnt++] = free_list[i];
    }
  }

  bool is_pilot[kMaxModCellsPerStrip] = {};
  for (uint32_t p = 0u; p < sp.pilot_cells_per_strip; ++p) {
    uint32_t pos = (p * rem_cnt + 2u) / sp.pilot_cells_per_strip;
    while (pos < rem_cnt && is_pilot[pos]) ++pos;
    is_pilot[pos] = true;
    const uint16_t cell_idx = rem_list[pos];
    m.pilot_cells[p] = cell_idx;
    m.slots[cell_idx] = {CellRole::kPilot, 0u, static_cast<uint16_t>(p)};
  }

  uint32_t d_ord = 0u;
  for (uint32_t i = 0u; i < rem_cnt; ++i) {
    if (!is_pilot[i]) {
      const uint16_t cell_idx = rem_list[i];
      m.data_cells[d_ord] = cell_idx;
      m.slots[cell_idx] = {CellRole::kData, 0u, static_cast<uint16_t>(d_ord)};
      ++d_ord;
    }
  }
  return m;
}

consteval std::array<StripCellMap, kNumGrids> build_all_strip_cell_maps() noexcept {
  return {{
      build_strip_cell_map_for_spec(kGridSpecs[0]),
      build_strip_cell_map_for_spec(kGridSpecs[1]),
      build_strip_cell_map_for_spec(kGridSpecs[2]),
      build_strip_cell_map_for_spec(kGridSpecs[3]),
  }};
}

static constexpr std::array<StripCellMap, kNumGrids> kStripCellMaps = build_all_strip_cell_maps();

static_assert(kStripCellMaps[0].data_cells[2047] < kGridSpecs[0].strip_active_cells, "COARSE 2048 data cells verified");
static_assert(kStripCellMaps[1].data_cells[2047] < kGridSpecs[1].strip_active_cells, "WIDE 2048 data cells verified");
static_assert(kStripCellMaps[2].data_cells[2047] < kGridSpecs[2].strip_active_cells, "MED 2048 data cells verified");
static_assert(kStripCellMaps[3].data_cells[2047] < kGridSpecs[3].strip_active_cells, "DENSE 2048 data cells verified");

consteval std::array<uint32_t, 256> build_crc32c_table() noexcept {
  std::array<uint32_t, 256> t{};
  for (uint32_t i = 0u; i < 256u; ++i) {
    uint32_t c = i;
    for (int k = 0; k < 8; ++k) {
      c = (c & 1u) ? (0x82F63B78u ^ (c >> 1u)) : (c >> 1u);
    }
    t[i] = c;
  }
  return t;
}

static constexpr std::array<uint32_t, 256> kCrc32cTable = build_crc32c_table();

static constexpr uint32_t kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

[[maybe_unused]] static inline uint32_t rotr32(uint32_t x, uint32_t n) noexcept {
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

} // namespace

const uint8_t *srgb_lut_q12() noexcept {
  return kSrgbFromQ12.data();
}

const int16_t *nominal_srgb_to_centered_q12_lut() noexcept {
  return kNominalSrgbCenteredQ12.data();
}

const GridSpec &grid_spec(uint32_t concrete_grid) noexcept {
  return kGridSpecs[grid_enum_to_index(concrete_grid)];
}

const StripCellMap &strip_cell_map(uint32_t concrete_grid) noexcept {
  return kStripCellMaps[grid_enum_to_index(concrete_grid)];
}

const int8_t (&walsh_basis_8x8() noexcept)[64][64] {
  return kWalshBasis.w;
}

uint16_t crc12_koopman24(uint32_t data24) noexcept {
  uint32_t crc = 0xFFFu;
  for (int b = 23; b >= 0; --b) {
    const uint32_t bit = (data24 >> static_cast<uint32_t>(b)) & 1u;
    const uint32_t msb = (crc >> 11u) & 1u;
    crc = ((crc << 1u) & 0xFFFu) ^ ((bit ^ msb) ? 0x80Fu : 0u);
  }
  return static_cast<uint16_t>(crc & 0xFFFu);
}

bobcat_isa_t map_backend_to_bobcat(airgap_backend_t backend) noexcept {
  switch (backend) {
    case AIRGAP_BACKEND_SCALAR:       return BOBCAT_ISA_SCALAR;
    case AIRGAP_BACKEND_AVX2:         return BOBCAT_ISA_AVX2;
    case AIRGAP_BACKEND_AVX512BW:     return BOBCAT_ISA_AUTO;
    case AIRGAP_BACKEND_NEON:         return BOBCAT_ISA_NEON;
    case AIRGAP_BACKEND_WASM_SIMD128: return BOBCAT_ISA_WASM_SIMD128;
    default:                          return BOBCAT_ISA_AUTO;
  }
}

caracal_backend_t map_backend_to_caracal(airgap_backend_t backend) noexcept {
  switch (backend) {
    case AIRGAP_BACKEND_SCALAR:       return CARACAL_SCALAR;
    case AIRGAP_BACKEND_AVX2:         return CARACAL_AVX2;
    case AIRGAP_BACKEND_AVX512BW:     return CARACAL_AVX512BW;
    case AIRGAP_BACKEND_NEON:         return CARACAL_NEON;
    case AIRGAP_BACKEND_WASM_SIMD128: return CARACAL_WASM_SIMD128;
    default:                          return CARACAL_AUTO;
  }
}

bool validate_config(const airgap_config_t *cfg) noexcept {
  if (cfg == nullptr) return false;
  if (cfg->abi_version != AIRGAP_ABI_VERSION || cfg->struct_size != sizeof(airgap_config_t)) {
    return false;
  }
  if (cfg->preset > AIRGAP_PRESET_CONTINUOUS) return false;
  if (cfg->grid > AIRGAP_GRID_DENSE_208X120) return false;
  if ((cfg->flags & ~(static_cast<uint32_t>(AIRGAP_FLAG_ENABLE_BEACON_RX) |
                      static_cast<uint32_t>(AIRGAP_FLAG_ADAPTIVE_STREAM) |
                      static_cast<uint32_t>(AIRGAP_FLAG_CONTINUOUS_FAR))) != 0u) {
    return false;
  }
  if (cfg->backend > AIRGAP_BACKEND_WASM_SIMD128) return false;
  if (cfg->canvas_width != AIRGAP_DEFAULT_WIDTH || cfg->canvas_height != AIRGAP_DEFAULT_HEIGHT) {
    return false;
  }
  if (cfg->max_camera_width < 320u || cfg->max_camera_width > 4096u ||
      cfg->max_camera_height < 240u || cfg->max_camera_height > 4096u) {
    return false;
  }
  if (cfg->max_transfer_bytes == 0u || cfg->max_transfer_bytes > AIRGAP_MAX_TRANSFER_BYTES) {
    return false;
  }
  if (!std::isfinite(cfg->modulation_depth) ||
      !(cfg->modulation_depth >= 0.10 && cfg->modulation_depth <= 0.46)) {
    return false;
  }
  return true;
}

void synthesize_cell_rgb_delta_q12(
    uint32_t preset,
    uint32_t sub,
    uint32_t symbol_bits,
    double depth_scale,
    int16_t out_dr[64],
    int16_t out_dg[64],
    int16_t out_db[64]) noexcept {
  const auto &W = walsh_basis_8x8();
  const int32_t scale_q10 = static_cast<int32_t>(depth_scale * 1024.0 + 0.5);

  if (preset == AIRGAP_PRESET_SAFE) {
    const int32_t amp_y = (468 * scale_q10) >> 10;
    for (uint32_t px = 0u; px < 64u; ++px) {
      int32_t dy = 0;
      for (uint32_t m = 0u; m < 4u; ++m) {
        const int32_t bsign = ((symbol_bits >> (3u - m)) & 1u) ? -1 : +1;
        const uint8_t widx = kCoreWalshIdx[sub][m];
        dy += bsign * ((amp_y * kPreEmphCoreQ10[m]) >> 10) * static_cast<int32_t>(W[widx][px]);
      }
      const int16_t v = static_cast<int16_t>(dy);
      out_dr[px] = v;
      out_dg[px] = v;
      out_db[px] = v;
    }
    return;
  }

  if (preset == AIRGAP_PRESET_TURBO) {
    const uint32_t s2 = sub & 1u;
    const int32_t amp_y = (180 * scale_q10) >> 10;
    const int32_t amp_c = (172 * scale_q10) >> 10;
    for (uint32_t px = 0u; px < 64u; ++px) {
      int32_t dy = 0, dco = 0, dcg = 0;
      for (uint32_t m = 0u; m < 6u; ++m) {
        const int32_t sy = ((symbol_bits >> (15u - m)) & 1u) ? -1 : +1;
        const uint8_t wy_idx = kTurbo6WalshIdx[s2][m];
        dy += sy * ((amp_y * kPreEmphTurbo6Q10[m]) >> 10) * static_cast<int32_t>(W[wy_idx][px]);
      }
      for (uint32_t m = 0u; m < 5u; ++m) {
        const int32_t sco = ((symbol_bits >> (9u - m)) & 1u) ? -1 : +1;
        const int32_t scg = ((symbol_bits >> (4u - m)) & 1u) ? -1 : +1;
        const uint8_t wc_idx = kTurbo6WalshIdx[s2][m];
        dco += sco * ((amp_c * kPreEmphTurbo6Q10[m]) >> 10) * static_cast<int32_t>(W[wc_idx][px]);
        dcg += scg * ((amp_c * kPreEmphTurbo6Q10[m]) >> 10) * static_cast<int32_t>(W[wc_idx][px]);
      }
      const int32_t t = dy - (dcg >> 1);
      const int32_t dg = dcg + t;
      const int32_t db = t - (dco >> 1);
      const int32_t dr = db + dco;
      out_dr[px] = static_cast<int16_t>(dr);
      out_dg[px] = static_cast<int16_t>(dg);
      out_db[px] = static_cast<int16_t>(db);
    }
    return;
  }

  const uint32_t s2 = sub & 1u;
  const int32_t amp_y = (262 * scale_q10) >> 10;
  const int32_t amp_c = (294 * scale_q10) >> 10;
  for (uint32_t px = 0u; px < 64u; ++px) {
    int32_t dy = 0, dco = 0, dcg = 0;
    for (uint32_t m = 0u; m < 4u; ++m) {
      const int32_t sy = ((symbol_bits >> (7u - m)) & 1u) ? -1 : +1;
      const uint8_t wc = kCoreWalshIdx[s2][m];
      dy += sy * ((amp_y * kPreEmphCoreQ10[m]) >> 10) * static_cast<int32_t>(W[wc][px]);
    }
    for (uint32_t m = 0u; m < 2u; ++m) {
      const int32_t sco = ((symbol_bits >> (3u - m)) & 1u) ? -1 : +1;
      const int32_t scg = ((symbol_bits >> (1u - m)) & 1u) ? -1 : +1;
      const uint8_t wc = kCoreWalshIdx[s2][m];
      dco += sco * ((amp_c * kPreEmphChromaQ10[m]) >> 10) * static_cast<int32_t>(W[wc][px]);
      dcg += scg * ((amp_c * kPreEmphChromaQ10[m]) >> 10) * static_cast<int32_t>(W[wc][px]);
    }
    const int32_t t = dy - (dcg >> 1);
    const int32_t dg = dcg + t;
    const int32_t db = t - (dco >> 1);
    const int32_t dr = db + dco;
    out_dr[px] = static_cast<int16_t>(dr);
    out_dg[px] = static_cast<int16_t>(dg);
    out_db[px] = static_cast<int16_t>(db);
  }
}

} // namespace airgap::internal

extern "C" {

uint32_t airgap_abi_version(void) {
  return AIRGAP_ABI_VERSION;
}

const char *airgap_version_string(void) {
  return "3.0.0";
}

const char *airgap_status_string(airgap_status_t status) {
  switch (status) {
    case AIRGAP_OK:                      return "ok";
    case AIRGAP_NEED_MORE:               return "need more strips";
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

void airgap_config_init(airgap_config_t *cfg) {
  if (cfg == nullptr) return;
  std::memset(cfg, 0, sizeof(*cfg));
  cfg->abi_version = AIRGAP_ABI_VERSION;
  cfg->struct_size = sizeof(airgap_config_t);
  cfg->preset = AIRGAP_PRESET_CONTINUOUS;
  cfg->backend = AIRGAP_BACKEND_AUTO;
  cfg->canvas_width = AIRGAP_DEFAULT_WIDTH;
  cfg->canvas_height = AIRGAP_DEFAULT_HEIGHT;
  cfg->max_camera_width = 1920u;
  cfg->max_camera_height = 1080u;
  cfg->max_transfer_bytes = 1048576u;
  cfg->session_seed = 0x50555252u;
  cfg->session_epoch = 0u;
  cfg->grid = AIRGAP_GRID_AUTO;
  cfg->flags = AIRGAP_FLAG_NONE;
  cfg->modulation_depth = 0.40;
}

airgap_status_t airgap_preset_info(uint32_t preset, airgap_preset_info_t *out) {
  if (out == nullptr) return AIRGAP_ERR_INVALID_ARG;
  const uint32_t default_grid = airgap::internal::resolve_concrete_grid(AIRGAP_GRID_AUTO, preset);
  const auto &gsp = airgap::internal::grid_spec(default_grid);
  airgap_preset_info_t info{};
  info.preset = preset;
  info.strip_count = gsp.strip_count;
  switch (preset) {
    case AIRGAP_PRESET_SAFE:
      info.phase_count = 3u;
      info.bits_per_cell = 4u;
      info.strip_payload_bytes = airgap::internal::kSafePayloadBytes;
      info.frame_payload_bytes = airgap::internal::kSafePayloadBytes * info.strip_count;
      info.inner_wire_bits = 8192u;
      info.inner_data_bytes = 512u;
      break;
    case AIRGAP_PRESET_BALANCED:
      info.phase_count = 2u;
      info.bits_per_cell = 8u;
      info.strip_payload_bytes = airgap::internal::kBalancedPayloadBytes;
      info.frame_payload_bytes = airgap::internal::kBalancedPayloadBytes * info.strip_count;
      info.inner_wire_bits = 16384u;
      info.inner_data_bytes = 1592u;
      break;
    case AIRGAP_PRESET_TURBO:
      info.phase_count = 2u;
      info.bits_per_cell = 16u;
      info.strip_payload_bytes = airgap::internal::kTurboPayloadBytes;
      info.frame_payload_bytes = airgap::internal::kTurboPayloadBytes * info.strip_count;
      info.inner_wire_bits = 32640u;
      info.inner_data_bytes = 3568u;
      break;
    case AIRGAP_PRESET_NAIVE_CONTROL:
      info.phase_count = 1u;
      info.bits_per_cell = 8u;
      info.strip_payload_bytes = airgap::internal::kBalancedPayloadBytes;
      info.frame_payload_bytes = airgap::internal::kBalancedPayloadBytes * info.strip_count;
      info.inner_wire_bits = 16384u;
      info.inner_data_bytes = 1592u;
      break;
    case AIRGAP_PRESET_CONTINUOUS:
      info.phase_count = 2u;
      info.bits_per_cell = 618u;         /* 2 (S-1) + 56 (S0) + 112 (S1) + 448 (S2) coded bits per 64x64 tile */
      info.strip_count = 1069u;          /* 1,069 independent TPC(16,11,4)^2 micro-packets per refresh */
      info.strip_payload_bytes = 8u;     /* 8 B base TPC(16,11,4)^2 micro-packet payload */
      info.frame_payload_bytes = 8552u;  /* 1,069 TPC(16,11,4)^2 micro-packets x 8 B per refresh */
      info.inner_wire_bits = 239456u;    /* 1,069 x 224 coded wire bits per refresh */
      info.inner_data_bytes = 8552u;
      break;
    default:
      return AIRGAP_ERR_INVALID_ARG;
  }
  *out = info;
  return AIRGAP_OK;
}

airgap_status_t airgap_grid_info(uint32_t grid, airgap_grid_info_t *out) {
  if (out == nullptr || grid < AIRGAP_GRID_COARSE_69X40 || grid > AIRGAP_GRID_DENSE_208X120) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  const auto &sp = airgap::internal::grid_spec(grid);
  airgap_grid_info_t info{};
  info.grid = sp.grid_enum;
  info.cell_pixels = sp.cell_px;
  info.grid_cols = sp.grid_cols;
  info.grid_rows = sp.grid_rows;
  info.strip_count = sp.strip_count;
  info.strip_cell_rows = sp.strip_rows;
  info.anchor_pixels = sp.anchor_px;
  info.data_cells_per_strip = airgap::internal::kDataCellsPerStrip;
  *out = info;
  return AIRGAP_OK;
}

airgap_status_t airgap_sha256(const void *data, size_t bytes, uint8_t out_digest[32]) {
  if (out_digest == nullptr || (bytes > 0u && data == nullptr)) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  uint32_t state[8] = {
      0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
      0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
  };
  const auto *ptr = static_cast<const uint8_t *>(data);
  size_t off = 0u;
  while (off + 64u <= bytes) {
    airgap::internal::sha256_transform(state, ptr + off);
    off += 64u;
  }
  uint8_t tail[128] = {};
  const size_t rem = bytes - off;
  if (rem > 0u) {
    std::memcpy(tail, ptr + off, rem);
  }
  tail[rem] = 0x80u;
  const size_t pad_blocks = (rem < 56u) ? 1u : 2u;
  const uint64_t bit_len = static_cast<uint64_t>(bytes) * 8ULL;
  uint8_t *len_dst = tail + pad_blocks * 64u - 8u;
  for (int i = 0; i < 8; ++i) {
    len_dst[i] = static_cast<uint8_t>((bit_len >> ((7 - i) * 8)) & 0xFFu);
  }
  airgap::internal::sha256_transform(state, tail);
  if (pad_blocks == 2u) {
    airgap::internal::sha256_transform(state, tail + 64u);
  }
  for (uint32_t i = 0u; i < 8u; ++i) {
    out_digest[i * 4u + 0u] = static_cast<uint8_t>((state[i] >> 24u) & 0xFFu);
    out_digest[i * 4u + 1u] = static_cast<uint8_t>((state[i] >> 16u) & 0xFFu);
    out_digest[i * 4u + 2u] = static_cast<uint8_t>((state[i] >> 8u) & 0xFFu);
    out_digest[i * 4u + 3u] = static_cast<uint8_t>(state[i] & 0xFFu);
  }
  return AIRGAP_OK;
}

uint32_t airgap_crc32c(uint32_t seed, const void *data, size_t bytes) {
  if (data == nullptr || bytes == 0u) return seed;
  uint32_t crc = ~seed;
  const auto *p = static_cast<const uint8_t *>(data);
  for (size_t i = 0u; i < bytes; ++i) {
    crc = airgap::internal::kCrc32cTable[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8u);
  }
  return ~crc;
}

uint8_t airgap_srgb_encode_q12(int32_t linear_q12) {
  if (linear_q12 <= 0) return 0u;
  if (linear_q12 >= 4095) return 255u;
  return airgap::internal::srgb_lut_q12()[linear_q12];
}

airgap_status_t airgap_fwht8x8_q12(
    int backend, const int16_t in_q12[64], int16_t out_walsh[64]) {
  if (in_q12 == nullptr || out_walsh == nullptr) return AIRGAP_ERR_INVALID_ARG;
  const auto *kt = airgap::kernels::get_kernel_table(backend);
  if (kt == nullptr) return AIRGAP_ERR_UNSUPPORTED_BACKEND;
  kt->fwht8x8_q12(in_q12, out_walsh);
  return AIRGAP_OK;
}

airgap_status_t airgap_mrc_accumulate_i16(
    int backend, int16_t *accum, const int16_t *obs,
    const uint8_t *glare_erasure_mask, size_t count) {
  if (count > 0u) {
    if (accum == nullptr || obs == nullptr || count > SIZE_MAX / sizeof(int16_t)) {
      return AIRGAP_ERR_INVALID_ARG;
    }
    const size_t byte_span = count * sizeof(int16_t);
    const size_t mask_bytes = (count + 7u) >> 3u;
    if (airgap::internal::spans_overlap(accum, byte_span, obs, byte_span) ||
        (glare_erasure_mask != nullptr &&
         airgap::internal::spans_overlap(accum, byte_span, glare_erasure_mask, mask_bytes))) {
      return AIRGAP_ERR_INVALID_ARG;
    }
  } else if (accum != nullptr && accum == obs) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  const auto *kt = airgap::kernels::get_kernel_table(backend);
  if (kt == nullptr) return AIRGAP_ERR_UNSUPPORTED_BACKEND;
  if (count > 0u) {
    kt->mrc_accumulate_i16(accum, obs, glare_erasure_mask, count);
  }
  return AIRGAP_OK;
}

// Zero-allocation high-contrast 2-tag CARACAL_FAR return beacon renderer (< 8 KiB stack!)
airgap_status_t airgap_beacon_render(
    const airgap_beacon_state_t *beacon,
    uint32_t pixfmt,
    uint32_t width,
    uint32_t height,
    void *pixels_out,
    size_t stride_bytes,
    size_t buffer_bytes) {
  if (beacon == nullptr || pixels_out == nullptr) return AIRGAP_ERR_INVALID_ARG;
  if (beacon->recommended_grid < AIRGAP_GRID_COARSE_69X40 ||
      beacon->recommended_grid > AIRGAP_GRID_DENSE_208X120 ||
      beacon->recommended_preset > AIRGAP_PRESET_TURBO) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (width < 180u || height < 96u) return AIRGAP_ERR_INVALID_ARG;
  size_t req = 0u;
  if (!airgap::internal::validate_image_extent(pixfmt, width, height, stride_bytes, &req)) {
    return AIRGAP_ERR_INVALID_ARG;
  }
  if (buffer_bytes < req) return AIRGAP_ERR_BUFFER_TOO_SMALL;

  const uint16_t fb16 = airgap::internal::pack_beacon_feedback16(
      beacon->recommended_grid,
      beacon->recommended_preset,
      beacon->rx_locked != 0u,
      beacon->ack_done != 0u,
      beacon->sha256_tag);
  const uint32_t crc4 = airgap::internal::crc4_itu16(fb16);
  const uint32_t pkt20 = (crc4 << 16u) | static_cast<uint32_t>(fb16);
  const int32_t tag_ids[2] = {
      airgap::internal::kBeaconLoBaseId + static_cast<int32_t>(pkt20 & 0x3FFu),
      airgap::internal::kBeaconHiBaseId + static_cast<int32_t>((pkt20 >> 10u) & 0x3FFu),
  };

  // Canonical 60x60 (= 30 half-modules * 2 px) exact binary CARACAL_FAR bitmaps: 2 * 3600 = 7200 B stack!
  uint8_t tag60[2][60u * 60u];
  for (int t = 0; t < 2; ++t) {
    caracal_render_options_t ro{};
    caracal_render_options_init(&ro);
    ro.profile = CARACAL_FAR;
    ro.id = tag_ids[t];
    ro.pixels = 60;
    ro.black = 10u;
    ro.white = 242u;
    ro.quiet = 0.125;
    if (caracal_render_gray(&ro, tag60[t], 60, sizeof(tag60[t])) != CARACAL_OK) {
      return AIRGAP_ERR_INTERNAL;
    }
  }

  // Fill background (crisp light-neutral 242 white quiet surround; subtle emerald border tint when ack_done)
  auto *fb = static_cast<uint8_t *>(pixels_out);
  const ptrdiff_t st = static_cast<ptrdiff_t>(stride_bytes);
  const uint8_t bg_r = (beacon->ack_done != 0u) ? 228u : 242u;
  const uint8_t bg_g = 242u;
  const uint8_t bg_b = (beacon->ack_done != 0u) ? 234u : 242u;
  for (uint32_t y = 0u; y < height; ++y) {
    uint8_t *row = fb + static_cast<ptrdiff_t>(y) * st;
    for (uint32_t x = 0u; x < width; ++x) {
      airgap::internal::write_pixel_any(row, x, pixfmt, bg_r, bg_g, bg_b);
    }
  }

  // Place two large side-by-side square CARACAL_FAR markers with generous separation
  const uint32_t max_side_w = static_cast<uint32_t>((static_cast<uint64_t>(width) * 42ULL) / 100ULL);
  const uint32_t max_side_h = static_cast<uint32_t>((static_cast<uint64_t>(height) * 86ULL) / 100ULL);
  uint32_t side = (max_side_w < max_side_h) ? max_side_w : max_side_h;
  if (side < 60u) side = 60u;

  const uint32_t gap = (width - 2u * side) / 3u;
  const uint32_t x0[2] = {gap, width - gap - side};
  const uint32_t y0 = (height - side) / 2u;

  for (int t = 0; t < 2; ++t) {
    for (uint32_t dy = 0u; dy < side; ++dy) {
      const uint32_t sy = static_cast<uint32_t>((static_cast<uint64_t>(dy) * 60ULL) / side);
      uint8_t *row = fb + static_cast<ptrdiff_t>(y0 + dy) * st;
      for (uint32_t dx = 0u; dx < side; ++dx) {
        const uint32_t sx = static_cast<uint32_t>((static_cast<uint64_t>(dx) * 60ULL) / side);
        const uint8_t v = tag60[t][sy * 60u + sx];
        airgap::internal::write_pixel_any(row, x0[t] + dx, pixfmt, v, v, v);
      }
    }
  }
  return AIRGAP_OK;
}

} // extern "C"
