# How fast can AirGap transfer a file?

These recorded measurements describe the test builds listed below. Recheck latency and recovery with your exact Bobcat checkout before sizing a receiver.

The [sample photo](../web/secret-photo.jpg) is 59,437 bytes. In one simulated run a 60 FPS camera needed 20 captures of a 60 Hz display to recover it. Work out the rate by hand.

```text
20 captures ÷ 60 captures/s = 0.3333… s
59,437 bytes ÷ (20 / 60 s)  = 178,311 bytes/s = 178.31 KB/s
```

That rate counts the file **once**, after the receiver verifies its SHA-256 digest. Display refreshes can repeat information, a capture can mix refreshes and a crop can hide most of the transmitted bits.

[Camera results](#1-what-does-the-camera-see) · [Raw capacity](#2-how-many-bytes-fit-in-a-refresh) · [Channel tests](#3-what-does-the-channel-test-reproduce) · [Tilt and frame jumps](#4-can-the-camera-recover-after-a-pause) · [Latency](#5-what-does-one-frame-cost) · [Memory](#6-how-much-space-does-it-take) · [Run the tests](#7-how-can-i-check-my-build) · [Modem comparison](#comparison-with-open-source-optical-camera-modems)

## 1. What does the camera see?

A tile spans 64 × 64 pixels on the display, and **px/tile** measures its width in camera pixels. Step closer and the camera resolves finer [layers of the signal](../codec_details.md#4-what-survives-as-you-step-back). Keep going and you trade away visible tiles.

![Goodput peaks around 65 camera pixels per tile in the distance sweep (316.71 KB/s). A centered 15% view transfers the photo in 1.77 seconds on Universal.](charts/airgap_graceful_fade.png)

Read the two leftmost points with care. At **12 px/tile** the graph shows the rate of **partial** block progress (with zero false accepts), while at **16 px/tile** both profiles **completed the entire 59,437-byte JPEG** and passed SHA-256 (`14.98 KB/s` in 148 captures on Universal, `16.07 KB/s` in 138 captures on Fast IPS / OLED). Only a completed file can pass the final hash check.

Both profiles completed **35 of the 38** simulated conditions with zero false accepts. Each recovered the sample photo in all **13 of 13** crops with no outer corners visible, including five 15% views. Initial registration still needs enough sharp landmarks spread across rows and columns.

In this sweep, **Hz** counts updates to the displayed pattern and **FPS** counts camera captures. The defaults are 30 Hz and 37.3 FPS on a panel scanning at 60 Hz. For completed files, compute `KB/s = payload bytes × camera FPS / (1,000 × captures through verification)`. Round the final rate to two decimals, keeping the full precision of the simulated time.

At 30 Hz and 37.3 FPS, the 59,437-byte photo took 21 captures on the simulated IPS phone for **105.57 KB/s**. Universal needed 19 captures in the centered 50% view for **116.68 KB/s** (18 captures and **123.17 KB/s** on Fast IPS / OLED). Using rounded transfer times would shift those rates slightly.

The right panel shows selected Universal results for the photo. The [in-tree channel test](#3-what-does-the-channel-test-reproduce) exercises a different set of conditions.

### Does the visible percentage predict the rate?

Five views each showed 15% of the screen with zero outer corners visible. SHA-256 verified goodput ranged from **21.11 to 46.19 KB/s**. At nearly identical scale, Universal needed 66 captures (`33.59 KB/s`, 1.77 s) in the centered view and 98 (`22.62 KB/s`, 2.63 s) at a 25° oblique angle.

Moving back can help if you are already close enough to resolve the fine detail. If a full screen looks small or soft, try moving closer. Watch how fast the count of accepted blocks grows.

<details>
<summary>All 13 crops, from half the display down to 15%</summary>

Each result gives **KB/s · captures to completion · mean FEC time in ms**. The visible column gives the fraction left in view. All 13 rows use the 59,437-byte JPEG and passed SHA-256.

| Condition | px/tile | Visible | Universal | Fast IPS / OLED |
| --- | ---: | ---: | ---: | ---: |
| Center | 58.3 | 50% | 116.68 · 19 · 59.4 | 123.17 · 18 · 67.5 |
| Pan, zoom and tilt | 62.6 | 50% | 105.57 · 21 · 42.8 | 110.85 · 20 · 49.5 |
| Off-center | 66.2 | 35% | 96.39 · 23 · 43.0 | 105.57 · 21 · 47.2 |
| Pan, zoom and tilt | 72.0 | 35% | 71.52 · 31 · 33.4 | 79.18 · 28 · 37.9 |
| Center | 74.4 | 25% | 73.90 · 30 · 29.2 | 85.27 · 26 · 32.7 |
| Upper left | 75.3 | 25% | 69.28 · 32 · 27.8 | 79.18 · 28 · 31.1 |
| Right | 72.9 | 25% | 69.28 · 32 · 26.4 | 79.18 · 28 · 29.3 |
| Pan, zoom and tilt | 81.2 | 25% | 55.43 · 40 · 24.4 | 63.34 · 35 · 27.8 |
| Center, 490 × 489 | 98.5 | 15% | 33.59 · 66 · 7.79 | 37.58 · 59 · 8.89 |
| Interior | 98.4 | 15% | 32.13 · 69 · 7.36 | 36.34 · 61 · 8.42 |
| Oblique, 25° | 99.5 | 15% | 22.62 · 98 · 14.4 | 21.11 · 105 · 16.8 |
| Portrait, 378 × 634 | 128.2 | 15% | 41.83 · 53 · 4.98 | 46.19 · 48 · 5.58 |
| Pan, zoom and tilt | 100.2 | 15% | 26.39 · 84 · 10.1 | 28.42 · 78 · 10.9 |

</details>

### What if we hold scale constant?

The [CLI crop experiment](USAGE.md#can-i-recover-the-photo-from-a-crop) discards the first four Universal frames, so the receiver has to recover the photo entirely from repairs. Each test uses the same unscaled images, with 64 pixels per tile. Only the size of the visible rectangle changes.

| Centered view | Area | Anchors on frame 4 | Blocks on frame 4 | Captures to completion |
| --- | ---: | ---: | ---: | ---: |
| 1664 × 960 | 100% | 91 | 1,420 | 6 |
| 832 × 480 | 25% | 28 | 378 | 21 |
| 624 × 384 | 15% | 15 | 176 | 44 |

The native Scalar, AVX2, AVX-512BW and ARMv8.0-A NEON receivers and both WebAssembly modules agreed on every count shown and recovered identical bytes. Feeding PPM pixels directly to the decoder isolates the effect of cropping. A real camera also changes the focus, exposure and sampling grid.

Shape matters even at the same scale. A 1,664 × 144 strip also covers 15% of the display. At `y = 376…519` it contains only a single row of bullseyes. Neither profile locked on that strip in 52 unscaled captures (frames 4 through 55).

<details>
<summary>Close-up partial-crop regression suite (768 × 768, 15.9% view at 83.5 px/tile)</summary>

[`tests/airgap_partial_crop.cpp`](../tests/airgap_partial_crop.cpp) tests a `768 × 768` close-up keyhole (`15.9%` visible area, `83.5 px/tile`, `16 / 91` visible bullseyes, `62 / 390` visible tiles) on the 59,437-byte sample JPEG (`7,438` blocks) across stationary, panning, multi-region jump, blurred and bullseye-perturbation sweeps:

| Sub-test | Captures / Locks | Blocks / Result | x86-64 Zen 5 AVX-512BW | ARMv8.0-A NEON |
| --- | ---: | --- | ---: | ---: |
| `static` (22-stop spatial sweep, frame 0) | 21 / 22 locked | 1,618 cumulative blocks (16/16 bullseyes & 62/62 tiles on stop 0) | 3.273 ms/cap | 4.719 ms/cap |
| `coverage` (22-stop spatial sweep) | 22 / 22 locked | 1,708 cumulative blocks | 3.415 ms/cap | 4.845 ms/cap |
| `timing-outlier` (22-stop micro-bullseye perturbation) | 22 / 22 locked | 1,707 cumulative blocks | 4.112 ms/cap | 8.182 ms/cap |
| `blurred` (`3 × 3` box blur sweep) | 12 / 12 locked | 187 cumulative blocks | 6.379 ms/cap | 26.633 ms/cap |
| `held` (stationary keyhole live recovery) | **27** frames | 100% SHA-256 verified (`0` MAC rejects) | **1.201 ms/cap** | **1.686 ms/cap** |
| `pan` (continuous panning live recovery) | **27** frames | 100% SHA-256 verified (`18` MAC rejects) | **1.419 ms/cap** | **2.559 ms/cap** |
| `rapid` (rapid multi-region jump recovery) | **27** frames | 100% SHA-256 verified (`6` MAC rejects) | **3.550 ms/cap** | **4.355 ms/cap** |

In Node.js V8 ([`bindings/wasm/test_node.mjs`](../bindings/wasm/test_node.mjs)), the `768 × 768` close-up partial-crop transfer completes all `7,438` blocks in **26 frames** with `SIMD128 == Scalar` bit-exact parity.

</details>

### Does Fast IPS / OLED always help?

At 64.5 px/tile (`1080p desktop`) both profiles finished in seven captures (`316.71 KB/s`), and on the 60 Hz display with a 60 FPS phone both finished in 20 captures (`178.31 KB/s`). In the sharp `38%` close crop (`102.1 px/tile`), Fast IPS / OLED finished in 49 captures (`45.24 KB/s`) to Universal's 56 (`39.59 KB/s`), whereas at 45.0 px/tile (`1344 × 960`, 30 Hz) Universal finished in 16 captures (`138.56 KB/s`) to Fast IPS / OLED's 20 (`110.85 KB/s`). The extra bits on a sharp tile come with less error correction on blended transitions.

<details>
<summary>Distance and close views</summary>

Each result gives **KB/s · captures to completion · mean FEC time in ms**. All six JPEG transfers passed SHA-256.

| Condition | px/tile | Visible | Universal | Fast IPS / OLED |
| --- | ---: | ---: | ---: | ---: |
| Distant | 16.0 | 100% | 14.98 · 148 · 4.93 | 16.07 · 138 · 5.14 |
| Medium distance | 22.0 | 100% | 92.38 · 24 · 18.7 | 92.38 · 24 · 18.6 |
| 1344 × 960 camera, 30 Hz | 45.0 | 100% | 138.56 · 16 · 116.2 | 110.85 · 20 · 133.4 |
| 1080p desktop | 64.5 | 100% | 316.71 · 7 · 70.3 | 316.71 · 7 · 76.5 |
| Close crop | 102.1 | 38% | 39.59 · 56 · 16.7 | 45.24 · 49 · 18.9 |
| Tighter crop | 120.3 | 27% | 22.39 · 99 · 8.96 | 26.08 · 85 · 9.91 |

</details>

<details>
<summary>Phone timing, panel response and a larger file</summary>

Each result gives **KB/s · captures to completion · mean FEC time in ms**. All transfers passed SHA-256, and only the last row changes the file size.

The run at 18.1 FPS and 18.1 Hz needed 17 captures, so `59,437 × 18.1 / 17,000` gives **63.28 KB/s** (using 18.0 FPS would give 62.93 KB/s).

| Condition | px/tile | Visible | Universal | Fast IPS / OLED |
| --- | ---: | ---: | ---: | ---: |
| 1080 × 952, 18.1 Hz, 18.1 FPS | 30.6 | 100% | 63.28 · 17 · 1.17 | 63.28 · 17 · 1.18 |
| Retina, 30 Hz | 30.6 | 100% | 105.57 · 21 · 3.08 | 105.57 · 21 · 3.06 |
| IPS, 30 Hz | 30.6 | 100% | 105.57 · 21 · 6.16 | 105.57 · 21 · 6.18 |
| PenTile OLED, 30 Hz | 30.6 | 100% | 105.57 · 21 · 3.54 | 105.57 · 21 · 3.46 |
| VA LCD, 18 ms, 30 Hz | 30.6 | 100% | 100.77 · 22 · 16.4 | 100.77 · 22 · 16.7 |
| IPS, 60 Hz, 37.3 FPS | 30.6 | 100% | 100.77 · 22 · 20.8 | 100.77 · 22 · 20.9 |
| VA LCD, 60 Hz, asynchronous | 30.6 | 100% | 54.07 · 41 · 37.0 | 52.79 · 42 · 37.0 |
| IPS, 60 Hz, 60 FPS | 30.6 | 100% | 178.31 · 20 · 16.2 | 178.31 · 20 · 16.2 |
| IPS, 30 Hz, 256 KiB | 30.6 | 100% | 109.86 · 89 · 6.25 | 109.86 · 89 · 6.24 |

</details>

<details>
<summary>Blur, glare, tilt, occlusion, dimming and noise</summary>

Each result gives **KB/s · captures to completion · mean FEC time in ms**. All seven JPEG transfers passed SHA-256. PWM means the screen varies its brightness by switching on and off.

| Condition | px/tile | Visible | Universal | Fast IPS / OLED |
| --- | ---: | ---: | ---: | ---: |
| Defocus, σ = 1.5 px | 30.7 | 100% | 10.03 · 221 · 25.7 | 11.43 · 194 · 27.0 |
| 45° with barrel distortion | 28.1 | 100% | 82.11 · 27 · 15.2 | 79.18 · 28 · 14.8 |
| 15% glare at level 254 | 30.6 | 85% | 71.52 · 31 · 13.3 | 71.52 · 31 · 13.3 |
| 25% glare at level 254 | 30.6 | 75% | 54.07 · 41 · 10.9 | 54.07 · 41 · 10.9 |
| Hand covers 30% | 30.5 | 70% | 82.11 · 27 · 7.04 | 82.11 · 27 · 6.96 |
| OLED PWM, 240 Hz, 30% duty | 30.6 | 100% | 67.18 · 33 · 23.8 | 67.18 · 33 · 23.5 |
| Sensor SNR 10 dB | 30.6 | 100% | 88.68 · 25 · 20.8 | 88.68 · 25 · 20.7 |

</details>

### What if the transfer hasn't finished?

At 12 px/tile, the 4 KiB payload and its 64-byte manifest require `(4,096 + 64) / 8 = 520` source blocks, while the sample JPEG requires `ceil((59,437 + 64) / 8) = 7,438`. Under extreme range (`12 px/tile`) or heavy defocus (`σ = 2.0 px` at `30.7 px/tile`), the receiver accumulated verified blocks with zero false accepts without reaching `K` within the test capture cap.

For these **three incomplete transfers**, read each cell as **KB/s of verified block progress · blocks collected · mean FEC time in ms**. No false accepts were reported and no final digest was available.

| Condition | px/tile | Visible | Universal | Fast IPS / OLED |
| --- | ---: | ---: | ---: | ---: |
| Far, 4 KiB (520 blocks, 440 captures) | 12.0 | 100% | 0.04 · 58 · 0.80 | 0.06 · 96 · 0.82 |
| Far, JPEG (7,438 blocks, 260 captures) | 12.0 | 100% | 0.10 · 89 · 1.05 | 0.16 · 140 · 1.91 |
| Defocus, σ = 2.0 px (7,438 blocks, 300 captures) | 30.7 | 100% | 0.74 · 745 · 5.19 | 0.78 · 790 · 5.73 |

Rates here use decimal KB and MB, while file and memory sizes marked KiB or MiB use powers of two. A capture is one camera image. FEC time covers error correction, only part of the work needed to ingest that image.

## 2. How many bytes fit in a refresh?

Look at three different counters. They answer three different questions.

| Where | What is counted? |
| --- | --- |
| Sender `emitted_payload_bytes` | Nominal bytes for the selected profile and the active coarse layer |
| Browser **Raw Goodput** | A fixed estimate per rendered frame times the measured render rate |
| Completed file | Verified payload bytes divided by elapsed transfer time |

The [renderer](../src/airgap_continuous.cpp) uses `q = frame_seq mod 4096`. Multiples of three, including zero, use `Sfar` and all other refreshes use `S0`. Both carry `S1` and `S2`, and `S-1` holds one pattern for four refreshes.

| Profile | Nominal `Sfar` frame | Nominal `S0` frame | Browser estimate per frame |
| --- | ---: | ---: | ---: |
| Universal | 13,688 B | 14,568 B | 14,274 B |
| Fast IPS / OLED | 15,176 B | 16,056 B | 15,762 B |

At 60 rendered frames per second the [browser](../web/app.mjs) estimates `14,274 × 60 = 856,440 B/s` for Universal and displays **0.86 MB/s**. Every eight rendered frames it divides the estimated bytes rendered since the last start or resume by the elapsed time over that interval. Only the receiver can measure how much gets through.

Between trials, pause the sender and stop the camera before changing files or display profiles. Check the filename and size under **Payload**, then restart the camera before starting the fountain. A failed sample load substitutes a 64 KiB `selftest.bin`. Selecting a file over 32 MiB pauses the sender and leaves any previous payload loaded.

<details>
<summary>Count the fresh eight-byte slices instead</summary>

Count each data unit according to its [assignment](../codec_details.md#which-blocks-lit-the-four-patches). Omit descriptors, include the data part of a mixed `S2` tile, and count the two held `S-1` slices once at the start of each group of four.

| Layer | What contributes slices? |
| --- | --- |
| `S-1` | Two `B8` data units per four refreshes |
| `Sfar` | 16 `B8` data units alongside two descriptor fragments |
| `S0` | Seven descriptors and 84 data units. Between 41 and 43 of the data units use `H16`, the rest `B8` |
| `S1` | 10 or 11 descriptors. The remaining 185 or 184 units use `H16` |
| `S2` | 17 descriptor tiles with eight data bytes each. The 373 ordinary tiles carry either 24 or 32 bytes on Universal and 32 on Fast IPS / OLED |

Count one slice for `B8` and two for `H16` across all 4,096 values of `q`. The totals count scheduled positions, including repairs. Repeats, losses and dependent repairs can all reduce receiver progress.

| Profile | `Sfar` refresh | `S0` refresh |
| --- | ---: | ---: |
| Universal | 1,707–1,710 slices | 1,816–1,821 slices |
| Fast IPS / OLED | 1,893–1,897 slices | 2,002–2,008 slices |

See the [bootstrap layout](../codec_details.md#7-how-can-you-start-in-the-middle) for the information that occupies the descriptor positions.

</details>

## 3. What does the channel test reproduce?

[`airgap_channel_sim.cpp`](../tests/airgap_channel_sim.cpp) draws real sender frames, models the light reaching a camera and gives the resulting pixels to the receiver. It can mix three refreshes, change the exposure down the image, distort the geometry and add blur, glare or noise.

Release runs with GCC 13.3.0 on both **x86-64 Zen 5 AVX-512BW** and **ARMv8.0-A NEON** passed **all 12 scenarios** with identical capture counts. The following counts describe those runs. The assertions in the test define success.

<details>
<summary>Scenarios 1–9. Which exposures made it through?</summary>

The first eight use 1920 × 1080 RGB captures. Only case 8 uses Fast IPS / OLED. All nine compare recovered bytes, the manifest digest and the display profile against the sender.

| Case | File | Main impairment | Captures | Decoded units | SIC-credited units |
| --- | ---: | --- | ---: | ---: | ---: |
| 1 | 48 KiB | Two refreshes mixed equally, starting at frame 1 | 26 | 4,664 | 1,620 |
| 2 | 4 KiB | Three refreshes mixed equally | 44 | 591 | 77 |
| 3 | 48 KiB | Rolling transition over rows 28% to 72%, 24 px shear | 4 | 4,071 | 482 |
| 4 | 48 KiB | 16% previous image, 0.65 refresh per capture | 6 | 3,868 | 1,278 |
| 5 | 24 KiB | Gaussian blur σ = 0.78 camera px, 5% previous image | 4 | 1,958 | 182 |
| 6 | 48 KiB | Display gamma 2.4, camera gamma 1.9, equal blend | 6 | 4,153 | 516 |
| 7 | 32 KiB | 45° tilt, barrel coefficient −0.26, moving glare | 18 | 2,516 | 371 |
| 8 | 96 KiB | Glare and 90 intervening noise images | 97 | 7,283 | — |
| 9 | 12 KiB | 1280 × 720, `distance_scale = 1.85`, 35% next image | 4 | 943 | — |

Case 8 begins with two views of the display. The next 45 images contain dark noise and 45 contain full-range noise. All 90 returned `AIRGAP_NEED_MORE` with zero decoded units, then five more views of the display finished the file.

A decoded unit is one checked inner codeword, which in these tests can supply one or two data blocks. Descriptor units and repeated blocks also affect the count. In case 1 the receiver credited 1,620 of the 4,664 units to [interference cancellation](../codec_details.md#which-interference-can-we-subtract).

</details>

<details>
<summary>Scenarios 10 and 11. Can the sender stop, and what survives an interruption?</summary>

| Case | Experiment | Result |
| --- | --- | --- |
| 10 | 48 KiB with a return camera, 640 × 360 return image, 55% scale and σ = 1.15 px blur | 14 forward frames and 14 return images on Universal; 15 forward frames and 15 return images on Fast IPS / OLED. Both senders stopped |
| 11A | 48 KiB, 60 Hz VA LCD with exponential 4 ms rise and 18 ms fall, both starting parities | 14 captures (`straddle = 0`, 4,061 units, 1,269 SIC) and 15 captures (`straddle = 1`, 3,970 units x86-64 / 3,969 ARMv8.0-A, 1,604 SIC), within the limit of 30 |
| 11B | 64 KiB, six distant views, 30 noise images, four medium views, then close views | 290 blocks after the distant views, 539 after the medium views (`0` added during the 30 noise frames). Complete at capture 45 |
| 11C | 1,500 grayscale images at 320 × 240, equally split among noise, checkerboards and noisy patterns | All returned `AIRGAP_NEED_MORE`. Zero units accepted (`0 / 1,500`) |

Case 11C measures whether data got through. The test makes no assertion about how many potential landmarks the detector found.

</details>

### Can the receiver follow an unknown scale?

Each run of case 12 starts a fresh Universal receiver. It knows the camera dimensions and sees pairs of equally weighted refreshes, but has to infer the display scale. All **64 of 64** files matched byte for byte across **733 total captures** on both x86-64 and ARMv8.0-A.

| Camera model | Completed | Simulated MB/s |
| --- | ---: | ---: |
| 4° tilt, σ = 0.35 px, 4% ambient light | 16/16 | 0.0026–0.369 |
| Gamma 2.6 and 1.8, 12% ambient light | 16/16 | 0.0017–0.369 |
| Blur σ = 1.15 px, 25% ambient light | 16/16 | 0.0003–0.184 |
| 45° tilt, 4% ambient light | 16/16 | 0.0010–0.246 |

#### What are the 16 scales, and how is the rate computed?

The requested scales are equally spaced on a logarithmic axis from 0.19 to 2.0, a ratio of about 10.53. The simulator pads for geometry, rounds dimensions to even numbers and limits each axis to 4,096 pixels.

```math
s_j = 0.19\left(\frac{2.0}{0.19}\right)^{j/15},
\qquad j = 0,\ldots,15.
```

The file size varies from 384 bytes to 48 KiB with scale and impairment. The capture budget is 64, 120 or 220 pairs. At an assumed 30 captures per second, $`B`$ file bytes recovered in $`n`$ captures give

```math
R = \frac{30 B}{10^6 n}\quad\text{MB/s}.
```

This measures progress in simulated camera time. The CPU time spent drawing and processing the images is a separate measurement.

## 4. Can the camera recover after a pause?

A jump of 202 display frames lasts about 3.37 seconds at 60 Hz. The receiver must find the right [frame number](../codec_details.md#3-which-frames-did-the-camera-see) before it can tell which data each tile carries. A precise fit to the bullseyes alone is insufficient.

In the **centered portrait reference run**, the camera saw about 32.5 px/tile at 1080 × 1920, with display levels of 81–246 on an eight-bit scale. All captures locked across 0°, 25°, 35°, 45° and 50° pitch (`8/8` on 0°–35° and `9/9` on 45°–50°), with **0.000–0.113 px** root-mean-square reprojection error and **0** rejected units across all five angles.

On a `+202` jump to an `S0` refresh, the centered receiver reported `3, 0, 91, 195` units on `S-1`, `Sfar`, `S0` and `S1` across 0°–35° (`3, 0, 87, 187` at 45° and `3, 0, 85, 183` at 50°), taking `1.20–1.26 ms` of FEC work on Zen 5 AVX-512BW (`1.54–1.62 ms` on ARMv8.0-A NEON).

<details>
<summary>Repeat the offset portrait test and read the acceptance criteria</summary>

The [native test](../tests/airgap_tests.cpp#L692) projects a 28 KiB transfer with 3° yaw, a 118 px horizontal offset and a 98.9% / 1.1% exposure blend. It starts the counter at 4,201 and adds 5, 5, 5 and 202. The fourth capture therefore uses frame 4,418, whose low 12 bits give `q = 322`.

Here are the diagnostics from the GCC 13.3.0 runs of that test on x86-64 Zen 5 and ARMv8.0-A. These counts depend on the crop.

| Pitch | Captures with ≥70 anchors | RMS error | Total rejected units | `S0` units at jump | `S1` units at jump | Jump FEC (Zen 5 / ARMv8.0-A) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 25° | 9/9 | 0.101 px | 0 | 84 | 180 | 1.17 ms / 1.50 ms |
| 35° | 9/9 | 0.091 px | 0 | 82 | 176 | 1.14 ms / 1.48 ms |
| 45° | 9/9 | 0.102 px | 0 | 79 | 171 | 1.15 ms / 1.50 ms |
| 50° | 10/10 | 0.125–0.126 px | 1 | 78 | 169 | 1.34 ms / 1.81 ms |

The test requires at least 95% lock, at most 0.60 px RMS error per capture and evidence of at least one cropped tile during the run. At the jump it requires `fseq_delta == 202`, at least 40 `S0` units and at least 80 `S1` units. It allows at most 35 cumulative rejections and 16 captures to recover the exact bytes.

At 45° it also compares status, anchor count and decoded unit count with the scalar receiver. The [JavaScript test](../bindings/wasm/test_node.mjs#L740) exercises the two WebAssembly modules at 42°.

</details>

## 5. What does one frame cost?

[`test_node.mjs`](../bindings/wasm/test_node.mjs#L437) times `pushFrame` on precomputed RGBA images. The interval includes copying into WebAssembly and reading frame statistics. It excludes the camera, canvas readback, worker messaging and rendering the source image.

These are **reference means** on x86-64 Zen 5, Node.js 24.8.0 with V8 and WASM SIMD128, pinned to one quiet physical core. Machine load, CPU placement and the JavaScript engine affect the result.

| Receiver state | Mean per capture | Three search means | Test limit |
| --- | ---: | --- | ---: |
| Locked, 1080 × 768 | **2.55 ms** | — | 2.60 ms |
| Unlocked, 1080 × 1920 random noise | **4.27 ms** | 5.14, 3.24, 4.43 ms | 6.00 ms |
| Unlocked, 1080 × 1920 dense clutter | **3.96 ms** | 5.25, 2.72, 3.92 ms | 6.00 ms |

On native C++20 builds (`GCC 13.3.0 -O3`, single pinned core), steady-state sender and receiver latencies across **x86-64 Zen 5 AVX-512BW** and **ARMv8.0-A Cortex-A53 NEON** are:

| Workload | x86-64 Zen 5 AVX-512BW (`mean` · `p50 / p95`) | ARMv8.0-A NEON (`mean` · `p50 / p95`) |
| --- | ---: | ---: |
| Sender `1664 × 960` RGBA32 render (`Universal`) | **4.59 ms** · `4.66 / 4.67 ms` | **4.48 ms** · `4.53 / 4.57 ms` |
| Sender `1664 × 960` RGBA32 render (`Fast IPS / OLED`) | **4.64 ms** · `4.71 / 4.72 ms` | **4.53 ms** · `4.58 / 4.61 ms` |
| Receiver locked `1080 × 768` RGBA32 (`796 × 460` centered) | **2.10 ms** · `2.14 / 2.72 ms` (`reg 0.38, res 0.55, FEC 1.18 ms`) | **2.74 ms** · `2.78 / 3.89 ms` (`reg 0.62, res 0.56, FEC 1.56 ms`) |
| Receiver locked `1080 × 1920` clean portrait (`Universal`) | **1.75 ms** · `1.80 / 1.82 ms` | **2.10 ms** · `2.17 / 2.23 ms` |
| Receiver locked `1080 × 1920` clean portrait (`Fast IPS / OLED`) | **1.76 ms** · `1.80 / 1.82 ms` | **2.11 ms** · `2.16 / 2.28 ms` |
| Receiver unlocked `1080 × 1920` random noise (3-slot mean) | **3.66 ms** (`4.43, 2.65, 3.89 ms`) | **4.53 ms** (`5.45, 3.37, 4.78 ms`) |
| Receiver unlocked `1080 × 1920` dense clutter (3-slot mean) | **2.79 ms** (`3.51, 2.00, 2.87 ms`) | **3.65 ms** (`4.52, 2.67, 3.76 ms`) |
| `airgap_cli bench` (`128 KiB`, `1664 × 960` TX + RX, `Universal`, 12 frames) | **10.04 ms/frame** | **12.31 ms/frame** |
| `airgap_cli bench` (`128 KiB`, `1664 × 960` TX + RX, `Fast IPS / OLED`, 11 frames) | **10.12 ms/frame** | **12.44 ms/frame** |

During a [cold search](../simd_details.md#why-does-the-cost-vary-every-three-captures) the receiver rotates some work over three captures. Each of the three means and the overall mean must meet the limit. A single slow call can exceed it.

<details>
<summary>How does the test warm up and time the receiver?</summary>

- **Locked.** Two warm-up receivers each take eight images of a 796 × 460 display centered in a 1080 × 768 image. A fresh receiver reads a 40 KiB file from up to 16 captures starting at display frame 65,530.
- **Unlocked.** The test resets the receiver for each of two images, one with random noise and one with a repeating 24 × 24 pattern. It makes six warm-up calls and times 18 calls on that image.

The locked mean excludes the first call and includes the call that completes the file. For the unlocked means, grouping every third call gives six samples per search mean. Every timed unlocked result must have zero anchors and zero decoded units.

Check the Node process exit status. A run can recover the payload and still exceed the [2.60 ms timing limit](../bindings/wasm/test_node.mjs).

The [native CLI](../tools/airgap_cli.cpp#L74) answers another question. `airgap_cli bench` times **both** rendering and ingesting 1664 × 960 RGBA frames in memory. It reports average time per frame after initialization for a 128 KiB file on each profile, with a 64-frame limit.

</details>

On your phone, use **Copy Diagnostics** to compare `cam.grabMs` with `cam.lockedWasmMs` and `cam.unlockedWasmMs`. The app splits these averages at four detected anchors. The 70-anchor criterion above belongs to the tilted portrait test.

## 6. How much space does it take?

For a receiver configured for **1080 × 768 and a 65,472-byte file limit**, the [workspace query](USAGE.md#run-a-c99-round-trip) returns **4,846,400 bytes** (4.62 MiB, including the `32,768 B` L1 inner-FEC scratch). The test budget is 4.80 MiB (`1664 × 960` sender at `128 KiB` uses **6,450,496 B** = 6.15 MiB; `1664 × 960` receiver at `256 KiB` uses **9.75 MiB**). Allocate on a 64-byte boundary and query again when changing the limits.

This arena excludes the application's input pixels, output copy and runtime overhead. A single tightly packed RGBA frame at `1080 × 768` costs another `1080 × 768 × 4 = 3,317,760` bytes.

### Native library

Native shared builds export all 23 [`AIRGAP_1.0` C functions](../src/airgap.map) (`0` leaked internal or dependency symbols). The audited AirGap objects have zero bytes of mutable `.bss`. Use the [static test build](#7-how-can-i-check-my-build) to check for zero heap allocations on the hot path.

| Release compiler & target | Largest reported stack frame | Function |
| --- | ---: | --- |
| GCC 13.3.0, `-O3` (x86-64) | 4,624 B | `ingest_continuous_frame` |
| GCC 13.3.0, `-O3` (ARMv8.0-A) | 4,592 B | `ingest_continuous_frame` |

The audit limits each reported function to 12,288 bytes. Nested calls can use more stack in total.

### WebAssembly

All three freestanding modules have **zero imports**. Each exports 25 functions (the 23 C functions, `malloc` and `free`) plus linear memory. The [browser loader](../web/wasm_loader.mjs) selects one compatible module. Build the optional relaxed SIMD128 variant with `WASM_RELAXED_SIMD=ON`.

| Module | Raw size | Brotli quality 11 |
| --- | ---: | ---: |
| `purrfec_airgap_simd128.wasm` | 771,788 B (753.7 KiB) | 208,815 B (203.9 KiB) |
| `purrfec_airgap_scalar.wasm` | 658,735 B (643.3 KiB) | 182,558 B (178.3 KiB) |
| `purrfec_airgap_relaxed_simd128.wasm` | 773,438 B (755.3 KiB) | 209,881 B (205.0 KiB) |

These are direct WASI SDK 25 / Clang 19.1.5 builds with Bobcat commit `d2327a9`. The compiler, optional `WASM_OPT` step and compressor can change the exact sizes. Download size says little about how much memory a running receiver needs.

## 7. How can I check my build?

From the repository root, follow the [build prerequisites](USAGE.md#build-and-link-the-library). On Linux, build a shared library so the binary audit can inspect the exported symbols.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build build --parallel
./build/airgap_cli info
./build/airgap_cli bench
ctest --test-dir build --output-on-failure -V
python3 -B tests/audit_airgap.py --build-dir build --require-shared
python3 -B scripts/verify_perf_gates.py --self-test --check-source .
```

For the allocation check, link `airgap_tests` against the static library on Linux without AddressSanitizer. The [linker wrappers](../CMakeLists.txt) intercept allocation calls resolved when the executable is linked. They miss calls already bound inside a shared `.so`.

```bash
cmake -S . -B build-static -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=OFF -DAIRGAP_ENABLE_ZERO_ALLOC_WRAP=ON
cmake --build build-static --parallel --target airgap_tests
ctest --test-dir build-static --output-on-failure -R '^airgap_tests'
```

[`airgap_tests.cpp`](../tests/airgap_tests.cpp#L1051) also exercises eight threads with 100,000 camera inputs and 4,000 return-beacon inputs. None produced a data unit, block, completed file or detected return beacon. A separate check passes each of a million pseudorandom 38-byte arrays to both the data and `Boot142` validators, with zero accepts.

These counts describe the tested inputs. See the [mathematical model](../math.md) for the assumptions behind a 40-bit tag and the effect of testing several candidates.

<details>
<summary>Build and audit both WebAssembly modules</summary>

Set up the [WASI toolchain, Bobcat 1.0 and Wirehair checkouts](USAGE.md#build-the-browser-app). The binary checks need LLVM tools capable of disassembling WebAssembly. The last two commands use Node.js and the TypeScript compiler.

```bash
bash scripts/build_wasm.sh build/wasm
python3 -B tests/audit_airgap.py \
  --wasm-module build/wasm/purrfec_airgap_simd128.wasm \
  --wasm-obj-dir build/wasm/_obj_simd128 --expect-simd128
python3 -B tests/audit_airgap.py \
  --wasm-module build/wasm/purrfec_airgap_scalar.wasm \
  --wasm-obj-dir build/wasm/_obj_scalar --forbid-simd128
node bindings/wasm/test_node.mjs build/wasm
tsc --noEmit --strict bindings/wasm/airgap.d.ts
```

The Node test checks both profiles, scalar and SIMD128 agreement, a return beacon, joining mid-transfer, frame-number rollover, camera geometry and timing. For a browser check, run the [loopback](USAGE.md) and inspect the diagnostics on the device you intend to use.

</details>

## Comparison with Open-Source Optical Camera Modems

All 10 configurations recovered the [same photo](../web/secret-photo.jpg) straight on in a shared **1080p @ 30 Hz** simulation. Only AirGap finished when the camera lost sight of every corner or when specular glare and defocus obscured the pattern. Its Universal C++ and WASM receivers needed the same number of captures in all **6 / 6** conditions.

[Designs and limits](#designs-and-limits) · [Optical channel](#shared-optical-channel) · [Verified goodput](#verified-file-goodput) · [Frame latency](#frame-decode-latency)

### Designs and limits

Browser support describes what you can run on a phone without installing an app. We timed the AirGap browser module in Node.js/V8 and the omd Python receiver on the same Zen 5 core as the native C++ receivers.

| Project and source commit | Code license | Maximum payload | Zero-install browser receiver |
| --- | --- | --- | --- |
| [AirGap 1.0](https://github.com/catid/purrfec-airgap) | BSD-3-Clause | 32 MiB (33,554,432 B) | Yes, [WASM SIMD128](../bindings/wasm/airgap.mjs) with zero imports |
| [sz3/libcimbar](https://github.com/sz3/libcimbar/tree/0eee8920) `0eee8920` | MPL-2.0 | 33 MB after zstd compression | No. The web app only encodes. Use Android [cfc](https://github.com/sz3/cfc) or the desktop CLI to receive |
| [Muggy86/omd](https://github.com/Muggy86/omd/tree/d9029cd3) `d9029cd3` | Apache-2.0 | 1 MiB stream (1,048,576 B) | Yes. The project reports ~2 KB/s in standalone TypeScript. Another mode sends frames to a PC over WebSocket |
| [divan/txqr](https://github.com/divan/txqr/tree/d92929c2) `d92929c2` | MIT | Memory-bound, typically under 1 MB in practice | No. The [reference reader](https://github.com/divan/txqr-reader) is a native iOS app |
| Animated QR Fountain | BSD-3-Clause (`qrcode`), Apache-2.0 (`zxing-cpp` and OpenCV) | ~16 MiB with 256 B blocks and Wirehair's 64,000-block limit | Possible with a JS/WASM QR reader. The tests used desktop readers |

| Design | Pattern on the screen | Landmarks needed | Error correction and recovery |
| --- | --- | --- | --- |
| AirGap 1.0 | 1664×960 canvas with 64×64 Haar tiles | Local matches among 91 interior bullseyes with H8 timing collars. No outer corners needed | Two-stage soft-decision [Bobcat 1.0](https://github.com/catid/bobcat) tail-biting trellis (`B8`/`Boot142`/`H16`, `32 KiB` L1), 40-bit `SipHash-2-4` checks, two-exposure Turbo-SIC and [Wirehair](https://github.com/catid/wirehair) |
| libcimbar | 1024×1024 matrix of 8×8 icons, 4 bits per icon and 2 per color | 3+1 outer corner anchors | Reed–Solomon `RS(155, 125)` leaves 7,500 B/frame. Wirehair and zstd recover the file |
| omd | 2D-OFDM with a 256×256 FFT per tile, QPSK/BPSK and 3×3 pilot color equalization | Top ID strip and outer ArUco markers. The layout has 4 markers for a single tile or 6 for the wide pair. A subset can suffice for [alignment](https://github.com/Muggy86/omd/blob/d9029cd3/sounding/tile_common.py) | Reed–Solomon with 48 parity bytes per block and a Soliton LT fountain. The 1880×994 wide format carries 1,400–1,634 B/frame |
| txqr | Animated Level M QR with a `block/chunkLen/total` header and Base64 data | All 3 QR finder patterns | QR error correction and a Soliton LT fountain via `gofountain` |
| Animated QR Fountain | `QR-v20-M` with 640 B of binary data or `QR-v14-M` with 256 B encoded as Base64 | All 3 QR finder patterns | QR error correction and a C++ Wirehair fountain |

We inspected `divan/txqr` for the design comparison. The **Animated QR Fountain** tests used `zxing-cpp` or OpenCV to read QR symbols and Wirehair to rebuild the file. The Base64 rows use `txqr`-style framing without running the Go implementation or its iOS app.

### Shared optical channel

This experiment is separate from the [camera sweep](#1-what-does-the-camera-see). Each sender transmitted [`secret-photo.jpg`](../web/secret-photo.jpg), a **59,437 B** pre-compressed JPEG. A completed file had to match the original byte for byte, with SHA-256 digest `2daa2e9df8f73ef201ef3ad46fd3820bb300a5f3da13a01f140af1866a3441e1`.

The shared C++20 simulator centered each native frame at 1:1 scale on a 1920×1080 sRGB display (γ = 2.2). It kept each format's background level, using 16 for AirGap, 128 for omd and 255 for libcimbar and QR.

The simulator projected linear radiance through a 1920×1080 pinhole camera with a 1600 px focal length. It applied a Gaussian point spread function (PSF), the camera response curve and sensor read noise of σ = 1.2 DN. The display ran at 30 Hz and the camera captured at 30 FPS.

| Condition | What the receiver saw |
| --- | --- |
| Clean | Centered, 100% visible at 0° with σ = 0.40 px blur |
| 50% view | Centered crop retaining 50% of the active code area, 0/4 outer corners visible |
| 15% view | Centered crop retaining 15% of the active code area, 0/4 outer corners visible |
| Tilt | 35° pitch and 8° yaw, all 4/4 outer corners visible |
| Blend | Adjacent refreshes mixed in linear radiance with weights 0.65 and 0.35 (α = 0.35) |
| Glare + blur | A saturated white spot with soft bloom covered 12% of the active area, clear of the corners. Defocus increased to σ = 1.8 px |

The crops use the same fraction of each format's active area, so their pixel dimensions vary by modem. The remaining conditions use the full 1920×1080 camera image.

### Verified file goodput

We counted captures through the first SHA-256 match and converted that count to seconds at 30 FPS. Goodput in **KB/s** is the size of the JPEG in decimal KB (1 KB = 1,000 B) divided by those simulated seconds. We measured [decoder time](#frame-decode-latency) separately.

**0.00 KB/s** means the run ended without a verified file. Runs with no decoded frames stopped after 64 captures. The transfer limits were 300 frames for native AirGap, libcimbar and omd, and 450 frames for QR.

| Receiver | Clean | 50% view | 15% view | Tilt | Blend | Glare + blur | Completed |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| AirGap Fast IPS/OLED (C++) | 445.78 | 178.31 | 57.52 | 297.18 | 445.78 | 74.30 | 6 / 6 |
| AirGap Universal (C++) | 356.62 | 162.10 | 52.44 | 254.73 | 445.78 | 74.30 | 6 / 6 |
| AirGap Universal (WASM) | 356.62 | 162.10 | 52.44 | 254.73 | 445.78 | 74.30 | 6 / 6 |
| libcimbar Mode B | 222.89 | 0.00 | 0.00 | 0.00 | 0.00 | 0.00 | 1 / 6 |
| libcimbar Mode 4C | 222.89 | 0.00 | 0.00 | 0.00 | 0.00 | 0.00 | 1 / 6 |
| omd Wide Color | 38.76 | 0.00 | 0.00 | 38.76 | 38.76 | 0.00 | 3 / 6 |
| omd Wide Color Live2 | 37.94 | 0.00 | 0.00 | 37.94 | 37.94 | 0.00 | 3 / 6 |
| QR binary · zxing-cpp | 19.17 | 0.00 | 0.00 | 18.97 | 0.00 | 0.00 | 2 / 6 |
| QR Base64 · zxing-cpp | 7.65 | 0.00 | 0.00 | 7.65 | 0.00 | 0.00 | 2 / 6 |
| QR Base64 · OpenCV | 6.51 | 0.00 | 0.00 | 7.46 | 0.00 | 0.00 | 2 / 6 |

Under glare, the QR readers still decoded **12.2% to 24.2%** of individual frames. Even after 450 captures (15 s), none had enough blocks to reconstruct the JPEG. AirGap discarded damaged tiles and recovered the file from the remaining verified blocks in **24 captures**.

<details>
<summary>Captures, transfer time and frame decode rate for all 60 results</summary>

The top line gives **captures to completion (simulated seconds)**. A dash means the receiver did not finish. The bottom line gives **frames decoded / frames evaluated (percentage)**.

The timing loop continued for at least 64 active frames, resetting receivers after short transfers. A decoded frame contributed data or a decoded unit, which need not be a new fountain block.

| Receiver | Clean | 50% view | 15% view | Tilt | Blend | Glare + blur |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| AirGap Fast IPS/OLED (C++) | 4 (0.1333 s)<br>64/64 (100%) | 10 (0.3333 s)<br>64/64 (100%) | 31 (1.0333 s)<br>64/64 (100%) | 6 (0.2 s)<br>64/64 (100%) | 4 (0.1333 s)<br>64/64 (100%) | 24 (0.8 s)<br>64/64 (100%) |
| AirGap Universal (C++) | 5 (0.1667 s)<br>64/64 (100%) | 11 (0.3667 s)<br>64/64 (100%) | 34 (1.1333 s)<br>64/64 (100%) | 7 (0.2333 s)<br>64/64 (100%) | 4 (0.1333 s)<br>64/64 (100%) | 24 (0.8 s)<br>64/64 (100%) |
| AirGap Universal (WASM) | 5 (0.1667 s)<br>64/64 (100%) | 11 (0.3667 s)<br>64/64 (100%) | 34 (1.1333 s)<br>64/64 (100%) | 7 (0.2333 s)<br>64/64 (100%) | 4 (0.1333 s)<br>64/64 (100%) | 24 (0.8 s)<br>64/64 (100%) |
| libcimbar Mode B | 8 (0.2667 s)<br>64/64 (100%) | —<br>0/64 (0%) | —<br>0/64 (0%) | —<br>0/64 (0%) | —<br>0/64 (0%) | —<br>0/64 (0%) |
| libcimbar Mode 4C | 8 (0.2667 s)<br>64/64 (100%) | —<br>0/64 (0%) | —<br>0/64 (0%) | —<br>0/64 (0%) | —<br>0/64 (0%) | —<br>0/64 (0%) |
| omd Wide Color | 46 (1.5333 s)<br>64/64 (100%) | —<br>0/64 (0%) | —<br>0/64 (0%) | 46 (1.5333 s)<br>64/64 (100%) | 46 (1.5333 s)<br>64/64 (100%) | —<br>0/64 (0%) |
| omd Wide Color Live2 | 47 (1.5667 s)<br>64/64 (100%) | —<br>0/64 (0%) | —<br>0/64 (0%) | 47 (1.5667 s)<br>64/64 (100%) | 47 (1.5667 s)<br>64/64 (100%) | —<br>0/64 (0%) |
| QR binary · zxing-cpp | 93 (3.1 s)<br>93/93 (100%) | —<br>0/64 (0%) | —<br>0/64 (0%) | 94 (3.1333 s)<br>93/94 (98.9%) | —<br>0/64 (0%) | —<br>55/450 (12.2%) |
| QR Base64 · zxing-cpp | 233 (7.7667 s)<br>233/233 (100%) | —<br>0/64 (0%) | —<br>0/64 (0%) | 233 (7.7667 s)<br>233/233 (100%) | —<br>0/64 (0%) | —<br>102/450 (22.7%) |
| QR Base64 · OpenCV | 274 (9.1333 s)<br>233/274 (85.0%) | —<br>0/64 (0%) | —<br>0/64 (0%) | 239 (7.9667 s)<br>233/239 (97.5%) | —<br>0/64 (0%) | —<br>109/450 (24.2%) |

</details>

Both libcimbar modes finished the clean transfer in **8 captures** at **222.89 KB/s**. With its ArUco markers still visible, omd's 2D-OFDM held **38.76 KB/s** in the clean, tilt and blend tests.

AirGap uses [interior bullseyes](../codec_details.md#can-one-bullseye-give-you-an-address) to locate the visible tiles. Its soft inner decoder weighs the confidence of each reading, so Wirehair can use good blocks around an obstruction. In the blend test, [two-exposure Turbo-SIC](../codec_details.md#which-interference-can-we-subtract) subtracted the decoded signal of one refresh to read the other, letting Universal finish in **4 captures** instead of the clean view's **5**.

### Frame decode latency

Each cell gives **p50 / p95 in ms per frame** on one pinned Zen 5 core. *Italics* mark runs without a verified file. A fast rejection can take less time than a successful decode.

| Receiver | Clean | 50% view | 15% view | Tilt | Blend | Glare + blur |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| AirGap Fast IPS/OLED (C++) | 12.54 / 14.51 | 5.39 / 7.16 | 1.55 / 2.96 | 60.78 / 69.14 | 99.56 / 113.38 | 112.30 / 115.14 |
| AirGap Universal (C++) | 12.29 / 14.25 | 5.19 / 7.06 | 1.54 / 2.07 | 58.02 / 65.49 | 84.26 / 95.58 | 99.09 / 101.11 |
| AirGap Universal (WASM) | 26.07 / 33.98 | 11.47 / 20.09 | 3.27 / 15.68 | 204.07 / 232.49 | 287.74 / 323.70 | 349.68 / 358.80 |
| libcimbar Mode B | 10.70 / 10.82 | *0.48 / 0.49* | *0.22 / 0.22* | *1.59 / 1.64* | *10.03 / 10.76* | *1.41 / 1.53* |
| libcimbar Mode 4C | 10.07 / 10.73 | *0.44 / 0.46* | *0.20 / 0.21* | *1.61 / 1.64* | *10.30 / 10.81* | *1.47 / 1.51* |
| omd Wide Color | 32.61 / 33.75 | *12.41 / 13.11* | *3.60 / 3.76* | 27.07 / 28.65 | 30.58 / 32.30 | *21.11 / 22.14* |
| omd Wide Color Live2 | 33.60 / 34.96 | *12.88 / 13.51* | *3.76 / 3.98* | 28.28 / 29.43 | 32.30 / 33.47 | *21.27 / 22.29* |
| QR binary · zxing-cpp | 3.56 / 3.85 | *0.71 / 0.77* | *0.18 / 0.20* | 3.42 / 3.73 | *3.87 / 4.46* | *3.87 / 4.47* |
| QR Base64 · zxing-cpp | 3.41 / 3.71 | *0.52 / 0.57* | *0.13 / 0.16* | 3.17 / 3.43 | *3.77 / 4.28* | *3.48 / 4.03* |
| QR Base64 · OpenCV | 57.96 / 62.44 | *7.16 / 14.65* | *3.21 / 4.59* | 50.41 / 53.41 | *54.05 / 56.72* | *58.38 / 63.76* |

On clean and cropped `1920 × 1080` frames (`Clean`, `50% view`, `15% view`), most visible inner units clear in Stage 1 (`BOBCAT_FLAG_GREEDY_ONLY`), keeping median decode latency within the **33.3 ms** 30 FPS single-thread budget on both C++ (`1.54–12.54 ms`) and WASM (`3.27–26.07 ms`). Under severe full-frame distortion (`35°` tilt, `α = 0.35` two-refresh blend with two-exposure Turbo-SIC, and `12%` glare + `σ = 1.8 px` defocus across nearly 1,000 full-HD codewords), damaged tiles escalate to Stage 2 (`BOBCAT_EFFORT_FAST`, `B = 8` list trellis search) up to the per-frame escalation budget (`58.02–112.30 ms` C++ `p50`, `204.07–349.68 ms` WASM `p50`); in the browser app, the Web Worker single-in-flight handshake processes each frame to completion without queueing stale camera frames, trading capture rate smoothly for higher per-frame block recovery.

The reader matters for QR. On clean frames, `zxing-cpp` took **3.56 ms** for binary and **3.41 ms** for Base64 at the median. OpenCV took **57.96 ms** for the same Base64 format, so its simulated goodput assumes a capture rate this single thread could not sustain.

<details>
<summary>Machine, runtimes and timing boundaries</summary>

- **CPU and OS.** AMD Ryzen Threadripper PRO 9985WX (Zen 5), Linux `6.8.0-155-generic` x86_64. Each run used one quiet pinned physical core (1T), `cv::setNumThreads(1)`, `OMP_NUM_THREADS=1` and `OPENBLAS_NUM_THREADS=1`.
- **Native receivers.** GCC 13.3.0 with `-O3`, C++20 AVX-512BW for AirGap 1.0 and C++17 with OpenCV 4.6.0 for libcimbar.
- **Browser module.** Node.js v24.8.0 with V8 ran the freestanding WASM SIMD128 receiver (`purrfec_airgap_simd128.wasm`, WASI SDK 25 / Clang 19.1.5) on simulated camera frames. These timings exclude phone camera capture and browser rendering.
- **Other receivers.** Python 3.12.11, OpenCV 4.13.0 and NumPy ran omd. The QR readers used `zxing-cpp` or OpenCV's `QRCodeDetector`.
- **Timing.** Each run timed at least 64 active decode attempts in memory. The timed loop excluded optical simulation and disk image I/O.

</details>
