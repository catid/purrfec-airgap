// SPDX-License-Identifier: BSD-3-Clause
// Private to airgap_continuous.cpp. 1..3 isolate the experiments, 4 enables all.
#ifndef AIRGAP_VIDEO_MODE
#define AIRGAP_VIDEO_MODE 4
#endif
static_assert(AIRGAP_VIDEO_MODE >= 0 && AIRGAP_VIDEO_MODE <= 4);
constexpr bool kVideoCombine = AIRGAP_VIDEO_MODE == 1 || AIRGAP_VIDEO_MODE == 4;
constexpr bool kVideoTear = AIRGAP_VIDEO_MODE == 2 || AIRGAP_VIDEO_MODE == 4;
constexpr bool kVideoFocus = AIRGAP_VIDEO_MODE == 3 || AIRGAP_VIDEO_MODE == 4;
constexpr bool kVideoAdaptive = AIRGAP_VIDEO_MODE == 4;

// Chase combining. The Wiener sum is already Q4 for the coarse modes.
// Fine modes store six ticks per unit LLR. Apply a fixed 15/32 reliability
// discount for interpolation and demosaicing (16/6 * 15/32 = 5/4). No symbol controls another's
// scale.
constexpr int8_t soft_knee(int v) noexcept {
  const int a = v < 0 ? -v : v;
  const int b = a <= 96 ? a : 96 + (31 * (a - 96) + (a - 65) / 2) / (a - 65);
  return static_cast<int8_t>(v < 0 ? -b : b);
}

template <class T> static bool read_combined(const T *src, int8_t *dst) noexcept {
  unsigned magnitude = 0;
  for (unsigned i = 0; i < 224; ++i) {
    int v = src[i];
    magnitude += std::abs(v);
    if constexpr (sizeof(T) == 1)
      v = v * 5 / 4;
    dst[i] = soft_knee(v);
  }
  return magnitude >= (sizeof(T) == 1 ? 1u : 64u);
}

// Sweep before any cancellation or decoded-slot lookup. A capture stamp
// belongs to the observation, so cache hits cannot extend its lifetime.
template <class Slot, size_t N>
static void expire_slots(Slot (&ring)[N], uint32_t capture) noexcept {
  for (auto &s : ring) {
    if (s.fseq == UINT32_MAX)
      continue;
    if (capture - s.capture > (s.decoded ? 8u : 1u))
      s.fseq = UINT32_MAX;
  }
}

static void expire_observations(ContinuousPersistent &ps, uint32_t capture) noexcept {
  expire_slots(ps.sm1_ring, capture);
  expire_slots(ps.far_ring, capture);
  expire_slots(ps.s0_ring, capture);
  expire_slots(ps.s1_ring, capture);
  expire_slots(ps.s2_ring, capture);
  for (auto &half : ps.bootfar_ring)
    if (capture - half.capture > 8u)
      half.valid_mask = 0;
}

static bool stale_descriptor(bool distant, unsigned decoded_hits) noexcept {
  return distant && decoded_hits != 0;
}

struct ScanSplit {
  uint32_t top, bottom;
  float y;
  bool valid;
};

static uint32_t fine_epoch(const ScanSplit &split, unsigned below) noexcept {
  return below == 224 ? split.bottom : split.top;
}

// Use the *unsmoothed* signed H8 scores. A uniform optical blend has
// no spatially separated populations. Keep the normal three-tap fit there.
static ScanSplit find_split(const ContinuousTransientHdr &tr, unsigned count, unsigned dom,
                            float pitch) noexcept {
  ScanSplit best{};
  unsigned support = 0;
  for (unsigned prev = 0; prev < 2; ++prev) {
    const unsigned a = (dom - prev) & 4095u, b = (a + 1u) & 4095u;
    float last = -1e6f, first = 1e6f;
    unsigned na = 0, nb = 0, mixed = 0;
    for (unsigned i = 0; i < count; ++i) {
      const IndexedHub &hub = tr.idx_nodes[i];
      if (hub.glare_bad)
        continue;
      const unsigned j = hub.v * kHubsX + hub.u;
      const float x = tr.hub_P8[i][a & 7u] * kLatticeTables.epoch_hub_signs[a >> 3][j];
      const float z = tr.hub_P8[i][b & 7u] * kLatticeTables.epoch_hub_signs[b >> 3][j];
      if (x > 0.45f && x > z + 0.4f) {
        last = std::max(last, hub.cy);
        ++na;
      } else if (z > 0.45f && z > x + 0.4f) {
        first = std::min(first, hub.cy);
        ++nb;
      } else
        ++mixed;
    }
    if (na < 3 || nb < 3 || na + nb <= support || mixed * 3 > na + nb || last > first ||
        first - last > 4.5f * pitch)
      continue;
    support = na + nb;
    best = {a, b, (last + first) * 0.5f, true};
  }
  return best;
}

static inline float tile_sensor_y(const ContinuousPersistent &ps, unsigned t, float x,
                                  float y) noexcept {
  float u, v;
  project_disp_mesh(ps.H, ps.hub_res_dx, ps.hub_res_dy, (t % kTilesX) * 64.f + x,
                    (t / kTilesX) * 64.f + y, u, v);
  return v;
}

// Only the 224 sampled sites decide the epoch. A tile corner may be
// on the other side of the tear even when the entire word is intact.
static unsigned split_word(const ContinuousPersistent &ps, unsigned tidx, const ScanSplit &split,
                           uint8_t *side, uint32_t &epoch) noexcept {
  const unsigned ty = tidx / kTilesX;
  const unsigned qy = ty < 14 ? ty & 1u : 1u, qx = tidx & 1u;
  unsigned below = 0;
  for (unsigned i = 0; i < 224; ++i) {
    const float x = 8 * kLatticeTables.data_cell_cx[qy][qx][i / 4] + 4 * (i & 1u) + 2;
    const float y = 8 * kLatticeTables.data_cell_cy[qy][qx][i / 4] + 2 * (i & 2u) + 2;
    side[i] = tile_sensor_y(ps, tidx, x, y) >= split.y;
    below += side[i];
  }
  if (below == 0 || below == 224)
    epoch = fine_epoch(split, below);
  return below;
}

// Adjacent epochs use orthogonal axial modes. Estimate the change point
// between the two hub rows by maximizing correct-side detail energy.
static void route_split(ScanSplit &split, ContinuousTransientHdr &tr,
                        const ContinuousPersistent &ps, const ContinuousPhase2Scratch &p2,
                        bool fine) noexcept {
  const float pitch = ps.est_px_per_tile;
  if (fine) {
    int bins[64] = {};
    for (unsigned t = 0; t < kNumTiles; ++t) {
      if (!tr.tile_vis[t] || std::abs(tile_sensor_y(ps, t, 32, 32) - split.y) > 2.5f * pitch)
        continue;
      const unsigned qy = t / kTilesX >= 14 ? 1 : (t / kTilesX) & 1u;
      const unsigned qx = t & 1u;
      const int8_t *m = p2.tile_m16_q7 + 672u * t;
      for (unsigned i = 0; i < 224; ++i) {
        const float x = 8 * kLatticeTables.data_cell_cx[qy][qx][i / 4] + 4 * (i & 1u) + 2;
        const float y = 8 * kLatticeTables.data_cell_cy[qy][qx][i / 4] + 2 * (i & 2u) + 2;
        const float d = (tile_sensor_y(ps, t, x, y) - split.y) * (16.f / pitch);
        if (d >= -32 && d < 32) {
          const int diff =
              std::abs(m[3 * i + (split.top & 1u)]) - std::abs(m[3 * i + (split.bottom & 1u)]);
          bins[std::clamp(static_cast<int>(d + 32), 0, 63)] += std::clamp(diff, -20, 20);
        }
      }
    }
    int sum = 0, peak = 0, cut = 32;
    for (int i = 0; i < 64; ++i) {
      sum += bins[i];
      if (sum > peak) {
        peak = sum;
        cut = i + 1;
      }
    }
    if (peak <= 512 || peak - sum <= 512 || cut <= 6 || cut >= 58) {
      split.valid = false;
      return;
    }
    split.y += (cut - 32) * (pitch / 16.f);
  }
  for (unsigned t = 0; t < kNumTiles; ++t) {
    if (!tr.tile_vis[t])
      continue;
    const float d = tile_sensor_y(ps, t, 32, 32) - split.y;
    const uint32_t q = d < 0 ? split.top : split.bottom;
    tr.tile_qmain[t] = q;
    tr.tile_qalt[t] = q;
    // Do not mix epochs in a coarse word. Erase a straddling
    // quadrant here. The fine path below can split it spatially.
    bool crossing = false;
    for (unsigned corner = 0; corner < 4; ++corner) {
      const float y = tile_sensor_y(ps, t, 2 + 60 * (corner & 1u), 2 + 30 * (corner & 2u));
      crossing |= (y < split.y) != (d < 0);
    }
    tr.tile_wmain[t] = crossing ? 0.f : 1.f;
    tr.tile_walt[t] = tr.tile_wprev[t] = 0;
  }
}

// Disk line spread integrated between -1 and +1 display pixels.
// At frequency 1/4 cycles/pixel the first two J1 zeros correspond to
// radii 2.44 and 4.47. For the diagonal they are 1.72 and 3.16.
// The normalized step response at radius R is
// 2/pi * (asin(1/R) + sqrt(1-1/R^2)/R). This is an equivalent blur
// estimate, not an identification of the lens PSF.
static unsigned focus_mask(const uint16_t *lin, unsigned w, unsigned h,
                           const ContinuousTransientHdr &tr, unsigned count,
                           const ContinuousPersistent &ps) noexcept {
  float edge = 0, contrast = 0;
  unsigned samples = 0;
  for (unsigned i = 0; i < count && samples < 48; ++i) {
    const IndexedHub &hub = tr.idx_nodes[i];
    if (hub.glare_bad || hub.l_white - hub.l_black < 0.25f)
      continue;
    for (int k = 0; k < 4; ++k) {
      float z[2];
      bool ok = true;
      for (int j = 0; j < 2; ++j) {
        const float r = (k & 2 ? -1.f : 1.f) * (4 + 2 * j);
        float u, v;
        project_disp_mesh(ps.H, ps.hub_res_dx, ps.hub_res_dy, 64 + 128 * hub.u + (k & 1 ? r : 0),
                          64 + 128 * hub.v + (k & 1 ? 0 : r), u, v);
        if (!(u >= 1 && v >= 1 && u < w - 2.f && v < h - 2.f)) {
          ok = false;
          break;
        }
        z[j] = bilerp_q12_norm(lin, w, h, u, v);
      }
      if (ok) {
        edge += z[1] - z[0];
        contrast += hub.l_white - hub.l_black;
        ++samples;
      }
    }
  }
  if (samples < 12)
    return 0;
  const float e = 0.96f * edge / contrast;
  if (e < 0)
    return 3u;
  return (e > 0.28f && e < 0.51f ? 1u : 0u) | (e > 0.39f && e < 0.69f ? 2u : 0u);
}

// Require corroboration in the local Haar bands. Preserve strong detail,
// especially in a partially focused scene or with asymmetric motion blur.
static unsigned weak_modes(const int8_t *m, unsigned parity, unsigned mask) noexcept {
  int axial = 0, unused = 0, diagonal = 0;
  for (unsigned i = 0; i < 224; ++i) {
    axial += std::abs(m[3 * i + parity]);
    unused += std::abs(m[3 * i + 1 - parity]);
    diagonal += std::abs(m[3 * i + 2]);
  }
  if (axial > unused + 224 * 3)
    mask &= ~1u;
  if (diagonal > 224 * 4)
    mask &= ~2u;
  return mask;
}

// Estimate coarse-to-fine leakage by a regularized least-squares projection.
// For an axial Haar difference a symmetric blur introduces a term proportional
// to the difference between the two neighbouring quadrant means. Use the
// actual neighbourhood, skipping missing data and crossing no tile borders.
static void cancel_leakage(const int8_t *dc, const int8_t *m, unsigned t, unsigned parity,
                           int8_t *corrected) noexcept {
  int8_t map[18 * 18] = {};
  bool present[18 * 18] = {};
  unsigned index[224];
  const unsigned qx = t & 1u, ty = t / kTilesX, qy = ty < 14 ? ty & 1u : 1u;
  for (unsigned i = 0; i < 224; ++i) {
    const unsigned x = 2 * kLatticeTables.data_cell_cx[qy][qx][i / 4] + (i & 1u) + 1;
    const unsigned y = 2 * kLatticeTables.data_cell_cy[qy][qx][i / 4] + ((i >> 1) & 1u) + 1;
    index[i] = y * 18 + x;
    map[index[i]] = dc[i];
    present[index[i]] = true;
  }
  const unsigned step = parity ? 1 : 18;
  int xy = 0, xx = 12000;
  int diff[224];
  for (unsigned i = 0; i < 224; ++i) {
    const unsigned p = index[i];
    const int lo = map[p - step], hi = map[p + step];
    const int x = (present[p - step] ? lo : dc[i]) - (present[p + step] ? hi : dc[i]);
    diff[i] = x;
    xx += x * x;
    xy += x * m[3 * i + parity];
  }
  const int gain = std::clamp((xy * 256) / xx, -144, 144);
  for (unsigned i = 0; i < 224; ++i) {
    if (!(m[3 * i] || m[3 * i + 1] || m[3 * i + 2])) {
      corrected[i] = 0;
      continue;
    }
    const int z = m[3 * i + parity];
    corrected[i] = static_cast<int8_t>(std::clamp(z - ((gain * diff[i] + 128) >> 8), -127, 127));
  }
}

// On noisy close-ups integrate four displaced looks inside each projected
// 2x2 display cell. Keep the original erasures for clipped highlights.
static void integrate_fine(const uint16_t *lin, unsigned w, unsigned h,
                           const ContinuousTransientHdr &tr, const ContinuousPersistent &ps,
                           unsigned t, int8_t *m,
                           const airgap::kernels::KernelTable *kt = nullptr) noexcept {
  const auto *kernels = (kt != nullptr) ? kt : &airgap::kernels::table_scalar();
  const unsigned tx_tile = t % kTilesX, ty_tile = t / kTilesX;
  const unsigned qx = t & 1u, qy = ty_tile < 14u ? (ty_tile & 1u) : 1u;
  const float amp = std::max(0.02f, 0.5f * (tr.tile_lwhite[t] - tr.tile_lblack[t]));
  const float delta = std::min(1.f, ps.est_px_per_tile * (0.44f / 64));

  // Every sample in tile t lies inside [64*tx+1, 64*tx+63] x [64*ty+1, 64*ty+63],
  // which maps strictly into one tile-invariant hub residual cell (u0, v0).
  const float max_fu = static_cast<float>(kHubsX - 1u) - 1e-4f;
  const float max_fv = static_cast<float>(kHubsY - 1u) - 1e-4f;
  const float c_fu = std::clamp((static_cast<float>(64u * tx_tile + 32u) - 64.0f) * (1.0f / 128.0f), 0.0f, max_fu);
  const float c_fv = std::clamp((static_cast<float>(64u * ty_tile + 32u) - 64.0f) * (1.0f / 128.0f), 0.0f, max_fv);
  const uint32_t u0 = static_cast<uint32_t>(c_fu);
  const uint32_t v0 = static_cast<uint32_t>(c_fv);
  const uint32_t i00 = v0 * kHubsX + u0;
  const float dx00 = ps.hub_res_dx[i00],          dx10 = ps.hub_res_dx[i00 + 1u];
  const float dx01 = ps.hub_res_dx[i00 + kHubsX], dx11 = ps.hub_res_dx[i00 + kHubsX + 1u];
  const float dy00 = ps.hub_res_dy[i00],          dy10 = ps.hub_res_dy[i00 + 1u];
  const float dy01 = ps.hub_res_dy[i00 + kHubsX], dy11 = ps.hub_res_dy[i00 + kHubsX + 1u];
  const float u0_f = static_cast<float>(u0);
  const float v0_f = static_cast<float>(v0);

  for (unsigned i = 0; i < 224; ++i) {
    if (!(m[3 * i] || m[3 * i + 1] || m[3 * i + 2]))
      continue;
    const float x =
        64 * tx_tile + 8 * kLatticeTables.data_cell_cx[qy][qx][i / 4] + 4 * (i & 1u) + 1;
    const float y = 64 * ty_tile + 8 * kLatticeTables.data_cell_cy[qy][qx][i / 4] + 2 * (i & 2u) + 1;

    const float raw_fu0 = (x - 64.0f) * (1.0f / 128.0f);
    const float raw_fu1 = ((x + 2.0f) - 64.0f) * (1.0f / 128.0f);
    const float raw_fv0 = (y - 64.0f) * (1.0f / 128.0f);
    const float raw_fv1 = ((y + 2.0f) - 64.0f) * (1.0f / 128.0f);
    const float tx_m[2] = {
        ((raw_fu0 >= 0.0f) ? ((raw_fu0 <= max_fu) ? raw_fu0 : max_fu) : 0.0f) - u0_f,
        ((raw_fu1 >= 0.0f) ? ((raw_fu1 <= max_fu) ? raw_fu1 : max_fu) : 0.0f) - u0_f,
    };
    const float ty_m[2] = {
        ((raw_fv0 >= 0.0f) ? ((raw_fv0 <= max_fv) ? raw_fv0 : max_fv) : 0.0f) - v0_f,
        ((raw_fv1 >= 0.0f) ? ((raw_fv1 <= max_fv) ? raw_fv1 : max_fv) : 0.0f) - v0_f,
    };

    float a4[4], b4[4];
    bool valid = true;
    for (unsigned j = 0; j < 4; ++j) {
      const unsigned xi = j & 1u;
      const unsigned yi = (j >> 1u) & 1u;
      float a, b;
      project_disp_raw(ps.H, x + 2.0f * static_cast<float>(xi), y + 2.0f * static_cast<float>(yi), a, b);
      const float mtx = tx_m[xi];
      const float mty = ty_m[yi];
      a += (1.0f - mty) * ((1.0f - mtx) * dx00 + mtx * dx10) +
           mty * ((1.0f - mtx) * dx01 + mtx * dx11);
      b += (1.0f - mty) * ((1.0f - mtx) * dy00 + mtx * dy10) +
           mty * ((1.0f - mtx) * dy01 + mtx * dy11);
      if (!(a >= 1 && b >= 1 && a < w - 2.f && b < h - 2.f)) {
        valid = false;
        break;
      }
      a4[j] = a;
      b4[j] = b;
    }
    if (!valid) {
      m[3 * i] = m[3 * i + 1] = m[3 * i + 2] = 0;
      continue;
    }
    float v[4];
    kernels->fine_tap_batch_2x2_q12(lin, w, h, a4, b4, delta, v);
    auto quantize = [amp](float s) noexcept {
      return static_cast<int8_t>(std::clamp(fast_round_i32(s * (16.f / amp)), -127, 127));
    };
    m[3 * i] = quantize(v[0] + v[1] - v[2] - v[3]);
    m[3 * i + 1] = quantize(v[0] - v[1] + v[2] - v[3]);
    m[3 * i + 2] = quantize(v[0] - v[1] - v[2] + v[3]);
  }
}

static void finish_optical_capture(airgap_receiver_t *receiver, ContinuousPersistent &ps,
                                   bool hold_capture, bool descriptor_conflict) noexcept {
  if (hold_capture) {
    // Discard optical history and uncommitted slices only. Wirehair progress
    // survives. A far-field link can need two captures for a fresh bootstrap.
    BootFarHalfSlot halves[4];
    if (!descriptor_conflict)
      std::memcpy(halves, ps.bootfar_ring, sizeof(halves));
    reset_continuous_receiver(receiver);
    if (!descriptor_conflict)
      std::memcpy(ps.bootfar_ring, halves, sizeof(halves));
  }
  ps.require_descriptor = hold_capture;
}
