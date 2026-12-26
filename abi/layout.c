/*
 * purrfec-airgap (AIRGAP_1.0) — Strict C99 ABI & Zero-Padding Verification TU
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap/airgap.h"

int airgap_abi_layout_anchor(void);
int airgap_abi_layout_anchor(void) {
  return (int)(sizeof(airgap_config_t) +
               sizeof(airgap_preset_info_t) +
               sizeof(airgap_grid_info_t) +
               sizeof(airgap_manifest_t) +
               sizeof(airgap_frame_stats_t) +
               sizeof(airgap_beacon_state_t) +
               sizeof(airgap_sender_feedback_result_t) +
               sizeof(airgap_receiver_diagnostics_t));
}
