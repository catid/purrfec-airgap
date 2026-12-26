/*
 * purrfec-airgap (AIRGAP_4.0) — Astra-6.3 + Carbon Unified Inner-Code Engine
 *   - Direct 40-bit Non-Affine Keyed SipHash-2-4 Integrity + Whitening (KAT 0x726fdb47dd0e0e31)
 *   - Zero-Epoch-Search Bootstrap: Boot142 (S0/S1/S2) & Split BootFar-A/B (Sm1/Sfar @ -1.69 dB PPV)
 *   - Tail-Shortened RM-Polar Profiles: B8 (224,104, d_min=16), Boot142 (224,142), H16 (224,168),
 *     and Same-Tile Joint-448 S2-4B (448,296 = 32 B/tile, 46 Fast-SSC leaves)
 *   - Vectorized Fast-SSC (L=1) + O(1) Lazy-Copy Fast-SSCL (L=4, 8) + 12,000-Token Frame Governor
 *   - 0 Heap Allocs, 0 B .bss, <= 512 B Decoder Stack, 100% AVX512 == AVX2 == WASM_SIMD128 == Scalar
 */

#ifndef PURRFEC_AIRGAP_V4_POLAR_HPP
#define PURRFEC_AIRGAP_V4_POLAR_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(__wasm_simd128__)
#include <wasm_simd128.h>
#elif defined(__AVX2__)
#include <immintrin.h>
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace airgap::v4inner {

// ============================================================================
// 1. Standard SipHash-2-4 (40-bit Non-Affine Integrity & Whitening)
// ============================================================================
constexpr uint64_t v4_rotl64(uint64_t x, unsigned b) noexcept {
  return (x << b) | (x >> (64u - b));
}

constexpr uint64_t v4_load_le64(const uint8_t *p) noexcept {
  return static_cast<uint64_t>(p[0]) |
         (static_cast<uint64_t>(p[1]) << 8u) |
         (static_cast<uint64_t>(p[2]) << 16u) |
         (static_cast<uint64_t>(p[3]) << 24u) |
         (static_cast<uint64_t>(p[4]) << 32u) |
         (static_cast<uint64_t>(p[5]) << 40u) |
         (static_cast<uint64_t>(p[6]) << 48u) |
         (static_cast<uint64_t>(p[7]) << 56u);
}

constexpr void v4_sipround(uint64_t &v0, uint64_t &v1, uint64_t &v2, uint64_t &v3) noexcept {
  v0 += v1; v1 = v4_rotl64(v1, 13u); v1 ^= v0; v0 = v4_rotl64(v0, 32u);
  v2 += v3; v3 = v4_rotl64(v3, 16u); v3 ^= v2;
  v0 += v3; v3 = v4_rotl64(v3, 21u); v3 ^= v0;
  v2 += v1; v1 = v4_rotl64(v1, 17u); v1 ^= v2; v2 = v4_rotl64(v2, 32u);
}

constexpr uint64_t v4_siphash24(const uint8_t key[16], const uint8_t *in, size_t inlen) noexcept {
  const uint64_t k0 = v4_load_le64(key);
  const uint64_t k1 = v4_load_le64(key + 8);
  uint64_t v0 = 0x736f6d6570736575ULL ^ k0;
  uint64_t v1 = 0x646f72616e646f6dULL ^ k1;
  uint64_t v2 = 0x6c7967656e657261ULL ^ k0;
  uint64_t v3 = 0x7465646279746573ULL ^ k1;

  const size_t blocks = inlen >> 3u;
  for (size_t i = 0; i < blocks; ++i) {
    const uint64_t m = v4_load_le64(in + i * 8u);
    v3 ^= m;
    v4_sipround(v0, v1, v2, v3);
    v4_sipround(v0, v1, v2, v3);
    v0 ^= m;
  }
  uint64_t b = static_cast<uint64_t>(inlen & 0xFFu) << 56u;
  const uint8_t *rem = in + blocks * 8u;
  switch (inlen & 7u) {
    case 7: b |= static_cast<uint64_t>(rem[6]) << 48u; [[fallthrough]];
    case 6: b |= static_cast<uint64_t>(rem[5]) << 40u; [[fallthrough]];
    case 5: b |= static_cast<uint64_t>(rem[4]) << 32u; [[fallthrough]];
    case 4: b |= static_cast<uint64_t>(rem[3]) << 24u; [[fallthrough]];
    case 3: b |= static_cast<uint64_t>(rem[2]) << 16u; [[fallthrough]];
    case 2: b |= static_cast<uint64_t>(rem[1]) << 8u;  [[fallthrough]];
    case 1: b |= static_cast<uint64_t>(rem[0]); break;
    case 0: break;
  }
  v3 ^= b;
  v4_sipround(v0, v1, v2, v3);
  v4_sipround(v0, v1, v2, v3);
  v0 ^= b;
  v2 ^= 0xFFULL;
  v4_sipround(v0, v1, v2, v3);
  v4_sipround(v0, v1, v2, v3);
  v4_sipround(v0, v1, v2, v3);
  v4_sipround(v0, v1, v2, v3);
  return v0 ^ v1 ^ v2 ^ v3;
}

consteval bool verify_v4_siphash24_kat() noexcept {
  uint8_t k[16] = {};
  for (int i = 0; i < 16; ++i) k[i] = static_cast<uint8_t>(i);
  uint8_t empty[1] = {0};
  return v4_siphash24(k, empty, 0u) == 0x726fdb47dd0e0e31ULL;
}
static_assert(verify_v4_siphash24_kat(), "SipHash-2-4 RFC KAT must match 0x726fdb47dd0e0e31");

struct V4ValidationBudget {
  uint8_t remaining = 64u;
  bool consume() noexcept {
    if (remaining == 0u) return false;
    --remaining;
    return true;
  }
};

struct V4DerivedKeys {
  uint8_t boot_mac[16];
  uint8_t boot_wht[16];
  uint8_t data_mac[16];
  uint8_t data_wht[16];
};

inline constexpr uint8_t kV4PublicMasterKey[16] = {
    0x41, 0x47, 0x34, 0x50, 0x55, 0x42, 0x4b, 0x45,
    0x59, 0x32, 0x30, 0x32, 0x36, 0x56, 0x34, 0x21
};

consteval V4DerivedKeys build_v4_public_subkeys() noexcept {
  V4DerivedKeys K{};
  auto derive_one = [](uint8_t purpose, uint8_t dst[16]) {
    uint8_t msg[10] = {'A', 'G', '4', 'K', purpose, 0u, 0u, 0u, 0u, 0u};
    const uint64_t w0 = v4_siphash24(kV4PublicMasterKey, msg, 10u);
    msg[9] = 1u;
    const uint64_t w1 = v4_siphash24(kV4PublicMasterKey, msg, 10u);
    for (int i = 0; i < 8; ++i) {
      dst[i]     = static_cast<uint8_t>((w0 >> (i * 8)) & 0xFFu);
      dst[8 + i] = static_cast<uint8_t>((w1 >> (i * 8)) & 0xFFu);
    }
  };
  derive_one(0x01u, K.boot_mac);
  derive_one(0x04u, K.boot_wht);
  derive_one(0x02u, K.data_mac);
  derive_one(0x03u, K.data_wht);
  return K;
}

inline constexpr V4DerivedKeys kV4Subkeys = build_v4_public_subkeys();

static constexpr uint8_t kV4DomainData    = 0x10u;
static constexpr uint8_t kV4DomainBoot142 = 0x20u;
static constexpr uint8_t kV4DomainBootA   = 0x21u;
static constexpr uint8_t kV4DomainBootB   = 0x22u;

// Outlier-immune Winsorized L1 integer calibrated LLR normalizer (0 max_abs collapse, 0 int8 clipping!)
static inline bool v4_prep_calibrated_llr_i16(
    const int16_t *src, uint32_t n_tx, int16_t *out_phys,
    uint32_t &out_mean_abs, uint32_t &out_rel_cnt) noexcept {
  uint32_t sum_abs = 0u;
  uint32_t nz_cnt  = 0u;
  for (uint32_t i = 0u; i < n_tx; ++i) {
    const int32_t a = (src[i] < 0) ? -static_cast<int32_t>(src[i]) : static_cast<int32_t>(src[i]);
    if (a != 0) {
      sum_abs += static_cast<uint32_t>(a);
      ++nz_cnt;
    }
  }
  if (nz_cnt == 0u) {
    out_mean_abs = 0u;
    out_rel_cnt  = 0u;
    return false;
  }
  const uint32_t m0 = std::max<uint32_t>(1u, sum_abs / nz_cnt);
  const uint32_t cap0 = m0 * 3u;
  uint32_t win_sum = 0u;
  for (uint32_t i = 0u; i < n_tx; ++i) {
    const uint32_t a = static_cast<uint32_t>((src[i] < 0) ? -static_cast<int32_t>(src[i]) : static_cast<int32_t>(src[i]));
    if (a != 0u) win_sum += (a < cap0) ? a : cap0;
  }
  const int32_t m_clean = static_cast<int32_t>(std::max<uint32_t>(1u, win_sum / nz_cnt));
  out_mean_abs = static_cast<uint32_t>(m_clean);
  const uint64_t inv_q20 = (uint64_t{128} << 20u) / static_cast<uint32_t>(m_clean);
  uint32_t rel = 0u;
  for (uint32_t i = 0u; i < n_tx; ++i) {
    const int32_t v  = static_cast<int32_t>(src[i]);
    const uint32_t a = static_cast<uint32_t>((v < 0) ? -v : v);
    const int32_t as = static_cast<int32_t>(std::min<uint64_t>(448ULL, (static_cast<uint64_t>(a) * inv_q20) >> 20u));
    const int32_t scaled = (v < 0) ? -as : as;
    out_phys[i] = static_cast<int16_t>(scaled);
    if (as >= 16) ++rel;
  }
  out_rel_cnt = rel;
  return true;
}

static inline bool v4_prep_calibrated_llr_s2(
    const int8_t *src0, const int8_t *src1_opt, int16_t *out_phys,
    uint32_t &out_mean_abs, uint32_t &out_rel_cnt) noexcept {
  const uint32_t n_tx = (src1_opt != nullptr) ? 448u : 224u;
  uint32_t sum_abs = 0u;
  uint32_t nz_cnt  = 0u;
  auto rd = [&](uint32_t i) noexcept -> int32_t {
    const int8_t v = (i < 224u) ? src0[i] : src1_opt[i - 224u];
    return (v == -128) ? -127 : static_cast<int32_t>(v);
  };
  for (uint32_t i = 0u; i < n_tx; ++i) {
    const int32_t v = rd(i);
    const int32_t a = (v < 0) ? -v : v;
    if (a != 0) {
      sum_abs += static_cast<uint32_t>(a);
      ++nz_cnt;
    }
  }
  if (nz_cnt == 0u) {
    out_mean_abs = 0u;
    out_rel_cnt  = 0u;
    return false;
  }
  const uint32_t m0 = std::max<uint32_t>(1u, sum_abs / nz_cnt);
  const uint32_t cap0 = m0 * 3u;
  uint32_t win_sum = 0u;
  for (uint32_t i = 0u; i < n_tx; ++i) {
    const int32_t v = rd(i);
    const uint32_t a = static_cast<uint32_t>((v < 0) ? -v : v);
    if (a != 0u) win_sum += (a < cap0) ? a : cap0;
  }
  const int32_t m_clean = static_cast<int32_t>(std::max<uint32_t>(1u, win_sum / nz_cnt));
  out_mean_abs = static_cast<uint32_t>(m_clean);
  const uint32_t inv_q15 = (128u << 15u) / static_cast<uint32_t>(m_clean);
  uint32_t rel = 0u;
  for (uint32_t i = 0u; i < n_tx; ++i) {
    const int32_t v  = rd(i);
    const uint32_t a = static_cast<uint32_t>((v < 0) ? -v : v);
    const int32_t as = static_cast<int32_t>(std::min<uint32_t>(448u, (a * inv_q15) >> 15u));
    const int32_t scaled = (v < 0) ? -as : as;
    out_phys[i] = static_cast<int16_t>(scaled);
    if (as >= 3) ++rel;
  }
  out_rel_cnt = rel;
  return true;
}

// ============================================================================
// 2. Optical Permutations & Unified Non-Template RM-Polar Fast-SSC / Fast-SSCL
// ============================================================================
constexpr uint16_t v4_pi224(uint16_t p) noexcept { return static_cast<uint16_t>((93u * p + 17u) % 224u); }

struct V4Pi224Lut { uint8_t v[224]; };
consteval V4Pi224Lut build_v4_pi224_lut() noexcept {
  V4Pi224Lut L{};
  for (uint16_t p = 0u; p < 224u; ++p) L.v[p] = static_cast<uint8_t>(v4_pi224(p));
  return L;
}
inline constexpr V4Pi224Lut kV4Pi224 = build_v4_pi224_lut();

enum : uint8_t {
  kV4ProfB8      = 0u, // N=256->224, k=104 (8B + 40b SipHash-2-4, w_min=4, d_min=16, 30 leaves)
  kV4ProfBoot142 = 1u, // N=256->224, k=142 (102b + 40b SipHash-2-4, w_min=3, d_min=8, 27 leaves)
  kV4ProfH16     = 2u  // N=256->224, k=168 (16B + 40b SipHash-2-4, w_min=3, d_min=8, 24 leaves)
};

enum class V4LeafKind : uint8_t { Rate0 = 0, Rate1 = 1, Rep = 2, Spc = 3, Split = 4 };

struct V4TapeOp {
  uint8_t  op;    // 0=LeftF, 1=RightG, 2=CombineUp, 3=Leaf
  uint8_t  stage; // 0..9
  uint8_t  side;  // 0=left, 1=right
  uint8_t  leaf;  // V4LeafKind
  uint16_t base;
};

struct V4UniformPolarSpec {
  uint16_t N;
  uint16_t n_tx;
  uint16_t K_info;
  uint8_t  max_stage;
  uint8_t  info_bytes;
  uint16_t tape_len;
  uint16_t num_leaves;
  uint8_t  info_pos[168];
  V4TapeOp tape[120];
};

consteval V4UniformPolarSpec build_v4_uniform_polar_spec(
    uint16_t N, uint16_t n_tx, uint16_t K_info, const uint64_t mask4[4]) noexcept {
  V4UniformPolarSpec S{};
  S.N = N;
  S.n_tx = n_tx;
  S.K_info = K_info;
  S.max_stage = 8u;
  S.info_bytes = static_cast<uint8_t>((K_info + 7u) >> 3u);

  uint8_t is_info[256] = {};
  uint16_t cnt = 0u;
  for (uint16_t i = 0u; i < 256u; ++i) {
    const uint8_t b = static_cast<uint8_t>((mask4[i >> 6u] >> (i & 63u)) & 1ULL);
    is_info[i] = b;
    if (b != 0u) S.info_pos[cnt] = static_cast<uint8_t>(i);
    cnt = static_cast<uint16_t>(cnt + b);
  }
  if (cnt != K_info) __builtin_trap();
  for (uint16_t i = n_tx; i < 256u; ++i) {
    if (is_info[i] != 0u) __builtin_trap();
  }

  auto classify = [&](unsigned beg, unsigned sz) -> V4LeafKind {
    unsigned k = 0u;
    for (unsigned i = 0u; i < sz; ++i) k += is_info[beg + i];
    if (k == 0u) return V4LeafKind::Rate0;
    if (k == sz) return V4LeafKind::Rate1;
    if (k == 1u && is_info[beg + sz - 1u]) return V4LeafKind::Rep;
    if (k + 1u == sz && !is_info[beg]) return V4LeafKind::Spc;
    return V4LeafKind::Split;
  };

  struct Stk { int base; int s; int side; int phase; };
  Stk stk[32]{};
  int sp = 0;
  stk[sp++] = {0, static_cast<int>(S.max_stage), 0, 0};
  while (sp > 0) {
    Stk &t = stk[sp - 1];
    const unsigned sz = 1u << t.s;
    const V4LeafKind nk = classify(static_cast<unsigned>(t.base), sz);
    if (nk != V4LeafKind::Split || t.s == 0) {
      const V4LeafKind lk = (nk == V4LeafKind::Split)
          ? (is_info[t.base] ? V4LeafKind::Rate1 : V4LeafKind::Rate0)
          : nk;
      if (S.tape_len >= 120u) __builtin_trap();
      S.tape[S.tape_len++] = V4TapeOp{
          3u, static_cast<uint8_t>(t.s), static_cast<uint8_t>(t.side),
          static_cast<uint8_t>(lk), static_cast<uint16_t>(t.base)};
      S.num_leaves++;
      --sp;
      continue;
    }
    const int h = 1 << (t.s - 1);
    if (t.phase == 0) {
      t.phase = 1;
      S.tape[S.tape_len++] = V4TapeOp{0u, static_cast<uint8_t>(t.s), 0u, 0u, static_cast<uint16_t>(t.base)};
      stk[sp++] = {t.base, t.s - 1, 0, 0};
    } else if (t.phase == 1) {
      t.phase = 2;
      S.tape[S.tape_len++] = V4TapeOp{1u, static_cast<uint8_t>(t.s), 1u, 0u, static_cast<uint16_t>(t.base + h)};
      stk[sp++] = {t.base + h, t.s - 1, 1, 0};
    } else {
      if (t.s < static_cast<int>(S.max_stage)) {
        S.tape[S.tape_len++] = V4TapeOp{
            2u, static_cast<uint8_t>(t.s), static_cast<uint8_t>(t.side),
            0u, static_cast<uint16_t>(t.base)};
      }
      --sp;
    }
  }
  return S;
}

consteval std::array<V4UniformPolarSpec, 3> build_all_v4_polar_specs() noexcept {
  const uint64_t m_b8[4] = {
      0xe880800000000000ULL, 0xfffefee0fc808000ULL, 0xfffefee8fee8c000ULL, 0x00000000fffefee8ULL};
  const uint64_t m_boot[4] = {
      0xfee8e00080000000ULL, 0xfffffff8ffe8e800ULL, 0xfffffffefffcf880ULL, 0x00000000fffffffeULL};
  const uint64_t m_h16[4] = {
      0xfffcf880e8800000ULL, 0xfffffffefffefec0ULL, 0xfffffffefffefee8ULL, 0x00000000fffffffeULL};
  return {
      build_v4_uniform_polar_spec(256u, 224u, 104u, m_b8),
      build_v4_uniform_polar_spec(256u, 224u, 142u, m_boot),
      build_v4_uniform_polar_spec(256u, 224u, 168u, m_h16),
  };
}

inline constexpr std::array<V4UniformPolarSpec, 3> kV4PolarSpecs = build_all_v4_polar_specs();
static_assert(kV4PolarSpecs[0].num_leaves == 30u, "B8 == 30 leaves");
static_assert(kV4PolarSpecs[1].num_leaves == 27u, "Boot142 == 27 leaves");
static_assert(kV4PolarSpecs[2].num_leaves == 24u, "H16 == 24 leaves");

// Arena-backed scratch <= 20 KiB (fits in 48 KiB L1D cache, <= 512 B stack!)
struct alignas(16) V4PolarWorkspace {
  static constexpr int kMaxL = 8;
  int16_t prep_llr[224];
  int16_t root_llr[256];
  int16_t llr_bank[kMaxL][512];
  uint8_t beta_l[kMaxL][512];
  uint8_t beta_r[kMaxL][512];
  uint8_t hd_scratch[kMaxL][128];
  uint8_t info_bits[kMaxL][38];
  uint8_t tmp_info[kMaxL][38];
  uint8_t dec_cands[kMaxL][38];
  uint8_t leaf_u[256];
};
static_assert(sizeof(V4PolarWorkspace) <= 24576u, "V4PolarWorkspace <= 24 KiB");

static inline void v4_polar_transform_bytes(uint8_t *x, unsigned N) noexcept {
  if (N <= 64u) {
    uint64_t w = 0ULL;
    for (unsigned i = 0u; i < N; ++i) w |= (static_cast<uint64_t>(x[i] & 1u) << i);
    if (N > 1u)  w ^= (w >> 1u)  & 0x5555555555555555ULL;
    if (N > 2u)  w ^= (w >> 2u)  & 0x3333333333333333ULL;
    if (N > 4u)  w ^= (w >> 4u)  & 0x0F0F0F0F0F0F0F0FULL;
    if (N > 8u)  w ^= (w >> 8u)  & 0x00FF00FF00FF00FFULL;
    if (N > 16u) w ^= (w >> 16u) & 0x0000FFFF0000FFFFULL;
    if (N > 32u) w ^= (w >> 32u) & 0x00000000FFFFFFFFULL;
    for (unsigned i = 0u; i < N; ++i) x[i] = static_cast<uint8_t>((w >> i) & 1ULL);
    return;
  }
  for (unsigned step = 1u; step < N; step <<= 1u) {
    for (unsigned base = 0u; base < N; base += (step << 1u)) {
      for (unsigned j = 0u; j < step; ++j) x[base + j] ^= x[base + step + j];
    }
  }
}

constexpr void v4_polar_transform_u64x4(uint64_t w[4]) noexcept {
  for (int k = 0; k < 4; ++k) {
    uint64_t x = w[k];
    x ^= (x >> 1u)  & 0x5555555555555555ULL;
    x ^= (x >> 2u)  & 0x3333333333333333ULL;
    x ^= (x >> 4u)  & 0x0F0F0F0F0F0F0F0FULL;
    x ^= (x >> 8u)  & 0x00FF00FF00FF00FFULL;
    x ^= (x >> 16u) & 0x0000FFFF0000FFFFULL;
    x ^= (x >> 32u) & 0x00000000FFFFFFFFULL;
    w[k] = x;
  }
  w[0] ^= w[1]; w[2] ^= w[3];
  w[0] ^= w[2]; w[1] ^= w[3];
}

consteval bool verify_v4_polar_swar256() noexcept {
  uint8_t b[256] = {};
  uint64_t w[4] = {0x0123456789ABCDEFULL, 0xFEDCBA9876543210ULL, 0xA5A5F0F013572468ULL, 0x963CF00FF00FC369ULL};
  for (unsigned i = 0u; i < 256u; ++i) b[i] = static_cast<uint8_t>((w[i >> 6u] >> (i & 63u)) & 1ULL);
  for (unsigned step = 1u; step < 256u; step <<= 1u) {
    for (unsigned base = 0u; base < 256u; base += (step << 1u)) {
      for (unsigned j = 0u; j < step; ++j) b[base + j] ^= b[base + step + j];
    }
  }
  v4_polar_transform_u64x4(w);
  for (unsigned i = 0u; i < 256u; ++i) {
    if (b[i] != static_cast<uint8_t>((w[i >> 6u] >> (i & 63u)) & 1ULL)) return false;
  }
  return true;
}
static_assert(verify_v4_polar_swar256(), "SWAR G_256 must match byte Polar butterfly bit-for-bit");

[[maybe_unused]] __attribute__((noinline)) static void v4_encode_rm_polar_bpsk(
    uint8_t profile_id, const uint8_t *info_bytes, int8_t *out_bpsk) noexcept {
  const V4UniformPolarSpec &spec = kV4PolarSpecs[profile_id < 3u ? profile_id : 0u];
  uint64_t w[4] = {};
  for (uint16_t k = 0u; k < spec.K_info; ++k) {
    if ((info_bytes[k >> 3u] >> (k & 7u)) & 1u) {
      const uint8_t pos = spec.info_pos[k];
      w[pos >> 6u] |= (uint64_t{1} << (pos & 63u));
    }
  }
  v4_polar_transform_u64x4(w);
  for (uint16_t p = 0u; p < 224u; ++p) {
    const uint8_t idx = kV4Pi224.v[p];
    out_bpsk[p] = ((w[idx >> 6u] >> (idx & 63u)) & 1ULL) ? int8_t{-1} : int8_t{+1};
  }
}

[[maybe_unused]] __attribute__((noinline)) static void v4_encode_rm_polar_packed_bits28(
    uint8_t profile_id, const uint8_t *info_bytes, uint8_t out_bits28_a[28], uint8_t *out_bits28_b = nullptr) noexcept {
  (void)out_bits28_b;
  const V4UniformPolarSpec &spec = kV4PolarSpecs[profile_id < 3u ? profile_id : 0u];
  uint64_t w[4] = {};
  for (uint16_t k = 0u; k < spec.K_info; ++k) {
    if ((info_bytes[k >> 3u] >> (k & 7u)) & 1u) {
      const uint8_t pos = spec.info_pos[k];
      w[pos >> 6u] |= (uint64_t{1} << (pos & 63u));
    }
  }
  v4_polar_transform_u64x4(w);
  for (uint32_t B = 0u; B < 28u; ++B) {
    uint8_t acc = 0u;
    const uint8_t *pi = kV4Pi224.v + B * 8u;
    for (uint32_t b = 0u; b < 8u; ++b) {
      const uint8_t idx = pi[b];
      acc |= static_cast<uint8_t>(((w[idx >> 6u] >> (idx & 63u)) & 1ULL) << b);
    }
    out_bits28_a[B] = acc;
  }
}

static inline int16_t v4_f_i16_scalar(int16_t a, int16_t b) noexcept {
  const int aa = (a < 0) ? -static_cast<int>(a) : static_cast<int>(a);
  const int bb = (b < 0) ? -static_cast<int>(b) : static_cast<int>(b);
  const int m = (aa < bb) ? aa : bb;
  return static_cast<int16_t>(((a ^ b) < 0) ? -m : m);
}

static inline void v4_polar_f_vec(const int16_t *a, const int16_t *b, int16_t *dst, int h) noexcept {
#if defined(__wasm_simd128__)
  int i = 0;
  const v128_t zero = wasm_i16x8_splat(0);
  for (; i + 8 <= h; i += 8) {
    const v128_t va = wasm_v128_load(a + i);
    const v128_t vb = wasm_v128_load(b + i);
    const v128_t m  = wasm_i16x8_min(wasm_i16x8_abs(va), wasm_i16x8_abs(vb));
    const v128_t ng = wasm_i16x8_lt(wasm_v128_xor(va, vb), zero);
    wasm_v128_store(dst + i, wasm_v128_bitselect(wasm_i16x8_neg(m), m, ng));
  }
  for (; i < h; ++i) dst[i] = v4_f_i16_scalar(a[i], b[i]);
#elif defined(__AVX2__)
  int i = 0;
  const __m256i zero = _mm256_setzero_si256();
  for (; i + 16 <= h; i += 16) {
    const __m256i va = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a + i));
    const __m256i vb = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(b + i));
    const __m256i m  = _mm256_min_epi16(_mm256_abs_epi16(va), _mm256_abs_epi16(vb));
    const __m256i ng = _mm256_cmpgt_epi16(zero, _mm256_xor_si256(va, vb));
    const __m256i nm = _mm256_sub_epi16(zero, m);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), _mm256_blendv_epi8(m, nm, ng));
  }
  for (; i < h; ++i) dst[i] = v4_f_i16_scalar(a[i], b[i]);
#elif defined(__ARM_NEON)
  int i = 0;
  for (; i + 8 <= h; i += 8) {
    const int16x8_t va = vld1q_s16(a + i);
    const int16x8_t vb = vld1q_s16(b + i);
    const int16x8_t m  = vminq_s16(vabsq_s16(va), vabsq_s16(vb));
    const uint16x8_t ng = vcltzq_s16(veorq_s16(va, vb));
    vst1q_s16(dst + i, vbslq_s16(ng, vnegq_s16(m), m));
  }
  for (; i < h; ++i) dst[i] = v4_f_i16_scalar(a[i], b[i]);
#else
  for (int i = 0; i < h; ++i) dst[i] = v4_f_i16_scalar(a[i], b[i]);
#endif
}

static inline void v4_polar_g_vec(const int16_t *a, const int16_t *b, const uint8_t *u, int16_t *dst, int h) noexcept {
#if defined(__wasm_simd128__)
  int i = 0;
  const v128_t zero = wasm_i16x8_splat(0);
  const v128_t hi   = wasm_i16x8_splat(8192);
  const v128_t lo   = wasm_i16x8_splat(-8192);
  for (; i + 8 <= h; i += 8) {
    const v128_t va = wasm_v128_load(a + i);
    const v128_t vb = wasm_v128_load(b + i);
    const v128_t vu = wasm_u16x8_load8x8(u + i);
    const v128_t m  = wasm_i16x8_gt(vu, zero);
    const v128_t sa = wasm_v128_bitselect(wasm_i16x8_neg(va), va, m);
    const v128_t sm = wasm_i16x8_add_sat(vb, sa);
    wasm_v128_store(dst + i, wasm_i16x8_max(lo, wasm_i16x8_min(hi, sm)));
  }
  for (; i < h; ++i) {
    const int v = static_cast<int>(b[i]) + (u[i] ? -static_cast<int>(a[i]) : static_cast<int>(a[i]));
    dst[i] = static_cast<int16_t>(std::clamp(v, -8192, 8192));
  }
#elif defined(__AVX2__)
  int i = 0;
  const __m256i zero = _mm256_setzero_si256();
  const __m256i hi   = _mm256_set1_epi16(8192);
  const __m256i lo   = _mm256_set1_epi16(-8192);
  for (; i + 16 <= h; i += 16) {
    const __m256i va = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a + i));
    const __m256i vb = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(b + i));
    const __m128i u8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(u + i));
    const __m256i vu = _mm256_cvtepu8_epi16(u8);
    const __m256i m  = _mm256_cmpgt_epi16(vu, zero);
    const __m256i sa = _mm256_blendv_epi8(va, _mm256_sub_epi16(zero, va), m);
    const __m256i sm = _mm256_adds_epi16(vb, sa);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), _mm256_max_epi16(lo, _mm256_min_epi16(hi, sm)));
  }
  for (; i < h; ++i) {
    const int v = static_cast<int>(b[i]) + (u[i] ? -static_cast<int>(a[i]) : static_cast<int>(a[i]));
    dst[i] = static_cast<int16_t>(std::clamp(v, -8192, 8192));
  }
#elif defined(__ARM_NEON)
  int i = 0;
  const int16x8_t hi = vdupq_n_s16(8192);
  const int16x8_t lo = vdupq_n_s16(-8192);
  for (; i + 8 <= h; i += 8) {
    const int16x8_t va = vld1q_s16(a + i);
    const int16x8_t vb = vld1q_s16(b + i);
    const uint16x8_t vu = vmovl_u8(vld1_u8(u + i));
    const uint16x8_t m  = vcgtq_u16(vu, vdupq_n_u16(0));
    const int16x8_t sa = vbslq_s16(m, vnegq_s16(va), va);
    const int16x8_t sm = vqaddq_s16(vb, sa);
    vst1q_s16(dst + i, vmaxq_s16(lo, vminq_s16(hi, sm)));
  }
  for (; i < h; ++i) {
    const int v = static_cast<int>(b[i]) + (u[i] ? -static_cast<int>(a[i]) : static_cast<int>(a[i]));
    dst[i] = static_cast<int16_t>(std::clamp(v, -8192, 8192));
  }
#else
  for (int i = 0; i < h; ++i) {
    const int v = static_cast<int>(b[i]) + (u[i] ? -static_cast<int>(a[i]) : static_cast<int>(a[i]));
    dst[i] = static_cast<int16_t>(std::clamp(v, -8192, 8192));
  }
#endif
}

// Single non-template per-ISA kernel entrypoint across B8, Boot142, H16, and S2-4B (<= 512 B stack!)
[[maybe_unused]] static uint32_t v4_polar16_decode_impl(
    void *polar_ws, uint8_t profile_id, const int16_t *rx_llr_phys,
    uint32_t list_L, uint8_t out_cands[8][38]) noexcept {
  auto &ws = *reinterpret_cast<V4PolarWorkspace *>(polar_ws);
  const V4UniformPolarSpec &spec = kV4PolarSpecs[profile_id < 3u ? profile_id : 0u];
  const int kMaxS = 8;
  const uint16_t kInfoBytes = spec.info_bytes;

  for (uint16_t p = 0u; p < 224u; ++p) ws.root_llr[kV4Pi224.v[p]] = rx_llr_phys[p];
  for (uint16_t c = 224u; c < 256u; ++c) ws.root_llr[c] = 4096;

  if (list_L <= 1u) {
    uint8_t *info_out = out_cands[0];
    std::memset(info_out, 0, kInfoBytes);
    unsigned info_pos = 0u;
    auto llr_ptr = [&](int s) -> int16_t * { return (s == kMaxS) ? ws.root_llr : (ws.llr_bank[0] + (1 << s)); };
    auto beta_ptr = [&](int s, uint8_t side) -> uint8_t * {
      return (side == 0u) ? (ws.beta_l[0] + (1 << s)) : (ws.beta_r[0] + (1 << s));
    };

    for (uint16_t pc = 0u; pc < spec.tape_len; ++pc) {
      const V4TapeOp ins = spec.tape[pc];
      const int s = std::min(kMaxS, static_cast<int>(ins.stage));
      const int M = 1 << s;
      if (ins.op == 0u && s >= 1) {
        const int h = M >> 1;
        const int16_t *src = llr_ptr(s);
        v4_polar_f_vec(src, src + h, llr_ptr(s - 1), h);
      } else if (ins.op == 1u && s >= 1) {
        const int h = M >> 1;
        const int16_t *src = llr_ptr(s);
        v4_polar_g_vec(src, src + h, beta_ptr(s - 1, 0u), llr_ptr(s - 1), h);
      } else if (ins.op == 2u && s >= 1 && s < kMaxS) {
        const int h = M >> 1;
        const uint8_t *bl = beta_ptr(s - 1, 0u);
        const uint8_t *br = beta_ptr(s - 1, 1u);
        uint8_t *dst = beta_ptr(s, ins.side);
        for (int i = 0; i < h; ++i) { dst[i] = static_cast<uint8_t>(bl[i] ^ br[i]); dst[i + h] = br[i]; }
      } else {
        const int sl = std::min(8, s);
        const int Ml = 1 << sl;
        const int16_t *al = llr_ptr(sl);
        uint8_t *bt = beta_ptr(sl, ins.side);
        const V4LeafKind lk = static_cast<V4LeafKind>(ins.leaf);
        if (lk == V4LeafKind::Rate0) {
          std::memset(bt, 0, static_cast<size_t>(Ml));
        } else if (lk == V4LeafKind::Rep) {
          int32_t sum = 0;
          for (int i = 0; i < Ml; ++i) sum += al[i];
          const uint8_t bit = (sum < 0) ? 1u : 0u;
          std::memset(bt, bit, static_cast<size_t>(Ml));
          if (bit) info_out[info_pos >> 3u] |= static_cast<uint8_t>(1u << (info_pos & 7u));
          ++info_pos;
        } else if (lk == V4LeafKind::Rate1) {
          for (int i = 0; i < Ml; ++i) {
            const uint8_t b = (al[i] < 0) ? 1u : 0u;
            bt[i] = b;
            ws.leaf_u[i] = b;
          }
          v4_polar_transform_bytes(ws.leaf_u, static_cast<unsigned>(Ml));
          for (int i = 0; i < Ml; ++i) {
            if (ws.leaf_u[i]) info_out[info_pos >> 3u] |= static_cast<uint8_t>(1u << (info_pos & 7u));
            ++info_pos;
          }
        } else {
          uint8_t par = 0u;
          int min_i = 0, min_a = 1 << 30;
          for (int i = 0; i < Ml; ++i) {
            const uint8_t b = (al[i] < 0) ? 1u : 0u;
            bt[i] = b; par ^= b;
            const int a = (al[i] < 0) ? -static_cast<int>(al[i]) : static_cast<int>(al[i]);
            if (a < min_a) { min_a = a; min_i = i; }
          }
          if (par) bt[min_i] ^= 1u;
          std::memcpy(ws.leaf_u, bt, static_cast<size_t>(Ml));
          v4_polar_transform_bytes(ws.leaf_u, static_cast<unsigned>(Ml));
          for (int i = 1; i < Ml; ++i) {
            if (ws.leaf_u[i]) info_out[info_pos >> 3u] |= static_cast<uint8_t>(1u << (info_pos & 7u));
            ++info_pos;
          }
        }
      }
    }
    return 1u;
  }

  const int L = std::min<int>(static_cast<int>(list_L), V4PolarWorkspace::kMaxL);
  int n_paths = 1;
  int32_t pm[V4PolarWorkspace::kMaxL] = {};
  uint8_t l_own[V4PolarWorkspace::kMaxL][10] = {};
  uint8_t b_own[V4PolarWorkspace::kMaxL][10] = {};
  uint8_t l_ref[V4PolarWorkspace::kMaxL][10] = {};
  uint8_t b_ref[V4PolarWorkspace::kMaxL][10] = {};
  for (int s = 0; s <= kMaxS; ++s) { l_ref[0][s] = 1u; b_ref[0][s] = 1u; }
  std::memset(ws.info_bits[0], 0, kInfoBytes);
  unsigned info_pos = 0u;

  auto rd_llr = [&](int p, int s) -> const int16_t * {
    return (s == kMaxS) ? ws.root_llr : (ws.llr_bank[l_own[p][s]] + (1 << s));
  };
  auto wr_llr = [&](int p, int s) -> int16_t * {
    uint8_t bk = l_own[p][s];
    if (l_ref[bk][s] > 1u) {
      --l_ref[bk][s];
      for (uint8_t f = 0; f < V4PolarWorkspace::kMaxL; ++f) if (l_ref[f][s] == 0u) { bk = f; break; }
      l_own[p][s] = bk; l_ref[bk][s] = 1u;
    }
    return ws.llr_bank[bk] + (1 << s);
  };
  auto rd_beta = [&](int p, int s, uint8_t side) -> const uint8_t * {
    return (side == 0u) ? (ws.beta_l[b_own[p][s]] + (1 << s)) : (ws.beta_r[p] + (1 << s));
  };
  auto wr_beta = [&](int p, int s, uint8_t side) -> uint8_t * {
    if (side == 1u) return ws.beta_r[p] + (1 << s);
    uint8_t bk = b_own[p][s];
    if (b_ref[bk][s] > 1u) {
      --b_ref[bk][s];
      for (uint8_t f = 0; f < V4PolarWorkspace::kMaxL; ++f) if (b_ref[f][s] == 0u) { bk = f; break; }
      b_own[p][s] = bk; b_ref[bk][s] = 1u;
    }
    return ws.beta_l[bk] + (1 << s);
  };

  struct Cand { int32_t metric; uint8_t parent; uint8_t rank; int16_t f0; int16_t f1; int16_t f2; };
  Cand top[V4PolarWorkspace::kMaxL];

  auto clone_survivors = [&](int keep) {
    int32_t npm[V4PolarWorkspace::kMaxL];
    uint8_t nlo[V4PolarWorkspace::kMaxL][10], nbo[V4PolarWorkspace::kMaxL][10];
    uint8_t nlr[V4PolarWorkspace::kMaxL][10] = {}, nbr[V4PolarWorkspace::kMaxL][10] = {};
    for (int i = 0; i < keep; ++i) {
      const uint8_t pr = top[i].parent;
      npm[i] = top[i].metric;
      std::memcpy(ws.tmp_info[i], ws.info_bits[pr], kInfoBytes);
      for (int s = 0; s <= kMaxS; ++s) {
        nlo[i][s] = l_own[pr][s]; nbo[i][s] = b_own[pr][s];
        nlr[nlo[i][s]][s]++; nbr[nbo[i][s]][s]++;
      }
    }
    for (int i = 0; i < keep; ++i) {
      pm[i] = npm[i];
      std::memcpy(ws.info_bits[i], ws.tmp_info[i], kInfoBytes);
      for (int s = 0; s <= kMaxS; ++s) { l_own[i][s] = nlo[i][s]; b_own[i][s] = nbo[i][s]; }
    }
    std::memcpy(l_ref, nlr, sizeof(l_ref));
    std::memcpy(b_ref, nbr, sizeof(b_ref));
    n_paths = keep;
  };

  auto insert_cand = [&](int &keep, const Cand &c) {
    auto less = [](const Cand &a, const Cand &b) {
      if (a.metric != b.metric) return a.metric < b.metric;
      if (a.parent != b.parent) return a.parent < b.parent;
      return a.rank < b.rank;
    };
    if (keep < L) {
      int pos = keep++;
      while (pos > 0 && less(c, top[pos - 1])) { top[pos] = top[pos - 1]; --pos; }
      top[pos] = c;
    } else if (less(c, top[L - 1])) {
      int pos = L - 1;
      while (pos > 0 && less(c, top[pos - 1])) { top[pos] = top[pos - 1]; --pos; }
      top[pos] = c;
    }
  };

  for (uint16_t pc = 0u; pc < spec.tape_len; ++pc) {
    const V4TapeOp ins = spec.tape[pc];
    const int s = std::min(kMaxS, static_cast<int>(ins.stage));
    const int M = 1 << s;
    if (ins.op == 0u && s >= 1) {
      const int h = M >> 1;
      for (int p = 0; p < n_paths; ++p) {
        const int16_t *src = rd_llr(p, s);
        v4_polar_f_vec(src, src + h, wr_llr(p, s - 1), h);
      }
    } else if (ins.op == 1u && s >= 1) {
      const int h = M >> 1;
      for (int p = 0; p < n_paths; ++p) {
        const int16_t *src = rd_llr(p, s);
        v4_polar_g_vec(src, src + h, rd_beta(p, s - 1, 0u), wr_llr(p, s - 1), h);
      }
    } else if (ins.op == 2u && s >= 1 && s < kMaxS) {
      const int h = M >> 1;
      for (int p = 0; p < n_paths; ++p) {
        const uint8_t *bl = rd_beta(p, s - 1, 0u);
        const uint8_t *br = rd_beta(p, s - 1, 1u);
        uint8_t *dst = wr_beta(p, s, ins.side);
        for (int i = 0; i < h; ++i) { dst[i] = static_cast<uint8_t>(bl[i] ^ br[i]); dst[i + h] = br[i]; }
      }
    } else {
      const int sl = std::min(8, s);
      const int Ml = 1 << sl;
      const V4LeafKind lk = static_cast<V4LeafKind>(ins.leaf);
      if (lk == V4LeafKind::Rate0) {
        for (int p = 0; p < n_paths; ++p) {
          const int16_t *al = rd_llr(p, sl);
          int32_t pen = 0;
          for (int i = 0; i < Ml; ++i) if (al[i] < 0) pen -= static_cast<int32_t>(al[i]);
          pm[p] += pen;
          std::memset(wr_beta(p, sl, ins.side), 0, static_cast<size_t>(Ml));
        }
      } else if (lk == V4LeafKind::Rep) {
        int keep = 0;
        for (int p = 0; p < n_paths; ++p) {
          const int16_t *al = rd_llr(p, sl);
          int32_t pen0 = 0, pen1 = 0;
          for (int i = 0; i < Ml; ++i) { if (al[i] < 0) pen0 -= al[i]; else pen1 += al[i]; }
          insert_cand(keep, Cand{pm[p] + pen0, static_cast<uint8_t>(p), 0u, 0, -1, -1});
          insert_cand(keep, Cand{pm[p] + pen1, static_cast<uint8_t>(p), 1u, 1, -1, -1});
        }
        clone_survivors(keep);
        for (int i = 0; i < keep; ++i) {
          const uint8_t bit = static_cast<uint8_t>(top[i].f0);
          if (bit) ws.info_bits[i][info_pos >> 3u] |= static_cast<uint8_t>(1u << (info_pos & 7u));
          std::memset(wr_beta(i, sl, ins.side), bit, static_cast<size_t>(Ml));
        }
        ++info_pos;
      } else if (lk == V4LeafKind::Rate1) {
        int keep = 0;
        for (int p = 0; p < n_paths; ++p) {
          const int16_t *al = rd_llr(p, sl);
          int i0 = -1, i1 = -1, i2 = -1;
          int v0 = 1 << 30, v1 = 1 << 30, v2 = 1 << 30;
          for (int i = 0; i < Ml; ++i) {
            ws.hd_scratch[p][i] = (al[i] < 0) ? 1u : 0u;
            const int a = (al[i] < 0) ? -static_cast<int>(al[i]) : static_cast<int>(al[i]);
            if (a < v0) { v2 = v1; i2 = i1; v1 = v0; i1 = i0; v0 = a; i0 = i; }
            else if (a < v1) { v2 = v1; i2 = i1; v1 = a; i1 = i; }
            else if (a < v2) { v2 = a; i2 = i; }
          }
          insert_cand(keep, Cand{pm[p], static_cast<uint8_t>(p), 0u, -1, -1, -1});
          if (i0 >= 0) insert_cand(keep, Cand{pm[p] + v0, static_cast<uint8_t>(p), 1u, static_cast<int16_t>(i0), -1, -1});
          if (i1 >= 0) insert_cand(keep, Cand{pm[p] + v1, static_cast<uint8_t>(p), 2u, static_cast<int16_t>(i1), -1, -1});
          if (i0 >= 0 && i1 >= 0) insert_cand(keep, Cand{pm[p] + v0 + v1, static_cast<uint8_t>(p), 3u, static_cast<int16_t>(i0), static_cast<int16_t>(i1), -1});
          if (i2 >= 0) {
            insert_cand(keep, Cand{pm[p] + v2, static_cast<uint8_t>(p), 4u, static_cast<int16_t>(i2), -1, -1});
            insert_cand(keep, Cand{pm[p] + v0 + v2, static_cast<uint8_t>(p), 5u, static_cast<int16_t>(i0), static_cast<int16_t>(i2), -1});
            insert_cand(keep, Cand{pm[p] + v1 + v2, static_cast<uint8_t>(p), 6u, static_cast<int16_t>(i1), static_cast<int16_t>(i2), -1});
            insert_cand(keep, Cand{pm[p] + v0 + v1 + v2, static_cast<uint8_t>(p), 7u, static_cast<int16_t>(i0), static_cast<int16_t>(i1), static_cast<int16_t>(i2)});
          }
        }
        clone_survivors(keep);
        for (int i = 0; i < keep; ++i) {
          uint8_t *bt = wr_beta(i, sl, ins.side);
          std::memcpy(bt, ws.hd_scratch[top[i].parent], static_cast<size_t>(Ml));
          if (top[i].f0 >= 0) bt[top[i].f0] ^= 1u;
          if (top[i].f1 >= 0) bt[top[i].f1] ^= 1u;
          if (top[i].f2 >= 0) bt[top[i].f2] ^= 1u;
          std::memcpy(ws.leaf_u, bt, static_cast<size_t>(Ml));
          v4_polar_transform_bytes(ws.leaf_u, static_cast<unsigned>(Ml));
          for (int j = 0; j < Ml; ++j) {
            if (ws.leaf_u[j]) ws.info_bits[i][(info_pos + j) >> 3u] |= static_cast<uint8_t>(1u << ((info_pos + j) & 7u));
          }
        }
        info_pos += static_cast<unsigned>(Ml);
      } else {
        int keep = 0;
        for (int p = 0; p < n_paths; ++p) {
          const int16_t *al = rd_llr(p, sl);
          uint8_t par = 0u;
          int idx[4] = {-1, -1, -1, -1};
          int val[4] = {1 << 30, 1 << 30, 1 << 30, 1 << 30};
          for (int i = 0; i < Ml; ++i) {
            const uint8_t b = (al[i] < 0) ? 1u : 0u;
            ws.hd_scratch[p][i] = b; par ^= b;
            const int a = (al[i] < 0) ? -static_cast<int>(al[i]) : static_cast<int>(al[i]);
            for (int k = 0; k < 4; ++k) {
              if (a < val[k]) {
                for (int q = 3; q > k; --q) { val[q] = val[q - 1]; idx[q] = idx[q - 1]; }
                val[k] = a; idx[k] = i;
                break;
              }
            }
          }
          const int n_lr = std::min(Ml, 4);
          uint8_t rk = 0u;
          for (int mask = 0; mask < (1 << n_lr); ++mask) {
            int pop = 0, pen = 0;
            int16_t fs[4] = {-1, -1, -1, -1};
            for (int k = 0; k < n_lr; ++k) {
              if ((mask >> k) & 1) { fs[pop++] = static_cast<int16_t>(idx[k]); pen += val[k]; }
            }
            if ((pop & 1) != par) continue;
            if (pop <= 3) insert_cand(keep, Cand{pm[p] + pen, static_cast<uint8_t>(p), rk++, fs[0], fs[1], fs[2]});
          }
        }
        clone_survivors(keep);
        for (int i = 0; i < keep; ++i) {
          uint8_t *bt = wr_beta(i, sl, ins.side);
          std::memcpy(bt, ws.hd_scratch[top[i].parent], static_cast<size_t>(Ml));
          if (top[i].f0 >= 0) bt[top[i].f0] ^= 1u;
          if (top[i].f1 >= 0) bt[top[i].f1] ^= 1u;
          if (top[i].f2 >= 0) bt[top[i].f2] ^= 1u;
          std::memcpy(ws.leaf_u, bt, static_cast<size_t>(Ml));
          v4_polar_transform_bytes(ws.leaf_u, static_cast<unsigned>(Ml));
          for (int j = 1; j < Ml; ++j) {
            if (ws.leaf_u[j]) ws.info_bits[i][(info_pos + j - 1) >> 3u] |= static_cast<uint8_t>(1u << ((info_pos + j - 1) & 7u));
          }
        }
        info_pos += static_cast<unsigned>(Ml - 1);
      }
    }
  }
  for (int p = 0; p < n_paths; ++p) std::memcpy(out_cands[p], ws.info_bits[p], kInfoBytes);
  return static_cast<uint32_t>(n_paths);
}

// ============================================================================
// 3. SipHash-2-4 Authenticated Framing: Boot142, BootFar-A/B & Data (B8/H16/S2-4B)
// ============================================================================
static inline void v4_whiten_boot_bits(
    uint8_t shell, uint16_t unit_idx, uint8_t canonical_q_low3,
    uint8_t *bits_buf, uint16_t k_bits) noexcept {
  uint8_t in[9] = {'A', 'G', '4', 'B', shell,
                   static_cast<uint8_t>(unit_idx & 0xFFu),
                   static_cast<uint8_t>((unit_idx >> 8u) & 0xFFu),
                   canonical_q_low3, 0u};
  const uint16_t n_bytes = (k_bits + 7u) >> 3u;
  for (uint16_t off = 0u, ctr = 0u; off < n_bytes; off = static_cast<uint16_t>(off + 8u), ++ctr) {
    in[8] = static_cast<uint8_t>(ctr);
    const uint64_t m = v4_siphash24(kV4Subkeys.boot_wht, in, 9u);
    for (uint16_t b = 0u; b < 8u && (off + b) < n_bytes; ++b) {
      bits_buf[off + b] ^= static_cast<uint8_t>((m >> (b * 8u)) & 0xFFu);
    }
  }
  if ((k_bits & 7u) != 0u) bits_buf[n_bytes - 1u] &= static_cast<uint8_t>((1u << (k_bits & 7u)) - 1u);
}

static inline uint64_t v4_compute_boot_tag40(
    uint8_t domain, uint8_t shell, uint16_t unit_idx, uint8_t canonical_q_low3,
    uint8_t profile_id, uint16_t pay_bits, const uint8_t *pay_bytes) noexcept {
  uint8_t buf[36] = {};
  buf[0] = 'A'; buf[1] = 'G'; buf[2] = '4'; buf[3] = 'M';
  buf[4] = domain;
  buf[5] = 4u;
  buf[11] = canonical_q_low3;
  buf[15] = shell;
  buf[16] = static_cast<uint8_t>(unit_idx & 0xFFu);
  buf[17] = static_cast<uint8_t>((unit_idx >> 8u) & 0xFFu);
  buf[18] = profile_id;
  buf[19] = static_cast<uint8_t>(pay_bits & 0xFFu);
  const size_t pb = (pay_bits + 7u) >> 3u;
  std::memcpy(buf + 20, pay_bytes, pb);
  return v4_siphash24(kV4Subkeys.boot_mac, buf, 20u + pb) & 0xFFFFFFFFFFULL;
}

static inline void v4_whiten_data_bits(
    uint8_t tx_epoch8, uint16_t canonical_q12, uint8_t shell, uint16_t unit_idx,
    uint8_t profile_id, uint8_t *bits_buf, uint16_t k_bits) noexcept {
  uint8_t in[14] = {'A', 'G', '4', 'W', tx_epoch8,
                    static_cast<uint8_t>(canonical_q12 & 0xFFu),
                    static_cast<uint8_t>((canonical_q12 >> 8u) & 0xFFu),
                    shell,
                    static_cast<uint8_t>(unit_idx & 0xFFu),
                    static_cast<uint8_t>((unit_idx >> 8u) & 0xFFu),
                    profile_id, 0u, 0u, 0u};
  const uint16_t n_bytes = (k_bits + 7u) >> 3u;
  for (uint16_t off = 0u, ctr = 0u; off < n_bytes; off = static_cast<uint16_t>(off + 8u), ++ctr) {
    in[11] = static_cast<uint8_t>(ctr);
    const uint64_t m = v4_siphash24(kV4Subkeys.data_wht, in, 12u);
    for (uint16_t b = 0u; b < 8u && (off + b) < n_bytes; ++b) {
      bits_buf[off + b] ^= static_cast<uint8_t>((m >> (b * 8u)) & 0xFFu);
    }
  }
  if ((k_bits & 7u) != 0u) bits_buf[n_bytes - 1u] &= static_cast<uint8_t>((1u << (k_bits & 7u)) - 1u);
}

static inline uint64_t v4_compute_data_tag40(
    uint8_t tx_epoch8, uint16_t canonical_q12, uint8_t shell, uint16_t unit_idx,
    uint8_t profile_id, uint16_t pay_bits, const uint8_t *pay_bytes) noexcept {
  uint8_t buf[52] = {};
  buf[0] = 'A'; buf[1] = 'G'; buf[2] = '4'; buf[3] = 'M';
  buf[4] = kV4DomainData;
  buf[5] = 4u;
  buf[10] = tx_epoch8;
  buf[11] = static_cast<uint8_t>(canonical_q12 & 0xFFu);
  buf[12] = static_cast<uint8_t>((canonical_q12 >> 8u) & 0xFFu);
  buf[15] = shell;
  buf[16] = static_cast<uint8_t>(unit_idx & 0xFFu);
  buf[17] = static_cast<uint8_t>((unit_idx >> 8u) & 0xFFu);
  buf[18] = profile_id;
  buf[19] = static_cast<uint8_t>(pay_bits & 0xFFu);
  const size_t pb = (pay_bits + 7u) >> 3u;
  std::memcpy(buf + 20, pay_bytes, pb);
  return v4_siphash24(kV4Subkeys.data_mac, buf, 20u + pb) & 0xFFFFFFFFFFULL;
}

// Pack 102-bit descriptor D[0..101]:
//   [0..25]:  raw_fb (26 bits, covers 64 .. 33,554,496 B = full 32 MiB AIRGAP_MAX_TRANSFER_BYTES)
//   [26..57]: session_seed (32 bits)
//   [58..89]: full_fseq (32 bits; for BootFar this is F_8 = full_fseq & ~7u)
//   [90..97]: tx_epoch8 (8 bits)
//   [98..101]: 0x5u (version/schedule marker)
static inline void v4_serialize_desc102(
    uint32_t raw_fb, uint32_t tx_seed, uint32_t full_fseq_val, uint8_t tx_epoch8,
    uint32_t display_profile, uint8_t out_d13[13]) noexcept {
  std::memset(out_d13, 0, 13u);
  auto put_bits = [&](int bit_off, int width, uint64_t val) {
    for (int b = 0; b < width; ++b) {
      if ((val >> b) & 1ULL) {
        const int pos = bit_off + b;
        out_d13[pos >> 3] |= static_cast<uint8_t>(1u << (pos & 7));
      }
    }
  };
  put_bits(0,  26, raw_fb & 0x03FFFFFFu);
  put_bits(26, 32, tx_seed);
  put_bits(58, 32, full_fseq_val);
  put_bits(90, 8,  tx_epoch8);
  put_bits(98, 4,  (display_profile != 0u) ? 0x6u : 0x5u);
}

static inline bool v4_deserialize_desc102(
    const uint8_t d13[13], uint32_t &out_raw_fb, uint32_t &out_tx_seed,
    uint32_t &out_full_fseq, uint8_t &out_epoch8, uint32_t &out_display_profile) noexcept {
  auto get_bits = [&](int bit_off, int width) -> uint64_t {
    uint64_t v = 0ULL;
    for (int b = 0; b < width; ++b) {
      const int pos = bit_off + b;
      if ((d13[pos >> 3] >> (pos & 7)) & 1u) v |= (1ULL << b);
    }
    return v;
  };
  const uint64_t marker4 = get_bits(98, 4);
  if (marker4 != 0x5ULL && marker4 != 0x6ULL) return false;
  out_raw_fb          = static_cast<uint32_t>(get_bits(0, 26));
  out_tx_seed         = static_cast<uint32_t>(get_bits(26, 32));
  out_full_fseq       = static_cast<uint32_t>(get_bits(58, 32));
  out_epoch8          = static_cast<uint8_t>(get_bits(90, 8));
  out_display_profile = (marker4 == 0x6ULL) ? 1u : 0u;
  return true;
}

static inline void v4_encode_boot142_bpsk224(
    uint32_t raw_fb, uint32_t tx_seed, uint32_t full_fseq, uint8_t tx_epoch8,
    uint32_t display_profile, uint8_t shell, uint16_t unit_idx, int8_t out_bpsk224[224]) noexcept {
  uint8_t d13[13];
  v4_serialize_desc102(raw_fb, tx_seed, full_fseq, tx_epoch8, display_profile, d13);
  const uint8_t q_low3 = static_cast<uint8_t>(full_fseq & 7u);
  const uint64_t tag40 = v4_compute_boot_tag40(kV4DomainBoot142, shell, unit_idx, q_low3, kV4ProfBoot142, 102u, d13);
  uint8_t info18[18] = {};
  std::memcpy(info18, d13, 13u);
  for (uint16_t b = 0u; b < 40u; ++b) {
    if ((tag40 >> b) & 1ULL) {
      const uint16_t pos = static_cast<uint16_t>(102u + b);
      info18[pos >> 3u] |= static_cast<uint8_t>(1u << (pos & 7u));
    }
  }
  v4_whiten_boot_bits(shell, unit_idx, q_low3, info18, 142u);
  v4_encode_rm_polar_bpsk(kV4ProfBoot142, info18, out_bpsk224);
}

static inline bool v4_verify_boot142_cand(
    const uint8_t raw_info18[18], uint8_t shell, uint16_t unit_idx, uint8_t q_low3,
    V4ValidationBudget &budget, uint32_t &out_raw_fb, uint32_t &out_tx_seed,
    uint32_t &out_full_fseq, uint8_t &out_epoch8, uint32_t &out_display_profile) noexcept {
  if (!budget.consume()) return false;
  uint8_t tmp[18];
  std::memcpy(tmp, raw_info18, 18u);
  v4_whiten_boot_bits(shell, unit_idx, q_low3, tmp, 142u);
  uint64_t rx_tag = 0ULL;
  for (uint16_t b = 0u; b < 40u; ++b) {
    const uint16_t pos = static_cast<uint16_t>(102u + b);
    if ((tmp[pos >> 3u] >> (pos & 7u)) & 1u) rx_tag |= (1ULL << b);
  }
  uint8_t d13[13];
  std::memcpy(d13, tmp, 13u);
  d13[12] &= 0x3Fu;
  if (rx_tag != v4_compute_boot_tag40(kV4DomainBoot142, shell, unit_idx, q_low3, kV4ProfBoot142, 102u, d13)) {
    return false;
  }
  if (!v4_deserialize_desc102(d13, out_raw_fb, out_tx_seed, out_full_fseq, out_epoch8, out_display_profile)) {
    return false;
  }
  return ((out_full_fseq & 7u) == q_low3);
}

// Split BootFar-A (half=0) & BootFar-B (half=1) over 8-frame canonical epoch F_8 = full_fseq & ~7u
static inline void v4_encode_bootfar_bpsk224(
    uint32_t raw_fb, uint32_t tx_seed, uint32_t full_fseq, uint8_t tx_epoch8,
    uint32_t display_profile, uint8_t half_b, uint8_t shell, uint16_t unit_idx,
    int8_t out_bpsk224[224]) noexcept {
  const uint32_t f8 = full_fseq & ~7u;
  uint8_t d13[13];
  v4_serialize_desc102(raw_fb, tx_seed, f8, tx_epoch8, display_profile, d13);
  uint64_t data51 = 0ULL;
  const int base_bit = half_b ? 51 : 0;
  for (int b = 0; b < 51; ++b) {
    const int pos = base_bit + b;
    if ((d13[pos >> 3] >> (pos & 7)) & 1u) data51 |= (1ULL << b);
  }
  const uint64_t group12 = (f8 >> 3u) & 0xFFFULL;
  const uint64_t pay64 = data51 | (group12 << 51u) | (static_cast<uint64_t>(half_b & 1u) << 63u);
  uint8_t pay8[8];
  for (int i = 0; i < 8; ++i) pay8[i] = static_cast<uint8_t>((pay64 >> (i * 8)) & 0xFFu);

  const uint8_t q_low3 = (shell == 4u) ? static_cast<uint8_t>((full_fseq & 7u) & ~3u)
                                       : static_cast<uint8_t>(full_fseq & 7u);
  const uint8_t dom = half_b ? kV4DomainBootB : kV4DomainBootA;
  const uint64_t tag40 = v4_compute_boot_tag40(dom, shell, unit_idx, q_low3, kV4ProfB8, 64u, pay8);
  uint8_t info13[13] = {};
  std::memcpy(info13, pay8, 8u);
  for (int i = 0; i < 5; ++i) info13[8 + i] = static_cast<uint8_t>((tag40 >> (i * 8)) & 0xFFu);
  v4_whiten_boot_bits(shell, unit_idx, q_low3, info13, 104u);
  v4_encode_rm_polar_bpsk(kV4ProfB8, info13, out_bpsk224);
}

static inline bool v4_verify_bootfar_cand(
    const uint8_t raw_info13[13], uint8_t expected_half_b,
    uint8_t shell, uint16_t unit_idx, uint8_t q_low3, V4ValidationBudget &budget,
    uint64_t &out_data51, uint16_t &out_group12) noexcept {
  if (!budget.consume()) return false;
  uint8_t tmp[13];
  std::memcpy(tmp, raw_info13, 13u);
  const uint8_t cq3 = (shell == 4u) ? static_cast<uint8_t>(q_low3 & ~3u) : q_low3;
  v4_whiten_boot_bits(shell, unit_idx, cq3, tmp, 104u);
  const uint64_t pay64 = v4_load_le64(tmp);
  if (((pay64 >> 63u) & 1ULL) != (expected_half_b & 1ULL)) return false;
  uint64_t rx_tag = 0ULL;
  for (int i = 0; i < 5; ++i) rx_tag |= (static_cast<uint64_t>(tmp[8 + i]) << (i * 8));
  const uint8_t dom = expected_half_b ? kV4DomainBootB : kV4DomainBootA;
  if (rx_tag != v4_compute_boot_tag40(dom, shell, unit_idx, cq3, kV4ProfB8, 64u, tmp)) return false;
  out_data51  = pay64 & ((1ULL << 51u) - 1ULL);
  out_group12 = static_cast<uint16_t>((pay64 >> 51u) & 0xFFFULL);
  return true;
}

static inline bool v4_assemble_bootfar_pair(
    uint64_t data51_a, uint64_t data51_b, uint16_t group12, uint8_t obs_q_low3,
    uint32_t &out_raw_fb, uint32_t &out_tx_seed, uint32_t &out_full_fseq,
    uint8_t &out_epoch8, uint32_t &out_display_profile) noexcept {
  uint8_t d13[13] = {};
  for (int b = 0; b < 51; ++b) {
    if ((data51_a >> b) & 1ULL) d13[b >> 3] |= static_cast<uint8_t>(1u << (b & 7));
    if ((data51_b >> b) & 1ULL) {
      const int pos = 51 + b;
      d13[pos >> 3] |= static_cast<uint8_t>(1u << (pos & 7));
    }
  }
  uint32_t f8 = 0u;
  if (!v4_deserialize_desc102(d13, out_raw_fb, out_tx_seed, f8, out_epoch8, out_display_profile)) {
    return false;
  }
  if ((f8 & 7u) != 0u || ((f8 >> 3u) & 0xFFFu) != group12) return false;
  out_full_fseq = f8 | (obs_q_low3 & 7u);
  return true;
}

// Data units (B8 = 8B, H16 = 16B) with 40-bit SipHash-2-4
static inline void v4_encode_data_bpsk(
    uint8_t profile_id, const uint8_t *pay_bytes, uint8_t tx_epoch8,
    uint16_t canonical_q12, uint8_t shell, uint16_t unit_idx, int8_t *out_bpsk) noexcept {
  const uint16_t pay_bits = (profile_id == kV4ProfB8) ? 64u : 128u;
  const uint16_t pb = pay_bits >> 3u;
  uint8_t info[38] = {};
  std::memcpy(info, pay_bytes, pb);
  const uint64_t tag40 = v4_compute_data_tag40(tx_epoch8, canonical_q12, shell, unit_idx, profile_id, pay_bits, pay_bytes);
  for (int i = 0; i < 5; ++i) info[pb + i] = static_cast<uint8_t>((tag40 >> (i * 8)) & 0xFFu);
  v4_whiten_data_bits(tx_epoch8, canonical_q12, shell, unit_idx, profile_id, info, static_cast<uint16_t>(pay_bits + 40u));
  v4_encode_rm_polar_bpsk(profile_id, info, out_bpsk);
}

static inline bool v4_verify_data_cand(
    uint8_t profile_id, const uint8_t *raw_info, uint8_t tx_epoch8,
    uint16_t canonical_q12, uint8_t shell, uint16_t unit_idx,
    V4ValidationBudget &budget, uint8_t *out_pay_bytes) noexcept {
  if (!budget.consume()) return false;
  const uint16_t pay_bits = (profile_id == kV4ProfB8) ? 64u : 128u;
  const uint16_t pb = pay_bits >> 3u;
  uint8_t tmp[38];
  std::memcpy(tmp, raw_info, pb + 5u);
  v4_whiten_data_bits(tx_epoch8, canonical_q12, shell, unit_idx, profile_id, tmp, static_cast<uint16_t>(pay_bits + 40u));
  uint64_t rx_tag = 0ULL;
  for (int i = 0; i < 5; ++i) rx_tag |= (static_cast<uint64_t>(tmp[pb + i]) << (i * 8));
  if (rx_tag != v4_compute_data_tag40(tx_epoch8, canonical_q12, shell, unit_idx, profile_id, pay_bits, tmp)) {
    return false;
  }
  std::memcpy(out_pay_bytes, tmp, pb);
  return true;
}

// ============================================================================
// 4. Water-Filled 5-Shell Schedule + Universal / Fast IPS-OLED S2 Profiles
// ============================================================================
enum class V4UnitKind : uint8_t {
  Boot142     = 0, // 224b Boot142 (S0, S1, S2-Sub0 on bootstrap tiles)
  BootFarA    = 1, // 224b BootFar-A (Sm1, Sfar)
  BootFarB    = 2, // 224b BootFar-B (Sm1, Sfar)
  Data8B_B8   = 3, // 224b RM-Polar B8 (1 x 8B slice: Sm1, Sfar, S0-checkerboard, S2-Sub1 anchors)
  Data16B_H16 = 4  // 224b RM-Polar H16 (2 x 8B slices: S0-checkerboard, S1, S2)
};

static inline bool v4_is_bootstrap_kind(V4UnitKind uk) noexcept {
  return (uk == V4UnitKind::Boot142) || (uk == V4UnitKind::BootFarA) || (uk == V4UnitKind::BootFarB);
}

static inline uint8_t v4_polar_profile_for_kind(V4UnitKind uk) noexcept {
  if (uk == V4UnitKind::Boot142) return kV4ProfBoot142;
  if (uk == V4UnitKind::Data16B_H16) return kV4ProfH16;
  return kV4ProfB8;
}

// Bootstrap positions depend ONLY on (q12 & 7u, shell_kind, uidx) -> invariant to 512-epoch & display_profile!
constexpr V4UnitKind v4_classify_unit(
    uint32_t fseq_any, uint32_t shell_kind, uint32_t uidx, uint32_t display_profile = 0u) noexcept {
  const uint32_t r3 = fseq_any & 7u;
  if (shell_kind == 4u) {
    const uint32_t r_bit = (r3 >> 2u) & 1u;
    if (uidx == r_bit) return (r_bit == 0u) ? V4UnitKind::BootFarA : V4UnitKind::BootFarB;
    return V4UnitKind::Data8B_B8;
  }
  if (shell_kind == 3u) {
    const uint32_t m18 = (uidx + r3 * 5u) % 18u;
    if (m18 == 0u) return V4UnitKind::BootFarA;
    if (m18 == 9u) return V4UnitKind::BootFarB;
    return V4UnitKind::Data8B_B8;
  }
  if (shell_kind == 0u) {
    if (((uidx + r3 * 3u) % 13u) == 0u) return V4UnitKind::Boot142;
    return (((uidx + r3) & 1u) == 0u) ? V4UnitKind::Data16B_H16 : V4UnitKind::Data8B_B8;
  }
  if (shell_kind == 1u) {
    if (((uidx + r3 * 5u) % 19u) == 0u) return V4UnitKind::Boot142;
    return V4UnitKind::Data16B_H16;
  }
  // S2 (390 tiles x 2 halves = 780 sub-units):
  // - UNIVERSAL (0): Period-2 H16/B8 on S2-Sub1 (28 B/tile, immune to 18 ms VA-LCD smear)
  // - FAST_IPS_OLED (1): Dual-H16 on all data tiles (32 B/tile, self-signaled via Boot142 marker 0x6)
  const uint32_t tidx = uidx >> 1u;
  if (((tidx + r3 * 7u) % 23u) == 0u) {
    return ((uidx & 1u) == 0u) ? V4UnitKind::Boot142 : V4UnitKind::Data8B_B8;
  }
  if ((uidx & 1u) == 0u || display_profile != 0u) return V4UnitKind::Data16B_H16;
  return (((tidx + r3) & 1u) == 0u) ? V4UnitKind::Data16B_H16 : V4UnitKind::Data8B_B8;
}

static constexpr uint32_t kV4MaxSlicePktId = 0xFFFFFFE0u;

constexpr uint32_t v4_count_mult(uint32_t n, uint32_t a, uint32_t M) noexcept {
  if (n == 0u) return 0u;
  const uint32_t am = a % M;
  return (n - 1u + am) / M + ((am == 0u) ? 1u : 0u);
}

struct V4CompactSliceLut {
  uint8_t  s0_rel_off[8][91];
  uint8_t  sfar_rel_off[8][18];
  uint16_t base_s1[32];
  uint16_t base_s2_sub0[32];
  uint16_t base_s2_sub1_h16[32];
  uint16_t base_s2_sub1_b8[32];
};

constexpr uint32_t v4_s2_crt_a46(uint32_t r3) noexcept {
  const uint32_t b23 = (r3 * 7u) % 23u;
  return ((b23 & 1u) == (r3 & 1u)) ? b23 : (b23 + 23u);
}

constexpr uint32_t v4_s2_sub1_h16_before(uint32_t tidx, uint32_t r3, uint32_t display_profile) noexcept {
  if (display_profile != 0u) {
    return tidx - v4_count_mult(tidx, r3 * 7u, 23u);
  }
  return v4_count_mult(tidx, r3, 2u) - v4_count_mult(tidx, v4_s2_crt_a46(r3), 46u);
}

consteval V4CompactSliceLut build_v4_compact_slice_lut() noexcept {
  V4CompactSliceLut C{};
  for (uint32_t r3 = 0u; r3 < 8u; ++r3) {
    uint8_t cur0 = 0u;
    for (uint32_t h = 0u; h < 91u; ++h) {
      if (v4_classify_unit(r3, 0u, h, 0u) == V4UnitKind::Data16B_H16) {
        C.s0_rel_off[r3][h] = cur0;
        cur0 = static_cast<uint8_t>(cur0 + 2u);
      }
    }
    for (uint32_t h = 0u; h < 91u; ++h) {
      if (v4_classify_unit(r3, 0u, h, 0u) == V4UnitKind::Data8B_B8) {
        C.s0_rel_off[r3][h] = cur0;
        cur0 = static_cast<uint8_t>(cur0 + 1u);
      }
    }
    uint8_t curf = 0u;
    for (uint32_t q = 0u; q < 18u; ++q) {
      if (v4_classify_unit(r3, 3u, q, 0u) == V4UnitKind::Data8B_B8) {
        C.sfar_rel_off[r3][q] = curf;
        curf = static_cast<uint8_t>(curf + 1u);
      }
    }
  }
  for (uint32_t st = 0u; st < 32u; ++st) {
    const uint32_t dp = (st >> 4u) & 1u;
    const bool is_far = ((st >> 3u) & 1u) != 0u;
    const uint32_t r3 = st & 7u;
    uint16_t cur = ((r3 & 3u) == 0u) ? 2u : 0u;
    if (is_far) {
      cur = static_cast<uint16_t>(cur + 16u);
    } else {
      for (uint32_t h = 0u; h < 91u; ++h) {
        const V4UnitKind uk = v4_classify_unit(r3, 0u, h, dp);
        if (uk == V4UnitKind::Data16B_H16) cur = static_cast<uint16_t>(cur + 2u);
        else if (uk == V4UnitKind::Data8B_B8) cur = static_cast<uint16_t>(cur + 1u);
      }
    }
    C.base_s1[st] = cur;
    const uint32_t s1_man = v4_count_mult(195u, r3 * 5u, 19u);
    cur = static_cast<uint16_t>(cur + 2u * (195u - s1_man));
    C.base_s2_sub0[st] = cur;
    const uint32_t s2_boot_tiles = v4_count_mult(390u, r3 * 7u, 23u);
    cur = static_cast<uint16_t>(cur + 2u * (390u - s2_boot_tiles));
    C.base_s2_sub1_h16[st] = cur;
    const uint32_t s2_sub1_h16_n = v4_s2_sub1_h16_before(390u, r3, dp);
    cur = static_cast<uint16_t>(cur + 2u * s2_sub1_h16_n);
    C.base_s2_sub1_b8[st] = cur;
    const uint32_t s2_sub1_b8_n = 390u - s2_sub1_h16_n;
    if (cur + s2_sub1_b8_n > 2047u) __builtin_trap();
  }
  return C;
}

inline constexpr V4CompactSliceLut kV4CompactSlice = build_v4_compact_slice_lut();

constexpr uint32_t v4_lookup_slice_off(uint32_t st, uint32_t shell_kind, uint32_t uidx) noexcept {
  const uint32_t dp = (st >> 4u) & 1u;
  const uint32_t r3 = st & 7u;
  const uint32_t sm1_n = ((r3 & 3u) == 0u) ? 2u : 0u;
  if (shell_kind == 4u) {
    if ((r3 & 3u) != 0u) return 0u;
    const uint32_t m_idx = (r3 >> 2u) & 1u;
    return uidx - ((uidx > m_idx) ? 1u : 0u);
  }
  if (shell_kind == 3u) {
    return sm1_n + kV4CompactSlice.sfar_rel_off[r3][uidx];
  }
  if (shell_kind == 0u) {
    return sm1_n + kV4CompactSlice.s0_rel_off[r3][uidx];
  }
  if (shell_kind == 1u) {
    return kV4CompactSlice.base_s1[st] + 2u * (uidx - v4_count_mult(uidx, r3 * 5u, 19u));
  }
  const uint32_t tidx = uidx >> 1u;
  if ((uidx & 1u) == 0u) {
    return kV4CompactSlice.base_s2_sub0[st] + 2u * (tidx - v4_count_mult(tidx, r3 * 7u, 23u));
  }
  const uint32_t h16_bef = v4_s2_sub1_h16_before(tidx, r3, dp);
  if (v4_classify_unit(r3, 2u, uidx, dp) == V4UnitKind::Data16B_H16) {
    return kV4CompactSlice.base_s2_sub1_h16[st] + 2u * h16_bef;
  }
  return kV4CompactSlice.base_s2_sub1_b8[st] + (tidx - h16_bef);
}

consteval bool verify_v4_compact_slice_lut_exact(uint32_t st_begin, uint32_t st_end) noexcept {
  for (uint32_t st = st_begin; st < st_end; ++st) {
    const uint32_t dp = (st >> 4u) & 1u;
    const bool is_far = ((st >> 3u) & 1u) != 0u;
    const uint32_t r3 = st & 7u;
    uint32_t cur = 0u;
    if ((r3 & 3u) == 0u) {
      for (uint32_t u = 0u; u < 3u; ++u) {
        if (v4_classify_unit(r3, 4u, u, dp) == V4UnitKind::Data8B_B8) {
          if (v4_lookup_slice_off(st, 4u, u) != cur) return false;
          ++cur;
        }
      }
    }
    if (is_far) {
      for (uint32_t q = 0u; q < 18u; ++q) {
        if (v4_classify_unit(r3, 3u, q, dp) == V4UnitKind::Data8B_B8) {
          if (v4_lookup_slice_off(st, 3u, q) != cur) return false;
          ++cur;
        }
      }
    } else {
      for (uint32_t h = 0u; h < 91u; ++h) {
        if (v4_classify_unit(r3, 0u, h, dp) == V4UnitKind::Data16B_H16) {
          if (v4_lookup_slice_off(st, 0u, h) != cur) return false;
          cur += 2u;
        }
      }
      for (uint32_t h = 0u; h < 91u; ++h) {
        if (v4_classify_unit(r3, 0u, h, dp) == V4UnitKind::Data8B_B8) {
          if (v4_lookup_slice_off(st, 0u, h) != cur) return false;
          ++cur;
        }
      }
    }
    for (uint32_t u = 0u; u < 195u; ++u) {
      if (v4_classify_unit(r3, 1u, u, dp) == V4UnitKind::Data16B_H16) {
        if (v4_lookup_slice_off(st, 1u, u) != cur) return false;
        cur += 2u;
      }
    }
    for (uint32_t t = 0u; t < 390u; ++t) {
      const uint32_t u0 = t * 2u;
      if (v4_classify_unit(r3, 2u, u0, dp) == V4UnitKind::Data16B_H16) {
        if (v4_lookup_slice_off(st, 2u, u0) != cur) return false;
        cur += 2u;
      }
    }
    for (uint32_t t = 0u; t < 390u; ++t) {
      const uint32_t u1 = t * 2u + 1u;
      if (v4_classify_unit(r3, 2u, u1, dp) == V4UnitKind::Data16B_H16) {
        if (v4_lookup_slice_off(st, 2u, u1) != cur) return false;
        cur += 2u;
      }
    }
    for (uint32_t t = 0u; t < 390u; ++t) {
      const uint32_t u1 = t * 2u + 1u;
      if (v4_classify_unit(r3, 2u, u1, dp) == V4UnitKind::Data8B_B8) {
        if (v4_lookup_slice_off(st, 2u, u1) != cur) return false;
        ++cur;
      }
    }
    if (cur > 2047u) return false;
  }
  return true;
}
static_assert(verify_v4_compact_slice_lut_exact(0u, 16u), "Compact slice offset LUT (Universal) must be 100% gap-free");
static_assert(verify_v4_compact_slice_lut_exact(16u, 32u), "Compact slice offset LUT (Fast IPS/OLED) must be 100% gap-free");

static inline uint32_t v4_alloc_slice_pid0(
    uint32_t full_fseq, uint32_t shell_kind, uint32_t uidx,
    uint32_t slices_per_blk, uint32_t display_profile = 0u) noexcept {
  (void)slices_per_blk;
  const uint32_t fseq21 = full_fseq & 0x1FFFFFu;
  const uint32_t q12 = fseq21 & 4095u;
  const uint32_t st = ((display_profile != 0u) ? 16u : 0u) |
                      (((q12 % 3u) == 0u) ? 8u : 0u) |
                      (q12 & 7u);
  const uint32_t off = v4_lookup_slice_off(st, shell_kind, uidx);
  return (fseq21 << 11u) + off;
}

} // namespace airgap::v4inner

#endif /* PURRFEC_AIRGAP_V4_POLAR_HPP */
