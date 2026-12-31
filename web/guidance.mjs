/*
 * purrfec-airgap (AIRGAP_1.0) — Receiver Live Guidance, 16:9 Coverage Mini-Map,
 * Stuck-Sender Detector & Camera Video-Frame Pacer
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

/**
 * Closed-form Heckbert (1989) projective inverse mapping camera pixel coordinates (x, y)
 * back into normalized [0..1] x [0..1] sender display coordinates from 4 projected display
 * corners [x0,y0, x1,y1, x2,y2, x3,y3] corresponding to (0,0), (1,0), (1,1), (0,1).
 */
export function buildInverseDisplayHomography(cornersXY) {
  if (!cornersXY || cornersXY.length < 8) return null;
  const x0 = Number(cornersXY[0]), y0 = Number(cornersXY[1]);
  const x1 = Number(cornersXY[2]), y1 = Number(cornersXY[3]);
  const x2 = Number(cornersXY[4]), y2 = Number(cornersXY[5]);
  const x3 = Number(cornersXY[6]), y3 = Number(cornersXY[7]);
  if (![x0, y0, x1, y1, x2, y2, x3, y3].every(Number.isFinite)) return null;

  // Reject degenerate or zero-area quads
  const signedArea2 =
    (x0 * y1 - y0 * x1) +
    (x1 * y2 - y1 * x2) +
    (x2 * y3 - y2 * x3) +
    (x3 * y0 - y3 * x0);
  if (Math.abs(signedArea2) < 16.0) return null;

  const dx1 = x1 - x2, dy1 = y1 - y2;
  const dx2 = x3 - x2, dy2 = y3 - y2;
  const sx = x0 - x1 + x2 - x3;
  const sy = y0 - y1 + y2 - y3;
  const det = dx1 * dy2 - dx2 * dy1;
  if (Math.abs(det) < 1e-7) return null;

  let a, b, c, d, e, f, g, h;
  if (Math.abs(sx) < 1e-7 && Math.abs(sy) < 1e-7) {
    g = 0;
    h = 0;
    a = x1 - x0;
    b = x2 - x1;
    c = x0;
    d = y1 - y0;
    e = y2 - y1;
    f = y0;
  } else {
    g = (sx * dy2 - dx2 * sy) / det;
    h = (dx1 * sy - sx * dy1) / det;
    a = x1 - x0 + g * x1;
    b = x3 - x0 + h * x3;
    c = x0;
    d = y1 - y0 + g * y1;
    e = y3 - y0 + h * y3;
    f = y0;
  }

  // Adjugate adj(H) maps camera (x, y, 1) -> w * (u, v, 1)
  const A00 = e - f * h, A01 = c * h - b, A02 = b * f - c * e;
  const A10 = f * g - d, A11 = a - c * g, A12 = c * d - a * f;
  const A20 = d * h - e * g, A21 = b * g - a * h, A22 = a * e - b * d;
  const detH = a * A00 + b * A10 + c * A20;
  if (!Number.isFinite(detH) || Math.abs(detH) < 1e-9) return null;

  return function camToDisplayUv(x, y) {
    const w = A20 * x + A21 * y + A22;
    if (!Number.isFinite(w) || Math.abs(w) < 1e-7) return null;
    const u = (A00 * x + A01 * y + A02) / w;
    const v = (A10 * x + A11 * y + A12) / w;
    if (!Number.isFinite(u) || !Number.isFinite(v) || Math.abs(u) > 8.0 || Math.abs(v) > 8.0) {
      return null;
    }
    return { u, v };
  };
}

/**
 * Fallback approximate viewport box in [0..1]^2 from 10-bit region mask + Top/Mid/Bot flags.
 */
export function fallbackViewportFromRegionMask(cornerMask, hdrTopOk, hdrMidOk, hdrBotOk) {
  // Region centers in [0..1] x [0..1] matching airgap_continuous.cpp lines 4905-4914
  const REG_BOXES = [
    [0.00, 0.00, 0.20, 0.30], // 0: TL (u<=1, v<=1)
    [0.80, 0.00, 1.00, 0.30], // 1: TR (u>=11, v<=1)
    [0.80, 0.70, 1.00, 1.00], // 2: BR (u>=11, v>=5)
    [0.00, 0.70, 0.20, 1.00], // 3: BL (u<=1, v>=5)
    [0.15, 0.28, 0.35, 0.72], // 4: CL (u=2..3, v=2..4)
    [0.65, 0.28, 0.85, 0.72], // 5: CR (u=9..10, v=2..4)
    [0.36, 0.00, 0.64, 0.42], // 6: CT (u=5..7, v<=2)
    [0.36, 0.58, 0.64, 1.00], // 7: CB (u=5..7, v>=4)
    [0.15, 0.38, 0.46, 0.62], // 8: QL (u=2..5, v=3)
    [0.54, 0.38, 0.85, 0.62], // 9: QR (u=7..10, v=3)
  ];
  let u0 = 1.0, row0 = 1.0, u1 = 0.0, row1 = 0.0;
  let hit = false;
  for (let i = 0; i < 10; i++) {
    if (cornerMask & (1 << i)) {
      const [bx0, by0, bx1, by1] = REG_BOXES[i];
      if (bx0 < u0) u0 = bx0;
      if (by0 < row0) row0 = by0;
      if (bx1 > u1) u1 = bx1;
      if (by1 > row1) row1 = by1;
      hit = true;
    }
  }
  if (!hit) {
    if (!hdrTopOk && !hdrMidOk && !hdrBotOk) return null;
    u0 = 0.25;
    u1 = 0.75;
    row0 = hdrTopOk ? 0.0 : (hdrMidOk ? 0.28 : 0.65);
    row1 = hdrBotOk ? 1.0 : (hdrMidOk ? 0.72 : 0.35);
  } else {
    if (hdrTopOk) row0 = Math.min(row0, 0.04);
    if (hdrBotOk) row1 = Math.max(row1, 0.96);
  }
  const cu = 0.5 * (u0 + u1);
  const cv = 0.5 * (row0 + row1);
  return {
    quadUv: [
      { u: u0, v: row0 },
      { u: u1, v: row0 },
      { u: u1, v: row1 },
      { u: u0, v: row1 },
    ],
    centerUv: { u: cu, v: cv },
    uMin: u0,
    uMax: u1,
    vMin: row0,
    vMax: row1,
  };
}

/**
 * Project the current camera viewfinder onto normalized [0..1] x [0..1] sender coordinates.
 */
export function projectViewportOntoDisplay(cornersXY, frameW, frameH, diag = null) {
  if (!(frameW > 0 && frameH > 0)) return null;
  const inv = buildInverseDisplayHomography(cornersXY);
  if (inv) {
    const pts = [
      inv(0, 0),
      inv(frameW, 0),
      inv(frameW, frameH),
      inv(0, frameH),
    ];
    const ctr = inv(0.5 * frameW, 0.5 * frameH);
    if (pts.every(Boolean) && ctr) {
      let uMin = Infinity, uMax = -Infinity, vMin = Infinity, vMax = -Infinity;
      for (const p of pts) {
        if (p.u < uMin) uMin = p.u;
        if (p.u > uMax) uMax = p.u;
        if (p.v < vMin) vMin = p.v;
        if (p.v > vMax) vMax = p.v;
      }
      return {
        quadUv: pts,
        centerUv: ctr,
        uMin,
        uMax,
        vMin,
        vMax,
      };
    }
  }
  if (diag) {
    return fallbackViewportFromRegionMask(
      diag.cornerMask >>> 0,
      Boolean(diag.hdrTopOk),
      Boolean(diag.hdrMidOk),
      Boolean(diag.hdrBotOk)
    );
  }
  return null;
}

/**
 * Tracks whether the sender display is frozen on a static frame (e.g., paused on Frame #0).
 */
export class StuckSenderTracker {
  constructor({ thresholdMs = 2000, minLockedFrames = 8 } = {}) {
    this.thresholdMs = thresholdMs;
    this.minLockedFrames = minLockedFrames;
    this.reset();
  }

  reset() {
    this.seenCornerMask = 0;
    this.resetTimers();
  }

  resetTimers() {
    this.latchedFseq = -1;
    this.sinceMs = 0;
    this.lockedFrames = 0;
    this.blocks = -1;
    this.recentBlocks = [];
  }

  update(st, diag, nowMs) {
    if (!st || !diag || st.transferComplete || (st.anchorsDetected >>> 0) < 3) {
      this.resetTimers();
      return { isStuck: false, progressStalled: false, stuckFseq: -1, stuckDurationMs: 0,
        seenCornerMask: this.seenCornerMask };
    }

    // A three-second window gained at most four blocks if its fifth most
    // recent arrival has aged out. Seed the window at lock acquisition.
    const blocks = st.uniqueBlocksCollected >>> 0;
    if (blocks < this.blocks) this.reset();
    if (this.blocks < 0 || blocks - this.blocks >= 5) {
      this.recentBlocks = Array(5).fill(nowMs);
    } else {
      for (let n = this.blocks; n < blocks; ++n) {
        this.recentBlocks.shift();
        this.recentBlocks.push(nowMs);
      }
    }
    this.blocks = blocks;
    this.seenCornerMask |= diag.cornerMask >>> 0;

    const pv = diag.hdrPhasesValid & 3;
    let seq = (pv & 1) ? diag.hdrPhase0Fseq >>> 0 : (pv & 2) ? diag.hdrPhase1Fseq >>> 0 : -1;
    const moving = (diag.fseqDelta | 0) !== 0;
    // One blurred hub can report both refreshes and overwrite either label.
    // The delta follows the dominant refresh across the entire grid.
    if (pv === 3 && !moving && this.latchedFseq >= 0) seq = this.latchedFseq;
    if (seq < 0 || moving || seq !== this.latchedFseq) {
      this.latchedFseq = seq;
      this.sinceMs = nowMs;
      this.lockedFrames = 0;
    }
    this.lockedFrames += 1;
    const elapsedMs = Math.max(0, nowMs - this.sinceMs);
    return {
      isStuck: seq >= 0 && elapsedMs >= this.thresholdMs && this.lockedFrames >= this.minLockedFrames,
      progressStalled: nowMs - this.recentBlocks[0] >= 3000,
      stuckFseq: seq,
      stuckDurationMs: elapsedMs,
      seenCornerMask: this.seenCornerMask,
    };
  }
}

/**
 * Deduplicates unchanged HTMLVideoElement frames across 60/90/120 Hz display VSync ticks
 * and counts droppedBusyFrames ONLY when a real unconsumed camera frame is overwritten
 * by a newer camera frame while the Web Worker is still busy.
 */
export class VideoFramePacer {
  constructor({ fallbackIntervalMs = 45 } = {}) {
    this.fallbackIntervalMs = fallbackIntervalMs;
    this.reset();
  }

  reset() {
    this.callbackPending = false;
    this.lastCallbackMs = -Infinity;
    this.lastQualityFrames = -1;
    this.lastCurrentTime = -1;
    this.lastTickMs = -Infinity;
    this.currentCameraSeq = 0;
    this.lastDispatchedSeq = 0;
    this.pendingBusySeq = 0;
  }

  notifyRvfcFrame() {
    this.callbackPending = true;
    this.currentCameraSeq += 1;
  }

  poll(video, nowMs, workerBusy) {
    if (this.callbackPending) {
      this.callbackPending = false;
      this.lastTickMs = this.lastCallbackMs = nowMs;
    } else if (nowMs - this.lastCallbackMs >= 3 * this.fallbackIntervalMs) {
      // Resume polling if callbacks disappear, even when the media clock
      // and presentation counters freeze at nonzero values.
      const count = video?.getVideoPlaybackQuality?.()?.totalVideoFrames || 0;
      const time = video?.currentTime || 0;
      const advanced = count > 0 ? count !== this.lastQualityFrames
        : Math.abs(time - this.lastCurrentTime) > 1e-5;
      this.lastQualityFrames = count;
      this.lastCurrentTime = time;
      if (advanced || (!workerBusy && nowMs - this.lastTickMs >= this.fallbackIntervalMs)) {
        this.lastTickMs = nowMs;
        this.currentCameraSeq += 1;
      }
    }

    if (this.currentCameraSeq === 0 || this.currentCameraSeq === this.lastDispatchedSeq) {
      return { shouldGrab: false, droppedDelta: 0, cameraSeq: this.currentCameraSeq };
    }

    if (workerBusy) {
      let droppedDelta = 0;
      if (this.pendingBusySeq !== 0 && this.pendingBusySeq !== this.currentCameraSeq) {
        droppedDelta = 1;
      }
      this.pendingBusySeq = this.currentCameraSeq;
      return { shouldGrab: false, droppedDelta, cameraSeq: this.currentCameraSeq };
    }

    this.lastDispatchedSeq = this.currentCameraSeq;
    this.pendingBusySeq = 0;
    return { shouldGrab: true, droppedDelta: 0, cameraSeq: this.currentCameraSeq };
  }
}

/**
 * Computes actionable live viewfinder guidance, directional arrows, and progress/auto-save cues.
 */
export function computeReceiverGuidance(st, diag, stuckInfo = null, zeroLockStreak = 0, viewportProj = null) {
  const blocksDone = st?.uniqueBlocksCollected >>> 0;
  const blocksNeed = st?.blocksNeeded >>> 0;
  const pctNum = st?.transferComplete
    ? 100
    : (blocksNeed > 0 ? Math.min(99.9, (100 * blocksDone) / blocksNeed) : 0);
  const progressLabel = blocksNeed > 0
    ? `${pctNum.toFixed(1)}% · ${blocksDone} / ${blocksNeed} blocks`
    : (blocksDone > 0 ? `${blocksDone} blocks collected` : "0% · Waiting for fountain lock…");
  const autoSaveHint = st?.transferComplete
    ? "SHA-256 verified — preview & Download Verified File ready below!"
    : "Verified preview & download link appear at 100%";

  const arrows = { left: false, right: false, up: false, down: false };
  const visPct = diag && diag.tilesTotal > 0
    ? (100 * diag.tilesVisible) / diag.tilesTotal
    : 0;

  if (viewportProj && viewportProj.centerUv && visPct < 78) {
    const cu = viewportProj.centerUv.u;
    const cv = viewportProj.centerUv.v;
    // Directional nudge toward center (0.5, 0.5) when zoomed in / off-center so more of the 16:9 screen enters view
    if (cu > 0.62) arrows.left = true;
    else if (cu < 0.38) arrows.right = true;
    if (cv > 0.62) arrows.up = true;
    else if (cv < 0.38) arrows.down = true;
  }

  const dirParts = [];
  if (arrows.left) dirParts.push("← left");
  if (arrows.right) dirParts.push("→ right");
  if (arrows.up) dirParts.push("↑ up");
  if (arrows.down) dirParts.push("↓ down");
  const aimSuffix = dirParts.length ? ` · Aim ${dirParts.join(" / ")} toward screen center` : "";

  if (st?.transferComplete) {
    return {
      level: "ok",
      pillText: "✓ 100% Complete — SHA-256 Verified File Decoded!",
      subText: autoSaveHint,
      arrows: { left: false, right: false, up: false, down: false },
      progressLabel: `100.0% · ${blocksNeed || blocksDone} / ${blocksNeed || blocksDone} blocks`,
      autoSaveHint,
      visPct,
    };
  }

  if (stuckInfo?.isStuck) {
    return {
      level: "alert",
      pillText: `⚠ Sender looks paused on frame #${stuckInfo.stuckFseq} — click "Start Optical Fountain" on sender!`,
      subText: `A static frame repeats the same blocks. Check that Frames Emitted is increasing.`,
      arrows,
      progressLabel,
      autoSaveHint,
      visPct,
    };
  }

  if (stuckInfo?.progressStalled) {
    return {
      level: "alert",
      pillText: "⚠ Blocks stalled — center the screen, steady the camera and refocus",
      subText: "Try 30 FPS and brighter light to reduce blur. Changed file or profile? Tap Reset Fountain.",
      arrows, progressLabel, autoSaveHint, visPct,
    };
  }

  const anchors = st?.anchorsDetected >>> 0;
  if (anchors < 3) {
    return {
      level: "info",
      pillText: zeroLockStreak >= 12
        ? "Point camera at the optical pattern — hold steady & avoid glare"
        : "Point camera at the optical pattern",
      subText: autoSaveHint,
      arrows: { left: false, right: false, up: false, down: false },
      progressLabel,
      autoSaveHint,
      visPct: 0,
    };
  }

  const glarePct = Number(diag?.glarePct || 0);
  if (glarePct >= 18.0) {
    return {
      level: "warn",
      pillText: `Tilt phone slightly — glare on ${glarePct.toFixed(0)}% of visible pattern`,
      subText: autoSaveHint,
      arrows,
      progressLabel,
      autoSaveHint,
      visPct,
    };
  }

  const pxPerTile = Number(st?.measuredPxPerTile || 0);
  if (visPct < 28.0 || pxPerTile > 72.0) {
    return {
      level: "warn",
      pillText: `Move back / zoom out — only ${visPct.toFixed(0)}% visible (${pxPerTile.toFixed(0)} px/tile)${aimSuffix}`,
      subText: "Pull back until most of the 16:9 pattern fits in the mini-map for ~4–6× faster transfer",
      arrows,
      progressLabel,
      autoSaveHint,
      visPct,
    };
  }

  if (pxPerTile > 0 && pxPerTile < 15.0) {
    return {
      level: "warn",
      pillText: `Move closer — pattern too small (${pxPerTile.toFixed(1)} px/tile)`,
      subText: autoSaveHint,
      arrows,
      progressLabel,
      autoSaveHint,
      visPct,
    };
  }

  if (diag && diag.stairMaxDn > 0 && (diag.stairMaxDn - diag.stairMinDn) < 65) {
    return {
      level: "warn",
      pillText: "Raise sender screen brightness — low optical contrast",
      subText: autoSaveHint,
      arrows,
      progressLabel,
      autoSaveHint,
      visPct,
    };
  }

  if (visPct < 58.0) {
    return {
      level: "info",
      pillText: `Partial view (${visPct.toFixed(0)}% visible) — pull back slightly for faster scan${aimSuffix}`,
      subText: autoSaveHint,
      arrows,
      progressLabel,
      autoSaveHint,
      visPct,
    };
  }

  return {
    level: "ok",
    pillText: `Good framing (${visPct.toFixed(0)}% visible · ${pxPerTile.toFixed(0)} px/tile) — hold steady!`,
    subText: autoSaveHint,
    arrows: { left: false, right: false, up: false, down: false },
    progressLabel,
    autoSaveHint,
    visPct,
  };
}
