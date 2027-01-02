# AirGap 1.0 · SIMD implementation and camera pipeline

## SIMD architecture and kernel design

AirGap separates the [optical kernels](#2-which-kernels-run) from two coding libraries. The camera path reduces a pyramid to find the grid, samples visible cells and computes integer Haar differences. Those operations use 16-bit lanes for the first three Haar reductions.

Bobcat uses three plans per handle and 32 KiB of reusable decoder scratch. Wirehair combines verified packets in a caller-owned arena. In a browser, [a worker](web/rx_worker.mjs) can run both decoders while the main thread handles the preview.

---

A camera hands you 1080 × 1920 pixels. Most of them might be a desk. Should you start by running an error-correcting decoder on every tile?

**Find the display first.** A search on a smaller image, followed by a few checks at full resolution, can rule out most of the work. Once the receiver finds the display, it can process many of the remaining sums, differences and reliability scores in parallel.

[One tile](#1-work-one-tile-by-hand) · [Dispatch](#2-which-kernels-run) · [Acquisition](#3-how-does-the-receiver-search-a-whole-image) · [Resampling](#4-where-do-the-tile-samples-come-from) · [Inner trellis](#5-how-does-the-inner-trellis-fit-in-l1-cache) · [Memory](#6-where-do-the-buffers-live) · [Browser](#7-what-runs-in-the-browser)

The [codec guide](codec_details.md) explains the signal. This guide follows the implementations in [src/kernels](src/kernels) and the [receiver](src/airgap_continuous.cpp). The [math guide](math.md) gives the equations and assumptions.

## 1. Work one tile by hand

Take four signed samples from a 4 × 4 display region. Each represents one 2 × 2 square. In the fine-detail path the resampler repeats each value across that square in a 64 × 64 tile buffer.

```text
 80  80  16  16           160   32
 80  80  16  16   ───►
 −8  −8   8   8           −16   16
 −8  −8   8   8
```

The first reduction adds each square of four values and shifts right by **one** bit. Four copies of 80 become 160. Keeping that extra bit matters when you compare a scalar result with a vector result.

The second reduction reads the four values on the right. It writes three differences to separate arrays.

```text
dx0 = 160 − 32                  = 128
dx1 = −16 − 16                  = −32
dy  = (160 + 32) − (−16 + 16)   = 192
```

The receiver then forms the [three fine patterns](codec_details.md#1-read-two-signs-by-hand). It adds 4 before an arithmetic shift by three and clips each result to [−127, 127].

| Pattern | Expression | Result |
| --- | --- | ---: |
| Top minus bottom, `W01` | `(dy + 4) >> 3` | 24 |
| Left minus right, `W10` | `(dx0 + dx1 + 4) >> 3` | 12 |
| Checker, `W11` | `(dx0 − dx1 + 4) >> 3` | 20 |

For eight adjacent squares, load their top and bottom rows and put the even columns in one vector and the odd columns in another. Subtract the two vectors and you have eight independent horizontal differences. This is **SIMD**, one instruction operating on multiple data elements.

## 2. Which kernels run?

Run `./build/airgap_cli info` to see which backend your build selects. The default `AIRGAP_BACKEND_AUTO` asks the [dispatcher](src/kernels/airgap_kernels_scalar.cpp) for the first available entry in this table.

| Backend | First reduction, squares at a time | How it separates neighbors | Vector width in bytes |
| --- | ---: | --- | ---: |
| [AVX-512BW](src/kernels/airgap_kernels_avx512.cpp) | 32 | Permute 16-bit elements from two registers | 64 |
| [AVX2](src/kernels/airgap_kernels_avx2.cpp) | 16 | Shuffle bytes, unpack and permute 64-bit groups | 32 |
| [NEON](src/kernels/airgap_kernels_neon.cpp) | 8 | Unzip even and odd lanes with `vuzpq_s16` | 16 |
| [WASM SIMD128](src/kernels/airgap_kernels_wasm_simd128.cpp) | 8 | Select lanes with `wasm_i16x8_shuffle` | 16 |
| [Scalar](src/kernels/airgap_kernels_scalar.cpp) | 1 | Index four samples directly | — |

At initialization the receiver selects [six kernel functions](src/kernels/airgap_kernels.hpp#L34-L42). They convert camera pixels to linear light, downsample the pyramid, resample tiles, compute single and batched Haar transforms, and integrate fine samples. The backends share lattice fitting, rolling-shutter timing and acceptance rules. [Bobcat 2.0.0](https://github.com/catid/bobcat) and [Wirehair](https://github.com/catid/wirehair) select their own kernels.

<details>
<summary>How do I select or check a backend?</summary>

`airgap_available_backends()` returns a mask with bit `1u << backend` set for each available concrete implementation. `airgap_backend_available(b)` tests one choice and also accepts `AUTO`. Use `airgap_backend_name(airgap_active_backend(AIRGAP_BACKEND_AUTO))` to print the default choice.

Asking `airgap_active_backend` about an unavailable or invalid explicit choice returns `AIRGAP_BACKEND_AUTO` as a sentinel. Configuring a known but unavailable backend makes the workspace query and initialization return `AIRGAP_ERR_UNSUPPORTED_BACKEND`.

[CMake](CMakeLists.txt#L126-L198) compiles the baseline and each architecture-specific source separately. Its C++ flags include `-fno-exceptions`, `-fno-rtti` and `-fno-lto`. Disabling link-time optimization keeps the compiler from inlining these kernels into the baseline at link time.

The x86 baseline disables AVX, and the AVX2 object excludes AVX-512F and GFNI. The AVX-512 path checks F, BW and VL at runtime. On AArch64 the target is baseline `armv8-a` NEON, without requiring SVE, dot-product or crypto extensions.

The WASM loader chooses a module before instantiation. The standard SIMD128 kernel object disables relaxed SIMD. The optional [Relaxed SIMD build](scripts/build_wasm.sh) also vectorizes the bullseye scan. The scalar module can load on a runtime without SIMD128 support.

</details>

## 3. How does the receiver search a whole image?

If an earlier capture supplied a usable map, the receiver first tries the predicted hubs. It can convert just the rows around the projected display to linear light and rescale its predictions after a compatible camera resize. A failed fit makes it fill in the remaining rows for a fresh search.

### How do camera pixels become linear light?

`linearize_rgba_q12` handles both RGBA32 and BGRA32 on AVX-512BW, AVX2, NEON and WASM SIMD128. It ignores alpha and maps each color byte through a 256-entry gamma 2.2 lookup table. The result is `(Q(R) + 2 × Q(G) + Q(B) + 2) >> 2`, with white at 4096. Red and blue have equal weights, so swapping their positions leaves the result unchanged.

The [AVX-512BW kernel](src/kernels/airgap_kernels_avx512.cpp#L211-L321) loads the table into **eight ZMM registers** of 32 words each. For 32 indices at a time, four `_mm512_permutex2var_epi16` operations use the low six bits to look up one value in each register pair. Bits 6 and 7 select the pair for each lane. Grayscale pixels need just one lookup per pixel.

AVX2 and WASM SIMD128 check groups of 16 pixels for uniform color or grayscale. The NEON backend uses the [shared 64-bit integer checks](src/kernels/airgap_kernels.hpp#L226-L305) for these cases.

### How does the pyramid shrink?

A cold search builds half-, quarter- and eighth-size images. For each 2 × 2 square, `pyr_downsample_2x_q12` computes `(a + b + c + d + 2) >> 2`. Even four full-scale values give only 16,386 before the shift, so 16-bit lanes suffice.

[AVX2](src/kernels/airgap_kernels_avx2.cpp#L118-L144) and [WASM SIMD128](src/kernels/airgap_kernels_wasm_simd128.cpp#L101-L128) use a vertical-first reduction. They add aligned columns across the two rows, then combine adjacent columns. AVX2 restores column order after a horizontal add. SIMD128 separates even and odd columns with shuffles. Both round once after all four samples and handle leftover columns with a scalar loop.

At 1080 × 1920, the eighth-size plane has just 135 × 240 centers to consider before further filtering. The receiver tries the eighth- and quarter-size planes on each cold search, then spends more work only if it still lacks a fit.

### How can one pass test several ring sizes?

A [bullseye search](src/airgap_continuous.cpp#L992) looks for a dark center, a brighter middle ring and a dark outer ring. The detector approximates the circles with nested squares.

In an integral image, each entry is the sum of the rectangle above and to its left. Four entries give the sum inside any box.

```text
box = bottomRight − topRight − bottomLeft + topLeft
```

The receiver builds integral rows as it scans, keeping 32 rows to cover radii up to 10 pixels. Each scan of a plane shares that pass across all eligible radii. Box sums are cached on demand for the current candidate.

For example, suppose the core mean is 0.98 and the required increase is 0.036. Even a pure white middle ring gives only `1 − 0.98 = 0.02`. Whenever `1 − core < threshold`, the scan can skip the outer boxes.

<details>
<summary>How does the search handle lots of dark spots?</summary>

The scan considers a local minimum in each 2 × 2 neighborhood. Six possible triples of radii feed five groups because the two tests with a one-pixel core share their own group. This keeps isolated dark pixels from filling the space for larger circles.

Each group holds up to 512 raw peaks. When a group fills, the receiver uses `std::nth_element` to keep a smaller set and raise the score threshold for later candidates.

A normal scan keeps up to 128 per group. A low-contrast search keeps up to 48, or 32 above 1,150,000 input pixels. The scan continues across the image.

The receiver sorts the survivors and refines promising centers at full resolution. An unproductive group can stop early. These limits bound refinement work and can discard weak genuine peaks in clutter.

</details>

### Why does the cost vary every three captures?

Starting at 589,824 input pixels (768 × 768), some fallback searches take turns according to the capture count. The table shows the work eligible after the common coarse search fails. Each row stops as soon as the receiver finds a usable lattice.

| Image area | Tried before rotating fallbacks | Three successive fallback choices |
| --- | --- | --- |
| Below 589,824 pixels | Half-size search | All applicable fallbacks can run in the same capture |
| 589,824–1,150,000 | Half-size search | Retry saved candidates, full-size search, low-contrast half- and full-size search |
| Above 1,150,000 | Retry promising quarter-size candidates | Half-size search with a retry, low-contrast quarter-size search, low-contrast half-size search |

This spreads the cost of searching an empty room. A faint display that needs a specific fallback may take up to two extra captures to reach that search. Very small images can also use the [static collar matcher](codec_details.md#can-one-bullseye-give-you-an-address).

### How does a tilted screen change the search?

The receiver checks eight rays through each candidate. When opposite radii and diagonal measurements support an ellipse, the normal contrast checks can accept six good inner transitions and six good outer transitions. Additional checks on the major axis help distinguish an ellipse from a streak.

[Grid assembly](src/airgap_continuous.cpp#L1893) uses a local breadth-first search. It follows one-hub steps up to three positions from the seed along either axis, updating the spacing as it goes. The search can step over gaps in a sparse group and skip repeatedly unsuccessful seeds in periodic clutter.

The projective fit can then complete the grid without assuming a constant pixel pitch from the bottom to the top of a tilted display. [Tilt and acquisition measurements](docs/BENCHMARKS.md) show what this costs and when it works.

## 4. Where do the tile samples come from?

The [visibility test](src/airgap_continuous.cpp#L2656-L2691) checks that the projective denominator is finite, stays away from zero and has the same sign at all four tile corners. It then projects points two display pixels inside the tile. A partial lattice requires an extra two-pixel camera margin. With all 91 hubs indexed, the receiver can use perimeter tiles on an edge-to-edge image.

Project the four tile corners through the homography and the hub displacement grid. Store the resulting camera coordinates with eight fractional bits, so one unit is 1/256 of a camera pixel. Interpolate the coordinates within the tile, then bilinearly sample the four surrounding camera pixels.

Only 56 of the tile's 64 cells carry data. The receiver chooses the sampling work from the estimated tile scale.

| Camera pixels per tile | Bilinear samples per visible tile | What the receiver computes |
| --- | ---: | --- |
| Below 21 | `56 × 4 = 224` | One value at the center of each 4 × 4 quadrant for the coarse shells |
| 21 to below 42.5 | 224 | The same values also feed the `S1` diagonal differences |
| 42.5 or more | `56 × 4 × 4 = 896` | Four 2 × 2 centers per quadrant, quadrant means and the `S2` transform |

The diagnostic `active_resample_grid` reports 16, 32 or 64 for these ranges. It describes the operating range. The initial fine pass samples 896 locations for a 4,096-entry transform buffer. At 60 px/tile or more, [selected noisy close-ups](src/airgap_continuous.cpp#L5052-L5060) can trigger an extra sampling pass.

### How are the fine taps batched?

For each retained quadrant, [`integrate_fine`](src/airgap_video.inl#L291-L370) projects four centers using one set of hub displacements per tile. The AVX-512BW, AVX2, NEON and WASM SIMD128 backends all expose `fine_tap_batch_2x2_q12`. One call sums four bilinear taps at offsets `(±δ, ±δ)` around each center, returning four sums from 16 taps. The WASM entry uses the [shared implementation](src/kernels/airgap_kernels.hpp#L307).

At 4K resolution, subtracting `0.0001` from the last pixel coordinate can leave the same floating-point value. The [Q12 sampler](src/airgap_continuous.cpp#L672-L688), fine taps and [return beacon sampler](src/airgap_common.cpp#L110-L129) cap the integer base indices at `width − 2` and `height − 2` before computing fractional weights. Both rows and both columns of the interpolation footprint stay in bounds.

### Why does WASM have a special resampler?

The common case on a phone often needs just the four quadrant centers. In that path the [SIMD128 resampler](src/kernels/airgap_kernels_wasm_simd128.cpp#L130-L238) keeps one cell's four positions in four 32-bit lanes. It computes and bounds all four coordinates together.

The four addresses may be far apart, so the kernel loads two neighboring 16-bit pixels per lane from each row. A dot product with weights `(256 − fx, fx)` does horizontal interpolation. The vertical step adds 32,768 before shifting right by 16, rounding once after both axes.

It subtracts the local midpoint, scales by the reciprocal contrast and packs four signed bytes in one store. Saturated quadrants become zero. With `S2` active, SIMD128, AVX2 and AVX-512BW use [`resample_simd<true>`](src/kernels/resample_simd.hpp). NEON and scalar use [`resample_tile56_q12_common`](src/kernels/airgap_kernels.hpp).

<details>
<summary>How does glare affect the two sampling paths?</summary>

The cheap path multiplies the number of saturated quadrants by four. The fine path counts individual saturated samples and clears the whole affected quadrant. The tile buffer starts at zero, so skipped cells and erased quadrants produce no detail there.

The receiver discards a tile when this count exceeds 400. It normally tests linear light against 4047 on the Q12 scale. Where the local white reference is already at least 0.972, the cutoff moves above full scale to avoid treating normal white as glare.

</details>

### Where does the transform put the results?

The 6-level 2D Haar wavelet transform (`dpw_tree64_q12`) repeatedly halves the width and height. For each group of four samples, the fine levels save two horizontal differences and a vertical one. The three smallest levels save the sum and difference of the horizontal differences and the same vertical difference.

| Input side | Output side | First detail index | Elements per detail plane | Right shift for the sum |
| ---: | ---: | ---: | ---: | ---: |
| 64 | 32 | 0 | 1024 | 1 |
| 32 | 16 | 3072 | 256 | 1 |
| 16 | 8 | 3840 | 64 | 2 |
| 8 | 4 | 4032 | 16 | 2 |
| 4 | 2 | 4080 | 4 | 2 |
| 2 | 1 | 4092 | 1 | 2 |

The final sum after scaling goes at index 4095. The [fine resampler](src/kernels/airgap_kernels.hpp#L205-L219) caps each normalized magnitude at 2253 and divides by four with rounding before replication. That bounds the input magnitude by 563. Even after the two one-bit shifts, a four-input sum has magnitude at most `4 × 4 × 563 = 9,008`, within signed 16-bit range.

For `S2` the receiver reads the second reduction's three planes at offsets 3072, 3328 and 3584. Each 2 × 2 square was filled with a constant, so the first reduction has no internal patch detail. This is why the [worked example](#1-work-one-tile-by-hand) takes two steps.

The vector kernels handle the first three reductions and share the [small tail](src/kernels/airgap_kernels.hpp#L70-L78). AVX-512BW fills 32 lanes with one, two and then four output rows. AVX2 switches to 128-bit operations for the eight-wide row.

The receiver groups up to four tiles per call. The batch kernels iterate over tiles, with the parallel work taking place inside each tile.

## 5. How does the inner trellis fit in L1 cache?

The 64-byte-aligned [inner workspace](src/airgap_inner_fec.hpp) takes 33,344 bytes, including 32,768 bytes of Bobcat scratch. Each native or browser sender and receiver also reserves three 6,976-byte plan slots outside the image buffers. Initialization checks each size and wire fingerprint before calling `bobcat_fec_plan_init`. The plans remain immutable across frames and receiver resets.

### How does the decoder avoid dividing by the mean 224 times?

[Winsorized L1 calibration](codec_details.md#why-doesnt-one-bright-reflection-set-the-scale) computes a positive integer mean `m` for a 224-sign unit, derives one fixed-point reciprocal multiplier `R`, and scales all 224 magnitudes by shift-and-multiply. Use `b = 15` for a single `S2` observation (`int8_t` accumulators) and `b = 20` for the coarser shells (`int16_t` accumulators).

```text
R         = floor((128 × 2^b) / m)
magnitude = min(448, (abs(score) × R) >> b)
scaled    = restore the original sign
q4        = clamp((scaled × 5) >> 3, −127, 127)
```

With `m = 9` on a coarse shell, the `Q20` multiplier `14,913,080` maps `−4`, `+4` and `+100` to `scaled` values `−56`, `+56` and `+448`, which compress into `Q4` readings `−35`, `+35` and `+127`. Truncating the positive product before restoring the sign gives opposite inputs equal magnitudes and opposite signs. The [calibration loops](src/airgap_inner_fec.hpp#L224-L291) use 64-bit products on the `int16_t` path and 32-bit products on the `S2` `int8_t` path, emitting 224 signed `int8_t` `Q4` readings (`-128` clamped to `-127`).

With multiple `S2` observations, [the receiver](src/airgap_video.inl#L16-L32) multiplies each accumulated score by 5/4, truncates toward zero and compresses magnitudes above 96 toward 127. Each sign then has its own scale independent of the other 223 readings.

### When can the receiver reuse the signs?

The strict check rejects erasures. If the signs describe a valid codeword and the callback accepts it, the receiver packs those signs into `slot.tx_bits`. This path requires 8 KiB of scratch. A successful soft retry can change signs, so the receiver re-encodes the verified message instead.

### How much decoder storage is required?

All three [profiles](math.md#5-how-does-tail-biting-inner-coding-work) select the 32 KiB decoder with `BOBCAT_FLAG_LOW_RAM_32K`. Removing the flag from the soft retry would raise the scratch requirement to 512 KiB. Receiver initialization checks both paths before using the caller’s arena. Scratch excludes the stack and the per-handle plans.

<details>
<summary>What keeps a noisy frame from triggering Stage-2 list search everywhere?</summary>

Stage 1 (`BOBCAT_FLAG_GREEDY_ONLY`) spends no escalation tokens. Stage 2 (`BOBCAT_EFFORT_FAST`) permits up to eight verification calls. It spends **20 tokens** from the shell’s [per-capture pool](src/airgap_continuous.cpp#L4132-L4145) and [refunds 10](src/airgap_continuous.cpp#L4337-L4344) if the first candidate verifies.

| Shell group | Per-capture Stage-2 token pool | Net token cost (1st-candidate hit / deeper list or fail) |
| --- | ---: | ---: |
| `S-1`, `Sfar` and `S0` together | 8,000 | 10 / 20 |
| `S1` | 12,000 with `S2`, otherwise 4,500 (+ up to 4,800 unused coarse tokens) | 10 / 20 |
| `S2` (`≥ 42.5 px/tile` only) | 36,000 | 10 / 20 |

When `S2` is inactive (`< 42.5 px/tile`), up to `4,800` unspent tokens from the coarse pool [roll over into `S1`](src/airgap_continuous.cpp#L4868). Units whose total `L1` accumulator energy falls below `64` (`48` on `S2`) skip both stages immediately.

</details>

## 6. Where do the buffers live?

The C caller supplies a 64-byte-aligned arena for each handle. The size query accounts for the configured maximum camera dimensions and file size. On ILP32 targets, the [pyramid layout](src/airgap_continuous.cpp#L514-L532) uses 64-bit dimensions and checks each byte count against `SIZE_MAX` before converting to `size_t`.

The receiver needs the image pyramid and peak lists during search, then the tile Haar buffers and `InnerFecWorkspace` after finding the lattice. These two uses share an area sized to the **larger** requirement, keeping the total `1080 × 768` (`65,472 B` max file) receiver arena at **4,848,256 bytes** (`4.62 MiB`). The linear image and persistent tracking and fountain state live separately.

<details>
<summary>How much memory does combining several captures cost?</summary>

Each history entry has 12 bytes of bookkeeping, 28 bytes for 224 re-encoded signs and one score per sign. Scores for the four coarser shells use two bytes each. The two words on every `S2` tile use one byte per score.

| History | Words × depth | Bytes per entry | Total |
| --- | ---: | ---: | ---: |
| `S-1`, `Sfar`, `S0` and `S1` | `(3 + 18 + 91 + 195) × 4` | 488 | 599,264 B |
| `S2` | `780 × 2` | 264 | 411,840 B |

That is 1,011,104 bytes for these arrays. [Capture stamps](src/airgap_video.inl#L36-L54) expire undecoded slots after a gap of more than one capture and decoded slots or bootstrap halves after more than eight. The receiver also stores earlier tile samples, bootstrap data and other state. For `S-1` the history follows the four-frame groups.

For `S-1`, `Sfar` and `S0`, the [accumulator](src/airgap_continuous.cpp#L2743-L2762) rounds `16 × weight × observation`. It clips the update to ±8192 and the sum to ±30,000. [`S1`](src/airgap_continuous.cpp#L4913-L4945) uses the same limits but folds the scaling into an integer multiplier with ten fractional bits.

For `S2`, the receiver rounds `6 × min(weight, 180) × observation` and clips the update to ±60 and the sum to ±127. A successful unit leaves packed signs for interference cancellation. See [how the weight depends on the shell](math.md#4-how-do-we-weight-a-noisy-observation).

</details>

The [native build checks](docs/BENCHMARKS.md#7-how-can-i-check-my-build) cover stack reports, object files and exported symbols. The stack limit of 12,288 bytes applies to each function separately. See [measured arena sizes](docs/BENCHMARKS.md) and [how to allocate one](docs/USAGE.md#run-a-c99-round-trip).

## 7. What runs in the browser?

The [build script](scripts/build_wasm.sh) links two standard modules and an optional relaxed SIMD128 module with zero host imports. Each exports linear memory and 25 functions, comprising the 23 C API functions plus `malloc` and `free`. The [JavaScript binding](bindings/wasm/airgap.mjs) uses the latter to manage arenas, frame buffers and temporary results.

| File | Execution path |
| --- | --- |
| `purrfec_airgap_simd128.wasm` | Includes W3C SIMD128 kernels and the scalar implementation |
| `purrfec_airgap_scalar.wasm` | Runs without SIMD128 |
| `purrfec_airgap_relaxed_simd128.wasm` | Optional build for browsers supporting relaxed SIMD128 |

The [loader](web/wasm_loader.mjs) checks `./wasm/`, `../build/wasm/`, `../build_wasm/` and finally the directory containing `app.mjs`. At each location it prefers SIMD128 over scalar. Set `data-relaxed-simd="true"` on the HTML root to try the optional relaxed SIMD128 module first.

After loading a module, the page sends the same module bytes to a Web Worker. The worker has its own WebAssembly instance and receiver.

### Which bytes move between threads?

One 1280 × 720 RGBA frame holds `1280 × 720 × 4 = 3,686,400` bytes. The camera path uses `requestVideoFrameCallback` when available and otherwise deduplicates display ticks using `getVideoPlaybackQuality()` or `video.currentTime`. It keeps one worker request in flight. If the worker is still busy when a new camera frame arrives, the app skips that capture before reading the canvas.

1. The main thread calls `drawImage` with a source rectangle. It transfers a `VideoFrame` snapshot of the canvas to the [receiver worker](web/rx_worker.mjs) when available.
2. The worker copies the pixels into reusable storage. If that path is unavailable or the copy fails, the app transfers the RGBA buffer from `getImageData` instead.
3. The worker calls `pushFrame`. The binding copies the pixels into WASM linear memory, growing its reusable input buffer when necessary, and calls the C receiver.
4. The worker returns statistics, diagnostics and feedback. At completion it also returns the manifest and transfers the copied payload.

The worker lets only one `VideoFrame.copyTo` use its pixel buffer at a time. It drops overlapping frames and discards copies invalidated by an `init`, `reset` or `ensure` message. A `frameDropped` reply for the active camera generation clears the busy flag and marks the next capture as a discontinuity. A `useImageData` reply also switches subsequent captures to RGBA readback.

When a larger receiver is requested during an incomplete transfer with collected blocks, the worker keeps the existing capacity and reports `preserved: true`. A forced resize (`forceReset: true`) can discard that progress and sends `sessionReset` before `ensured`.

The handoff needs no shared memory, but canvas readback and the copy into WASM still cost time. The main thread can take over if the worker fails to start within 15 seconds. If an active worker fails, restart the camera to start a new scan. The in-browser loopback always uses the main thread.

### Why does the camera resolution change?

The [capture path](web/capture.mjs) starts with a 1920-pixel limit on each axis. It can trim the top and bottom of portrait video to preserve horizontal detail. The [controller](web/app.mjs#L795-L826) tracks capture and ingest time separately, giving each new sample 20% weight. Outside an active crop it uses the following rules.

- Return to 1920 when a measured tile spans less than 21 pixels, or on every 18th consecutive capture with no anchors.
- If combined time exceeds 28 ms for eight captures, step down through 1280, 960, 768 and 640. This requires either no anchors or a projected tile size of at least 21 pixels at the next limit.
- If combined time stays below 14 ms for 24 captures, step up one size.

For example, 32.5 pixels per tile at 1920 gives about 21.7 at 1280. A reduction to 1280 is possible, but a further step to 960 would give only 16.25.

<details>
<summary>When does the app crop to the display?</summary>

[`updateNativeDisplayRoi`](web/app.mjs#L1689) uses the projected display corners to propose a region of interest (ROI) in the source video. It needs at least 56 anchors, at most 20 cropped tiles and a visible bounding box of at least 120 × 90 pixels.

The app pads the box by the larger of 72 pixels and 28% of its longer side. It rounds outward to multiples of eight, clips to the video and checks the area.

If the proposed rectangle covers at least 72% of the video, the app keeps the full view. A smaller crop can use a 1344-pixel long-side limit.

To avoid changing the crop at every small movement, the app can keep the current one. The visible box must stay inside it with a 6% margin on each side and the proposed area must be 65–145% of the current area.

Two consecutive results with fewer than four anchors clear the crop. With four or more anchors, the app clears it immediately if more than 40 tiles are cropped. A source-size change also discards it. If two consecutive cropped captures fall below `min(40, floor(0.70 × pre-crop anchors))`, the [guard](web/guidance.mjs#L733) disables cropping for the session.

This optimization changes the source rectangle passed to the canvas. Whether it saves work inside a camera or GPU depends on the browser and device.

</details>

### How do I tell where the time went?

Choose **Copy Diagnostics** during camera reception and look for `cam.grabMs`, which covers the canvas draw and readback. The worker's `cam.wasmMs` times the binding's `pushFrame` call, including its input copy. Neither number measures all the time from sensor exposure to a visible result.

`cam.lockedWasmMs` and `cam.unlockedWasmMs` track separate averages, split at four detected anchors. Check `worker.active`, `worker.fallback`, `worker.error` and `worker.droppedBusyFrames` alongside `cam.roi` and the actual frame dimensions. A fast locked average can coexist with expensive searches between locks.

[Build the browser app](docs/USAGE.md#build-the-browser-app) · [Measurements](docs/BENCHMARKS.md) · [Scalar codec](codec_details.md) · [Mathematical model](math.md) · [AirGap](README.md)
