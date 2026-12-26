/*
 * purrfec-airgap (AIRGAP_1.0) — Internal Per-ISA Kernel Dispatch Table
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_KERNELS_HPP
#define PURRFEC_AIRGAP_KERNELS_HPP

#include "airgap/airgap.h"
#include <cstddef>
#include <cstdint>

namespace airgap::kernels {

using Fwht8x8Fn = void (*)(const int16_t in_q12[64], int16_t out_walsh[64]) noexcept;
using Fwht8x8BatchFn = void (*)(const int16_t *in_q12, int16_t *out_walsh, size_t cell_count) noexcept;
using MrcAccumFn = void (*)(
    int16_t *accum, const int16_t *obs, const uint8_t *glare_erasure_mask, size_t count) noexcept;
using DpwTree64Fn = void (*)(const int16_t in_q12[4096], int16_t out_modes[4096]) noexcept;
using DpwTree64BatchFn = void (*)(const int16_t *in_q12, int16_t *out_modes, size_t tile_count) noexcept;
using PyrDown2xQ12Fn = void (*)(
    const uint16_t *src, uint32_t src_w, uint16_t *dst, uint32_t dst_w, uint32_t dst_h) noexcept;
using Tpc16SisoGrid256Q5Fn = bool (*)(
    int16_t llr_q5[256], uint8_t out_msg15[15]) noexcept;
using ResampleTile56Q12Fn = uint32_t (*)(
    const uint16_t *lin_q12, uint32_t w, uint32_t h, const int32_t uv_corners_q8[8],
    int32_t mid_q12, int32_t inv_amp_q10, int32_t glare_q12,
    const uint8_t cell_cx[56], const uint8_t cell_cy[56],
    int8_t out_q4_q5[224], int16_t *out_dpw4096) noexcept;

struct KernelTable {
  airgap_backend_t backend;
  Fwht8x8Fn fwht8x8_q12;
  Fwht8x8BatchFn fwht8x8_batch_q12;
  MrcAccumFn mrc_accumulate_i16;
  DpwTree64Fn dpw_tree64_q12;
  DpwTree64BatchFn dpw_tree64_batch_q12;
  PyrDown2xQ12Fn pyr_downsample_2x_q12;
  Tpc16SisoGrid256Q5Fn tpc16_siso_grid256_q5;
  ResampleTile56Q12Fn resample_tile56_q12;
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
