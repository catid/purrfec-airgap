# `purrfec-airgap` — Benchmark & Optical Channel Report (`v3.0.0`)

All measurements below come from verified runs of [`tools/airgap_cli.cpp`](../tools/airgap_cli.cpp) (`airgap_cli bench`), [`tests/airgap_channel_sim.cpp`](../tests/airgap_channel_sim.cpp), [`bindings/wasm/test_node.mjs`](../bindings/wasm/test_node.mjs), and [`tests/audit_airgap.py`](../tests/audit_airgap.py) with **`0` hot-path heap allocations** (`-Wl,--wrap=malloc`), **`0 B` `.bss` mutable globals**, **`0` host imports** in WebAssembly, and **`-fno-exceptions -fno-rtti -fno-lto`**.

---

## 1. Preset Capacities & Cell Grids (`1664 x 960` Canvas)

`AIRGAP_PRESET_CONTINUOUS` (`4`) embeds a periodic $`13 \times 7 = 91`$ circular bullseye + $`16`$-cell spatial/$`H_8`$ Hadamard collar lattice across $`26 \times 15 = 390`$ tiles ($`64 \times 64\text{ px}`$ each) with five zero-interference linear-radiance 2D Haar wavelet shells ($`S_{-1}, S_{\mathrm{far}}, S_0, S_1, S_2`$), alongside four auto-detected discrete reflection-parity cell grids:

| Preset | Framing & Sync | Spatial Hierarchy / Color | Inner Soft FEC | Unit / Strip Payload | Frame Payload | Raw Display Rate (`60 / 120 Hz`) |
| :--- | :---: | :---: | :--- | ---: | ---: | ---: |
| **`Continuous`** *(Default)* | `91` bullseyes + `16`-cell collars ($`\ge 15\%`$ any-crop) | `390` $`64 \times 64`$ tiles (`5` Haar shells, Mono `Y`) | `TPC(16, 11, 4)^2` Chase-16 + `CRC-32C` | `8 B` ($`\le 256\text{ KiB}`$) .. `1024 B` | **`8,552 B`** (`1,069` units) | **`0.51 / 1.03 MB/s`** (`16:1` fade) |
| `Safe` | `4` `Caracal` corners ($`K = 3`$) | Discrete $`8 \times 8`$ Walsh (Mono `Y`) | `BOBCAT_LDPC_C2_1024_2048` (rate `1/2`) | `496 B` | `3,968 B` (`Dense`) / `992 B` (`Wide`) | **`0.24 / 0.48 MB/s`** |
| `Balanced` | `4` `Caracal` corners ($`K = 2`$) | Discrete $`8 \times 8`$ Walsh (`YCoCg-R`) | `BOBCAT_TPC_128X128_CRC32C` (rate `0.78`) | `1,576 B` | `12,608 B` (`Dense`) | **`0.76 / 1.51 MB/s`** |
| `Turbo` | `4` `Caracal` corners ($`K = 2`$) | Discrete $`8 \times 8`$ Walsh (`YCoCg-R`) | `BOBCAT_CODEC_RS1B` `(255, 223)` `GMD-Chase` | `3,552 B` | `28,416 B` (`Dense`) | **`1.70 / 3.41 MB/s`** |

| Discrete Grid (`airgap_grid_t`) | Cell Pitch | Strips / Frame | Pilots / Strip | Corner `CARACAL_FAR` | Working Distance / Target Camera |
| :--- | :-: | :-: | :-: | :-: | :--- |
| `AIRGAP_GRID_COARSE_69X40` (`1`) | `24 x 24 px` | `1` | `332` | `180 x 180 px` | **`~3x` range** (`480p`–`720p` across-the-room webcams) |
| `AIRGAP_GRID_WIDE_104X60` (`2`) | `16 x 16 px` | `2` | `348` | `150 x 150 px` | **`~2x` range** (default for 1-way `Safe`, `720p` laptop webcams) |
| `AIRGAP_GRID_MED_138X80` (`3`) | `12 x 12 px` | `4` | `148` | `135 x 135 px` | **`~1.5x` range** (mid-range / angled desktop `1080p`) |
| `AIRGAP_GRID_DENSE_208X120` (`4`) | `8 x 8 px` | `8` | `490` | `120 x 120 px` | **`1x` nominal** (default for `Balanced` & `Turbo`) |

---

## 2. Physical Phone, Partial-Crop & Impairment Sweep (`Continuous` `v3.0.0`)

Evaluated across `37` physical display-to-camera scenarios (`59,437 B` JPEG payload except where noted) plus `1,500` frames of structured room, desktop-UI, text, and checkerboard $`H_0`$ clutter (**`0 / 1,500` false locks, `0` false `CRC-32C` accepts, `13 / 13` partial-crop completions**):

| Scenario ID & Condition | Camera / Scale (`px/tile`) | Visible Screen | Verified Goodput | Completion Time | Native / V8 WASM Ingest | Status |
| :--- | :---: | :---: | ---: | ---: | ---: | :---: |
| `S6_FullHD_64.5px` (`1080p` `60 Hz`) | `1920 x 1080` (`64.6`) | `100%` (`91/91`) | **`184.75 KB/s`** | **`0.32 s`** (`12` caps) | `4.2 ms` native | **`SHA-256 PASS`** |
| `L7_iPhone_IPS_60Hz_Cam60` | `1080 x 768` (`30.6`) | `100%` (`91/91`) | **`99.06 KB/s`** | **`0.60 s`** (`36` caps) | `2.6 ms` / `3.1 ms` WASM | **`SHA-256 PASS`** |
| `S5_Desktop_45px` (`30 Hz` webcam) | `1280 x 800` (`45.0`) | `100%` (`91/91`) | **`79.25 KB/s`** | **`0.75 s`** (`23` caps) | `3.4 ms` native | **`SHA-256 PASS`** |
| `P01_Crop50_Center` (`0` corners) | `1080 x 768` (`43.2`) | `50%` (`0` corners) | **`73.90 KB/s`** | **`0.80 s`** (`24` caps) | `2.9 ms` native | **`SHA-256 PASS`** |
| `P03_Crop35_OffCenter` (`0` corners) | `1080 x 768` (`51.7`) | `35%` (`0` corners) | **`61.60 KB/s`** | **`0.96 s`** (`29` caps) | `3.0 ms` native | **`SHA-256 PASS`** |
| `L1_iPhone_OLED_30Hz` | `1080 x 768` (`30.6`) | `100%` (`91/91`) | **`59.92 KB/s`** | **`0.99 s`** (`30` caps) | `2.6 ms` / `3.1 ms` WASM | **`SHA-256 PASS`** |
| `L8_iPhone_Large256KiB` (`256 KiB`) | `1080 x 768` (`30.6`) | `100%` (`91/91`) | **`59.26 KB/s`** | **`4.42 s`** (`133` caps) | `2.7 ms` native | **`SHA-256 PASS`** |
| `L2_iPhone_IPS_30Hz` *(Mobile baseline)* | `1080 x 768` (`30.6`) | `100%` (`91/91`) | **`58.34 KB/s`** | **`1.02 s`** (`31` caps) | `2.6 ms` / **`3.01 ms` WASM** | **`SHA-256 PASS`** |
| `L4_iPhone_VALCD_18ms_30Hz` | `1080 x 768` (`30.6`) | `100%` (`91/91`) | **`56.85 KB/s`** | **`1.05 s`** (`32` caps) | `2.7 ms` native | **`SHA-256 PASS`** |
| `L5_iPhone_IPS_Async60Hz_Cam37` | `1080 x 768` (`30.6`) | `100%` (`91/91`) | **`55.43 KB/s`** | **`1.07 s`** (`40` caps) | `2.7 ms` native | **`SHA-256 PASS`** |
| `E8_LowSensorSNR_10dB` | `1080 x 768` (`30.6`) | `100%` (`91/91`) | **`54.07 KB/s`** | **`1.10 s`** (`33` caps) | `2.8 ms` native | **`SHA-256 PASS`** |
| `S4_Mid_22px` (`720p` mid-range) | `960 x 540` (`22.0`) | `100%` (`91/91`) | **`48.19 KB/s`** | **`1.23 s`** (`37` caps) | `1.9 ms` native | **`SHA-256 PASS`** |
| `P06_Crop25_UpperLeft` (`0` corners) | `1080 x 768` (`61.2`) | `25%` (`0` corners) | **`47.17 KB/s`** | **`1.26 s`** (`38` caps) | `3.1 ms` native | **`SHA-256 PASS`** |
| `E6_FingerOcclusion_30pct` | `1080 x 768` (`30.6`) | `70%` (`30%` blocked) | **`45.24 KB/s`** | **`1.31 s`** (`40` caps) | `2.7 ms` native | **`SHA-256 PASS`** |
| `E3_Oblique45deg_BarrelK1` | `1080 x 768` (`28.4`) | `100%` (`91/91`) | **`40.25 KB/s`** | **`1.48 s`** (`45` caps) | `2.8 ms` native | **`SHA-256 PASS`** |
| `E4` / `E5_SpecularGlare_15_25pct` | `1080 x 768` (`30.6`) | `85%` / `75%` (`254 DN`) | **`38.22` / `28.79 KB/s`** | **`1.56` / `2.06 s`** | `2.7 ms` native | **`SHA-256 PASS`** |
| `S7_Macro_102px` (`~25%` macro view) | `1080 x 768` (`102.0`) | `25%` (`0` corners) | **`25.47 KB/s`** | **`2.33 s`** (`70` caps) | `3.4 ms` native | **`SHA-256 PASS`** |
| `E7_OLED_PWM240Hz_30pctDuty` | `1080 x 768` (`30.6`) | `100%` (`91/91`) | **`23.59 KB/s`** | **`2.52 s`** (`76` caps) | `2.8 ms` native | **`SHA-256 PASS`** |
| `P10_Crop15_Keyhole` (`0` corners) | `1080 x 768` (`79.0`) | `15%` (`0` corners) | **`20.72 KB/s`** | **`2.87 s`** (`86` caps) | `3.3 ms` native | **`SHA-256 PASS`** |
| `P12_Crop18_RollingPan` (`0` corners) | `1080 x 768` (`72.0`) | `18%` (moving pan) | **`19.62 KB/s`** | **`3.03 s`** (`91` caps) | `3.5 ms` native | **`SHA-256 PASS`** |
| `E1_Defocus_Sigma1.5px` / `S8_Macro_121px` | `30.6` / `121.0` | `100%` / `15%` | **`14.86` / `14.89 KB/s`** | **`4.00` / `3.99 s`** | `2.9` / `3.5 ms` | **`SHA-256 PASS`** |
| `S3_MidFar_16px` (`~3.8x` range) | `640 x 400` (`15.9`) | `100%` (`91/91`) | **`9.01 KB/s`** | **`6.60 s`** (`198` caps) | `1.3 ms` native | **`SHA-256 PASS`** |
| `S1_Far_12px_4KiB` (`~5x` range, `4 KiB`) | `480 x 300` (`12.2`) | `100%` (`91/91`) | **`0.61 KB/s`** | **`6.73 s`** (`202` caps) | `1.1 ms` native | **`SHA-256 PASS`** |

---

## 3. 12-Scenario Ray-Traced Optical Torture Suite (`64 / 64` Blind `16:1` Matrix)

[`tests/airgap_channel_sim.cpp`](../tests/airgap_channel_sim.cpp) simulates CMOS pixel-aperture `2D` summed-area-table (`SAT`) photon integration, `60 Hz` pair exposure blending, CMOS rolling-shutter scanline tearing, symmetric IPS and asymmetric **`VA-LCD` ($`\tau_r = 4\text{ ms},\, \tau_f = 18\text{ ms}`$)** liquid-crystal transitions across aligned (`straddle = 0`) and cross-pair (`straddle = 1`) captures, 2D Gaussian defocus PSF, mismatched display/ISP gamma curves ($`2.6`$ vs $`1.8`$), `45 deg` 3D perspective foreshortening + Brown-Conrady barrel distortion, `254 DN` specular glare, `30`–`90` frames of structured $`H_0`$ clutter, and a **`64`-condition blind scale matrix** (`100%` `SHA-256` file recovery and `0` false fountain accepts required on every scenario):

| Scenario | Mode / Grid & File | Physical Impairments Simulated | Captures Used | Verified Units | Result |
| :--- | :---: | :--- | ---: | ---: | :---: |
| `Control-0` *(Naive `K = 1`)* | `Dense` · `Naive` (`48 KiB`) | `50/50` 2-frame exposure blend (`16.7 ms` shutter) | `12` | **`0`** (`0%`) | **100% Fail** *(Expected)* |
| `Scenario-1` | `Dense` · `Balanced` (`64 KiB`) | `50/50` uniform 2-frame exposure blend (`step = 2.0`) | **`3`** | **`42`** (`14.0`/cap) | **`PASS` (`SHA-256`)** |
| `Scenario-2` | `Dense` · `Safe` (`24 KiB`) | `33/33/33` 3-frame dim-room shutter blend | **`11`** | **`58`** | **`PASS` (`SHA-256`)** |
| `Scenario-3` | `Dense` · `Balanced` (`64 KiB`) | `22 ms` CMOS rolling-shutter tear + `24 px` pan shear | **`5`** | **`42`** | **`PASS` (`SHA-256`)** |
| `Scenario-4` | `Dense` · `Balanced` (`64 KiB`) | `15 ms` exponential LCD ghost ($`\beta = 0.16`$) + async shutter | **`8`** | **`45`** | **`PASS` (`SHA-256`)** |
| `Scenario-5` | `Dense` · `Safe` (`24 KiB`) | Heavy 2D optical defocus blur (`FWHM = 2.7` display px) | **`25`** | **`51`** | **`PASS` (`SHA-256`)** |
| `Scenario-6` | `Dense` · `Balanced` (`64 KiB`) | Display $`\gamma = 2.4`$ vs ISP $`\gamma = 1.9`$ + `50/50` blend | **`4`** | **`42`** | **`PASS` (`SHA-256`)** |
| `Scenario-7` | `Dense` · `Balanced` (`64 KiB`) | `45 deg` 3D perspective tilt + $`k_1 = -0.26`$ barrel + `254 DN` glare | **`33`** | **`43`** | **`PASS` (`SHA-256`)** |
| `Scenario-8` | `Dense` · `Turbo` (`128 KiB`) | `90`-frame (`1.5 s`) blackout + $`H_0`$ clutter + `254 DN` glare | **`98`** (`8` live) | **`37`** | **`PASS` (`SHA-256`)** |
| `Control-9` *(`Dense` @ `720p`)* | `Dense` · `Safe` (`6 KiB`) | `720p` (`1280 x 720`) @ `1.85x` (`2.78x` pixel scale) + `35%` blend | `10` | **`0`** (`0%`) | **100% Aliased** *(Expected)* |
| `Scenario-9` | `Coarse` · `Safe` (`6 KiB`) | `720p` (`1280 x 720`) @ `1.85x` (`2.78x` pixel scale) + `35%` blend | **`12`** | **`13`** | **`PASS` (`SHA-256`)** |
| `Scenario-10` | `Adaptive` (`48 KiB`) | Live 2-laptop return beacon (`Wide -> Coarse -> Dense -> Med + ACK`) | **`20`** | `auto_stop = 1` | **`PASS` (Auto-Stop)** |
| **`Scenario-11A` (`straddle=0/1`)** | **`Continuous` (`48 KiB`)** | **Asymmetric `VA-LCD` ($`\tau_r = 4\text{ ms},\, \tau_f = 18\text{ ms}`$) aligned & straddled pairs** | **`16` / `18`** | `3`-tap Wiener `MRC` + `Turbo-SIC` | **`PASS` (`SHA-256`)** |
| **`Scenario-11B`** | **`Continuous` (`64 KiB`)** | **`4.3x` far -> `30`-frame $`H_0`$ clutter -> `2.1x` mid -> `1.0x` close (`0` feedback)** | **`51`** (`21` live) | **`0 / 30` $`H_0`$ FA** | **`PASS` (`SHA-256`)** |
| **`Scenario-12` (`64` runs)** | **`Continuous` (`64 / 64` blind)** | **`16` log scales $`[0.19\times, 2.0\times]`$ $`\times`$ `4` stress modes (Nominal `straddle=1`, $`\gamma=2.6/1.8`$+`12%` veil, Defocus $`\sigma=1.15`$+`25%` veil, `45 deg` 3D Tilt)** | **`64 / 64`** | **`100%` blind lock** | **`64 / 64 PASS`** |

---

## 4. Workspace RAM, Stack Discipline & Freestanding WebAssembly Sizes

| Target / Artifact | `1080 x 768` RX Arena | Max `.su` Stack Frame | `.bss` Globals | Host Imports | Exports | Binary Size |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `libairgap.so.1` (`x86-64` GCC-13.3 / Clang-18.1) | **`4.59 MiB`** ($`\le 4.80\text{ MiB}`$) | **`7,920 B`** ($`\le 12,288\text{ B}`$) | `0 B` | libc / libm only | `29` (`AIRGAP_1.0`) | `0` baseline SIMD leaks |
| `purrfec_airgap_simd128.wasm` (`wasm32` + `SIMD128`) | **`4.59 MiB`** (`3.14 ms/frm` V8) | $`\le 12,288\text{ B}`$ | `0 B` | **`0` imports** | `31` (`29` ABI + `malloc`/`free`) | `1,722 KiB` raw / **`589.2 KiB` Brotli** |
| `purrfec_airgap_scalar.wasm` (`wasm32` portable scalar) | **`4.59 MiB`** (`SIMD128 == Scalar`) | $`\le 12,288\text{ B}`$ | `0 B` | **`0` imports** | `31` (`29` ABI + `malloc`/`free`) | `1,477 KiB` raw / **`543.4 KiB` Brotli** |
