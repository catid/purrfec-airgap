// Deterministic optical traces and browser clock behavior. Run with Node.
import assert from "node:assert/strict";
import {
  StuckSenderTracker,
  computeReceiverGuidance,
  VideoFramePacer,
  isMobileCameraUa,
  buildCameraVideoConstraints,
  applySafeContinuousFocus,
  selectSwitchableCameras,
  summarizeCameraTrack,
  checkRoiSubRectDegradation,
} from "./guidance.mjs";

const good = { anchorsDetected: 91, uniqueBlocksCollected: 1708, blocksNeeded: 7438,
  transferComplete: false, measuredPxPerTile: 64, unitsMacRejected: 0 };
const diag = { lockMode: 3, cornerMask: 1, tilesTotal: 390, tilesVisible: 390, hdrPhasesValid: 1,
  hdrPhase0Fseq: 0, hdrPhase1Fseq: 1, fseqDelta: 0, stairMinDn: 32, stairMaxDn: 224 };
function run(sample, n = 28, dt = 100, tracker = new StuckSenderTracker()) {
  const rows = [];
  for (let i = 0; i < n; ++i) {
    const { q = 0, mask = q % 2 ? 2 : 1, delta = 0, stats, optics } = sample(i);
    const s = { ...good, ...stats };
    const d = { ...diag, hdrPhasesValid: mask,
      hdrPhase0Fseq: (q + (q & 1)) & 4095, hdrPhase1Fseq: (q | 1) & 4095, fseqDelta: delta, ...optics };
    const info = tracker.update(s, d, dt * i);
    rows.push({ ...info, ...computeReceiverGuidance(s, d, info) });
  }
  return rows;
}

const hold = run(i => ({ q: 0, stats: { uniqueBlocksCollected: 700 + 35 * i } }));
assert(!hold[19].isStuck && hold[20].isStuck);
assert.equal(hold.at(-1).hits, 28);
assert.match(hold.at(-1).subText, /Start Optical Fountain/);
assert(!hold.at(-1).subText.includes("1,708"));
const odd = run(i => ({ q: 41, mask: i % 9 === 3 ? 3 : 2, optics: {cornerMask: 2 ** (i % 4)} }));
assert.equal(odd.at(-1).stuckFseq, 41);
assert.equal(odd.at(-1).seenCornerMask, 15);
assert(run(i => ({q: i === 15 ? 33 : 41})).at(-1).isStuck);
assert(run(i => ({ stats: { anchorsDetected: i === 11 ? 0 : 16 } })).at(-1).isStuck);
for (const step of [1000, 1300, 1800, 2900]) {
  assert(run(() => ({}), 8, step).at(-1).isStuck);
}
assert(!run(i => ({stats: {anchorsDetected: i > 25 ? 0 : 91}})).at(-1).isStuck);
assert.equal(run(i => ({q: 41, mask: i % 2 ? 2 : 3})).at(-1).reason, "repeat");
assert.equal(run(() => ({mask: 3})).at(-1).reason, "repeat");
assert.equal(run(i => ({q: i % 4, delta: i % 4 ? 1 : -3})).at(-1).reason, "repeat");
assert.equal(run(i => ({q: 150 + i % 4, stats:{uniqueBlocksCollected: 1600*(i+1)}})).at(-1).reason, "repeat");
assert.equal(run(i => ({q: i, delta: 1})).at(-1).reason, "stalled");
assert.equal(run(i => ({q: i, delta: 1, stats: {uniqueBlocksCollected: 1708+i}})).at(-1).reason, "slow");
assert.equal(run(i => ({q: i, delta: 1, stats: {blocksNeeded: 0,uniqueBlocksCollected: 0,unitsMacRejected: 120}})).at(-1).reason, "build");
assert.equal(run(i => ({q: i, stats: {blocksNeeded: 0,uniqueBlocksCollected: 0}})).at(-1).reason, "header");
assert.equal(run(i => ({q: i, stats: {measuredPxPerTile: 13}})).at(-1).reason, "small");
assert.equal(run(i => ({q: i, optics: {glarePct: 19}})).at(-1).reason, "glare");
assert.equal(run(i => ({q: i, optics: {stairMaxDn: 69}})).at(-1).reason, "contrast");
assert.equal(run(i => ({q: i, stats: {anchorsDetected: 24}, optics: {reprojRmsPx: 3.18}})).at(-1).reason, "grid");
const bright = {stairMinDn:183, stairMaxDn:255};
const lost = {unitsMacRejected:40};
assert.equal(run(i=>({q:i,delta:1,stats:lost,optics:bright})).at(-1).reason,"clipping");
assert.notEqual(run(i=>({q:i,delta:1,optics:bright})).at(-1).reason,"clipping");
assert.notEqual(run(i=>({q:i,delta:1,stats:lost,optics:{stairMaxDn:255}})).at(-1).reason,"clipping");
assert.notEqual(run(i=>({q:i,delta:1,stats:lost,optics:i===27?bright:{}})).at(-1).reason,"clipping");
assert.equal(run(i=>({q:0,stats:lost,optics:bright})).at(-1).reason,"static");
assert.equal(run(i=>({q:i,delta:1,stats:{...lost,uniqueBlocksCollected:500+i*40},optics:bright})).at(-1).reason,null);
const mixed = run(i => ({ q: 0, mask: 3, optics: { hdrPhase1Fseq: 2*i+1 },
  stats: {estimatedBlendAlpha: 0.41,unitsMacRejected: 300} }));
assert.equal(mixed.at(-1).reason,"blend");
assert(mixed.every(x => !x.isStuck));
const wrap = run(i => ({q: (4090+i)&4095, delta: i === 6 ? -4095 : 1, stats: {uniqueBlocksCollected: 1708+50*i}}));
assert(wrap.every(x => !x.reason));
const fast = run(i => ({q: Math.floor(i/12), stats: {uniqueBlocksCollected: 1708+300*Math.floor(i/12)}}), 300, 1000/60);
assert(fast.every(x => !x.reason));
const moved = run(i => ({ q: i === 27 ? 1 : 0, delta: i === 27 ? 1 : 0 }));
assert(moved[26].isStuck && !moved[27].reason);
const done = run(i => ({ stats: {transferComplete: i === 27, uniqueBlocksCollected: i === 27 ? 7438 : 1708} }));
assert(done[26].isStuck && !done[27].reason && done[27].level === "ok");
const gap = new StuckSenderTracker();
run(() => ({}),28,100,gap);
assert(!gap.update(good,diag,10000).isStuck);
gap.reset();
assert(!gap.update(good,diag,10001).isStuck);

for (const dt of [1000, 3100]) {
  const sparse = run(i => ({q: i, delta: 1}), dt === 1000 ? 4 : 3, dt);
  const plateau = sparse.at(-1);
  assert(plateau.progressStalled && !plateau.isStuck);
  assert.equal(plateau.reason, "plateau");
  assert.equal(plateau.level, "alert");
  assert.match(plateau.subText, /30 FPS.*blur.*Reset Fountain/);
}
assert.match(run(() => ({ stats: { anchorsDetected: 2 }})).at(-1).pillText, /Point camera/);
assert.match(run(i => ({q: i, delta: 1})).at(-1).subText, /Reset Fountain.*reload.*beacon/);

const pacer = new VideoFramePacer();
let count = 10;
const vid = {currentTime: 1, getVideoPlaybackQuality: () => ({totalVideoFrames:count})};
pacer.notifyRvfcFrame();
assert(pacer.poll(vid,0,false).shouldGrab);
for (let t=10;t<135;t+=10) {
  vid.currentTime += 0.01;
  if(t%30===0)++count;
  assert(!pacer.poll(vid,t,false).shouldGrab);
}
assert(pacer.poll(vid,135,false).shouldGrab);
assert.equal(pacer.source,"frames");
assert(!pacer.poll(vid,141,false).shouldGrab);
pacer.notifyRvfcFrame();
assert(pacer.poll(vid,370,false).shouldGrab);
pacer.reset();
pacer.notifyRvfcFrame();
assert(pacer.poll(vid,0,false).shouldGrab);
let clockGrabs=0;
for(let i=1;i<=100;++i) {
  vid.currentTime += .033;
  if(pacer.poll(vid,33*i,false).shouldGrab) clockGrabs++;
}
assert(clockGrabs > 25 && clockGrabs < 65);
assert.equal(pacer.source,"clock");
assert.equal(pacer.lastAdvanceMs,0);
pacer.poll(vid,3400,false); // consume any time tick held back by the rate limit
assert(pacer.poll(vid,3520,false).shouldGrab);
assert(!pacer.poll(vid,3530,false).shouldGrab);
assert(pacer.poll(vid,4000,false).shouldGrab);
assert.equal(pacer.source,"probe");
assert.equal(pacer.lastAdvanceMs,0);
++count;
assert(pacer.poll(vid,4010,false).shouldGrab);
assert.equal(pacer.source,"frames");
pacer.reset();
vid.getVideoPlaybackQuality=()=>{throw Error("not supported");};
assert(pacer.poll(vid,0,false).shouldGrab);
assert(!pacer.poll(vid,16,false).shouldGrab);
vid.currentTime+=0.033;
assert(!pacer.poll(vid,34,true).shouldGrab);
vid.currentTime+=0.033;
assert.equal(pacer.poll(vid,69,true).droppedDelta,1);
assert(pacer.poll(vid,72,false).shouldGrab);
pacer.reset();
assert(pacer.poll({currentTime:0},0,false).shouldGrab);
pacer.poll({currentTime:0},3000,false);
assert.equal(pacer.source,"poll");
assert.equal(pacer.lastAdvanceMs,0);
// A poll, stalled playback counter or pixel probe cannot stand for a
// camera frame lost to backpressure. Test the first real replacement too.
for (const mode of ["poll", "clock", "probe"]) {
  const v = { currentTime: mode === "poll" ? 0 : 1 };
  if (mode === "clock") v.getVideoPlaybackQuality = () => ({ totalVideoFrames: 4 });
  pacer.reset();
  assert(pacer.poll(v, 0, false).shouldGrab);
  if (mode === "clock") v.currentTime = 1.5;
  assert.equal(pacer.poll(v, 710, true).droppedDelta, 0);
  // Some versions only permit a probe when the worker is free.
  if (mode !== "probe" || pacer.weakClock) assert.equal(pacer.source, mode);
  pacer.notifyRvfcFrame();
  assert.equal(pacer.poll(v, 720, true).droppedDelta, 0);
  assert.equal(pacer.poll(v, 725, true).droppedDelta, 0);
  pacer.notifyRvfcFrame();
  assert.equal(pacer.poll(v, 740, true).droppedDelta, 1);
  assert(pacer.poll(v, 750, false).shouldGrab);
}
pacer.reset();
pacer.notifyRvfcFrame();
assert(pacer.poll({currentTime:0}, 0, false).shouldGrab);
pacer.notifyRvfcFrame();
assert.equal(pacer.poll({currentTime:0}, 20, true).droppedDelta, 0);
assert.equal(pacer.poll({currentTime:0}, 800, true).droppedDelta, 0);
assert.equal(pacer.source, "poll");
pacer.notifyRvfcFrame();
assert.equal(pacer.poll({currentTime:0}, 830, true).droppedDelta, 1);
pacer.notifyRvfcFrame();
const released = pacer.poll({currentTime:0}, 860, false);
assert(released.shouldGrab && !released.droppedDelta);
pacer.reset();
pacer.notifyRvfcFrame();
assert.equal(pacer.poll({currentTime:0}, 900, true).droppedDelta, 0);

// Mobile camera constraints, safe continuous focus, multi-lens selection, sanitized diagnostics & ROI sub-rect guard
const s25Ua = "Mozilla/5.0 (Linux; Android 15; SM-S931B/DS) AppleWebKit/537.36 Chrome/134.0.0.0 Mobile Safari/537.36";
const deskUa = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 Chrome/134.0.0.0 Safari/537.36";
assert.equal(isMobileCameraUa(s25Ua), true);
assert.equal(isMobileCameraUa(deskUa), false);
assert.equal(isMobileCameraUa(deskUa, true), true);
assert.deepEqual(buildCameraVideoConstraints({ ua: s25Ua }), {
  width: { ideal: 1920 },
  height: { ideal: 1080 },
  frameRate: { ideal: 30 },
  facingMode: { ideal: "environment" },
});
assert.deepEqual(buildCameraVideoConstraints({ ua: deskUa }), {
  width: { ideal: 1920 },
  height: { ideal: 1080 },
  frameRate: { ideal: 60 },
  facingMode: { ideal: "environment" },
});
assert.deepEqual(buildCameraVideoConstraints({ ua: s25Ua, deviceId: "cam-2" }), {
  width: { ideal: 1920 },
  height: { ideal: 1080 },
  frameRate: { ideal: 30 },
  deviceId: { ideal: "cam-2" },
});

let appliedFocus = null;
assert.equal(await applySafeContinuousFocus({
  getCapabilities: () => ({ focusMode: ["manual", "continuous"] }),
  applyConstraints: async c => { appliedFocus = c; },
}), true);
assert.deepEqual(appliedFocus, { advanced: [{ focusMode: "continuous" }] });
assert.equal(await applySafeContinuousFocus({
  getCapabilities: () => ({ focusMode: ["manual"] }),
  applyConstraints: async () => { throw new Error("must not call"); },
}), false);
assert.equal(await applySafeContinuousFocus({
  getCapabilities: () => ({ focusMode: ["continuous"] }),
  applyConstraints: async () => { throw new Error("driver rejected"); },
}), false);

const cams = selectSwitchableCameras([
  { kind: "audioinput", deviceId: "mic0", label: "Mic" },
  { kind: "videoinput", deviceId: "f0", label: "camera2 1, facing front" },
  { kind: "videoinput", deviceId: "b0", label: "camera2 0, facing back" },
  { kind: "videoinput", deviceId: "b2", label: "camera2 2, facing back" },
]);
assert.equal(cams.videoInputCount, 3);
assert.deepEqual(cams.candidates.map(c => c.deviceId), ["b0", "b2"]);

const partialLabels = selectSwitchableCameras(["Tele", "", "Ultrawide", "Front", "Back main 1×"]
  .map((label, i) => ({ label, deviceId: String(i), kind: "videoinput" })));
assert.equal(partialLabels.cycleCount, 3);
assert.deepEqual(partialLabels.candidates.map(c => c.deviceId), ["4", "0", "2", "1"]);

const summary = summarizeCameraTrack({
  label: "camera2 0, facing back",
  muted: false,
  readyState: "live",
  getSettings: () => ({
    deviceId: "raw-uuid-redacted",
    groupId: "raw-group-redacted",
    width: 1920,
    height: 1080,
    frameRate: 29.97,
    focusMode: "continuous",
  }),
  getCapabilities: () => ({
    focusMode: ["manual", "continuous"],
    exposureMode: ["continuous"],
    frameRate: { min: 15, max: 60 },
    width: { min: 320, max: 4000 },
    height: { min: 240, max: 3000 },
  }),
}, 4, 1);
assert.equal(summary.label, "camera2 0, facing back");
assert.equal(summary.videoInputCount, 4);
assert.equal(summary.settings.deviceId, undefined);
assert.equal(summary.settings.groupId, undefined);
assert.equal(summary.settings.deviceSlot, 1);
assert.equal(summary.settings.frameRate, 29.97);
assert.deepEqual(summary.capabilities.focusMode, ["manual", "continuous"]);
assert.deepEqual(summary.capabilities.frameRate, { min: 15, max: 60 });

// ROI sub-rect guard: < min(40, floor(0.70 * preAnchors)) for 2 consecutive frames disables for session
let g1 = checkRoiSubRectDegradation(true, 72, 22, 0);
assert.deepEqual(g1, { streak: 1, disableForSession: false });
assert.deepEqual(checkRoiSubRectDegradation(true, 72, 40, g1.streak), { streak: 0, disableForSession: false });
g1 = checkRoiSubRectDegradation(true, 72, 39, 0);
assert.deepEqual(g1, { streak: 1, disableForSession: false });
assert.deepEqual(checkRoiSubRectDegradation(true, 72, 15, g1.streak), { streak: 2, disableForSession: true });
assert.deepEqual(checkRoiSubRectDegradation(true, 56, 38, 1), { streak: 2, disableForSession: true });

console.log("PASS optical stall, progress, mixed and single timing slot, reset, wrapping, callback, timing, backpressure and mobile camera tests");
