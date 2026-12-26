# How AirGap processes a camera frame

A camera hands you 1080 × 1920 pixels. Most of them might be a desk. Should you start by running an error-correcting decoder on every tile?

**Find the display first.** A search on a smaller image, followed by a few checks at full resolution, can rule out most of the work. Once the receiver finds the display, it can process many of the remaining sums, differences and reliability scores in parallel.

[One tile](#1-work-one-tile-by-hand) · [Dispatch](#2-which-kernels-run) · [Acquisition](#3-how-does-the-receiver-search-a-whole-image) · [Resampling](#4-where-do-the-tile-samples-come-from) · [Polar codes](#5-how-does-the-polar-code-fit-in-cache) · [Memory](#6-where-do-the-buffers-live) · [Browser](#7-what-runs-in-the-browser)

The [codec guide](codec_details.md) explains the signal. This guide follows the implementations in [src/kernels](src/kernels) and the [receiver](src/airgap_continuous.cpp). The [math guide](math.md) gives the equations and assumptions.

## 1. Work one tile by hand

Take four signed samples from a 4 × 4 display region. Each represents one 2 × 2 patch. In the fine-detail path the resampler repeats each value across that patch in a 64 × 64 tile buffer.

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

| Backend | First reduction, squares at a time | How it separates neighbors | Polar score pairs per vector |
| --- | ---: | --- | ---: |
| [AVX-512BW](src/kernels/airgap_kernels_avx512.cpp) | 32 | Permute 16-bit elements from two registers | 16 |
| [AVX2](src/kernels/airgap_kernels_avx2.cpp) | 16 | Shuffle bytes, unpack and permute 64-bit groups | 16 |
| [NEON](src/kernels/airgap_kernels_neon.cpp) | 8 | Unzip even and odd lanes with `vuzpq_s16` | 8 |
| [WASM SIMD128](src/kernels/airgap_kernels_wasm_simd128.cpp) | 8 | Select lanes with `wasm_i16x8_shuffle` | 8 |
| [Scalar](src/kernels/airgap_kernels_scalar.cpp) | 1 | Index four samples directly | 1 pair per iteration |

The AVX-512BW tile transform uses 512-bit vectors. The [polar decoder](src/kernels/airgap_v4_polar.hpp) shared by the two x86 builds uses its AVX2 intrinsics for the score updates. Wider vectors don't imply a proportional speedup for a whole frame.

At initialization the receiver saves a [kernel table](src/kernels/airgap_kernels.hpp) for the single-tile and batched transforms, pyramid downsampling, tile resampling and polar decoding. Lattice fitting, scheduling and the acceptance rules remain common. Wirehair selects its own implementation.

<details>
<summary>How do I select or check a backend?</summary>

`airgap_available_backends()` returns a mask with bit `1u << backend` set for each available concrete implementation. `airgap_backend_available(b)` tests one choice and also accepts `AUTO`. Use `airgap_backend_name(airgap_active_backend(AIRGAP_BACKEND_AUTO))` to print the default choice.

Asking `airgap_active_backend` about an unavailable or invalid explicit choice returns `AIRGAP_BACKEND_AUTO` as a sentinel. Configuring a known but unavailable backend makes the workspace query and initialization return `AIRGAP_ERR_UNSUPPORTED_BACKEND`.

[CMake](CMakeLists.txt#L83) compiles the baseline and each architecture-specific source separately. Its C++ flags include `-fno-exceptions`, `-fno-rtti` and `-fno-lto`. Disabling link-time optimization keeps the compiler from inlining these kernels into the baseline at link time.

The x86 baseline disables AVX, and the AVX2 object excludes AVX-512F and GFNI. The AVX-512 path checks F, BW and VL at runtime. On AArch64 the target is baseline `armv8-a` NEON, without requiring SVE, dot-product or crypto extensions.

The WASM loader chooses a module before instantiation. The accelerated module contains a separate SIMD128 kernel object compiled with relaxed SIMD disabled. The scalar module can load on a runtime without SIMD128 support.

</details>

## 3. How does the receiver search a whole image?

If a previous capture supplied a usable map, the receiver first tries the predicted hubs. It can convert just the rows around the projected display to linear light and rescale its predictions after a compatible camera resize. A failed fit makes it fill in the remaining rows for a fresh search.

A cold search builds half-, quarter- and eighth-size images. It works in linear light with 12 fractional bits (Q12), so 4096 represents white.

For four samples the reduction is `(a + b + c + d + 2) >> 2`. Even four full-scale values give only 16,386 before the shift, so 16-bit lanes suffice. The kernels finish incomplete rows with a scalar loop.

At 1080 × 1920, the eighth-size plane has just 135 × 240 centers to consider before further filtering. The receiver tries the eighth- and quarter-size planes on each cold search, then spends more work only if it still lacks a fit.

### How can one pass test several ring sizes?

A [bullseye search](src/airgap_continuous.cpp#L962) looks for a dark center, a brighter middle ring and a dark outer ring. The detector approximates the circles with nested squares.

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

Above 600,000 input pixels, some fallback searches take turns according to the capture count. The table shows the work eligible after the common coarse search fails. Each row stops as soon as the receiver finds a usable lattice.

| Image area | Tried before rotating fallbacks | Three successive fallback choices |
| --- | --- | --- |
| Up to 600,000 pixels | Half-size search | All applicable fallbacks can run in the same capture |
| 600,001–1,150,000 | Half-size search | Retry saved candidates, full-size search, low-contrast half- and full-size search |
| Above 1,150,000 | Retry promising quarter-size candidates | Half-size search with a retry, low-contrast quarter-size search, low-contrast half-size search |

This spreads the cost of searching an empty room. A faint display may need to stay visible for several captures. Very small images can also use the [static collar matcher](codec_details.md#can-one-bullseye-give-you-an-address).

### How does a tilted screen change the search?

The receiver checks eight rays through each candidate. When opposite radii and diagonal measurements support an ellipse, the normal contrast checks can accept six good inner transitions and six good outer transitions. Additional checks on the major axis help distinguish an ellipse from a streak.

[Grid assembly](src/airgap_continuous.cpp#L1649) uses a local breadth-first search. It follows one-hub steps up to three positions from the seed along either axis, updating the spacing as it goes. The search can step over gaps in a sparse group and skip repeatedly unsuccessful seeds in periodic clutter.

The projective fit can then complete the grid without assuming a constant pixel pitch from the bottom to the top of a tilted display. [Tilt and acquisition measurements](docs/BENCHMARKS.md) show what this costs and when it works.

## 4. Where do the tile samples come from?

Project the four tile corners through the homography and the hub displacement grid. Store the resulting camera coordinates with eight fractional bits, so one unit is 1/256 of a camera pixel. Interpolate the coordinates within the tile, then bilinearly sample the four surrounding camera pixels.

Only 56 of the tile's 64 cells carry data. The receiver chooses the sampling work from the estimated tile scale.

| Camera pixels per tile | Bilinear samples per visible tile | What the receiver computes |
| --- | ---: | --- |
| Below 21 | `56 × 4 = 224` | One value at the center of each 4 × 4 quadrant for the coarse shells |
| 21 to below 42.5 | 224 | The same values also feed the `S1` diagonal differences |
| 42.5 or more | `56 × 4 × 4 = 896` | Four patch centers per quadrant, quadrant means and the `S2` transform |

The diagnostic `active_resample_grid` reports 16, 32 or 64 for these ranges. It describes the operating range. There are only 896 independent sample locations even when the transform buffer has 4096 entries.

### Why does WASM have a special resampler?

The common case on a phone often needs just the four quadrant centers. In that path the [SIMD128 resampler](src/kernels/airgap_kernels_wasm_simd128.cpp#L129) keeps one cell's four positions in four 32-bit lanes. It computes and bounds all four coordinates together.

The four addresses may be far apart, so the kernel loads two neighboring 16-bit pixels per lane from each row. A dot product with weights `(256 − fx, fx)` does horizontal interpolation. The vertical step adds 32,768 before shifting right by 16, rounding once after both axes.

It subtracts the local midpoint, scales by the reciprocal contrast and packs four signed bytes in one store. Saturated quadrants become zero. With `S2` active, SIMD128 calls the same [shared resampler](src/kernels/airgap_dpw_common.hpp) as the native backends.

<details>
<summary>How does glare affect the two sampling paths?</summary>

The cheap path multiplies the number of saturated quadrants by four. The fine path counts individual saturated patch samples and clears the whole affected quadrant. The tile buffer starts at zero, so skipped cells and erased quadrants produce no detail there.

The receiver discards a tile when this count exceeds 400. It normally tests linear light against 4047 on the Q12 scale. Where the local white reference is already at least 0.972, the cutoff moves above full scale to avoid treating normal white as glare.

</details>

### Where does the transform put the results?

The DPW transform, `dpw_tree64_q12`, repeatedly halves the width and height. For each group of four samples, the fine levels save two horizontal differences and a vertical one. The three smallest levels save the sum and difference of the horizontal differences and the same vertical difference.

| Input side | Output side | First detail index | Elements per detail plane | Right shift for the sum |
| ---: | ---: | ---: | ---: | ---: |
| 64 | 32 | 0 | 1024 | 1 |
| 32 | 16 | 3072 | 256 | 1 |
| 16 | 8 | 3840 | 64 | 2 |
| 8 | 4 | 4032 | 16 | 2 |
| 4 | 2 | 4080 | 4 | 2 |
| 2 | 1 | 4092 | 1 | 2 |

The final sum after scaling goes at index 4095. The input clamp of ±2044 keeps the intermediates in signed 16-bit range. The largest possible magnitude of a four-input sum after the two one-bit shifts is `4 × 4 × 2044 = 32,704`.

For `S2` the receiver reads the second reduction's three planes at offsets 3072, 3328 and 3584. Each 2 × 2 patch was filled with a constant, so the first reduction has no internal patch detail. This is why the [worked example](#1-work-one-tile-by-hand) takes two steps.

The vector kernels handle the first three reductions and share the [small tail](src/kernels/airgap_dpw_common.hpp#L15). AVX-512BW fills 32 lanes with one, two and then four output rows. AVX2 switches to 128-bit operations for the eight-wide row.

The receiver groups up to four tiles per call. The batch kernels iterate over tiles, with the parallel work taking place inside each tile.

## 5. How does the polar code fit in cache?

The encoder needs a 256-bit binary transform. The decoder needs signed scores and alternative paths through a tree. They benefit from different kinds of parallelism.

### How many bits can one XOR update?

With the inputs packed into four 64-bit words, the first butterfly XORs each odd bit into its even neighbor. In one byte, `0xCA` becomes `0x8F` because `(0xCA >> 1) & 0x55 = 0x45`. The mask makes sure the odd bits themselves stay unchanged.

This is bit-parallel **SWAR**, SIMD within a register. The [`G_256` butterfly](src/kernels/airgap_v4_polar.hpp#L407) uses the same pattern at six distances within each word.

```text
distance       1     2     4     8      16       32
mask repeats   55    33    0f    00ff   0000ffff 00000000ffffffff
```

The last two distances span words. At distance 64, XOR word 1 into 0 and 3 into 2. At distance 128, XOR word 2 into 0 and 3 into 1.

That gives 24 masked shift-and-XOR updates plus four whole-word XORs. The compiler can check the packed transform against a bit-at-a-time example at compile time.

### How does the decoder avoid dividing by the mean 224 times?

[Winsorized L1 calibration](codec_details.md#why-doesnt-one-bright-reflection-set-the-scale) gives a positive integer mean `m` for a word. Compute one fixed-point reciprocal multiplier and reuse it. Use `b = 15` for `S2` and `b = 20` for the other shells.

```text
R         = floor((128 × 2^b) / m)
magnitude = min(448, (abs(score) × R) >> b)
output    = restore the original sign
```

With `m = 9` the Q20 multiplier 14,913,080 maps −4, +4 and +100 to −56, +56 and +448. Truncating the positive product and then restoring the sign guarantees odd symmetry. Shifting a negative product directly can round it the other way.

The [calibration loops](src/kernels/airgap_v4_polar.hpp#L151) use ordinary integer operations. The 16-bit accumulator path widens to a 64-bit product, while the 8-bit `S2` path can use 32 bits. Both hand the decoder 224 signed 16-bit scores.

### Which parts of the tree run in parallel?

The first operation combines scores `a` and `b` into a score for their XOR. The second uses the decoded partial sum `u` from the left child to decide whether to add or subtract `a`.

```text
f(a, b)    = ±min(abs(a), abs(b))       negative if signs differ
g(a, b, u) = clamp(b + (u ? −a : a), −8192, 8192)
```

For `a = 90` and `b = −40`, `f` returns −40. The `g` result is 50 for `u = 0` and −130 for `u = 1`. Pairs within one update are independent, but the right child must wait for the left child's decisions.

The [vector loops](src/kernels/airgap_v4_polar.hpp#L486) use absolute value, minimum, masks and saturated addition. Short remainders use the scalar rules. A compile-time traversal turns each profile into a fixed sequence of updates, combinations and leaf decodes.

| Profile | Information bits | Leaf groups | Traversal operations |
| --- | ---: | ---: | ---: |
| `B8` | 104 | 30 | 116 |
| `Boot142` | 142 | 27 | 104 |
| `H16` | 168 | 24 | 92 |

### What happens when a path splits?

Each `Fast-SSCL` survivor needs its previous scores and decisions. Copying a whole tree on every split would move far more bytes than the actual candidate information. The decoder stores ownership indices and reference counts per tree level.

Two survivors can read the same bank of scores or left partial sums. A writer that finds a shared bank takes a free one for the new values. Right partial sums are local to the path.

The decoder copies the small packed information buffers and updates the indices for the surviving paths.

The [polar workspace](src/kernels/airgap_v4_polar.hpp#L372) occupies **19,536 bytes** including storage for eight paths. That makes it small enough for a typical L1 data cache, although other data competes for that space. The same workspace serves successive words.

<details>
<summary>What keeps a noisy frame from triggering a list search everywhere?</summary>

A frozen leaf has one possible value and a repetition leaf considers all zeros or all ones. A fully populated leaf tries subsets of its three least reliable positions.

A single-parity-check leaf tries parity-compatible subsets of up to three flips among the four least reliable positions. The list orders ties by parent and candidate rank.

The kernel supports list sizes 1, 4 and 8. The [frame decoder](src/airgap_continuous.cpp#L3933) tries one path first and can retry with eight after a failed check. It requires enough reliable scores and limits retries separately for each group.

| Group | Per-capture budget | Cost of an eight-path retry |
| --- | ---: | ---: |
| `S-1`, `Sfar` and `S0` together | 8,000 | 100 |
| `S1` | 12,000 with `S2`, otherwise 4,500 | 100 |
| `S2` | 36,000 | 90 |

For example, `H16` has 168 information bits. On `S1` the receiver needs at least `168 − 24 = 144` calibrated magnitudes of 16 or more to retry, plus a Winsorized mean of at least 6. On `S2` it needs `168 − 8 = 160` magnitudes of 3 or more and a mean of at least 3.

Without `S2`, up to 4,800 unused units from the coarse budget can go to `S1`. These are work limits. They do not measure CPU cycles or set a deadline.

</details>

## 6. Where do the buffers live?

The C caller supplies a 64-byte-aligned arena for each handle. The size query accounts for the configured maximum camera dimensions and file size. The renderer and receiver reuse these arenas without allocating on the heap during the native hot path.

The receiver needs the image pyramid and peak lists during search, then the tile transform and polar workspace after finding the lattice. These two uses share an area sized to the **larger** requirement. The linear image and persistent tracking and fountain state live separately.

<details>
<summary>How much memory does combining several captures cost?</summary>

Each history entry has eight bytes of bookkeeping, 28 bytes for 224 re-encoded signs and one score per sign. Scores for the four coarser shells use two bytes each. The two words on every `S2` tile use one byte per score.

| History | Words × depth | Bytes per entry | Total |
| --- | ---: | ---: | ---: |
| `S-1`, `Sfar`, `S0` and `S1` | `(3 + 18 + 91 + 195) × 4` | 484 | 594,352 B |
| `S2` | `780 × 2` | 260 | 405,600 B |

That is 999,952 bytes for these arrays. The receiver also stores prior tile samples, bootstrap data and other state. For `S-1` the history follows the four-frame groups.

For `S-1`, `Sfar` and `S0`, the [accumulator](src/airgap_continuous.cpp#L2451) rounds `16 × weight × observation`. It clips the update to ±8192 and the sum to ±30,000. [`S1`](src/airgap_continuous.cpp#L4424) uses the same limits but folds the scaling into an integer multiplier with ten fractional bits.

For `S2`, the receiver rounds `6 × min(weight, 180) × observation` and clips the update to ±60 and the sum to ±127. A successful unit leaves packed signs for interference cancellation. See [how the weight depends on the shell](math.md#4-how-do-we-weight-a-noisy-observation).

</details>

The [native audit](tests/audit_airgap.py) checks stack reports, object files and exported symbols. The stack limit of 12,288 bytes applies to each function separately. See [measured arena sizes](docs/BENCHMARKS.md) and [how to allocate one](docs/USAGE.md#run-a-c99-round-trip).

## 7. What runs in the browser?

The [build script](scripts/build_wasm.sh) links two freestanding modules with zero host imports. Each exports linear memory and 24 functions, comprising the 22 C API functions plus `malloc` and `free`. The [JavaScript binding](bindings/wasm/airgap.mjs) uses the latter to manage arenas, frame buffers and temporary results.

| File | Execution path |
| --- | --- |
| `purrfec_airgap_simd128.wasm` | Includes W3C SIMD128 kernels and the scalar implementation |
| `purrfec_airgap_scalar.wasm` | Runs without SIMD128 |

The [app](web/app.mjs#L387) validates a small SIMD probe. At each location it tries SIMD128 first if supported, then scalar. It checks `../build/wasm/`, `../build_wasm/` and finally the directory containing `app.mjs`.

After loading a module, the page asks a Web Worker to load the same URL. The worker has its own WebAssembly instance and receiver.

### Which bytes move between threads?

One 1280 × 720 RGBA frame holds `1280 × 720 × 4 = 3,686,400` bytes. The camera path keeps only one worker request in flight. If the worker is still busy, the app skips that capture before reading the canvas.

1. The main thread calls `drawImage` with a source rectangle, then `getImageData`. It copies the RGBA bytes into a reusable `ArrayBuffer`.
2. `postMessage` transfers ownership of that buffer to the [receiver worker](web/rx_worker.mjs). This handoff avoids copying the pixel array between threads.
3. The worker calls `ingestFrame`. The binding copies the pixels into WASM linear memory, growing its reusable input buffer when necessary, and calls the C receiver.
4. The worker returns the buffer for reuse, along with statistics, diagnostics and feedback. At completion it also returns the manifest and transfers the copied payload.

The handoff needs no shared memory, but canvas readback and the copy into WASM still cost time. If the worker is unavailable, fails or misses its 1500 ms startup timeout, the app can decode on the main thread. The in-browser loopback always uses the main thread.

### Why does the camera resolution change?

The page starts with a target of 1280 pixels on the longer side. The other adaptive limits are 960, 768 and 640. It tracks exponentially smoothed capture and ingest times, giving each new sample 20% weight after initialization.

- Above 28 ms combined for eight frames, it can step down when full resolution is off and either no anchors are detected or tiles still span at least 22 pixels.
- Below 14 ms for 24 frames, it can step up.
- Outside a crop, it can try a 1920-pixel limit after 18 zero-anchor results at a mean ingest time of at most 14 ms, or for a measured tile smaller than 16.5 pixels at up to 16 ms.

To decide when to return from the larger image, it estimates the tile size **at the adaptive limit**. For example, 32.5 pixels per tile at 1920 would give 16.25 at 960. That is still below the return threshold of 24, so the app keeps the larger view.

An ingest average above 20 ms or a zero-anchor capture taking over 22 ms can also end the larger view.

<details>
<summary>When does the app crop to the display?</summary>

[`updateNativeDisplayRoi`](web/app.mjs#L782) uses the projected display corners to propose a region of interest (ROI) in the source video. It needs at least 56 anchors, at most 20 cropped tiles and a visible bounding box of at least 120 × 90 pixels.

The app pads the box by the larger of 72 pixels and 28% of its longer side. It rounds outward to multiples of eight, clips to the video and checks the area.

If the proposed rectangle covers at least 72% of the video, the app keeps the full view. A smaller crop can use a 1344-pixel long-side limit.

To avoid changing the crop at every small movement, the app can keep the current one. The visible box must stay inside it with a 6% margin on each side and the proposed area must be 65–145% of the current area.

Two consecutive results with fewer than four anchors clear the crop. With four or more anchors, the app clears it immediately if more than 40 tiles are cropped. A source-size change also discards it.

This optimization changes the source rectangle passed to the canvas. Whether it saves work inside a camera or GPU depends on the browser and device.

</details>

### How do I tell where the time went?

Choose **Copy Diagnostics** during camera reception and look for `cam.grabMs`, which covers the canvas draw and readback. The worker's `cam.wasmMs` times the binding's `ingestFrame` call, including its input copy. Neither number measures all the time from sensor exposure to a visible result.

`cam.lockedWasmMs` and `cam.unlockedWasmMs` track separate averages, split at four detected anchors. Check `worker.active`, `worker.fallback`, `worker.error` and `worker.droppedBusyFrames` alongside `cam.roi` and the actual frame dimensions. A fast locked average can coexist with expensive searches between locks.

[Build the browser app](docs/USAGE.md#build-the-browser-app) · [Measurements](docs/BENCHMARKS.md) · [Scalar codec](codec_details.md) · [Mathematical model](math.md) · [AirGap](README.md)
