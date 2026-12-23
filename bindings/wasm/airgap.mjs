/*
 * purrfec-airgap (AIRGAP_1.0) — Zero-Dependency ESM Wrapper for Freestanding WASM
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

export const AIRGAP_ABI_VERSION = 1;
export const AIRGAP_DEFAULT_WIDTH = 1664;
export const AIRGAP_DEFAULT_HEIGHT = 960;
export const AIRGAP_STRIP_COUNT = 8;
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
  "airgap_sha256",
  "airgap_crc32c",
  "airgap_srgb_encode_q12",
  "airgap_fwht8x8_q12",
  "airgap_mrc_accumulate_i16",
  "airgap_sender_workspace_size",
  "airgap_sender_init",
  "airgap_sender_manifest",
  "airgap_sender_render_frame",
  "airgap_receiver_workspace_size",
  "airgap_receiver_init",
  "airgap_receiver_reset",
  "airgap_receiver_ingest_frame",
  "airgap_receiver_manifest",
  "airgap_receiver_copy_payload",
];

const textDecoder = new TextDecoder("utf-8");
const textEncoder = new TextEncoder();

function checkAllocSize(bytes) {
  if (typeof bytes !== "number" || !Number.isSafeInteger(bytes) || bytes < 0 || bytes > MAX_WASM_ALLOC) {
    throw new RangeError(`Invalid WASM allocation size: ${bytes}`);
  }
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
    const ptr = wasmAlloc(this.#ex, 72);
    try {
      const st = this.#ex.airgap_sender_manifest(this.#handlePtr, ptr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_sender_manifest failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      }
      return readManifestStruct(this.#ex, ptr);
    } finally {
      this.#ex.free(ptr);
    }
  }

  renderFrame(frameSeq, outBuffer = null, pixfmt = AirgapPixelFormat.RGBA8) {
    this.#ensureLive();
    if (typeof frameSeq !== "number" || !Number.isInteger(frameSeq) || frameSeq < 0 || frameSeq > 0xffffffff) {
      throw new RangeError(`Invalid frameSeq: ${frameSeq}`);
    }
    const bpp = bytesPerPixel(pixfmt);
    const stride = AIRGAP_DEFAULT_WIDTH * bpp;
    const needed = stride * AIRGAP_DEFAULT_HEIGHT;
    if (outBuffer !== null && !(outBuffer instanceof Uint8Array)) {
      throw new TypeError("outBuffer must be a Uint8Array or null");
    }
    if (outBuffer !== null && outBuffer.byteLength < needed) {
      throw new RangeError(`outBuffer too small: ${outBuffer.byteLength} < ${needed}`);
    }

    if (this.#fbCap < needed) {
      const nextPtr = wasmAlloc(this.#ex, needed);
      if (this.#fbPtr !== 0) this.#ex.free(this.#fbPtr);
      this.#fbPtr = nextPtr;
      this.#fbCap = needed;
    }

    const st = this.#ex.airgap_sender_render_frame(
      this.#handlePtr, frameSeq >>> 0, pixfmt >>> 0, this.#fbPtr, stride, needed
    );
    if (st !== AirgapStatus.OK) {
      throw new Error(`airgap_sender_render_frame failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
    }
    const src = new Uint8Array(this.#ex.memory.buffer, this.#fbPtr, needed);
    if (outBuffer !== null) {
      outBuffer.set(src);
      return outBuffer;
    }
    const copy = new Uint8Array(needed);
    copy.set(src);
    return copy;
  }

  destroy() {
    if (this.#destroyed) return;
    this.#destroyed = true;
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

    if (this.#frameCap < needed) {
      const nextPtr = wasmAlloc(this.#ex, needed);
      if (this.#framePtr !== 0) this.#ex.free(this.#framePtr);
      this.#framePtr = nextPtr;
      this.#frameCap = needed;
    }

    new Uint8Array(this.#ex.memory.buffer, this.#framePtr, needed).set(pixels.subarray(0, needed));
    const st = this.#ex.airgap_receiver_ingest_frame(
      this.#handlePtr, pixfmt >>> 0, this.#framePtr, width >>> 0, height >>> 0, stride >>> 0, this.#statsPtr
    );
    if (st < 0) {
      throw new Error(`airgap_receiver_ingest_frame failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
    }

    const dv = new DataView(this.#ex.memory.buffer, this.#statsPtr, 136);
    const cornersXY = new Float64Array(8);
    for (let i = 0; i < 8; i++) {
      cornersXY[i] = dv.getFloat64(72 + i * 8, true);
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
      transferComplete: dv.getUint32(36, true) !== 0,
      estimatedBlendAlpha: dv.getFloat64(40, true),
      estimatedGhostBeta: dv.getFloat64(48, true),
      estimatedRadialK1: dv.getFloat64(56, true),
      meanPilotSnrDb: dv.getFloat64(64, true),
      cornersXY,
    };
  }

  manifest() {
    this.#ensureLive();
    const ptr = wasmAlloc(this.#ex, 72);
    try {
      const st = this.#ex.airgap_receiver_manifest(this.#handlePtr, ptr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_receiver_manifest failed: ${readCString(this.#ex, this.#ex.airgap_status_string(st))}`);
      }
      return readManifestStruct(this.#ex, ptr);
    } finally {
      this.#ex.free(ptr);
    }
  }

  copyPayload() {
    this.#ensureLive();
    const man = this.manifest();
    const len = man.fileBytes;
    checkAllocSize(len);
    const outPtr = wasmAlloc(this.#ex, len === 0 ? 1 : len);
    const szPtr = wasmAlloc(this.#ex, 8);
    try {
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
      this.#ex.free(szPtr);
      this.#ex.free(outPtr);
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
    return this.exports.airgap_active_backend(requested | 0);
  }

  backendName(backend) {
    return readCString(this.exports, this.exports.airgap_backend_name(backend | 0));
  }

  presetInfo(preset) {
    const ptr = wasmAlloc(this.exports, 32);
    try {
      const st = this.exports.airgap_preset_info(preset >>> 0, ptr);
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
      this.exports.free(ptr);
    }
  }

  sha256(data) {
    if (!(data instanceof Uint8Array)) {
      throw new TypeError("data must be a Uint8Array");
    }
    checkAllocSize(data.byteLength);
    const inPtr = wasmAlloc(this.exports, data.byteLength);
    const outPtr = wasmAlloc(this.exports, 32);
    try {
      if (data.byteLength > 0) {
        new Uint8Array(this.exports.memory.buffer, inPtr, data.byteLength).set(data);
      }
      const st = this.exports.airgap_sha256(inPtr, data.byteLength >>> 0, outPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error("airgap_sha256 failed");
      }
      const out = new Uint8Array(32);
      out.set(new Uint8Array(this.exports.memory.buffer, outPtr, 32));
      return out;
    } finally {
      this.exports.free(outPtr);
      this.exports.free(inPtr);
    }
  }

  crc32c(data, seed = 0) {
    if (!(data instanceof Uint8Array)) {
      throw new TypeError("data must be a Uint8Array");
    }
    checkAllocSize(data.byteLength);
    const inPtr = wasmAlloc(this.exports, data.byteLength);
    try {
      if (data.byteLength > 0) {
        new Uint8Array(this.exports.memory.buffer, inPtr, data.byteLength).set(data);
      }
      return this.exports.airgap_crc32c(seed >>> 0, inPtr, data.byteLength >>> 0) >>> 0;
    } finally {
      this.exports.free(inPtr);
    }
  }

  fwht8x8(inQ12, backend = AirgapBackend.AUTO) {
    if (!(inQ12 instanceof Int16Array) || inQ12.length !== 64) {
      throw new RangeError("inQ12 must be an Int16Array of length 64");
    }
    const inPtr = wasmAlloc(this.exports, 128);
    const outPtr = wasmAlloc(this.exports, 128);
    try {
      new Int16Array(this.exports.memory.buffer, inPtr, 64).set(inQ12);
      const st = this.exports.airgap_fwht8x8_q12(backend | 0, inPtr, outPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_fwht8x8_q12 failed (${st})`);
      }
      const res = new Int16Array(64);
      res.set(new Int16Array(this.exports.memory.buffer, outPtr, 64));
      return res;
    } finally {
      this.exports.free(outPtr);
      this.exports.free(inPtr);
    }
  }

  createSender(payload, opts = {}) {
    if (!(payload instanceof Uint8Array)) {
      throw new TypeError("payload must be a Uint8Array");
    }
    checkAllocSize(payload.byteLength);
    const cfgPtr = wasmAlloc(this.exports, 56);
    const szPtr = wasmAlloc(this.exports, 8);
    const outHndPtr = wasmAlloc(this.exports, 8);
    let payloadPtr = 0;
    let fnPtr = 0;
    let wsRawPtr = 0;

    try {
      this.exports.airgap_config_init(cfgPtr);
      const dv = new DataView(this.exports.memory.buffer, cfgPtr, 56);
      if (opts.preset !== undefined) dv.setUint32(8, opts.preset >>> 0, true);
      if (opts.backend !== undefined) dv.setUint32(12, opts.backend >>> 0, true);
      const maxXfer = Math.max(1048576, payload.byteLength + 4096);
      dv.setUint32(32, maxXfer >>> 0, true);
      dv.setUint32(36, 0, true);
      if (opts.sessionSeed !== undefined) dv.setUint32(40, opts.sessionSeed >>> 0, true);
      if (opts.sessionEpoch !== undefined) dv.setUint32(44, opts.sessionEpoch >>> 0, true);
      if (opts.modulationDepth !== undefined) dv.setFloat64(48, Number(opts.modulationDepth), true);

      let st = this.exports.airgap_sender_workspace_size(cfgPtr, payload.byteLength >>> 0, szPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_sender_workspace_size failed: ${readCString(this.exports, this.exports.airgap_status_string(st))}`);
      }
      const wsBytes = new DataView(this.exports.memory.buffer, szPtr, 4).getUint32(0, true);
      const ws = wasmAllocAligned64(this.exports, wsBytes);
      wsRawPtr = ws.rawPtr;

      payloadPtr = wasmAlloc(this.exports, payload.byteLength);
      if (payload.byteLength > 0) {
        new Uint8Array(this.exports.memory.buffer, payloadPtr, payload.byteLength).set(payload);
      }

      const fnBytes = textEncoder.encode(String(opts.filename ?? "transfer.bin"));
      fnPtr = wasmAlloc(this.exports, fnBytes.byteLength + 1);
      const fnView = new Uint8Array(this.exports.memory.buffer, fnPtr, fnBytes.byteLength + 1);
      fnView.set(fnBytes);
      fnView[fnBytes.byteLength] = 0;

      st = this.exports.airgap_sender_init(
        cfgPtr, payloadPtr, payload.byteLength >>> 0, fnPtr,
        ws.alignedPtr, wsBytes >>> 0, outHndPtr
      );
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_sender_init failed: ${readCString(this.exports, this.exports.airgap_status_string(st))}`);
      }
      const handlePtr = new DataView(this.exports.memory.buffer, outHndPtr, 4).getUint32(0, true);
      const sender = new AirgapSender(this.exports, wsRawPtr, handlePtr);
      wsRawPtr = 0; // Ownership transferred
      return sender;
    } finally {
      if (wsRawPtr !== 0) this.exports.free(wsRawPtr);
      if (fnPtr !== 0) this.exports.free(fnPtr);
      if (payloadPtr !== 0) this.exports.free(payloadPtr);
      this.exports.free(outHndPtr);
      this.exports.free(szPtr);
      this.exports.free(cfgPtr);
    }
  }

  createReceiver(opts = {}) {
    const cfgPtr = wasmAlloc(this.exports, 56);
    const szPtr = wasmAlloc(this.exports, 8);
    const outHndPtr = wasmAlloc(this.exports, 8);
    let wsRawPtr = 0;
    let statsPtr = 0;

    try {
      this.exports.airgap_config_init(cfgPtr);
      const dv = new DataView(this.exports.memory.buffer, cfgPtr, 56);
      if (opts.preset !== undefined) dv.setUint32(8, opts.preset >>> 0, true);
      if (opts.backend !== undefined) dv.setUint32(12, opts.backend >>> 0, true);
      if (opts.maxCameraWidth !== undefined) dv.setUint32(24, opts.maxCameraWidth >>> 0, true);
      if (opts.maxCameraHeight !== undefined) dv.setUint32(28, opts.maxCameraHeight >>> 0, true);
      if (opts.maxTransferBytes !== undefined) {
        checkAllocSize(opts.maxTransferBytes);
        dv.setUint32(32, opts.maxTransferBytes >>> 0, true);
        dv.setUint32(36, 0, true);
      }
      if (opts.sessionSeed !== undefined) dv.setUint32(40, opts.sessionSeed >>> 0, true);

      let st = this.exports.airgap_receiver_workspace_size(cfgPtr, szPtr);
      if (st !== AirgapStatus.OK) {
        throw new Error(`airgap_receiver_workspace_size failed: ${readCString(this.exports, this.exports.airgap_status_string(st))}`);
      }
      const wsBytes = new DataView(this.exports.memory.buffer, szPtr, 4).getUint32(0, true);
      const ws = wasmAllocAligned64(this.exports, wsBytes);
      wsRawPtr = ws.rawPtr;
      statsPtr = wasmAlloc(this.exports, 136);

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
      this.exports.free(outHndPtr);
      this.exports.free(szPtr);
      this.exports.free(cfgPtr);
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

  // Zero host imports required ({})
  const { instance } = await WebAssembly.instantiate(bytes, {});
  return new AirgapModule(instance);
}
