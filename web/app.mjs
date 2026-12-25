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
  AirgapLockMode,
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

const MAX_CAMERA_AXIS = 1920;
const FAST_MOBILE_AXIS = 1280;
const MAX_TRANSFER_BYTES = 33554432;
const LOCK_MODE_NAMES = ["None", "1-Anchor Close-Up", "2-Anchor Partial", "Multi-Anchor Lock", "4-Edge Border"];
const ANCHOR_LABELS = ["TL", "TR", "BR", "BL", "CL", "CR"];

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
let rxCapW = 0;
let rxCapH = 0;
let currentPayload = null;
let currentFilename = "payload.bin";

let txRunning = false;
let txFrameSeq = 0;
let txNextTickMs = 0;
let txStartMs = 0;
let txImageData = null;
let txRgbaView = null;
let txActiveGrid = AirgapGrid.DENSE_208X120;
let txActivePreset = AirgapPreset.CONTINUOUS;

let txBeaconStream = null;
let txBeaconEnabled = false;
let txBeaconGen = 0;

let camStream = null;
let rxRunning = false;
let rxCamGen = 0;
let rxLastFrameMs = 0;
let rxEmaFps = 0;
let rxEmaGrabMs = 0;
let rxEmaWasmMs = 0;
let rxZeroLockStreak = 0;
let rxUseFullAxis = false;
let lastDiagSnapshot = null;
let rxBeaconVisible = false;
let rxBeaconImg = null;
let rxBeaconView = null;
let rxDownloadUrl = null;

let fileLoadGen = 0;

const el = (id) => document.getElementById(id);

function setCamHud(text) {
  const node = el("rxCamHud");
  if (node) node.textContent = text;
}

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

function ensureReceiver(maxW = MAX_CAMERA_AXIS, maxH = MAX_CAMERA_AXIS) {
  const capW = Math.max(MAX_CAMERA_AXIS, maxW, AIRGAP_DEFAULT_WIDTH);
  const capH = Math.max(MAX_CAMERA_AXIS, maxH, AIRGAP_DEFAULT_HEIGHT);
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
    maxTransferBytes: MAX_TRANSFER_BYTES,
  });
  rxCapW = capW;
  rxCapH = capH;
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
  if (bytes.byteLength > MAX_TRANSFER_BYTES) {
    el("txFileInfo").textContent = `File exceeds 32 MiB limit (${(bytes.byteLength / 1048576).toFixed(1)} MiB)`;
    return;
  }
  txRunning = false;
  el("txToggleBtn").textContent = "Start Optical Fountain";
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

  try {
    sender = airgapMod.createSender(bytes, {
      preset,
      grid,
      flags,
      backend: AirgapBackend.AUTO,
      maxCameraWidth: 1280,
      maxCameraHeight: 1280,
      filename,
      maxTransferBytes: Math.min(MAX_TRANSFER_BYTES, Math.max(1024 * 1024, bytes.byteLength)),
    });
  } catch (err) {
    el("txFileInfo").textContent = `Sender error: ${err?.message || String(err)}`;
    el("txToggleBtn").disabled = true;
    return;
  }

  const man = sender.manifest();
  txFrameSeq = 0;
  txNextTickMs = 0;
  el("txFileInfo").textContent = `${man.filename} (${(bytes.byteLength / 1024).toFixed(1)} KiB)`;
  el("txBlocksInfo").textContent = `${man.totalBlocks} × ${man.blockBytes} B`;
  el("txSha256").textContent = hexShort(man.sha256);
  el("txFrameSeq").textContent = "0";
  el("txGoodput").textContent = "0.00 MB/s";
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
  if (video.readyState < 2 || video.videoWidth <= 0 || video.videoHeight <= 0) return;
  const sc = el("txBeaconScratch");
  const vw = video.videoWidth;
  const vh = video.videoHeight;
  const scale = Math.min(1, 1280 / Math.max(vw, vh));
  const w = Math.max(160, Math.round(vw * scale));
  const h = Math.max(96, Math.round(vh * scale));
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
  if (document.hidden) {
    txNextTickMs = 0;
    requestAnimationFrame(txLoop);
    return;
  }
  const targetFps = Number(el("fpsSelect").value) || 60;
  const stepMs = 1000 / targetFps;
  if (txNextTickMs <= 0) {
    txNextTickMs = nowMs;
  }
  if (nowMs >= txNextTickMs) {
    txNextTickMs = (nowMs - txNextTickMs > 250)
      ? (nowMs + stepMs)
      : (txNextTickMs + stepMs);
    if (txFrameSeq >= 2 && (txFrameSeq & 1) === 0) {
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
  if (txRunning) requestAnimationFrame(txLoop);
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
  const diag = receiver ? receiver.diagnostics() : null;
  const maxAnc = st.detectedPreset === AirgapPreset.CONTINUOUS ? 6 : 4;
  const lockTag = diag ? (LOCK_MODE_NAMES[diag.lockMode] || "Locked") : "";
  el("rxGeom").textContent = st.detectedPreset === AirgapPreset.CONTINUOUS
    ? `${st.anchorsDetected} / ${maxAnc} · ${lockTag}`
    : `${st.anchorsDetected} / ${maxAnc} · ${st.saddlesTracked} saddles`;
  el("rxPresetK1").textContent = st.detectedPreset === AirgapPreset.CONTINUOUS
    ? `${diag?.activeResampleGrid || 64}×${diag?.activeResampleGrid || 64} DPW-Tree · Continuous (k1=${st.estimatedRadialK1.toFixed(2)})`
    : `${GRID_NAMES[st.detectedGrid] || "?"} · ${PRESET_NAMES[st.detectedPreset] || "?"} (k1=${st.estimatedRadialK1.toFixed(2)})`;
  el("rxScaleHud").textContent = (st.anchorsDetected >= 1 || st.measuredPxPerCell > 4.0)
    ? `${st.measuredPxPerCell.toFixed(1)} px/tile · ${diag && diag.tilesCropped > 0 ? `Partial (${diag.tilesVisible}/${diag.tilesTotal})` : "Full View"}`
    : "Searching…";

  if (diag) {
    const ancStr = ANCHOR_LABELS.slice(0, maxAnc)
      .map((nm, idx) => `${nm}${(diag.cornerMask & (1 << idx)) ? "✓" : "✗"}`)
      .join(" ");
    el("diagAnchors").textContent =
      `${ancStr} · ${LOCK_MODE_NAMES[diag.lockMode] || "None"} · rms ${diag.reprojRmsPx.toFixed(2)}px · ` +
      `vis ${diag.tilesVisible} / crop ${diag.tilesCropped} / glare ${diag.tilesGlared}`;

    const fseqParts = [];
    if (diag.hdrPhasesValid & 1) fseqParts.push(`p0=${diag.hdrPhase0Fseq}`);
    if (diag.hdrPhasesValid & 2) fseqParts.push(`p1=${diag.hdrPhase1Fseq}`);
    const fseqStr = fseqParts.length ? fseqParts.join(",") : "—";
    const deltaStr = diag.fseqDelta >= 0 ? `+${diag.fseqDelta}` : `${diag.fseqDelta}`;
    const gridStr = diag.activeResampleGrid ? `${diag.activeResampleGrid}×${diag.activeResampleGrid}` : "8×8";
    el("diagHeaders").textContent =
      `Top${diag.hdrTopOk ? "✓" : "✗"} Mid${diag.hdrMidOk ? "✓" : "✗"} Bot${diag.hdrBotOk ? "✓" : "✗"} · ` +
      `fseq ${fseqStr} (Δ${deltaStr}) · grid ${gridStr} · grab ${rxEmaGrabMs.toFixed(1)}ms / wasm ${rxEmaWasmMs.toFixed(1)}ms`;

    const dnWarn = diag.stairMaxDn >= 252 ? " [CLIP!]" : (diag.stairMaxDn > 0 && diag.stairMaxDn - diag.stairMinDn < 80 ? " [LOW-CTR]" : "");
    const bStr = diag.bandSnrDb.map((v) => v > 0.05 ? v.toFixed(1) : "—").join(" / ");
    el("diagBands").textContent =
      `DN ${diag.stairMinDn.toFixed(0)}..${diag.stairMaxDn.toFixed(0)}${dnWarn} · glare ${diag.glarePct.toFixed(1)}% · ` +
      `Bands(T→B): ${bStr} dB`;

    for (let lv = 0; lv < 6; lv++) {
      el(`dSnr${lv}`).textContent = diag.levelSnrDb[lv] > 0.05 ? diag.levelSnrDb[lv].toFixed(1) : "—";
      el(`dDec${lv}`).textContent = `${diag.levelDecodedFrame[lv]}/${diag.levelDecodedTotal[lv]}`;
      el(`dRej${lv}`).textContent = String(diag.levelRejectedTotal[lv]);
    }

    lastDiagSnapshot = {
      ts: new Date().toISOString(),
      ua: navigator.userAgent,
      cam: { frameW, frameH, fps: Number(rxEmaFps.toFixed(1)), grabMs: Number(rxEmaGrabMs.toFixed(2)), wasmMs: Number(rxEmaWasmMs.toFixed(2)) },
      progress: { uniqueBlocks: st.uniqueBlocksCollected, blocksNeeded: st.blocksNeeded, complete: st.transferComplete },
      channel: {
        pxPerTile: Number(st.measuredPxPerCell.toFixed(2)),
        meanSnrDb: Number(st.meanPilotSnrDb.toFixed(2)),
        blendAlpha: Number(st.estimatedBlendAlpha.toFixed(3)),
        ghostBeta: Number(st.estimatedGhostBeta.toFixed(3)),
        radialK1: Number(st.estimatedRadialK1.toFixed(3)),
      },
      diag,
    };
  }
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
  if (st.anchorsDetected >= 1 || st.measuredPxPerCell > 4.0) {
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
    el("camStartBtn").disabled = false;
    el("camStopBtn").disabled = true;
  }
}

function rxCameraLoop(nowMs) {
  if (!rxRunning || !camStream) return;
  try {
    const video = el("camVideo");
    if (video.readyState >= 2 && video.videoWidth > 0 && video.videoHeight > 0) {
      const vw = video.videoWidth;
      const vh = video.videoHeight;
      const targetAxis = rxUseFullAxis ? MAX_CAMERA_AXIS : FAST_MOBILE_AXIS;
      const scale = Math.min(1, targetAxis / Math.max(vw, vh));
      const cw = Math.max(160, Math.round(vw * scale));
      const ch = Math.max(120, Math.round(vh * scale));
      if (!receiver || cw > rxCapW || ch > rxCapH) {
        ensureReceiver(MAX_CAMERA_AXIS, MAX_CAMERA_AXIS);
      }

      const cnv = el("rxCanvas");
      if (cnv.width !== cw || cnv.height !== ch) {
        cnv.width = cw;
        cnv.height = ch;
      }
      const tGrab0 = performance.now();
      const ctx = cnv.getContext("2d", { willReadFrequently: true });
      ctx.drawImage(video, 0, 0, cw, ch);
      const img = ctx.getImageData(0, 0, cw, ch);
      const tGrab1 = performance.now();
      const u8 = new Uint8Array(img.data.buffer, img.data.byteOffset, img.data.byteLength);
      const st = receiver.ingestFrame(u8, cw, ch, AirgapPixelFormat.RGBA8);
      const tWasm1 = performance.now();

      const grabMs = tGrab1 - tGrab0;
      const wasmMs = tWasm1 - tGrab1;
      rxEmaGrabMs = rxEmaGrabMs > 0 ? (0.80 * rxEmaGrabMs + 0.20 * grabMs) : grabMs;
      rxEmaWasmMs = rxEmaWasmMs > 0 ? (0.80 * rxEmaWasmMs + 0.20 * wasmMs) : wasmMs;

      // Auto-step to full 1920 axis only when searching for a tiny across-the-room screen (< 17 px/tile);
      // stay at fast 1280 axis for close/medium mobile scans (2.25x faster iOS GPU getImageData + 45-60 fps!).
      if (st.anchorsDetected === 0 && st.measuredPxPerCell <= 0) {
        rxZeroLockStreak += 1;
        if (rxZeroLockStreak >= 18) rxUseFullAxis = true;
      } else {
        rxZeroLockStreak = 0;
        if (!rxUseFullAxis && st.measuredPxPerCell > 0 && st.measuredPxPerCell < 17.0) {
          rxUseFullAxis = true;
        } else if (rxUseFullAxis && st.measuredPxPerCell >= 30.0) {
          rxUseFullAxis = false;
        }
      }

      const tNow = typeof nowMs === "number" ? nowMs : performance.now();
      if (rxLastFrameMs > 0 && tNow > rxLastFrameMs) {
        const instFps = 1000 / (tNow - rxLastFrameMs);
        rxEmaFps = rxEmaFps > 0 ? (0.85 * rxEmaFps + 0.15 * instFps) : instFps;
      }
      rxLastFrameMs = tNow;
      const dimLabel = (vw === cw && vh === ch) ? `${cw}×${ch}` : `${vw}×${vh}→${cw}×${ch}`;
      setCamHud(`${dimLabel} · ${rxEmaFps.toFixed(1)} fps`);

      updateReceiverHud(st, cw, ch);
    } else {
      setCamHud(`Waiting for video (state ${video.readyState})…`);
    }
  } catch (err) {
    setCamHud(`Error: ${err?.message || String(err)}`);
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
  const myGen = ++fileLoadGen;
  const buf = new Uint8Array(await f.arrayBuffer());
  if (myGen !== fileLoadGen) return;
  loadPayloadBytes(buf, f.name.slice(0, 15));
});

el("demoFileBtn").addEventListener("click", () => {
  ++fileLoadGen;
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
  const myGen = ++txBeaconGen;
  if (txBeaconEnabled || txBeaconStream) {
    txBeaconEnabled = false;
    txBeaconStream?.getTracks().forEach((t) => t.stop());
    txBeaconStream = null;
    el("txBeaconCamBtn").textContent = "Enable 2-Laptop Beacon Cam";
    el("txBeaconHud").textContent = "1-Way Open-Loop";
    if (currentPayload) loadPayloadBytes(currentPayload, currentFilename);
    return;
  }
  try {
    const stream = await navigator.mediaDevices.getUserMedia({
      video: { facingMode: "user", width: { ideal: 1280 }, height: { ideal: 720 }, frameRate: { ideal: 30 } },
      audio: false,
    });
    if (myGen !== txBeaconGen) {
      stream.getTracks().forEach((t) => t.stop());
      return;
    }
    txBeaconStream = stream;
    const video = el("txBeaconVideo");
    video.srcObject = stream;
    await video.play();
    if (myGen !== txBeaconGen) {
      stream.getTracks().forEach((t) => t.stop());
      if (txBeaconStream === stream) txBeaconStream = null;
      return;
    }
    txBeaconEnabled = true;
    el("txBeaconCamBtn").textContent = "Disable 2-Laptop Beacon Cam";
    el("txBeaconHud").textContent = "Scanning for Return Beacon…";
    if (currentPayload) loadPayloadBytes(currentPayload, currentFilename);
  } catch (err) {
    el("txBeaconHud").textContent = `Beacon Cam Error: ${err?.message || String(err)}`;
  }
});

el("txToggleBtn").addEventListener("click", () => {
  txRunning = !txRunning;
  el("txToggleBtn").textContent = txRunning ? "Pause Fountain" : "Start Optical Fountain";
  if (txRunning) {
    txStartMs = performance.now();
    txNextTickMs = 0;
    requestAnimationFrame(txLoop);
  }
});

el("fullscreenBtn").addEventListener("click", () => {
  const cnv = el("txCanvas");
  if (cnv.requestFullscreen) {
    cnv.requestFullscreen();
  } else if (cnv.webkitRequestFullscreen) {
    cnv.webkitRequestFullscreen();
  }
});

el("camStartBtn").addEventListener("click", async () => {
  const myGen = ++rxCamGen;
  el("camStartBtn").disabled = true;
  el("camStopBtn").disabled = false;
  setCamHud("Opening camera…");
  try {
    camStream?.getTracks().forEach((t) => t.stop());
    camStream = null;
    const stream = await navigator.mediaDevices.getUserMedia({
      video: {
        facingMode: { ideal: "environment" },
        width: { ideal: 1920 },
        height: { ideal: 1080 },
        frameRate: { ideal: 60 },
      },
      audio: false,
    });
    if (myGen !== rxCamGen) {
      stream.getTracks().forEach((t) => t.stop());
      return;
    }
    camStream = stream;
    const video = el("camVideo");
    video.srcObject = stream;
    await video.play();
    if (myGen !== rxCamGen) {
      stream.getTracks().forEach((t) => t.stop());
      if (camStream === stream) camStream = null;
      return;
    }
    const initW = Math.min(MAX_CAMERA_AXIS, video.videoWidth || MAX_CAMERA_AXIS);
    const initH = Math.min(MAX_CAMERA_AXIS, video.videoHeight || MAX_CAMERA_AXIS);
    ensureReceiver(initW, initH);
    el("rxDownloadBox").classList.add("hidden");
    rxLastFrameMs = 0;
    rxEmaFps = 0;
    rxRunning = true;
    requestAnimationFrame(rxCameraLoop);
  } catch (err) {
    if (myGen === rxCamGen) {
      rxRunning = false;
      el("camStartBtn").disabled = false;
      el("camStopBtn").disabled = true;
      setCamHud(`Camera error: ${err?.message || String(err)}`);
    }
  }
});

el("camStopBtn").addEventListener("click", () => {
  ++rxCamGen;
  rxRunning = false;
  camStream?.getTracks().forEach((t) => t.stop());
  camStream = null;
  el("camStartBtn").disabled = false;
  el("camStopBtn").disabled = true;
  setCamHud("Stopped");
});

el("rxBeaconToggleBtn").addEventListener("click", () => {
  rxBeaconVisible = !rxBeaconVisible;
  el("rxBeaconPanel").classList.toggle("hidden", !rxBeaconVisible);
  el("rxBeaconToggleBtn").textContent = rxBeaconVisible
    ? "Hide 2-Laptop Return Beacon"
    : "Show 2-Laptop Return Beacon";
  if (rxBeaconVisible) {
    if (!receiver && airgapMod) ensureReceiver(MAX_CAMERA_AXIS, MAX_CAMERA_AXIS);
    refreshRxBeaconCanvas();
  }
});

el("rxResetBtn").addEventListener("click", () => {
  receiver?.reset();
  rxZeroLockStreak = 0;
  rxUseFullAxis = false;
  el("rxDownloadBox").classList.add("hidden");
  el("rxProgress").value = 0;
  refreshRxBeaconCanvas();
});

el("copyDiagBtn").addEventListener("click", async (ev) => {
  ev.preventDefault();
  ev.stopPropagation();
  const text = lastDiagSnapshot
    ? JSON.stringify(lastDiagSnapshot, null, 2)
    : JSON.stringify({ status: "no_frames_yet", ts: new Date().toISOString() }, null, 2);
  const btn = el("copyDiagBtn");
  const fb = el("diagCopyFallback");
  try {
    if (navigator.clipboard && typeof navigator.clipboard.writeText === "function") {
      await navigator.clipboard.writeText(text);
      btn.textContent = "Copied!";
      fb.classList.add("hidden");
    } else {
      throw new Error("Clipboard API unavailable");
    }
  } catch {
    fb.value = text;
    fb.classList.remove("hidden");
    fb.focus();
    fb.select();
    btn.textContent = "Shown Below";
  }
  setTimeout(() => { btn.textContent = "Copy Diagnostics"; }, 1800);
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
      setCamHud(`${AIRGAP_DEFAULT_WIDTH}×${AIRGAP_DEFAULT_HEIGHT} · Loopback`);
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
