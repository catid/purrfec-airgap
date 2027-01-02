// SPDX-License-Identifier: BSD-3-Clause
#include "kernels/airgap_kernels.hpp"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "resample:%d %s\n", __LINE__, #x); std::abort(); } } while (0)

static void test_linearize_rgba_parity() {
  using namespace airgap::kernels;
  std::mt19937 gen(901);
  // Exact gamma 2.2 LUT in [0, 4096]
  uint16_t lut[256];
  for (uint32_t i = 0; i < 256; ++i) {
    lut[i] = static_cast<uint16_t>(std::lround(std::pow(i / 255.0, 2.2) * 4096.0));
  }

  auto ref_linearize = [&](const uint8_t *src, ptrdiff_t stride, uint16_t *dst, uint32_t w, uint32_t h) {
    for (uint32_t y = 0; y < h; ++y) {
      const uint8_t *s = src + static_cast<ptrdiff_t>(y) * stride;
      uint16_t *d = dst + static_cast<size_t>(y) * w;
      for (uint32_t x = 0; x < w; ++x) {
        const uint8_t *p = s + static_cast<size_t>(x) * 4u;
        d[x] = static_cast<uint16_t>((static_cast<uint32_t>(lut[p[0]]) + 2u * static_cast<uint32_t>(lut[p[1]]) +
                                      static_cast<uint32_t>(lut[p[2]]) + 2u) >> 2u);
      }
    }
  };

  // Exhaustive unaligned widths, odd strides, unaligned pointers, and chromatic/achromatic edge patterns:
  // Includes saturated blue (0,0,255,255) + yellow (255,255,0,255) RGBA and red/white BGRA pairs!
  const uint32_t widths[] = {1, 3, 7, 15, 16, 17, 31, 32, 33, 63, 64, 67, 163};
  for (uint32_t w : widths) {
    const uint32_t h = 9u;
    const ptrdiff_t stride = static_cast<ptrdiff_t>(w * 4u + 3u);
    std::vector<uint8_t> buf(static_cast<size_t>(stride) * h + 7u, 0xCCu);
    uint8_t *src = buf.data() + 1u; // deliberately unaligned +1 pointer
    for (uint32_t y = 0; y < h; ++y) {
      uint8_t *row = src + static_cast<ptrdiff_t>(y) * stride;
      for (uint32_t x = 0; x < w; ++x) {
        uint8_t *p = row + static_cast<size_t>(x) * 4u;
        switch (y) {
          case 0: // Uniform gray
            p[0] = p[1] = p[2] = 128u; p[3] = 255u; break;
          case 1: // Non-uniform achromatic with varying alpha
            p[0] = p[1] = p[2] = static_cast<uint8_t>((x * 37u + 11u) & 255u);
            p[3] = static_cast<uint8_t>((x * 73u) & 255u); break;
          case 2: // Uniform chromatic (non-gray) with constant alpha
            p[0] = 210u; p[1] = 140u; p[2] = 55u; p[3] = 255u; break;
          case 3: // Uniform chromatic with varying alpha
            p[0] = 42u; p[1] = 199u; p[2] = 13u; p[3] = static_cast<uint8_t>(x & 255u); break;
          case 4: // Saturated blue (0,0,255,255) & yellow (255,255,0,255) alternating
            if ((x & 1u) == 0u) { p[0] = 0u; p[1] = 0u; p[2] = 255u; p[3] = 255u; }
            else                { p[0] = 255u; p[1] = 255u; p[2] = 0u; p[3] = 255u; }
            break;
          case 5: // Saturated red/white BGRA twin
            if ((x & 1u) == 0u) { p[0] = 0u; p[1] = 0u; p[2] = 255u; p[3] = 255u; }
            else                { p[0] = 255u; p[1] = 255u; p[2] = 255u; p[3] = 0u; }
            break;
          case 6: // First 2 pixels identical/gray, 3rd pixel chromatic (tests bailout!)
            if (x < 2u) { p[0] = p[1] = p[2] = 90u; p[3] = 255u; }
            else        { p[0] = 10u; p[1] = 240u; p[2] = 180u; p[3] = 255u; }
            break;
          case 7: // First 15 pixels gray, last pixel of 16-px block chromatic!
            if ((x & 15u) != 15u) { p[0] = p[1] = p[2] = static_cast<uint8_t>(x & 255u); p[3] = 255u; }
            else                  { p[0] = 0u; p[1] = 128u; p[2] = 255u; p[3] = 255u; }
            break;
          default: // Random chromatic
            p[0] = static_cast<uint8_t>(gen()); p[1] = static_cast<uint8_t>(gen());
            p[2] = static_cast<uint8_t>(gen()); p[3] = static_cast<uint8_t>(gen());
            break;
        }
      }
    }
    std::vector<uint16_t> ref(static_cast<size_t>(w) * h);
    std::vector<uint16_t> got(static_cast<size_t>(w) * h);
    ref_linearize(src, stride, ref.data(), w, h);
    for (int id = AIRGAP_BACKEND_SCALAR; id <= AIRGAP_BACKEND_WASM_SIMD128; ++id) {
      if (const auto *k = get_kernel_table(id)) {
        std::fill(got.begin(), got.end(), 0xFFFFu);
        k->linearize_rgba_q12(src, stride, got.data(), w, h, lut);
        CHECK(got == ref);
      }
    }
  }
}

static void test_fine_tap_batch_2x2_parity() {
  using namespace airgap::kernels;
  std::mt19937 gen(409);

  // Test small, 2048, 2049, 2050, and 4K (3840x2160) boundary safety + 0-ULP cross-ISA parity!
  const std::pair<uint32_t, uint32_t> dims[] = {
      {71u, 67u}, {2048u, 2048u}, {2049u, 2049u}, {2050u, 2050u}, {3840u, 2160u}
  };
  for (auto [w, h] : dims) {
    std::vector<uint16_t> img(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < img.size(); ++i) img[i] = static_cast<uint16_t>((i * 257u + 19u) % 4097u);
    img[static_cast<size_t>(h - 1u) * w + (w - 1u)] = 4096u;

    const float deltas[] = {0.0f, 0.25f, 0.44f, 1.0f};
    for (float delta : deltas) {
      for (int trial = 0; trial < 32; ++trial) {
        float a4[4], b4[4];
        if (trial == 0) {
          // Extreme boundary & NaN/negative probes (must never OOB read even at 3840x2160!)
          a4[0] = static_cast<float>(w - 1u);     b4[0] = static_cast<float>(h - 1u);
          a4[1] = static_cast<float>(w) + 50.0f;  b4[1] = static_cast<float>(h) + 50.0f;
          a4[2] = -5.0f;                          b4[2] = -5.0f;
          a4[3] = std::nanf("");                  b4[3] = std::nanf("");
        } else {
          for (int j = 0; j < 4; ++j) {
            a4[j] = 1.0f + static_cast<float>(gen() % (w - 3u)) + static_cast<float>(gen() % 1024u) / 1024.0f;
            b4[j] = 1.0f + static_cast<float>(gen() % (h - 3u)) + static_cast<float>(gen() % 1024u) / 1024.0f;
          }
        }
        float ref_v[4] = {};
        table_scalar().fine_tap_batch_2x2_q12(img.data(), w, h, a4, b4, delta, ref_v);
        if (trial == 0 && delta == 0.0f) {
          // Bottom-right corner: ~4.0f for w <= 2049 (fx = 1 - 1e-4) and exact 4.0f for w >= 2050
          CHECK(ref_v[0] >= 3.998f && ref_v[0] <= 4.0001f);
          CHECK(ref_v[1] >= 3.998f && ref_v[1] <= 4.0001f);
          if (w >= 2050u && h >= 2050u) CHECK(ref_v[0] == 4.0f && ref_v[1] == 4.0f);
        }
        for (int id = AIRGAP_BACKEND_AVX2; id <= AIRGAP_BACKEND_WASM_SIMD128; ++id) {
          if (const auto *k = get_kernel_table(id)) {
            float got_v[4] = {};
            k->fine_tap_batch_2x2_q12(img.data(), w, h, a4, b4, delta, got_v);
            CHECK(std::memcmp(got_v, ref_v, sizeof(ref_v)) == 0);
          }
        }
      }
    }
  }
}

int main() {
  test_linearize_rgba_parity();
  test_fine_tap_batch_2x2_parity();
  using namespace airgap::kernels;
  std::mt19937 gen(113);
  // Exercise every tail, unaligned rows, Q12 endpoints and half-way rounding.
  for (unsigned width = 1; width <= 67; ++width) {
    const unsigned stride = 2 * width + 1;
    std::array<uint16_t, 135 * 6> src;
    for (auto &v : src) v = gen() % 4097;
    for (unsigned x = 0; x < stride; ++x) {
      src[x] = 4096;
      src[stride + x] = x % 2 ? 4096 : 4096 - (x / 2) % 4;
    }
    for (int id = AIRGAP_BACKEND_SCALAR; id <= AIRGAP_BACKEND_WASM_SIMD128; ++id) {
      const auto *k = get_kernel_table(id);
      if (!k) continue;
      std::array<uint16_t, 67 * 3 + 2> out;
      out.fill(0xffff);
      k->pyr_downsample_2x_q12(src.data(), stride, out.data() + 1, width, 3);
      CHECK(out[0] == 0xffff && out[3 * width + 1] == 0xffff);
      for (unsigned i = 0; i < 3 * width; ++i) {
        auto *p = src.data() + 2 * ((i / width) * stride + i % width);
        CHECK(out[i + 1] == (p[0] + p[1] + p[stride] + p[stride + 1] + 2) / 4);
      }
    }
  }
  gen.seed(113);
  constexpr unsigned w = 71, h = 67;
  std::array<uint16_t, w * h> image;
  uint8_t cx[56], cy[56];
  for (unsigned i = 0; i < 56; ++i) {
    cx[i] = (i * 13) % 8;
    cy[i] = ((i * 13) % 64) / 8;
  }
  struct Tile {
    std::array<int16_t, 4096> dpw;
    std::array<int8_t, 224> q;
    uint32_t count;
  };
  Tile ref, test;
  // Exactly one glare tap at (1,1) must erase the 4x4 quadrant while
  // preserving all adjacent replicas, even when reusing a dirty tile.
  image.fill(3072);
  image[w + 1] = 4096;
  const int32_t identity[] = {0, 0, 64 << 8, 0, 0, 64 << 8, 64 << 8, 64 << 8};
  for (int id = AIRGAP_BACKEND_SCALAR; id <= AIRGAP_BACKEND_WASM_SIMD128; ++id) {
    const auto *k = get_kernel_table(id);
    if (!k) continue;
    test.dpw.fill(12345);
    CHECK(k->resample_tile56_q12(image.data(), w, h, identity, 2048, 4096, 4096, cx, cy,
                                 test.q.data(), test.dpw.data()) == 1);
    CHECK(test.q[0] == 0 && test.q[1] == 32 && test.q[2] == 32 && test.q[3] == 32);
    for (unsigned y = 0; y < 8; ++y)
      for (unsigned x = 0; x < 8; ++x)
        CHECK(test.dpw[y * 64 + x] == (x < 4 && y < 4 ? 0 : 256));
  }

  for (int trial = 0; trial < 128; ++trial) {
    for (auto &v : image) v = trial == 0 ? 4096 : gen() % 4097;
    int32_t uv[8];
    for (auto &v : uv) v = trial == 1 ? ((gen() & 1) ? 8388607 : -8388608) : int(gen() % 24576) - 4096;
    const int mid = gen() % 4097, amp = 1024 + gen() % 50177;
    const int glare = trial == 0 ? 4096 : trial % 2 ? 4047 : 2200;
    for (bool fine : {true, false}) {
      auto run = [&](Tile &t, const KernelTable &k) {
        t.dpw.fill(12345);
        t.q.fill(123);
        t.count = k.resample_tile56_q12(image.data(), w, h, uv, mid, amp, glare, cx, cy,
                                        t.q.data(), fine ? t.dpw.data() : nullptr);
      };
      run(ref, table_scalar());
      if (trial == 0) {
        CHECK(ref.count == 896);
        for (auto q : ref.q) CHECK(q == 0);
        for (unsigned i = 0; i < 56; ++i)
          for (unsigned y = 0; y < 8; ++y)
            for (unsigned x = 0; x < 8; ++x)
              CHECK(ref.dpw[(cy[i] * 8 + y) * 64 + cx[i] * 8 + x] == (fine ? 0 : 12345));
      }
      for (int id = AIRGAP_BACKEND_AVX2; id <= AIRGAP_BACKEND_WASM_SIMD128; ++id) {
        if (const auto *k = get_kernel_table(id)) {
          run(test, *k);
          CHECK(test.count == ref.count && test.q == ref.q && test.dpw == ref.dpw);
        }
      }
    }
  }
}
