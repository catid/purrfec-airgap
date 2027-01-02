/*
 * purrfec-airgap (AIRGAP_1.0) — Node V8 Bit-Exact SIMD128 == Scalar & Hostile Contract Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

import fs from "node:fs";
import path from "node:path";
import crypto from "node:crypto";
import zlib from "node:zlib";
import { fileURLToPath } from "node:url";
import {
  AIRGAP_ABI_VERSION,
  AIRGAP_DEFAULT_WIDTH,
  AIRGAP_DEFAULT_HEIGHT,
  AIRGAP_MAX_TRANSFER_BYTES,
  MAX_WASM_ALLOC,
  AirgapStatus,
  AirgapDisplayProfile,
  AirgapFlags,
  AirgapBackend,
  AirgapPixelFormat,
  sanitizeManifestFilename,
  loadAirgapWasm,
} from "./airgap.mjs";
import {
  buildInverseDisplayHomography,
  projectViewportOntoDisplay,
  StuckSenderTracker,
  VideoFramePacer,
  computeReceiverGuidance,
} from "../../web/guidance.mjs";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, "../..");
const WASM_DIR = process.argv[2] ? path.resolve(process.argv[2]) : path.join(REPO_ROOT, "build/wasm");

function ensure(cond, msg) {
  if (!cond) {
    throw new Error(`ASSERTION FAILED: ${msg}`);
  }
}

function expectThrows(fn, errType, label) {
  let threw = false;
  try {
    fn();
  } catch (err) {
    threw = true;
    if (errType && !(err instanceof errType)) {
      throw new Error(`${label}: expected ${errType.name}, got ${err?.constructor?.name}: ${err?.message}`);
    }
  }
  ensure(threw, `${label}: expected exception to be thrown`);
}

async function expectRejects(asyncFn, label) {
  let threw = false;
  try {
    await asyncFn();
  } catch (_err) {
    threw = true;
  }
  ensure(threw, `${label}: expected promise rejection`);
}

function verifyHeaderExportsDtsParity() {
  const hdr = fs.readFileSync(path.join(REPO_ROOT, "include/airgap/airgap.h"), "utf8");
  const exp = fs.readFileSync(path.join(REPO_ROOT, "src/airgap.exports"), "utf8");
  const dts = fs.readFileSync(path.join(__dirname, "airgap.d.ts"), "utf8");

  const hdrSyms = [...hdr.matchAll(/AIRGAP_API\s+[^;(]+?\b(airgap_[a-z0-9_]+)\s*\(/gs)].map((m) => m[1]).sort();
  const expSyms = exp
    .split(/\s+/)
    .filter(Boolean)
    .map((s) => s.replace(/^_/, ""))
    .sort();
  ensure(hdrSyms.length === 23, `Expected 23 header symbols, got ${hdrSyms.length}`);
  ensure(JSON.stringify(hdrSyms) === JSON.stringify(expSyms), "Header vs airgap.exports symbol mismatch");

  for (const sym of hdrSyms) {
    ensure(dts.includes(`${sym}(`), `airgap.d.ts missing export declaration for ${sym}`);
  }
}

// Hold a copy across a second frame and a control message. The copy owns
// the reusable buffer until it settles, including on a stale rejection.
async function workerCopies(wasmBytes) {
  const replies = [];
  let onMessage;
  globalThis.self = {
    addEventListener(type, fn) { if (type === "message") onMessage = fn; },
    postMessage(msg) { replies.push(msg); },
  };
  try {
    await import("../../web/rx_worker.mjs");
    const send = data => onMessage({ data });
    await send({ type: "init", wasmBytes, maxTransferBytes: 65536 });
    ensure(replies.pop()?.type === "ready", "worker ready");
    for (const control of ["reset", "ensure"]) {
      let finish, copies = 0, closed = 0;
      const frame = gen => send({
        type: "frame", gen, width: 160, height: 120,
        frame: {
          codedWidth: 160, codedHeight: 120, format: "RGBA",
          copyTo() {
            ++copies;
            return new Promise((resolve, reject) => {
              finish = control === "reset" ? resolve : reject;
            });
          },
          close() { ++closed; },
        },
      });
      const pending = frame(1);
      const overlap = frame(2);
      ensure(copies === 1, "overlapping copy touched shared pixels");
      await overlap;
      await send({ type: control, gen: 3 });
      finish();
      await pending;
      ensure(closed === 2 && replies.length === 3, "released both frames and replied once each");
      ensure(replies[0].type === "frameDropped" && replies[0].gen === 2 &&
             replies[2].type === "frameDropped" && replies[2].gen === 1, "drop generations");
      replies.length = 0;
      await send({ type: "frame", gen: 4, width: 160, height: 120, buf: new ArrayBuffer(160 * 120 * 4) });
      ensure(replies.pop()?.type === "frameResult", "copy lock released");
    }
  } finally {
    delete globalThis.self;
  }
}

async function main() {
  verifyHeaderExportsDtsParity();

  const simdPath = path.join(WASM_DIR, "purrfec_airgap_simd128.wasm");
  await workerCopies(fs.readFileSync(simdPath));
  const scalPath = path.join(WASM_DIR, "purrfec_airgap_scalar.wasm");
  const simdBytes = fs.readFileSync(simdPath);
  const scalBytes = fs.readFileSync(scalPath);

  const simdBrotli = zlib.brotliCompressSync(simdBytes);
  const scalBrotli = zlib.brotliCompressSync(scalBytes);
  console.log(
    `Loaded WASM modules: simd128=${simdBytes.byteLength} B (${(simdBytes.byteLength / 1024).toFixed(1)} KiB raw, ` +
    `${(simdBrotli.byteLength / 1024).toFixed(1)} KiB brotli), ` +
    `scalar=${scalBytes.byteLength} B (${(scalBytes.byteLength / 1024).toFixed(1)} KiB raw, ` +
    `${(scalBrotli.byteLength / 1024).toFixed(1)} KiB brotli)`
  );
  ensure(
    simdBrotli.byteLength <= 220 * 1024 && simdBytes.byteLength <= 850 * 1024 &&
    scalBrotli.byteLength <= 180 * 1024 && scalBytes.byteLength <= 650 * 1024,
    `Pure-Continuous WASM size regression (simd128=${simdBytes.byteLength} B / ${simdBrotli.byteLength} B brotli, scalar=${scalBytes.byteLength} B / ${scalBrotli.byteLength} B brotli)!`
  );

  const modSimd = await loadAirgapWasm(simdBytes);
  const modScal = await loadAirgapWasm(scalBytes);

  ensure(AIRGAP_ABI_VERSION === 1, "AIRGAP_ABI_VERSION != 1");
  ensure(AIRGAP_MAX_TRANSFER_BYTES === 33554432, "AIRGAP_MAX_TRANSFER_BYTES != 32 MiB");
  ensure(modSimd.abiVersion() === AIRGAP_ABI_VERSION, "SIMD ABI version mismatch");
  ensure(modScal.abiVersion() === AIRGAP_ABI_VERSION, "Scalar ABI version mismatch");
  ensure(modSimd.versionString() === "1.1.0", `Version string mismatch: ${modSimd.versionString()}`);
  ensure(modScal.versionString() === "1.1.0", `Scalar version string mismatch: ${modScal.versionString()}`);
  ensure(modSimd.activeBackend(AirgapBackend.AUTO) === AirgapBackend.WASM_SIMD128, "Expected WASM_SIMD128 active");
  ensure(modScal.activeBackend(AirgapBackend.AUTO) === AirgapBackend.SCALAR, "Expected SCALAR active");
  ensure(modSimd.backendAvailable(AirgapBackend.WASM_SIMD128) === true, "Expected SIMD128 available");
  ensure(modScal.backendAvailable(AirgapBackend.WASM_SIMD128) === false, "Expected SIMD128 unavailable on scalar");

  // 1. Hostile WASM Contract Suite (bounds, types, HTTP resp.ok, UAF post-destroy/free, filename sanitization)
  if (typeof Response !== "undefined") {
    const badResp = new Response("not found", { status: 404, statusText: "Not Found" });
    await expectRejects(() => loadAirgapWasm(badResp), "loadAirgapWasm HTTP 404 rejection");
  }
  await expectRejects(() => loadAirgapWasm(12345), "loadAirgapWasm invalid source");

  expectThrows(() => modSimd.renderBeacon(null, 640, 320), TypeError, "renderBeacon null state");
  expectThrows(() => modSimd.renderBeacon({ rxLocked: true, ackDone: false, sha256Tag: 0 }, 100, 80), RangeError, "renderBeacon tiny dims");
  expectThrows(() => modSimd.renderBeacon({ rxLocked: true, ackDone: false, sha256Tag: 70000 }, 640, 320), RangeError, "renderBeacon tag > 65535");
  expectThrows(() => modSimd.createSender("bad"), TypeError, "createSender non-Uint8Array");
  expectThrows(() => modSimd.createSender(new Uint8Array(16), { displayProfile: 2 }), RangeError, "invalid displayProfile=2");
  expectThrows(() => modSimd.createSender(new Uint8Array(16), { displayProfile: -1 }), RangeError, "negative displayProfile");
  expectThrows(() => modSimd.createSender(new Uint8Array(16), { sessionSeed: NaN }), RangeError, "NaN sessionSeed");
  expectThrows(
    () => modSimd.createReceiver({ maxTransferBytes: MAX_WASM_ALLOC + 100 }),
    RangeError,
    "createReceiver > MAX_WASM_ALLOC"
  );

  // Exercise descriptor placement before and after framebuffer growth.
  for (const mod of [modScal, modSimd]) {
    const sample = Uint8Array.of(0x12, 0x25, 0x48);
    const tx = mod.createSender(sample);
    const rx = mod.createReceiver({ maxTransferBytes: 4096 });
    try {
      for (const format of Object.values(AirgapPixelFormat)) {
        rx.reset();
        const im = tx.renderFrame(0, null, format);
        const st = rx.pushFrame(im, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT, format, 0, true);
        ensure(st.status === AirgapStatus.COMPLETE && st.manifestReady, "format " + format);
        ensure(Number.isInteger(st.guidanceFlags), "guidance flags");
        const received = rx.copyPayload();
        ensure(received.length === sample.length && received.every((x,i) => x === sample[i]), "round trip");
      }
    } finally { rx.destroy(); tx.destroy(); }
  }

  // Filename sanitization (JS & C99 on-wire defense-in-depth)
  ensure(sanitizeManifestFilename("../../../etc/passwd") === "passwd", "path traversal strip failed");
  ensure(sanitizeManifestFilename("C:\\Windows\\System32\\cmd.exe") === "cmd.exe", "Windows path strip failed");
  ensure(sanitizeManifestFilename("..") === "" && sanitizeManifestFilename(".") === "", "dot traversal rejection failed");
  ensure(sanitizeManifestFilename("\x1b[31mpwn\x1b[0m.bin") === "pwn.bin", "ANSI CSI strip failed");
  ensure(sanitizeManifestFilename("a`rm -rf`;$x.txt") === "arm -rfx.txt", "shell metacharacter strip failed");

  // Post-destroy() / free() UAF throws on every method & getter
  {
    const s = modSimd.createSender(new Uint8Array([1, 2, 3]), {
      filename: "../evil/uaf.bin",
      flags: AirgapFlags.ENABLE_BEACON_RX,
      maxCameraWidth: 640,
      maxCameraHeight: 320,
    });
    ensure(!s.isDestroyed && s.width === AIRGAP_DEFAULT_WIDTH && s.height === AIRGAP_DEFAULT_HEIGHT, "live sender");
    ensure(s.manifest().filename === "uaf.bin", `Expected sanitized 'uaf.bin', got '${s.manifest().filename}'`);
    expectThrows(() => s.renderFrame(-1), RangeError, "negative frameSeq");
    expectThrows(() => s.renderFrame(0, new Uint8Array(16)), RangeError, "undersized outBuffer");
    expectThrows(() => s.renderFrame(0, "not-u8"), TypeError, "invalid outBuffer type");
    expectThrows(() => s.pushBeacon("bad", 640, 320), TypeError, "invalid beacon buffer");
    s.free();
    ensure(s.isDestroyed, "sender marked destroyed");
    s.destroy();
    expectThrows(() => s.width, Error, "UAF sender.width");
    expectThrows(() => s.height, Error, "UAF sender.height");
    expectThrows(() => s.manifest(), Error, "UAF sender.manifest()");
    expectThrows(() => s.renderFrame(0), Error, "UAF sender.renderFrame()");
    expectThrows(() => s.pushBeacon(new Uint8Array(640 * 320 * 4), 640, 320), Error, "UAF sender.pushBeacon()");

    const r = modSimd.createReceiver({ maxTransferBytes: 65536 });
    expectThrows(() => r.pushFrame("bad", 1664, 960), TypeError, "non-Uint8Array frame");
    expectThrows(() => r.pushFrame(new Uint8Array(100), 1664, 960), RangeError, "undersized frame");
    r.destroy();
    ensure(r.isDestroyed, "receiver marked destroyed");
    r.free();
    expectThrows(() => r.reset(), Error, "UAF receiver.reset()");
    expectThrows(() => r.pushFrame(new Uint8Array(1664 * 960 * 4), 1664, 960), Error, "UAF receiver.pushFrame()");
    expectThrows(() => r.feedback(), Error, "UAF receiver.feedback()");
    expectThrows(() => r.manifest(), Error, "UAF receiver.manifest()");
    expectThrows(() => r.copyPayload(), Error, "UAF receiver.copyPayload()");
  }

  const fbSimd = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4);
  const fbScal = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4);

  // 2. Bit-Exact SIMD128 == Scalar Across Both Display Profiles (Universal & Fast IPS/OLED) + Clean & 50/50 Straddle!
  for (const dp of [AirgapDisplayProfile.UNIVERSAL, AirgapDisplayProfile.FAST_IPS_OLED]) {
    const dpName = dp === AirgapDisplayProfile.UNIVERSAL ? "Universal(28B)" : "FastIPS(32B)";
    for (const straddle of [0, 1]) {
      const bytes = straddle === 0 ? 54000 : 20480;
      const payload = new Uint8Array(crypto.randomBytes(bytes));
      const txSimd = modSimd.createSender(payload, { displayProfile: dp, filename: "../../photo.jpg" });
      const txScal = modScal.createSender(payload, { displayProfile: dp, filename: "../../photo.jpg" });
      // Unconfigured receivers MUST auto-detect displayProfile over the air via Boot142 marker4!
      const rxSimd = modSimd.createReceiver({ maxTransferBytes: 131072 });
      const rxScal = modScal.createReceiver({ maxTransferBytes: 131072 });

      const prevSimd = new Uint8Array(fbSimd.byteLength);
      const prevScal = new Uint8Array(fbScal.byteLength);
      const blendSimd = new Uint8Array(fbSimd.byteLength);
      const blendScal = new Uint8Array(fbScal.byteLength);

      try {
        let doneSimd = false;
        let doneScal = false;
        if (straddle === 1) {
          txSimd.renderFrame(0, prevSimd, AirgapPixelFormat.RGBA32);
          txScal.renderFrame(0, prevScal, AirgapPixelFormat.RGBA32);
          ensure(Buffer.compare(prevSimd, prevScal) === 0, `${dpName} frame 0 SIMD128 != Scalar`);
        }

        for (let pair = 0; pair < 24 && (!doneSimd || !doneScal); pair++) {
          let inSimd = fbSimd;
          let inScal = fbScal;
          if (straddle === 0) {
            txSimd.renderFrame(pair, fbSimd, AirgapPixelFormat.RGBA32);
            txScal.renderFrame(pair, fbScal, AirgapPixelFormat.RGBA32);
            ensure(Buffer.compare(fbSimd, fbScal) === 0, `${dpName} frame ${pair} SIMD128 != Scalar`);
          } else {
            const fOdd = pair * 2 + 1;
            const fNextEven = pair * 2 + 2;
            txSimd.renderFrame(fOdd, prevSimd, AirgapPixelFormat.RGBA32);
            txScal.renderFrame(fOdd, prevScal, AirgapPixelFormat.RGBA32);
            txSimd.renderFrame(fNextEven, fbSimd, AirgapPixelFormat.RGBA32);
            txScal.renderFrame(fNextEven, fbScal, AirgapPixelFormat.RGBA32);
            ensure(Buffer.compare(prevSimd, prevScal) === 0, `${dpName} odd ${fOdd} SIMD128 != Scalar`);
            ensure(Buffer.compare(fbSimd, fbScal) === 0, `${dpName} even ${fNextEven} SIMD128 != Scalar`);
            for (let i = 0; i < blendSimd.byteLength; i++) {
              blendSimd[i] = (prevSimd[i] + fbSimd[i] + 1) >> 1;
              blendScal[i] = (prevScal[i] + fbScal[i] + 1) >> 1;
            }
            inSimd = blendSimd;
            inScal = blendScal;
          }

          const stSimd = rxSimd.pushFrame(inSimd, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
          const stScal = rxScal.pushFrame(inScal, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
          ensure(stSimd.status === stScal.status, `${dpName}(s=${straddle}): status mismatch at ${pair}`);
          ensure(stSimd.unitsDecodedThisFrame === stScal.unitsDecodedThisFrame,
                 `${dpName}(s=${straddle}): decoded unit count mismatch (${stSimd.unitsDecodedThisFrame} vs ${stScal.unitsDecodedThisFrame})`);
          ensure(stSimd.detectedDisplayProfile === dp,
                 `${dpName}(s=${straddle}): auto-detected displayProfile mismatch (${stSimd.detectedDisplayProfile} != ${dp})`);
          if (stSimd.status === AirgapStatus.COMPLETE) doneSimd = true;
          if (stScal.status === AirgapStatus.COMPLETE) doneScal = true;
        }

        ensure(doneSimd && doneScal, `${dpName}(straddle=${straddle}) failed to complete`);
        const dSimd = rxSimd.diagnostics();
        const dScal = rxScal.diagnostics();
        ensure(dSimd.framesLocked > 0 && dSimd.cornerMask === 0x3ff && dSimd.activeResampleGrid === 64,
               `Unexpected diagnostics: ${JSON.stringify(dSimd)}`);
        ensure(JSON.stringify(dSimd.levelDecodedTotal) === JSON.stringify(dScal.levelDecodedTotal),
               `${dpName} diagnostics SIMD128 != Scalar`);
        ensure(rxSimd.manifest().filename === "photo.jpg" && rxSimd.manifest().displayProfile === dp,
               `Manifest mismatch: ${JSON.stringify(rxSimd.manifest())}`);
        ensure(Buffer.compare(rxSimd.copyPayload(), payload) === 0, `${dpName} SIMD128 payload mismatch`);
        ensure(Buffer.compare(rxScal.copyPayload(), payload) === 0, `${dpName} Scalar payload mismatch`);
        console.log(`  WASM E2E ${dpName} straddle=${straddle} (${bytes} B): SIMD128 == Scalar BIT-EXACT PASS`);
      } finally {
        txSimd.destroy();
        txScal.destroy();
        rxSimd.destroy();
        rxScal.destroy();
      }
    }
  }

  // 3. Bit-Exact Two-Laptop Self-Contained Dual-Bullseye + SipHash-2-4 Return Beacon Handshake
  {
    const payload = new Uint8Array(crypto.randomBytes(40960));
    const sOpts = {
      displayProfile: AirgapDisplayProfile.FAST_IPS_OLED,
      flags: AirgapFlags.ENABLE_BEACON_RX,
      maxCameraWidth: 640,
      maxCameraHeight: 320,
      filename: "duplex.bin",
    };
    const txSimd = modSimd.createSender(payload, sOpts);
    const txScal = modScal.createSender(payload, sOpts);
    const rxSimd = modSimd.createReceiver({ maxTransferBytes: 131072 });
    const rxScal = modScal.createReceiver({ maxTransferBytes: 131072 });

    const bcnSimd = new Uint8Array(640 * 320 * 4);
    const bcnScal = new Uint8Array(640 * 320 * 4);

    try {
      let autoStopped = false;
      for (let f = 0; f < 16 && !autoStopped; f++) {
        txSimd.renderFrame(f, fbSimd, AirgapPixelFormat.RGBA32);
        txScal.renderFrame(f, fbScal, AirgapPixelFormat.RGBA32);
        ensure(Buffer.compare(fbSimd, fbScal) === 0, `Duplex frame ${f} SIMD128 != Scalar`);

        const stS = rxSimd.pushFrame(fbSimd, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        const stC = rxScal.pushFrame(fbScal, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        ensure(stS.status === stC.status, `Duplex rx mismatch at f=${f}`);

        const bStateS = rxSimd.feedback();
        const bStateC = rxScal.feedback();
        ensure(bStateS.sha256Tag === bStateC.sha256Tag && bStateS.ackDone === bStateC.ackDone,
               `Duplex feedback mismatch at f=${f}`);

        modSimd.renderBeacon(bStateS, 640, 320, bcnSimd, AirgapPixelFormat.RGBA32);
        modScal.renderBeacon(bStateC, 640, 320, bcnScal, AirgapPixelFormat.RGBA32);
        ensure(Buffer.compare(bcnSimd, bcnScal) === 0, `Beacon RGBA SIMD128 != Scalar at f=${f}`);

        const fbResS = txSimd.pushBeacon(bcnSimd, 640, 320, AirgapPixelFormat.RGBA32);
        const fbResC = txScal.pushBeacon(bcnScal, 640, 320, AirgapPixelFormat.RGBA32);
        ensure(JSON.stringify(fbResS) === JSON.stringify(fbResC), `pushBeacon result SIMD128 != Scalar at f=${f}`);
        ensure(fbResS.beaconDetected && fbResS.peerRxLocked, `Expected locked return beacon detected at f=${f}`);

        if (fbResS.transferComplete) autoStopped = true;
      }

      ensure(autoStopped, "Expected WASM duplex handshake to auto-stop on verified SipHash-2-4 + SHA-256 ACK");
      ensure(Buffer.compare(rxSimd.copyPayload(), payload) === 0, "Duplex payload mismatch");
      console.log("  WASM Duplex 2-Laptop Dual-Bullseye SipHash-2-4 Beacon Handshake (64 KiB): SIMD128 == Scalar BIT-EXACT PASS");
    } finally {
      txSimd.destroy();
      txScal.destroy();
      rxSimd.destroy();
      rxScal.destroy();
    }
  }

  // 4. Detached-Buffer Growth Safety, 32 MiB Boundary, Round-6 Overlap/Subarray Guards & frameSeq=600 Cold-Join
  {
    const modFresh = await loadAirgapWasm(simdBytes);
    const wasmPtr = modFresh.exports.malloc(8192) >>> 0;
    ensure(wasmPtr !== 0, "malloc(8192) inside fresh WASM memory");
    let txWasm = null;
    let txBig = null;
    let txScal = null;
    let rxSimd = null;
    let rxScal = null;
    try {
      const jsPayload = new Uint8Array(crypto.randomBytes(6144));
      new Uint8Array(modFresh.exports.memory.buffer, wasmPtr, 6144).set(jsPayload);

      // byteOffset === 0 / stack-overlapping outBuffer MUST throw RangeError!
      const padPtr = modFresh.exports.malloc(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4) >>> 0;
      const txTmp = modFresh.createSender(jsPayload, { filename: "stack.bin" });
      const badStackOut = new Uint8Array(modFresh.exports.memory.buffer, 0, AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4);
      expectThrows(() => txTmp.renderFrame(0, badStackOut), RangeError, "byteOffset === 0 stack overlap outBuffer");
      txTmp.destroy();
      modFresh.exports.free(padPtr);

      // Allocate a 4 MiB WASM-backed payload view inside fresh memory so createSender triggers memory.grow()!
      const bigPtr = modFresh.exports.malloc(4 * 1024 * 1024) >>> 0;
      ensure(bigPtr !== 0, "malloc(4 MiB) inside fresh WASM memory");
      const prevBuf = modFresh.exports.memory.buffer;
      const bigWasmView = new Uint8Array(prevBuf, bigPtr, 4 * 1024 * 1024);
      bigWasmView[0] = 0xaa;
      bigWasmView[4 * 1024 * 1024 - 1] = 0x55;
      txBig = modFresh.createSender(bigWasmView, { filename: "big4m.bin" });
      ensure(modFresh.exports.memory.buffer !== prevBuf && bigWasmView.byteLength === 0,
             "Expected createSender(4 MiB WASM view) to trigger memory.grow() and detach bigWasmView");
      ensure(txBig.manifest().fileBytes === 4 * 1024 * 1024, "4 MiB detached-view manifest mismatch");
      txBig.destroy();
      txBig = null;
      modFresh.exports.free(bigPtr);

      const freshWasmPayload = new Uint8Array(modFresh.exports.memory.buffer, wasmPtr, 6144);
      txWasm = modFresh.createSender(freshWasmPayload, { maxTransferBytes: 131072, filename: "grow.bin" });
      txScal = modScal.createSender(jsPayload, { maxTransferBytes: 131072, filename: "grow.bin" });
      ensure(txWasm.manifest().sha256Hex === txScal.manifest().sha256Hex,
             "WASM-backed createSender manifest SHA-256 mismatch after memory.grow()!");

      // Cold-join starting at frameSeq = 600
      rxSimd = modSimd.createReceiver({ maxTransferBytes: 131072 });
      rxScal = modScal.createReceiver({ maxTransferBytes: 131072 });
      let doneS = false;
      let doneC = false;
      for (let f = 600; f < 616 && (!doneS || !doneC); f++) {
        txWasm.renderFrame(f, fbSimd, AirgapPixelFormat.RGBA32);
        txScal.renderFrame(f, fbScal, AirgapPixelFormat.RGBA32);
        ensure(Buffer.compare(fbSimd, fbScal) === 0, `Cold-join frame ${f} SIMD128 != Scalar`);
        const stS = rxSimd.pushFrame(fbSimd, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        const stC = rxScal.pushFrame(fbScal, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        if (stS.status === AirgapStatus.COMPLETE) doneS = true;
        if (stC.status === AirgapStatus.COMPLETE) doneC = true;
      }
      ensure(doneS && doneC, "Cold-join at frameSeq=600 failed to complete");
      ensure(Buffer.compare(rxSimd.copyPayload(), jsPayload) === 0, "Cold-join payload mismatch");
    } finally {
      if (txWasm) txWasm.destroy();
      if (txScal) txScal.destroy();
      if (rxSimd) rxSimd.destroy();
      if (rxScal) rxScal.destroy();
      modFresh.exports.free(wasmPtr);
    }

    // Full 32 MiB (33,554,432 B) createSender boundary + Round-6 bad-number & detached-buffer guards
    const full32M = new Uint8Array(33554432);
    full32M[0] = 0x42;
    full32M[33554431] = 0x99;
    const s32 = modSimd.createSender(full32M, { filename: "32mib.bin" });
    try {
      ensure(s32.manifest().fileBytes === 33554432, "32 MiB manifest fileBytes mismatch");
    } finally {
      s32.destroy();
    }

    const tinyPay = new Uint8Array([1, 2, 3, 4]);
    const rxB = modSimd.createReceiver({ maxCameraWidth: 640, maxCameraHeight: 360, maxTransferBytes: 16384 });
    const txB = modSimd.createSender(tinyPay, { flags: AirgapFlags.ENABLE_BEACON_RX, maxCameraWidth: 640, maxCameraHeight: 360 });
    try {
      const bigBuf = new Uint8Array(9000 * 120 * 4);
      for (const badNum of [NaN, Infinity, -Infinity, -1, 1.5, 0x100000000]) {
        expectThrows(() => txB.renderFrame(badNum), RangeError, `renderFrame(${badNum})`);
        expectThrows(() => rxB.pushFrame(bigBuf, badNum, 240), RangeError, `pushFrame w=${badNum}`);
        expectThrows(() => rxB.pushFrame(bigBuf, 320, badNum), RangeError, `pushFrame h=${badNum}`);
        expectThrows(() => rxB.pushFrame(bigBuf, 320, 240, AirgapPixelFormat.RGBA32, badNum), RangeError, `pushFrame stride=${badNum}`);
        expectThrows(() => txB.pushBeacon(bigBuf, badNum, 240), RangeError, `pushBeacon w=${badNum}`);
      }
      expectThrows(() => rxB.pushFrame(bigBuf, 9000, 120), RangeError, "pushFrame width > 8192");
      expectThrows(() => txB.pushBeacon(bigBuf, 9000, 120), RangeError, "pushBeacon width > 8192");
      expectThrows(() => rxB.pushFrame(bigBuf, 320, 240, AirgapPixelFormat.RGBA32, 320 * 4 - 1), RangeError, "tight strideBytes");
      expectThrows(() => txB.pushBeacon(bigBuf, 320, 240, AirgapPixelFormat.RGBA32, 320 * 4 - 1), RangeError, "beacon tight strideBytes");

      const detAb = new ArrayBuffer(64);
      const detU8 = new Uint8Array(detAb);
      structuredClone(detAb, { transfer: [detAb] });
      expectThrows(() => modSimd.createSender(detU8), TypeError, "createSender detached view");
      expectThrows(() => rxB.pushFrame(detU8, 160, 120), TypeError, "pushFrame detached view");
    } finally {
      rxB.destroy();
      txB.destroy();
    }
    console.log("  WASM Detached-Buffer Growth Safety, Round-6 Overlap/NaN Guards, 32 MiB & frameSeq=600 Cold-Join: PASS");
  }

  // 5. V8 WASM SIMD128 1080x768 Continuous Latency Gate (<= 2.60 ms/frame) & frameSeq=65536 Rollover Parity
  {
    const camW = 1080, camH = 768;
    const dw = 796, dh = 460, x0 = 142, y0 = 154; // ~30.6 px/tile mobile viewport
    const payload = new Uint8Array(crypto.randomBytes(40960));
    const tx = modSimd.createSender(payload, { filename: "lat.bin" });
    const rxSimd = modSimd.createReceiver({ maxCameraWidth: camW, maxCameraHeight: camH, maxTransferBytes: 131072 });
    const rxScal = modScal.createReceiver({ maxCameraWidth: camW, maxCameraHeight: camH, maxTransferBytes: 131072 });
    try {
      const disp = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4);
      const camFrames = [];
      for (let f = 0; f < 16; f++) {
        tx.renderFrame(65530 + f, disp, AirgapPixelFormat.RGBA32);
        const cam = new Uint8Array(camW * camH * 4);
        cam.fill(20);
        for (let cy = 0; cy < camH; cy++) {
          for (let cx = 0; cx < camW; cx++) {
            cam[(cy * camW + cx) * 4 + 3] = 255;
          }
        }
        for (let dy = 0; dy < dh; dy++) {
          const sy0 = Math.floor((dy * AIRGAP_DEFAULT_HEIGHT) / dh);
          const sy1 = Math.max(sy0 + 1, Math.min(AIRGAP_DEFAULT_HEIGHT, Math.ceil(((dy + 1) * AIRGAP_DEFAULT_HEIGHT) / dh)));
          for (let dx = 0; dx < dw; dx++) {
            const sx0 = Math.floor((dx * AIRGAP_DEFAULT_WIDTH) / dw);
            const sx1 = Math.max(sx0 + 1, Math.min(AIRGAP_DEFAULT_WIDTH, Math.ceil(((dx + 1) * AIRGAP_DEFAULT_WIDTH) / dw)));
            let sr = 0, sg = 0, sb = 0, cnt = 0;
            for (let sy = sy0; sy < sy1; sy++) {
              for (let sx = sx0; sx < sx1; sx++) {
                const si = (sy * AIRGAP_DEFAULT_WIDTH + sx) * 4;
                sr += disp[si]; sg += disp[si + 1]; sb += disp[si + 2];
                cnt++;
              }
            }
            const di = ((y0 + dy) * camW + (x0 + dx)) * 4;
            cam[di] = Math.round(sr / cnt);
            cam[di + 1] = Math.round(sg / cnt);
            cam[di + 2] = Math.round(sb / cnt);
            cam[di + 3] = 255;
          }
        }
        camFrames.push(cam);
      }

      // Warm V8 TurboFan JIT
      for (let w = 0; w < 2; w++) {
        const rxWarm = modSimd.createReceiver({ maxCameraWidth: camW, maxCameraHeight: camH, maxTransferBytes: 131072 });
        for (let i = 0; i < 8; i++) rxWarm.pushFrame(camFrames[i], camW, camH);
        rxWarm.destroy();
      }

      const times = [];
      const simdLog = [];
      let doneS = false, doneC = false;
      for (let i = 0; i < camFrames.length; i++) {
        const t0 = performance.now();
        const stS = rxSimd.pushFrame(camFrames[i], camW, camH);
        times.push(performance.now() - t0);
        simdLog.push(stS);
        if (stS.status === AirgapStatus.COMPLETE) { doneS = true; break; }
      }
      for (let i = 0; i < simdLog.length; i++) {
        const stC = rxScal.pushFrame(camFrames[i], camW, camH);
        const stS = simdLog[i];
        ensure(stS.status === stC.status && stS.unitsDecodedThisFrame === stC.unitsDecodedThisFrame,
               `1080x768 SIMD128 != Scalar parity mismatch at frameSeq=${65530 + i}`);
        if (stC.status === AirgapStatus.COMPLETE) doneC = true;
      }
      ensure(doneS && doneC, "1080x768 frameSeq=65534.. rollover failed to complete");
      ensure(Buffer.compare(rxSimd.copyPayload(), payload) === 0, "1080x768 payload mismatch");
      const steady = times.length > 1 ? times.slice(1) : times;
      const steadyMeanMs = steady.reduce((a, b) => a + b, 0) / steady.length;
      ensure(steadyMeanMs <= 2.60, `WASM SIMD128 1080x768 steady latency ${steadyMeanMs.toFixed(2)} ms exceeded 2.60 ms budget`);
      console.log(`  WASM SIMD128 1080x768 Continuous Latency (${steadyMeanMs.toFixed(2)} ms/frame <= 2.60 ms) & frameSeq=65536 Rollover: PASS`);
    } finally {
      tx.destroy();
      rxSimd.destroy();
      rxScal.destroy();
    }
  }

  // 6. Upper-Left Close-Up -> Full-Screen Pull-Back + 18 FPS + Live-iPhone 1080x952 (DN 79..247, alpha=0.342) >=95% Lock & Shell SNR Parity
  {
    const camW = 1080, camH = 952;
    const payload = new Uint8Array(crypto.randomBytes(36864));
    const tx = modSimd.createSender(payload, { filename: "iphone.bin" });
    const rxSimd = modSimd.createReceiver({ maxCameraWidth: 1280, maxCameraHeight: 960, maxTransferBytes: 65536 });
    const rxScal = modScal.createReceiver({ maxCameraWidth: 1280, maxCameraHeight: 960, maxTransferBytes: 65536 });
    try {
      const f0 = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4);
      const f1 = new Uint8Array(f0.byteLength);
      const fb = new Uint8Array(f0.byteLength);
      const cam = new Uint8Array(camW * camH * 4);

      const renderSubRectToCam = (src, sx0, sy0, sw, sh, dst, dw, dh, ox, oy, rw, rh) => {
        dst.fill(32);
        for (let i = 3; i < dw * dh * 4; i += 4) dst[i] = 255;
        for (let dy = 0; dy < rh; dy++) {
          const py0 = Math.max(0, Math.floor(sy0 + (dy * sh) / rh));
          const py1 = Math.max(py0 + 1, Math.min(AIRGAP_DEFAULT_HEIGHT, Math.ceil(sy0 + ((dy + 1) * sh) / rh)));
          for (let dx = 0; dx < rw; dx++) {
            const px0 = Math.max(0, Math.floor(sx0 + (dx * sw) / rw));
            const px1 = Math.max(px0 + 1, Math.min(AIRGAP_DEFAULT_WIDTH, Math.ceil(sx0 + ((dx + 1) * sw) / rw)));
            let sr = 0, sg = 0, sb = 0, cnt = 0;
            for (let py = py0; py < py1; py++) {
              for (let px = px0; px < px1; px++) {
                const si = (py * AIRGAP_DEFAULT_WIDTH + px) * 4;
                sr += src[si]; sg += src[si + 1]; sb += src[si + 2];
                cnt++;
              }
            }
            const di = ((oy + dy) * dw + (ox + dx)) * 4;
            dst[di] = Math.round(sr / cnt);
            dst[di + 1] = Math.round(sg / cnt);
            dst[di + 2] = Math.round(sb / cnt);
            dst[di + 3] = 255;
          }
        }
      };

      let lockedFull = 0, totalFull = 0, sawCloseup = false;
      let doneS = false, doneC = false;
      for (let cap = 0; cap < 48 && (!doneS || !doneC); cap++) {
        const bf = 4088 + Math.floor(cap * 3.315);
        tx.renderFrame(bf, f0, AirgapPixelFormat.RGBA32);
        tx.renderFrame(bf + 1, f1, AirgapPixelFormat.RGBA32);
        for (let i = 0; i < f0.byteLength; i += 4) {
          for (let c = 0; c < 3; c++) {
            const v = (1.0 - 0.342) * f0[i + c] + 0.342 * f1[i + c];
            fb[i + c] = Math.max(0, Math.min(255, Math.round(79.0 + (v / 255.0) * (247.0 - 79.0))));
          }
          fb[i + 3] = 255;
        }

        if (cap < 3) {
          renderSubRectToCam(fb, 0, 0, 560, 490, cam, camW, camH, 0, 0, camW, camH);
        } else if (cap < 7) {
          const t = (cap - 2) / 4.0;
          const sw = 560 + t * (1664 - 560);
          const sh = 490 + t * (960 - 490);
          if (t < 0.99) {
            renderSubRectToCam(fb, 0, 0, sw, sh, cam, camW, camH, 0, 0, camW, camH);
          } else {
            renderSubRectToCam(fb, 0, 0, 1664, 960, cam, camW, camH, 68, 203, 944, 545);
          }
        } else {
          renderSubRectToCam(fb, 0, 0, 1664, 960, cam, camW, camH, 68, 203, 944, 545);
        }

        const stS = rxSimd.pushFrame(cam, camW, camH);
        const stC = rxScal.pushFrame(cam, camW, camH);
        ensure(stS.status === stC.status && stS.anchorsDetected === stC.anchorsDetected &&
               stS.unitsDecodedThisFrame === stC.unitsDecodedThisFrame,
               `Zoom-out/18FPS SIMD128 != Scalar mismatch at cap=${cap}`);
        const dgS = rxSimd.diagnostics();
        if (cap < 3 && dgS.tilesCropped > 150) sawCloseup = true;
        if (cap >= 7) {
          totalFull++;
          if (stS.anchorsDetected >= 85) lockedFull++;
        }
        if (stS.status === AirgapStatus.COMPLETE) doneS = true;
        if (stC.status === AirgapStatus.COMPLETE) doneC = true;
      }
      ensure(doneS && doneC, "Upper-left zoom-out + 18 FPS + live-iPhone 1080x952 failed to complete");
      ensure(sawCloseup, "Expected upper-left close-up partial crop detection");
      const lockPct = totalFull > 0 ? (100.0 * lockedFull) / totalFull : 100.0;
      ensure(lockPct >= 95.0, `Live-iPhone 1080x952 lock rate ${lockPct.toFixed(1)}% < 95.0%`);
      const dg = rxSimd.diagnostics();
      ensure(dg.levelSnrDb[0] > dg.levelSnrDb[2] && dg.levelSnrDb[2] > dg.levelSnrDb[3] &&
             dg.levelSnrDb[3] > 0.5 && dg.levelSnrDb[4] === 0,
             `Expected distinct per-shell SNRs [Sm1>S0>S1>0, S2==0], got ${JSON.stringify(dg.levelSnrDb)}`);
      ensure(Buffer.compare(rxSimd.copyPayload(), payload) === 0, "Zoom-out payload SHA-256 mismatch");
      console.log(`  WASM Upper-Left->Full Zoom-Out, 18 FPS & 1080x952 Live-iPhone Lock (${lockPct.toFixed(1)}% >= 95%): SIMD128 == Scalar BIT-EXACT PASS`);
    } finally {
      tx.destroy();
      rxSimd.destroy();
      rxScal.destroy();
    }
  }

  // 7. Zero-Option Default (1.1 MiB > 1 MiB Cap) & Premature / Foreign-Tag DONE Beacon Rejection Gate
  {
    const bigBytes = 1100000;
    const bigPayload = new Uint8Array(bigBytes);
    for (let i = 0; i < bigBytes; i++) bigPayload[i] = (i * 73 + (i >>> 10) * 19 + 7) & 0xff;

    const txDef = modSimd.createSender(bigPayload);
    const rxDef = modSimd.createReceiver();
    try {
      ensure(txDef.manifest().displayProfile === AirgapDisplayProfile.UNIVERSAL,
             `Expected default createSender displayProfile=UNIVERSAL, got ${txDef.manifest().displayProfile}`);
      ensure(txDef.manifest().fileBytes === bigBytes, "1.1 MiB default sender manifest mismatch");

      let done = false;
      for (let f = 0; f < 160 && !done; f++) {
        txDef.renderFrame(f, fbSimd, AirgapPixelFormat.RGBA32);
        const st = rxDef.pushFrame(fbSimd, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        ensure(st.status >= 0, `1.1 MiB default transfer error at frame ${f}: ${st.status}`);
        if (st.status === AirgapStatus.COMPLETE) done = true;
      }
      ensure(done, "1.1 MiB zero-option Continuous transfer failed to complete");
      ensure(Buffer.compare(rxDef.copyPayload(), bigPayload) === 0, "1.1 MiB zero-option payload SHA-256 mismatch");
    } finally {
      txDef.destroy();
      rxDef.destroy();
    }

    // Premature DONE & Foreign-Tag DONE beacon rejection on 50,000 B sender
    const p50k = new Uint8Array(crypto.randomBytes(50000));
    const txBcn = modSimd.createSender(p50k, {
      flags: AirgapFlags.ENABLE_BEACON_RX,
      maxCameraWidth: 640,
      maxCameraHeight: 320,
    });
    try {
      const man = txBcn.manifest();
      const tag16 = ((man.sha256[0] << 8) | man.sha256[1]) & 0xffff;
      const bcnOk = modSimd.renderBeacon({
        rxLocked: true,
        ackDone: true,
        detectedDisplayProfile: AirgapDisplayProfile.UNIVERSAL,
        sha256Tag: tag16,
      }, 640, 320);
      const bcnForeign = modSimd.renderBeacon({
        rxLocked: true,
        ackDone: true,
        detectedDisplayProfile: AirgapDisplayProfile.UNIVERSAL,
        sha256Tag: (tag16 ^ 0x1234) & 0xffff,
      }, 640, 320);

      // Frame 0 (~13.7 KiB < 50 KiB): premature DONE beacon MUST NOT trigger transferComplete!
      txBcn.renderFrame(0, fbSimd, AirgapPixelFormat.RGBA32);
      const r0 = txBcn.pushBeacon(bcnOk, 640, 320);
      ensure(r0.beaconDetected && !r0.transferComplete,
             `Unexpected early DONE completion after 1 frame: ${JSON.stringify(r0)}`);

      for (let f = 1; f < 5; f++) txBcn.renderFrame(f, fbSimd, AirgapPixelFormat.RGBA32);
      // Foreign SHA-256 tag MUST NOT trigger transferComplete even after 5 frames!
      const rForeign = txBcn.pushBeacon(bcnForeign, 640, 320);
      ensure(rForeign.beaconDetected && !rForeign.transferComplete,
             `Foreign tag DONE beacon falsely completed transfer: ${JSON.stringify(rForeign)}`);

      // Matching SHA-256 tag after >= 50 KiB emitted MUST complete cleanly!
      const rDone = txBcn.pushBeacon(bcnOk, 640, 320);
      ensure(rDone.beaconDetected && rDone.transferComplete && rDone.status === AirgapStatus.COMPLETE,
             `Expected DONE completion after 5 frames: ${JSON.stringify(rDone)}`);
    } finally {
      txBcn.destroy();
    }
    console.log("  WASM Zero-Option Default (1.1 MiB) & Premature/Foreign DONE Rejection: PASS");
  }

  // 8. Unlocked 1080x1920 Worst-Case Latency Gate (<= 6.00 ms/frame across all slots) & Tilted Portrait 1080x1920 (pitch=42 deg, fseqDelta=202) SIMD128 == Scalar Parity
  {
    const W = 1080, H = 1920;
    const rxUnl = modSimd.createReceiver({
      backend: AirgapBackend.AUTO,
      maxCameraWidth: W,
      maxCameraHeight: H,
      maxTransferBytes: 524288,
    });
    try {
      const imgNoise = new Uint8Array(W * H * 4);
      let s = 0x12345678;
      for (let i = 0; i < W * H; i++) {
        s ^= s << 13; s ^= s >>> 17; s ^= s << 5;
        const v = s & 0xff;
        imgNoise[i * 4] = v; imgNoise[i * 4 + 1] = v; imgNoise[i * 4 + 2] = v; imgNoise[i * 4 + 3] = 255;
      }
      const imgClutter = new Uint8Array(W * H * 4);
      for (let y = 0; y < H; y++) {
        for (let x = 0; x < W; x++) {
          const gx = x % 24, gy = y % 24;
          const d2 = (gx - 12) * (gx - 12) + (gy - 12) * (gy - 12);
          const v = d2 <= 4 ? 30 : (d2 <= 36 ? 225 : (((x ^ y) & 8) ? 60 : 95));
          const idx = (y * W + x) * 4;
          imgClutter[idx] = v; imgClutter[idx + 1] = v; imgClutter[idx + 2] = v; imgClutter[idx + 3] = 255;
        }
      }

      for (const [label, buf] of [["RandomNoise", imgNoise], ["DenseClutter", imgClutter]]) {
        rxUnl.reset();
        for (let i = 0; i < 6; i++) rxUnl.pushFrame(buf, W, H, AirgapPixelFormat.RGBA32);
        const times = [];
        for (let i = 0; i < 18; i++) {
          const t0 = performance.now();
          const st = rxUnl.pushFrame(buf, W, H, AirgapPixelFormat.RGBA32);
          times.push(performance.now() - t0);
          ensure(st.anchorsDetected === 0 && st.unitsDecodedThisFrame === 0,
                 `Unexpected false lock/decode on ${label}: ${JSON.stringify(st)}`);
        }
        const meanMs = times.reduce((a, b) => a + b, 0) / times.length;
        const slotMeans = [0, 1, 2].map((r) => {
          const sl = times.filter((_, idx) => (idx % 3) === r);
          return sl.reduce((a, b) => a + b, 0) / sl.length;
        });
        console.log(`  WASM SIMD128 Unlocked 1080x1920 ${label}: mean=${meanMs.toFixed(2)} ms, slots=[${slotMeans.map((x) => x.toFixed(2)).join(", ")}] ms (<= 6.00 ms)`);
        ensure(meanMs <= 6.00, `Unlocked 1080x1920 ${label} mean ${meanMs.toFixed(2)} ms > 6.00 ms`);
        for (let r = 0; r < 3; r++) {
          ensure(slotMeans[r] <= 6.00, `Unlocked 1080x1920 ${label} slot ${r} mean ${slotMeans[r].toFixed(2)} ms > 6.00 ms`);
        }
      }
    } finally {
      rxUnl.destroy();
    }

    // Part B: Tilted Portrait 1080x1920 (pitch=42 deg, yaw=3 deg, pxPerTile~32.5, DN 81..246, alpha=0.011, fseqDelta=202)
    const srgbToLin = new Float32Array(256);
    const linToSrgb = new Uint8Array(4097);
    for (let i = 0; i < 256; i++) srgbToLin[i] = Math.pow(i / 255.0, 2.2);
    for (let q = 0; q <= 4096; q++) linToSrgb[q] = Math.max(0, Math.min(255, Math.round(Math.pow(q / 4096.0, 1.0 / 2.2) * 255.0)));

    const mx = new Float32Array(W * H);
    const my = new Float32Array(W * H);
    const cx = (W - 1.0) * 0.5 + 22.0, cy = (H - 1.0) * 0.5, fLen = 0.72 * H;
    const px = 42.0 * (Math.PI / 180.0), py = 3.0 * (Math.PI / 180.0);
    const cpx = Math.cos(px), spx = Math.sin(px), cpy = Math.cos(py), spy = Math.sin(py);
    const R00 = cpy, R01 = spy * spx, R10 = 0.0, R11 = cpx, R20 = -spy, R21 = cpy * spx;
    const Z0 = fLen * 64.0 * (0.5 * (1.0 + cpx)) / 32.5;
    const halfDw = (AIRGAP_DEFAULT_WIDTH - 1.0) * 0.5, halfDh = (AIRGAP_DEFAULT_HEIGHT - 1.0) * 0.5;
    const det2 = R00 * R11 - R01 * R10, invDet = 1.0 / (det2 * Z0);
    const iM00 = (R11 * Z0) * invDet, iM01 = (-R01 * Z0) * invDet;
    const iM10 = (-R10 * Z0) * invDet, iM11 = (R00 * Z0) * invDet;
    const iM20 = (R10 * R21 - R11 * R20) * invDet, iM21 = (R01 * R20 - R00 * R21) * invDet, iM22 = det2 * invDet;
    for (let v = 0; v < H; v++) {
      const yn = (v - cy) / fLen;
      for (let u = 0; u < W; u++) {
        const xn = (u - cx) / fLen;
        const denom = iM20 * xn + iM21 * yn + iM22;
        const idx = v * W + u;
        if (!(denom > 1e-9)) { mx[idx] = -100; my[idx] = -100; }
        else { mx[idx] = (iM00 * xn + iM01 * yn) / denom + halfDw; my[idx] = (iM10 * xn + iM11 * yn) / denom + halfDh; }
      }
    }

    const tiltPay = new Uint8Array(crypto.randomBytes(28672));
    const txTilt = modSimd.createSender(tiltPay, { filename: "tilt42.jpg" });
    const rxSimd = modSimd.createReceiver({ backend: AirgapBackend.SIMD128, maxCameraWidth: W, maxCameraHeight: H, maxTransferBytes: 65536 });
    const rxScal = modScal.createReceiver({ backend: AirgapBackend.SCALAR,  maxCameraWidth: W, maxCameraHeight: H, maxTransferBytes: 65536 });
    try {
      const tx0 = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT);
      const tx1 = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT);
      const cam = new Uint8Array(W * H * 4);
      const dw = AIRGAP_DEFAULT_WIDTH, dh = AIRGAP_DEFAULT_HEIGHT;
      let fseq = 4201, locked = 0, total = 0, sawJump = false, doneS = false, doneC = false;

      for (let f = 0; f < 16 && (!doneS || !doneC); f++) {
        const isJump = (f === 3);
        fseq += isJump ? 202 : 5;
        txTilt.renderFrame(fseq, tx0, AirgapPixelFormat.GRAY8);
        txTilt.renderFrame(fseq + 1, tx1, AirgapPixelFormat.GRAY8);
        for (let v = 0; v < H; v++) {
          for (let u = 0; u < W; u++) {
            const idx = v * W + u;
            const bx = mx[idx], by = my[idx];
            let outV = 48;
            if (bx < -0.5 || by < -0.5 || bx > dw - 0.5 || by > dh - 0.5) {
              outV = (((u >>> 4) + (v >>> 4)) & 1) ? 92 : 44;
            } else {
              const dux = (u + 1 < W) ? 0.25 * (mx[idx + 1] - bx) : 0.25;
              const duy = (u + 1 < W) ? 0.25 * (my[idx + 1] - by) : 0.0;
              const dvx = (v + 1 < H) ? 0.25 * (mx[idx + W] - bx) : 0.0;
              const dvy = (v + 1 < H) ? 0.25 * (my[idx + W] - by) : 0.25;
              let acc = 0.0;
              for (let sy = -1; sy <= 1; sy += 2) {
                for (let sx = -1; sx <= 1; sx += 2) {
                  const sxd = Math.max(0, Math.min(dw - 1, bx + sx * dux + sy * dvx));
                  const syd = Math.max(0, Math.min(dh - 1, by + sx * duy + sy * dvy));
                  const x0 = sxd | 0, y0 = syd | 0;
                  const x1 = Math.min(x0 + 1, dw - 1), y1 = Math.min(y0 + 1, dh - 1);
                  const fx = sxd - x0, fy = syd - y0;
                  const r0 = y0 * dw, r1 = y1 * dw;
                  const l0 = (1 - fy) * ((1 - fx) * srgbToLin[tx0[r0 + x0]] + fx * srgbToLin[tx0[r0 + x1]]) +
                                  fy  * ((1 - fx) * srgbToLin[tx0[r1 + x0]] + fx * srgbToLin[tx0[r1 + x1]]);
                  const l1 = (1 - fy) * ((1 - fx) * srgbToLin[tx1[r0 + x0]] + fx * srgbToLin[tx1[r0 + x1]]) +
                                  fy  * ((1 - fx) * srgbToLin[tx1[r1 + x0]] + fx * srgbToLin[tx1[r1 + x1]]);
                  acc += 0.989 * l0 + 0.011 * l1;
                }
              }
              const lin = Math.max(0.0, Math.min(1.0, 0.080 + 0.845 * (0.25 * acc)));
              outV = linToSrgb[Math.round(lin * 4096.0)];
            }
            const o = idx * 4;
            cam[o] = outV; cam[o + 1] = outV; cam[o + 2] = outV; cam[o + 3] = 255;
          }
        }

        const stS = rxSimd.pushFrame(cam, W, H, AirgapPixelFormat.RGBA32);
        const stC = rxScal.pushFrame(cam, W, H, AirgapPixelFormat.RGBA32);
        ensure(stS.status === stC.status && stS.anchorsDetected === stC.anchorsDetected &&
               stS.unitsDecodedThisFrame === stC.unitsDecodedThisFrame,
               `Tilted 1080x1920 SIMD128 != Scalar at f=${f}: ${JSON.stringify(stS)} vs ${JSON.stringify(stC)}`);
        total++;
        if (stS.anchorsDetected >= 70) locked++;
        const dg = rxSimd.diagnostics();
        ensure(dg.reprojRmsPx <= 0.60, `Tilted 1080x1920 reprojRmsPx ${dg.reprojRmsPx} > 0.60`);
        if (isJump) {
          ensure(dg.fseqDelta === 202, `Expected fseqDelta=202, got ${dg.fseqDelta}`);
          ensure(dg.levelDecodedFrame[2] >= 40 && dg.levelDecodedFrame[3] >= 80,
                 `Expected S0>=40 & S1>=80 across fseqDelta=202, got ${JSON.stringify(dg.levelDecodedFrame)}`);
          sawJump = true;
        }
        if (stS.status === AirgapStatus.COMPLETE) doneS = true;
        if (stC.status === AirgapStatus.COMPLETE) doneC = true;
      }

      const lockPct = (100.0 * locked) / total;
      ensure(doneS && doneC && sawJump && lockPct >= 95.0,
             `Tilted 1080x1920 failed: done=${doneS}/${doneC}, sawJump=${sawJump}, lockPct=${lockPct}`);
      ensure(Buffer.compare(rxSimd.copyPayload(), tiltPay) === 0, "Tilted 1080x1920 payload SHA-256 mismatch");
      console.log(`  WASM Tilted Portrait 1080x1920 (42 deg, pxT~32.5, fseqDelta=202, ${lockPct.toFixed(1)}% Lock): SIMD128 == Scalar BIT-EXACT PASS`);
    } finally {
      txTilt.destroy();
      rxSimd.destroy();
      rxScal.destroy();
    }
  }

  // 7. Close-Up 768x768 15.9% Partial-Crop WASM E2E (secret-photo.jpg, 7,438 blocks) + Web Guidance / Pacer Unit Tests
  {
    // 7a. Pure JS guidance, homography inverse, stuck-sender detector, and 120Hz VSync / 30fps camera pacer tests
    const camW = 768, camH = 768;
    // Display (1664x960) zoomed in at 83.5 px/tile so camera sees top-right ~[1145..1734] x [-50..539]:
    // projected display corners in camera px:
    const scaleCamPerDisp = 83.5 / 64.0;
    const oxDisp = 1438.0, oyDisp = 240.0;
    const proj = (X, Y) => [383.5 + (X - oxDisp) * scaleCamPerDisp, 383.5 + (Y - oyDisp) * scaleCamPerDisp];
    const [x0, y0] = proj(0, 0);
    const [x1, y1] = proj(1664, 0);
    const [x2, y2] = proj(1664, 960);
    const [x3, y3] = proj(0, 960);
    const cornersXY = new Float64Array([x0, y0, x1, y1, x2, y2, x3, y3]);

    const inv = buildInverseDisplayHomography(cornersXY);
    ensure(typeof inv === "function", "Expected valid inverse display homography");
    const cUv = inv(383.5, 383.5);
    ensure(cUv && Math.abs(cUv.u - oxDisp / 1664.0) < 1e-4 && Math.abs(cUv.v - oyDisp / 960.0) < 1e-4,
           `Inverse homography center mismatch: ${JSON.stringify(cUv)}`);

    const mockDiag = {
      cornerMask: 546,
      tilesVisible: 62,
      tilesTotal: 390,
      tilesCropped: 328,
      tilesGlared: 0,
      hdrTopOk: true,
      hdrMidOk: true,
      hdrBotOk: false,
      hdrPhasesValid: 1,
      hdrPhase0Fseq: 0,
      hdrPhase1Fseq: 1,
      fseqDelta: 0,
      stairMinDn: 30,
      stairMaxDn: 225,
      glarePct: 0,
    };
    const mockSt = {
      anchorsDetected: 16,
      uniqueBlocksCollected: 1684,
      blocksNeeded: 7438,
      transferComplete: false,
      measuredPxPerTile: 83.5,
      cornersXY,
    };
    const vp = projectViewportOntoDisplay(cornersXY, camW, camH, mockDiag);
    ensure(vp && vp.centerUv.u > 0.80 && vp.centerUv.v < 0.30, `Unexpected viewport projection: ${JSON.stringify(vp)}`);

    const tracker = new StuckSenderTracker({ thresholdMs: 2000, minLockedFrames: 8 });
    let sInfo = null;
    for (let i = 0; i < 10; i++) {
      sInfo = tracker.update(mockSt, mockDiag, i * 250); // reaches 2250 ms at i=9
    }
    ensure(sInfo && sInfo.isStuck && sInfo.stuckFseq === 0, `Expected stuck sender on frame #0, got ${JSON.stringify(sInfo)}`);
    const gAlert = computeReceiverGuidance(mockSt, mockDiag, sInfo, 0, vp);
    ensure(gAlert.level === "alert" && gAlert.pillText.includes("paused on frame #0"),
           `Expected stuck sender alert pill, got ${JSON.stringify(gAlert)}`);

    // Once sender starts streaming (fseqDelta = +1, hdrPhase1Fseq = 1, pv = 2), stuck warning clears immediately
    // and zoomed-in guidance ("Move back / zoom out" + Aim left / down) activates!
    const liveDiag = { ...mockDiag, hdrPhasesValid: 2, hdrPhase1Fseq: 1, fseqDelta: 1 };
    const sLive = tracker.update(mockSt, liveDiag, 2600);
    ensure(!sLive.isStuck, "Expected stuck state to clear immediately when fseq advances");
    const gZoom = computeReceiverGuidance(mockSt, liveDiag, sLive, 0, vp);
    ensure(gZoom.level === "warn" && gZoom.pillText.includes("Move back / zoom out") &&
           gZoom.arrows.left === true && gZoom.arrows.down === true,
           `Expected zoom-out + left/down aim guidance, got ${JSON.stringify(gZoom)}`);

    // VideoFramePacer: 120 Hz VSync (8.33 ms) over 30 fps camera (33.33 ms) with 16.5 ms worker turnaround
    // MUST produce exact 30 grabs/s, 0 duplicate grabs, and 0 fake busy drops!
    const pacer = new VideoFramePacer();
    const fakeVideo = { currentTime: 0.0 };
    let grabs = 0, drops = 0, busyUntilMs = -1;
    for (let tick = 0; tick < 120; tick++) {
      const nowMs = tick * (1000 / 120);
      fakeVideo.currentTime = Math.floor(nowMs / (1000 / 30)) * (1 / 30);
      const isBusy = nowMs < busyUntilMs;
      const res = pacer.poll(fakeVideo, nowMs, isBusy);
      drops += res.droppedDelta;
      if (res.shouldGrab) {
        grabs += 1;
        busyUntilMs = nowMs + 16.5; // grabMs (10.2) + wasmMs (6.2)
      }
    }
    ensure(grabs === 30 && drops === 0, `Expected 30 grabs & 0 fake busy drops at 120Hz/30fps, got grabs=${grabs}, drops=${drops}`);

    // Overloaded worker (75 ms > 2 camera periods): MUST count real overwritten camera frames accurately!
    pacer.reset();
    fakeVideo.currentTime = 0;
    let slowDrops = 0;
    // Frame 1 arrives at t=33.3 ms -> grabbed, worker busy until t=115 ms
    fakeVideo.currentTime = 0.0333;
    ensure(pacer.poll(fakeVideo, 34, false).shouldGrab === true, "Expected frame 1 grab");
    // Frame 2 arrives at t=66.7 ms while worker busy -> latched pending (0 drops yet)
    fakeVideo.currentTime = 0.0667;
    const p2 = pacer.poll(fakeVideo, 67, true);
    ensure(!p2.shouldGrab && p2.droppedDelta === 0, "Frame 2 should latch pending without drop");
    // Frame 3 arrives at t=100.0 ms while worker STILL busy -> overwrites unconsumed Frame 2 -> 1 real drop!
    fakeVideo.currentTime = 0.1000;
    const p3 = pacer.poll(fakeVideo, 101, true);
    slowDrops += p3.droppedDelta;
    ensure(!p3.shouldGrab && slowDrops === 1, `Expected 1 real overwritten-frame drop, got ${slowDrops}`);

    // 7b. WASM SIMD128 == Scalar E2E recovery of actual web/secret-photo.jpg (59,437 B, 7,438 blocks) under 768x768 15.9% crop!
    const secretPhotoPath = path.join(REPO_ROOT, "web/secret-photo.jpg");
    const photoBytes = new Uint8Array(fs.readFileSync(secretPhotoPath));
    ensure(photoBytes.byteLength === 59437, `Expected 59437 B secret-photo.jpg, got ${photoBytes.byteLength}`);

    const txPhoto = modSimd.createSender(photoBytes, {
      displayProfile: AirgapDisplayProfile.UNIVERSAL,
      filename: "secretphoto.jpg",
    });
    const rxPhotoSimd = modSimd.createReceiver({ maxCameraWidth: 768, maxCameraHeight: 768, maxTransferBytes: 131072 });
    const rxPhotoScal = modScal.createReceiver({ maxCameraWidth: 768, maxCameraHeight: 768, maxTransferBytes: 131072 });
    const txGray = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT);
    const cam768 = new Uint8Array(768 * 768 * 4);
    const sampleScale = 64.0 / 83.5;
    const gain = (225.0 - 30.0) / (252.0 - 28.0);
    const cr = Math.cos(0.02), sr = Math.sin(0.02);

    try {
      ensure(txPhoto.manifest().totalBlocks === 7438, `Expected 7438 blocks, got ${txPhoto.manifest().totalBlocks}`);
      let donePS = false, donePC = false, framesUsed = 0;
      for (let f = 0; f < 40 && (!donePS || !donePC); f++) {
        txPhoto.renderFrame(f, txGray, AirgapPixelFormat.GRAY8);
        for (let v = 0; v < 768; v++) {
          const dv = v - 383.5;
          for (let u = 0; u < 768; u++) {
            const du = u - 383.5;
            const sx = oxDisp + sampleScale * (cr * du - sr * dv);
            const sy = oyDisp + sampleScale * (sr * du + cr * dv);
            let dn = 24.0;
            if (sx >= -0.5 && sy >= -0.5 && sx <= AIRGAP_DEFAULT_WIDTH - 0.5 && sy <= AIRGAP_DEFAULT_HEIGHT - 0.5) {
              const cx = Math.max(0, Math.min(AIRGAP_DEFAULT_WIDTH - 1, sx));
              const cy = Math.max(0, Math.min(AIRGAP_DEFAULT_HEIGHT - 1, sy));
              const ix0 = cx | 0, iy0 = cy | 0;
              const ix1 = Math.min(ix0 + 1, AIRGAP_DEFAULT_WIDTH - 1);
              const iy1 = Math.min(iy0 + 1, AIRGAP_DEFAULT_HEIGHT - 1);
              const fx = cx - ix0, fy = cy - iy0;
              const rawDn =
                (1 - fy) * ((1 - fx) * txGray[iy0 * AIRGAP_DEFAULT_WIDTH + ix0] + fx * txGray[iy0 * AIRGAP_DEFAULT_WIDTH + ix1]) +
                     fy  * ((1 - fx) * txGray[iy1 * AIRGAP_DEFAULT_WIDTH + ix0] + fx * txGray[iy1 * AIRGAP_DEFAULT_WIDTH + ix1]);
              dn = 30.0 + (rawDn - 28.0) * gain;
            }
            const q = Math.max(0, Math.min(255, Math.round(dn)));
            const o = (v * 768 + u) * 4;
            cam768[o] = q; cam768[o + 1] = q; cam768[o + 2] = q; cam768[o + 3] = 255;
          }
        }
        const stPS = rxPhotoSimd.pushFrame(cam768, 768, 768, AirgapPixelFormat.RGBA32);
        const stPC = rxPhotoScal.pushFrame(cam768, 768, 768, AirgapPixelFormat.RGBA32);
        ensure(stPS.status === stPC.status && stPS.anchorsDetected === stPC.anchorsDetected &&
               stPS.uniqueBlocksCollected === stPC.uniqueBlocksCollected,
               `Partial-Crop 768x768 WASM SIMD128 != Scalar at f=${f}`);
        if (f === 0) {
          const dg0 = rxPhotoSimd.diagnostics();
          ensure(stPS.anchorsDetected === 16 && dg0.cornerMask === 546 && !dg0.hdrBotOk,
                 `Expected 16 anchors & mask=546 on f=0, got anchors=${stPS.anchorsDetected}, mask=${dg0.cornerMask}`);
        }
        framesUsed++;
        if (stPS.status === AirgapStatus.COMPLETE) donePS = true;
        if (stPC.status === AirgapStatus.COMPLETE) donePC = true;
      }
      ensure(donePS && donePC, `Partial-Crop 768x768 WASM failed to complete in ${framesUsed} frames`);
      ensure(Buffer.compare(rxPhotoSimd.copyPayload(), photoBytes) === 0, "Partial-Crop SIMD128 secret-photo.jpg mismatch");
      ensure(Buffer.compare(rxPhotoScal.copyPayload(), photoBytes) === 0, "Partial-Crop Scalar secret-photo.jpg mismatch");
      console.log(`  WASM Close-Up 768x768 15.9% Crop (secret-photo.jpg 7,438 blocks in ${framesUsed} frames + Guidance/Pacer): SIMD128 == Scalar PASS`);
    } finally {
      txPhoto.destroy();
      rxPhotoSimd.destroy();
      rxPhotoScal.destroy();
    }

    // 7c. Permanent Regression Gate: Scaled 1080p Phone View (1152x665 active pattern inside 1920x1080,
    //     ~44.3 px/tile) recovering web/secret-photo.jpg (59,437 B, 7,438 blocks) with bounded Stage-2 latency
    //     and bit-exact SIMD128 == Scalar parity (prevents Bobcat-2.0 Circular12 escalation regressions).
    {
      const W = 1920, H = 1080;
      const w = Math.round(AIRGAP_DEFAULT_WIDTH * 0.6923077); // 1152
      const h = Math.round(AIRGAP_DEFAULT_HEIGHT * 0.6923077); // 665
      const ox = Math.floor((W - w) / 2), oy = Math.floor((H - h) / 2);
      const txPhone = modSimd.createSender(photoBytes, {
        displayProfile: AirgapDisplayProfile.UNIVERSAL,
        sessionSeed: 12345,
        filename: "secretphoto.jpg",
      });
      const rxPhoneSimd = modSimd.createReceiver({ maxCameraWidth: W, maxCameraHeight: H, maxTransferBytes: 131072 });
      const rxPhoneScal = modScal.createReceiver({ maxCameraWidth: W, maxCameraHeight: H, maxTransferBytes: 131072 });
      const cam1080 = new Uint8Array(W * H * 4);
      const camU32 = new Uint32Array(cam1080.buffer);
      try {
        let doneS = false, doneC = false, caps = 0;
        const simdMs = [];
        for (let f = 0; f < 8 && (!doneS || !doneC); f++) {
          const rendered = txPhone.renderFrame(f);
          const srcU32 = new Uint32Array(rendered.buffer, rendered.byteOffset, rendered.byteLength / 4);
          camU32.fill(0xff404040);
          for (let y = 0; y < h; y++) {
            const sy = (y + 0.5) * AIRGAP_DEFAULT_HEIGHT / h - 0.5;
            const Y = sy | 0, dy = sy - Y;
            const rowOff = (oy + y) * W + ox;
            for (let u = 0; u < w; u++) {
              const sx = (u + 0.5) * AIRGAP_DEFAULT_WIDTH / w - 0.5;
              const X = sx | 0, dx = sx - X, ix = Y * AIRGAP_DEFAULT_WIDTH + X;
              const v = Math.round(
                ((srcU32[ix] & 255) * (1 - dx) + (srcU32[ix + 1] & 255) * dx) * (1 - dy) +
                ((srcU32[ix + AIRGAP_DEFAULT_WIDTH] & 255) * (1 - dx) + (srcU32[ix + AIRGAP_DEFAULT_WIDTH + 1] & 255) * dx) * dy
              );
              camU32[rowOff + u] = 0xff000000 + 65793 * v;
            }
          }
          const t0 = performance.now();
          const stS = rxPhoneSimd.pushFrame(cam1080, W, H, AirgapPixelFormat.RGBA32, 0, f === 0);
          simdMs.push(performance.now() - t0);
          const stC = rxPhoneScal.pushFrame(cam1080, W, H, AirgapPixelFormat.RGBA32, 0, f === 0);
          ensure(
            stS.status === stC.status &&
            stS.anchorsDetected === stC.anchorsDetected &&
            stS.uniqueBlocksCollected === stC.uniqueBlocksCollected,
            `Scaled 1080p phone view SIMD128 != Scalar at f=${f}`
          );
          caps++;
          if (stS.status === AirgapStatus.COMPLETE) doneS = true;
          if (stC.status === AirgapStatus.COMPLETE) doneC = true;
        }
        ensure(doneS && doneC && caps <= 6, `Scaled 1080p phone view failed/slow goodput (done=${doneS}/${doneC}, caps=${caps})`);
        ensure(Buffer.compare(rxPhoneSimd.copyPayload(), photoBytes) === 0, "Scaled 1080p SIMD128 payload mismatch");
        ensure(Buffer.compare(rxPhoneScal.copyPayload(), photoBytes) === 0, "Scaled 1080p Scalar payload mismatch");
        const steady = simdMs.slice(1).sort((a, b) => a - b);
        const p50 = steady.length ? steady[Math.floor(steady.length / 2)] : simdMs[0];
        const totalMs = simdMs.reduce((a, b) => a + b, 0);
        // Guard against 5x-8x Circular12 soft-decode regressions (broken build took ~165ms/frame, ~654ms total).
        ensure(p50 <= 90.0 && totalMs <= 480.0,
          `Scaled 1080p phone view WASM latency regression: acq=${simdMs[0].toFixed(1)}ms p50=${p50.toFixed(1)}ms total=${totalMs.toFixed(1)}ms`);
        console.log(
          `  WASM Scaled 1080p Phone View (1152x665 secret-photo.jpg in ${caps} caps: ` +
          `acq=${simdMs[0].toFixed(1)}ms p50=${p50.toFixed(1)}ms total=${totalMs.toFixed(1)}ms): SIMD128 == Scalar PASS`
        );
      } finally {
        txPhone.destroy();
        rxPhoneSimd.destroy();
        rxPhoneScal.destroy();
      }
    }
  }

  console.log("test_node.mjs: ALL AIRGAP_1.0 WASM SIMD128 == SCALAR & HOSTILE CONTRACT GATES PASSED");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
