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
    clearRect() {}, drawImage() {},
    createImageData: () => ({ data: new Uint8ClampedArray(4) }),
    getImageData: () => ({ data: new Uint8ClampedArray(4) }),
  };
  class Element {
    classList = { add() {}, remove() {}, toggle() {} };
    addEventListener(type, fn) { this[type] = fn; }
    setAttribute() {}
    removeAttribute() {}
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
  globalThis.window = new Element();
  globalThis.document = Object.assign(new Element(), { getElementById: el });
  globalThis.requestAnimationFrame = fn => frames.push(fn);
  globalThis.cancelAnimationFrame = () => frames.pop();
  globalThis.Worker = class extends Element {
    constructor(url) { super(); worker = this; loaded.push(url); }
    postMessage(msg) {
      sent.push(msg);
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
  for (const name of ["app", "guidance", "qr", "airgap", "rx_worker"]) {
    const urls = loaded.filter(url => url.pathname.endsWith("/" + name + ".mjs"));
    assert.ok(urls.length);
    for (const url of urls) assert.equal(url.search, appUrl.search);
  }
  assert.equal(new URL(sent[0].wasmUrl).search, appUrl.search);
  for (const url of fetched) assert.equal(url.search, appUrl.search);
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
  const frame = (tx, n) => send({ type: "frame", gen: 7, width: 1664, height: 960,
    buf: tx.renderFrame(n).buffer });
  try {
    assert.equal((await frame(a, 0)).type, "frameResult");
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
