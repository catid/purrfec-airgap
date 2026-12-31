// AirGap 1.0 optical wire and Bobcat 1.0 workspace contract.
#include "../src/airgap_inner_fec.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>

#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #expr); \
  std::exit(1); \
} } while (0)

namespace {
using namespace airgap::inner;
using Message = std::array<uint8_t, 21>;
using Soft = std::array<int8_t, 224>;

// LSB-first information bytes 1, 2, ..., info_bytes for B8, Boot142 and H16.
// A round trip alone cannot detect a change to the optical wire.
constexpr uint8_t wire[][28] = {
    {0xae, 0x17, 0x8e, 0x07, 0x82, 0x95, 0xc7, 0x62, 0x64, 0xad, 0x10, 0xa9, 0x79, 0x22,
     0x1e, 0xbf, 0x0c, 0x2d, 0x1e, 0xdd, 0xc0, 0x1d, 0x3b, 0xd8, 0x8f, 0x30, 0xf3, 0x91},
    {0x8e, 0xbe, 0x47, 0x85, 0xf9, 0x48, 0xe8, 0xd5, 0xcc, 0x8c, 0x43, 0x80, 0x16, 0x4d,
     0x02, 0x62, 0x98, 0xf3, 0xb9, 0x8e, 0x66, 0x89, 0x03, 0x3d, 0x1e, 0xf7, 0x30, 0x88},
    {0x84, 0x55, 0x3c, 0x04, 0x41, 0xf3, 0x74, 0xdb, 0x68, 0xec, 0x2f, 0x07, 0x8c, 0xe9,
     0x86, 0x4e, 0x87, 0x79, 0x3e, 0xe3, 0xfe, 0x3b, 0xf0, 0x0a, 0xe1, 0x41, 0x11, 0xdc},
};

struct Verify {
  Message info{};
  unsigned calls = 0;
  bool reject = false;

  static bool check(const uint8_t *msg, uint32_t bits, void *ctx) {
    auto &self = *static_cast<Verify *>(ctx);
    ++self.calls;
    if (bits % 8) CHECK((msg[bits / 8] >> (bits % 8)) == 0);
    return !self.reject && !std::memcmp(msg, self.info.data(), bobcat_packed_bytes(bits));
  }
};

void calibration() {
  int16_t coarse[224]{};
  Soft fine{}, a{}, b{};
  CHECK(!prep_bobcat_llr_q4_i16(coarse, a.data()));
  CHECK(!prep_bobcat_llr_q4_s2(fine.data(), a.data()));
  coarse[0] = INT16_MIN;
  coarse[1] = INT16_MAX;
  fine[0] = INT8_MIN;
  fine[1] = INT8_MAX;
  CHECK(prep_bobcat_llr_q4_i16(coarse, a.data()));
  CHECK(a[0] < 0 && a[1] > 0 && std::find(a.begin(), a.end(), INT8_MIN) == a.end());
  CHECK(prep_bobcat_llr_q4_s2(fine.data(), a.data()));
  fine[0] = -127;
  CHECK(prep_bobcat_llr_q4_s2(fine.data(), b.data()));
  CHECK(a == b && a[0] < 0 && a[1] > 0 && a[0] != INT8_MIN);
}

void profile(unsigned id, uint8_t *arena) {
  const auto spec = kInnerSpecs[id];
  Verify v;
  for (unsigned i = 0; i < spec.info_bytes; ++i) v.info[i] = uint8_t(i + 1);
  uint8_t cw[28];
  CHECK(bobcat_encode(spec.N, spec.K_info, v.info.data(), cw) == BOBCAT_OK);
  CHECK(!std::memcmp(cw, wire[id], sizeof(cw)));
  static InnerPlans plans;
  CHECK(plans.init());
  CHECK(bobcat_encode_with_plan(plans.data[id], v.info.data(), cw) == BOBCAT_OK);
  CHECK(!std::memcmp(cw, wire[id], sizeof(cw)));
  Soft q{};
  for (unsigned i = 0; i < spec.N; ++i) q[i] = (cw[i / 8] >> (i % 8)) & 1 ? -128 : 127;

  auto opts = bobcat_decode_opts_default();
  opts.verify_cb = Verify::check;
  opts.verify_ctx = &v;
  Message out{}, sentinel{};
  sentinel.fill(0xa5);
  auto decode = [&](size_t bytes, unsigned offset = 0) {
    v.calls = 0;
    out = sentinel;
    bobcat_diag_t diag{};
    auto rc = bobcat_decode_soft_with_plan(plans.data[id], q.data(), &opts, arena + offset, bytes, out.data(), &diag);
    if (rc != BOBCAT_OK) CHECK(out == sentinel);
    else CHECK(!v.reject && !std::memcmp(out.data(), v.info.data(), spec.info_bytes));
    CHECK(v.calls <= opts.max_verify_calls);
    if (v.calls) CHECK(v.calls == diag.verify_calls);
    return rc;
  };

  constexpr auto low = InnerFecWorkspace::kBobcatDecodeFlags;
  constexpr auto greedy = BOBCAT_FLAG_GREEDY_ONLY;
  for (auto effort : {BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_EFFORT_FAST, BOBCAT_EFFORT_BALANCED, BOBCAT_EFFORT_DEEP}) {
    opts.effort = effort;
    for (auto flags : {0u, low, greedy, greedy | low}) {
      opts.flags = flags;
      opts.max_verify_calls = flags & greedy ? 1 : 8;
      const auto n = bobcat_scratch_bytes(spec.N, spec.K_info, effort, flags);
      CHECK(n == ((flags & greedy) ? 8192u : (flags & low) ? 32768u : 524288u));
      CHECK(decode(n - 1) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
      CHECK(decode(n, 1) == BOBCAT_ERR_UNALIGNED_WORKSPACE);
      std::memset(arena + n, 0x5a, 64);
      CHECK(decode(n) == BOBCAT_OK && v.calls == 1);
      v.reject = true;
      CHECK(decode(n) != BOBCAT_OK && v.calls > 0);
      v.reject = false;
      CHECK(std::all_of(arena + n, arena + n + 64, [](auto b) { return b == 0x5a; }));
    }
  }
  // The cancellation path reuses received signs only after a strict greedy success.
  opts.effort = BOBCAT_EFFORT_ULTRA_FAST;
  opts.flags = greedy | low;
  opts.max_verify_calls = 1;
  for (auto &x : q) if (x == -128) x = -127;
  CHECK(decode(8192) == BOBCAT_OK);
  for (auto &x : q) {
    x = -x;
    CHECK(decode(8192) != BOBCAT_OK);
    x = -x;
  }
  q.fill(0);
  CHECK(decode(8192) != BOBCAT_OK && v.calls == 0);
  opts.flags = low;
  opts.effort = BOBCAT_EFFORT_FAST;
  opts.max_verify_calls = 8;
  v.reject = true;
  CHECK(decode(InnerFecWorkspace::kBobcatScratchBytes) != BOBCAT_OK);
  v.reject = false;
  q.fill(127);
  for (unsigned i = 0; i < 224; ++i) if ((cw[i / 8] >> (i % 8)) & 1) q[i] = -127;
  q[0] = q[0] > 0 ? -1 : 1;
  CHECK(decode(InnerFecWorkspace::kBobcatScratchBytes) == BOBCAT_OK);
}
} // namespace

int main() {
  CHECK(airgap::inner::inner_workspace_supported());
  calibration();
  alignas(64) static uint8_t arena[524288 + 64];
  for (unsigned i = 0; i < 3; ++i) profile(i, arena);
}
