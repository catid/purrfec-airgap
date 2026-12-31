/*
 * purrfec-airgap (AIRGAP_1.0) — Zero-Dependency Offline Browser Any-Crop & Duplex App
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

function assetUrl(path) {
  const url = new URL(path, import.meta.url);
  url.search = new URL(import.meta.url).search;
  return url;
}

const {
  AIRGAP_DEFAULT_WIDTH,
  AIRGAP_DEFAULT_HEIGHT,
  AirgapDisplayProfile,
  AirgapFlags,
  AirgapBackend,
  AirgapPixelFormat,
  AirgapStatus,
  loadAirgapWasm,
} = await import(assetUrl("../bindings/wasm/airgap.mjs"));
const { createQrSvgElement } = await import(assetUrl("./qr.mjs"));
const {
  projectViewportOntoDisplay,
  StuckSenderTracker,
  VideoFramePacer,
  computeReceiverGuidance,
} = await import(assetUrl("./guidance.mjs"));

const SECRET_PHOTO_REL = "./secret-photo.jpg";
const DISPLAY_PROFILE_NAMES = {
  [AirgapDisplayProfile.UNIVERSAL]: "Universal (28 B/tile · VA-LCD Safe)",
  [AirgapDisplayProfile.FAST_IPS_OLED]: "Fast IPS / OLED (32 B/tile · Dual-H16)",
};

const MAX_CAMERA_AXIS = 1920;
const FAST_MOBILE_AXIS = 1280;
const ADAPTIVE_AXES = [1280, 960, 768, 640];
const ROI_MAX_AXIS = 1344;
const MAX_TRANSFER_BYTES = 33554432;
const LOCK_MODE_NAMES = ["None", "1-Anchor Close-Up", "2-Hub Partial", "91-Hub Lattice Lock", "4-Edge Border"];
const REGION_LABELS = ["TL", "TR", "BR", "BL", "CL", "CR", "CT", "CB", "QL", "QR"];
const SHELL_KEYS = ["Sm1", "Sfar", "S0", "S1", "S2"];

const WASM_SIMD128_PROBE = new Uint8Array([
  0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
  0x01, 0x04, 0x01, 0x60, 0x00, 0x00, 0x03, 0x02,
  0x01, 0x00, 0x0a, 0x17, 0x01, 0x15, 0x00, 0xfd,
  0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x1a, 0x0b,
]);

let airgapMod = null;
let resolvedWasmUrl = null;
let sender = null;
let receiver = null;
let rxCapW = 0;
let rxCapH = 0;
let currentPayload = null;
let currentFilename = "payload.bin";
let activeMode = "send";
let secretPhotoAutoLoaded = false;

let rxWorker = null;
let rxWorkerReady = false;
let rxWorkerBusy = false;
let rxWorkerFallback = false;
let rxWorkerBackend = "";
let rxWorkerError = null;
let rxWorkerDroppedFrames = 0;
let lastBeaconState = null;

let txRunning = false;
let txSessionEpoch = -1;
let rxResetNoticeUntil = 0;
let txAnimId = null;
let txFrameSeq = 0;
let txStartSeq = 0;
let txNextTickMs = 0;
let txStartMs = 0;
let txImageData = null;
let txRgbaView = null;
let txActiveProfile = AirgapDisplayProfile.UNIVERSAL;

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
let rxEmaLockedWasmMs = 0;
let rxEmaUnlockedWasmMs = 0;
let rxZeroLockStreak = 0;
let rxUseFullAxis = false;
let rxAxisIdx = 0;
let rxSlowStreak = 0;
let rxFastStreak = 0;
let rxRoi = null;
let rxRoiUnlockStreak = 0;
let lastDiagSnapshot = null;
let rxBeaconVisible = false;
let rxBeaconImg = null;
let rxBeaconView = null;
let rxDownloadUrl = null;
let rxAutoDownloadedGen = -1;

const rxStuckTracker = new StuckSenderTracker({ thresholdMs: 2000, minLockedFrames: 8 });
const rxFramePacer = new VideoFramePacer({ fallbackIntervalMs: 45 });

let fileLoadGen = 0;

const el = (id) => document.getElementById(id);

function setCamHud(text) {
  const node = el("rxCamHud");
  if (node) node.textContent = text;
}

function hexShort(u8) {
  return Array.from(u8.slice(0, 8), (b) => b.toString(16).padStart(2, "0")).join("") + "…";
}

function sanitizeDownloadFilename(rawName, fallback = "recovered.bin") {
  let s = String(rawName || "");
  const nul = s.indexOf("\0");
  if (nul >= 0) s = s.slice(0, nul);
  const slash = Math.max(s.lastIndexOf("/"), s.lastIndexOf("\\"));
  if (slash >= 0) s = s.slice(slash + 1);
  if (/^[A-Za-z]:/.test(s)) s = s.slice(2);
  s = s
    .replace(/\x1b\[[\x20-\x3f]*[\x40-\x7e]/g, "")
    .replace(/\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)?/g, "")
    .replace(/\x1b[\x40-\x5f]?/g, "")
    .replace(/[\x00-\x1f\x7f-\x9f/\\:*?"<>|`$;&]/g, "")
    .trim();
  if (!s || /^\.+$/.test(s)) return fallback;
  return s;
}

function fitManifestFilename(rawName) {
  const clean = sanitizeDownloadFilename(rawName, "payload.bin");
  if (clean === "secret-photo.jpg") return "secretphoto.jpg";
  if (clean.length <= 15) return clean;
  const dot = clean.lastIndexOf(".");
  if (dot > 0 && clean.length - dot <= 6) {
    const ext = clean.slice(dot);
    const stem = clean.slice(0, Math.max(1, 15 - ext.length));
    return stem + ext;
  }
  return clean.slice(0, 15);
}

function detectImageMime(bytes, filename) {
  if (bytes instanceof Uint8Array && bytes.byteLength >= 4) {
    if (bytes[0] === 0xff && bytes[1] === 0xd8 && bytes[2] === 0xff) return "image/jpeg";
    if (bytes.byteLength >= 8 &&
        bytes[0] === 0x89 && bytes[1] === 0x50 && bytes[2] === 0x4e && bytes[3] === 0x47 &&
        bytes[4] === 0x0d && bytes[5] === 0x0a && bytes[6] === 0x1a && bytes[7] === 0x0a) {
      return "image/png";
    }
    if (bytes.byteLength >= 6 &&
        bytes[0] === 0x47 && bytes[1] === 0x49 && bytes[2] === 0x46 && bytes[3] === 0x38) {
      return "image/gif";
    }
    if (bytes.byteLength >= 12 &&
        bytes[0] === 0x52 && bytes[1] === 0x49 && bytes[2] === 0x46 && bytes[3] === 0x46 &&
        bytes[8] === 0x57 && bytes[9] === 0x45 && bytes[10] === 0x42 && bytes[11] === 0x50) {
      return "image/webp";
    }
  }
  const low = String(filename || "").toLowerCase();
  if (low.endsWith(".jpg") || low.endsWith(".jpeg")) return "image/jpeg";
  if (low.endsWith(".png")) return "image/png";
  if (low.endsWith(".gif")) return "image/gif";
  if (low.endsWith(".webp")) return "image/webp";
  return null;
}

function ensureImageExtension(filename, mime) {
  const base = String(filename || "recovered.bin");
  if (/\.(jpe?g|png|gif|webp)$/i.test(base)) return base;
  const extMap = { "image/jpeg": ".jpg", "image/png": ".png", "image/gif": ".gif", "image/webp": ".webp" };
  return base + (extMap[mime] || "");
}

function stopCamera(hudText = "Stopped") {
  ++rxCamGen;
  rxRunning = false;
  rxWorkerBusy = false;
  rxRoi = null;
  rxRoiUnlockStreak = 0;
  rxFramePacer.reset();
  camStream?.getTracks().forEach((t) => t.stop());
  camStream = null;
  el("camStartBtn").disabled = !airgapMod;
  el("camStopBtn").disabled = true;
  if (hudText) setCamHud(hudText);
}

function clearRxImagePreview() {
  const img = el("rxPreviewImg");
  if (img) {
    img.classList.add("hidden");
    img.removeAttribute("src");
  }
  el("rxCanvas")?.classList.remove("hidden");
  el("rxOverlay")?.classList.remove("hidden");
}

function handleDecodedCameraFrame(st, diag, bstate, grabMs, wasmMs, camMeta, manifestOverride = null, payloadOverride = null) {
  const { vw, vh, sx, sy, sw, sh, cw, ch, useRoi } = camMeta;
  if (bstate) lastBeaconState = bstate;

  rxEmaGrabMs = rxEmaGrabMs > 0 ? (0.80 * rxEmaGrabMs + 0.20 * grabMs) : grabMs;
  rxEmaWasmMs = rxEmaWasmMs > 0 ? (0.80 * rxEmaWasmMs + 0.20 * wasmMs) : wasmMs;
  if (st.anchorsDetected >= 4) {
    rxEmaLockedWasmMs = rxEmaLockedWasmMs > 0 ? (0.80 * rxEmaLockedWasmMs + 0.20 * wasmMs) : wasmMs;
  } else {
    rxEmaUnlockedWasmMs = rxEmaUnlockedWasmMs > 0 ? (0.80 * rxEmaUnlockedWasmMs + 0.20 * wasmMs) : wasmMs;
  }

  const totalFrameMs = rxEmaGrabMs + rxEmaWasmMs;
  if (totalFrameMs > 28.0) {
    rxSlowStreak += 1;
    rxFastStreak = 0;
    if (rxSlowStreak >= 8 && !rxUseFullAxis && rxAxisIdx + 1 < ADAPTIVE_AXES.length &&
        (st.anchorsDetected === 0 || st.measuredPxPerTile >= 22.0)) {
      rxAxisIdx += 1;
      rxSlowStreak = 0;
    }
  } else if (totalFrameMs < 14.0) {
    rxFastStreak += 1;
    rxSlowStreak = 0;
    if (rxFastStreak >= 24 && rxAxisIdx > 0) {
      rxAxisIdx -= 1;
      rxFastStreak = 0;
    }
  } else {
    rxSlowStreak = 0;
    rxFastStreak = 0;
  }

  updateNativeDisplayRoi(st, diag, vw, vh, sx, sy, sw, sh, cw, ch);

  if (!rxRoi?.active) {
    if (rxEmaWasmMs > 20.0 || (st.anchorsDetected === 0 && wasmMs > 22.0)) {
      rxUseFullAxis = false;
    } else if (st.anchorsDetected === 0) {
      rxZeroLockStreak += 1;
      if (rxZeroLockStreak >= 18 && rxEmaWasmMs <= 14.0) {
        rxUseFullAxis = true;
      }
    } else {
      rxZeroLockStreak = 0;
      const dynamicAxis = ADAPTIVE_AXES[rxAxisIdx] || ADAPTIVE_AXES[0];
      const pxAtDynamic = st.measuredPxPerTile * (dynamicAxis / Math.max(1, Math.max(cw, ch)));
      if (!rxUseFullAxis && st.measuredPxPerTile > 0 && st.measuredPxPerTile < 16.5 && rxEmaWasmMs <= 16.0) {
        rxUseFullAxis = true;
      } else if (rxUseFullAxis && (pxAtDynamic >= 24.0 || rxEmaWasmMs > 20.0)) {
        rxUseFullAxis = false;
      }
    }
  } else {
    rxZeroLockStreak = 0;
  }

  const tNow = performance.now();
  if (rxLastFrameMs > 0 && tNow > rxLastFrameMs) {
    const instFps = 1000 / (tNow - rxLastFrameMs);
    rxEmaFps = rxEmaFps > 0 ? (0.85 * rxEmaFps + 0.15 * instFps) : instFps;
  }
  rxLastFrameMs = tNow;
  const workerTag = (rxWorker && rxWorkerReady && !rxWorkerFallback) ? "W" : "M";
  const dimLabel = useRoi
    ? `${vw}×${vh} [ROI ${cw}×${ch}]`
    : ((vw === cw && vh === ch) ? `${cw}×${ch}` : `${vw}×${vh}→${cw}×${ch}`);
  setCamHud(`${dimLabel} · ${rxEmaFps.toFixed(1)} fps (${workerTag})`);

  updateReceiverHud(st, cw, ch, diag, bstate, manifestOverride, payloadOverride);
}

function initRxWorker(wasmUrl) {
  if (typeof Worker !== "function" || !wasmUrl) {
    rxWorkerFallback = true;
    rxWorkerError = typeof Worker !== "function" ? "Worker API unavailable" : "No WASM URL";
    return Promise.resolve(false);
  }
  return new Promise((resolve) => {
    let settled = false;
    const finish = (ok) => {
      if (!settled) {
        settled = true;
        if (!ok) {
          rxWorker?.terminate();
          rxWorker = null;
        }
        resolve(ok);
      }
    };
    const timer = setTimeout(() => {
      if (!rxWorkerReady) {
        rxWorkerFallback = true;
        rxWorkerError = "Worker init timed out (1500ms)";
        finish(false);
      }
    }, 1500);

    try {
      const w = new Worker(assetUrl("./rx_worker.mjs"), { type: "module" });
      rxWorker = w;
      w.addEventListener("message", (ev) => {
        if (rxWorker !== w) return;
        const msg = ev.data;
        if (!msg || typeof msg !== "object") return;
        if (msg.type === "ready") {
          clearTimeout(timer);
          rxWorkerReady = true;
          rxWorkerFallback = false;
          rxWorkerBackend = String(msg.backendName || "");
          if (msg.feedback) lastBeaconState = msg.feedback;
          finish(true);
          return;
        }
        if (msg.type === "resetDone") {
          if (msg.feedback) lastBeaconState = msg.feedback;
          refreshRxBeaconCanvas();
          return;
        }
        if (msg.type === "sessionReset") {
          if (!rxRunning || msg.gen !== rxCamGen) return;
          showSessionReset(msg.feedback);
          return;
        }
        if (msg.type === "frameResult") {
          if (!rxRunning || msg.gen !== rxCamGen) return;
          rxWorkerBusy = false;
          const payloadU8 = msg.payloadBuf instanceof ArrayBuffer ? new Uint8Array(msg.payloadBuf) : null;
          handleDecodedCameraFrame(
            msg.st, msg.diag, msg.feedback, msg.grabMs, msg.wasmMs,
            msg.camMeta, msg.manifest, payloadU8
          );
          return;
        }
        if (msg.type === "workerError") {
          clearTimeout(timer);
          if (msg.stage === "frame" && msg.gen !== rxCamGen) return;
          rxWorkerBusy = false;
          rxWorkerError = `${msg.stage || "worker"}: ${msg.message || "unknown error"}`;
          if (msg.stage === "init") {
            rxWorkerReady = false;
            rxWorkerFallback = true;
            finish(false);
          } else if (rxRunning) {
            setCamHud(`Worker error (${rxWorkerError}) — switching to main thread`);
            rxWorkerFallback = true;
          }
        }
      });
      w.addEventListener("error", (ev) => {
        if (rxWorker !== w) return;
        clearTimeout(timer);
        rxWorkerBusy = false;
        rxWorkerReady = false;
        rxWorkerFallback = true;
        rxWorkerError = ev?.message || "Worker script error";
        finish(false);
      });
      w.postMessage({
        type: "init",
        wasmUrl: wasmUrl.href,
        maxW: MAX_CAMERA_AXIS,
        maxH: MAX_CAMERA_AXIS,
        maxTransferBytes: MAX_TRANSFER_BYTES,
      });
    } catch (err) {
      clearTimeout(timer);
      rxWorkerReady = false;
      rxWorkerFallback = true;
      rxWorkerError = err?.message || String(err);
      finish(false);
    }
  });
}

async function initWasm() {
  const badge = el("wasmBadge");
  const hasSimd = typeof WebAssembly.validate === "function" && WebAssembly.validate(WASM_SIMD128_PROBE);
  const candidates = [
    ["./wasm/purrfec_airgap_simd128.wasm", "./wasm/purrfec_airgap_scalar.wasm"],
    ["../build/wasm/purrfec_airgap_simd128.wasm", "../build/wasm/purrfec_airgap_scalar.wasm"],
    ["../build_wasm/purrfec_airgap_simd128.wasm", "../build_wasm/purrfec_airgap_scalar.wasm"],
    ["./purrfec_airgap_simd128.wasm", "./purrfec_airgap_scalar.wasm"],
  ];
  for (const [simdRel, scalRel] of candidates) {
    const order = hasSimd ? [simdRel, scalRel] : [scalRel];
    for (const rel of order) {
      try {
        const candidateUrl = assetUrl(rel);
        airgapMod = await loadAirgapWasm(candidateUrl);
        resolvedWasmUrl = candidateUrl;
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
  const workerOk = await initRxWorker(resolvedWasmUrl);
  const backendId = airgapMod.activeBackend(AirgapBackend.AUTO);
  const workerSuffix = workerOk ? " · WORKER" : "";
  badge.textContent = `AIRGAP v${airgapMod.versionString()} · ${airgapMod.backendName(backendId).toUpperCase()}${workerSuffix}`;
  el("camStartBtn").disabled = false;
  el("rxBeaconToggleBtn").disabled = false;
  el("loopbackBtn").disabled = false;
  el("rxResetBtn").disabled = false;
  el("txBeaconCamBtn").disabled = false;
  if (currentPayload) {
    loadPayloadBytes(currentPayload, currentFilename);
  } else if (activeMode === "send" && fileLoadGen === 0) {
    await loadSecretPhoto({ auto: true });
  }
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
    backend: AirgapBackend.AUTO,
    maxCameraWidth: capW,
    maxCameraHeight: capH,
    maxTransferBytes: MAX_TRANSFER_BYTES,
  });
  rxCapW = capW;
  rxCapH = capH;
}

function updateTxModeHud() {
  if (!airgapMod) return;
  el("txModeInfo").textContent =
    `91 Bullseyes · 5 Wavelet Shells · ${DISPLAY_PROFILE_NAMES[txActiveProfile] || "Universal"}`;
}

function syncTxRunUi() {
  const btn = el("txToggleBtn");
  if (btn) btn.textContent = txRunning ? "Pause Fountain" : "Start Optical Fountain";
  const pausedOv = el("txPausedOverlay");
  if (pausedOv) {
    pausedOv.classList.toggle("hidden", Boolean(txRunning || !sender));
  }
  const liveBadge = el("txLiveBadge");
  if (liveBadge) {
    liveBadge.classList.toggle("hidden", Boolean(!txRunning || !sender));
    if (txRunning && sender) {
      liveBadge.textContent = `● LIVE FOUNTAIN · Frame #${txFrameSeq}`;
    }
  }
}

function startTxFountain() {
  if (!sender || txRunning) return;
  txRunning = true;
  txStartMs = performance.now();
  txStartSeq = txFrameSeq;
  txNextTickMs = 0;
  syncTxRunUi();
  txAnimId = requestAnimationFrame(txLoop);
}

function pauseTxFountain() {
  txRunning = false;
  if (txAnimId !== null) {
    cancelAnimationFrame(txAnimId);
    txAnimId = null;
  }
  const canvas = el("txCanvas");
  if (canvas) {
    canvas.getContext("2d")?.clearRect(0, 0, canvas.width, canvas.height);
  }
  syncTxRunUi();
}

function loadPayloadBytes(bytes, filename) {
  pauseTxFountain();
  if (bytes.byteLength > MAX_TRANSFER_BYTES) {
    const info = el("txFileInfo");
    if (info) info.textContent = `File exceeds 32 MiB limit (${(bytes.byteLength / 1048576).toFixed(1)} MiB)`;
    return;
  }
  currentPayload = bytes;
  currentFilename = filename;
  if (!airgapMod) return;
  if (sender) {
    sender.destroy();
    sender = null;
  }
  const displayProfile = (Number(el("displaySelect").value) >>> 0) === AirgapDisplayProfile.FAST_IPS_OLED
    ? AirgapDisplayProfile.FAST_IPS_OLED
    : AirgapDisplayProfile.UNIVERSAL;
  const flags = txBeaconEnabled ? AirgapFlags.ENABLE_BEACON_RX : AirgapFlags.NONE;
  txActiveProfile = displayProfile;

  try {
    txSessionEpoch = (txSessionEpoch + 1) & 0xff;
    sender = airgapMod.createSender(bytes, {
      sessionEpoch: txSessionEpoch,
      displayProfile,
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
  txStartSeq = 0;
  txStartMs = 0;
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
  ctx.clearRect(0, 0, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
  syncTxRunUi();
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
    pauseTxFountain();
    el("txBeaconHud").textContent = `ACK Verified (tag 0x${fb.peerSha256Tag.toString(16)}) · Auto-Stopped`;
    return;
  }
  if (fb.beaconDetected) {
    el("txBeaconHud").textContent = fb.peerRxLocked
      ? `Beacon Locked · Peer RX Active`
      : "Beacon Seen · Waiting for RX Lock";
  }
}

function txLoop(nowMs) {
  txAnimId = null;
  if (!txRunning || !sender) return;
  if (document.hidden) {
    txNextTickMs = 0;
    txAnimId = requestAnimationFrame(txLoop);
    return;
  }
  const targetFps = Number(el("fpsSelect").value) || 30;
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
    if (txStartMs <= 0) {
      txStartMs = nowMs;
      txStartSeq = txFrameSeq;
    }
    const ctx = el("txCanvas").getContext("2d");
    sender.renderFrame(txFrameSeq, txRgbaView, AirgapPixelFormat.RGBA8);
    ctx.putImageData(txImageData, 0, 0);
    txFrameSeq += 1;

    const framesSinceStart = txFrameSeq - txStartSeq;
    if ((framesSinceStart & 3) === 0) {
      const liveBadge = el("txLiveBadge");
      if (liveBadge) liveBadge.textContent = `● LIVE FOUNTAIN · Frame #${txFrameSeq}`;
    }
    if (framesSinceStart >= 8 && (framesSinceStart & 7) === 0) {
      const frameBytes = txActiveProfile === AirgapDisplayProfile.FAST_IPS_OLED ? 15762 : 14274;
      const elapsedS = Math.max(0.001, (nowMs - txStartMs) / 1000);
      const mbps = (framesSinceStart * frameBytes) / (elapsedS * 1e6);
      el("txFrameSeq").textContent = String(txFrameSeq);
      el("txGoodput").textContent = `${mbps.toFixed(2)} MB/s`;
    }
  }
  if (txRunning) txAnimId = requestAnimationFrame(txLoop);
}

function refreshRxBeaconCanvas() {
  if (!rxBeaconVisible || !airgapMod) return;
  const bstate = receiver ? receiver.feedback() : lastBeaconState;
  if (!bstate) return;
  const cnv = el("rxBeaconCanvas");
  const ctx = cnv.getContext("2d");
  if (!rxBeaconImg || rxBeaconImg.width !== cnv.width || rxBeaconImg.height !== cnv.height) {
    rxBeaconImg = ctx.createImageData(cnv.width, cnv.height);
    rxBeaconView = new Uint8Array(rxBeaconImg.data.buffer, rxBeaconImg.data.byteOffset, rxBeaconImg.data.byteLength);
  }
  airgapMod.renderBeacon(bstate, cnv.width, cnv.height, rxBeaconView, AirgapPixelFormat.RGBA8);
  ctx.putImageData(rxBeaconImg, 0, 0);
  el("rxBeaconSummary").textContent = bstate.ackDone
    ? `DONE ACK · tag 0x${bstate.sha256Tag.toString(16).padStart(4, "0")}`
    : (bstate.rxLocked
        ? `RX Locked · ${(bstate.measuredPxPerTile ?? 0).toFixed(1)} px/tile`
        : "Waiting for sender lock…");
}

function showGuidance(guidance) {
  const gBanner = el("rxGuidanceBanner");
  const gPill = el("rxGuidancePill");
  const gSub = el("rxGuidanceSub");
  if (gBanner && gPill && gSub) {
    gBanner.classList.remove("hidden", "info", "ok", "warn", "alert");
    gBanner.classList.add(guidance.level || "info");
    gPill.textContent = guidance.pillText;
    gSub.textContent = guidance.subText;
  }
}

function showSessionReset(feedback) {
  lastBeaconState = feedback;
  resetReceiverUi();
  rxResetNoticeUntil = performance.now() + 3000;
  showGuidance({
    level: "warn",
    pillText: "Payload check failed — fountain reset automatically",
    subText: "The sender may have changed files or profiles. Keep scanning the new stream.",
  });
}

function updateReceiverHud(st, frameW, frameH, diagOverride = null, bstateOverride = null, manifestOverride = null, payloadOverride = null) {
  if (bstateOverride) lastBeaconState = bstateOverride;
  el("rxBlocks").textContent = st.blocksNeeded
    ? `${st.uniqueBlocksCollected} / ${st.blocksNeeded} blocks`
    : `${st.uniqueBlocksCollected} blocks`;
  const permille = st.transferComplete
    ? 1000
    : (st.blocksNeeded
        ? Math.min(999, Math.floor((1000 * st.uniqueBlocksCollected) / st.blocksNeeded))
        : 0);
  el("rxProgress").value = permille;

  const diag = diagOverride || (receiver ? receiver.diagnostics() : null);
  const visPct = diag && diag.tilesTotal > 0
    ? Number(((100 * diag.tilesVisible) / diag.tilesTotal).toFixed(1))
    : 0;
  const partialCropPct = diag && diag.tilesTotal > 0
    ? Number(((100 * diag.tilesCropped) / diag.tilesTotal).toFixed(1))
    : 0;

  const profLabel = st.detectedDisplayProfile === AirgapDisplayProfile.FAST_IPS_OLED
    ? "Fast IPS/OLED"
    : "Universal";
  el("rxGeom").textContent = `${st.anchorsDetected} / 91 · ${visPct.toFixed(0)}% vis`;
  el("rxPresetK1").textContent =
    `5-Shell Bobcat (${diag?.activeResampleGrid || 64}×${diag?.activeResampleGrid || 64}) · ${profLabel}`;
  el("rxScaleHud").textContent = (st.anchorsDetected >= 1 || st.measuredPxPerTile > 4.0)
    ? `${st.measuredPxPerTile.toFixed(1)} px/tile · ${partialCropPct > 0 ? `Crop (${visPct.toFixed(0)}% vis / ${partialCropPct.toFixed(0)}% crop)` : "Full View (100%)"}`
    : "Searching…";

  if (diag) {
    const regStr = REGION_LABELS
      .map((nm, idx) => `${nm}${(diag.cornerMask & (1 << idx)) ? "✓" : "✗"}`)
      .join(" ");
    el("diagAnchors").textContent =
      `bullseyes ${st.anchorsDetected}/91 · ${LOCK_MODE_NAMES[diag.lockMode] || "None"} · rms ${diag.reprojRmsPx.toFixed(2)}px · ` +
      `tiles ${diag.tilesVisible}/${diag.tilesTotal} (${visPct.toFixed(1)}% vis, ${partialCropPct.toFixed(1)}% crop, ${diag.tilesGlared} glare) · ${regStr}`;

    const fseqParts = [];
    if (diag.hdrPhasesValid & 1) fseqParts.push(`p0=${diag.hdrPhase0Fseq}`);
    if (diag.hdrPhasesValid & 2) fseqParts.push(`p1=${diag.hdrPhase1Fseq}`);
    const fseqStr = fseqParts.length ? fseqParts.join(",") : "—";
    const deltaStr = diag.fseqDelta >= 0 ? `+${diag.fseqDelta}` : `${diag.fseqDelta}`;
    const gridStr = diag.activeResampleGrid ? `${diag.activeResampleGrid}×${diag.activeResampleGrid}` : "64×64";
    el("diagHeaders").textContent =
      `Top${diag.hdrTopOk ? "✓" : "✗"} Mid${diag.hdrMidOk ? "✓" : "✗"} Bot${diag.hdrBotOk ? "✓" : "✗"} · ` +
      `fseq ${fseqStr} (Δ${deltaStr}) · grid ${gridStr} · grab ${rxEmaGrabMs.toFixed(1)}ms / wasm ${rxEmaWasmMs.toFixed(1)}ms`;

    const dnWarn = diag.stairMaxDn >= 252 ? " [CLIP!]" : (diag.stairMaxDn > 0 && diag.stairMaxDn - diag.stairMinDn < 80 ? " [LOW-CTR]" : "");
    el("diagBands").textContent =
      `DN ${diag.stairMinDn.toFixed(0)}..${diag.stairMaxDn.toFixed(0)}${dnWarn} · glare ${diag.glarePct.toFixed(1)}% · ` +
      `Collar SNR ${st.meanPilotSnrDb.toFixed(1)} dB · α=${st.estimatedBlendAlpha.toFixed(2)} β=${st.estimatedGhostBeta.toFixed(2)}`;

    const shellSnrDb = {};
    const shellDecodedFrame = {};
    const shellDecodedTotal = {};
    const shellRejectedTotal = {};
    const hasPerShellRej = (
      (diag.levelRejectedTotal[1] || 0) +
      (diag.levelRejectedTotal[2] || 0) +
      (diag.levelRejectedTotal[3] || 0) +
      (diag.levelRejectedTotal[4] || 0) +
      (diag.levelRejectedTotal[5] || 0)
    ) > 0;
    for (let lv = 0; lv < 5; lv++) {
      const snrVal = diag.levelSnrDb[lv] > 0.05 ? Number(diag.levelSnrDb[lv].toFixed(2)) : 0;
      const rejVal = hasPerShellRej ? (diag.levelRejectedTotal[lv + 1] >>> 0) : 0;
      el(`dSnr${lv}`).textContent = snrVal > 0 ? snrVal.toFixed(1) : "—";
      el(`dDec${lv}`).textContent = `${diag.levelDecodedFrame[lv]}/${diag.levelDecodedTotal[lv]}`;
      el(`dRej${lv}`).textContent = String(rejVal);
      shellSnrDb[SHELL_KEYS[lv]] = snrVal;
      shellDecodedFrame[SHELL_KEYS[lv]] = diag.levelDecodedFrame[lv];
      shellDecodedTotal[SHELL_KEYS[lv]] = diag.levelDecodedTotal[lv];
      shellRejectedTotal[SHELL_KEYS[lv]] = rejVal;
    }

    lastDiagSnapshot = {
      version: airgapMod ? airgapMod.versionString() : "1.0.0",
      ts: new Date().toISOString(),
      ua: navigator.userAgent,
      cam: {
        frameW,
        frameH,
        sourceW: el("camVideo")?.videoWidth || 0,
        sourceH: el("camVideo")?.videoHeight || 0,
        scheduling: typeof el("camVideo")?.requestVideoFrameCallback === "function" ? "video" : "animation",
        dynamicMaxAxis: rxUseFullAxis ? MAX_CAMERA_AXIS : ADAPTIVE_AXES[rxAxisIdx],
        roi: rxRoi?.active ? { sx: rxRoi.sx, sy: rxRoi.sy, sw: rxRoi.sw, sh: rxRoi.sh } : null,
        fps: Number(rxEmaFps.toFixed(1)),
        grabMs: Number(rxEmaGrabMs.toFixed(2)),
        wasmMs: Number(rxEmaWasmMs.toFixed(2)),
        lockedWasmMs: Number(rxEmaLockedWasmMs.toFixed(2)),
        unlockedWasmMs: Number(rxEmaUnlockedWasmMs.toFixed(2)),
        msPerFrame: Number((rxEmaGrabMs + rxEmaWasmMs).toFixed(2)),
      },
      worker: {
        active: Boolean(rxWorker && rxWorkerReady && !rxWorkerFallback),
        fallback: rxWorkerFallback,
        backend: rxWorkerBackend || null,
        droppedBusyFrames: rxWorkerDroppedFrames,
        error: rxWorkerError,
      },
      lattice: {
        visibleBullseyes: st.anchorsDetected,
        maxBullseyes: 91,
        visibleTiles: diag.tilesVisible,
        croppedTiles: diag.tilesCropped,
        glaredTiles: diag.tilesGlared,
        totalTiles: diag.tilesTotal,
        visibleScreenPct: visPct,
        partialCropPct,
        reprojRmsPx: Number(diag.reprojRmsPx.toFixed(3)),
      },
      wirehair: {
        uniqueBlocks: st.uniqueBlocksCollected,
        blocksNeeded: st.blocksNeeded,
        complete: st.transferComplete,
      },
      shells: {
        snrDb: shellSnrDb,
        decodedFrame: shellDecodedFrame,
        decodedTotal: shellDecodedTotal,
        macRejectedByShell: shellRejectedTotal,
        macRejectedTotal: diag.levelRejectedTotal[0],
      },
      channel: {
        displayProfile: st.detectedDisplayProfile,
        pxPerTile: Number(st.measuredPxPerTile.toFixed(2)),
        meanSnrDb: Number(st.meanPilotSnrDb.toFixed(2)),
        blendAlpha: Number(st.estimatedBlendAlpha.toFixed(3)),
        ghostBeta: Number(st.estimatedGhostBeta.toFixed(3)),
      },
      diag,
    };
  }
  el("rxStripsHud").textContent =
    `${st.unitsDecodedThisFrame} dec / ${st.unitsMrcCombined} mrc / ${st.unitsSicAssisted} sic`;
  el("rxChannelHud").textContent =
    `${st.meanPilotSnrDb.toFixed(1)} dB · α=${st.estimatedBlendAlpha.toFixed(2)}`;

  refreshRxBeaconCanvas();

  const nowMs = performance.now();
  const stuckInfo = rxStuckTracker.update(st, diag, nowMs);
  const viewportProj = (st.anchorsDetected >= 3)
    ? projectViewportOntoDisplay(st.cornersXY, frameW, frameH, diag)
    : null;
  const guidance = computeReceiverGuidance(st, diag, stuckInfo, rxZeroLockStreak, viewportProj);

  if (nowMs >= rxResetNoticeUntil || st.transferComplete) showGuidance(guidance);
  const vfFooter = el("rxViewfinderFooter");
  const vfProg = el("rxVfProgress");
  const vfAim = el("rxVfAim");
  const vfHint = el("rxVfHint");
  if (vfFooter && vfProg && vfHint) {
    vfFooter.classList.remove("hidden");
    vfProg.textContent = guidance.progressLabel;
    vfHint.textContent = st.transferComplete
      ? "SHA-256 verified — ready below!"
      : "Verified preview & download link appear at 100%";
    if (vfAim) {
      const ar = guidance?.arrows;
      const syms = [];
      if (ar?.left) syms.push("←");
      if (ar?.right) syms.push("→");
      if (ar?.up) syms.push("↑");
      if (ar?.down) syms.push("↓");
      vfAim.textContent = syms.length ? `Aim ${syms.join(" ")}` : "";
      vfAim.classList.toggle("hidden", syms.length === 0);
    }
  }
  const saveNote = el("rxAutoSaveNote");
  if (saveNote) saveNote.textContent = guidance.autoSaveHint;

  const ov = el("rxOverlay");
  if (ov.width !== frameW || ov.height !== frameH) {
    ov.width = frameW;
    ov.height = frameH;
  }
  const octx = ov.getContext("2d");
  octx.clearRect(0, 0, frameW, frameH);
  if (st.anchorsDetected >= 1 || st.measuredPxPerTile > 4.0) {
    octx.strokeStyle = st.status === AirgapStatus.COMPLETE
      ? "#22c55e"
      : (stuckInfo.isStuck ? "#ef4444" : "#38bdf8");
    octx.lineWidth = Math.max(3, Math.round(Math.min(frameW, frameH) * 0.005));
    octx.beginPath();
    octx.moveTo(st.cornersXY[0], st.cornersXY[1]);
    for (let c = 1; c < 4; c++) {
      octx.lineTo(st.cornersXY[c * 2], st.cornersXY[c * 2 + 1]);
    }
    octx.closePath();
    octx.stroke();
  }
  updateReceiverMiniMap(st, diag, stuckInfo, viewportProj, guidance);

  if (st.status === AirgapStatus.COMPLETE) {
    const man = manifestOverride || (receiver ? receiver.manifest() : null);
    const payload = payloadOverride || (receiver ? receiver.copyPayload() : null);
    if (!man || !payload) return;
    const finishGen = rxCamGen;
    const safeManFn = sanitizeDownloadFilename(man.filename, "");
    const imgMime = detectImageMime(payload, safeManFn);
    const dlName = imgMime
      ? ensureImageExtension(safeManFn || "decoded-image", imgMime)
      : (safeManFn || "recovered.bin");
    if (rxDownloadUrl) URL.revokeObjectURL(rxDownloadUrl);
    rxDownloadUrl = URL.createObjectURL(new Blob([payload], { type: imgMime || "application/octet-stream" }));
    const link = el("rxDownloadLink");
    link.href = rxDownloadUrl;
    link.download = dlName;
    el("rxVerifiedLabel").textContent =
      `Verified ${dlName} (${payload.byteLength} B · SHA-256 ${hexShort(man.sha256)})`;
    const dlBox = el("rxDownloadBox");
    dlBox.classList.remove("hidden");
    if (camStream || rxRunning) {
      stopCamera(imgMime ? "Complete · Image Decoded" : "Complete");
    } else {
      rxRunning = false;
      el("camStartBtn").disabled = !airgapMod;
      el("camStopBtn").disabled = true;
    }
    el("rxGuidanceBanner")?.classList.add("hidden");
    vfFooter?.classList.add("hidden");
    if (imgMime) {
      const pimg = el("rxPreviewImg");
      if (pimg) {
        pimg.src = rxDownloadUrl;
        el("rxCanvas")?.classList.add("hidden");
        el("rxOverlay")?.classList.add("hidden");
        pimg.classList.remove("hidden");
      }
    }
    if (rxAutoDownloadedGen !== finishGen) {
      rxAutoDownloadedGen = finishGen;
      try {
        dlBox.scrollIntoView({ behavior: "smooth", block: "nearest" });
      } catch {
        // Ignore if smooth scrollIntoView is unsupported
      }
    }
  }
}

function updateReceiverMiniMap(st, diag, stuckInfo, viewportProj, guidance) {
  const mapCnv = el("rxMiniMap");
  if (!mapCnv) return;
  const locked = Boolean(st && st.anchorsDetected >= 3 && diag?.lockMode && st.status !== AirgapStatus.COMPLETE);
  mapCnv.classList.toggle("hidden", !locked);
  if (!locked) return;

  const mapW = mapCnv.width;
  const mapH = mapCnv.height;
  const mctx = mapCnv.getContext("2d");
  mctx.clearRect(0, 0, mapW, mapH);

  // Full 16:9 sender screen box (26 x 15 tile grid)
  mctx.fillStyle = "#131d2f";
  mctx.fillRect(0, 0, mapW, mapH);

  // Scanned 10-region cumulative coverage shading
  const REG_BOXES = [
    [0.00, 0.00, 0.20, 0.30],
    [0.80, 0.00, 1.00, 0.30],
    [0.80, 0.70, 1.00, 1.00],
    [0.00, 0.70, 0.20, 1.00],
    [0.15, 0.28, 0.35, 0.72],
    [0.65, 0.28, 0.85, 0.72],
    [0.36, 0.00, 0.64, 0.42],
    [0.36, 0.58, 0.64, 1.00],
    [0.15, 0.38, 0.46, 0.62],
    [0.54, 0.38, 0.85, 0.62],
  ];
  const seenMask = stuckInfo?.seenCornerMask || (diag?.cornerMask >>> 0);
  mctx.fillStyle = "rgba(34, 197, 94, 0.24)";
  for (let i = 0; i < 10; i++) {
    if (seenMask & (1 << i)) {
      const [u0, row0, u1, row1] = REG_BOXES[i];
      mctx.fillRect(u0 * mapW, row0 * mapH, (u1 - u0) * mapW, (row1 - row0) * mapH);
    }
  }

  // 26 x 15 subtle tile cells
  const cellW = mapW / 26;
  const cellH = mapH / 15;
  mctx.fillStyle = "rgba(71, 85, 105, 0.5)";
  for (let r = 0; r < 15; r++) {
    for (let c = 0; c < 26; c++) {
      mctx.fillRect(c * cellW + 0.6, r * cellH + 0.6, Math.max(1, cellW - 1.2), Math.max(1, cellH - 1.2));
    }
  }

  // Current camera viewport footprint projected onto 16:9 sender display
  if (viewportProj && viewportProj.quadUv) {
    const strokeCol = stuckInfo?.isStuck
      ? "#ef4444"
      : (guidance?.level === "ok" ? "#22c55e" : "#67e8f9");
    mctx.fillStyle = stuckInfo?.isStuck
      ? "rgba(239, 68, 68, 0.36)"
      : "rgba(103, 232, 249, 0.42)";
    mctx.strokeStyle = strokeCol;
    mctx.lineWidth = 1.8;
    mctx.beginPath();
    viewportProj.quadUv.forEach((pt, idx) => {
      const cu = Math.max(-0.08, Math.min(1.08, pt.u));
      const cv = Math.max(-0.08, Math.min(1.08, pt.v));
      const qx = cu * mapW;
      const qy = cv * mapH;
      if (idx === 0) mctx.moveTo(qx, qy);
      else mctx.lineTo(qx, qy);
    });
    mctx.closePath();
    mctx.fill();
    mctx.stroke();
  }

  // 13 x 7 bullseye lattice markers
  mctx.fillStyle = "rgba(226, 232, 240, 0.55)";
  for (let hv = 0; hv < 7; hv++) {
    const py = ((64 + 128 * hv) / 960) * mapH;
    for (let hu = 0; hu < 13; hu++) {
      const px = ((64 + 128 * hu) / 1664) * mapW;
      mctx.fillRect(px - 0.7, py - 0.7, 1.4, 1.4);
    }
  }
}

function updateNativeDisplayRoi(st, diag, vw, vh, sx, sy, sw, sh, cw, ch) {
  if (st.anchorsDetected < 4) {
    rxRoiUnlockStreak += 1;
    if (rxRoiUnlockStreak >= 2) {
      rxRoi = null;
    }
    return;
  }
  rxRoiUnlockStreak = 0;

  if (!diag || diag.tilesCropped > 20 || st.anchorsDetected < 56) {
    if (rxRoi?.active && diag && diag.tilesCropped > 40) {
      rxRoi = null;
    }
    return;
  }
  if (!st.cornersXY || st.cornersXY.length < 8) return;

  let uMin = Infinity, uMax = -Infinity, vMin = Infinity, vMax = -Infinity;
  for (let c = 0; c < 4; c++) {
    const uc = st.cornersXY[c * 2];
    const vc = st.cornersXY[c * 2 + 1];
    if (!Number.isFinite(uc) || !Number.isFinite(vc)) return;
    const vu = sx + uc * (sw / cw);
    const vv = sy + vc * (sh / ch);
    if (vu < uMin) uMin = vu;
    if (vu > uMax) uMax = vu;
    if (vv < vMin) vMin = vv;
    if (vv > vMax) vMax = vv;
  }

  const visX0 = Math.max(0, uMin);
  const visY0 = Math.max(0, vMin);
  const visX1 = Math.min(vw, uMax);
  const visY1 = Math.min(vh, vMax);
  const visW = visX1 - visX0;
  const visH = visY1 - visY0;
  if (visW < 120 || visH < 90) return;

  const pad = Math.max(72, 0.28 * Math.max(visW, visH));
  const nx0 = Math.max(0, Math.floor((visX0 - pad) / 8) * 8);
  const ny0 = Math.max(0, Math.floor((visY0 - pad) / 8) * 8);
  const nx1 = Math.min(vw, Math.ceil((visX1 + pad) / 8) * 8);
  const ny1 = Math.min(vh, Math.ceil((visY1 + pad) / 8) * 8);
  const nsw = Math.max(240, nx1 - nx0);
  const nsh = Math.max(180, ny1 - ny0);

  if (nsw * nsh >= 0.72 * vw * vh) {
    rxRoi = null;
    return;
  }

  if (rxRoi && rxRoi.active && rxRoi.vw === vw && rxRoi.vh === vh) {
    const mx = 0.06 * rxRoi.sw;
    const my = 0.06 * rxRoi.sh;
    const insideDeadband =
      visX0 >= rxRoi.sx + mx &&
      visX1 <= rxRoi.sx + rxRoi.sw - mx &&
      visY0 >= rxRoi.sy + my &&
      visY1 <= rxRoi.sy + rxRoi.sh - my;
    const areaRatio = (nsw * nsh) / Math.max(1, rxRoi.sw * rxRoi.sh);
    if (insideDeadband && areaRatio >= 0.65 && areaRatio <= 1.45) {
      return;
    }
  }
  rxRoi = { active: true, vw, vh, sx: nx0, sy: ny0, sw: Math.min(vw - nx0, nsw), sh: Math.min(vh - ny0, nsh) };
}

function armVideoFrameCallback(video, gen) {
  if (!video || typeof video.requestVideoFrameCallback !== "function") return;
  const onVideoFrame = () => {
    if (!rxRunning || gen !== rxCamGen) return;
    rxFramePacer.notifyRvfcFrame();
    arm();
  };
  const arm = () => {
    try {
      video.requestVideoFrameCallback(onVideoFrame);
    } catch {
      // Some mobile tracks expose the method but reject registration.
      // Keep the animation loop polling the media clock.
    }
  };
  arm();
}

function rxCameraLoop() {
  if (!rxRunning || !camStream) return;
  try {
    const video = el("camVideo");
    if (video.readyState >= 2 && video.videoWidth > 0 && video.videoHeight > 0) {
      const useWorker = Boolean(rxWorker && rxWorkerReady && !rxWorkerFallback);
      const pace = rxFramePacer.poll(video, performance.now(), useWorker && rxWorkerBusy);
      if (pace.droppedDelta > 0) {
        rxWorkerDroppedFrames += pace.droppedDelta;
      }
      if (!pace.shouldGrab) {
        if (rxRunning) requestAnimationFrame(rxCameraLoop);
        return;
      }

      const vw = video.videoWidth;
      const vh = video.videoHeight;
      if (rxRoi && (rxRoi.vw !== vw || rxRoi.vh !== vh)) {
        rxRoi = null;
      }
      const useRoi = Boolean(rxRoi && rxRoi.active);
      const sx = useRoi ? rxRoi.sx : 0;
      const sy = useRoi ? rxRoi.sy : 0;
      const sw = useRoi ? rxRoi.sw : vw;
      const sh = useRoi ? rxRoi.sh : vh;
      const dynamicAxis = ADAPTIVE_AXES[rxAxisIdx] || FAST_MOBILE_AXIS;
      const targetAxis = useRoi
        ? ROI_MAX_AXIS
        : (rxUseFullAxis ? MAX_CAMERA_AXIS : dynamicAxis);
      const scale = Math.min(1, targetAxis / Math.max(sw, sh));
      const cw = Math.max(160, Math.round(sw * scale));
      const ch = Math.max(120, Math.round(sh * scale));

      const cnv = el("rxCanvas");
      if (cnv.width !== cw || cnv.height !== ch) {
        cnv.width = cw;
        cnv.height = ch;
      }
      const tGrab0 = performance.now();
      const ctx = cnv.getContext("2d", { willReadFrequently: true });
      ctx.drawImage(video, sx, sy, sw, sh, 0, 0, cw, ch);
      const img = ctx.getImageData(0, 0, cw, ch);
      const tGrab1 = performance.now();
      const grabMs = tGrab1 - tGrab0;
      const camMeta = { vw, vh, sx, sy, sw, sh, cw, ch, useRoi };

      if (useWorker) {
        // getImageData() returns a fresh ArrayBuffer; transfer ownership directly without an extra JS memcpy.
        const buf = img.data.buffer;
        rxWorker.postMessage(
          {
            type: "frame",
            gen: rxCamGen,
            buf,
            width: cw,
            height: ch,
            grabMs,
            camMeta,
          },
          [buf]
        );
        rxWorkerBusy = true;
      } else {
        if (!receiver || cw > rxCapW || ch > rxCapH) {
          ensureReceiver(MAX_CAMERA_AXIS, MAX_CAMERA_AXIS);
        }
        const u8 = new Uint8Array(img.data.buffer, img.data.byteOffset, img.data.byteLength);
        const st = receiver.ingestFrame(u8, cw, ch, AirgapPixelFormat.RGBA8);
        const wasmMs = performance.now() - tGrab1;
        handleDecodedCameraFrame(st, receiver.diagnostics(), receiver.feedback(), grabMs, wasmMs, camMeta);
      }
    } else {
      setCamHud(`Waiting for video (state ${video.readyState})…`);
    }
  } catch (err) {
    if (err?.status === AirgapStatus.ERR_CORRUPT_PAYLOAD && receiver) {
      receiver.reset();
      showSessionReset(receiver.feedback());
    } else {
      setCamHud(`Error: ${err?.message || String(err)}`);
    }
  }
  if (rxRunning) requestAnimationFrame(rxCameraLoop);
}

function detectInitialReceiveMode() {
  try {
    const params = new URLSearchParams(window.location.search);
    const mode = (params.get("mode") || "").trim().toLowerCase();
    const rx = (params.get("rx") || "").trim().toLowerCase();
    const hash = (window.location.hash || "").trim().toLowerCase();
    return (
      mode === "rx" ||
      mode === "receive" ||
      rx === "1" ||
      rx === "true" ||
      hash === "#receive" ||
      hash === "#rx"
    );
  } catch {
    return false;
  }
}

function buildReceiveModeUrl() {
  const u = new URL(window.location.href);
  u.hash = "";
  u.searchParams.delete("rx");
  u.searchParams.set("mode", "rx");
  return u.toString();
}

function renderReceiveQrCard() {
  const box = el("rxQrBox");
  const link = el("rxQrLink");
  if (!box) return;
  const rxUrl = buildReceiveModeUrl();
  const svg = createQrSvgElement(rxUrl, { quietModules: 4, targetPx: 111 });
  box.replaceChildren(svg);
  if (link) {
    link.href = rxUrl;
    link.textContent = rxUrl;
  }
}

async function loadSecretPhoto({ auto = false } = {}) {
  if (auto) {
    if (secretPhotoAutoLoaded || currentPayload || fileLoadGen !== 0) {
      return;
    }
    secretPhotoAutoLoaded = true;
  }
  const myGen = ++fileLoadGen;
  try {
    const resp = await fetch(assetUrl(SECRET_PHOTO_REL));
    if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
    const buf = new Uint8Array(await resp.arrayBuffer());
    if (myGen !== fileLoadGen) return;
    if (auto && currentPayload) return;
    loadPayloadBytes(buf, fitManifestFilename("secret-photo.jpg"));
  } catch {
    if (myGen !== fileLoadGen) return;
    if (auto && currentPayload) return;
    const demo = new Uint8Array(65536);
    for (let i = 0; i < demo.length; i++) demo[i] = (i * 131 + 17) & 0xff;
    loadPayloadBytes(demo, "selftest.bin");
  }
}

function activateTab(mode, { primed = false } = {}) {
  const isSend = mode !== "recv";
  activeMode = isSend ? "send" : "recv";
  const sendBtn = el("tabSendBtn");
  const recvBtn = el("tabRecvBtn");
  sendBtn.classList.toggle("active", isSend);
  recvBtn.classList.toggle("active", !isSend);
  sendBtn.setAttribute("aria-selected", isSend ? "true" : "false");
  recvBtn.setAttribute("aria-selected", isSend ? "false" : "true");
  el("sendSection").classList.toggle("hidden", !isSend);
  el("recvSection").classList.toggle("hidden", isSend);

  if (!isSend && primed && !rxRunning) {
    setCamHud("Primed for Receive — tap Start Camera and point at the sender display");
  }
  if (isSend && airgapMod && !currentPayload && !secretPhotoAutoLoaded && fileLoadGen === 0) {
    void loadSecretPhoto({ auto: true });
  }
}

el("tabSendBtn").addEventListener("click", () => {
  activateTab("send");
});

el("tabRecvBtn").addEventListener("click", () => {
  activateTab("recv");
});

window.addEventListener("hashchange", () => {
  const h = (window.location.hash || "").trim().toLowerCase();
  if (h === "#receive" || h === "#rx") {
    activateTab("recv", { primed: true });
  }
});

async function handleSelectedFile(f) {
  if (!f) return;
  const myGen = ++fileLoadGen;
  pauseTxFountain();
  if (typeof f.size === "number" && f.size > MAX_TRANSFER_BYTES) {
    const info = el("txFileInfo");
    if (info) info.textContent = `File exceeds 32 MiB limit (${(f.size / 1048576).toFixed(1)} MiB)`;
    return;
  }
  const buf = new Uint8Array(await f.arrayBuffer());
  if (myGen !== fileLoadGen) return;
  loadPayloadBytes(buf, fitManifestFilename(f.name));
}

el("fileInput").addEventListener("change", async (ev) => {
  await handleSelectedFile(ev.target.files?.[0]);
});

el("demoFileBtn").addEventListener("click", async () => {
  await loadSecretPhoto({ auto: false });
});

el("displaySelect").addEventListener("change", () => {
  if (currentPayload) loadPayloadBytes(currentPayload, currentFilename);
});

const dropZone = el("dropZone");
dropZone.addEventListener("dragover", (ev) => {
  ev.preventDefault();
});
dropZone.addEventListener("drop", async (ev) => {
  ev.preventDefault();
  await handleSelectedFile(ev.dataTransfer?.files?.[0]);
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
  if (txRunning) {
    pauseTxFountain();
  } else {
    startTxFountain();
  }
});

el("txPausedOverlay")?.addEventListener("click", (ev) => {
  ev.stopPropagation();
  startTxFountain();
});

el("txPausedOverlay")?.addEventListener("keydown", (ev) => {
  if (ev.key === "Enter" || ev.key === " ") {
    ev.preventDefault();
    startTxFountain();
  }
});

el("txCanvas").addEventListener("click", () => {
  if (!sender || (txRunning && performance.now() - txStartMs < 350)) return;
  if (txRunning) {
    pauseTxFountain();
  } else {
    startTxFountain();
  }
});

el("fullscreenBtn").addEventListener("click", () => {
  const wrap = el("dropZone") || el("txCanvas");
  if (wrap.requestFullscreen) {
    wrap.requestFullscreen();
  } else if (wrap.webkitRequestFullscreen) {
    wrap.webkitRequestFullscreen();
  }
});

el("camStartBtn").addEventListener("click", async () => {
  const myGen = ++rxCamGen;
  clearRxImagePreview();
  if (camStream) {
    camStream.getTracks().forEach((t) => t.stop());
    camStream = null;
  }
  rxRunning = false;
  rxWorkerBusy = false;
  rxWorkerDroppedFrames = 0;
  lastDiagSnapshot = null;
  rxZeroLockStreak = 0;
  rxUseFullAxis = false;
  rxAxisIdx = 0;
  rxSlowStreak = 0;
  rxFastStreak = 0;
  rxRoi = null;
  rxRoiUnlockStreak = 0;
  el("camStartBtn").disabled = true;
  el("camStopBtn").disabled = false;
  setCamHud("Opening camera…");

  try {
    const stream = await navigator.mediaDevices.getUserMedia({
      video: {
        facingMode: { ideal: "environment" },
        width: { ideal: 1920 },
        height: { ideal: 1080 },
        frameRate: { ideal: 60, max: 60 },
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
    if (rxWorker && rxWorkerReady && !rxWorkerFallback) {
      rxWorker.postMessage({ type: "ensure", maxW: initW, maxH: initH });
      rxWorker.postMessage({ type: "reset" });
    } else {
      ensureReceiver(initW, initH);
    }
    el("rxDownloadBox").classList.add("hidden");
    rxStuckTracker.reset();
    rxFramePacer.reset();
    rxWorkerDroppedFrames = 0;
    rxLastFrameMs = 0;
    rxEmaFps = 0;
    rxEmaGrabMs = 0;
    rxEmaWasmMs = 0;
    rxEmaLockedWasmMs = 0;
    rxEmaUnlockedWasmMs = 0;
    rxResetNoticeUntil = 0;
    rxRunning = true;
    armVideoFrameCallback(video, myGen);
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
  stopCamera("Stopped");
});

el("rxBeaconToggleBtn").addEventListener("click", () => {
  rxBeaconVisible = !rxBeaconVisible;
  el("rxBeaconPanel").classList.toggle("hidden", !rxBeaconVisible);
  el("rxBeaconToggleBtn").textContent = rxBeaconVisible
    ? "Hide 2-Laptop Return Beacon"
    : "Show 2-Laptop Return Beacon";
  if (rxBeaconVisible) {
    if (!receiver && !lastBeaconState && airgapMod) ensureReceiver(MAX_CAMERA_AXIS, MAX_CAMERA_AXIS);
    refreshRxBeaconCanvas();
  }
});

el("rxResetBtn").addEventListener("click", () => {
  clearRxImagePreview();
  if (rxRunning) ++rxCamGen;
  receiver?.reset();
  if (rxWorker && rxWorkerReady) {
    rxWorker.postMessage({ type: "reset" });
  }
  resetReceiverUi();
  if (rxRunning) armVideoFrameCallback(el("camVideo"), rxCamGen);
});

function resetReceiverUi() {
  rxResetNoticeUntil = 0;
  rxWorkerBusy = false;
  lastDiagSnapshot = null;
  rxZeroLockStreak = 0;
  rxUseFullAxis = false;
  rxAxisIdx = 0;
  rxSlowStreak = 0;
  rxFastStreak = 0;
  rxRoi = null;
  rxRoiUnlockStreak = 0;
  rxEmaLockedWasmMs = 0;
  rxEmaUnlockedWasmMs = 0;
  rxWorkerDroppedFrames = 0;
  rxStuckTracker.reset();
  rxFramePacer.reset();
  el("rxDownloadBox").classList.add("hidden");
  el("rxGuidanceBanner")?.classList.add("hidden");
  el("rxViewfinderFooter")?.classList.add("hidden");
  el("rxProgress").value = 0;
  el("rxBlocks").textContent = "0 blocks";
  refreshRxBeaconCanvas();
}

document.addEventListener("visibilitychange", () => {
  rxStuckTracker.reset();
  rxFramePacer.reset();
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
  stopCamera("");
  clearRxImagePreview();
  let lbBytes = currentPayload;
  let lbName = currentPayload ? currentFilename : "loopback.bin";
  if (!lbBytes || lbBytes.byteLength === 0 || lbBytes.byteLength > 262144) {
    lbBytes = new Uint8Array(24576);
    crypto.getRandomValues(lbBytes);
    lbName = "loopback.bin";
  }
  const selectedProfile = (Number(el("displaySelect").value) >>> 0) === AirgapDisplayProfile.FAST_IPS_OLED
    ? AirgapDisplayProfile.FAST_IPS_OLED
    : AirgapDisplayProfile.UNIVERSAL;
  const lbSender = airgapMod.createSender(lbBytes, {
    displayProfile: selectedProfile,
    flags: AirgapFlags.ENABLE_BEACON_RX,
    maxCameraWidth: 640,
    maxCameraHeight: 320,
    filename: lbName,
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
      const t0 = performance.now();
      const st = receiver.ingestFrame(rgba, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AirgapPixelFormat.RGBA8);
      const dt = performance.now() - t0;
      rxEmaWasmMs = dt;
      if (st.anchorsDetected >= 4) {
        rxEmaLockedWasmMs = rxEmaLockedWasmMs > 0 ? (0.80 * rxEmaLockedWasmMs + 0.20 * dt) : dt;
      } else {
        rxEmaUnlockedWasmMs = rxEmaUnlockedWasmMs > 0 ? (0.80 * rxEmaUnlockedWasmMs + 0.20 * dt) : dt;
      }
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

renderReceiveQrCard();
if (detectInitialReceiveMode()) {
  activateTab("recv", { primed: true });
} else {
  activateTab("send");
}
initWasm();
