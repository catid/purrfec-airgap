/*
 * purrfec-airgap (AIRGAP_1.0) — Strict C99 ABI & Zero-Padding Verification TU
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap/airgap.h"

typedef char airgap_abi_check_abi_ver_[(AIRGAP_ABI_VERSION == 1u) ? 1 : -1];

#define ABI_SIZE(t,n) typedef char check_##t[(sizeof(airgap_##t##_t) == (n)) ? 1 : -1]
ABI_SIZE(sender_config,56);
ABI_SIZE(receiver_config,40);
ABI_SIZE(frame_meta,16);
ABI_SIZE(frame_stats,144);
ABI_SIZE(image,16+6*sizeof(void *));
ABI_SIZE(target,16+9*sizeof(void *));
#undef ABI_SIZE

int airgap_abi_layout_anchor(void);
int airgap_abi_layout_anchor(void) {
  return (int)(sizeof(airgap_sender_config_t) + sizeof(airgap_receiver_config_t) +
               sizeof(airgap_image_t) + sizeof(airgap_target_t) + sizeof(airgap_frame_meta_t) +
               sizeof(airgap_manifest_t) +
               sizeof(airgap_frame_stats_t) +
               sizeof(airgap_beacon_state_t) +
               sizeof(airgap_sender_feedback_result_t) +
               sizeof(airgap_receiver_diagnostics_t));
}
