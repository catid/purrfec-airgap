/*
 * purrfec-airgap (AIRGAP_1.0) — Zero-Dependency ESM Wrapper for Freestanding WASM
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

export const AIRGAP_ABI_VERSION = 1;
export const AIRGAP_DEFAULT_WIDTH = 1664;
export const AIRGAP_DEFAULT_HEIGHT = 960;
export const AIRGAP_STRIP_COUNT = 8;
export const AIRGAP_MAX_TRANSFER_BYTES = 33554432;
export const MAX_WASM_ALLOC = 0x7fffff00;

export const AirgapStatus = Object.freeze({
  OK: 0,
  NEED_MORE: 1,
  COMPLETE: 2,
  ERR_INVALID_ARG: -1,
  ERR_ABI_MISMATCH: -2,
  ERR_BUFFER_TOO_SMALL: -3,
  ERR_UNALIGNED_WORKSPACE: -4,
  ERR_UNSUPPORTED_BACKEND: -5,
  ERR_CORRUPT_PAYLOAD: -6,
  ERR_INTERNAL: -7,
});

export const AirgapPreset = Object.freeze({
  SAFE: 0,
  BALANCED: 1,
  TURBO: 2,
  NAIVE_CONTROL: 3,
  CONTINUOUS: 4,
});

export const AirgapGrid = Object.freeze({
  AUTO: 0,
  COARSE_69X40: 1,
  WIDE_104X60: 2,
  MED_138X80: 3,
  DENSE_208X120: 4,
});

export const AirgapFlags = Object.freeze({
  NONE: 0,
  ENABLE_BEACON_RX: 1,
  ADAPTIVE_STREAM: 2,
  CONTINUOUS_FAR: 4,
});

export const AirgapBackend = Object.freeze({
  AUTO: 0,
  SCALAR: 1,
  AVX2: 2,
  AVX512BW: 3,
  NEON: 4,
  WASM_SIMD128: 5,
});

export const AirgapPixelFormat = Object.freeze({
  RGBA8: 0,
  RGB8: 1,
  BGRA8: 2,
  GRAY8: 3,
});

export const AirgapLockMode = Object.freeze({
  NONE: 0,
  ONE_ANCHOR: 1,
  TWO_ANCHOR: 2,
  MULTI_ANCHOR: 3,
  BORDER: 4,
});

const REQUIRED_EXPORTS = [
  "memory",
  "malloc",
  "free",
  "airgap_abi_version",
  "airgap_version_string",
  "airgap_status_string",
  "airgap_available_backends",
  "airgap_active_backend",
  "airgap_backend_name",
  "airgap_backend_available",
  "airgap_config_init",
  "airgap_preset_info",
  "airgap_grid_info",
  "airgap_sha256",
  "airgap_crc32c",
  "airgap_srgb_encode_q12",
  "airgap_fwht8x8_q12",
  "airgap_mrc_accumulate_i16",
  "airgap_sender_workspace_size",
  "airgap_sender_init",
  "airgap_sender_manifest",
  "airgap_sender_render_frame",
  "airgap_sender_ingest_beacon",
  "airgap_receiver_workspace_size",
  "airgap_receiver_init",
  "airgap_receiver_reset",
  "airgap_receiver_ingest_frame",
  "airgap_receiver_manifest",
  "airgap_receiver_copy_payload",
  "airgap_receiver_feedback",
  "airgap_receiver_diagnostics",
  "airgap_beacon_render",
];

const textDecoder = new TextDecoder("utf-8");
const textEncoder = new TextEncoder();

function checkAllocSize(bytes) {
  if (typeof bytes !== "number" || !Number.isSafeInteger(bytes) || bytes < 0 || bytes > MAX_WASM_ALLOC) {
    throw new RangeError(`Invalid WASM allocation size: ${bytes}`);
  }
}

function checkUint32Opt(val, name) {
  if (typeof val !== "number" || !Number.isInteger(val) || val < 0 || val > 0xffffffff) {
    throw new RangeError(`Invalid ${name}: ${val}`);
  }
  return val >>> 0;
}

function wasmAlloc(ex, bytes) {
  checkAllocSize(bytes);
  const actual = bytes === 0 ? 1 : bytes;
  const ptr = ex.malloc(actual) >>> 0;
  if (ptr === 0) {
    throw new Error(`WASM malloc(${actual}) returned NULL (out of linear memory)`);
  }
  return ptr;
}

function wasmAllocAligned64(ex, bytes) {
  checkAllocSize(bytes);
  if (bytes > MAX_WASM_ALLOC - 64) {
    throw new RangeError(`Aligned allocation size overflow: ${bytes}`);
  }
  const rawPtr = wasmAlloc(ex, bytes + 64);
  const alignedPtr = ((rawPtr + 63) & ~63) >>> 0;
  return { rawPtr, alignedPtr };
}

// Snapshot caller TypedArray views backed by ex.memory.buffer BEFORE any wasmAlloc() call
// so WebAssembly memory.grow() never detaches the source view mid-call ([R4-AIR-P1-02]).
function snapshotU8IfWasmBacked(ex, view, byteLen = view.byteLength) {
  if (view.buffer === ex.memory.buffer) {
    return view.slice(0, byteLen);
  }
  return byteLen === view.byteLength ? view : view.subarray(0, byteLen);
}

function snapshotI16IfWasmBacked(ex, view) {
  if (view.buffer === ex.memory.buffer) {
    return new Int16Array(view);
  }
  return view;
}

function writeOutBufferSafe(ex, src, outBuffer, outWasWasm, outByteOffset, needed) {
  if (outBuffer === null) {
    const copy = new Uint8Array(needed);
    copy.set(src);
    return copy;
  }
  if (outWasWasm && outBuffer.buffer !== ex.memory.buffer) {
    const refreshed = new Uint8Array(ex.memory.buffer, outByteOffset, needed);
    refreshed.set(src);
    return refreshed;
  }
  outBuffer.set(src);
  return outBuffer;
}

function readCString(ex, ptr) {
  const uptr = ptr >>> 0;
  if (uptr === 0) return "";
  const u8 = new Uint8Array(ex.memory.buffer);
  let end = uptr;
  while (end < u8.length && u8[end] !== 0) end++;
  return textDecoder.decode(u8.subarray(uptr, end));
}

function toHex(u8) {
  let s = "";
  for (let i = 0; i < u8.length; i++) {
    s += u8[i].toString(16).padStart(2, "0");
  }
  return s;
}

function bytesPerPixel(pixfmt) {
  if (pixfmt === AirgapPixelFormat.RGBA8 || pixfmt === AirgapPixelFormat.BGRA8) return 4;
  if (pixfmt === AirgapPixelFormat.RGB8) return 3;
  if (pixfmt === AirgapPixelFormat.GRAY8) return 1;
  throw new RangeError(`Unsupported pixel format: ${pixfmt}`);
}

function readManifestStruct(ex, ptr) {
  const base = ptr >>> 0;
  const dv = new DataView(ex.memory.buffer, base, 72);
  const u8 = new Uint8Array(ex.memory.buffer, base, 72);
  const lo = dv.getUint32(0, true);
  const hi = dv.getUint32(4, true);
  const fileBytes = hi * 4294967296 + lo;
  const totalBlocks = dv.getUint32(8, true);
  const blockBytes = dv.getUint32(12, true);
  const sessionSeed = dv.getUint32(16, true);
  const preset = dv.getUint32(20, true);
  const sha256 = new Uint8Array(32);
  sha256.set(u8.subarray(24, 56));
  let fnEnd = 56;
  while (fnEnd < 72 && u8[fnEnd] !== 0) fnEnd++;
  const filename = textDecoder.decode(u8.subarray(56, fnEnd));
  return {
    fileBytes,
    totalBlocks,
    blockBytes,
    sessionSeed,
    preset,
    sha256Hex: toHex(sha256),
    sha256,
    filename,
  };
}

export class AirgapSender {
  #ex;
  #wsRawPtr = 0;
  #handlePtr = 0;
  #fbPtr = 0;
  #fbCap = 0;
  #camPtr = 0;
  #camCap = 0;
  #destroyed = false;

  constructor(ex, wsRawPtr, handlePtr) {
    this.#ex = ex;
    this.#wsRawPtr = wsRawPtr >>> 0;
    this.#handlePtr = handlePtr >>> 0;
  }

  #ensureLive() {
    if (this.#destroyed || this.#handlePtr === 0) {
      throw new Error("AirgapSender has already been destroyed");
    }
  }

  get isDestroyed() {
    return this.#destroyed;
  }

  get width() {
    this.#ensureLive();
    return AIRGAP_DEFAULT_WIDTH;
  }

  get height() {
    this.#ensureLive();
    return AIRGAP_DEFAULT_HEIGHT;
  }

  manifest() {
    this.#ensureLive();
    let ptr = 0;
    try {
      ptr = wasmAlloc(this.#ex, 72);
      const st = this.#ex.airgap_sender_manifest(this.#handlePtr, ptr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_sender_manifest failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      }
      return readManifestStruct(this.#ex, ptr);
    } finally {
      if (ptr !== 0) this.#ex.free(ptr);
    }
  }

  renderFrame(frameSeq, outBuffer = null, pixfmt = AirgapPixelFormat.RGBA8) {
    this.#ensureLive();
    const seq32 = checkUint32Opt(frameSeq, "frameSeq");
    const bpp = bytesPerPixel(pixfmt);
    const stride = AIRGAP_DEFAULT_WIDTH * bpp;
    const needed = stride * AIRGAP_DEFAULT_HEIGHT;
    if (outBuffer !== null && !(outBuffer instanceof Uint8Array)) {
      throw new TypeError("outBuffer must be a Uint8Array or null");
    }
    if (outBuffer !== null && outBuffer.byteLength < needed) {
      throw new RangeError(`outBuffer too small: ${outBuffer.byteLength} < ${needed}`);
    }
    const outWasWasm = outBuffer !== null && outBuffer.buffer === this.#ex.memory.buffer;
    const outByteOffset = outWasWasm ? outBuffer.byteOffset : 0;

    if (this.#fbCap < needed) {
      const nextPtr = wasmAlloc(this.#ex, needed);
      if (this.#fbPtr !== 0) this.#ex.free(this.#fbPtr);
      this.#fbPtr = nextPtr;
      this.#fbCap = needed;
    }

    const st = this.#ex.airgap_sender_render_frame(
      this.#handlePtr, seq32, pixfmt >>> 0, this.#fbPtr, stride, needed
    );
    if (st !== AirgapStatus.OK) {
      throw new Error(`airgap_sender_render_frame failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
    }
    const src = new Uint8Array(this.#ex.memory.buffer, this.#fbPtr, needed);
    return writeOutBufferSafe(this.#ex, src, outBuffer, outWasWasm, outByteOffset, needed);
  }

  ingestBeacon(pixels, width, height, pixfmt = AirgapPixelFormat.RGBA8, strideBytes = 0) {
    this.#ensureLive();
    if (!(pixels instanceof Uint8Array)) {
      throw new TypeError("pixels must be a Uint8Array");
    }
    if (!Number.isInteger(width) || !Number.isInteger(height) || width < 160 || height < 96) {
      throw new RangeError(`Invalid beacon camera dimensions: ${width}x${height}`);
    }
    const bpp = bytesPerPixel(pixfmt);
    const minStride = width * bpp;
    const stride = strideBytes === 0 ? minStride : strideBytes;
    if (!Number.isInteger(stride) || stride < minStride) {
      throw new RangeError(`Invalid strideBytes: ${stride} < ${minStride}`);
    }
    const needed = stride * (height - 1) + minStride;
    if (pixels.byteLength < needed || needed > MAX_WASM_ALLOC) {
      throw new RangeError(`Beacon pixel buffer too small: ${pixels.byteLength} < ${needed}`);
    }

    const safePixels = snapshotU8IfWasmBacked(this.#ex, pixels, needed);

    if (this.#camCap < needed) {
      const nextPtr = wasmAlloc(this.#ex, needed);
      if (this.#camPtr !== 0) this.#ex.free(this.#camPtr);
      this.#camPtr = nextPtr;
      this.#camCap = needed;
    }

    let resPtr = 0;
    try {
      resPtr = wasmAlloc(this.#ex, 32);
      new Uint8Array(this.#ex.memory.buffer, this.#camPtr, needed).set(safePixels);
      const st = this.#ex.airgap_sender_ingest_beacon(
        this.#handlePtr, pixfmt >>> 0, this.#camPtr, width >>> 0, height >>> 0, stride >>> 0, resPtr
      );
      if (st < 0) {
        throw new Error(`airgap_sender_ingest_beacon failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      }
      const dv = new DataView(this.#ex.memory.buffer, resPtr, 32);
      return {
        status: st,
        beaconDetected: dv.getUint32(0, true) !== 0,
        activeGrid: dv.getUint32(4, true),
        activePreset: dv.getUint32(8, true),
        gridOrPresetChanged: dv.getUint32(12, true) !== 0,
        peerRxLocked: dv.getUint32(16, true) !== 0,
        transferComplete: dv.getUint32(20, true) !== 0,
        peerSha256Tag: dv.getUint32(24, true),
      };
    } finally {
      if (resPtr !== 0) this.#ex.free(resPtr);
    }
  }

  destroy() {
    if (this.#destroyed) return;
    this.#destroyed = true;
    if (this.#camPtr !== 0) {
      this.#ex.free(this.#camPtr);
      this.#camPtr = 0;
      this.#camCap = 0;
    }
    if (this.#fbPtr !== 0) {
      this.#ex.free(this.#fbPtr);
      this.#fbPtr = 0;
      this.#fbCap = 0;
    }
    if (this.#wsRawPtr !== 0) {
      this.#ex.free(this.#wsRawPtr);
      this.#wsRawPtr = 0;
    }
    this.#handlePtr = 0;
  }

  free() {
    this.destroy();
  }
}

export class AirgapReceiver {
  #ex;
  #wsRawPtr = 0;
  #handlePtr = 0;
  #framePtr = 0;
  #frameCap = 0;
  #statsPtr = 0;
  #destroyed = false;

  constructor(ex, wsRawPtr, handlePtr, statsPtr) {
    this.#ex = ex;
    this.#wsRawPtr = wsRawPtr >>> 0;
    this.#handlePtr = handlePtr >>> 0;
    this.#statsPtr = statsPtr >>> 0;
  }

  #ensureLive() {
    if (this.#destroyed || this.#handlePtr === 0) {
      throw new Error("AirgapReceiver has already been destroyed");
    }
  }

  get isDestroyed() {
    return this.#destroyed;
  }

  reset() {
    this.#ensureLive();
    const st = this.#ex.airgap_receiver_reset(this.#handlePtr);
    if (st !== AirgapStatus.OK) {
      throw new Error(`airgap_receiver_reset failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
    }
  }

  ingestFrame(pixels, width, height, pixfmt = AirgapPixelFormat.RGBA8, strideBytes = 0) {
    this.#ensureLive();
    if (!(pixels instanceof Uint8Array)) {
      throw new TypeError("pixels must be a Uint8Array");
    }
    if (!Number.isInteger(width) || !Number.isInteger(height) || width < 160 || height < 120) {
      throw new RangeError(`Invalid camera dimensions: ${width}x${height}`);
    }
    const bpp = bytesPerPixel(pixfmt);
    const minStride = width * bpp;
    const stride = strideBytes === 0 ? minStride : strideBytes;
    if (!Number.isInteger(stride) || stride < minStride) {
      throw new RangeError(`Invalid strideBytes: ${stride} < ${minStride}`);
    }
    const needed = stride * (height - 1) + minStride;
    if (pixels.byteLength < needed || needed > MAX_WASM_ALLOC) {
      throw new RangeError(`Pixel buffer too small: ${pixels.byteLength} < ${needed}`);
    }

    const safePixels = snapshotU8IfWasmBacked(this.#ex, pixels, needed);

    if (this.#frameCap < needed) {
      const nextPtr = wasmAlloc(this.#ex, needed);
      if (this.#framePtr !== 0) this.#ex.free(this.#framePtr);
      this.#framePtr = nextPtr;
      this.#frameCap = needed;
    }

    new Uint8Array(this.#ex.memory.buffer, this.#framePtr, needed).set(safePixels);
    const st = this.#ex.airgap_receiver_ingest_frame(
      this.#handlePtr, pixfmt >>> 0, this.#framePtr, width >>> 0, height >>> 0, stride >>> 0, this.#statsPtr
    );
    if (st < 0) {
      throw new Error(`airgap_receiver_ingest_frame failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
    }

    const dv = new DataView(this.#ex.memory.buffer, this.#statsPtr, 152);
    const cornersXY = new Float64Array(8);
    for (let i = 0; i < 8; i++) {
      cornersXY[i] = dv.getFloat64(88 + i * 8, true);
    }
    return {
      status: st,
      anchorsDetected: dv.getUint32(0, true),
      saddlesTracked: dv.getUint32(4, true),
      stripsDecodedThisFrame: dv.getUint32(8, true),
      stripsMrcCombinedThisFrame: dv.getUint32(12, true),
      stripsDfgcApplied: dv.getUint32(16, true),
      stripsVtcRejected: dv.getUint32(20, true),
      uniqueBlocksCollected: dv.getUint32(24, true),
      blocksNeeded: dv.getUint32(28, true),
      detectedPreset: dv.getUint32(32, true),
      detectedGrid: dv.getUint32(36, true),
      transferComplete: dv.getUint32(40, true) !== 0,
      recommendedGrid: dv.getUint32(44, true),
      estimatedBlendAlpha: dv.getFloat64(48, true),
      estimatedGhostBeta: dv.getFloat64(56, true),
      estimatedRadialK1: dv.getFloat64(64, true),
      meanPilotSnrDb: dv.getFloat64(72, true),
      measuredPxPerCell: dv.getFloat64(80, true),
      cornersXY,
    };
  }

  feedback() {
    this.#ensureLive();
    let ptr = 0;
    try {
      ptr = wasmAlloc(this.#ex, 40);
      const st = this.#ex.airgap_receiver_feedback(this.#handlePtr, ptr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_receiver_feedback failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      }
      const dv = new DataView(this.#ex.memory.buffer, ptr, 40);
      return {
        recommendedGrid: dv.getUint32(0, true),
        recommendedPreset: dv.getUint32(4, true),
        rxLocked: dv.getUint32(8, true) !== 0,
        ackDone: dv.getUint32(12, true) !== 0,
        sha256Tag: dv.getUint32(16, true),
        feedbackBits16: dv.getUint32(20, true),
        measuredPxPerCell: dv.getFloat64(24, true),
        meanPilotSnrDb: dv.getFloat64(32, true),
      };
    } finally {
      if (ptr !== 0) this.#ex.free(ptr);
    }
  }

  diagnostics() {
    this.#ensureLive();
    let ptr = 0;
    try {
      ptr = wasmAlloc(this.#ex, 256);
      const st = this.#ex.airgap_receiver_diagnostics(this.#handlePtr, ptr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_receiver_diagnostics failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      }
      const dv = new DataView(this.#ex.memory.buffer, ptr, 256);
      const bandSnrDb = [0, 1, 2, 3].map((i) => dv.getFloat64(80 + i * 8, true));
      const levelSnrDb = [0, 1, 2, 3, 4, 5].map((i) => dv.getFloat64(112 + i * 8, true));
      const levelDecodedFrame = [0, 1, 2, 3, 4, 5].map((i) => dv.getUint32(160 + i * 4, true));
      const levelDecodedTotal = [0, 1, 2, 3, 4, 5].map((i) => dv.getUint32(184 + i * 4, true));
      const levelRejectedTotal = [0, 1, 2, 3, 4, 5].map((i) => dv.getUint32(208 + i * 4, true));
      return {
        cornerMask: dv.getUint32(0, true),
        lockMode: dv.getUint32(4, true),
        reprojRmsPx: dv.getFloat64(8, true),
        tilesTotal: dv.getUint32(16, true),
        tilesVisible: dv.getUint32(20, true),
        tilesCropped: dv.getUint32(24, true),
        tilesGlared: dv.getUint32(28, true),
        hdrBandMask: dv.getUint32(32, true),
        hdrTopOk: dv.getUint8(36) !== 0,
        hdrMidOk: dv.getUint8(37) !== 0,
        hdrBotOk: dv.getUint8(38) !== 0,
        hdrPhasesValid: dv.getUint8(39),
        hdrPhase0Fseq: dv.getUint32(40, true),
        hdrPhase1Fseq: dv.getUint32(44, true),
        fseqDelta: dv.getInt32(48, true),
        activeResampleGrid: dv.getUint32(52, true),
        stairMinDn: dv.getFloat64(56, true),
        stairMaxDn: dv.getFloat64(64, true),
        glarePct: dv.getFloat64(72, true),
        bandSnrDb,
        levelSnrDb,
        levelDecodedFrame,
        levelDecodedTotal,
        levelRejectedTotal,
        caracalUs: dv.getUint32(232, true),
        resampleDpwUs: dv.getUint32(236, true),
        fecDecodeUs: dv.getUint32(240, true),
        framesIngested: dv.getUint32(244, true),
        framesLocked: dv.getUint32(248, true),
      };
    } finally {
      if (ptr !== 0) this.#ex.free(ptr);
    }
  }

  manifest() {
    this.#ensureLive();
    let ptr = 0;
    try {
      ptr = wasmAlloc(this.#ex, 72);
      const st = this.#ex.airgap_receiver_manifest(this.#handlePtr, ptr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_receiver_manifest failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      }
      return readManifestStruct(this.#ex, ptr);
    } finally {
      if (ptr !== 0) this.#ex.free(ptr);
    }
  }

  copyPayload() {
    this.#ensureLive();
    const man = this.manifest();
    const len = man.fileBytes;
    checkAllocSize(len);
    let outPtr = 0;
    let szPtr = 0;
    try {
      outPtr = wasmAlloc(this.#ex, len === 0 ? 1 : len);
      szPtr = wasmAlloc(this.#ex, 8);
      const st = this.#ex.airgap_receiver_copy_payload(this.#handlePtr, outPtr, len, szPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_receiver_copy_payload failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      }
      const actual = new DataView(this.#ex.memory.buffer, szPtr, 4).getUint32(0, true);
      const res = new Uint8Array(actual);
      if (actual > 0) {
        res.set(new Uint8Array(this.#ex.memory.buffer, outPtr, actual));
      }
      return res;
    } finally {
      if (szPtr !== 0) this.#ex.free(szPtr);
      if (outPtr !== 0) this.#ex.free(outPtr);
    }
  }

  destroy() {
    if (this.#destroyed) return;
    this.#destroyed = true;
    if (this.#framePtr !== 0) {
      this.#ex.free(this.#framePtr);
      this.#framePtr = 0;
      this.#frameCap = 0;
    }
    if (this.#statsPtr !== 0) {
      this.#ex.free(this.#statsPtr);
      this.#statsPtr = 0;
    }
    if (this.#wsRawPtr !== 0) {
      this.#ex.free(this.#wsRawPtr);
      this.#wsRawPtr = 0;
    }
    this.#handlePtr = 0;
  }

  free() {
    this.destroy();
  }
}

export class AirgapModule {
  constructor(instance) {
    if (!instance || !instance.exports) {
      throw new TypeError("Invalid WebAssembly.Instance");
    }
    for (const name of REQUIRED_EXPORTS) {
      if (!(name in instance.exports)) {
        throw new Error(`Missing required AIRGAP_1.0 WASM export: ${name}`);
      }
    }
    this.exports = instance.exports;
    const abi = this.exports.airgap_abi_version() >>> 0;
    if (abi !== AIRGAP_ABI_VERSION) {
      throw new Error(`AIRGAP ABI mismatch: expected ${AIRGAP_ABI_VERSION}, got ${abi}`);
    }
  }

  abiVersion() {
    return this.exports.airgap_abi_version() >>> 0;
  }

  versionString() {
    return readCString(this.exports, this.exports.airgap_version_string());
  }

  activeBackend(requested = AirgapBackend.AUTO) {
    return this.exports.airgap_active_backend(checkUint32Opt(requested, "requested"));
  }

  backendName(backend) {
    return readCString(this.exports, this.exports.airgap_backend_name(checkUint32Opt(backend, "backend")));
  }

  presetInfo(preset) {
    const p32 = checkUint32Opt(preset, "preset");
    let ptr = 0;
    try {
      ptr = wasmAlloc(this.exports, 32);
      const st = this.exports.airgap_preset_info(p32, ptr);
      if (st !== AirgapStatus.OK) {
        throw new RangeError(`Invalid preset: ${preset}`);
      }
      const dv = new DataView(this.exports.memory.buffer, ptr, 32);
      return {
        preset: dv.getUint32(0, true),
        phaseCount: dv.getUint32(4, true),
        bitsPerCell: dv.getUint32(8, true),
        stripCount: dv.getUint32(12, true),
        stripPayloadBytes: dv.getUint32(16, true),
        framePayloadBytes: dv.getUint32(20, true),
        innerWireBits: dv.getUint32(24, true),
        innerDataBytes: dv.getUint32(28, true),
      };
    } finally {
      if (ptr !== 0) this.exports.free(ptr);
    }
  }

  gridInfo(grid) {
    const g32 = checkUint32Opt(grid, "grid");
    let ptr = 0;
    try {
      ptr = wasmAlloc(this.exports, 32);
      const st = this.exports.airgap_grid_info(g32, ptr);
      if (st !== AirgapStatus.OK) {
        throw new RangeError(`Invalid grid: ${grid}`);
      }
      const dv = new DataView(this.exports.memory.buffer, ptr, 32);
      return {
        grid: dv.getUint32(0, true),
        cellPixels: dv.getUint32(4, true),
        gridCols: dv.getUint32(8, true),
        gridRows: dv.getUint32(12, true),
        stripCount: dv.getUint32(16, true),
        stripCellRows: dv.getUint32(20, true),
        anchorPixels: dv.getUint32(24, true),
        dataCellsPerStrip: dv.getUint32(28, true),
      };
    } finally {
      if (ptr !== 0) this.exports.free(ptr);
    }
  }

  renderBeacon(beacon, width = 640, height = 360, outBuffer = null, pixfmt = AirgapPixelFormat.RGBA8) {
    if (!beacon || typeof beacon !== "object") {
      throw new TypeError("beacon must be an object");
    }
    if (!Number.isInteger(width) || !Number.isInteger(height) || width < 180 || height < 96) {
      throw new RangeError(`Invalid beacon dimensions: ${width}x${height}`);
    }
    const bpp = bytesPerPixel(pixfmt);
    const stride = width * bpp;
    const needed = stride * height;
    checkAllocSize(needed);
    if (outBuffer !== null && !(outBuffer instanceof Uint8Array)) {
      throw new TypeError("outBuffer must be a Uint8Array or null");
    }
    if (outBuffer !== null && outBuffer.byteLength < needed) {
      throw new RangeError(`outBuffer too small: ${outBuffer.byteLength} < ${needed}`);
    }
    const outWasWasm = outBuffer !== null && outBuffer.buffer === this.exports.memory.buffer;
    const outByteOffset = outWasWasm ? outBuffer.byteOffset : 0;

    let bPtr = 0;
    let fbPtr = 0;
    try {
      bPtr = wasmAlloc(this.exports, 40);
      fbPtr = wasmAlloc(this.exports, needed);
      const dv = new DataView(this.exports.memory.buffer, bPtr, 40);
      dv.setUint32(0, checkUint32Opt(beacon.recommendedGrid ?? AirgapGrid.WIDE_104X60, "recommendedGrid"), true);
      dv.setUint32(4, checkUint32Opt(beacon.recommendedPreset ?? AirgapPreset.SAFE, "recommendedPreset"), true);
      dv.setUint32(8, beacon.rxLocked ? 1 : 0, true);
      dv.setUint32(12, beacon.ackDone ? 1 : 0, true);
      dv.setUint32(16, checkUint32Opt(beacon.sha256Tag ?? 0, "sha256Tag"), true);
      dv.setUint32(20, checkUint32Opt(beacon.feedbackBits16 ?? 0, "feedbackBits16"), true);
      dv.setFloat64(24, Number(beacon.measuredPxPerCell ?? 0), true);
      dv.setFloat64(32, Number(beacon.meanPilotSnrDb ?? 0), true);

      const st = this.exports.airgap_beacon_render(
        bPtr, pixfmt >>> 0, width >>> 0, height >>> 0, fbPtr, stride >>> 0, needed >>> 0
      );
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_beacon_render failed: ${readCString(this.exports, this.exports.airgap_status_string(st))}`);
      }
      const src = new Uint8Array(this.exports.memory.buffer, fbPtr, needed);
      return writeOutBufferSafe(this.exports, src, outBuffer, outWasWasm, outByteOffset, needed);
    } finally {
      if (fbPtr !== 0) this.exports.free(fbPtr);
      if (bPtr !== 0) this.exports.free(bPtr);
    }
  }

  sha256(data) {
    if (!(data instanceof Uint8Array)) {
      throw new TypeError("data must be a Uint8Array");
    }
    checkAllocSize(data.byteLength);
    const safeData = snapshotU8IfWasmBacked(this.exports, data);
    let inPtr = 0;
    let outPtr = 0;
    try {
      inPtr = wasmAlloc(this.exports, safeData.byteLength);
      outPtr = wasmAlloc(this.exports, 32);
      if (safeData.byteLength > 0) {
        new Uint8Array(this.exports.memory.buffer, inPtr, safeData.byteLength).set(safeData);
      }
      const st = this.exports.airgap_sha256(inPtr, safeData.byteLength >>> 0, outPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error("airgap_sha256 failed");
      }
      const out = new Uint8Array(32);
      out.set(new Uint8Array(this.exports.memory.buffer, outPtr, 32));
      return out;
    } finally {
      if (outPtr !== 0) this.exports.free(outPtr);
      if (inPtr !== 0) this.exports.free(inPtr);
    }
  }

  crc32c(data, seed = 0) {
    if (!(data instanceof Uint8Array)) {
      throw new TypeError("data must be a Uint8Array");
    }
    checkAllocSize(data.byteLength);
    const seed32 = checkUint32Opt(seed, "seed");
    const safeData = snapshotU8IfWasmBacked(this.exports, data);
    let inPtr = 0;
    try {
      inPtr = wasmAlloc(this.exports, safeData.byteLength);
      if (safeData.byteLength > 0) {
        new Uint8Array(this.exports.memory.buffer, inPtr, safeData.byteLength).set(safeData);
      }
      return this.exports.airgap_crc32c(seed32, inPtr, safeData.byteLength >>> 0) >>> 0;
    } finally {
      if (inPtr !== 0) this.exports.free(inPtr);
    }
  }

  fwht8x8(inQ12, backend = AirgapBackend.AUTO) {
    if (!(inQ12 instanceof Int16Array) || inQ12.length !== 64) {
      throw new RangeError("inQ12 must be an Int16Array of length 64");
    }
    const b32 = checkUint32Opt(backend, "backend");
    const safeIn = snapshotI16IfWasmBacked(this.exports, inQ12);
    let inPtr = 0;
    let outPtr = 0;
    try {
      inPtr = wasmAlloc(this.exports, 128);
      outPtr = wasmAlloc(this.exports, 128);
      new Int16Array(this.exports.memory.buffer, inPtr, 64).set(safeIn);
      const st = this.exports.airgap_fwht8x8_q12(b32, inPtr, outPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_fwht8x8_q12 failed (${st})`);
      }
      const res = new Int16Array(64);
      res.set(new Int16Array(this.exports.memory.buffer, outPtr, 64));
      return res;
    } finally {
      if (outPtr !== 0) this.exports.free(outPtr);
      if (inPtr !== 0) this.exports.free(inPtr);
    }
  }

  createSender(payload, opts = {}) {
    if (!(payload instanceof Uint8Array)) {
      throw new TypeError("payload must be a Uint8Array");
    }
    if (!opts || typeof opts !== "object") {
      throw new TypeError("opts must be an object");
    }
    checkAllocSize(payload.byteLength);
    const safePayload = snapshotU8IfWasmBacked(this.exports, payload);

    let cfgPtr = 0;
    let szPtr = 0;
    let outHndPtr = 0;
    let payloadPtr = 0;
    let fnPtr = 0;
    let wsRawPtr = 0;

    try {
      cfgPtr = wasmAlloc(this.exports, 64);
      szPtr = wasmAlloc(this.exports, 8);
      outHndPtr = wasmAlloc(this.exports, 8);

      this.exports.airgap_config_init(cfgPtr);
      const dv = new DataView(this.exports.memory.buffer, cfgPtr, 64);
      if (opts.preset !== undefined) dv.setUint32(8, checkUint32Opt(opts.preset, "preset"), true);
      if (opts.backend !== undefined) dv.setUint32(12, checkUint32Opt(opts.backend, "backend"), true);
      if (opts.maxCameraWidth !== undefined) dv.setUint32(24, checkUint32Opt(opts.maxCameraWidth, "maxCameraWidth"), true);
      if (opts.maxCameraHeight !== undefined) dv.setUint32(28, checkUint32Opt(opts.maxCameraHeight, "maxCameraHeight"), true);
      const maxXfer = opts.maxTransferBytes !== undefined
        ? opts.maxTransferBytes
        : Math.min(AIRGAP_MAX_TRANSFER_BYTES, Math.max(1048576, safePayload.byteLength));
      checkAllocSize(maxXfer);
      dv.setUint32(32, maxXfer >>> 0, true);
      dv.setUint32(36, Math.floor(maxXfer / 4294967296) >>> 0, true);
      if (opts.sessionSeed !== undefined) dv.setUint32(40, checkUint32Opt(opts.sessionSeed, "sessionSeed"), true);
      if (opts.sessionEpoch !== undefined) dv.setUint32(44, checkUint32Opt(opts.sessionEpoch, "sessionEpoch"), true);
      if (opts.grid !== undefined) dv.setUint32(48, checkUint32Opt(opts.grid, "grid"), true);
      if (opts.flags !== undefined) dv.setUint32(52, checkUint32Opt(opts.flags, "flags"), true);
      if (opts.modulationDepth !== undefined) {
        const md = Number(opts.modulationDepth);
        if (!Number.isFinite(md)) throw new RangeError(`Invalid modulationDepth: ${opts.modulationDepth}`);
        dv.setFloat64(56, md, true);
      }

      let st = this.exports.airgap_sender_workspace_size(cfgPtr, safePayload.byteLength >>> 0, szPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_sender_workspace_size failed: ${readCString(this.exports, this.exports.airgap_status_string(st))}`);
      }
      const wsBytes = new DataView(this.exports.memory.buffer, szPtr, 4).getUint32(0, true);
      const ws = wasmAllocAligned64(this.exports, wsBytes);
      wsRawPtr = ws.rawPtr;

      payloadPtr = wasmAlloc(this.exports, safePayload.byteLength);
      if (safePayload.byteLength > 0) {
        new Uint8Array(this.exports.memory.buffer, payloadPtr, safePayload.byteLength).set(safePayload);
      }

      const fnBytes = textEncoder.encode(String(opts.filename ?? "transfer.bin"));
      fnPtr = wasmAlloc(this.exports, fnBytes.byteLength + 1);
      const fnView = new Uint8Array(this.exports.memory.buffer, fnPtr, fnBytes.byteLength + 1);
      fnView.set(fnBytes);
      fnView[fnBytes.byteLength] = 0;

      st = this.exports.airgap_sender_init(
        cfgPtr, payloadPtr, safePayload.byteLength >>> 0, fnPtr,
        ws.alignedPtr, wsBytes >>> 0, outHndPtr
      );
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_sender_init failed: ${readCString(this.exports, this.exports.airgap_status_string(st))}`);
      }
      const handlePtr = new DataView(this.exports.memory.buffer, outHndPtr, 4).getUint32(0, true);
      const sender = new AirgapSender(this.exports, wsRawPtr, handlePtr);
      wsRawPtr = 0;
      return sender;
    } finally {
      if (wsRawPtr !== 0) this.exports.free(wsRawPtr);
      if (fnPtr !== 0) this.exports.free(fnPtr);
      if (payloadPtr !== 0) this.exports.free(payloadPtr);
      if (outHndPtr !== 0) this.exports.free(outHndPtr);
      if (szPtr !== 0) this.exports.free(szPtr);
      if (cfgPtr !== 0) this.exports.free(cfgPtr);
    }
  }

  createReceiver(opts = {}) {
    if (!opts || typeof opts !== "object") {
      throw new TypeError("opts must be an object");
    }
    let cfgPtr = 0;
    let szPtr = 0;
    let outHndPtr = 0;
    let wsRawPtr = 0;
    let statsPtr = 0;

    try {
      cfgPtr = wasmAlloc(this.exports, 64);
      szPtr = wasmAlloc(this.exports, 8);
      outHndPtr = wasmAlloc(this.exports, 8);

      this.exports.airgap_config_init(cfgPtr);
      const dv = new DataView(this.exports.memory.buffer, cfgPtr, 64);
      if (opts.preset !== undefined) dv.setUint32(8, checkUint32Opt(opts.preset, "preset"), true);
      if (opts.backend !== undefined) dv.setUint32(12, checkUint32Opt(opts.backend, "backend"), true);
      if (opts.maxCameraWidth !== undefined) dv.setUint32(24, checkUint32Opt(opts.maxCameraWidth, "maxCameraWidth"), true);
      if (opts.maxCameraHeight !== undefined) dv.setUint32(28, checkUint32Opt(opts.maxCameraHeight, "maxCameraHeight"), true);
      const maxXfer = opts.maxTransferBytes !== undefined
        ? opts.maxTransferBytes
        : AIRGAP_MAX_TRANSFER_BYTES;
      checkAllocSize(maxXfer);
      dv.setUint32(32, maxXfer >>> 0, true);
      dv.setUint32(36, Math.floor(maxXfer / 4294967296) >>> 0, true);
      if (opts.sessionSeed !== undefined) dv.setUint32(40, checkUint32Opt(opts.sessionSeed, "sessionSeed"), true);
      if (opts.grid !== undefined) dv.setUint32(48, checkUint32Opt(opts.grid, "grid"), true);
      if (opts.flags !== undefined) dv.setUint32(52, checkUint32Opt(opts.flags, "flags"), true);

      let st = this.exports.airgap_receiver_workspace_size(cfgPtr, szPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_receiver_workspace_size failed: ${readCString(this.exports, this.exports.airgap_status_string(st))}`);
      }
      const wsBytes = new DataView(this.exports.memory.buffer, szPtr, 4).getUint32(0, true);
      const ws = wasmAllocAligned64(this.exports, wsBytes);
      wsRawPtr = ws.rawPtr;
      statsPtr = wasmAlloc(this.exports, 152);

      st = this.exports.airgap_receiver_init(cfgPtr, ws.alignedPtr, wsBytes >>> 0, outHndPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_receiver_init failed: ${readCString(this.exports, this.exports.airgap_status_string(st))}`);
      }
      const handlePtr = new DataView(this.exports.memory.buffer, outHndPtr, 4).getUint32(0, true);
      const receiver = new AirgapReceiver(this.exports, wsRawPtr, handlePtr, statsPtr);
      wsRawPtr = 0;
      statsPtr = 0;
      return receiver;
    } finally {
      if (statsPtr !== 0) this.exports.free(statsPtr);
      if (wsRawPtr !== 0) this.exports.free(wsRawPtr);
      if (outHndPtr !== 0) this.exports.free(outHndPtr);
      if (szPtr !== 0) this.exports.free(szPtr);
      if (cfgPtr !== 0) this.exports.free(cfgPtr);
    }
  }
}

export async function loadAirgapWasm(source) {
  let bytes;
  if (typeof Response !== "undefined" && source instanceof Response) {
    if (!source.ok) {
      throw new Error(`Failed to fetch Airgap WASM: HTTP ${source.status} ${source.statusText}`);
    }
    bytes = await source.arrayBuffer();
  } else if (typeof source === "string" || (typeof URL !== "undefined" && source instanceof URL)) {
    const resp = await fetch(source);
    if (!resp.ok) {
      throw new Error(`Failed to fetch Airgap WASM (${source}): HTTP ${resp.status} ${resp.statusText}`);
    }
    bytes = await resp.arrayBuffer();
  } else if (source instanceof ArrayBuffer || ArrayBuffer.isView(source)) {
    bytes = source;
  } else {
    throw new TypeError("Unsupported WASM source passed to loadAirgapWasm");
  }

  const { instance } = await WebAssembly.instantiate(bytes, {});
  return new AirgapModule(instance);
}
