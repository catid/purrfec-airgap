import zlib from "node:zlib";
/*
 * purrfec-airgap (AIRGAP_1.0 v3.0.0) — Node V8 Bit-Exact SIMD128 == Scalar & Hostile Contract Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

import fs from "node:fs";
import path from "node:path";
import crypto from "node:crypto";
import { fileURLToPath } from "node:url";
import {
  AIRGAP_ABI_VERSION,
  AIRGAP_DEFAULT_WIDTH,
  AIRGAP_DEFAULT_HEIGHT,
  AIRGAP_MAX_TRANSFER_BYTES,
  MAX_WASM_ALLOC,
  AirgapStatus,
  AirgapPreset,
  AirgapGrid,
  AirgapFlags,
  AirgapBackend,
  AirgapPixelFormat,
  loadAirgapWasm,
} from "./airgap.mjs";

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
  ensure(hdrSyms.length === 29, `Expected 29 header symbols, got ${hdrSyms.length}`);
  ensure(JSON.stringify(hdrSyms) === JSON.stringify(expSyms), "Header vs airgap.exports symbol mismatch");

  for (const sym of hdrSyms) {
    ensure(dts.includes(`${sym}(`), `airgap.d.ts missing export declaration for ${sym}`);
  }
}

async function main() {
  verifyHeaderExportsDtsParity();

  const simdPath = path.join(WASM_DIR, "purrfec_airgap_simd128.wasm");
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
    simdBrotli.byteLength < 650 * 1024 && simdBytes.byteLength < 1792 * 1024,
    `purrfec_airgap_simd128.wasm size regression (${simdBytes.byteLength} B raw, ${simdBrotli.byteLength} B brotli)!`
  );

  const modSimd = await loadAirgapWasm(simdBytes);
  const modScal = await loadAirgapWasm(scalBytes);

  ensure(AIRGAP_MAX_TRANSFER_BYTES === 33554432, "AIRGAP_MAX_TRANSFER_BYTES != 32 MiB");
  ensure(modSimd.abiVersion() === AIRGAP_ABI_VERSION, "SIMD ABI version mismatch");
  ensure(modScal.abiVersion() === AIRGAP_ABI_VERSION, "Scalar ABI version mismatch");
  ensure(modSimd.versionString() === "3.0.0", `Version string mismatch: ${modSimd.versionString()}`);
  ensure(modScal.versionString() === "3.0.0", `Scalar version string mismatch: ${modScal.versionString()}`);
  const piContS = modSimd.presetInfo(AirgapPreset.CONTINUOUS);
  const piContC = modScal.presetInfo(AirgapPreset.CONTINUOUS);
  ensure(JSON.stringify(piContS) === JSON.stringify(piContC), "presetInfo(CONTINUOUS) SIMD != Scalar");
  ensure(piContS.phaseCount === 2 && piContS.bitsPerCell === 618 && piContS.stripCount === 1069 && piContS.framePayloadBytes === 8552,
         `Unexpected CONTINUOUS presetInfo: ${JSON.stringify(piContS)}`);
  ensure(modSimd.activeBackend(AirgapBackend.AUTO) === AirgapBackend.WASM_SIMD128, "Expected WASM_SIMD128 active");
  ensure(modScal.activeBackend(AirgapBackend.AUTO) === AirgapBackend.SCALAR, "Expected SCALAR active");

  // 1. Digest, Grid Metadata & 8x8 FWHT bit-exact parity (SIMD128 == Scalar == Node crypto)
  const expectedGrids = [
    { id: AirgapGrid.COARSE_69X40, cellPx: 24, strips: 1, anchorPx: 180 },
    { id: AirgapGrid.WIDE_104X60, cellPx: 16, strips: 2, anchorPx: 150 },
    { id: AirgapGrid.MED_138X80, cellPx: 12, strips: 4, anchorPx: 135 },
    { id: AirgapGrid.DENSE_208X120, cellPx: 8, strips: 8, anchorPx: 120 },
  ];
  for (const eg of expectedGrids) {
    const giS = modSimd.gridInfo(eg.id);
    const giC = modScal.gridInfo(eg.id);
    ensure(JSON.stringify(giS) === JSON.stringify(giC), `gridInfo SIMD != Scalar for grid ${eg.id}`);
    ensure(
      giS.cellPixels === eg.cellPx && giS.stripCount === eg.strips &&
      giS.anchorPixels === eg.anchorPx && giS.dataCellsPerStrip === 2048,
      `gridInfo mismatch for grid ${eg.id}: ${JSON.stringify(giS)}`
    );
  }

  const sample = crypto.randomBytes(4099);
  const dSimd = modSimd.sha256(sample);
  const dScal = modScal.sha256(sample);
  const dNode = new Uint8Array(crypto.createHash("sha256").update(sample).digest());
  ensure(Buffer.compare(dSimd, dNode) === 0, "SIMD SHA-256 mismatch vs Node crypto");
  ensure(Buffer.compare(dScal, dNode) === 0, "Scalar SHA-256 mismatch vs Node crypto");
  ensure(
    modSimd.crc32c(new TextEncoder().encode("123456789")) === 0xe3069283,
    "CRC-32C KAT mismatch"
  );

  for (let t = 0; t < 64; t++) {
    const q12 = new Int16Array(64);
    const rb = crypto.randomBytes(128);
    for (let i = 0; i < 64; i++) q12[i] = rb.readInt16LE(i * 2);
    const wSimd = modSimd.fwht8x8(q12);
    const wScal = modScal.fwht8x8(q12);
    ensure(
      Buffer.compare(Buffer.from(wSimd.buffer), Buffer.from(wScal.buffer)) === 0,
      `FWHT 8x8 SIMD128 != Scalar at trial ${t}`
    );
  }

  // 2. Hostile WASM Contract Suite (bounds, types, HTTP resp.ok, UAF post-destroy/free)
  if (typeof Response !== "undefined") {
    const badResp = new Response("not found", { status: 404, statusText: "Not Found" });
    await expectRejects(() => loadAirgapWasm(badResp), "loadAirgapWasm HTTP 404 rejection");
  }
  await expectRejects(() => loadAirgapWasm(12345), "loadAirgapWasm invalid source");

  expectThrows(() => modSimd.sha256("not-u8"), TypeError, "sha256 non-Uint8Array");
  expectThrows(() => modSimd.crc32c([1, 2, 3]), TypeError, "crc32c non-Uint8Array");
  expectThrows(() => modSimd.fwht8x8(new Int16Array(63)), RangeError, "fwht8x8 short Int16Array");
  expectThrows(() => modSimd.presetInfo(99), RangeError, "presetInfo out of range");
  expectThrows(() => modSimd.gridInfo(0), RangeError, "gridInfo AUTO rejected as non-concrete");
  expectThrows(() => modSimd.gridInfo(99), RangeError, "gridInfo out of range");
  expectThrows(() => modSimd.renderBeacon(null, 640, 320), TypeError, "renderBeacon null state");
  expectThrows(() => modSimd.renderBeacon({ recommendedGrid: 2 }, 100, 80), RangeError, "renderBeacon tiny dims");
  expectThrows(() => modSimd.createSender("bad"), TypeError, "createSender non-Uint8Array");
  expectThrows(
    () => modSimd.createReceiver({ maxTransferBytes: MAX_WASM_ALLOC + 100 }),
    RangeError,
    "createReceiver > MAX_WASM_ALLOC"
  );

  // Post-destroy() / free() UAF throws on every method & getter
  {
    const s = modSimd.createSender(new Uint8Array([1, 2, 3]), {
      filename: "uaf.bin",
      flags: AirgapFlags.ENABLE_BEACON_RX,
      maxCameraWidth: 640,
      maxCameraHeight: 320,
    });
    ensure(!s.isDestroyed && s.width === AIRGAP_DEFAULT_WIDTH && s.height === AIRGAP_DEFAULT_HEIGHT, "live sender");
    expectThrows(() => s.renderFrame(-1), RangeError, "negative frameSeq");
    expectThrows(() => s.renderFrame(0, new Uint8Array(16)), RangeError, "undersized outBuffer");
    expectThrows(() => s.renderFrame(0, "not-u8"), TypeError, "invalid outBuffer type");
    expectThrows(() => s.ingestBeacon("bad", 640, 320), TypeError, "invalid beacon buffer");
    s.free();
    ensure(s.isDestroyed, "sender marked destroyed");
    s.destroy(); // idempotent double-destroy safe
    expectThrows(() => s.width, Error, "UAF sender.width");
    expectThrows(() => s.height, Error, "UAF sender.height");
    expectThrows(() => s.manifest(), Error, "UAF sender.manifest()");
    expectThrows(() => s.renderFrame(0), Error, "UAF sender.renderFrame()");
    expectThrows(() => s.ingestBeacon(new Uint8Array(640 * 320 * 4), 640, 320), Error, "UAF sender.ingestBeacon()");

    const r = modSimd.createReceiver({ maxTransferBytes: 65536 });
    expectThrows(() => r.ingestFrame("bad", 1664, 960), TypeError, "non-Uint8Array frame");
    expectThrows(() => r.ingestFrame(new Uint8Array(100), 1664, 960), RangeError, "undersized frame");
    r.destroy();
    ensure(r.isDestroyed, "receiver marked destroyed");
    r.free(); // idempotent
    expectThrows(() => r.reset(), Error, "UAF receiver.reset()");
    expectThrows(() => r.ingestFrame(new Uint8Array(1664 * 960 * 4), 1664, 960), Error, "UAF receiver.ingestFrame()");
    expectThrows(() => r.feedback(), Error, "UAF receiver.feedback()");
    expectThrows(() => r.manifest(), Error, "UAF receiver.manifest()");
    expectThrows(() => r.copyPayload(), Error, "UAF receiver.copyPayload()");
  }

  // 3. Bit-Exact End-to-End Optical Round-Trip Parity Across Presets & ALL 4 Multi-Resolution Grids!
  const testMatrix = [
    { preset: AirgapPreset.SAFE, grid: AirgapGrid.COARSE_69X40, label: "Safe+Coarse(24px)", bytes: 2400 },
    { preset: AirgapPreset.SAFE, grid: AirgapGrid.WIDE_104X60, label: "Safe+Wide(16px)", bytes: 4200 },
    { preset: AirgapPreset.BALANCED, grid: AirgapGrid.MED_138X80, label: "Balanced+Med(12px)", bytes: 12000 },
    { preset: AirgapPreset.BALANCED, grid: AirgapGrid.DENSE_208X120, label: "Balanced+Dense(8px)", bytes: 18000 },
    { preset: AirgapPreset.TURBO, grid: AirgapGrid.DENSE_208X120, label: "Turbo+Dense(8px)", bytes: 36000 },
  ];

  const fbSimd = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4);
  const fbScal = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4);

  for (const tc of testMatrix) {
    const payload = new Uint8Array(crypto.randomBytes(tc.bytes));
    const txSimd = modSimd.createSender(payload, { preset: tc.preset, grid: tc.grid, filename: "grid.dat" });
    const txScal = modScal.createSender(payload, { preset: tc.preset, grid: tc.grid, filename: "grid.dat" });
    // Receivers start in AUTO grid + BALANCED preset to verify Corner BL auto-detection of BOTH!
    const rxSimd = modSimd.createReceiver({ preset: AirgapPreset.BALANCED, grid: AirgapGrid.AUTO, maxTransferBytes: 131072 });
    const rxScal = modScal.createReceiver({ preset: AirgapPreset.BALANCED, grid: AirgapGrid.AUTO, maxTransferBytes: 131072 });

    try {
      let doneSimd = false;
      let doneScal = false;
      for (let f = 0; f < 20 && (!doneSimd || !doneScal); f++) {
        txSimd.renderFrame(f, fbSimd, AirgapPixelFormat.RGBA8);
        txScal.renderFrame(f, fbScal, AirgapPixelFormat.RGBA8);
        ensure(Buffer.compare(fbSimd, fbScal) === 0, `${tc.label}: rendered RGBA frame ${f} SIMD128 != Scalar`);

        const stSimd = rxSimd.ingestFrame(fbSimd, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        const stScal = rxScal.ingestFrame(fbScal, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        ensure(stSimd.status === stScal.status, `${tc.label}: status mismatch on frame ${f}`);
        ensure(stSimd.stripsDecodedThisFrame === stScal.stripsDecodedThisFrame, `${tc.label}: strip count mismatch`);
        ensure(stSimd.anchorsDetected === 4, `${tc.label}: expected 4 anchors`);
        ensure(stSimd.detectedPreset === tc.preset, `${tc.label}: auto-detected preset mismatch`);
        ensure(stSimd.detectedGrid === tc.grid, `${tc.label}: auto-detected grid mismatch (${stSimd.detectedGrid} != ${tc.grid})`);

        if (stSimd.status === AirgapStatus.COMPLETE) doneSimd = true;
        if (stScal.status === AirgapStatus.COMPLETE) doneScal = true;
      }
      ensure(doneSimd && doneScal, `${tc.label}: failed to complete round-trip`);

      const outSimd = rxSimd.copyPayload();
      const outScal = rxScal.copyPayload();
      ensure(Buffer.compare(outSimd, payload) === 0, `${tc.label}: SIMD128 payload mismatch`);
      ensure(Buffer.compare(outScal, payload) === 0, `${tc.label}: Scalar payload mismatch`);
      console.log(`  WASM E2E ${tc.label.padEnd(22)} (${tc.bytes} B): SIMD128 == Scalar BIT-EXACT PASS`);
    } finally {
      txSimd.destroy();
      txScal.destroy();
      rxSimd.destroy();
      rxScal.destroy();
    }
  }

  // 3B. Bit-Exact 60 Hz 4,095-DoF DPW-Tree CONTINUOUS Round-Trip (Clean + 50/50 Straddle=1 Cross-Pair Blend!)
  for (const straddle of [0, 1]) {
    const bytes = straddle === 0 ? 48000 : 16384;
    const payload = new Uint8Array(crypto.randomBytes(bytes));
    const txSimd = modSimd.createSender(payload, { preset: AirgapPreset.CONTINUOUS, filename: "dpwtree.bin" });
    const txScal = modScal.createSender(payload, { preset: AirgapPreset.CONTINUOUS, filename: "dpwtree.bin" });
    const rxSimd = modSimd.createReceiver({ preset: AirgapPreset.BALANCED, grid: AirgapGrid.AUTO, maxTransferBytes: 131072 });
    const rxScal = modScal.createReceiver({ preset: AirgapPreset.BALANCED, grid: AirgapGrid.AUTO, maxTransferBytes: 131072 });

    const prevSimd = new Uint8Array(fbSimd.byteLength);
    const prevScal = new Uint8Array(fbScal.byteLength);
    const blendSimd = new Uint8Array(fbSimd.byteLength);
    const blendScal = new Uint8Array(fbScal.byteLength);

    try {
      let doneSimd = false;
      let doneScal = false;
      if (straddle === 1) {
        txSimd.renderFrame(0, prevSimd, AirgapPixelFormat.RGBA8);
        txScal.renderFrame(0, prevScal, AirgapPixelFormat.RGBA8);
        ensure(Buffer.compare(prevSimd, prevScal) === 0, "CONTINUOUS frame 0 SIMD128 != Scalar");
      }

      for (let pair = 0; pair < 24 && (!doneSimd || !doneScal); pair++) {
        let inSimd = fbSimd;
        let inScal = fbScal;
        if (straddle === 0) {
          txSimd.renderFrame(pair, fbSimd, AirgapPixelFormat.RGBA8);
          txScal.renderFrame(pair, fbScal, AirgapPixelFormat.RGBA8);
          ensure(Buffer.compare(fbSimd, fbScal) === 0, `CONTINUOUS frame ${pair} SIMD128 != Scalar`);
        } else {
          const fOdd = pair * 2 + 1;
          const fNextEven = pair * 2 + 2;
          txSimd.renderFrame(fOdd, prevSimd, AirgapPixelFormat.RGBA8);
          txScal.renderFrame(fOdd, prevScal, AirgapPixelFormat.RGBA8);
          txSimd.renderFrame(fNextEven, fbSimd, AirgapPixelFormat.RGBA8);
          txScal.renderFrame(fNextEven, fbScal, AirgapPixelFormat.RGBA8);
          ensure(Buffer.compare(prevSimd, prevScal) === 0, `CONTINUOUS odd frame ${fOdd} SIMD128 != Scalar`);
          ensure(Buffer.compare(fbSimd, fbScal) === 0, `CONTINUOUS even frame ${fNextEven} SIMD128 != Scalar`);
          for (let i = 0; i < blendSimd.byteLength; i++) {
            blendSimd[i] = (prevSimd[i] + fbSimd[i] + 1) >> 1;
            blendScal[i] = (prevScal[i] + fbScal[i] + 1) >> 1;
          }
          inSimd = blendSimd;
          inScal = blendScal;
        }

        const stSimd = rxSimd.ingestFrame(inSimd, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        const stScal = rxScal.ingestFrame(inScal, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        ensure(stSimd.status === stScal.status, `CONTINUOUS(s=${straddle}): status mismatch at ${pair}`);
        ensure(stSimd.stripsDecodedThisFrame === stScal.stripsDecodedThisFrame,
               `CONTINUOUS(s=${straddle}): decoded unit count mismatch at ${pair}`);
        ensure(stSimd.detectedPreset === AirgapPreset.CONTINUOUS, `CONTINUOUS(s=${straddle}): auto-detect preset failed`);
        if (stSimd.status === AirgapStatus.COMPLETE) doneSimd = true;
        if (stScal.status === AirgapStatus.COMPLETE) doneScal = true;
      }

      ensure(doneSimd && doneScal, `CONTINUOUS(straddle=${straddle}) failed to complete`);
      const dSimd = rxSimd.diagnostics();
      const dScal = rxScal.diagnostics();
      ensure(dSimd.framesLocked > 0 && dSimd.cornerMask === 0x3ff && dSimd.activeResampleGrid === 64,
             `Unexpected diagnostics on Continuous loopback: ${JSON.stringify(dSimd)}`);
      ensure(JSON.stringify(dSimd.levelDecodedTotal) === JSON.stringify(dScal.levelDecodedTotal),
             "Continuous diagnostics SIMD128 != Scalar");
      ensure(Buffer.compare(rxSimd.copyPayload(), payload) === 0, `CONTINUOUS(s=${straddle}) SIMD128 payload mismatch`);
      ensure(Buffer.compare(rxScal.copyPayload(), payload) === 0, `CONTINUOUS(s=${straddle}) Scalar payload mismatch`);
      console.log(`  WASM E2E Continuous DPW-Tree straddle=${straddle} (${bytes} B): SIMD128 == Scalar BIT-EXACT PASS`);
    } finally {
      txSimd.destroy();
      txScal.destroy();
      rxSimd.destroy();
      rxScal.destroy();
    }
  }

  // 4. Bit-Exact Two-Laptop Adaptive Optical Beacon Handshake (SIMD128 == Scalar)
  {
    const payload = new Uint8Array(crypto.randomBytes(65536));
    const sOpts = {
      preset: AirgapPreset.SAFE,
      grid: AirgapGrid.WIDE_104X60,
      flags: AirgapFlags.ADAPTIVE_STREAM,
      maxCameraWidth: 640,
      maxCameraHeight: 320,
      filename: "duplex.bin",
    };
    const txSimd = modSimd.createSender(payload, sOpts);
    const txScal = modScal.createSender(payload, sOpts);
    const rxSimd = modSimd.createReceiver({ preset: AirgapPreset.BALANCED, grid: AirgapGrid.AUTO, maxTransferBytes: 131072 });
    const rxScal = modScal.createReceiver({ preset: AirgapPreset.BALANCED, grid: AirgapGrid.AUTO, maxTransferBytes: 131072 });

    const bcnSimd = new Uint8Array(640 * 320 * 4);
    const bcnScal = new Uint8Array(640 * 320 * 4);

    try {
      let steppedUpDense = false;
      let steppedDownCoarse = false;
      let autoStopped = false;

      for (let f = 0; f < 32 && !autoStopped; f++) {
        txSimd.renderFrame(f, fbSimd, AirgapPixelFormat.RGBA8);
        txScal.renderFrame(f, fbScal, AirgapPixelFormat.RGBA8);
        ensure(Buffer.compare(fbSimd, fbScal) === 0, `Duplex frame ${f} SIMD128 != Scalar`);

        const stS = rxSimd.ingestFrame(fbSimd, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        const stC = rxScal.ingestFrame(fbScal, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        ensure(stS.status === stC.status && stS.detectedGrid === stC.detectedGrid, `Duplex rx mismatch at f=${f}`);

        let bStateS = rxSimd.feedback();
        let bStateC = rxScal.feedback();
        ensure(bStateS.feedbackBits16 === bStateC.feedbackBits16, `Duplex feedbackBits16 mismatch at f=${f}`);

        // Inject synthetic across-the-room recommendation at f === 3 to verify 1-beacon step DOWN to COARSE in WASM too!
        if (f === 2 && !bStateS.ackDone) {
          bStateS = { ...bStateS, recommendedGrid: AirgapGrid.COARSE_69X40, recommendedPreset: AirgapPreset.SAFE };
          bStateC = { ...bStateC, recommendedGrid: AirgapGrid.COARSE_69X40, recommendedPreset: AirgapPreset.SAFE };
        }

        modSimd.renderBeacon(bStateS, 640, 320, bcnSimd, AirgapPixelFormat.RGBA8);
        modScal.renderBeacon(bStateC, 640, 320, bcnScal, AirgapPixelFormat.RGBA8);
        ensure(Buffer.compare(bcnSimd, bcnScal) === 0, `Beacon RGBA SIMD128 != Scalar at f=${f}`);

        const fbResS = txSimd.ingestBeacon(bcnSimd, 640, 320, AirgapPixelFormat.RGBA8);
        const fbResC = txScal.ingestBeacon(bcnScal, 640, 320, AirgapPixelFormat.RGBA8);
        ensure(JSON.stringify(fbResS) === JSON.stringify(fbResC), `ingestBeacon result SIMD128 != Scalar at f=${f}`);
        ensure(fbResS.beaconDetected, `Expected return beacon detected at f=${f}`);

        if (fbResS.activeGrid === AirgapGrid.DENSE_208X120) steppedUpDense = true;
        if (fbResS.activeGrid === AirgapGrid.COARSE_69X40) steppedDownCoarse = true;
        if (fbResS.transferComplete) autoStopped = true;
      }

      ensure(steppedUpDense, "Expected WASM duplex handshake to step UP to DENSE_208X120");
      ensure(steppedDownCoarse, "Expected WASM duplex handshake to step DOWN to COARSE_69X40");
      ensure(autoStopped, "Expected WASM duplex handshake to auto-stop on verified SHA-256 ACK");
      ensure(Buffer.compare(rxSimd.copyPayload(), payload) === 0, "Duplex payload mismatch");
      console.log("  WASM Duplex 2-Laptop Adaptive Beacon Handshake (64 KiB): SIMD128 == Scalar BIT-EXACT PASS");
    } finally {
      txSimd.destroy();
      txScal.destroy();
      rxSimd.destroy();
      rxScal.destroy();
    }
  }

  // 5. [R4-AIR-P1-02] WASM-Memory-Backed TypedArray Views Surviving memory.grow() +
  //    B-BUG-P2-34 32 MiB createSender + AG-P0-01 frameSeq=600 Cold-Join Continuous Parity!
  {
    expectThrows(() => modSimd.createSender(new Uint8Array(16), { preset: -1 }), RangeError, "negative preset opt");
    expectThrows(() => modSimd.createSender(new Uint8Array(16), { sessionSeed: NaN }), RangeError, "NaN sessionSeed opt");
    expectThrows(() => modSimd.createReceiver({ grid: 1.5 }), RangeError, "non-integer grid opt");

    // Fresh WASM module instance (initial small linear memory) to guarantee memory.grow() detaches caller views!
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
      const wasmBackedPayload = new Uint8Array(modFresh.exports.memory.buffer, wasmPtr, 6144);
      const wasmBackedI16 = new Int16Array(modFresh.exports.memory.buffer, wasmPtr + 6144, 64);
      for (let i = 0; i < 64; i++) wasmBackedI16[i] = (i * 37) - 1000;

      // sha256, crc32c, fwht8x8 on WASM-backed views
      const hWasmView = modFresh.sha256(wasmBackedPayload);
      const hJsView = modSimd.sha256(jsPayload);
      ensure(Buffer.compare(hWasmView, hJsView) === 0, "sha256 WASM-backed view mismatch");
      ensure(modFresh.crc32c(wasmBackedPayload) === modSimd.crc32c(jsPayload), "crc32c WASM-backed view mismatch");
      const wRes = modFresh.fwht8x8(wasmBackedI16);
      ensure(wRes.length === 64, "fwht8x8 WASM-backed view failed");

      // Allocate a 4 MiB WASM-backed payload view inside fresh memory so createSender MUST trigger memory.grow()!
      const bigPtr = modFresh.exports.malloc(4 * 1024 * 1024) >>> 0;
      ensure(bigPtr !== 0, "malloc(4 MiB) inside fresh WASM memory");
      const prevBuf = modFresh.exports.memory.buffer;
      const bigWasmView = new Uint8Array(prevBuf, bigPtr, 4 * 1024 * 1024);
      bigWasmView[0] = 0xAA;
      bigWasmView[4 * 1024 * 1024 - 1] = 0x55;
      txBig = modFresh.createSender(bigWasmView, { preset: AirgapPreset.TURBO, filename: "big4m.bin" });
      ensure(modFresh.exports.memory.buffer !== prevBuf && bigWasmView.byteLength === 0,
             "Expected createSender(4 MiB WASM view) to trigger memory.grow() and detach bigWasmView");
      ensure(txBig.manifest().fileBytes === 4 * 1024 * 1024, "4 MiB detached-view manifest mismatch");
      txBig.destroy();
      txBig = null;
      modFresh.exports.free(bigPtr);

      const freshWasmPayload = new Uint8Array(modFresh.exports.memory.buffer, wasmPtr, 6144);
      txWasm = modFresh.createSender(freshWasmPayload, {
        preset: AirgapPreset.CONTINUOUS,
        maxTransferBytes: 131072,
        filename: "grow.bin",
      });
      txScal = modScal.createSender(jsPayload, {
        preset: AirgapPreset.CONTINUOUS,
        maxTransferBytes: 131072,
        filename: "grow.bin",
      });
      ensure(txWasm.manifest().sha256Hex === txScal.manifest().sha256Hex, "WASM-backed createSender manifest SHA-256 mismatch after memory.grow()!");

      // Cold-join starting at frameSeq = 600 (> 8.53 s AG-P0-01 pilot boundary!)
      rxSimd = modSimd.createReceiver({ preset: AirgapPreset.BALANCED, grid: AirgapGrid.AUTO, maxTransferBytes: 131072 });
      rxScal = modScal.createReceiver({ preset: AirgapPreset.BALANCED, grid: AirgapGrid.AUTO, maxTransferBytes: 131072 });
      let doneS = false;
      let doneC = false;
      for (let f = 600; f < 616 && (!doneS || !doneC); f++) {
        txWasm.renderFrame(f, fbSimd, AirgapPixelFormat.RGBA8);
        txScal.renderFrame(f, fbScal, AirgapPixelFormat.RGBA8);
        ensure(Buffer.compare(fbSimd, fbScal) === 0, `Cold-join frame ${f} SIMD128 != Scalar`);
        const stS = rxSimd.ingestFrame(fbSimd, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        const stC = rxScal.ingestFrame(fbScal, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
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

    // B-BUG-P2-34: Full 32 MiB (33,554,432 B) createSender without default maxTransferBytes + 4096 overflow!
    const full32M = new Uint8Array(33554432);
    full32M[0] = 0x42;
    full32M[33554431] = 0x99;
    const s32 = modSimd.createSender(full32M, { preset: AirgapPreset.TURBO, filename: "32mib.bin" });
    try {
      ensure(s32.manifest().fileBytes === 33554432, "32 MiB manifest fileBytes mismatch");
    } finally {
      s32.destroy();
    }
    console.log("  WASM Detached-Buffer Growth Safety, 32 MiB Boundary & frameSeq=600 Cold-Join: PASS");
  }


  // 6. V8 WASM SIMD128 1080x768 Continuous Latency Gate (<= 8.0 ms/frame) & frameSeq=65536 Rollover Parity
  {
    const camW = 1080, camH = 768;
    const dw = 796, dh = 460, x0 = 142, y0 = 154; // ~30.6 px/tile mobile viewport
    const payload = new Uint8Array(crypto.randomBytes(16384));
    const tx = modSimd.createSender(payload, { preset: AirgapPreset.CONTINUOUS, filename: "lat.bin" });
    const rxSimd = modSimd.createReceiver({ preset: AirgapPreset.CONTINUOUS, maxCameraWidth: camW, maxCameraHeight: camH, maxTransferBytes: 65536 });
    const rxScal = modScal.createReceiver({ preset: AirgapPreset.CONTINUOUS, maxCameraWidth: camW, maxCameraHeight: camH, maxTransferBytes: 65536 });
    try {
      const disp = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4);
      const camFrames = [];
      for (let f = 0; f < 16; f++) {
        tx.renderFrame(65534 + f, disp, AirgapPixelFormat.RGBA8);
        const cam = new Uint8Array(camW * camH * 4);
        cam.fill(20);
        for (let cy = 0; cy < camH; cy++) {
          for (let cx = 0; cx < camW; cx++) {
            cam[(cy * camW + cx) * 4 + 3] = 255;
          }
        }
        // Box-area downsample 1664x960 -> 796x460 inside 1080x768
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
      const rxWarm = modSimd.createReceiver({ preset: AirgapPreset.CONTINUOUS, maxCameraWidth: camW, maxCameraHeight: camH, maxTransferBytes: 65536 });
      for (let i = 0; i < 4; i++) rxWarm.ingestFrame(camFrames[i], camW, camH);
      rxWarm.destroy();

      const times = [];
      let doneS = false, doneC = false;
      for (let i = 0; i < camFrames.length; i++) {
        const t0 = performance.now();
        const stS = rxSimd.ingestFrame(camFrames[i], camW, camH);
        times.push(performance.now() - t0);
        const stC = rxScal.ingestFrame(camFrames[i], camW, camH);
        ensure(stS.status === stC.status && stS.stripsDecodedThisFrame === stC.stripsDecodedThisFrame,
               `1080x768 SIMD128 != Scalar parity mismatch at frameSeq=${65534 + i}`);
        if (stS.status === AirgapStatus.COMPLETE) doneS = true;
        if (stC.status === AirgapStatus.COMPLETE) doneC = true;
        if (doneS && doneC) break;
      }
      ensure(doneS && doneC, "1080x768 frameSeq=65534.. rollover failed to complete");
      ensure(Buffer.compare(rxSimd.copyPayload(), payload) === 0, "1080x768 payload mismatch");
      const steady = times.length > 1 ? times.slice(1) : times;
      const steadyMeanMs = steady.reduce((a, b) => a + b, 0) / steady.length;
      console.log(`  WASM SIMD128 1080x768 Continuous Latency (${steadyMeanMs.toFixed(2)} ms/frame <= 3.50 ms) & frameSeq=65536 Rollover: PASS`);
      ensure(steadyMeanMs <= 3.5, `WASM SIMD128 1080x768 steady latency ${steadyMeanMs.toFixed(2)} ms exceeded 3.50 ms budget`);
    } finally {
      tx.destroy();
      rxSimd.destroy();
      rxScal.destroy();
    }
  }

  // 7. Upper-Left Close-Up -> Full-Screen Pull-Back + 18 FPS + Live-iPhone 1080x952 (DN 79..247, alpha=0.342) >=95% Lock & Shell SNR Parity
  {
    const camW = 1080, camH = 952;
    const payload = new Uint8Array(crypto.randomBytes(36864));
    const tx = modSimd.createSender(payload, { preset: AirgapPreset.CONTINUOUS, filename: "iphone.bin" });
    const rxSimd = modSimd.createReceiver({ preset: AirgapPreset.BALANCED, grid: AirgapGrid.AUTO, maxCameraWidth: 1280, maxCameraHeight: 960, maxTransferBytes: 65536 });
    const rxScal = modScal.createReceiver({ preset: AirgapPreset.BALANCED, grid: AirgapGrid.AUTO, maxCameraWidth: 1280, maxCameraHeight: 960, maxTransferBytes: 65536 });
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
        // 18.1 FPS RX against 60 Hz TX starting at 4088 (crosses 4095 -> 4096 mod-3 epoch wrap!)
        const bf = 4088 + Math.floor(cap * 3.315);
        tx.renderFrame(bf, f0, AirgapPixelFormat.RGBA8);
        tx.renderFrame(bf + 1, f1, AirgapPixelFormat.RGBA8);
        for (let i = 0; i < f0.byteLength; i += 4) {
          for (let c = 0; c < 3; c++) {
            const v = (1.0 - 0.342) * f0[i + c] + 0.342 * f1[i + c];
            fb[i + c] = Math.max(0, Math.min(255, Math.round(79.0 + (v / 255.0) * (247.0 - 79.0))));
          }
          fb[i + 3] = 255;
        }

        if (cap < 3) {
          // Upper-left close-up filling entire 1080x952 viewport (~120 px/tile)
          renderSubRectToCam(fb, 0, 0, 560, 490, cam, camW, camH, 0, 0, camW, camH);
        } else if (cap < 7) {
          // Smooth pull-back to full-screen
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

        const stS = rxSimd.ingestFrame(cam, camW, camH);
        const stC = rxScal.ingestFrame(cam, camW, camH);
        ensure(stS.status === stC.status && stS.anchorsDetected === stC.anchorsDetected &&
               stS.stripsDecodedThisFrame === stC.stripsDecodedThisFrame,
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

  // 8. [AG-P0-01 / AG-P0-02 / AG-P1-WASM] Zero-Option Continuous Default (> 1 MiB Payload Cap Parity)
  //    & Premature DONE Beacon Rejection Gate
  {
    const bigBytes = 1100000; // > 1 MiB (1,048,576 B) old createReceiver cap!
    const bigPayload = new Uint8Array(bigBytes);
    for (let i = 0; i < bigBytes; i++) bigPayload[i] = (i * 73 + (i >>> 10) * 19 + 7) & 0xff;

    const txDef = modSimd.createSender(bigPayload);
    const rxDef = modSimd.createReceiver();
    try {
      ensure(txDef.manifest().preset === AirgapPreset.CONTINUOUS,
             `Expected default createSender preset=CONTINUOUS, got ${txDef.manifest().preset}`);
      ensure(txDef.manifest().fileBytes === bigBytes, "1.1 MiB default sender manifest mismatch");

      let done = false;
      for (let f = 0; f < 270 && !done; f++) {
        txDef.renderFrame(f, fbSimd, AirgapPixelFormat.RGBA8);
        const st = rxDef.ingestFrame(fbSimd, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        ensure(st.status >= 0, `1.1 MiB default transfer error at frame ${f}: ${st.status}`);
        if (st.status === AirgapStatus.COMPLETE) done = true;
      }
      ensure(done, "1.1 MiB zero-option Continuous transfer failed to complete (createReceiver maxTransferBytes cap mismatch)");
      ensure(Buffer.compare(rxDef.copyPayload(), bigPayload) === 0, "1.1 MiB zero-option payload SHA-256 mismatch");
    } finally {
      txDef.destroy();
      rxDef.destroy();
    }

    // Premature DONE beacon rejection on 50,000 B Continuous + ADAPTIVE_STREAM sender
    const p50k = new Uint8Array(crypto.randomBytes(50000));
    const txAda = modSimd.createSender(p50k, {
      flags: AirgapFlags.ADAPTIVE_STREAM,
      maxCameraWidth: 640,
      maxCameraHeight: 320,
    });
    try {
      const man = txAda.manifest();
      const tag10 = ((man.sha256[0] << 2) | (man.sha256[1] >>> 6)) & 0x3ff;
      const bcn = modSimd.renderBeacon({
        recommendedGrid: AirgapGrid.COARSE_69X40,
        recommendedPreset: AirgapPreset.SAFE,
        rxLocked: true,
        ackDone: true,
        sha256Tag: tag10,
      }, 640, 320);

      // Frame 0 (8,552 B < 50,000 B): colliding DONE beacon MUST NOT trigger transferComplete or gridOrPresetChanged!
      txAda.renderFrame(0, fbSimd, AirgapPixelFormat.RGBA8);
      const r0 = txAda.ingestBeacon(bcn, 640, 320);
      ensure(r0.beaconDetected && !r0.transferComplete && !r0.gridOrPresetChanged,
             `Unexpected early Continuous DONE completion after 1 frame: ${JSON.stringify(r0)}`);

      for (let f = 1; f < 6; f++) txAda.renderFrame(f, fbSimd, AirgapPixelFormat.RGBA8);
      const r6 = txAda.ingestBeacon(bcn, 640, 320);
      ensure(r6.beaconDetected && r6.transferComplete && !r6.gridOrPresetChanged && r6.status === AirgapStatus.COMPLETE,
             `Expected Continuous DONE completion after 6 frames (51,312 >= 50,000 B): ${JSON.stringify(r6)}`);
    } finally {
      txAda.destroy();
    }
    console.log("  WASM Zero-Option Continuous Default (1.1 MiB > 1 MiB Cap) & Premature DONE Rejection: PASS");
  }

  console.log("test_node.mjs: ALL WASM SIMD128 == SCALAR & HOSTILE CONTRACT GATES PASSED");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
