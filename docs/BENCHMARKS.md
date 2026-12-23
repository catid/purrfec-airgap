# `purrfec-airgap` Benchmarks & Optical Channel Torture Results (`v1.1.0`)

All numbers below are verified single-thread (`1T`) measurements from [`tools/airgap_cli.cpp`](../tools/airgap_cli.cpp) (`airgap_cli bench`), [`tests/airgap_channel_sim.cpp`](../tests/airgap_channel_sim.cpp), and [`tests/audit_airgap.py`](../tests/audit_airgap.py) with **`0` hot-path heap allocations** (`-Wl,--wrap=malloc`) and **`-fno-exceptions -fno-rtti -fno-lto`**.

---

## 1. Multi-Resolution Cell Grids & Raw Optical Goodput (`1664 x 960` Canvas)

Every `1664 x 960` display frame uses one of four `consteval` `.rodata` cell grids (`0 B` `.bss`), each carrying **exact `2,048` modulated data cells + `72` `3 x M17(24,12) + CRC-12` Golay header cells per strip** and auto-detected from the Bottom-Left `CARACAL_FAR` corner anchor (`IDs 64..191`):

| Grid (`airgap_grid_t`) | Cell Pitch | Strips / Frame | Pilots / Strip | Corner `CARACAL_FAR` | Working Distance / Target Camera |
| :--- | :-: | :-: | :-: | :-: | :--- |
| `AIRGAP_GRID_COARSE_69X40` (`1`) | `24 x 24 px` | `1` | `332` | `180 x 180 px` | **`~3x` range** (`480p`–`720p` across-the-room webcams) |
| `AIRGAP_GRID_WIDE_104X60` (`2`) | `16 x 16 px` | `2` | `348` | `150 x 150 px` | **`~2x` range** (**default for 1-way `Safe`**, `720p` laptop webcams) |
| `AIRGAP_GRID_MED_138X80` (`3`) | `12 x 12 px` | `4` | `148` | `135 x 135 px` | **`~1.5x` range** (mid-range / angled desktop `1080p`) |
| `AIRGAP_GRID_DENSE_208X120` (`4`) | `8 x 8 px` | `8` | `490` | `120 x 120 px` | **`1x` nominal** (**default for `Balanced` & `Turbo`**, `100%` `v1.0` layout) |

| Preset | Orthogonal Phases $`K`$ | Color Space | Inner `Bobcat v2.0` Soft FEC | Strip Payload | `Dense` Frame Payload | Max Display Goodput (`Dense` @ `60 / 120 Hz`) |
| :--- | :-: | :---: | :--- | ---: | ---: | ---: |
| `Safe` | `3` | Monochrome `Y` | `BOBCAT_LDPC_C2_1024_2048` (`4` words, rate `1/2`) | `496 B` | `3,968 B` (`992 B` on `Wide`) | **`0.24 / 0.48 MB/s`** (`0.06 / 0.12 MB/s` on `Wide`) |
| `Balanced` *(Default)* | `2` | `YCoCg-R` | `BOBCAT_TPC_128X128_CRC32C` (`1` block, rate `0.78`) | `1,576 B` | `12,608 B` | **`0.76 / 1.51 MB/s`** (`6.1 / 12.1 Mbps`) |
| `Turbo` | `2` | `YCoCg-R` | `BOBCAT_CODEC_RS1B` `(255, 223)` `BOBCAT_RS_GMD_CHASE` (`16` words) | `3,552 B` | `28,416 B` | **`1.70 / 3.41 MB/s`** (`13.6 / 27.3 Mbps`) |

---

## 2. Single-Thread Hardware Latency (`x86-64 AVX-512BW` & `ARM64 Neoverse-V2 NEON`)

End-to-end `256 KiB` transfer benchmark (`airgap_cli bench`, full `1664 x 960` `RGBA8` frame synthesis including `Wirehair V3` fountain encode + `Bobcat` FEC encode + `Caracal` anchors + `4 KiB` inverse-sRGB LUT, and full uncropped `1664 x 960` cold `Caracal` pyramid detection + interior `X`-saddle refinement + SIMD `8x8` 2D `FWHT` + `Bobcat` soft decode/VTC + `Wirehair V3` peeler ingest):

| Preset & Default Grid (`256 KiB` File) | `x86-64` (`AVX-512BW` `1T`) Render | `x86-64` (`AVX-512BW` `1T`) Full Cold Ingest | `ARM64` (`Neoverse-V2 NEON` `1T`) Render | `ARM64` (`Neoverse-V2 NEON` `1T`) Full Cold Ingest | Frames to Complete (`256 KiB`) |
| :--- | ---: | ---: | ---: | ---: | ---: |
| `Safe` (`Wide 104x60`, `K = 3`, `LDPC 1/2`) | **`1.07 ms`** (`935.1 FPS`) | `92.34 ms` (`10.8 FPS`) | **`1.54 ms`** (`650.8 FPS`) | `74.50 ms` (`13.4 FPS`) | **`265` frames** (`2` strips/frame) |
| `Safe` (`Dense 208x120`, `K = 3`, `LDPC 1/2`) | **`2.47 ms`** (`405.0 FPS`) | `68.68 ms` (`14.6 FPS`) | — | — | **`67` frames** (`8` strips/frame) |
| `Balanced` (`Dense 208x120`, `K = 2`, `TPC`) | **`4.10 ms`** (`244.0 FPS`) | `81.62 ms` (`12.3 FPS`) | **`3.73 ms`** (`268.4 FPS`) | `93.89 ms` (`10.7 FPS`) | **`21` frames** (`20.8` ideal) |
| `Turbo` (`Dense 208x120`, `K = 2`, `Soft RS1B`) | **`4.45 ms`** (`224.6 FPS`) | **`44.91 ms`** (`22.3 FPS`) | **`3.64 ms`** (`274.9 FPS`) | **`56.80 ms`** (`17.6 FPS`) | **`10` frames** (`9.2` ideal) |

On pinned-core `x86-64 AVX-512BW`, `COARSE_69X40` renders at **`0.79 ms` (`1,258.7 FPS`)** (`Safe`), `MED_138X80` ingests at **`34.46 ms` (`29.0 FPS`)** (`Turbo`), and the optional 2-laptop `640 x 360` optical return beacon runs at **`0.712 ms` (`1,405.1 FPS`)** render / **`15.66 ms` (`63.9 FPS`)** ingest.

---

## 3. 10-Scenario Deterministic Ray-Traced Optical Torture Suite (`720p` & `1080p` Sensors)

[`tests/airgap_channel_sim.cpp`](../tests/airgap_channel_sim.cpp) models physical linear-radiance exposure blending, CMOS rolling-shutter scanline tearing, exponential LCD retention, 2D Gaussian defocus PSF, mismatched display/ISP power-law gamma curves, 3D perspective tilt + Brown-Conrady radial barrel distortion, `254 DN` specular lamp glare, a `90`-frame (`1.5 s`) complete hand blackout + structured $`H_0`$ noise clutter, across-the-room `720p` demagnification, and a live 2-laptop full-duplex optical return-beacon handshake (`100%` `SHA-256` file recovery and `0` false fountain accepts required on every scenario):

| Scenario | Grid, Preset & File | Physical Impairments Simulated | Captures Used | Verified Strips | MRC / DFGC Ops | Self-Calibrated $`\hat{k}_1`$ | Result |
| :--- | :---: | :--- | ---: | ---: | ---: | ---: | :---: |
| `Control-0` *(Naive `K = 1`)* | `Dense` · `Naive` (`48 KiB`) | `50/50` 2-frame exposure blend (`16.7 ms` shutter) | `12` | **`0`** (`0%`) | `0 / 0` | `+0.000` | **100% Fail** *(Expected)* |
| `Scenario-1` | `Dense` · `Balanced` (`64 KiB`) | `50/50` uniform 2-frame exposure blend (`step = 2.0`) | **`3`** | **`42`** (`14.0`/cap!) | `0 / 28` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-2` | `Dense` · `Safe` (`24 KiB`) | `33/33/33` 3-frame dim-room shutter blend | **`4`** | **`54`** (`13.5`/cap!) | `8 / 0` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-3` | `Dense` · `Balanced` (`64 KiB`) | `22 ms` CMOS rolling-shutter tear + `24 px` pan shear | **`5`** | **`42`** | `4 / 30` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-4` | `Dense` · `Balanced` (`64 KiB`) | `15 ms` exponential LCD ghost ($`\beta = 0.16`$) + async shutter | **`8`** | **`44`** | `8 / 35` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-5` | `Dense` · `Safe` (`24 KiB`) | Heavy 2D optical defocus blur (`FWHM = 2.7` display px) | **`16`** | **`51`** | `11 / 0` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-6` | `Dense` · `Balanced` (`64 KiB`) | Display $`\gamma = 2.4`$ vs ISP $`\gamma = 1.9`$ + `50/50` blend | **`4`** | **`42`** (`10.5`/cap!) | `2 / 28` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-7` | `Dense` · `Balanced` (`64 KiB`) | `45 deg` 3D perspective tilt + $`k_1 = -0.26`$ barrel + `254 DN` glare | **`38`** | **`42`** | `293 / 96` | **`-0.261`** | **`PASS` (`SHA-256`)** |
| `Scenario-8` | `Dense` · `Turbo` (`128 KiB`) | `90`-frame (`1.5 s`) blackout + $`H_0`$ clutter + `254 DN` glare | **`103`** (`13` live) | **`38`** | `0 / 25` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Control-9` *(`Dense` @ `720p`)* | `Dense` · `Safe` (`6 KiB`) | `720p` (`1280 x 720`) @ `1.85x` (`2.78x` pixel scale) + `35%` blend | `10` | **`0`** (`0%`) | `0 / 0` | `+0.000` | **100% Aliased** *(Expected)* |
| `Scenario-9` | `Coarse` · `Safe` (`6 KiB`) | `720p` (`1280 x 720`) @ `1.85x` (`2.78x` pixel scale) + `35%` blend | **`12`** | **`13`** | `0 / 0` | `+0.000` | **`PASS` (`SHA-256`)** |
| `Scenario-10` | `Adaptive` (`48 KiB`) | Live 2-laptop return beacon (`Wide -> Coarse -> Dense -> Med + ACK`) | **`20`** | Continuous `496 B` fountain | — | — | **`PASS` (Auto-Stop)** |

---

## 4. Binary Hygiene, Stack & Freestanding WASM Footprint

| Target / Artifact | Max `.su` Stack Frame | `.bss` Mutable Globals | Host Imports | Exports | Binary Size |
| :--- | ---: | ---: | ---: | ---: | ---: |
| `libairgap.so.1` (`x86-64` GCC-13 / Clang-20) | `9,184 B` ($`\le 12,288\text{ B}`$) | `0 B` | libc / libm only | `28` (`AIRGAP_1.0`) | `3.05 MiB` `.text` |
| `libairgap.so.1` (`ARM64` GCC-13 baseline `ARMv8.0-A`) | `8,800 B` ($`\le 12,288\text{ B}`$) | `0 B` | libc / libm only | `28` (`AIRGAP_1.0`) | — |
| `purrfec_airgap_simd128.wasm` (`wasm32` + `SIMD128`) | $`\le 12,288\text{ B}`$ | `0 B` | **`0` imports** | `30` (`28` ABI + `malloc`/`free`) | `1,413.5 KiB` raw / **`509.7 KiB` Brotli** |
| `purrfec_airgap_scalar.wasm` (`wasm32` portable scalar) | $`\le 12,288\text{ B}`$ | `0 B` | **`0` imports** | `30` (`28` ABI + `malloc`/`free`) | `1,236.3 KiB` raw / **`470.1 KiB` Brotli** |
