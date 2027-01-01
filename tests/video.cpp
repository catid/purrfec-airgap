// Exercise the private receiver paths without exporting test entry points.
#include "../src/airgap_continuous.cpp"
#include <airgap/airgap.hpp>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace airgap::internal;
#define CHECK(c)                                                                                   \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      std::fprintf(stderr, "%d %s\n", __LINE__, #c);                                               \
      std::abort();                                                                                \
    }                                                                                              \
  } while (0)

static void continuation() {
  UnitSlotI16 ring[4]{};
  auto &s = get_ring_slot_i16(ring, 0, 10);
  s.obs_count = 1;
  s.capture = UINT32_MAX;
  s.llr[0] = 42;
  expire_slots(ring, 0);
  CHECK(s.fseq == 10 && s.llr[0] == 42);
  CHECK(!stale_descriptor(true, s.decoded));
  CHECK(stale_descriptor(true, 1));
  expire_slots(ring, 1);
  CHECK(get_ring_slot_i16(ring, 0, 10).obs_count == 0);
  int8_t empty[224]{}, output[224]{};
  CHECK(!read_combined(empty, output));
}

static void cyclic_slots() {
  UnitSlotI16 coarse[4]{};
  UnitSlotI8 fine[2]{};
  for (uint32_t frame = 0; frame < 8193; ++frame) {
    expire_slots(coarse, frame);
    expire_slots(fine, frame);
    if (frame % 4096 == 0) {
      CHECK(!find_decoded_slot_i16(coarse, 0, 0) && !find_decoded_s2_slot(fine, 0, 0));
      auto &x = get_ring_slot_i16(coarse, 0, 0);
      auto &y = get_s2_ring_slot(fine, 0, 0);
      CHECK(!x.decoded && !y.decoded);
      x.decoded = y.decoded = 1;
      x.capture = y.capture = frame;
    } else if (frame % 4096 == 1) {
      CHECK(find_decoded_slot_i16(coarse, 0, 0) && find_decoded_s2_slot(fine, 0, 0));
    }
  }
}

static void straddling_tile() {
  ScanSplit split{4095, 0, 32.f, true};
  static ContinuousPersistent ps{};
  ps.H[0] = ps.H[4] = ps.H[8] = 1;
  uint8_t side[224]{};
  uint32_t epoch = 17;
  split.y = 1;
  CHECK(split_word(ps, 0, split, side, epoch) == 224 && epoch == 0);
  split.y = 63;
  CHECK(split_word(ps, 0, split, side, epoch) == 0 && epoch == 4095);
  split.y = 32;
  auto below = split_word(ps, 0, split, side, epoch);
  CHECK(below && below < 224 && epoch == 4095);
  CHECK(fine_epoch(split, 0) == 4095);
  CHECK(fine_epoch(split, 224) == 0);
  std::swap(split.top, split.bottom);
  CHECK(fine_epoch(split, 0) == 0 && fine_epoch(split, 224) == 4095);
}

static void clipped_taps() {
  static ContinuousTransientHdr tr{};
  static ContinuousPersistent ps{};
  ps.H[0] = ps.H[4] = ps.H[8] = 1;
  ps.H[2] = -22;
  ps.est_px_per_tile = 64;
  int8_t m[672];
  std::memset(m, 9, sizeof(m));
  uint16_t lin[72 * 72]{};
  integrate_fine(lin, 72, 72, tr, ps, 0, m);
  for (auto x : m)
    CHECK(x == 0);
}

static void formats() {
  const int w = 1664, h = 960;
  auto sc = airgap::sender_config();
  auto rc = airgap::receiver_config();
  alignas(8) uint8_t payload[512] = {9, 1, 6};
  std::vector<uint8_t> a(airgap::sender_workspace_bytes(sc, sizeof(payload)).value + 64);
  std::vector<uint8_t> b(airgap::receiver_workspace_bytes(rc).value + 64);
  auto arena = [](auto &v) { return std::span(v).subspan((-uintptr_t(v.data())) & 63); };
  airgap::SenderView tx;
  airgap::ReceiverView rx;
  auto sender_slot = [](void *p) { return reinterpret_cast<airgap_sender_t **>(p); };
  alignas(8) char name[16] = "sample";
  CHECK(airgap_sender_init(&sc, payload, sizeof(payload), name, arena(a).data(), arena(a).size(),
                           sender_slot(payload)) == AIRGAP_ERR_INVALID_ARG);
  CHECK(airgap_sender_init(&sc, payload, sizeof(payload), name, arena(a).data(), arena(a).size(),
                           sender_slot(name)) == AIRGAP_ERR_INVALID_ARG);
  CHECK(payload[0] == 9 && !std::strcmp(name, "sample"));
  CHECK(airgap_receiver_init(&rc, arena(b).data(), arena(b).size(),
                             reinterpret_cast<airgap_receiver_t **>(&rc)) ==
        AIRGAP_ERR_INVALID_ARG);
  CHECK(tx.init(sc, payload, "sample", arena(a)) == AIRGAP_OK);
  CHECK(rx.init(rc, arena(b)) == AIRGAP_OK);
  std::vector<uint8_t> ref(w * h);
  CHECK(tx.render_frame(0, airgap::canvas(0, ref, w)) == AIRGAP_OK);
  // An adjacent registered capture without a descriptor keeps its half.
  // Losing registration invalidates that half and retains the guard.
  auto *raw = rx.raw();
  auto &ps = *reinterpret_cast<ContinuousPersistent *>(raw->cont_persistent);
  raw->fountain_initialized = true;
  reset_continuous_receiver(raw);
  CHECK(ps.require_descriptor && !ps.prev_cam_w);
  ps.bootfar_ring[0].valid_mask = 1;
  ps.bootfar_ring[0].capture = raw->diag.frames_ingested;
  finish_optical_capture(raw, ps, true, false);
  CHECK(ps.require_descriptor && ps.bootfar_ring[0].valid_mask == 1);
  expire_observations(ps, raw->diag.frames_ingested + 1);
  CHECK(ps.bootfar_ring[0].valid_mask == 1);
  std::vector<uint8_t> blank(w * h, 255);
  auto empty = airgap::image(0, blank.data(), w, h, w);
  CHECK(rx.push_frame(empty, nullptr) == AIRGAP_NEED_MORE);
  CHECK(ps.require_descriptor && !ps.bootfar_ring[0].valid_mask && raw->unique_blocks == 0);
  CHECK(airgap_receiver_copy_payload(raw, payload, sizeof(payload),
                                     reinterpret_cast<size_t *>(payload)) ==
        AIRGAP_ERR_INVALID_ARG);
  CHECK(payload[0] == 9);
  CHECK(rx.reset() == AIRGAP_OK && !ps.require_descriptor);
  uint32_t units = 0;
  for (uint32_t f = 0; f <= 7; ++f) {
    unsigned channels = f == 0 || f >= 5 ? 1 : (f <= 2 ? 3 : 4);
    size_t pitch = w * channels + 3;
    std::vector<uint8_t> dst(pitch * h - 3), u, v;
    auto t = airgap::canvas(f, dst, pitch);
    if (f >= 5) {
      t.uv_stride_bytes = f == 7 ? w / 2 : w;
      t.uv_bytes = t.uv_stride_bytes * h / 2;
      u.resize(t.uv_bytes);
      t.uv_data = u.data();
      if (f == 7) {
        v.resize(u.size());
        t.v_stride_bytes = w / 2;
        t.v_data = v.data();
        t.v_bytes = v.size();
      }
    }
    --t.data_bytes;
    CHECK(tx.render_frame(0, t) == AIRGAP_ERR_BUFFER_TOO_SMALL);
    ++t.data_bytes;
    CHECK(tx.render_frame(0, t) == AIRGAP_OK);
    for (auto x : u)
      CHECK(x == 128);
    for (auto x : v)
      CHECK(x == 128);
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x)
        for (unsigned c = 0; c < channels; ++c)
          CHECK(dst[y * pitch + x * channels + c] == (c == 3 ? 255 : ref[y * w + x]));
    airgap_image_t image{
        f, w, h, 0, dst.data(), pitch, t.uv_data, t.uv_stride_bytes, t.v_data, t.v_stride_bytes};
    airgap_frame_meta_t gap{0, AIRGAP_FRAME_DISCONTINUITY, 0};
    airgap_frame_stats_t stats{};
    CHECK(rx.reset() == AIRGAP_OK);
    CHECK(rx.push_frame(image, &stats, &gap) >= 0);
    if (!f)
      units = stats.units_decoded_this_frame;
    CHECK(units && stats.units_decoded_this_frame == units);
  }
}

int main() {
  continuation();
  cyclic_slots();
  straddling_tile();
  clipped_taps();
  formats();
}
