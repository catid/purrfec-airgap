/*
 * purrfec-airgap (AIRGAP_1.0) — TypeScript Definitions for Zero-Dependency Freestanding WASM
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

export declare const AIRGAP_ABI_VERSION = 1;
export declare const AIRGAP_DEFAULT_WIDTH = 1664;
export declare const AIRGAP_DEFAULT_HEIGHT = 960;
export declare const AIRGAP_TILES_TOTAL = 390;
export declare const AIRGAP_BULLSEYES_TOTAL = 91;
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

export declare const AirgapDisplayProfile: {
  readonly UNIVERSAL: 0;
  readonly FAST_IPS_OLED: 1;
};
export type AirgapDisplayProfileValue = (typeof AirgapDisplayProfile)[keyof typeof AirgapDisplayProfile];

export declare const AirgapFlags: {
  readonly NONE: 0;
  readonly ENABLE_BEACON_RX: 1;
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
  readonly GRAY8: 0;
  readonly RGB24: 1;
  readonly BGR24: 2;
  readonly RGBA32: 3;
  readonly BGRA32: 4;
  readonly NV12: 5;
  readonly NV21: 6;
  readonly I420: 7;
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
  registrationUs: number;
  resampleDpwUs: number;
  fecDecodeUs: number;
  framesIngested: number;
  framesLocked: number;
}

export interface AirgapManifest {
  fileBytes: number;
  totalBlocks: number;
  blockBytes: number;
  sessionSeed: number;
  displayProfile: AirgapDisplayProfileValue;
  sha256Hex: string;
  sha256: Uint8Array;
  filename: string;
}

export interface AirgapFrameStats {
  status: AirgapStatusValue;
  anchorsDetected: number;
  tilesVisible: number;
  unitsDecodedThisFrame: number;
  unitsMrcCombined: number;
  unitsSicAssisted: number;
  unitsMacRejected: number;
  uniqueBlocksCollected: number;
  blocksNeeded: number;
  transferComplete: boolean;
  detectedDisplayProfile: AirgapDisplayProfileValue;
  estimatedBlendAlpha: number;
  estimatedGhostBeta: number;
  meanPilotSnrDb: number;
  measuredPxPerTile: number;
  cornersXY: Float64Array;
  guidanceFlags: number;
  manifestReady: boolean;
}

export interface AirgapBeaconState {
  rxLocked: boolean;
  ackDone: boolean;
  detectedDisplayProfile?: AirgapDisplayProfileValue;
  sha256Tag: number;
  measuredPxPerTile?: number;
  meanPilotSnrDb?: number;
}

export interface AirgapSenderFeedbackResult {
  status: AirgapStatusValue;
  beaconDetected: boolean;
  peerRxLocked: boolean;
  peerAckDone: boolean;
  peerDisplayProfile: AirgapDisplayProfileValue;
  peerSha256Tag: number;
  transferComplete: boolean;
}

export interface AirgapSenderOptions {
  /** Default: AirgapDisplayProfile.UNIVERSAL (0). */
  displayProfile?: AirgapDisplayProfileValue;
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
  sessionEpoch?: number;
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
  airgap_receiver_config_init(cfgPtr: number): void;
  airgap_sender_config_init(cfgPtr: number): void;
  airgap_sender_workspace_size(cfgPtr: number, payloadBytes: number, outBytesPtr: number): number;
  airgap_sender_init(cfgPtr: number, payloadPtr: number, payloadBytes: number, filenamePtr: number, wsPtr: number, wsBytes: number, outSenderPtr: number): number;
  airgap_sender_manifest(senderPtr: number, outManifestPtr: number): number;
  airgap_sender_render_frame(senderPtr: number, frameSeq: number, targetPtr: number): number;
  airgap_sender_push_beacon(senderPtr: number, imagePtr: number, outResultPtr: number): number;
  airgap_receiver_workspace_size(cfgPtr: number, outBytesPtr: number): number;
  airgap_receiver_init(cfgPtr: number, wsPtr: number, wsBytes: number, outReceiverPtr: number): number;
  airgap_receiver_reset(receiverPtr: number): number;
  airgap_receiver_push_frame(receiverPtr: number, imagePtr: number, metaPtr: number, outStatsPtr: number): number;
  airgap_receiver_manifest(receiverPtr: number, outManifestPtr: number): number;
  airgap_receiver_copy_payload(receiverPtr: number, outPayloadPtr: number, capacityBytes: number, outBytesPtr: number): number;
  airgap_receiver_feedback(receiverPtr: number, outBeaconPtr: number): number;
  airgap_receiver_diagnostics(receiverPtr: number, outDiagPtr: number): number;
  airgap_beacon_render(beaconPtr: number, targetPtr: number): number;
}

export declare class AirgapModule {
  readonly exports: AirgapWasmExports;
  constructor(instance: WebAssembly.Instance);
  abiVersion(): number;
  versionString(): string;
  activeBackend(requested?: AirgapBackendValue): AirgapBackendValue;
  backendName(backend: AirgapBackendValue): string;
  backendAvailable(backend: AirgapBackendValue): boolean;
  renderBeacon(beacon: AirgapBeaconState, width?: number, height?: number, outBuffer?: Uint8Array | null, pixfmt?: AirgapPixelFormatValue): Uint8Array;
  createSender(payload: Uint8Array, opts?: AirgapSenderOptions): AirgapSender;
  createReceiver(opts?: AirgapReceiverOptions): AirgapReceiver;
}

export declare class AirgapSender {
  private constructor();
  readonly width: number;
  readonly height: number;
  readonly isDestroyed: boolean;
  manifest(): AirgapManifest;
  /** Borrowed RGBA pixels. Consume synchronously before another render, memory growth or destroy(). */
  renderFrameView(frameSeq: number): Uint8ClampedArray;
  renderFrame(frameSeq: number, outRgba?: Uint8Array | null, pixfmt?: AirgapPixelFormatValue): Uint8Array;
  pushBeacon(pixels: Uint8Array, width: number, height: number, pixfmt?: AirgapPixelFormatValue, strideBytes?: number): AirgapSenderFeedbackResult;
  destroy(): void;
  free(): void;
}

export declare class AirgapReceiver {
  private constructor();
  readonly isDestroyed: boolean;
  reset(): void;
  pushFrame(pixels: Uint8Array, width: number, height: number, pixfmt?: AirgapPixelFormatValue, strideBytes?: number, discontinuity?: boolean): AirgapFrameStats;
  feedback(): AirgapBeaconState;
  diagnostics(): AirgapReceiverDiagnostics;
  manifest(): AirgapManifest;
  copyPayload(): Uint8Array;
  destroy(): void;
  free(): void;
}

export declare function sanitizeManifestFilename(raw?: string | null): string;
export declare function loadAirgapWasm(source: BufferSource | Uint8Array | Response | string | URL): Promise<AirgapModule>;

/** Return null from readBytes for a tier that is not installed. */
export function loadAirgapWasmAuto(
  readBytes: (filename: string) => ArrayBuffer | Uint8Array | null | PromiseLike<ArrayBuffer | Uint8Array | null>
): Promise<{ tier: "relaxed_simd128" | "simd128" | "scalar"; codec: AirgapModule }>;
