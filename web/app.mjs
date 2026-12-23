/*
 * purrfec-airgap (AIRGAP_1.0) — Zero-Dependency Offline Browser Optical Fountain App
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

import {
  AIRGAP_DEFAULT_WIDTH,
  AIRGAP_DEFAULT_HEIGHT,
  AirgapPreset,
  AirgapBackend,
  AirgapPixelFormat,
  AirgapStatus,
  loadAirgapAuto,
} from "../bindings/wasm/airgap.mjs";

const PRESET_NAMES = ["Safe (K=3)", "Balanced (K=2)", "Turbo (K=2)", "Naive"];

let airgapMod = null;
let sender = null;
let receiver = null;

let txRunning = false;
let txFrameSeq = 0;
let txLastTick = 0;
let txStartMs = 0;
let txImageData = null;

let camStream = null;
let rxRunning = false;
let rxDownloadUrl = null;

const el = (id) => document.getElementById(id);

function hexShort(u8) {
  return Array.from(u8.slice(0, 8), (b) => b.toString(16).padStart(2, "0")).join("") + "…";
}

async function initWasm() {
  const badge = el("wasmBadge");
  const candidates = [
    ["../build/wasm/purrfec_airgap_simd128.wasm", "../build/wasm/purrfec_airgap_scalar.wasm"],
    ["../build_wasm/purrfec_airgap_simd128.wasm", "../build_wasm/purrfec_airgap_scalar.wasm"],
    ["./purrfec_airgap_simd128.wasm", "./purrfec_airgap_scalar.wasm"],
  ];
  for (const [simdUrl, scalUrl] of candidates) {
    try {
      airgapMod = await loadAirgapAuto(
        new URL(simdUrl, import.meta.url),
        new URL(scalUrl, import.meta.url)
      );
      break;
    } catch {
      // Try next relative bundle path
    }
  }
  if (!airgapMod) {
    badge.textContent = "WASM module not found (run scripts/build_wasm.sh build/wasm)";
    return;
  }
  const backendId = airgapMod.activeBackend(AirgapBackend.AUTO);
  badge.textContent = `AIRGAP v${airgapMod.versionString()} · ${airgapMod.backendName(backendId).toUpperCase()}`;
  el("camStartBtn").disabled = false;
  el("loopbackBtn").disabled = false;
  el("rxResetBtn").disabled = false;
}

function ensureReceiver(maxW = 1920, maxH = 1200) {
  if (receiver) receiver.destroy();
  receiver = airgapMod.createReceiver({
    preset: AirgapPreset.BALANCED,
    backend: AirgapBackend.AUTO,
    maxCameraWidth: Math.max(maxW, AIRGAP_DEFAULT_WIDTH),
    maxCameraHeight: Math.max(maxH, AIRGAP_DEFAULT_HEIGHT),
    maxTransferBytes: 32 * 1024 * 1024,
  });
}

function loadPayloadBytes(bytes, filename) {
  if (!airgapMod) return;
  if (sender) {
    sender.destroy();
    sender = null;
  }
  const preset = Number(el("presetSelect").value) >>> 0;
  sender = airgapMod.createSender(bytes, {
    preset,
    backend: AirgapBackend.AUTO,
    filename,
    maxTransferBytes: Math.max(1024 * 1024, bytes.byteLength * 2),
  });
  const man = sender.manifest();
  const pinfo = airgapMod.presetInfo(preset);
  txFrameSeq = 0;
  el("txFileInfo").textContent = `${man.filename} (${(bytes.byteLength / 1024).toFixed(1)} KiB)`;
  el("txBlocksInfo").textContent = `${man.totalBlocks} × ${pinfo.stripPayloadBytes} B`;
  el("txSha256").textContent = hexShort(man.sha256);
  el("txFrameSeq").textContent = "0";
  el("txToggleBtn").disabled = false;

  const ctx = el("txCanvas").getContext("2d");
  if (!txImageData) {
    txImageData = ctx.createImageData(AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
  }
  sender.renderFrameInto(0, AirgapPixelFormat.RGBA8, txImageData.data);
  ctx.putImageData(txImageData, 0, 0);
}

function txLoop(nowMs) {
  if (!txRunning || !sender) return;
  const targetFps = Number(el("fpsSelect").value) || 60;
  const minDt = 1000 / targetFps - 1.5;
  if (nowMs - txLastTick >= minDt) {
    txLastTick = nowMs;
    const ctx = el("txCanvas").getContext("2d");
    sender.renderFrameInto(txFrameSeq, AirgapPixelFormat.RGBA8, txImageData.data);
    ctx.putImageData(txImageData, 0, 0);
    txFrameSeq += 1;

    if ((txFrameSeq & 7) === 0) {
      const pinfo = airgapMod.presetInfo(Number(el("presetSelect").value) >>> 0);
      const elapsedS = Math.max(0.001, (nowMs - txStartMs) / 1000);
      const mbps = (txFrameSeq * pinfo.framePayloadBytes) / (elapsedS * 1e6);
      el("txFrameSeq").textContent = String(txFrameSeq);
      el("txGoodput").textContent = `${mbps.toFixed(2)} MB/s`;
    }
  }
  requestAnimationFrame(txLoop);
}

function updateReceiverHud(res, frameW, frameH) {
  const st = res.stats;
  el("rxBlocks").textContent = st.blocksNeeded
    ? `${st.uniqueBlocksCollected} / ${st.blocksNeeded} blocks`
    : `${st.uniqueBlocksCollected} blocks`;
  const pct = st.blocksNeeded
    ? Math.min(100, (100 * st.uniqueBlocksCollected) / st.blocksNeeded)
    : 0;
  el("rxProgressFill").style.width = `${pct.toFixed(1)}%`;
  el("rxGeom").textContent = `${st.anchorsDetected} / 4 · ${st.saddlesTracked} saddles`;
  el("rxPresetK1").textContent = `${PRESET_NAMES[st.detectedPreset] || "?"} · k1=${st.estimatedRadialK1.toFixed(3)}`;
  el("rxStripsHud").textContent =
    `${st.stripsDecodedThisFrame} dec / ${st.stripsMrcCombinedThisFrame} mrc / ${st.stripsDfgcApplied} dfgc`;
  el("rxChannelHud").textContent =
    `${st.meanPilotSnrDb.toFixed(1)} dB · α=${st.estimatedBlendAlpha.toFixed(2)}`;

  const ov = el("rxOverlay");
  if (ov.width !== frameW || ov.height !== frameH) {
    ov.width = frameW;
    ov.height = frameH;
  }
  const octx = ov.getContext("2d");
  octx.clearRect(0, 0, frameW, frameH);
  if (st.anchorsDetected >= 3) {
    octx.strokeStyle = res.status === AirgapStatus.COMPLETE ? "#22c55e" : "#38bdf8";
    octx.lineWidth = 4;
    octx.beginPath();
    octx.moveTo(st.cornersXy[0], st.cornersXy[1]);
    for (let c = 1; c < 4; c++) {
      octx.lineTo(st.cornersXy[c * 2], st.cornersXy[c * 2 + 1]);
    }
    octx.closePath();
    octx.stroke();
  }

  if (res.status === AirgapStatus.COMPLETE) {
    const man = receiver.manifest();
    const payload = receiver.copyPayload();
    if (rxDownloadUrl) URL.revokeObjectURL(rxDownloadUrl);
    rxDownloadUrl = URL.createObjectURL(new Blob([payload], { type: "application/octet-stream" }));
    const link = el("rxDownloadLink");
    link.href = rxDownloadUrl;
    link.download = man.filename || "recovered.bin";
    el("rxVerifiedLabel").textContent =
      `Verified ${man.filename} (${payload.byteLength} B · SHA-256 ${hexShort(man.sha256)})`;
    el("rxDownloadBox").classList.remove("hidden");
    rxRunning = false;
  }
}

function rxCameraLoop() {
  if (!rxRunning || !camStream || !receiver) return;
  const video = el("camVideo");
  if (video.readyState >= 2 && video.videoWidth > 0) {
    const cnv = el("rxCanvas");
    if (cnv.width !== video.videoWidth || cnv.height !== video.videoHeight) {
      cnv.width = video.videoWidth;
      cnv.height = video.videoHeight;
    }
    const ctx = cnv.getContext("2d", { willReadFrequently: true });
    ctx.drawImage(video, 0, 0);
    const img = ctx.getImageData(0, 0, cnv.width, cnv.height);
    const res = receiver.ingestFrame(
      AirgapPixelFormat.RGBA8,
      new Uint8Array(img.data.buffer),
      cnv.width,
      cnv.height
    );
    updateReceiverHud(res, cnv.width, cnv.height);
  }
  if (rxRunning) requestAnimationFrame(rxCameraLoop);
}

// UI event wiring
el("tabSendBtn").addEventListener("click", () => {
  el("tabSendBtn").classList.add("active");
  el("tabRecvBtn").classList.remove("active");
  el("sendSection").classList.remove("hidden");
  el("recvSection").classList.add("hidden");
});

el("tabRecvBtn").addEventListener("click", () => {
  el("tabRecvBtn").classList.add("active");
  el("tabSendBtn").classList.remove("active");
  el("recvSection").classList.remove("hidden");
  el("sendSection").classList.add("hidden");
});

el("fileInput").addEventListener("change", async (ev) => {
  const f = ev.target.files?.[0];
  if (!f) return;
  const buf = new Uint8Array(await f.arrayBuffer());
  loadPayloadBytes(buf, f.name.slice(0, 15));
});

el("demoFileBtn").addEventListener("click", () => {
  const demo = new Uint8Array(65536);
  for (let i = 0; i < demo.length; i++) demo[i] = (i * 131 + 17) & 0xff;
  loadPayloadBytes(demo, "selftest.bin");
});

el("presetSelect").addEventListener("change", () => {
  if (sender) el("demoFileBtn").click();
});

el("txToggleBtn").addEventListener("click", () => {
  txRunning = !txRunning;
  el("txToggleBtn").textContent = txRunning ? "Pause Fountain" : "Start Optical Fountain";
  if (txRunning) {
    txStartMs = performance.now();
    txLastTick = 0;
    requestAnimationFrame(txLoop);
  }
});

el("fullscreenBtn").addEventListener("click", () => {
  el("txCanvas").requestFullscreen?.();
});

el("camStartBtn").addEventListener("click", async () => {
  camStream = await navigator.mediaDevices.getUserMedia({
    video: { facingMode: "environment", width: { ideal: 1920 }, height: { ideal: 1080 }, frameRate: { ideal: 60 } },
    audio: false,
  });
  const video = el("camVideo");
  video.srcObject = camStream;
  await video.play();
  ensureReceiver(video.videoWidth || 1920, video.videoHeight || 1080);
  el("rxDownloadBox").classList.add("hidden");
  rxRunning = true;
  el("camStartBtn").disabled = true;
  el("camStopBtn").disabled = false;
  requestAnimationFrame(rxCameraLoop);
});

el("camStopBtn").addEventListener("click", () => {
  rxRunning = false;
  camStream?.getTracks().forEach((t) => t.stop());
  camStream = null;
  el("camStartBtn").disabled = false;
  el("camStopBtn").disabled = true;
});

el("rxResetBtn").addEventListener("click", () => {
  receiver?.reset();
  el("rxDownloadBox").classList.add("hidden");
  el("rxProgressFill").style.width = "0%";
});

el("loopbackBtn").addEventListener("click", () => {
  if (!airgapMod) return;
  const demo = new Uint8Array(32768);
  crypto.getRandomValues(demo);
  const lbSender = airgapMod.createSender(demo, {
    preset: AirgapPreset.BALANCED,
    filename: "loopback.bin",
  });
  ensureReceiver(AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
  el("rxDownloadBox").classList.add("hidden");

  const cnv = el("rxCanvas");
  cnv.width = AIRGAP_DEFAULT_WIDTH;
  cnv.height = AIRGAP_DEFAULT_HEIGHT;
  const ctx = cnv.getContext("2d");
  const img = ctx.createImageData(AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
  const rgba = new Uint8Array(img.data.buffer);

  try {
    for (let f = 0; f < 24; f++) {
      lbSender.renderFrameInto(f, AirgapPixelFormat.RGBA8, rgba);
      ctx.putImageData(img, 0, 0);
      const res = receiver.ingestFrame(AirgapPixelFormat.RGBA8, rgba, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
      updateReceiverHud(res, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
      if (res.status === AirgapStatus.COMPLETE) break;
    }
  } finally {
    lbSender.destroy();
  }
});

initWasm();
