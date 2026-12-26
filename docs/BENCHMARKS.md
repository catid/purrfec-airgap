# `purrfec-airgap` — Benchmark & Optical Channel Report (`v4.0.0`)

All measurements below come from verified runs of [`tools/airgap_cli.cpp`](../tools/airgap_cli.cpp) (`airgap_cli bench`), [`tests/airgap_channel_sim.cpp`](../tests/airgap_channel_sim.cpp), [`tests/airgap_tests.cpp`](../tests/airgap_tests.cpp), [`bindings/wasm/test_node.mjs`](../bindings/wasm/test_node.mjs), and [`tests/audit_airgap.py`](../tests/audit_airgap.py) with **`0` hot-path heap allocations** (`-Wl,--wrap=malloc`), **`0 B` `.bss` mutable globals**, **`0` host imports** in WebAssembly, and **`-fno-exceptions -fno-rtti -fno-lto`**.

---

## 1. `5`-Shell Linear-Radiance Wavelet Schedule & Display Profiles (`1664 x 960` Canvas)

Each `1664 x 960` frame embeds a periodic $`13 \times 7 = 91`$ circular bullseye + $`16`$-cell spatial/$`H_8`$ Hadamard collar lattice across $`26 \times 15 = 390`$ tiles ($`64 \times 64\text{ px}`$ each) with five mutually orthogonal linear-radiance 2D Haar wavelet shells ($`S_{-1}, S_{\mathrm{far}}, S_0, S_1, S_2`$). Every `224`-bit inner unit is protected by a tail-shortened hybrid Reed-Muller / Polar code ($`B_8\,(224, 104)`$ with $`d_{\min} = 16`$, $`\mathrm{Boot}_{142}\,(224, 142)`$, or $`H_{16}\,(224, 168)`$ with $`d_{\min} = 8`$) and a keyed `40`-bit `SipHash-2-4` integrity tag ($`P_{\mathrm{FA}} \le 2^{-40}`$):

| Wavelet Shell | Physical Geometry | Modulation Amplitude $`A`$ | Inner `RM-Polar` Allocation | Active Camera Scale |
| :--- | :--- | :---: | :--- | :--- |
| **`Sm1`** ($`S_{-1}`$) | `3` half-tile DC bands (`4`-frame hold) | `0.115` | `1` `BootFar-A/B` + `2` `B8` (`8 B`, $`d_{\min}=16`$) | Far-field $`\ge 12\text{ px/tile}`$ |
| **`Sfar`** ($`S_{\mathrm{far}}`$) | `18` $`4 \times 4`$-tile quads on $`q_{12} \equiv 0 \pmod 3`$ | `0.400` | `1` `BootFar-A` + `1` `BootFar-B` + `16` `B8` (`8 B`) | Far-field `1`-frame cold-join |
| **`S0`** | `91` $`2 \times 2`$-tile hubs on $`q_{12} \not\equiv 0 \pmod 3`$ | `0.400` | `7` `Boot142` + Period-2 `42` `H16` (`16 B`) + `42` `B8` (`8 B`) (`126` slices) | Mid/far + heavy defocus |
| **`S1`** | `195` `2`-tile dominos | `0.330` | `11` `Boot142` + `184` `H16` (`16 B`) (`368` slices) | Phone range ($`\ge 21\text{ px/tile}`$) |
| **`S2`** | `390` `1`-tile Haar modes (`Sub-0` $`W_{01}/W_{10}`$, `Sub-1` $`W_{11}`$) | `0.155` | `17` Boot tiles (`Boot142` + `B8`) + `373` Data tiles (`28` or `32 B/tile`) | Close / partial crop ($`\ge 42.5\text{ px/tile}`$) |

| Sender Display Profile | `S2` Data-Tile Allocation | Slices / Frame (`8 B`) | Raw Payload / Frame | Raw Display Rate (`60 / 120 Hz`) |
| :--- | :--- | ---: | ---: | ---: |
| **`AIRGAP_DISPLAY_UNIVERSAL`** *(Default)* | `Sub-0` `H16` (`16 B`) + Period-2 `H16 / B8` `Sub-1` (`28 B/tile`) | `1,821` | **`14,568 B`** | **`0.87 / 1.75 MB/s`** |
| **`AIRGAP_DISPLAY_FAST_IPS_OLED`** | `Dual-H16` on `Sub-0` & `Sub-1` (`32 B/tile`) | `2,007` | **`16,056 B`** | **`0.96 / 1.93 MB/s`** |

---

## 2. Physical Phone, Partial-Crop (`15%..50%`) & Impairment Sweep (`38` Scenarios)

Evaluated across `38` physical display-to-camera scenarios (`59,437 B` JPEG payload except where noted) plus `1,500` frames of structured room, desktop-UI, text, and checkerboard $`H_0`$ clutter (**`0 / 1,500` false locks, `0` false `SipHash-2-4` block accepts, `13 / 13` zero-corner partial-crop completions**):

| Scenario ID & Optical Condition | Scale (`px/tile`) | Visible Screen | `Universal` (`28 B/tile`) Goodput (`caps` / `fec_ms`) | `Fast IPS / OLED` (`32 B/tile`) Goodput (`caps` / `fec_ms`) | Verification |
| :--- | :---: | :---: | ---: | ---: | :---: |
| `S6_FullHD_64.5px_59KB` (`1080p` desktop) | `64.5` | `100%` | **`277.13 KB/s`** (`8` / `14.2 ms`) | **`316.71 KB/s`** (`7` / `15.7 ms`) | `SHA-256 PASS` |
| `L7_iPhone_IPS_60Hz_Cam60` (`60 FPS` phone) | `30.6` | `100%` | **`169.82 KB/s`** (`21` / `3.96 ms`) | **`162.10 KB/s`** (`22` / `3.68 ms`) | `SHA-256 PASS` |
| `S5_Desktop_45px_59KB` (`1280 x 800` `30 Hz`) | `45.0` | `100%` | **`138.56 KB/s`** (`16` / `17.5 ms`) | `110.85 KB/s` (`20` / `16.0 ms`) | `SHA-256 PASS` |
| `P01_Crop50_Center_0Corners` (`50%` crop) | `58.3` | `50%` (`0` corners) | **`110.85 KB/s`** (`20` / `12.6 ms`) | **`116.68 KB/s`** (`19` / `15.4 ms`) | `SHA-256 PASS` |
| `L8_iPhone_IPS_30Hz_256KiB` (`256 KiB` file) | `30.6` | `100%` | **`109.87 KB/s`** (`89` / `1.73 ms`) | **`109.87 KB/s`** (`89` / `1.75 ms`) | `SHA-256 PASS` |
| `L1_iPhone_Retina_30Hz` | `30.6` | `100%` | **`105.57 KB/s`** (`21` / `1.40 ms`) | **`105.57 KB/s`** (`21` / `1.29 ms`) | `SHA-256 PASS` |
| `L2_iPhone_IPS_30Hz` *(Mobile baseline)* | `30.6` | `100%` | **`105.57 KB/s`** (`21` / `2.30 ms`) | **`105.57 KB/s`** (`21` / `1.64 ms`) | `SHA-256 PASS` |
| `L3_iPhone_OLED_PenTile_30Hz` | `30.6` | `100%` | **`105.57 KB/s`** (`21` / `1.50 ms`) | **`105.57 KB/s`** (`21` / `1.48 ms`) | `SHA-256 PASS` |
| `P02_Crop50_PanZoomTilt` | `62.5` | `50%` (`0` corners) | **`105.57 KB/s`** (`21` / `9.51 ms`) | **`105.57 KB/s`** (`21` / `11.2 ms`) | `SHA-256 PASS` |
| `L4_iPhone_VALCD_18ms_30Hz` (`18 ms` smear) | `30.6` | `100%` | **`100.77 KB/s`** (`22` / `3.19 ms`) | **`100.77 KB/s`** (`22` / `3.16 ms`) | `SHA-256 PASS` |
| `L5_iPhone_IPS_Async60Hz_Cam37` | `30.6` | `100%` | **`92.38 KB/s`** (`24` / `4.90 ms`) | `79.18 KB/s` (`28` / `4.55 ms`) | `SHA-256 PASS` |
| `P03_Crop35_OffCenter` (`35%` crop) | `66.2` | `35%` (`0` corners) | **`92.38 KB/s`** (`24` / `9.24 ms`) | **`105.57 KB/s`** (`21` / `10.7 ms`) | `SHA-256 PASS` |
| `S4_Mid_22px_59KB` | `22.0` | `100%` | **`88.68 KB/s`** (`25` / `3.56 ms`) | **`88.68 KB/s`** (`25` / `3.70 ms`) | `SHA-256 PASS` |
| `E8_LowSensorSNR_10dB` | `30.5` | `100%` | **`88.68 KB/s`** (`25` / `3.51 ms`) | **`88.68 KB/s`** (`25` / `3.86 ms`) | `SHA-256 PASS` |
| `E3_Oblique45deg_BarrelK1` (`45 deg` + $`k_1`$) | `27.8` | `100%` | **`82.11 KB/s`** (`27` / `4.36 ms`) | **`82.11 KB/s`** (`27` / `3.65 ms`) | `SHA-256 PASS` |
| `E6_FingerOcclusion_30pct` (`30%` hand) | `30.5` | `70%` | **`82.11 KB/s`** (`27` / `1.86 ms`) | **`82.11 KB/s`** (`27` / `1.61 ms`) | `SHA-256 PASS` |
| `P05_Crop25_Center` (`25%` crop) | `74.3` | `25%` (`0` corners) | **`73.90 KB/s`** (`30` / `9.06 ms`) | **`85.27 KB/s`** (`26` / `7.41 ms`) | `SHA-256 PASS` |
| `P04_Crop35_PanZoomTilt` | `71.9` | `35%` (`0` corners) | **`71.52 KB/s`** (`31` / `7.48 ms`) | **`79.18 KB/s`** (`28` / `8.82 ms`) | `SHA-256 PASS` |
| `E4_SpecularGlare_15pct` (`15%` `254 DN` glare) | `30.6` | `85%` | **`71.52 KB/s`** (`31` / `3.11 ms`) | **`71.52 KB/s`** (`31` / `3.27 ms`) | `SHA-256 PASS` |
| `P06_Crop25_UpperLeft` (`25%` crop) | `75.2` | `25%` (`0` corners) | **`69.28 KB/s`** (`32` / `7.63 ms`) | **`79.18 KB/s`** (`28` / `8.51 ms`) | `SHA-256 PASS` |
| `P07_Crop25_Right` (`25%` crop) | `72.9` | `25%` (`0` corners) | **`69.28 KB/s`** (`32` / `5.89 ms`) | **`79.18 KB/s`** (`28` / `6.76 ms`) | `SHA-256 PASS` |
| `L0_LiveCal_iPhone_1080x952_18FPS` | `30.6` | `100%` | **`63.28 KB/s`** (`17` / `1.02 ms`) | **`63.28 KB/s`** (`17` / `0.92 ms`) | `SHA-256 PASS` |
| `P08_Crop25_PanZoomTilt` | `81.1` | `25%` (`0` corners) | **`55.43 KB/s`** (`40` / `5.49 ms`) | **`63.34 KB/s`** (`35` / `6.35 ms`) | `SHA-256 PASS` |
| `E7_OLED_PWM240Hz_30pctDuty` | `30.6` | `100%` | **`52.79 KB/s`** (`42` / `4.35 ms`) | **`51.56 KB/s`** (`43` / `4.64 ms`) | `SHA-256 PASS` |
| `L6_iPhone_VALCD_Async60Hz_Cam37` | `30.7` | `100%` | **`43.47 KB/s`** (`51` / `4.71 ms`) | `37.58 KB/s` (`59` / `6.42 ms`) | `SHA-256 PASS` |
| `P12_Crop15_Portrait378x634` (`15%` crop) | `128.2` | `15%` (`0` corners) | **`41.83 KB/s`** (`53` / `1.15 ms`) | **`44.34 KB/s`** (`50` / `1.29 ms`) | `SHA-256 PASS` |
| `S7_Macro_102px_59KB` | `102.1` | `38%` | **`39.59 KB/s`** (`56` / `3.90 ms`) | **`43.47 KB/s`** (`51` / `4.44 ms`) | `SHA-256 PASS` |
| `E5_SpecularGlare_25pct` (`25%` `254 DN` glare) | `30.9` | `75%` | **`39.59 KB/s`** (`56` / `3.02 ms`) | **`51.56 KB/s`** (`43` / `2.65 ms`) | `SHA-256 PASS` |
| `P09_Crop15_Box490x489_Center` (`15%` crop) | `98.5` | `15%` (`0` corners) | **`33.09 KB/s`** (`67` / `1.72 ms`) | **`36.34 KB/s`** (`61` / `2.02 ms`) | `SHA-256 PASS` |
| `P10_Crop15_Box_Interior` (`15%` crop) | `98.3` | `15%` (`0` corners) | **`31.67 KB/s`** (`70` / `1.69 ms`) | **`35.19 KB/s`** (`63` / `1.97 ms`) | `SHA-256 PASS` |
| `P13_Crop15_Box_PanZoomTilt` (`15%` crop) | `99.8` | `15%` (`0` corners) | **`25.78 KB/s`** (`86` / `3.00 ms`) | **`28.42 KB/s`** (`78` / `2.85 ms`) | `SHA-256 PASS` |
| `P11_Crop15_Box_Oblique25deg` (`15%` crop) | `98.9` | `15%` (`0` corners) | **`22.62 KB/s`** (`98` / `3.48 ms`) | **`20.92 KB/s`** (`106` / `3.93 ms`) | `SHA-256 PASS` |
| `S8_Macro_120px_59KB` | `120.2` | `27%` | **`22.39 KB/s`** (`99` / `2.08 ms`) | **`26.39 KB/s`** (`84` / `2.31 ms`) | `SHA-256 PASS` |
| `E1_Defocus_Sigma1.5px` | `30.6` | `100%` | **`17.19 KB/s`** (`129` / `4.62 ms`) | **`17.46 KB/s`** (`127` / `4.55 ms`) | `SHA-256 PASS` |
| `S3_MidFar_16px_59KB` (`~3.8x` distance) | `16.0` | `100%` | **`6.77 KB/s`** (`7,269` blks / `2.48 ms`) | **`6.81 KB/s`** (`7,315` blks / `2.50 ms`) | `0 FPs` |
| `E2_Defocus_Sigma2.0px` (Extreme defocus) | `30.6` | `100%` | **`5.46 KB/s`** (`5,496` blks / `4.13 ms`) | **`5.22 KB/s`** (`5,254` blks / `4.65 ms`) | `0 FPs` |
| `S2_Far_12px_59KB` (`~5x` distance) | `12.0` | `100%` | **`0.46 KB/s`** (`399` blks / `2.38 ms`) | **`0.42 KB/s`** (`370` blks / `3.12 ms`) | `0 FPs` |
| `S1_Far_12px_4KiB` (`~5x` distance, `4 KiB` key) | `12.0` | `100%` | **`0.42 KB/s`** (`520 / 520` blks) | **`0.43 KB/s`** (`520 / 520` blks) | `SHA-256 PASS` |

---

## 3. `12`-Scenario Ray-Traced Optical Torture Suite & `64 / 64` Blind Matrix (`tests/airgap_channel_sim.cpp`)

| Suite / Scenario | Physical Impairment Model | Captures Used | Decoded Units / Blocks | Status |
| :--- | :--- | ---: | ---: | :---: |
| `Scenario-1` | `50 / 50` uniform 2-frame exposure blend (`straddle = 1`, `48 KiB`) | `30` | `4,736` units (`1,849` SIC) | **`PASS`** |
| `Scenario-2` | `33 / 33 / 33` 3-frame dim-room blend (`Sm1 + Sfar` coherent, `4 KiB`) | `41` | `583` units (`89` SIC) | **`PASS`** |
| `Scenario-3` | `22 ms` CMOS rolling-shutter scanline tear + `24 px` pan shear (`48 KiB`) | `4` | `4,092` units (`499` SIC) | **`PASS`** |
| `Scenario-4` | `15 ms` exponential LCD ghost ($`\beta = 0.16`$) + async `0.65` step (`48 KiB`) | `6` | `3,856` units (`1,387` SIC) | **`PASS`** |
| `Scenario-5` | Heavy optical defocus blur ($`\mathrm{FWHM} = 2.7\text{ disp px}`$, `24 KiB`) | `4` | `1,958` units (`182` SIC) | **`PASS`** |
| `Scenario-6` | Uncalibrated display $`\gamma = 2.4`$ vs ISP $`\gamma = 1.9`$ + `50 / 50` blend (`48 KiB`) | `7` | `3,791` units (`561` SIC) | **`PASS`** |
| `Scenario-7` | `45 deg` 3D perspective tilt + $`k_1 = -0.26`$ barrel + `254 DN` glare (`32 KiB`) | `28` | `2,544` units (`339` SIC) | **`PASS`** |
| `Scenario-8` | `1.5 s` (`90`-frame) complete hand blackout + $`H_0`$ clutter (`Fast IPS`, `96 KiB`) | `97` (`7` active) | `7,287` units (`0` FPs) | **`PASS`** |
| `Scenario-9` | `720p` webcam @ `2.78x` long-range + `35%` exposure blend (`12 KiB`) | `4` | `900` units | **`PASS`** |
| `Scenario-10` | `2`-laptop duplex `SipHash-2-4` return ACK (`55%` scale + $`\sigma = 1.15`$ blur) | `16` / `11` | `Universal` & `Fast IPS` auto-stop | **`PASS`** |
| `Scenario-11A` | Asymmetric `18 ms` `VA-LCD` smear ($`\tau_r = 4\text{ ms}, \tau_f = 18\text{ ms}`$, `straddle = 0, 1`) | **`29` / `29`** ($`\le 30`$) | `4,288` / `4,190` units | **`PASS`** |
| `Scenario-11B` | Continuous `4.3x` $`\to`$ `30`-frame $`H_0`$ $`\to`$ `2.1x` $`\to`$ `1.0x` fade (`64 KiB`) | `45` | `314` far $`\to`$ `587` mid blks | **`PASS`** |
| `Scenario-11C` | `1,500`-frame structured $`H_0`$ clutter false-positive gate | `1,500` | **`0 / 1,500` false accepts** | **`PASS`** |
| `Scenario-12` | **`64`-condition blind matrix** (`16` log scales $`[0.19\times, 2.0\times]`$ $`\times`$ `4` stress modes) | `64 / 64` | **`0.0003 .. 0.369 MB/s` (`100%`)** | **`64 / 64 PASS`** |

---

## 4. Workspace RAM, Stack Discipline, Adversarial Fuzzing & Freestanding WebAssembly

| Target / Artifact | `1080 x 768` Mobile RX Arena | Max `.su` Stack Frame | `.bss` Globals | Host Imports | Exports | Binary Size / Latency |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `libairgap.so.4` (`x86-64` GCC-13.3 / Clang-20.1) | **`4.61 MiB`** ($`\le 4.80\text{ MiB}`$) | **`3,952 B`** ($`\le 12,288\text{ B}`$) | `0 B` | libc / libm only | `22` (`AIRGAP_4.0`) | `0` baseline SIMD leaks |
| `purrfec_airgap_simd128.wasm` (`wasm32` + `SIMD128`) | **`4.61 MiB`** (**`2.52 ms/frm`** V8) | $`\le 12,288\text{ B}`$ | `0 B` | **`0` imports** | `24` (`22` ABI + `malloc`/`free`) | `587.3 KiB` raw / **`143.3 KiB` Brotli** |
| `purrfec_airgap_scalar.wasm` (`wasm32` portable scalar) | **`4.61 MiB`** (`SIMD128 == Scalar`) | $`\le 12,288\text{ B}`$ | `0 B` | **`0` imports** | `24` (`22` ABI + `malloc`/`free`) | `552.4 KiB` raw / **`137.1 KiB` Brotli** |

- **Adversarial Input & Sanitizer Gate (`tests/airgap_tests.cpp` under Clang `ASan+UBSan -fno-sanitize-recover=all`):** `104,000` hostile/noise/glare/collinear/singular-homography camera & return-beacon frames across `8` concurrent threads + `1,000,000` hostile `38`-byte `SipHash-2-4` inner candidate trials: **`0` crashes, `0` OOB, `0` UB, `0` memory leaks, `0` false manifest latches, `0 / 1,000,000` false block accepts**.
