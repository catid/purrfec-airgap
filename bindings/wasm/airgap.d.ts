/*
 * purrfec-airgap (AIRGAP_1.0) — TypeScript Definitions for Zero-Dependency Freestanding WASM
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

export declare const AIRGAP_ABI_VERSION = 1;
export declare const AIRGAP_DEFAULT_WIDTH = 1664;
export declare const AIRGAP_DEFAULT_HEIGHT = 960;
export declare const AIRGAP_STRIP_COUNT = 8;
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

export declare const AirgapPreset: {
  readonly SAFE: 0;
  readonly BALANCED: 1;
  readonly TURBO: 2;
  readonly NAIVE_CONTROL: 3;
  readonly CONTINUOUS: 4;
};

export declare const AirgapGrid: {
  readonly AUTO: 0;
  readonly COARSE_69X40: 1;
  readonly WIDE_104X60: 2;
  readonly MED_138X80: 3;
  readonly DENSE_208X120: 4;
};

export declare const AirgapFlags: {
  readonly NONE: 0;
  readonly ENABLE_BEACON_RX: 1;
  readonly ADAPTIVE_STREAM: 2;
  readonly CONTINUOUS_FAR: 4;
};

export declare const AirgapBackend: {
  readonly AUTO: 0;
  readonly SCALAR: 1;
  readonly AVX2: 2;
  readonly AVX512BW: 3;
  readonly NEON: 4;
  readonly WASM_SIMD128: 5;
};

export declare const AirgapPixelFormat: {
  readonly RGBA8: 0;
  readonly RGB8: 1;
  readonly BGRA8: 2;
  readonly GRAY8: 3;
};

export declare const AirgapLockMode: {
  readonly NONE: 0;
  readonly ONE_ANCHOR: 1;
  readonly TWO_ANCHOR: 2;
  readonly MULTI_ANCHOR: 3;
  readonly BORDER: 4;
};

export interface AirgapReceiverDiagnostics {
  cornerMask: number;
  lockMode: number;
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
  preset: number;
  phaseCount: number;
  bitsPerCell: number;
  stripCount: number;
  stripPayloadBytes: number;
  framePayloadBytes: number;
  innerWireBits: number;
  innerDataBytes: number;
}

export interface AirgapGridInfo {
  grid: number;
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
  preset: number;
  sha256Hex: string;
  sha256: Uint8Array;
  filename: string;
}

export interface AirgapFrameStats {
  status: number;
  anchorsDetected: number;
  saddlesTracked: number;
  stripsDecodedThisFrame: number;
  stripsMrcCombinedThisFrame: number;
  stripsDfgcApplied: number;
  stripsVtcRejected: number;
  uniqueBlocksCollected: number;
  blocksNeeded: number;
  detectedPreset: number;
  detectedGrid: number;
  transferComplete: boolean;
  recommendedGrid: number;
  estimatedBlendAlpha: number;
  estimatedGhostBeta: number;
  estimatedRadialK1: number;
  meanPilotSnrDb: number;
  measuredPxPerCell: number;
  cornersXY: Float64Array;
}

export interface AirgapBeaconState {
  recommendedGrid: number;
  recommendedPreset: number;
  rxLocked: boolean;
  ackDone: boolean;
  sha256Tag: number;
  feedbackBits16?: number;
  measuredPxPerCell?: number;
  meanPilotSnrDb?: number;
}

export interface AirgapSenderFeedbackResult {
  status: number;
  beaconDetected: boolean;
  activeGrid: number;
  activePreset: number;
  gridOrPresetChanged: boolean;
  peerRxLocked: boolean;
  transferComplete: boolean;
  peerSha256Tag: number;
}

export interface AirgapSenderOptions {
  preset?: number;
  grid?: number;
  flags?: number;
  backend?: number;
  maxCameraWidth?: number;
  maxCameraHeight?: number;
  maxTransferBytes?: number;
  sessionSeed?: number;
  sessionEpoch?: number;
  modulationDepth?: number;
  filename?: string;
}

export interface AirgapReceiverOptions {
  preset?: number;
  grid?: number;
  flags?: number;
  backend?: number;
  maxCameraWidth?: number;
  maxCameraHeight?: number;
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
  activeBackend(requested?: number): number;
  backendName(backend: number): string;
  presetInfo(preset: number): AirgapPresetInfo;
  gridInfo(grid: number): AirgapGridInfo;
  renderBeacon(beacon: AirgapBeaconState, width?: number, height?: number, outBuffer?: Uint8Array | null, pixfmt?: number): Uint8Array;
  sha256(data: Uint8Array): Uint8Array;
  crc32c(data: Uint8Array, seed?: number): number;
  fwht8x8(inQ12: Int16Array, backend?: number): Int16Array;
  createSender(payload: Uint8Array, opts?: AirgapSenderOptions): AirgapSender;
  createReceiver(opts?: AirgapReceiverOptions): AirgapReceiver;
}

export declare class AirgapSender {
  private constructor();
  readonly width: number;
  readonly height: number;
  readonly isDestroyed: boolean;
  manifest(): AirgapManifest;
  renderFrame(frameSeq: number, outRgba?: Uint8Array | null, pixfmt?: number): Uint8Array;
  ingestBeacon(pixels: Uint8Array, width: number, height: number, pixfmt?: number, strideBytes?: number): AirgapSenderFeedbackResult;
  destroy(): void;
  free(): void;
}

export declare class AirgapReceiver {
  private constructor();
  readonly isDestroyed: boolean;
  reset(): void;
  ingestFrame(pixels: Uint8Array, width: number, height: number, pixfmt?: number, strideBytes?: number): AirgapFrameStats;
  feedback(): AirgapBeaconState;
  diagnostics(): AirgapReceiverDiagnostics;
  manifest(): AirgapManifest;
  copyPayload(): Uint8Array;
  destroy(): void;
  free(): void;
}

export declare function loadAirgapWasm(source: BufferSource | Response | string | URL): Promise<AirgapModule>;
