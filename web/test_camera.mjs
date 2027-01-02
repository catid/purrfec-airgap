// SPDX-License-Identifier: BSD-3-Clause
// node web/test_camera.mjs [build/wasm]
import assert from "node:assert/strict";
import { existsSync, readFileSync } from "node:fs";
import { resolve } from "node:path";
import { test } from "node:test";
import { loadAirgapWasm, AirgapStatus } from "../bindings/wasm/airgap.mjs";
import { MAX_CAMERA_AXIS, fitCamera } from "./capture.mjs";
import { openCamera, applySafeContinuousFocus } from "./guidance.mjs";
import { loadBrowserDecoder } from "./wasm_loader.mjs";

const dir = resolve(process.argv[2] || "build/wasm");
const read = variant => readFileSync(resolve(dir, "purrfec_airgap_" + variant + ".wasm"));
const portrait = [1080, 1920], landscape = [1920, 1080], small = [720, 1280];

test("camera format retries, missing preferred lens, permission denial and late Stop", async () => {
  const seen = [];
  const media = {
    async getUserMedia({ video, audio }) {
      assert.equal(audio, false);
      seen.push(video);
      if (video !== true) throw new DOMException("bad format", "OverconstrainedError");
      return "live";
    },
  };
  const always = () => true;
  assert.equal(await openCamera(media, { deviceId: "unavailable-camera", ua: "Android" }, always), "live");
  assert.deepEqual(seen.slice(1), [
    { deviceId: { ideal: "unavailable-camera" } }, { facingMode: { ideal: "environment" } }, true,
  ]);
  assert.doesNotMatch(JSON.stringify(seen), /"exact"|"max"|"min"/);
  let n = 0;
  await assert.rejects(openCamera({ getUserMedia() {
    ++n;
    throw new DOMException("denied", "NotAllowedError");
  } }, {}, always), { name: "NotAllowedError" });
  assert.equal(n, 1);
  let current = true, stopped = false;
  const late = { getUserMedia() {
    current = false;
    return { getTracks: () => [{ stop() { stopped = true; } }] };
  } };
  assert.equal(await openCamera(late, {}, () => current), null);
  assert.ok(stopped);
  let applied;
  assert.ok(await applySafeContinuousFocus({
    getCapabilities: () => ({ exposureMode: ["continuous"], focusMode: ["manual"] }),
    applyConstraints(c) { applied = c; },
  }));
  assert.deepEqual(applied, { advanced: [{ exposureMode: "continuous" }] });
});

test("ignored lens preferences release the wrong track before retry or rear fallback", async () => {
  for (const desired of ["main", "removed"]) {
    let active = false;
    const calls = [];
    const media = { getUserMedia({ video }) {
      assert.equal(active, false);
      active = true;
      calls.push(video);
      const deviceId = video.facingMode ? "rear" : (video.width || desired === "removed" ? "front" : "main");
      const track = { stop() { active = false; }, getSettings: () => ({ deviceId }) };
      return { deviceId, getTracks: () => [track], getVideoTracks: () => [track] };
    } };
    const stream = await openCamera(media, { deviceId: desired }, () => true);
    assert.equal(stream.deviceId, desired === "main" ? "main" : "rear");
    assert.deepEqual(calls[1], { deviceId: { ideal: desired } });
    assert.ok(active);
  }
});

test("centered square pixels, minimum frame, high-DPI sources and stale crop", () => {
  const roi = { active: true, vw: 1920, vh: 1080, sx: 240, sy: 120, sw: 400, sh: 480 };
  for (const [w, h] of [portrait, small, [8000, 110], [12, 4000], [3839, 2160], [64, 48]]) {
    for (const axis of [640, 1280, MAX_CAMERA_AXIS]) {
      const m = fitCamera({}, w, h, roi, axis);
      assert.ok(!m.useRoi && m.cw >= 160 && m.ch >= 120 && m.cw <= axis && m.ch <= axis);
      assert.ok(Math.abs(m.sw / m.cw - m.sh / m.ch) < 1e-9);
      assert.equal(m.sx * 2 + m.sw, w);
      assert.equal(m.sy * 2 + m.sh, h);
    }
  }
  assert.ok(fitCamera({}, ...landscape, roi, 1280).useRoi);
});

test("validate before instantiate, skip unsupported features and recover after compile failure", async t => {
  const seen = [];
  const simd = read("simd128"), scalar = read("scalar");
  t.mock.method(globalThis, "fetch", async path => {
    seen.push(path);
    if (path.includes("relaxed")) return new Response(new Uint8Array([0, 1]));
    return new Response(path.includes("scalar") ? scalar : simd);
  });
  const identity = x => x;
  const first = await loadBrowserDecoder(identity, loadAirgapWasm);
  assert.match(first.url, /simd128/);
  assert.deepEqual(seen, ["./wasm/purrfec_airgap_simd128.wasm"]);
  seen.length = 0;
  await loadBrowserDecoder(identity, loadAirgapWasm, { relaxed: true });
  if (seen.some(path => path.includes("relaxed"))) {
    assert.deepEqual(seen, ["./wasm/purrfec_airgap_relaxed_simd128.wasm", "./wasm/purrfec_airgap_simd128.wasm"]);
  }
  let attempts = 0;
  const next = await loadBrowserDecoder(identity, bytes => {
    if (++attempts === 1) throw new WebAssembly.CompileError("compile");
    return loadAirgapWasm(bytes);
  });
  assert.equal(attempts, 2);
  assert.match(next.url, /scalar/);
  const validate = WebAssembly.validate;
  t.mock.method(WebAssembly, "validate", bytes => bytes.byteLength > 128 && validate(bytes));
  seen.length = 0;
  await loadBrowserDecoder(identity, loadAirgapWasm);
  assert.deepEqual(seen, ["./wasm/purrfec_airgap_scalar.wasm"]);
});

// Feed actual portrait extents (including the 1920-pixel height) through the
// public WASM binding. Exercise a centered display and a quarter-turn sensor.
const variants = ["simd128", "scalar"];
if (existsSync(resolve(dir, "purrfec_airgap_relaxed_simd128.wasm"))) variants.unshift("relaxed_simd128");
for (const variant of variants) {
  test(variant + " portrait, rotated sensor and landscape → portrait → landscape", async () => {
    const mod = await loadAirgapWasm(read(variant));
    const payload = Uint8Array.from({ length: 24576 }, (_, i) => (i * 17 + (i >>> 7)) & 255);
    const tx = mod.createSender(payload, { filename: "camera.bin" });
    const rx = mod.createReceiver({ maxCameraWidth: MAX_CAMERA_AXIS,
      maxCameraHeight: MAX_CAMERA_AXIS, maxTransferBytes: 65536 });
    const cam = new Uint32Array(1920 * 1080);
    try {
      for (const shapes of [[portrait], [small], [landscape, portrait, landscape]]) {
        rx.reset();
        let done = false;
        for (let i = 0; i < 32 && !done; ++i) {
          const [w, h] = shapes[Math.min(i, shapes.length - 1)];
          const rotated = shapes.length > 1 && h > w;
          const scale = rotated ? 1 : w === 720 ? 0.40625 : 0.625;
          const src = new Uint32Array(tx.renderFrame(i).buffer);
          for (let y = 0; y < h; ++y) {
            const dy = (y + 0.5 - h / 2) / scale;
            for (let x = 0; x < w; ++x) {
              const dx = (x + 0.5 - w / 2) / scale;
              const u = Math.floor(832 + (rotated ? dy : dx));
              const v = Math.floor(480 + (rotated ? -dx : dy));
              cam[y * w + x] = u >= 0 && u < 1664 && v >= 0 && v < 960 ? src[v * 1664 + u] : 0xff303030;
            }
          }
          const st = rx.pushFrame(new Uint8Array(cam.buffer, 0, w * h * 4), w, h);
          done = st.status === AirgapStatus.COMPLETE;
          if (done) assert.ok(i + 1 >= shapes.length);
        }
        assert.ok(done, String(shapes));
        assert.deepEqual(rx.copyPayload(), payload);
      }
    } finally {
      tx.destroy();
      rx.destroy();
    }
  });
}

test("borrowed RGBA frames match copied frames and completion reuses camera storage", async () => {
  const mod = await loadAirgapWasm(read("simd128"));
  const payload = Uint8Array.from({ length: 98331 }, (_, i) => i * 43 + Math.floor(i / 239));
  const tx = mod.createSender(payload);
  const worker = await loadAirgapWasm(read("simd128"));
  const rx = worker.createReceiver({ maxCameraWidth: 1920, maxCameraHeight: 1920 });
  try {
    const expected = tx.renderFrame(0);
    const view = tx.renderFrameView(0);
    assert.ok(view.buffer === mod.exports.memory.buffer);
    assert.ok(expected.every((v, i) => v === view[i]));
    // Force detachment and verify that the sender takes a fresh view.
    mod.exports.memory.grow(1);
    assert.equal(view.byteLength, 0);
    const refreshed = tx.renderFrameView(0);
    assert.ok(expected.every((v, i) => v === refreshed[i]));
    const frame = new Uint8Array(expected.length);
    let memory;
    for (let i = 0; i < 24; ++i) {
      frame.set(tx.renderFrameView(0x1ffffc + i));
      const stats = rx.pushFrame(frame, 1664, 960);
      if (!i) {
        assert.equal(stats.tilesVisible, 390, "edge-to-edge sender must keep the perimeter");
        memory = worker.exports.memory.buffer;
      }
      assert.ok(worker.exports.memory.buffer === memory, "receiver memory grew");
      if (stats.status === AirgapStatus.COMPLETE) break;
    }
    for (let i = 0; i < 2; ++i) {
      assert.deepEqual(rx.copyPayload(), payload);
      assert.ok(worker.exports.memory.buffer === memory, "receiver memory grew");
    }
  } finally {
    tx.destroy();
    rx.destroy();
  }
  assert.throws(() => tx.renderFrameView(0), /destroyed/);
});

test("rx_worker preserves live fountain on 4K ensure growth unless forceReset", async () => {
  const posted = [];
  let listener = null;
  const origSelf = globalThis.self;
  globalThis.self = {
    location: { href: new URL("./rx_worker.mjs", import.meta.url).href },
    addEventListener(type, fn) { if (type === "message") listener = fn; },
    postMessage(msg) { posted.push(msg); },
  };
  try {
    await import("./rx_worker.mjs?test-ensure=" + Date.now());
    assert.ok(typeof listener === "function");
    const wasmBytes = read("simd128");
    const mod = await loadAirgapWasm(wasmBytes);
    const payload = Uint8Array.from({ length: 131072 }, (_, i) => (i * 53 + (i >>> 5)) & 255);
    const tx = mod.createSender(payload, { filename: "ensure4k.bin" });
    try {
      await listener({ data: { type: "init", wasmBytes, maxW: 1920, maxH: 1080, maxTransferBytes: 262144 } });
      assert.equal(posted.at(-1).type, "ready");
      // Push 1 partial frame so uniqueBlocksCollected > 0 (not complete)
      const f0 = tx.renderFrame(0).slice();
      await listener({ data: { type: "frame", gen: 1, width: 1664, height: 960, buf: f0.buffer, byteOffset: 0, discontinuity: true } });
      const r0 = posted.at(-1);
      assert.equal(r0.type, "frameResult");
      assert.ok(r0.st.uniqueBlocksCollected > 0 && !r0.st.transferComplete);
      const blocksBefore = r0.st.uniqueBlocksCollected;

      // Request 4K ensure without forceReset -> MUST preserve live fountain!
      await listener({ data: { type: "ensure", gen: 1, maxW: 3840, maxH: 2160 } });
      const e1 = posted.at(-1);
      assert.equal(e1.type, "ensured");
      assert.equal(e1.preserved, true);
      assert.equal(e1.capW, 1920);

      // Next frame still accumulates onto preserved blocks
      const f1 = tx.renderFrame(1).slice();
      await listener({ data: { type: "frame", gen: 1, width: 1664, height: 960, buf: f1.buffer, byteOffset: 0 } });
      const r1 = posted.at(-1);
      assert.equal(r1.type, "frameResult");
      assert.ok(r1.st.uniqueBlocksCollected > blocksBefore);

      // Explicit forceReset ensure to 4K -> posts sessionReset before ensured, then grows to 3840x2160
      posted.length = 0;
      await listener({ data: { type: "ensure", gen: 1, maxW: 3840, maxH: 2160, forceReset: true } });
      assert.equal(posted.length, 2);
      assert.equal(posted[0].type, "sessionReset");
      assert.equal(posted[1].type, "ensured");
      assert.equal(posted[1].preserved, false);
      assert.equal(posted[1].capW, 3840);
      assert.equal(posted[1].capH, 2160);
    } finally {
      tx.destroy();
    }
  } finally {
    globalThis.self = origSelf;
  }
});
