# purrfec-airgap — Self-Synchronizing Optical Air-Gap File Transfer

`purrfec-airgap` sends files across a physical air gap — from any computer screen to a phone, webcam, or second laptop — using **light alone**, with no cables, Wi-Fi, Bluetooth, or USB drives.

Try it offline in your browser at **[purrfec.com/airgap](https://purrfec.com/airgap/)**: click **Load Secret Photo** on a sender screen and point any phone or laptop camera at the display. Everything runs locally in a dedicated zero-copy WebAssembly Worker (`143 KiB` Brotli, `2.52 ms/frame` at `1080 x 768` inside a `4.61 MiB` arena) with zero network uploads.

![purrfec-airgap v4.0 optical air-gap goodput across viewing distance, zero-corner partial crops, and real-world display/camera impairments](docs/charts/airgap_graceful_fade.png)

## Why Standard Animated QR Codes Stall

A real camera frame is not a clean digital screenshot. A `16.7 ms` phone shutter integrates light across two consecutive `60 Hz` display refreshes, averaging opposite black-and-white pixels into flat mid-gray (`0.5 * (+1) + 0.5 * (-1) = 0`) while slow `VA-LCD` panels smear falling transitions over `18 ms`.

Fixed-grid barcodes also demand all four outer corner markers in view and a narrow pixel-per-cell window. Step back across a desk and fine cells blur together; hold a phone close or crop off one corner and tracking drops to zero.

## How It Works

**1. Point anywhere — zero outer corners required (`91` Bullseyes + `16`-Cell Coordinate Collars).**
Each `1664 x 960` optical frame embeds a periodic `13 x 7 = 91` lattice of circular `32 x 32 px` bullseyes, each framed by `8` static `(u, v)` coordinate cells and `8` dynamic `H8` Hadamard frame-phase beacons. Seeing **any 15% patch of the screen** (`>= 4` bullseyes, with `0` outer corners visible) locks a `9 x 5` non-rigid 2D screen mesh, measures per-region CMOS rolling-shutter blend weights, and tracks local brightness under `25%` specular lamp glare or `30%` hand occlusion.

**2. Fade smoothly with distance (`5` Orthogonal Linear-Radiance Wavelet Shells).**
After inverting sRGB gamma (`gamma = 2.2`) into linear photon radiance, each of the `390` `64 x 64 px` tiles superposes five mutually orthogonal 2D Haar wavelet shells — from `32 x 64 px` far-field half-tiles (`S-1`) and `16 x 16 px` blocks (`Sfar`) through `8 x 8 px` (`S0`), `4 x 4 px` (`S1`), and `2 x 4 px` (`S2`) micro-cells. Close-up cameras decode all five shells simultaneously; distant or defocused lenses naturally low-pass filter the fine shells while the coarse shells keep streaming with zero reconfiguration and zero cross-shell interference.

**3. Separate blended frames & reassemble ratelessly (`RM-Polar` + `SipHash-2-4` + `Wirehair V3`).**
Every `224`-bit inner codeword uses a tail-shortened hybrid Reed-Muller / Polar code (`B8` `(224, 104)` `d_min = 16`, `Boot142` `(224, 142)`, and `H16` `(224, 168)` `d_min = 8`) decoded via Winsorized-L1 soft calibration, lazy-copy `Fast-SSCL` (`L = 1 → 8`), temporal Wiener `MRC`, and cross-shell `Turbo-SIC`. Each unit is whitened and authenticated by a `40`-bit keyed `SipHash-2-4` tag (`<= 2^-40` per-unit false-accept rate), feeding a single rateless **[Wirehair V3](https://github.com/catid/wirehair)** fountain (`0 B` to `32 MiB`) with end-to-end `SHA-256` verification.

## Verified Camera, Partial-Crop & Impairment Results

Measured on a `59.4 KB` JPEG transfer across the 38-scenario physical optical camera simulator (`0` false accepts across `104,000` hostile/noise frames and `0 / 1,500` false locks on structured room/UI clutter):

| Optical Scenario | Visible Screen | Verified Goodput | Transfer Time | Verification |
| :--- | :---: | ---: | ---: | :---: |
| `1080p` Desktop Camera (`64.5 px/tile`, Fast IPS / Universal) | `100%` | **`316.7` / `277.1 KB/s`** | **`0.19` / `0.21 s`** (`7–8` caps) | `SHA-256 PASS` |
| `60 Hz` Display x `60 FPS` Phone (`30.6 px/tile`) | `100%` | **`169.8 KB/s`** | **`0.35 s`** (`21` caps) | `SHA-256 PASS` |
| `1280 x 800` Laptop Webcam (`45.0 px/tile`, `30 Hz`) | `100%` | **`138.6 KB/s`** | **`0.43 s`** (`16` caps) | `SHA-256 PASS` |
| `50%` Center Partial Crop (`0` outer corners) | `50%` | **`116.7` / `110.9 KB/s`** | **`0.51` / `0.54 s`** (`19–20` caps) | `SHA-256 PASS` |
| Portrait iPhone (`1080 x 768`, `30 Hz` IPS / OLED / Retina) | `100%` | **`105.6 KB/s`** | **`0.56 s`** (`21` caps) | `SHA-256 PASS` |
| Slow `18 ms` `VA-LCD` Panel Smear (`30 Hz`) | `100%` | **`100.8 KB/s`** | **`0.59 s`** (`22` caps) | `SHA-256 PASS` |
| Async `60 Hz` Display x `37.3 FPS` Rolling Shutter | `100%` | **`92.4 KB/s`** | **`0.64 s`** (`24` caps) | `SHA-256 PASS` |
| `25%` Partial Crop (`0` corners) / `30%` Hand Occlusion | `25%` / `70%` | **`73.9` / `82.1 KB/s`** | **`0.80` / `0.72 s`** | `SHA-256 PASS` |
| `45 deg` Oblique Tilt + Barrel Lens / `25%` `254 DN` Glare | `100%` | **`82.1` / `39.6 KB/s`** | **`0.72` / `1.50 s`** | `SHA-256 PASS` |
| `15%` Keyhole Close-Up Crop (`0` outer corners) | `15%` | **`33.1–44.3 KB/s`** | **`1.34–1.80 s`** (`50–67` caps) | `SHA-256 PASS` |
| Far-Field `12.0 px/tile` (`~5x` range, `4 KiB` key) | `100%` | **`0.42 KB/s`** (`520 / 520` blks) | **`9.7 s`** (`0` feedback) | `SHA-256 PASS` |

## Display Profiles (`1664 x 960` Canvas, `AIRGAP_4.0` C99 ABI)

Receivers require zero display configuration: the sender's active display profile is self-signaled inside `1` bit of the `Boot142` inner descriptor and latched automatically on the first locked frame.

| Sender Display Profile | `S2` Fine-Shell Allocation | Target Display Hardware | Frame Payload | Raw Display Rate (`60 / 120 Hz`) |
| :--- | :--- | :--- | ---: | ---: |
| **`AIRGAP_DISPLAY_UNIVERSAL`** *(Default)* | `Sub-0` `H16` + Period-2 `H16 / B8` `Sub-1` (`28 B/tile`) | Any monitor, projector, laptop, or slow `18 ms` `VA-LCD` | **`14,568 B`** (`1,821 x 8 B`) | **`0.87 / 1.75 MB/s`** |
| **`AIRGAP_DISPLAY_FAST_IPS_OLED`** | `Dual-H16` on `Sub-0` & `Sub-1` (`32 B/tile`) | Low-persistence `IPS`, `OLED`, `Mini-LED`, or `120 Hz` panels | **`16,056 B`** (`2,007 x 8 B`) | **`0.96 / 1.93 MB/s`** |

## Quick Start

Build the zero-allocation C99/C++20 library, CLI, and ray-traced optical test suite with CMake (`Wirehair V3` is the sole dependency):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure

# Inspect active SIMD backend, benchmark end-to-end transfer, or round-trip PPM frames:
./build/airgap_cli info
./build/airgap_cli bench
./build/airgap_cli send secret.key ./optical_frames --display universal --extra-frames 2
./build/airgap_cli recv ./optical_frames recovered.key
```

### Zero-Allocation C99 API (`include/airgap/airgap.h`)

```c
#include "airgap/airgap.h"

airgap_config_t cfg;
airgap_config_init(&cfg); /* Universal profile, zero hot-path allocations */

/* Sender: one 64-byte-aligned caller workspace */
size_t tx_ws_bytes = 0;
airgap_sender_workspace_size(&cfg, payload_len, &tx_ws_bytes);
airgap_sender_t *tx = NULL;
airgap_sender_init(&cfg, payload, payload_len, "secret.tar", tx_arena_64b, tx_ws_bytes, &tx);
airgap_sender_render_frame(
    tx, frame_seq, AIRGAP_PIXFMT_RGBA8, rgba_1664x960, 1664u * 4u, 1664u * 960u * 4u);

/* Receiver: auto-detects sender display profile, frame phase, and partial crops */
airgap_frame_stats_t stats;
if (airgap_receiver_ingest_frame(rx, AIRGAP_PIXFMT_RGBA8, cam_rgba, w, h, w * 4u, &stats) == AIRGAP_COMPLETE) {
  airgap_receiver_copy_payload(rx, out_buf, out_cap, &out_len); /* SHA-256 verified */
}
```

### Browser App & Freestanding WebAssembly

Build both zero-import WebAssembly modules (`purrfec_airgap_simd128.wasm` at `143.3 KiB` Brotli and `purrfec_airgap_scalar.wasm` at `137.1 KiB` Brotli) and run the Node.js bit-exact `SIMD128 == Scalar` & `1080 x 768` latency test suite:

```bash
bash scripts/build_wasm.sh build/wasm
node bindings/wasm/test_node.mjs build/wasm
```

## Documentation & Formal Proofs

- **[docs/USAGE.md](docs/USAGE.md)** — `22`-symbol `AIRGAP_4.0` C99 API, C++20 `std::span` wrappers, WebAssembly ESM & TypeScript definitions, live `5`-shell diagnostics, and two-laptop `SipHash-2-4` return ACK beacon setup.
- **[docs/BENCHMARKS.md](docs/BENCHMARKS.md)** — Verified 38-scenario camera/crop/impairment sweep, 12-scenario + `64 / 64` blind ray-traced torture suite, V8 `WASM SIMD128` latency, and workspace/stack/binary footprints.
- **[math.md](math.md)** — Linear-radiance exposure/persistence channel model, `91`-bullseye spatial/`H8` collar synchronization, `5`-shell orthogonal 2D Haar hierarchy, tail-shortened `RM-Polar` + `SipHash-2-4` inner codec, and Period-2 `VA-LCD` parity.
- **[proofs/airgap_bounds/README.md](proofs/airgap_bounds/README.md)** — `11` zero-Mathlib Lean 4 theorems verified across four independent proof kernels (`0` `sorry`, `0` custom axioms).

## License

BSD-3-Clause — Copyright (c) 2026 Christopher A. Taylor. See **[LICENSE](LICENSE)** and **[PATENTS.md](PATENTS.md)**.
