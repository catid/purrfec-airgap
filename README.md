# `purrfec-airgap` — Photon-Domain Multi-Grid & Duplex Optical Fountain Bridge

`purrfec-airgap` moves arbitrary files across a strict physical air gap — from any computer screen to any smartphone, webcam, or facing laptop — using **light alone**, with **zero Wi-Fi/Bluetooth/USB** and **zero heap allocations** in the hot loop.

Standard animated QR codes and color-tile streams treat a camera frame like a clean digital screenshot. On real displays, laptops, and phones, a `16.7 ms` camera exposure averages two consecutive `60 Hz` frames together (`0.5 * (+1) + 0.5 * (-1) = 0`), CMOS rolling shutters tear frames mid-scan, `720p` across-the-room webcams alias fine grids, and uncalibrated monitor/ISP gamma curves cross-couple channels — causing naive animated barcodes to stall completely.

`purrfec-airgap` turns those physical failures into orthogonal algebra. Consecutive frames transmit in **reflection-parity `8x8` 2D Walsh eigenspaces** (`V_{1,0}`, `V_{0,1}`, `V_{1,1}`) in linearized photon radiance across **four auto-detected multi-resolution cell grids** (`24 px` down to `8 px`), plus an **optional two-laptop optical return beacon** that adapts grid density and FEC rate live and auto-stops transmission the instant `SHA-256` file recovery completes.

---

## Why It Works

1. **Zero Exposure-Blend Cancellation (Dual-Frame Extraction):**
   Consecutive display frames alternate across orthogonal reflection-parity `8x8` Walsh subspaces (`V_{1,0}` horizontal-odd, `V_{0,1}` vertical-odd, and `V_{1,1}` diagonal-odd). When a handheld phone shutter blends frame `t` and frame `t + 1` `50/50`, they never cancel — a single `6`-stage SIMD `8x8` 2D Fast Walsh-Hadamard Transform (`FWHT`) extracts soft log-likelihood ratios (`LLRs`) for **both frames simultaneously** (`14.0` strips recovered per capture in `50/50` blend testing).
2. **Symmetric Defocus & Unknown Gamma Immunity (`Lean 4` Verified):**
   Every active Walsh mode uses `>= 2 px` interior bars (`0` Nyquist `1 px` modes). Any reflection-symmetric optical defocus blur leaves each parity subspace invariant, and in `K = 2` modes (`V_{1,0} <-> V_{0,1}`), unknown quadratic display/ISP gamma nonlinearity (`c_0 + c_1 z + c_2 z^2`) routes `c_0` and self-squares into `V_{0,0}` and cross-terms into `V_{1,1}`, producing **exact zero crosstalk** on the active carriers.
3. **Four Auto-Detected Multi-Resolution Grids (`720p` Across-the-Room to `1080p`+ Close-Up):**
   Every strip carries **exact `2,048` data cells** across four cell pitches on the `1664 x 960` canvas (`24x24`, `16x16`, `12x12`, and `8x8` px, paired with `180..120 px` `Caracal v1.0` `CARACAL_FAR` anchors). Both grid density and inner FEC preset are encoded in the Bottom-Left `CARACAL_FAR` ID (`64..191`), so the receiver auto-detects any grid or preset on every frame with zero manual setup.
4. **Optional Two-Laptop Optical Handshake (Full-Duplex When Facing Each Other, Clean 1-Way Fallback):**
   When two laptops face each other, the receiver can display a zero-allocation `2`-tag `CARACAL_FAR` return beacon (`IDs 512..2559` + `CRC-4`) reporting live `measured_px_per_cell`, pilot SNR, and `SHA-256`-tagged `DONE` status. A sender watching its webcam steps grid density and FEC rate down (`1`-beacon immediate) and up (`2`-beacon hysteresis) on **one continuous `496 B`-subblock `Wirehair V3` fountain** (`0` wasted blocks across transitions) and halts automatically upon cryptographic `ACK`.
5. **Three-Cat Stack (`Caracal v1.0` + `Bobcat v2.0` + `Wirehair V3`):**
   Every strip is soft-decoded and gated by `Bobcat v2.0`'s Bayesian Neyman-Pearson + Forney `VTC` verifier plus an outer `32`-bit Castagnoli `CRC-32C` (`<= 2^-56` false-accept rate per strip — zero fountain poisoning under hand blackouts or random clutter) before feeding `Wirehair V3` (`WHV3K002`).

---

## Multi-Resolution Grids & Presets (`1664 x 960` Canvas)

Every grid encodes **exact `2,048` data cells + `72` Golay header cells per strip** and is auto-detected from the Bottom-Left `CARACAL_FAR` anchor (`IDs 64..191`):

| Grid Constant | Cell Pitch | Strips / Frame | Corner Anchors | Target Distance / Sensor Regime |
| :--- | :-: | :-: | :-: | :--- |
| **`COARSE_69X40`** (`1`) | `24 x 24 px` (`3x3`/chip) | `1` | `180 x 180 px` | **`~3x` range** · `480p`–`720p` webcams across a table or conference room |
| **`WIDE_104X60`** (`2`) | `16 x 16 px` (`2x2`/chip) | `2` | `150 x 150 px` | **`~2x` range** · **Default for 1-way `Safe`** · rock-solid on built-in `720p` laptop webcams |
| **`MED_138X80`** (`3`) | `12 x 12 px` (`1.5x`/chip) | `4` | `135 x 135 px` | **`~1.5x` range** · mid-range desktop or angled `1080p` laptop/phone scanning |
| **`DENSE_208X120`** (`4`) | `8 x 8 px` (`1x1`/chip) | `8` | `120 x 120 px` | **`1x` nominal** · **Default for `Balanced` & `Turbo`** · max close-up `1080p`–`4K` throughput |

| Preset | Orthogonal Phases | Color Space | Inner `Bobcat v2.0` Soft FEC | Payload / Strip | Max Display Goodput (`Dense` @ `60 / 120 Hz`) |
| :--- | :-: | :---: | :--- | ---: | ---: |
| **`Safe`** | `K = 3` | Monochrome `Y` | `LDPC` `(2048, 1024)` rate `1/2` | `496 B` | `0.24 / 0.48 MB/s` (`0.06 / 0.12 MB/s` on `Wide`) |
| **`Balanced`** *(Default)* | `K = 2` | `YCoCg-R` | `TPC` `128x128` + `CRC-32C` | `1,576 B` | **`0.76 / 1.51 MB/s`** |
| **`Turbo`** | `K = 2` | `YCoCg-R` | Soft `RS(255, 223)` `GMD-Chase` | `3,552 B` | **`1.70 / 3.41 MB/s`** |

### 10-Scenario Deterministic Ray-Traced Optical Torture Suite

| Adversarial Optical Profile (`tests/airgap_channel_sim.cpp`) | Grid & Preset | Captures | Verified Strips | Outcome |
| :--- | :---: | ---: | ---: | :---: |
| `Control-0`: Naive single-subspace barcode (`K = 1`) @ `50/50` shutter blend | `Dense` · `Naive` | `12` | `0` | **100% Fail** *(Expected)* |
| `Scenario-1`: `50/50` uniform 2-frame exposure blend (`16.7 ms` shutter) | `Dense` · `Balanced` | `3` | `42` (`14.0`/cap) | **`100% SHA-256 PASS`** |
| `Scenario-2`: `33/33/33` 3-frame dim-room shutter blend | `Dense` · `Safe` | `4` | `54` (`13.5`/cap) | **`100% SHA-256 PASS`** |
| `Scenario-3`: `22 ms` CMOS rolling-shutter scanline tear + `24 px` pan shear | `Dense` · `Balanced` | `5` | `42` | **`100% SHA-256 PASS`** |
| `Scenario-4`: `15 ms` exponential LCD ghost (`beta = 0.16`) + async `MRC` + `DFGC` | `Dense` · `Balanced` | `8` | `44` | **`100% SHA-256 PASS`** |
| `Scenario-5`: Heavy 2D Gaussian defocus blur (`FWHM = 2.7` display px) | `Dense` · `Safe` | `16` | `51` | **`100% SHA-256 PASS`** |
| `Scenario-6`: Uncalibrated display `gamma = 2.4` vs ISP `gamma = 1.9` + `50/50` blend | `Dense` · `Balanced` | `4` | `42` (`10.5`/cap) | **`100% SHA-256 PASS`** |
| `Scenario-7`: `45 deg` 3D tilt + `k_1 = -0.26` barrel (`-0.261` locked) + `254 DN` glare | `Dense` · `Balanced` | `38` | `42` | **`100% SHA-256 PASS`** |
| `Scenario-8`: `1.5 s` (`90`-frame) hand blackout + random clutter + `254 DN` glare | `Dense` · `Turbo` | `103` | `38` | **`100% SHA-256 PASS`** |
| `Control-9`: Fixed `Dense 208x120` on `720p` webcam @ `1.85x` (`2.78x` pixel scale) | `Dense` · `Safe` | `10` | `0` | **100% Aliased** *(Expected)* |
| `Scenario-9`: `720p` webcam @ `1.85x` (`2.78x` pixel scale) + `35%` shutter blend | `Coarse` · `Safe` | `12` | `13` | **`100% SHA-256 PASS`** |
| `Scenario-10`: Live 2-laptop adaptive optical handshake (`Wide -> Coarse -> Dense -> Med + ACK`) | `Adaptive` (`4` grids) | `20` | Continuous `48 KiB` | **`100% Auto-Stop PASS`** |

---

## Quick Start

### Build & Run Native C99 / C++20 Library and Torture Suite

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure

# Run hardware benchmark or encode/decode PPM optical frames across any grid:
./build/airgap_cli info
./build/airgap_cli bench
./build/airgap_cli send my_secret.key /tmp/optical_frames --preset safe --grid wide --extra-frames 4
./build/airgap_cli recv /tmp/optical_frames recovered.key
```

### Zero-Allocation C99 API (`include/airgap/airgap.h`)

```c
#include "airgap/airgap.h"

airgap_config_t cfg;
airgap_config_init(&cfg);
cfg.preset = AIRGAP_PRESET_BALANCED;
cfg.grid   = AIRGAP_GRID_AUTO; /* Wide 104x60 on Safe; Dense 208x120 on Balanced/Turbo */
cfg.flags  = AIRGAP_FLAG_ADAPTIVE_STREAM; /* Optional: enables 2-laptop return beacon rx */

/* Sender: one 64-byte-aligned caller workspace, zero hot-path allocations */
size_t tx_ws_bytes = 0;
airgap_sender_workspace_size(&cfg, payload_len, &tx_ws_bytes);
airgap_sender_t *tx = NULL;
airgap_sender_init(&cfg, payload, payload_len, "archive.tar", tx_arena_64b, tx_ws_bytes, &tx);
airgap_sender_render_frame(
    tx, frame_seq, AIRGAP_PIXFMT_RGBA8, rgba_1664x960, 1664u * 4u, 1664u * 960u * 4u);

/* Receiver: auto-detects grid & preset; optionally emits return optical beacon */
airgap_frame_stats_t stats;
if (airgap_receiver_ingest_frame(rx, AIRGAP_PIXFMT_RGBA8, cam_rgba, w, h, w * 4u, &stats) == AIRGAP_COMPLETE) {
  airgap_receiver_copy_payload(rx, out_buf, out_cap, &out_len); /* SHA-256 verified */
}
airgap_beacon_state_t beacon;
airgap_receiver_feedback(rx, &beacon);
airgap_beacon_render(&beacon, AIRGAP_PIXFMT_RGBA8, 640u, 320u, bcn_rgba, 640u * 4u, 640u * 320u * 4u);
```

### Freestanding Zero-Import WebAssembly & Offline Browser App

`scripts/build_wasm.sh` builds freestanding `purrfec_airgap_simd128.wasm` and `purrfec_airgap_scalar.wasm` (`0` WASI/host imports, `SIMD128 == Scalar` bit-exact parity) powering both Node.js and the zero-dependency offline browser Send/Receive UI in [`web/index.html`](web/index.html):

```bash
bash scripts/build_wasm.sh build/wasm
node bindings/wasm/test_node.mjs build/wasm
```

---

## Architecture, Formal Proofs & Documentation

- **API & Integration Guide:** [`docs/USAGE.md`](docs/USAGE.md) (C99, C++20 `std::span`, WebAssembly ESM, multi-grid + 2-laptop optical handshake, and CLI)
- **Hardware Benchmarks & Torture Receipts:** [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) (`x86-64 AVX-512BW`, `AVX2`, `ARM64 NEON`, `WASM SIMD128`, 10-scenario channel suite)
- **Mathematical Overview:** [`math.md`](math.md) (reflection-parity Walsh eigenspaces, `F_2^2`-graded quadratic-gamma immunity, multi-grid invariance, `MRC`, `DFGC`, `VTC`, and duplex beacon protocol)
- **Zero-Mathlib Lean 4 Proofs (`4/4` Theorems):** [`proofs/airgap_bounds/README.md`](proofs/airgap_bounds/README.md) (`0` external dependencies, `0` `sorry`, `0` custom axioms)

---

## License

BSD-3-Clause. See [`LICENSE`](LICENSE) and [`PATENTS.md`](PATENTS.md).
