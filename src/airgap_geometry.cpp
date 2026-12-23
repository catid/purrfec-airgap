/*
 * purrfec-airgap (AIRGAP_1.0) — Caracal v1.0 4-Corner + Radial k1 + 100-Saddle Mesh Tracker
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_internal.hpp"
#include <algorithm>

namespace airgap::internal {
namespace {

struct PtCorr {
  double disp_x;
  double disp_y;
  double cam_u;
  double cam_v;
};

[[maybe_unused]] static inline bool solve_linear_8x8(double A[8][9], double x_out[8]) noexcept {
  for (int col = 0; col < 8; ++col) {
    int piv = col;
    double best = std::abs(A[col][col]);
    for (int row = col + 1; row < 8; ++row) {
      const double v = std::abs(A[row][col]);
      if (v > best) {
        best = v;
        piv = row;
      }
    }
    if (!(best > 1e-13)) return false;
    if (piv != col) {
      for (int k = col; k <= 8; ++k) {
        std::swap(A[col][k], A[piv][k]);
      }
    }
    const double inv_d = 1.0 / A[col][col];
    for (int k = col; k <= 8; ++k) {
      A[col][k] *= inv_d;
    }
    for (int row = 0; row < 8; ++row) {
      if (row == col) continue;
      const double f = A[row][col];
      if (f == 0.0) continue;
      for (int k = col; k <= 8; ++k) {
        A[row][k] -= f * A[col][k];
      }
    }
  }
  for (int i = 0; i < 8; ++i) {
    if (!std::isfinite(A[i][8])) return false;
    x_out[i] = A[i][8];
  }
  return true;
}

// Hartley-normalized least-squares 2D projective homography (disp_x, disp_y) -> pinhole (xn, yn)
static bool fit_homography_norm(
    const PtCorr *pts, const double *pin_x, const double *pin_y,
    uint32_t n, double out_H[9]) noexcept {
  if (n < 4u) return false;
  double mx = 0.0, my = 0.0, ux = 0.0, uy = 0.0;
  for (uint32_t i = 0u; i < n; ++i) {
    mx += pts[i].disp_x;
    my += pts[i].disp_y;
    ux += pin_x[i];
    uy += pin_y[i];
  }
  const double inv_n = 1.0 / static_cast<double>(n);
  mx *= inv_n; my *= inv_n; ux *= inv_n; uy *= inv_n;

  double sd = 0.0, sp = 0.0;
  for (uint32_t i = 0u; i < n; ++i) {
    sd += std::hypot(pts[i].disp_x - mx, pts[i].disp_y - my);
    sp += std::hypot(pin_x[i] - ux, pin_y[i] - uy);
  }
  sd *= inv_n; sp *= inv_n;
  if (!(sd > 1e-9 && sp > 1e-9)) return false;

  const double s_d = 1.4142135623730951 / sd;
  const double s_p = 1.4142135623730951 / sp;

  double AtA[8][9] = {};
  for (uint32_t i = 0u; i < n; ++i) {
    const double X = (pts[i].disp_x - mx) * s_d;
    const double Y = (pts[i].disp_y - my) * s_d;
    const double U = (pin_x[i] - ux) * s_p;
    const double V = (pin_y[i] - uy) * s_p;

    const double r0[8] = {X, Y, 1.0, 0.0, 0.0, 0.0, -U * X, -U * Y};
    const double r1[8] = {0.0, 0.0, 0.0, X, Y, 1.0, -V * X, -V * Y};
    for (int a = 0; a < 8; ++a) {
      for (int b = 0; b < 8; ++b) {
        AtA[a][b] += r0[a] * r0[b] + r1[a] * r1[b];
      }
      AtA[a][8] += r0[a] * U + r1[a] * V;
    }
  }

  double h_norm[8] = {};
  if (!solve_linear_8x8(AtA, h_norm)) return false;

  // Denormalize: H = T_p^{-1} * H_norm * T_d
  // T_d = [s_d, 0, -s_d*mx; 0, s_d, -s_d*my; 0, 0, 1]
  // T_p^{-1} = [1/s_p, 0, ux; 0, 1/s_p, uy; 0, 0, 1]
  const double Hn[9] = {
      h_norm[0], h_norm[1], h_norm[2],
      h_norm[3], h_norm[4], h_norm[5],
      h_norm[6], h_norm[7], 1.0};
  const double Td[9] = {
      s_d, 0.0, -s_d * mx,
      0.0, s_d, -s_d * my,
      0.0, 0.0, 1.0};
  const double Tpi[9] = {
      1.0 / s_p, 0.0, ux,
      0.0, 1.0 / s_p, uy,
      0.0, 0.0, 1.0};

  double tmp[9] = {};
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      tmp[r * 3 + c] = Hn[r * 3 + 0] * Td[0 * 3 + c] +
                       Hn[r * 3 + 1] * Td[1 * 3 + c] +
                       Hn[r * 3 + 2] * Td[2 * 3 + c];
    }
  }
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      out_H[r * 3 + c] = Tpi[r * 3 + 0] * tmp[0 * 3 + c] +
                         Tpi[r * 3 + 1] * tmp[1 * 3 + c] +
                         Tpi[r * 3 + 2] * tmp[2 * 3 + c];
    }
  }
  return std::abs(out_H[8]) > 1e-12;
}

[[maybe_unused]] static inline void project_distorted(
    const double H[9], double k1, double cx, double cy, double f,
    double disp_x, double disp_y, double *out_u, double *out_v) noexcept {
  const double w = H[6] * disp_x + H[7] * disp_y + H[8];
  const double inv_w = (std::abs(w) > 1e-12) ? (1.0 / w) : 1.0;
  const double xn = (H[0] * disp_x + H[1] * disp_y + H[2]) * inv_w;
  const double yn = (H[3] * disp_x + H[4] * disp_y + H[5]) * inv_w;
  const double r2 = xn * xn + yn * yn;
  const double scale = 1.0 + k1 * r2;
  *out_u = cx + f * xn * scale;
  *out_v = cy + f * yn * scale;
}

static double eval_k1_model(
    const PtCorr *pts, uint32_t n, double k1,
    double cx, double cy, double f, double out_H[9]) noexcept {
  caracal_camera_t cam{};
  caracal_camera_init(&cam);
  cam.model = (std::abs(k1) < 1e-9) ? CARACAL_PINHOLE : CARACAL_BROWN_CONRADY;
  cam.fx = f;
  cam.fy = f;
  cam.cx = cx;
  cam.cy = cy;
  cam.k1 = k1;

  double pin_x[16];
  double pin_y[16];
  for (uint32_t i = 0u; i < n; ++i) {
    double up = 0.0, vp = 0.0;
    if (caracal_undistort_point(&cam, pts[i].cam_u, pts[i].cam_v, &up, &vp) != CARACAL_OK) {
      return 1e18;
    }
    pin_x[i] = (up - cx) / f;
    pin_y[i] = (vp - cy) / f;
  }

  double H[9] = {};
  if (!fit_homography_norm(pts, pin_x, pin_y, n, H)) {
    return 1e18;
  }

  // 2 IRLS / linearized Gauss-Newton reprojection polish iterations on H
  for (int it = 0; it < 2; ++it) {
    double AtA[8][9] = {};
    for (uint32_t i = 0u; i < n; ++i) {
      const double X = pts[i].disp_x;
      const double Y = pts[i].disp_y;
      const double w = H[6] * X + H[7] * Y + H[8];
      if (!(std::abs(w) > 1e-9)) continue;
      const double iw = 1.0 / w;
      const double xn = (H[0] * X + H[1] * Y + H[2]) * iw;
      const double yn = (H[3] * X + H[4] * Y + H[5]) * iw;
      const double r2 = xn * xn + yn * yn;
      const double sc = 1.0 + k1 * r2;
      const double u_hat = cx + f * xn * sc;
      const double v_hat = cy + f * yn * sc;
      const double eu = pts[i].cam_u - u_hat;
      const double ev = pts[i].cam_v - v_hat;

      const double du_dxn = f * (sc + 2.0 * k1 * xn * xn);
      const double du_dyn = f * (2.0 * k1 * xn * yn);
      const double dv_dxn = du_dyn;
      const double dv_dyn = f * (sc + 2.0 * k1 * yn * yn);

      const double dxn[8] = {X * iw, Y * iw, iw, 0.0, 0.0, 0.0, -xn * X * iw, -xn * Y * iw};
      const double dyn[8] = {0.0, 0.0, 0.0, X * iw, Y * iw, iw, -yn * X * iw, -yn * Y * iw};
      double ju[8], jv[8];
      for (int k = 0; k < 8; ++k) {
        ju[k] = du_dxn * dxn[k] + du_dyn * dyn[k];
        jv[k] = dv_dxn * dxn[k] + dv_dyn * dyn[k];
      }
      for (int a = 0; a < 8; ++a) {
        for (int b = 0; b < 8; ++b) {
          AtA[a][b] += ju[a] * ju[b] + jv[a] * jv[b];
        }
        AtA[a][8] += ju[a] * eu + jv[a] * ev;
      }
    }
    for (int a = 0; a < 8; ++a) AtA[a][a] += 1e-9;
    double delta[8] = {};
    if (solve_linear_8x8(AtA, delta)) {
      for (int k = 0; k < 8; ++k) H[k] += delta[k];
    }
  }

  double sse = 0.0;
  for (uint32_t i = 0u; i < n; ++i) {
    double u_hat = 0.0, v_hat = 0.0;
    project_distorted(H, k1, cx, cy, f, pts[i].disp_x, pts[i].disp_y, &u_hat, &v_hat);
    const double dx = u_hat - pts[i].cam_u;
    const double dy = v_hat - pts[i].cam_v;
    sse += dx * dx + dy * dy;
  }
  std::memcpy(out_H, H, sizeof(H));
  return sse;
}

[[maybe_unused]] static inline double sample_luma_bilinear(
    const uint8_t *luma, uint32_t w, uint32_t h, double u, double v) noexcept {
  if (!(u >= 0.0 && v >= 0.0 && u <= static_cast<double>(w - 1u) && v <= static_cast<double>(h - 1u))) {
    return 128.0;
  }
  int32_t x0 = static_cast<int32_t>(u);
  int32_t y0 = static_cast<int32_t>(v);
  if (x0 >= static_cast<int32_t>(w) - 1) x0 = static_cast<int32_t>(w) - 2;
  if (y0 >= static_cast<int32_t>(h) - 1) y0 = static_cast<int32_t>(h) - 2;
  const double fx = u - static_cast<double>(x0);
  const double fy = v - static_cast<double>(y0);
  const size_t row0 = static_cast<size_t>(y0) * w + static_cast<size_t>(x0);
  const size_t row1 = row0 + w;
  const double p00 = static_cast<double>(luma[row0]);
  const double p10 = static_cast<double>(luma[row0 + 1u]);
  const double p01 = static_cast<double>(luma[row1]);
  const double p11 = static_cast<double>(luma[row1 + 1u]);
  return (1.0 - fy) * ((1.0 - fx) * p00 + fx * p10) +
         fy * ((1.0 - fx) * p01 + fx * p11);
}

[[maybe_unused]] static inline uint8_t sample_max_rgb_nearest(
    const void *pixels, uint32_t pixfmt, uint32_t w, uint32_t h, size_t stride,
    double u, double v) noexcept {
  const int32_t xi = static_cast<int32_t>(u + 0.5);
  const int32_t yi = static_cast<int32_t>(v + 0.5);
  if (xi < 0 || yi < 0 || xi >= static_cast<int32_t>(w) || yi >= static_cast<int32_t>(h)) {
    return 0u;
  }
  const auto *row = static_cast<const uint8_t *>(pixels) +
                    static_cast<ptrdiff_t>(yi) * static_cast<ptrdiff_t>(stride);
  switch (pixfmt) {
    case AIRGAP_PIXFMT_RGBA8:
    case AIRGAP_PIXFMT_BGRA8: {
      const uint8_t *p = row + static_cast<size_t>(xi) * 4u;
      return std::max({p[0], p[1], p[2]});
    }
    case AIRGAP_PIXFMT_RGB8: {
      const uint8_t *p = row + static_cast<size_t>(xi) * 3u;
      return std::max({p[0], p[1], p[2]});
    }
    case AIRGAP_PIXFMT_GRAY8:
      return row[xi];
    default:
      return 0u;
  }
}

// Subpixel X-saddle refiner in display-tangent space around predicted (disp_sx, disp_sy)
static bool refine_saddle_point(
    const ScreenRegistration &reg,
    const uint8_t *cam_luma,
    const void *cam_pixels,
    uint32_t cam_pixfmt,
    uint32_t cam_w,
    uint32_t cam_h,
    size_t cam_stride,
    double disp_sx,
    double disp_sy,
    double *out_du,
    double *out_dv) noexcept {
  double u0 = 0.0, v0 = 0.0;
  project_distorted(reg.H, reg.radial_k1, reg.cam_cx, reg.cam_cy, reg.cam_f, disp_sx, disp_sy, &u0, &v0);
  if (!(u0 >= 10.0 && v0 >= 10.0 &&
        u0 <= static_cast<double>(cam_w) - 11.0 &&
        v0 <= static_cast<double>(cam_h) - 11.0)) {
    return false;
  }

  // Reject glare-saturated saddles
  for (int gy = -4; gy <= 4; gy += 4) {
    for (int gx = -4; gx <= 4; gx += 4) {
      if (sample_max_rgb_nearest(
              cam_pixels, cam_pixfmt, cam_w, cam_h, cam_stride,
              u0 + static_cast<double>(gx), v0 + static_cast<double>(gy)) >= kGlareThresholdDn) {
        return false;
      }
    }
  }

  // Local Jacobian from display pixels -> camera pixels at (disp_sx, disp_sy)
  double ux1 = 0.0, vx1 = 0.0, uy1 = 0.0, vy1 = 0.0;
  project_distorted(reg.H, reg.radial_k1, reg.cam_cx, reg.cam_cy, reg.cam_f, disp_sx + 1.0, disp_sy, &ux1, &vx1);
  project_distorted(reg.H, reg.radial_k1, reg.cam_cx, reg.cam_cy, reg.cam_f, disp_sx, disp_sy + 1.0, &uy1, &vy1);
  const double j_ux = ux1 - u0, j_vx = vx1 - v0;
  const double j_uy = uy1 - u0, j_vy = vy1 - v0;

  auto score_disp_offset = [&](double dx, double dy) noexcept -> double {
    const double cu = u0 + j_ux * dx + j_uy * dy;
    const double cv = v0 + j_vx * dx + j_vy * dy;
    // Sample 4 quadrant centers at +/-2.5 and +/-4.5 display pixels from saddle center
    double acc = 0.0;
    const double offs[4] = {0.5, 1.5, 2.5, 3.5};
    const double wts[4]  = {0.40, 0.30, 0.20, 0.10};
    for (int qi = 0; qi < 4; ++qi) {
      const double rx = offs[qi];
      for (int qj = 0; qj < 4; ++qj) {
        const double ry = offs[qj];
        const double w = wts[qi] * wts[qj];
        const double tl = sample_luma_bilinear(cam_luma, cam_w, cam_h,
                                               cu + j_ux * (-rx) + j_uy * (-ry),
                                               cv + j_vx * (-rx) + j_vy * (-ry));
        const double br = sample_luma_bilinear(cam_luma, cam_w, cam_h,
                                               cu + j_ux * (+rx) + j_uy * (+ry),
                                               cv + j_vx * (+rx) + j_vy * (+ry));
        const double tr = sample_luma_bilinear(cam_luma, cam_w, cam_h,
                                               cu + j_ux * (+rx) + j_uy * (-ry),
                                               cv + j_vx * (+rx) + j_vy * (-ry));
        const double bl = sample_luma_bilinear(cam_luma, cam_w, cam_h,
                                               cu + j_ux * (-rx) + j_uy * (+ry),
                                               cv + j_vx * (-rx) + j_vy * (+ry));
        acc += w * ((tl + br) - (tr + bl));
      }
    }
    return acc * 0.5;
  };

  // Two-stage coarse (step 1.5 px) + local fine (step 0.5 px) search over [-4.5, +4.5] display pixels
  double coarse_dx = 0.0, coarse_dy = 0.0;
  double best_sc = -1e18;
  for (int iy = -3; iy <= 3; ++iy) {
    for (int ix = -3; ix <= 3; ++ix) {
      const double dx = static_cast<double>(ix) * 1.5;
      const double dy = static_cast<double>(iy) * 1.5;
      const double sc = score_disp_offset(dx, dy);
      if (sc > best_sc) {
        best_sc = sc;
        coarse_dx = dx;
        coarse_dy = dy;
      }
    }
  }
  double best_dx = coarse_dx, best_dy = coarse_dy;
  for (int iy = -2; iy <= 2; ++iy) {
    for (int ix = -2; ix <= 2; ++ix) {
      const double dx = coarse_dx + static_cast<double>(ix) * 0.5;
      const double dy = coarse_dy + static_cast<double>(iy) * 0.5;
      const double sc = score_disp_offset(dx, dy);
      if (sc > best_sc) {
        best_sc = sc;
        best_dx = dx;
        best_dy = dy;
      }
    }
  }
  // Require meaningful contrast across the X-saddle
  if (!(best_sc > 22.0)) return false;

  // Fine 3x3 parabola peak interpolation at step h = 0.35 display px
  const double h = 0.35;
  const double s00 = score_disp_offset(best_dx, best_dy);
  const double sxm = score_disp_offset(best_dx - h, best_dy);
  const double sxp = score_disp_offset(best_dx + h, best_dy);
  const double sym = score_disp_offset(best_dx, best_dy - h);
  const double syp = score_disp_offset(best_dx, best_dy + h);

  const double d2x = sxm - 2.0 * s00 + sxp;
  const double d2y = sym - 2.0 * s00 + syp;
  if (d2x < -1e-4) {
    const double sub_x = 0.5 * h * (sxm - sxp) / d2x;
    if (std::abs(sub_x) <= h) best_dx += sub_x;
  }
  if (d2y < -1e-4) {
    const double sub_y = 0.5 * h * (sym - syp) / d2y;
    if (std::abs(sub_y) <= h) best_dy += sub_y;
  }

  *out_du = j_ux * best_dx + j_uy * best_dy;
  *out_dv = j_vx * best_dx + j_vy * best_dy;
  return true;
}

} // namespace

bool register_camera_frame(
    const airgap_config_t &cfg,
    airgap_backend_t active_backend,
    const uint8_t *cam_luma,
    const void *cam_pixels,
    uint32_t cam_pixfmt,
    uint32_t cam_w,
    uint32_t cam_h,
    size_t cam_stride,
    caracal_workspace_t caracal_ws,
    caracal_detection_t *det_scratch16,
    ScreenRegistration *out_reg) noexcept {
  std::memset(out_reg, 0, sizeof(*out_reg));
  out_reg->detected_preset = cfg.preset;

  caracal_config_t ccfg{};
  caracal_config_init(&ccfg);
  ccfg.profile = CARACAL_FAR;
  ccfg.backend = map_backend_to_caracal(active_backend);
  ccfg.detect_flags = CARACAL_FLAG_MULTIPLE | CARACAL_FLAG_REFINE;
  ccfg.camera.model = CARACAL_PINHOLE;
  ccfg.camera.fx = 0.5 * std::hypot(static_cast<double>(cam_w), static_cast<double>(cam_h));
  ccfg.camera.fy = ccfg.camera.fx;
  ccfg.camera.cx = (static_cast<double>(cam_w) - 1.0) * 0.5;
  ccfg.camera.cy = (static_cast<double>(cam_h) - 1.0) * 0.5;

  for (int i = 0; i < 16; ++i) {
    caracal_detection_init(&det_scratch16[i]);
  }
  int det_count = 0;
  if (caracal_detect(
          &ccfg, caracal_ws, cam_luma,
          static_cast<int>(cam_w), static_cast<int>(cam_h), static_cast<int>(cam_w),
          det_scratch16, 16, &det_count) != CARACAL_OK) {
    return false;
  }

  // Match up to 4 corner CARACAL_FAR anchors:
  // 0 = TL (ID 0), 1 = TR (ID 1), 2 = BR (ID 2), 3 = BL (ID 64..127)
  const caracal_detection_t *matched[4] = {nullptr, nullptr, nullptr, nullptr};
  for (int i = 0; i < det_count; ++i) {
    const auto &d = det_scratch16[i];
    if (d.mirrored || d.inverted) continue;
    if (d.id >= 0 && d.id <= 2) {
      if (matched[d.id] == nullptr || d.confidence > matched[d.id]->confidence) {
        matched[d.id] = &d;
      }
    } else if (d.id >= 64 && d.id <= 127) {
      if (matched[3] == nullptr || d.confidence > matched[3]->confidence) {
        matched[3] = &d;
      }
    }
  }

  // Canonical print core corners (integer pixel centers: [11.5, 107.5] inside 120x120 box)
  const double ax0[4] = {0.0, static_cast<double>(AIRGAP_DEFAULT_WIDTH - 120u),
                         static_cast<double>(AIRGAP_DEFAULT_WIDTH - 120u), 0.0};
  const double ay0[4] = {0.0, 0.0, static_cast<double>(AIRGAP_DEFAULT_HEIGHT - 120u),
                         static_cast<double>(AIRGAP_DEFAULT_HEIGHT - 120u)};
  const double core_dx[4] = {11.5, 107.5, 107.5, 11.5};
  const double core_dy[4] = {11.5, 11.5, 107.5, 107.5};

  PtCorr corrs[16];
  uint32_t n_pts = 0u;
  uint32_t n_anchors = 0u;
  for (uint32_t a = 0u; a < 4u; ++a) {
    if (matched[a] == nullptr) continue;
    ++n_anchors;
    if (a == 3u) {
      out_reg->detected_mode_epoch = static_cast<uint32_t>(matched[3]->id - 64);
      out_reg->detected_preset = out_reg->detected_mode_epoch & 0x3u;
      out_reg->preset_from_anchor = true;
    }
    for (uint32_t c = 0u; c < 4u; ++c) {
      corrs[n_pts++] = {
          ax0[a] + core_dx[c],
          ay0[a] + core_dy[c],
          matched[a]->corners[2u * c],
          matched[a]->corners[2u * c + 1u],
      };
    }
  }

  out_reg->anchors_detected = n_anchors;
  // Require at least 3 corner anchors (>= 12 non-collinear points spanning screen!)
  if (n_anchors < 3u || n_pts < 12u) {
    return false;
  }

  out_reg->cam_cx = (static_cast<double>(cam_w) - 1.0) * 0.5;
  out_reg->cam_cy = (static_cast<double>(cam_h) - 1.0) * 0.5;
  out_reg->cam_f = 0.5 * std::hypot(static_cast<double>(cam_w), static_cast<double>(cam_h));

  // Self-calibrating 1D search over radial distortion k1 in [-0.45, +0.20]:
  // Evaluates k1 == 0 first, then coarse + golden-section search
  double best_H[9] = {};
  double best_k1 = 0.0;
  double best_sse = eval_k1_model(
      corrs, n_pts, 0.0, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f, best_H);

  // Only search k1 if pinhole fit has non-trivial curvature residual (> 0.6 px RMS)
  if (best_sse > 0.36 * static_cast<double>(n_pts)) {
    double cand_H[9] = {};
    for (int step = -18; step <= 8; ++step) {
      const double k1 = static_cast<double>(step) * 0.025;
      const double sse = eval_k1_model(
          corrs, n_pts, k1, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f, cand_H);
      if (sse < best_sse) {
        best_sse = sse;
        best_k1 = k1;
        std::memcpy(best_H, cand_H, sizeof(best_H));
      }
    }
    // Golden-section polish around best_k1 +/- 0.03
    double lo = std::max(-0.50, best_k1 - 0.03);
    double hi = std::min(0.25, best_k1 + 0.03);
    const double phi = 0.6180339887498949;
    double x1 = hi - phi * (hi - lo);
    double x2 = lo + phi * (hi - lo);
    double H1[9] = {}, H2[9] = {};
    double f1 = eval_k1_model(corrs, n_pts, x1, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f, H1);
    double f2 = eval_k1_model(corrs, n_pts, x2, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f, H2);
    for (int it = 0; it < 12; ++it) {
      if (f1 < f2) {
        if (f1 < best_sse) { best_sse = f1; best_k1 = x1; std::memcpy(best_H, H1, sizeof(best_H)); }
        hi = x2; x2 = x1; f2 = f1; std::memcpy(H2, H1, sizeof(H1));
        x1 = hi - phi * (hi - lo);
        f1 = eval_k1_model(corrs, n_pts, x1, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f, H1);
      } else {
        if (f2 < best_sse) { best_sse = f2; best_k1 = x2; std::memcpy(best_H, H2, sizeof(best_H)); }
        lo = x1; x1 = x2; f1 = f2; std::memcpy(H1, H2, sizeof(H2));
        x2 = lo + phi * (hi - lo);
        f2 = eval_k1_model(corrs, n_pts, x2, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f, H2);
      }
    }
  }

  if (!(best_sse < 144.0 * static_cast<double>(n_pts))) {
    return false;
  }

  out_reg->radial_k1 = best_k1;
  std::memcpy(out_reg->H, best_H, sizeof(best_H));

  // Populate 4 outer screen corners in camera pixels for HUD overlay
  const double sx[4] = {-0.5, static_cast<double>(AIRGAP_DEFAULT_WIDTH) - 0.5,
                        static_cast<double>(AIRGAP_DEFAULT_WIDTH) - 0.5, -0.5};
  const double sy[4] = {-0.5, -0.5, static_cast<double>(AIRGAP_DEFAULT_HEIGHT) - 0.5,
                        static_cast<double>(AIRGAP_DEFAULT_HEIGHT) - 0.5};
  for (int c = 0; c < 4; ++c) {
    project_distorted(
        out_reg->H, out_reg->radial_k1, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f,
        sx[c], sy[c], &out_reg->screen_quad[2 * c], &out_reg->screen_quad[2 * c + 1]);
  }

  // Build 8 x 13 subpixel X-saddle residual mesh:
  // Col 0 = left edge (x = 55.5), Cols 1..11 = 11 interior saddles, Col 12 = right edge (x = 1607.5)
  out_reg->mesh_x[0] = static_cast<double>(kEdgeSaddleGlobalCols[0] * 8u) + 7.5;
  for (uint32_t s = 0u; s < kInnerSaddlesPerStrip; ++s) {
    out_reg->mesh_x[1u + s] =
        static_cast<double>((kActiveColStart + kInnerSaddleLocalCols[s]) * 8u) + 7.5;
  }
  out_reg->mesh_x[12] = static_cast<double>(kEdgeSaddleGlobalCols[1] * 8u) + 7.5;

  uint32_t tracked = 0u;
  for (uint32_t r = 0u; r < AIRGAP_STRIP_COUNT; ++r) {
    const double sy_mid = static_cast<double>((r * AIRGAP_STRIP_CELL_ROWS + 6u) * 8u) + 7.5;
    out_reg->mesh_y[r] = sy_mid;

    bool ok[13] = {};
    double du[13] = {};
    double dv[13] = {};

    // In strips 0 & 7, cols 0 & 12 sit inside the corner FAR anchors (residual ~ 0 if anchor matched)
    if (r == 0u) {
      if (matched[0] != nullptr) { ok[0] = true; du[0] = 0.0; dv[0] = 0.0; }
      if (matched[1] != nullptr) { ok[12] = true; du[12] = 0.0; dv[12] = 0.0; }
    } else if (r == 7u) {
      if (matched[3] != nullptr) { ok[0] = true; du[0] = 0.0; dv[0] = 0.0; }
      if (matched[2] != nullptr) { ok[12] = true; du[12] = 0.0; dv[12] = 0.0; }
    } else {
      if (refine_saddle_point(*out_reg, cam_luma, cam_pixels, cam_pixfmt, cam_w, cam_h, cam_stride,
                              out_reg->mesh_x[0], sy_mid, &du[0], &dv[0])) {
        ok[0] = true;
        ++tracked;
      }
      if (refine_saddle_point(*out_reg, cam_luma, cam_pixels, cam_pixfmt, cam_w, cam_h, cam_stride,
                              out_reg->mesh_x[12], sy_mid, &du[12], &dv[12])) {
        ok[12] = true;
        ++tracked;
      }
    }

    for (uint32_t s = 0u; s < kInnerSaddlesPerStrip; ++s) {
      const uint32_t idx = 1u + s;
      if (refine_saddle_point(*out_reg, cam_luma, cam_pixels, cam_pixfmt, cam_w, cam_h, cam_stride,
                              out_reg->mesh_x[idx], sy_mid, &du[idx], &dv[idx])) {
        ok[idx] = true;
        ++tracked;
      }
    }

    // Fill any glare-occluded / missed saddle columns along strip r by nearest/linear interpolation
    int first_ok = -1;
    for (int c = 0; c < 13; ++c) {
      if (ok[c]) { first_ok = c; break; }
    }
    if (first_ok >= 0) {
      for (int c = 0; c < first_ok; ++c) {
        du[c] = du[first_ok];
        dv[c] = dv[first_ok];
      }
      int prev = first_ok;
      for (int c = first_ok + 1; c < 13; ++c) {
        if (ok[c]) {
          for (int m = prev + 1; m < c; ++m) {
            const double t = (out_reg->mesh_x[m] - out_reg->mesh_x[prev]) /
                             (out_reg->mesh_x[c] - out_reg->mesh_x[prev]);
            du[m] = du[prev] + t * (du[c] - du[prev]);
            dv[m] = dv[prev] + t * (dv[c] - dv[prev]);
          }
          prev = c;
        }
      }
      for (int c = prev + 1; c < 13; ++c) {
        du[c] = du[prev];
        dv[c] = dv[prev];
      }
    }

    for (int c = 0; c < 13; ++c) {
      const int cm = (c > 0) ? (c - 1) : 0;
      const int cp = (c < 12) ? (c + 1) : 12;
      out_reg->mesh_du[r][c] = 0.25 * du[cm] + 0.50 * du[c] + 0.25 * du[cp];
      out_reg->mesh_dv[r][c] = 0.25 * dv[cm] + 0.50 * dv[c] + 0.25 * dv[cp];
    }
  }

  out_reg->saddles_tracked = tracked;
  out_reg->valid = true;
  return true;
}

void map_display_to_camera(
    const ScreenRegistration &reg, double disp_x, double disp_y,
    double *out_u, double *out_v) noexcept {
  double u = 0.0, v = 0.0;
  project_distorted(reg.H, reg.radial_k1, reg.cam_cx, reg.cam_cy, reg.cam_f, disp_x, disp_y, &u, &v);

  // Bilinear interpolation in the 8 x 13 X-saddle residual mesh
  int r0 = 0;
  double ty = 0.0;
  if (disp_y <= reg.mesh_y[0]) {
    r0 = 0; ty = 0.0;
  } else if (disp_y >= reg.mesh_y[AIRGAP_STRIP_COUNT - 1u]) {
    r0 = static_cast<int>(AIRGAP_STRIP_COUNT) - 2; ty = 1.0;
  } else {
    for (int r = 0; r < static_cast<int>(AIRGAP_STRIP_COUNT) - 1; ++r) {
      if (disp_y <= reg.mesh_y[r + 1]) {
        r0 = r;
        ty = (disp_y - reg.mesh_y[r]) / (reg.mesh_y[r + 1] - reg.mesh_y[r]);
        break;
      }
    }
  }

  int c0 = 0;
  double tx = 0.0;
  if (disp_x <= reg.mesh_x[0]) {
    c0 = 0; tx = 0.0;
  } else if (disp_x >= reg.mesh_x[12]) {
    c0 = 11; tx = 1.0;
  } else {
    for (int c = 0; c < 12; ++c) {
      if (disp_x <= reg.mesh_x[c + 1]) {
        c0 = c;
        tx = (disp_x - reg.mesh_x[c]) / (reg.mesh_x[c + 1] - reg.mesh_x[c]);
        break;
      }
    }
  }

  const double du0 = (1.0 - tx) * reg.mesh_du[r0][c0] + tx * reg.mesh_du[r0][c0 + 1];
  const double du1 = (1.0 - tx) * reg.mesh_du[r0 + 1][c0] + tx * reg.mesh_du[r0 + 1][c0 + 1];
  const double dv0 = (1.0 - tx) * reg.mesh_dv[r0][c0] + tx * reg.mesh_dv[r0][c0 + 1];
  const double dv1 = (1.0 - tx) * reg.mesh_dv[r0 + 1][c0] + tx * reg.mesh_dv[r0 + 1][c0 + 1];

  *out_u = u + (1.0 - ty) * du0 + ty * du1;
  *out_v = v + (1.0 - ty) * dv0 + ty * dv1;
}

} // namespace airgap::internal
