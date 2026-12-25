/*
 * purrfec-airgap (AIRGAP_1.0) — Caracal v1.0 4-Corner + Radial k1 + Multi-Grid Saddle Mesh Tracker
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap_internal.hpp"
#include <algorithm>
#include <array>

namespace airgap::internal {
namespace {

// Compile-time exact (d/255)^2.2 LUT in .rodata (0 .bss!), eliminating runtime std::pow in border scans
consteval std::array<double, 256> build_gamma22_lut() noexcept {
  std::array<double, 256> lut{};
  lut[0] = 0.0;
  lut[255] = 1.0;
  for (uint32_t i = 1u; i < 255u; ++i) {
    const double s = static_cast<double>(i) * (1.0 / 255.0);
    double r = s;
    for (int it = 0; it < 24; ++it) {
      const double r2 = r * r;
      const double r4 = r2 * r2;
      r = (4.0 * r + s / r4) * 0.2;
    }
    lut[i] = s * s * r;
  }
  return lut;
}

static constexpr std::array<double, 256> kGamma22Lut = build_gamma22_lut();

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

static bool fit_homography_norm(
    const PtCorr *pts, const double *pin_x, const double *pin_y,
    uint32_t n, double out_H[9], double ridge_proj_x = 0.0, double ridge_proj_y = 0.0) noexcept {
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

  if (ridge_proj_x > 0.0) AtA[6][6] += ridge_proj_x * static_cast<double>(n);
  if (ridge_proj_y > 0.0) AtA[7][7] += ridge_proj_y * static_cast<double>(n);
  double h_norm[8] = {};
  if (!solve_linear_8x8(AtA, h_norm)) return false;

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

  if (n < 4u || n > 40u) return 1e18;
  double pin_x[40];
  double pin_y[40];
  for (uint32_t i = 0u; i < n; ++i) {
    double up = 0.0, vp = 0.0;
    if (caracal_undistort_point(&cam, pts[i].cam_u, pts[i].cam_v, &up, &vp) != CARACAL_OK) {
      return 1e18;
    }
    pin_x[i] = (up - cx) / f;
    pin_y[i] = (vp - cy) / f;
  }

  double min_dx = pts[0].disp_x, max_dx = pts[0].disp_x;
  double min_dy = pts[0].disp_y, max_dy = pts[0].disp_y;
  for (uint32_t i = 1u; i < n; ++i) {
    min_dx = std::min(min_dx, pts[i].disp_x); max_dx = std::max(max_dx, pts[i].disp_x);
    min_dy = std::min(min_dy, pts[i].disp_y); max_dy = std::max(max_dy, pts[i].disp_y);
  }
  // Regularize horizontal vanishing-line DoF on single-anchor (n == 4) and narrow 2-micro-anchor vertical pairs (< 220 px dx)!
  const double rx = (n <= 4u) ? 0.0020 : (((max_dx - min_dx) < 220.0) ? 0.030 : 0.0);
  const double ry = (n <= 4u) ? 0.0020 : (((max_dy - min_dy) < 120.0) ? 0.030 : 0.0);
  double H[9] = {};
  if (!fit_homography_norm(pts, pin_x, pin_y, n, H, rx, ry)) {
    return 1e18;
  }

  for (int it = 0; it < ((n >= 8u && rx == 0.0 && ry == 0.0) ? 2 : 0); ++it) {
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

// Subpixel X-saddle refiner scaled by `cell_scale = cell_px / 8.0`
static bool refine_saddle_point(
    const ScreenRegistration &reg,
    double cell_scale,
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
  if (!(u0 >= 8.0 && v0 >= 8.0 &&
        u0 <= static_cast<double>(cam_w) - 9.0 &&
        v0 <= static_cast<double>(cam_h) - 9.0)) {
    return false;
  }

  for (int gy = -4; gy <= 4; gy += 4) {
    for (int gx = -4; gx <= 4; gx += 4) {
      if (sample_max_rgb_nearest(
              cam_pixels, cam_pixfmt, cam_w, cam_h, cam_stride,
              u0 + static_cast<double>(gx), v0 + static_cast<double>(gy)) >= kGlareThresholdDn) {
        return false;
      }
    }
  }

  double ux1 = 0.0, vx1 = 0.0, uy1 = 0.0, vy1 = 0.0;
  project_distorted(reg.H, reg.radial_k1, reg.cam_cx, reg.cam_cy, reg.cam_f, disp_sx + 1.0, disp_sy, &ux1, &vx1);
  project_distorted(reg.H, reg.radial_k1, reg.cam_cx, reg.cam_cy, reg.cam_f, disp_sx, disp_sy + 1.0, &uy1, &vy1);
  const double j_ux = ux1 - u0, j_vx = vx1 - v0;
  const double j_uy = uy1 - u0, j_vy = vy1 - v0;

  auto score_disp_offset = [&](double dx, double dy) noexcept -> double {
    const double cu = u0 + j_ux * dx + j_uy * dy;
    const double cv = v0 + j_vx * dx + j_vy * dy;
    double acc = 0.0;
    const double offs[4] = {0.5 * cell_scale, 1.5 * cell_scale, 2.5 * cell_scale, 3.5 * cell_scale};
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

  const double c_step = 1.5 * cell_scale;
  const double f_step = 0.5 * cell_scale;
  double coarse_dx = 0.0, coarse_dy = 0.0;
  double best_sc = -1e18;
  for (int iy = -3; iy <= 3; ++iy) {
    for (int ix = -3; ix <= 3; ++ix) {
      const double dx = static_cast<double>(ix) * c_step;
      const double dy = static_cast<double>(iy) * c_step;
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
      const double dx = coarse_dx + static_cast<double>(ix) * f_step;
      const double dy = coarse_dy + static_cast<double>(iy) * f_step;
      const double sc = score_disp_offset(dx, dy);
      if (sc > best_sc) {
        best_sc = sc;
        best_dx = dx;
        best_dy = dy;
      }
    }
  }
  if (!(best_sc > 22.0)) return false;

  const double h = 0.35 * cell_scale;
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

static uint32_t infer_grid_from_top_anchors(
    const caracal_detection_t *tl, const caracal_detection_t *tr) noexcept {
  if (tl == nullptr || tr == nullptr) return 0u;
  const double span = std::hypot(tr->corners[2] - tl->corners[0], tr->corners[3] - tl->corners[1]);
  if (!(span > 32.0)) return 0u;
  const double w_tl = std::hypot(tl->corners[2] - tl->corners[0], tl->corners[3] - tl->corners[1]);
  const double w_tr = std::hypot(tr->corners[2] - tr->corners[0], tr->corners[3] - tr->corners[1]);
  const double ratio = 0.5 * (w_tl + w_tr) / span;
  const double expected[4] = {
      144.0 / 1608.0, // COARSE_69X40  = 0.08955
      120.0 / 1624.0, // WIDE_104X60   = 0.07389
      108.0 / 1637.0, // MED_138X80    = 0.06597
       96.0 / 1640.0, // DENSE_208X120 = 0.05854
  };
  uint32_t best_g = AIRGAP_GRID_DENSE_208X120;
  double best_err = 1e9;
  for (uint32_t i = 0u; i < 4u; ++i) {
    const double err = std::abs(ratio - expected[i]);
    if (err < best_err) {
      best_err = err;
      best_g = i + 1u;
    }
  }
  return best_g;
}


static bool fit_line_huber(
    const double *xs, const double *ys, uint32_t n,
    double *out_slope, double *out_intercept) noexcept {
  if (n < 6u) return false;
  double w[32];
  for (uint32_t i = 0u; i < n; ++i) w[i] = 1.0;
  double m = 0.0, c = 0.0;
  for (int it = 0; it < 3; ++it) {
    double sw = 0.0, sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
    for (uint32_t i = 0u; i < n; ++i) {
      sw  += w[i];
      sx  += w[i] * xs[i];
      sy  += w[i] * ys[i];
      sxx += w[i] * xs[i] * xs[i];
      sxy += w[i] * xs[i] * ys[i];
    }
    const double det = sw * sxx - sx * sx;
    if (!(std::abs(det) > 1e-9)) return false;
    m = (sw * sxy - sx * sy) / det;
    c = (sy - m * sx) / sw;
    for (uint32_t i = 0u; i < n; ++i) {
      const double r = std::abs(ys[i] - (m * xs[i] + c));
      w[i] = (r <= 1.25) ? 1.0 : (1.25 / r);
    }
  }
  double sse = 0.0;
  uint32_t inliers = 0u;
  for (uint32_t i = 0u; i < n; ++i) {
    const double r = ys[i] - (m * xs[i] + c);
    if (std::abs(r) < 3.0) {
      sse += r * r;
      ++inliers;
    }
  }
  if (inliers < (n * 2u) / 3u) return false;
  if (!(sse / static_cast<double>(inliers) < 2.5)) return false;
  *out_slope = m;
  *out_intercept = c;
  return true;
}

// Subpixel Euler-Maclaurin blurred-step 4-line projective screen acquisition fallback
// for extreme 4x..16x far/heavy-defocus Continuous DPW-Tree frames when < 3 CARACAL_FAR anchors resolve.
static bool try_acquire_continuous_screen_quad(
    const uint8_t *cam_luma,
    uint32_t cam_w,
    uint32_t cam_h,
    bool fallback_far_flag,
    bool fallback_ada_flag,
    bool have_bl_anchor,
    uint32_t bl_epoch,
    ScreenRegistration *out_reg) noexcept {
  if (cam_w < 160u || cam_h < 120u) return false;

  // 1. Estimate ambient background luma (outer sensor perimeter) and 96th-percentile bright foreground
  uint32_t hist[256] = {};
  uint32_t b_hist[256] = {};
  uint32_t b_cnt = 0u;
  for (uint32_t y = 0u; y < cam_h; ++y) {
    const uint8_t *row = cam_luma + static_cast<size_t>(y) * cam_w;
    if (y < 3u || y + 3u >= cam_h) {
      for (uint32_t x = 0u; x < cam_w; ++x) {
        b_hist[row[x]]++;
        b_cnt++;
      }
    } else {
      for (uint32_t x = 0u; x < 3u; ++x) {
        b_hist[row[x]]++;
        b_hist[row[cam_w - 1u - x]]++;
        b_cnt += 2u;
      }
    }
    for (uint32_t x = 0u; x < cam_w; x += 2u) {
      hist[row[x]]++;
    }
  }
  uint32_t acc = 0u;
  double base_dn = 32.0;
  for (uint32_t d = 0u; d < 256u; ++d) {
    acc += b_hist[d];
    if (acc * 2u >= b_cnt) {
      base_dn = static_cast<double>(d);
      break;
    }
  }
  const uint32_t tot_s = ((cam_w + 1u) >> 1u) * cam_h;
  acc = 0u;
  double hi_dn = 220.0;
  for (uint32_t d = 0u; d < 256u; ++d) {
    acc += hist[d];
    if (static_cast<uint64_t>(acc) * 1000ULL >= static_cast<uint64_t>(tot_s) * 997ULL) {
      hi_dn = static_cast<double>(d);
      break;
    }
  }
  if (!(hi_dn - base_dn >= 42.0)) return false;

  const double thresh = base_dn + 0.36 * (hi_dn - base_dn);

  // Coarse foreground bounding box
  uint32_t xmin = cam_w, xmax = 0u, ymin = cam_h, ymax = 0u;
  for (uint32_t y = 2u; y + 2u < cam_h; y += 2u) {
    const uint8_t *row = cam_luma + static_cast<size_t>(y) * cam_w;
    for (uint32_t x = 2u; x + 2u < cam_w; x += 2u) {
      if (static_cast<double>(row[x]) >= thresh) {
        if (x < xmin) xmin = x;
        if (x > xmax) xmax = x;
        if (y < ymin) ymin = y;
        if (y > ymax) ymax = y;
      }
    }
  }
  if (!(xmax > xmin + 44u && ymax > ymin + 24u)) return false;

  const double hi_lin = kGamma22Lut[static_cast<size_t>(std::clamp(static_cast<int>(hi_dn + 0.5), 0, 255))];
  auto find_edge_1d = [&](bool horiz, int fixed_coord, bool from_end, double *out_pos) noexcept -> bool {
    const int n = horiz ? static_cast<int>(cam_w) : static_cast<int>(cam_h);
    auto get_lin = [&](int idx) noexcept -> double {
      const int c = std::clamp(idx, 0, n - 1);
      const uint8_t dn = horiz
          ? cam_luma[static_cast<size_t>(fixed_coord) * cam_w + static_cast<size_t>(c)]
          : cam_luma[static_cast<size_t>(c) * cam_w + static_cast<size_t>(fixed_coord)];
      return kGamma22Lut[dn];
    };
    auto p = [&](int k) noexcept -> double {
      return get_lin(from_end ? (n - 1 - k) : k);
    };
    double b_lin = 0.0;
    const int guard = std::min(5, n / 12);
    if (guard < 2) return false;
    for (int j = 0; j < guard; ++j) b_lin += p(j);
    b_lin /= static_cast<double>(guard);
    const double step_th = b_lin + 0.34 * std::max(0.15, hi_lin - b_lin);
    int i = guard;
    while (i < (n * 3) / 4 && p(i) < step_th) ++i;
    if (i >= (n * 3) / 4 || i + 4 >= n) return false;

    // Use peak of the outer white border plateau (j = 0..2) so thin 24 px top/bottom borders at 0.125x never average interior cells
    const double lvl = std::max({p(i), p(i + 1), p(std::min(n - 1, i + 2))});
    if (!(lvl - b_lin > 0.12)) return false;

    // Euler-Maclaurin blur-invariant subpixel edge integral stopped at the plateau peak
    int peak_j = i;
    if (p(i + 1) >= p(peak_j)) peak_j = i + 1;
    if (i + 2 < n && p(i + 2) >= p(peak_j)) peak_j = i + 2;
    const int j0 = std::max(0, i - 4);
    const int j1 = peak_j;
    double pos = static_cast<double>(j1) + 0.5;
    const double inv_span = 1.0 / (lvl - b_lin);
    for (int j = j0; j <= j1; ++j) {
      pos -= std::clamp((p(j) - b_lin) * inv_span, 0.0, 1.0);
    }
    // Map step transition to pixel-center coordinate (-0.5 at left/top outer boundary, W-0.5 at right/bottom)
    *out_pos = from_end ? (static_cast<double>(n - 1) - pos) : pos;
    return true;
  };

  // 2. Measure per-side trapezoid spans [ymin_L, ymax_L], [ymin_R, ymax_R], [xmin_T, xmax_T], [xmin_B, xmax_B]
  // so steep 45-deg 3D perspective foreshortening never scans past the shorter far edge onto slanted adjacent edges!
  const uint32_t x_band = std::max(6u, (xmax - xmin) / 7u);
  const uint32_t y_band = std::max(6u, (ymax - ymin) / 7u);
  uint32_t ymin_L = cam_h, ymax_L = 0u, ymin_R = cam_h, ymax_R = 0u;
  uint32_t xmin_T = cam_w, xmax_T = 0u, xmin_B = cam_w, xmax_B = 0u;
  for (uint32_t y = ymin; y <= ymax; ++y) {
    const uint8_t *row = cam_luma + static_cast<size_t>(y) * cam_w;
    for (uint32_t x = xmin; x <= std::min(xmax, xmin + x_band); ++x) {
      if (static_cast<double>(row[x]) >= thresh) { ymin_L = std::min(ymin_L, y); ymax_L = std::max(ymax_L, y); break; }
    }
    for (uint32_t x = xmax; x >= (xmax > xmin + x_band ? xmax - x_band : xmin); --x) {
      if (static_cast<double>(row[x]) >= thresh) { ymin_R = std::min(ymin_R, y); ymax_R = std::max(ymax_R, y); break; }
      if (x == 0u) break;
    }
  }
  for (uint32_t x = xmin; x <= xmax; ++x) {
    for (uint32_t y = ymin; y <= std::min(ymax, ymin + y_band); ++y) {
      if (static_cast<double>(cam_luma[static_cast<size_t>(y) * cam_w + x]) >= thresh) {
        xmin_T = std::min(xmin_T, x); xmax_T = std::max(xmax_T, x); break;
      }
    }
    for (uint32_t y = ymax; y >= (ymax > ymin + y_band ? ymax - y_band : ymin); --y) {
      if (static_cast<double>(cam_luma[static_cast<size_t>(y) * cam_w + x]) >= thresh) {
        xmin_B = std::min(xmin_B, x); xmax_B = std::max(xmax_B, x); break;
      }
      if (y == 0u) break;
    }
  }
  if (!(ymax_L > ymin_L + 12u && ymax_R > ymin_R + 12u && xmax_T > xmin_T + 20u && xmax_B > xmin_B + 20u)) {
    return false;
  }

  const double yL_lo = static_cast<double>(ymin_L) + 0.24 * static_cast<double>(ymax_L - ymin_L);
  const double yL_hi = static_cast<double>(ymax_L) - 0.24 * static_cast<double>(ymax_L - ymin_L);
  const double yR_lo = static_cast<double>(ymin_R) + 0.24 * static_cast<double>(ymax_R - ymin_R);
  const double yR_hi = static_cast<double>(ymax_R) - 0.24 * static_cast<double>(ymax_R - ymin_R);
  double lv_y[24], lv_u[24], rv_y[24], rv_u[24];
  uint32_t nL = 0u, nR = 0u;
  for (uint32_t k = 0u; k < 24u; ++k) {
    const int yL = std::clamp(
        static_cast<int>(std::lround(yL_lo + (yL_hi - yL_lo) * (static_cast<double>(k) / 23.0))),
        2, static_cast<int>(cam_h) - 3);
    const int yR = std::clamp(
        static_cast<int>(std::lround(yR_lo + (yR_hi - yR_lo) * (static_cast<double>(k) / 23.0))),
        2, static_cast<int>(cam_h) - 3);
    double u_pos = 0.0;
    if (find_edge_1d(true, yL, false, &u_pos)) { lv_y[nL] = static_cast<double>(yL); lv_u[nL] = u_pos; ++nL; }
    if (find_edge_1d(true, yR, true,  &u_pos)) { rv_y[nR] = static_cast<double>(yR); rv_u[nR] = u_pos; ++nR; }
  }
  double mL = 0.0, cL = 0.0, mR = 0.0, cR = 0.0;
  if (!fit_line_huber(lv_y, lv_u, nL, &mL, &cL)) return false;
  if (!fit_line_huber(rv_y, rv_u, nR, &mR, &cR)) return false;

  // 3. Sample 24 middle vertical columns along Top [xmin_T, xmax_T] and Bottom [xmin_B, xmax_B] plateau spans
  const double xT_lo = static_cast<double>(xmin_T) + 0.18 * static_cast<double>(xmax_T - xmin_T);
  const double xT_hi = static_cast<double>(xmax_T) - 0.18 * static_cast<double>(xmax_T - xmin_T);
  const double xB_lo = static_cast<double>(xmin_B) + 0.18 * static_cast<double>(xmax_B - xmin_B);
  const double xB_hi = static_cast<double>(xmax_B) - 0.18 * static_cast<double>(xmax_B - xmin_B);
  double tu_x[24], tu_v[24], bu_x[24], bu_v[24];
  uint32_t nT = 0u, nB = 0u;
  for (uint32_t k = 0u; k < 24u; ++k) {
    const int xT = std::clamp(
        static_cast<int>(std::lround(xT_lo + (xT_hi - xT_lo) * (static_cast<double>(k) / 23.0))),
        2, static_cast<int>(cam_w) - 3);
    const int xB = std::clamp(
        static_cast<int>(std::lround(xB_lo + (xB_hi - xB_lo) * (static_cast<double>(k) / 23.0))),
        2, static_cast<int>(cam_w) - 3);
    double v_pos = 0.0;
    if (find_edge_1d(false, xT, false, &v_pos)) { tu_x[nT] = static_cast<double>(xT); tu_v[nT] = v_pos; ++nT; }
    if (find_edge_1d(false, xB, true,  &v_pos)) { bu_x[nB] = static_cast<double>(xB); bu_v[nB] = v_pos; ++nB; }
  }
  double mT = 0.0, cT = 0.0, mB = 0.0, cB = 0.0;
  if (!fit_line_huber(tu_x, tu_v, nT, &mT, &cT)) return false;
  if (!fit_line_huber(bu_x, bu_v, nB, &mB, &cB)) return false;

  // 4. Intersect (u = mS * v + cS) with (v = mH * u + cH) -> (1 - mS*mH)*u = mS*cH + cS
  auto intersect_hv = [](double mS, double cS, double mH, double cH, double *ou, double *ov) noexcept -> bool {
    const double den = 1.0 - mS * mH;
    if (!(std::abs(den) > 1e-6)) return false;
    const double u = (mS * cH + cS) / den;
    const double v = mH * u + cH;
    *ou = u; *ov = v;
    return std::isfinite(u) && std::isfinite(v);
  };

  double q[8] = {};
  if (!intersect_hv(mL, cL, mT, cT, &q[0], &q[1])) return false; // TL
  if (!intersect_hv(mR, cR, mT, cT, &q[2], &q[3])) return false; // TR
  if (!intersect_hv(mR, cR, mB, cB, &q[4], &q[5])) return false; // BR
  if (!intersect_hv(mL, cL, mB, cB, &q[6], &q[7])) return false; // BL

  const double w_top = std::hypot(q[2] - q[0], q[3] - q[1]);
  const double w_bot = std::hypot(q[4] - q[6], q[5] - q[7]);
  const double h_lft = std::hypot(q[6] - q[0], q[7] - q[1]);
  const double h_rgt = std::hypot(q[4] - q[2], q[5] - q[3]);
  if (!(w_top >= 32.0 && w_bot >= 32.0 && h_lft >= 16.0 && h_rgt >= 16.0)) return false;
  const double aspect = (w_top + w_bot) / (h_lft + h_rgt);
  if (!(aspect >= 0.90 && aspect <= 2.75)) return false;

  // 5. Fit exact 8-DoF projective homography H from display outer boundary (-0.5 .. W-0.5, -0.5 .. H-0.5)
  const double Wd = static_cast<double>(AIRGAP_DEFAULT_WIDTH);
  const double Hd = static_cast<double>(AIRGAP_DEFAULT_HEIGHT);
  PtCorr corrs[4] = {
      {-0.5,      -0.5,      q[0], q[1]},
      {Wd - 0.5,  -0.5,      q[2], q[3]},
      {Wd - 0.5,  Hd - 0.5,  q[4], q[5]},
      {-0.5,      Hd - 0.5,  q[6], q[7]},
  };
  out_reg->cam_cx = (static_cast<double>(cam_w) - 1.0) * 0.5;
  out_reg->cam_cy = (static_cast<double>(cam_h) - 1.0) * 0.5;
  out_reg->cam_f  = 0.5 * std::hypot(static_cast<double>(cam_w), static_cast<double>(cam_h));

  double H[9] = {};
  const double sse = eval_k1_model(corrs, 4u, 0.0, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f, H);
  if (!(sse < 16.0)) return false;

  // 6. Verify Continuous canvas signature: bright outer white border + monotone left/right gray-rail stair!
  auto sample_disp = [&](double dx, double dy) noexcept -> double {
    double u = 0.0, v = 0.0;
    project_distorted(H, 0.0, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f, dx, dy, &u, &v);
    return sample_luma_bilinear(cam_luma, cam_w, cam_h, u, v);
  };

  const double wb = 0.25 * (sample_disp(832.0, 11.0) + sample_disp(832.0, 949.0) +
                            sample_disp(26.0, 480.0) + sample_disp(1638.0, 480.0));
  // Bottom bezel 5-knot gray staircase (60x36 px patches centered at x = 560, 624, 688, 752, 816, y = 916)
  const double g0 = sample_disp(560.0, 916.0);
  const double g1 = sample_disp(624.0, 916.0);
  const double g2 = sample_disp(688.0, 916.0);
  const double g3 = sample_disp(752.0, 916.0);
  const double g4 = sample_disp(816.0, 916.0);
  if (!(wb > g0 + 14.0 && g4 > g0 + 12.0 && g2 > g0 + 3.0 && g4 >= g2 && g3 >= g1)) {
    return false;
  }

  out_reg->radial_k1 = 0.0;
  std::memcpy(out_reg->H, H, sizeof(H));
  std::memcpy(out_reg->screen_quad, q, sizeof(q));
  out_reg->detected_preset = AIRGAP_PRESET_CONTINUOUS;
  out_reg->detected_grid = AIRGAP_GRID_COARSE_69X40;
  out_reg->detected_continuous_far = fallback_far_flag;
  out_reg->detected_adaptive_subblocks = fallback_ada_flag;
  out_reg->border_fallback_used = true;
  out_reg->lock_mode = AIRGAP_LOCK_BORDER;
  out_reg->reproj_rms_px = std::sqrt(sse * 0.25);
  out_reg->mode_from_anchor = have_bl_anchor;
  out_reg->epoch_from_anchor = have_bl_anchor;
  out_reg->detected_epoch = bl_epoch;
  out_reg->cam_px_per_disp_px = std::min(0.5 * (w_top + w_bot) / Wd, 0.5 * (h_lft + h_rgt) / Hd);
  out_reg->measured_px_per_cell = out_reg->cam_px_per_disp_px * static_cast<double>(kContinuousSuperPx);
  out_reg->mesh_rows = 0u;
  out_reg->mesh_cols = 0u;
  out_reg->saddles_tracked = 0u;
  out_reg->valid = true;
  return true;
}

} // namespace

static double anchor_avg_side_px(const caracal_detection_t *d) noexcept {
  if (d == nullptr) return 0.0;
  double perim = 0.0;
  for (uint32_t c = 0u; c < 4u; ++c) {
    const uint32_t n = (c + 1u) & 3u;
    perim += std::hypot(d->corners[2u * n] - d->corners[2u * c],
                        d->corners[2u * n + 1u] - d->corners[2u * c + 1u]);
  }
  return 0.25 * perim;
}

static uint32_t infer_grid_from_any_outer_pair(
    const caracal_detection_t *tl,
    const caracal_detection_t *tr,
    const caracal_detection_t *br) noexcept {
  if (tl != nullptr && tr != nullptr) {
    return infer_grid_from_top_anchors(tl, tr);
  }
  // Infer from TR+BR vertical span or TL+BR diagonal span vs detected inner border side (0.8 * apx)!
  const caracal_detection_t *a0 = (tr != nullptr) ? tr : tl;
  const caracal_detection_t *a1 = br;
  if (a0 == nullptr || a1 == nullptr) return 0u;
  const double side = 0.5 * (anchor_avg_side_px(a0) + anchor_avg_side_px(a1));
  if (!(side > 8.0)) return 0u;
  double c0x = 0.0, c0y = 0.0, c1x = 0.0, c1y = 0.0;
  for (uint32_t c = 0u; c < 4u; ++c) {
    c0x += 0.25 * a0->corners[2u * c];
    c0y += 0.25 * a0->corners[2u * c + 1u];
    c1x += 0.25 * a1->corners[2u * c];
    c1y += 0.25 * a1->corners[2u * c + 1u];
  }
  const double obs_ratio = std::hypot(c1x - c0x, c1y - c0y) / side;
  uint32_t best_g = 0u;
  double best_err = 1e9;
  for (uint32_t g = AIRGAP_GRID_COARSE_69X40; g <= AIRGAP_GRID_DENSE_208X120; ++g) {
    const GridSpec &sp = grid_spec(g);
    const uint32_t idx0 = (tr != nullptr) ? 1u : 0u;
    const double dx = static_cast<double>(sp.anchor_ax0[2]) - static_cast<double>(sp.anchor_ax0[idx0]);
    const double dy = static_cast<double>(sp.anchor_ay0[2]) - static_cast<double>(sp.anchor_ay0[idx0]);
    const double exp_ratio = std::hypot(dx, dy) / (0.8 * static_cast<double>(sp.anchor_px));
    const double err = std::abs(obs_ratio - exp_ratio);
    if (err < best_err) {
      best_err = err;
      best_g = g;
    }
  }
  return best_g;
}

static bool screen_quad_is_sane(const double q[8], uint32_t cam_w, uint32_t cam_h) noexcept {
  const double max_dim = static_cast<double>(std::max(cam_w, cam_h));
  const double max_u = 18.0 * max_dim;
  const double max_v = 18.0 * max_dim;
  for (int i = 0; i < 8; ++i) {
    if (!std::isfinite(q[i])) return false;
  }
  for (int c = 0; c < 4; ++c) {
    if (std::abs(q[2 * c]) > max_u || std::abs(q[2 * c + 1]) > max_v) return false;
  }
  // Strictly convex positive clockwise orientation (TL -> TR -> BR -> BL in x-right, y-down camera coords)
  for (int c = 0; c < 4; ++c) {
    const int n1 = (c + 1) & 3;
    const int n2 = (c + 2) & 3;
    const double e1x = q[2 * n1] - q[2 * c];
    const double e1y = q[2 * n1 + 1] - q[2 * c + 1];
    const double e2x = q[2 * n2] - q[2 * n1];
    const double e2y = q[2 * n2 + 1] - q[2 * n1 + 1];
    if (!(e1x * e2y - e1y * e2x > 32.0)) return false;
  }
  const double w_top = std::hypot(q[2] - q[0], q[3] - q[1]);
  const double w_bot = std::hypot(q[4] - q[6], q[5] - q[7]);
  const double h_lft = std::hypot(q[6] - q[0], q[7] - q[1]);
  const double h_rgt = std::hypot(q[4] - q[2], q[5] - q[3]);
  if (!(w_top >= 24.0 && w_bot >= 24.0 && h_lft >= 14.0 && h_rgt >= 14.0)) return false;
  const double wr = w_top / w_bot;
  const double hr = h_lft / h_rgt;
  if (!(wr >= 0.25 && wr <= 4.00 && hr >= 0.25 && hr <= 4.00)) return false;
  const double aspect = (w_top + w_bot) / (h_lft + h_rgt);
  return (aspect >= 0.58 && aspect <= 3.60);
}

bool register_camera_frame(
    const airgap_config_t &cfg,
    uint32_t fallback_grid,
    uint32_t fallback_preset,
    airgap_backend_t active_backend,
    const uint8_t *cam_luma,
    const void *cam_pixels,
    uint32_t cam_pixfmt,
    uint32_t cam_w,
    uint32_t cam_h,
    size_t cam_stride,
    caracal_workspace_t caracal_ws,
    caracal_detection_t *det_scratch16,
    ScreenRegistration *out_reg,
    uint8_t *half_luma_scratch,
    size_t half_luma_cap,
    double prev_k1,
    uint32_t tracked_prev_anchors,
    uint32_t tracked_y0,
    uint32_t tracked_y1) noexcept {
  (void)cam_pixels;
  (void)cam_pixfmt;
  (void)cam_stride;
  std::memset(out_reg, 0, sizeof(*out_reg));
  out_reg->detected_preset = fallback_preset;
  out_reg->detected_grid = resolve_concrete_grid(fallback_grid, fallback_preset);

  constexpr uint32_t kNumAnchors = 10u; // 0..3: TL,TR,BR,BL; 4..5: CL,CR; 6..9: CT,CB,QL,QR

  auto match_anchors_from_dets = [&](int count, const caracal_detection_t *matched_out[kNumAnchors], uint32_t *out_mask) noexcept -> uint32_t {
    for (uint32_t a = 0u; a < kNumAnchors; ++a) matched_out[a] = nullptr;
    for (int i = 0; i < count; ++i) {
      const auto &d = det_scratch16[i];
      if (d.mirrored || d.inverted) continue;
      int slot = -1;
      if (d.id >= 0 && d.id <= 2) {
        slot = d.id;
      } else if (d.id == kContinuousClId) {
        slot = 4;
      } else if (d.id == kContinuousQlId) {
        slot = 8;
      } else if (d.id == kContinuousQrId) {
        slot = 9;
      } else if ((d.id >= kCornerBlBaseId && d.id <= kCornerBlMaxId) ||
                 (d.id >= kContinuousBlBaseId && d.id <= kContinuousBlMaxId)) {
        slot = 3;
      } else if (d.id >= kContinuousCrBaseId && d.id <= kContinuousCrMaxId) {
        slot = 5;
      } else if (d.id >= kContinuousCtBaseId && d.id <= kContinuousCtMaxId) {
        slot = 6;
      } else if (d.id >= kContinuousCbBaseId && d.id <= kContinuousCbMaxId) {
        slot = 7;
      }
      if (slot >= 0 && (matched_out[slot] == nullptr || d.confidence > matched_out[slot]->confidence)) {
        matched_out[slot] = &d;
      }
    }
    uint32_t mask = 0u;
    uint32_t n = 0u;
    for (uint32_t a = 0u; a < kNumAnchors; ++a) {
      if (matched_out[a] != nullptr) {
        mask |= (1u << a);
        ++n;
      }
    }
    *out_mask = mask;
    return n;
  };

  const caracal_detection_t *matched[kNumAnchors] = {};
  uint32_t corner_mask = 0u;
  uint32_t n_anchors = 0u;

  const uint32_t hw = cam_w >> 1u;
  const uint32_t hh = cam_h >> 1u;
  if (half_luma_scratch != nullptr &&
      std::max(cam_w, cam_h) >= 1000u &&
      std::min(cam_w, cam_h) >= 540u &&
      static_cast<size_t>(hw) * static_cast<size_t>(hh) <= half_luma_cap) {
    const double half_fx = 0.5 * std::hypot(static_cast<double>(hw), static_cast<double>(hh));
    const double half_cx = (static_cast<double>(hw) - 1.0) * 0.5;
    const double half_cy = (static_cast<double>(hh) - 1.0) * 0.5;

    auto decimate_rows = [&](uint32_t hy_lo, uint32_t hy_hi) noexcept {
      for (uint32_t y = hy_lo; y < hy_hi; ++y) {
        const uint8_t *r0 = cam_luma + static_cast<size_t>(2u * y) * cam_w;
        const uint8_t *r1 = r0 + cam_w;
        uint8_t *dst = half_luma_scratch + static_cast<size_t>(y) * hw;
        for (uint32_t x = 0u; x < hw; ++x) {
          dst[x] = static_cast<uint8_t>(
              (static_cast<uint32_t>(r0[2u * x]) +
               static_cast<uint32_t>(r0[2u * x + 1u]) +
               static_cast<uint32_t>(r1[2u * x]) +
               static_cast<uint32_t>(r1[2u * x + 1u]) + 2u) >> 2u);
        }
      }
    };

    bool used_band_roi = false;
    uint32_t band_hy0 = 0u, band_hy1 = hh;
    if (tracked_prev_anchors >= 4u && tracked_y1 > tracked_y0) {
      const uint32_t hy0 = tracked_y0 >> 1u;
      const uint32_t hy1 = std::min(hh, (tracked_y1 + 1u) >> 1u);
      if (hy1 > hy0 + 48u && (hy1 - hy0) + 32u < hh) {
        decimate_rows(hy0, hy1);
        caracal_config_t bcfg{};
        caracal_config_init(&bcfg);
        bcfg.profile = CARACAL_FAR;
        bcfg.backend = map_backend_to_caracal(active_backend);
        bcfg.detect_flags = CARACAL_FLAG_MULTIPLE | CARACAL_FLAG_REFINE;
        bcfg.camera.model = CARACAL_PINHOLE;
        bcfg.camera.fx = half_fx;
        bcfg.camera.fy = half_fx;
        bcfg.camera.cx = half_cx;
        bcfg.camera.cy = half_cy - static_cast<double>(hy0);
        for (int i = 0; i < 12; ++i) caracal_detection_init(&det_scratch16[i]);
        int bdet = 0;
        if (caracal_detect(&bcfg, caracal_ws,
                           half_luma_scratch + static_cast<size_t>(hy0) * hw,
                           static_cast<int>(hw), static_cast<int>(hy1 - hy0), static_cast<int>(hw),
                           det_scratch16, 12, &bdet) == CARACAL_OK && bdet > 0) {
          for (int i = 0; i < bdet; ++i) {
            for (int c = 0; c < 4; ++c) {
              det_scratch16[i].corners[2 * c]     = det_scratch16[i].corners[2 * c] * 2.0 + 0.5;
              det_scratch16[i].corners[2 * c + 1] = (det_scratch16[i].corners[2 * c + 1] + static_cast<double>(hy0)) * 2.0 + 0.5;
            }
          }
          n_anchors = match_anchors_from_dets(bdet, matched, &corner_mask);
          if (n_anchors >= tracked_prev_anchors) {
            used_band_roi = true;
            band_hy0 = hy0;
            band_hy1 = hy1;
          } else {
            n_anchors = 0u;
            corner_mask = 0u;
            for (uint32_t a = 0u; a < kNumAnchors; ++a) matched[a] = nullptr;
          }
        }
      }
    }

    int hdet = 0;
    if (!used_band_roi) {
      if (band_hy1 < hh || band_hy0 > 0u) {
        decimate_rows(0u, band_hy0);
        decimate_rows(band_hy1, hh);
      } else {
        decimate_rows(0u, hh);
      }
      caracal_config_t hcfg{};
      caracal_config_init(&hcfg);
      hcfg.profile = CARACAL_FAR;
      hcfg.backend = map_backend_to_caracal(active_backend);
      hcfg.detect_flags = CARACAL_FLAG_MULTIPLE | CARACAL_FLAG_REFINE;
      hcfg.camera.model = CARACAL_PINHOLE;
      hcfg.camera.fx = half_fx;
      hcfg.camera.fy = half_fx;
      hcfg.camera.cx = half_cx;
      hcfg.camera.cy = half_cy;
      for (int i = 0; i < 12; ++i) caracal_detection_init(&det_scratch16[i]);
      if (caracal_detect(&hcfg, caracal_ws, half_luma_scratch,
                         static_cast<int>(hw), static_cast<int>(hh), static_cast<int>(hw),
                         det_scratch16, 12, &hdet) == CARACAL_OK && hdet > 0) {
        for (int i = 0; i < hdet; ++i) {
          for (int k = 0; k < 8; ++k) {
            det_scratch16[i].corners[k] = det_scratch16[i].corners[k] * 2.0 + 0.5;
          }
        }
        n_anchors = match_anchors_from_dets(hdet, matched, &corner_mask);
      }
    }

    // Refine detected anchor corners on full-res tight ROIs whenever anchor side >= 30 px (>= 13 px/tile),
    // dropping portrait 720x1280 24.6 px/tile reprojection RMSE from 0.68 px down to < 0.06 px in < 0.9 ms!
    if (n_anchors >= 2u) {
      const double full_fx = 0.5 * std::hypot(static_cast<double>(cam_w), static_cast<double>(cam_h));
      const double full_cx = (static_cast<double>(cam_w) - 1.0) * 0.5;
      const double full_cy = (static_cast<double>(cam_h) - 1.0) * 0.5;
      double max_full_side = 0.0;
      for (uint32_t a = 0u; a < kNumAnchors; ++a) {
        if (matched[a] != nullptr) {
          max_full_side = std::max(max_full_side, anchor_avg_side_px(matched[a]));
        }
      }
      if (max_full_side >= 30.0 && (n_anchors < 4u || max_full_side >= 94.0)) {
        for (uint32_t a = 0u; a < kNumAnchors; ++a) {
          if (matched[a] == nullptr) continue;
          auto *md = const_cast<caracal_detection_t *>(matched[a]);
          double u0 = md->corners[0], u1 = md->corners[0];
          double v0 = md->corners[1], v1 = md->corners[1];
          for (int c = 1; c < 4; ++c) {
            u0 = std::min(u0, md->corners[2 * c]);
            u1 = std::max(u1, md->corners[2 * c]);
            v0 = std::min(v0, md->corners[2 * c + 1]);
            v1 = std::max(v1, md->corners[2 * c + 1]);
          }
          const double pad = std::max(12.0, 0.28 * std::max(u1 - u0, v1 - v0));
          const int rx0 = std::clamp(static_cast<int>(std::floor(u0 - pad)), 0, static_cast<int>(cam_w) - 1);
          const int ry0 = std::clamp(static_cast<int>(std::floor(v0 - pad)), 0, static_cast<int>(cam_h) - 1);
          const int rx1 = std::clamp(static_cast<int>(std::ceil(u1 + pad)),  rx0 + 1, static_cast<int>(cam_w));
          const int ry1 = std::clamp(static_cast<int>(std::ceil(v1 + pad)),  ry0 + 1, static_cast<int>(cam_h));
          const int rw = rx1 - rx0;
          const int rh = ry1 - ry0;
          if (rw < 20 || rh < 20) continue;
          caracal_config_t rcfg{};
          caracal_config_init(&rcfg);
          rcfg.profile = CARACAL_FAR;
          rcfg.backend = map_backend_to_caracal(active_backend);
          rcfg.detect_flags = CARACAL_FLAG_REFINE;
          rcfg.camera.model = CARACAL_PINHOLE;
          rcfg.camera.fx = full_fx;
          rcfg.camera.fy = full_fx;
          rcfg.camera.cx = full_cx - static_cast<double>(rx0);
          rcfg.camera.cy = full_cy - static_cast<double>(ry0);
          caracal_detection_t *rdet = det_scratch16 + 12;
          for (int q = 0; q < 4; ++q) caracal_detection_init(&rdet[q]);
          int rcnt = 0;
          if (caracal_detect(&rcfg, caracal_ws,
                             cam_luma + static_cast<size_t>(ry0) * cam_w + static_cast<size_t>(rx0),
                             rw, rh, static_cast<int>(cam_w),
                             rdet, 4, &rcnt) == CARACAL_OK) {
            for (int q = 0; q < rcnt; ++q) {
              if (rdet[q].id == md->id && !rdet[q].mirrored && !rdet[q].inverted) {
                for (int c = 0; c < 4; ++c) {
                  md->corners[2 * c]     = rdet[q].corners[2 * c]     + static_cast<double>(rx0);
                  md->corners[2 * c + 1] = rdet[q].corners[2 * c + 1] + static_cast<double>(ry0);
                }
                md->confidence = rdet[q].confidence;
                break;
              }
            }
          }
        }
      }
    }
  }

  // Full-resolution Caracal scan whenever < 2 anchors were found at half-res (far-field or close-up 64x64 micro-anchors!)
  if (n_anchors < 2u) {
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
    for (int i = 0; i < 16; ++i) caracal_detection_init(&det_scratch16[i]);
    int det_count = 0;
    if (caracal_detect(&ccfg, caracal_ws, cam_luma,
                       static_cast<int>(cam_w), static_cast<int>(cam_h), static_cast<int>(cam_w),
                       det_scratch16, 16, &det_count) != CARACAL_OK) {
      return false;
    }
    n_anchors = match_anchors_from_dets(det_count, matched, &corner_mask);
  }

  out_reg->anchors_detected = n_anchors;
  out_reg->corner_mask = corner_mask;

  auto decode_cont_mode_anchor = [&](uint32_t *out_w6) noexcept -> bool {
    if (matched[3] != nullptr && matched[3]->id >= kContinuousBlBaseId && matched[3]->id <= kContinuousBlMaxId) {
      *out_w6 = static_cast<uint32_t>(matched[3]->id - kContinuousBlBaseId);
      return true;
    }
    if (matched[5] != nullptr) {
      *out_w6 = static_cast<uint32_t>(matched[5]->id - kContinuousCrBaseId);
      return true;
    }
    if (matched[6] != nullptr) {
      *out_w6 = static_cast<uint32_t>(matched[6]->id - kContinuousCtBaseId);
      return true;
    }
    if (matched[7] != nullptr) {
      *out_w6 = static_cast<uint32_t>(matched[7]->id - kContinuousCbBaseId);
      return true;
    }
    return false;
  };

  auto try_border_fallback = [&]() noexcept -> bool {
    if (fallback_preset == AIRGAP_PRESET_CONTINUOUS ||
        cfg.preset == AIRGAP_PRESET_CONTINUOUS ||
        cfg.grid == AIRGAP_GRID_AUTO) {
      bool fb_far = (cfg.flags & AIRGAP_FLAG_CONTINUOUS_FAR) != 0u;
      bool fb_ada = (cfg.flags & AIRGAP_FLAG_ADAPTIVE_STREAM) != 0u;
      uint32_t w6 = 0u;
      const bool have_mode_anc = decode_cont_mode_anchor(&w6);
      uint32_t anc_ep = 0u;
      if (have_mode_anc) {
        fb_far = (w6 & 0x1u) != 0u;
        fb_ada = ((w6 >> 1u) & 0x1u) != 0u;
        anc_ep = (w6 >> 2u) & 0xFu;
      }
      return try_acquire_continuous_screen_quad(
          cam_luma, cam_w, cam_h, fb_far, fb_ada, have_mode_anc, anc_ep, out_reg);
    }
    return false;
  };

  if (n_anchors == 0u) {
    return try_border_fallback();
  }

  uint32_t cont_w6 = 0u;
  if (decode_cont_mode_anchor(&cont_w6)) {
    out_reg->detected_mode_word7 = cont_w6;
    out_reg->detected_preset = AIRGAP_PRESET_CONTINUOUS;
    out_reg->detected_grid = AIRGAP_GRID_COARSE_69X40;
    out_reg->detected_continuous_far = (cont_w6 & 0x1u) != 0u;
    out_reg->detected_adaptive_subblocks = ((cont_w6 >> 1u) & 0x1u) != 0u;
    out_reg->detected_epoch = (cont_w6 >> 2u) & 0xFu;
    out_reg->epoch_from_anchor = true;
    out_reg->mode_from_anchor = true;
  } else if ((corner_mask & 0x3D0u) != 0u) { // CL (bit 4), QL (bit 8), or QR (bit 9)
    out_reg->detected_preset = AIRGAP_PRESET_CONTINUOUS;
    out_reg->detected_grid = AIRGAP_GRID_COARSE_69X40;
    out_reg->detected_continuous_far = (cfg.flags & AIRGAP_FLAG_CONTINUOUS_FAR) != 0u;
    out_reg->mode_from_anchor = true;
  } else if (matched[3] != nullptr) {
    const uint32_t w7 = static_cast<uint32_t>(matched[3]->id - kCornerBlBaseId);
    out_reg->detected_mode_word7 = w7;
    out_reg->detected_preset = w7 & 0x3u;
    out_reg->detected_grid = ((w7 >> 2u) & 0x3u) + 1u;
    out_reg->detected_adaptive_subblocks = ((w7 >> 4u) & 0x1u) != 0u;
    out_reg->detected_epoch = (w7 >> 5u) & 0x3u;
    out_reg->epoch_from_anchor = true;
    out_reg->mode_from_anchor = true;
  } else if (fallback_preset == AIRGAP_PRESET_CONTINUOUS && cfg.grid != AIRGAP_GRID_AUTO) {
    out_reg->detected_preset = AIRGAP_PRESET_CONTINUOUS;
    out_reg->detected_grid = AIRGAP_GRID_COARSE_69X40;
    out_reg->detected_continuous_far = (cfg.flags & AIRGAP_FLAG_CONTINUOUS_FAR) != 0u;
  } else {
    bool is_cont_sig = (fallback_preset == AIRGAP_PRESET_CONTINUOUS);
    if (cfg.grid == AIRGAP_GRID_AUTO || cfg.preset == AIRGAP_PRESET_CONTINUOUS) {
      const double c_lo_t = 0.1 * static_cast<double>(kContinuousAnchorPx) - 0.5;
      const double c_hi_t = 0.9 * static_cast<double>(kContinuousAnchorPx) - 0.5;
      const double cdx[4] = {c_lo_t, c_hi_t, c_hi_t, c_lo_t};
      const double cdy[4] = {c_lo_t, c_lo_t, c_hi_t, c_hi_t};
      PtCorr tcorrs[12];
      uint32_t tn = 0u;
      for (uint32_t a = 0u; a < 3u; ++a) {
        if (matched[a] == nullptr) continue;
        for (uint32_t c = 0u; c < 4u; ++c) {
          tcorrs[tn++] = {
              static_cast<double>(kContinuousAnchorAx0[a]) + cdx[c],
              static_cast<double>(kContinuousAnchorAy0[a]) + cdy[c],
              matched[a]->corners[2u * c],
              matched[a]->corners[2u * c + 1u],
          };
        }
      }
      if (tn >= 4u) {
        const double tcx = (static_cast<double>(cam_w) - 1.0) * 0.5;
        const double tcy = (static_cast<double>(cam_h) - 1.0) * 0.5;
        const double tf  = 0.5 * std::hypot(static_cast<double>(cam_w), static_cast<double>(cam_h));
        double tH[9] = {};
        if (eval_k1_model(tcorrs, tn, 0.0, tcx, tcy, tf, tH) < 144.0 * static_cast<double>(tn)) {
          double w_sum = 0.0, g_sum = 0.0;
          uint32_t w_cnt = 0u, g_cnt = 0u;
          auto probe = [&](double dx, double dy, bool is_white) noexcept {
            double u = 0.0, v = 0.0;
            project_distorted(tH, 0.0, tcx, tcy, tf, dx, dy, &u, &v);
            if (u >= 2.0 && v >= 2.0 &&
                u <= static_cast<double>(cam_w - 3u) &&
                v <= static_cast<double>(cam_h - 3u)) {
              const double val = sample_luma_bilinear(cam_luma, cam_w, cam_h, u, v);
              if (is_white) { w_sum += val; ++w_cnt; }
              else          { g_sum += val; ++g_cnt; }
            }
          };
          if (matched[0] != nullptr) {
            probe(6.0, 60.0, true);   probe(60.0, 6.0, true);
            probe(224.0, 10.0, true); probe(10.0, 224.0, true);
            probe(198.0, 96.0, false); probe(96.0, 198.0, false);
          }
          if (matched[1] != nullptr) {
            probe(1658.0, 60.0, true);  probe(1604.0, 6.0, true);
            probe(1440.0, 10.0, true);  probe(1654.0, 224.0, true);
            probe(1466.0, 96.0, false); probe(1568.0, 198.0, false);
          }
          if (matched[2] != nullptr) {
            probe(1658.0, 900.0, true);  probe(1604.0, 954.0, true);
            probe(1440.0, 950.0, true);  probe(1654.0, 736.0, true);
            probe(1466.0, 864.0, false); probe(1568.0, 762.0, false);
          }
          if (w_cnt >= 2u && g_cnt >= 1u) {
            is_cont_sig = ((w_sum / w_cnt) > (g_sum / g_cnt) + 18.0);
          }
        }
      }
    }
    if (is_cont_sig) {
      out_reg->detected_preset = AIRGAP_PRESET_CONTINUOUS;
      out_reg->detected_grid = AIRGAP_GRID_COARSE_69X40;
      out_reg->detected_continuous_far = (cfg.flags & AIRGAP_FLAG_CONTINUOUS_FAR) != 0u;
    } else if (cfg.grid == AIRGAP_GRID_AUTO && fallback_grid == AIRGAP_GRID_AUTO) {
      const uint32_t inf_g = infer_grid_from_any_outer_pair(matched[0], matched[1], matched[2]);
      if (inf_g != 0u) out_reg->detected_grid = inf_g;
    }
  }

  const bool is_cont = (out_reg->detected_preset == AIRGAP_PRESET_CONTINUOUS);
  const GridSpec &sp = grid_spec(out_reg->detected_grid);

  uint32_t n_large_anc = 0u;
  auto anchor_near_border = [&](const caracal_detection_t *d) noexcept -> bool {
    if (d == nullptr) return false;
    for (uint32_t c = 0u; c < 4u; ++c) {
      const double u = d->corners[2u * c];
      const double v = d->corners[2u * c + 1u];
      if (u < 10.0 || v < 10.0 ||
          u > static_cast<double>(cam_w) - 11.0 ||
          v > static_cast<double>(cam_h) - 11.0) {
        return true;
      }
    }
    return false;
  };
  for (uint32_t a = 0u; a < kNumAnchors; ++a) {
    if (matched[a] == nullptr || (!is_cont && a >= 4u)) continue;
    if (a < 6u) ++n_large_anc;
  }

  PtCorr corrs[40];
  uint32_t corr_anc[10] = {};
  uint32_t n_inc_anc = 0u;
  uint32_t n_pts = 0u;
  double max_anc_side_px = 0.0;
  double min_dx = 1e9, max_dx = -1e9, min_dy = 1e9, max_dy = -1e9;
  for (uint32_t a = 0u; a < kNumAnchors; ++a) {
    if (matched[a] == nullptr) continue;
    if (!is_cont && a >= 4u) continue;
    const double side_px = anchor_avg_side_px(matched[a]);
    // Include 64x64 close-up micro-anchors in homography fit ONLY on partial/close-up views (< 4 large 180/128-px anchors)!
    if (a >= 6u && (n_large_anc >= 4u || (n_large_anc >= 3u && side_px < 22.0))) continue;
    corr_anc[n_inc_anc++] = a;
    max_anc_side_px = std::max(max_anc_side_px, side_px);
    const uint32_t apx = (a >= 6u)
        ? kContinuousMicroAnchorPx
        : ((a >= 4u) ? kContinuousInteriorAnchorPx : (is_cont ? kContinuousAnchorPx : sp.anchor_px));
    const double ax = (a >= 6u)
        ? static_cast<double>(kContinuousMicroAx0[a - 6u])
        : ((a >= 4u) ? static_cast<double>(kContinuousInteriorAx0[a - 4u])
                     : static_cast<double>(is_cont ? kContinuousAnchorAx0[a] : sp.anchor_ax0[a]));
    const double ay = (a >= 6u)
        ? static_cast<double>(kContinuousMicroAy0[a - 6u])
        : ((a >= 4u) ? static_cast<double>(kContinuousInteriorAy0[a - 4u])
                     : static_cast<double>(is_cont ? kContinuousAnchorAy0[a] : sp.anchor_ay0[a]));
    const double c_lo = (apx == 64u) ? 5.9565 : ((apx == 128u) ? 12.2470 : (0.1 * static_cast<double>(apx) - 0.5));
    const double c_hi = (apx == 64u) ? 57.0585 : ((apx == 128u) ? 114.7430 : (0.9 * static_cast<double>(apx) - 0.5));
    const double core_dx[4] = {c_lo, c_hi, c_hi, c_lo};
    const double core_dy[4] = {c_lo, c_lo, c_hi, c_hi};
    for (uint32_t c = 0u; c < 4u; ++c) {
      const double dx = ax + core_dx[c];
      const double dy = ay + core_dy[c];
      min_dx = std::min(min_dx, dx); max_dx = std::max(max_dx, dx);
      min_dy = std::min(min_dy, dy); max_dy = std::max(max_dy, dy);
      corrs[n_pts++] = {dx, dy, matched[a]->corners[2u * c], matched[a]->corners[2u * c + 1u]};
    }
  }
  if (n_pts < 4u) return try_border_fallback();
  if (n_pts == 4u && max_anc_side_px < 56.0) {
    if (try_border_fallback()) return true;
    if (max_anc_side_px < 26.0) return false;
  }

  out_reg->cam_cx = (static_cast<double>(cam_w) - 1.0) * 0.5;
  out_reg->cam_cy = (static_cast<double>(cam_h) - 1.0) * 0.5;
  out_reg->cam_f  = 0.5 * std::hypot(static_cast<double>(cam_w), static_cast<double>(cam_h));

  bool wide_2d_span = ((max_dx - min_dx) >= 1100.0) && ((max_dy - min_dy) >= 600.0);

  double best_H[9] = {};
  double best_k1 = (!wide_2d_span && std::abs(prev_k1) <= 0.30) ? prev_k1 : 0.0;
  double best_sse = eval_k1_model(
      corrs, n_pts, best_k1, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f, best_H);

  // Leave-one-anchor-out border-clipped outlier filter: if >= 3 anchors are visible and reprojection RMSE > 0.40 px,
  // check if omitting a single border-adjacent anchor drops per-point MSE by > 3.5x (e.g. quiet-zone clipped at v=0).
  if (n_inc_anc >= 3u && best_sse > 0.16 * static_cast<double>(n_pts)) {
    const double base_mse = best_sse / static_cast<double>(n_pts);
    int drop_idx = -1;
    double best_sub_mse = base_mse;
    double best_sub_H[9] = {};
    PtCorr sub_corrs[40];
    for (uint32_t ia = 0u; ia < n_inc_anc; ++ia) {
      if (!anchor_near_border(matched[corr_anc[ia]])) continue;
      uint32_t sn = 0u;
      for (uint32_t ja = 0u; ja < n_inc_anc; ++ja) {
        if (ja == ia) continue;
        for (uint32_t c = 0u; c < 4u; ++c) sub_corrs[sn++] = corrs[4u * ja + c];
      }
      double cand_H[9] = {};
      const double sub_sse = eval_k1_model(
          sub_corrs, sn, best_k1, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f, cand_H);
      const double sub_mse = sub_sse / static_cast<double>(sn);
      if (sub_mse * 3.5 < base_mse && sub_mse < best_sub_mse) {
        best_sub_mse = sub_mse;
        drop_idx = static_cast<int>(ia);
        std::memcpy(best_sub_H, cand_H, sizeof(best_sub_H));
      }
    }
    if (drop_idx >= 0) {
      uint32_t sn = 0u;
      min_dx = 1e9; max_dx = -1e9; min_dy = 1e9; max_dy = -1e9;
      for (uint32_t ja = 0u; ja < n_inc_anc; ++ja) {
        if (static_cast<int>(ja) == drop_idx) continue;
        for (uint32_t c = 0u; c < 4u; ++c) {
          const PtCorr pt = corrs[4u * ja + c];
          min_dx = std::min(min_dx, pt.disp_x); max_dx = std::max(max_dx, pt.disp_x);
          min_dy = std::min(min_dy, pt.disp_y); max_dy = std::max(max_dy, pt.disp_y);
          sub_corrs[sn++] = pt;
        }
      }
      std::memcpy(corrs, sub_corrs, sn * sizeof(PtCorr));
      n_pts = sn;
      --n_inc_anc;
      wide_2d_span = ((max_dx - min_dx) >= 1100.0) && ((max_dy - min_dy) >= 600.0);
      best_sse = best_sub_mse * static_cast<double>(n_pts);
      std::memcpy(best_H, best_sub_H, sizeof(best_H));
    }
  }

  // Fit free radial barrel distortion k1 ONLY when visible anchors span >= 66% of BOTH screen width & height
  // (prevents k1 hallucination on 1..3 partial-view anchors or narrow CL+CR horizontal strips!)
  if (wide_2d_span && n_pts >= 12u && best_sse > 0.64 * static_cast<double>(n_pts)) {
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

  const double max_sse_per_pt = (n_pts == 4u) ? 16.0 : 144.0;
  if (!(best_sse < max_sse_per_pt * static_cast<double>(n_pts))) {
    return try_border_fallback();
  }

  out_reg->radial_k1 = best_k1;
  std::memcpy(out_reg->H, best_H, sizeof(best_H));

  const double sx[4] = {-0.5, static_cast<double>(AIRGAP_DEFAULT_WIDTH) - 0.5,
                        static_cast<double>(AIRGAP_DEFAULT_WIDTH) - 0.5, -0.5};
  const double sy[4] = {-0.5, -0.5, static_cast<double>(AIRGAP_DEFAULT_HEIGHT) - 0.5,
                        static_cast<double>(AIRGAP_DEFAULT_HEIGHT) - 0.5};
  for (int c = 0; c < 4; ++c) {
    project_distorted(
        out_reg->H, out_reg->radial_k1, out_reg->cam_cx, out_reg->cam_cy, out_reg->cam_f,
        sx[c], sy[c], &out_reg->screen_quad[2 * c], &out_reg->screen_quad[2 * c + 1]);
  }
  if (!screen_quad_is_sane(out_reg->screen_quad, cam_w, cam_h)) {
    return try_border_fallback();
  }

  const uint32_t eff_anc = n_pts >> 2u;
  out_reg->lock_mode = (eff_anc == 1u)
      ? AIRGAP_LOCK_1_ANCHOR
      : ((eff_anc == 2u) ? AIRGAP_LOCK_2_ANCHOR : AIRGAP_LOCK_MULTI_ANC);
  out_reg->reproj_rms_px = std::sqrt(best_sse / static_cast<double>(n_pts));

  const double *q = out_reg->screen_quad;
  const double w_top = std::hypot(q[2] - q[0], q[3] - q[1]);
  const double w_bot = std::hypot(q[4] - q[6], q[5] - q[7]);
  const double h_lft = std::hypot(q[6] - q[0], q[7] - q[1]);
  const double h_rgt = std::hypot(q[4] - q[2], q[5] - q[3]);
  out_reg->cam_px_per_disp_px = std::min(
      0.5 * (w_top + w_bot) / static_cast<double>(AIRGAP_DEFAULT_WIDTH),
      0.5 * (h_lft + h_rgt) / static_cast<double>(AIRGAP_DEFAULT_HEIGHT));
  out_reg->measured_px_per_cell =
      out_reg->cam_px_per_disp_px * static_cast<double>(is_cont ? kContinuousSuperPx : sp.cell_px);

  if (is_cont) {
    out_reg->mesh_rows = 0u;
    out_reg->mesh_cols = 0u;
    out_reg->saddles_tracked = 0u;
    out_reg->valid = true;
    return true;
  }

  // Build strip_count x (inner_saddle_count + 2) subpixel X-saddle residual mesh
  const uint32_t m_rows = sp.strip_count;
  const uint32_t m_cols = sp.inner_saddle_count + 2u;
  out_reg->mesh_rows = m_rows;
  out_reg->mesh_cols = m_cols;
  const double cell_scale = static_cast<double>(sp.cell_px) / 8.0;

  out_reg->mesh_x[0] = static_cast<double>(
      sp.x_margin + (static_cast<uint32_t>(sp.edge_saddle_global_cols[0]) + 1u) * sp.cell_px) - 0.5;
  for (uint32_t s = 0u; s < sp.inner_saddle_count; ++s) {
    const uint32_t gc = sp.active_col_start + sp.inner_saddle_local_cols[s];
    out_reg->mesh_x[1u + s] = static_cast<double>(sp.x_margin + (gc + 1u) * sp.cell_px) - 0.5;
  }
  out_reg->mesh_x[m_cols - 1u] = static_cast<double>(
      sp.x_margin + (static_cast<uint32_t>(sp.edge_saddle_global_cols[1]) + 1u) * sp.cell_px) - 0.5;

  uint32_t tracked = 0u;
  for (uint32_t r = 0u; r < m_rows; ++r) {
    const uint32_t gr = r * sp.strip_rows + sp.saddle_local_row;
    const double sy_mid = static_cast<double>(sp.y_margin + (gr + 1u) * sp.cell_px) - 0.5;
    out_reg->mesh_y[r] = sy_mid;

    bool ok[kMaxMeshCols] = {};
    double du[kMaxMeshCols] = {};
    double dv[kMaxMeshCols] = {};

    const bool use_anchor_pin = (!sp.edge_saddles_in_outer_strips) &&
                                (r == 0u || r + 1u == m_rows);
    if (use_anchor_pin) {
      if (r == 0u) {
        if (matched[0] != nullptr) { ok[0] = true; du[0] = 0.0; dv[0] = 0.0; }
        if (matched[1] != nullptr) { ok[m_cols - 1u] = true; du[m_cols - 1u] = 0.0; dv[m_cols - 1u] = 0.0; }
      } else {
        if (matched[3] != nullptr) { ok[0] = true; du[0] = 0.0; dv[0] = 0.0; }
        if (matched[2] != nullptr) { ok[m_cols - 1u] = true; du[m_cols - 1u] = 0.0; dv[m_cols - 1u] = 0.0; }
      }
    } else {
      if (refine_saddle_point(*out_reg, cell_scale, cam_luma, cam_pixels, cam_pixfmt, cam_w, cam_h, cam_stride,
                              out_reg->mesh_x[0], sy_mid, &du[0], &dv[0])) {
        ok[0] = true;
        ++tracked;
      }
      if (refine_saddle_point(*out_reg, cell_scale, cam_luma, cam_pixels, cam_pixfmt, cam_w, cam_h, cam_stride,
                              out_reg->mesh_x[m_cols - 1u], sy_mid, &du[m_cols - 1u], &dv[m_cols - 1u])) {
        ok[m_cols - 1u] = true;
        ++tracked;
      }
    }

    for (uint32_t s = 0u; s < sp.inner_saddle_count; ++s) {
      const uint32_t idx = 1u + s;
      if (refine_saddle_point(*out_reg, cell_scale, cam_luma, cam_pixels, cam_pixfmt, cam_w, cam_h, cam_stride,
                              out_reg->mesh_x[idx], sy_mid, &du[idx], &dv[idx])) {
        ok[idx] = true;
        ++tracked;
      }
    }

    const int n_mc = static_cast<int>(m_cols);
    int first_ok = -1;
    for (int c = 0; c < n_mc; ++c) {
      if (ok[c]) { first_ok = c; break; }
    }
    if (first_ok >= 0) {
      for (int c = 0; c < first_ok; ++c) {
        du[c] = du[first_ok];
        dv[c] = dv[first_ok];
      }
      int prev = first_ok;
      for (int c = first_ok + 1; c < n_mc; ++c) {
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
      for (int c = prev + 1; c < n_mc; ++c) {
        du[c] = du[prev];
        dv[c] = dv[prev];
      }
    }

    for (int c = 0; c < n_mc; ++c) {
      const int cm = (c > 0) ? (c - 1) : 0;
      const int cp = (c + 1 < n_mc) ? (c + 1) : (n_mc - 1);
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

  const int n_mc = static_cast<int>(reg.mesh_cols);
  if (n_mc < 2 || reg.mesh_rows == 0u) {
    *out_u = u;
    *out_v = v;
    return;
  }

  int c0 = 0;
  double tx = 0.0;
  if (disp_x <= reg.mesh_x[0]) {
    c0 = 0; tx = 0.0;
  } else if (disp_x >= reg.mesh_x[n_mc - 1]) {
    c0 = n_mc - 2; tx = 1.0;
  } else {
    for (int c = 0; c < n_mc - 1; ++c) {
      if (disp_x <= reg.mesh_x[c + 1]) {
        c0 = c;
        tx = (disp_x - reg.mesh_x[c]) / (reg.mesh_x[c + 1] - reg.mesh_x[c]);
        break;
      }
    }
  }

  if (reg.mesh_rows == 1u) {
    *out_u = u + (1.0 - tx) * reg.mesh_du[0][c0] + tx * reg.mesh_du[0][c0 + 1];
    *out_v = v + (1.0 - tx) * reg.mesh_dv[0][c0] + tx * reg.mesh_dv[0][c0 + 1];
    return;
  }

  int r0 = 0;
  double ty = 0.0;
  const int n_mr = static_cast<int>(reg.mesh_rows);
  if (disp_y <= reg.mesh_y[0]) {
    r0 = 0; ty = 0.0;
  } else if (disp_y >= reg.mesh_y[n_mr - 1]) {
    r0 = n_mr - 2; ty = 1.0;
  } else {
    for (int r = 0; r < n_mr - 1; ++r) {
      if (disp_y <= reg.mesh_y[r + 1]) {
        r0 = r;
        ty = (disp_y - reg.mesh_y[r]) / (reg.mesh_y[r + 1] - reg.mesh_y[r]);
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
