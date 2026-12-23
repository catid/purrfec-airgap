/*
 * purrfec-airgap (AIRGAP_1.0) — TypeScript Definitions for Zero-Import WASM Transceiver
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

export const AIRGAP_ABI_VERSION = 1;
export const AIRGAP_DEFAULT_WIDTH = 1664;
export const AIRGAP_DEFAULT_HEIGHT = 960;
export const AIRGAP_STRIP_COUNT = 8;
export const MAX_WASM_ALLOC = 0x7fffff00;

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
  transferComplete: boolean;
  estimatedBlendAlpha: number;
  estimatedGhostBeta: number;
  estimatedRadialK1: number;
  meanPilotSnrDb: number;
  cornersXY: Float64Array;
}

export interface AirgapSenderOptions {
  preset?: number;
  backend?: number;
  sessionSeed?: number;
  sessionEpoch?: number;
  modulationDepth?: number;
  filename?: string;
}

export interface AirgapReceiverOptions {
  preset?: number;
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
  airgap_sha256(dataPtr: number, bytes: number, outDigest32Ptr: number): number;
  airgap_crc32c(seed: number, dataPtr: number, bytes: number): number;
  airgap_srgb_encode_q12(linearQ12: number): number;
  airgap_fwht8x8_q12(backend: number, inPtr: number, outPtr: number): number;
  airgap_mrc_accumulate_i16(backend: number, accumPtr: number, obsPtr: number, maskPtr: number, count: number): number;
  airgap_sender_workspace_size(cfgPtr: number, payloadBytes: number, outBytesPtr: number): number;
  airgap_sender_init(cfgPtr: number, payloadPtr: number, payloadBytes: number, filenamePtr: number, wsPtr: number, wsBytes: number, outSenderPtr: number): number;
  airgap_sender_manifest(senderPtr: number, outManifestPtr: number): number;
  airgap_sender_render_frame(senderPtr: number, frameSeq: number, pixfmt: number, pixelsOutPtr: number, strideBytes: number, bufferBytes: number): number;
  airgap_receiver_workspace_size(cfgPtr: number, outBytesPtr: number): number;
  airgap_receiver_init(cfgPtr: number, wsPtr: number, wsBytes: number, outReceiverPtr: number): number;
  airgap_receiver_reset(receiverPtr: number): number;
  airgap_receiver_ingest_frame(receiverPtr: number, pixfmt: number, pixelsPtr: number, width: number, height: number, strideBytes: number, outStatsPtr: number): number;
  airgap_receiver_manifest(receiverPtr: number, outManifestPtr: number): number;
  airgap_receiver_copy_payload(receiverPtr: number, outPayloadPtr: number, capacityBytes: number, outBytesPtr: number): number;
}

export declare class AirgapModule {
  readonly exports: AirgapWasmExports;
  constructor(instance: WebAssembly.Instance);
  abiVersion(): number;
  versionString(): string;
  activeBackend(requested?: number): number;
  backendName(backend: number): string;
  presetInfo(preset: number): AirgapPresetInfo;
  sha256(data: Uint8Array): Uint8Array;
  crc32c(data: Uint8Array, seed?: number): number;
  fwht8x8(inQ12: Int16Array, backend?: number): Int16Array;
  createSender(payload: Uint8Array, opts?: AirgapSenderOptions): AirgapSender;
  createReceiver(opts?: AirgapReceiverOptions): AirgapReceiver;
}

export declare class AirgapSender {
  readonly width: number;
  readonly height: number;
  readonly isDestroyed: boolean;
  manifest(): AirgapManifest;
  renderFrame(frameSeq: number, outRgba?: Uint8Array, pixfmt?: number): Uint8Array;
  destroy(): void;
  free(): void;
}

export declare class AirgapReceiver {
  readonly isDestroyed: boolean;
  reset(): void;
  ingestFrame(pixels: Uint8Array, width: number, height: number, pixfmt?: number, strideBytes?: number): AirgapFrameStats;
  manifest(): AirgapManifest;
  copyPayload(): Uint8Array;
  destroy(): void;
  free(): void;
}

export declare function loadAirgapWasm(source: BufferSource | Response | string | URL): Promise<AirgapModule>;
