// Compile alongside the browser objects in a separate test module. This keeps
// the unplanned C99 path available as a differential oracle.
#include "../src/airgap_inner_fec.hpp"

namespace {
using namespace airgap::inner;

struct Transcript {
  uint8_t msg[8][21]{};
  uint32_t calls = 0;
  uint32_t accept = 0;

  static bool check(const uint8_t *candidate, uint32_t bits, void *ctx) {
    auto &t = *static_cast<Transcript *>(ctx);
    if (t.calls >= 8 || bits > 168) __builtin_trap();
    std::memcpy(t.msg[t.calls++], candidate, bobcat_packed_bytes(bits));
    return t.calls == t.accept;
  }
};
} // namespace

extern "C" int check_inner() {
  static InnerFecWorkspace ws;
  static InnerPlans plans;
  if (!plans.init()) return __LINE__;
  uint32_t rng = 47;
  auto random_byte = [&]() {
    rng = rng * 1664525u + 1013904223u;
    return static_cast<uint8_t>(rng >> 24);
  };
  bool strict_ok = false, late = false, exhausted = false;
  for (unsigned frame = 0; frame < 96; ++frame) {
    const unsigned id = frame % 3;
    const auto spec = kInnerSpecs[id];
    uint8_t msg[21], cw[28];
    for (auto &x : msg) x = random_byte();
    if (bobcat_encode(spec.N, spec.K_info, msg, cw) != BOBCAT_OK) return __LINE__;
    uint8_t planned[28];
    encode_bobcat_packed_bits28(plans, id, msg, planned);
    if (std::memcmp(planned, cw, sizeof cw)) return __LINE__;
    for (unsigned j = 0; j < 224; ++j) {
      int v = ((cw[j / 8] >> (j % 8)) & 1) ? -128 : 127;
      if (frame >= 3 && frame < 6) v = 0;
      else if (frame >= 6 && frame < 12 && j == 100) v = -v / 2;
      else if (frame >= 15) v = int(random_byte()) - 128;
      ws.llr_q4[j] = static_cast<int8_t>(v);
    }
    for (bool strict : {false, true}) {
      auto opts = bobcat_decode_opts_default();
      opts.flags = InnerFecWorkspace::kBobcatDecodeFlags | (strict ? BOBCAT_FLAG_GREEDY_ONLY : 0u);
      opts.effort = strict ? BOBCAT_EFFORT_ULTRA_FAST : BOBCAT_EFFORT_FAST;
      // Force budget exhaustion on rejected clean words as well as noisy trials.
      opts.max_verify_calls = strict ? 1 : (frame < 3 ? 2 : 8);
      opts.verify_cb = Transcript::check;
      Transcript a{}, b{};
      a.accept = b.accept = (frame >= 12 && frame < 15) ? 1 : (frame / 3) % 4;
      uint8_t actual[21], expected[21];
      std::memset(expected, 0x5a, sizeof(expected));
      std::memcpy(actual, expected, sizeof(actual));
      bobcat_diag_t da{}, db{};
      opts.verify_ctx = &a;
      const bool ok = bobcat_decode_soft(spec.N, spec.K_info, ws.llr_q4, &opts, ws.bobcat_scratch,
                                          sizeof(ws.bobcat_scratch), expected, &da) == BOBCAT_OK;
      opts.verify_ctx = &b;
      if (decode_inner(plans, ws, id, opts, actual, &db) != ok) return __LINE__;
      if (a.calls != b.calls || std::memcmp(a.msg, b.msg, sizeof(a.msg))) return __LINE__;
      if (std::memcmp(expected, actual, sizeof(actual))) return __LINE__;
      if (std::memcmp(&da, &db, sizeof(da))) return __LINE__;
      strict_ok |= strict && ok;
      late |= ok && a.calls > 1;
      exhausted |= !strict && !ok && a.calls == opts.max_verify_calls &&
                   da.verify_calls == opts.max_verify_calls;
    }
  }
  return strict_ok && late && exhausted ? 0 : __LINE__;
}
