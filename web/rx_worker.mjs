/*
 * purrfec-airgap (AIRGAP_1.0 v3.0.0) — Dedicated Zero-Copy Optical Fountain Decode Web Worker
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Runs AirgapReceiver.ingestFrame() off the UI / camera-capture thread using zero-copy
 * Transferable ArrayBuffer ping-pong (zero COOP/COEP or SharedArrayBuffer headers required).
 */

import {
  AIRGAP_DEFAULT_WIDTH,
  AIRGAP_DEFAULT_HEIGHT,
  AirgapPreset,
  AirgapGrid,
  AirgapBackend,
  AirgapPixelFormat,
  AirgapStatus,
  loadAirgapWasm,
} from "../bindings/wasm/airgap.mjs";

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
  const capW = Math.max(DEFAULT_MAX_AXIS, maxW >>> 0, AIRGAP_DEFAULT_WIDTH);
  const capH = Math.max(DEFAULT_MAX_AXIS, maxH >>> 0, AIRGAP_DEFAULT_HEIGHT);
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
    preset: AirgapPreset.BALANCED,
    grid: AirgapGrid.AUTO,
    backend: AirgapBackend.AUTO,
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
      airgapMod = await loadAirgapWasm(new URL(msg.wasmUrl, self.location.href));
      ensureReceiver(msg.maxW || DEFAULT_MAX_AXIS, msg.maxH || DEFAULT_MAX_AXIS);
      const backendId = airgapMod.activeBackend(AirgapBackend.AUTO);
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
        capW: rxCapW,
        capH: rxCapH,
      });
    } catch (err) {
      self.postMessage({
        type: "workerError",
        stage: "ensure",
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
        feedback: receiver ? receiver.feedback() : null,
      });
    } catch (err) {
      self.postMessage({
        type: "workerError",
        stage: "reset",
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
      const st = receiver.ingestFrame(u8, w, h, AirgapPixelFormat.RGBA8);
      const wasmMs = performance.now() - t0;
      const diag = receiver.diagnostics();
      const feedback = receiver.feedback();

      let manifest = null;
      let payloadBuf = null;
      const transfers = [buf];
      if (st.status === AirgapStatus.COMPLETE) {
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
          buf,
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
          gen: msg.gen,
          buf: hasBuf ? buf : null,
          message: err?.message || String(err),
        },
        hasBuf ? [buf] : []
      );
    }
  }
});
