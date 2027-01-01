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
 * Evidence from locked captures, not animation ticks. A timing slot is a 12-bit
 * cyclic address. Mixed exposures can report two phases or a placeholder,
 * so never infer a paused sender from one half of a changing pair.
 */
export class StuckSenderTracker {
  constructor({ thresholdMs = 2000, minLockedFrames = 8 } = {}) {
    this.thresholdMs = thresholdMs;
    this.minLockedFrames = minLockedFrames;
    this.reset();
  }

  reset() {
    this.recent = [];
    this.recentBlocks = [];
    this.blocks = -1;
    this.seenCornerMask = 0;
    this.lastBlocks = 0;
    this.lastGainMs = null;
    this.lastLockMs = null;
  }

  update(st, diag, nowMs) {
    const blocks = st?.uniqueBlocksCollected >>> 0;
    if (!st || !diag || st.transferComplete || this.lastBlocks > blocks ||
        (this.lastLockMs !== null && nowMs < this.lastLockMs)) this.reset();
    const gain = Math.max(0, blocks - this.lastBlocks);
    if (gain || this.lastGainMs === null) this.lastGainMs = nowMs;
    this.lastBlocks = blocks;
    const info = {
      isStuck: false, progressStalled: false, stuckFseq: -1, stuckDurationMs: 0, hits: 0,
      gain, noGainMs: nowMs - this.lastGainMs, seenCornerMask: this.seenCornerMask,
      reason: null, samples: 0, distinct: 0, blocksPerSec: null,
    };
    if (!st || !diag || st.transferComplete || !(st.anchorsDetected >= 3)) {
      this.recentBlocks.length = 0;
      this.blocks = -1;
      return info;
    }
    // A three-second window gained at most four blocks if its fifth most
    // recent arrival has aged out. Seed the window at lock acquisition.
    if (this.blocks < 0 || blocks - this.blocks >= 5) {
      this.recentBlocks = Array(5).fill(nowMs);
    } else {
      for (let n = this.blocks; n < blocks; ++n) {
        this.recentBlocks.shift();
        this.recentBlocks.push(nowMs);
      }
    }
    this.blocks = blocks;
    info.progressStalled = nowMs - this.recentBlocks[0] >= 3000;
    // Very sparse locks can establish a plateau before there is enough
    // evidence to identify a single timing slot or even measure a recent rate.
    if (info.progressStalled) info.reason = "plateau";
    if (this.lastLockMs !== null && nowMs - this.lastLockMs > 3000) this.recent.length = 0;
    this.lastLockMs = nowMs;
    this.seenCornerMask |= diag.cornerMask >>> 0;
    info.seenCornerMask = this.seenCornerMask;
    const mask = diag.hdrPhasesValid & 3;
    const even = mask & 1 ? diag.hdrPhase0Fseq & 4095 : -1;
    const odd = mask & 2 ? diag.hdrPhase1Fseq & 4095 : -1;
    const key = even + "/" + odd;
    const single = mask === 1 ? even : mask === 2 ? odd : -1;
    const h = this.recent;
    h.push({ t: nowMs, blocks, key, single, even, odd, mask, moving: Boolean(diag.fseqDelta),
      mixed: mask === 3 || st.estimatedBlendAlpha >= 0.16 || st.estimatedGhostBeta >= 0.08,
      clipped: diag.stairMaxDn >= 252 && diag.stairMinDn >= 128 && st.unitsMacRejected > 0,
      rejected: st.unitsMacRejected || 0 });
    // Retain enough consecutive observations even when the decoder only
    // manages one or two results every few seconds.
    while (h.length > 512 || (h.length > 5 && nowMs - h[0].t > Math.max(5000, this.thresholdMs * 2.5))) h.shift();
    const span = nowMs - h[0].t;
    info.samples = h.length;
    info.distinct = new Set(h.map(x => x.key)).size;
    if (span > 0) info.blocksPerSec = Math.round((blocks - h[0].blocks) * 1000 / span);
    const minimum = span >= 2 * this.thresholdMs ? Math.min(4, this.minLockedFrames) : this.minLockedFrames;
    if (span < this.thresholdMs || h.length < minimum) return info;
    if (single >= 0 && h.slice(0, -1).every(x => x.key === h[0].key) && key !== h[0].key) return info;

    // A short loss of lock, a stray header or an occasional mixed exposure
    // need not erase the evidence. A new single timing slot clears the alert now.
    if (single >= 0 && !diag.fseqDelta) {
      const hits = h.filter(x => x.single === single);
      // Accept occasional ambiguous labels during a pan only when all
      // unambiguous hits agree, with no indication of optical motion.
      const pan = hits.length * 3 >= 2 * h.length &&
        h.every(x => !x.moving && (x.mask === 3 || x.single === single));
      if (hits.length >= minimum && (pan || hits.length >= 0.8 * h.length) &&
          nowMs - hits[0].t >= this.thresholdMs && info.distinct <= 3) {
        return { ...info, isStuck: true, reason: "static", stuckFseq: single,
          stuckDurationMs: nowMs - hits[0].t, hits: hits.length };
      }
    }

    const quiet = info.progressStalled || info.noGainMs >= this.thresholdMs;
    const slow = info.blocksPerSec <= 32 && st.blocksNeeded - blocks > 256;
    // Detect actual recurrences, excluding simple consecutive duplicates from
    // a faster camera. A looping clip can inflate counters on older decoders.
    const changes = h.reduce((n, x, i) => n + (i && x.key !== h[i - 1].key ? 1 : 0), 0);
    if (info.distinct >= 2 && info.distinct <= 5 && changes >= 2 * info.distinct &&
        h.slice(0, -1).some(x => x.key === key) && (quiet || slow || blocks >= st.blocksNeeded)) {
      info.reason = "repeat";
    } else if ((quiet || slow) && (mask === 3 || single >= 0) && info.distinct <= 2 &&
               h.every(x => (even >= 0 && x.even === even) || (odd >= 0 && x.odd === odd))) {
      info.reason = "repeat";
    } else if (quiet || slow) {
      const mixed = h.filter(x => x.mixed).length >= h.length / 3;
      const rejects = h.reduce((n, x) => n + x.rejected, 0);
      if (diag.glarePct >= 18) info.reason = "glare";
      else if (h.slice(-3).filter(x => x.clipped).length >= 2) info.reason = "clipping";
      else if (diag.stairMaxDn > 0 && diag.stairMaxDn - diag.stairMinDn < 65) info.reason = "contrast";
      else if (st.measuredPxPerTile > 0 && st.measuredPxPerTile < 21) info.reason = "small";
      else if (diag.reprojRmsPx > 2.6 && st.anchorsDetected <= 36) info.reason = "grid";
      else if (mixed && rejects > 0) info.reason = "blend";
      else if (!st.blocksNeeded && rejects > 0) info.reason = "build";
      else if (!st.blocksNeeded) info.reason = "header";
      else info.reason = quiet ? "stalled" : "slow";
    }
    return info;
  }
}


/**
 * Prefer video callbacks. If they stop, use decoded-frame counts, then
 * playback time. Last-resort polls are not evidence of a new camera frame.
 */
export class VideoFramePacer {
  constructor({ fallbackIntervalMs = 45, staleMs = 3 * fallbackIntervalMs } = {}) {
    this.fallbackIntervalMs = fallbackIntervalMs;
    this.staleMs = staleMs;
    this.reset();
  }

  reset() {
    this.rvfcSeq = this.polledRvfc = 0;
    this.lastRvfcMs = this.lastPresentationMs = this.lastAdvanceMs = this.lastPollMs = null;
    this.lastQualityFrames = -1;
    this.lastCurrentTime = -1;
    this.currentCameraSeq = this.lastDispatchedSeq = this.pendingBusySeq = 0;
    this.source = "waiting";
  }

  get weakClock() {
    return this.source === "poll" || this.source === "clock" || this.source === "probe";
  }

  notifyRvfcFrame() {
    this.rvfcSeq++;
  }

  poll(video, nowMs, workerBusy, result = {}) {
    const callback = this.polledRvfc !== this.rvfcSeq;
    let count = 0;
    if (callback || this.lastRvfcMs === null || nowMs - this.lastRvfcMs >= this.staleMs) {
      try {
        count = video?.getVideoPlaybackQuality?.()?.totalVideoFrames || 0;
      } catch { /* A media stream may not support playback quality. */ }
    }
    const time = video?.currentTime;
    const hasTime = Number.isFinite(time);
    const counted = count > 0 && count !== this.lastQualityFrames;
    const timed = hasTime && Math.abs(time - this.lastCurrentTime) > 1e-5;
    let any = false;
    if (callback) {
      this.polledRvfc = this.rvfcSeq;
      this.lastRvfcMs = nowMs;
      this.source = "video";
      any = true;
    } else if (this.lastRvfcMs === null || nowMs - this.lastRvfcMs >= this.staleMs) {
      if (counted) {
        this.source = "frames";
        any = true;
      } else if (!count && timed) {
        this.source = "time";
        any = true;
      } else if (count && timed && this.lastAdvanceMs !== null &&
                 nowMs - this.lastAdvanceMs >= this.staleMs &&
                 nowMs - this.lastPollMs >= this.fallbackIntervalMs) {
        // Some engines expose a nonzero quality counter that later freezes.
        this.source = "clock";
        any = true;
      } else if (!count && (!hasTime || !time) &&
                 (this.lastPollMs === null || nowMs - this.lastPollMs >= this.fallbackIntervalMs)) {
        this.source = "poll";
        any = true;
      } else if (!workerBusy && this.lastPollMs !== null && nowMs - this.lastPollMs >= this.fallbackIntervalMs) {
        // The canvas may still receive fresh pixels without media telemetry.
        // Respect the fallback interval. Never count these probes as camera advances.
        this.source = "probe";
        any = true;
      }
    }
    if (any) {
      if (callback || counted) this.lastPresentationMs = nowMs;
      if (!this.weakClock) this.lastAdvanceMs = nowMs;
      this.lastPollMs = nowMs;
      this.lastQualityFrames = count;
      this.lastCurrentTime = hasTime ? time : -1;
      this.currentCameraSeq++;
    }

    const cameraSeq = this.currentCameraSeq;
    result.cameraSeq = cameraSeq;
    result.shouldGrab = false;
    result.droppedDelta = 0;
    if (!cameraSeq || cameraSeq === this.lastDispatchedSeq) {
      return result;
    }
    if (workerBusy) {
      // Count only observed replacements while busy. A synthetic poll
      // cannot replace a camera observation or become a pending one.
      const replaced = !this.weakClock && this.pendingBusySeq && this.pendingBusySeq !== cameraSeq;
      if (!this.weakClock) this.pendingBusySeq = cameraSeq;
      result.droppedDelta = replaced ? 1 : 0;
      return result;
    }
    this.lastDispatchedSeq = cameraSeq;
    this.pendingBusySeq = 0;
    result.shouldGrab = true;
    return result;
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
  const progressLabel = blocksNeed && blocksDone >= blocksNeed && !st?.transferComplete
    ? "Target reached · keep scanning"
    : blocksNeed > 0
    ? `${pctNum.toFixed(1)}% · ${blocksDone} / ${blocksNeed} blocks`
    : (blocksDone > 0 ? `${blocksDone} blocks collected` : "0% · Waiting for fountain lock…");
  const autoSaveHint = st?.transferComplete
    ? "SHA-256 verified. Use Download Verified File."
    : "Keep scanning until verified. A download link will appear.";

  const arrows = { left: false, right: false, up: false, down: false };
  const visPct = diag && diag.tilesTotal > 0
    ? (100 * diag.tilesVisible) / diag.tilesTotal
    : 0;

  if (viewportProj && viewportProj.centerUv && visPct < 78) {
    const cu = viewportProj.centerUv.u;
    const cv = viewportProj.centerUv.v;
    // Directional nudge toward center (0.5, 0.5) when zoomed in / off-center so more of the pattern enters view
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

  if (stuckInfo?.reason || stuckInfo?.isStuck) {
    const { reason, hits, stuckFseq, blocksPerSec, noGainMs } = stuckInfo;
    const pace = noGainMs >= 2000
      ? "No new blocks for " + Math.floor(noGainMs / 1000) + " s"
      : "Slow progress · " + (blocksPerSec || 0) + (blocksPerSec === 1 ? " block/s" : " blocks/s");
    const slower = "Hold steady. Try Universal at 10 fps (20 on older pages). Reset after a profile change.";
    const retry = "Compare Pattern IDs. Tap Reset Fountain after a sender reload, file, profile or beacon change.";
    const hints = {
      static: ["Sender may be paused on frame #" + stuckFseq + " · Start Optical Fountain",
        "Seen " + hits + " times. Press Start Optical Fountain on the live sender. Check its counter moves."],
      plateau: ["Blocks stalled", "Hold steady. Try 30 FPS or lower for blur. Tap Reset Fountain if the sender reloaded."],
      repeat: ["Only repeated frames visible", stuckInfo.progressStalled
        ? "Check the sender counter. Try 30 FPS or lower for blur. After a reload or beacon change, tap Reset Fountain."
        : "Check the sender counter. Start the live fountain or resume a longer video."],
      blend: ["Possible motion or transition blur", slower],
      small: ["Pattern too small to read reliably", "Rotate the phone to landscape or move closer. Keep several targets in view."],
      grid: ["Grid alignment looks poor", "Face the screen squarely and refocus. Move slightly, then hold steady."],
      clipping: ["Possible overexposure", "Lower screen brightness or camera exposure. Hold still and refocus."],
      contrast: ["Low contrast", "Adjust screen brightness and refocus. Keep white areas from washing out."],
      glare: ["Glare is hiding part of the pattern", "Tilt the phone slightly to remove reflections."],
      build: ["Grid found, blocks unreadable", "Compare Pattern IDs and reload both pages. Check focus and try a slower sender."],
      header: ["Waiting for a transfer header", "Keep more of the pattern in view and make sure the sender is running."],
      stalled: ["Check the live sender", retry],
      slow: ["Keep the pattern sharp", slower],
    };
    const [title, action] = hints[reason] || hints.static;
    return {
      level: "alert",
      pillText: reason === "static" || stuckInfo.isStuck ? title : title + " · " + pace,
      subText: action,
      arrows: { left: false, right: false, up: false, down: false },
      progressLabel, autoSaveHint, visPct,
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
  if ((visPct < 28.0 && pxPerTile >= 21.0) || pxPerTile > 72.0) {
    return {
      level: "warn",
      pillText: `Move back / zoom out — only ${visPct.toFixed(0)}% visible (${pxPerTile.toFixed(0)} px/tile)${aimSuffix}`,
      subText: "Keep the targets sharp. Use landscape to fit more of the pattern.",
      arrows,
      progressLabel,
      autoSaveHint,
      visPct,
    };
  }

  if (pxPerTile > 0 && pxPerTile < 21.0) {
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

  if (!blocksDone || !blocksNeed) {
    return { level: "info", pillText: "Grid found · waiting for readable blocks",
      subText: "Check the sender counter is moving. Hold steady.", arrows, progressLabel, autoSaveHint, visPct };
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

export function isMobileCameraUa(ua = "", uaDataMobile = false) {
  return Boolean(uaDataMobile) || /\b(?:Android|iPhone|iPad|iPod|Mobile)\b/i.test(String(ua || ""));
}

export function buildCameraVideoConstraints({ ua = "", uaDataMobile = false, deviceId = null } = {}) {
  const mobile = isMobileCameraUa(ua, uaDataMobile);
  const video = {
    width: { ideal: 1920 },
    height: { ideal: 1080 },
    frameRate: mobile ? { ideal: 30 } : { ideal: 60 },
  };
  if (deviceId) {
    video.deviceId = { ideal: String(deviceId) };
  } else {
    video.facingMode = { ideal: "environment" };
  }
  return video;
}

export function trackId(track) {
  try { return track?.getSettings?.()?.deviceId || null; } catch { return null; }
}

// Keep permission denials terminal. Some Android drivers reject even advisory
// constraints. Drop the format before dropping a chosen camera, then try any input.
export async function openCamera(media, options, current) {
  const preferred = buildCameraVideoConstraints(options);
  const rear = { facingMode: { ideal: "environment" } };
  const attempts = [preferred];
  if (preferred.deviceId) attempts.push({ deviceId: preferred.deviceId });
  attempts.push(rear, true);
  for (const video of attempts) {
    if (!current()) return null;
    try {
      const stream = await media.getUserMedia({ video, audio: false });
      const actual = trackId(stream.getVideoTracks?.()[0]);
      const mismatch = video.deviceId && actual && actual !== video.deviceId.ideal;
      if (current() && !mismatch) return stream;
      stream.getTracks().forEach(t => t.stop());
      if (!current()) return null;
      // A different format may have outweighed the device preference.
      // Let Camera2 release this lens before making the narrower request.
      await new Promise(resolve => setTimeout(resolve, 400));
    } catch (err) {
      if (video === true || !["OverconstrainedError", "ConstraintNotSatisfiedError",
          "NotFoundError", "DevicesNotFoundError", "TypeError"].includes(err.name)) throw err;
    }
  }
}

export async function applySafeContinuousFocus(track) {
  try {
    const caps = track?.getCapabilities?.();
    const advanced = [];
    for (const key of ["focusMode", "exposureMode"]) {
      if (Array.isArray(caps?.[key]) && caps[key].includes("continuous")) {
        // Independent optional constraints let a driver skip one unsupported mode.
        advanced.push({ [key]: "continuous" });
      }
    }
    if (!advanced.length || !track.applyConstraints) return false;
    await track.applyConstraints({ advanced });
    return true;
  } catch {
    return false;
  }
}

export function selectSwitchableCameras(devices) {
  if (!Array.isArray(devices)) return { videoInputCount: 0, candidates: [], cycleCount: 0 };
  const vids = devices.filter(
    d => d && d.kind === "videoinput" && typeof d.deviceId === "string" && d.deviceId.length > 0
  );
  const rear = vids.filter(d => d.label?.trim() && !/\b(?:front|user|facetime|selfie)\b/i.test(String(d.label || "")));
  // Never infer optical zoom from a Camera2 index. Keep anonymous lenses
  // available, preferring explicit main/1x labels to specialty lenses.
  function rank({ label = "" }) {
    if (!label?.trim()) return 4;
    if (/ultra|macro|tele|0[.,][56]\s*[x×]/i.test(label)) return 2;
    if (/\b(?:front|user|facetime|selfie)\b/i.test(label)) return 3;
    return /\bmain\b|\b1(?:[.,]0)?\s*[x×]/i.test(label) ? 0 : 1;
  }
  const candidates = rear.length >= 2
    ? rear.concat(vids.filter(d => !d.label?.trim()))
    : vids;
  candidates.sort((a, b) => rank(a) - rank(b));
  // Keep ambiguous inputs in the explicit picker. When possible, the
  // shortcut should only select from the known rear choices.
  return { videoInputCount: vids.length, candidates, cycleCount: rear.length >= 2 ? rear.length : candidates.length };
}

const SAFE_TRACK_SETTING_KEYS = [
  "width", "height", "aspectRatio", "frameRate", "facingMode", "resizeMode",
  "focusMode", "focusDistance", "exposureMode", "exposureCompensation",
  "exposureTime", "whiteBalanceMode", "colorTemperature", "iso", "zoom", "torch",
];

function sanitizeCapabilityValue(val) {
  if (val == null) return null;
  if (typeof val === "number") return Number.isFinite(val) ? Number(val.toFixed(4)) : null;
  if (typeof val === "boolean") return val;
  if (typeof val === "string") return val.slice(0, 48);
  if (Array.isArray(val)) return val.slice(0, 8).map(x => String(x).slice(0, 32));
  if (typeof val === "object") {
    const out = {};
    for (const k of ["min", "max", "step"]) {
      if (typeof val[k] === "number" && Number.isFinite(val[k])) {
        out[k] = Number(val[k].toFixed(4));
      }
    }
    return Object.keys(out).length ? out : null;
  }
  return null;
}

export function summarizeCameraTrack(track, videoInputCount = 0, deviceSlot = -1) {
  const rawLabel = typeof track?.label === "string" ? track.label.trim() : "";
  const label = rawLabel ? rawLabel.slice(0, 96) : null;
  const settings = {};
  try {
    const rawSettings = track?.getSettings?.() || {};
    for (const k of SAFE_TRACK_SETTING_KEYS) {
      const v = rawSettings[k];
      if (typeof v === "number" && Number.isFinite(v)) settings[k] = Number(v.toFixed(4));
      else if (typeof v === "boolean") settings[k] = v;
      else if (typeof v === "string" && v.length <= 48) settings[k] = v;
    }
    if (deviceSlot >= 0) settings.deviceSlot = deviceSlot;
  } catch {
    // Ignore unreadable track settings.
  }
  const capabilities = { videoInputCount: videoInputCount >>> 0 };
  try {
    const rawCaps = track?.getCapabilities?.();
    if (rawCaps && typeof rawCaps === "object") {
      for (const k of ["focusMode", "exposureMode", "frameRate", "width", "height"]) {
        const sv = sanitizeCapabilityValue(rawCaps[k]);
        if (sv !== null) capabilities[k] = sv;
      }
    }
  } catch {
    // Ignore unreadable track capabilities.
  }
  return {
    label,
    muted: Boolean(track?.muted),
    state: typeof track?.readyState === "string" ? track.readyState : null,
    videoInputCount: videoInputCount >>> 0,
    settings,
    capabilities,
  };
}

export function checkRoiSubRectDegradation(roiActive, preAnchors, anchorsDetected, streak) {
  if (!roiActive || !(preAnchors > 0)) {
    return { streak: 0, disableForSession: false };
  }
  const floor = Math.min(40, Math.floor(0.70 * preAnchors));
  if ((anchorsDetected >>> 0) < floor) {
    const nextStreak = (streak >>> 0) + 1;
    return { streak: nextStreak, disableForSession: nextStreak >= 2 };
  }
  return { streak: 0, disableForSession: false };
}
