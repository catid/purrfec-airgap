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
  openCamera,
  trackId,
  applySafeContinuousFocus,
  selectSwitchableCameras,
  summarizeCameraTrack,
  checkRoiSubRectDegradation,
} = await import(assetUrl("./guidance.mjs"));

const SECRET_PHOTO_REL = "./secret-photo.jpg";
const DISPLAY_PROFILE_NAMES = {
  [AirgapDisplayProfile.UNIVERSAL]: "Universal (28 B/tile · VA-LCD Safe)",
  [AirgapDisplayProfile.FAST_IPS_OLED]: "Fast IPS / OLED (32 B/tile · Dual-H16)",
};

const { MAX_CAMERA_AXIS, fitCamera, drawCamera } = await import(assetUrl("./capture.mjs"));
const { loadBrowserDecoder } = await import(assetUrl("./wasm_loader.mjs"));
const ADAPTIVE_AXES = [MAX_CAMERA_AXIS, 1280, 960, 768, 640];
const ROI_MAX_AXIS = 1344;
const MAX_TRANSFER_BYTES = 33554432;
const LOCK_MODE_NAMES = ["None", "1-Anchor Close-Up", "2-Hub Partial", "91-Hub Lattice Lock", "4-Edge Border"];
const REGION_LABELS = ["TL", "TR", "BR", "BL", "CL", "CR", "CT", "CB", "QL", "QR"];
const SHELL_KEYS = ["Sm1", "Sfar", "S0", "S1", "S2"];

let airgapMod = null;
const PAGE_BUILD = "20270102-camera3-8a5f8cc";
let resolvedWasmUrl;
let sender = null;
let receiver = null;
let rxCapW = 0;
let rxCapH = 0;
let currentPayload = null;
let demoPayload = null;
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

// A second tap can arrive as another detail=1 click on touch devices.
// Only debounce this button. Keyboard activation remains immediate.
let lastToggleTapMs = -Infinity;
function acceptToggle(ev) {
  if (!ev?.detail) return true;
  const now = performance.now();
  if (ev.detail > 1 || now - lastToggleTapMs < 350) return false;
  lastToggleTapMs = now;
  return true;
}

function setButtonText(id, label) {
  const button = el(id);
  (button.firstElementChild || button).textContent = label;
}

let txRunning = false;
let txSessionEpoch = -1;
let rxResetNoticeUntil = 0;
let txAnimId = null;
let txFrameSeq = 0;
let txStartSeq = 0;
let txNextTickMs = 0;
let txStartMs = 0;
let txImageData = null;
let txActiveProfile = AirgapDisplayProfile.UNIVERSAL;

let txBeaconStream = null;
let txBeaconEnabled = false;
let txBeaconGen = 0;

let camStream = null;
let transferVideoFrames = false;
const frameOptions = { timestamp: 0 };
let cameraTrack = null;
let cameraTick = null;
const paceResult = {};
const captureMeta = {};
const frameMessage = { type: "frame", camMeta: captureMeta };
const frameTransfers = [null];
let rxRunning = false;
let rxCamGen = 0;
let rxLastFrameMs = 0;
let rxEmaFps = 0;
let rxEmaGrabMs = 0;
let rxEmaWasmMs = 0;
let rxEmaLockedWasmMs = 0;
let rxEmaUnlockedWasmMs = 0;
let rxZeroLockStreak = 0;
let rxAxisIdx = 0;
let rxSlowStreak = 0;
let rxFastStreak = 0;
let rxRoi = null;
let rxRoiUnlockStreak = 0;
let rxRoiPreAnchors = 0;
let rxRoiDegradedStreak = 0;
let rxRoiDisabledForSession = false;
let rxCameraCandidates = [];
let rxCycleCount = 0;
let rxActiveDeviceId = null;
let rxVideoInputCount = 0;
let rxSwitchingLens = false;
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
// Context attributes are fixed on first use, including clearScan and loopback.
const preview = el("rxCanvas");
const previewContext = preview.getContext("2d", { willReadFrequently: true, alpha: false });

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

// Reveal the view once after a deliberate Start, then the verified result.
// Never follow a user who scrolled away or reposition a return beacon.
let rxViewIntent = null;
let rxLastStartTap = -Infinity;
let movedStart = null;
function underOldStart(ev) {
  const box = movedStart?.box;
  return box && performance.now() < movedStart.until &&
    ev.clientX >= box.left - 1 && ev.clientX <= box.right + 1 &&
    ev.clientY >= box.top - 1 && ev.clientY <= box.bottom + 1;
}

// A second touch on Start can land on Reset or the self-test after the
// reveal. Only guard the original button area. Stop and keys stay live.
el("recvSection")?.addEventListener("click", ev => {
  if (!ev?.detail || !underOldStart(ev)) return;
  const control = ev.target?.closest?.("button, a, summary");
  if (!control || control.id === "camStopBtn" ||
      (control.id === "camStartBtn" && !rxDownloadUrl)) return;
  ev.preventDefault();
  ev.stopImmediatePropagation();
}, true);

function cancelRxView(ev) {
  if (ev.type === "pointerdown" && underOldStart(ev)) return;
  if (ev?.target?.id === "camRetryBtn" || ev?.target?.id === "mainRetryBtn") return;
  if (ev?.target?.id === "camStartBtn" && performance.now() - rxLastStartTap < 450) return;
  rxViewIntent = null;
}
for (const type of ["pointerdown", "touchmove", "wheel", "keydown"]) {
  window.addEventListener?.(type, cancelRxView, { capture: true, passive: true });
}

function revealRxView(url = null) {
  const intent = rxViewIntent;
  if (!intent || typeof window.scrollBy !== "function") return;
  const gen = rxCamGen;
  setTimeout(() => {
    if (intent !== rxViewIntent || gen !== rxCamGen || document.hidden ||
        activeMode !== "recv" || rxBeaconVisible || (url && url !== rxDownloadUrl)) return;
    if (Math.abs(window.scrollY - intent.scroll) > 4) {
      rxViewIntent = null;
      return;
    }
    const target = el(url ? "rxDownloadBox" : "rxCameraActions");
    if (!target?.getClientRects?.().length) return;
    const { top, width, height } = target.getBoundingClientRect();
    const viewport = window.visualViewport;
    const offset = viewport?.offsetTop || 0;
    const visible = viewport?.height || window.innerHeight;
    // The camera and image can still be waiting for their first pixels.
    const needed = url
      ? Math.max(height, el("rxPreviewImg")?.hasAttribute("src") ? 160 + 0.6 * visible : 0)
      : height + 210 + Math.min(width, 0.54 * visible);
    if (top < offset || top + Math.min(visible - 8, needed) > offset + visible) {
      const box = intent.startBox;
      const inset = Math.max(6, (visible - needed) / 2);
      window.scrollBy({ top: top - offset - inset, behavior: "instant" });
      if (box && Math.abs(window.scrollY - intent.scroll) > 1) {
        // Only the first movement can retarget the original Start press.
        // A later result often brings Download to the more recent Start position.
        intent.startBox = null;
        if (!url || performance.now() - intent.at < 900) {
          movedStart = { box, until: performance.now() + 400 };
        }
      }
      intent.scroll = window.scrollY;
    }
    if (url) rxViewIntent = null;
  }, Math.max(0, intent.at + 450 - performance.now()));
}

let rxMainPaused = false;
let mainResumeTimer = null;
const receiveLabel = el("tabRecvBtn").querySelector?.("span") || el("tabRecvBtn");
const normalReceiveLabel = receiveLabel.textContent;
let rxWatch = null;
let rxAnimId = null;
let rxVideoId = null;
let rxVideoToken = 0;
let rxDiscontinuity = true;
let rxPreviewAttempt = null;
let rxPreviewRecovery = null;
let rxStartedMs = 0;
let rxLoopMs = 0;
let rxBusySince = null;
const workerSamples = [];
let fallbackCount = 0, dropCount = 0;
let rxFrameErrors = 0;
let rxWarning = "";
let rxHistory = [];

function showRxWarning(title, detail, retryPreview = false) {
  el("camRetryBtn").classList.toggle("hidden", !retryPreview);
  rxWarning = title;
  const banner = el("rxGuidanceBanner");
  banner.classList.remove("hidden", "info", "ok", "warn");
  banner.classList.add("alert");
  const pill = el("rxGuidancePill");
  if (pill.textContent !== title) pill.textContent = title;
  const sub = el("rxGuidanceSub");
  if (sub.textContent !== detail) sub.textContent = detail;
}

function cancelCameraCallbacks() {
  ++rxVideoToken;
  rxDiscontinuity = true;
  rxPreviewAttempt = null;
  rxPreviewRecovery = null;
  el("camRetryBtn").classList.add("hidden");
  if (rxAnimId !== null) cancelAnimationFrame(rxAnimId);
  if (rxVideoId !== null) {
    try { el("camVideo").cancelVideoFrameCallback?.(rxVideoId); } catch { /* Stale token is fenced. */ }
  }
  rxVideoId = rxAnimId = null;
}

const CAMERA_KEY = "airgap.camera";
function preferredCamera() {
  try { return localStorage.getItem(CAMERA_KEY); } catch { return null; }
}

function syncLensSwitchButton() {
  const show = rxRunning && rxCameraCandidates.length >= 2;
  for (const id of ["camLensBtn", "camPicker"]) {
    const control = el(id);
    control.classList.toggle("hidden", !show);
    control.disabled = !show || rxSwitchingLens;
  }
  const focus = el("camFocusBtn");
  let canFocus = false;
  try {
    const track = camStream?.getVideoTracks?.()[0];
    const modes = track?.getCapabilities?.()?.focusMode;
    canFocus = Boolean(track?.applyConstraints && Array.isArray(modes) && modes.includes("continuous"));
  } catch { /* Optional on older WebViews. */ }
  focus.classList.toggle("hidden", !rxRunning || !canFocus);
  focus.disabled = !rxRunning || rxSwitchingLens;
}

function showCameraDevices(devices, track) {
  const { videoInputCount, candidates, cycleCount } = selectSwitchableCameras(devices);
  rxCycleCount = cycleCount;
  rxVideoInputCount = videoInputCount;
  rxCameraCandidates = candidates;
  rxActiveDeviceId = trackId(track);
  const picker = el("camPicker");
  const active = activeCameraSlot(track);
  const labels = candidates.map((d, i) => {
    const name = d.label?.trim() || "Camera";
    return new Option(`${i + 1} · ${name}`, String(i));
  });
  if (active < 0) labels.unshift(new Option(track?.label || "Current camera", ""));
  picker.replaceChildren(...labels);
  picker.value = active < 0 ? "" : String(active);
}

function activeCameraSlot(track) {
  const id = trackId(track) || rxActiveDeviceId;
  return id ? rxCameraCandidates.findIndex(d => d.deviceId === id) : -1;
}

async function withTimeout(operation, ms) {
  let timer;
  try {
    return await Promise.race([operation, new Promise((_, reject) => {
      timer = setTimeout(() => reject(new Error("Camera operation timed out.")), ms);
    })]);
  } finally {
    clearTimeout(timer);
  }
}

// Keep Stop effective while permissions, focus, playback or enumeration are pending.
async function attachCamera(gen, deviceId) {
  const current = () => gen === rxCamGen;
  const stream = await openCamera(navigator.mediaDevices, {
    ua: navigator.userAgent, uaDataMobile: navigator.userAgentData?.mobile, deviceId,
  }, current);
  if (!stream || !current()) {
    stream?.getTracks().forEach(t => t.stop());
    return false;
  }
  camStream = stream;
  const track = stream.getVideoTracks?.()[0];
  cameraTrack = track;
  const video = el("camVideo");
  video.srcObject = stream;
  if (track && document.hidden) track.enabled = false;
  await withTimeout(video.play(), 8000);
  if (!current()) return false;
  const [devices] = await Promise.all([
    withTimeout(Promise.resolve().then(() => navigator.mediaDevices.enumerateDevices?.()), 1500)
      .catch(() => []),
    withTimeout(applySafeContinuousFocus(track), 1500).catch(() => false),
  ]);
  if (!current()) return false;
  showCameraDevices(devices, track);
  if (deviceId && rxActiveDeviceId) {
    try {
      if (deviceId === rxActiveDeviceId) localStorage.setItem(CAMERA_KEY, deviceId);
      else localStorage.removeItem(CAMERA_KEY);
    } catch { /* Storage may be disabled. */ }
  }
  return true;
}

function cameraFailure(err) {
  if (err.name === "NotAllowedError" || err.name === "SecurityError") {
    failScan("Camera permission denied", "Allow camera access in Chrome site settings and Android app permissions, then tap Start Camera.");
  } else if (err.name === "NotReadableError" || err.name === "AbortError") {
    failScan("Camera busy", "Close other camera apps or tabs, then tap Start Camera.");
  } else {
    failScan("Camera could not start", "Check your camera, then reopen this page in Chrome. " + err.message);
  }
}

function stopCamera(hudText = "Stopped") {
  clearMainPause();
  ++rxCamGen;
  rxSwitchingLens = false;
  if (rxWorkerBusy) retireRxWorker("Scan stopped during decode");
  rxRunning = rxWorkerBusy = false;
  rxBusySince = null;
  cancelCameraCallbacks();
  clearInterval(rxWatch);
  rxWatch = null;
  frameMessage.frame = frameMessage.buf = frameTransfers[0] = null;
  const stream = camStream;
  camStream = cameraTrack = null;
  stream?.getTracks().forEach(t => t.stop());
  el("camVideo").srcObject = null;
  el("camStartBtn").disabled = !airgapMod;
  el("camStopBtn").disabled = true;
  syncLensSwitchButton();
  if (hudText) setCamHud(hudText);
  el("rxGuidanceBanner").classList.add("hidden");
}

function failScan(title, detail) {
  stopCamera(title);
  showRxWarning(title, detail);
  revealRxView();
}

function clearScan(keepDecoder = false) {
  clearMainPause();
  rxViewIntent = null;
  rxPreviewAttempt = null;
  rxPreviewRecovery = null;
  el("camRetryBtn").classList.add("hidden");
  rxResetNoticeUntil = 0;
  lastDiagSnapshot = lastBeaconState = null;
  rxWarning = "";
  rxHistory = [];
  workerSamples.length = 0;
  fallbackCount = dropCount = 0;
  rxStuckTracker.reset();
  rxFramePacer.reset();
  resetFraming();
  if (!keepDecoder) rxRoiDisabledForSession = false;
  rxLastFrameMs = rxEmaFps = rxEmaGrabMs = rxEmaWasmMs = rxEmaLockedWasmMs = rxEmaUnlockedWasmMs = 0;
  rxWorkerBusy = false;
  rxWorkerDroppedFrames = rxFrameErrors = 0;
  rxBusySince = null;
  if (rxWorkerReady) rxWorkerError = null;
  if (!keepDecoder) {
    receiver?.destroy();
    receiver = null;
    rxCapW = rxCapH = 0;
  }
  clearRxImagePreview();
  if (rxDownloadUrl) URL.revokeObjectURL(rxDownloadUrl);
  rxDownloadUrl = null;
  el("rxDownloadLink").removeAttribute("href");
  el("rxDownloadLink").download = "recovered.bin";
  el("rxVerifiedLabel").textContent = "";
  el("rxAutoSaveNote").textContent = "After verification, images appear here. Use Download Verified File to save.";
  el("diagCopyFallback").value = "";
  for (const id of ["diagCopyFallback", "rxDownloadBox", "rxGuidanceBanner", "rxViewfinderFooter"]) {
    el(id).classList.add("hidden");
  }
  el("rxProgress").value = 0;
  el("rxBlocks").textContent = "0 / ? blocks";
  el("rxBeaconSummary").textContent = "Waiting for sender lock…";
  for (const id of ["rxGeom", "rxPresetK1", "rxScaleHud", "rxStripsHud", "rxChannelHud",
      "diagAnchors", "diagHeaders", "diagBands", "diagRejects"]) el(id).textContent = "—";
  for (let i = 0; i < 5; ++i) {
    for (const key of ["dSnr", "dDec", "dRej"]) el(key + i).textContent = "—";
  }
  previewContext.clearRect(0, 0, preview.width, preview.height);
  for (const id of ["rxOverlay", "rxBeaconCanvas", "rxMiniMap"]) {
    const c = el(id);
    c.getContext("2d")?.clearRect(0, 0, c.width, c.height);
  }
}

function scheduleCamera() {
  if (!rxRunning || rxMainPaused || document.hidden || rxAnimId !== null) return;
  rxAnimId = requestAnimationFrame(cameraTick);
}

function armCameraCallbacks() {
  cancelCameraCallbacks();
  if (!rxRunning || rxMainPaused || document.hidden) return;
  const video = el("camVideo");
  const token = rxVideoToken;
  rxStartedMs = rxLoopMs = performance.now();
  rxFramePacer.reset();
  cameraTick = () => {
    if (token !== rxVideoToken) return;
    rxAnimId = null;
    rxLoopMs = performance.now();
    rxCameraLoop();
  };
  const presented = () => {
    if (token !== rxVideoToken || !rxRunning) return;
    if (rxPreviewAttempt && activePreview(video)) rxPreviewAttempt = null;
    rxFramePacer.notifyRvfcFrame();
    arm();
  };
  const arm = () => {
    if (token !== rxVideoToken || !rxRunning || !video.requestVideoFrameCallback) return;
    try {
      rxVideoId = video.requestVideoFrameCallback(presented);
    } catch {
      rxVideoId = null; // Keep polling quality/playback clocks from rAF.
    }
  };
  arm();
  scheduleCamera();
}

function checkScan() {
  if (!rxRunning || rxSwitchingLens || document.hidden) return;
  const now = performance.now();
  const track = camStream?.getVideoTracks?.()[0];
  if (!track || track.readyState === "ended") {
    failScan("Camera stream ended", "Start Camera to reconnect.");
  } else if (rxMainPaused) {
    return;
  } else if (rxBusySince !== null && now - rxBusySince > 2000) {
    if (now - rxBusySince > 5000) {
      // A slow reply can contain the verified file. Only the user should abandon it.
      showRxWarning("Decoder still busy after 5 s", "You can wait with the camera on. Reset Fountain below restarts from zero. Stop Camera ends the scan.");
    } else {
      showRxWarning("Waiting for the decoder worker", "A slow frame may still finish. The camera stays on. Stop Camera ends the scan.");
    }
  } else if (now - rxLoopMs > 1800) {
    showRxWarning("Camera display was interrupted", "Resuming the scan.");
    armCameraCallbacks();
  } else {
    warnOnStaleCamera(now);
  }
}

function cameraHoldReason(now) {
  if (!rxRunning || rxMainPaused || document.hidden || !camStream || now < rxResetNoticeUntil ||
      (rxBusySince !== null && now - rxBusySince > 2000) ||
      now - rxStartedMs <= 2000) return "";
  if (rxStuckTracker.lastGainMs !== null && now - rxStuckTracker.lastGainMs < 2000) return "";
  const video = el("camVideo");
  const track = camStream.getVideoTracks?.()[0];
  if (!track || track.readyState === "ended") return "";
  if (activePreview(video) && now - (rxFramePacer.lastPresentationMs ?? rxStartedMs) <= 2000) return "";
  const status = lastDiagSnapshot?.progress;
  // Playback time may advance on a frozen picture. Optical variation is
  // useful positive evidence when the browser lacks presentation counters.
  if (!video.paused && !track.muted && status?.distinct >= 3 && !status.isStuck &&
      now - (rxStuckTracker.lastLockMs ?? 0) < 1000 && status.reason !== "repeat") return "";
  return video.paused || track.muted ? "Camera paused or muted"
    : rxFramePacer.lastAdvanceMs !== null && now - rxFramePacer.lastAdvanceMs > 2000
      ? "No camera updates" : "Camera timing unclear";
}

// A paused video can keep reporting callbacks and quality frame counts
// after srcObject is reset, even while playback time and pixels stay fixed.
function activePreview(video) {
  return !video.paused && !cameraTrack?.muted;
}

// A pending reply from the previous attachment still belongs to this file.
// Only a grab from the new attachment can show whether Retry helped.
function observePreviewRecovery(st, meta) {
  const retry = rxPreviewRecovery;
  if (!retry) return;
  const gained = st.uniqueBlocksCollected > retry.blocks;
  retry.blocks = Math.max(retry.blocks, st.uniqueBlocksCollected);
  if (meta.videoToken !== rxVideoToken) return;
  retry.observed = true;
  if (gained) {
    retry.gained = true;
    rxPreviewAttempt = null;
  }
  // One presentation can be followed by another long freeze.
  if (meta.presentationMs != null) {
    retry.firstPresentation ??= meta.presentationMs;
    if (meta.presentationMs - retry.firstPresentation >= 1000) rxPreviewRecovery = null;
  }
}

function warnOnStaleCamera(now) {
  const timing = cameraHoldReason(now);
  if (rxPreviewAttempt?.failed) {
    showRxWarning("Preview could not resume",
      "Retry preview keeps your blocks. Stop Camera then Start Camera starts a fresh scan.", Boolean(timing));
    return true;
  }
  const retry = rxPreviewRecovery;
  if (!timing) {
    if (retry && (!retry.observed || now - rxStartedMs <= 2000)) {
      showRxWarning(retry.gained ? "More blocks received" : "Retrying camera preview",
        "Your collected blocks are still here. Checking for fresh pictures.");
      return true;
    }
    el("camRetryBtn").classList.add("hidden");
    return false;
  }
  if (retry?.gained) {
    showRxWarning(timing,
      "The count rose after Retry preview. Try it again to keep your blocks. Stop Camera then Start Camera starts from zero.", true);
    return true;
  }
  const status = lastDiagSnapshot?.progress;
  const restart = "Retry preview keeps your blocks. Stop Camera then Start Camera starts a fresh scan.";
  if (status?.isStuck) {
    showRxWarning(timing + " · same frame #" + status.stuckFseq + " still visible",
      "Counter stopped? Press Start Optical Fountain. Counter moving? " + restart, true);
  } else {
    showRxWarning(timing, "Check the sender and preview. " + restart, true);
  }
  return true;
}

// Reconnect the existing video element on a user gesture. Preserve the
// camera track, outstanding worker reply, decoder, generation and history.
el("camRetryBtn").addEventListener("click", async () => {
  if (!cameraHoldReason(performance.now())) return;
  const stream = camStream;
  const video = el("camVideo");
  let play;
  try {
    video.pause();
    video.srcObject = null;
    video.srcObject = stream;
    play = video.play();
  } catch (err) {
    try { if (!video.srcObject) video.srcObject = stream; } catch { /* Offer a fresh scan below. */ }
    play = Promise.reject(err);
  }
  armCameraCallbacks();
  const token = rxVideoToken;
  const attempt = rxPreviewAttempt = { failed: false };
  // Visibility can reset the timing slot tracker without clearing verified blocks.
  const blocks = lastDiagSnapshot?.wirehair?.uniqueBlocks ?? rxStuckTracker.lastBlocks;
  rxPreviewRecovery = { blocks, observed: false, gained: false };
  showRxWarning("Retrying camera preview", "Your collected blocks are still here.");
  try {
    await play;
  } catch {
    // Reset after a payload error can keep the same stream and generation.
    // A fresh presentation or reset retires any delayed play rejection.
    if (attempt !== rxPreviewAttempt || token !== rxVideoToken || !rxRunning ||
        stream !== camStream || document.hidden ||
        (activePreview(video) && rxFramePacer.lastPresentationMs !== null)) return;
    attempt.failed = true;
    warnOnStaleCamera(performance.now());
  } finally {
    if (attempt === rxPreviewAttempt && !attempt.failed) rxPreviewAttempt = null;
  }
});

// The main-thread fallback cannot be interrupted inside WASM. Once it
// returns, keep the result and wait for consent before risking another stall.
function clearMainPause() {
  if (!rxMainPaused) return;
  rxMainPaused = false;
  clearTimeout(mainResumeTimer);
  mainResumeTimer = null;
  el("mainRetryBtn").disabled = true;
  el("mainRetryBtn").classList.add("hidden");
  receiveLabel.textContent = normalReceiveLabel;
  rxWarning = "";
}

function pauseMainDecode() {
  cancelCameraCallbacks();
  rxMainPaused = true;
  receiveLabel.textContent = "Receive · camera on";
  setCamHud("Slow frame · decoding paused");
  showRxWarning("Preview paused after a slow frame",
    "Camera stays on. Resume keeps your blocks but may freeze controls again. Reduce glare first. Stop Camera ends the scan.");
  const button = el("mainRetryBtn");
  button.disabled = true;
  button.classList.remove("hidden");
  // A second tap may have been queued while the first decode blocked JS.
  mainResumeTimer = setTimeout(() => {
    if (rxMainPaused && rxRunning) button.disabled = false;
  }, 450);
  revealRxView();
}

el("mainRetryBtn").addEventListener("click", ev => {
  const button = el("mainRetryBtn");
  if (!rxMainPaused || !rxRunning || button.disabled || document.hidden ||
      activeMode !== "recv" || ev?.detail > 1) return;
  const track = camStream?.getVideoTracks?.()[0];
  if (!track || track.readyState === "ended") {
    failScan("Camera stream ended", "Start Camera to reconnect.");
    return;
  }
  const now = performance.now();
  const box = ev?.detail ? button.getBoundingClientRect?.() : null;
  if (box) movedStart = { box, until: now + 450 };
  rxViewIntent = { at: now, scroll: window.scrollY, startBox: box };
  clearMainPause();
  rxStuckTracker.reset();
  el("rxGuidanceBanner").classList.add("hidden");
  setCamHud("Resuming with your collected blocks…");
  // beginScan would reset or replace the decoder.
  armCameraCallbacks();
});

async function beginScan(gen) {
  try {
    if (!rxWorkerReady && rxWorkerBytes) {
      setCamHud("Restarting decoder worker…");
      // A later Start can reuse this initialization. Only its current scan
      // generation may start dispatching frames after the await.
      if (!rxWorkerInit) {
        rxWorkerInit = initRxWorker(rxWorkerBytes).finally(() => { rxWorkerInit = null; });
      }
      await rxWorkerInit;
      if (gen !== rxCamGen) return;
      if (!rxWorkerReady) {
        failScan("Decoder worker unavailable", "Check both Pattern IDs. Start Camera to retry or reload this page.");
        return;
      }
    }
    if (rxWorkerReady) {
      rxWorker.postMessage({ type: "reset", gen });
    } else {
      ensureReceiver();
    }
    rxRunning = true;
    setCamHud("Waiting for camera frames…");
    armCameraCallbacks();
    clearInterval(rxWatch);
    rxWatch = setInterval(checkScan, 300);
    revealRxView();
    rxWatch.unref?.();
  } catch (err) {
    if (gen !== rxCamGen) return;
    if (rxWorkerReady) retireRxWorker(err.message);
    failScan("Decoder could not start", "Start Camera to retry. " + err.message);
  }
}

function clearRxImagePreview() {
  el("rxViewfinderWrap")?.classList.remove("hidden");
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

  const video = el("camVideo");
  if (camMeta.videoToken === rxVideoToken && video.videoWidth === vw && video.videoHeight === vh) {
    updateNativeDisplayRoi(st, diag, vw, vh, sx, sy, sw, sh, cw, ch);
    // Start at native detail. Only reduce a locked pattern if the next
    // size still gives the decoder enough pixels per tile. Periodically
    // reacquire at full detail even on a slow device with no lock.
    const totalFrameMs = rxEmaGrabMs + rxEmaWasmMs;
    rxSlowStreak = totalFrameMs > 28 ? rxSlowStreak + 1 : 0;
    rxFastStreak = totalFrameMs < 14 ? rxFastStreak + 1 : 0;
    rxZeroLockStreak = st.anchorsDetected ? 0 : rxZeroLockStreak + 1;
    if (!rxRoi?.active) {
      const small = st.measuredPxPerTile > 0 && st.measuredPxPerTile < 21;
      const next = ADAPTIVE_AXES[rxAxisIdx + 1];
      if (small || (rxZeroLockStreak && rxZeroLockStreak % 18 === 0)) {
        rxAxisIdx = rxSlowStreak = 0;
      } else if (rxSlowStreak >= 8 && next &&
          (!st.anchorsDetected || st.measuredPxPerTile * next / Math.max(cw, ch) >= 21)) {
        ++rxAxisIdx;
        rxSlowStreak = 0;
      } else if (rxFastStreak >= 24 && rxAxisIdx > 0) {
        --rxAxisIdx;
        rxFastStreak = 0;
      }
    }
  }

  const tNow = performance.now();
  observePreviewRecovery(st, camMeta);
  if (rxLastFrameMs > 0 && tNow > rxLastFrameMs) {
    const instFps = 1000 / (tNow - rxLastFrameMs);
    rxEmaFps = rxEmaFps > 0 ? (0.85 * rxEmaFps + 0.15 * instFps) : instFps;
  }
  rxLastFrameMs = tNow;
  const workerTag = (rxWorker && rxWorkerReady && !rxWorkerFallback) ? "W" : "M";
  const dimLabel = useRoi
    ? `${vw}×${vh} [ROI ${cw}×${ch}]`
    : ((vw === cw && vh === ch) ? `${cw}×${ch}` : `${vw}×${vh}→${cw}×${ch}`);
  const timing = `${dimLabel} · ${rxEmaFps.toFixed(1)} fps (${workerTag})`;
  setCamHud(timing);
  el("rxLiveCamera").textContent = timing + (vh > vw ? " · Hold landscape to fit more" : "");

  updateReceiverHud(st, cw, ch, diag, bstate, manifestOverride, payloadOverride);
}

// Compare a public, fixed test frame across builds (including scalar vs SIMD).
// This short label is a diagnostic hint only. It never authorizes a transfer.
let patternId = "unavailable";
async function identifyPattern() {
  let probe;
  try {
    probe = airgapMod.createSender(new Uint8Array(64), { filename: "probe.bin" });
    const frame = probe.renderFrame(0, null, AirgapPixelFormat.GRAY8);
    const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", frame));
    return hexShort(digest).slice(0, 8);
  } catch {
    return "unavailable";
  } finally {
    probe?.destroy();
  }
}

// A hard frame can hold a worker for seconds. If a working decoder dies,
// retry in another worker on explicit Start or Reset. Moving that input to
// synchronous MAIN decoding would also block Stop and the recovery UI.
let rxWorkerBytes = null;
let rxWorkerInit = null;

function updateBuildLabel() {
  const backend = airgapMod.backendName(airgapMod.activeBackend(AirgapBackend.AUTO));
  const mode = rxWorkerReady ? "WORKER" : (rxWorkerBytes ? "WORKER STOPPED" : "MAIN");
  el("wasmBadge").textContent = "AIRGAP v" + airgapMod.versionString() + " · " +
    backend.toUpperCase() + " · " + mode + " · Pattern ID " + patternId;
}

function retireRxWorker(reason) {
  const previous = rxWorker;
  rxWorker = null;
  rxWorkerReady = rxWorkerBusy = false;
  rxWorkerFallback = !rxWorkerBytes;
  rxWorkerError = reason;
  rxWorkerBackend = "";
  previous?.terminate?.();
  updateBuildLabel();
}

function decoderFailure(message, status, retryable = false) {
  rxWorkerBusy = false;
  rxBusySince = null;
  if (status === AirgapStatus.ERR_CORRUPT_PAYLOAD) {
    failScan("Verification failed", "No file was released. Check the sender, then start the camera again.");
    return;
  }
  if (retryable && ++rxFrameErrors < 3) {
    showRxWarning("Frame skipped", "Retrying the next camera frame.");
    return;
  }
  if (rxWorkerReady) retireRxWorker(message);
  failScan("Decoder stopped", "Start Camera to retry from zero. " + message);
}

async function initRxWorker(wasmBytes) {
  if (typeof Worker !== "function") {
    retireRxWorker("Worker API unavailable");
    return;
  }
  return new Promise(resolve => {
    let w;
    const fail = message => {
      if (rxWorker !== w) return;
      clearTimeout(timer);
      const active = rxWorkerReady && rxRunning;
      retireRxWorker(message);
      if (active) failScan("Decoder worker stopped", "Start Camera to retry from zero on this page.");
      resolve();
    };
    // A cold mobile worker has to import the binding, compile WASM and
    // initialize the receiver arena before it can acknowledge startup.
    const timer = setTimeout(() => fail("Worker init timed out"), 15000);
    try {
      w = new Worker(assetUrl("./rx_worker.mjs"), { type: "module" });
      rxWorker = w;
      w.addEventListener("message", ({ data: msg }) => {
        if (rxWorker !== w || !msg) return;
        if (msg.type === "ready") {
          clearTimeout(timer);
          rxWorkerBytes = wasmBytes;
          transferVideoFrames = msg.videoFrames && typeof VideoFrame === "function";
          rxWorkerReady = true;
          rxWorkerError = null;
          rxWorkerFallback = false;
          rxWorkerBackend = String(msg.backendName || "");
          updateBuildLabel();
          resolve();
          return;
        }
        if (msg.type === "workerError" && msg.stage === "init") {
          fail(msg.message);
          return;
        }
        if (msg.gen !== rxCamGen) return;
        if (msg.type === "useImageData" || msg.type === "frameDropped") {
          rxDiscontinuity = true;
          if (msg.type === "useImageData") {
            ++fallbackCount;
            transferVideoFrames = false;
          } else ++dropCount;
          rxWorkerBusy = false;
          rxBusySince = null;
          return;
        }
        if (msg.type === "sessionReset") {
          if (rxRunning) showSessionReset(msg.feedback);
          return;
        }
        if (msg.type === "workerError") {
          rxWorkerError = msg.stage + " · " + msg.message;
          decoderFailure(rxWorkerError, msg.status, msg.stage === "frame");
        } else if (msg.type === "resetDone") {
          lastBeaconState = msg.feedback;
          refreshRxBeaconCanvas();
        } else if (msg.type === "frameResult" && rxRunning) {
          rxWorkerBusy = false;
          rxBusySince = null;
          if (Number.isFinite(msg.perf?.start)) {
            const elapsed = performance.now() - msg.perf.start;
            const slack = elapsed - msg.perf.main - msg.perf.worker;
            workerSamples.push({ ...msg.perf, elapsed, slack, push: msg.wasmMs,
              w: msg.width, h: msg.height, anchors: msg.st.anchorsDetected,
              blocks: msg.st.uniqueBlocksCollected });
            if (workerSamples.length > 120) workerSamples.shift();
          }
          rxFrameErrors = 0;
          const bytes = msg.payloadBuf instanceof ArrayBuffer ? new Uint8Array(msg.payloadBuf) : null;
          try {
            handleDecodedCameraFrame(msg.st, msg.diag, msg.feedback, msg.grabMs, msg.wasmMs,
              msg.camMeta, msg.manifest, bytes);
          } catch (err) {
            decoderFailure(err.message, err.status);
          }
        }
      });
      w.addEventListener("error", ev => fail(ev.message || "Worker script error"));
      w.addEventListener("messageerror", () => fail("Unreadable worker response"));
      // Use the identical bytes on both threads, even across a cache change.
      w.postMessage({ type: "init", wasmUrl: resolvedWasmUrl.href, wasmBytes, maxW: MAX_CAMERA_AXIS,
        maxH: MAX_CAMERA_AXIS, maxTransferBytes: MAX_TRANSFER_BYTES });
    } catch (err) {
      w = rxWorker;
      fail(err.message || String(err));
    }
  });
}

async function initWasm() {
  const badge = el("wasmBadge");
  let wasmBytes;
  try {
    const relaxed = document.documentElement?.dataset.relaxedSimd === "true";
    const loaded = await loadBrowserDecoder(assetUrl, loadAirgapWasm, { relaxed });
    airgapMod = loaded.module;
    resolvedWasmUrl = loaded.url;
    wasmBytes = loaded.bytes;
  } catch (err) {
    badge.textContent = "Decoder unavailable. Reload this page. " + err.message;
    return;
  }
  if (window.crypto?.subtle) patternId = await identifyPattern();
  await initRxWorker(wasmBytes);
  updateBuildLabel();
  el("demoFileBtn").disabled = false;
  el("fullscreenBtn").disabled = false;
  el("camStartBtn").disabled = false;
  el("rxBeaconToggleBtn").disabled = false;
  el("loopbackBtn").disabled = false;
  el("rxResetBtn").disabled = false;
  el("txBeaconCamBtn").disabled = false;
  if (currentPayload && !sender) {
    loadPayloadBytes(currentPayload, currentFilename);
  } else if (activeMode === "send" && fileLoadGen === 0) {
    await loadSecretPhoto({ auto: true });
  }
}

function ensureReceiver(maxW = MAX_CAMERA_AXIS, maxH = MAX_CAMERA_AXIS) {
  const capW = Math.max(MAX_CAMERA_AXIS, maxW, AIRGAP_DEFAULT_WIDTH);
  const capH = Math.max(MAX_CAMERA_AXIS, maxH, AIRGAP_DEFAULT_HEIGHT);
  if (receiver && capW <= rxCapW && capH <= rxCapH) return;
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

let txWatch = null;
let txLastDrawMs = 0;
let txJustStartedMs = 0;
let txMessage = "";
let txAcknowledged = false;
let txGeneration = 0;

function syncTxRunUi() {
  const active = txRunning && !document.hidden;
  setButtonText("txToggleBtn", txRunning ? "Pause Fountain" : "Start Optical Fountain");
  el("txPausedOverlay").classList.toggle("hidden", Boolean(active || !sender));
  el("txPausedStatus").textContent = txMessage || (txRunning ? "Waiting for this tab" : "Paused");
  el("txLiveBadge").classList.toggle("hidden", !active);
  if (active) el("txLiveBadge").textContent = "Starting…";
}

function clearTxFrame() {
  ++txGeneration;
  if (txAnimId !== null) cancelAnimationFrame(txAnimId);
  txAnimId = null;
  const canvas = el("txCanvas");
  canvas.getContext("2d")?.clearRect(0, 0, canvas.width, canvas.height);
  el("txGoodput").textContent = "0.00 MB/s";
}

function scheduleTx() {
  if (!txRunning || !sender || document.hidden || txAnimId !== null) return;
  const gen = txGeneration;
  try {
    txAnimId = requestAnimationFrame(function txTick(time) {
      if (gen !== txGeneration) return;
      txAnimId = null;
      try {
        txLoop(time);
      } catch (err) {
        pauseTxFountain("Draw failed. Press Start to retry.");
        el("txBeaconHud").textContent = "Sender stopped · " + err.message;
        return;
      }
      scheduleTx();
    });
  } catch {
    pauseTxFountain("Animation unavailable. Reload this tab.");
  }
}

function restartTxClock() {
  txStartMs = txLastDrawMs = performance.now();
  txStartSeq = txFrameSeq;
  txNextTickMs = 0;
  syncTxRunUi();
  scheduleTx();
}

function resetBeaconStatus() {
  el("txBeaconHud").textContent = txBeaconEnabled ? "Scanning for return beacon…" : "1-Way Open-Loop";
}

function startTxFountain() {
  if (!sender || txRunning) return;
  if (txAcknowledged) {
    // The native completion flag remains set for the lifetime of the sender.
    loadPayloadBytes(currentPayload, currentFilename);
    if (!sender) return;
  }
  resetBeaconStatus();
  txRunning = true;
  txMessage = "";
  txJustStartedMs = performance.now();
  txWatch = setInterval(() => {
    if (!document.hidden && performance.now() - txLastDrawMs > 1800) {
      pauseTxFountain("Animation stopped. Keep this tab visible and press Start.");
    }
  }, 400);
  restartTxClock();
}

function pauseTxFountain(message = "") {
  txRunning = false;
  txMessage = message;
  clearInterval(txWatch);
  txWatch = null;
  clearTxFrame();
  syncTxRunUi();
}

function forgetSender() {
  pauseTxFountain();
  resetBeaconStatus();
  sender?.destroy();
  sender = currentPayload = txImageData = null;
  txFrameSeq = 0;
  el("txFrameSeq").textContent = "0";
  el("txToggleBtn").disabled = true;
  el("txBlocksInfo").textContent = el("txSha256").textContent = "—";
  syncTxRunUi();
}

function loadPayloadBytes(bytes, filename) {
  txAcknowledged = false;
  resetBeaconStatus();
  pauseTxFountain();
  if (bytes.byteLength > MAX_TRANSFER_BYTES) {
    forgetSender();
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
    if (txSessionEpoch >= 0) txMessage = "Sender reloaded · tap Reset Fountain on the receiver";
    txSessionEpoch = (txSessionEpoch + 1) & 0xff;
    sender = airgapMod.createSender(bytes, {
      sessionEpoch: txSessionEpoch,
      displayProfile,
      // User files opt into the built-in digest-derived seed to distinguish
      // same-length transfers. Keep the historical sample frame reproducible.
      sessionSeed: bytes === demoPayload ? undefined : 0,
      flags,
      backend: AirgapBackend.AUTO,
      maxCameraWidth: 1280,
      maxCameraHeight: 1280,
      filename,
      maxTransferBytes: Math.min(MAX_TRANSFER_BYTES, Math.max(1024 * 1024, bytes.byteLength)),
    });
  } catch (err) {
    forgetSender();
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
  txImageData = null;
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
  const fb = sender.pushBeacon(u8, w, h, AirgapPixelFormat.RGBA32);
  if (fb.transferComplete) {
    txAcknowledged = true;
    pauseTxFountain("Received · reset receiver before resending");
    el("txBeaconHud").textContent = `ACK Verified (tag 0x${fb.peerSha256Tag.toString(16)}) · Auto-Stopped`;
    return;
  }
  if (fb.beaconDetected) {
    const status = fb.peerRxLocked
      ? `Beacon Locked · Peer RX Active`
      : "Beacon Seen · Waiting for RX Lock";
    if (el("txBeaconHud").textContent !== status) el("txBeaconHud").textContent = status;
  }
}

function txLoop(nowMs) {
  if (!txRunning || !sender || document.hidden) return;
  const stepMs = 1000 / (Number(el("fpsSelect").value) || 30);
  if (txNextTickMs <= 0) txNextTickMs = nowMs;
  if (nowMs + 0.25 < txNextTickMs) return;
  // Never burst a backlog of missed frames after suspension.
  txNextTickMs = Math.max(nowMs, txNextTickMs + stepMs);
  if (txFrameSeq >= 2 && (txFrameSeq & 1) === 0 && txBeaconEnabled) {
    try {
      pollTxReturnBeacon();
    } catch {
      closeBeaconCamera();
      el("txBeaconHud").textContent = "Return camera failed · continuing one way";
    }
    if (!txRunning) return;
  }
  const ctx = el("txCanvas").getContext("2d");
  const q = txFrameSeq >>> 0;
  const rgba = sender.renderFrameView(q);
  if (txImageData?.data.buffer !== rgba.buffer || txImageData.data.byteOffset !== rgba.byteOffset) {
    txImageData = new ImageData(rgba, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
  }
  ctx.putImageData(txImageData, 0, 0);
  txLastDrawMs = performance.now();
  ++txFrameSeq;
  el("txFrameSeq").textContent = String(txFrameSeq);
  el("txLiveBadge").textContent = "Live · Frame #" + (q & 4095) + " · Tap to pause";
  const rendered = txFrameSeq - txStartSeq;
  if ((rendered & 7) === 0) {
    const frameBytes = txActiveProfile === AirgapDisplayProfile.FAST_IPS_OLED ? 15762 : 14274;
    const elapsedS = Math.max(0.001, (txLastDrawMs - txStartMs) / 1000);
    el("txGoodput").textContent = (rendered * frameBytes / (elapsedS * 1e6)).toFixed(2) + " MB/s";
  }
}

function closeBeaconCamera() {
  ++txBeaconGen;
  txBeaconEnabled = false;
  txBeaconStream?.getTracks().forEach(t => t.stop());
  txBeaconStream = null;
  el("txBeaconVideo").srcObject = null;
  setButtonText("txBeaconCamBtn", "Enable 2-Laptop Beacon Cam");
  el("txBeaconHud").textContent = "1-Way Open-Loop";
}

function refreshRxBeaconCanvas() {
  if (!rxBeaconVisible || !airgapMod) return;
  const bstate = lastBeaconState || receiver?.feedback();
  if (!bstate) return;
  const cnv = el("rxBeaconCanvas");
  const ctx = cnv.getContext("2d");
  if (!rxBeaconImg || rxBeaconImg.width !== cnv.width || rxBeaconImg.height !== cnv.height) {
    rxBeaconImg = ctx.createImageData(cnv.width, cnv.height);
    rxBeaconView = new Uint8Array(rxBeaconImg.data.buffer, rxBeaconImg.data.byteOffset, rxBeaconImg.data.byteLength);
  }
  airgapMod.renderBeacon(bstate, cnv.width, cnv.height, rxBeaconView, AirgapPixelFormat.RGBA32);
  ctx.putImageData(rxBeaconImg, 0, 0);
  el("rxBeaconSummary").textContent = bstate.ackDone
    ? `DONE ACK · tag 0x${bstate.sha256Tag.toString(16).padStart(4, "0")}`
    : (bstate.rxLocked
        ? `RX Locked · ${(bstate.measuredPxPerTile ?? 0).toFixed(1)} px/tile`
        : "Waiting for sender lock…");
}

// Some ABI 4 builds leave their last successful optical fit in diagnostics
// after losing lock. Show totals but never describe stale phases as current.
function currentDiagnostics(st, diag) {
  if (!diag || (st.anchorsDetected >= 2 && diag.lockMode)) return diag;
  return {
    ...diag, lockMode: 0, cornerMask: 0, tilesVisible: 0, tilesCropped: 0, tilesGlared: 0,
    hdrPhasesValid: 0, hdrPhase0Fseq: 0, hdrPhase1Fseq: 0, fseqDelta: 0,
    hdrBandMask: 0, hdrTopOk: false, hdrMidOk: false, hdrBotOk: false,
    activeResampleGrid: 0, reprojRmsPx: 0, glarePct: 0, stairMinDn: 0, stairMaxDn: 0,
    levelDecodedFrame: [0, 0, 0, 0, 0, 0], levelSnrDb: [0, 0, 0, 0, 0, 0],
    bandSnrDb: [0, 0, 0, 0], resampleDpwUs: 0, fecDecodeUs: 0,
  };
}


function showGuidance(guidance) {
  const gBanner = el("rxGuidanceBanner");
  const gPill = el("rxGuidancePill");
  const gSub = el("rxGuidanceSub");
  if (gBanner && gPill && gSub) {
    gBanner.classList.remove("hidden", "info", "ok", "warn", "alert");
    gBanner.classList.add(guidance.level || "info");
    gPill.textContent = guidance.pillText;
    if (gSub.textContent !== guidance.subText) gSub.textContent = guidance.subText;
  }
}

function showSessionReset(feedback) {
  clearScan(true);
  lastBeaconState = feedback;
  refreshRxBeaconCanvas();
  rxWarning = "Transfer reset after failed verification";
  rxResetNoticeUntil = performance.now() + 3000;
  showGuidance({
    level: "warn",
    pillText: "Payload check failed — fountain reset automatically",
    subText: "The sender may have changed files or profiles. Keep scanning the new stream.",
  });
}

function updateReceiverHud(st, frameW, frameH, diagOverride = null, bstateOverride = null, manifestOverride = null, payloadOverride = null) {
  if (bstateOverride) lastBeaconState = bstateOverride;
  else if (receiver) lastBeaconState = receiver.feedback();
  el("rxBlocks").textContent = st.blocksNeeded && st.uniqueBlocksCollected >= st.blocksNeeded && !st.transferComplete
    ? st.blocksNeeded + " target reached · waiting for independent blocks"
    : st.blocksNeeded
    ? `${st.uniqueBlocksCollected} / ${st.blocksNeeded} blocks`
    : `${st.uniqueBlocksCollected} blocks`;
  const permille = st.transferComplete
    ? 1000
    : (st.blocksNeeded
        ? Math.min(999, Math.floor((1000 * st.uniqueBlocksCollected) / st.blocksNeeded))
        : 0);
  el("rxProgress").value = permille;

  const diag = currentDiagnostics(st, diagOverride || receiver?.diagnostics());
  const visPct = diag && diag.tilesTotal > 0
    ? Number(((100 * diag.tilesVisible) / diag.tilesTotal).toFixed(1))
    : 0;
  const partialCropPct = diag && diag.tilesTotal > 0
    ? Number(((100 * diag.tilesCropped) / diag.tilesTotal).toFixed(1))
    : 0;

  const profLabel = !st.blocksNeeded ? "Waiting for header" : st.detectedDisplayProfile === AirgapDisplayProfile.FAST_IPS_OLED
    ? "Fast IPS/OLED"
    : "Universal";
  el("rxGeom").textContent = `${st.anchorsDetected} / 91 · ${visPct.toFixed(0)}% vis`;
  el("rxPresetK1").textContent = !diag?.lockMode ? "Searching for grid" :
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

    if (!diag.lockMode) {
      el("diagAnchors").textContent = "No current grid lock";
      el("diagHeaders").textContent = el("diagBands").textContent = "—";
    }
    el("diagRejects").textContent = String(diag.levelRejectedTotal[0]);
    const shellSnrDb = {};
    const shellDecodedFrame = {};
    const shellDecodedTotal = {};
    const shellRejectedTotal = {};
    const hasPerShellRej = true;
    for (let lv = 0; lv < 5; lv++) {
      const snrVal = diag.levelSnrDb[lv] > 0.05 ? Number(diag.levelSnrDb[lv].toFixed(2)) : 0;
      const rejVal = hasPerShellRej ? (diag.levelRejectedTotal[lv + 1] >>> 0) : null;
      el(`dSnr${lv}`).textContent = snrVal > 0 ? snrVal.toFixed(1) : "—";
      el(`dDec${lv}`).textContent = `${diag.levelDecodedFrame[lv]}/${diag.levelDecodedTotal[lv]}`;
      el(`dRej${lv}`).textContent = rejVal === null ? "—" : String(rejVal);
      shellSnrDb[SHELL_KEYS[lv]] = snrVal;
      shellDecodedFrame[SHELL_KEYS[lv]] = diag.levelDecodedFrame[lv];
      shellDecodedTotal[SHELL_KEYS[lv]] = diag.levelDecodedTotal[lv];
      shellRejectedTotal[SHELL_KEYS[lv]] = rejVal;
    }

    const activeTrack = camStream?.getVideoTracks?.()[0];
    const trackInfo = summarizeCameraTrack(activeTrack, rxVideoInputCount, activeCameraSlot(activeTrack));
    lastDiagSnapshot = {
      version: airgapMod.versionString(),
      ts: new Date().toISOString(),
      ua: navigator.userAgent,
      cam: {
        frameW,
        frameH,
        sourceW: el("camVideo")?.videoWidth || 0,
        sourceH: el("camVideo")?.videoHeight || 0,
        scheduling: rxFramePacer.source,
        dynamicMaxAxis: ADAPTIVE_AXES[rxAxisIdx],
        roi: rxRoi?.active ? { sx: rxRoi.sx, sy: rxRoi.sy, sw: rxRoi.sw, sh: rxRoi.sh } : null,
        roiDisabledForSession: rxRoiDisabledForSession,
        trackLabel: trackInfo.label,
        trackSettings: trackInfo.settings,
        trackCapabilities: trackInfo.capabilities,
        videoInputCount: trackInfo.videoInputCount,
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
  if (lastDiagSnapshot) {
    lastDiagSnapshot.progress = stuckInfo;
    const last = rxHistory[rxHistory.length - 1];
    if (!last || nowMs - last.ms >= 200 || st.transferComplete || last.reason !== stuckInfo.reason) {
      rxHistory.push({ ms: Math.round(nowMs), reason: stuckInfo.reason,
        mask: diag.hdrPhasesValid, even: diag.hdrPhasesValid & 1 ? diag.hdrPhase0Fseq : null,
        odd: diag.hdrPhasesValid & 2 ? diag.hdrPhase1Fseq : null, delta: diag.hdrPhasesValid ? diag.fseqDelta : null,
        blocks: st.uniqueBlocksCollected, rejected: st.unitsMacRejected,
        anchors: st.anchorsDetected, tiles: st.tilesVisible, alpha: +st.estimatedBlendAlpha.toFixed(2) });
      if (rxHistory.length > 48) rxHistory.shift();
    }
  }
  if (nowMs >= rxResetNoticeUntil || st.transferComplete) rxWarning = stuckInfo.reason || "";
  const viewportProj = (st.anchorsDetected >= 3)
    ? projectViewportOntoDisplay(st.cornersXY, frameW, frameH, diag)
    : null;
  const guidance = computeReceiverGuidance(st, diag, stuckInfo, rxZeroLockStreak, viewportProj);

  if (st.transferComplete || (nowMs >= rxResetNoticeUntil && !warnOnStaleCamera(nowMs))) {
    showGuidance(guidance);
  }
  const vfFooter = el("rxViewfinderFooter");
  const vfProg = el("rxVfProgress");
  const vfAim = el("rxVfAim");
  const vfHint = el("rxVfHint");
  if (vfFooter && vfProg && vfHint) {
    vfFooter.classList.remove("hidden");
    vfProg.textContent = guidance.progressLabel;
    vfHint.textContent = diag
      ? `${diag.lockMode ? "Locked" : "Searching"} · ${st.meanPilotSnrDb.toFixed(1)} dB SNR · ` +
        `Tiles ${diag.tilesVisible} visible · ${diag.tilesCropped} cropped · ${diag.tilesGlared} glared`
      : guidance.autoSaveHint;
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
    el("rxViewfinderWrap")?.classList.add("hidden");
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
      revealRxView(rxDownloadUrl);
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
  if (rxRoiDisabledForSession) {
    rxRoi = null;
    return;
  }
  const roiGuard = checkRoiSubRectDegradation(
    Boolean(rxRoi?.active), rxRoiPreAnchors, st.anchorsDetected, rxRoiDegradedStreak
  );
  rxRoiDegradedStreak = roiGuard.streak;
  if (roiGuard.disableForSession) {
    rxRoi = null;
    rxRoiPreAnchors = 0;
    rxRoiDegradedStreak = 0;
    rxRoiDisabledForSession = true;
    return;
  }

  if (st.anchorsDetected < 4) {
    rxRoiUnlockStreak += 1;
    if (rxRoiUnlockStreak >= 2) {
      rxRoi = null;
      rxRoiPreAnchors = 0;
    }
    return;
  }
  rxRoiUnlockStreak = 0;

  if (!diag || diag.tilesCropped > 20 || st.anchorsDetected < 56) {
    if (rxRoi?.active && diag && diag.tilesCropped > 40) {
      rxRoi = null;
      rxRoiPreAnchors = 0;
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
    rxRoiPreAnchors = 0;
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
  if (!rxRoi?.active) {
    rxRoiPreAnchors = st.anchorsDetected >>> 0;
    rxRoiDegradedStreak = 0;
  }
  rxRoi = { active: true, vw, vh, sx: nx0, sy: ny0, sw: Math.min(vw - nx0, nsw), sh: Math.min(vh - ny0, nsh) };
}

function resetFraming() {
  rxRoi = null;
  rxRoiPreAnchors = rxRoiDegradedStreak = rxRoiUnlockStreak = 0;
  rxZeroLockStreak = rxAxisIdx = rxSlowStreak = rxFastStreak = 0;
  rxEmaGrabMs = rxEmaWasmMs = 0;
}

// One transfer in flight. A worker with WebCodecs copies the canvas snapshot
// into its own reusable pixel storage. Older engines transfer ImageData directly.
function postCameraFrame(w, h, start) {
  if (transferVideoFrames) {
    try {
      frameMessage.frame = frameTransfers[0] = new VideoFrame(preview, frameOptions);
      frameMessage.grabMs = performance.now() - start;
      rxWorker.postMessage(frameMessage, frameTransfers);
      return;
    } catch {
      ++fallbackCount;
      transferVideoFrames = false;
    } finally {
      frameMessage.frame?.close();
      frameMessage.frame = frameTransfers[0] = null;
    }
  }
  const data = previewContext.getImageData(0, 0, w, h).data;
  frameMessage.byteOffset = data.byteOffset;
  frameMessage.buf = frameTransfers[0] = data.buffer;
  frameMessage.grabMs = performance.now() - start;
  try {
    rxWorker.postMessage(frameMessage, frameTransfers);
  } finally {
    frameMessage.buf = frameTransfers[0] = null;
  }
}

function rxCameraLoop() {
  if (!rxRunning || rxMainPaused || !camStream) return;
  try {
    const video = el("camVideo");
    if (video.readyState >= 2 && video.videoWidth > 0 && video.videoHeight > 0) {
      const useWorker = Boolean(rxWorker && rxWorkerReady && !rxWorkerFallback);
      const pace = rxFramePacer.poll(video, performance.now(), useWorker && rxWorkerBusy, paceResult);
      if (rxPreviewAttempt && activePreview(video) && rxFramePacer.lastPresentationMs !== null) rxPreviewAttempt = null;
      if (pace.droppedDelta > 0) {
        rxWorkerDroppedFrames += pace.droppedDelta;
      }
      if (!pace.shouldGrab) {
        scheduleCamera();
        return;
      }

      const vw = video.videoWidth;
      const vh = video.videoHeight;
      if (captureMeta.vw !== vw || captureMeta.vh !== vh) {
        rxDiscontinuity = true;
        resetFraming();
      }
      const targetAxis = rxRoi?.active ? ROI_MAX_AXIS : ADAPTIVE_AXES[rxAxisIdx];
      const camMeta = fitCamera(captureMeta, vw, vh, rxRoi, targetAxis);
      const { cw, ch } = camMeta;
      // A worker reply is asynchronous. Clear stale geometry before the first
      // preview in a new orientation so it cannot stretch over this frame.
      const overlay = el("rxOverlay");
      if (overlay.width !== cw || overlay.height !== ch) {
        overlay.width = cw;
        overlay.height = ch;
      }
      camMeta.videoToken = rxVideoToken;
      camMeta.presentationMs = activePreview(video) ? rxFramePacer.lastPresentationMs : null;
      const tGrab0 = performance.now();
      drawCamera(preview, previewContext, video, camMeta);
      if (useWorker) {
        frameMessage.start = tGrab0;
        frameMessage.draw = performance.now() - tGrab0;
        frameMessage.gen = rxCamGen;
        frameMessage.width = cw;
        frameMessage.height = ch;
        frameMessage.discontinuity = rxDiscontinuity;
        postCameraFrame(cw, ch, tGrab0);
        rxDiscontinuity = false;
        rxWorkerBusy = true;
        rxBusySince = performance.now();
      } else {
        if (!receiver || cw > rxCapW || ch > rxCapH) {
          ensureReceiver(MAX_CAMERA_AXIS, MAX_CAMERA_AXIS);
        }
        const { data } = previewContext.getImageData(0, 0, cw, ch);
        const u8 = new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
        const tGrab1 = performance.now();
        const grabMs = tGrab1 - tGrab0;
        const st = receiver.pushFrame(u8, cw, ch, AirgapPixelFormat.RGBA32, 0, rxDiscontinuity);
        rxDiscontinuity = false;
        const wasmMs = performance.now() - tGrab1;
        // Time spent in synchronous WASM is not a missed animation callback.
        rxLoopMs = performance.now();
        handleDecodedCameraFrame(st, receiver.diagnostics(), receiver.feedback(), grabMs, wasmMs, camMeta);
        rxFrameErrors = 0;
        if (rxRunning && !st.transferComplete && wasmMs > 5000) pauseMainDecode();
      }
    } else {
      setCamHud(`Waiting for video (state ${video.readyState})…`);
    }
  } catch (err) {
    if (err?.status === AirgapStatus.ERR_CORRUPT_PAYLOAD && receiver) {
      try {
        receiver.reset();
        showSessionReset(receiver.feedback());
      } catch (resetError) {
        decoderFailure(resetError.message || String(resetError), resetError.status);
      }
    } else {
      decoderFailure(err.message || String(err), err.status, true);
    }
  }
  scheduleCamera();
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
  u.search = "?mode=rx";
  return u.toString();
}

function renderReceiveQrCard() {
  const box = el("rxQrBox");
  const link = el("rxQrLink");
  if (!box) return;
  if (window.isSecureContext === false) {
    box.textContent = "HTTPS required";
    el("rxQrCard").querySelector(".rx-qr-sub").textContent =
      "Open the sender over HTTPS before sharing the receiver link with a phone.";
    link?.classList.add("hidden");
    return;
  }
  const rxUrl = buildReceiveModeUrl();
  try {
    box.replaceChildren(createQrSvgElement(rxUrl, { quietModules: 4, targetPx: 111 }));
  } catch (err) {
    if (!(err instanceof RangeError)) throw err;
    // A long deployment URL can exceed the QR encoder capacity.
    box.textContent = "Use the link";
  }
  if (link) {
    link.href = rxUrl;
    link.textContent = rxUrl;
  }
}

async function loadSecretPhoto({ auto = false } = {}) {
  if (!auto) forgetSender();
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
    demoPayload = buf;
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
  rxViewIntent = null;
  const isSend = mode !== "recv";
  if (isSend && activeMode === "recv" && !el("camStopBtn").disabled) stopCamera();
  if (!isSend && activeMode === "send") {
    if (txRunning) pauseTxFountain();
    // Invalidate pending getUserMedia and play requests as well as live tracks.
    closeBeaconCamera();
  }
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
  forgetSender();
  if (typeof f.size === "number" && f.size > MAX_TRANSFER_BYTES) {
    const info = el("txFileInfo");
    if (info) info.textContent = `File exceeds 32 MiB limit (${(f.size / 1048576).toFixed(1)} MiB)`;
    return;
  }
  try {
    const buf = new Uint8Array(await f.arrayBuffer());
    if (myGen !== fileLoadGen) return;
    loadPayloadBytes(buf, fitManifestFilename(f.name));
  } catch (err) {
    if (myGen === fileLoadGen) el("txFileInfo").textContent = "Unable to read file · " + err.message;
  }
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
    closeBeaconCamera();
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
    setButtonText("txBeaconCamBtn", "Disable 2-Laptop Beacon Cam");
    el("txBeaconHud").textContent = "Scanning for Return Beacon…";
    if (currentPayload) loadPayloadBytes(currentPayload, currentFilename);
  } catch (err) {
    if (myGen !== txBeaconGen) return;
    closeBeaconCamera();
    el("txBeaconHud").textContent = `Beacon Cam Error: ${err?.message || String(err)}`;
  }
});

el("txToggleBtn").addEventListener("click", ev => {
  if (!sender || !acceptToggle(ev)) return;
  if (txRunning) pauseTxFountain();
  else startTxFountain();
});

el("txPausedOverlay").addEventListener("click", startTxFountain);
function pauseFromPattern(ev) {
  if (txRunning && (ev?.detail || 0) < 2 && performance.now() - txJustStartedMs >= 350) pauseTxFountain();
}
el("txCanvas").addEventListener("click", pauseFromPattern);
el("txLiveBadge").addEventListener("click", pauseFromPattern);

el("fullscreenBtn").addEventListener("click", async () => {
  try {
    if (dropZone.requestFullscreen) await dropZone.requestFullscreen();
    else if (dropZone.webkitRequestFullscreen) await dropZone.webkitRequestFullscreen();
    else throw new Error();
  } catch {
    el("txBeaconHud").textContent = "Fullscreen unavailable. Use landscape and keep this tab visible.";
  }
});

el("camStartBtn").addEventListener("click", async ev => {
  const now = performance.now();
  if (rxDownloadUrl && ev?.detail && (ev.detail > 1 || now - rxLastStartTap < 450)) return;
  if (ev?.detail) rxLastStartTap = now;
  stopCamera("");
  clearScan();
  movedStart = null;
  rxViewIntent = { at: now, scroll: window.scrollY,
    startBox: ev?.detail ? el("camStartBtn")?.getBoundingClientRect?.() : null };
  const gen = rxCamGen;
  el("camStartBtn").disabled = true;
  el("camStopBtn").disabled = false;
  setCamHud("Opening camera…");
  if (window.isSecureContext === false || !navigator.mediaDevices?.getUserMedia) {
    failScan("Camera access unavailable", "Open this page over HTTPS in Chrome, outside any in-app browser.");
    return;
  }
  try {
    const attached = await attachCamera(gen, preferredCamera());
    if (!attached || gen !== rxCamGen) return;
    await beginScan(gen);
    syncLensSwitchButton();
  } catch (err) {
    if (gen === rxCamGen) cameraFailure(err);
  }
});

el("camStopBtn").addEventListener("click", () => {
  stopCamera("Stopped · Start Camera begins a new scan");
});

async function switchCamera(nextDev) {
  if (!rxRunning || rxSwitchingLens || !nextDev) return;
  rxSwitchingLens = true;
  syncLensSwitchButton();
  const gen = rxCamGen;
  const blocks = lastDiagSnapshot?.wirehair?.uniqueBlocks ?? rxStuckTracker.lastBlocks;
  const previous = rxActiveDeviceId;
  cancelCameraCallbacks();
  const video = el("camVideo");
  video.pause?.();
  video.srcObject = null;
  camStream?.getTracks().forEach(t => t.stop());
  camStream = cameraTrack = null;
  setCamHud("Switching camera lens…");
  try {
    // Give Android Camera2 time to release the previous sensor.
    await new Promise(r => setTimeout(r, 400));
    if (gen !== rxCamGen) return;
    try {
      if (!await attachCamera(gen, nextDev.deviceId)) return;
    } catch (err) {
      // Some Camera2 implementations need longer to release a sensor.
      // Restore the working lens on failure without resetting the decoder.
      // Never retry after a permission denial.
      if (gen !== rxCamGen || ["NotAllowedError", "SecurityError"].includes(err.name)) throw err;
      camStream?.getTracks().forEach(t => t.stop());
      camStream = cameraTrack = null;
      video.srcObject = null;
      await new Promise(resolve => setTimeout(resolve, 400));
      if (gen !== rxCamGen || !await attachCamera(gen, previous)) return;
    }
    if (gen !== rxCamGen) return;
    resetFraming();
    armCameraCallbacks();
    rxPreviewRecovery = { blocks, observed: false, gained: false };
    showRxWarning(rxActiveDeviceId === nextDev.deviceId ? "Switched camera lens" :
      "Browser selected another camera", "Your collected blocks are still here.");
  } catch (err) {
    if (gen === rxCamGen) cameraFailure(err);
  } finally {
    if (gen === rxCamGen) {
      rxSwitchingLens = false;
      syncLensSwitchButton();
    }
  }
}

el("camLensBtn").addEventListener("click", () => {
  const slot = activeCameraSlot(camStream?.getVideoTracks?.()[0]);
  return switchCamera(rxCameraCandidates[slot + 1 < rxCycleCount ? slot + 1 : 0]);
});
el("camPicker").addEventListener("change", ev => {
  if (ev.target.value !== "") return switchCamera(rxCameraCandidates[Number(ev.target.value)]);
});
el("camFocusBtn").addEventListener("click", async () => {
  const stream = camStream;
  if (!rxRunning || !stream || rxSwitchingLens) return;
  const ok = await applySafeContinuousFocus(stream.getVideoTracks()[0]);
  if (stream === camStream) setCamHud(ok ? "Continuous focus requested" : "Try the rear 1× lens");
});

el("rxBeaconToggleBtn").addEventListener("click", () => {
  rxBeaconVisible = !rxBeaconVisible;
  el("rxBeaconPanel").classList.toggle("hidden", !rxBeaconVisible);
  el("rxBeaconToggleBtn").textContent = rxBeaconVisible
    ? "Hide 2-Laptop Return Beacon"
    : "Show 2-Laptop Return Beacon";
  if (rxBeaconVisible) {
    if (!receiver && !lastBeaconState && airgapMod && rxWorkerFallback) ensureReceiver();
    refreshRxBeaconCanvas();
  }
});

el("rxResetBtn").addEventListener("click", async () => {
  const running = rxRunning && !rxSwitchingLens;
  if (rxWorkerBusy && rxWorker?.terminate) retireRxWorker("Reset during decode");
  if (running) {
    ++rxCamGen;
    rxRunning = false;
    cancelCameraCallbacks();
    clearInterval(rxWatch);
    rxWatch = null;
  } else {
    stopCamera("Reset · tap Start Camera");
  }
  clearScan();
  if (running) {
    await beginScan(rxCamGen);
  } else if (rxWorkerReady) {
    try {
      rxWorker.postMessage({ type: "reset", gen: rxCamGen });
    } catch (err) {
      retireRxWorker(err.message);
    }
  }
});

let scanHidden = document.hidden;
document.addEventListener("visibilitychange", () => {
  rxViewIntent = null;
  if (txRunning) {
    clearTxFrame();
    restartTxClock();
  }
  rxStuckTracker.reset();
  const changed = scanHidden !== document.hidden;
  scanHidden = document.hidden;
  if (!changed || !rxRunning || scanHidden) rxFramePacer.reset();
  if (changed) {
    const track = camStream?.getVideoTracks?.()[0];
    if (track) track.enabled = !scanHidden;
  }
  if (changed && rxRunning && !rxSwitchingLens) {
    rxDiscontinuity = true;
    if (rxBusySince !== null) rxBusySince = performance.now();
    armCameraCallbacks();
  }
});

window.addEventListener("pagehide", () => {
  stopCamera();
  ++txBeaconGen;
  closeBeaconCamera();
});

function scanSnapshot() {
  const now = performance.now();
  const age = t => t === null ? null : Math.max(0, Math.round(now - t));
  const track = camStream?.getVideoTracks?.()[0];
  const trackInfo = summarizeCameraTrack(track, rxVideoInputCount, activeCameraSlot(track));
  const { width, height, frameRate, facingMode } = trackInfo.settings;
  return {
    ...(lastDiagSnapshot || { status: "no_frames_yet" }),
    copied: new Date().toISOString(),
    patternId,
    pageBuild: PAGE_BUILD,
    live: {
      running: rxRunning, hidden: document.hidden, warning: rxWarning, mainPaused: rxMainPaused,
      workerBusyMs: age(rxBusySince), lastResultMsAgo: age(rxLastFrameMs || null),
      lastCameraAdvanceMsAgo: age(rxFramePacer.lastAdvanceMs), source: rxFramePacer.source,
      lastPresentationMsAgo: age(rxFramePacer.lastPresentationMs),
      video: { paused: el("camVideo").paused, readyState: el("camVideo").readyState },
      track: {
        width, height, frameRate, facingMode,
        label: trackInfo.label,
        muted: track?.muted,
        state: track?.readyState,
        videoInputCount: trackInfo.videoInputCount,
        settings: trackInfo.settings,
        capabilities: trackInfo.capabilities,
      },
      roiDisabledForSession: rxRoiDisabledForSession,
      workerError: rxWorkerError, droppedBusyFrames: rxWorkerDroppedFrames,
    },
    workerSamples, fallbackCount, dropCount,
    wasm: resolvedWasmUrl?.pathname.split("/").pop(),
    recent: rxHistory,
  };
}

el("copyDiagBtn").addEventListener("click", async (ev) => {
  ev.preventDefault();
  ev.stopPropagation();
  const text = JSON.stringify(scanSnapshot(), null, 2);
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
  clearScan();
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
  const ctx = previewContext;
  const img = ctx.createImageData(AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
  const rgba = new Uint8Array(img.data.buffer, img.data.byteOffset, img.data.byteLength);
  const bcnRgba = new Uint8Array(640 * 320 * 4);

  try {
    for (let f = 0; f < 64; f++) {
      lbSender.renderFrame(f, rgba, AirgapPixelFormat.RGBA32);
      ctx.putImageData(img, 0, 0);
      const t0 = performance.now();
      const st = receiver.pushFrame(rgba, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, AirgapPixelFormat.RGBA32);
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
      airgapMod.renderBeacon(bstate, 640, 320, bcnRgba, AirgapPixelFormat.RGBA32);
      const sfb = lbSender.pushBeacon(bcnRgba, 640, 320, AirgapPixelFormat.RGBA32);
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
initWasm().catch(err => { el("wasmBadge").textContent = "Startup failed · " + err.message; });
