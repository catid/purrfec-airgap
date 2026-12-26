/*
 * purrfec-airgap (AIRGAP_4.0) — Internal Per-ISA Kernel Dispatch Table
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_KERNELS_HPP
#define PURRFEC_AIRGAP_KERNELS_HPP

#include "airgap/airgap.h"
#include <cstddef>
#include <cstdint>

namespace airgap::kernels {

using DpwTree64Fn = void (*)(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept;
using DpwTree64BatchFn = void (*)(const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept;
using PyrDown2xQ12Fn = void (*)(
    const uint16_t *src, uint32_t src_w, uint16_t *dst, uint32_t dst_w, uint32_t dst_h) noexcept;
using ResampleTile56Q12Fn = uint32_t (*)(
    const uint16_t *lin_q12, uint32_t w, uint32_t h, const int32_t uv_corners_q8[8],
    int32_t mid_q12, int32_t inv_amp_q10, int32_t glare_q12,
    const uint8_t cell_cx[56], const uint8_t cell_cy[56],
    int8_t out_q4_q5[224], int16_t *out_dpw4096) noexcept;
using V4Polar16DecodeFn = uint32_t (*)(
    void *polar_ws, uint8_t profile_id, const int16_t *rx_llr_phys, uint32_t list_L,
    uint8_t out_cands[8][38]) noexcept;

struct KernelTable {
  airgap_backend_t backend;
  DpwTree64Fn dpw_tree64_q12;
  DpwTree64BatchFn dpw_tree64_batch_q12;
  PyrDown2xQ12Fn pyr_downsample_2x_q12;
  ResampleTile56Q12Fn resample_tile56_q12;
  V4Polar16DecodeFn v4_polar16_decode;
};

const KernelTable &table_scalar() noexcept;
#if defined(AIRGAP_HAS_AVX2)
const KernelTable &table_avx2() noexcept;
#endif
#if defined(AIRGAP_HAS_AVX512BW)
const KernelTable &table_avx512bw() noexcept;
#endif
#if defined(AIRGAP_HAS_NEON)
const KernelTable &table_neon() noexcept;
#endif
#if defined(AIRGAP_HAS_WASM_SIMD128)
const KernelTable &table_wasm_simd128() noexcept;
#endif

uint32_t detect_available_backends() noexcept;
airgap_backend_t resolve_backend(int requested) noexcept;
const KernelTable *get_kernel_table(int requested) noexcept;

} // namespace airgap::kernels

#endif /* PURRFEC_AIRGAP_KERNELS_HPP */
