// Run with Node 22.15+ after building WASM. No browser or camera required.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { registerHooks } from "node:module";
import { resolve } from "node:path";
import { test } from "node:test";
import { StuckSenderTracker, VideoFramePacer, computeReceiverGuidance } from "../web/guidance.mjs";

test("pan blur cannot move a stationary odd or even refresh", () => {
  for (const seq of [0, 1]) {
    const tracker = new StuckSenderTracker();
    const st = { anchorsDetected: 16, uniqueBlocksCollected: 1500 };
    let info;
    for (let i = 0; i <= 30; ++i) {
      const mixed = i % 3 === 1;
      info = tracker.update(st, {
        hdrPhasesValid: mixed ? 3 : 1 << seq,
        hdrPhase0Fseq: mixed ? 2 : 0, hdrPhase1Fseq: 1, fseqDelta: 0,
      }, i * 100);
    }
    assert.equal(info.stuckFseq, seq);
    assert.equal(info.stuckDurationMs, 3000);
    assert.equal(info.progressStalled, true);
    assert.match(computeReceiverGuidance(st, {}, info).pillText, /paused.*Start Optical Fountain/);
    assert.equal(tracker.update(st, { hdrPhasesValid: 3, fseqDelta: 1 }, 3100).isStuck, false);
  }
});

test("rolling three-second plateau allows four arrivals and clears on progress or lock loss", () => {
  const tracker = new StuckSenderTracker();
  const st = { anchorsDetected: 3, uniqueBlocksCollected: 100 };
  const diag = { hdrPhasesValid: 3, fseqDelta: 2, cornerMask: 1 };
  for (let i = 0; i < 30; ++i) {
    st.uniqueBlocksCollected = 100 + Math.floor(i / 7);
    assert.equal(tracker.update(st, diag, 100 * i).progressStalled, false);
  }
  const info = tracker.update(st, diag, 3000);
  assert.equal(info.progressStalled, true);
  const banner = computeReceiverGuidance(st, diag, info);
  assert.equal(banner.level, "alert");
  assert.match(banner.subText, /30 FPS.*blur.*Reset Fountain/);
  st.uniqueBlocksCollected++;
  assert.equal(tracker.update(st, diag, 3100).progressStalled, false);
  assert.equal(tracker.update(st, diag, 3700).progressStalled, true);
  tracker.update({ ...st, anchorsDetected: 2 }, diag, 3800);
  const resumed = tracker.update(st, { ...diag, cornerMask: 2 }, 7000);
  assert.equal(resumed.progressStalled, false);
  assert.equal(resumed.seenCornerMask, 3);
  assert.equal(tracker.update({ ...st, transferComplete: true }, diag, 11000).progressStalled, false);
});

test("camera callback watchdog, frozen counters, back pressure and callback recovery", () => {
  const pacer = new VideoFramePacer();
  const video = { currentTime: 2, getVideoPlaybackQuality: () => ({ totalVideoFrames: 40 }) };
  pacer.notifyRvfcFrame();
  assert.equal(pacer.poll(video, 0, false).shouldGrab, true);
  assert.equal(pacer.poll(video, 100, false).shouldGrab, false);
  assert.equal(pacer.poll(video, 150, false).shouldGrab, true);
  assert.equal(pacer.poll(video, 200, true).droppedDelta, 0);
  assert.equal(pacer.poll(video, 210, false).shouldGrab, true);
  pacer.notifyRvfcFrame();
  assert.deepEqual(pacer.poll(video, 220, false), { shouldGrab: true, droppedDelta: 0, cameraSeq: 4 });
  assert.equal(pacer.poll(video, 221, false).shouldGrab, false);
});

const root = new URL("../web/", import.meta.url);
const html = readFileSync(new URL("index.html", root), "utf8");
const appUrl = new URL(html.match(/src="(\.\/app\.mjs\?v=[^"]+)"/)[1], root);
const wasmDir = resolve(process.argv[2] || "build/wasm");
const photo = readFileSync(new URL("secret-photo.jpg", root));
const fetched = [];
globalThis.fetch = async url => {
  fetched.push(url);
  const name = url.pathname.split("/").pop();
  return new Response(name === "secret-photo.jpg" ? photo : readFileSync(resolve(wasmDir, name)));
};

test("running Reset re-arms once, overlay debounce, session changes and versioned URLs", async () => {
  assert.match(html, /120 FPS \(High-Speed Camera Only\)/);
  const loaded = [];
  const hook = registerHooks({ resolve(specifier, ctx, next) {
    const result = next(specifier, ctx);
    loaded.push(new URL(result.url));
    return result;
  } });
  const frames = [], callbacks = [], epochs = [], sent = [];
  const ctx = {
    clearRect() {}, drawImage() {}, putImageData() {},
    beginPath() {}, moveTo() {}, lineTo() {}, closePath() {}, stroke() {}, fill() {}, fillRect() {},
    createImageData: () => ({ data: new Uint8ClampedArray(4) }),
    getImageData: () => ({ data: new Uint8ClampedArray(4) }),
  };
  class Element {
    width = 320;
    height = 180;
    classList = { add() {}, remove() {}, toggle() {} };
    addEventListener(type, fn) { this[type] = fn; }
    replaceChildren(...children) { this.children = children; }
    setAttribute() {}
    removeAttribute() {}
    focus() {}
    select() {}
    getContext() { return ctx; }
  }
  const nodes = new Map();
  function el(id) {
    if (id === "rxQrBox") return null;
    if (!nodes.has(id)) nodes.set(id, new Element());
    return nodes.get(id);
  }
  let now = 100, worker;
  globalThis.performance = { now: () => now };
  globalThis.Option = class {
    constructor(label, value) { Object.assign(this, { label, value }); }
  };
  globalThis.window = new Element();
  globalThis.document = Object.assign(new Element(), { getElementById: el });
  globalThis.requestAnimationFrame = fn => frames.push(fn);
  globalThis.cancelAnimationFrame = () => frames.pop();
  globalThis.Worker = class extends Element {
    constructor(url) { super(); worker = this; loaded.push(url); }
    postMessage(msg) {
      sent.push(structuredClone(msg));
      if (msg.type === "init") queueMicrotask(() => this.message({ data: { type: "ready" } }));
    }
  };
  Object.defineProperty(globalThis, "navigator", { configurable: true, value: {
    mediaDevices: { getUserMedia: async () => ({ getTracks: () => [] }) },
  } });
  Object.assign(el("camVideo"), { readyState: 4, videoWidth: 320, videoHeight: 240,
    play() {}, requestVideoFrameCallback: fn => callbacks.push(fn) });
  const api = await import("../bindings/wasm/airgap.mjs" + appUrl.search);
  const create = api.AirgapModule.prototype.createSender;
  api.AirgapModule.prototype.createSender = function (data, opts) {
    epochs.push(opts.sessionEpoch);
    return create.call(this, data, opts);
  };
  const guidance = await import("../web/guidance.mjs" + appUrl.search);
  const reset = guidance.VideoFramePacer.prototype.reset;
  let resets = 0;
  guidance.VideoFramePacer.prototype.reset = function () { ++resets; reset.call(this); };
  await import(appUrl);
  for (let i = 0; !epochs.length && i < 100; ++i) await new Promise(r => setTimeout(r, 10));
  assert.deepEqual(epochs, [0]);
  el("txPausedOverlay").click({ stopPropagation() {} });
  now += 349;
  el("txCanvas").click();
  assert.equal(el("txToggleBtn").textContent, "Pause Fountain");
  ++now;
  el("txCanvas").click();
  assert.equal(el("txToggleBtn").textContent, "Start Optical Fountain");
  el("displaySelect").value = 1;
  el("displaySelect").change();
  const file = { name: "data.bin", arrayBuffer: async () => new ArrayBuffer(photo.length) };
  await el("fileInput").change({ target: { files: [file] } });
  assert.deepEqual(epochs, [0, 1, 2]);
  const oversize = { name: "oversize.bin", size: 32 * 1024 * 1024 + 1,
    arrayBuffer() { assert.fail("oversized file was read"); } };
  await el("fileInput").change({ target: { files: [oversize] } });
  assert.match(el("txFileInfo").textContent, /32 MiB/);
  el("displaySelect").change();
  assert.equal(el("txToggleBtn").disabled, true);
  assert.deepEqual(epochs, [0, 1, 2]);
  api.AirgapModule.prototype.createSender = create;

  await el("camStartBtn").click();
  el("rxResetBtn").click();
  assert.equal(callbacks.length, 2);
  callbacks.shift()(); // obsolete generation
  assert.equal(callbacks.length, 1);
  callbacks.shift()();
  assert.equal(callbacks.length, 1);
  frames.shift()();
  assert.equal(sent.at(-1).type, "frame");
  const gen = sent.at(-1).gen;
  worker.message({ data: { type: "sessionReset", gen } });
  assert.match(el("rxGuidancePill").textContent, /reset automatically/);
  callbacks.shift()();
  frames.shift()();
  assert.equal(sent.filter(m => m.type === "frame").length, 2);
  worker.message({ data: { type: "sessionReset", gen: gen - 1 } });
  callbacks.shift()();
  frames.shift()();
  assert.equal(sent.filter(m => m.type === "frame").length, 2);
  // Releasing the current generation lets polling resume.
  worker.message({ data: { type: "sessionReset", gen } });
  callbacks.shift()();
  frames.shift()();
  assert.equal(sent.filter(m => m.type === "frame").length, 3);
  const before = resets;
  document.visibilitychange();
  assert.equal(resets, before + 1);
  guidance.VideoFramePacer.prototype.reset = reset;
  assert.equal(callbacks.length, 1);

  el("camVideo").requestVideoFrameCallback = () => { throw new Error("unsupported"); };
  callbacks.shift()();
  el("rxResetBtn").click();
  frames.shift()();
  assert.equal(sent.filter(m => m.type === "frame").length, 4);
  hook.deregister();
  for (const name of ["app", "guidance", "qr", "airgap", "rx_worker", "capture", "wasm_loader"]) {
    const urls = loaded.filter(url => url.pathname.endsWith("/" + name + ".mjs"));
    assert.ok(urls.length);
    for (const url of urls) assert.equal(url.search, appUrl.search);
  }
  assert.equal(new URL(sent[0].wasmUrl).search, appUrl.search);
  for (const url of fetched) assert.equal(url.search, appUrl.search);

  // Multi-lens mobile camera constraints, continuous focus, 400ms HAL switch, diagnostics & ROI sub-rect guard
  const gumCalls = [];
  let focusCalls = [];
  let stoppedIds = [];
  const makeTrack = (id, label, withContFocus = true) => ({
    label,
    muted: false,
    readyState: "live",
    stop() { stoppedIds.push(id); },
    getSettings: () => ({
      deviceId: id,
      groupId: "secret-group-uuid",
      width: 1920,
      height: 1080,
      frameRate: 30,
      facingMode: "environment",
      focusMode: "continuous",
    }),
    getCapabilities: () => ({
      focusMode: withContFocus ? ["manual", "continuous"] : ["manual"],
      exposureMode: ["continuous"],
      frameRate: { min: 15, max: 60 },
      width: { min: 640, max: 4000 },
      height: { min: 480, max: 3000 },
    }),
    applyConstraints: async c => { focusCalls.push({ id, c }); },
  });
  Object.defineProperty(globalThis, "navigator", {
    configurable: true,
    value: {
      userAgent: "Mozilla/5.0 (Linux; Android 15; SM-S931B/DS) AppleWebKit/537.36 Chrome/134.0.0.0 Mobile Safari/537.36",
      mediaDevices: {
        getUserMedia: async constraints => {
          gumCalls.push(constraints);
          const reqId = constraints?.video?.deviceId?.ideal || "rear-wide";
          const lbl = reqId === "rear-tele" ? "camera2 2, facing back" : "camera2 0, facing back";
          const trk = makeTrack(reqId, lbl, true);
          return { getTracks: () => [trk], getVideoTracks: () => [trk] };
        },
        enumerateDevices: async () => [
          { kind: "videoinput", deviceId: "front-0", label: "camera2 1, facing front" },
          { kind: "videoinput", deviceId: "rear-wide", label: "camera2 0, facing back" },
          { kind: "videoinput", deviceId: "rear-tele", label: "camera2 2, facing back" },
        ],
      },
    },
  });
  Object.assign(el("camVideo"), {
    readyState: 4, videoWidth: 1920, videoHeight: 1080,
    play() {}, pause() {},
    requestVideoFrameCallback: fn => callbacks.push(fn),
  });

  await el("camStartBtn").click();
  assert.deepEqual(gumCalls[0].video.frameRate, { ideal: 30 });
  assert.deepEqual(gumCalls[0].video.facingMode, { ideal: "environment" });
  assert.equal(focusCalls.length, 1);
  assert.deepEqual(focusCalls[0].c, { advanced: [{ focusMode: "continuous" }, { exposureMode: "continuous" }] });
  assert.equal(el("camLensBtn").disabled, false);

  // Switch lens: stops active track, waits >= 400ms, opens rear-tele without resetting worker blocks
  const resetsBeforeSwitch = sent.filter(m => m.type === "reset").length;
  await el("camLensBtn").click();
  assert.ok(stoppedIds.includes("rear-wide"));
  assert.equal(gumCalls.length, 2);
  assert.deepEqual(gumCalls[1].video.deviceId, { ideal: "rear-tele" });
  assert.deepEqual(gumCalls[1].video.frameRate, { ideal: 30 });
  assert.equal(focusCalls.length, 2);
  assert.equal(focusCalls[1].id, "rear-tele");
  assert.equal(sent.filter(m => m.type === "reset").length, resetsBeforeSwitch);

  // Trigger a frame grab and verify ROI sub-rect activation -> 2 degraded frames -> permanently disabled for session
  while (callbacks.length > 1) callbacks.shift()(); // retire stale token callback from pre-switch stream
  const curGen = sent.at(-1).gen;
  const triggerFrameAndReply = (anchors, corners = [400, 300, 760, 300, 760, 520, 400, 520]) => {
    const prevSent = sent.length;
    now += 40;
    callbacks.shift()?.();
    frames.shift()?.();
    assert.ok(sent.length > prevSent, "expected a fresh frame postMessage");
    const fmsg = sent.at(-1);
    assert.equal(fmsg.type, "frame");
    worker.message({
      data: {
        type: "frameResult",
        gen: curGen,
        grabMs: 1,
        wasmMs: 4,
        camMeta: fmsg.camMeta,
        feedback: null,
        st: {
          status: 1,
          anchorsDetected: anchors,
          uniqueBlocksCollected: 512,
          blocksNeeded: 7438,
          transferComplete: false,
          measuredPxPerTile: 28,
          meanPilotSnrDb: 18,
          estimatedBlendAlpha: 0.05,
          estimatedGhostBeta: 0.01,
          unitsDecodedThisFrame: 12,
          unitsMrcCombined: 0,
          unitsSicAssisted: 0,
          unitsMacRejected: 0,
          detectedDisplayProfile: 0,
          cornersXY: corners,
        },
        diag: {
          lockMode: 3,
          cornerMask: 3,
          tilesTotal: 390,
          tilesVisible: 320,
          tilesCropped: 4,
          tilesGlared: 0,
          hdrPhasesValid: 1,
          hdrPhase0Fseq: 5,
          hdrPhase1Fseq: 0,
          fseqDelta: 1,
          hdrBandMask: 7,
          hdrTopOk: true,
          hdrMidOk: true,
          hdrBotOk: true,
          activeResampleGrid: 64,
          reprojRmsPx: 0.4,
          glarePct: 0,
          stairMinDn: 20,
          stairMaxDn: 230,
          levelDecodedFrame: [2, 2, 4, 2, 2, 0],
          levelDecodedTotal: [10, 10, 20, 10, 10, 0],
          levelRejectedTotal: [0, 0, 0, 0, 0, 0],
          levelSnrDb: [18, 17, 16, 15, 14, 0],
          bandSnrDb: [18, 18, 18, 18],
          resampleDpwUs: 100,
          fecDecodeUs: 500,
        },
      },
    });
    return fmsg.camMeta;
  };

  // Frame 1: full frame with 72 anchors in small sub-region -> activates rxRoi (rxRoiPreAnchors = 72)
  const meta1 = triggerFrameAndReply(72);
  assert.equal(meta1.useRoi, false);
  // Frame 2: grabbed WITH useRoi=true; reply has 22 anchors (< min(40, floor(0.70*72))=40) -> streak 1
  const meta2 = triggerFrameAndReply(22);
  assert.equal(meta2.useRoi, true);
  // Frame 3: still useRoi=true; second consecutive degraded reply (18 < 40) -> clears rxRoi & sets roiDisabledForSession=true!
  const meta3 = triggerFrameAndReply(18);
  assert.equal(meta3.useRoi, true);
  // Frame 4: grabbed with safe full-frame (useRoi=false), and even 80 anchors will NOT re-enable rxRoi in this session!
  const meta4 = triggerFrameAndReply(80);
  assert.equal(meta4.useRoi, false);
  const meta5 = triggerFrameAndReply(80);
  assert.equal(meta5.useRoi, false);

  // Verify Copy Diagnostics includes sanitized track settings, capabilities, label, videoInputCount, and roiDisabledForSession
  await el("copyDiagBtn").click({ preventDefault() {}, stopPropagation() {} });
  const diagJson = JSON.parse(el("diagCopyFallback").value);
  assert.equal(diagJson.cam.trackLabel, "camera2 2, facing back");
  assert.equal(diagJson.cam.videoInputCount, 3);
  assert.equal(diagJson.cam.roiDisabledForSession, true);
  assert.equal(diagJson.cam.trackSettings.frameRate, 30);
  assert.equal(diagJson.cam.trackSettings.deviceId, undefined);
  assert.equal(diagJson.cam.trackSettings.groupId, undefined);
  assert.deepEqual(diagJson.cam.trackCapabilities.focusMode, ["manual", "continuous"]);
  assert.equal(diagJson.cam.trackCapabilities.videoInputCount, 3);
});

test("Worker resets a corrupt mixed stream and verifies the replacement file", async () => {
  const replies = [];
  const location = new URL("rx_worker.mjs" + appUrl.search, root);
  globalThis.self = {
    location, addEventListener(type, fn) { this[type] = fn; },
    postMessage(msg) { replies.push(msg); },
  };
  const imports = [];
  const hook = registerHooks({ resolve(specifier, ctx, next) {
    const result = next(specifier, ctx);
    if (ctx.parentURL === location.href) imports.push(result.url);
    return result;
  } });
  await import(location);
  const send = async data => {
    await self.message({ data });
    return replies.pop();
  };
  const wasmUrl = new URL("wasm/purrfec_airgap_simd128.wasm" + appUrl.search, root);
  assert.equal((await send({ type: "init", wasmUrl, maxTransferBytes: 131072 })).type, "ready");
  const api = await import("../bindings/wasm/airgap.mjs" + appUrl.search);
  hook.deregister();
  assert.ok(imports.includes(new URL("../bindings/wasm/airgap.mjs" + appUrl.search, location).href));
  const mod = await api.loadAirgapWasm(wasmUrl);
  const a = mod.createSender(photo);
  const bytes = Uint8Array.from(photo, x => x ^ 0xff);
  const b = mod.createSender(bytes);
  const frame = (tx, n) => {
    const pixels = tx.renderFrame(n);
    // Prefix an entire row of padding to verify the worker honors the offset.
    const byteOffset = 1664 * 4;
    const padded = new Uint8Array(pixels.byteLength + byteOffset);
    padded.set(pixels, byteOffset);
    return send({ type: "frame", gen: 7, width: 1664, height: 960,
      discontinuity: n === 0, buf: padded.buffer, byteOffset });
  };
  try {
    const first = await frame(a, 0);
    assert.equal(first.type, "frameResult");
    assert.equal(typeof first.st.manifestReady, "boolean");
    assert.ok(Number.isInteger(first.st.guidanceFlags));
    assert.ok(first.st.uniqueBlocksCollected > 0);
    const short = await send({ type: "frame", gen: 7, width: 1664, height: 960,
      buf: new ArrayBuffer(1664 * 960 * 4), byteOffset: 1 });
    assert.equal(short.type, "workerError");
    let msg;
    for (let i = 1; i < 12; ++i) {
      msg = await frame(b, i);
      if (msg.type !== "frameResult") break;
    }
    assert.equal(msg.type, "sessionReset");
    assert.equal(msg.gen, 7);
    for (let i = 0; i < 12; ++i) {
      msg = await frame(b, i);
      assert.equal(msg.type, "frameResult");
      if (msg.payloadBuf) break;
    }
    assert.deepEqual(new Uint8Array(msg.payloadBuf), bytes);
    assert.equal((await send({ type: "frame", gen: 7 })).type, "workerError");
  } finally {
    a.destroy();
    b.destroy();
  }
});
