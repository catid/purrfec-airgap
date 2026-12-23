# Mathematical Foundations of `purrfec-airgap` (`AIRGAP_1.0`)

`purrfec-airgap` transmits arbitrary binary files across a one-way display-to-camera optical air gap (**zero back-channel**) by diagonalizing the physical failures of real screens and handheld smartphone cameras directly in linear photon space.

Every core algebraic identity below is machine-checked over exact integer arithmetic (`Int`, zero floats, zero external dependencies, zero `sorry`) in the companion Zero-Mathlib Lean 4 package [`proofs/airgap_bounds/`](proofs/airgap_bounds/README.md).

---

## 1. Physical Display-to-Camera Channel Model

A smartphone CMOS sensor does not capture single discrete monitor frames in sRGB space. During an asynchronous scanline exposure window $`[t_y - T_{\mathrm{exp}},\, t_y]`$ at row $`y`$, the camera integrates **physical photon radiance** emitted by a monitor with electro-optical transfer function $`\mathcal{E}_{\mathrm{disp}}`$, liquid-crystal retention tap $`\beta \in [0, 0.25)`$, optical defocus point-spread function (PSF) $`h_{\mathrm{PSF}}`$, projective + radial-distortion warp $`\mathcal{W}_t`$, and camera ISP tone curve $`\mathcal{O}_{\mathrm{cam}}`$:

```math
I_{\mathrm{cam}}(u, v) = \mathcal{O}_{\mathrm{cam}}\!\left(\left(h_{\mathrm{PSF}} * \mathcal{W}_t\!\left[(1 - \alpha(y) - \beta)\,L_t + \alpha(y)\,L_{t+1} + \beta\,L_{t-1}\right]\right)(u, v) + L_{\mathrm{glare}}(u, v) + \eta(u, v)\right)
```

where $`L_\tau = \mathcal{E}_{\mathrm{disp}}(S_\tau)`$ is the linear radiance of display frame $`\tau`$ and $`\alpha(y) \in [0, 1]`$ is the unknown rolling-shutter exposure blend weight on row $`y`$.

Naive animated 2D barcodes reuse the **same** spatial basis on consecutive frames $`L_t`$ and $`L_{t+1}`$. Whenever $`\alpha(y) \approx 0.5`$ (`16.7 ms` shutter on a `60 Hz` monitor), opposite-polarity symbols superpose to mid-gray ($`0.5(+A) + 0.5(-A) = 0`$), erasing half of every cell at infinite optical SNR.

---

## 2. Reflection-Parity `8x8` 2D Walsh Grading (Theorem `01`)

Define the 1D center-reflection involution $`R : \mathbb{Z}^8 \to \mathbb{Z}^8`$ on $`x \in \{0, \dots, 7\}`$ by:

```math
(R f)(x) = f(7 - x), \qquad R^2 = \mathrm{id}.
```

Let $`w_u(x) = (-1)^{\mathrm{popcnt}(u \mathbin{\&} x)} \in \{\pm 1\}`$ denote the $`u`$-th 1D Sylvester Walsh-Hadamard waveform ($`u \in \{0, \dots, 7\}`$). Because $`7 - x = 7 \oplus x`$ for 3-bit indices, $`\mathrm{popcnt}(u \mathbin{\&} (7 \oplus x)) = \mathrm{popcnt}(u) - \mathrm{popcnt}(u \mathbin{\&} x)`$, yielding an exact $`\pm 1`$ eigenspace split of $`H_8`$:

```math
R w_u = (-1)^{\mathrm{popcnt}(u)} w_u, \qquad E_8 = \{0, 3, 5, 6\} \text{ (even, } +1\text{)}, \qquad O_8 = \{1, 2, 4, 7\} \text{ (odd, } -1\text{)}.
```

Taking tensor products $`W_{u, v}(x, y) = w_u(x)\,w_v(y)`$ on an $`8 \times 8`$ macro-cell partitions $`\mathbb{Z}^{8 \times 8}`$ into four pairwise-orthogonal `16`-dimensional joint reflection-parity eigenspaces indexed by $`a = (a_x, a_y) \in \mathbb{F}_2^2`$:

| Subspace $`V_a`$ | Reflection Eigenvalues $`(R_x, R_y)`$ | Index Product | Role in `AIRGAP_1.0` |
| :---: | :---: | :---: | :--- |
| $`V_{0,0}`$ | $`(+1, +1)`$ | $`E_8 \times E_8`$ | Unmodulated DC pedestal + symmetric ambient illumination guard |
| $`V_{1,0}`$ | $`(-1, +1)`$ | $`O_8 \times E_8`$ | Phase-A horizontal-odd carrier ($`\mathcal{B}_{1,0}`$, e.g. $`\{(4,0),(4,6),(2,0),(2,6)\}`$) |
| $`V_{0,1}`$ | $`(+1, -1)`$ | $`E_8 \times O_8`$ | Phase-B vertical-odd carrier ($`\mathcal{B}_{0,1}`$, e.g. $`\{(0,4),(6,4),(0,2),(6,2)\}`$) |
| $`V_{1,1}`$ | $`(-1, -1)`$ | $`O_8 \times O_8`$ | Phase-C diagonal-odd carrier in `Safe` ($`\mathcal{B}_{1,1} = \{(4,4),(4,2),(2,4),(2,2)\}`$) or $`c_2`$ cross-product sink in `Balanced`/`Turbo` |

All active modulation basis elements in $`\mathcal{B}_{1,0}`$, $`\mathcal{B}_{0,1}`$, and $`\mathcal{B}_{1,1}`$ have interior bar widths $`\ge 2\text{ px}`$, avoiding `1 px` Nyquist folding on `1080p` mobile cameras while remaining computable in a single `6`-stage SIMD `8x8` 2D Fast Walsh-Hadamard Transform (`FWHT`).

---

## 3. Symmetric Defocus PSF Invariance (Theorem `02`)

Optical defocus blur $`h_{\mathrm{PSF}}`$ on a registered cell is a symmetric linear operator commuting with both axis reflections:

```math
h \circ R_x = R_x \circ h, \qquad h \circ R_y = R_y \circ h.
```

For any $`u \in V_a`$, $`R_x(h(u)) = h(R_x(u)) = (-1)^{a_x} h(u)`$ and $`R_y(h(u)) = h(R_y(u)) = (-1)^{a_y} h(u)`$. Hence $`h`$ leaves every parity subspace invariant ($`h(V_a) \subseteq V_a`$), and for any $`a \neq b \in \mathbb{F}_2^2`$, $`u \in V_a`$, $`v \in V_b`$:

```math
\langle v,\, h(u) \rangle = 0.
```

Defocus blur attenuates high-sequency modes *within* a subspace (compensated by pilot equalization and MTF pre-emphasis), **never** leaking energy across distinct parity subspaces.

---

## 4. $`\mathbb{F}_2^2`$-Graded Algebra & Unknown Quadratic Gamma Immunity (Theorem `03`)

Pointwise pixel multiplication turns $`\bigoplus_{a \in \mathbb{F}_2^2} V_a`$ into an $`\mathbb{F}_2^2`$-graded commutative algebra: for $`u \in V_a`$ and $`v \in V_b`$,

```math
R_x(u \cdot v) = (R_x u)\cdot(R_x v) = (-1)^{a_x \oplus b_x}(u \cdot v), \qquad u \cdot v \in V_{a \oplus b}.
```

Even when the sender pre-inverts the IEC 61966-2-1 sRGB curve via a `4 KiB` `Q12` LUT and the receiver applies a monotone Fritsch-Carlson PCHIP inverse tone curve fitted live to the `4` per-strip gray-rail patches $`\{0.08, 0.36, 0.64, 0.92\}`$, an uncalibrated monitor or aggressive mobile ISP can leave a residual nonlinear distortion $`\Phi(z) = c_0 + c_1 z + c_2 z^2`$.

In `K = 2` (`Balanced` and `Turbo`) operation, consecutive frames alternate between $`u_0 \in V_{1,0}`$ and $`u_1 \in V_{0,1}`$. Expanding $`\Phi((1 - \alpha) u_0 + \alpha u_1)`$ inside the $`\mathbb{F}_2^2`$-graded algebra:

- Constant offset $`c_0 \in V_{0,0}`$;
- Self-squares $`u_0^2 \in V_{(1,0) \oplus (1,0)} = V_{0,0}`$ and $`u_1^2 \in V_{(0,1) \oplus (0,1)} = V_{0,0}`$;
- Cross-product $`2(1 - \alpha)\alpha\, u_0 u_1 \in V_{(1,0) \oplus (0,1)} = V_{1,1}`$.

Because $`V_{1,1}`$ is left unmodulated in `K = 2` modes and symmetric PSF blur preserves $`\mathbb{F}_2^2`$ grading (Theorem `02`), projecting $`h(\Phi((1-\alpha)u_0 + \alpha u_1))`$ onto $`V_{1,0}`$ and $`V_{0,1}`$ yields **exact zero crosstalk** from both $`c_0`$ and $`c_2`$:

```math
\Pi_{1,0}\!\left(h\!\left(\Phi(a_0 u_0 + a_1 u_1)\right)\right) = c_1 a_0\, h(u_0), \qquad \Pi_{0,1}\!\left(h\!\left(\Phi(a_0 u_0 + a_1 u_1)\right)\right) = c_1 a_1\, h(u_1).
```

---

## 5. Three-Phase Cyclic Exposure-Blend + LCD-Ghost Separation (Theorem `04`)

In `Safe` (`K = 3` monochrome) mode, frame $`t`$ modulates $`V_{\phi(t)}`$ under the cyclic schedule $`\phi(t) \in \{(1,0), (0,1), (1,1)\}`$ for $`t \bmod 3 \in \{0, 1, 2\}`$. Any consecutive triple $`(F_{t-1}, F_t, F_{t+1})`$ occupies all three non-DC subspaces simultaneously. Under arbitrary exposure-blend weight $`\alpha`$ and LCD-ghost weight $`\beta`$:

```math
Y = \beta\,F_{t-1} + (1 - \alpha - \beta)\,F_t + \alpha\,F_{t+1}
```

separates orthogonally with zero cross-frame leakage via $`\Pi_{\phi(t-1)}(Y) = \beta F_{t-1}`$, $`\Pi_{\phi(t)}(Y) = (1 - \alpha - \beta) F_t`$, and $`\Pi_{\phi(t+1)}(Y) = \alpha F_{t+1}`$.

In `K = 2` modes (`Balanced` and `Turbo`), frame $`t - 2`$ shares a subspace with frame $`t`$. Whenever strip $`(t - 2, r)`$ has already committed and re-encoded cleanly in the 16-slot ring buffer, **Decision-Feedback Ghost Cancellation (`DFGC`)** estimates $`\hat{\beta}_{r, m}`$ across the `490` strip pilots and subtracts $`\hat{\beta}_{r, m} \hat{X}_{t-2, r, m}`$ prior to soft LLR quantization.

---

## 6. Perspective-Zoned Soft LLR Extraction, 16-Slot Glare-Healing MRC & `VTC` Anti-Poisoning

1. **8 Independent Horizontal Strips & Reversible `YCoCg-R` Lifting:**
   Each `1664 x 960` frame is divided into `8` self-contained horizontal strips (`15 x 178` active macro-cells/strip: `16` gray-rail cells, `44` subpixel `X`-saddle cells, `72` cyclic-diversity `3 x M17(24,12) + CRC-12` Golay header cells, `490` multi-subspace BPSK pilot cells, and `2,048` payload cells). Color modes lift linearized `Q12` RGB via exact reversible `YCoCg-R` around mid-gray.
2. **4-Zone Perspective Pilot Equalizer & Glare Erasures:**
   Across `4` horizontal perspective zones $`z \in \{0, 1, 2, 3\}`$ per strip, pilot correlation estimates post-DFGC mode amplitude $`\hat{A}_{z, m}`$ and empirical noise variance $`\hat{\sigma}_{z, m}^2`$, emitting calibrated `Q8` log-base-2 soft LLRs:

```math
\mathrm{LLR}_{z, m}(d) = \mathrm{clamp}\!\left(\mathrm{round}\!\left(\frac{256}{\ln 2}\cdot \frac{2\,\hat{A}_{z, m}}{\max(16,\, \hat{\sigma}_{z, m}^2,\, 0.055\,\hat{A}_{z, m}^2)}\, Y_m(d)\right),\; -14000,\; +14000\right).
```

   Any cell whose `8x8` bilinear footprint touches a specular-glare pixel ($`\mathrm{DN} \ge 250`$) sets $`\mathrm{LLR} = 0`$ and sets its glare-erasure mask bit.
3. **16-Slot Cross-Capture Saturating-Add MRC Ring:**
   Uncommitted strip observations accumulate across successive camera captures via SIMD saturating addition (`i16x8.add_sat` / `vpaddsw` / `sqadd`), zeroing glare-erased look contributions so drifting specular highlights are healed across looks.
4. **Dual `Bobcat` `VTC` + `CRC-32C` Anti-Poisoning Gate Into `Wirehair V3`:**
   Before a decoded strip is admitted into the outer `Wirehair V3` (`WHV3K002`) rateless fountain solver, it must pass both `Bobcat v2.0`'s Bayesian Neyman-Pearson + Forney tail-bound `VTC` gate ($`P_{\mathrm{FA, VTC}} \le 2^{-24}`$) and an outer `32`-bit Castagnoli `CRC-32C` over the unwhitened strip payload:

```math
P_{\mathrm{FA, strip}} \le 2^{-24} \times 2^{-32} = 2^{-56} \approx 1.39 \times 10^{-17}
```

   guaranteeing zero fountain-matrix poisoning under hand blackouts or arbitrary background clutter without pre-shared keys.

---

## 7. Zero-Mathlib Lean 4 Formal Theorem Ledger (`4/4` Verified)

All `4` theorems in [`proofs/airgap_bounds/`](proofs/airgap_bounds/README.md) build with `-DwarningAsError=true` and pass `leanchecker` + `con-ron --verified`:

| ID | Lean 4 Theorem (`AirgapBounds.*`) | File | Verified Property |
| :-: | :--- | :--- | :--- |
| `01` | `walsh8_reflection_parity_grading` | [`ParityWalsh.lean`](proofs/airgap_bounds/AirgapBounds/ParityWalsh.lean) | $`E_8 = \{0,3,5,6\}`$ / $`O_8 = \{1,2,4,7\}`$ eigenvalue split, 4 orthogonal 16-mode subspaces $`V_a \subset \mathbb{Z}^{64}`$, projector completeness, and $`\ge 2\text{ px}`$ run-length certificate |
| `02` | `symmetric_psf_preserves_parity_orthogonality` | [`SymmetricPsf.lean`](proofs/airgap_bounds/AirgapBounds/SymmetricPsf.lean) | $`h(V_a) \subseteq V_a`$, $`\langle v_b, h(u_a) \rangle = 0`$ ($`a \neq b`$), and realization for arbitrary radial/shift-even 2D spatial PSF kernels |
| `03` | `quadratic_gamma_zero_crosstalk_oe_eo` | [`QuadraticGamma.lean`](proofs/airgap_bounds/AirgapBounds/QuadraticGamma.lean) | $`\mathbb{F}_2^2`$-graded algebra $`V_a \cdot V_b \subseteq V_{a \oplus b}`$ and exact `0` crosstalk from unknown $`\Phi(z) = c_0 + c_1 z + c_2 z^2`$ + symmetric PSF $`h`$ on $`V_{1,0} \leftrightarrow V_{0,1}`$ |
| `04` | `three_phase_cyclic_exposure_ghost_separation` | [`CyclicGhost.lean`](proofs/airgap_bounds/AirgapBounds/CyclicGhost.lean) | Exact orthogonal projection of $`\beta F_{t-1} + (\mathrm{scale} - \alpha - \beta) F_t + \alpha F_{t+1}`$ under $`t \bmod 3`$ cyclic scheduling + ground non-vacuity witnesses |
