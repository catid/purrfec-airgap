/*
 * purrfec-airgap (AIRGAP_1.0) — TypeScript Definitions for Zero-Dependency Freestanding WASM
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

export declare const AIRGAP_ABI_VERSION = 1;
export declare const AIRGAP_DEFAULT_WIDTH = 1664;
export declare const AIRGAP_DEFAULT_HEIGHT = 960;
export declare const AIRGAP_STRIP_COUNT = 8;
export declare const AIRGAP_MAX_TRANSFER_BYTES = 33554432;
export declare const MAX_WASM_ALLOC = 2147483392;

export declare const AirgapStatus: {
  readonly OK: 0;
  readonly NEED_MORE: 1;
  readonly COMPLETE: 2;
  readonly ERR_INVALID_ARG: -1;
  readonly ERR_ABI_MISMATCH: -2;
  readonly ERR_BUFFER_TOO_SMALL: -3;
  readonly ERR_UNALIGNED_WORKSPACE: -4;
  readonly ERR_UNSUPPORTED_BACKEND: -5;
  readonly ERR_CORRUPT_PAYLOAD: -6;
  readonly ERR_INTERNAL: -7;
};
export type AirgapStatusValue = (typeof AirgapStatus)[keyof typeof AirgapStatus];

export declare const AirgapPreset: {
  readonly SAFE: 0;
  readonly BALANCED: 1;
  readonly TURBO: 2;
  readonly NAIVE_CONTROL: 3;
  readonly CONTINUOUS: 4;
};
export type AirgapPresetValue = (typeof AirgapPreset)[keyof typeof AirgapPreset];

export declare const AirgapGrid: {
  readonly AUTO: 0;
  readonly COARSE_69X40: 1;
  readonly WIDE_104X60: 2;
  readonly MED_138X80: 3;
  readonly DENSE_208X120: 4;
};
export type AirgapGridValue = (typeof AirgapGrid)[keyof typeof AirgapGrid];

export declare const AirgapFlags: {
  readonly NONE: 0;
  readonly ENABLE_BEACON_RX: 1;
  readonly ADAPTIVE_STREAM: 2;
  readonly CONTINUOUS_FAR: 4;
};
export type AirgapFlagBits = number;

export declare const AirgapBackend: {
  readonly AUTO: 0;
  readonly SCALAR: 1;
  readonly AVX2: 2;
  readonly AVX512BW: 3;
  readonly NEON: 4;
  readonly WASM_SIMD128: 5;
};
export type AirgapBackendValue = (typeof AirgapBackend)[keyof typeof AirgapBackend];

export declare const AirgapPixelFormat: {
  readonly RGBA8: 0;
  readonly RGB8: 1;
  readonly BGRA8: 2;
  readonly GRAY8: 3;
};
export type AirgapPixelFormatValue = (typeof AirgapPixelFormat)[keyof typeof AirgapPixelFormat];

export declare const AirgapLockMode: {
  readonly NONE: 0;
  readonly ONE_ANCHOR: 1;
  readonly TWO_ANCHOR: 2;
  readonly MULTI_ANCHOR: 3;
  readonly BORDER: 4;
};
export type AirgapLockModeValue = (typeof AirgapLockMode)[keyof typeof AirgapLockMode];

export interface AirgapReceiverDiagnostics {
  cornerMask: number;
  lockMode: AirgapLockModeValue;
  reprojRmsPx: number;
  tilesTotal: number;
  tilesVisible: number;
  tilesCropped: number;
  tilesGlared: number;
  hdrBandMask: number;
  hdrTopOk: boolean;
  hdrMidOk: boolean;
  hdrBotOk: boolean;
  hdrPhasesValid: number;
  hdrPhase0Fseq: number;
  hdrPhase1Fseq: number;
  fseqDelta: number;
  activeResampleGrid: number;
  stairMinDn: number;
  stairMaxDn: number;
  glarePct: number;
  bandSnrDb: number[];
  levelSnrDb: number[];
  levelDecodedFrame: number[];
  levelDecodedTotal: number[];
  levelRejectedTotal: number[];
  caracalUs: number;
  resampleDpwUs: number;
  fecDecodeUs: number;
  framesIngested: number;
  framesLocked: number;
}

export interface AirgapPresetInfo {
  preset: AirgapPresetValue;
  phaseCount: number;
  bitsPerCell: number;
  stripCount: number;
  stripPayloadBytes: number;
  framePayloadBytes: number;
  innerWireBits: number;
  innerDataBytes: number;
}

export interface AirgapGridInfo {
  grid: AirgapGridValue;
  cellPixels: number;
  gridCols: number;
  gridRows: number;
  stripCount: number;
  stripCellRows: number;
  anchorPixels: number;
  dataCellsPerStrip: number;
}

export interface AirgapManifest {
  fileBytes: number;
  totalBlocks: number;
  blockBytes: number;
  sessionSeed: number;
  preset: AirgapPresetValue;
  sha256Hex: string;
  sha256: Uint8Array;
  filename: string;
}

export interface AirgapFrameStats {
  status: AirgapStatusValue;
  anchorsDetected: number;
  saddlesTracked: number;
  stripsDecodedThisFrame: number;
  stripsMrcCombinedThisFrame: number;
  stripsDfgcApplied: number;
  stripsVtcRejected: number;
  uniqueBlocksCollected: number;
  blocksNeeded: number;
  detectedPreset: AirgapPresetValue;
  detectedGrid: AirgapGridValue;
  transferComplete: boolean;
  recommendedGrid: AirgapGridValue;
  estimatedBlendAlpha: number;
  estimatedGhostBeta: number;
  estimatedRadialK1: number;
  meanPilotSnrDb: number;
  measuredPxPerCell: number;
  cornersXY: Float64Array;
}

export interface AirgapBeaconState {
  recommendedGrid: AirgapGridValue;
  recommendedPreset: AirgapPresetValue;
  rxLocked: boolean;
  ackDone: boolean;
  sha256Tag: number;
  feedbackBits16?: number;
  measuredPxPerCell?: number;
  meanPilotSnrDb?: number;
}

export interface AirgapSenderFeedbackResult {
  status: AirgapStatusValue;
  beaconDetected: boolean;
  activeGrid: AirgapGridValue;
  activePreset: AirgapPresetValue;
  gridOrPresetChanged: boolean;
  peerRxLocked: boolean;
  transferComplete: boolean;
  peerSha256Tag: number;
}

export interface AirgapSenderOptions {
  /** Default: AirgapPreset.CONTINUOUS (4). */
  preset?: AirgapPresetValue;
  /** Default: AirgapGrid.AUTO (0); used by discrete presets. */
  grid?: AirgapGridValue;
  /** Bitwise OR of AirgapFlags (default: AirgapFlags.NONE). */
  flags?: AirgapFlagBits;
  /** Default: AirgapBackend.AUTO (0). */
  backend?: AirgapBackendValue;
  maxCameraWidth?: number;
  maxCameraHeight?: number;
  /** Default: clamp(payload.byteLength, 1 MiB, AIRGAP_MAX_TRANSFER_BYTES). */
  maxTransferBytes?: number;
  sessionSeed?: number;
  sessionEpoch?: number;
  modulationDepth?: number;
  filename?: string;
}

export interface AirgapReceiverOptions {
  /** Default: AirgapPreset.CONTINUOUS (compact Continuous-only arena). Pass AirgapPreset.BALANCED to auto-detect both Continuous and discrete frames. */
  preset?: AirgapPresetValue;
  grid?: AirgapGridValue;
  flags?: AirgapFlagBits;
  backend?: AirgapBackendValue;
  maxCameraWidth?: number;
  maxCameraHeight?: number;
  /** Default: AIRGAP_MAX_TRANSFER_BYTES (32 MiB). Lower to reduce WASM linear memory footprint when upper bound is known. */
  maxTransferBytes?: number;
  sessionSeed?: number;
}

export interface AirgapWasmExports {
  memory: WebAssembly.Memory;
  malloc(bytes: number): number;
  free(ptr: number): void;
  airgap_abi_version(): number;
  airgap_version_string(): number;
  airgap_status_string(status: number): number;
  airgap_available_backends(): number;
  airgap_active_backend(requested: number): number;
  airgap_backend_name(backend: number): number;
  airgap_backend_available(backend: number): number;
  airgap_config_init(cfgPtr: number): void;
  airgap_preset_info(preset: number, outPtr: number): number;
  airgap_grid_info(grid: number, outPtr: number): number;
  airgap_sha256(dataPtr: number, bytes: number, outDigest32Ptr: number): number;
  airgap_crc32c(seed: number, dataPtr: number, bytes: number): number;
  airgap_srgb_encode_q12(linearQ12: number): number;
  airgap_fwht8x8_q12(backend: number, inPtr: number, outPtr: number): number;
  airgap_mrc_accumulate_i16(backend: number, accumPtr: number, obsPtr: number, maskPtr: number, count: number): number;
  airgap_sender_workspace_size(cfgPtr: number, payloadBytes: number, outBytesPtr: number): number;
  airgap_sender_init(cfgPtr: number, payloadPtr: number, payloadBytes: number, filenamePtr: number, wsPtr: number, wsBytes: number, outSenderPtr: number): number;
  airgap_sender_manifest(senderPtr: number, outManifestPtr: number): number;
  airgap_sender_render_frame(senderPtr: number, frameSeq: number, pixfmt: number, pixelsOutPtr: number, strideBytes: number, bufferBytes: number): number;
  airgap_sender_ingest_beacon(senderPtr: number, pixfmt: number, pixelsPtr: number, width: number, height: number, strideBytes: number, outResultPtr: number): number;
  airgap_receiver_workspace_size(cfgPtr: number, outBytesPtr: number): number;
  airgap_receiver_init(cfgPtr: number, wsPtr: number, wsBytes: number, outReceiverPtr: number): number;
  airgap_receiver_reset(receiverPtr: number): number;
  airgap_receiver_ingest_frame(receiverPtr: number, pixfmt: number, pixelsPtr: number, width: number, height: number, strideBytes: number, outStatsPtr: number): number;
  airgap_receiver_manifest(receiverPtr: number, outManifestPtr: number): number;
  airgap_receiver_copy_payload(receiverPtr: number, outPayloadPtr: number, capacityBytes: number, outBytesPtr: number): number;
  airgap_receiver_feedback(receiverPtr: number, outBeaconPtr: number): number;
  airgap_receiver_diagnostics(receiverPtr: number, outDiagPtr: number): number;
  airgap_beacon_render(beaconPtr: number, pixfmt: number, width: number, height: number, pixelsOutPtr: number, strideBytes: number, bufferBytes: number): number;
}

export declare class AirgapModule {
  readonly exports: AirgapWasmExports;
  constructor(instance: WebAssembly.Instance);
  abiVersion(): number;
  versionString(): string;
  activeBackend(requested?: AirgapBackendValue): AirgapBackendValue;
  backendName(backend: AirgapBackendValue): string;
  presetInfo(preset: AirgapPresetValue): AirgapPresetInfo;
  gridInfo(grid: AirgapGridValue): AirgapGridInfo;
  renderBeacon(beacon: AirgapBeaconState, width?: number, height?: number, outBuffer?: Uint8Array | null, pixfmt?: AirgapPixelFormatValue): Uint8Array;
  sha256(data: Uint8Array): Uint8Array;
  crc32c(data: Uint8Array, seed?: number): number;
  fwht8x8(inQ12: Int16Array, backend?: AirgapBackendValue): Int16Array;
  createSender(payload: Uint8Array, opts?: AirgapSenderOptions): AirgapSender;
  createReceiver(opts?: AirgapReceiverOptions): AirgapReceiver;
}

export declare class AirgapSender {
  private constructor();
  readonly width: number;
  readonly height: number;
  readonly isDestroyed: boolean;
  manifest(): AirgapManifest;
  renderFrame(frameSeq: number, outRgba?: Uint8Array | null, pixfmt?: AirgapPixelFormatValue): Uint8Array;
  ingestBeacon(pixels: Uint8Array, width: number, height: number, pixfmt?: AirgapPixelFormatValue, strideBytes?: number): AirgapSenderFeedbackResult;
  destroy(): void;
  free(): void;
}

export declare class AirgapReceiver {
  private constructor();
  readonly isDestroyed: boolean;
  reset(): void;
  ingestFrame(pixels: Uint8Array, width: number, height: number, pixfmt?: AirgapPixelFormatValue, strideBytes?: number): AirgapFrameStats;
  feedback(): AirgapBeaconState;
  diagnostics(): AirgapReceiverDiagnostics;
  manifest(): AirgapManifest;
  copyPayload(): Uint8Array;
  destroy(): void;
  free(): void;
}

export declare function loadAirgapWasm(source: BufferSource | Uint8Array | Response | string | URL): Promise<AirgapModule>;
