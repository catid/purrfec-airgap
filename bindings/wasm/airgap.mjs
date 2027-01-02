/*
 * purrfec-airgap (AIRGAP_1.0) — Zero-Dependency ESM Wrapper for Freestanding Pure-Continuous WASM
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

export const AIRGAP_ABI_VERSION = 1;
export const AIRGAP_DEFAULT_WIDTH = 1664;
export const AIRGAP_DEFAULT_HEIGHT = 960;
export const AIRGAP_TILES_TOTAL = 390;
export const AIRGAP_BULLSEYES_TOTAL = 91;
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

export const AirgapDisplayProfile = Object.freeze({
  UNIVERSAL: 0,
  FAST_IPS_OLED: 1,
});

export const AirgapFlags = Object.freeze({
  NONE: 0,
  ENABLE_BEACON_RX: 1,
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
  GRAY8: 0, RGB24: 1, BGR24: 2, RGBA32: 3, BGRA32: 4, NV12: 5, NV21: 6, I420: 7,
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
  "airgap_receiver_config_init",
  "airgap_sender_config_init",
  "airgap_sender_workspace_size",
  "airgap_sender_init",
  "airgap_sender_manifest",
  "airgap_sender_render_frame",
  "airgap_sender_push_beacon",
  "airgap_receiver_workspace_size",
  "airgap_receiver_init",
  "airgap_receiver_reset",
  "airgap_receiver_push_frame",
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
  return { rawPtr, alignedPtr, allocBytes: bytes + 64 };
}

function assertNotDetached(view, name) {
  if (!view || !view.buffer) return;
  const det = view.buffer.detached;
  if (det === true) {
    throw new TypeError(`${name} TypedArray buffer is detached`);
  }
  if (det === undefined) {
    try {
      new Uint8Array(view.buffer, 0, 0);
    } catch {
      throw new TypeError(`${name} TypedArray buffer is detached`);
    }
  }
}

function snapshotU8IfWasmBacked(ex, view, byteLen = view.byteLength) {
  assertNotDetached(view, "input");
  if (view.buffer === ex.memory.buffer) {
    return view.slice(0, byteLen);
  }
  return byteLen === view.byteLength ? view : view.subarray(0, byteLen);
}

function rangesOverlap(a0, aLen, b0, bLen) {
  if (aLen <= 0 || bLen <= 0) return false;
  return a0 < b0 + bLen && b0 < a0 + aLen;
}

export function sanitizeManifestFilename(raw) {
  if (raw == null) return "";
  let s = String(raw);
  const nul = s.indexOf("\0");
  if (nul >= 0) s = s.slice(0, nul);
  const slash = Math.max(s.lastIndexOf("/"), s.lastIndexOf("\\"));
  if (slash >= 0) s = s.slice(slash + 1);
  if (/^[A-Za-z]:/.test(s)) s = s.slice(2);
  s = s
    .replace(/\x1b\[[\x20-\x3f]*[\x40-\x7e]/g, "")
    .replace(/\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)?/g, "")
    .replace(/\x1b[\x40-\x5f]?/g, "");
  let out = "";
  for (let i = 0; i < s.length && out.length < 15; i++) {
    const code = s.charCodeAt(i);
    if (code < 0x20 || code >= 0x7f) continue;
    const ch = s[i];
    if ("/\\:*?\"<>|`$;&".includes(ch)) continue;
    if (ch === " " && out.length === 0) continue;
    out += ch;
  }
  out = out.replace(/ +$/g, "");
  if (out.length > 0 && /^\.+$/.test(out)) return "";
  return out;
}

function writeOutBufferSafe(ex, src, outBuffer, outWasWasm, outByteOffset, outByteLength, needed) {
  if (outBuffer === null) {
    const copy = new Uint8Array(needed);
    copy.set(src);
    return copy;
  }
  if (outWasWasm && outBuffer.buffer !== ex.memory.buffer) {
    const refreshed = new Uint8Array(ex.memory.buffer, outByteOffset, outByteLength);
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

// Packed buffers omit final row padding. For YUV, Y and chroma planes
// are consecutive with a common pitch (half pitch for planar chroma).
function frameBytes(format, w, h, stride) {
  if (format < 5) return stride * (h - 1) + w * bytesPerPixel(format);
  if (((w | h) & 1) || (format === 7 && (stride & 1))) throw new RangeError("Invalid 4:2:0 layout");
  return stride * h * 1.5;
}

function descriptor(ex, ptr, bytes, fmt, w, h, stride) {
  const view = Math.ceil((ptr + bytes) / 8) * 8;
  const y = fmt >= 5 ? stride * h : bytes;
  const u = fmt === 7 ? y / 4 : bytes - y;
  const v = bytes - y - u;
  new Uint32Array(ex.memory.buffer, view, 13).set([
    fmt, w, h, 0, ptr, stride, u ? ptr + y : 0, u ? (v ? stride / 2 : stride) : 0,
    v ? ptr + y + u : 0, v ? stride / 2 : 0, y, u, v,
  ]);
  return view;
}

function bytesPerPixel(pixfmt) {
  if (pixfmt === AirgapPixelFormat.RGBA32 || pixfmt === AirgapPixelFormat.BGRA32) return 4;
  if (pixfmt === AirgapPixelFormat.RGB24 || pixfmt === AirgapPixelFormat.BGR24) return 3;
  if (pixfmt === AirgapPixelFormat.GRAY8 || [5,6,7].includes(pixfmt)) return 1;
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
  const displayProfile = dv.getUint32(20, true);
  const sha256 = new Uint8Array(32);
  sha256.set(u8.subarray(24, 56));
  let fnEnd = 56;
  while (fnEnd < 72 && u8[fnEnd] !== 0) fnEnd++;
  const filename = sanitizeManifestFilename(textDecoder.decode(u8.subarray(56, fnEnd)));
  return {
    fileBytes,
    totalBlocks,
    blockBytes,
    sessionSeed,
    displayProfile,
    sha256Hex: toHex(sha256),
    sha256,
    filename,
  };
}

export class AirgapSender {
  #ex;
  #wsRawPtr = 0;
  #wsAllocBytes = 0;
  #handlePtr = 0;
  #fbPtr = 0;
  #fbCap = 0;
  #camPtr = 0;
  #camCap = 0;
  #destroyed = false;

  constructor(ex, wsRawPtr, wsAllocBytes, handlePtr) {
    this.#ex = ex;
    this.#wsRawPtr = wsRawPtr >>> 0;
    this.#wsAllocBytes = wsAllocBytes >>> 0;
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

  renderFrame(frameSeq, outBuffer = null, pixfmt = AirgapPixelFormat.RGBA32) {
    return this.#render(frameSeq, outBuffer, pixfmt, false);
  }

  // Borrow the RGBA scratch only for immediate, synchronous display. A later
  // render overwrites it and any WASM allocation may detach its buffer.
  renderFrameView(frameSeq) {
    return this.#render(frameSeq, null, AirgapPixelFormat.RGBA32, true);
  }

  #render(frameSeq, outBuffer, pixfmt, borrow) {
    this.#ensureLive();
    const seq32 = checkUint32Opt(frameSeq, "frameSeq");
    const bpp = bytesPerPixel(pixfmt);
    const stride = AIRGAP_DEFAULT_WIDTH * bpp;
    const needed = frameBytes(pixfmt, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, stride);
    if (outBuffer !== null && !(outBuffer instanceof Uint8Array)) {
      throw new TypeError("outBuffer must be a Uint8Array or null");
    }
    if (outBuffer !== null) assertNotDetached(outBuffer, "outBuffer");
    if (outBuffer !== null && outBuffer.byteLength < needed) {
      throw new RangeError(`outBuffer too small: ${outBuffer.byteLength} < ${needed}`);
    }
    const outWasWasm = outBuffer !== null && outBuffer.buffer === this.#ex.memory.buffer;
    const outByteOffset = outWasWasm ? outBuffer.byteOffset : 0;
    const outByteLength = outBuffer !== null ? outBuffer.byteLength : 0;
    if (outWasWasm && outByteOffset < 262144) {
      throw new RangeError("outBuffer overlaps WASM stack/static data");
    }
    if (outWasWasm && rangesOverlap(outByteOffset, needed, this.#wsRawPtr, this.#wsAllocBytes)) {
      throw new RangeError("outBuffer overlaps AirgapSender WASM workspace");
    }

    if (this.#fbCap < needed) {
      const nextPtr = wasmAlloc(this.#ex, needed + 64);
      if (this.#fbPtr !== 0) this.#ex.free(this.#fbPtr);
      this.#fbPtr = nextPtr;
      this.#fbCap = needed;
    }
    if (outWasWasm && rangesOverlap(outByteOffset, needed, this.#fbPtr, this.#fbCap + 64)) {
      throw new RangeError("outBuffer overlaps AirgapSender framebuffer scratch");
    }

    const st = this.#ex.airgap_sender_render_frame(
      this.#handlePtr, seq32, descriptor(this.#ex, this.#fbPtr, needed, pixfmt, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, stride)
    );
    if (st !== AirgapStatus.OK) {
      throw new Error(`airgap_sender_render_frame failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
    }
    if (borrow) return new Uint8ClampedArray(this.#ex.memory.buffer, this.#fbPtr, needed);
    const src = new Uint8Array(this.#ex.memory.buffer, this.#fbPtr, needed);
    return writeOutBufferSafe(this.#ex, src, outBuffer, outWasWasm, outByteOffset, outByteLength, needed);
  }

  pushBeacon(pixels, width, height, pixfmt = AirgapPixelFormat.RGBA32, strideBytes = 0) {
    this.#ensureLive();
    if (!(pixels instanceof Uint8Array)) {
      throw new TypeError("pixels must be a Uint8Array");
    }
    assertNotDetached(pixels, "pixels");
    if (!Number.isSafeInteger(width) || !Number.isSafeInteger(height) ||
        width < 160 || height < 96 || width > 8192 || height > 8192) {
      throw new RangeError(`Invalid beacon camera dimensions: ${width}x${height}`);
    }
    const bpp = bytesPerPixel(pixfmt);
    const minStride = width * bpp;
    const stride = strideBytes === 0 ? minStride : strideBytes;
    if (!Number.isSafeInteger(stride) || stride < minStride || stride > MAX_WASM_ALLOC) {
      throw new RangeError(`Invalid strideBytes: ${stride} < ${minStride}`);
    }
    const needed = frameBytes(pixfmt, width, height, stride);
    if (pixels.byteLength < needed || needed > MAX_WASM_ALLOC) {
      throw new RangeError(`Beacon pixel buffer too small: ${pixels.byteLength} < ${needed}`);
    }

    const safePixels = snapshotU8IfWasmBacked(this.#ex, pixels, needed);

    if (this.#camCap < needed) {
      const nextPtr = wasmAlloc(this.#ex, needed + 64);
      if (this.#camPtr !== 0) this.#ex.free(this.#camPtr);
      this.#camPtr = nextPtr;
      this.#camCap = needed;
    }

    let resPtr = 0;
    try {
      resPtr = wasmAlloc(this.#ex, 24);
      new Uint8Array(this.#ex.memory.buffer, this.#camPtr, needed).set(safePixels);
      const st = this.#ex.airgap_sender_push_beacon(
        this.#handlePtr, descriptor(this.#ex, this.#camPtr, needed, pixfmt, width, height, stride), resPtr
      );
      if (st < 0) {
        throw new Error(`airgap_sender_push_beacon failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      }
      const dv = new DataView(this.#ex.memory.buffer, resPtr, 24);
      return {
        status: st,
        beaconDetected: dv.getUint32(0, true) !== 0,
        peerRxLocked: dv.getUint32(4, true) !== 0,
        peerAckDone: dv.getUint32(8, true) !== 0,
        peerDisplayProfile: dv.getUint32(12, true),
        peerSha256Tag: dv.getUint32(16, true),
        transferComplete: dv.getUint32(20, true) !== 0,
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
      this.#wsAllocBytes = 0;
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

  pushFrame(pixels, width, height, pixfmt = AirgapPixelFormat.RGBA32, strideBytes = 0, discontinuity = false) {
    this.#ensureLive();
    if (!(pixels instanceof Uint8Array)) {
      throw new TypeError("pixels must be a Uint8Array");
    }
    assertNotDetached(pixels, "pixels");
    if (!Number.isSafeInteger(width) || !Number.isSafeInteger(height) ||
        width < 160 || height < 120 || width > 8192 || height > 8192) {
      throw new RangeError(`Invalid camera dimensions: ${width}x${height}`);
    }
    const bpp = bytesPerPixel(pixfmt);
    const minStride = width * bpp;
    const stride = strideBytes === 0 ? minStride : strideBytes;
    if (!Number.isSafeInteger(stride) || stride < minStride || stride > MAX_WASM_ALLOC) {
      throw new RangeError(`Invalid strideBytes: ${stride} < ${minStride}`);
    }
    const needed = frameBytes(pixfmt, width, height, stride);
    if (pixels.byteLength < needed || needed > MAX_WASM_ALLOC) {
      throw new RangeError(`Pixel buffer too small: ${pixels.byteLength} < ${needed}`);
    }

    const safePixels = snapshotU8IfWasmBacked(this.#ex, pixels, needed);

    if (this.#frameCap < needed) {
      const nextPtr = wasmAlloc(this.#ex, needed + 64);
      if (this.#framePtr !== 0) this.#ex.free(this.#framePtr);
      this.#framePtr = nextPtr;
      this.#frameCap = needed;
    }

    new Uint8Array(this.#ex.memory.buffer, this.#framePtr, needed).set(safePixels);
    const view = descriptor(this.#ex, this.#framePtr, needed, pixfmt, width, height, stride);
    const meta = view + 40;
    new Uint32Array(this.#ex.memory.buffer, meta, 4).set([0, 0, discontinuity ? 1 : 0, 0]);
    const st = this.#ex.airgap_receiver_push_frame(this.#handlePtr, view, meta, this.#statsPtr);
    if (st < 0) {
      const error = new Error(`airgap_receiver_push_frame failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      error.status = st;
      throw error;
    }

    const dv = new DataView(this.#ex.memory.buffer, this.#statsPtr, 144);
    const cornersXY = new Float64Array(8);
    for (let i = 0; i < 8; i++) {
      cornersXY[i] = dv.getFloat64(72 + i * 8, true);
    }
    return {
      status: st,
      anchorsDetected: dv.getUint32(0, true),
      tilesVisible: dv.getUint32(4, true),
      unitsDecodedThisFrame: dv.getUint32(8, true),
      unitsMrcCombined: dv.getUint32(12, true),
      unitsSicAssisted: dv.getUint32(16, true),
      unitsMacRejected: dv.getUint32(20, true),
      uniqueBlocksCollected: dv.getUint32(24, true),
      blocksNeeded: dv.getUint32(28, true),
      transferComplete: dv.getUint32(32, true) !== 0,
      detectedDisplayProfile: dv.getUint32(36, true),
      estimatedBlendAlpha: dv.getFloat64(40, true),
      estimatedGhostBeta: dv.getFloat64(48, true),
      meanPilotSnrDb: dv.getFloat64(56, true),
      measuredPxPerTile: dv.getFloat64(64, true),
      cornersXY,
      manifestReady: !!dv.getUint32(136, true),
      guidanceFlags: dv.getUint32(140, true),
    };
  }

  feedback() {
    this.#ensureLive();
    let ptr = 0;
    try {
      ptr = wasmAlloc(this.#ex, 32);
      const st = this.#ex.airgap_receiver_feedback(this.#handlePtr, ptr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_receiver_feedback failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      }
      const dv = new DataView(this.#ex.memory.buffer, ptr, 32);
      return {
        rxLocked: dv.getUint32(0, true) !== 0,
        ackDone: dv.getUint32(4, true) !== 0,
        detectedDisplayProfile: dv.getUint32(8, true),
        sha256Tag: dv.getUint32(12, true),
        measuredPxPerTile: dv.getFloat64(16, true),
        meanPilotSnrDb: dv.getFloat64(24, true),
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
        registrationUs: dv.getUint32(232, true),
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
      // pushFrame consumes its input synchronously. Reuse that scratch for
      // the verified output whenever the file fits in the camera buffer.
      outPtr = this.#framePtr && len <= this.#frameCap
        ? this.#framePtr : wasmAlloc(this.#ex, Math.max(len, 1));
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
      if (outPtr !== 0 && outPtr !== this.#framePtr) this.#ex.free(outPtr);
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

  backendAvailable(backend) {
    return this.exports.airgap_backend_available(checkUint32Opt(backend, "backend")) !== 0;
  }

  renderBeacon(beacon, width = 640, height = 320, outBuffer = null, pixfmt = AirgapPixelFormat.RGBA32) {
    if (!beacon || typeof beacon !== "object") {
      throw new TypeError("beacon must be an object");
    }
    if (!Number.isSafeInteger(width) || !Number.isSafeInteger(height) ||
        width < 180 || height < 96 || width > 8192 || height > 8192) {
      throw new RangeError(`Invalid beacon dimensions: ${width}x${height}`);
    }
    const bpp = bytesPerPixel(pixfmt);
    const stride = width * bpp;
    const needed = frameBytes(pixfmt, width, height, stride);
    checkAllocSize(needed);
    if (outBuffer !== null && !(outBuffer instanceof Uint8Array)) {
      throw new TypeError("outBuffer must be a Uint8Array or null");
    }
    if (outBuffer !== null) assertNotDetached(outBuffer, "outBuffer");
    if (outBuffer !== null && outBuffer.byteLength < needed) {
      throw new RangeError(`outBuffer too small: ${outBuffer.byteLength} < ${needed}`);
    }
    const outWasWasm = outBuffer !== null && outBuffer.buffer === this.exports.memory.buffer;
    const outByteOffset = outWasWasm ? outBuffer.byteOffset : 0;
    const outByteLength = outBuffer !== null ? outBuffer.byteLength : 0;
    if (outWasWasm && outByteOffset < 262144) {
      throw new RangeError("outBuffer overlaps WASM stack/static data");
    }

    const prof = checkUint32Opt(beacon.detectedDisplayProfile ?? AirgapDisplayProfile.UNIVERSAL, "detectedDisplayProfile");
    if (prof > AirgapDisplayProfile.FAST_IPS_OLED) {
      throw new RangeError(`Invalid detectedDisplayProfile: ${prof}`);
    }
    const tag16 = checkUint32Opt(beacon.sha256Tag ?? 0, "sha256Tag");
    if (tag16 > 0xffff) {
      throw new RangeError(`Invalid sha256Tag (> 65535): ${tag16}`);
    }

    let bPtr = 0;
    let fbPtr = 0;
    try {
      bPtr = wasmAlloc(this.exports, 32);
      fbPtr = wasmAlloc(this.exports, needed + 64);
      if (outWasWasm &&
          (rangesOverlap(outByteOffset, needed, bPtr, 32) ||
           rangesOverlap(outByteOffset, needed, fbPtr, needed))) {
        throw new RangeError("outBuffer overlaps WASM beacon scratch");
      }
      const dv = new DataView(this.exports.memory.buffer, bPtr, 32);
      dv.setUint32(0, beacon.rxLocked ? 1 : 0, true);
      dv.setUint32(4, beacon.ackDone ? 1 : 0, true);
      dv.setUint32(8, prof, true);
      dv.setUint32(12, tag16, true);
      dv.setFloat64(16, Number(beacon.measuredPxPerTile ?? 0), true);
      dv.setFloat64(24, Number(beacon.meanPilotSnrDb ?? 0), true);

      const st = this.exports.airgap_beacon_render(
        bPtr, descriptor(this.exports, fbPtr, needed, pixfmt, width, height, stride)
      );
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_beacon_render failed: ${readCString(this.exports, this.exports.airgap_status_string(st))}`);
      }
      const src = new Uint8Array(this.exports.memory.buffer, fbPtr, needed);
      return writeOutBufferSafe(this.exports, src, outBuffer, outWasWasm, outByteOffset, outByteLength, needed);
    } finally {
      if (fbPtr !== 0) this.exports.free(fbPtr);
      if (bPtr !== 0) this.exports.free(bPtr);
    }
  }

  createSender(payload, opts = {}) {
    if (!(payload instanceof Uint8Array)) {
      throw new TypeError("payload must be a Uint8Array");
    }
    assertNotDetached(payload, "payload");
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

      this.exports.airgap_sender_config_init(cfgPtr);
      const dv = new DataView(this.exports.memory.buffer, cfgPtr, 64);
      if (opts.displayProfile !== undefined) {
        const dp = checkUint32Opt(opts.displayProfile, "displayProfile");
        if (dp > AirgapDisplayProfile.FAST_IPS_OLED) throw new RangeError(`Invalid displayProfile: ${dp}`);
        dv.setUint32(8, dp, true);
      }
      if (opts.backend !== undefined) dv.setUint32(12, checkUint32Opt(opts.backend, "backend"), true);
      if (opts.maxCameraWidth !== undefined) dv.setUint32(16, checkUint32Opt(opts.maxCameraWidth, "maxCameraWidth"), true);
      if (opts.maxCameraHeight !== undefined) dv.setUint32(20, checkUint32Opt(opts.maxCameraHeight, "maxCameraHeight"), true);
      const maxXfer = opts.maxTransferBytes !== undefined
        ? opts.maxTransferBytes
        : Math.min(AIRGAP_MAX_TRANSFER_BYTES, Math.max(1048576, safePayload.byteLength));
      checkAllocSize(maxXfer);
      dv.setUint32(24, maxXfer >>> 0, true);
      dv.setUint32(28, Math.floor(maxXfer / 4294967296) >>> 0, true);
      if (opts.sessionSeed !== undefined) dv.setUint32(32, checkUint32Opt(opts.sessionSeed, "sessionSeed"), true);
      if (opts.sessionEpoch !== undefined) dv.setUint32(36, checkUint32Opt(opts.sessionEpoch, "sessionEpoch"), true);
      if (opts.flags !== undefined) dv.setUint32(40, checkUint32Opt(opts.flags, "flags"), true);
      if (opts.modulationDepth !== undefined) {
        const md = Number(opts.modulationDepth);
        if (!Number.isFinite(md)) throw new RangeError(`Invalid modulationDepth: ${opts.modulationDepth}`);
        dv.setFloat64(48, md, true);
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

      const cleanFn = sanitizeManifestFilename(opts.filename ?? "transfer.bin");
      const fnBytes = textEncoder.encode(cleanFn);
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
      const sender = new AirgapSender(this.exports, wsRawPtr, ws.allocBytes, handlePtr);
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

      this.exports.airgap_receiver_config_init(cfgPtr);
      const dv = new DataView(this.exports.memory.buffer, cfgPtr, 64);
      if (opts.backend !== undefined) dv.setUint32(12, checkUint32Opt(opts.backend, "backend"), true);
      if (opts.maxCameraWidth !== undefined) dv.setUint32(16, checkUint32Opt(opts.maxCameraWidth, "maxCameraWidth"), true);
      if (opts.maxCameraHeight !== undefined) dv.setUint32(20, checkUint32Opt(opts.maxCameraHeight, "maxCameraHeight"), true);
      const maxXfer = opts.maxTransferBytes !== undefined
        ? opts.maxTransferBytes
        : AIRGAP_MAX_TRANSFER_BYTES;
      checkAllocSize(maxXfer);
      dv.setUint32(24, maxXfer >>> 0, true);
      dv.setUint32(28, Math.floor(maxXfer / 4294967296) >>> 0, true);
      if (opts.sessionSeed !== undefined) dv.setUint32(32, checkUint32Opt(opts.sessionSeed, "sessionSeed"), true);
      if (opts.sessionEpoch !== undefined) dv.setUint32(8, checkUint32Opt(opts.sessionEpoch, "sessionEpoch"), true);

      let st = this.exports.airgap_receiver_workspace_size(cfgPtr, szPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_receiver_workspace_size failed: ${readCString(this.exports, this.exports.airgap_status_string(st))}`);
      }
      const wsBytes = new DataView(this.exports.memory.buffer, szPtr, 4).getUint32(0, true);
      const ws = wasmAllocAligned64(this.exports, wsBytes);
      wsRawPtr = ws.rawPtr;
      statsPtr = wasmAlloc(this.exports, 144);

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

/** readBytes(filename) returns a BufferSource, or null if the variant is absent. */
export async function loadAirgapWasmAuto(readBytes) {
  for (const tier of ["relaxed_simd128", "simd128", "scalar"]) {
    const bytes = await readBytes("purrfec_airgap_" + tier + ".wasm");
    if (bytes != null && WebAssembly.validate(bytes)) {
      return { tier, codec: await loadAirgapWasm(bytes) };
    }
  }
  throw new WebAssembly.CompileError("No compatible Airgap module");
}
