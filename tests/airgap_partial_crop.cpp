// Partial-crop close-up & panning regression suite (AIRGAP_1.0).
// Replays the bundled demo photo through the public API under 768x768 15.9% partial views.
// Pass the path to web/secret-photo.jpg as the first argument.
#include "airgap/airgap.hpp"
#include "../src/airgap_inner_fec.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <vector>

#define CHECK(cond) do { if (!(cond)) { \
  std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
  std::exit(1); \
} } while (0)

namespace {
using Bytes = std::vector<uint8_t>;
constexpr int W = AIRGAP_DEFAULT_WIDTH, H = AIRGAP_DEFAULT_HEIGHT, N = 768;

struct Arena {
  Bytes storage;
  explicit Arena(size_t n) : storage(n + 63) {}
  std::span<uint8_t> span() {
    auto addr = reinterpret_cast<uintptr_t>(storage.data());
    return {storage.data() + ((-addr) & 63u), storage.size() - 63};
  }
};

void check_frame_zero() {
  using namespace airgap::inner;
  Bytes seen(1708);
  const unsigned count[] = {0, 195, 780, 18, 3}; // no S0 on q=0
  for (unsigned shell = 0; shell < 5; ++shell) {
    for (unsigned u = 0; u < count[shell]; ++u) {
      auto kind = classify_unit(0, shell, u);
      if (is_bootstrap_kind(kind)) continue;
      unsigned pid = alloc_slice_pid0(0, shell, u, 1);
      unsigned n = kind == UnitKind::Data16B_H16 ? 2 : 1;
      for (unsigned i = pid; i < pid + n; ++i) {
        CHECK(i < seen.size() && seen[i] == 0);
        seen[i] = 1;
      }
    }
  }
  CHECK(std::count(seen.begin(), seen.end(), 1) == 1708);
}

// Camera pixel centres -> sender pixels. A slight rotation clips two tiles
// from an 8x8 crop. Calibrate contrast using the decoded black/white rings.
void capture(const Bytes &src, Bytes &out, int left, int top) {
  const double c = std::cos(0.03) * 64 / 83.5, s = std::sin(0.03) * 64 / 83.5;
  for (int i = 0; i < N * N; ++i) {
    double x = left + c * (i % N) - s * (i / N);
    double y = top + c * (i / N) + s * (i % N);
    int u = int(x), v = int(y);
    double z = 0;
    if (x >= 0 && y >= 0 && u < W - 1 && v < H - 1) {
      const auto *p = src.data() + u + v * W;
      x -= u;
      y -= v;
      z = (p[0] * (1-x) + p[1] * x) * (1-y) + (p[W] * (1-x) + p[W+1] * x) * y;
    }
    out[i] = uint8_t(std::clamp(int(-33 + 263 * z / 255 + 0.5), 0, 255));
  }
}

void blur(Bytes &out) {
  const Bytes src = out;
  for (int y = 1; y < N - 1; ++y) {
    for (int x = 1; x < N - 1; ++x) {
      int sum = 0;
      for (int dy : {-N, 0, N})
        for (int dx : {-1, 0, 1}) sum += src[y*N+x+dy+dx];
      out[y*N+x] = uint8_t(sum / 9);
    }
  }
}
} // namespace

int main(int argc, char **argv) {
  CHECK(argc == 2);
  check_frame_zero();
  Bytes payload(59437), src(W * H), out(N * N);
  FILE *fp = std::fopen(argv[1], "rb");
  CHECK(fp && std::fread(payload.data(), 1, payload.size(), fp) == payload.size());
  CHECK(std::fgetc(fp) == EOF);
  std::fclose(fp);
  airgap_sender_config_t cfg;
  airgap_sender_config_init(&cfg);
  auto rcfg = airgap::receiver_config(cfg);
  size_t sw, rw;
  CHECK(airgap_sender_workspace_size(&cfg, payload.size(), &sw) == AIRGAP_OK);
  CHECK(airgap_receiver_workspace_size(&rcfg, &rw) == AIRGAP_OK);
  Arena sb(sw), rb(rw);
  airgap::SenderView sender;
  airgap::ReceiverView rx;
  CHECK(sender.init(cfg, payload, "secretphoto.jpg", sb.span()) == AIRGAP_OK);
  CHECK(rx.init(airgap::receiver_config(cfg), rb.span()) == AIRGAP_OK);
  airgap_manifest_t man{};
  CHECK(sender.manifest(man) == AIRGAP_OK && man.block_bytes == 8 && man.total_blocks == 7438);

  constexpr int width = 1280, height = 720;
  Bytes camera(width * height);
  CHECK(sender.render_frame(0, airgap::canvas(AIRGAP_PIXFMT_GRAY8, src, W)) == AIRGAP_OK);
  const double c = std::cos(0.02) * 64 / 48, s = std::sin(0.02) * 64 / 48;
  // This pose at x=820 produced a warped 24-hub coarse fit (2.96 px RMS).
  // The finer search must run in the same capture, before tracking can help.
  for (int centerX : {780, 820}) {
    constexpr int centerY = 456;
    for (int i = 0; i < width * height; ++i) {
      const int dx = i % width - width / 2, dy = i / width - height / 2;
      const double x = centerX + c * dx - s * dy, y = centerY + s * dx + c * dy;
      camera[i] = 24;
      if (x < 0 || y < 0 || x >= W - 1 || y >= H - 1) continue;
      const auto *p = src.data() + int(x) + W * int(y);
      const double u = x - int(x), v = y - int(y);
      const double z = (p[0] * (1-u) + p[1] * u) * (1-v) + (p[W] * (1-u) + p[W+1] * u) * v;
      camera[i] = uint8_t(std::max(0, int(-22 + 242 * z / 255 + 0.5)));
    }
    CHECK(rx.reset() == AIRGAP_OK);
    airgap_frame_stats_t st{};
    airgap_receiver_diagnostics_t d{};
    CHECK(rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, camera.data(), width, height, width), &st) == AIRGAP_NEED_MORE);
    CHECK(rx.diagnostics(d) == AIRGAP_OK);
    std::printf("coarse x=%d hubs=%u rms=%.3f blocks=%u\n", centerX, st.anchors_detected,
                d.reproj_rms_px, st.unique_blocks_collected);
    CHECK(st.anchors_detected >= 80 && d.reproj_rms_px < 0.5);
    CHECK(st.unique_blocks_collected > 1300);
  }

  enum class View { Sweep, Blurred, Held, Pan, RapidPan };
  auto run = [&](const char *name, View view, int limit, int lower_x = 0, int lower_y = 0) {
    const bool live = view == View::Held || view == View::Pan || view == View::RapidPan;
    CHECK(rx.reset() == AIRGAP_OK);
    airgap_frame_stats_t st{};
    airgap_receiver_diagnostics_t d{};
    double ms = 0;
    unsigned s0_frames = 0, rejected = 0;
    for (int i = 0; i < limit; ++i) {
      unsigned q = live ? i : 0;
      if (i == 0 || live) CHECK(sender.render_frame(q, airgap::canvas(AIRGAP_PIXFMT_GRAY8, src, W)) == AIRGAP_OK);
      int left = 1140, top = -80;
      if (view == View::Sweep) {
        // Ten stops across the top, reverse along the bottom, return to the starting view.
        if (i < 10) left -= 128 * i;
        else if (i < 20) {
          left = lower_x - 128 * (19 - i);
          top = lower_y;
        }
      }
      if (view == View::Pan) left -= 4 * (4 - std::abs(i % 8 - 4));
      if (view == View::RapidPan) left -= 128 * (9 - std::abs(i % 18 - 9));
      if (view != View::Blurred || i == 0) {
        capture(src, out, left, top);
        if (view == View::Blurred) blur(out);
      }
      auto start = std::chrono::steady_clock::now();
      auto ret = rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, out.data(), N, N, N), &st);
      ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
      CHECK(ret == AIRGAP_NEED_MORE || ret == AIRGAP_COMPLETE);
      CHECK(rx.diagnostics(d) == AIRGAP_OK);
      rejected += st.units_mac_rejected;
      CHECK(d.level_rejected_total[0] == rejected);
      if (d.level_decoded_frame[2]) ++s0_frames;
      if (std::getenv("TRACE"))
        std::printf("%s %u a%u t%u mask%u %u%u%u %.2fpx rms%.3f %.0f..%.0f q%u/%u/%u d%d u%u/%u r%u S0%.2f sn%.1f dec %u %u %u %u %u\n",
          name, q, st.anchors_detected, st.tiles_visible, d.corner_mask, d.hdr_top_ok, d.hdr_mid_ok, d.hdr_bot_ok,
          st.measured_px_per_tile, d.reproj_rms_px, d.stair_min_dn, d.stair_max_dn, d.hdr_phase0_fseq,
          d.hdr_phase1_fseq, d.hdr_phases_valid, d.fseq_delta, st.unique_blocks_collected, st.blocks_needed,
          st.units_mac_rejected, d.level_snr_db[2], st.mean_pilot_snr_db, d.level_decoded_frame[0],
          d.level_decoded_frame[1], d.level_decoded_frame[2], d.level_decoded_frame[3], d.level_decoded_frame[4]);
      CHECK(st.blocks_needed == 7438);
      if (!live) CHECK(!st.transfer_complete && st.unique_blocks_collected <= 1708);
      if (i == 0 || view == View::Held || view == View::Pan) {
        CHECK(st.anchors_detected == 16 && st.tiles_visible == 62 && d.tiles_cropped == 328);
        CHECK(d.corner_mask == 546 && d.hdr_top_ok && d.hdr_mid_ok && !d.hdr_bot_ok);
        CHECK(std::abs(st.measured_px_per_tile - 83.5) < 0.5);
        CHECK(d.stair_min_dn == 30 && d.stair_max_dn == 225);
      }
      if (view == View::Held || view == View::Pan) {
        CHECK(d.fseq_delta == (i ? 1 : 0));
        CHECK(d.hdr_phases_valid == 1u << (q & 1u));
        CHECK(((q & 1u) ? d.hdr_phase1_fseq : d.hdr_phase0_fseq) == q);
        if (q % 3 == 0) CHECK(d.level_decoded_frame[2] == 0 && d.level_snr_db[2] == 0);
        else CHECK(d.level_decoded_frame[2] > 0 && d.level_snr_db[1] == 0);
      }
      if (view == View::RapidPan && q == 4 && st.units_decoded_this_frame) {
        // A bootstrap may correct a bad collar epoch during fast movement.
        CHECK((d.hdr_phases_valid & 1u) && d.hdr_phase0_fseq == q);
      }
      if (ret == AIRGAP_COMPLETE) break;
    }
    std::printf("%s frames=%u locked=%u blocks=%u rejected=%u S0frames=%u S0dB=%.2f ms/capture=%.3f totals",
                name, d.frames_ingested, d.frames_locked, st.unique_blocks_collected, rejected, s0_frames,
                d.level_snr_db[2], ms / d.frames_ingested);
    for (int j = 0; j < 5; ++j) std::printf(" %u", d.level_decoded_total[j]);
    std::printf(" rejects");
    for (int j = 1; j <= 5; ++j) std::printf(" %u", d.level_rejected_total[j]);
    std::puts("");
    CHECK(rejected == std::accumulate(d.level_rejected_total + 1, d.level_rejected_total + 6, 0u));
    if (live) {
      CHECK(s0_frames && st.unique_blocks_collected >= st.blocks_needed);
      Bytes rec(payload.size());
      size_t n = 0;
      CHECK(st.transfer_complete && rx.copy_payload(rec, n) == AIRGAP_OK);
      CHECK(n == payload.size() && rec == payload);
    }
    if (!live) {
      CHECK(!s0_frames && !st.units_decoded_this_frame && !d.fseq_delta);
      CHECK(d.hdr_phases_valid == 1 && !d.hdr_phase0_fseq && !d.level_snr_db[2]);
      if (view == View::Sweep) CHECK(st.unique_blocks_collected > 1600);
      else CHECK(rejected == 108 && d.level_rejected_total[2] == 12 && d.level_rejected_total[5] == 96);
      // A fresh lock with new decodes followed by a blank must clear frame-local data.
      CHECK(rx.reset() == AIRGAP_OK);
      CHECK(rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, out.data(), N, N, N), &st) == AIRGAP_NEED_MORE);
      CHECK(st.units_decoded_this_frame > 0 && rx.diagnostics(d) == AIRGAP_OK);
      rejected = d.level_rejected_total[0];
      std::fill(out.begin(), out.end(), 128);
      CHECK(rx.push_frame(airgap::image(AIRGAP_PIXFMT_GRAY8, out.data(), N, N, N), &st) == AIRGAP_NEED_MORE);
      CHECK(rx.diagnostics(d) == AIRGAP_OK && !d.lock_mode && !d.hdr_phases_valid);
      CHECK(d.level_rejected_total[0] == rejected && d.level_decoded_total[4] > 0);
      CHECK(std::all_of(d.level_decoded_frame, d.level_decoded_frame + 6, [](auto n) { return !n; }));
    }
  };
  // Sweeps differ only in where the camera stops along the lower edge.
  run("static", View::Sweep, 22, 1159, 439);
  run("coverage", View::Sweep, 22, 1140, 435);
  run("timing-outlier", View::Sweep, 22, 1130, 438);
  run("blurred", View::Blurred, 12);
  run("held", View::Held, 50);
  run("pan", View::Pan, 50);
  run("rapid", View::RapidPan, 50);
}
