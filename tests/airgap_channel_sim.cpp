template<class T> static const T *address(const T &value) { return &value; }
/*
 * purrfec-airgap (AIRGAP_1.0) — 12-Scenario Ray-Traced Optical Channel Torture & 64/64 Blind Matrix Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "airgap/airgap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(cond)                                                               \
  do {                                                                            \
    if (!(cond)) {                                                                \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
      std::exit(1);                                                               \
    }                                                                             \
  } while (0)

namespace {

struct AlignedBuf {
  std::vector<uint8_t> raw;
  uint8_t *ptr = nullptr;
  size_t len = 0u;
  explicit AlignedBuf(size_t bytes) : raw(bytes + 128u, 0u), len(bytes) {
    ptr = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(raw.data()) + 63u) & ~uintptr_t{63u});
  }
  std::span<uint8_t> span() noexcept { return {ptr, len}; }
};

static uint64_t splitmix(uint64_t &s) noexcept {
  s += 0x9E3779B97F4A7C15ULL;
  uint64_t z = s;
  z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31u);
}

static double rand_normal(uint64_t &s) noexcept {
  double acc = 0.0;
  for (int i = 0; i < 6; ++i) {
    acc += static_cast<double>(splitmix(s) & 0xFFFFFFULL) / static_cast<double>(0x1000000ULL);
  }
  return (acc - 3.0) * 1.4142135623730951;
}

struct OpticalProfile {
  const char *name;
  airgap_display_profile_t display_profile;
  size_t file_bytes;
  uint32_t cam_w;
  uint32_t cam_h;
  double frame_step;
  double uniform_alpha;
  bool three_frame_equal;
  bool rolling_shutter_tear;
  double pan_shear_px;
  double lcd_ghost_beta;
  double psf_sigma_px;
  double disp_gamma;
  double cam_gamma;
  double cam_exposure_gain;
  double tilt_deg;
  double barrel_k1;
  bool add_glare_patch;
  bool blackout_midstream;
  double noise_sigma_dn;
  double distance_scale = 1.0;
};

struct DisplayFrameCache {
  static constexpr int kSlots = 6;
  uint32_t seq[kSlots] = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
  std::vector<uint8_t> rgb[kSlots];
  std::vector<float> rad[kSlots];

  DisplayFrameCache() {
    const size_t n = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 3u;
    for (int i = 0; i < kSlots; ++i) {
      rgb[i].resize(n);
      rad[i].resize(n);
    }
  }

  const float *get_radiance(airgap::SenderView &sender, uint32_t fseq, double disp_gamma) {
    const int slot = static_cast<int>(fseq % kSlots);
    if (seq[slot] == fseq) return rad[slot].data();

    float eotf_lut[256];
    for (int d = 0; d < 256; ++d) {
      const double s = static_cast<double>(d) / 255.0;
      if (disp_gamma > 0.0) {
        eotf_lut[d] = static_cast<float>(std::pow(s, disp_gamma));
      } else {
        eotf_lut[d] = static_cast<float>((s <= 0.04045) ? (s / 12.92) : std::pow((s + 0.055) / 1.055, 2.4));
      }
    }

    CHECK(sender.render_frame(fseq, airgap::canvas(AIRGAP_PIXFMT_RGB24, rgb[slot], AIRGAP_DEFAULT_WIDTH * 3u)) == AIRGAP_OK);
    const size_t n = rgb[slot].size();
    for (size_t i = 0; i < n; ++i) {
      rad[slot][i] = eotf_lut[rgb[slot][i]];
    }
    seq[slot] = fseq;
    return rad[slot].data();
  }
};

static void apply_gaussian_psf(std::vector<float> &img, std::vector<float> &tmp,
                               uint32_t w, uint32_t h, double sigma) {
  if (!(sigma > 0.05)) return;
  int rad = static_cast<int>(std::ceil(sigma * 3.0));
  if (rad < 1) rad = 1;
  if (rad > 8) rad = 8;
  float kw[17];
  double ksum = 0.0;
  for (int k = -rad; k <= rad; ++k) {
    const double v = std::exp(-0.5 * (k * k) / (sigma * sigma));
    kw[k + rad] = static_cast<float>(v);
    ksum += v;
  }
  for (int k = -rad; k <= rad; ++k) {
    kw[k + rad] = static_cast<float>(kw[k + rad] / ksum);
  }

  tmp.resize(img.size());
  for (uint32_t y = 0u; y < h; ++y) {
    const float *row = img.data() + static_cast<size_t>(y) * w * 3u;
    float *dst = tmp.data() + static_cast<size_t>(y) * w * 3u;
    for (uint32_t x = 0u; x < w; ++x) {
      float sr = 0.0f, sg = 0.0f, sb = 0.0f;
      for (int k = -rad; k <= rad; ++k) {
        int xx = static_cast<int>(x) + k;
        if (xx < 0) xx = 0;
        if (xx >= static_cast<int>(w)) xx = static_cast<int>(w) - 1;
        const float wt = kw[k + rad];
        const float *p = row + static_cast<size_t>(xx) * 3u;
        sr += wt * p[0]; sg += wt * p[1]; sb += wt * p[2];
      }
      dst[x * 3u + 0u] = sr;
      dst[x * 3u + 1u] = sg;
      dst[x * 3u + 2u] = sb;
    }
  }
  for (uint32_t y = 0u; y < h; ++y) {
    float *dst = img.data() + static_cast<size_t>(y) * w * 3u;
    for (uint32_t x = 0u; x < w; ++x) {
      float sr = 0.0f, sg = 0.0f, sb = 0.0f;
      for (int k = -rad; k <= rad; ++k) {
        int yy = static_cast<int>(y) + k;
        if (yy < 0) yy = 0;
        if (yy >= static_cast<int>(h)) yy = static_cast<int>(h) - 1;
        const float wt = kw[k + rad];
        const float *p = tmp.data() + (static_cast<size_t>(yy) * w + x) * 3u;
        sr += wt * p[0]; sg += wt * p[1]; sb += wt * p[2];
      }
      dst[x * 3u + 0u] = sr;
      dst[x * 3u + 1u] = sg;
      dst[x * 3u + 2u] = sb;
    }
  }
}

struct CameraWarpLUT {
  uint32_t cam_w = 0u;
  uint32_t cam_h = 0u;
  std::vector<float> map_x;
  std::vector<float> map_y;

  void build(uint32_t w, uint32_t h, double tilt_deg, double barrel_k1, double pan_shear_px, double distance_scale = 1.0) {
    cam_w = w;
    cam_h = h;
    map_x.resize(static_cast<size_t>(w) * h);
    map_y.resize(static_cast<size_t>(w) * h);

    const double cx = (static_cast<double>(w) - 1.0) * 0.5;
    const double cy = (static_cast<double>(h) - 1.0) * 0.5;
    const double f = 0.5 * std::hypot(static_cast<double>(w), static_cast<double>(h));

    const double rad = tilt_deg * (3.14159265358979323846 / 180.0);
    const double ax = 0.3090169943749474, ay = 0.9510565162951535;
    const double ct = std::cos(rad), st = std::sin(rad);
    const double R00 = ct + ax * ax * (1.0 - ct);
    const double R01 = ax * ay * (1.0 - ct);
    const double R10 = ay * ax * (1.0 - ct);
    const double R11 = ct + ay * ay * (1.0 - ct);
    const double R20 = -ay * st;
    const double R21 = ax * st;

    const double fov_norm = 1920.0 / static_cast<double>(w);
    const double base_z = (tilt_deg > 1.0 || std::abs(barrel_k1) > 1e-4) ? (f * 1.42) : (f * 1.08);
    const double Z0 = base_z * fov_norm * distance_scale;
    const double half_dw = (static_cast<double>(AIRGAP_DEFAULT_WIDTH) - 1.0) * 0.5;
    const double half_dh = (static_cast<double>(AIRGAP_DEFAULT_HEIGHT) - 1.0) * 0.5;

    const double det2 = R00 * R11 - R01 * R10;
    const double inv_det = 1.0 / (det2 * Z0);
    const double iM00 = (R11 * Z0) * inv_det;
    const double iM01 = (-R01 * Z0) * inv_det;
    const double iM10 = (-R10 * Z0) * inv_det;
    const double iM11 = (R00 * Z0) * inv_det;
    const double iM20 = (R10 * R21 - R11 * R20) * inv_det;
    const double iM21 = (R01 * R20 - R00 * R21) * inv_det;
    const double iM22 = det2 * inv_det;

    for (uint32_t v = 0u; v < h; ++v) {
      const double shear_u = pan_shear_px * (static_cast<double>(v) / static_cast<double>(h) - 0.5);
      for (uint32_t u = 0u; u < w; ++u) {
        double up = static_cast<double>(u) - shear_u;
        double vp = static_cast<double>(v);
        if (std::abs(barrel_k1) > 1e-9) {
          const double xd = (up - cx) / f;
          const double yd = (vp - cy) / f;
          const double rd = std::hypot(xd, yd);
          if (rd > 1e-12) {
            double rp = rd;
            bool ok = true;
            for (int it = 0; it < 20; ++it) {
              const double r2 = rp * rp;
              const double fn = rp * (1.0 + barrel_k1 * r2) - rd;
              const double df = 1.0 + 3.0 * barrel_k1 * r2;
              if (!(df > 1e-4)) { ok = false; break; }
              rp -= fn / df;
            }
            if (!ok || !(rp >= 0.0)) {
              map_x[static_cast<size_t>(v) * w + u] = -100.0f;
              map_y[static_cast<size_t>(v) * w + u] = -100.0f;
              continue;
            }
            const double scale = rp / rd;
            up = cx + f * xd * scale;
            vp = cy + f * yd * scale;
          }
        }
        const double xn = (up - cx) / f;
        const double yn = (vp - cy) / f;
        const double denom = iM20 * xn + iM21 * yn + iM22;
        if (!(denom > 1e-9)) {
          map_x[static_cast<size_t>(v) * w + u] = -100.0f;
          map_y[static_cast<size_t>(v) * w + u] = -100.0f;
          continue;
        }
        const double bx = (iM00 * xn + iM01 * yn) / denom + half_dw;
        const double by = (iM10 * xn + iM11 * yn) / denom + half_dh;
        map_x[static_cast<size_t>(v) * w + u] = static_cast<float>(bx);
        map_y[static_cast<size_t>(v) * w + u] = static_cast<float>(by);
      }
    }
  }
};

static inline void sample_disp_rad(
    const float *rad, float dx, float dy, float &or_v, float &og_v, float &ob_v) noexcept {
  if (dx < -0.5f || dy < -0.5f ||
      dx > static_cast<float>(AIRGAP_DEFAULT_WIDTH) - 0.5f ||
      dy > static_cast<float>(AIRGAP_DEFAULT_HEIGHT) - 0.5f) {
    or_v = og_v = ob_v = 0.03f;
    return;
  }
  const float cx = std::clamp(dx, 0.0f, static_cast<float>(AIRGAP_DEFAULT_WIDTH - 1u) - 0.001f);
  const float cy = std::clamp(dy, 0.0f, static_cast<float>(AIRGAP_DEFAULT_HEIGHT - 1u) - 0.001f);
  const int x0 = static_cast<int>(cx);
  const int y0 = static_cast<int>(cy);
  const float fx = cx - static_cast<float>(x0);
  const float fy = cy - static_cast<float>(y0);
  const size_t i00 = (static_cast<size_t>(y0) * AIRGAP_DEFAULT_WIDTH + static_cast<size_t>(x0)) * 3u;
  const size_t i10 = i00 + 3u;
  const size_t i01 = i00 + AIRGAP_DEFAULT_WIDTH * 3u;
  const size_t i11 = i01 + 3u;
  const float w00 = (1.0f - fx) * (1.0f - fy);
  const float w10 = fx * (1.0f - fy);
  const float w01 = (1.0f - fx) * fy;
  const float w11 = fx * fy;
  or_v = w00 * rad[i00 + 0] + w10 * rad[i10 + 0] + w01 * rad[i01 + 0] + w11 * rad[i11 + 0];
  og_v = w00 * rad[i00 + 1] + w10 * rad[i10 + 1] + w01 * rad[i01 + 1] + w11 * rad[i11 + 1];
  ob_v = w00 * rad[i00 + 2] + w10 * rad[i10 + 2] + w01 * rad[i01 + 2] + w11 * rad[i11 + 2];
}

struct SimStats {
  bool completed = false;
  uint32_t captures_used = 0u;
  uint32_t total_units_decoded = 0u;
  uint32_t total_sic_assisted = 0u;
  double max_ghost_beta = 0.0;
};

static SimStats run_optical_scenario(const OpticalProfile &prof, uint32_t max_captures) {
  uint64_t rng = 0x514D2026ULL ^ static_cast<uint64_t>(prof.file_bytes * 131u + prof.display_profile);
  std::vector<uint8_t> payload(prof.file_bytes);
  for (auto &b : payload) b = static_cast<uint8_t>(splitmix(rng) & 0xFFu);

  airgap_sender_config_t scfg = airgap::sender_config(prof.display_profile, AIRGAP_BACKEND_AUTO);
  scfg.max_transfer_bytes = static_cast<uint32_t>(std::max<size_t>(131072u, prof.file_bytes * 2u));

  airgap_receiver_config_t rcfg = airgap::receiver_config(AIRGAP_BACKEND_AUTO);
  rcfg.max_camera_width = prof.cam_w;
  rcfg.max_camera_height = prof.cam_h;
  rcfg.max_transfer_bytes = scfg.max_transfer_bytes;

  size_t sws_bytes = 0u, rws_bytes = 0u;
  CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_bytes) == AIRGAP_OK);
  CHECK(airgap_receiver_workspace_size(&rcfg, &rws_bytes) == AIRGAP_OK);

  AlignedBuf sws(sws_bytes), rws(rws_bytes);
  airgap::SenderView sender;
  airgap::ReceiverView receiver;
  CHECK(sender.init(scfg, payload, "airgap.dat", sws.span()) == AIRGAP_OK);
  CHECK(receiver.init(rcfg, rws.span()) == AIRGAP_OK);

  CameraWarpLUT warp;
  warp.build(prof.cam_w, prof.cam_h, prof.tilt_deg, prof.barrel_k1, prof.pan_shear_px, prof.distance_scale);

  DisplayFrameCache cache;
  std::vector<float> sensor_lin(static_cast<size_t>(prof.cam_w) * prof.cam_h * 3u);
  std::vector<float> psf_tmp;
  std::vector<uint8_t> cam_rgb(static_cast<size_t>(prof.cam_w) * prof.cam_h * 3u);

  uint8_t oetf_lut[4096];
  for (int q = 0; q < 4096; ++q) {
    const double L = std::clamp(static_cast<double>(q) / 4095.0 * prof.cam_exposure_gain, 0.0, 1.0);
    const double s = (prof.cam_gamma > 0.0)
        ? std::pow(L, 1.0 / prof.cam_gamma)
        : ((L <= 0.0031308) ? (12.92 * L) : (1.055 * std::pow(L, 1.0 / 2.4) - 0.055));
    oetf_lut[q] = static_cast<uint8_t>(std::clamp(static_cast<int>(s * 255.0 + 0.5), 0, 255));
  }

  SimStats out{};
  double t_cursor = 1.0;

  for (uint32_t cap = 0u; cap < max_captures; ++cap) {
    if (prof.blackout_midstream && cap >= 2u && cap < 92u) {
      for (size_t i = 0; i < cam_rgb.size(); ++i) {
        cam_rgb[i] = (cap < 47u)
            ? static_cast<uint8_t>(splitmix(rng) & 0x0Fu)
            : static_cast<uint8_t>(splitmix(rng) & 0xFFu);
      }
      airgap_frame_stats_t fstats{};
      const airgap_status_t bst = receiver.push_frame(airgap::image(AIRGAP_PIXFMT_RGB24, cam_rgb.data(), prof.cam_w, prof.cam_h, prof.cam_w * 3u), &fstats);
      CHECK(bst == AIRGAP_NEED_MORE);
      CHECK(fstats.units_decoded_this_frame == 0u);
      t_cursor += prof.frame_step;
      continue;
    }

    const uint32_t t0 = static_cast<uint32_t>(t_cursor);
    const double frac = t_cursor - static_cast<double>(t0);
    const float *rad_m1 = cache.get_radiance(sender, (t0 > 0u) ? (t0 - 1u) : 0u, prof.disp_gamma);
    const float *rad_0  = cache.get_radiance(sender, t0, prof.disp_gamma);
    const float *rad_p1 = cache.get_radiance(sender, t0 + 1u, prof.disp_gamma);

    for (uint32_t v = 0u; v < prof.cam_h; ++v) {
      float w_m1 = 0.0f, w_0 = 1.0f, w_p1 = 0.0f;
      if (prof.three_frame_equal) {
        w_m1 = 1.0f / 3.0f;
        w_0  = 1.0f / 3.0f;
        w_p1 = 1.0f / 3.0f;
      } else if (prof.rolling_shutter_tear) {
        const double y_norm = static_cast<double>(v) / static_cast<double>(prof.cam_h);
        const double a = std::clamp((y_norm - 0.28) / 0.44, 0.0, 1.0);
        w_p1 = static_cast<float>(a);
        w_0  = static_cast<float>(1.0 - a);
      } else {
        const double a = (prof.uniform_alpha >= 0.0) ? prof.uniform_alpha : frac;
        const double b = prof.lcd_ghost_beta;
        w_m1 = static_cast<float>(b);
        w_p1 = static_cast<float>(a * (1.0 - b));
        w_0  = static_cast<float>((1.0 - a) * (1.0 - b));
      }

      const size_t row_off = static_cast<size_t>(v) * prof.cam_w;
      for (uint32_t u = 0u; u < prof.cam_w; ++u) {
        const float dx = warp.map_x[row_off + u];
        const float dy = warp.map_y[row_off + u];
        float r0, g0, b0, rm, gm, bm, rp, gp, bp;
        sample_disp_rad(rad_0, dx, dy, r0, g0, b0);
        float lr = w_0 * r0, lg = w_0 * g0, lb = w_0 * b0;
        if (w_m1 > 0.0f) {
          sample_disp_rad(rad_m1, dx, dy, rm, gm, bm);
          lr += w_m1 * rm; lg += w_m1 * gm; lb += w_m1 * bm;
        }
        if (w_p1 > 0.0f) {
          sample_disp_rad(rad_p1, dx, dy, rp, gp, bp);
          lr += w_p1 * rp; lg += w_p1 * gp; lb += w_p1 * bp;
        }
        const size_t pidx = (row_off + u) * 3u;
        sensor_lin[pidx + 0u] = lr;
        sensor_lin[pidx + 1u] = lg;
        sensor_lin[pidx + 2u] = lb;
      }
    }

    apply_gaussian_psf(sensor_lin, psf_tmp, prof.cam_w, prof.cam_h, prof.psf_sigma_px);

    const double glare_phase = static_cast<double>(cap % 7u);
    const double glare_cx = prof.cam_w * (0.28 + 0.075 * glare_phase);
    const double glare_cy = prof.cam_h * (0.32 + 0.055 * glare_phase);
    const double glare_r2 = 30.0 * 30.0;

    for (uint32_t v = 0u; v < prof.cam_h; ++v) {
      for (uint32_t u = 0u; u < prof.cam_w; ++u) {
        const size_t pidx = (static_cast<size_t>(v) * prof.cam_w + u) * 3u;
        bool in_glare = false;
        if (prof.add_glare_patch) {
          const double du = static_cast<double>(u) - glare_cx;
          const double dv = static_cast<double>(v) - glare_cy;
          if (du * du + dv * dv <= glare_r2) in_glare = true;
        }
        if (in_glare) {
          cam_rgb[pidx + 0u] = 254u;
          cam_rgb[pidx + 1u] = 254u;
          cam_rgb[pidx + 2u] = 254u;
          continue;
        }
        for (uint32_t c = 0u; c < 3u; ++c) {
          const int q = std::clamp(static_cast<int>(sensor_lin[pidx + c] * 4095.0f + 0.5f), 0, 4095);
          double dn = static_cast<double>(oetf_lut[q]);
          if (prof.noise_sigma_dn > 0.0) dn += prof.noise_sigma_dn * rand_normal(rng);
          cam_rgb[pidx + c] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(dn)), 0, 245));
        }
      }
    }

    airgap_frame_stats_t fstats{};
    const airgap_status_t st = receiver.push_frame(airgap::image(AIRGAP_PIXFMT_RGB24, cam_rgb.data(), prof.cam_w, prof.cam_h, prof.cam_w * 3u), &fstats);
    CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);

    out.captures_used = cap + 1u;
    out.total_units_decoded += fstats.units_decoded_this_frame;
    out.total_sic_assisted += fstats.units_sic_assisted;
    out.max_ghost_beta = std::max(out.max_ghost_beta, fstats.estimated_ghost_beta);

    if (st == AIRGAP_COMPLETE) {
      std::vector<uint8_t> rec(payload.size() + 16u, 0u);
      size_t rec_n = 0u;
      CHECK(receiver.copy_payload(rec, rec_n) == AIRGAP_OK);
      CHECK(rec_n == payload.size());
      CHECK(std::memcmp(rec.data(), payload.data(), rec_n) == 0);

      airgap_manifest_t sman{}, man{};
      CHECK(sender.manifest(sman) == AIRGAP_OK);
      CHECK(receiver.manifest(man) == AIRGAP_OK);
      CHECK(std::memcmp(sman.sha256, man.sha256, 32u) == 0);
      CHECK(man.display_profile == static_cast<uint32_t>(prof.display_profile));

      out.completed = true;
      break;
    }
    t_cursor += prof.frame_step;
  }
  return out;
}

static void run_scenario_9_720p_long_range() {
  OpticalProfile far720{};
  far720.name = "Scenario-9: 720p Webcam @ 2.78x Long-Range + 35% Blend";
  far720.display_profile = AIRGAP_DISPLAY_UNIVERSAL;
  far720.file_bytes = 12288u;
  far720.cam_w = 1280u;
  far720.cam_h = 720u;
  far720.frame_step = 1.0;
  far720.uniform_alpha = 0.35;
  far720.psf_sigma_px = 0.42;
  far720.cam_exposure_gain = 0.96;
  far720.noise_sigma_dn = 1.5;
  far720.distance_scale = 1.85;

  const SimStats st = run_optical_scenario(far720, 48u);
  std::printf("  %-62s -> PASS (caps=%3u units=%4u)\n",
              far720.name, st.captures_used, st.total_units_decoded);
  CHECK(st.completed);
}

static void run_scenario_10_two_laptop_duplex_handshake() {
  uint64_t rng = 0x4455504C45585634ULL;
  for (airgap_display_profile_t dp : {AIRGAP_DISPLAY_UNIVERSAL, AIRGAP_DISPLAY_FAST_IPS_OLED}) {
    const size_t file_bytes = 49152u;
    std::vector<uint8_t> payload(file_bytes);
    for (auto &b : payload) b = static_cast<uint8_t>(splitmix(rng) & 0xFFu);

    airgap_sender_config_t scfg = airgap::sender_config(dp, AIRGAP_BACKEND_AUTO);
    scfg.flags = AIRGAP_FLAG_ENABLE_BEACON_RX;
    scfg.max_camera_width = 640u;
    scfg.max_camera_height = 360u;
    scfg.max_transfer_bytes = 131072u;

    airgap_receiver_config_t rcfg = airgap::receiver_config(AIRGAP_BACKEND_AUTO);
    rcfg.max_camera_width = 1920u;
    rcfg.max_camera_height = 1080u;
    rcfg.max_transfer_bytes = 131072u;

    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws(rws_n);
    airgap::SenderView sender;
    airgap::ReceiverView receiver;
    CHECK(sender.init(scfg, payload, "duplex.bin", sws.span()) == AIRGAP_OK);
    CHECK(receiver.init(rcfg, rws.span()) == AIRGAP_OK);

    CameraWarpLUT warp_far720, warp_close1080, warp_mid1080;
    warp_far720.build(1280u, 720u, 4.0, 0.0, 0.0, 1.50);
    warp_close1080.build(1920u, 1080u, 4.0, 0.0, 0.0, 0.96);
    warp_mid1080.build(1920u, 1080u, 6.0, 0.0, 0.0, 1.35);

    float eotf_lut[256];
    for (int d = 0; d < 256; ++d) {
      const double s = static_cast<double>(d) / 255.0;
      eotf_lut[d] = static_cast<float>((s <= 0.04045) ? (s / 12.92) : std::pow((s + 0.055) / 1.055, 2.4));
    }
    uint8_t oetf_lut[4096];
    for (int q = 0; q < 4096; ++q) {
      const double L = static_cast<double>(q) / 4095.0;
      const double s = (L <= 0.0031308) ? (12.92 * L) : (1.055 * std::pow(L, 1.0 / 2.4) - 0.055);
      oetf_lut[q] = static_cast<uint8_t>(std::clamp(static_cast<int>(s * 255.0 + 0.5), 0, 255));
    }

    std::vector<uint8_t> tx_rgb(static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 3u);
    std::vector<float> tx_rad(tx_rgb.size());
    std::vector<float> sensor_lin, psf_tmp;
    std::vector<uint8_t> cam_rgb;
    std::vector<uint8_t> beacon_disp(640u * 360u * 3u);
    std::vector<float> beacon_lin(640u * 360u * 3u);
    std::vector<uint8_t> beacon_cam(640u * 360u * 3u);

    uint32_t frames_sent = 0u, beacons_detected = 0u;
    bool sender_auto_stopped = false;

    for (uint32_t f = 0u; f < 32u && !sender_auto_stopped; ++f) {
      CHECK(sender.render_frame(f, airgap::canvas(AIRGAP_PIXFMT_RGB24, tx_rgb, AIRGAP_DEFAULT_WIDTH * 3u)) == AIRGAP_OK);
      ++frames_sent;
      for (size_t i = 0; i < tx_rgb.size(); ++i) tx_rad[i] = eotf_lut[tx_rgb[i]];

      const CameraWarpLUT &w = (f < 4u) ? warp_far720 : ((f < 8u) ? warp_close1080 : warp_mid1080);
      sensor_lin.assign(static_cast<size_t>(w.cam_w) * w.cam_h * 3u, 0.04f);
      for (uint32_t v = 0u; v < w.cam_h; ++v) {
        for (uint32_t u = 0u; u < w.cam_w; ++u) {
          const size_t idx = static_cast<size_t>(v) * w.cam_w + u;
          const float dx = w.map_x[idx], dy = w.map_y[idx];
          if (dx < 0.0f || dy < 0.0f ||
              dx > static_cast<float>(AIRGAP_DEFAULT_WIDTH - 1u) ||
              dy > static_cast<float>(AIRGAP_DEFAULT_HEIGHT - 1u)) {
            continue;
          }
          float r = 0.0f, g = 0.0f, b = 0.0f;
          sample_disp_rad(tx_rad.data(), dx, dy, r, g, b);
          sensor_lin[idx * 3u + 0u] = r;
          sensor_lin[idx * 3u + 1u] = g;
          sensor_lin[idx * 3u + 2u] = b;
        }
      }
      apply_gaussian_psf(sensor_lin, psf_tmp, w.cam_w, w.cam_h, 0.45);
      cam_rgb.resize(sensor_lin.size());
      for (size_t i = 0; i < sensor_lin.size(); ++i) {
        const int q = std::clamp(static_cast<int>(sensor_lin[i] * 4095.0f + 0.5f), 0, 4095);
        const double n = rand_normal(rng) * 1.2;
        cam_rgb[i] = static_cast<uint8_t>(std::clamp(static_cast<int>(oetf_lut[q]) + static_cast<int>(std::lround(n)), 0, 255));
      }

      airgap_frame_stats_t fstats{};
      (void)receiver.push_frame(airgap::image(AIRGAP_PIXFMT_RGB24, cam_rgb.data(), w.cam_w, w.cam_h, w.cam_w * 3u), &fstats);

      // Laptop B renders its dual-bullseye SipHash-2-4 return beacon; Laptop A views it shrunk to 55% + sigma=1.15 blur + 1.8 DN noise!
      airgap_beacon_state_t bstate{};
      CHECK(receiver.feedback(bstate) == AIRGAP_OK);
      CHECK(airgap_beacon_render(&bstate, address(airgap_target_t{AIRGAP_PIXFMT_RGB24, int(640u), int(360u), 0, beacon_disp.data(), 640u * 3u, nullptr, 0, nullptr, 0, beacon_disp.size(), 0, 0})) == AIRGAP_OK);
      std::fill(beacon_lin.begin(), beacon_lin.end(), 0.06f);
      for (uint32_t v = 0u; v < 360u; ++v) {
        for (uint32_t u = 0u; u < 640u; ++u) {
          const double bx = (static_cast<double>(u) - 320.0) / 0.55 + 320.0;
          const double by = (static_cast<double>(v) - 180.0) / 0.55 + 180.0;
          if (bx >= 0.0 && bx < 639.0 && by >= 0.0 && by < 359.0) {
            const int x0 = static_cast<int>(bx), y0 = static_cast<int>(by);
            const size_t sidx = (static_cast<size_t>(y0) * 640u + static_cast<size_t>(x0)) * 3u;
            const size_t didx = (static_cast<size_t>(v) * 640u + u) * 3u;
            beacon_lin[didx + 0u] = eotf_lut[beacon_disp[sidx + 0u]];
            beacon_lin[didx + 1u] = eotf_lut[beacon_disp[sidx + 1u]];
            beacon_lin[didx + 2u] = eotf_lut[beacon_disp[sidx + 2u]];
          }
        }
      }
      apply_gaussian_psf(beacon_lin, psf_tmp, 640u, 360u, 1.15);
      for (size_t i = 0; i < beacon_lin.size(); ++i) {
        const int q = std::clamp(static_cast<int>(beacon_lin[i] * 4095.0f + 0.5f), 0, 4095);
        const double n = rand_normal(rng) * 1.8;
        beacon_cam[i] = static_cast<uint8_t>(std::clamp(static_cast<int>(oetf_lut[q]) + static_cast<int>(std::lround(n)), 0, 255));
      }

      airgap_sender_feedback_result_t sfb{};
      const airgap_status_t bst = sender.push_beacon(airgap::image(AIRGAP_PIXFMT_RGB24, beacon_cam.data(), 640u, 360u, 640u * 3u), &sfb);
      if (sfb.beacon_detected != 0u) ++beacons_detected;
      if (bst == AIRGAP_COMPLETE) {
        CHECK(sfb.peer_display_profile == static_cast<uint32_t>(dp));
        sender_auto_stopped = true;
      }
    }

    std::vector<uint8_t> recovered(payload.size());
    size_t out_n = 0u;
    CHECK(receiver.copy_payload(recovered, out_n) == AIRGAP_OK);
    CHECK(out_n == payload.size() && std::memcmp(recovered.data(), payload.data(), out_n) == 0);
    CHECK(beacons_detected > 0u && sender_auto_stopped);

    std::printf("  Scenario-10: 2-Laptop Duplex SipHash-2-4 ACK (%s)      -> PASS (frames=%2u beacons=%2u auto_stop=1)\n",
                dp == AIRGAP_DISPLAY_UNIVERSAL ? "Universal" : "FastIPS  ",
                frames_sent, beacons_detected);
  }
}

static void integrate_lcd_pair_radiance(
    std::vector<float> &end_state,
    const float *rad_0,
    const float *rad_1,
    double tau_r_ms,
    double tau_f_ms,
    std::vector<float> &out_pair_avg) {
  constexpr double T = 1.0 / 60.0;
  const double tr = tau_r_ms * 0.001;
  const double tf = tau_f_ms * 0.001;
  const float wr = (tr > 1e-9) ? static_cast<float>((tr / T) * (1.0 - std::exp(-T / tr))) : 0.0f;
  const float er = (tr > 1e-9) ? static_cast<float>(std::exp(-T / tr)) : 0.0f;
  const float wf = (tf > 1e-9) ? static_cast<float>((tf / T) * (1.0 - std::exp(-T / tf))) : 0.0f;
  const float ef = (tf > 1e-9) ? static_cast<float>(std::exp(-T / tf)) : 0.0f;

  const size_t n = end_state.size();
  out_pair_avg.resize(n);
  for (size_t i = 0u; i < n; ++i) {
    const float l_prev = end_state[i];
    const float l_a    = rad_0[i];
    const float l_b    = rad_1[i];
    const bool rise1 = (l_a >= l_prev);
    const float w1   = rise1 ? wr : wf;
    const float e1   = rise1 ? er : ef;
    const float aa   = l_a + (l_prev - l_a) * w1;
    const float ea   = l_a + (l_prev - l_a) * e1;

    const bool rise2 = (l_b >= ea);
    const float w2   = rise2 ? wr : wf;
    const float e2   = rise2 ? er : ef;
    const float ab   = l_b + (ea - l_b) * w2;
    const float eb   = l_b + (ea - l_b) * e2;

    end_state[i]    = eb;
    out_pair_avg[i] = 0.5f * (aa + ab);
  }
}

static void render_camera_from_display_rad(
    const float *disp_rad,
    const CameraWarpLUT &w,
    double psf_sigma_px,
    double amb_veil,
    double contrast,
    double cam_gamma,
    double noise_sigma_dn,
    uint64_t &rng,
    std::vector<float> &sensor_lin,
    std::vector<float> &psf_tmp,
    std::vector<uint8_t> &cam_rgb) {
  constexpr uint32_t DW = AIRGAP_DEFAULT_WIDTH;
  constexpr uint32_t DH = AIRGAP_DEFAULT_HEIGHT;
  constexpr uint32_t SW = DW + 1u;
  std::vector<double> sat(static_cast<size_t>(SW) * (DH + 1u) * 3u, 0.0);
  for (uint32_t y = 0u; y < DH; ++y) {
    double r_row = 0.0, g_row = 0.0, b_row = 0.0;
    const float *srow = disp_rad + static_cast<size_t>(y) * DW * 3u;
    const double *prev = sat.data() + static_cast<size_t>(y) * SW * 3u;
    double *cur = sat.data() + static_cast<size_t>(y + 1u) * SW * 3u;
    for (uint32_t x = 0u; x < DW; ++x) {
      r_row += srow[x * 3u + 0u];
      g_row += srow[x * 3u + 1u];
      b_row += srow[x * 3u + 2u];
      cur[(x + 1u) * 3u + 0u] = prev[(x + 1u) * 3u + 0u] + r_row;
      cur[(x + 1u) * 3u + 1u] = prev[(x + 1u) * 3u + 1u] + g_row;
      cur[(x + 1u) * 3u + 2u] = prev[(x + 1u) * 3u + 2u] + b_row;
    }
  }
  auto sample_sat = [&](double sx, double sy, double out3[3]) noexcept {
    sx = std::clamp(sx, 0.0, static_cast<double>(DW));
    sy = std::clamp(sy, 0.0, static_cast<double>(DH));
    const uint32_t x0 = std::min(static_cast<uint32_t>(sx), DW - 1u);
    const uint32_t y0 = std::min(static_cast<uint32_t>(sy), DH - 1u);
    const double fx = sx - static_cast<double>(x0);
    const double fy = sy - static_cast<double>(y0);
    const double w00 = (1.0 - fx) * (1.0 - fy);
    const double w10 = fx * (1.0 - fy);
    const double w01 = (1.0 - fx) * fy;
    const double w11 = fx * fy;
    const double *p00 = sat.data() + (static_cast<size_t>(y0) * SW + x0) * 3u;
    const double *p10 = p00 + 3u;
    const double *p01 = p00 + SW * 3u;
    const double *p11 = p01 + 3u;
    for (int c = 0; c < 3; ++c) {
      out3[c] = w00 * p00[c] + w10 * p10[c] + w01 * p01[c] + w11 * p11[c];
    }
  };

  const float bg = static_cast<float>(std::clamp(amb_veil + 0.025 * contrast, 0.0, 1.0));
  sensor_lin.assign(static_cast<size_t>(w.cam_w) * w.cam_h * 3u, bg);
  for (uint32_t v = 0u; v < w.cam_h; ++v) {
    for (uint32_t u = 0u; u < w.cam_w; ++u) {
      const size_t idx = static_cast<size_t>(v) * w.cam_w + u;
      const float dx = w.map_x[idx], dy = w.map_y[idx];
      if (dx < -0.5f || dy < -0.5f ||
          dx > static_cast<float>(DW) - 0.5f ||
          dy > static_cast<float>(DH) - 0.5f) {
        continue;
      }
      const uint32_t ul = (u > 0u) ? (u - 1u) : u;
      const uint32_t ur = (u + 1u < w.cam_w) ? (u + 1u) : u;
      const uint32_t vt = (v > 0u) ? (v - 1u) : v;
      const uint32_t vb = (v + 1u < w.cam_h) ? (v + 1u) : v;
      double rx = 0.5, ry = 0.5;
      if (ur > ul && w.map_x[v * w.cam_w + ur] > -50.0f && w.map_x[v * w.cam_w + ul] > -50.0f) {
        rx = std::max(0.5, 0.5 * std::hypot(
            static_cast<double>(w.map_x[v * w.cam_w + ur] - w.map_x[v * w.cam_w + ul]),
            static_cast<double>(w.map_y[v * w.cam_w + ur] - w.map_y[v * w.cam_w + ul])) / static_cast<double>(ur - ul));
      }
      if (vb > vt && w.map_y[vb * w.cam_w + u] > -50.0f && w.map_y[vt * w.cam_w + u] > -50.0f) {
        ry = std::max(0.5, 0.5 * std::hypot(
            static_cast<double>(w.map_x[vb * w.cam_w + u] - w.map_x[vt * w.cam_w + u]),
            static_cast<double>(w.map_y[vb * w.cam_w + u] - w.map_y[vt * w.cam_w + u])) / static_cast<double>(vb - vt));
      }
      if (rx <= 0.52 && ry <= 0.52) {
        float r = 0.0f, g = 0.0f, b = 0.0f;
        sample_disp_rad(disp_rad, dx, dy, r, g, b);
        sensor_lin[idx * 3u + 0u] = static_cast<float>(amb_veil + contrast * r);
        sensor_lin[idx * 3u + 1u] = static_cast<float>(amb_veil + contrast * g);
        sensor_lin[idx * 3u + 2u] = static_cast<float>(amb_veil + contrast * b);
      } else {
        const double sx = static_cast<double>(dx) + 0.5;
        const double sy = static_cast<double>(dy) + 0.5;
        const double x0 = std::clamp(sx - rx, 0.0, static_cast<double>(DW));
        const double x1 = std::clamp(sx + rx, 0.0, static_cast<double>(DW));
        const double y0 = std::clamp(sy - ry, 0.0, static_cast<double>(DH));
        const double y1 = std::clamp(sy + ry, 0.0, static_cast<double>(DH));
        const double area = (x1 - x0) * (y1 - y0);
        if (area > 1e-4) {
          double s00[3], s10[3], s01[3], s11[3];
          sample_sat(x0, y0, s00);
          sample_sat(x1, y0, s10);
          sample_sat(x0, y1, s01);
          sample_sat(x1, y1, s11);
          const double inv_a = 1.0 / area;
          for (int c = 0; c < 3; ++c) {
            const double val = (s11[c] - s10[c] - s01[c] + s00[c]) * inv_a;
            sensor_lin[idx * 3u + static_cast<size_t>(c)] = static_cast<float>(amb_veil + contrast * val);
          }
        }
      }
    }
  }
  apply_gaussian_psf(sensor_lin, psf_tmp, w.cam_w, w.cam_h, psf_sigma_px);

  cam_rgb.resize(sensor_lin.size());
  const double inv_g = (cam_gamma > 0.0) ? (1.0 / cam_gamma) : 0.0;
  for (size_t i = 0u; i < sensor_lin.size(); ++i) {
    const double L = std::clamp(static_cast<double>(sensor_lin[i]), 0.0, 1.0);
    const double s = (cam_gamma > 0.0)
        ? std::pow(L, inv_g)
        : ((L <= 0.0031308) ? (12.92 * L) : (1.055 * std::pow(L, 1.0 / 2.4) - 0.055));
    double dn = s * 255.0;
    if (noise_sigma_dn > 0.0) dn += noise_sigma_dn * rand_normal(rng);
    cam_rgb[i] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(dn)), 0, 248));
  }
}

static void run_scenario_11_continuous_fade_valcd_and_h0() {
  uint64_t rng = 0x56414C4344323032ULL;

  // 11A. Asymmetric VA-LCD Smear Torture (tau_r = 4.0 ms, tau_f = 18.0 ms) across straddle=0 & straddle=1!
  for (uint32_t straddle = 0u; straddle < 2u; ++straddle) {
    const size_t file_bytes = 49152u;
    std::vector<uint8_t> payload(file_bytes);
    for (auto &b : payload) b = static_cast<uint8_t>(splitmix(rng) & 0xFFu);

    airgap_sender_config_t scfg = airgap::sender_config(AIRGAP_DISPLAY_UNIVERSAL, AIRGAP_BACKEND_AUTO);
    scfg.max_transfer_bytes = 131072u;
    airgap_receiver_config_t rcfg = airgap::receiver_config(AIRGAP_BACKEND_AUTO);
    rcfg.max_camera_width = 1920u;
    rcfg.max_camera_height = 1080u;
    rcfg.max_transfer_bytes = 131072u;

    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws(rws_n);
    airgap::SenderView sender;
    airgap::ReceiverView receiver;
    CHECK(sender.init(scfg, payload, "va_lcd.bin", sws.span()) == AIRGAP_OK);
    CHECK(receiver.init(rcfg, rws.span()) == AIRGAP_OK);

    CameraWarpLUT warp;
    warp.build(1920u, 1080u, 4.0, 0.0, 0.0, 1.0 / 1.42);
    DisplayFrameCache cache;
    const size_t disp_n = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 3u;
    std::vector<float> lcd_end(disp_n, 0.46f);
    std::vector<float> pair_rad, sensor_lin, psf_tmp;
    std::vector<uint8_t> cam_rgb;

    if (straddle == 1u) {
      const float *r0 = cache.get_radiance(sender, 0u, 2.2);
      constexpr double T = 1.0 / 60.0;
      const float er = static_cast<float>(std::exp(-T / 0.004));
      const float ef = static_cast<float>(std::exp(-T / 0.018));
      for (size_t i = 0u; i < disp_n; ++i) {
        const float e = (r0[i] >= lcd_end[i]) ? er : ef;
        lcd_end[i] = r0[i] + (lcd_end[i] - r0[i]) * e;
      }
    }

    bool done = false;
    uint32_t caps_used = 0u, sic_cnt = 0u, units_dec = 0u;
    double max_ghost_beta = 0.0;
    for (uint32_t cap = 0u; cap < 36u && !done; ++cap) {
      const uint32_t f0 = cap * 2u + straddle;
      const uint32_t f1 = f0 + 1u;
      const float *rad0 = cache.get_radiance(sender, f0, 2.2);
      const float *rad1 = cache.get_radiance(sender, f1, 2.2);
      integrate_lcd_pair_radiance(lcd_end, rad0, rad1, 4.0, 18.0, pair_rad);
      render_camera_from_display_rad(
          pair_rad.data(), warp, 0.35, 0.04, 0.92, 2.2, 1.2, rng, sensor_lin, psf_tmp, cam_rgb);

      airgap_frame_stats_t fstats{};
      const airgap_status_t st = receiver.push_frame(airgap::image(AIRGAP_PIXFMT_RGB24, cam_rgb.data(), 1920u, 1080u, 1920u * 3u), &fstats);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      caps_used = cap + 1u;
      sic_cnt += fstats.units_sic_assisted;
      units_dec += fstats.units_decoded_this_frame;
      max_ghost_beta = std::max(max_ghost_beta, fstats.estimated_ghost_beta);
      if (st == AIRGAP_COMPLETE) done = true;
    }
    CHECK(done);
    CHECK(caps_used <= 30u);

    std::vector<uint8_t> rec(payload.size());
    size_t out_n = 0u;
    CHECK(receiver.copy_payload(rec, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(std::memcmp(rec.data(), payload.data(), out_n) == 0);
    std::printf("  Scenario-11A: VA-LCD (4ms/18ms) Smear (straddle=%u)              -> PASS (caps=%2u <= 30, units=%4u, sic=%3u, beta=%.3f)\n",
                straddle, caps_used, units_dec, sic_cnt, max_ghost_beta);
  }

  // 11B. Continuous Multi-Distance Graceful Fade (4.3x -> 30-frame H0 clutter -> 2.1x -> 1.0x, 0 back-channel!)
  {
    const size_t file_bytes = 65536u;
    std::vector<uint8_t> payload(file_bytes);
    for (auto &b : payload) b = static_cast<uint8_t>(splitmix(rng) & 0xFFu);

    airgap_sender_config_t scfg = airgap::sender_config();
    scfg.max_transfer_bytes = 131072u;
    airgap_receiver_config_t rcfg = airgap::receiver_config();
    rcfg.max_camera_width = 1920u;
    rcfg.max_camera_height = 1080u;
    rcfg.max_transfer_bytes = 131072u;

    size_t sws_n = 0u, rws_n = 0u;
    CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf sws(sws_n), rws(rws_n);
    airgap::SenderView sender;
    airgap::ReceiverView receiver;
    CHECK(sender.init(scfg, payload, "fade64k.bin", sws.span()) == AIRGAP_OK);
    CHECK(receiver.init(rcfg, rws.span()) == AIRGAP_OK);

    CameraWarpLUT w_far, w_mid, w_close;
    w_far.build(560u, 315u, 6.0, 0.0, 0.0, 1.02 / 1.42);
    w_mid.build(960u, 540u, 6.0, 0.0, 0.0, 1.05 / 1.42);
    w_close.build(1920u, 1080u, 5.0, 0.0, 0.0, 1.0 / 1.42);

    DisplayFrameCache cache;
    const size_t disp_n = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 3u;
    std::vector<float> pair_rad(disp_n), sensor_lin, psf_tmp;
    std::vector<uint8_t> cam_rgb;

    uint32_t blocks_far = 0u, blocks_mid = 0u, caps_used = 0u;
    bool done = false;
    for (uint32_t cap = 0u; cap < 80u && !done; ++cap) {
      if (cap >= 6u && cap < 36u) {
        cam_rgb.resize(960u * 540u * 3u);
        for (size_t i = 0u; i < cam_rgb.size(); ++i) {
          cam_rgb[i] = static_cast<uint8_t>(splitmix(rng) & 0xFFu);
        }
        airgap_frame_stats_t h0_st{};
        CHECK(receiver.push_frame(airgap::image(AIRGAP_PIXFMT_RGB24, cam_rgb.data(), 960u, 540u, 960u * 3u), &h0_st) == AIRGAP_NEED_MORE);
        CHECK(h0_st.units_decoded_this_frame == 0u);
        continue;
      }

      const uint32_t f0 = cap * 2u + 1u;
      const float *r0 = cache.get_radiance(sender, f0, 0.0);
      const float *r1 = cache.get_radiance(sender, f0 + 1u, 0.0);
      for (size_t i = 0u; i < disp_n; ++i) pair_rad[i] = 0.5f * (r0[i] + r1[i]);

      const CameraWarpLUT &w = (cap < 6u) ? w_far : ((cap < 40u) ? w_mid : w_close);
      render_camera_from_display_rad(
          pair_rad.data(), w, 0.45, 0.04, 0.92, 0.0, 1.2, rng, sensor_lin, psf_tmp, cam_rgb);
      airgap_frame_stats_t fstats{};
      const airgap_status_t st = receiver.push_frame(airgap::image(AIRGAP_PIXFMT_RGB24, cam_rgb.data(), w.cam_w, w.cam_h, w.cam_w * 3u), &fstats);
      CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
      if (cap == 5u) blocks_far = fstats.unique_blocks_collected;
      if (cap == 39u) blocks_mid = fstats.unique_blocks_collected;
      caps_used = cap + 1u;
      if (st == AIRGAP_COMPLETE) done = true;
    }
    CHECK(done && blocks_far > 0u && blocks_mid > blocks_far);
    std::vector<uint8_t> rec(payload.size());
    size_t out_n = 0u;
    CHECK(receiver.copy_payload(rec, out_n) == AIRGAP_OK && out_n == payload.size());
    CHECK(std::memcmp(rec.data(), payload.data(), out_n) == 0);
    std::printf("  Scenario-11B: Continuous 4.3x->H0(30)->2.1x->1.0x Fade          -> PASS (caps=%2u far_blks=%2u mid_blks=%3u)\n",
                caps_used, blocks_far, blocks_mid);
  }

  // 11C. 1,500-Frame Structured H0 Clutter False-Positive Gate (0 / 1,500 false accepts!)
  {
    airgap_receiver_config_t rcfg = airgap::receiver_config();
    rcfg.max_camera_width = 320u;
    rcfg.max_camera_height = 240u;
    rcfg.max_transfer_bytes = 65536u;
    size_t rws_n = 0u;
    CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
    AlignedBuf rws(rws_n);
    airgap::ReceiverView receiver;
    CHECK(receiver.init(rcfg, rws.span()) == AIRGAP_OK);

    std::vector<uint8_t> h0_gray(320u * 240u, 0u);
    uint32_t false_units = 0u;
    for (uint32_t f = 0u; f < 1500u; ++f) {
      if (f < 500u) {
        for (size_t i = 0u; i < h0_gray.size(); i += 8u) {
          const uint64_t r = splitmix(rng);
          std::memcpy(h0_gray.data() + i, &r, 8u);
        }
      } else if (f < 1000u) {
        const uint32_t sh = 1u + (f & 3u);
        for (uint32_t y = 0u; y < 240u; ++y) {
          for (uint32_t x = 0u; x < 320u; ++x) {
            h0_gray[y * 320u + x] = (((x >> sh) ^ (y >> sh)) & 1u) ? 242u : 14u;
          }
        }
      } else {
        for (uint32_t y = 0u; y < 240u; ++y) {
          for (uint32_t x = 0u; x < 320u; ++x) {
            h0_gray[y * 320u + x] = static_cast<uint8_t>(((x * 13u + y * 29u + f * 41u) ^ (splitmix(rng) & 0x3Fu)) & 0xFFu);
          }
        }
      }
      airgap_frame_stats_t st{};
      CHECK(receiver.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, h0_gray.data(), 320u, 240u, 320u), &st) == AIRGAP_NEED_MORE);
      false_units += st.units_decoded_this_frame;
    }
    CHECK(false_units == 0u);
    std::printf("  Scenario-11C: 1,500-Frame Structured H0 Clutter Gate            -> PASS (0 / 1,500 false accepts)\n");
  }
}

static void run_scenario_12_continuous_64_condition_blind_matrix(bool replay = false) {
  // Freeze the exact gamma/veil exposure that caused a 4096-frame
  // misaddress. The matrix RNG otherwise depends on earlier completion times.
  uint64_t rng = replay ? 3303307509969107080ULL : 0x3634434F4E444450ULL;
  uint32_t passed = 0u;
  double min_mbps = 1e9, max_mbps = 0.0;

  const char *mnames[4] = {
      "Mode0: Nominal 50/50 Straddle=1",
      "Mode1: Gamma 2.6/1.8 + 12% Veil",
      "Mode2: Heavy Defocus + 25% Veil",
      "Mode3: 45-deg 3D Tilt + Straddle=1",
  };

  for (uint32_t mode = 0u; mode < 4u; ++mode) {
    if (replay && mode != 1u) continue;
    uint32_t mode_pass = 0u;
    double mode_min_mbps = 1e9, mode_max_mbps = 0.0;
    for (uint32_t si = 0u; si < 16u; ++si) {
      if (replay && si != 1u) continue;
      const double scale = 0.19 * std::pow(2.0 / 0.19, static_cast<double>(si) / 15.0);
      const double tilt = (mode == 3u) ? 45.0 : 4.0;
      const double geom_pad = (mode == 3u) ? 1.66 : 1.15;
      const uint32_t cam_w = std::clamp(static_cast<uint32_t>(std::lround(1664.0 * scale * geom_pad)) & ~1u, 224u, 4096u);
      const uint32_t cam_h = std::clamp(static_cast<uint32_t>(std::lround(960.0  * scale * geom_pad)) & ~1u, 136u, 4096u);

      size_t file_bytes = (scale < 0.22) ? 512u :
                          ((scale < 0.45) ? 2048u :
                          ((scale < 0.85) ? 12288u : 49152u));
      if (mode == 2u) {
        file_bytes = (scale < 0.25) ? 384u : ((scale < 0.68) ? 2048u : 12288u);
      } else if (mode == 3u) {
        file_bytes = (scale < 0.25) ? 384u : ((scale < 0.50) ? 2048u : ((scale < 0.90) ? 8192u : 32768u));
      }
      std::vector<uint8_t> payload(file_bytes);
      for (auto &b : payload) b = static_cast<uint8_t>(splitmix(rng) & 0xFFu);

      airgap_sender_config_t scfg = airgap::sender_config();
      scfg.max_transfer_bytes = 131072u;
      airgap_receiver_config_t rcfg = airgap::receiver_config();
      rcfg.max_camera_width = std::max(320u, cam_w);
      rcfg.max_camera_height = std::max(240u, cam_h);
      rcfg.max_transfer_bytes = 131072u;

      size_t sws_n = 0u, rws_n = 0u;
      CHECK(airgap_sender_workspace_size(&scfg, payload.size(), &sws_n) == AIRGAP_OK);
      CHECK(airgap_receiver_workspace_size(&rcfg, &rws_n) == AIRGAP_OK);
      AlignedBuf sws(sws_n), rws(rws_n);
      airgap::SenderView sender;
      airgap::ReceiverView receiver;
      CHECK(sender.init(scfg, payload, "m64.bin", sws.span()) == AIRGAP_OK);
      CHECK(receiver.init(rcfg, rws.span()) == AIRGAP_OK);

      CameraWarpLUT warp;
      const double base_factor = (tilt > 1.0) ? 1.42 : 1.08;
      const double eff_scale = std::min(scale, static_cast<double>(cam_w) / (1664.0 * geom_pad));
      const double target_dist = (static_cast<double>(cam_w) / 1920.0) / (eff_scale * base_factor);
      warp.build(cam_w, cam_h, tilt, 0.0, 0.0, target_dist);

      const double disp_g = (mode == 1u) ? 2.6 : 2.2;
      const double cam_g  = (mode == 1u) ? 1.8 : 2.2;
      const double veil   = (mode == 2u) ? 0.25 : ((mode == 1u) ? 0.12 : 0.04);
      const double ctr    = (mode == 2u) ? 0.72 : ((mode == 1u) ? 0.84 : 0.92);
      const double psf    = (mode == 2u) ? 1.15 : 0.35;
      const uint32_t straddle = (mode == 0u || mode == 3u) ? 1u : (si & 1u);

      DisplayFrameCache cache;
      const size_t disp_n = static_cast<size_t>(AIRGAP_DEFAULT_WIDTH) * AIRGAP_DEFAULT_HEIGHT * 3u;
      std::vector<float> pair_rad(disp_n), sensor_lin, psf_tmp;
      std::vector<uint8_t> cam_rgb;

      const uint32_t max_pairs = (mode >= 2u || scale < 0.28) ? 220u : ((scale < 0.50) ? 120u : 64u);
      bool ok = false;
      uint32_t pairs_used = 0u;
      for (uint32_t cap = 0u; cap < max_pairs; ++cap) {
        const uint32_t f0 = cap * 2u + straddle;
        const float *r0 = cache.get_radiance(sender, f0, disp_g);
        const float *r1 = cache.get_radiance(sender, f0 + 1u, disp_g);
        for (size_t i = 0u; i < disp_n; ++i) pair_rad[i] = 0.5f * (r0[i] + r1[i]);

        render_camera_from_display_rad(
            pair_rad.data(), warp, psf, veil, ctr, cam_g, 1.1, rng, sensor_lin, psf_tmp, cam_rgb);
        const airgap_status_t st = receiver.push_frame(airgap::image(AIRGAP_PIXFMT_RGB24, cam_rgb.data(), cam_w, cam_h, cam_w * 3u));
        CHECK(st == AIRGAP_NEED_MORE || st == AIRGAP_COMPLETE);
        pairs_used = cap + 1u;
        if (st == AIRGAP_COMPLETE) {
          ok = true;
          break;
        }
      }
      if (ok) {
        std::vector<uint8_t> rec(payload.size());
        size_t out_n = 0u;
        CHECK(receiver.copy_payload(rec, out_n) == AIRGAP_OK && out_n == payload.size());
        CHECK(std::memcmp(rec.data(), payload.data(), out_n) == 0);
        if (replay) {
          std::printf("  Verified frame reference replay passed in %u captures\n", pairs_used);
          return;
        }
        ++passed;
        ++mode_pass;
        const double mbps = (static_cast<double>(file_bytes) / (static_cast<double>(pairs_used) / 30.0)) / 1e6;
        min_mbps = std::min(min_mbps, mbps);
        max_mbps = std::max(max_mbps, mbps);
        mode_min_mbps = std::min(mode_min_mbps, mbps);
        mode_max_mbps = std::max(mode_max_mbps, mbps);
      } else {
        CHECK(!replay);
        std::fprintf(stderr, "  [FAIL] Scenario-12 mode=%u scale_idx=%u (scale=%.3fx cam=%ux%u)\n",
                     mode, si, scale, cam_w, cam_h);
      }
    }
    std::printf("  Scenario-12 %-35s                 -> %2u/16 PASS (%.4f .. %.3f MB/s)\n",
                mnames[mode], mode_pass, mode_min_mbps, mode_max_mbps);
    CHECK(mode_pass == 16u);
  }
  std::printf("  Scenario-12 TOTAL BLIND MATRIX                                  -> %2u/64 PASS (min=%.4f MB/s, peak=%.3f MB/s)\n",
              passed, min_mbps, max_mbps);
  CHECK(passed == 64u);
}

} // namespace

int main() {
  std::printf("=== purrfec-airgap (AIRGAP_1.0) 12-Scenario Ray-Traced Optical Torture & 64/64 Blind Matrix ===\n");

  const OpticalProfile scenarios[8] = {
      {"Scenario-1: 50/50 Uniform 2-Frame Exposure Blend (Straddle=1)",
       AIRGAP_DISPLAY_UNIVERSAL, 49152u, 1920u, 1080u, 2.0, 0.50,
       false, false, 0.0, 0.0, 0.50, 0.0, 0.0, 1.0, 0.0, 0.0, false, false, 1.5},

      {"Scenario-2: 33/33/33 3-Frame Dim-Room Blend (Sm1+Sfar Coherent)",
       AIRGAP_DISPLAY_UNIVERSAL, 4096u, 1920u, 1080u, 2.0, 0.0,
       true, false, 0.0, 0.0, 0.55, 0.0, 0.0, 1.0, 0.0, 0.0, false, false, 1.8},

      {"Scenario-3: 22ms Rolling-Shutter Scanline Tear + 24px Pan Shear",
       AIRGAP_DISPLAY_UNIVERSAL, 49152u, 1920u, 1080u, 1.0, -1.0,
       false, true, 24.0, 0.0, 0.45, 0.0, 0.0, 1.0, 0.0, 0.0, false, false, 1.5},

      {"Scenario-4: 15ms Exponential LCD Ghost (beta=0.16) + Async 0.65",
       AIRGAP_DISPLAY_UNIVERSAL, 49152u, 1920u, 1080u, 0.65, -1.0,
       false, false, 0.0, 0.16, 0.45, 0.0, 0.0, 1.0, 0.0, 0.0, false, false, 1.8},

      {"Scenario-5: Heavy Optical Defocus Blur (FWHM = 2.7 disp px)",
       AIRGAP_DISPLAY_UNIVERSAL, 24576u, 1920u, 1080u, 0.75, 0.0,
       false, false, 0.0, 0.05, 0.78, 0.0, 0.0, 1.0, 0.0, 0.0, false, false, 1.5},

      {"Scenario-6: Uncalibrated Display gamma=2.4 vs ISP gamma=1.9 + 50/50",
       AIRGAP_DISPLAY_UNIVERSAL, 49152u, 1920u, 1080u, 2.0, 0.50,
       false, false, 0.0, 0.0, 0.45, 2.4, 1.9, 0.94, 0.0, 0.0, false, false, 1.5},

      {"Scenario-7: 45-deg 3D Tilt + k1=-0.26 Barrel + 254-DN Specular Glare",
       AIRGAP_DISPLAY_UNIVERSAL, 32768u, 1920u, 1080u, 1.0, 0.25,
       false, false, 0.0, 0.0, 0.35, 0.0, 0.0, 1.0, 45.0, -0.26, true, false, 1.2},

      {"Scenario-8: 1.5s (90-Frame) Hand Blackout + H0 Clutter Mid-Transfer",
       AIRGAP_DISPLAY_FAST_IPS_OLED, 98304u, 1920u, 1080u, 1.0, 0.0,
       false, false, 0.0, 0.0, 0.35, 0.0, 0.0, 1.0, 0.0, 0.0, true, true, 1.2},
  };

  for (int i = 0; i < 8; ++i) {
    const uint32_t max_caps = scenarios[i].blackout_midstream ? 135u : 96u;
    const SimStats st = run_optical_scenario(scenarios[i], max_caps);
    std::printf("  %-62s -> PASS (caps=%3u units=%4u sic=%3u beta=%.3f)\n",
                scenarios[i].name, st.captures_used, st.total_units_decoded,
                st.total_sic_assisted, st.max_ghost_beta);
    CHECK(st.completed);
  }

  run_scenario_9_720p_long_range();
  run_scenario_10_two_laptop_duplex_handshake();
  run_scenario_11_continuous_fade_valcd_and_h0();
  run_scenario_12_continuous_64_condition_blind_matrix(true);
  run_scenario_12_continuous_64_condition_blind_matrix();
  std::printf("=== ALL 12 ADVERSARIAL OPTICAL SCENARIOS (INCL. 64/64 BLIND + VA-LCD + 1,500 H0) PASSED 100%% ===\n");
  return 0;
}
