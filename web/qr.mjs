/*
 * purrfec-airgap — Zero-Dependency Pure-JS ISO/IEC 18004 QR Code Encoder (Model 2, Byte Mode, EC Level M)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Self-contained offline QR encoder (Versions 1..10, EC-M, full 8-mask N1..N4 penalty search)
 * with Strict-CSP-safe crisp <svg> DOM generation (zero inline style="" attributes, zero innerHTML).
 */

const GF_EXP = new Uint8Array(512);
const GF_LOG = new Uint8Array(256);
{
  let x = 1;
  for (let i = 0; i < 255; i++) {
    GF_EXP[i] = x;
    GF_EXP[i + 255] = x;
    GF_LOG[x] = i;
    x <<= 1;
    if (x & 0x100) x ^= 0x11d;
  }
}

function gfMul(a, b) {
  return (a === 0 || b === 0) ? 0 : GF_EXP[GF_LOG[a] + GF_LOG[b]];
}

function rsGeneratorPoly(ecLen) {
  let poly = new Uint8Array([1]);
  for (let i = 0; i < ecLen; i++) {
    const root = GF_EXP[i];
    const next = new Uint8Array(poly.length + 1);
    for (let j = 0; j < poly.length; j++) {
      next[j] ^= poly[j];
      next[j + 1] ^= gfMul(poly[j], root);
    }
    poly = next;
  }
  return poly.subarray(1);
}

function rsComputeParity(data, ecLen) {
  const gen = rsGeneratorPoly(ecLen);
  const rem = new Uint8Array(ecLen);
  for (let i = 0; i < data.length; i++) {
    const fb = data[i] ^ rem[0];
    rem.copyWithin(0, 1);
    rem[ecLen - 1] = 0;
    if (fb !== 0) {
      for (let j = 0; j < ecLen; j++) {
        rem[j] ^= gfMul(gen[j], fb);
      }
    }
  }
  return rem;
}

// ISO/IEC 18004 Annex E Table E.1 alignment centers for Versions 1..10
const ALIGN_CENTERS = [
  [],
  [6, 18],
  [6, 22],
  [6, 26],
  [6, 30],
  [6, 34],
  [6, 22, 38],
  [6, 24, 42],
  [6, 26, 46],
  [6, 28, 50],
];

// ISO/IEC 18004 Table 9 [parityBytes, totalBlocks] for EC Level M (Versions 1..10)
const TABLE9_EC_M = [
  [10, 1], // QR size 1
  [16, 1], // QR size 2
  [26, 1], // V3
  [18, 2], // V4
  [24, 2], // V5
  [16, 4], // V6
  [18, 4], // V7
  [22, 4], // V8
  [22, 5], // V9
  [26, 5], // V10
];

function buildFunctionMap(version) {
  const dim = 17 + 4 * version;
  const isFunc = new Uint8Array(dim * dim);
  const baseGrid = new Uint8Array(dim * dim);

  const paintFinder = (r0, c0) => {
    for (let dr = 0; dr < 7; dr++) {
      for (let dc = 0; dc < 7; dc++) {
        const dark =
          dr === 0 || dr === 6 || dc === 0 || dc === 6 ||
          (dr >= 2 && dr <= 4 && dc >= 2 && dc <= 4);
        const idx = (r0 + dr) * dim + (c0 + dc);
        isFunc[idx] = 1;
        if (dark) baseGrid[idx] = 1;
      }
    }
  };

  // Reserve 3 finder + separator + format regions
  for (let r = 0; r < 9; r++) {
    for (let c = 0; c < 9; c++) isFunc[r * dim + c] = 1;
    for (let c = dim - 8; c < dim; c++) isFunc[r * dim + c] = 1;
  }
  for (let r = dim - 8; r < dim; r++) {
    for (let c = 0; c < 9; c++) isFunc[r * dim + c] = 1;
  }

  paintFinder(0, 0);
  paintFinder(0, dim - 7);
  paintFinder(dim - 7, 0);

  // Timing patterns on row 6 and col 6
  for (let i = 8; i + 8 < dim; i++) {
    const dark = (i & 1) === 0 ? 1 : 0;
    isFunc[6 * dim + i] = 1;
    isFunc[i * dim + 6] = 1;
    baseGrid[6 * dim + i] = dark;
    baseGrid[i * dim + 6] = dark;
  }

  // Dark module at (4*V + 9, 8) = (dim - 8, 8)
  isFunc[(dim - 8) * dim + 8] = 1;
  baseGrid[(dim - 8) * dim + 8] = 1;

  // Version information blocks (V >= 7)
  if (version >= 7) {
    for (let r = 0; r < 6; r++) {
      for (let c = dim - 11; c < dim - 8; c++) isFunc[r * dim + c] = 1;
    }
    for (let r = dim - 11; r < dim - 8; r++) {
      for (let c = 0; c < 6; c++) isFunc[r * dim + c] = 1;
    }
  }

  // Alignment patterns
  const centers = ALIGN_CENTERS[version - 1];
  const kAl = centers.length;
  for (let ir = 0; ir < kAl; ir++) {
    const ar = centers[ir];
    for (let ic = 0; ic < kAl; ic++) {
      if ((ir === 0 && ic === 0) || (ir === 0 && ic + 1 === kAl) || (ir + 1 === kAl && ic === 0)) {
        continue;
      }
      const ac = centers[ic];
      for (let dr = -2; dr <= 2; dr++) {
        for (let dc = -2; dc <= 2; dc++) {
          const idx = (ar + dr) * dim + (ac + dc);
          isFunc[idx] = 1;
          const dark = dr === -2 || dr === 2 || dc === -2 || dc === 2 || (dr === 0 && dc === 0);
          baseGrid[idx] = dark ? 1 : 0;
        }
      }
    }
  }

  let rawModules = 0;
  for (let i = 0; i < isFunc.length; i++) {
    if (!isFunc[i]) rawModules++;
  }
  return { dim, isFunc, baseGrid, rawModules };
}

function paintFormatAndVersion(grid, dim, version, maskPattern) {
  // EC Level M format indicator bits = 00 (0)
  const data5 = maskPattern & 7;
  let rem10 = data5 << 10;
  for (let bit = 14; bit >= 10; bit--) {
    if ((rem10 >> bit) & 1) {
      rem10 ^= 0x537 << (bit - 10);
    }
  }
  const fmt15 = ((data5 << 10) ^ rem10) ^ 0x5412;
  const fbit = (k) => (fmt15 >> k) & 1;

  // Copy 1: top-left around finder & timing row/col 6
  grid[8 * dim + 0] = fbit(14);
  grid[8 * dim + 1] = fbit(13);
  grid[8 * dim + 2] = fbit(12);
  grid[8 * dim + 3] = fbit(11);
  grid[8 * dim + 4] = fbit(10);
  grid[8 * dim + 5] = fbit(9);
  grid[8 * dim + 7] = fbit(8);
  grid[8 * dim + 8] = fbit(7);
  grid[7 * dim + 8] = fbit(6);
  grid[5 * dim + 8] = fbit(5);
  grid[4 * dim + 8] = fbit(4);
  grid[3 * dim + 8] = fbit(3);
  grid[2 * dim + 8] = fbit(2);
  grid[1 * dim + 8] = fbit(1);
  grid[0 * dim + 8] = fbit(0);

  // Copy 2: bottom-left col 8 (bits 14..8) + top-right row 8 (bits 7..0)
  for (let i = 0; i < 7; i++) {
    grid[(dim - 1 - i) * dim + 8] = fbit(14 - i);
  }
  for (let i = 0; i < 8; i++) {
    grid[8 * dim + (dim - 8 + i)] = fbit(7 - i);
  }

  if (version >= 7) {
    let rem12 = version << 12;
    for (let bit = 17; bit >= 12; bit--) {
      if ((rem12 >> bit) & 1) {
        rem12 ^= 0x1f25 << (bit - 12);
      }
    }
    const ver18 = (version << 12) ^ rem12;
    for (let i = 0; i < 18; i++) {
      const vb = (ver18 >> i) & 1;
      const a = dim - 11 + (i % 3);
      const b = Math.floor(i / 3);
      grid[a * dim + b] = vb;
      grid[b * dim + a] = vb;
    }
  }
}

function qrMaskBit(maskPattern, r, c) {
  switch (maskPattern) {
    case 0: return ((r + c) & 1) === 0;
    case 1: return (r & 1) === 0;
    case 2: return (c % 3) === 0;
    case 3: return ((r + c) % 3) === 0;
    case 4: return (((r >> 1) + Math.floor(c / 3)) & 1) === 0;
    case 5: return (((r * c) & 1) + ((r * c) % 3)) === 0;
    case 6: return ((((r * c) & 1) + ((r * c) % 3)) & 1) === 0;
    case 7: return ((((r + c) & 1) + ((r * c) % 3)) & 1) === 0;
    default: return false;
  }
}

function computePenaltyScore(grid, dim) {
  let score = 0;

  // N1: 5+ consecutive same-color modules in rows & columns
  for (let r = 0; r < dim; r++) {
    let runColor = grid[r * dim];
    let runLen = 1;
    for (let c = 1; c < dim; c++) {
      const v = grid[r * dim + c];
      if (v === runColor) {
        runLen++;
      } else {
        if (runLen >= 5) score += 3 + (runLen - 5);
        runColor = v;
        runLen = 1;
      }
    }
    if (runLen >= 5) score += 3 + (runLen - 5);
  }
  for (let c = 0; c < dim; c++) {
    let runColor = grid[c];
    let runLen = 1;
    for (let r = 1; r < dim; r++) {
      const v = grid[r * dim + c];
      if (v === runColor) {
        runLen++;
      } else {
        if (runLen >= 5) score += 3 + (runLen - 5);
        runColor = v;
        runLen = 1;
      }
    }
    if (runLen >= 5) score += 3 + (runLen - 5);
  }

  // N2: 2x2 solid blocks
  for (let r = 0; r + 1 < dim; r++) {
    for (let c = 0; c + 1 < dim; c++) {
      const v = grid[r * dim + c];
      if (v === grid[r * dim + c + 1] && v === grid[(r + 1) * dim + c] && v === grid[(r + 1) * dim + c + 1]) {
        score += 3;
      }
    }
  }

  // N3: 1:1:3:1:1 finder-like patterns bordered by 4 light modules
  for (let r = 0; r < dim; r++) {
    let bits = 0;
    for (let c = 0; c < dim; c++) {
      bits = ((bits << 1) & 0x7ff) | grid[r * dim + c];
      if (c >= 10 && (bits === 0x05d || bits === 0x5d0)) {
        score += 40;
      }
    }
  }
  for (let c = 0; c < dim; c++) {
    let bits = 0;
    for (let r = 0; r < dim; r++) {
      bits = ((bits << 1) & 0x7ff) | grid[r * dim + c];
      if (r >= 10 && (bits === 0x05d || bits === 0x5d0)) {
        score += 40;
      }
    }
  }

  // N4: dark/light balance
  let darkCount = 0;
  const total = dim * dim;
  for (let i = 0; i < total; i++) darkCount += grid[i];
  const k = Math.floor(Math.abs(darkCount * 20 - total * 10) / total);
  score += k * 10;

  return score;
}

export function encodeQrMatrix(text, forcedMask = -1) {
  const bytes = typeof text === "string" ? new TextEncoder().encode(text) : Uint8Array.from(text);

  let chosen = null;
  for (let version = 1; version <= 10; version++) {
    const fmap = buildFunctionMap(version);
    const totalCodewords = fmap.rawModules >> 3;
    const [parityBytes, totalBlocks] = TABLE9_EC_M[version - 1];
    const dataBytes = totalCodewords - parityBytes * totalBlocks;
    const ccBits = version <= 9 ? 8 : 16;
    const neededBits = 4 + ccBits + bytes.length * 8;
    if (neededBits <= dataBytes * 8) {
      chosen = { version, ...fmap, totalCodewords, parityBytes, totalBlocks, dataBytes, ccBits };
      break;
    }
  }
  if (!chosen) {
    throw new RangeError(`QR payload too long for Versions 1..10 EC-M (${bytes.length} bytes)`);
  }

  const { version, dim, isFunc, baseGrid, totalCodewords, parityBytes, totalBlocks, dataBytes, ccBits } = chosen;

  // Build Byte-mode data codewords
  const dataCw = new Uint8Array(dataBytes);
  let bitPos = 0;
  const pushBits = (val, count) => {
    for (let i = count - 1; i >= 0; i--) {
      if ((val >> i) & 1) {
        dataCw[bitPos >> 3] |= 1 << (7 - (bitPos & 7));
      }
      bitPos++;
    }
  };
  pushBits(0b0100, 4);
  pushBits(bytes.length, ccBits);
  for (let i = 0; i < bytes.length; i++) {
    pushBits(bytes[i], 8);
  }
  const maxDataBits = dataBytes * 8;
  const termBits = Math.min(4, maxDataBits - bitPos);
  pushBits(0, termBits);
  if ((bitPos & 7) !== 0) {
    pushBits(0, 8 - (bitPos & 7));
  }
  let padToggle = 0;
  for (let byteIdx = bitPos >> 3; byteIdx < dataBytes; byteIdx++) {
    dataCw[byteIdx] = (padToggle++ & 1) === 0 ? 0xec : 0x11;
  }

  // Split into Group 1 & Group 2 RS blocks and interleave
  const k1 = Math.floor(dataBytes / totalBlocks);
  const g2 = dataBytes % totalBlocks;
  const g1 = totalBlocks - g2;
  const k2 = k1 + 1;

  const dataBlocks = [];
  const parityBlocks = [];
  let offset = 0;
  for (let b = 0; b < totalBlocks; b++) {
    const kLen = b < g1 ? k1 : k2;
    const blk = dataCw.subarray(offset, offset + kLen);
    offset += kLen;
    dataBlocks.push(blk);
    parityBlocks.push(rsComputeParity(blk, parityBytes));
  }

  const interleaved = new Uint8Array(totalCodewords);
  let cwIdx = 0;
  for (let pos = 0; pos < k1; pos++) {
    for (let b = 0; b < totalBlocks; b++) {
      interleaved[cwIdx++] = dataBlocks[b][pos];
    }
  }
  for (let b = g1; b < totalBlocks; b++) {
    interleaved[cwIdx++] = dataBlocks[b][k1];
  }
  for (let pcol = 0; pcol < parityBytes; pcol++) {
    for (let b = 0; b < totalBlocks; b++) {
      interleaved[cwIdx++] = parityBlocks[b][pcol];
    }
  }

  const buildCandidate = (maskPattern) => {
    const grid = new Uint8Array(baseGrid);
    paintFormatAndVersion(grid, dim, version, maskPattern);
    const totalDataBits = totalCodewords * 8;
    let bitCursor = 0;
    let upward = true;

    for (let col = dim - 1; col > 0; col -= 2) {
      if (col === 6) col = 5;
      for (let step = 0; step < dim; step++) {
        const r = upward ? (dim - 1 - step) : step;
        for (let dc = 0; dc < 2; dc++) {
          const c = col - dc;
          const idx = r * dim + c;
          if (isFunc[idx]) continue;
          let bit = 0;
          if (bitCursor < totalDataBits) {
            bit = (interleaved[bitCursor >> 3] >> (7 - (bitCursor & 7))) & 1;
            bitCursor++;
          }
          if (qrMaskBit(maskPattern, r, c)) {
            bit ^= 1;
          }
          grid[idx] = bit;
        }
      }
      upward = !upward;
    }
    return grid;
  };

  if (forcedMask >= 0 && forcedMask <= 7) {
    return { version, size: dim, mask: forcedMask, modules: buildCandidate(forcedMask), dataCodewords: dataCw };
  }

  let bestMask = 0;
  let bestScore = Infinity;
  let bestGrid = null;
  for (let mask = 0; mask < 8; mask++) {
    const candidate = buildCandidate(mask);
    const score = computePenaltyScore(candidate, dim);
    if (score < bestScore) {
      bestScore = score;
      bestMask = mask;
      bestGrid = candidate;
    }
  }
  return { version, size: dim, mask: bestMask, modules: bestGrid, dataCodewords: dataCw };
}

export function createQrSvgElement(text, { quietModules = 4, targetPx = 112 } = {}) {
  const { size, modules } = encodeQrMatrix(text);
  const quiet = Math.max(4, quietModules | 0);
  const total = size + quiet * 2;
  const modPx = Math.max(2, Math.round(targetPx / total));
  const svgPx = total * modPx;
  const SVG_NS = "http://www.w3.org/2000/svg";

  const svg = document.createElementNS(SVG_NS, "svg");
  svg.setAttribute("xmlns", SVG_NS);
  svg.setAttribute("viewBox", `0 0 ${total} ${total}`);
  svg.setAttribute("width", String(svgPx));
  svg.setAttribute("height", String(svgPx));
  svg.setAttribute("shape-rendering", "crispEdges");
  svg.setAttribute("aria-hidden", "true");

  const bg = document.createElementNS(SVG_NS, "rect");
  bg.setAttribute("width", String(total));
  bg.setAttribute("height", String(total));
  bg.setAttribute("fill", "#ffffff");
  svg.appendChild(bg);

  let d = "";
  for (let r = 0; r < size; r++) {
    let c = 0;
    while (c < size) {
      if (!modules[r * size + c]) {
        c++;
        continue;
      }
      let run = 1;
      while (c + run < size && modules[r * size + c + run]) {
        run++;
      }
      d += `M${c + quiet} ${r + quiet}h${run}v1h-${run}z`;
      c += run;
    }
  }

  const fg = document.createElementNS(SVG_NS, "path");
  fg.setAttribute("d", d);
  fg.setAttribute("fill", "#000000");
  svg.appendChild(fg);

  return svg;
}
