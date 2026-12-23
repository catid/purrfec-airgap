/*
 * purrfec-airgap (AIRGAP_1.0) — Baseline Portable Scalar DSP Kernels & Dispatch
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_kernels.hpp"

namespace airgap::kernels {
namespace {

[[maybe_unused]] static inline int16_t clamp_shift_q9(int16_t x) noexcept {
  int32_t v = static_cast<int32_t>(x);
  if (v > 4088) v = 4088;
  if (v < -4088) v = -4088;
  return static_cast<int16_t>(v >> 3);
}

[[maybe_unused]] static inline void butterfly8_1d(int32_t &x0, int32_t &x1, int32_t &x2, int32_t &x3,
                                                  int32_t &x4, int32_t &x5, int32_t &x6, int32_t &x7) noexcept {
  const int32_t a0 = x0 + x1, a1 = x0 - x1;
  const int32_t a2 = x2 + x3, a3 = x2 - x3;
  const int32_t a4 = x4 + x5, a5 = x4 - x5;
  const int32_t a6 = x6 + x7, a7 = x6 - x7;

  const int32_t b0 = a0 + a2, b1 = a1 + a3, b2 = a0 - a2, b3 = a1 - a3;
  const int32_t b4 = a4 + a6, b5 = a5 + a7, b6 = a4 - a6, b7 = a5 - a7;

  x0 = b0 + b4; x1 = b1 + b5; x2 = b2 + b6; x3 = b3 + b7;
  x4 = b0 - b4; x5 = b1 - b5; x6 = b2 - b6; x7 = b3 - b7;
}

static void fwht8x8_scalar(const int16_t in_q12[64], int16_t out_walsh[64]) noexcept {
  int32_t buf[64];
  for (size_t i = 0; i < 64; ++i) {
    buf[i] = static_cast<int32_t>(clamp_shift_q9(in_q12[i]));
  }
  for (size_t y = 0; y < 8; ++y) {
    int32_t *r = buf + y * 8;
    butterfly8_1d(r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
  }
  for (size_t x = 0; x < 8; ++x) {
    butterfly8_1d(buf[0 * 8 + x], buf[1 * 8 + x], buf[2 * 8 + x], buf[3 * 8 + x],
                  buf[4 * 8 + x], buf[5 * 8 + x], buf[6 * 8 + x], buf[7 * 8 + x]);
  }
  for (size_t i = 0; i < 64; ++i) {
    out_walsh[i] = static_cast<int16_t>(buf[i]);
  }
}

static void fwht8x8_batch_scalar(const int16_t *in_q12, int16_t *out_walsh, size_t cell_count) noexcept {
  for (size_t c = 0; c < cell_count; ++c) {
    fwht8x8_scalar(in_q12 + c * 64, out_walsh + c * 64);
  }
}

static void mrc_accum_scalar(
    int16_t *accum, const int16_t *obs, const uint8_t *glare_erasure_mask, size_t count) noexcept {
  if (glare_erasure_mask == nullptr) {
    for (size_t i = 0; i < count; ++i) {
      int32_t s = static_cast<int32_t>(accum[i]) + static_cast<int32_t>(obs[i]);
      if (s > 32767) s = 32767;
      if (s < -32767) s = -32767;
      accum[i] = static_cast<int16_t>(s);
    }
  } else {
    for (size_t i = 0; i < count; ++i) {
      const uint8_t erased = static_cast<uint8_t>((glare_erasure_mask[i >> 3] >> (7u - (i & 7u))) & 1u);
      const int32_t add = erased ? 0 : static_cast<int32_t>(obs[i]);
      int32_t s = static_cast<int32_t>(accum[i]) + add;
      if (s > 32767) s = 32767;
      if (s < -32767) s = -32767;
      accum[i] = static_cast<int16_t>(s);
    }
  }
}

static const KernelTable kScalarTable = {
    AIRGAP_BACKEND_SCALAR,
    &fwht8x8_scalar,
    &fwht8x8_batch_scalar,
    &mrc_accum_scalar,
};

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
static bool cpu_has_avx2() noexcept {
#if defined(__GNUC__) || defined(__clang__)
  __builtin_cpu_init();
  return __builtin_cpu_supports("avx2") != 0;
#else
  return false;
#endif
}

static bool cpu_has_avx512bw() noexcept {
#if defined(__GNUC__) || defined(__clang__)
  __builtin_cpu_init();
  return (__builtin_cpu_supports("avx512f") != 0) &&
         (__builtin_cpu_supports("avx512bw") != 0) &&
         (__builtin_cpu_supports("avx512vl") != 0);
#else
  return false;
#endif
}
#endif

} // namespace

const KernelTable &table_scalar() noexcept {
  return kScalarTable;
}

uint32_t detect_available_backends() noexcept {
  uint32_t mask = (1u << static_cast<uint32_t>(AIRGAP_BACKEND_SCALAR));
#if defined(AIRGAP_HAS_AVX2)
  if (cpu_has_avx2()) {
    mask |= (1u << static_cast<uint32_t>(AIRGAP_BACKEND_AVX2));
  }
#endif
#if defined(AIRGAP_HAS_AVX512BW)
  if (cpu_has_avx512bw()) {
    mask |= (1u << static_cast<uint32_t>(AIRGAP_BACKEND_AVX512BW));
  }
#endif
#if defined(AIRGAP_HAS_NEON)
  mask |= (1u << static_cast<uint32_t>(AIRGAP_BACKEND_NEON));
#endif
#if defined(AIRGAP_HAS_WASM_SIMD128)
  mask |= (1u << static_cast<uint32_t>(AIRGAP_BACKEND_WASM_SIMD128));
#endif
  return mask;
}

airgap_backend_t resolve_backend(int requested) noexcept {
  const uint32_t avail = detect_available_backends();
  if (requested == static_cast<int>(AIRGAP_BACKEND_AUTO)) {
    const airgap_backend_t order[] = {
        AIRGAP_BACKEND_AVX512BW,
        AIRGAP_BACKEND_AVX2,
        AIRGAP_BACKEND_NEON,
        AIRGAP_BACKEND_WASM_SIMD128,
        AIRGAP_BACKEND_SCALAR,
    };
    for (airgap_backend_t b : order) {
      if ((avail & (1u << static_cast<uint32_t>(b))) != 0u) {
        return b;
      }
    }
    return AIRGAP_BACKEND_SCALAR;
  }
  if (requested < static_cast<int>(AIRGAP_BACKEND_SCALAR) ||
      requested > static_cast<int>(AIRGAP_BACKEND_WASM_SIMD128)) {
    return AIRGAP_BACKEND_AUTO;
  }
  if ((avail & (1u << static_cast<uint32_t>(requested))) == 0u) {
    return AIRGAP_BACKEND_AUTO;
  }
  return static_cast<airgap_backend_t>(requested);
}

const KernelTable *get_kernel_table(int requested) noexcept {
  const airgap_backend_t active = resolve_backend(requested);
  if (active == AIRGAP_BACKEND_AUTO) {
    return nullptr;
  }
  switch (active) {
    case AIRGAP_BACKEND_SCALAR:
      return &table_scalar();
#if defined(AIRGAP_HAS_AVX2)
    case AIRGAP_BACKEND_AVX2:
      return &table_avx2();
#endif
#if defined(AIRGAP_HAS_AVX512BW)
    case AIRGAP_BACKEND_AVX512BW:
      return &table_avx512bw();
#endif
#if defined(AIRGAP_HAS_NEON)
    case AIRGAP_BACKEND_NEON:
      return &table_neon();
#endif
#if defined(AIRGAP_HAS_WASM_SIMD128)
    case AIRGAP_BACKEND_WASM_SIMD128:
      return &table_wasm_simd128();
#endif
    default:
      return nullptr;
  }
}

} // namespace airgap::kernels
