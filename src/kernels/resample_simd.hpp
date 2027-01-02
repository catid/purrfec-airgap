// SPDX-License-Identifier: BSD-3-Clause
// Included only by the per-ISA translation units, after their intrinsic headers.
#pragma once
namespace airgap::kernels {
namespace {

#if defined(__GNUC__) || defined(__clang__)
#if defined(AIRGAP_HAS_AVX512BW)
constexpr unsigned kLanes = 16;
#elif defined(AIRGAP_HAS_AVX2)
constexpr unsigned kLanes = 8;
#else
constexpr unsigned kLanes = 4;
#endif
using Lanes = int32_t __attribute__((vector_size(kLanes * 4)));

// The Q8 clamp leaves a complete horizontal pair even at the last column.
// At the 8192 camera limit all pixel offsets fit signed gather indices.
static inline Lanes sample_row(const uint16_t *p, Lanes offset, Lanes fx) noexcept {
#if defined(AIRGAP_HAS_AVX512BW)
  const auto pair = _mm512_mask_i32gather_epi32(_mm512_setzero_si512(), 0xffff, (__m512i)offset, p, 2);
  return (Lanes)_mm512_madd_epi16(pair, (__m512i)((fx << 16) | (256 - fx)));
#elif defined(AIRGAP_HAS_AVX2)
  const auto pair = _mm256_i32gather_epi32(reinterpret_cast<const int *>(p), (__m256i)offset, 2);
  return (Lanes)_mm256_madd_epi16(pair, (__m256i)((fx << 16) | (256 - fx)));
#else
  Lanes left{}, right{};
  for (unsigned i = 0; i < kLanes; ++i) {
    left[i] = p[offset[i]];
    right[i] = p[offset[i] + 1];
  }
  return (left << 8) + (right - left) * fx;
#endif
}

template<bool Fine>
static uint32_t resample_simd(
    const uint16_t *pixels, uint32_t w, uint32_t h, const int32_t uv[8],
    int32_t mid, int32_t gain, int32_t glare, const uint8_t cx[56], const uint8_t cy[56],
    int8_t q[224], int16_t *dpw) noexcept {
  // Groups of four lanes are either four quadrants of one cell, or four
  // fine taps of one quadrant. Keep the two Q6 roundings separate.
  constexpr unsigned taps = Fine ? 16 : 4;
  Lanes saturated{};
  for (unsigned base = 0; base < 56 * taps; base += kLanes) {
    Lanes x{}, y{};
    if constexpr (kLanes == 4) {
      // A 128-bit batch always shares one cell. Broadcast its origin
      // once, avoiding four independent coordinate loads on NEON.
      const int ox = cx[base / taps] * 8, oy = cy[base / taps] * 8;
      if constexpr (Fine) {
        const int quadrant = int(base / 4 % 4);
        x = Lanes{1, 3, 1, 3} + (ox + 4 * (quadrant % 2));
        y = Lanes{1, 1, 3, 3} + (oy + 4 * (quadrant / 2));
      } else {
        x = Lanes{2, 6, 2, 6} + ox;
        y = Lanes{2, 2, 6, 6} + oy;
      }
    } else {
      for (unsigned i = 0; i < kLanes; ++i) {
        const unsigned c = (base + i) / taps;
        const unsigned quadrant = ((base + i) % taps) / (taps / 4);
        x[i] = cx[c] * 8 + (quadrant % 2) * 4 + (Fine ? 1 + 2 * (i % 2) : 2);
        y[i] = cy[c] * 8 + (quadrant / 2) * 4 + (Fine ? 1 + 2 * ((i / 2) % 2) : 2);
      }
    }
    const auto coord = [&](const int32_t *p, int dim) {
      const Lanes top = p[0] + (((p[2] - p[0]) * x + 32) >> 6);
      const Lanes bot = p[4] + (((p[6] - p[4]) * x + 32) >> 6);
      Lanes v = top + (((bot - top) * y + 32) >> 6);
      const int limit = (dim - 1) * 256 - 1;
      v = v < 0 ? 0 : v;
      return v > limit ? limit : v;
    };
    const Lanes u = coord(uv, w), v = coord(uv + 1, h);
    const Lanes offset = (v >> 8) * int(w) + (u >> 8);
    const Lanes a = sample_row(pixels, offset, u & 255);
    const Lanes b = sample_row(pixels + w, offset, u & 255);
    const Lanes raw = ((a << 8) + (b - a) * (v & 255) + 32768) >> 16;
    const Lanes erased = raw >= glare;
    saturated -= erased;
    const Lanes prod = (raw - mid) * gain;
    const Lanes sign = prod >> 31;
    constexpr int shift = Fine ? 12 : 17, limit = Fine ? 2253 : 70;
    Lanes magnitude = (((prod ^ sign) - sign) + (1 << (shift - 1))) >> shift;
    magnitude = magnitude > limit ? limit : magnitude;
    const Lanes value = (magnitude ^ sign) - sign;
    if constexpr (Fine) {
      for (unsigned i = 0; i < kLanes; i += 4) {
        const unsigned c = (base + i) / 16, quadrant = ((base + i) / 4) % 4;
        const unsigned px = cx[c] * 8 + (quadrant % 2) * 4;
        const unsigned py = cy[c] * 8 + (quadrant / 2) * 4;
        const int32_t m[] = {value[i], value[i + 1], value[i + 2], value[i + 3]};
        const bool sat = (erased[i] | erased[i + 1] | erased[i + 2] | erased[i + 3]) != 0;
        store_quadrant(m, sat, q[(base + i) / 4], dpw + py * 64 + px);
      }
    } else {
      for (unsigned i = 0; i < kLanes; ++i)
        q[base + i] = static_cast<int8_t>(erased[i] ? 0 : value[i]);
    }
  }
  uint32_t count = 0;
  for (unsigned i = 0; i < kLanes; ++i) count += saturated[i];
  return Fine ? count : 4 * count;
}
#else
template<bool Fine>
static uint32_t resample_simd(
    const uint16_t *pixels, uint32_t w, uint32_t h, const int32_t uv[8],
    int32_t mid, int32_t gain, int32_t glare, const uint8_t cx[56], const uint8_t cy[56],
    int8_t q[224], int16_t *dpw) noexcept {
  return resample_tile56_q12_common(
      pixels, w, h, uv, mid, gain, glare, cx, cy, q, Fine ? dpw : nullptr);
}
#endif

} // namespace
} // namespace airgap::kernels
