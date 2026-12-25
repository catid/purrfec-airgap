# `purrfec-airgap` — Scale-Continuous 60 Hz `DPW-Tree` & Duplex Optical Fountain Bridge (`v2.2.0`)

`purrfec-airgap` moves arbitrary files across a strict physical air gap — from any computer monitor to any smartphone, webcam, or facing laptop — using **light alone**, with **zero Wi-Fi/Bluetooth/USB** and **zero heap allocations** in the hot loop.

Standard animated QR codes and color-tile streams treat a camera frame like a clean digital screenshot. On real displays and cameras, a `16.7 ms` exposure averages two consecutive `60 Hz` refreshes together (`0.5 * (+1) + 0.5 * (-1) = 0`), slow VA-LCD panels smear falling transitions over `18 ms`, uncalibrated monitor/ISP gamma curves cross-couple channels, and walking across a room shrinks pixels by `16x` — causing fixed-grid animated barcodes to stall or hit a hard Nyquist cliff.

`purrfec-airgap` `v2.2.0` turns those physical failures into orthogonal algebra. Its flagship **`AIRGAP_PRESET_CONTINUOUS`** (`60 Hz` **`4,095`-DoF Dyadic Parity-Walsh Tree**, `DPW-Tree`) embeds six nested spatial octaves inside `278` active `64 x 64` super-cells (`256` payload + `22` 2D-distributed pilot super-cells) framed by `10` multi-scale `CARACAL_FAR` anchors (`4` outer `180x180`, `2` mid `128x128`, and `4` close-up `64x64` micro-anchors), delivering **`3.16 MB/s @ 60 Hz`** (`256 KiB` in **`5` frames**) while degrading gracefully with **zero distance cliff** across a **`16:1` (`0.125x` to `3.6x+`)** camera scale and close-up zoom range — decoding cleanly across **2D portrait/landscape CMOS rolling-shutter tears**, **native-resolution locked display ROI crops**, and **any partial screen crop** (even dead-center or close-up with `0` outer corners and `0` Golay bars in view) — while retaining `100%` compatibility with the `29`-symbol `AIRGAP_1.0` C99 ABI, all four discrete cell grids (`69x40` to `208x120`), and the two-laptop optical return beacon.

![purrfec-airgap 16:1 distance-vs-goodput graceful fade across 6 nested DPW-Tree octaves compared to fixed-grid animated barcodes](docs/charts/airgap_graceful_fade.png)

---

## Why It Works

1. **Cliff-Free `4,095`-DoF `60 Hz` `DPW-Tree` Across `16:1` Distance (`AIRGAP_PRESET_CONTINUOUS`):**
   Every `64 x 64` super-cell encodes a six-octave dyadic tree (`64 px` down to `2 px`) into one continuous `Wirehair V3` fountain. Coarse octaves (`Levels 0..3`, `Bobcat` rate-`1/2` `LDPC`) build a reflection-even `V_{0,0}` envelope `1 - |C_4(b)| >= 0.34` (`wc = {0.310, 0.150, 0.110, 0.090}`), and fine octaves (`Level 4` `TPC 128x128` + `Level 5` `RS(255,223)` `GMD-Chase`, `wf = {0.48, 0.52}`) ride inside the remaining headroom. Close up, all six octaves decode simultaneously (`52,710 B/frame`); across a room or under heavy defocus, optical blur simply low-pass filters fine octaves while coarse octaves keep streaming cleanly with zero back-channel.

```text
  64x64 Super-Cell (2,730 Even V_{1,0} + 1,365 Odd V_{0,1} = 4,095 Non-DC DoF @ 60 Hz)
  +-----------------------------------------------------------------------------------+
  | L0 (64x64,  1 mode ) + L1 (32x32,  4 modes) + L2 (16x16, 16 modes) -> LDPC (1/2)  |
  | L3 ( 8x8 , 128 Even /  64 Odd modes)  [Coarse V_{0,0} envelope |C_4| <= 0.66]     |
  +-----------------------------------------------------------------------------------+
  | L4 ( 4x4 , 512 Even / 256 Odd modes)  -> TPC (128x128 + CRC-32C, wf0 = 0.48)      |
  | L5 ( 2x2 , 2048 Even / 1024 Odd modes)-> Soft RS(255,223) GMD-Chase (wf1 = 0.52)  |
  +-----------------------------------------------------------------------------------+
```

2. **Zero Exposure-Blend Cancellation, 2D Rolling-Shutter Stitching & Close-Up Partial-View Lock:**
   Even refreshes modulate horizontal-odd Klein-parity modes (`V_{1,0}`) and Odd refreshes modulate vertical-odd modes (`V_{0,1}`), backed by six redundant Klein-parity `M17` Golay header bands (`FullTop`, `AuxTopL`, `AuxTopR`, `Mid`, `BotL`, `BotR`) and ten multi-scale `CARACAL_FAR` anchors (`4` outer `180 x 180` corners, `2` mid `128 x 128` center anchors, and `4` close-up `64 x 64` micro-anchors). Whether a `30 fps` shutter blends `(2t, 2t+1)` or straddles `(2t+1, 2t+2)`, a portrait or landscape CMOS sensor tears across consecutive refreshes, or a hand-held camera zooms in so `0` outer corners and `0` Golay header bars remain in view, 2D pilot `fseq` auto-sync, spatially localized micro-chunks (`8`-tile `L5`, `16`-tile `L3`, 2D-staggered `L4`, `112 B` fountain blocks up to `4 MiB`), and rank-adaptive `64 / 32 / 16 / 8` resampling stitch every visible patch seamlessly (`Lean 4` Theorems `05`, `08`, `09`).
3. **Zero-Parameter `5`-Knot PWL Radiometric Inversion & Asymmetric VA-LCD Smear DFE:**
   Five static bezel patches (`m = {0.00, 0.25, 0.50, 0.75, 1.00}`) calibrate a monotone `5`-knot piecewise-linear (`PWL-5`) inverse tone LUT on every frame before spatial resampling, handling arbitrary display/ISP gamma curves (`2.6` vs `1.8`) and ambient veil (`Lean 4` Theorem `11`). Next to the staircase, a `2`-patch temporal step pilot (`0->1->1->0` and `1->0->0->1`) measures separate liquid-crystal rise and fall time constants `(tau_r, tau_f)` live, driving `1`-tap temporal DFE on fast IPS panels and a `2`-slope piecewise-linear RC inverse on asymmetric `VA-LCD (4 ms, 18 ms)` panels.
4. **Four Auto-Detected Discrete Multi-Resolution Grids & Optional Two-Laptop Return Beacon:**
   All `v1.1` presets (`Safe` `K = 3`, `Balanced` `K = 2`, `Turbo` `K = 2`) across `24 px`, `16 px`, `12 px`, and `8 px` cell grids remain `100%` supported and auto-detected via the Bottom-Left `CARACAL_FAR` anchor (`IDs 64..319`), alongside the `2`-tag `CARACAL_FAR` return beacon (`IDs 512..2559` + `CRC-4`) for automatic `SHA-256` completion stop when two laptops face each other.
5. **Zero-Allocation Three-Cat Stack (`Caracal` + `Bobcat` + `Wirehair V3`):**
   Every FEC codeword is verified by `Bobcat`'s Bayesian Neyman-Pearson + Forney `VTC` gate plus an outer `32`-bit Castagnoli `CRC-32C` (`0` false accepts across `H0` clutter and hand blackouts) inside a single 64-byte-aligned caller arena (`0` hot-path `malloc`/`free`, `0 B` `.bss`, `<= 12,288 B` stack frames across `x86-64`, `ARM64`, and freestanding `0`-import `WASM SIMD128`).

---

## Presets & Cell Grids (`1664 x 960` Canvas)

| Preset | Orthogonal Refreshes | Spatial Hierarchy / Color | Inner `Bobcat` Soft FEC | Frame Capacity | Max Goodput (`60 / 120 Hz`) |
| :--- | :-: | :---: | :--- | ---: | ---: |
| **`Continuous`** *(v2.2 Flagship)* | `K = 2` (`60 Hz`) | `278` `64x64` `DPW-Tree` (`6` octaves, Mono `Y`) | `LDPC` (`L0..3`) + 2D-Staggered `TPC` (`L4`) + `Soft RS1B` (`L5`) | **`52,710 B`** avg (`68.5` / `36.9 KiB`) | **`3.16 / 6.33 MB/s`** (`16:1` cliff-free) |
| **`Safe`** | `K = 3` | Discrete `8x8` Walsh (Mono `Y`) | `LDPC` `(2048, 1024)` rate `1/2` | `3,968 B` (`Dense`) / `992 B` (`Wide`) | `0.24 / 0.48 MB/s` (`Dense`) |
| **`Balanced`** | `K = 2` | Discrete `8x8` Walsh (`YCoCg-R`) | `TPC` `128x128` + `CRC-32C` | `12,608 B` (`Dense`) | `0.76 / 1.51 MB/s` |
| **`Turbo`** | `K = 2` | Discrete `8x8` Walsh (`YCoCg-R`) | `Soft RS(255, 223)` `GMD-Chase` | `28,416 B` (`Dense`) | `1.70 / 3.41 MB/s` |

| Discrete Grid (`Safe` / `Balanced` / `Turbo`) | Cell Pitch | Strips / Frame | Corner Anchors | Target Distance / Sensor Regime |
| :--- | :-: | :-: | :-: | :--- |
| **`COARSE_69X40`** (`1`) | `24 x 24 px` | `1` | `180 x 180 px` | `~3x` range · `480p`–`720p` webcams across a room |
| **`WIDE_104X60`** (`2`) | `16 x 16 px` | `2` | `150 x 150 px` | `~2x` range · default for 1-way `Safe` on `720p` webcams |
| **`MED_138X80`** (`3`) | `12 x 12 px` | `4` | `135 x 135 px` | `~1.5x` range · mid-range desktop or angled `1080p` scanning |
| **`DENSE_208X120`** (`4`) | `8 x 8 px` | `8` | `120 x 120 px` | `1x` nominal · default for `Balanced` & `Turbo` |

---

## 12-Scenario Deterministic Ray-Traced Optical Torture Suite

| Adversarial Optical Profile (`tests/airgap_channel_sim.cpp`) | Mode / Grid | Captures | Verified Units | Outcome |
| :--- | :---: | ---: | ---: | :---: |
| `Control-0`: Naive single-subspace barcode (`K = 1`) @ `50/50` shutter blend | `Dense` · `Naive` | `12` | `0` | **100% Fail** *(Expected)* |
| `Scenario-1`: `50/50` uniform 2-frame exposure blend (`16.7 ms` shutter) | `Dense` · `Balanced` | `3` | `42` (`14.0`/cap) | **`100% SHA-256 PASS`** |
| `Scenario-2`: `33/33/33` 3-frame dim-room shutter blend | `Dense` · `Safe` | `4` | `54` (`13.5`/cap) | **`100% SHA-256 PASS`** |
| `Scenario-3`: `22 ms` CMOS rolling-shutter scanline tear + `24 px` pan shear | `Dense` · `Balanced` | `5` | `42` | **`100% SHA-256 PASS`** |
| `Scenario-4`: `15 ms` exponential LCD ghost (`beta = 0.16`) + async `MRC` + `DFGC` | `Dense` · `Balanced` | `8` | `44` | **`100% SHA-256 PASS`** |
| `Scenario-5`: Heavy 2D Gaussian defocus blur (`FWHM = 2.7` display px) | `Dense` · `Safe` | `16` | `51` | **`100% SHA-256 PASS`** |
| `Scenario-6`: Uncalibrated display `gamma = 2.4` vs ISP `gamma = 1.9` + `50/50` blend | `Dense` · `Balanced` | `4` | `42` (`10.5`/cap) | **`100% SHA-256 PASS`** |
| `Scenario-7`: `45 deg` 3D tilt + `k1 = -0.26` barrel (`-0.261` locked) + `254 DN` glare | `Dense` · `Balanced` | `38` | `42` | **`100% SHA-256 PASS`** |
| `Scenario-8`: `1.5 s` (`90`-frame) hand blackout + `H0` clutter + `254 DN` glare | `Dense` · `Turbo` | `103` | `38` | **`100% SHA-256 PASS`** |
| `Control-9`: Fixed `Dense 208x120` on `720p` webcam @ `1.85x` (`2.78x` pixel scale) | `Dense` · `Safe` | `10` | `0` | **100% Aliased** *(Expected)* |
| `Scenario-9`: `720p` webcam @ `1.85x` (`2.78x` pixel scale) + `35%` shutter blend | `Coarse` · `Safe` | `12` | `13` | **`100% SHA-256 PASS`** |
| `Scenario-10`: Live 2-laptop adaptive optical handshake (`Wide -> Coarse -> Dense -> Med + ACK`) | `Adaptive` (`4` grids) | `20` | Continuous `48 KiB` | **`100% Auto-Stop PASS`** |
| `Scenario-11A`: Asymmetric `VA-LCD (4 ms rise, 18 ms fall)` smear (`straddle = 0` & `1`) | `Continuous` `DPW-Tree` | `6` / `7` | `48 KiB` (`straddle = 0/1`) | **`100% SHA-256 PASS`** |
| `Scenario-11B`: Multi-distance `4.3x -> 30-frame H0 clutter -> 2.1x -> 1.0x` fade (`0` feedback) | `Continuous` `DPW-Tree` | `44` | `64 KiB` (`0` `H0` FA) | **`100% SHA-256 PASS`** |
| `Scenario-12`: **`64`-condition blind `16:1` matrix** (`0.125x..2.0x` x Nominal, Gamma `2.6/1.8`, Defocus+Veil, `45 deg` Tilt) | `Continuous` `DPW-Tree` | `64` runs | **`64 / 64 PASS`** | **`100% SHA-256 PASS`** |

---

## Quick Start

### Build & Run Native C99 / C++20 Library and 12-Scenario Torture Suite

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure

# Benchmark all presets (including Continuous 60 Hz DPW-Tree) or encode/decode PPM frames:
./build/airgap_cli info
./build/airgap_cli bench
./build/airgap_cli send my_secret.key /tmp/optical_frames --preset continuous --extra-frames 2
./build/airgap_cli recv /tmp/optical_frames recovered.key
```

### Zero-Allocation C99 API (`include/airgap/airgap.h`)

```c
#include "airgap/airgap.h"

airgap_config_t cfg;
airgap_config_init(&cfg);
cfg.preset = AIRGAP_PRESET_CONTINUOUS; /* 60 Hz 4,095-DoF DPW-Tree (16:1 cliff-free) */

/* Sender: one 64-byte-aligned caller workspace, zero hot-path allocations */
size_t tx_ws_bytes = 0;
airgap_sender_workspace_size(&cfg, payload_len, &tx_ws_bytes);
airgap_sender_t *tx = NULL;
airgap_sender_init(&cfg, payload, payload_len, "archive.tar", tx_arena_64b, tx_ws_bytes, &tx);
airgap_sender_render_frame(
    tx, frame_seq, AIRGAP_PIXFMT_RGBA8, rgba_1664x960, 1664u * 4u, 1664u * 960u * 4u);

/* Receiver: auto-detects Continuous DPW-Tree or any discrete grid & preset automatically */
airgap_frame_stats_t stats;
airgap_receiver_diagnostics_t diag;
if (airgap_receiver_ingest_frame(rx, AIRGAP_PIXFMT_RGBA8, cam_rgba, w, h, w * 4u, &stats) == AIRGAP_COMPLETE) {
  airgap_receiver_copy_payload(rx, out_buf, out_cap, &out_len); /* SHA-256 verified */
}
airgap_receiver_diagnostics(rx, &diag); /* Zero-alloc 256 B anchor/crop/band/octave telemetry */
```

### Freestanding Zero-Import WebAssembly & Offline Browser App

`scripts/build_wasm.sh` compiles freestanding `purrfec_airgap_simd128.wasm` and `purrfec_airgap_scalar.wasm` (`0` WASI/host imports, `SIMD128 == Scalar` bit-exact parity across all presets including `Continuous`) for Node.js and the offline browser Send/Receive UI in [`web/index.html`](web/index.html) (featuring `20 / 30 / 60 / 120 FPS` mobile camera pacing, native-res locked-ROI cropping, Live Field Diagnostics, and 1-tap `Copy Diagnostics` JSON export):

```bash
bash scripts/build_wasm.sh build/wasm
node bindings/wasm/test_node.mjs build/wasm
```

---

## Architecture, Formal Proofs & Documentation

- **API & Integration Guide:** [`docs/USAGE.md`](docs/USAGE.md) (C99, C++20 `std::span`, WebAssembly ESM, `AIRGAP_PRESET_CONTINUOUS`, multi-grid + 2-laptop optical handshake, and CLI)
- **Hardware Benchmarks & Torture Receipts:** [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) (`x86-64 AVX-512BW`, `AVX2`, `ARM64 Neoverse-V2 NEON`, `WASM SIMD128`, 12-scenario + `64/64` blind `16:1` torture suite)
- **Mathematical Overview:** [`math.md`](math.md) (`64x64` `DPW-Tree` `V_{0,0}` envelope, `5`-knot PWL inversion, `2`-patch `(tau_r, tau_f)` VA-LCD DFE, reflection-parity Walsh algebra, `MRC`, `VTC`, and return beacon)
- **Zero-Mathlib Lean 4 Proofs (`11/11` Theorems):** [`proofs/airgap_bounds/README.md`](proofs/airgap_bounds/README.md) (`0` external dependencies, `0` `sorry`, `0` custom axioms, verified across `4` independent proof kernels)

---

## License

BSD-3-Clause. See [`LICENSE`](LICENSE) and [`PATENTS.md`](PATENTS.md).
