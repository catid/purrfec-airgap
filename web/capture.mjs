// SPDX-License-Identifier: BSD-3-Clause
export const MAX_CAMERA_AXIS = 1920;

// Intrinsic video pixels only. Preserve horizontal detail in portrait by
// trimming excess sky/floor before scaling. Never stretch one axis to meet
// the decoder minimum. Crop the corresponding source rectangle instead.
export function fitCamera(out, vw, vh, roi, axis) {
  const useRoi = Boolean(roi?.active && roi.vw === vw && roi.vh === vh);
  const x = useRoi ? roi.sx : 0;
  const y = useRoi ? roi.sy : 0;
  const w = useRoi ? roi.sw : vw;
  const h = useRoi ? roi.sh : vh;
  const limit = Math.min(MAX_CAMERA_AXIS, axis);
  const scale = Math.max(160 / w, 120 / h,
    Math.min(1, limit / (useRoi ? Math.max(w, h) : w)));
  const cw = Math.max(160, Math.min(limit, Math.floor(w * scale)));
  const ch = Math.max(120, Math.min(limit, Math.floor(h * scale)));
  out.vw = vw;
  out.vh = vh;
  out.useRoi = useRoi;
  out.cw = cw;
  out.ch = ch;
  out.sw = Math.min(w, cw / scale);
  out.sh = Math.min(h, ch / scale);
  out.sx = x + (w - out.sw) / 2;
  out.sy = y + (h - out.sh) / 2;
  return out;
}

// Keep the preview CPU-readable. Uploading it to WebGL just to read it
// straight back would introduce a synchronous GPU round trip.
export function drawCamera(canvas, ctx, video, meta) {
  const { sx, sy, sw, sh, cw, ch } = meta;
  if (canvas.width !== cw) canvas.width = cw;
  if (canvas.height !== ch) canvas.height = ch;
  ctx.imageSmoothingEnabled = false;
  ctx.drawImage(video, sx, sy, sw, sh, 0, 0, cw, ch);
}
