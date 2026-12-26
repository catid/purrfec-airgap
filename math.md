# `purrfec-airgap` (`AIRGAP_4.0`) — Mathematical Architecture & Channel Theory

`purrfec-airgap` transmits files of arbitrary size ($`0\text{ B}`$ to $`32\text{ MiB}`$) across a one-way or duplex optical display-to-camera channel without external synchronization, outer corner visibility, or display/camera gamma calibration. This document summarizes the physical channel model, the `91`-bullseye + `5`-shell linear-radiance wavelet modulation, the tail-shortened `RM-Polar` + keyed `SipHash-2-4` inner code, and the `11` machine-checked Lean 4 theorems in [`proofs/airgap_bounds`](proofs/airgap_bounds/README.md).

---

## 1. Physical Display-to-Camera Photon Channel Model

Let $`X_t \in [0, 1]^{1664 \times 960}`$ denote the linear display radiance field emitted on refresh $`t`$. To prevent nonlinear intermodulation between superposed spatial shells, the transmitter synthesizes $`X_t`$ directly in linear radiance around a pedestal $`L_0 = 0.50`$ and maps $`X_t`$ through the IEC 61966-2-1 sRGB electro-optical inverse LUT; the receiver maps 8-bit camera digital numbers back into 12-bit linear radiance $`Y \in [0, 4095]`$ (`Q12`).

During a CMOS rolling-shutter exposure at scanline $`y`$, the sensor integrates photons across two (or three) consecutive display refreshes $`(t, t+1)`$ together with asymmetric slow-LCD pixel persistence ($`\tau_r \ll \tau_f`$, e.g., $`4\text{ ms}`$ rise vs $`18\text{ ms}`$ fall on `VA-LCD` panels) and optical defocus PSF $`h`$:

```math
Y(x, y) = h * \Big( w_{\mathrm{main}}(y)\,X_t + w_{\mathrm{alt}}(y)\,X_{t+1} + w_{\mathrm{prev}}(y)\,X_{t-1} \Big)(x, y) + G_{\mathrm{amb}}(x, y) + \eta(x, y),
```

where $`w_{\mathrm{main}} + w_{\mathrm{alt}} + w_{\mathrm{prev}} \approx c_{\mathrm{gain}}`$, $`G_{\mathrm{amb}}`$ is local ambient veil / specular reflection, and $`\eta`$ is sensor read + shot noise. When $`w_{\mathrm{main}} = w_{\mathrm{alt}} = 0.5`$ (`50/50` exposure straddle), any antipodal chip that flips sign between $`t`$ and $`t+1`$ cancels to $`0.5(+A) + 0.5(-A) = 0`$ unless separated by temporal persistence, spatial phase orthogonality, or cross-frame successive interference cancellation (`Turbo-SIC`).

---

## 2. `91`-Bullseye Any-Crop Mesh & `16`-Cell `H8` Collar Synchronization

Across the $`26 \times 15 = 390`$ grid of $`64 \times 64\text{ px}`$ tiles, `purrfec-airgap` places a periodic $`13 \times 7 = 91`$ lattice of circular $`1:1:3:1:1`$ bullseyes ($`32 \times 32\text{ px}`$ diameter) at hub intersections every $`128\text{ px}`$. Each bullseye is surrounded by a `16`-cell cross-collar of $`8 \times 8\text{ px}`$ patches:

1. **Static Spatial Address (`8` cells):** Differential antipodal pairs encode the hub's local topological coordinates $`(u, v) \in \{0, \dots, 12\} \times \{0, \dots, 6\}`$. Detecting any connected cluster of $`\ge 4`$ bullseyes ($`\ge 15\%`$ of the screen, with **`0` outer corners visible**) uniquely indexes the visible screen patch via BFS graph consistency, solves the global homography $`H \in \mathbb{R}^{3 \times 3}`$ by normalized DLT, and fits a $`9 \times 5`$ non-rigid residual spline $`(\Delta u_{i,j}, \Delta v_{i,j})`$ absorbing radial lens distortion ($`k_1 = -0.26`$) and rolling-shutter pan shear.
2. **Dynamic Frame-Phase & Blend Estimator (`8` cells):** The remaining `8` collar patches modulate balanced Walsh-Hadamard rows $`H_8`$ keyed by the `12`-bit cyclic refresh index $`q_{12} = t \bmod 4096`$, with even refreshes ($`t \equiv 0 \pmod 2`$) and odd refreshes ($`t \equiv 1 \pmod 2`$) occupying orthogonal Hadamard subspaces. Correlating local collar observations yields per-tile refresh indices $`(q_{\mathrm{main}}, q_{\mathrm{alt}})`$, exposure blend weights $`(w_{\mathrm{main}}, w_{\mathrm{alt}}, w_{\mathrm{prev}})`$, local black/white radiance $`(L_{\mathrm{black}}, L_{\mathrm{white}})`$, and pilot noise scale without requiring any global header bar.

---

## 3. `5`-Shell Orthogonal 2D Haar Wavelet Hierarchy & Reflection-Parity Algebra

On each $`64 \times 64\text{ px}`$ tile (excluding bullseye/collar footprints), linear radiance is decomposed by a single SIMD dyadic `DPW-Tree` transform (`dpw_tree64_q12`) into five zero-mean, pairwise-orthogonal 2D Haar wavelet shells:

```math
\langle \psi_{s, i}, \psi_{s', j} \rangle = 0 \quad \text{for all } (s, i) \neq (s', j), \qquad s \in \{S_{-1}, S_{\mathrm{far}}, S_0, S_1, S_2\}.
```

- **Coarse-to-Fine Graceful Optical Fade:** Under a symmetric camera defocus + downsampling kernel $`h`$ of scale $`\rho\text{ px/tile}`$, the modal transfer gain $`\lvert \widehat{h}(f_s) \rvert`$ attenuates fine shells ($`S_2`$ at $`\rho \lt 42.5`$, $`S_1`$ at $`\rho \lt 21.0`$) smoothly to zero while preserving coarse shells ($`S_0, S_{\mathrm{far}}, S_{-1}`$ down to $`12\text{ px/tile}`$) with **zero inter-shell cross-talk**.
- **Reflection-Parity Grading (`Lean Theorems 01..05, 08..09, 11`):** On $`\{0, \dots, 7\}^2`$, center reflections $`(R_x f)(x,y) = f(7-x,y)`$ and $`(R_y f)(x,y) = f(x,7-y)`$ induce an $`\mathbb{F}_2^2`$-graded decomposition $`\mathbb{R}^{8 \times 8} = V_{0,0} \oplus V_{1,0} \oplus V_{0,1} \oplus V_{1,1}`$. Every reflection-symmetric PSF maps $`V_a \to V_a`$, and any quadratic display/camera gamma nonlinearity $`\Phi(z) = c_0 + c_1 z + c_2 z^2`$ routes second-order products of $`u_0 \in V_{1,0}`$ and $`u_1 \in V_{0,1}`$ strictly into $`V_{0,0} \oplus V_{1,1}`$, giving **exact zero second-order intermodulation cross-talk** between even-refresh $`W_{01} \subset V_{1,0}`$ and odd-refresh $`W_{10} \subset V_{0,1}`$.

---

## 4. Tail-Shortened `RM-Polar` Inner Codes, Winsorized-$`L_1`$ LLRs & `SipHash-2-4`

Every inner FEC unit across all five shells has blocklength $`n = 224`$ bits, formed by tail-shortening Arikan's $`N = 256 = 2^8`$ polar kernel $`G_{256} = \begin{pmatrix}1 & 0 \\ 1 & 1\end{pmatrix}^{\otimes 8}`$ on indices $`\{224, \dots, 255\}`$ (forcing the last `32` coded bits identically to `0`, contributing $`+\infty`$ clamp LLRs at the decoder) and interleaving the `224` transmitted bits through a deterministic stride permutation $`\pi_{224}`$.

### 4.1 Hybrid Reed-Muller / Polar Frozen-Set Selection

Active information bit-channels $`\mathcal{A} \subset \{0, \dots, 255\}`$ are selected by combining a minimum monomial-degree / row-weight floor $`w_{\min}`$ ($`d_{\min} = 2^{w_{\min}}`$) with Bhattacharya / Gaussian-approximation reliability ranking under `32`-bit tail shortening:

| Profile | $`(n, K)`$ | Payload + Keyed MAC | Minimum Distance | Role in `5`-Shell Schedule |
| :--- | :---: | :--- | :---: | :--- |
| **`B8`** | $`(224, 104)`$ | `64`-bit slice (`8 B`) + `40`-bit `SipHash-2-4` | **`16`** ($`w_{\min} = 4`$) | `-1.25 dB` waterfall anchor (`Sm1`, `Sfar`, `S0` & `S2-Sub1` checkerboards) |
| **`Boot142`** | $`(224, 142)`$ | `102`-bit descriptor + `40`-bit `SipHash-2-4` | **`8`** ($`w_{\min} = 3`$) | Zero-epoch-search 1-frame cold-join (`file_bytes`, `seed`, `fseq`, `epoch`, `display_profile`) |
| **`H16`** | $`(224, 168)`$ | `128`-bit double-slice (`16 B`) + `40`-bit `SipHash-2-4` | **`8`** ($`w_{\min} = 3`$) | High-rate workhorse (`S0` checkerboard, `S1` dominos, `S2` data tiles) |

### 4.2 Winsorized-$`L_1`$ Soft Calibration & `O(1)` Lazy-Copy `Fast-SSCL`

For matched-filtered observations $`z_k = \mu\,s_k + \nu_k`$ ($`s_k \in \{\pm 1\}`$, $`k = 0, \dots, 223`$), glare outliers or unmodeled edge ringing can inflate sample variance $`\widehat{\sigma}^2`$. `purrfec-airgap` estimates signal amplitude $`\widehat{\mu}`$ and noise scale $`\widehat{\sigma}`$ directly on each `224`-chip unit via Winsorized-$`L_1`$ mean absolute deviation around $`\widehat{\mu}`$, producing calibrated 8-bit intrinsic LLRs $`\ell_k \in [-127, +127]`$.

Decoding runs in two stages inside a `19.6 KiB` L1D-resident workspace (`v4_polar16_decode`):
1. **`L = 1` `Fast-SSC` (`0` list-escalation tokens):** Evaluates specialized SIMD subtree leaves (`Rate-0`, `Repetition`, `Single-Parity-Check`, and `Rate-1`) on every unit passing the Stage-A energy gate, recovering high-SNR units in $`\sim 1.8\ \mu\text{s}`$ (WASM SIMD128) with `64`-bit SWAR $`G_{256}`$ butterfly re-encoding (`28` register ops).
2. **`L = 8` Lazy-Copy `Fast-SSCL`:** Units whose `L = 1` hard decision fails the `40`-bit `SipHash-2-4` check escalate to list size $`L = 8`$ using `O(1)` pointer-index path cloning under partitioned per-shell compute budgets (`tok_core`, `tok_s1`, `tok_s2`), guaranteeing bounded worst-case frame latency ($`\le 3.00\text{ ms/frame}`$ at `1080 x 768` in V8 WASM SIMD128) even on `100%` random noise.

### 4.3 Keyed `40`-Bit `SipHash-2-4` Whitening & False-Accept Bound

Each unit constructs a unique `12`-byte context tuple $`C = (\text{epoch}_8, q_{12}, \text{shell}, \text{uidx}, \text{profile})`$ (`Boot142` omits session-latched fields so cold-join requires **zero epoch search**), computes a `40`-bit `SipHash-2-4` MAC over $`(C, \text{payload})`$, and XOR-whitens all $`K`$ information bits with a context-derived `SipHash-2-4` keystream prior to $`G_{256}`$ encoding. Across a candidate list of size $`L_{\mathrm{check}} \le 8`$, the per-unit false-accept probability on unstructured or adversarial inputs satisfies

```math
P_{\mathrm{FA,\,unit}} \le L_{\mathrm{check}} \cdot 2^{-40} \le 8 \cdot 2^{-40} = 2^{-37} \approx 7.28 \times 10^{-12},
```

and the completed outer file is additionally verified against a full `256`-bit `SHA-256` digest in Block `0`.

---

## 5. Decoupled `S2`, Period-2 `VA-LCD` Parity & `Wirehair V3` Outer Fountain

1. **Decoupled `S2` `50/50` Straddle Survival:** On each `64 x 64` data tile, `S2-Sub0` (`224` chips) modulates $`W_{01}`$ on even refreshes and $`W_{10}`$ on odd refreshes. Because $`W_{01} \perp W_{10}`$, a `50/50` blended capture retains orthogonal projections onto **both** frames' `Sub-0` `H16` codewords (`32 B/tile/capture` with `0%` cross-talk), whereas `S2-Sub1` modulates $`W_{11}`$ across refreshes. Decoupling `Sub-0` and `Sub-1` into independent `224`-bit codewords prevents `Sub-1` antipodal cancellation at $`\alpha = 0.50`$ from starving `Sub-0`.
2. **Period-2 Parity Property for `18 ms` `VA-LCD` Smear (`Universal` vs `Fast IPS / OLED`):** Every rolling-shutter or `VA-LCD` transition blends an even refresh $`2k`$ and an odd refresh $`2k+1`$ (opposite parities $`r_3 \bmod 2`$ vs $`(r_3 + 1) \bmod 2`$). Assigning `S2-Sub1` via the period-2 spacetime checkerboard

```math
(\mathrm{tidx} + r_3) \mathbin{\&} 1 = 0 \implies H_{16}\ (16\text{ B}), \qquad (\mathrm{tidx} + r_3) \mathbin{\&} 1 = 1 \implies B_8\ (8\text{ B}),
```

guarantees that **`100%` of tiles on every blended refresh pair** carry one `-1.25 dB` `B8` ($`d_{\min} = 16`$) anchor and one `H16` partner on $`W_{11}`$. In **`AIRGAP_DISPLAY_UNIVERSAL`** (`28 B/tile`), `B8` decodes directly through `18 ms` `VA-LCD` smear, reconstructs its exact transmitted `224`-chip waveform via `64`-bit SWAR $`G_{256}`$, subtracts its persistence tail (`Hard Turbo-SIC`), and unlocks its `H16` partner (`29 <= 30` captures on `Scenario-11A`). On low-persistence panels, **`AIRGAP_DISPLAY_FAST_IPS_OLED`** switches `Sub-1` to `H16` (`32 B/tile`), signaled in `1` bit of `Boot142`.
3. **Zero-Gap CRT Slice Bijection & `Wirehair V3` Outer Fountain:** A compile-time-verified (`consteval static_assert` across all `32` `(profile, is_far, r3)` states) Chinese Remainder bijection maps every `8 B` inner slice to a distinct outer packet ID, feeding **[Wirehair V3](https://github.com/catid/wirehair)** (`GF(2)` / `GF(256)` structured peeling + dense inactivation) for near-MDS rateless reassembly across arbitrary crops, distances, and mid-transfer blackouts.

---

## 6. Machine-Checked Lean 4 Proof Ledger (`11` Theorems, `0` `sorry`)

All `11` foundational theorems in [`proofs/airgap_bounds`](proofs/airgap_bounds/README.md) compile with `0` Mathlib dependencies, `0` `sorry`, and `0` custom axioms:

| `#` | Theorem (`AirgapBounds`) | Verified Mathematical Statement |
| :-: | :--- | :--- |
| `01` | `walsh8_reflection_parity_grading` | $`\mathbb{Z}^{8 \times 8} = V_{0,0} \oplus V_{1,0} \oplus V_{0,1} \oplus V_{1,1}`$ reflection eigenspaces + $`\ge 2\text{ px}`$ dyadic constancy |
| `02` | `symmetric_psf_preserves_parity_orthogonality` | Reflection-even blur kernels $`K`$ map each $`V_a \to V_a`$ (`0` cross-eigenspace blur leakage) |
| `03` | `quadratic_gamma_zero_crosstalk_oe_eo` | Quadratic nonlinearity $`\Phi(u_0 + u_1)`$ on $`V_{1,0} \oplus V_{0,1}`$ has exact `0` cross-talk in $`V_{1,0}`$ and $`V_{0,1}`$ |
| `04` | `three_phase_cyclic_exposure_ghost_separation` | Rank-3 integer Vandermonde separation ($`\det = 18`$) of 3-phase cyclic refresh exposure + persistence |
| `05` | `even_envelope_v00_klein_parity_closure` | Pointwise multiplication by reflection-even envelopes $`g \in V_{0,0}`$ preserves every $`V_a`$ |
| `06` | `astra_concave_split_q12_bounds_and_variance` | Concave radiance split $`[0, 4096]`$ non-clipping bounds & strictly positive second-order variance lift |
| `07` | `gamma_tube_minimum_fine_headroom_floor` | Exact minimax fine-layer amplitude floor across uncalibrated display gamma $`\gamma \in [1.8, 2.6]`$ |
| `08` | `dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality` | `DPW-Tree` $`1 + 3 + 12 + 48 + 192 + 768 + 3072 = 4096`$ Parseval completeness & row-ramp immunity |
| `09` | `klein_parity_header_pair_straddle_invariance` | Klein-parity frame beacon positive correlation margin across both aligned $`(2t, 2t+1)`$ and straddled $`(2t+1, 2t+2)`$ pairs |
| `10` | `minimax_lp_weak_duality_q24` | Exact `Q24` integer simplex weak-duality certificate for minimax modulation power allocation |
| `11` | `lcd_ghosting_dfe_and_pwl5_monotonic_inversion` | Asymmetric LCD persistence `1`-tap DFE isolation & `5`-knot `PWL-5` sRGB inverse LUT monotonicity |
