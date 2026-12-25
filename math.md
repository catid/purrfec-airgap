# Mathematical Foundations of `purrfec-airgap` (`AIRGAP_1.0` & `v2.2` `DPW-Tree`)

`purrfec-airgap` transmits arbitrary binary files across a display-to-camera optical air gap (**zero radio/wired channel**, supporting pure 1-way operation and an optional 2-laptop optical return beacon) by diagonalizing the physical impairments of real screens and cameras directly in linear photon space.

Prior screen-camera systems address isolated slices of this channel — frequency-domain spatial OFDM (`PixNet`), close-up color barcodes (`COBRA`), high-frame-rate phase/alpha modulation (`LightSync`, `InFrame++`, `HiLight`, `ChromaCode`), or coarse-to-fine layered coding without cross-frame exposure orthogonality (`Strata`). `purrfec-airgap` unifies **reflection-parity Klein-$`4`$ (`\mathbb{F}_2^2`) Walsh orthogonality** with a **scale-continuous `6`-octave `4,095`-DoF Dyadic Parity-Walsh Tree (`DPW-Tree`)**, a **zero-parameter `5`-knot piecewise-linear (`PWL-5`) radiometric inverter**, and a **`2`-patch $`(\tau_r, \tau_f)`$ VA-LCD ghost equalizer**.

Every core algebraic identity below is machine-checked over exact `Int` arithmetic (`0` floats, `0` external dependencies, `0` `sorry`, `4` independent proof kernels) in [`proofs/airgap_bounds/`](proofs/airgap_bounds/README.md) (`11/11` theorems).

---

## 1. Physical Display-to-Camera Channel Model

During an asynchronous rolling-shutter scanline exposure $`[t_y - T_{\mathrm{exp}},\, t_y]`$ on row $`y`$, a CMOS pixel integrates **physical photon radiance** over its projected display footprint under electro-optical transfer function $`\mathcal{E}_{\mathrm{disp}}`$, asymmetric liquid-crystal transition dynamics $`(\tau_r, \tau_f)`$, optical defocus PSF $`h_{\mathrm{PSF}}`$, projective + radial-distortion warp $`\mathcal{W}_t`$, ambient veil $`L_{\mathrm{veil}}`$, and camera ISP tone curve $`\mathcal{O}_{\mathrm{cam}}`$:

```math
I_{\mathrm{cam}}(u, v) = \mathcal{O}_{\mathrm{cam}}\!\left(\left(h_{\mathrm{PSF}} * \mathcal{W}_t\!\left[\frac{1}{T_{\mathrm{exp}}}\int_{t_y - T_{\mathrm{exp}}}^{t_y} L_{\mathrm{LCD}}(\tau)\,d\tau\right]\right)(u, v) + L_{\mathrm{veil}}(u, v) + \eta(u, v)\right).
```

Naive animated barcodes reuse the same spatial basis on consecutive `60 Hz` refreshes $`L_t`$ and $`L_{t+1}`$. Whenever $`T_{\mathrm{exp}} \approx 1/30\text{ s}`$ (`50/50` pair blend), opposite-polarity symbols superpose to mid-gray ($`0.5(+A) + 0.5(-A) = 0`$), erasing half of every frame even at infinite SNR.

---

## 2. Reflection-Parity Walsh Grading & $`\mathbb{F}_2^2`$ Algebra (Theorems `01`–`04`)

On $`\{0, \dots, N-1\}`$ ($`N \in \{8, 64\}`$), center reflection $`(R f)(x) = f(N - 1 - x)`$ satisfies $`R^2 = \mathrm{id}`$. For 1D Sylvester Walsh rows $`w_u(x) = (-1)^{\mathrm{popcnt}(u \mathbin{\&} x)}`$ on $`N = 8`$, $`7 - x = 7 \oplus x`$ yields an exact $`\pm 1`$ eigenspace split:

```math
R w_u = (-1)^{\mathrm{popcnt}(u)} w_u, \qquad E_8 = \{0, 3, 5, 6\} \text{ (}+1\text{)}, \qquad O_8 = \{1, 2, 4, 7\} \text{ (}-1\text{)}.
```

Tensor products $`W_{u, v} = w_u \otimes w_v`$ partition the cell space into four pairwise-orthogonal joint reflection-parity eigenspaces $`V_a`$ indexed by $`a = (a_x, a_y) \in \mathbb{F}_2^2`$:

- **Symmetric PSF Invariance (`02`):** Every radial or reflection-even spatial blur $`h`$ commutes with $`(R_x, R_y)`$, so $`h(V_a) \subseteq V_a`$ and $`\langle v_b,\, h(u_a) \rangle = 0`$ for all $`a \neq b`$.
- **$`\mathbb{F}_2^2`$-Graded Quadratic-Gamma Immunity (`03`):** Under pointwise multiplication, reflection eigenvalues multiply ($`V_a \cdot V_b \subseteq V_{a \oplus b}`$). For $`u_0 \in V_{1,0}`$ and $`u_1 \in V_{0,1}`$, expanding $`\Phi(a_0 u_0 + a_1 u_1) = c_0 + c_1(a_0 u_0 + a_1 u_1) + c_2(a_0 u_0 + a_1 u_1)^2`$ routes $`c_0, u_0^2, u_1^2 \in V_{0,0}`$ and $`2 c_2 a_0 a_1 u_0 u_1 \in V_{1,1}`$, giving **exact zero second-order crosstalk** on $`V_{1,0}`$ and $`V_{0,1}`$:

```math
\Pi_{1,0}\!\left(h\!\left(\Phi(a_0 u_0 + a_1 u_1)\right)\right) = c_1 a_0\, h(u_0), \qquad \Pi_{0,1}\!\left(h\!\left(\Phi(a_0 u_0 + a_1 u_1)\right)\right) = c_1 a_1\, h(u_1).
```

- **Three-Phase Cyclic Separation (`04`):** In discrete `Safe` (`K = 3`), cycling $`\phi(t \bmod 3) \in \{V_{1,0}, V_{0,1}, V_{1,1}\}`$ separates $`\beta F_{t-1} + (1 - \alpha - \beta) F_t + \alpha F_{t+1}`$ orthogonally in one `8x8` `FWHT`.

---

## 3. Scale-Continuous `60 Hz` `4,095`-DoF `DPW-Tree` (Theorems `05`–`10`)

To eliminate fixed-grid Nyquist cliffs across a **`16:1` (`0.125x` to `3.6x+`)** camera scale and close-up zoom span while supporting **any-crop partial-view lock** (`1..10` anchors, including `0` outer corners and `0` Golay bars via pilot auto-sync) and **2D diagonal rolling-shutter tear stitching**, `AIRGAP_PRESET_CONTINUOUS` tiles the interior of the `1664 x 960` canvas with `278` active $`64 \times 64`$ super-cells (`256` payload + `22` 2D-distributed pilot super-cells, `0.00 dB` pilot amplitude tax on data super-cells) alongside `10` `CARACAL_FAR` anchors (`4` outer $`180 \times 180`$, `2` interior $`128 \times 128`$, and `4` close-up $`64 \times 64`$ micro-anchors).

1. **Six-Octave Dyadic Basis & Row-Ramp Orthogonality (`08`):**
   Across levels $`\ell \in \{0, 1, 2, 3, 4, 5\}`$ with half-block pitch $`p_\ell = 32 \cdot 2^{-\ell} \in \{32, 16, 8, 4, 2, 1\}\text{ px}`$ and $`M_\ell = 2^\ell`$ squares per axis ($`\sum_{\ell=0}^5 4^\ell = 1,365`$ dyadic squares):
   - **Even refreshes (`2t`, $`V_{1,0}`$):** Modulate horizontal-odd left-minus-right modes (`1` mode/square on $`\ell \le 2`$, and top/bottom split `2` modes/square on $`\ell \in \{3, 4, 5\}`$: $`1 + 4 + 16 + 128 + 512 + 2048 = 2,688 + 21 = 2,709`$ active modes out of `2,730` Even basis DoF).
   - **Odd refreshes (`2t+1`, $`V_{0,1}`$):** Modulate vertical-odd top-minus-bottom modes ($`1 + 4 + 16 + 64 + 256 + 1024 = 1,365`$ active modes).
   Together with DC, $`2,730 + 1,365 + 1 = 4,096 = 64 \times 64`$ forms a complete orthogonal integer hierarchy, and any row-dependent rolling-shutter exposure profile $`\alpha(y)`$ preserves **exact zero Even/Odd cross-talk** because every Even basis function sums to zero along every individual row $`y`$.

2. **$`V_{0,0}`$ Even-Envelope Headroom & Concave Tube Invariance (`05`–`07`, `10`):**
   Direct linear superposition of `6` octaves violates peak pixel bounds unless scaled down by $`1/6`$ ($`-15.6\text{ dB}`$). Instead, coarse octaves $`\ell \in \{0, 1, 2, 3\}`$ construct a $`4 \times 4`$-block coarse field $`C_4(b) \in [-\gamma_c, +\gamma_c]`$, and fine octaves $`\ell \in \{4, 5\}`$ scale inside the **reflection-even envelope** $`\Phi(C_4(b)) = 1 - \lvert C_4(b)\rvert`$:

```math
X(x, y) = C_4(b) + \bigl(1 - \lvert C_4(b)\rvert\bigr)\,\bigl(w_{f,0}\,F_4(x, y) + w_{f,1}\,F_5(x, y)\bigr) \in [-1, +1].
```

   Because $`\lvert -u \rvert = \lvert u \rvert`$, $`1 - \lvert C_4 \rvert \in V_{0,0}`$ even when $`C_4 \in V_{1,0}`$ or $`V_{0,1}`$; by graded multiplication $`V_{0,0} \cdot V_a \subseteq V_a`$, envelope modulation **preserves exact `60 Hz` Even/Odd orthogonality** (Theorem `05`). The default unified profile (`add_l0_28_l123`) uses additive coarse weights $`w_c = \{0.310, 0.150, 0.110, 0.090\}`$ ($`\sum w_c = 0.66`$, guaranteeing $`1 - \lvert C_4\rvert \ge 0.34 \gt 0`$) and fine split $`w_f = \{0.48, 0.52\}`$ (`L4` `TPC 128x128` + `L5` `Soft RS(255,223)`), while `AIRGAP_FLAG_CONTINUOUS_FAR` selects the constant-$`\gamma_c = 0.72`$ concave split $`\Delta_\ell(C) = 2 g_\ell \gamma_c (1 - C^2/\gamma_c^2)`$ (Theorems `06`–`07`), certified near minimax optimality via `Q24` LP weak duality (Theorem `10`).

3. **Straddle-Invariant `6`-Band Klein-Parity Golay Headers & Rank-Adaptive Resampling (`09`):**
   Six redundant `24`-cell `M17(24, 12)` Golay bands (`FullTop`, `AuxTopL`, `AuxTopR`, `Mid`, `BotL`, `BotR`; `8`-bit `pair_idx`, `far` bit, `CRC-3`) encode Even headers with left-minus-right halves and Odd headers with top-minus-bottom halves, recovering $`(b_{\mathrm{even}}, b_{\mathrm{odd}})`$ across aligned $`(2t, 2t+1)`$ blends, straddled $`(2t+1, 2t+2)`$ blends, `60 FPS` mid-screen rolling-shutter tears, and arbitrary single-corner or center crops. Because every active octave $`\ell`$ with $`2^{\ell+1} \le R`$ is piecewise-constant on $`(64/R) \times (64/R)`$ sub-blocks, rank-adaptive resampling at $`R \in \{64, 32, 16, 8\}`$ forms an exact sufficient statistic for all Nyquist-resolvable octaves while cutting per-tile work by up to $`64\times`$ at medium/far range.

---

## 4. Zero-Parameter `PWL-5` LUT & `2`-Patch VA-LCD Smear DFE (Theorem `11`)

1. **Monotone `5`-Knot Piecewise-Linear (`PWL-5`) Radiometric Inversion:**
   Five static bezel patches at normalized levels $`X_k = \{-1.0, -0.5, 0.0, +0.5, +1.0\}`$ (`Q12` targets $`T_k = \{-1760, -880, 0, +880, +1760\}`$) measure observed camera codevalues $`D_0 \le \dots \le D_4`$ per RGB channel and build a parameter-free `256`-entry `PWL-5` LUT **prior** to bilinear/projective resampling — linearizing composite $`\mathcal{O}_{\mathrm{cam}}(\mathcal{E}_{\mathrm{disp}}(\cdot) + L_{\mathrm{veil}})`$ without power-law fitting (Theorem `11`).
2. **Blind `2`-Patch $`(\tau_r, \tau_f)`$ Step Pilot & `2`-Slope VA-LCD RC Cancellation:**
   Two complementary bezel patches cycling `0 -> 1 -> 1 -> 0` and `1 -> 0 -> 0 -> 1` (mod `4` refreshes) isolate rising and falling step integrals $`w(u) = u(1 - e^{-1/u})`$ ($`u = \tau / T`$, $`T = 1/60\text{ s}`$), estimating $`(\hat{\tau}_r, \hat{\tau}_f)`$ and persistence tap $`\hat{c}_P`$ live:
   - For fast/moderate IPS panels ($`0.025 \lt \hat{c}_P \le 0.15`$), `1`-tap temporal DFE subtracts $`\hat{c}_P(\hat{m}_{\mathrm{prev}} - 0.5)`$ (Theorem `11`).
   - For slow asymmetric `VA-LCD` panels ($`\hat{c}_P \gt 0.15`$, e.g. $`\tau_r = 4\text{ ms},\, \tau_f = 18\text{ ms}`$), given $`(\hat{m}_{\mathrm{prev}}, \hat{m}_1)`$, first-refresh end state $`e_A = \hat{m}_1 + (\hat{m}_{\mathrm{prev}} - \hat{m}_1) e_1`$ and average $`a_A = \hat{m}_1 + (\hat{m}_{\mathrm{prev}} - \hat{m}_1) w_1`$ define a strictly increasing `2`-slope piecewise-linear pair response with pivot $`y_{\mathrm{piv}} = \frac{1}{2}(a_A + e_A)`$ and slopes $`\frac{1}{2}(1 - w_f)`$ ($`y \lt y_{\mathrm{piv}}`$) vs $`\frac{1}{2}(1 - w_r)`$ ($`y \ge y_{\mathrm{piv}}`$), inverted in closed form prior to second-refresh `dpw_tree64_q12` projection.

---

## 5. Soft LLR Calibration, `VTC + CRC-32C` Gate & Return Beacon

Across `4` horizontal perspective zones, pilot residuals calibrate interior/boundary variance and parent-step optical blur leakage, emitting `Q8` log-base-2 soft LLRs into multi-frame SIMD `MRC` slots (`DN >= 250` glare masked to `LLR = 0`). Every decoded `LDPC`, `TPC`, and `RS1B` unit must pass both `Bobcat` `VTC` ($`P_{\mathrm{FA}} \le 2^{-20}`$) and outer `32`-bit `CRC-32C` ($`2^{-32}`$, combined $`P_{\mathrm{FA}} \le 2^{-52}`$ to $`2^{-84}`$) before entering `Wirehair V3`. When two laptops face each other, a `2`-tag `CARACAL_FAR` return beacon (`IDs 512..2559` + `CRC-4`) adapts discrete grids live and halts transmission on a verified `10`-bit `SHA-256` `DONE` tag.

---

## 6. Zero-Mathlib Lean 4 Formal Theorem Ledger (`11/11` Verified)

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
