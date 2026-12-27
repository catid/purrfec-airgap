# How fast can AirGap transfer a file?

The [sample photo](../web/secret-photo.jpg) is 59,437 bytes. In one simulated run a 60 FPS camera needed 21 captures of a 60 Hz display to recover it. Work out the rate by hand.

```text
21 captures ÷ 60 captures/s = 0.35 s
59,437 bytes ÷ 0.35 s       = 169,820 bytes/s = 169.82 KB/s
```

That rate counts the file **once**, after the receiver verifies its SHA-256 digest. Display refreshes can repeat information, a capture can mix refreshes and a crop can hide most of the transmitted bits.

[Camera results](#1-what-does-the-camera-see) · [Raw capacity](#2-how-many-bytes-fit-in-a-refresh) · [Channel tests](#3-what-does-the-channel-test-reproduce) · [Tilt and frame jumps](#4-can-the-camera-recover-after-a-pause) · [Latency](#5-what-does-one-frame-cost) · [Memory](#6-how-much-space-does-it-take) · [Run the tests](#7-how-can-i-check-my-build) · [Modem comparison](#comparison-with-open-source-optical-camera-modems)

## 1. What does the camera see?

A tile spans 64 × 64 pixels on the display, and **px/tile** measures its width in camera pixels. Step closer and the camera resolves finer [layers of the signal](../codec_details.md#4-what-survives-as-you-step-back). Keep going and you trade away visible tiles.

![Goodput peaks around 65 camera pixels per tile in the distance sweep. A centered 15% view transfers the photo in 1.80 seconds on Universal.](charts/airgap_graceful_fade.png)

Read the two leftmost points with care. At **12 px/tile** the graph shows a completed **4 KiB** file, and at **16 px/tile** it shows the rate of **partial** JPEG recovery. Only a completed file can pass the final hash check.

Both profiles completed 35 of the 38 simulated conditions. Each recovered the sample photo in all 13 crops with no outer corners visible, including five 15% views. Initial registration still needs enough sharp landmarks spread across rows and columns.

In this sweep, **Hz** counts updates to the displayed pattern and **FPS** counts camera captures. The defaults are 30 Hz and 37.3 FPS on a panel scanning at 60 Hz. For completed files, compute `KB/s = payload bytes × camera FPS / (1,000 × captures through verification)`. Round the final rate to two decimals, keeping the full precision of the simulated time.

At 30 Hz and 37.3 FPS, the 59,437-byte photo took 21 captures on the simulated IPS phone for **105.57 KB/s**. Universal needed 20 captures in the centered 50% view for **110.85 KB/s**. Using the rounded times of 0.563 s and 0.536 s would change both rates.

The right panel shows selected Universal results for the photo. The [in-tree channel test](#3-what-does-the-channel-test-reproduce) exercises a different set of conditions.

### Does the visible percentage predict the rate?

Five views each showed 15% of the screen. Goodput ranged from **20.92 to 44.34 KB/s**. Even at nearly identical scale, Universal needed 67 captures in the centered view and 98 at an angle.

Moving back can help if you are already close enough to resolve the fine detail. If a full screen looks small or soft, try moving closer. Watch how fast the count of accepted blocks grows.

<details>
<summary>All 13 crops, from half the display down to 15%</summary>

Each result gives **KB/s · captures to completion · FEC time in ms**. The visible column gives the fraction left in view. All rows use the 59,437-byte JPEG and passed SHA-256.

| Condition | px/tile | Visible | Universal | Fast IPS / OLED |
| --- | ---: | ---: | ---: | ---: |
| Center | 58.3 | 50% | 110.85 · 20 · 12.6 | 116.68 · 19 · 15.4 |
| Pan, zoom and tilt | 62.5 | 50% | 105.57 · 21 · 9.51 | 105.57 · 21 · 11.2 |
| Off-center | 66.2 | 35% | 92.38 · 24 · 9.24 | 105.57 · 21 · 10.7 |
| Pan, zoom and tilt | 71.9 | 35% | 71.52 · 31 · 7.48 | 79.18 · 28 · 8.82 |
| Center | 74.3 | 25% | 73.90 · 30 · 9.06 | 85.27 · 26 · 7.41 |
| Upper left | 75.2 | 25% | 69.28 · 32 · 7.63 | 79.18 · 28 · 8.51 |
| Right | 72.9 | 25% | 69.28 · 32 · 5.89 | 79.18 · 28 · 6.76 |
| Pan, zoom and tilt | 81.1 | 25% | 55.43 · 40 · 5.49 | 63.34 · 35 · 6.35 |
| Center, 490 × 489 | 98.5 | 15% | 33.09 · 67 · 1.72 | 36.34 · 61 · 2.02 |
| Interior | 98.3 | 15% | 31.67 · 70 · 1.69 | 35.19 · 63 · 1.97 |
| Oblique, 25° | 98.9 | 15% | 22.62 · 98 · 3.48 | 20.92 · 106 · 3.93 |
| Portrait, 378 × 634 | 128.2 | 15% | 41.83 · 53 · 1.15 | 44.34 · 50 · 1.29 |
| Pan, zoom and tilt | 99.8 | 15% | 25.78 · 86 · 3.00 | 28.42 · 78 · 2.85 |

</details>

### What if we hold scale constant?

The [CLI crop experiment](USAGE.md#can-i-recover-the-photo-from-a-crop) discards the first four Universal frames, so the receiver has to recover the photo entirely from repairs. Each test uses the same unscaled images, with 64 pixels per tile. Only the size of the visible rectangle changes.

| Centered view | Area | Anchors on frame 4 | Blocks on frame 4 | Captures to completion |
| --- | ---: | ---: | ---: | ---: |
| 1664 × 960 | 100% | 91 | 1,420 | 6 |
| 832 × 480 | 25% | 23 | 259 | 21 |
| 624 × 384 | 15% | 15 | 176 | 44 |

The native scalar, AVX2 and AVX-512BW receivers and both WebAssembly modules agreed on every count shown and recovered identical bytes. Feeding PPM pixels directly to the decoder isolates the effect of cropping. A real camera also changes the focus, exposure and sampling grid.

Shape matters even at the same scale. A 1,664 × 144 strip also covers 15% of the display. At `y = 376…519` it contains only the hub row of bullseyes. Neither profile locked on that strip in 52 unscaled captures (frames 4 through 55).

### Does Fast IPS / OLED always help?

At 64.5 px/tile, Fast IPS / OLED needed seven captures to Universal's eight. On the 60 Hz display with a 60 FPS phone it needed 22 to Universal's 21. The extra bits on a sharp tile come with less error correction on some transitions.

<details>
<summary>Distance, close views and the small file at long range</summary>

Each result gives **KB/s · captures to completion · FEC time in ms**. These JPEG transfers passed SHA-256.

| Condition | px/tile | Visible | Universal | Fast IPS / OLED |
| --- | ---: | ---: | ---: | ---: |
| Medium distance | 22.0 | 100% | 88.68 · 25 · 3.56 | 88.68 · 25 · 3.70 |
| 1344 × 960 camera, 30 Hz | 45.0 | 100% | 138.56 · 16 · 17.5 | 110.85 · 20 · 16.0 |
| 1080p desktop | 64.5 | 100% | 277.13 · 8 · 14.2 | 316.71 · 7 · 15.7 |
| Close crop | 102.1 | 38% | 39.59 · 56 · 3.90 | 43.47 · 51 · 4.44 |
| Tighter crop | 120.2 | 27% | 22.39 · 99 · 2.08 | 26.39 · 84 · 2.31 |

At 12 px/tile with the whole display visible, a 4 KiB file plus its 64-byte manifest took `(4,096 + 64) / 8 = 520` source blocks. Both profiles recovered all 520 and passed SHA-256. Universal delivered 0.42 KB/s and Fast IPS / OLED delivered 0.43 KB/s.

</details>

<details>
<summary>Phone timing, panel response and a larger file</summary>

Each result gives **KB/s · captures to completion · FEC time in ms**. All transfers passed SHA-256, and only the last row changes the file size.

The run labeled `18FPS` in the log used **18.1 FPS** and **18.1 Hz**. With 17 captures, `59,437 × 18.1 / 17,000` gives **63.28 KB/s**. Exactly 18 FPS would give **62.93 KB/s**.

| Condition | px/tile | Visible | Universal | Fast IPS / OLED |
| --- | ---: | ---: | ---: | ---: |
| 1080 × 952, 18.1 Hz, 18.1 FPS | 30.6 | 100% | 63.28 · 17 · 1.02 | 63.28 · 17 · 0.92 |
| Retina, 30 Hz | 30.6 | 100% | 105.57 · 21 · 1.40 | 105.57 · 21 · 1.29 |
| IPS, 30 Hz | 30.6 | 100% | 105.57 · 21 · 2.30 | 105.57 · 21 · 1.64 |
| PenTile OLED, 30 Hz | 30.6 | 100% | 105.57 · 21 · 1.50 | 105.57 · 21 · 1.48 |
| VA LCD, 18 ms, 30 Hz | 30.6 | 100% | 100.77 · 22 · 3.19 | 100.77 · 22 · 3.16 |
| IPS, 60 Hz, 37.3 FPS | 30.6 | 100% | 92.38 · 24 · 4.90 | 79.18 · 28 · 4.55 |
| VA LCD, 60 Hz, asynchronous | 30.7 | 100% | 43.47 · 51 · 4.71 | 37.58 · 59 · 6.42 |
| IPS, 60 Hz, 60 FPS | 30.6 | 100% | 169.82 · 21 · 3.96 | 162.10 · 22 · 3.68 |
| IPS, 30 Hz, 256 KiB | 30.6 | 100% | 109.86 · 89 · 1.73 | 109.86 · 89 · 1.75 |

</details>

<details>
<summary>Blur, glare, tilt, occlusion, dimming and noise</summary>

Each result gives **KB/s · captures to completion · FEC time in ms**. All these JPEG transfers passed SHA-256. PWM means the screen varies its brightness by switching on and off.

| Condition | px/tile | Visible | Universal | Fast IPS / OLED |
| --- | ---: | ---: | ---: | ---: |
| Defocus, σ = 1.5 px | 30.6 | 100% | 17.19 · 129 · 4.62 | 17.46 · 127 · 4.55 |
| 45° with barrel distortion | 27.8 | 100% | 82.11 · 27 · 4.36 | 82.11 · 27 · 3.65 |
| 15% glare at level 254 | 30.6 | 85% | 71.52 · 31 · 3.11 | 71.52 · 31 · 3.27 |
| 25% glare at level 254 | 30.9 | 75% | 39.59 · 56 · 3.02 | 51.56 · 43 · 2.65 |
| Hand covers 30% | 30.5 | 70% | 82.11 · 27 · 1.86 | 82.11 · 27 · 1.61 |
| OLED PWM, 240 Hz, 30% duty | 30.6 | 100% | 52.79 · 42 · 4.35 | 51.56 · 43 · 4.64 |
| Sensor SNR 10 dB | 30.5 | 100% | 88.68 · 25 · 3.51 | 88.68 · 25 · 3.86 |

</details>

### What if the transfer hasn't finished?

At 16 px/tile Universal collected 7,269 blocks. The photo and manifest require at least `ceil((59,437 + 64) / 8) = 7,438`. Another 169 would reach the source count, and the fountain may still need more independent repairs.

For these **three incomplete transfers**, read each cell as **KB/s of progress · blocks collected · FEC time in ms**. No false accepts were reported. No final digest was available.

| Condition | px/tile | Visible | Universal | Fast IPS / OLED |
| --- | ---: | ---: | ---: | ---: |
| Far, JPEG | 12.0 | 100% | 0.46 · 399 · 2.38 | 0.42 · 370 · 3.12 |
| Distant, JPEG | 16.0 | 100% | 6.77 · 7,269 · 2.48 | 6.81 · 7,315 · 2.50 |
| Defocus, σ = 2.0 px | 30.6 | 100% | 5.46 · 5,496 · 4.13 | 5.22 · 5,254 · 4.65 |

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

A Release run on x86-64 with GCC 13.3.0 passed **all 12 scenarios**. The following counts describe that run. The assertions in the test define success.

<details>
<summary>Scenarios 1–9. Which exposures made it through?</summary>

The first eight use 1920 × 1080 RGB captures. Only case 8 uses Fast IPS / OLED. All nine compare recovered bytes, the manifest digest and the display profile against the sender.

| Case | File | Main impairment | Captures | Decoded units |
| --- | ---: | --- | ---: | ---: |
| 1 | 48 KiB | Two refreshes mixed equally, starting at frame 1 | 30 | 4,736 |
| 2 | 4 KiB | Three refreshes mixed equally | 41 | 583 |
| 3 | 48 KiB | Rolling transition over rows 28% to 72%, 24 px shear | 4 | 4,092 |
| 4 | 48 KiB | 16% previous image, 0.65 refresh per capture | 6 | 3,856 |
| 5 | 24 KiB | Gaussian blur σ = 0.78 camera px, 5% previous image | 4 | 1,958 |
| 6 | 48 KiB | Display gamma 2.4, camera gamma 1.9, equal blend | 7 | 3,793 |
| 7 | 32 KiB | 45° tilt, barrel coefficient −0.26, moving glare | 18 | 2,533 |
| 8 | 96 KiB | Glare and 90 intervening noise images | 97 | 7,274 |
| 9 | 12 KiB | 1280 × 720, `distance_scale = 1.85`, 35% next image | 4 | 894 |

Case 8 begins with two views of the display. The next 45 images contain dark noise and 45 contain full-range noise. All 90 returned `AIRGAP_NEED_MORE` with zero decoded units, then five more views of the display finished the file.

A decoded unit is one checked inner codeword, which in these tests can supply one or two data blocks. Descriptor units and repeated blocks also affect the count. In case 1 the receiver credited 1,849 of the 4,736 units to [interference cancellation](../codec_details.md#which-interference-can-we-subtract).

</details>

<details>
<summary>Scenarios 10 and 11. Can the sender stop, and what survives an interruption?</summary>

| Case | Experiment | Result |
| --- | --- | --- |
| 10 | 48 KiB with a return camera, 640 × 360 return image, 55% scale and σ = 1.15 px blur | 12 forward frames and 12 return images for each profile. Both senders stopped |
| 11A | 48 KiB, 60 Hz VA LCD with exponential 4 ms rise and 18 ms fall, both starting parities | 29 captures each, within the limit of 30 |
| 11B | 64 KiB, six distant views, 30 noise images, four medium views, then close views | 315 blocks after the distant views, 593 after the medium views. Complete at capture 46 |
| 11C | 1,500 grayscale images at 320 × 240, equally split among noise, checkerboards and noisy patterns | All returned `AIRGAP_NEED_MORE`. Zero units accepted |

Case 11C measures whether data got through. The test makes no assertion about how many potential landmarks the detector found.

</details>

### Can the receiver follow an unknown scale?

Each run of case 12 starts a fresh Universal receiver. It knows the camera dimensions and sees pairs of equally weighted refreshes, but has to infer the display scale. All **64 of 64** files matched byte for byte.

| Camera model | Completed | Simulated MB/s |
| --- | ---: | ---: |
| 4° tilt, σ = 0.35 px, 4% ambient light | 16/16 | 0.0019–0.369 |
| Gamma 2.6 and 1.8, 12% ambient light | 16/16 | 0.0013–0.369 |
| Blur σ = 1.15 px, 25% ambient light | 16/16 | 0.0004–0.184 |
| 45° tilt, 4% ambient light | 16/16 | 0.0010–0.197 |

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

In the **portrait reference run**, the camera saw about 32.5 px/tile at 1080 × 1920, with display levels of 81–246 on an eight-bit scale. All captures locked at 25°, 35°, 45° and 50° pitch. At 50° that included the first image, with **10/10** locks, **0.120–0.157 px** root-mean-square reprojection error and **12** rejected units in total.

On a jump to an `S0` refresh, the reference decoder reported 3, 0, 91 and 195 units on `S-1`, `Sfar`, `S0` and `S1` respectively. The tilted 50° view yielded 84 on `S0` and 181 on `S1`. The jump measurements recorded zero or one rejection and a representative 1.31 ms of FEC work.

<details>
<summary>Repeat the offset portrait test and read the acceptance criteria</summary>

The [native test](../tests/airgap_tests.cpp#L693) projects a 28 KiB transfer with 3° yaw, a 118 px horizontal offset and a 98.9% / 1.1% exposure blend. It starts the counter at 4,201 and adds 5, 5, 5 and 202. The fourth capture therefore uses frame 4,418, whose low 12 bits give `q = 322`.

Here are the diagnostics from the GCC run of that test. These counts depend on the crop.

| Pitch | Captures with ≥70 anchors | `S0` units at jump | `S1` units at jump |
| --- | ---: | ---: | ---: |
| 25° | 9/9 | 84 | 180 |
| 35° | 9/9 | 82 | 176 |
| 45° | 9/9 | 79 | 170 |
| 50° | 10/10 | 78 | 167 |

The test requires at least 95% lock, at most 0.60 px RMS error per capture and evidence of at least one cropped tile during the run. At the jump it requires `fseq_delta == 202`, at least 40 `S0` units and at least 80 `S1` units. It allows at most 35 cumulative rejections and 16 captures to recover the exact bytes.

At 45° it also compares status, anchor count and decoded unit count with the scalar receiver. The [JavaScript test](../bindings/wasm/test_node.mjs#L733) exercises the two WebAssembly modules at 42°.

</details>

## 5. What does one frame cost?

[`test_node.mjs`](../bindings/wasm/test_node.mjs#L482) times `ingestFrame` on precomputed RGBA images. The interval includes copying into WebAssembly and reading frame statistics. It excludes the camera, canvas readback, worker messaging and rendering the source image.

These are **reference means** on x86-64, Node.js 24.8.0 with V8 and WASM SIMD128, pinned to one logical CPU with `taskset -c 48`. Machine load, CPU placement and the JavaScript engine affect the result.

| Receiver state | Mean per capture | Three search means | Test limit |
| --- | ---: | --- | ---: |
| Locked, 1080 × 768 | **2.50 ms** | — | 2.60 ms |
| Unlocked, 1080 × 1920 random noise | **4.23 ms** | 5.07, 3.22, 4.40 ms | 6.00 ms |
| Unlocked, 1080 × 1920 dense clutter | **3.92 ms** | 5.17, 2.72, 3.89 ms | 6.00 ms |

During a [cold search](../simd_details.md#why-does-the-cost-vary-every-three-captures) the receiver rotates some work over three captures. Each of the three means and the overall mean must meet the limit. A single slow call can exceed it.

<details>
<summary>How does the test warm up and time the receiver?</summary>

- **Locked.** Two warm-up receivers each take eight images of a 796 × 460 display centered in a 1080 × 768 image. A fresh receiver reads a 40 KiB file from up to 16 captures starting at display frame 65,530.
- **Unlocked.** The test resets the receiver for each of two images, one with random noise and one with a repeating 24 × 24 pattern. It makes six warm-up calls and times 18 calls on that image.

The locked mean excludes the first call and includes the call that completes the file. For the unlocked means, grouping every third call gives six samples per search mean. Every timed unlocked result must have zero anchors and zero decoded units.

Check the Node process exit status. The script prints its rollover result before [testing the 2.60 ms limit](../bindings/wasm/test_node.mjs#L500), so the same run can pass byte recovery and fail the timing check.

The [native CLI](../tools/airgap_cli.cpp#L74) answers another question. `airgap_cli bench` times **both** rendering and ingesting 1664 × 960 RGBA frames in memory. It reports average time per frame after initialization for a 128 KiB file on each profile, with a 64-frame limit.

</details>

On your phone, use **Copy Diagnostics** to compare `cam.grabMs` with `cam.lockedWasmMs` and `cam.unlockedWasmMs`. The app splits these averages at four detected anchors. The 70-anchor criterion above belongs to the tilted portrait test.

## 6. How much space does it take?

For a receiver configured for **1080 × 768 and a 65,472-byte file limit**, the [workspace query](USAGE.md#run-a-c99-round-trip) returns **4,832,000 bytes** (4.61 MiB). The test budget is 4.80 MiB. Allocate on a 64-byte boundary and query again when changing the limits.

This arena excludes the application's input pixels, output copy and runtime overhead. A single tightly packed RGBA frame at that size costs another `1080 × 768 × 4 = 3,317,760` bytes.

### Native library

Both x86-64 shared builds export all 22 [C functions](../src/airgap.map). The audited AirGap objects have zero bytes of mutable `.bss`. Use the [static test build](#7-how-can-i-check-my-build) to check for zero heap allocations on the hot path.

| Release compiler | Largest reported stack frame | Function |
| --- | ---: | --- |
| GCC 13.3.0, `-O3` | 3,952 B | `ingest_continuous_frame` |
| Clang 20.1.8, `-O3` | 4,248 B | `ingest_continuous_frame` |

The audit limits each reported function to 12,288 bytes. Nested calls can use more stack in total.

### WebAssembly

Both freestanding modules have **zero imports**. Each exports 24 functions (the 22 C functions, `malloc` and `free`) plus linear memory. The [loader](../bindings/wasm/airgap.mjs) needs just one of the two.

| Module | Raw size | Brotli quality 11 |
| --- | ---: | ---: |
| `purrfec_airgap_simd128.wasm` | 608,372 B (594.1 KiB) | 148,883 B (145.4 KiB) |
| `purrfec_airgap_scalar.wasm` | 572,638 B (559.2 KiB) | 142,478 B (139.1 KiB) |

These are reference artifacts. The compiler, optional `WASM_OPT` step and compressor can change the exact sizes. Download size says little about how much memory a running receiver needs.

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

[`airgap_tests.cpp`](../tests/airgap_tests.cpp#L895) also exercises eight threads with 100,000 camera inputs and 4,000 return-beacon inputs. None produced a data unit, block, completed file or detected return beacon. A separate check passes each of a million pseudorandom 38-byte arrays to both the data and `Boot142` validators, with zero accepts.

These counts describe the tested inputs. See the [mathematical model](../math.md) for the assumptions behind a 40-bit tag and the effect of testing several candidates.

<details>
<summary>Build and audit both WebAssembly modules</summary>

Set up the [WASI toolchain and Wirehair checkout](USAGE.md#build-the-browser-app). The binary checks need LLVM tools capable of disassembling WebAssembly. The last two commands use Node.js and the TypeScript compiler.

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
| [AirGap](https://github.com/catid/purrfec-airgap/tree/9a6a9470) `9a6a9470` | BSD-3-Clause | 32 MiB (33,554,432 B) | Yes, [WASM SIMD128](../bindings/wasm/airgap.mjs) with zero imports |
| [sz3/libcimbar](https://github.com/sz3/libcimbar/tree/0eee8920) `0eee8920` | MPL-2.0 | 33 MB after zstd compression | No. The web app only encodes. Use Android [cfc](https://github.com/sz3/cfc) or the desktop CLI to receive |
| [Muggy86/omd](https://github.com/Muggy86/omd/tree/d9029cd3) `d9029cd3` | Apache-2.0 | 1 MiB stream (1,048,576 B) | Yes. The project reports ~2 KB/s in standalone TypeScript. Another mode sends frames to a PC over WebSocket |
| [divan/txqr](https://github.com/divan/txqr/tree/d92929c2) `d92929c2` | MIT | Memory-bound, typically under 1 MB in practice | No. The [reference reader](https://github.com/divan/txqr-reader) is a native iOS app |
| Animated QR Fountain | BSD-3-Clause (`qrcode`), Apache-2.0 (`zxing-cpp` and OpenCV) | ~16 MiB with 256 B blocks and Wirehair's 64,000-block limit | Possible with a JS/WASM QR reader. The tests used desktop readers |

| Design | Pattern on the screen | Landmarks needed | Error correction and recovery |
| --- | --- | --- | --- |
| AirGap | 1664×960 canvas with 64×64 Haar tiles | Local matches among 91 interior bullseyes with H8 timing collars. No outer corners needed | Soft-decision `RM-Polar` (`B8`/`H16`, Fast-SSCL), 40-bit `SipHash-2-4` checks, dual-phase Turbo-SIC and Wirehair |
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
| omd Wide Color v2 | 38.76 | 0.00 | 0.00 | 38.76 | 38.76 | 0.00 | 3 / 6 |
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
| omd Wide Color v2 | 46 (1.5333 s)<br>64/64 (100%) | —<br>0/64 (0%) | —<br>0/64 (0%) | 46 (1.5333 s)<br>64/64 (100%) | 46 (1.5333 s)<br>64/64 (100%) | —<br>0/64 (0%) |
| omd Wide Color Live2 | 47 (1.5667 s)<br>64/64 (100%) | —<br>0/64 (0%) | —<br>0/64 (0%) | 47 (1.5667 s)<br>64/64 (100%) | 47 (1.5667 s)<br>64/64 (100%) | —<br>0/64 (0%) |
| QR binary · zxing-cpp | 93 (3.1 s)<br>93/93 (100%) | —<br>0/64 (0%) | —<br>0/64 (0%) | 94 (3.1333 s)<br>93/94 (98.9%) | —<br>0/64 (0%) | —<br>55/450 (12.2%) |
| QR Base64 · zxing-cpp | 233 (7.7667 s)<br>233/233 (100%) | —<br>0/64 (0%) | —<br>0/64 (0%) | 233 (7.7667 s)<br>233/233 (100%) | —<br>0/64 (0%) | —<br>102/450 (22.7%) |
| QR Base64 · OpenCV | 274 (9.1333 s)<br>233/274 (85.0%) | —<br>0/64 (0%) | —<br>0/64 (0%) | 239 (7.9667 s)<br>233/239 (97.5%) | —<br>0/64 (0%) | —<br>109/450 (24.2%) |

</details>

Both libcimbar modes finished the clean transfer in **8 captures** at **222.89 KB/s**. With its ArUco markers still visible, omd's 2D-OFDM held **38.76 KB/s** in the clean, tilt and blend tests with Wide Color v2.

AirGap uses [interior bullseyes](../codec_details.md#can-one-bullseye-give-you-an-address) to locate the visible tiles. Its soft inner decoder weighs the confidence of each reading, so Wirehair can use good blocks around an obstruction. In the blend test, [dual-phase Turbo-SIC](../codec_details.md#which-interference-can-we-subtract) subtracted the decoded signal of one refresh to read the other, letting Universal finish in **4 captures** instead of the clean view's **5**.

### Frame decode latency

Each cell gives **p50 / p95 in ms per frame** on one pinned Zen 5 core. *Italics* mark runs without a verified file. A fast rejection can take less time than a successful decode.

| Receiver | Clean | 50% view | 15% view | Tilt | Blend | Glare + blur |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| AirGap Fast IPS/OLED (C++) | 7.76 / 9.88 | 3.05 / 5.24 | 0.97 / 2.37 | 16.45 / 19.57 | 21.36 / 23.95 | 19.28 / 19.93 |
| AirGap Universal (C++) | 7.47 / 9.59 | 2.98 / 5.14 | 0.94 / 1.02 | 16.31 / 18.89 | 20.49 / 24.12 | 19.36 / 20.52 |
| AirGap Universal (WASM) | 9.54 / 21.70 | 4.05 / 14.10 | 1.25 / 9.21 | 20.10 / 30.21 | 25.56 / 34.33 | 22.24 / 31.53 |
| libcimbar Mode B | 10.70 / 10.82 | *0.48 / 0.49* | *0.22 / 0.22* | *1.59 / 1.64* | *10.03 / 10.76* | *1.41 / 1.53* |
| libcimbar Mode 4C | 10.07 / 10.73 | *0.44 / 0.46* | *0.20 / 0.21* | *1.61 / 1.64* | *10.30 / 10.81* | *1.47 / 1.51* |
| omd Wide Color v2 | 32.61 / 33.75 | *12.41 / 13.11* | *3.60 / 3.76* | 27.07 / 28.65 | 30.58 / 32.30 | *21.11 / 22.14* |
| omd Wide Color Live2 | 33.60 / 34.96 | *12.88 / 13.51* | *3.76 / 3.98* | 28.28 / 29.43 | 32.30 / 33.47 | *21.27 / 22.29* |
| QR binary · zxing-cpp | 3.56 / 3.85 | *0.71 / 0.77* | *0.18 / 0.20* | 3.42 / 3.73 | *3.87 / 4.46* | *3.87 / 4.47* |
| QR Base64 · zxing-cpp | 3.41 / 3.71 | *0.52 / 0.57* | *0.13 / 0.16* | 3.17 / 3.43 | *3.77 / 4.28* | *3.48 / 4.03* |
| QR Base64 · OpenCV | 57.96 / 62.44 | *7.16 / 14.65* | *3.21 / 4.59* | 50.41 / 53.41 | *54.05 / 56.72* | *58.38 / 63.76* |

At 30 FPS the single-thread budget is **33.3 ms/frame**. AirGap's WASM receiver met that budget at the median in every condition, but its blend p95 reached **34.33 ms**.

The reader matters for QR. On clean frames, `zxing-cpp` took **3.56 ms** for binary and **3.41 ms** for Base64 at the median. OpenCV took **57.96 ms** for the same Base64 format, so its simulated goodput assumes a capture rate this single thread could not sustain.

<details>
<summary>Machine, runtimes and timing boundaries</summary>

- **CPU and OS.** AMD Ryzen Threadripper PRO 9985WX (Zen 5), Linux `6.8.0-155-generic` x86_64. Each run used `taskset -c 16` (1T), `cv::setNumThreads(1)`, `OMP_NUM_THREADS=1` and `OPENBLAS_NUM_THREADS=1`.
- **Native receivers.** GCC 13.3.0 with `-O3`, C++20 AVX-512BW for AirGap and C++17 with OpenCV 4.6.0 for libcimbar.
- **Browser module.** Node.js v22.18.0 with V8 ran the freestanding WASM SIMD128 receiver on simulated camera frames. These timings exclude phone camera capture and browser rendering.
- **Other receivers.** Python 3.12.11, OpenCV 4.13.0 and NumPy ran omd. The QR readers used `zxing-cpp` or OpenCV's `QRCodeDetector`.
- **Timing.** Each run timed at least 64 active decode attempts in memory. The timed loop excluded optical simulation and disk image I/O.

</details>
