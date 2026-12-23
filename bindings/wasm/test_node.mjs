import zlib from "node:zlib";
/*
 * purrfec-airgap (AIRGAP_1.0) — Node V8 Bit-Exact SIMD128 == Scalar & Hostile Contract Suite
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
  MAX_WASM_ALLOC,
  AirgapStatus,
  AirgapPreset,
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
  ensure(hdrSyms.length === 24, `Expected 24 header symbols, got ${hdrSyms.length}`);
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
    simdBrotli.byteLength < 550 * 1024 && simdBytes.byteLength < 1536 * 1024,
    `purrfec_airgap_simd128.wasm size regression (${simdBytes.byteLength} B raw, ${simdBrotli.byteLength} B brotli)!`
  );

  const modSimd = await loadAirgapWasm(simdBytes);
  const modScal = await loadAirgapWasm(scalBytes);

  ensure(modSimd.abiVersion() === AIRGAP_ABI_VERSION, "SIMD ABI version mismatch");
  ensure(modScal.abiVersion() === AIRGAP_ABI_VERSION, "Scalar ABI version mismatch");
  ensure(modSimd.versionString() === "1.0.0", "Version string mismatch");
  ensure(modSimd.activeBackend(AirgapBackend.AUTO) === AirgapBackend.WASM_SIMD128, "Expected WASM_SIMD128 active");
  ensure(modScal.activeBackend(AirgapBackend.AUTO) === AirgapBackend.SCALAR, "Expected SCALAR active");

  // 1. Digest & 8x8 FWHT bit-exact parity (SIMD128 == Scalar == Node crypto)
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
  expectThrows(() => modSimd.createSender("bad"), TypeError, "createSender non-Uint8Array");
  expectThrows(
    () => modSimd.createReceiver({ maxTransferBytes: MAX_WASM_ALLOC + 100 }),
    RangeError,
    "createReceiver > MAX_WASM_ALLOC"
  );

  // Post-destroy() / free() UAF throws on every method & getter
  {
    const s = modSimd.createSender(new Uint8Array([1, 2, 3]), { filename: "uaf.bin" });
    ensure(!s.isDestroyed && s.width === AIRGAP_DEFAULT_WIDTH && s.height === AIRGAP_DEFAULT_HEIGHT, "live sender");
    expectThrows(() => s.renderFrame(-1), RangeError, "negative frameSeq");
    expectThrows(() => s.renderFrame(0, new Uint8Array(16)), RangeError, "undersized outBuffer");
    expectThrows(() => s.renderFrame(0, "not-u8"), TypeError, "invalid outBuffer type");
    s.free();
    ensure(s.isDestroyed, "sender marked destroyed");
    s.destroy(); // idempotent double-destroy safe
    expectThrows(() => s.width, Error, "UAF sender.width");
    expectThrows(() => s.height, Error, "UAF sender.height");
    expectThrows(() => s.manifest(), Error, "UAF sender.manifest()");
    expectThrows(() => s.renderFrame(0), Error, "UAF sender.renderFrame()");

    const r = modSimd.createReceiver({ maxTransferBytes: 65536 });
    expectThrows(() => r.ingestFrame("bad", 1664, 960), TypeError, "non-Uint8Array frame");
    expectThrows(() => r.ingestFrame(new Uint8Array(100), 1664, 960), RangeError, "undersized frame");
    r.destroy();
    ensure(r.isDestroyed, "receiver marked destroyed");
    r.free(); // idempotent
    expectThrows(() => r.reset(), Error, "UAF receiver.reset()");
    expectThrows(() => r.ingestFrame(new Uint8Array(1664 * 960 * 4), 1664, 960), Error, "UAF receiver.ingestFrame()");
    expectThrows(() => r.manifest(), Error, "UAF receiver.manifest()");
    expectThrows(() => r.copyPayload(), Error, "UAF receiver.copyPayload()");
  }

  // 3. Bit-Exact End-to-End Optical Round-Trip Parity (SIMD128 == Scalar across Safe, Balanced, Turbo!)
  const presets = [
    { id: AirgapPreset.SAFE, name: "Safe", bytes: 4200 },
    { id: AirgapPreset.BALANCED, name: "Balanced", bytes: 18000 },
    { id: AirgapPreset.TURBO, name: "Turbo", bytes: 36000 },
  ];

  const fbSimd = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4);
  const fbScal = new Uint8Array(AIRGAP_DEFAULT_WIDTH * AIRGAP_DEFAULT_HEIGHT * 4);

  for (const tc of presets) {
    const payload = new Uint8Array(crypto.randomBytes(tc.bytes));
    const txSimd = modSimd.createSender(payload, { preset: tc.id, filename: `${tc.name}.dat` });
    const txScal = modScal.createSender(payload, { preset: tc.id, filename: `${tc.name}.dat` });
    // Initialize receivers with BALANCED to test automatic preset detection in WASM too!
    const rxSimd = modSimd.createReceiver({ preset: AirgapPreset.BALANCED, maxTransferBytes: 131072 });
    const rxScal = modScal.createReceiver({ preset: AirgapPreset.BALANCED, maxTransferBytes: 131072 });

    try {
      let doneSimd = false;
      let doneScal = false;
      for (let f = 0; f < 16 && (!doneSimd || !doneScal); f++) {
        txSimd.renderFrame(f, fbSimd, AirgapPixelFormat.RGBA8);
        txScal.renderFrame(f, fbScal, AirgapPixelFormat.RGBA8);
        ensure(Buffer.compare(fbSimd, fbScal) === 0, `${tc.name}: rendered RGBA frame ${f} SIMD128 != Scalar`);

        const stSimd = rxSimd.ingestFrame(fbSimd, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        const stScal = rxScal.ingestFrame(fbScal, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
        ensure(stSimd.status === stScal.status, `${tc.name}: status mismatch on frame ${f}`);
        ensure(stSimd.stripsDecodedThisFrame === stScal.stripsDecodedThisFrame, `${tc.name}: strip count mismatch`);
        ensure(stSimd.anchorsDetected === 4, `${tc.name}: expected 4 anchors`);
        ensure(stSimd.detectedPreset === tc.id, `${tc.name}: auto-detected preset mismatch`);

        if (stSimd.status === AirgapStatus.COMPLETE) doneSimd = true;
        if (stScal.status === AirgapStatus.COMPLETE) doneScal = true;
      }
      ensure(doneSimd && doneScal, `${tc.name}: failed to complete round-trip`);

      const outSimd = rxSimd.copyPayload();
      const outScal = rxScal.copyPayload();
      ensure(Buffer.compare(outSimd, payload) === 0, `${tc.name}: SIMD128 payload mismatch`);
      ensure(Buffer.compare(outScal, payload) === 0, `${tc.name}: Scalar payload mismatch`);
      console.log(`  WASM E2E ${tc.name.padEnd(10)} (${tc.bytes} B): SIMD128 == Scalar BIT-EXACT PASS`);
    } finally {
      txSimd.destroy();
      txScal.destroy();
      rxSimd.destroy();
      rxScal.destroy();
    }
  }

  console.log("test_node.mjs: ALL WASM SIMD128 == SCALAR & HOSTILE CONTRACT GATES PASSED");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
