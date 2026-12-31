/*
 * purrfec-airgap (AIRGAP_1.0) — Dedicated Zero-Copy Optical Fountain Decode Web Worker
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Runs AirgapReceiver.ingestFrame() off the UI / camera-capture thread using zero-copy
 * transferable ImageData buffers (zero COOP/COEP or SharedArrayBuffer headers required).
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
let maxTransferBytes = DEFAULT_MAX_TRANSFER_BYTES;

function ensureReceiver(maxW = DEFAULT_MAX_AXIS, maxH = DEFAULT_MAX_AXIS) {
  if (!airgapMod) {
    throw new Error("WASM module not initialized in rx_worker");
  }
  const capW = Math.max(DEFAULT_MAX_AXIS, maxW >>> 0, binding.AIRGAP_DEFAULT_WIDTH);
  const capH = Math.max(DEFAULT_MAX_AXIS, maxH >>> 0, binding.AIRGAP_DEFAULT_HEIGHT);
  if (receiver && capW <= rxCapW && capH <= rxCapH) {
    return;
  }
  if (receiver) {
    receiver.destroy();
    receiver = null;
    rxCapW = 0;
    rxCapH = 0;
  }
  receiver = airgapMod.createReceiver({
    backend: binding.AirgapBackend.AUTO,
    maxCameraWidth: capW,
    maxCameraHeight: capH,
    maxTransferBytes,
  });
  rxCapW = capW;
  rxCapH = capH;
}

self.addEventListener("message", async (ev) => {
  const msg = ev.data;
  if (!msg || typeof msg !== "object") return;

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
      ensureReceiver(msg.maxW || DEFAULT_MAX_AXIS, msg.maxH || DEFAULT_MAX_AXIS);
      self.postMessage({
        type: "ensured",
        gen: msg.gen,
        capW: rxCapW,
        capH: rxCapH,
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
    const buf = msg.buf;
    const hasBuf = buf instanceof ArrayBuffer;
    try {
      const w = msg.width >>> 0;
      const h = msg.height >>> 0;
      const needed = w * h * 4;
      if (!hasBuf || buf.byteLength < needed || w === 0 || h === 0) {
        throw new RangeError(`Invalid frame buffer (${hasBuf ? buf.byteLength : 0} B for ${w}x${h})`);
      }
      ensureReceiver(w, h);
      const u8 = new Uint8Array(buf, 0, needed);
      const t0 = performance.now();
      let st;
      try {
        st = receiver.ingestFrame(u8, w, h, binding.AirgapPixelFormat.RGBA8);
      } catch (err) {
        if (err?.status !== binding.AirgapStatus.ERR_CORRUPT_PAYLOAD) throw err;
        receiver.reset();
        self.postMessage({ type: "sessionReset", gen: msg.gen, feedback: receiver.feedback() });
        return;
      }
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
    }
  }
});
