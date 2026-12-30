// AirGap 1.0 uses only three 224-bit profiles in the browser. Compile the
// pinned Bobcat 1.0 kernel in this TU so section GC can discard other regimes.
// AIRGAP_WASM_FULL_BOBCAT=1 selects the public decoder for comparison.
#include "airgap_inner_fec.hpp"
#include <new>

#if defined(__wasm_simd128__)
#include "bobcat_fec_wasm_simd128.inl"
namespace kernel = bobcat::fec_detail::tu_wasm128;
#else
#include "bobcat_fec_scalar.cpp"
namespace kernel = bobcat::fec_detail::tu_scalar;
#endif

namespace airgap::inner {
using Plan = kernel::tbcc::Compact;
static_assert(sizeof(Plan) == sizeof(InnerFecWorkspace::plans[0]));
static_assert(alignof(Plan) <= alignof(InnerFecWorkspace));

void prepare_inner_plans(InnerFecWorkspace &ws) noexcept {
  for (unsigned i = 0; i < 3; ++i) {
    auto *plan = ::new (ws.plans[i]) Plan;
    plan->init(kInnerSpecs[i].N, kInnerSpecs[i].K_info);
  }
}

bool decode_inner(InnerFecWorkspace &ws, uint8_t profile, const bobcat_decode_opts_t &opts,
                  uint8_t *out, bobcat_diag_t *diag) noexcept {
  using namespace kernel;
  const bool strict = (opts.flags & BOBCAT_FLAG_GREEDY_ONLY) != 0;
  if (profile >= 3 || !out || !opts.verify_cb || opts.known_mask || opts.known_bits ||
      opts.isa != BOBCAT_ISA_AUTO ||
      opts.flags != (BOBCAT_FLAG_LOW_RAM_32K | (strict ? BOBCAT_FLAG_GREEDY_ONLY : 0u)) ||
      opts.effort != (strict ? BOBCAT_EFFORT_ULTRA_FAST : BOBCAT_EFFORT_FAST) ||
      opts.max_verify_calls != (strict ? 1u : 8u)) return false;

  const auto &plan = *std::launder(reinterpret_cast<const Plan *>(ws.plans[profile]));
  bobcat_diag_t result{};
  result.subblocks = 1;
  result.isa_used = BOBCAT_FEC_TU_ISA_ENUM;
  result.effort_used = opts.effort;
  result.flags_out = BOBCAT_DIAG_FLAG_LOW_RAM_32K;
  Gate gate{opts, result, out, plan.k, opts.max_verify_calls, BOBCAT_EFFORT_ULTRA_FAST, false, 64, {}};
  alignas(64) int8_t q[224];
  const Channel channel{ws.llr_q4, nullptr};
  for (int i = 0; i < 224; ++i) q[i] = static_cast<int8_t>(channel[i]);

  // Check also stops on budget exhaustion. Only Gate may write caller output.
  uint8_t candidate[21];
  tbcc::Stats stats{};
  tbcc::Check check{plan.k, Gate::check, &gate, stats, candidate, {}};
  if (!tbcc::greedy(plan, check, q) && !strict)
    tbcc::low(plan, check, q, ws.bobcat_scratch);
  if (!gate.accepted && result.verify_calls >= gate.cap)
    result.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
  if (diag) *diag = result;
  return gate.accepted;
}
} // namespace airgap::inner
