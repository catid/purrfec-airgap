/*
 * purrfec-airgap (AIRGAP_1.0) — Camera-Artifact-Proof Orthogonal Optical File Transfer
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef PURRFEC_AIRGAP_H
#define PURRFEC_AIRGAP_H

#include <stddef.h>
#include <stdint.h>

#define AIRGAP_VERSION_MAJOR        3
#define AIRGAP_VERSION_MINOR        0
#define AIRGAP_VERSION_PATCH        0
#define AIRGAP_ABI_VERSION          1u
#define AIRGAP_WORKSPACE_ALIGN      64u

#define AIRGAP_DEFAULT_WIDTH        1664u
#define AIRGAP_DEFAULT_HEIGHT       960u
#define AIRGAP_CELL_PIXELS          8u
#define AIRGAP_GRID_COLS            208u
#define AIRGAP_GRID_ROWS            120u
#define AIRGAP_STRIP_COUNT          8u        /* Max discrete strips/frame (AIRGAP_GRID_DENSE_208X120) */
#define AIRGAP_MAX_STRIPS           8u
#define AIRGAP_STRIP_CELL_ROWS      15u
#define AIRGAP_DATA_CELLS_PER_STRIP 2048u
#define AIRGAP_MRC_RING_SLOTS       16u
#define AIRGAP_MANIFEST_WIRE_BYTES  64u       /* Packed Block-0 wire manifest size (vs 72 B host struct) */
#define AIRGAP_MAX_FILENAME_BYTES   16u       /* Up to 15 ASCII bytes + trailing NUL in airgap_manifest_t */
#define AIRGAP_MAX_TRANSFER_BYTES   33554432u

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

typedef enum airgap_preset_t {
  AIRGAP_PRESET_SAFE          = 0,
  AIRGAP_PRESET_BALANCED      = 1,
  AIRGAP_PRESET_TURBO         = 2,
  AIRGAP_PRESET_NAIVE_CONTROL = 3, /* K=1 unmitigated discrete benchmark control (not for field use) */
  AIRGAP_PRESET_CONTINUOUS    = 4  /* Default: 91-Bullseye 5-Shell Linear-Radiance Haar Wavelet + TPC(16,11,4)^2 */
} airgap_preset_t;

typedef enum airgap_grid_t {
  AIRGAP_GRID_AUTO          = 0, /* Safe -> WIDE_104X60; Balanced/Turbo -> DENSE_208X120 */
  AIRGAP_GRID_COARSE_69X40  = 1, /* 24x24 px cells, 1 strip/frame  (3.0x distance / 480p-720p) */
  AIRGAP_GRID_WIDE_104X60   = 2, /* 16x16 px cells, 2 strips/frame (2.0x distance, Safe default) */
  AIRGAP_GRID_MED_138X80    = 3, /* 12x12 px cells, 4 strips/frame (1.5x distance) */
  AIRGAP_GRID_DENSE_208X120 = 4  /*  8x8  px cells, 8 strips/frame (1.0x distance, max goodput) */
} airgap_grid_t;

typedef enum airgap_config_flags_t {
  AIRGAP_FLAG_NONE             = 0u,
  AIRGAP_FLAG_ENABLE_BEACON_RX = 1u << 0, /* Reserve sender camera workspace for airgap_sender_ingest_beacon */
  AIRGAP_FLAG_ADAPTIVE_STREAM  = 1u << 1, /* Discrete live grid+preset fountain + duplex DONE beacon auto-stop */
  AIRGAP_FLAG_CONTINUOUS_FAR   = 1u << 2  /* Legacy v2.2 flag; accepted as a no-op in v3.0+ Continuous mode */
} airgap_config_flags_t;

typedef enum airgap_backend_t {
  AIRGAP_BACKEND_AUTO         = 0,
  AIRGAP_BACKEND_SCALAR       = 1,
  AIRGAP_BACKEND_AVX2         = 2,
  AIRGAP_BACKEND_AVX512BW     = 3,
  AIRGAP_BACKEND_NEON         = 4,
  AIRGAP_BACKEND_WASM_SIMD128 = 5
} airgap_backend_t;

typedef enum airgap_pixel_format_t {
  AIRGAP_PIXFMT_RGBA8 = 0,
  AIRGAP_PIXFMT_RGB8  = 1,
  AIRGAP_PIXFMT_BGRA8 = 2,
  AIRGAP_PIXFMT_GRAY8 = 3
} airgap_pixel_format_t;

typedef struct airgap_config_t {
  uint32_t abi_version;        /* AIRGAP_ABI_VERSION (1u) */
  uint32_t struct_size;        /* sizeof(airgap_config_t) (64u) */
  uint32_t preset;             /* Default: AIRGAP_PRESET_CONTINUOUS (compact RX arena; discrete presets allocate universal RX arena) */
  uint32_t backend;            /* airgap_backend_t (default: AIRGAP_BACKEND_AUTO) */
  uint32_t canvas_width;       /* Fixed AIRGAP_DEFAULT_WIDTH (1664u) */
  uint32_t canvas_height;      /* Fixed AIRGAP_DEFAULT_HEIGHT (960u) */
  uint32_t max_camera_width;   /* Receiver/beacon max camera width in [160..8192] (default: 1920u) */
  uint32_t max_camera_height;  /* Receiver/beacon max camera height in [120..8192] (default: 1080u) */
  uint64_t max_transfer_bytes; /* Max file size in [1..AIRGAP_MAX_TRANSFER_BYTES] (default: 1048576u) */
  uint32_t session_seed;       /* Wirehair V3 / spatial scrambling seed (0 -> 0x50555252u) */
  uint32_t session_epoch;      /* Optional 0..15 epoch tag to reject stale frames across sessions */
  uint32_t grid;               /* Discrete airgap_grid_t (default: AIRGAP_GRID_AUTO; ignored in Continuous) */
  uint32_t flags;              /* Bitwise OR of airgap_config_flags_t (default: AIRGAP_FLAG_NONE) */
  double modulation_depth;     /* Discrete modulation depth in [0.05..0.60] (default: 0.40) */
} airgap_config_t;

typedef struct airgap_preset_info_t {
  uint32_t preset;
  uint32_t phase_count;
  uint32_t bits_per_cell;
  uint32_t strip_count;
  uint32_t strip_payload_bytes;
  uint32_t frame_payload_bytes;
  uint32_t inner_wire_bits;
  uint32_t inner_data_bytes;
} airgap_preset_info_t;

typedef struct airgap_grid_info_t {
  uint32_t grid;
  uint32_t cell_pixels;
  uint32_t grid_cols;
  uint32_t grid_rows;
  uint32_t strip_count;
  uint32_t strip_cell_rows;
  uint32_t anchor_pixels;
  uint32_t data_cells_per_strip;
} airgap_grid_info_t;

typedef struct airgap_manifest_t {
  uint64_t file_bytes;
  uint32_t total_blocks;
  uint32_t block_bytes;
  uint32_t session_seed;
  uint32_t preset;
  uint8_t sha256[32];
  char filename[16];
} airgap_manifest_t;

typedef struct airgap_frame_stats_t {
  uint32_t anchors_detected;
  uint32_t saddles_tracked;
  uint32_t strips_decoded_this_frame;
  uint32_t strips_mrc_combined_this_frame;
  uint32_t strips_dfgc_applied;
  uint32_t strips_vtc_rejected;
  uint32_t unique_blocks_collected;
  uint32_t blocks_needed;
  uint32_t detected_preset;
  uint32_t detected_grid;
  uint32_t transfer_complete;
  uint32_t recommended_grid;
  double estimated_blend_alpha;
  double estimated_ghost_beta;
  double estimated_radial_k1;
  double mean_pilot_snr_db;
  double measured_px_per_cell;
  double corners_xy[8];
} airgap_frame_stats_t;

typedef struct airgap_beacon_state_t {
  uint32_t recommended_grid;
  uint32_t recommended_preset;
  uint32_t rx_locked;
  uint32_t ack_done;
  uint32_t sha256_tag;
  uint32_t feedback_bits16;
  double measured_px_per_cell;
  double mean_pilot_snr_db;
} airgap_beacon_state_t;

typedef struct airgap_sender_feedback_result_t {
  uint32_t beacon_detected;
  uint32_t active_grid;
  uint32_t active_preset;
  uint32_t grid_or_preset_changed;
  uint32_t peer_rx_locked;
  uint32_t transfer_complete;
  uint32_t peer_sha256_tag;
  uint32_t reserved;
} airgap_sender_feedback_result_t;

typedef struct airgap_sender_t airgap_sender_t;
typedef struct airgap_receiver_t airgap_receiver_t;

/* Strict LP64 & ILP32 C99 compile-time ABI layout verification */
typedef char airgap_abi_check_status_[(sizeof(airgap_status_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_preset_[(sizeof(airgap_preset_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_grid_[(sizeof(airgap_grid_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_flags_[(sizeof(airgap_config_flags_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_backend_[(sizeof(airgap_backend_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_pixfmt_[(sizeof(airgap_pixel_format_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_cfg_[(sizeof(airgap_config_t) == 64u &&
    offsetof(airgap_config_t, max_transfer_bytes) == 32u &&
    offsetof(airgap_config_t, grid) == 48u &&
    offsetof(airgap_config_t, flags) == 52u &&
    offsetof(airgap_config_t, modulation_depth) == 56u) ? 1 : -1];
typedef char airgap_abi_check_pinfo_[(sizeof(airgap_preset_info_t) == 32u) ? 1 : -1];
typedef char airgap_abi_check_ginfo_[(sizeof(airgap_grid_info_t) == 32u) ? 1 : -1];
typedef char airgap_abi_check_man_[(sizeof(airgap_manifest_t) == 72u &&
    offsetof(airgap_manifest_t, sha256) == 24u &&
    offsetof(airgap_manifest_t, filename) == 56u) ? 1 : -1];
typedef char airgap_abi_check_stats_[(sizeof(airgap_frame_stats_t) == 152u &&
    offsetof(airgap_frame_stats_t, estimated_blend_alpha) == 48u &&
    offsetof(airgap_frame_stats_t, measured_px_per_cell) == 80u &&
    offsetof(airgap_frame_stats_t, corners_xy) == 88u) ? 1 : -1];
typedef char airgap_abi_check_beacon_[(sizeof(airgap_beacon_state_t) == 40u &&
    offsetof(airgap_beacon_state_t, measured_px_per_cell) == 24u) ? 1 : -1];
typedef char airgap_abi_check_sfb_[(sizeof(airgap_sender_feedback_result_t) == 32u) ? 1 : -1];

/* 01-07. Version & runtime SIMD backend introspection */
AIRGAP_API uint32_t airgap_abi_version(void);
AIRGAP_API const char *airgap_version_string(void);
AIRGAP_API const char *airgap_status_string(airgap_status_t status);
AIRGAP_API uint32_t airgap_available_backends(void);
AIRGAP_API airgap_backend_t airgap_active_backend(int requested);
AIRGAP_API const char *airgap_backend_name(int backend);
AIRGAP_API int airgap_backend_available(int backend);

/* 08-10. Configuration, preset & multi-resolution grid geometry */
AIRGAP_API void airgap_config_init(airgap_config_t *cfg);
AIRGAP_API airgap_status_t airgap_preset_info(uint32_t preset, airgap_preset_info_t *out);
AIRGAP_API airgap_status_t airgap_grid_info(uint32_t grid, airgap_grid_info_t *out);

/* 11-15. Deterministic digests, IEC 61966-2-1 EOTF LUT & SIMD DSP primitives */
AIRGAP_API airgap_status_t airgap_sha256(const void *data, size_t bytes, uint8_t out_digest[32]);
AIRGAP_API uint32_t airgap_crc32c(uint32_t seed, const void *data, size_t bytes);
AIRGAP_API uint8_t airgap_srgb_encode_q12(int32_t linear_q12);
AIRGAP_API airgap_status_t airgap_fwht8x8_q12(
    int backend, const int16_t in_q12[64], int16_t out_walsh[64]);
AIRGAP_API airgap_status_t airgap_mrc_accumulate_i16(
    int backend, int16_t *accum, const int16_t *obs,
    const uint8_t *glare_erasure_mask, size_t count);

/* 16-20. Zero-allocation caller-arena optical sender + optional return-beacon ingestion */
AIRGAP_API airgap_status_t airgap_sender_workspace_size(
    const airgap_config_t *cfg, size_t payload_bytes, size_t *out_bytes);
AIRGAP_API airgap_status_t airgap_sender_init(
    const airgap_config_t *cfg,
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
    uint32_t frame_seq,
    uint32_t pixfmt,
    void *pixels_out,
    size_t stride_bytes,
    size_t buffer_bytes);
AIRGAP_API airgap_status_t airgap_sender_ingest_beacon(
    airgap_sender_t *sender,
    uint32_t pixfmt,
    const void *pixels,
    uint32_t width,
    uint32_t height,
    size_t stride_bytes,
    airgap_sender_feedback_result_t *out_result);

/* 21-29. Zero-allocation caller-arena camera receiver + return-beacon emitter */
AIRGAP_API airgap_status_t airgap_receiver_workspace_size(
    const airgap_config_t *cfg, size_t *out_bytes);
AIRGAP_API airgap_status_t airgap_receiver_init(
    const airgap_config_t *cfg,
    void *workspace,
    size_t workspace_bytes,
    airgap_receiver_t **out_receiver);
AIRGAP_API airgap_status_t airgap_receiver_reset(airgap_receiver_t *receiver);
AIRGAP_API airgap_status_t airgap_receiver_ingest_frame(
    airgap_receiver_t *receiver,
    uint32_t pixfmt,
    const void *pixels,
    uint32_t width,
    uint32_t height,
    size_t stride_bytes,
    airgap_frame_stats_t *out_stats);
AIRGAP_API airgap_status_t airgap_receiver_manifest(
    const airgap_receiver_t *receiver, airgap_manifest_t *out_manifest);
AIRGAP_API airgap_status_t airgap_receiver_copy_payload(
    const airgap_receiver_t *receiver,
    void *out_payload,
    size_t capacity_bytes,
    size_t *out_bytes);
/* Lock modes reported in airgap_receiver_diagnostics_t::lock_mode */
typedef enum airgap_lock_mode_e {
  AIRGAP_LOCK_NONE      = 0,
  AIRGAP_LOCK_1_ANCHOR  = 1,
  AIRGAP_LOCK_2_ANCHOR  = 2,
  AIRGAP_LOCK_MULTI_ANC = 3,
  AIRGAP_LOCK_BORDER    = 4
} airgap_lock_mode_t;

/* Live zero-allocation field diagnostics & rolling-shutter / partial-view telemetry (256 B) */
typedef struct airgap_receiver_diagnostics_s {
  uint32_t corner_mask;           /* Continuous: 10-bit bullseye region mask (0..9); Discrete: 4-bit corner mask */
  uint32_t lock_mode;             /* airgap_lock_mode_t (0..4) */
  double   reproj_rms_px;         /* Subpixel homography reprojection RMSE (camera px) */
  uint32_t tiles_total;           /* Total 64x64 tiles or discrete cells in active mode (390 Continuous) */
  uint32_t tiles_visible;         /* In-frame unglared 64x64 tiles or discrete cells */
  uint32_t tiles_cropped;         /* Off-camera cropped 64x64 tiles or discrete cells */
  uint32_t tiles_glared;          /* Specular-glare erased 64x64 tiles or discrete cells */

  uint32_t hdr_band_mask;         /* Discrete strip Golay header mask (0 in Continuous collar-sync mode) */
  uint8_t  hdr_top_ok;            /* 1 if top region H8 collar / strip header locked */
  uint8_t  hdr_mid_ok;            /* 1 if middle region H8 collar / strip header locked */
  uint8_t  hdr_bot_ok;            /* 1 if bottom region H8 collar / strip header locked */
  uint8_t  hdr_phases_valid;      /* Bit 0 = main refresh valid, Bit 1 = blended alt refresh valid */
  uint32_t hdr_phase0_fseq;       /* Decoded display frame_seq for main refresh */
  uint32_t hdr_phase1_fseq;       /* Decoded display frame_seq for blended alt refresh */
  int32_t  fseq_delta;            /* Display frame_seq delta since previous locked camera frame */
  uint32_t active_resample_grid;  /* Continuous tile resample grid: 64, 32, or 16 (0 for discrete) */

  double   stair_min_dn;          /* Measured local bullseye dark-ring sRGB DN (0..255) */
  double   stair_max_dn;          /* Measured local bullseye bright-ring sRGB DN (0..255) */
  double   glare_pct;             /* Percentage of visible tiles flagged with specular glare */

  double   band_snr_db[4];        /* 4 vertical row-band SNRs (Top..Bottom) exposing rolling-shutter tears */
  double   level_snr_db[6];       /* Per-shell [S-1, Sfar, S0, S1, S2, 0] SNR (dB) on latest frame */
  uint32_t level_decoded_frame[6];/* Verified TPC units decoded per shell [0..4] on latest frame ([5]=0) */
  uint32_t level_decoded_total[6];/* Cumulative verified TPC units decoded per shell [0..4] ([5]=0) */
  uint32_t level_rejected_total[6];/* Cumulative CRC-32C rejections per shell [0..4] ([5]=0) */

  uint32_t caracal_us;            /* Native registration time (us; 0 on freestanding WASM) */
  uint32_t resample_dpw_us;       /* Native linearize + tile resample + Haar transform time (us) */
  uint32_t fec_decode_us;         /* Native TPC/Bobcat + Wirehair V3 FEC decode time (us) */
  uint32_t frames_ingested;       /* Total camera frames passed to airgap_receiver_ingest_frame */
  uint32_t frames_locked;         /* Total camera frames achieving geometric + phase lock */
  uint32_t reserved0;             /* Explicit 8-byte struct tail alignment -> exact 256 B */
} airgap_receiver_diagnostics_t;

typedef char airgap_abi_check_lock_mode_[(sizeof(airgap_lock_mode_t) == 4u) ? 1 : -1];
typedef char airgap_abi_check_diag_[(sizeof(airgap_receiver_diagnostics_t) == 256u &&
    offsetof(airgap_receiver_diagnostics_t, reproj_rms_px) == 8u &&
    offsetof(airgap_receiver_diagnostics_t, hdr_band_mask) == 32u &&
    offsetof(airgap_receiver_diagnostics_t, stair_min_dn) == 56u &&
    offsetof(airgap_receiver_diagnostics_t, band_snr_db) == 80u &&
    offsetof(airgap_receiver_diagnostics_t, level_snr_db) == 112u &&
    offsetof(airgap_receiver_diagnostics_t, level_decoded_frame) == 160u &&
    offsetof(airgap_receiver_diagnostics_t, caracal_us) == 232u &&
    offsetof(airgap_receiver_diagnostics_t, reserved0) == 252u) ? 1 : -1];

AIRGAP_API airgap_status_t airgap_receiver_feedback(
    const airgap_receiver_t *receiver,
    airgap_beacon_state_t *out_beacon);
AIRGAP_API airgap_status_t airgap_receiver_diagnostics(
    const airgap_receiver_t *receiver,
    airgap_receiver_diagnostics_t *out_diag);
AIRGAP_API airgap_status_t airgap_beacon_render(
    const airgap_beacon_state_t *beacon,
    uint32_t pixfmt,
    uint32_t width,
    uint32_t height,
    void *pixels_out,
    size_t stride_bytes,
    size_t buffer_bytes);

#ifdef __cplusplus
}
#endif

#endif /* PURRFEC_AIRGAP_H */
