/*
 * purrfec-airgap (AIRGAP_1.0 v2.0.0) — Zero-Dependency Offline Browser Multi-Grid & Duplex App
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

import {
  AIRGAP_DEFAULT_WIDTH,
  AIRGAP_DEFAULT_HEIGHT,
  AirgapPreset,
  AirgapGrid,
  AirgapFlags,
  AirgapBackend,
  AirgapPixelFormat,
  AirgapStatus,
  loadAirgapWasm,
} from "../bindings/wasm/airgap.mjs";

const PRESET_NAMES = ["Safe (K=3)", "Balanced (K=2)", "Turbo (K=2)", "Naive", "Continuous (60 Hz DPW-Tree)"];
const GRID_NAMES = {
  0: "Auto",
  1: "Coarse 69×40 (24px)",
  2: "Wide 104×60 (16px)",
  3: "Medium 138×80 (12px)",
  4: "Dense 208×120 (8px)",
};

// Minimal valid WASM SIMD128 probe (v128.const 0; drop)
const WASM_SIMD128_PROBE = new Uint8Array([
  0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
  0x01, 0x04, 0x01, 0x60, 0x00, 0x00, 0x03, 0x02,
  0x01, 0x00, 0x0a, 0x17, 0x01, 0x15, 0x00, 0xfd,
  0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x1a, 0x0b,
]);

let airgapMod = null;
let sender = null;
let receiver = null;
let currentPayload = null;
let currentFilename = "payload.bin";

let txRunning = false;
let txFrameSeq = 0;
let txLastTick = 0;
let txStartMs = 0;
let txImageData = null;
let txRgbaView = null;
let txActiveGrid = AirgapGrid.DENSE_208X120;
let txActivePreset = AirgapPreset.CONTINUOUS;

let txBeaconStream = null;
let txBeaconEnabled = false;

let camStream = null;
let rxRunning = false;
let rxBeaconVisible = false;
let rxBeaconImg = null;
let rxBeaconView = null;
let rxDownloadUrl = null;

const el = (id) => document.getElementById(id);

function hexShort(u8) {
  return Array.from(u8.slice(0, 8), (b) => b.toString(16).padStart(2, "0")).join("") + "…";
}

function resolveConcreteGrid(grid, preset) {
  if (grid >= AirgapGrid.COARSE_69X40 && grid <= AirgapGrid.DENSE_208X120) {
    return grid;
  }
  return preset === AirgapPreset.SAFE ? AirgapGrid.WIDE_104X60 : AirgapGrid.DENSE_208X120;
}

async function initWasm() {
  const badge = el("wasmBadge");
  const hasSimd = typeof WebAssembly.validate === "function" && WebAssembly.validate(WASM_SIMD128_PROBE);
  const candidates = [
    ["../build/wasm/purrfec_airgap_simd128.wasm", "../build/wasm/purrfec_airgap_scalar.wasm"],
    ["../build_wasm/purrfec_airgap_simd128.wasm", "../build_wasm/purrfec_airgap_scalar.wasm"],
    ["./purrfec_airgap_simd128.wasm", "./purrfec_airgap_scalar.wasm"],
  ];
  for (const [simdRel, scalRel] of candidates) {
    const order = hasSimd ? [simdRel, scalRel] : [scalRel];
    for (const rel of order) {
      try {
        airgapMod = await loadAirgapWasm(new URL(rel, import.meta.url));
        break;
      } catch {
        // Try next candidate path
      }
    }
    if (airgapMod) break;
  }
  if (!airgapMod) {
    badge.textContent = "WASM module not found (run scripts/build_wasm.sh build/wasm)";
    return;
  }
  const backendId = airgapMod.activeBackend(AirgapBackend.AUTO);
  badge.textContent = `AIRGAP v${airgapMod.versionString()} · ${airgapMod.backendName(backendId).toUpperCase()}`;
  el("camStartBtn").disabled = false;
  el("rxBeaconToggleBtn").disabled = false;
  el("loopbackBtn").disabled = false;
  el("rxResetBtn").disabled = false;
  el("txBeaconCamBtn").disabled = false;
  syncGridSelectState();
}

function ensureReceiver(maxW = 1920, maxH = 1200) {
  if (receiver) receiver.destroy();
  receiver = airgapMod.createReceiver({
    preset: AirgapPreset.BALANCED,
    grid: AirgapGrid.AUTO,
    backend: AirgapBackend.AUTO,
    maxCameraWidth: Math.max(maxW, AIRGAP_DEFAULT_WIDTH),
    maxCameraHeight: Math.max(maxH, AIRGAP_DEFAULT_HEIGHT),
    maxTransferBytes: 32 * 1024 * 1024,
  });
}

function syncGridSelectState() {
  const isCont = (Number(el("presetSelect").value) >>> 0) === AirgapPreset.CONTINUOUS;
  el("gridSelect").disabled = isCont;
}

function updateTxModeHud() {
  if (!airgapMod) return;
  if (txActivePreset === AirgapPreset.CONTINUOUS) {
    el("txModeInfo").textContent = "64×64 DPW-Tree (6 Octaves · 4,095 DoF) · Continuous";
    return;
  }
  const ginfo = airgapMod.gridInfo(txActiveGrid);
  el("txModeInfo").textContent =
    `${GRID_NAMES[txActiveGrid]} · ${PRESET_NAMES[txActivePreset]} (${ginfo.stripCount} strips)`;
}

function loadPayloadBytes(bytes, filename) {
  if (!airgapMod) return;
  currentPayload = bytes;
  currentFilename = filename;
  if (sender) {
    sender.destroy();
    sender = null;
  }
  const preset = Number(el("presetSelect").value) >>> 0;
  const grid = Number(el("gridSelect").value) >>> 0;
  const flags = txBeaconEnabled ? AirgapFlags.ADAPTIVE_STREAM : AirgapFlags.NONE;
  txActivePreset = preset;
  txActiveGrid = resolveConcreteGrid(grid, preset);

  sender = airgapMod.createSender(bytes, {
    preset,
    grid,
    flags,
    backend: AirgapBackend.AUTO,
    maxCameraWidth: 1280,
    maxCameraHeight: 720,
    filename,
    maxTransferBytes: Math.max(1024 * 1024, bytes.byteLength * 2),
  });
  const man = sender.manifest();
  txFrameSeq = 0;
  el("txFileInfo").textContent = `${man.filename} (${(bytes.byteLength / 1024).toFixed(1)} KiB)`;
  el("txBlocksInfo").textContent = `${man.totalBlocks} × ${man.blockBytes} B`;
  el("txSha256").textContent = hexShort(man.sha256);
  el("txFrameSeq").textContent = "0";
  el("txToggleBtn").disabled = false;
  updateTxModeHud();

  const ctx = el("txCanvas").getContext("2d");
  if (!txImageData) {
    txImageData = ctx.createImageData(AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
    txRgbaView = new Uint8Array(txImageData.data.buffer, txImageData.data.byteOffset, txImageData.data.byteLength);
  }
  sender.renderFrame(0, txRgbaView, AirgapPixelFormat.RGBA8);
  ctx.putImageData(txImageData, 0, 0);
}

function pollTxReturnBeacon() {
  if (!txBeaconEnabled || !txBeaconStream || !sender) return;
  const video = el("txBeaconVideo");
  if (video.readyState < 2 || video.videoWidth <= 0) return;
  const sc = el("txBeaconScratch");
  const w = Math.min(1280, video.videoWidth);
  const h = Math.min(720, video.videoHeight);
  if (sc.width !== w || sc.height !== h) {
    sc.width = w;
    sc.height = h;
  }
  const sctx = sc.getContext("2d", { willReadFrequently: true });
  sctx.drawImage(video, 0, 0, w, h);
  const img = sctx.getImageData(0, 0, w, h);
  const u8 = new Uint8Array(img.data.buffer, img.data.byteOffset, img.data.byteLength);
  const fb = sender.ingestBeacon(u8, w, h, AirgapPixelFormat.RGBA8);
  if (fb.transferComplete) {
    txRunning = false;
    el("txToggleBtn").textContent = "Start Optical Fountain";
    el("txBeaconHud").textContent = `ACK Verified (tag 0x${fb.peerSha256Tag.toString(16)}) · Auto-Stopped`;
    return;
  }
  if (fb.beaconDetected) {
    txActiveGrid = fb.activeGrid;
    txActivePreset = fb.activePreset;
    updateTxModeHud();
    el("txBeaconHud").textContent = fb.peerRxLocked
      ? `Beacon Locked · ${GRID_NAMES[fb.activeGrid]}`
      : "Beacon Seen · Waiting for RX Lock";
  }
}

function txLoop(nowMs) {
  if (!txRunning || !sender) return;
  const targetFps = Number(el("fpsSelect").value) || 60;
  const minDt = 1000 / targetFps - 1.5;
  if (nowMs - txLastTick >= minDt) {
    txLastTick = nowMs;
    if ((txFrameSeq & 1) === 0) {
      pollTxReturnBeacon();
      if (!txRunning) return;
    }
    const ctx = el("txCanvas").getContext("2d");
    sender.renderFrame(txFrameSeq, txRgbaView, AirgapPixelFormat.RGBA8);
    ctx.putImageData(txImageData, 0, 0);
    txFrameSeq += 1;

    if ((txFrameSeq & 7) === 0) {
      const pinfo = airgapMod.presetInfo(txActivePreset);
      const frameBytes = txActivePreset === AirgapPreset.CONTINUOUS
        ? pinfo.framePayloadBytes
        : pinfo.stripPayloadBytes * airgapMod.gridInfo(txActiveGrid).stripCount;
      const elapsedS = Math.max(0.001, (nowMs - txStartMs) / 1000);
      const mbps = (txFrameSeq * frameBytes) / (elapsedS * 1e6);
      el("txFrameSeq").textContent = String(txFrameSeq);
      el("txGoodput").textContent = `${mbps.toFixed(2)} MB/s`;
    }
  }
  requestAnimationFrame(txLoop);
}

function refreshRxBeaconCanvas() {
  if (!rxBeaconVisible || !receiver || !airgapMod) return;
  const bstate = receiver.feedback();
  const cnv = el("rxBeaconCanvas");
  const ctx = cnv.getContext("2d");
  if (!rxBeaconImg || rxBeaconImg.width !== cnv.width || rxBeaconImg.height !== cnv.height) {
    rxBeaconImg = ctx.createImageData(cnv.width, cnv.height);
    rxBeaconView = new Uint8Array(rxBeaconImg.data.buffer, rxBeaconImg.data.byteOffset, rxBeaconImg.data.byteLength);
  }
  airgapMod.renderBeacon(bstate, cnv.width, cnv.height, rxBeaconView, AirgapPixelFormat.RGBA8);
  ctx.putImageData(rxBeaconImg, 0, 0);
  el("rxBeaconSummary").textContent = bstate.ackDone
    ? `DONE ACK · tag 0x${bstate.sha256Tag.toString(16)}`
    : `Suggest ${GRID_NAMES[bstate.recommendedGrid]} · ${PRESET_NAMES[bstate.recommendedPreset]} (${bstate.measuredPxPerCell.toFixed(1)} px/cell)`;
}

function updateReceiverHud(st, frameW, frameH) {
  el("rxBlocks").textContent = st.blocksNeeded
    ? `${st.uniqueBlocksCollected} / ${st.blocksNeeded} blocks`
    : `${st.uniqueBlocksCollected} blocks`;
  const permille = st.blocksNeeded
    ? Math.min(1000, Math.round((1000 * st.uniqueBlocksCollected) / st.blocksNeeded))
    : 0;
  el("rxProgress").value = permille;
  el("rxGeom").textContent = `${st.anchorsDetected} / 4 · ${st.saddlesTracked} saddles`;
  el("rxPresetK1").textContent = st.detectedPreset === AirgapPreset.CONTINUOUS
    ? `64×64 DPW-Tree · Continuous (k1=${st.estimatedRadialK1.toFixed(2)})`
    : `${GRID_NAMES[st.detectedGrid] || "?"} · ${PRESET_NAMES[st.detectedPreset] || "?"} (k1=${st.estimatedRadialK1.toFixed(2)})`;
  el("rxScaleHud").textContent = (st.anchorsDetected >= 3 || st.measuredPxPerCell > 4.0)
    ? `${st.measuredPxPerCell.toFixed(1)} px/tile → ${GRID_NAMES[st.recommendedGrid] || "?"}`
    : "Searching…";
  el("rxStripsHud").textContent =
    `${st.stripsDecodedThisFrame} dec / ${st.stripsMrcCombinedThisFrame} mrc / ${st.stripsDfgcApplied} dfgc`;
  el("rxChannelHud").textContent =
    `${st.meanPilotSnrDb.toFixed(1)} dB · α=${st.estimatedBlendAlpha.toFixed(2)}`;

  refreshRxBeaconCanvas();

  const ov = el("rxOverlay");
  if (ov.width !== frameW || ov.height !== frameH) {
    ov.width = frameW;
    ov.height = frameH;
  }
  const octx = ov.getContext("2d");
  octx.clearRect(0, 0, frameW, frameH);
  if (st.anchorsDetected >= 3 || st.measuredPxPerCell > 4.0) {
    octx.strokeStyle = st.status === AirgapStatus.COMPLETE ? "#22c55e" : "#38bdf8";
    octx.lineWidth = 4;
    octx.beginPath();
    octx.moveTo(st.cornersXY[0], st.cornersXY[1]);
    for (let c = 1; c < 4; c++) {
      octx.lineTo(st.cornersXY[c * 2], st.cornersXY[c * 2 + 1]);
    }
    octx.closePath();
    octx.stroke();
  }

  if (st.status === AirgapStatus.COMPLETE) {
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
    const u8 = new Uint8Array(img.data.buffer, img.data.byteOffset, img.data.byteLength);
    const st = receiver.ingestFrame(u8, cnv.width, cnv.height, AirgapPixelFormat.RGBA8);
    updateReceiverHud(st, cnv.width, cnv.height);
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
  syncGridSelectState();
  if (currentPayload) loadPayloadBytes(currentPayload, currentFilename);
});

el("gridSelect").addEventListener("change", () => {
  if (currentPayload) loadPayloadBytes(currentPayload, currentFilename);
});

el("txBeaconCamBtn").addEventListener("click", async () => {
  if (txBeaconEnabled) {
    txBeaconEnabled = false;
    txBeaconStream?.getTracks().forEach((t) => t.stop());
    txBeaconStream = null;
    el("txBeaconCamBtn").textContent = "Enable 2-Laptop Beacon Cam";
    el("txBeaconHud").textContent = "1-Way Open-Loop";
    if (currentPayload) loadPayloadBytes(currentPayload, currentFilename);
    return;
  }
  txBeaconStream = await navigator.mediaDevices.getUserMedia({
    video: { facingMode: "user", width: { ideal: 1280 }, height: { ideal: 720 }, frameRate: { ideal: 30 } },
    audio: false,
  });
  const video = el("txBeaconVideo");
  video.srcObject = txBeaconStream;
  await video.play();
  txBeaconEnabled = true;
  el("txBeaconCamBtn").textContent = "Disable 2-Laptop Beacon Cam";
  el("txBeaconHud").textContent = "Scanning for Return Beacon…";
  if (currentPayload) loadPayloadBytes(currentPayload, currentFilename);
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

el("rxBeaconToggleBtn").addEventListener("click", () => {
  rxBeaconVisible = !rxBeaconVisible;
  el("rxBeaconPanel").classList.toggle("hidden", !rxBeaconVisible);
  el("rxBeaconToggleBtn").textContent = rxBeaconVisible
    ? "Hide 2-Laptop Return Beacon"
    : "Show 2-Laptop Return Beacon";
  if (rxBeaconVisible) {
    if (!receiver && airgapMod) ensureReceiver(1920, 1080);
    refreshRxBeaconCanvas();
  }
});

el("rxResetBtn").addEventListener("click", () => {
  receiver?.reset();
  el("rxDownloadBox").classList.add("hidden");
  el("rxProgress").value = 0;
  refreshRxBeaconCanvas();
});

el("loopbackBtn").addEventListener("click", () => {
  if (!airgapMod) return;
  const demo = new Uint8Array(24576);
  crypto.getRandomValues(demo);
  const selectedGrid = Number(el("gridSelect").value) >>> 0;
  const selectedPreset = Number(el("presetSelect").value) >>> 0;
  const lbSender = airgapMod.createSender(demo, {
    preset: selectedPreset,
    grid: selectedGrid,
    flags: AirgapFlags.ADAPTIVE_STREAM,
    maxCameraWidth: 640,
    maxCameraHeight: 320,
    filename: "loopback.bin",
  });
  ensureReceiver(AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
  el("rxDownloadBox").classList.add("hidden");

  const cnv = el("rxCanvas");
  cnv.width = AIRGAP_DEFAULT_WIDTH;
  cnv.height = AIRGAP_DEFAULT_HEIGHT;
  const ctx = cnv.getContext("2d");
  const img = ctx.createImageData(AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
  const rgba = new Uint8Array(img.data.buffer, img.data.byteOffset, img.data.byteLength);
  const bcnRgba = new Uint8Array(640 * 320 * 4);

  try {
    for (let f = 0; f < 64; f++) {
      lbSender.renderFrame(f, rgba, AirgapPixelFormat.RGBA8);
      ctx.putImageData(img, 0, 0);
      const st = receiver.ingestFrame(rgba, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AirgapPixelFormat.RGBA8);
      updateReceiverHud(st, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
      const bstate = receiver.feedback();
      airgapMod.renderBeacon(bstate, 640, 320, bcnRgba, AirgapPixelFormat.RGBA8);
      const sfb = lbSender.ingestBeacon(bcnRgba, 640, 320, AirgapPixelFormat.RGBA8);
      if (st.status === AirgapStatus.COMPLETE && sfb.transferComplete) break;
    }
  } finally {
    lbSender.destroy();
  }
});

initWasm();
