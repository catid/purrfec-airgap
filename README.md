# purrfec-airgap — Self-Synchronizing Optical Air-Gap File Transfer

`purrfec-airgap` sends files across a physical air gap — from any computer screen to a phone, webcam, or second laptop — using **light alone**, with no cables, Wi-Fi, Bluetooth, or USB drives.

Try it offline in your browser at **[purrfec.com/airgap](https://purrfec.com/airgap/)**: click **Load Secret Photo** on a sender screen and point any phone or laptop camera at the display. Everything runs locally in a dedicated zero-copy WebAssembly Worker (`3.1 ms/frame` at `1080 x 768` inside a `4.59 MiB` arena) with zero network uploads.

![purrfec-airgap optical air-gap goodput across viewing distance, zero-corner partial crops, and real-world display/camera impairments](docs/charts/airgap_graceful_fade.png)

## Why Standard Animated QR Codes Stall

A real camera frame is not a clean digital screenshot. A `16.7 ms` phone shutter integrates light across two consecutive `60 Hz` display refreshes, averaging opposite black-and-white pixels into flat mid-gray (`0.5 * (+1) + 0.5 * (-1) = 0`) while slow `VA-LCD` panels smear falling transitions over `18 ms`.

Fixed-grid barcodes also demand all four outer corner markers in view and a narrow pixel-per-cell window. Step back across a desk and fine cells blur together; hold a phone close or crop off one corner and tracking drops to zero.

## The Core Idea

**1. Point anywhere — zero outer corners required (`91` Bullseyes + `16`-Cell Coordinate Collars).**
`AIRGAP_PRESET_CONTINUOUS` embeds a periodic `13 x 7 = 91` lattice of circular `32 x 32 px` bullseyes across the `1664 x 960` canvas, each framed by `8` static `(u, v)` coordinate cells and `8` dynamic `H8` Hadamard frame-phase beacons. Seeing **any 15% patch of the screen** (`>= 4` bullseyes, with `0` outer corners visible) locks the local 2D screen mesh, measures per-region CMOS rolling-shutter blend weights `(w_main, w_alt, w_prev)`, and tracks local brightness even under `25%` specular lamp glare or `30%` hand occlusion.

**2. Fade smoothly with distance (`5` Orthogonal Linear-Radiance Wavelet Shells).**
After inverting sRGB gamma (`gamma = 2.2`) into linear photon radiance, each of the `390` `64 x 64 px` tiles superposes five mutually orthogonal 2D Haar wavelet shells — from `32 x 64 px` far-field half-tiles (`S-1`) and `16 x 16 px` blocks (`Sfar`) through `8 x 8 px` (`S0`), `4 x 4 px` (`S1`), and `2 x 4 px` (`S2`) micro-cells. Close-up cameras decode all five shells simultaneously; distant or defocused lenses naturally low-pass filter the fine shells while the coarse shells keep streaming with zero reconfiguration and zero cross-shell interference.

**3. Separate blended frames & reassemble ratelessly (`TPC(16,11,4)^2` + `Wirehair V3`).**
Every `120`-bit inner block (`8 B` payload + `24`-bit packet ID + `32`-bit `CRC-32C`, `< 2^-56` false-accept rate) is encoded with a soft-decision `TPC(16, 11, 4)^2` Chase-16 product code (`224` punctured bits) and combined across consecutive camera captures via 3-tap temporal Wiener `MRC` and cross-frame/cross-shell `Turbo-SIC`. Verified slices feed a single rateless **[Wirehair V3](https://github.com/catid/wirehair)** fountain (`0 B` to `32 MiB`) until the full file passes end-to-end `SHA-256` verification.

## Verified Camera, Partial-Crop & Impairment Results

Measured on a `59.4 KB` JPEG transfer across the 37-scenario physical optical camera simulator (`0` false accepts across all runs and `0 / 1,500` false locks on structured room/UI clutter):

| Optical Scenario (`AIRGAP_PRESET_CONTINUOUS`) | Visible Screen | Verified Goodput | Transfer Time | Verification |
| :--- | :---: | ---: | ---: | :---: |
| `1080p` Desktop Camera (`64.6 px/tile`, `60 Hz`) | `100%` | **`184.8 KB/s`** | **`0.32 s`** (`12` frames) | `SHA-256 PASS` |
| `60 Hz` Display x `60 FPS` Phone (`30.6 px/tile`) | `100%` | **`99.1 KB/s`** | **`0.60 s`** (`36` frames) | `SHA-256 PASS` |
| `50%` Center Partial Crop (`0` outer corners) | `50%` | **`73.9 KB/s`** | **`0.80 s`** (`24` frames) | `SHA-256 PASS` |
| Portrait iPhone (`1080 x 768`, `30 Hz` IPS) | `100%` | **`58.3 KB/s`** | **`1.02 s`** (`31` frames) | `SHA-256 PASS` |
| Slow `18 ms` `VA-LCD` Panel Smear (`30 Hz`) | `100%` | **`56.8 KB/s`** | **`1.05 s`** (`32` frames) | `SHA-256 PASS` |
| Async `60 Hz` Display x `37.3 FPS` Rolling Shutter | `100%` | **`55.4 KB/s`** | **`1.07 s`** (`40` frames) | `SHA-256 PASS` |
| `25%` Off-Center Crop (`0` corners) / `30%` Hand Occlusion | `25%` / `70%` | **`47.2` / `45.2 KB/s`** | **`1.26` / `1.31 s`** | `SHA-256 PASS` |
| `45 deg` Oblique Tilt + Barrel Lens / `25%` `254 DN` Glare | `100%` | **`40.3` / `28.8 KB/s`** | **`1.48` / `2.06 s`** | `SHA-256 PASS` |
| `15%` Keyhole Close-Up Crop (`0` outer corners) | `15%` | **`20.7 KB/s`** | **`2.87 s`** (`86` frames) | `SHA-256 PASS` |
| Far-Field `12.2 px/tile` (`~5x` range, `4 KiB` key) | `100%` | **`0.61 KB/s`** | **`6.73 s`** (`0` feedback) | `SHA-256 PASS` |

## Presets (`1664 x 960` Canvas, `AIRGAP_1.0` C99 ABI)

`Continuous` is the recommended one-way preset for phones, webcams, partial crops, and uncalibrated monitors. Discrete 4-corner reflection-parity presets (`Turbo`, `Balanced`, `Safe`) are also built in for locked tripod or two-laptop return-beacon links:

| Preset | Geometry & Framing | Modulation (`1664 x 960`) | Inner Soft FEC | Frame Payload | Raw Rate (`60 / 120 Hz`) |
| :--- | :--- | :--- | :--- | ---: | ---: |
| **`Continuous`** *(Default)* | `91` bullseyes (`>= 15%` any-crop) | `390` `64x64` tiles (`5` Haar shells, Mono `Y`) | `TPC(16, 11, 4)^2` Chase-16 + `CRC-32C` | **`8,552 B`** (`1,069 x 8 B`) | `0.51 / 1.03 MB/s` (`16:1` fade) |
| **`Turbo`** | `4` `Caracal` corner anchors | Discrete `8x8` Walsh grid (`YCoCg-R`) | `Bobcat` `Soft RS(255, 223)` `GMD-Chase` | `28,416 B` (`Dense`) | `1.70 / 3.41 MB/s` |
| **`Balanced`** | `4` `Caracal` corner anchors | Discrete `8x8` Walsh grid (`YCoCg-R`) | `Bobcat` `TPC 128x128` + `CRC-32C` | `12,608 B` (`Dense`) | `0.76 / 1.51 MB/s` |
| **`Safe`** | `4` `Caracal` corner anchors | Discrete `8x8` Walsh grid (Mono `Y`, `K = 3`) | `Bobcat` `LDPC (2048, 1024)` rate `1/2` | `3,968 B` (`Dense`) | `0.24 / 0.48 MB/s` |

## Quick Start

Build the zero-allocation C99/C++20 library, CLI, and ray-traced optical test suite with CMake:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure

# Inspect active SIMD backend, benchmark all presets, or round-trip PPM frames:
./build/airgap_cli info
./build/airgap_cli bench
./build/airgap_cli send secret.key ./optical_frames --extra-frames 2
./build/airgap_cli recv ./optical_frames recovered.key
```

### Zero-Allocation C99 API (`include/airgap/airgap.h`)

```c
#include "airgap/airgap.h"

airgap_config_t cfg;
airgap_config_init(&cfg); /* Defaults to AIRGAP_PRESET_CONTINUOUS (compact 4.59 MiB RX arena) */

/* Sender: one 64-byte-aligned caller workspace, zero hot-path allocations */
size_t tx_ws_bytes = 0;
airgap_sender_workspace_size(&cfg, payload_len, &tx_ws_bytes);
airgap_sender_t *tx = NULL;
airgap_sender_init(&cfg, payload, payload_len, "secret.tar", tx_arena_64b, tx_ws_bytes, &tx);
airgap_sender_render_frame(
    tx, frame_seq, AIRGAP_PIXFMT_RGBA8, rgba_1664x960, 1664u * 4u, 1664u * 960u * 4u);

/* Receiver: Continuous by default; set cfg.preset = AIRGAP_PRESET_BALANCED to also auto-detect discrete grids */
airgap_frame_stats_t stats;
if (airgap_receiver_ingest_frame(rx, AIRGAP_PIXFMT_RGBA8, cam_rgba, w, h, w * 4u, &stats) == AIRGAP_COMPLETE) {
  airgap_receiver_copy_payload(rx, out_buf, out_cap, &out_len); /* SHA-256 verified */
}
```

### Browser App & Freestanding WebAssembly

Build both zero-import WebAssembly modules (`purrfec_airgap_simd128.wasm` and `purrfec_airgap_scalar.wasm`) and run the Node.js bit-exact `SIMD128 == Scalar` & `1080 x 768` latency test suite:

```bash
bash scripts/build_wasm.sh build/wasm
node bindings/wasm/test_node.mjs build/wasm
```

## Documentation & Formal Proofs

- **[docs/USAGE.md](docs/USAGE.md)** — C99, C++20 `std::span`, and WebAssembly ESM usage, live `91`-bullseye & `5`-shell receiver diagnostics, discrete grids, and two-laptop optical return beacon setup.
- **[docs/BENCHMARKS.md](docs/BENCHMARKS.md)** — Verified 37-scenario camera/crop/impairment sweep, 12-scenario + `64 / 64` blind `16:1` ray-traced torture suite, V8 `WASM SIMD128` latency, and workspace/stack/binary footprints.
- **[math.md](math.md)** — Linear-radiance exposure/blur channel model, `91`-bullseye spatial/`H8` collar synchronization, `5`-shell orthogonal 2D Haar hierarchy, `TPC(16,11,4)^2` Wiener `MRC`/`Turbo-SIC`, and reflection-parity Walsh algebra.
- **[proofs/airgap_bounds/README.md](proofs/airgap_bounds/README.md)** — `11` zero-Mathlib Lean 4 theorems verified across four independent proof kernels (`0` `sorry`, `0` custom axioms).

## License

BSD-3-Clause — Copyright (c) 2026 Christopher A. Taylor. See **[LICENSE](LICENSE)** and **[PATENTS.md](PATENTS.md)**.
