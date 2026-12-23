# `purrfec-airgap` Benchmarks & Optical Channel Torture Results (`v1.0.0`)

All numbers below are verified single-thread (`1T`) measurements from [`tools/airgap_cli.cpp`](../tools/airgap_cli.cpp) (`airgap_cli bench`), [`tests/airgap_channel_sim.cpp`](../tests/airgap_channel_sim.cpp), and [`tests/audit_airgap.py`](../tests/audit_airgap.py) with **`0` hot-path heap allocations** (`-Wl,--wrap=malloc`) and **`-fno-exceptions -fno-rtti -fno-lto`**.

---

## 1. Display Frame Geometry & Raw Optical Goodput (`1664 x 960` Canvas)

Each `1664 x 960` display frame comprises `8` independent horizontal strips (`15 x 178 = 2,670` active `8x8` macro-cells per strip: `16` gray-rail calibration cells, `44` subpixel `X`-saddle mesh cells, `72` `3 x M17(24,12) + CRC-12` Golay header cells, `490` BPSK pilot cells, and `2,048` modulated data cells), bounded by `4` corner `120 x 120 px` `Caracal v1.0` `CARACAL_FAR` anchors:

| Preset | Orthogonal Phases $`K`$ | Color Space | Inner `Bobcat v2.0` Soft FEC | Strip Payload | Frame Payload | Display Goodput (`60 Hz` / `120 Hz`) |
| :--- | :-: | :---: | :--- | ---: | ---: | ---: |
| `Safe` | `3` | Monochrome `Y` | `BOBCAT_LDPC_C2_1024_2048` (`4` words, rate `1/2`) | `496 B` | `3,968 B` | **`0.24 / 0.48 MB/s`** (`1.9 / 3.8 Mbps`) |
| `Balanced` *(Default)* | `2` | `YCoCg-R` | `BOBCAT_TPC_128X128_CRC32C` (`1` block, rate `0.78`) | `1,576 B` | `12,608 B` | **`0.76 / 1.51 MB/s`** (`6.1 / 12.1 Mbps`) |
| `Turbo` | `2` | `YCoCg-R` | `BOBCAT_CODEC_RS1B` `(255, 223)` `BOBCAT_RS_GMD_CHASE` (`16` words) | `3,552 B` | `28,416 B` | **`1.70 / 3.41 MB/s`** (`13.6 / 27.3 Mbps`) |

---

## 2. Single-Thread Hardware Latency (`x86-64 AVX-512BW` & `ARM64 Neoverse-V2 NEON`)

End-to-end `256 KiB` transfer benchmark (`airgap_cli bench`, full `1664 x 960` `RGBA8` frame synthesis including `Wirehair V3` fountain encode + `Bobcat` FEC encode + `Caracal` anchors + `4 KiB` inverse-sRGB LUT, and full uncropped `1664 x 960` cold `Caracal` pyramid detection + `100`-saddle refinement + `20,880`-cell SIMD `8x8` 2D `FWHT` + `Bobcat` soft decode/VTC + `Wirehair V3` peeler ingest):

| Preset (`256 KiB` File) | `x86-64` (`AVX-512BW` `1T`) Render | `x86-64` (`AVX-512BW` `1T`) Full Cold Ingest | `ARM64` (`Neoverse-V2 NEON` `1T`) Render | `ARM64` (`Neoverse-V2 NEON` `1T`) Full Cold Ingest | Frames to Complete (`256 KiB`) |
| :--- | ---: | ---: | ---: | ---: | ---: |
| `Safe` (`K = 3`, `LDPC 1/2`) | **`2.16 ms`** (`462.0 FPS`) | `64.01 ms` (`15.6 FPS`) | **`2.52 ms`** (`396.4 FPS`) | `85.09 ms` (`11.8 FPS`) | **`67` frames** (`66.1` ideal) |
| `Balanced` (`K = 2`, `TPC 128x128`) | **`3.61 ms`** (`277.2 FPS`) | `78.54 ms` (`12.7 FPS`) | **`3.51 ms`** (`284.8 FPS`) | `93.89 ms` (`10.7 FPS`) | **`21` frames** (`20.8` ideal) |
| `Turbo` (`K = 2`, `Soft RS1B`) | **`3.85 ms`** (`259.7 FPS`) | **`41.61 ms`** (`24.0 FPS`) | **`3.41 ms`** (`293.6 FPS`) | **`56.80 ms`** (`17.6 FPS`) | **`10` frames** (`9.2` ideal) |

---

## 3. 8-Scenario Deterministic Ray-Traced Optical Torture Suite (`1920 x 1080` Sensor)

[`tests/airgap_channel_sim.cpp`](../tests/airgap_channel_sim.cpp) models physical linear-radiance exposure blending, CMOS rolling-shutter scanline tearing, exponential LCD retention, 2D Gaussian defocus PSF, mismatched display/ISP power-law gamma curves, 3D perspective tilt + Brown-Conrady radial barrel distortion, `254 DN` specular lamp glare, and a `90`-frame (`1.5 s`) complete hand blackout + structured $`H_0`$ noise clutter mid-transfer (`100%` `SHA-256` file recovery and `0` false fountain accepts required on every scenario):

| Scenario | Preset & File Size | Physical Impairments Simulated | Captures Used | Verified Strips | MRC / DFGC Ops | Self-Calibrated $`\hat{k}_1`$ | Result |
| :--- | :---: | :--- | ---: | ---: | ---: | ---: | :---: |
| `Control-0` *(Naive `K = 1`)* | `Naive` (`48 KiB`) | `50/50` 2-frame exposure blend (`16.7 ms` shutter) | `12` | **`0`** (`0%`) | `0 / 0` | `+0.000` | **100% Fail** *(Expected)* |
| `Scenario-1` | `Balanced` (`64 KiB`) | `50/50` uniform 2-frame exposure blend (`step = 2.0`) | **`3`** | **`42`** (`14.0`/cap!) | `0 / 28` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-2` | `Safe` (`24 KiB`) | `33/33/33` 3-frame dim-room shutter blend | **`6`** | **`54`** (`9.0`/cap!) | `20 / 0` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-3` | `Balanced` (`64 KiB`) | `22 ms` CMOS rolling-shutter tear + `24 px` pan shear | **`6`** | **`49`** | `5 / 39` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-4` | `Balanced` (`64 KiB`) | `15 ms` exponential LCD ghost ($`\beta = 0.16`$) + async shutter | **`8`** | **`45`** | `7 / 36` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-5` | `Safe` (`24 KiB`) | Heavy 2D optical defocus blur (`FWHM = 2.7` display px) | **`24`** | **`55`** | `37 / 0` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-6` | `Balanced` (`64 KiB`) | Display $`\gamma = 2.4`$ vs ISP $`\gamma = 1.9`$ + `50/50` blend | **`4`** | **`42`** (`10.5`/cap!) | `2 / 28` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-7` | `Balanced` (`64 KiB`) | `45 deg` 3D perspective tilt + $`k_1 = -0.26`$ barrel + `254 DN` glare | **`42`** | **`43`** | `329 / 97` | **`-0.261`** | **`PASS` (`SHA-256`)** |
| `Scenario-8` | `Turbo` (`128 KiB`) | `90`-frame (`1.5 s`) blackout + $`H_0`$ clutter + `254 DN` glare | **`104`** (`14` live) | **`38`** | `0 / 27` | `+0.000` | **`PASS` (`SHA-256`)** |

---

## 4. Binary Hygiene, Stack & Freestanding WASM Footprint

| Target / Artifact | Max `.su` Stack Frame | `.bss` Mutable Globals | Host Imports | Exports | Binary Size |
| :--- | ---: | ---: | ---: | ---: | ---: |
| `libairgap.so.1` (`x86-64` GCC-13 / Clang-20) | `9,248 B` ($`\le 12,288\text{ B}`$) | `0 B` | libc / libm only | `24` (`AIRGAP_1.0`) | `4.08 MiB` `.text` |
| `libairgap.so.1` (`ARM64` GCC-13 baseline `ARMv8.0-A`) | `9,024 B` ($`\le 12,288\text{ B}`$) | `0 B` | libc / libm only | `24` (`AIRGAP_1.0`) | — |
| `purrfec_airgap_simd128.wasm` (`wasm32` + `SIMD128`) | $`\le 12,288\text{ B}`$ | `0 B` | **`0` imports** | `26` (`24` ABI + `malloc`/`free`) | `1,208.8 KiB` raw / **`497.3 KiB` Brotli** |
| `purrfec_airgap_scalar.wasm` (`wasm32` portable scalar) | $`\le 12,288\text{ B}`$ | `0 B` | **`0` imports** | `26` (`24` ABI + `malloc`/`free`) | `1,034.3 KiB` raw / **`460.6 KiB` Brotli** |
