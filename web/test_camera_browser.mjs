// SPDX-License-Identifier: BSD-3-Clause
// With Playwright and its Chromium installed: node web/test_camera_browser.mjs [build/wasm]
import assert from "node:assert/strict";
import { existsSync } from "node:fs";
import { readFile } from "node:fs/promises";
import { resolve } from "node:path";
import { chromium } from "playwright";

const dir = resolve(process.argv[2] || "build/wasm");
const browser = await chromium.launch({ args: ["--disable-gpu", "--enable-unsafe-swiftshader"] });
const origin = "http://127.0.0.1:8989";
const portrait = [1080, 1920], landscape = [1920, 1080], small = [720, 1280];
const errors = [];
const relaxedFile = "purrfec_airgap_relaxed_simd128.wasm";
const relaxed = existsSync(resolve(dir, relaxedFile));

async function receiver({ scalar = false, noFrames = false, rejectCopy = false, noRvfc = false, insecure = false } = {}) {
  const page = await browser.newPage({
    viewport: { width: 360, height: 800 }, deviceScaleFactor: 3, isMobile: true,
    userAgent: "Mozilla/5.0 (Linux; Android 15; SM-S931B/DS) Chrome/134.0.0.0 Mobile Safari/537.36",
  });
  page.on("pageerror", error => errors.push(error.message));
  // Serve the real modules entirely from the checkout. No web server or network access.
  await page.route("**/*", async route => {
    const { pathname, origin: host } = new URL(route.request().url());
    if (host !== origin) return route.abort();
    if (pathname.endsWith(".wasm")) {
      const name = pathname.split("/").pop();
      if (name === relaxedFile && relaxed && !scalar) {
        return route.fulfill({ body: await readFile(resolve(dir, name)), contentType: "application/wasm" });
      }
      if (name === "purrfec_airgap_simd128.wasm" && scalar) {
        return route.fulfill({ body: "invalid wasm", contentType: "application/wasm" });
      }
      if (name === "purrfec_airgap_simd128.wasm" || name === "purrfec_airgap_scalar.wasm") {
        return route.fulfill({ body: await readFile(resolve(dir, name)), contentType: "application/wasm" });
      }
    } else if (pathname === "/web/index.html" && relaxed) {
      const html = await readFile(new URL("./index.html", import.meta.url), "utf8");
      return route.fulfill({ body: html.replace("<html ", '<html data-relaxed-simd="true" '),
        contentType: "text/html" });
    } else if (pathname === "/web/rx_worker.mjs") {
      const worker = await readFile(new URL("./rx_worker.mjs", import.meta.url), "utf8");
      const instrument = `
        if (self.VideoFrame) {
          const copy = VideoFrame.prototype.copyTo;
          let last;
          VideoFrame.prototype.copyTo = function (dst, options) {
            self.postMessage({ type: "copy", reused: last === dst });
            last = dst;
            if (${rejectCopy}) return Promise.reject(new Error("copy unsupported"));
            return copy.call(this, dst, options);
          };
        }
      `;
      return route.fulfill({ body: instrument + worker, contentType: "text/javascript" });
    } else if (/^\/(web|bindings\/wasm)\/[\w-]+\.(html|mjs|css)$/.test(pathname)) {
      return route.fulfill({ path: new URL(".." + pathname, import.meta.url).pathname });
    }
    return route.fulfill({ status: 404, body: "" });
  });
  await page.addInitScript(({ noFrames, noRvfc, insecure }) => {
    if (noFrames) window.VideoFrame = undefined;
    const getContext = HTMLCanvasElement.prototype.getContext;
    HTMLCanvasElement.prototype.getContext = function (type, ...rest) {
      if (type.startsWith("webgl")) window.cameraTest.error = "WebGL readback";
      return getContext.call(this, type, ...rest);
    };
    if (noRvfc) HTMLVideoElement.prototype.requestVideoFrameCallback = undefined;
    if (insecure) Object.defineProperty(window, "isSecureContext", { value: false });
    const t = window.cameraTest = { calls: [], applied: [], frames: [], tracks: [], resets: 0, reused: 0, copies: 0, direct: 0 };
    const images = new WeakSet();
    const read = CanvasRenderingContext2D.prototype.getImageData;
    CanvasRenderingContext2D.prototype.getImageData = function (...args) {
      const image = read.call(this, ...args);
      if (this.canvas.id === "rxCanvas") images.add(image.data.buffer);
      return image;
    };
    window.Worker = class extends Worker {
      constructor(...args) {
        super(...args);
        this.addEventListener("message", ({ data }) => {
          if (data.type === "workerError") t.error = data.message;
          if (data.type === "copy") {
            ++t.copies;
            if (data.reused) ++t.reused;
          }
          if (data.type === "frameResult") t.frames.push({
            ...data.camMeta, blocks: data.st.uniqueBlocksCollected,
          });
        });
      }
      postMessage(data, transfer) {
        if (data.type === "init") t.wasm = new URL(data.wasmUrl).pathname.split("/").pop();
        if (data.type === "reset") ++t.resets;
        if (data.type === "frame") {
          const preview = document.querySelector("#rxCanvas");
          const overlay = document.querySelector("#rxOverlay");
          const ctx = preview.getContext("2d");
          if (overlay.width !== preview.width || overlay.height !== preview.height ||
              ctx.imageSmoothingEnabled || !ctx.getContextAttributes().willReadFrequently) {
            t.error = "preview overlay or readback settings";
          }
          if (data.buf) {
            if (!images.has(data.buf) || data.buf !== transfer[0]) t.error = "extra pixel copy";
            ++t.direct;
          }
        }
        super.postMessage(data, transfer);
        if (data.type === "frame" && data.buf?.byteLength) t.error = "frame was cloned";
      }
    };
    const camera = t.source = document.createElement("canvas");
    t.paint = (w, h, seq) => {
      if (camera.width !== w) camera.width = w;
      if (camera.height !== h) camera.height = h;
      const ctx = camera.getContext("2d");
      ctx.fillStyle = "#303030";
      ctx.fillRect(0, 0, w, h);
      if (t.sender) {
        const pixels = t.sender.renderFrame(seq);
        t.pattern.getContext("2d").putImageData(new ImageData(new Uint8ClampedArray(pixels.buffer), 1664, 960), 0, 0);
        const scale = w === 720 ? 0.40625 : w === 1080 ? 0.625 : 1;
        ctx.drawImage(t.pattern, (w - 1664 * scale) / 2, (h - 960 * scale) / 2, 1664 * scale, 960 * scale);
      }
      t.track?.requestFrame();
    };
    t.paint(720, 1280, 0);
    const devices = ["Rear ultrawide", "Rear main 1×", "Front"].map((label, i) =>
      ({ label, deviceId: "lens" + i, kind: "videoinput" }));
    navigator.mediaDevices.enumerateDevices = async () => devices;
    navigator.mediaDevices.getUserMedia = async constraints => {
      t.calls.push(constraints);
      if (t.deny) throw new DOMException("denied", "NotAllowedError");
      if (t.calls.length === 1) throw new DOMException("format", "OverconstrainedError");
      const deviceId = constraints.video.deviceId?.ideal || "lens0";
      if (t.busy && deviceId === "lens0") throw new DOMException("busy", "NotReadableError");
      if (deviceId === "lens1") await new Promise(resolve => setTimeout(resolve, 420));
      const stream = camera.captureStream(0);
      const track = t.track = stream.getVideoTracks()[0];
      t.tracks.push(track);
      track.getSettings = () => ({ deviceId, facingMode: "environment" });
      track.getCapabilities = () => ({ focusMode: ["continuous"], exposureMode: ["continuous"] });
      track.applyConstraints = async options => t.applied.push(options);
      setTimeout(() => t.paint(camera.width, camera.height, 0), 10);
      return stream;
    };
  }, { noFrames, noRvfc, insecure });
  await page.goto(origin + "/web/index.html?fbclid=IwY2x&mode=rx&long=" + "a".repeat(300));
  await page.waitForSelector("#camStartBtn:enabled");
  assert.match(await page.textContent("#wasmBadge"), scalar ? /SCALAR.*WORKER/i : /SIMD128.*WORKER/i);
  assert.equal(await page.evaluate(() => window.cameraTest.wasm), scalar ? "purrfec_airgap_scalar.wasm"
    : relaxed ? relaxedFile : "purrfec_airgap_simd128.wasm");
  return page;
}

async function senderControls() {
  const page = await receiver();
  await page.click("#tabSendBtn");
  await page.setInputFiles("#fileInput", { name: "data.bin", mimeType: "application/octet-stream",
    buffer: Buffer.alloc(8197, 42) });
  await page.click("#txToggleBtn");
  await page.waitForFunction(() => Number(txFrameSeq.textContent) >= 2);
  await page.click("#tabRecvBtn");
  assert.match(await page.textContent("#txToggleBtn"), /Start Optical Fountain/);
  for (const delayed of [false, true]) {
    await page.click("#tabSendBtn");
    await page.evaluate(delay => {
      window.beacon = document.createElement("canvas").captureStream();
      navigator.mediaDevices.getUserMedia = () => delay
        ? new Promise(resolve => { window.grant = () => resolve(beacon); })
        : Promise.resolve(beacon);
    }, delayed);
    await page.click("#txBeaconCamBtn");
    if (!delayed) await page.waitForFunction(() => txBeaconVideo.srcObject !== null);
    await page.click("#tabRecvBtn");
    if (delayed) await page.evaluate(() => grant());
    await page.waitForFunction(() => beacon.getTracks()[0].readyState === "ended");
    assert.ok(await page.evaluate(() => txBeaconVideo.srcObject === null));
  }
  await page.close();
}

async function decode(shapes, options = {}) {
  const page = await receiver(options);
  try {
    await page.evaluate(async ([w, h]) => {
      const t = window.cameraTest;
      const { loadAirgapWasm } = await import("/bindings/wasm/airgap.mjs");
      const mod = await loadAirgapWasm("/web/wasm/purrfec_airgap_scalar.wasm");
      t.payload = Uint8Array.from({ length: 32768 }, (_, i) => (i * 17 + (i >>> 7)) & 255);
      t.sender = mod.createSender(t.payload, { filename: "phone.bin" });
      t.pattern = document.createElement("canvas");
      t.pattern.width = 1664;
      t.pattern.height = 960;
      t.paint(w, h, 0);
    }, shapes[0]);
    await page.click("#camStartBtn");
    const result = await page.evaluate(async shapes => {
      const t = window.cameraTest;
      const link = document.querySelector("#rxDownloadLink");
      const until = performance.now() + 40000;
      let index = 0, seq = 1;
      while (!link.hasAttribute("href") && !t.error && performance.now() < until) {
        await new Promise(resolve => setTimeout(resolve, 100));
        if (link.hasAttribute("href")) break;
        const last = t.frames.at(-1);
        if (index + 1 < shapes.length && last?.vw === shapes[index][0] && last.blocks > 0) ++index;
        t.paint(...shapes[index], seq++);
      }
      return { index, frames: t.frames.slice(0, 30), count: t.frames.length, error: t.error,
        finished: link.hasAttribute("href"),
        resets: t.resets, direct: t.direct, copies: t.copies, reused: t.reused, ended: t.track?.readyState,
        hud: document.querySelector("#rxVfHint").textContent,
        status: document.querySelector("#rxGuidancePill").textContent };
    }, shapes);
    assert.ok(result.finished && !result.error, JSON.stringify(result));
    const [download] = await Promise.all([
      page.waitForEvent("download"),
      page.click("#rxDownloadLink"),
    ]);
    const file = await readFile(await download.path());
    assert.equal(file.length, 32768);
    assert.ok(file.every((x, i) => x === ((i * 17 + (i >>> 7)) & 255)));
    assert.equal(result.index, shapes.length - 1);
    assert.equal(result.resets, 1);
    assert.equal(result.frames[0].cw, shapes[0][0]);
    assert.equal(result.frames[0].ch, shapes[0][1]);
    assert.equal(result.ended, "ended");
    assert.match(result.hud, /SNR.*visible.*cropped.*glared/);
    let next = 0;
    for (const m of result.frames) {
      if (next < shapes.length && m.vw === shapes[next][0] && m.vh === shapes[next][1] && m.blocks) ++next;
    }
    assert.equal(next, shapes.length, "each orientation must produce a decoded result in order");
    for (const m of result.frames) {
      assert.ok(m.cw <= 1920 && m.ch <= 1920 && Math.abs(m.sw / m.cw - m.sh / m.ch) < 1e-8);
    }
    if (options.noFrames || options.rejectCopy) {
      assert.equal(result.copies, options.rejectCopy ? 1 : 0);
      assert.ok(result.direct > 0);
    } else {
      assert.equal(result.direct, 0, JSON.stringify(result));
      assert.ok(result.reused > 0);
    }
    console.log("PASS", shapes, options, "32768 bytes verified,", result.count, "frames,", result.reused, "worker buffer reuses,", result.direct, "ImageData transfers");
  } finally {
    await page.close();
  }
}

async function controls() {
  const page = await receiver();
  await page.click("#camStartBtn");
  await page.waitForSelector("#camPicker:enabled");
  assert.match(await page.textContent("#camPicker"), /main 1×/);
  await page.selectOption("#camPicker", "0");
  await page.waitForFunction(() => localStorage.getItem("airgap.camera") === "lens1");
  await page.click("#camFocusBtn");
  const info = await page.evaluate(() => {
    const t = window.cameraTest;
    Object.defineProperty(document, "hidden", { value: true, configurable: true });
    document.dispatchEvent(new Event("visibilitychange"));
    const paused = !t.track.enabled;
    delete document.hidden;
    document.dispatchEvent(new Event("visibilitychange"));
    return { calls: t.calls, applied: t.applied, resets: t.resets, paused, active: t.track.enabled,
      ended: t.tracks[0].readyState };
  });
  assert.equal(info.calls.length, 3);
  assert.equal(info.calls[1].video.width, undefined);
  assert.equal(info.calls[2].video.deviceId.ideal, "lens1");
  assert.equal(info.ended, "ended");
  assert.equal(info.resets, 1);
  assert.ok(info.paused && info.active);
  assert.equal(info.applied.length, 3);
  await page.evaluate(() => { window.cameraTest.busy = true; });
  await page.selectOption("#camPicker", "1");
  await page.waitForFunction(() => window.cameraTest.tracks.length === 3 &&
    !document.querySelector("#camPicker").disabled);
  assert.equal(await page.inputValue("#camPicker"), "0");
  assert.equal(await page.evaluate(() => window.cameraTest.resets), 1);
  await page.click("#camStopBtn");
  await page.click("#camStartBtn");
  await page.waitForFunction(() => window.cameraTest.tracks.length === 4);
  assert.equal(await page.evaluate(() => window.cameraTest.calls.at(-1).video.deviceId.ideal), "lens1");
  await page.evaluate(() => window.dispatchEvent(new Event("pagehide")));
  assert.ok(await page.evaluate(() => window.cameraTest.tracks.every(t => t.readyState === "ended")));
  await page.evaluate(() => { window.cameraTest.deny = true; });
  await page.click("#camStartBtn");
  await page.waitForSelector("#rxGuidanceBanner.alert");
  assert.match(await page.textContent("#rxGuidanceSub"), /Android app permissions/);
  await page.close();
  const insecure = await receiver({ insecure: true });
  await insecure.click("#camStartBtn");
  assert.match(await insecure.textContent("#rxGuidanceSub"), /HTTPS/);
  assert.equal(await insecure.evaluate(() => window.cameraTest.calls.length), 0);
  await insecure.close();
  console.log("PASS camera fallback, picker, live switch, focus, visibility, cleanup and permission errors");
}

try {
  await senderControls();
  await controls();
  await decode([portrait]);
  await decode([small], { scalar: true, noFrames: true, noRvfc: true });
  await decode([landscape, portrait, landscape]);
  await decode([portrait], { rejectCopy: true });
  assert.deepEqual(errors, []);
} finally {
  await browser.close();
}
