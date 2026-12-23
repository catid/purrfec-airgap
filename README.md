# `purrfec-airgap` — Photon-Domain Optical Fountain Bridge

`purrfec-airgap` moves arbitrary files across a strict physical air gap — from any computer screen to any smartphone or webcam — using **light alone**, with **zero back-channel**, **zero Wi-Fi/Bluetooth/USB**, and **zero heap allocations** in the hot loop.

Standard animated QR codes and color-tile streams treat a camera frame like a clean digital screenshot. On real displays and phones, a `16.7 ms` camera exposure averages two consecutive `60 Hz` frames together (`0.5 * (+1) + 0.5 * (-1) = 0`), CMOS rolling shutters tear frames mid-scan, LCD overdrive leaves ghosts, and uncalibrated monitor/ISP gamma curves cross-couple channels — causing naive animated barcodes to stall completely.

`purrfec-airgap` turns those physical failures into orthogonal algebra. Consecutive frames transmit in **reflection-parity `8x8` 2D Walsh eigenspaces** (`V_{1,0}`, `V_{0,1}`, `V_{1,1}`) in linearized photon radiance, allowing a single blurred or torn camera frame to demodulate **two or three overlapping display frames at once**!

---

## Why It Works

1. **Zero Exposure-Blend Cancellation (Dual-Frame Extraction):**
   Consecutive display frames alternate across orthogonal reflection-parity `8x8` Walsh subspaces (`V_{1,0}` horizontal-odd, `V_{0,1}` vertical-odd, and `V_{1,1}` diagonal-odd). When a handheld phone shutter blends frame `t` and frame `t + 1` `50/50`, they never cancel — a single `6`-stage SIMD `8x8` 2D Fast Walsh-Hadamard Transform (`FWHT`) extracts soft log-likelihood ratios (`LLRs`) for **both frames simultaneously** (`14.0` strips recovered per capture in `50/50` blend testing).
2. **Symmetric Defocus & Unknown Gamma Immunity (`Lean 4` Verified):**
   Every active Walsh mode uses `>= 2 px` interior bars (`0` Nyquist `1 px` modes). Any reflection-symmetric optical defocus blur leaves each parity subspace invariant, and in `K = 2` modes (`V_{1,0} <-> V_{0,1}`), unknown quadratic display/ISP gamma nonlinearity (`c_0 + c_1 z + c_2 z^2`) routes `c_0` and self-squares into `V_{0,0}` and cross-terms into `V_{1,1}`, producing **exact zero crosstalk** on the active carriers.
3. **Rolling-Shutter Strips, Glare-Healing 16-Slot MRC & Ghost Cancellation:**
   Each `1664 x 960` frame splits into `8` self-contained horizontal strips tracked to `< 0.08 px` across `45 deg` 3D tilt and barrel distortion (`k_1 = -0.26`) by `Caracal v1.0` corner anchors + `100` interior `X`-saddles. Specular glare pixels (`DN >= 250`) become exact `LLR = 0` soft erasures that heal across frames in a 16-slot SIMD saturating-add Maximum-Ratio Combining (`MRC`) ring, paired with Decision-Feedback Ghost Cancellation (`DFGC`).
4. **Three-Cat Stack (`Caracal v1.0` + `Bobcat v2.0` + `Wirehair V3`):**
   Every strip is soft-decoded and gated by `Bobcat v2.0`'s Bayesian Neyman-Pearson + Forney `VTC` verifier plus an outer `32`-bit Castagnoli `CRC-32C` (`<= 2^-56` false-accept rate per strip — zero fountain poisoning under hand blackouts or random clutter) before feeding `Wirehair V3` (`WHV3K002`), completing from **any** `K` to `K + 1` verified strips (`SHA-256` verified).

---

## Presets & Measured Performance

All three presets share the `1664 x 960` canvas (`8` strips/frame) and are **auto-detected at the receiver** from the Bottom-Left `CARACAL_FAR` anchor ID:

| Preset | Orthogonal Phases | Color Space | Inner `Bobcat v2.0` Soft FEC | Frame Payload | Display Goodput (`60 / 120 Hz`) | `1T` Frame Render (`AVX-512BW` / `NEON`) |
| :--- | :-: | :---: | :--- | ---: | ---: | ---: |
| **`Safe`** | `K = 3` | Monochrome `Y` | `LDPC` `(2048, 1024)` rate `1/2` | `3,968 B` | `0.24 / 0.48 MB/s` | `462 / 396 FPS` (`2.2–2.5 ms`) |
| **`Balanced`** *(Default)* | `K = 2` | `YCoCg-R` | `TPC` `128x128` + `CRC-32C` | `12,608 B` | **`0.76 / 1.51 MB/s`** | `277 / 285 FPS` (`3.5–3.6 ms`) |
| **`Turbo`** | `K = 2` | `YCoCg-R` | Soft `RS(255, 223)` `GMD-Chase` | `28,416 B` | **`1.70 / 3.41 MB/s`** | `260 / 294 FPS` (`3.4–3.9 ms`) |

### 8-Scenario Deterministic Ray-Traced Optical Torture Suite (`1080p`)

| Adversarial Optical Profile (`tests/airgap_channel_sim.cpp`) | Preset | Captures | Verified Strips | Outcome |
| :--- | :---: | ---: | ---: | :---: |
| `Control-0`: Naive single-subspace barcode (`K = 1`) @ `50/50` shutter blend | `Naive` | `12` | `0` | **100% Fail** *(Expected)* |
| `Scenario-1`: `50/50` uniform 2-frame exposure blend (`16.7 ms` shutter) | `Balanced` | `3` | `42` (`14.0`/cap) | **`100% SHA-256 PASS`** |
| `Scenario-2`: `33/33/33` 3-frame dim-room shutter blend | `Safe` | `6` | `54` (`9.0`/cap) | **`100% SHA-256 PASS`** |
| `Scenario-3`: `22 ms` CMOS rolling-shutter scanline tear + `24 px` pan shear | `Balanced` | `6` | `49` | **`100% SHA-256 PASS`** |
| `Scenario-4`: `15 ms` exponential LCD ghost (`beta = 0.16`) + async `MRC` + `DFGC` | `Balanced` | `8` | `45` | **`100% SHA-256 PASS`** |
| `Scenario-5`: Heavy 2D Gaussian defocus blur (`FWHM = 2.7` display px) | `Safe` | `24` | `55` | **`100% SHA-256 PASS`** |
| `Scenario-6`: Uncalibrated display `gamma = 2.4` vs ISP `gamma = 1.9` + `50/50` blend | `Balanced` | `4` | `42` (`10.5`/cap) | **`100% SHA-256 PASS`** |
| `Scenario-7`: `45 deg` 3D tilt + `k_1 = -0.26` barrel (`-0.261` locked) + `254 DN` glare | `Balanced` | `42` | `43` | **`100% SHA-256 PASS`** |
| `Scenario-8`: `1.5 s` (`90`-frame) hand blackout + random clutter + `254 DN` glare | `Turbo` | `104` | `38` | **`100% SHA-256 PASS`** |

---

## Quick Start

### Build & Run Native C99 / C++20 Library and Torture Suite

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure

# Run hardware benchmark or encode/decode PPM optical frames:
./build/airgap_cli bench
./build/airgap_cli send my_secret.key /tmp/optical_frames --preset balanced --extra-frames 4
./build/airgap_cli recv /tmp/optical_frames recovered.key
```

### Zero-Allocation C99 API (`include/airgap/airgap.h`)

```c
#include "airgap/airgap.h"

airgap_config_t cfg;
airgap_config_init(&cfg, AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO);

/* Sender: one 64-byte-aligned caller workspace, zero hot-path allocations */
size_t tx_ws_bytes = 0;
airgap_sender_workspace_size(&cfg, payload_len, &tx_ws_bytes);
airgap_sender_t *tx = NULL;
airgap_sender_init(&cfg, tx_arena_64b, tx_ws_bytes, payload, payload_len, "archive.tar", &tx);
airgap_sender_render_frame(tx, frame_seq, AIRGAP_PIXFMT_RGBA8, rgba_1664x960, 1664u * 4u);

/* Receiver: ingest asynchronous camera frames until AIRGAP_COMPLETE */
airgap_frame_stats_t stats;
if (airgap_receiver_ingest_frame(rx, AIRGAP_PIXFMT_RGBA8, cam_rgba, w, h, w * 4u, &stats) == AIRGAP_COMPLETE) {
  airgap_receiver_copy_payload(rx, out_buf, out_cap, &out_len); /* SHA-256 verified */
}
```

### Freestanding Zero-Import WebAssembly & Offline Browser App

`scripts/build_wasm.sh` builds freestanding `purrfec_airgap_simd128.wasm` and `purrfec_airgap_scalar.wasm` (`0` WASI/host imports, `SIMD128 == Scalar` bit-exact parity) powering both Node.js and the zero-dependency offline browser Send/Receive UI in [`web/index.html`](web/index.html):

```bash
bash scripts/build_wasm.sh build/wasm
node bindings/wasm/test_node.mjs build/wasm
```

---

## Architecture, Formal Proofs & Documentation

- **API & Integration Guide:** [`docs/USAGE.md`](docs/USAGE.md) (C99, C++20 `std::span`, WebAssembly ESM, offline browser UI, and CLI)
- **Hardware Benchmarks & Torture Receipts:** [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) (`x86-64 AVX-512BW`, `AVX2`, `ARM64 NEON`, `WASM SIMD128`)
- **Mathematical Overview:** [`math.md`](math.md) (reflection-parity Walsh eigenspaces, `F_2^2`-graded quadratic-gamma immunity, `MRC`, `DFGC`, and `VTC` bounds)
- **Zero-Mathlib Lean 4 Proofs (`4/4` Theorems):** [`proofs/airgap_bounds/README.md`](proofs/airgap_bounds/README.md) (`0` external dependencies, `0` `sorry`, `0` custom axioms)

---

## License

BSD-3-Clause. See [`LICENSE`](LICENSE) and [`PATENTS.md`](PATENTS.md).
