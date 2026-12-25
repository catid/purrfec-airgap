# purrfec-airgap — Optical Air-Gap File Transfer

`purrfec-airgap` moves files across a physical air gap — from any computer monitor to a phone, webcam, or second laptop — using **light alone**, with no cables, Wi-Fi, Bluetooth, or USB drives.

Standard animated QR codes treat a camera frame like a clean screenshot. On real displays and cameras, a `16.7 ms` exposure averages consecutive `60 Hz` refreshes together (`0.5 * (+1) + 0.5 * (-1) = 0`), slow VA-LCD panels smear falling transitions over `18 ms`, uncalibrated display and camera gamma curves distort tone levels, and stepping across a room shrinks pixels by `16x` — causing fixed-grid animated barcodes to stall or hit a distance cliff.

`purrfec-airgap` encodes six nested spatial octaves inside a single `60 Hz` stream (`AIRGAP_PRESET_CONTINUOUS`), transferring up to **`3.16 MB/s`** (`256 KiB` in `5` frames) close up while fading smoothly across a **`16:1` distance and zoom range** with zero reconfiguration. Try it directly in your browser at **[purrfec.com/airgap](https://purrfec.com/airgap/)** (click **Load Secret Photo** on a laptop and scan with a phone camera — everything runs locally in WebAssembly with zero network uploads).

![purrfec-airgap 16:1 distance-vs-goodput graceful fade across 6 nested spatial octaves compared to fixed-grid animated barcodes](docs/charts/airgap_graceful_fade.png)

## How It Works

- **Smooth 16:1 Distance Fade (`AIRGAP_PRESET_CONTINUOUS`):** Each `64 x 64` super-cell nests six dyadic wavelet octaves (`64 px` down to `2 px`) into one continuous `Wirehair V3` fountain. Close cameras decode all six octaves at `52.7 KiB/frame`; distant or defocused cameras naturally low-pass filter the fine octaves while the coarse `LDPC`-protected octaves keep streaming without a feedback channel.
- **No Exposure-Blend Cancellation or Rolling-Shutter Stalls:** Even refreshes modulate horizontal-odd reflection modes and odd refreshes modulate vertical-odd modes across ten multi-scale `Caracal` anchors (`4` outer corners, `2` mid-canvas anchors, and `4` close-up micro-anchors). Receivers extract both refreshes from a blended `30 fps` exposure, stitch portrait or landscape CMOS rolling-shutter tears tile-by-tile, and lock onto partial close-up crops even when all outer corners are out of view.
- **Live Display Gamma & LCD Ghost Calibration:** Five static gray bezel patches measure and invert arbitrary display/camera tone curves (`PWL-5` LUT) on every frame before spatial resampling, while a two-patch step pilot estimates separate liquid-crystal rise and fall times to cancel asymmetric `VA-LCD` persistence.
- **Verified Zero-Allocation Decoding & Optional Return Beacon:** Every inner `Bobcat` codeword passes posterior `VTC` verification plus a `32`-bit `CRC-32C` gate inside a single pre-allocated caller arena (`0` hot-path heap allocations), and the completed file is checked against its manifest `SHA-256`. When two laptops face each other, an optional optical return beacon stops the sender automatically on completion.

## Presets & Optical Channel Results

| Preset | Refreshes | Modulation (`1664 x 960` Canvas) | Inner Soft FEC (`Bobcat`) | Frame Payload | Max Goodput (`60 / 120 Hz`) |
| :--- | :-: | :--- | :--- | ---: | ---: |
| **`Continuous`** *(Default)* | `K = 2` | `278` `64x64` super-cells (`6` octaves, Mono `Y`) | `LDPC 1/2` + `TPC 128x128` + `Soft RS(255,223)` | **`52,710 B`** avg | **`3.16 / 6.33 MB/s`** (`16:1` fade) |
| **`Turbo`** | `K = 2` | Discrete `8x8` Walsh grid (`YCoCg-R`) | `Soft RS(255, 223)` `GMD-Chase` | `28,416 B` (`Dense`) | `1.70 / 3.41 MB/s` |
| **`Balanced`** | `K = 2` | Discrete `8x8` Walsh grid (`YCoCg-R`) | `TPC 128x128` + `CRC-32C` | `12,608 B` (`Dense`) | `0.76 / 1.51 MB/s` |
| **`Safe`** | `K = 3` | Discrete `8x8` Walsh grid (Mono `Y`) | `LDPC (2048, 1024)` rate `1/2` | `3,968 B` (`Dense`) | `0.24 / 0.48 MB/s` |

Discrete presets (`Safe`, `Balanced`, `Turbo`) support four auto-detected cell pitches from `24 x 24 px` (`69x40`, `~3x` range) down to `8 x 8 px` (`208x120`, close-up). Selected highlights from the ray-traced optical channel test suite (`tests/airgap_channel_sim.cpp`; full 12-scenario + `64/64` matrix in **[docs/BENCHMARKS.md](docs/BENCHMARKS.md)**):

| Simulated Optical Impairment | Preset | Captures | Transfer | Result |
| :--- | :---: | ---: | :---: | :---: |
| `50/50` two-frame `30 fps` shutter blend (`16.7 ms` exposure) | `Balanced` | `3` | `64 KiB` | `100% SHA-256 PASS` |
| `22 ms` CMOS rolling-shutter tear + `24 px` pan shear | `Balanced` | `5` | `64 KiB` | `100% SHA-256 PASS` |
| `45 deg` 3D perspective tilt + `-0.26` lens barrel + `254 DN` glare | `Balanced` | `33` | `64 KiB` | `100% SHA-256 PASS` |
| Asymmetric `VA-LCD` (`4 ms` rise, `18 ms` fall; aligned / straddled) | `Continuous` | `6` / `7` | `48 KiB` | `100% SHA-256 PASS` |
| Walk-in `4.3x -> 30-frame clutter -> 2.1x -> 1.0x` (`0` feedback) | `Continuous` | `45` (`15` live) | `64 KiB` (`0` false accepts) | `100% SHA-256 PASS` |
| `64`-condition blind `16:1` distance, gamma, defocus & tilt matrix | `Continuous` | `64 / 64` | `100%` blind lock | `64 / 64 SHA-256 PASS` |

## Quick Start

Build the native C99/C++20 library, CLI, and optical channel test suite with CMake:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure

# Benchmark all presets or render/decode a file through portable PPM frames:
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
cfg.preset = AIRGAP_PRESET_CONTINUOUS;

/* Sender: one 64-byte-aligned caller workspace, zero hot-path allocations */
size_t tx_ws_bytes = 0;
airgap_sender_workspace_size(&cfg, payload_len, &tx_ws_bytes);
airgap_sender_t *tx = NULL;
airgap_sender_init(&cfg, payload, payload_len, "archive.tar", tx_arena_64b, tx_ws_bytes, &tx);
airgap_sender_render_frame(
    tx, frame_seq, AIRGAP_PIXFMT_RGBA8, rgba_1664x960, 1664u * 4u, 1664u * 960u * 4u);

/* Receiver: auto-detects Continuous or any discrete preset and grid automatically */
airgap_frame_stats_t stats;
if (airgap_receiver_ingest_frame(rx, AIRGAP_PIXFMT_RGBA8, cam_rgba, w, h, w * 4u, &stats) == AIRGAP_COMPLETE) {
  airgap_receiver_copy_payload(rx, out_buf, out_cap, &out_len); /* SHA-256 verified */
}
```

### Browser App & WebAssembly

Use the hosted offline browser app at **[purrfec.com/airgap](https://purrfec.com/airgap/)**, or build the WebAssembly modules (`purrfec_airgap_simd128.wasm` and `purrfec_airgap_scalar.wasm`) locally for [`web/index.html`](web/index.html) and Node.js:

```bash
bash scripts/build_wasm.sh build/wasm
node bindings/wasm/test_node.mjs build/wasm
```

## Documentation & Formal Proofs

- **[docs/USAGE.md](docs/USAGE.md)** — C99, C++20 `std::span`, and WebAssembly ESM usage, live receiver diagnostics, multi-grid configuration, and two-laptop return beacon setup.
- **[docs/BENCHMARKS.md](docs/BENCHMARKS.md)** — `x86-64 AVX-512BW` and `ARM64 Neoverse-V2` throughput, full 12-scenario ray-traced channel results, and binary/stack footprints.
- **[math.md](math.md)** — Reflection-parity Walsh grading, `64x64` even-envelope `DPW-Tree` construction, `PWL-5` radiometric inversion, and two-slope `VA-LCD` ghost equalization.
- **[proofs/airgap_bounds/README.md](proofs/airgap_bounds/README.md)** — `11` zero-Mathlib Lean 4 theorems verified across four independent proof kernels (`0` `sorry`, `0` custom axioms).

## License

BSD-3-Clause — Copyright (c) 2026 Christopher A. Taylor. See **[LICENSE](LICENSE)** and **[PATENTS.md](PATENTS.md)**.
