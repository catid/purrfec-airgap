# AirGap 1.0.0 · Optical modem architecture and worked examples

## Architecture and core innovations

AirGap 1.0 is a zero-allocation, zero-`.bss`, `-fno-exceptions -fno-rtti -fno-lto` one-way optical camera-display modem (`AIRGAP_1.0`, `22` C99 exports in [`include/airgap/airgap.h`](include/airgap/airgap.h), `0` heap allocations on the frame path, `≤ 4,248 B` per-function stack frame across native toolchains, bit-exact inner/outer FEC across x86-64, `ARMv8.0-A` NEON, and freestanding zero-import WebAssembly). It maps an arbitrary file (`0 B .. 32 MiB`) onto a continuous `1664 × 960` linear-radiance 2D Haar wavelet stream synchronized solely from interior landmarks, pairs two-stage **[`Bobcat 1.0`](https://github.com/catid/bobcat)** ([Zenodo DOI 10.5281/zenodo.25764168](https://doi.org/10.5281/zenodo.25764168)) soft-decision Zero-Tail inner decoding (`32 KiB` L1 workspace) with 40-bit keyed `SipHash-2-4` verify-then-commit gating, and reconstructs the `SHA-256`-verified payload through **[`Wirehair`](https://github.com/catid/wirehair)** (`WHV3K002`) rateless fountain coding from arbitrary partial crops, inter-refresh camera blends, VA-LCD persistence, and optical defocus.

```mermaid
flowchart LR
    Cam["Camera Frame (sRGB -> Q12 Linear)"] --> Reg["91-Hub Lattice + 728-Chip Defocus + Median-DLT Prune"]
    Reg --> H8["Local 3x3 H8 Collar Timing (w_-1, w_0, w_+1, nu_h)"]
    H8 --> Haar["Adaptive Q12 Tile Resample + 64x64 5-Shell Haar Split"]
    Haar --> MRC["3-Tap Wiener LLR + Temporal MRC + Turbo-SIC"]
    MRC --> BC1["Bobcat 1.0 Stage 1: O(N) Strict Clean Greedy (B=1, 0 Tokens)"]
    BC1 -->|"Residual Errors"| BC2["Winsorized-L1 Q4 + Bobcat 1.0 Stage 2: 32 KiB L1 IDA* (B=8)"]
    BC1 -->|"40-bit SipHash-2-4 OK"| WH["Mod-46 Slice LUT -> Wirehair Fountain + SHA-256"]
    BC2 -->|"40-bit SipHash-2-4 OK"| WH
```

| Subsystem | Mathematical / Algorithmic Mechanism | Memory & Complexity | Primary Source Anchors |
| :--- | :--- | :--- | :--- |
| **1. `26×15` Tile Lattice, `91` `H8` Hubs & Outlier-Pruned Homography** | `1664×960` canvas (`390` `64×64` tiles); `13×7 = 91` interior `32×32` bullseyes (`56` usable `8×8` data cells/tile) with `8` static reference cells + `8` dynamic `H8` Walsh-Hadamard collar cells (`q = 8e + r mod 4096`); multi-scale `Q12` integral-box scan + BFS patch growth (`0/4` outer corners needed); `728`-chip static-collar correlation matcher (`≤ 600×360` heavy defocus); median-relative DLT outlier pruner (`thr = max(2.6, 2.8·med + 0.75)` px) before `13×7` bilinear residual diffusion; Heckbert projective-adjugate partial-crop viewfinder map | Pyramid + peak arena overlaid with steady-state tile/FEC buffers (`4.61 MiB` total RX arena at `1080×768 @ 64 KiB`) | [`build_lattice_tables`](src/airgap_continuous.cpp#L140-L235), [`find_bullseye_candidates`](src/airgap_continuous.cpp#L962-L1290), [`prune_homography_outliers`](src/airgap_continuous.cpp#L1350-L1425), [`assemble_and_index_lattice`](src/airgap_continuous.cpp#L1732-L2215), [`heavy_defocus`](src/airgap_continuous.cpp#L3116-L3430), [`guidance.mjs`](web/guidance.mjs#L13-L90) |
| **2. Local Rolling-Shutter `H8` Timing & 5-Shell Haar Radiance** | Per-hub `3×3` smoothed `H8` correlation estimates 3-tap exposure weights `(w_{-1}, w_0, w_{+1})` and local noise `ν_h` from the 5 non-adjacent Hadamard rows; superposes 5 zero-mean-nested `Q12` linear-light shells (`S-1` 4-frame DC bands, `Sfar`/`S0` `q mod 3` coarse cells, `S1` `≥ 21 px/tile` quadrant diagonals, `S2` `≥ 42.5 px/tile` `2×2` patch modes `D_{q mod 2}` + checkerboard `C`); `UNIVERSAL` alternates `H16`/`B8` on `S2 Sub1` (`28 B/tile`) against `18 ms` VA-LCD tails, `FAST_IPS_OLED` runs dual-`H16` (`32 B/tile`) | `O(91)` collar correlation (`14`-group tracked window or `512`-group cold search with Cauchy–Schwarz coherence `z`); `6`-level `64×64` integer Haar tree (`4,095` zero-mean modes) | [`local_timing`](src/airgap_continuous.cpp#L2423-L2480), [`render_continuous_frame`](src/airgap_continuous.cpp#L2940-L3114), [`airgap_kernels.hpp`](src/kernels/airgap_kernels.hpp#L16-L68) |
| **3. Wiener MRC, Cross-Shell / Temporal Turbo-SIC & Winsorized-L1 `Q4`** | Weights each sample by `2 A w_self / max(10⁻⁴, σ² + (A w_interf)²)` and accumulates across captures (`int16_t` `±30,000` on `S-1..S1`, `int8_t` `±127` on `S2`); subtracts re-encoded 28-byte BPSK signs (`slot.tx_bits`) across overlapping exposures (`Sfar ↔ S0`, `S1` neighbor refreshes, `S2 Sub1` forward & ghost checkerboards); two-pass Winsorized-L1 (`3 × mean_0` cap, `Q20`/`Q15` reciprocal, `⌊5 L'/8⌋` clamp to `[-127, +127]`) prevents glare spikes from compressing `Q4` dynamic range | `999,952 B` persistent multi-frame MRC/SIC ring (`307 × 4 × 484 B` coarse + `780 × 2 × 260 B` `S2`); `O(224)` integer calibration (`0` per-bit divisions) | [`wiener_llr_weight_exact`](src/airgap_continuous.cpp#L2573-L2579), [`prep_bobcat_llr_q4_i16`](src/airgap_inner_fec.hpp#L183-L250), [`turbo_sic`](src/airgap_continuous.cpp#L4565-L4845) |
| **4. Two-Stage `Bobcat 1.0` Zero-Tail Inner FEC & 40-Bit `SipHash-2-4` VTC** | `224`-bit `Bobcat 1.0` (`-DBOBCAT_SLIM_ZT=ON`) Zero-Tail `v = 11` (`2,048`-state, `(04325₈, 06747₈)` with unpunctured weight-9 `g₁`, stride `139 mod 224`) profiles `B8 (224,104, r=6)`, `Boot142 (224,142, r=6)`, `H16 (224,168, r=7)`. **Stage 1:** `O(N)` strict zero-disagreement `BOBCAT_FLAG_GREEDY_ONLY` (`B = 1`, `0` tokens, direct `llr_q4` sign pack into `tx_bits`). **Stage 2:** token-governed (`cost = 20`, `10`-token single-check refund) `BOBCAT_EFFORT_FAST` + `BOBCAT_FLAG_LOW_RAM_32K` (`B = 8`, Griewank `int8_t` half-gap `Cap = 511` + Fano + `64`-syndrome `IDA*`). Callback unwhitens (`"AG1W"`/`"AG1B"`) and checks 40-bit `"AG1M"` `SipHash-2-4` (`P_FA ≤ 2⁻³⁷` per list-8); `q mod 8`-invariant `Boot142` & split `BootFar-A/B` enable zero-epoch-search mid-stream join | Single shared `33,792 B` [`InnerFecWorkspace`](src/airgap_inner_fec.hpp#L172-L180) (`32,768 B` Bobcat L1 arena); per-frame Stage-2 pools `8,000` (`S-1..S0`), `12,000/4,500` (`S1`), `36,000` (`S2`) | [`airgap_inner_fec.hpp`](src/airgap_inner_fec.hpp#L30-L542), [`stage_converged_i16`](src/airgap_continuous.cpp#L4075-L4199), [`stage_converged_s2_224`](src/airgap_continuous.cpp#L4201-L4318) |
| **5. Gap-Free `mod-46` Fountain Schedule, `Wirehair` & Return ACK** | `consteval` `CompactSliceLut` (`mod-2 / mod-23 / mod-46` CRT counting `s2_crt_a46`) maps surviving data units gap-free to 8-byte slice IDs `(fseq21 << 11) + off`, packed into `B ∈ {8..1024}`-byte `Wirehair` (`WHV3K002`) fountain blocks (`K ≤ 32,776`) over `[64 B "AGP1" manifest || payload]` with `262,144`-bit + `4,096`-ring dedup and whole-file `SHA-256` gate; optional dual-bullseye `8×8` differential Manchester return card (`32b` status + `32b` `"AG1BCNRETURNMAC!"` `SipHash-2-4`, 16-way 4-weakest-bit soft Chase) stops TX automatically | `O(1)` slice lookup (`static_assert`-verified across all 32 schedule states); `< 256 B` stack on `airgap_beacon_render` | [`CompactSliceLut`](src/airgap_inner_fec.hpp#L606-L792), [`airgap_sender.cpp`](src/airgap_sender.cpp#L189-L235), [`airgap_receiver.cpp`](src/airgap_receiver.cpp#L187-L260), [`airgap_common.cpp`](src/airgap_common.cpp#L59-L619) |

> [!TIP]
> The sections below walk through the same mechanics step by step with small numerical examples; skip them if the summary above is already clear.

---

Suppose the shutter opens halfway through one image and closes halfway through the next. Can you recover anything from that blend?

**Yes.** One image can put its message in a top-to-bottom difference and the other in a left-to-right difference. AirGap also sends bigger patterns that a camera can read when the fine detail blurs away.

[Work a blend by hand](#1-read-two-signs-by-hand) · [Find the screen](#2-where-on-the-screen-am-i) · [Tell time](#3-which-frames-did-the-camera-see) · [Read the layers](#4-what-survives-as-you-step-back) · [Combine evidence](#5-how-much-should-we-trust-a-sign) · [Correct errors](#6-how-do-224-signs-become-bytes) · [Join late](#7-how-can-you-start-in-the-middle) · [Recover the file](#8-how-does-a-crop-yield-the-whole-file)

## 1. Read two signs by hand

Take a 4 × 4 pixel square from the [sample photo transfer](README.md#quick-start). It contains four 2 × 2 patches. Call their brightnesses `a`, `b`, `c` and `d` in reading order.

```text
a b     a + b − c − d     top minus bottom
c d     a − b + c − d     left minus right
        a − b − c + d     checkerboard
```

Each difference ignores a common background. Adding ten to all four values adds ten twice and subtracts it twice. That lets us look at a tiny detail even though several coarser patterns are underneath it.

Here are the changes in **linear light** for that square, in units of the finest layer's amplitude. We leave out rounding for now.

| Display image | a | b | c | d |
| --- | ---: | ---: | ---: | ---: |
| Frame 0 | +1 | 0 | −1 | 0 |
| Frame 1 | −1 | +1 | 0 | 0 |
| Equal exposure to both | 0 | ½ | −½ | 0 |

AirGap sends the first sign as a top–bottom difference on even frames and a left–right difference on odd frames. Each full-strength difference is twice the sign, so divide by two.

```text
Even sign    (0 + ½ − (−½) − 0) / 2 = +½
Odd sign     (0 − ½ + (−½) − 0) / 2 = −½
Checker      (0 − ½ − (−½) + 0) / 2 =  0
```

Both first signs are readable at half strength. **The checkerboard disappeared.** Both frames use it for a second sign, and here the two signs disagree.

Suppose error correction elsewhere in frame 0 recovers its checker sign as `+1`. Subtracting its contribution from the blend leaves `0 − ½ × (+1) = −½` for frame 1. This is successive interference cancellation, or **SIC**.

<details>
<summary>Where are those four numbers in the Quick Start images?</summary>

With Universal and the supplied JPEG, start at pixel `(124, 20)`, counting from zero at the top left. Read one color channel at that point, two pixels to the right, two down and two along both axes. Each patch is a solid gray.

| PPM | a | b | c | d |
| --- | ---: | ---: | ---: | ---: |
| `frame_00000.ppm` | 149 | 132 | 111 | 132 |
| `frame_00001.ppm` | 111 | 149 | 132 | 132 |

Convert each value `g` to `round(4096 × (g / 255)^2.2)`. The levels 111, 132 and 149 become 657, 963 and 1257. Average the two rows in that space to get `(957, 1110, 810, 963)`.

Divide the three differences by `2 × 1946 × 0.155`, including the default display swing and the fine-layer amplitude. You get roughly `+0.487`, `−0.507` and `0`. Averaging the original bytes would model the wrong part of the camera pipeline.

Tile 1 starts at `(64, 0)`. Within it, `(60, 20)` is in cell column 7, row 2. The [cell order](#how-do-the-layers-fit-in-one-brightness-value) puts that cell at index 29.

Our square is its lower-right quadrant, number 3. That gives position `4 × 29 + 3 = 119` in both of the tile's finest codewords. We'll [follow those bytes](#which-blocks-lit-the-four-patches) back to the JPEG.

</details>

A single sign tells us almost nothing about the file. AirGap sends **224 signs together** as a codeword, also called a unit. The receiver needs to find the unit on the screen, work out when it appeared and estimate how much to trust each sign.

## 2. Where on the screen am I?

Divide the 1664 × 960 display into 26 columns and 15 rows of 64 × 64 **tiles**. In the first 14 rows, every group of two by two tiles meets at a bullseye. That gives 13 × 7 = 91 landmarks, called **hubs**.

| Part | What to look for | What the receiver learns |
| --- | --- | --- |
| Bullseye | Dark center, bright ring and dark rim in a 32 × 32 square | A center and a local scale, even when rotated |
| Static collar | Eight fixed light or dark cells | Where this group of hubs lies, plus local black and white references |
| Dynamic collar | Eight more cells alternating with the fixed cells | Which frames contributed light here |
| Tile | 56 usable 8 × 8 cells out of 64 | Data and repeated descriptions of the transfer |

Here is the center of one group of four tiles. Each character represents an 8 × 8 cell. The lines mark the tile boundaries.

```text
· S T │ S T ·       S   static reference
T B B │ B B S       T   timing signal
S B B │ B B T       B   part of the circular bullseye
──────┼──────       ·   data
T B B │ B B S
S B B │ B B T
· T S │ T S ·
```

Read the collar clockwise from the first `S` on the top edge. Each tile gives up four bullseye cells and four collar cells, leaving `64 − 8 = 56` for data. The bottom row of the display has no hubs, but it keeps the same 56-cell layout.

### Can one bullseye give you an address?

Try hubs 0 and 63, numbered left to right, then top to bottom. Both have the same eight static signs, `− + − + + + + −`. To tell them apart, look at their neighbors.

The receiver first finds nearby centers whose spacing fits a grid. It grows a patch by following local one-hub steps, then scores possible placements and quarter turns against the **whole patch** of static collars. A repeated pattern of circles in the background has to pass this test too.

An ordinary fit needs at least four usable centers with spread in two dimensions. The receiver estimates a projective map from display to camera, rejects poor matches and refines positions at the predicted hubs. It interpolates the remaining offsets on the 13 × 7 grid to follow smooth lens distortion.

<details>
<summary>What changes with tilt, distance or a moving camera?</summary>

At an angle the circles look like ellipses. The center search checks radial transitions in eight directions and allows weak responses on the short axis when the other directions support the shape. Building the patch locally helps when hubs near the top look much closer together than those near the bottom.

For very small inputs, up to 600 × 360, a separate search can match the light and dark collar pattern across as many as `91 × 8 = 728` static cells. This can work after individual rings have blurred together.

Once a map is available, the next capture can refine predicted positions first. Tracking can survive a change of capture size at nearly the same aspect ratio. A failed fit sends the receiver back to searching.

</details>

All four outside corners can be missing. A small sharp crop with several rows of landmarks can work better than a larger strip showing just one row. See the [crop measurements](docs/BENCHMARKS.md) for examples and limits.

## 3. Which frames did the camera see?

The sender numbers its images with a 32-bit counter `t`. The collar repeats every 4096 images. Write `q = t mod 4096 = 8e + r`, where `r` selects one of eight patterns and `e` selects one of 512 groups.

At a hub, subtract the midpoint of the two static reference levels. For this example, divide by their half-difference so a full-strength cell reads ±1. Undo a fixed pattern of sign flips on the eight dynamic cells.

Here are the first two rows of the Hadamard matrix `H8` and what happens if the exposure spans them in group zero.

```text
Row 0       +1  +1  +1  +1  +1  +1  +1  +1
Row 1       +1  −1  +1  −1  +1  −1  +1  −1
75% / 25%   +1  +½  +1  +½  +1  +½  +1  +½
```

Multiply the blend by row 0 and average to get `6/8 = 0.75`. Multiply by row 1 and average to get `2/8 = 0.25`. The other six rows give zero in this ideal example.

In the [receiver's light units](math.md#2-how-do-the-collars-tell-time), a full-strength collar cell has magnitude about 0.96. That scales both row scores by the same factor. Their ratio still gives three parts of frame 0 to one of frame 1.

A group adds a further sign flip that depends on the hub and `e`. The receiver tries group numbers and looks for row scores that agree across hubs. It can distinguish frame 1 from frame 9 even though both use row 1.

### What if the exposure changes halfway down the screen?

A rolling shutter exposes different rows at different times. The receiver smooths the row scores over neighboring hubs and allows the local strongest frame to differ by one from the overall peak. It estimates three weights for the main frame, the stronger adjacent frame and the remaining neighbor.

For each tile, the receiver takes timing from a nearby reliable hub and estimates local reference levels and noise from surrounding collars. A tile too far from good timing, badly saturated or outside the image can be skipped. The camera never needs a shared clock with the display.

<details>
<summary>Why might a 75% / 25% exposure read as 76% / 24%?</summary>

The [local timing estimator](src/airgap_continuous.cpp#L2424) gives the hub itself twice the weight of each of its eight immediate neighbors. Imagine all nine see the same noiseless blend. The signed scores in receiver units are `0.96 × 0.75 = 0.72` and `0.96 × 0.25 = 0.24`.

The receiver estimates noise from the five rows outside the main frame and its two neighbors. It uses a minimum noise estimate of 0.035 and subtracts 45% of that estimate from each neighboring frame's score, stopping at zero. This discourages a small fluctuation from looking like a second exposure.

```text
Main frame          0.72
Stronger neighbor   0.24 − 0.45 × 0.035 = 0.22425
Other neighbor      0
Main fraction       0.72 / (0.72 + 0.22425) ≈ 0.763
```

The reported `estimated_blend_alpha` averages the stronger neighbor's fraction over usable hubs and `estimated_ghost_beta` averages the weaker one's. Either adjacent frame can be the stronger one.

</details>

<details>
<summary>How does tracking recover after a long pause?</summary>

With confirmed timing and at least 16 usable collars, the receiver first tries groups from two behind to twelve ahead. A peak must stand out from unused rows **and** have support across the visible hubs. A few bright outliers can give a large sum with poor agreement.

If the short search fails, the receiver scores all 512 groups. It unwraps the winning 12-bit value against a recent reference and can accept a forward jump of up to 1500 images, or 25 seconds at 60 Hz. A repeated transfer descriptor supplies the full counter.

A jump of 202 images is about 25 groups, outside the short search but comfortably inside the counter check. See the [tracking measurements](docs/BENCHMARKS.md) and [coherence test](math.md).

</details>

## 4. What survives as you step back?

Squint at the four patches in the example and the differences become hard to see, but their **mean** survives. AirGap builds up the picture by adding detail whose mean is zero over its parent region. Reading the picture in reverse gives a sequence of averages and differences, much like a Haar wavelet transform.

The codec calls each scale a **shell**. The sender draws the same schedule at every distance.

Two shells take turns in the coarse cells. If `q` is divisible by three the sender draws `Sfar`, otherwise it draws `S0`. Both `q = 4095` and `q = 0` are far frames at the wrap.

| Shell | How one codeword fits | Units when present | What the camera reads |
| --- | --- | ---: | --- |
| `S-1` | 8 × 14 tiles × 2 signs | 3 | Two broad means per tile, held for four frames |
| `Sfar` | 4 × 4 tiles × 14 signs | 18 | Groups of four usable cells carrying the same sign |
| `S0` | 2 × 2 tiles × 56 signs | 91 | One sign per 8 × 8 cell |
| `S1` | 2 tiles × 56 cells × 2 signs | 195 | Two diagonal differences between 4 × 4 quadrants |
| `S2` | 1 tile × 56 cells × 4 signs per word | 780 | Two separate words per tile from the 2 × 2 patches |

For `S-1` the receiver waits for at least 168 nonzero observations out of 224 before attempting a decode. For `Sfar` the cutoff is 140. Missing signs contribute zero evidence.

Closer in, `S0` needs all four tiles around a hub and `S1` needs both tiles of a pair. The receiver starts trying `S1` at an estimated 21 camera pixels per tile and `S2` at 42.5. These thresholds limit work, while focus, motion and reflections determine how many units pass.

A close crop can lose an entire band of `S-1` yet keep many independent `S2` words. Step back and the opposite can happen. Either way, each accepted data word contributes to the same file.

### How do the layers fit in one brightness value?

Number the usable cells of a tile in the order the encoder visits them, then split them into two groups of 28. Call the broad sign for one group `h`, the coarse sign in one of its cells `s` and the mean of all 28 coarse signs `m`.

```text
Cell level          0.115 × h + 0.400 × (s − m)
Quadrant changes    0.330 × (u, v, −v, −u)
Patch changes       0.155 × (x × direction + y × checker) / 2
```

Here `u` and `v` are two `S1` signs. Subtracting opposite quadrants gives `0.660 × u` or `0.660 × v`.

Averaging all four quadrants recovers the cell level because their changes sum to zero. Averaging all 28 cell levels recovers `0.115 × h`.

The two `S2` signs `x` and `y` come from the first and second words, called `Sub0` and `Sub1`. The direction is `(+,+,−,−)` on even frames and `(+,−,+,−)` on odd frames. The checker is always `(+,−,−,+)`.

With `x = y = +1` on frame 0 you get exactly the first row of our [opening example](#1-read-two-signs-by-hand).

<details>
<summary>How does the sender turn this sum into pixels?</summary>

Clip the signed sum to [−1, 1], scale by 4096 and round to an integer `p`. Use the configured modulation depth to set the swing. With the default depth of 0.40 the swing is 1946.

```text
swing = round(1946 × clamp(depth / 0.40, 0.25, 1))
light = clamp(2048 + floor(p × swing / 4096), 48, 3994)
gray  ≈ round(255 × (light / 4096)^(1 / 2.2))
```

The receiver applies a 2.2 power law to each channel and combines the linear values with weights 1, 2 and 1 for red, green and blue. Alpha is ignored.

Clipping, a panel with a different response curve, a blurred edge or a sampling error can all disturb the cancellation. The receiver estimates reliability before deciding which signs to use.

</details>

<details>
<summary>Which tiles belong to each word?</summary>

Number rows, columns and words from zero. Within a tile, visit 2 × 2 groups of cells in reading order, then cells within each group in reading order. Skipping the eight reserved cells means four successive usable cells near a hub can straddle two groups.

- `S-1` covers rows 0–13 in bands starting at columns 1, 9 and 17. The sender uses the first frame number in the four-frame group throughout.
- `Sfar` uses blocks starting at columns 1, 5, 9, 13, 17, 21 and rows 0, 5, 10. Gaps carry no `Sfar` data.
- `S0` visits the four tiles around a hub in reading order.
- `S1` pairs tiles horizontally on even frames. For eight-byte fountain blocks, odd frames pair vertically through row 13 and horizontally across row 14. Larger blocks use horizontal pairs on every frame.
- `S2` words `2i` and `2i + 1` belong to tile `i = 26 × row + column`. Both use the same quadrant order.

</details>

### Why are there two display settings?

On a slow panel the checker pattern can persist into the next frame, where another sign uses that same pattern. Universal gives that word extra redundancy on alternating data positions. Fast IPS / OLED spends those bits on payload.

| Tile | `Sub0` | `Sub1` | Data in both words |
| --- | --- | --- | ---: |
| Universal, even `i + r` | `H16` | `H16` | 32 B |
| Universal, odd `i + r` | `H16` | `B8` | 24 B |
| Fast IPS / OLED | `H16` | `H16` | 32 B |
| Bootstrap tile, either setting | `Boot142` | `B8` | 8 B |

The last row takes precedence. Universal averages 28 bytes over its two ordinary assignments. A real frame includes bootstrap tiles, so multiplying 28 by 390 will overstate the file data.

## 5. How much should we trust a sign?

A faint positive reading and a clear positive reading both suggest bit zero. A decoder can use the difference in confidence. A **log-likelihood ratio** (LLR) is positive for a likely zero, negative for a likely one and zero when the decoder has no preference.

For a measured difference `y`, the receiver uses a Wiener weight. Let `A` be the amplitude of this measurement, `w` the target exposure fraction, `i` the remaining interfering fraction and `σ` the noise estimate for this shell.

```text
weight = 2 × A × w / max(0.0001, σ² + (A × i)²)
score  = weight × y
```

Try `A = 0.4`, `w = 0.75`, `i = 0.25` and `σ = 0.1`. A reading of 0.2 gives `0.6 / (0.01 + 0.01) × 0.2 = 6`.

If we recover the interfering sign as −1, it contributed −0.1. Removing it leaves 0.3 and the revised score is `0.6 / 0.01 × 0.3 = 18`.

After quantizing these scores, AirGap adds weighted readings for the **same** position in the same word across captures, with saturation. This is maximum-ratio combining (MRC). Two weak views can support each other, or opposing evidence can cancel.

### Which interference can we subtract?

The receiver re-encodes accepted units to recover the signs the sender drew. It can then subtract an estimated contribution where the units overlap in the image or in time.

- A decoded `Sfar` word can help recover `S0` when the shutter spans the change of schedule. The receiver also keeps coarse samples from an earlier view for a second attempt.
- When `S1` keeps the same horizontal pairing for large blocks, a decoded main word can help recover the alternate exposure.
- On `S2`, the two directions separate adjacent `Sub0` signs. A verified checker word can help recover the other frame's `Sub1`, just as in our example.

Unknown terms stay in the noise model where possible. The three-weight model is an approximation. It cannot undo arbitrary motion or a long, nonlinear display response.

### Why doesn't one bright reflection set the scale?

Suppose eight nonzero accumulated scores are `−4, 4, 4, 4, 4, 4, 4, 100`. Dividing everything by the largest magnitude would give a single outlier most of the available range.

AirGap estimates a typical magnitude with a **Winsorized L1 mean**. Winsorizing means limiting extreme values while computing the mean.

1. Average the absolute values, ignoring zeros. Here `128 / 8 = 16`.
2. Cap each magnitude at three times that mean and average again, rounding down. Here `floor((28 + 48) / 8) = 9`.
3. Scale the **original** magnitudes by approximately `128 / 9`, truncate, cap at 448 and restore each sign.

The ordinary readings become ±56 and the outlier becomes 448. Zeros stay zero. The result still distinguishes strong from weak readings without making all the ordinary signs nearly indistinguishable from erasures.

## 6. How do 224 signs become bytes?

AirGap encodes every inner unit with [`Bobcat 1.0`](https://github.com/catid/bobcat), a punctured Zero-Tail convolutional code with an inner cyclic redundancy check (CRC). Each profile packs its payload and 40-bit `SipHash-2-4` tag into `k` message bits and emits **224 coded signs**.

| Profile | Payload before the tag | With the 40-bit tag (`k`) | Inner CRC (`r`) | Trellis steps (`k + r + 11`) | What fits |
| --- | ---: | ---: | ---: | ---: | --- |
| `B8` | 64 bits | 104 bits | 6 bits | 121 | One eight-byte slice or half of a split descriptor with its label |
| `Boot142` | 102 bits | 142 bits | 6 bits | 159 | One complete transfer descriptor |
| `H16` | 128 bits | 168 bits | 7 bits | 186 | Two consecutive eight-byte slices |

The sender appends the low 40 bits of a keyed `SipHash-2-4` tag (`"AG1M"`), then XOR-whitens all `k` bits with a counter stream (`"AG1W"` for data, `"AG1B"` for descriptors). Whitening prevents a file full of zeros or repeated headers from drawing static visual stripes on the display.

### What does the Zero-Tail convolutional encoder do?

Bobcat first appends `r` inner CRC bits (initialized to zero) so the decoder can reject almost all wrong trellis paths before running `SipHash-2-4`. It then feeds the `k + r` bits, followed by **11 zero bits**, through an 11-bit shift register (`2,048` states). The 11 trailing zeros return the register to state zero at the end of the block.

At each step `t`, two tap masks (`04325` and `06747` in octal) XOR subsets of the current bit and the 11 memory bits to emit two parity legs:

```text
Leg 0 (04325_8)   boundary-tapered puncturing drops 2T − 224 outputs
Leg 1 (06747_8)   weight-9 anchor leg, kept on all T steps
```

Keeping all `T` outputs of the weight-9 anchor leg preserves strong local error detection even at `H16`'s rate `168 / 224 = 3/4`. The `224` surviving bits are interleaved across the unit at wire positions `(139 × j) mod 224` (`gcd(139, 224) = 1`) so a localized specular reflection spreads across distant trellis steps instead of erasing consecutive transitions. Bit `0` renders as `+1` and bit `1` renders as `−1`.

### How does the two-stage decoder stay fast on clean frames?

Running a 2,048-state list trellis on all `780` `S2` units of a sharp frame would waste budget on units that already have zero bit errors. AirGap therefore decodes each unit in two stages inside a single `32,768 B` L1-resident scratch buffer:

1. **Stage 1 (`BOBCAT_FLAG_GREEDY_ONLY`, 1 check, 0 escalation tokens):** Quantizes nonzero observations to `±80` in `Q4` and runs Bobcat's `O(N)` strict zero-disagreement shift-register solver. Because leg `1` and unpunctured leg-`0` positions determine the register trajectory directly, a clean unit resolves in a single linear pass with zero trellis memory traffic—and packs its 28-byte re-encoded BPSK signs directly from the `llr_q4` sign bits for Turbo-SIC.
2. **Stage 2 (`BOBCAT_EFFORT_FAST` + `BOBCAT_FLAG_LOW_RAM_32K`, up to 8 checks):** If Stage 1 rejects and the shell's escalation token pool has `20` tokens available (`8,000` for `S-1..S0`, `12,000` or `4,500` for `S1`, `36,000` for `S2`), AirGap calibrates Winsorized-L1 `Q4` LLRs and invokes Bobcat's compact L1 solver. Bobcat probes a sequential Fano (1963) walk on high-reliability blocks, or builds a Griewank-checkpointed `0x80`-biased `int8_t` half-gap detour graph (`Cap = 511`) and enumerates up to **8 inner-CRC-valid candidates** in non-decreasing metric order via `64`-syndrome min-plus Korf `IDA*`. When the first candidate passes `SipHash-2-4` (`verify_calls ≤ 1`), `10` tokens are refunded to the shell pool.

<details>
<summary>What exactly does a successful check establish?</summary>

Inside Bobcat's `verify_cb`, the receiver reverses `"AG1W"` (or `"AG1B"`) whitening and recomputes the 40-bit `"AG1M"` `SipHash-2-4` tag. For data, the tag context binds the payload, its bit length, domain `0x10`, the eight-bit session epoch, the canonical 12-bit frame number, the shell, the unit index and the inner profile (`B8` or `H16`). The canonical frame for `S-1` is the start of its four-frame group.

The four subkeys are derived at compile time from `"AG1PUBKEY2026V1!"`, so **anyone with the codec can generate valid units**. Encrypt confidential files before sending and use a digital signature when sender identity matters.

If each wrong candidate's tag is uniform over 40 bits relative to the expected tag, its match probability is `2^-40`. For **one Stage-2 list of up to eight checks**, the union bound gives at most `8 × 2^-40 = 2^-37`. Count checks from Stage-1 probes, Stage-2 escalations, other timing hypotheses and later captures separately under the [false-accept model](math.md#6-what-is-the-false-accept-bound).

</details>

[Inner framing and slice tables](src/airgap_inner_fec.hpp) · [Two-stage decoding and SIC](src/airgap_continuous.cpp#L4075-L4318)

## 7. How can you start in the middle?

The receiver needs the length and seed to interpret a fountain packet and the full frame number to give it the right address. The sender repeats a small **bootstrap descriptor** at locations that depend only on the last three frame bits. Both display settings put it in the same places.

| Descriptor bits | Width | Meaning |
| --- | ---: | --- |
| 0–25 | 26 | File length plus 64 bytes |
| 26–57 | 32 | Effective fountain seed |
| 58–89 | 32 | Display frame number |
| 90–97 | 8 | Session epoch |
| 98–101 | 4 | `0x5` for Universal or `0x6` for Fast IPS / OLED |

A `Boot142` word carries all 102 bits and their check. Its whitening and tag context use the three known timing bits. The receiver can therefore validate the descriptor before it knows the session epoch or the high bits of the frame number.

For the two coarsest shells the sender splits the descriptor in two. Each half fits a `B8` word with 51 descriptor bits, a 12-bit group label, one bit identifying A or B and the usual 40-bit check. The frame field is rounded down to a multiple of eight so the two halves remain compatible within that group.

`Sfar` sends both halves in one image. `S-1` holds A for four frames, then B for four. The receiver can assemble independently verified halves with matching group labels.

<details>
<summary>Where does the receiver look for a descriptor?</summary>

Use `r = t mod 8` and number units from zero within each shell. For `S2`, use tile number `i`. The following rules also explain why payload capacity varies a little from frame to frame.

| Shell | Bootstrap placement | Remaining positions |
| --- | --- | --- |
| `S-1` | Unit 0 holds A when `r < 4`, otherwise unit 1 holds B | Two `B8` units |
| `Sfar` | `(unit + 5r) mod 18` is 0 for A or 9 for B | Sixteen `B8` units |
| `S0` | `(unit + 3r) mod 13 = 0` | `H16` if `unit + r` is even, else `B8` |
| `S1` | `(unit + 5r) mod 19 = 0` | `H16` |
| `S2` | `(i + 7r) mod 23 = 0` selects `Sub0` | [Display setting and tile parity](#why-are-there-two-display-settings) |

If timing is uncertain, data candidates can also help. The receiver can try the 512 frame groups against one candidate and require a second unit to agree on the shift. It can hold up to 512 early data units while waiting for the descriptor to initialize the fountain.

</details>

The collar's nine-bit group changes every eight images, while the eight-bit session epoch stays fixed for the transfer. A jump between groups can keep the current fountain intact. To start receiving a different file, [reset the receiver](docs/USAGE.md#what-lives-in-each-buffer).

## 8. How does a crop yield the whole file?

Imagine the only tile you could read always held bytes 0–15. You could wait forever for byte 16.

AirGap assigns fresh packet addresses on every new frame. Eventually the same tile carries **repairs** that combine information from across the file.

### What goes into the fountain?

The sender starts with a 64-byte manifest followed by the exact file bytes. All multibyte integers in this manifest are little-endian.

| Byte offsets | Contents |
| --- | --- |
| 0–3 | ASCII `AGP1` |
| 4–7 | Format byte `1`, display profile, session epoch, zero |
| 8–15 | File length, excluding the manifest |
| 16–47 | SHA-256 of the file bytes |
| 48–63 | Sanitized name, at most 15 bytes plus a terminating zero |

Start with eight-byte blocks. Double the block size until the number of source blocks, rounded up, is at most 32,776. A larger block keeps the outer code manageable but needs more pieces to arrive before the decoder can use it.

| File | With manifest | Block size | Source blocks |
| --- | ---: | ---: | ---: |
| Empty | 64 B | 8 B | 8 |
| [Sample JPEG](web/secret-photo.jpg) | 59,501 B | 8 B | 7,438 |
| 256 KiB | 262,208 B | 8 B | 32,776 |
| 256 KiB + 1 B | 262,209 B | 16 B | 16,389 |
| 32 MiB | 33,554,496 B | 1024 B | 32,769 |

[Wirehair](https://github.com/catid/wirehair) is a systematic rateless fountain code. For `K` source blocks, packet numbers 0 through `K − 1` name the originals and higher numbers select repairs. The sender can generate another repair without asking which packets arrived.

<details>
<summary>How can a repair tell us anything about a missing block?</summary>

Suppose two blocks start with bytes `d1` and `52` in hexadecimal. In a toy fountain, one repair might start with their XOR, `d1 ⊕ 52 = 83`.

If you have the first block, you can recover the missing byte with `83 ⊕ d1 = 52`. Repeat at the next byte position.

If both blocks are missing, `83` alone leaves many possibilities. You need another equation that tells you something new. Sending the same equation again adds no information.

Wirehair builds intermediate blocks and combines them into repairs. The seed, message size, block size and packet number let the decoder reproduce the rule for each combination. AirGap can therefore send the contents of the packet without spelling out the equation on the screen.

</details>

### Which blocks lit the four patches?

Each frame `t` reserves **2,048 addresses for eight-byte slices**, starting at `2048 × (t mod 2²¹)`. The [address calculation](src/airgap_inner_fec.hpp#L781-L792) uses 21 bits of the frame number and 11 bits for the offset. The address range repeats after `2^21` frame numbers (2,097,152 frames).

The sender fills a consecutive prefix of the range and leaves the rest unused. `S-1` deliberately reuses the first frame's slice addresses throughout each group of four frames. For example, frames 0 through 3 share the same `S-1` addresses even as the other shells advance.

In Universal frame 0, two slices go to `S-1` and sixteen go to `Sfar`. Of the 195 pairs in `S1`, eleven carry descriptors and the other 184 take two slices each. That puts the first `S2` data word at `2 + 16 + 184 × 2 = 386`.

Tile 0 has a descriptor in `Sub0`, so tile 1 gets that first data word. Here are the actual slices for the [four patches](#1-read-two-signs-by-hand). Each row produces a whole codeword, and the example reads sign 119 of each.

| Frame | Tile 1 word | Slice numbers | First eight bytes, hex |
| --- | --- | --- | --- |
| 0 | `Sub0` | 386–387 | `d1 d4 cb 6e b2 68 19 23` |
| 0 | `Sub1` | 1505 | `52 a1 4d 56 06 6b f0 09` |
| 1 | `Sub0` | 2546–2547 | `c9 64 c1 8c 39 cd ed 60` |
| 1 | `Sub1` | 3290–3291 | `76 5e 0d 60 75 d8 77 b0` |

All four rows are still in the systematic part of this transfer. To check the first row, skip the manifest when looking inside the JPEG. Slice 386 starts at file offset `386 × 8 − 64 = 3024`.

```bash
od -An -tx1 -j 3024 -N 8 web/secret-photo.jpg
```

By frame 4 the slice range starts at `4 × 2048 = 8192`, beyond the last source block, 7,437. The [15% crop experiment](docs/USAGE.md#can-i-recover-the-photo-from-a-crop) starts there. Even the manifest has to come back through repairs.

<details>
<summary>Why are the two words of a tile so far apart?</summary>

Within a frame, skip bootstrap words and assign addresses in this order. Within each group, use increasing unit index.

1. New `S-1` data, once every four frames.
2. `Sfar` data or the `S0` data, with `H16` before `B8`.
3. `S1` data.
4. All `S2 Sub0` data, then `Sub1` data with `H16` before `B8`.

For a block of `B` bytes, divide the slice number by `B / 8`. The quotient is the Wirehair packet number and the remainder is the position inside the packet. For example, with 32-byte blocks, slices 12, 13, 14 and 15 make packet 3.

The receiver can stage 32 partial large packets, indexed by the low five packet-number bits. A collision can evict an incomplete packet, so one missing slice can cost a whole packet. Later repairs give the receiver another chance.

</details>

### When is the transfer complete?

The [receiver](src/airgap_receiver.cpp#L187) filters duplicates and hands complete packets to Wirehair. It remembers every packet number below 262,144.

For numbers 262,144 and up, it remembers the last 4,096 that passed the filter. A very late repeat can therefore appear fresh to the counter.

Reaching `K` packets is necessary, but the repairs may still leave an unknown block undetermined. Keep sending new images until the decoder solves the system.

AirGap checks the reconstructed manifest, length, profile and session epoch, then compares SHA-256 over the recovered file with the digest in the manifest. Only then does it expose the file as complete. The optional [return beacon](docs/USAGE.md#how-can-the-sender-stop-automatically) lets a second camera tell the sender to stop.

<details>
<summary>What does the sender see when the photo arrives?</summary>

The receiver can draw a [return card](src/airgap_common.cpp#L532-L619) with two bullseyes and an 8 × 8 array of bits between them. Each bit is a pair of patches. A brighter left patch means one, a brighter right patch means zero.

Start at the top left and read across each row, least significant bit first. The first four rows form a status word. For the sample JPEG with Universal and the default seed, the word changes from `0x5252a511` while locked and receiving to `0x2daaa531` on completion.

| Bits | Meaning | Completed photo |
| --- | --- | --- |
| 0–3 | Format | `1` |
| 4, 5 | Locked, done | `1, 1` |
| 6–7 | Display profile | `0` for Universal |
| 8–15 | Fixed marker | `0xa5` |
| 16–31 | Short identifier | First two digest bytes `2d aa` |

Before completion the identifier is zero until the fountain starts, then the low 16 bits of the seed. The last four rows hold a 32-bit `SipHash-2-4` check of the status word (`"AG1BCNRETURNMAC!"`). The [reader](src/airgap_common.cpp#L197-L465) can try all 16 assignments to the four least certain bits.

The file receiver checks the full digest. The sender sees only the short identifier, so the return card is a stop signal with limited protection against a mistaken match.

</details>

[AirGap](README.md) · [Using the API](docs/USAGE.md) · [SIMD and hardware acceleration](simd_details.md) · [Equations and bounds](math.md) · [Benchmarks](docs/BENCHMARKS.md)
