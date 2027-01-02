/*
 * purrfec-airgap (AIRGAP_1.0) — Dedicated Zero-Copy Optical Fountain Decode Web Worker
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Runs AirgapReceiver.pushFrame() off the UI / camera-capture thread using zero-copy
 * transferable video frames or pixel buffers (zero COOP/COEP or SharedArrayBuffer headers required).
 */

const bindingUrl = new URL("../bindings/wasm/airgap.mjs", import.meta.url);
bindingUrl.search = new URL(import.meta.url).search;
// Register the message handler synchronously. The first init can arrive
// while the versioned binding is still loading.
let binding;

const DEFAULT_MAX_AXIS = 1920;
const DEFAULT_MAX_TRANSFER_BYTES = 33554432;

let airgapMod = null;
let receiver = null;
let rxCapW = 0;
let rxCapH = 0;
let hasCollectedBlocks = false;
let maxTransferBytes = DEFAULT_MAX_TRANSFER_BYTES;
let pixels;
let copying = false;
let epoch = 0;
const packed = { layout: [{ offset: 0, stride: 0 }] };

function ensureReceiver(maxW = DEFAULT_MAX_AXIS, maxH = DEFAULT_MAX_AXIS, { forceReset = false } = {}) {
  if (!airgapMod) {
    throw new Error("WASM module not initialized in rx_worker");
  }
  const capW = Math.max(DEFAULT_MAX_AXIS, maxW >>> 0, binding.AIRGAP_DEFAULT_WIDTH);
  const capH = Math.max(DEFAULT_MAX_AXIS, maxH >>> 0, binding.AIRGAP_DEFAULT_HEIGHT);
  if (receiver && capW <= rxCapW && capH <= rxCapH) {
    return { reset: false, preserved: false };
  }
  if (receiver && hasCollectedBlocks && !forceReset) {
    // Do not silently destroy a live fountain with collected blocks unless
    // the caller explicitly resets or requests a forced resize.
    return { reset: false, preserved: true };
  }
  const hadLiveProgress = Boolean(receiver && hasCollectedBlocks);
  if (receiver) {
    receiver.destroy();
    receiver = null;
    rxCapW = 0;
    rxCapH = 0;
  }
  hasCollectedBlocks = false;
  receiver = airgapMod.createReceiver({
    backend: binding.AirgapBackend.AUTO,
    maxCameraWidth: capW,
    maxCameraHeight: capH,
    maxTransferBytes,
  });
  rxCapW = capW;
  rxCapH = capH;
  return { reset: hadLiveProgress, preserved: false };
}

self.addEventListener("message", async (ev) => {
  const msg = ev.data;
  if (!msg || typeof msg !== "object") return;

  if (msg.type === "init" || msg.type === "reset" || msg.type === "ensure") ++epoch;
  if (msg.type === "init") {
    try {
      if (typeof msg.maxTransferBytes === "number" && msg.maxTransferBytes > 0) {
        maxTransferBytes = msg.maxTransferBytes >>> 0;
      }
      binding = await import(bindingUrl);
      airgapMod = await binding.loadAirgapWasm(msg.wasmBytes ?? new URL(msg.wasmUrl, self.location.href));
      ensureReceiver(msg.maxW || DEFAULT_MAX_AXIS, msg.maxH || DEFAULT_MAX_AXIS);
      const backendId = airgapMod.activeBackend(binding.AirgapBackend.AUTO);
      self.postMessage({
        type: "ready",
        videoFrames: typeof self.VideoFrame?.prototype?.copyTo === "function",
        version: airgapMod.versionString(),
        backendId,
        backendName: airgapMod.backendName(backendId),
        capW: rxCapW,
        capH: rxCapH,
        feedback: receiver.feedback(),
      });
    } catch (err) {
      self.postMessage({
        type: "workerError",
        stage: "init",
        message: err?.message || String(err),
      });
    }
    return;
  }

  if (msg.type === "ensure") {
    try {
      const outcome = ensureReceiver(msg.maxW || DEFAULT_MAX_AXIS, msg.maxH || DEFAULT_MAX_AXIS, {
        forceReset: msg.forceReset === true,
      });
      if (outcome.reset) {
        self.postMessage({
          type: "sessionReset",
          gen: msg.gen,
          feedback: receiver ? receiver.feedback() : null,
        });
      }
      self.postMessage({
        type: "ensured",
        gen: msg.gen,
        capW: rxCapW,
        capH: rxCapH,
        preserved: outcome.preserved,
      });
    } catch (err) {
      self.postMessage({
        type: "workerError",
        stage: "ensure",
        gen: msg.gen,
        message: err?.message || String(err),
      });
    }
    return;
  }

  if (msg.type === "reset") {
    try {
      receiver?.reset();
      hasCollectedBlocks = false;
      self.postMessage({
        type: "resetDone",
        gen: msg.gen,
        feedback: receiver ? receiver.feedback() : null,
      });
    } catch (err) {
      self.postMessage({
        type: "workerError",
        stage: "reset",
        gen: msg.gen,
        message: err?.message || String(err),
      });
    }
    return;
  }

  if (msg.type === "frame") {
    const entered = performance.now();
    const main = msg.grabMs || 0;
    const frame = msg.frame;
    try {
      // Control messages can advance the epoch while copyTo owns pixels.
      // Never reuse its storage or submit a later frame out of order.
      if (copying) {
        self.postMessage({ type: "frameDropped", gen: msg.gen });
        return;
      }
      const w = msg.width >>> 0;
      const h = msg.height >>> 0;
      if (!receiver || w < 160 || h < 120 || w > rxCapW || h > rxCapH) {
        throw new RangeError("Frame outside configured receiver bounds");
      }
      const needed = w * h * 4;
      let u8, format = binding.AirgapPixelFormat.RGBA32;
      if (frame) {
        // Accept only packed, unscaled canvas snapshots. No implicit YUV
        // conversion or assumptions about the browser's native channel order.
        const generation = epoch;
        const start = performance.now();
        copying = true;
        try {
          if (frame.codedWidth !== w || frame.codedHeight !== h) throw new RangeError();
          if (frame.format === "BGRA" || frame.format === "BGRX") {
            format = binding.AirgapPixelFormat.BGRA32;
          } else if (frame.format !== "RGBA" && frame.format !== "RGBX") {
            throw new RangeError();
          }
          if (!(pixels?.length >= needed)) pixels = new Uint8Array(needed);
          packed.layout[0].stride = w * 4;
          await frame.copyTo(pixels, packed);
          if (generation !== epoch) {
            self.postMessage({ type: "frameDropped", gen: msg.gen });
            return;
          }
          u8 = pixels;
          msg.grabMs += performance.now() - start;
        } catch {
          self.postMessage({ type: generation === epoch ? "useImageData" : "frameDropped", gen: msg.gen });
          return;
        } finally {
          copying = false;
        }
      } else {
        const buf = msg.buf;
        const offset = msg.byteOffset ?? 0;
        if (!(buf instanceof ArrayBuffer) || !Number.isSafeInteger(offset) ||
            offset < 0 || buf.byteLength - offset < needed) {
          throw new RangeError("Invalid frame buffer");
        }
        u8 = new Uint8Array(buf, offset, needed);
      }
      const t0 = performance.now();
      let st;
      try {
        st = receiver.pushFrame(u8, w, h, format, 0, msg.discontinuity === true);
      } catch (err) {
        if (err?.status !== binding.AirgapStatus.ERR_CORRUPT_PAYLOAD) throw err;
        receiver.reset();
        hasCollectedBlocks = false;
        self.postMessage({ type: "sessionReset", gen: msg.gen, feedback: receiver.feedback() });
        return;
      }
      hasCollectedBlocks = st.status !== binding.AirgapStatus.COMPLETE && st.uniqueBlocksCollected > 0;
      const wasmMs = performance.now() - t0;
      const diag = receiver.diagnostics();
      const feedback = receiver.feedback();

      let manifest = null;
      let payloadBuf = null;
      const transfers = [];
      if (st.status === binding.AirgapStatus.COMPLETE) {
        manifest = receiver.manifest();
        const copy = receiver.copyPayload();
        payloadBuf = copy.buffer.byteLength === copy.byteLength && copy.byteOffset === 0
          ? copy.buffer
          : copy.slice().buffer;
        transfers.push(payloadBuf);
      }

      self.postMessage(
        {
          type: "frameResult",
          perf: {
            start: msg.start, draw: msg.draw, main,
            path: frame ? frame.format : "ImageData",
            videoCopy: (msg.grabMs || 0) - main,
            worker: performance.now() - entered,
          },
          gen: msg.gen,
          width: w,
          height: h,
          grabMs: msg.grabMs || 0,
          wasmMs,
          camMeta: msg.camMeta || null,
          st,
          diag,
          feedback,
          manifest,
          payloadBuf,
        },
        transfers
      );
    } catch (err) {
      self.postMessage(
        {
          type: "workerError",
          stage: "frame",
          status: err?.status,
          gen: msg.gen,
          message: err?.message || String(err),
        }
      );
    } finally {
      frame?.close();
    }
  }
});
