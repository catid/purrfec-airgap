# `purrfec-airgap` Benchmarks & Optical Channel Torture Results (`v2.2.0`)

All numbers below are verified single-thread (`1T`) measurements from [`tools/airgap_cli.cpp`](../tools/airgap_cli.cpp) (`airgap_cli bench`), [`tests/airgap_channel_sim.cpp`](../tests/airgap_channel_sim.cpp), and [`tests/audit_airgap.py`](../tests/audit_airgap.py) with **`0` hot-path heap allocations** (`-Wl,--wrap=malloc`), **`0 B` `.bss` mutable globals**, and **`-fno-exceptions -fno-rtti -fno-lto`**.

---

## 1. Flagship `60 Hz` `DPW-Tree` & Multi-Resolution Cell Grids (`1664 x 960` Canvas)

**`AIRGAP_PRESET_CONTINUOUS` (`4`)** is a unified `6`-octave `4,095`-DoF Klein-parity Dyadic Parity-Walsh Tree (`278` active `64 x 64` super-cells = `256` payload + `22` 2D pilot super-cells, framed by `10` multi-scale `CARACAL_FAR` anchors) alongside `100%` backward-compatible support for all four discrete cell grids (`IDs 64..319` in the Bottom-Left `CARACAL_FAR` corner anchor):

| Preset | Orthogonal Refreshes $`K`$ | Spatial Hierarchy / Color | Inner `Bobcat` Soft FEC | Unit / Strip Payload | Frame Payload | Max Display Goodput (`60 / 120 Hz`) |
| :--- | :-: | :---: | :--- | ---: | ---: | ---: |
| **`Continuous`** *(Flagship)* | `2` (`60 Hz`) | `278` $`64 \times 64`$ `DPW-Tree` (`6` octaves, Mono `Y`) | `LDPC 1/2` (`L0..3`) + 2D-Staggered `TPC` (`L4`) + `Soft RS1B` (`L5`) | `112 B` ($`\le 4\text{ MiB}`$) / `496 B` | **`52,710 B`** avg (`70,112` Even / `35,308` Odd) | **`3.16 / 6.33 MB/s`** (`25.3 / 50.6 Mbps`) |
| `Safe` | `3` | Discrete $`8 \times 8`$ Walsh (Mono `Y`) | `BOBCAT_LDPC_C2_1024_2048` (`4` words, rate `1/2`) | `496 B` | `3,968 B` (`Dense`) / `992 B` (`Wide`) | **`0.24 / 0.48 MB/s`** (`0.06 / 0.12 MB/s` `Wide`) |
| `Balanced` | `2` | Discrete $`8 \times 8`$ Walsh (`YCoCg-R`) | `BOBCAT_TPC_128X128_CRC32C` (`1` block, rate `0.78`) | `1,576 B` | `12,608 B` (`Dense`) | **`0.76 / 1.51 MB/s`** (`6.1 / 12.1 Mbps`) |
| `Turbo` | `2` | Discrete $`8 \times 8`$ Walsh (`YCoCg-R`) | `BOBCAT_CODEC_RS1B` `(255, 223)` `BOBCAT_RS_GMD_CHASE` | `3,552 B` | `28,416 B` (`Dense`) | **`1.70 / 3.41 MB/s`** (`13.6 / 27.3 Mbps`) |

| Discrete Grid (`airgap_grid_t`) | Cell Pitch | Strips / Frame | Pilots / Strip | Corner `CARACAL_FAR` | Working Distance / Target Camera |
| :--- | :-: | :-: | :-: | :-: | :--- |
| `AIRGAP_GRID_COARSE_69X40` (`1`) | `24 x 24 px` | `1` | `332` | `180 x 180 px` | **`~3x` range** (`480p`–`720p` across-the-room webcams) |
| `AIRGAP_GRID_WIDE_104X60` (`2`) | `16 x 16 px` | `2` | `348` | `150 x 150 px` | **`~2x` range** (default for 1-way `Safe`, `720p` laptop webcams) |
| `AIRGAP_GRID_MED_138X80` (`3`) | `12 x 12 px` | `4` | `148` | `135 x 135 px` | **`~1.5x` range** (mid-range / angled desktop `1080p`) |
| `AIRGAP_GRID_DENSE_208X120` (`4`) | `8 x 8 px` | `8` | `490` | `120 x 120 px` | **`1x` nominal** (default for `Balanced` & `Turbo`) |

---

## 2. Single-Thread Hardware Latency (`x86-64 AVX-512BW` & `ARM64 Neoverse-V2 NEON`)

End-to-end `256 KiB` transfer benchmark (`airgap_cli bench`, full `1664 x 960` `RGBA8` frame synthesis including `Wirehair V3` fountain encode + `Bobcat` FEC encode + `Caracal` anchors + `4 KiB` inverse-sRGB LUT, and full uncropped `1664 x 960` cold `Caracal` pyramid detection + projective resampling + SIMD `dpw_tree64_q12` / `fwht8x8_q12` + `Bobcat` soft decode/VTC + `Wirehair V3` peeler ingest):

| Preset & Default Grid (`256 KiB` File) | `x86-64` (`AVX-512BW` `1T`) Render | `x86-64` (`AVX-512BW` `1T`) Full Cold Ingest | `ARM64` (`Neoverse-V2 NEON` `1T`) Render | `ARM64` (`Neoverse-V2 NEON` `1T`) Full Cold Ingest | Frames to Complete (`256 KiB`) |
| :--- | ---: | ---: | ---: | ---: | ---: |
| **`Continuous` (`60 Hz DPW-Tree`, `6` octaves)** | **`7.02 ms`** (`142.5 FPS`) | `132.32 ms` (`7.6 FPS`) | **`5.21 ms`** (`192.1 FPS`) | `157.79 ms` (`6.3 FPS`) | **`5` frames** (**`2.0x` fewer than `Turbo`**) |
| `Safe` (`Wide 104x60`, `K = 3`, `LDPC 1/2`) | **`1.18 ms`** (`844.8 FPS`) | `97.17 ms` (`10.3 FPS`) | **`1.54 ms`** (`649.2 FPS`) | `131.23 ms` (`7.6 FPS`) | **`265` frames** (`2` strips/frame) |
| `Balanced` (`Dense 208x120`, `K = 2`, `TPC`) | **`4.19 ms`** (`238.6 FPS`) | `82.85 ms` (`12.1 FPS`) | **`3.74 ms`** (`267.3 FPS`) | `94.22 ms` (`10.6 FPS`) | **`21` frames** (`20.8` ideal) |
| `Turbo` (`Dense 208x120`, `K = 2`, `Soft RS1B`) | **`4.67 ms`** (`214.0 FPS`) | **`46.42 ms`** (`21.5 FPS`) | **`3.66 ms`** (`273.3 FPS`) | **`57.23 ms`** (`17.5 FPS`) | **`10` frames** (`9.2` ideal) |

---

## 3. 12-Scenario Deterministic Ray-Traced Optical Torture Suite (`64/64` Blind `16:1` + `VA-LCD`)

[`tests/airgap_channel_sim.cpp`](../tests/airgap_channel_sim.cpp) models physical CMOS pixel-aperture `2D` summed-area-table (`SAT`) photon integration, `60 Hz` pair exposure blending, CMOS rolling-shutter scanline tearing, symmetric IPS and asymmetric **`VA-LCD` ($`\tau_r = 4\text{ ms},\, \tau_f = 18\text{ ms}`$)** liquid-crystal transitions across both aligned (`straddle = 0`) and cross-pair (`straddle = 1`) captures, 2D Gaussian defocus PSF, mismatched display/ISP gamma curves ($`2.6`$ vs $`1.8`$), `45 deg` 3D perspective trapezoid foreshortening + Brown-Conrady radial barrel distortion, `254 DN` specular glare, `30`–`90` frames of structured $`H_0`$ clutter, and a **`64`-condition blind `16:1` scale matrix** (`100%` `SHA-256` file recovery and `0` false fountain accepts required on every scenario):

| Scenario | Mode / Grid & File | Physical Impairments Simulated | Captures Used | Verified Units | MRC / DFGC Ops | Self-Calibrated Metric | Result |
| :--- | :---: | :--- | ---: | ---: | ---: | ---: | :---: |
| `Control-0` *(Naive `K = 1`)* | `Dense` · `Naive` (`48 KiB`) | `50/50` 2-frame exposure blend (`16.7 ms` shutter) | `12` | **`0`** (`0%`) | `0 / 0` | $`\hat{k}_1 = +0.000`$ | **100% Fail** *(Expected)* |
| `Scenario-1` | `Dense` · `Balanced` (`64 KiB`) | `50/50` uniform 2-frame exposure blend (`step = 2.0`) | **`3`** | **`42`** (`14.0`/cap) | `0 / 28` | $`\hat{k}_1 = +0.000`$ | **`PASS` (`SHA-256`)** |
| `Scenario-2` | `Dense` · `Safe` (`24 KiB`) | `33/33/33` 3-frame dim-room shutter blend | **`4`** | **`54`** (`13.5`/cap) | `8 / 0` | $`\hat{k}_1 = +0.000`$ | **`PASS` (`SHA-256`)** |
| `Scenario-3` | `Dense` · `Balanced` (`64 KiB`) | `22 ms` CMOS rolling-shutter tear + `24 px` pan shear | **`5`** | **`42`** | `4 / 30` | $`\hat{k}_1 = +0.000`$ | **`PASS` (`SHA-256`)** |
| `Scenario-4` | `Dense` · `Balanced` (`64 KiB`) | `15 ms` exponential LCD ghost ($`\beta = 0.16`$) + async shutter | **`8`** | **`44`** | `8 / 35` | $`\hat{k}_1 = +0.000`$ | **`PASS` (`SHA-256`)** |
| `Scenario-5` | `Dense` · `Safe` (`24 KiB`) | Heavy 2D optical defocus blur (`FWHM = 2.7` display px) | **`16`** | **`51`** | `11 / 0` | $`\hat{k}_1 = +0.000`$ | **`PASS` (`SHA-256`)** |
| `Scenario-6` | `Dense` · `Balanced` (`64 KiB`) | Display $`\gamma = 2.4`$ vs ISP $`\gamma = 1.9`$ + `50/50` blend | **`4`** | **`42`** (`10.5`/cap) | `2 / 28` | $`\hat{k}_1 = +0.000`$ | **`PASS` (`SHA-256`)** |
| `Scenario-7` | `Dense` · `Balanced` (`64 KiB`) | `45 deg` 3D perspective tilt + $`k_1 = -0.26`$ barrel + `254 DN` glare | **`38`** | **`42`** | `293 / 96` | **`-0.261`** | **`PASS` (`SHA-256`)** |
| `Scenario-8` | `Dense` · `Turbo` (`128 KiB`) | `90`-frame (`1.5 s`) blackout + $`H_0`$ clutter + `254 DN` glare | **`103`** (`13` live) | **`38`** | `0 / 25` | $`\hat{k}_1 = +0.000`$ | **`PASS` (`SHA-256`)** |
| `Control-9` *(`Dense` @ `720p`)* | `Dense` · `Safe` (`6 KiB`) | `720p` (`1280 x 720`) @ `1.85x` (`2.78x` pixel scale) + `35%` blend | `10` | **`0`** (`0%`) | `0 / 0` | $`\hat{k}_1 = +0.000`$ | **100% Aliased** *(Expected)* |
| `Scenario-9` | `Coarse` · `Safe` (`6 KiB`) | `720p` (`1280 x 720`) @ `1.85x` (`2.78x` pixel scale) + `35%` blend | **`12`** | **`13`** | `0 / 0` | $`\hat{k}_1 = +0.000`$ | **`PASS` (`SHA-256`)** |
| `Scenario-10` | `Adaptive` (`48 KiB`) | Live 2-laptop return beacon (`Wide -> Coarse -> Dense -> Med + ACK`) | **`20`** | Continuous `496 B` fountain | — | `auto_stop = 1` | **`PASS` (Auto-Stop)** |
| **`Scenario-11A` (`straddle=0`)** | **`Continuous` (`48 KiB`)** | **Asymmetric `VA-LCD` ($`\tau_r = 4\text{ ms},\, \tau_f = 18\text{ ms}`$) aligned pairs** | **`5`** | **`61`** | `dfgc = 4` | $`\hat{c}_P = 0.261`$ | **`PASS` (`SHA-256`)** |
| **`Scenario-11A` (`straddle=1`)** | **`Continuous` (`48 KiB`)** | **Asymmetric `VA-LCD` ($`\tau_r = 4\text{ ms},\, \tau_f = 18\text{ ms}`$) straddled pairs** | **`7`** | **`97`** | `dfgc = 7` | $`\hat{c}_P = 0.262`$ | **`PASS` (`SHA-256`)** |
| **`Scenario-11B`** | **`Continuous` (`64 KiB`)** | **`4.3x` far -> `30`-frame $`H_0`$ clutter -> `2.1x` mid -> `1.0x` close (`0` feedback)** | **`44`** (`14` live) | `5` far -> `24` mid -> `100%` | **`0 / 30` $`H_0`$ FA** | `112 B` fountain | **`PASS` (`SHA-256`)** |
| **`Scenario-12` (`64` runs)** | **`Continuous` (`16:1` blind)** | **`16` log scales $`[0.125\times, 2.0\times]`$ $`\times`$ `4` stress modes (Nominal, $`\gamma=2.6/1.8`$+`12%` veil, Defocus $`\sigma=1.35`$+`25%` veil, `45 deg` 3D Tilt)** | **`64 / 64`** | **`100%` blind lock** | `0.0003 .. 0.492 MB/s` | **`1,640:1` span** | **`64 / 64 PASS`** |

---

## 4. Binary Hygiene, Stack & Freestanding WASM Footprint

| Target / Artifact | Max `.su` Stack Frame | `.bss` Mutable Globals | Host Imports | Exports | Binary Size |
| :--- | ---: | ---: | ---: | ---: | ---: |
| `libairgap.so.1` (`x86-64` GCC-13.3 / Clang-20.1) | **`8,128 B` / `8,888 B`** ($`\le 12,288\text{ B}`$) | `0 B` | libc / libm only | `29` (`AIRGAP_1.0`) | `~3.2 MiB` `.text` |
| `libairgap.so.1` (`ARM64` GCC-13.3 baseline `ARMv8.0-A`) | **`8,768 B`** ($`\le 12,288\text{ B}`$) | `0 B` | libc / libm only | `29` (`AIRGAP_1.0`) | `0` SVE/Crypto/SHA3 leaks |
| `purrfec_airgap_simd128.wasm` (`wasm32` + `SIMD128`) | $`\le 12,288\text{ B}`$ | `0 B` | **`0` imports** | `31` (`29` ABI + `malloc`/`free`) | `1,562.2 KiB` raw / **`558.4 KiB` Brotli** |
| `purrfec_airgap_scalar.wasm` (`wasm32` portable scalar) | $`\le 12,288\text{ B}`$ | `0 B` | **`0` imports** | `31` (`29` ABI + `malloc`/`free`) | `1,383.1 KiB` raw / **`522.5 KiB` Brotli** |
