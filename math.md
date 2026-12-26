# `purrfec-airgap` — Mathematical Overview (`v3.0.0`)

`purrfec-airgap` transfers files across an optical display-to-camera air gap (**zero radio or wired connection**, with pure one-way streaming and an optional two-laptop optical return beacon) by matching its spatial geometry, waveform hierarchy, and soft-decision decoder to the physics of real displays and CMOS cameras.

---

## 1. Why Screen-to-Camera Links Blur, Blend & Crop

When a phone or webcam observes a `60 Hz` display on CMOS scanline row $`y`$ over shutter interval $`[t_y - T_{\mathrm{exp}},\, t_y]`$, each pixel integrates **physical linear photon radiance** across time and space:

```math
I_{\mathrm{cam}}(u, v) = \mathcal{O}_{\mathrm{cam}}\!\left(\left(h_{\mathrm{PSF}} * \mathcal{W}_t\!\left[\frac{1}{T_{\mathrm{exp}}}\int_{t_y - T_{\mathrm{exp}}}^{t_y} L_{\mathrm{disp}}(\tau)\,d\tau\right]\right)(u, v) + L_{\mathrm{veil}}(u, v) + \eta(u, v)\right).
```

Three physical mechanisms break naive animated QR codes:

1. **Temporal exposure averaging & slow LCD smear:** A `16.7 ms` shutter blends adjacent `60 Hz` refreshes $`L_t`$ and $`L_{t+1}`$ with row-dependent rolling-shutter weights $`(w_{\mathrm{main}}(y), w_{\mathrm{alt}}(y), w_{\mathrm{prev}}(y))`$ plus `18 ms` asymmetric `VA-LCD` persistence, turning opposite-sign binary pixels into flat mid-gray ($`0.5(+A) + 0.5(-A) = 0`$).
2. **Optical defocus & `16:1` viewing-distance scaling:** Stepping across a desk or losing autofocus convolves the screen with a 2D low-pass point-spread function $`h_{\mathrm{PSF}}`$, erasing fine cells below a fixed-grid barcode's Nyquist cliff.
3. **Partial-view framing:** Holding a phone close to read fine detail crops off one or all four outer corners of the monitor, blinding corner-dependent perspective trackers.

`purrfec-airgap` solves all three directly in linear photon radiance ($`\gamma = 2.2`$ `Q12` LUT inversion at both transmitter and receiver so physical light superposition and spatial box-averaging commute linearly).

---

## 2. Self-Synchronizing `91`-Bullseye Lattice & `16`-Cell Cross-Collars

To lock onto **any $`\ge 15\%`$ patch of the screen with zero outer corners visible**, `AIRGAP_PRESET_CONTINUOUS` tiles the `1664 x 960` canvas into $`26 \times 15 = 390`$ tiles of $`64 \times 64\text{ px}`$ and places a circular $`32 \times 32\text{ px}`$ concentric bullseye at every $`2 \times 2`$-tile vertex $`(X_u, Y_v) = (64 + 128u,\, 64 + 128v)`$ for $`u \in \{0,\dots,12\}`$, $`v \in \{0,\dots,6\}`$ (**$`13 \times 7 = 91`$ hubs**).

Around each bullseye's $`4 \times 4`$-cell core sits an L-shaped **`16`-cell cross-collar** of $`8 \times 8\text{ px}`$ squares ($`\pm 0.96`$ linear swing), interleaved into two orthogonal `8`-cell sub-collars:

1. **Static Spatial Coordinate Collar (`8` even cells):** Encodes a balanced zero-mean signature $`s_{\mathrm{coord}}(h) \in \{\pm 1\}^8`$ unique to hub $`h = 13v + u`$. From any $`\ge 4`$ visible bullseyes (`2D` BFS over nearest-neighbor lattice vectors across $`4`$ rotations and $`13 \times 7`$ translations), normalized cross-correlation against $`s_{\mathrm{coord}}`$ locks absolute $`(u, v)`$ display coordinates without ever seeing a screen edge, fits a global 8-DOF homography $`H`$ plus inverse-distance-diffused per-hub lens-distortion residuals $`(\Delta u_h, \Delta v_h)`$, and provides a `728`-chip static matched filter ($`Z \ge 8.5\sigma`$) under heavy far-field defocus.
2. **Dynamic `H8` Hadamard Phase & Epoch Collar (`8` odd cells):** On display frame $`q`$, let $`r = q \bmod 8`$ and $`e = \lfloor q / 8 \rfloor \bmod 512`$. Odd collar cell $`k \in \{0,\dots,7\}`$ transmits

```math
b_{h,k}(q) = \sigma_{\mathrm{ep}}(e, h)\,\sigma_{\mathrm{scr}}(h, k)\,H_8(r, k) \in \{\pm 1\},
```

where $`H_8(r, k) = (-1)^{\mathrm{popcnt}(r \mathbin{\&} k)}`$ is the $`8 \times 8`$ Sylvester Hadamard matrix, $`\sigma_{\mathrm{scr}}(h, k)`$ whitens spatial patterns, and $`\sigma_{\mathrm{ep}}(e, h)`$ spreads the `9`-bit epoch across all `91` hubs. Despreading by $`\sigma_{\mathrm{scr}}`$ and applying an `8`-point `FWHT` at each hub yields an `8`-bin temporal impulse response $`P_h[0..7]`$:
- Coherently summing $`\sigma_{\mathrm{ep}}(e, h)\,P_h[r]`$ over visible hubs identifies global $`(e, r)`$ while the `5` non-adjacent `H8` bins give an exact local noise floor $`\hat{\sigma}_h`$.
- Smoothing $`P_h`$ across each hub's $`3 \times 3`$ lattice neighborhood resolves **spatially varying CMOS rolling-shutter tear lines and `VA-LCD` persistence weights** $`(q_{\mathrm{main}}, q_{\mathrm{alt}}, w_{\mathrm{main}}, w_{\mathrm{alt}}, w_{\mathrm{prev}})`$ locally for every tile.
- On tiny $`15\%`$ keyhole crops ($`\le 6`$ visible hubs) where `9`-bit $`\sigma_{\mathrm{ep}}`$ could alias, the first converged inner FEC codeword tests $`e \in \{0,\dots,511\}`$ against its `56`-bit `CRC-32C + pkt_id` whitened tag ($`P_{\mathrm{FA}} \le 512 \cdot 2^{-56} = 2^{-47}`$) to lock the exact epoch on frame `0`.

---

## 3. Five-Shell Zero-Interference Linear-Radiance Wavelet Hierarchy

Inside each $`64 \times 64\text{ px}`$ tile, deleting the $`2 \times 2`$ bullseye corner (`4` cells) and `2` collar arms (`4` cells) leaves exactly **`56` active $`8 \times 8\text{ px}`$ data cells**. In linear radiance $`L \in [-1, +1]`$, five mutually orthogonal 2D Haar/Walsh shells superpose with amplitudes $`(a_{-1}, a_0, a_1, a_2) = (0.12, 0.46, 0.28, 0.14)`$ ($`\sum a = 1.00`$, zero rail clipping!):

| Shell | Spatial Support (`1664 x 960`) | Orthogonal Basis on $`8 \times 8\text{ px}`$ Cell $`c`$ | Active Camera Scale | `TPC` Units / Frame |
| :---: | :--- | :--- | :---: | ---: |
| **`S-1`** | $`32 \times 64\text{ px}`$ half-tiles (`3` bands $`\times 112`$ tiles) | Half-tile `28`-cell DC offset ($`4`$-frame coherent macro-symbol $`q \mathbin{\&} \neg 3`$) | $`\ge 11\text{ px/tile}`$ | `3` (every `4` frames) |
| **`Sfar`** | $`16 \times 16\text{ px}`$ (`18` $`4 \times 4`$-tile quads, $`q \bmod 3 = 0`$) | `4`-cell $`2 \times 2`$ block constant $`\pm a_0`$ (zero-sum neutralized per half-tile) | $`\ge 13\text{ px/tile}`$ | `18` ($`q \bmod 3 = 0`$) |
| **`S0`** | $`8 \times 8\text{ px}`$ cells (`91` $`2 \times 2`$-tile hubs, $`q \bmod 3 \neq 0`$) | Individual $`8 \times 8`$ cell mean $`\pm a_0 - \frac{a_0}{28}\sum_{j \in \mathrm{half}} s_0(j)`$ | $`\ge 16\text{ px/tile}`$ | `91` ($`q \bmod 3 \neq 0`$) |
| **`S1`** | $`4 \times 4\text{ px}`$ quadrants (`195` `2`-tile H/V dominoes) | Zero-mean $`2 \times 2`$ Haar detail $`(+b_1, +b_2, -b_2, -b_1)\,a_1`$ | $`\ge 21\text{ px/tile}`$ | `195` (`1,560 B`) |
| **`S2`** | $`2 \times 4`$ & $`2 \times 2\text{ px}`$ micro-cells (`390` tiles $`\times 2`$) | Even/Odd `Sub-0` ($`W_{01}`$ on even $`q`$, $`W_{10}`$ on odd $`q`$) + `Sub-1` ($`W_{11}`$) | $`\ge 42.5\text{ px/tile}`$ | `780` (`6,240 B`) |

**Exact Zero Cross-Shell Interference:**
1. Within every $`4 \times 4\text{ px}`$ quadrant, `S2` modulates zero-mean $`2 \times 2`$ Walsh differences $`W_{01}, W_{10}, W_{11}`$, integrating to **`0`** over each $`4 \times 4`$ quadrant (`0` leak into `S1`, `S0`, `Sfar`, `S-1`). Notice that `S2 Sub-0` alternates orthogonal spatial axes between even ($`W_{01}`$) and odd ($`W_{10}`$) refreshes, suffering **`0%` inter-frame interference** under `50/50` shutter blending.
2. Within every $`8 \times 8\text{ px}`$ cell, `S1`'s quadrant tuple $`(+b_1, +b_2, -b_2, -b_1)`$ sums to **`0`** (`0` leak into `S0`, `Sfar`, `S-1`), while subtracting the `28`-cell half-tile mean from `S0`/`Sfar` makes their half-tile DC identically **`0`** (`0` leak into `S-1`).
3. At the receiver, `4`-point interior box quadrature over each $`4 \times 4\text{ px}`$ quadrant suppresses boundary blur across all scales, while `dpw_tree64_q12` runs only when $`\text{tile pitch} \ge 42.5\text{ px}`$.

---

## 4. `TPC(16,11,4)^2` Chase-16 SISO, Wiener `MRC` & `Turbo-SIC`

Every inner unit carries `120` bits = `64`-bit payload (`8 B`) + `24`-bit `pkt_id` + `32`-bit `CRC-32C`, whitened by `SplitMix64(seed, frame_seq, shell, unit)` and encoded as a shortened/punctured **$`\mathrm{TPC}(16, 11, 4)^2`$ extended-Hamming product code** (`11 x 11 = 121` data bits -> `16 x 16 = 256` coded bits, puncturing `1` fixed bit and `31` parity-on-parity bits to **`224` transmitted bits**, rate $`120/224 = 0.536`$).

1. **3-Tap Temporal Wiener `MRC`:** For target refresh $`q`$ with self weight $`w_{\mathrm{self}}`$, uncancelled blend/ghost weight $`w_{\mathrm{int}}`$, shell amplitude $`a_s`$, and local noise $`\hat{\sigma}`$, each observation accumulates into persistent per-unit ring buffers with matched Wiener LLR gain

```math
g_{\mathrm{LLR}} = \frac{2\,a_s\,w_{\mathrm{self}}}{\max\!\bigl(10^{-4},\; \hat{\sigma}^2 + (a_s\,w_{\mathrm{int}})^2\bigr)}.
```

2. **SIMD Chase-16 Turbo-SISO & Cross-Shell / Temporal `Turbo-SIC`:** Four half-iterations of `16`-test-pattern Chase SISO over the `2,048`-codeword extended Hamming `(16, 11, 4)` codebook (`AVX-512BW`, `AVX2`, `ARMv8 NEON`, and `WASM SIMD128`) converge in microseconds. Whenever a unit passes `CRC-32C`, its re-encoded `224` BPSK signs are immediately subtracted from:
   - **Cross-shell `Sfar -> S0` straddles:** On `2/3` of all `50/50` frame-pair captures, one refresh is an `Sfar` frame ($`q \bmod 3 = 0`$) and the adjacent refresh is an `S0` frame ($`q \bmod 3 \neq 0`$). Decoding `Sfar` first (+`6 dB` `4`-cell spatial gain) cancels `100%` of the $`q \bmod 3 = 0`$ waveform across all `390` tiles, unlocking all `91` `S0` hubs in a single blended capture.
   - **Intra-frame & backward `prev_frame` ghost/blend `Turbo-SIC`:** Converged `S0` and `S2 Sub-1` units cancel their interference out of both the co-blended partner refresh $`q_{\mathrm{alt}}`$ and the stored previous camera capture, defeating `18 ms` `VA-LCD` smear and asynchronous rolling-shutter blends before feeding verified slices into **`Wirehair V3`**.

---

## 5. Discrete Reflection-Parity Walsh Algebra & Lean 4 Proofs (`11 / 11`)

For the discrete `Safe`, `Balanced`, and `Turbo` `8 x 8` presets (and the formal dyadic parity-Walsh foundations in [`proofs/airgap_bounds/`](proofs/airgap_bounds/README.md)), center reflection $`(R f)(x) = f(7 - x)`$ splits `1D` Sylvester Walsh rows into $`E_8 = \{0,3,5,6\}`$ ($`+1`$) and $`O_8 = \{1,2,4,7\}`$ ($`-1`$), grading $`\mathbb{Z}^{8 \times 8}`$ into four orthogonal subspaces $`V_a`$ ($`a \in \mathbb{F}_2^2`$) that commute with every symmetric defocus PSF $`h(V_a) \subseteq V_a`$ and satisfy $`V_a \cdot V_b \subseteq V_{a \oplus b}`$ (`0` second-order quadratic-gamma crosstalk between $`V_{1,0}`$ and $`V_{0,1}`$). All **11** foundational theorems are verified in **Zero-Mathlib Lean 4** (`0` `sorry`, `0` custom axioms, `4` independent proof kernels):

| ID | Lean 4 Theorem (`AirgapBounds.*`) | Module | Verified Property |
| :-: | :--- | :--- | :--- |
| `01` | `walsh8_reflection_parity_grading` | [`ParityWalsh.lean`](proofs/airgap_bounds/AirgapBounds/ParityWalsh.lean) | $`E_8 / O_8`$ reflection split, 4 orthogonal subspaces $`V_a \subset \mathbb{Z}^{64}`$, and $`\ge 2\text{ px}`$ run-length certificate |
| `02` | `symmetric_psf_preserves_parity_orthogonality` | [`SymmetricPsf.lean`](proofs/airgap_bounds/AirgapBounds/SymmetricPsf.lean) | $`h(V_a) \subseteq V_a`$, $`\langle v_b, h(u_a) \rangle = 0`$ ($`a \neq b`$), and realization for shift-even 2D spatial PSFs |
| `03` | `quadratic_gamma_zero_crosstalk_oe_eo` | [`QuadraticGamma.lean`](proofs/airgap_bounds/AirgapBounds/QuadraticGamma.lean) | $`V_a \cdot V_b \subseteq V_{a \oplus b}`$ and exact `0` crosstalk from unknown $`c_0 + c_1 z + c_2 z^2`$ + PSF $`h`$ on $`V_{1,0} \leftrightarrow V_{0,1}`$ |
| `04` | `three_phase_cyclic_exposure_ghost_separation` | [`CyclicGhost.lean`](proofs/airgap_bounds/AirgapBounds/CyclicGhost.lean) | Orthogonal projection of $`\beta F_{t-1} + (\mathrm{scale} - \alpha - \beta) F_t + \alpha F_{t+1}`$ under $`t \bmod 3`$ cyclic scheduling |
| `05` | `even_envelope_v00_klein_parity_closure` | [`EvenEnvelope.lean`](proofs/airgap_bounds/AirgapBounds/EvenEnvelope.lean) | $`V_{0,0}`$ even-envelope closure ($`\Phi_{\mathrm{lin}}, \Phi_{\mathrm{quad}}`$), `Q12` rail safety, `60 Hz` orthogonality, and child-sign invariance |
| `06` | `astra_concave_split_q12_bounds_and_variance` | [`ConcaveTube.lean`](proofs/airgap_bounds/AirgapBounds/ConcaveTube.lean) | Concave child-mean split $`[0, 4096]`$ rail safety, mean conservation, and Bernoulli variance bound |
| `07` | `gamma_tube_minimum_fine_headroom_floor` | [`ConcaveTube.lean`](proofs/airgap_bounds/AirgapBounds/ConcaveTube.lean) | Arbitrary-depth $`[-\gamma_c, +\gamma_c]`$ tube invariance and $`4096 - \gamma_c \gt 0`$ fine-shell headroom floor |
| `08` | `dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality` | [`DpwTree4095.lean`](proofs/airgap_bounds/AirgapBounds/DpwTree4095.lean) | `2,730` Even + `1,365` Odd = `4,095` orthogonal DoF on $`64 \times 64`$ + exact `0` row-ramp rolling-shutter cross-talk |
| `09` | `klein_parity_header_pair_straddle_invariance` | [`HeaderStraddle.lean`](proofs/airgap_bounds/AirgapBounds/HeaderStraddle.lean) | Positive $`(b_{\mathrm{even}}, b_{\mathrm{odd}})`$ margin across both intra-pair $`(2t, 2t+1)`$ and straddled $`(2t+1, 2t+2)`$ blends |
| `10` | `minimax_lp_weak_duality_q24` | [`MinimaxDuality.lean`](proofs/airgap_bounds/AirgapBounds/MinimaxDuality.lean) | Exact `Q24` finite-simplex bilinear Fubini equality and minimax LP weak-duality certificate $`v \le u`$ |
| `11` | `lcd_ghosting_dfe_and_pwl5_monotonic_inversion` | [`LcdGhostPwl5.lean`](proofs/airgap_bounds/AirgapBounds/LcdGhostPwl5.lean) | `0` $`B_{t-1} \to A_t`$ leak, 2-patch $`2 A c_P`$ pilot isolation, exact 1-tap DFE, and monotone `PWL-5` `[0, 4096]` knot exactness |
