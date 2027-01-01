/*
 * purrfec-airgap (AIRGAP_1.0) — Camera-Artifact-Proof Self-Synchronizing Optical File Transfer
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_H
#define PURRFEC_AIRGAP_H

#include <stddef.h>
#include <stdint.h>

#define AIRGAP_VERSION_MAJOR        1
#define AIRGAP_VERSION_MINOR        1
#define AIRGAP_VERSION_PATCH        0
#define AIRGAP_ABI_VERSION          1u
#define AIRGAP_WORKSPACE_ALIGN      64u

#define AIRGAP_DEFAULT_WIDTH        1664u
#define AIRGAP_DEFAULT_HEIGHT       960u
#define AIRGAP_TILE_PIXELS          64u
#define AIRGAP_TILES_X              26u
#define AIRGAP_TILES_Y              15u
#define AIRGAP_TILES_TOTAL          390u
#define AIRGAP_BULLSEYES_TOTAL      91u
#define AIRGAP_MANIFEST_WIRE_BYTES  64u       /* Packed Block-0 wire manifest size (vs 72 B host struct) */
#define AIRGAP_MAX_FILENAME_BYTES   16u       /* Up to 15 safe ASCII bytes + trailing NUL in airgap_manifest_t */
#define AIRGAP_MAX_TRANSFER_BYTES   33554432u /* Up to 32 MiB single-file transfer */

#if defined(AIRGAP_STATIC)
#  define AIRGAP_API
#elif defined(_WIN32) && defined(AIRGAP_SHARED)
#  if defined(AIRGAP_BUILD)
#    define AIRGAP_API __declspec(dllexport)
#  else
#    define AIRGAP_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define AIRGAP_API __attribute__((visibility("default")))
#else
#  define AIRGAP_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum airgap_status_t {
  AIRGAP_OK                      =  0,
  AIRGAP_NEED_MORE               =  1,
  AIRGAP_COMPLETE                =  2,
  AIRGAP_ERR_INVALID_ARG         = -1,
  AIRGAP_ERR_ABI_MISMATCH        = -2,
  AIRGAP_ERR_BUFFER_TOO_SMALL    = -3,
  AIRGAP_ERR_UNALIGNED_WORKSPACE = -4,
  AIRGAP_ERR_UNSUPPORTED_BACKEND = -5,
  AIRGAP_ERR_CORRUPT_PAYLOAD     = -6,
  AIRGAP_ERR_INTERNAL            = -7
} airgap_status_t;

typedef enum airgap_display_profile_t {
  AIRGAP_DISPLAY_UNIVERSAL     = 0, /* Default: Period-2 H16/B8 S2-Sub1 (28 B/tile, immune to 18 ms VA-LCD smear) */
  AIRGAP_DISPLAY_FAST_IPS_OLED = 1  /* Low-persistence IPS/OLED gear: Dual-H16 S2 (32 B/tile, auto-detected by RX) */
} airgap_display_profile_t;

typedef enum airgap_config_flags_t {
  AIRGAP_FLAG_NONE             = 0u,
  AIRGAP_FLAG_ENABLE_BEACON_RX = 1u << 0 /* Reserve sender camera scratch for airgap_sender_push_beacon */
} airgap_config_flags_t;

typedef enum airgap_backend_t {
  AIRGAP_BACKEND_AUTO         = 0,
  AIRGAP_BACKEND_SCALAR       = 1,
  AIRGAP_BACKEND_AVX2         = 2,
  AIRGAP_BACKEND_AVX512BW     = 3,
  AIRGAP_BACKEND_NEON         = 4,
  AIRGAP_BACKEND_WASM_SIMD128 = 5
} airgap_backend_t;

/* Full-range luma. NV12 uses even dimensions and interleaved UV.
 * NV21 uses VU. I420 stores U in uv_data and V in v_data.
 * Packed formats require empty UV fields. Alpha is ignored on input. */
typedef enum {
  AIRGAP_PIXFMT_GRAY8, AIRGAP_PIXFMT_RGB24, AIRGAP_PIXFMT_BGR24,
  AIRGAP_PIXFMT_RGBA32, AIRGAP_PIXFMT_BGRA32, AIRGAP_PIXFMT_NV12,
  AIRGAP_PIXFMT_NV21, AIRGAP_PIXFMT_I420
} airgap_pixel_format_t;

typedef struct {
  uint32_t format;
  int32_t width, height;
  uint32_t reserved;
  const uint8_t *data;
  size_t stride_bytes;
  const uint8_t *uv_data;
  size_t uv_stride_bytes;
  const uint8_t *v_data;
  size_t v_stride_bytes;
} airgap_image_t;

/* The writable planes are disjoint. Padding after the final row is optional. */
typedef struct {
  uint32_t format;
  int32_t width, height;
  uint32_t reserved;
  uint8_t *data;
  size_t stride_bytes;
  uint8_t *uv_data;
  size_t uv_stride_bytes;
  uint8_t *v_data;
  size_t v_stride_bytes;
  size_t data_bytes, uv_bytes, v_bytes;
} airgap_target_t;

enum { AIRGAP_FRAME_DISCONTINUITY = 1u };
typedef struct {
  uint64_t timestamp_us; /* Informational, zero if unavailable. */
  uint32_t flags, reserved;
} airgap_frame_meta_t;

enum {
  AIRGAP_GUIDANCE_NO_LOCK = 1, AIRGAP_GUIDANCE_TOO_FAR = 2,
  AIRGAP_GUIDANCE_GLARE = 4, AIRGAP_GUIDANCE_CROPPED = 8,
  AIRGAP_GUIDANCE_HOLD_STEADY = 16
};

/* Lock modes reported in airgap_receiver_diagnostics_t::lock_mode */
typedef enum airgap_lock_mode_e {
  AIRGAP_LOCK_NONE      = 0,
  AIRGAP_LOCK_1_ANCHOR  = 1,
  AIRGAP_LOCK_2_ANCHOR  = 2,
  AIRGAP_LOCK_MULTI_ANC = 3,
  AIRGAP_LOCK_BORDER    = 4
} airgap_lock_mode_t;

/* Initialize with the matching config_init function. Camera limits also
 * bound the optional return channel. A zero seed selects automatic mode. */
typedef struct {
  uint32_t abi_version, struct_size, display_profile, backend;
  uint32_t max_camera_width, max_camera_height;
  uint64_t max_transfer_bytes;
  uint32_t session_seed, session_epoch, flags, reserved0;
  double modulation_depth;
} airgap_sender_config_t;

typedef struct {
  uint32_t abi_version, struct_size, session_epoch, backend;
  uint32_t max_camera_width, max_camera_height;
  uint64_t max_transfer_bytes;
  uint32_t session_seed, reserved0;
} airgap_receiver_config_t;

typedef struct airgap_manifest_t {
  uint64_t file_bytes;
  uint32_t total_blocks;
  uint32_t block_bytes;
  uint32_t session_seed;
  uint32_t display_profile;
  uint8_t  sha256[32];
  char     filename[16];
} airgap_manifest_t;

typedef struct airgap_frame_stats_t {
  uint32_t anchors_detected;         /* Visible bullseyes detected on frame (0..91) */
  uint32_t tiles_visible;            /* In-frame unglared 64x64 tiles (0..390) */
  uint32_t units_decoded_this_frame; /* Verified Bobcat inner units decoded this frame */
  uint32_t units_mrc_combined;       /* Units combined across refreshes via temporal Wiener MRC */
  uint32_t units_sic_assisted;       /* Units recovered via cross-shell / temporal Turbo-SIC */
  uint32_t units_mac_rejected;       /* Candidate list paths rejected by 40-bit SipHash-2-4 MAC */
  uint32_t unique_blocks_collected;  /* Unique Wirehair V3 fountain blocks collected */
  uint32_t blocks_needed;            /* Source blocks needed for Wirehair V3 completion */
  uint32_t transfer_complete;        /* 1 when full SHA-256 verified file is ready, else 0 */
  uint32_t detected_display_profile; /* Auto-detected airgap_display_profile_t (0 or 1) */
  double   estimated_blend_alpha;    /* Estimated inter-refresh camera exposure blend [0..0.5] */
  double   estimated_ghost_beta;     /* Estimated display persistence / ghosting weight */
  double   mean_pilot_snr_db;        /* Mean H8 collar pilot SNR (dB) */
  double   measured_px_per_tile;     /* Measured camera pixels per 64x64 display tile */
  double   corners_xy[8];            /* Projected 4 display corners (x0,y0..x3,y3) in camera px */
  uint32_t manifest_ready, guidance_flags;
} airgap_frame_stats_t;

typedef struct airgap_beacon_state_t {
  uint32_t rx_locked;                /* 1 when receiver has active 91-bullseye geometric lock */
  uint32_t ack_done;                 /* 1 when full SHA-256 verified transfer is complete */
  uint32_t detected_display_profile; /* Receiver's latched airgap_display_profile_t */
  uint32_t sha256_tag;               /* 16-bit SHA-256 prefix when ack_done is set (low 16 bits of session_seed while locked, else 0) */
  double   measured_px_per_tile;     /* Latest measured camera pixels per 64x64 display tile */
  double   mean_pilot_snr_db;        /* EMA H8 collar pilot SNR (dB) */
} airgap_beacon_state_t;

typedef struct airgap_sender_feedback_result_t {
  uint32_t beacon_detected;          /* 1 when SipHash-2-4 authenticated return beacon was decoded */
  uint32_t peer_rx_locked;           /* Peer receiver lock bit */
  uint32_t peer_ack_done;            /* Peer receiver DONE bit */
  uint32_t peer_display_profile;     /* Peer receiver reported display_profile */
  uint32_t peer_sha256_tag;          /* Peer receiver 16-bit SHA-256 tag */
  uint32_t transfer_complete;        /* 1 when peer DONE + matching SHA-256 tag + full emission verified */
} airgap_sender_feedback_result_t;

/* Live zero-allocation field diagnostics & rolling-shutter / partial-view telemetry (256 B) */
typedef struct airgap_receiver_diagnostics_s {
  uint32_t corner_mask;              /* 10-bit bullseye screen-region coverage mask (0..9) */
  uint32_t lock_mode;                /* airgap_lock_mode_t (0..4) */
  double   reproj_rms_px;            /* Subpixel homography reprojection RMSE (camera px) */
  uint32_t tiles_total;              /* Total 64x64 display tiles (390) */
  uint32_t tiles_visible;            /* In-frame unglared 64x64 tiles */
  uint32_t tiles_cropped;            /* Off-camera cropped 64x64 tiles */
  uint32_t tiles_glared;             /* Specular-glare erased 64x64 tiles */

  uint32_t hdr_band_mask;            /* Reserved header mask (0 in collar-synchronized mode) */
  uint8_t  hdr_top_ok;               /* 1 if top region H8 collar locked */
  uint8_t  hdr_mid_ok;               /* 1 if middle region H8 collar locked */
  uint8_t  hdr_bot_ok;               /* 1 if bottom region H8 collar locked */
  uint8_t  hdr_phases_valid;         /* Bit 0 = even refresh valid, Bit 1 = odd refresh valid */
  uint32_t hdr_phase0_fseq;          /* Decoded 12-bit cyclic frame_seq for even refresh */
  uint32_t hdr_phase1_fseq;          /* Decoded 12-bit cyclic frame_seq for odd refresh */
  int32_t  fseq_delta;               /* Display frame_seq delta since previous locked camera frame */
  uint32_t active_resample_grid;     /* Active tile resample grid: 64, 32, or 16 */

  double   stair_min_dn;             /* Measured local bullseye dark-ring sRGB DN (0..255) */
  double   stair_max_dn;             /* Measured local bullseye bright-ring sRGB DN (0..255) */
  double   glare_pct;                /* Percentage of visible tiles flagged with specular glare */

  double   band_snr_db[4];           /* 4 copies of the H8 collar pilot SNR estimate (dB) */
  double   level_snr_db[6];          /* Per-shell [S-1, Sfar, S0, S1, S2, 0] SNR (dB) on latest frame */
  uint32_t level_decoded_frame[6];   /* Verified Bobcat inner units decoded per shell [0..4] on latest frame */
  uint32_t level_decoded_total[6];   /* Cumulative verified Bobcat inner units decoded per shell [0..4] */
  uint32_t level_rejected_total[6];  /* Cumulative SipHash-2-4 rejections ([0] = total, [1..5] = S-1..S2) */

  uint32_t registration_us;          /* Native bullseye lattice registration time (us; 0 on WASM) */
  uint32_t resample_dpw_us;          /* Native linearize + tile resample + Haar transform time (us) */
  uint32_t fec_decode_us;            /* Native Bobcat + SipHash-2-4 + Wirehair V3 decode time (us) */
  uint32_t frames_ingested;          /* Total camera frames passed to airgap_receiver_push_frame */
  uint32_t frames_locked;            /* Total camera frames achieving geometric and timing lock */
  uint32_t reserved0;                /* Explicit 8-byte struct tail alignment -> exact 256 B */
} airgap_receiver_diagnostics_t;

typedef struct airgap_sender_t airgap_sender_t;
typedef struct airgap_receiver_t airgap_receiver_t;

/* Strict LP64 & ILP32 C99 compile-time ABI layout verification (0 implicit padding bytes) */
typedef char airgap_abi_check_status_[(sizeof(airgap_status_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_dprof_[(sizeof(airgap_display_profile_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_flags_[(sizeof(airgap_config_flags_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_backend_[(sizeof(airgap_backend_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_pixfmt_[(sizeof(airgap_pixel_format_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_lock_mode_[(sizeof(airgap_lock_mode_t) == 4u) ? 1 : -1];
/* Every field immediately follows its predecessor, including the tail. */
#define AIRGAP_NEXT(T, A, B) (offsetof(T, B) == offsetof(T, A) + sizeof(((T *)0)->A))
typedef char airgap_image_t_layout[(offsetof(airgap_image_t, format) == 0 &&
    AIRGAP_NEXT(airgap_image_t, format, width) &&
    AIRGAP_NEXT(airgap_image_t, width, height) &&
    AIRGAP_NEXT(airgap_image_t, height, reserved) &&
    AIRGAP_NEXT(airgap_image_t, reserved, data) &&
    AIRGAP_NEXT(airgap_image_t, data, stride_bytes) &&
    AIRGAP_NEXT(airgap_image_t, stride_bytes, uv_data) &&
    AIRGAP_NEXT(airgap_image_t, uv_data, uv_stride_bytes) &&
    AIRGAP_NEXT(airgap_image_t, uv_stride_bytes, v_data) &&
    AIRGAP_NEXT(airgap_image_t, v_data, v_stride_bytes) &&
    sizeof(airgap_image_t) == offsetof(airgap_image_t, v_stride_bytes) + sizeof(((airgap_image_t *)0)->v_stride_bytes)) ? 1 : -1];
typedef char airgap_target_t_layout[(offsetof(airgap_target_t, format) == 0 &&
    AIRGAP_NEXT(airgap_target_t, format, width) &&
    AIRGAP_NEXT(airgap_target_t, width, height) &&
    AIRGAP_NEXT(airgap_target_t, height, reserved) &&
    AIRGAP_NEXT(airgap_target_t, reserved, data) &&
    AIRGAP_NEXT(airgap_target_t, data, stride_bytes) &&
    AIRGAP_NEXT(airgap_target_t, stride_bytes, uv_data) &&
    AIRGAP_NEXT(airgap_target_t, uv_data, uv_stride_bytes) &&
    AIRGAP_NEXT(airgap_target_t, uv_stride_bytes, v_data) &&
    AIRGAP_NEXT(airgap_target_t, v_data, v_stride_bytes) &&
    AIRGAP_NEXT(airgap_target_t, v_stride_bytes, data_bytes) &&
    AIRGAP_NEXT(airgap_target_t, data_bytes, uv_bytes) &&
    AIRGAP_NEXT(airgap_target_t, uv_bytes, v_bytes) &&
    sizeof(airgap_target_t) == offsetof(airgap_target_t, v_bytes) + sizeof(((airgap_target_t *)0)->v_bytes)) ? 1 : -1];
typedef char airgap_frame_meta_t_layout[(offsetof(airgap_frame_meta_t, timestamp_us) == 0 &&
    AIRGAP_NEXT(airgap_frame_meta_t, timestamp_us, flags) &&
    AIRGAP_NEXT(airgap_frame_meta_t, flags, reserved) &&
    sizeof(airgap_frame_meta_t) == offsetof(airgap_frame_meta_t, reserved) + sizeof(((airgap_frame_meta_t *)0)->reserved)) ? 1 : -1];
typedef char airgap_sender_config_t_layout[(offsetof(airgap_sender_config_t, abi_version) == 0 &&
    AIRGAP_NEXT(airgap_sender_config_t, abi_version, struct_size) &&
    AIRGAP_NEXT(airgap_sender_config_t, struct_size, display_profile) &&
    AIRGAP_NEXT(airgap_sender_config_t, display_profile, backend) &&
    AIRGAP_NEXT(airgap_sender_config_t, backend, max_camera_width) &&
    AIRGAP_NEXT(airgap_sender_config_t, max_camera_width, max_camera_height) &&
    AIRGAP_NEXT(airgap_sender_config_t, max_camera_height, max_transfer_bytes) &&
    AIRGAP_NEXT(airgap_sender_config_t, max_transfer_bytes, session_seed) &&
    AIRGAP_NEXT(airgap_sender_config_t, session_seed, session_epoch) &&
    AIRGAP_NEXT(airgap_sender_config_t, session_epoch, flags) &&
    AIRGAP_NEXT(airgap_sender_config_t, flags, reserved0) &&
    AIRGAP_NEXT(airgap_sender_config_t, reserved0, modulation_depth) &&
    sizeof(airgap_sender_config_t) == offsetof(airgap_sender_config_t, modulation_depth) + sizeof(((airgap_sender_config_t *)0)->modulation_depth)) ? 1 : -1];
typedef char airgap_receiver_config_t_layout[(offsetof(airgap_receiver_config_t, abi_version) == 0 &&
    AIRGAP_NEXT(airgap_receiver_config_t, abi_version, struct_size) &&
    AIRGAP_NEXT(airgap_receiver_config_t, struct_size, session_epoch) &&
    AIRGAP_NEXT(airgap_receiver_config_t, session_epoch, backend) &&
    AIRGAP_NEXT(airgap_receiver_config_t, backend, max_camera_width) &&
    AIRGAP_NEXT(airgap_receiver_config_t, max_camera_width, max_camera_height) &&
    AIRGAP_NEXT(airgap_receiver_config_t, max_camera_height, max_transfer_bytes) &&
    AIRGAP_NEXT(airgap_receiver_config_t, max_transfer_bytes, session_seed) &&
    AIRGAP_NEXT(airgap_receiver_config_t, session_seed, reserved0) &&
    sizeof(airgap_receiver_config_t) == offsetof(airgap_receiver_config_t, reserved0) + sizeof(((airgap_receiver_config_t *)0)->reserved0)) ? 1 : -1];
typedef char airgap_manifest_t_layout[(offsetof(airgap_manifest_t, file_bytes) == 0 &&
    AIRGAP_NEXT(airgap_manifest_t, file_bytes, total_blocks) &&
    AIRGAP_NEXT(airgap_manifest_t, total_blocks, block_bytes) &&
    AIRGAP_NEXT(airgap_manifest_t, block_bytes, session_seed) &&
    AIRGAP_NEXT(airgap_manifest_t, session_seed, display_profile) &&
    AIRGAP_NEXT(airgap_manifest_t, display_profile, sha256) &&
    AIRGAP_NEXT(airgap_manifest_t, sha256, filename) &&
    sizeof(airgap_manifest_t) == offsetof(airgap_manifest_t, filename) + sizeof(((airgap_manifest_t *)0)->filename)) ? 1 : -1];
typedef char airgap_frame_stats_t_layout[(offsetof(airgap_frame_stats_t, anchors_detected) == 0 &&
    AIRGAP_NEXT(airgap_frame_stats_t, anchors_detected, tiles_visible) &&
    AIRGAP_NEXT(airgap_frame_stats_t, tiles_visible, units_decoded_this_frame) &&
    AIRGAP_NEXT(airgap_frame_stats_t, units_decoded_this_frame, units_mrc_combined) &&
    AIRGAP_NEXT(airgap_frame_stats_t, units_mrc_combined, units_sic_assisted) &&
    AIRGAP_NEXT(airgap_frame_stats_t, units_sic_assisted, units_mac_rejected) &&
    AIRGAP_NEXT(airgap_frame_stats_t, units_mac_rejected, unique_blocks_collected) &&
    AIRGAP_NEXT(airgap_frame_stats_t, unique_blocks_collected, blocks_needed) &&
    AIRGAP_NEXT(airgap_frame_stats_t, blocks_needed, transfer_complete) &&
    AIRGAP_NEXT(airgap_frame_stats_t, transfer_complete, detected_display_profile) &&
    AIRGAP_NEXT(airgap_frame_stats_t, detected_display_profile, estimated_blend_alpha) &&
    AIRGAP_NEXT(airgap_frame_stats_t, estimated_blend_alpha, estimated_ghost_beta) &&
    AIRGAP_NEXT(airgap_frame_stats_t, estimated_ghost_beta, mean_pilot_snr_db) &&
    AIRGAP_NEXT(airgap_frame_stats_t, mean_pilot_snr_db, measured_px_per_tile) &&
    AIRGAP_NEXT(airgap_frame_stats_t, measured_px_per_tile, corners_xy) &&
    AIRGAP_NEXT(airgap_frame_stats_t, corners_xy, manifest_ready) &&
    AIRGAP_NEXT(airgap_frame_stats_t, manifest_ready, guidance_flags) &&
    sizeof(airgap_frame_stats_t) == offsetof(airgap_frame_stats_t, guidance_flags) + sizeof(((airgap_frame_stats_t *)0)->guidance_flags)) ? 1 : -1];
typedef char airgap_beacon_state_t_layout[(offsetof(airgap_beacon_state_t, rx_locked) == 0 &&
    AIRGAP_NEXT(airgap_beacon_state_t, rx_locked, ack_done) &&
    AIRGAP_NEXT(airgap_beacon_state_t, ack_done, detected_display_profile) &&
    AIRGAP_NEXT(airgap_beacon_state_t, detected_display_profile, sha256_tag) &&
    AIRGAP_NEXT(airgap_beacon_state_t, sha256_tag, measured_px_per_tile) &&
    AIRGAP_NEXT(airgap_beacon_state_t, measured_px_per_tile, mean_pilot_snr_db) &&
    sizeof(airgap_beacon_state_t) == offsetof(airgap_beacon_state_t, mean_pilot_snr_db) + sizeof(((airgap_beacon_state_t *)0)->mean_pilot_snr_db)) ? 1 : -1];
typedef char airgap_sender_feedback_result_t_layout[(offsetof(airgap_sender_feedback_result_t, beacon_detected) == 0 &&
    AIRGAP_NEXT(airgap_sender_feedback_result_t, beacon_detected, peer_rx_locked) &&
    AIRGAP_NEXT(airgap_sender_feedback_result_t, peer_rx_locked, peer_ack_done) &&
    AIRGAP_NEXT(airgap_sender_feedback_result_t, peer_ack_done, peer_display_profile) &&
    AIRGAP_NEXT(airgap_sender_feedback_result_t, peer_display_profile, peer_sha256_tag) &&
    AIRGAP_NEXT(airgap_sender_feedback_result_t, peer_sha256_tag, transfer_complete) &&
    sizeof(airgap_sender_feedback_result_t) == offsetof(airgap_sender_feedback_result_t, transfer_complete) + sizeof(((airgap_sender_feedback_result_t *)0)->transfer_complete)) ? 1 : -1];
typedef char airgap_receiver_diagnostics_t_layout[(offsetof(airgap_receiver_diagnostics_t, corner_mask) == 0 &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, corner_mask, lock_mode) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, lock_mode, reproj_rms_px) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, reproj_rms_px, tiles_total) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, tiles_total, tiles_visible) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, tiles_visible, tiles_cropped) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, tiles_cropped, tiles_glared) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, tiles_glared, hdr_band_mask) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, hdr_band_mask, hdr_top_ok) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, hdr_top_ok, hdr_mid_ok) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, hdr_mid_ok, hdr_bot_ok) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, hdr_bot_ok, hdr_phases_valid) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, hdr_phases_valid, hdr_phase0_fseq) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, hdr_phase0_fseq, hdr_phase1_fseq) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, hdr_phase1_fseq, fseq_delta) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, fseq_delta, active_resample_grid) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, active_resample_grid, stair_min_dn) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, stair_min_dn, stair_max_dn) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, stair_max_dn, glare_pct) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, glare_pct, band_snr_db) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, band_snr_db, level_snr_db) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, level_snr_db, level_decoded_frame) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, level_decoded_frame, level_decoded_total) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, level_decoded_total, level_rejected_total) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, level_rejected_total, registration_us) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, registration_us, resample_dpw_us) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, resample_dpw_us, fec_decode_us) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, fec_decode_us, frames_ingested) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, frames_ingested, frames_locked) &&
    AIRGAP_NEXT(airgap_receiver_diagnostics_t, frames_locked, reserved0) &&
    sizeof(airgap_receiver_diagnostics_t) == offsetof(airgap_receiver_diagnostics_t, reserved0) + sizeof(((airgap_receiver_diagnostics_t *)0)->reserved0)) ? 1 : -1];
#undef AIRGAP_NEXT

typedef char airgap_sender_size[(sizeof(airgap_sender_config_t) == 56) ? 1 : -1];
typedef char airgap_receiver_size[(sizeof(airgap_receiver_config_t) == 40) ? 1 : -1];
typedef char airgap_abi_check_man_[(sizeof(airgap_manifest_t) == 72u &&
    offsetof(airgap_manifest_t, display_profile) == 20u &&
    offsetof(airgap_manifest_t, sha256) == 24u &&
    offsetof(airgap_manifest_t, filename) == 56u) ? 1 : -1];
typedef char airgap_abi_check_stats_[(sizeof(airgap_frame_stats_t) == 144u &&
    offsetof(airgap_frame_stats_t, estimated_blend_alpha) == 40u &&
    offsetof(airgap_frame_stats_t, measured_px_per_tile) == 64u &&
    offsetof(airgap_frame_stats_t, corners_xy) == 72u) ? 1 : -1];
typedef char airgap_abi_check_beacon_[(sizeof(airgap_beacon_state_t) == 32u &&
    offsetof(airgap_beacon_state_t, measured_px_per_tile) == 16u &&
    offsetof(airgap_beacon_state_t, mean_pilot_snr_db) == 24u) ? 1 : -1];
typedef char airgap_abi_check_sfb_[(sizeof(airgap_sender_feedback_result_t) == 24u &&
    offsetof(airgap_sender_feedback_result_t, transfer_complete) == 20u) ? 1 : -1];
typedef char airgap_abi_check_diag_[(sizeof(airgap_receiver_diagnostics_t) == 256u &&
    offsetof(airgap_receiver_diagnostics_t, reproj_rms_px) == 8u &&
    offsetof(airgap_receiver_diagnostics_t, hdr_band_mask) == 32u &&
    offsetof(airgap_receiver_diagnostics_t, stair_min_dn) == 56u &&
    offsetof(airgap_receiver_diagnostics_t, band_snr_db) == 80u &&
    offsetof(airgap_receiver_diagnostics_t, level_snr_db) == 112u &&
    offsetof(airgap_receiver_diagnostics_t, level_decoded_frame) == 160u &&
    offsetof(airgap_receiver_diagnostics_t, registration_us) == 232u &&
    offsetof(airgap_receiver_diagnostics_t, reserved0) == 252u) ? 1 : -1];

/* Version, runtime SIMD backend introspection & configuration */
AIRGAP_API uint32_t airgap_abi_version(void);
AIRGAP_API const char *airgap_version_string(void);
AIRGAP_API const char *airgap_status_string(int status);
AIRGAP_API uint32_t airgap_available_backends(void);
AIRGAP_API airgap_backend_t airgap_active_backend(int requested);
AIRGAP_API const char *airgap_backend_name(int backend);
AIRGAP_API int airgap_backend_available(int backend);
AIRGAP_API void airgap_sender_config_init(airgap_sender_config_t *cfg);
AIRGAP_API void airgap_receiver_config_init(airgap_receiver_config_t *cfg);

/* Zero-allocation caller-arena optical sender + optional return-beacon ingestion */
AIRGAP_API airgap_status_t airgap_sender_workspace_size(
    const airgap_sender_config_t *cfg, size_t payload_bytes, size_t *out_bytes);
AIRGAP_API airgap_status_t airgap_sender_init(
    const airgap_sender_config_t *cfg,
    const void *payload,
    size_t payload_bytes,
    const char *filename,
    void *workspace,
    size_t workspace_bytes,
    airgap_sender_t **out_sender);
AIRGAP_API airgap_status_t airgap_sender_manifest(
    const airgap_sender_t *sender, airgap_manifest_t *out_manifest);
AIRGAP_API airgap_status_t airgap_sender_render_frame(
    airgap_sender_t *sender,
    uint32_t frame_seq, const airgap_target_t *target);
AIRGAP_API airgap_status_t airgap_sender_push_beacon(
    airgap_sender_t *sender,
    const airgap_image_t *image,
    airgap_sender_feedback_result_t *out_result);

/* Zero-allocation caller-arena camera receiver + return-beacon emitter */
AIRGAP_API airgap_status_t airgap_receiver_workspace_size(
    const airgap_receiver_config_t *cfg, size_t *out_bytes);
AIRGAP_API airgap_status_t airgap_receiver_init(
    const airgap_receiver_config_t *cfg,
    void *workspace,
    size_t workspace_bytes,
    airgap_receiver_t **out_receiver);
AIRGAP_API airgap_status_t airgap_receiver_reset(airgap_receiver_t *receiver);
/* Pass NULL metadata for continuous capture. Discontinuity discards optical
 * evidence and lock while retaining verified fountain progress. */
AIRGAP_API airgap_status_t airgap_receiver_push_frame(
    airgap_receiver_t *receiver,
    const airgap_image_t *image, const airgap_frame_meta_t *meta,
    airgap_frame_stats_t *out_stats);
AIRGAP_API airgap_status_t airgap_receiver_manifest(
    const airgap_receiver_t *receiver, airgap_manifest_t *out_manifest);
AIRGAP_API airgap_status_t airgap_receiver_copy_payload(
    const airgap_receiver_t *receiver,
    void *out_payload,
    size_t capacity_bytes,
    size_t *out_bytes);
AIRGAP_API airgap_status_t airgap_receiver_feedback(
    const airgap_receiver_t *receiver,
    airgap_beacon_state_t *out_beacon);
AIRGAP_API airgap_status_t airgap_receiver_diagnostics(
    const airgap_receiver_t *receiver,
    airgap_receiver_diagnostics_t *out_diag);
AIRGAP_API airgap_status_t airgap_beacon_render(
    const airgap_beacon_state_t *beacon,
    const airgap_target_t *target);

#ifdef __cplusplus
}
#endif

#endif /* PURRFEC_AIRGAP_H */
