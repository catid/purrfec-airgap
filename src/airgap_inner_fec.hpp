/*
 * purrfec-airgap (AIRGAP_1.0) — Inner Soft-Decision Bobcat 2.0.0 + SipHash-2-4 Framing Engine
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Architecture:
 *   - 40-bit Non-Affine Keyed SipHash-2-4 Integrity + Whitening (RFC KAT 0x726fdb47dd0e0e31)
 *   - Zero-Epoch-Search Bootstrap: Boot142 (S0/S1/S2) & Split BootFar-A/B (Sm1/Sfar)
 *   - Bobcat 2.0.0 Tail-Biting Inner Profiles (<= 32 KiB L1 scratch, BOBCAT_FLAG_GREEDY_ONLY fast-path):
 *       B8      (224, 104): 64-bit payload + 40-bit SipHash-2-4
 *       Boot142 (224, 142): 102-bit session descriptor + 40-bit SipHash-2-4
 *       H16     (224, 168): 128-bit payload + 40-bit SipHash-2-4
 *   - Outlier-immune Winsorized-L1 integer Q4 LLR calibration
 *   - Gap-free consteval 5-shell fountain slice allocator (Universal & Fast IPS/OLED profiles)
 *   - 0 Heap Allocs, 0 B .bss, 100% bit-exact across AVX-512, AVX2, ARMv8.0-A NEON, WASM SIMD128 & Scalar
 */

#ifndef PURRFEC_AIRGAP_INNER_FEC_HPP
#define PURRFEC_AIRGAP_INNER_FEC_HPP

#include "bobcat/bobcat.h"

static_assert(BOBCAT_ABI_VERSION == 0x00020000u, "Bobcat 2.0.0 required");

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace airgap::inner {

// ============================================================================
// 1. Standard SipHash-2-4 (40-bit Non-Affine Integrity & Whitening)
// ============================================================================
constexpr uint64_t rotl64(uint64_t x, unsigned b) noexcept {
  return (x << b) | (x >> (64u - b));
}

constexpr uint64_t load_le64(const uint8_t *p) noexcept {
  return static_cast<uint64_t>(p[0]) |
         (static_cast<uint64_t>(p[1]) << 8u) |
         (static_cast<uint64_t>(p[2]) << 16u) |
         (static_cast<uint64_t>(p[3]) << 24u) |
         (static_cast<uint64_t>(p[4]) << 32u) |
         (static_cast<uint64_t>(p[5]) << 40u) |
         (static_cast<uint64_t>(p[6]) << 48u) |
         (static_cast<uint64_t>(p[7]) << 56u);
}

constexpr void sipround(uint64_t &lane0, uint64_t &lane1, uint64_t &lane2, uint64_t &lane3) noexcept {
  lane0 += lane1; lane1 = rotl64(lane1, 13u); lane1 ^= lane0; lane0 = rotl64(lane0, 32u);
  lane2 += lane3; lane3 = rotl64(lane3, 16u); lane3 ^= lane2;
  lane0 += lane3; lane3 = rotl64(lane3, 21u); lane3 ^= lane0;
  lane2 += lane1; lane1 = rotl64(lane1, 17u); lane1 ^= lane2; lane2 = rotl64(lane2, 32u);
}

constexpr uint64_t siphash24(const uint8_t key[16], const uint8_t *in, size_t inlen) noexcept {
  const uint64_t k0 = load_le64(key);
  const uint64_t k1 = load_le64(key + 8);
  uint64_t lane0 = 0x736f6d6570736575ULL ^ k0;
  uint64_t lane1 = 0x646f72616e646f6dULL ^ k1;
  uint64_t lane2 = 0x6c7967656e657261ULL ^ k0;
  uint64_t lane3 = 0x7465646279746573ULL ^ k1;

  const size_t blocks = inlen >> 3u;
  for (size_t i = 0; i < blocks; ++i) {
    const uint64_t m = load_le64(in + i * 8u);
    lane3 ^= m;
    sipround(lane0, lane1, lane2, lane3);
    sipround(lane0, lane1, lane2, lane3);
    lane0 ^= m;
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
  lane3 ^= b;
  sipround(lane0, lane1, lane2, lane3);
  sipround(lane0, lane1, lane2, lane3);
  lane0 ^= b;
  lane2 ^= 0xFFULL;
  sipround(lane0, lane1, lane2, lane3);
  sipround(lane0, lane1, lane2, lane3);
  sipround(lane0, lane1, lane2, lane3);
  sipround(lane0, lane1, lane2, lane3);
  return lane0 ^ lane1 ^ lane2 ^ lane3;
}

consteval bool verify_siphash24_kat() noexcept {
  uint8_t k[16] = {};
  for (int i = 0; i < 16; ++i) k[i] = static_cast<uint8_t>(i);
  uint8_t empty[1] = {0};
  return siphash24(k, empty, 0u) == 0x726fdb47dd0e0e31ULL;
}
static_assert(verify_siphash24_kat(), "SipHash-2-4 RFC KAT must match 0x726fdb47dd0e0e31");

struct ValidationBudget {
  uint8_t remaining = 64u;
  bool consume() noexcept {
    if (remaining == 0u) return false;
    --remaining;
    return true;
  }
};

struct DerivedKeys {
  uint8_t boot_mac[16];
  uint8_t boot_wht[16];
  uint8_t data_mac[16];
  uint8_t data_wht[16];
};

// "AG1PUBKEY2026V1!"
inline constexpr uint8_t kPublicMasterKey[16] = {
    0x41, 0x47, 0x31, 0x50, 0x55, 0x42, 0x4b, 0x45,
    0x59, 0x32, 0x30, 0x32, 0x36, 0x56, 0x31, 0x21
};

consteval DerivedKeys build_public_subkeys() noexcept {
  DerivedKeys K{};
  auto derive_one = [](uint8_t purpose, uint8_t dst[16]) {
    uint8_t msg[10] = {'A', 'G', '1', 'K', purpose, 0u, 0u, 0u, 0u, 0u};
    const uint64_t w0 = siphash24(kPublicMasterKey, msg, 10u);
    msg[9] = 1u;
    const uint64_t w1 = siphash24(kPublicMasterKey, msg, 10u);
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

inline constexpr DerivedKeys kSubkeys = build_public_subkeys();

static constexpr uint8_t kDomainData    = 0x10u;
static constexpr uint8_t kDomainBoot142 = 0x20u;
static constexpr uint8_t kDomainBootA   = 0x21u;
static constexpr uint8_t kDomainBootB   = 0x22u;

// ============================================================================
// 2. Bobcat 2.0.0 Inner Profiles, <= 32 KiB L1 Workspace & Winsorized-L1 Q4 LLRs
// ============================================================================
enum : uint8_t {
  kProfB8      = 0u, // (224, 104):  64-bit payload + 40-bit SipHash-2-4
  kProfBoot142 = 1u, // (224, 142): 102-bit session descriptor + 40-bit SipHash-2-4
  kProfH16     = 2u  // (224, 168): 128-bit payload + 40-bit SipHash-2-4
};

struct InnerProfileSpec {
  uint16_t N;
  uint16_t K_info;
  uint8_t  info_bytes;
};

inline constexpr InnerProfileSpec kInnerSpecs[3] = {
    {224u, 104u, 13u},
    {224u, 142u, 18u},
    {224u, 168u, 21u},
};

// One immutable plan per profile, outside the receiver's transient image buffers.
struct alignas(BOBCAT_WORKSPACE_ALIGN) InnerPlans {
  // Covers the shared 2048-bit build (with H16 dual-OSD table) as well as the standalone 256-bit build.
  static constexpr size_t capacity = 9216;
  static_assert(capacity % BOBCAT_WORKSPACE_ALIGN == 0);
  uint8_t data[3][capacity];

  bool init() noexcept {
    constexpr uint64_t wire[] = {
        0xf971c3e9bb165c6fULL, 0x10d5100d2db8acbeULL, 0x06829a4abcd63f53ULL};
    for (unsigned i = 0; i < 3; ++i) {
      const auto &s = kInnerSpecs[i];
      const auto bytes = bobcat_plan_bytes(s.N, s.K_info);
      if (!bytes || bytes > capacity || bobcat_wire_fingerprint(s.N, s.K_info) != wire[i] ||
          bobcat_fec_plan_init(s.N, s.K_info, data[i], bytes) != BOBCAT_OK) return false;
    }
    return true;
  }
};

struct alignas(64) InnerFecWorkspace {
  static constexpr size_t   kBobcatScratchBytes = BOBCAT_SCRATCH_MAX_DEFAULT_BYTES;
  static constexpr uint32_t kBobcatDecodeFlags  = 0u;

  alignas(64) uint8_t bobcat_scratch[kBobcatScratchBytes];
  int8_t  llr_q4[224];
  uint8_t dec_cands[8][38];
};
static_assert(alignof(InnerFecWorkspace) % BOBCAT_WORKSPACE_ALIGN == 0);
static_assert(offsetof(InnerFecWorkspace, bobcat_scratch) % BOBCAT_WORKSPACE_ALIGN == 0);

// Validate the decode paths once, before accepting a receiver arena.
inline bool inner_workspace_supported() noexcept {
  constexpr auto flags = InnerFecWorkspace::kBobcatDecodeFlags;
  if (bobcat_workspace_alignment() != BOBCAT_WORKSPACE_ALIGN) return false;
  for (const auto &spec : kInnerSpecs) {
    const auto fits = [&](bobcat_effort_t effort, uint32_t options) {
      const auto bytes = bobcat_scratch_bytes(spec.N, spec.K_info, effort, options);
      return bytes && bytes <= InnerFecWorkspace::kBobcatScratchBytes;
    };
    if (!fits(BOBCAT_EFFORT_ULTRA_FAST, flags | BOBCAT_FLAG_GREEDY_ONLY) ||
        !fits(BOBCAT_EFFORT_ULTRA_FAST, flags) ||
        !fits(BOBCAT_EFFORT_FAST, flags)) return false;
  }
  return true;
}

inline bool decode_inner(const InnerPlans &plans, InnerFecWorkspace &ws, uint8_t profile,
                         const bobcat_decode_opts_t &opts, uint8_t *out, bobcat_diag_t *diag) noexcept {
  return profile < 3 && bobcat_decode_soft_with_plan(plans.data[profile], ws.llr_q4, &opts,
      ws.bobcat_scratch, sizeof(ws.bobcat_scratch), out, diag) == BOBCAT_OK;
}

// Outlier-immune Winsorized-L1 Q4 LLR calibration for int16_t MRC units (Sm1, Sfar, S0, S1)
static inline bool prep_bobcat_llr_q4_i16(const int16_t *src, int8_t *out_q4) noexcept {
  uint32_t sum_abs = 0u, nz_cnt = 0u;
  for (uint32_t i = 0u; i < 224u; ++i) {
    const int32_t v = static_cast<int32_t>(src[i]);
    const uint32_t a = static_cast<uint32_t>((v < 0) ? -v : v);
    sum_abs += a;
    nz_cnt += (a != 0u) ? 1u : 0u;
  }
  if (sum_abs < 64u || nz_cnt == 0u) return false;
  const uint32_t cap0 = std::max<uint32_t>(1u, sum_abs / nz_cnt) * 3u;
  uint32_t win_sum = 0u;
  for (uint32_t i = 0u; i < 224u; ++i) {
    const int32_t v = static_cast<int32_t>(src[i]);
    const uint32_t a = static_cast<uint32_t>((v < 0) ? -v : v);
    if (a != 0u) win_sum += (a < cap0) ? a : cap0;
  }
  const uint32_t m_clean = std::max<uint32_t>(1u, win_sum / nz_cnt);
  const uint64_t inv_q20 = (uint64_t{128} << 20u) / m_clean;
  for (uint32_t i = 0u; i < 224u; ++i) {
    const int32_t v = static_cast<int32_t>(src[i]);
    const uint32_t a = static_cast<uint32_t>((v < 0) ? -v : v);
    const int32_t as = static_cast<int32_t>(std::min<uint64_t>(448ULL, (static_cast<uint64_t>(a) * inv_q20) >> 20u));
    const int32_t scaled = (v < 0) ? -as : as;
    int32_t q4 = (scaled * 5) >> 3;
    if (q4 > 127) q4 = 127;
    else if (q4 < -127) q4 = -127;
    out_q4[i] = static_cast<int8_t>(q4);
  }
  return true;
}

// Outlier-immune Winsorized-L1 Q4 LLR calibration for int8_t fine-shell units (S2)
static inline bool prep_bobcat_llr_q4_s2(const int8_t *src0, int8_t *out_q4) noexcept {
  uint32_t sum_abs = 0u, nz_cnt = 0u;
  auto rd = [&](uint32_t i) noexcept -> int32_t {
    const int8_t v = src0[i];
    return (v == -128) ? -127 : static_cast<int32_t>(v);
  };
  for (uint32_t i = 0u; i < 224u; ++i) {
    const int32_t v = rd(i);
    const uint32_t a = static_cast<uint32_t>((v < 0) ? -v : v);
    if (a != 0u) {
      sum_abs += a;
      ++nz_cnt;
    }
  }
  if (nz_cnt == 0u) return false;
  const uint32_t cap0 = std::max<uint32_t>(1u, sum_abs / nz_cnt) * 3u;
  uint32_t win_sum = 0u;
  for (uint32_t i = 0u; i < 224u; ++i) {
    const int32_t v = rd(i);
    const uint32_t a = static_cast<uint32_t>((v < 0) ? -v : v);
    if (a != 0u) win_sum += (a < cap0) ? a : cap0;
  }
  const uint32_t m_clean = std::max<uint32_t>(1u, win_sum / nz_cnt);
  const uint32_t inv_q15 = (128u << 15u) / m_clean;
  for (uint32_t i = 0u; i < 224u; ++i) {
    const int32_t v = rd(i);
    const uint32_t a = static_cast<uint32_t>((v < 0) ? -v : v);
    const int32_t as = static_cast<int32_t>(std::min<uint32_t>(448u, (a * inv_q15) >> 15u));
    const int32_t scaled = (v < 0) ? -as : as;
    int32_t q4 = (scaled * 5) >> 3;
    if (q4 > 127) q4 = 127;
    else if (q4 < -127) q4 = -127;
    out_q4[i] = static_cast<int8_t>(q4);
  }
  return true;
}

static inline void encode_bobcat_bpsk224(
    const InnerPlans &plans, uint8_t profile_id, const uint8_t *info_bytes, int8_t out_bpsk[224]) noexcept {
  uint8_t cw[28] = {};
  (void)bobcat_encode_with_plan(plans.data[profile_id], info_bytes, cw);
  for (uint16_t p = 0u; p < 224u; ++p) {
    out_bpsk[p] = ((cw[p >> 3u] >> (p & 7u)) & 1u) ? int8_t{-1} : int8_t{+1};
  }
}

#if !defined(AIRGAP_NOINLINE)
#  if defined(_MSC_VER) && !defined(__clang__)
#    define AIRGAP_NOINLINE __declspec(noinline)
#  else
#    define AIRGAP_NOINLINE __attribute__((noinline))
#  endif
#endif

[[maybe_unused]] AIRGAP_NOINLINE static void encode_bobcat_packed_bits28(
    const InnerPlans &plans, uint8_t profile_id, const uint8_t *info_bytes, uint8_t out_bits28[28]) noexcept {
  std::memset(out_bits28, 0, 28u);
  (void)bobcat_encode_with_plan(plans.data[profile_id], info_bytes, out_bits28);
}

// ============================================================================
// 3. SipHash-2-4 Authenticated Framing: Boot142, BootFar-A/B & Data (B8/H16)
// ============================================================================
static inline void whiten_boot_bits(
    uint8_t shell, uint16_t unit_idx, uint8_t canonical_q_low3,
    uint8_t *bits_buf, uint16_t k_bits) noexcept {
  uint8_t in[9] = {'A', 'G', '1', 'B', shell,
                   static_cast<uint8_t>(unit_idx & 0xFFu),
                   static_cast<uint8_t>((unit_idx >> 8u) & 0xFFu),
                   canonical_q_low3, 0u};
  const uint16_t n_bytes = (k_bits + 7u) >> 3u;
  for (uint16_t off = 0u, ctr = 0u; off < n_bytes; off = static_cast<uint16_t>(off + 8u), ++ctr) {
    in[8] = static_cast<uint8_t>(ctr);
    const uint64_t m = siphash24(kSubkeys.boot_wht, in, 9u);
    for (uint16_t b = 0u; b < 8u && (off + b) < n_bytes; ++b) {
      bits_buf[off + b] ^= static_cast<uint8_t>((m >> (b * 8u)) & 0xFFu);
    }
  }
  if ((k_bits & 7u) != 0u) bits_buf[n_bytes - 1u] &= static_cast<uint8_t>((1u << (k_bits & 7u)) - 1u);
}

static inline uint64_t compute_boot_tag40(
    uint8_t domain, uint8_t shell, uint16_t unit_idx, uint8_t canonical_q_low3,
    uint8_t profile_id, uint16_t pay_bits, const uint8_t *pay_bytes) noexcept {
  uint8_t buf[36] = {};
  buf[0] = 'A'; buf[1] = 'G'; buf[2] = '1'; buf[3] = 'M';
  buf[4] = domain;
  buf[5] = 1u;
  buf[11] = canonical_q_low3;
  buf[15] = shell;
  buf[16] = static_cast<uint8_t>(unit_idx & 0xFFu);
  buf[17] = static_cast<uint8_t>((unit_idx >> 8u) & 0xFFu);
  buf[18] = profile_id;
  buf[19] = static_cast<uint8_t>(pay_bits & 0xFFu);
  const size_t pb = (pay_bits + 7u) >> 3u;
  std::memcpy(buf + 20, pay_bytes, pb);
  return siphash24(kSubkeys.boot_mac, buf, 20u + pb) & 0xFFFFFFFFFFULL;
}

static inline void whiten_data_bits(
    uint8_t tx_epoch8, uint16_t canonical_q12, uint8_t shell, uint16_t unit_idx,
    uint8_t profile_id, uint8_t *bits_buf, uint16_t k_bits) noexcept {
  uint8_t in[14] = {'A', 'G', '1', 'W', tx_epoch8,
                    static_cast<uint8_t>(canonical_q12 & 0xFFu),
                    static_cast<uint8_t>((canonical_q12 >> 8u) & 0xFFu),
                    shell,
                    static_cast<uint8_t>(unit_idx & 0xFFu),
                    static_cast<uint8_t>((unit_idx >> 8u) & 0xFFu),
                    profile_id, 0u, 0u, 0u};
  const uint16_t n_bytes = (k_bits + 7u) >> 3u;
  for (uint16_t off = 0u, ctr = 0u; off < n_bytes; off = static_cast<uint16_t>(off + 8u), ++ctr) {
    in[11] = static_cast<uint8_t>(ctr);
    const uint64_t m = siphash24(kSubkeys.data_wht, in, 12u);
    for (uint16_t b = 0u; b < 8u && (off + b) < n_bytes; ++b) {
      bits_buf[off + b] ^= static_cast<uint8_t>((m >> (b * 8u)) & 0xFFu);
    }
  }
  if ((k_bits & 7u) != 0u) bits_buf[n_bytes - 1u] &= static_cast<uint8_t>((1u << (k_bits & 7u)) - 1u);
}

static inline uint64_t compute_data_tag40(
    uint8_t tx_epoch8, uint16_t canonical_q12, uint8_t shell, uint16_t unit_idx,
    uint8_t profile_id, uint16_t pay_bits, const uint8_t *pay_bytes) noexcept {
  uint8_t buf[52] = {};
  buf[0] = 'A'; buf[1] = 'G'; buf[2] = '1'; buf[3] = 'M';
  buf[4] = kDomainData;
  buf[5] = 1u;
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
  return siphash24(kSubkeys.data_mac, buf, 20u + pb) & 0xFFFFFFFFFFULL;
}

// Pack 102-bit descriptor D[0..101]:
//   [0..25]:  raw_fb (26 bits, covers 64 .. 33,554,496 B = full 32 MiB AIRGAP_MAX_TRANSFER_BYTES)
//   [26..57]: session_seed (32 bits)
//   [58..89]: full_fseq (32 bits; for BootFar this is F_8 = full_fseq & ~7u)
//   [90..97]: tx_epoch8 (8 bits)
//   [98..101]: 0x5u (Universal) or 0x6u (Fast IPS/OLED)
static inline void serialize_desc102(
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

static inline bool deserialize_desc102(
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

static inline void encode_boot142_bpsk224(
    const InnerPlans &plans, uint32_t raw_fb, uint32_t tx_seed, uint32_t full_fseq, uint8_t tx_epoch8,
    uint32_t display_profile, uint8_t shell, uint16_t unit_idx, int8_t out_bpsk224[224]) noexcept {
  uint8_t d13[13];
  serialize_desc102(raw_fb, tx_seed, full_fseq, tx_epoch8, display_profile, d13);
  const uint8_t q_low3 = static_cast<uint8_t>(full_fseq & 7u);
  const uint64_t tag40 = compute_boot_tag40(kDomainBoot142, shell, unit_idx, q_low3, kProfBoot142, 102u, d13);
  uint8_t info18[18] = {};
  std::memcpy(info18, d13, 13u);
  for (uint16_t b = 0u; b < 40u; ++b) {
    if ((tag40 >> b) & 1ULL) {
      const uint16_t pos = static_cast<uint16_t>(102u + b);
      info18[pos >> 3u] |= static_cast<uint8_t>(1u << (pos & 7u));
    }
  }
  whiten_boot_bits(shell, unit_idx, q_low3, info18, 142u);
  encode_bobcat_bpsk224(plans, kProfBoot142, info18, out_bpsk224);
}

static inline bool verify_boot142_cand(
    const uint8_t raw_info18[18], uint8_t shell, uint16_t unit_idx, uint8_t q_low3,
    ValidationBudget &budget, uint32_t &out_raw_fb, uint32_t &out_tx_seed,
    uint32_t &out_full_fseq, uint8_t &out_epoch8, uint32_t &out_display_profile) noexcept {
  if (!budget.consume()) return false;
  uint8_t tmp[18];
  std::memcpy(tmp, raw_info18, 18u);
  whiten_boot_bits(shell, unit_idx, q_low3, tmp, 142u);
  uint64_t rx_tag = 0ULL;
  for (uint16_t b = 0u; b < 40u; ++b) {
    const uint16_t pos = static_cast<uint16_t>(102u + b);
    if ((tmp[pos >> 3u] >> (pos & 7u)) & 1u) rx_tag |= (1ULL << b);
  }
  uint8_t d13[13];
  std::memcpy(d13, tmp, 13u);
  d13[12] &= 0x3Fu;
  if (rx_tag != compute_boot_tag40(kDomainBoot142, shell, unit_idx, q_low3, kProfBoot142, 102u, d13)) {
    return false;
  }
  if (!deserialize_desc102(d13, out_raw_fb, out_tx_seed, out_full_fseq, out_epoch8, out_display_profile)) {
    return false;
  }
  return ((out_full_fseq & 7u) == q_low3);
}

// Split BootFar-A (half=0) & BootFar-B (half=1) over 8-frame canonical epoch F_8 = full_fseq & ~7u
static inline void encode_bootfar_bpsk224(
    const InnerPlans &plans, uint32_t raw_fb, uint32_t tx_seed, uint32_t full_fseq, uint8_t tx_epoch8,
    uint32_t display_profile, uint8_t half_b, uint8_t shell, uint16_t unit_idx,
    int8_t out_bpsk224[224]) noexcept {
  const uint32_t f8 = full_fseq & ~7u;
  uint8_t d13[13];
  serialize_desc102(raw_fb, tx_seed, f8, tx_epoch8, display_profile, d13);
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
  const uint8_t dom = half_b ? kDomainBootB : kDomainBootA;
  const uint64_t tag40 = compute_boot_tag40(dom, shell, unit_idx, q_low3, kProfB8, 64u, pay8);
  uint8_t info13[13] = {};
  std::memcpy(info13, pay8, 8u);
  for (int i = 0; i < 5; ++i) info13[8 + i] = static_cast<uint8_t>((tag40 >> (i * 8)) & 0xFFu);
  whiten_boot_bits(shell, unit_idx, q_low3, info13, 104u);
  encode_bobcat_bpsk224(plans, kProfB8, info13, out_bpsk224);
}

static inline bool verify_bootfar_cand(
    const uint8_t raw_info13[13], uint8_t expected_half_b,
    uint8_t shell, uint16_t unit_idx, uint8_t q_low3, ValidationBudget &budget,
    uint64_t &out_data51, uint16_t &out_group12) noexcept {
  if (!budget.consume()) return false;
  uint8_t tmp[13];
  std::memcpy(tmp, raw_info13, 13u);
  const uint8_t cq3 = (shell == 4u) ? static_cast<uint8_t>(q_low3 & ~3u) : q_low3;
  whiten_boot_bits(shell, unit_idx, cq3, tmp, 104u);
  const uint64_t pay64 = load_le64(tmp);
  if (((pay64 >> 63u) & 1ULL) != (expected_half_b & 1ULL)) return false;
  uint64_t rx_tag = 0ULL;
  for (int i = 0; i < 5; ++i) rx_tag |= (static_cast<uint64_t>(tmp[8 + i]) << (i * 8));
  const uint8_t dom = expected_half_b ? kDomainBootB : kDomainBootA;
  if (rx_tag != compute_boot_tag40(dom, shell, unit_idx, cq3, kProfB8, 64u, tmp)) return false;
  out_data51  = pay64 & ((1ULL << 51u) - 1ULL);
  out_group12 = static_cast<uint16_t>((pay64 >> 51u) & 0xFFFULL);
  return true;
}

static inline bool assemble_bootfar_pair(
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
  if (!deserialize_desc102(d13, out_raw_fb, out_tx_seed, f8, out_epoch8, out_display_profile)) {
    return false;
  }
  if ((f8 & 7u) != 0u || ((f8 >> 3u) & 0xFFFu) != group12) return false;
  out_full_fseq = f8 | (obs_q_low3 & 7u);
  return true;
}

// Data units (B8 = 8B, H16 = 16B) with 40-bit SipHash-2-4
static inline void encode_data_bpsk(
    const InnerPlans &plans, uint8_t profile_id, const uint8_t *pay_bytes, uint8_t tx_epoch8,
    uint16_t canonical_q12, uint8_t shell, uint16_t unit_idx, int8_t *out_bpsk) noexcept {
  const uint16_t pay_bits = (profile_id == kProfB8) ? 64u : 128u;
  const uint16_t pb = pay_bits >> 3u;
  uint8_t info[38] = {};
  std::memcpy(info, pay_bytes, pb);
  const uint64_t tag40 = compute_data_tag40(tx_epoch8, canonical_q12, shell, unit_idx, profile_id, pay_bits, pay_bytes);
  for (int i = 0; i < 5; ++i) info[pb + i] = static_cast<uint8_t>((tag40 >> (i * 8)) & 0xFFu);
  whiten_data_bits(tx_epoch8, canonical_q12, shell, unit_idx, profile_id, info, static_cast<uint16_t>(pay_bits + 40u));
  encode_bobcat_bpsk224(plans, profile_id, info, out_bpsk);
}

static inline bool verify_data_cand(
    uint8_t profile_id, const uint8_t *raw_info, uint8_t tx_epoch8,
    uint16_t canonical_q12, uint8_t shell, uint16_t unit_idx,
    ValidationBudget &budget, uint8_t *out_pay_bytes) noexcept {
  if (!budget.consume()) return false;
  const uint16_t pay_bits = (profile_id == kProfB8) ? 64u : 128u;
  const uint16_t pb = pay_bits >> 3u;
  uint8_t tmp[38];
  std::memcpy(tmp, raw_info, pb + 5u);
  whiten_data_bits(tx_epoch8, canonical_q12, shell, unit_idx, profile_id, tmp, static_cast<uint16_t>(pay_bits + 40u));
  uint64_t rx_tag = 0ULL;
  for (int i = 0; i < 5; ++i) rx_tag |= (static_cast<uint64_t>(tmp[pb + i]) << (i * 8));
  if (rx_tag != compute_data_tag40(tx_epoch8, canonical_q12, shell, unit_idx, profile_id, pay_bits, tmp)) {
    return false;
  }
  std::memcpy(out_pay_bytes, tmp, pb);
  return true;
}

// ============================================================================
// 4. Water-Filled 5-Shell Schedule + Universal / Fast IPS-OLED S2 Profiles
// ============================================================================
enum class UnitKind : uint8_t {
  Boot142     = 0, // 224b Boot142 (S0, S1, S2-Sub0 on bootstrap tiles)
  BootFarA    = 1, // 224b BootFar-A (Sm1, Sfar)
  BootFarB    = 2, // 224b BootFar-B (Sm1, Sfar)
  Data8B_B8   = 3, // 224b Bobcat B8 (1 x 8B slice: Sm1, Sfar, S0-checkerboard, S2-Sub1 anchors)
  Data16B_H16 = 4  // 224b Bobcat H16 (2 x 8B slices: S0-checkerboard, S1, S2)
};

static inline bool is_bootstrap_kind(UnitKind uk) noexcept {
  return (uk == UnitKind::Boot142) || (uk == UnitKind::BootFarA) || (uk == UnitKind::BootFarB);
}

static inline uint8_t profile_for_kind(UnitKind uk) noexcept {
  if (uk == UnitKind::Boot142) return kProfBoot142;
  if (uk == UnitKind::Data16B_H16) return kProfH16;
  return kProfB8;
}

// Bootstrap positions depend ONLY on (q12 & 7u, shell_kind, uidx) -> invariant to 512-epoch & display_profile!
constexpr UnitKind classify_unit(
    uint32_t fseq_any, uint32_t shell_kind, uint32_t uidx, uint32_t display_profile = 0u) noexcept {
  const uint32_t r3 = fseq_any & 7u;
  if (shell_kind == 4u) {
    const uint32_t r_bit = (r3 >> 2u) & 1u;
    if (uidx == r_bit) return (r_bit == 0u) ? UnitKind::BootFarA : UnitKind::BootFarB;
    return UnitKind::Data8B_B8;
  }
  if (shell_kind == 3u) {
    const uint32_t m18 = (uidx + r3 * 5u) % 18u;
    if (m18 == 0u) return UnitKind::BootFarA;
    if (m18 == 9u) return UnitKind::BootFarB;
    return UnitKind::Data8B_B8;
  }
  if (shell_kind == 0u) {
    if (((uidx + r3 * 3u) % 13u) == 0u) return UnitKind::Boot142;
    return (((uidx + r3) & 1u) == 0u) ? UnitKind::Data16B_H16 : UnitKind::Data8B_B8;
  }
  if (shell_kind == 1u) {
    if (((uidx + r3 * 5u) % 19u) == 0u) return UnitKind::Boot142;
    return UnitKind::Data16B_H16;
  }
  // S2 (390 tiles x 2 halves = 780 sub-units):
  // - UNIVERSAL (0): Period-2 H16/B8 on S2-Sub1 (28 B/tile, immune to 18 ms VA-LCD smear)
  // - FAST_IPS_OLED (1): Dual-H16 on all data tiles (32 B/tile, self-signaled via Boot142 marker 0x6)
  const uint32_t tidx = uidx >> 1u;
  if (((tidx + r3 * 7u) % 23u) == 0u) {
    return ((uidx & 1u) == 0u) ? UnitKind::Boot142 : UnitKind::Data8B_B8;
  }
  if ((uidx & 1u) == 0u || display_profile != 0u) return UnitKind::Data16B_H16;
  return (((tidx + r3) & 1u) == 0u) ? UnitKind::Data16B_H16 : UnitKind::Data8B_B8;
}

inline constexpr uint32_t kMaxSlicePktId = 0xFFFFFFE0u;

static constexpr uint32_t wrap_slice_pid(uint32_t pid) noexcept {
  return pid % kMaxSlicePktId;
}

constexpr uint32_t count_mult(uint32_t n, uint32_t a, uint32_t M) noexcept {
  if (n == 0u) return 0u;
  const uint32_t am = a % M;
  return (n - 1u + am) / M + ((am == 0u) ? 1u : 0u);
}

struct CompactSliceLut {
  uint8_t  s0_rel_off[8][91];
  uint8_t  sfar_rel_off[8][18];
  uint16_t base_s1[32];
  uint16_t base_s2_sub0[32];
  uint16_t base_s2_sub1_h16[32];
  uint16_t base_s2_sub1_b8[32];
};

constexpr uint32_t s2_crt_a46(uint32_t r3) noexcept {
  const uint32_t b23 = (r3 * 7u) % 23u;
  return ((b23 & 1u) == (r3 & 1u)) ? b23 : (b23 + 23u);
}

constexpr uint32_t s2_sub1_h16_before(uint32_t tidx, uint32_t r3, uint32_t display_profile) noexcept {
  if (display_profile != 0u) {
    return tidx - count_mult(tidx, r3 * 7u, 23u);
  }
  return count_mult(tidx, r3, 2u) - count_mult(tidx, s2_crt_a46(r3), 46u);
}

consteval CompactSliceLut build_compact_slice_lut() noexcept {
  CompactSliceLut C{};
  for (uint32_t r3 = 0u; r3 < 8u; ++r3) {
    uint8_t cur0 = 0u;
    for (uint32_t h = 0u; h < 91u; ++h) {
      if (classify_unit(r3, 0u, h, 0u) == UnitKind::Data16B_H16) {
        C.s0_rel_off[r3][h] = cur0;
        cur0 = static_cast<uint8_t>(cur0 + 2u);
      }
    }
    for (uint32_t h = 0u; h < 91u; ++h) {
      if (classify_unit(r3, 0u, h, 0u) == UnitKind::Data8B_B8) {
        C.s0_rel_off[r3][h] = cur0;
        cur0 = static_cast<uint8_t>(cur0 + 1u);
      }
    }
    uint8_t curf = 0u;
    for (uint32_t q = 0u; q < 18u; ++q) {
      if (classify_unit(r3, 3u, q, 0u) == UnitKind::Data8B_B8) {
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
        const UnitKind uk = classify_unit(r3, 0u, h, dp);
        if (uk == UnitKind::Data16B_H16) cur = static_cast<uint16_t>(cur + 2u);
        else if (uk == UnitKind::Data8B_B8) cur = static_cast<uint16_t>(cur + 1u);
      }
    }
    C.base_s1[st] = cur;
    const uint32_t s1_man = count_mult(195u, r3 * 5u, 19u);
    cur = static_cast<uint16_t>(cur + 2u * (195u - s1_man));
    C.base_s2_sub0[st] = cur;
    const uint32_t s2_boot_tiles = count_mult(390u, r3 * 7u, 23u);
    cur = static_cast<uint16_t>(cur + 2u * (390u - s2_boot_tiles));
    C.base_s2_sub1_h16[st] = cur;
    const uint32_t s2_sub1_h16_n = s2_sub1_h16_before(390u, r3, dp);
    cur = static_cast<uint16_t>(cur + 2u * s2_sub1_h16_n);
    C.base_s2_sub1_b8[st] = cur;
    const uint32_t s2_sub1_b8_n = 390u - s2_sub1_h16_n;
    if (cur + s2_sub1_b8_n > 2047u) {
#if defined(_MSC_VER) && !defined(__clang__)
      __fastfail(7);
#else
      __builtin_trap();
#endif
    }
  }
  return C;
}

inline constexpr CompactSliceLut kCompactSlice = build_compact_slice_lut();

constexpr uint32_t lookup_slice_off(uint32_t st, uint32_t shell_kind, uint32_t uidx) noexcept {
  const uint32_t dp = (st >> 4u) & 1u;
  const uint32_t r3 = st & 7u;
  const uint32_t sm1_n = ((r3 & 3u) == 0u) ? 2u : 0u;
  if (shell_kind == 4u) {
    if ((r3 & 3u) != 0u) return 0u;
    const uint32_t m_idx = (r3 >> 2u) & 1u;
    return uidx - ((uidx > m_idx) ? 1u : 0u);
  }
  if (shell_kind == 3u) {
    return sm1_n + kCompactSlice.sfar_rel_off[r3][uidx];
  }
  if (shell_kind == 0u) {
    return sm1_n + kCompactSlice.s0_rel_off[r3][uidx];
  }
  if (shell_kind == 1u) {
    return kCompactSlice.base_s1[st] + 2u * (uidx - count_mult(uidx, r3 * 5u, 19u));
  }
  const uint32_t tidx = uidx >> 1u;
  if ((uidx & 1u) == 0u) {
    return kCompactSlice.base_s2_sub0[st] + 2u * (tidx - count_mult(tidx, r3 * 7u, 23u));
  }
  const uint32_t h16_bef = s2_sub1_h16_before(tidx, r3, dp);
  if (classify_unit(r3, 2u, uidx, dp) == UnitKind::Data16B_H16) {
    return kCompactSlice.base_s2_sub1_h16[st] + 2u * h16_bef;
  }
  return kCompactSlice.base_s2_sub1_b8[st] + (tidx - h16_bef);
}

consteval bool verify_compact_slice_lut_exact(uint32_t st_begin, uint32_t st_end) noexcept {
  for (uint32_t st = st_begin; st < st_end; ++st) {
    const uint32_t dp = (st >> 4u) & 1u;
    const bool is_far = ((st >> 3u) & 1u) != 0u;
    const uint32_t r3 = st & 7u;
    uint32_t cur = 0u;
    if ((r3 & 3u) == 0u) {
      for (uint32_t u = 0u; u < 3u; ++u) {
        if (classify_unit(r3, 4u, u, dp) == UnitKind::Data8B_B8) {
          if (lookup_slice_off(st, 4u, u) != cur) return false;
          ++cur;
        }
      }
    }
    if (is_far) {
      for (uint32_t q = 0u; q < 18u; ++q) {
        if (classify_unit(r3, 3u, q, dp) == UnitKind::Data8B_B8) {
          if (lookup_slice_off(st, 3u, q) != cur) return false;
          ++cur;
        }
      }
    } else {
      for (uint32_t h = 0u; h < 91u; ++h) {
        if (classify_unit(r3, 0u, h, dp) == UnitKind::Data16B_H16) {
          if (lookup_slice_off(st, 0u, h) != cur) return false;
          cur += 2u;
        }
      }
      for (uint32_t h = 0u; h < 91u; ++h) {
        if (classify_unit(r3, 0u, h, dp) == UnitKind::Data8B_B8) {
          if (lookup_slice_off(st, 0u, h) != cur) return false;
          ++cur;
        }
      }
    }
    for (uint32_t u = 0u; u < 195u; ++u) {
      if (classify_unit(r3, 1u, u, dp) == UnitKind::Data16B_H16) {
        if (lookup_slice_off(st, 1u, u) != cur) return false;
        cur += 2u;
      }
    }
    for (uint32_t t = 0u; t < 390u; ++t) {
      const uint32_t u0 = t * 2u;
      if (classify_unit(r3, 2u, u0, dp) == UnitKind::Data16B_H16) {
        if (lookup_slice_off(st, 2u, u0) != cur) return false;
        cur += 2u;
      }
    }
    for (uint32_t t = 0u; t < 390u; ++t) {
      const uint32_t u1 = t * 2u + 1u;
      if (classify_unit(r3, 2u, u1, dp) == UnitKind::Data16B_H16) {
        if (lookup_slice_off(st, 2u, u1) != cur) return false;
        cur += 2u;
      }
    }
    for (uint32_t t = 0u; t < 390u; ++t) {
      const uint32_t u1 = t * 2u + 1u;
      if (classify_unit(r3, 2u, u1, dp) == UnitKind::Data8B_B8) {
        if (lookup_slice_off(st, 2u, u1) != cur) return false;
        ++cur;
      }
    }
    if (cur > 2047u) return false;
  }
  return true;
}
static_assert(verify_compact_slice_lut_exact(0u, 16u), "Compact slice offset LUT (Universal) must be 100% gap-free");
static_assert(verify_compact_slice_lut_exact(16u, 32u), "Compact slice offset LUT (Fast IPS/OLED) must be 100% gap-free");

static inline uint32_t alloc_slice_pid0(
    uint32_t full_fseq, uint32_t shell_kind, uint32_t uidx,
    uint32_t slices_per_blk, uint32_t display_profile = 0u) noexcept {
  (void)slices_per_blk;
  const uint32_t fseq21 = full_fseq & 0x1FFFFFu;
  const uint32_t q12 = fseq21 & 4095u;
  const uint32_t st = ((display_profile != 0u) ? 16u : 0u) |
                      (((q12 % 3u) == 0u) ? 8u : 0u) |
                      (q12 & 7u);
  const uint32_t off = lookup_slice_off(st, shell_kind, uidx);
  return (fseq21 << 11u) + off;
}

} // namespace airgap::inner

#endif /* PURRFEC_AIRGAP_INNER_FEC_HPP */
