# `airgap_bounds` — Zero-Mathlib Lean 4 Formal Verification Suite for `AIRGAP_1.0` & `AIRGAP_2.0` (`DPW-Tree`)

`airgap_bounds` is a self-contained, **Zero-Mathlib (`Init`-only)** Lean 4 (`leanprover/lean4:v4.35.0-rc2`) formal proof package verifying all **11** foundational reflection-parity 2D Walsh modulation (`01..04`, `AIRGAP_1.0`) and scale-continuous $`V_{0,0}`$ even-envelope `4,095`-DoF `60 Hz` `DPW-Tree`, rolling-shutter row-tear immunity, Klein-parity pair-straddle header sync, minimax LP duality, slow-LCD 1-tap DFE ghost cancellation, and 5-knot piecewise-linear radiometric inversion theorems (`05..11`, `AIRGAP_2.0`) underlying `purrfec-airgap`.

Every theorem is checked over exact integer arithmetic (`Int`, zero floating-point approximations) with **`0` external dependencies** (`packages = []` in [lake-manifest.json](lake-manifest.json)), **`0` `sorry`**, **`0` custom axioms** (only Lean's standard kernel foundations `{propext, Quot.sound, Classical.choice}`), and **`0` compiler-trust reductions** (`0` `native_decide` / `Lean.ofReduceBool` / `Lean.trustCompiler`), and is independently verified across four independent proof kernels (`lean`, `leanchecker`, `nanoda_bin`, and `con-ron --verified`).

---

## 1. Package Architecture & Separation of Duties

| File | Role |
| :--- | :--- |
| [lean-toolchain](lean-toolchain), [lakefile.toml](lakefile.toml) | Pinned `leanprover/lean4:v4.35.0-rc2` toolchain & Zero-Mathlib Lake build targets |
| [AirgapBounds/Defs.lean](AirgapBounds/Defs.lean) | Pure `Init`-only mathematical definitions on $`\mathbb{Z}^8`$ and $`\mathbb{Z}^{8 \times 8}`$: center reflections (`reflect1D`, `reflectX`, `reflectY`), Sylvester 2D Walsh basis (`walsh8`, `walsh2D`), $`\mathbb{F}_2^2`$ parity subspaces (`inParitySubspace`), 4x-scaled integer projectors (`projParity4`), radial/even PSF operators, quadratic gamma (`applyQuadGamma`), and `t mod 3` cyclic scheduling (`cyclicGrade3`) |
| [AirgapBounds/Fixtures.lean](AirgapBounds/Fixtures.lean) | Pinned `AIRGAP_1.0` index sets $`E_8 = \{0, 3, 5, 6\}`$, $`O_8 = \{1, 2, 4, 7\}`$, 16-mode parity basis enumerators, and active low-sequency ($`\sigma \le 3`$, $`\ge 2\text{ px}`$ bar-width) modulation sets $`\mathcal{B}_{1,0}`$, $`\mathcal{B}_{0,1}`$, $`\mathcal{B}_{1,1}`$ |
| [AirgapBounds/ParityWalsh.lean](AirgapBounds/ParityWalsh.lean) | **Theorem `01` (`walsh8_reflection_parity_grading`):** Exact $`E_8 / O_8`$ center-reflection eigenspace split of 1D $`H_8`$, 4 pairwise-orthogonal 16-mode subspaces $`V_{0,0}, V_{1,0}, V_{0,1}, V_{1,1}`$ over $`\mathbb{Z}^{64}`$, 4-projector decomposition, and $`\ge 2\text{ px}`$ run-length low-sequency certificate |
| [AirgapBounds/SymmetricPsf.lean](AirgapBounds/SymmetricPsf.lean) | **Theorem `02` (`symmetric_psf_preserves_parity_orthogonality`):** Subspace invariance $`h(V_a) \subseteq V_a`$, zero cross-subspace inner product $`\langle v_b, h(u_a) \rangle = 0`$ ($`a \neq b`$), projector commutation, and concrete realization for every radial/shift-even 2D spatial PSF kernel |
| [AirgapBounds/QuadraticGamma.lean](AirgapBounds/QuadraticGamma.lean) | **Theorem `03` (`quadratic_gamma_zero_crosstalk_oe_eo`):** $`\mathbb{F}_2^2`$-graded pointwise algebra $`V_a \cdot V_b \subseteq V_{a \oplus b}`$ and exact `0` interference from unknown quadratic display/ISP gamma $`\Phi(z) = c_0 + c_1 z + c_2 z^2`$ + symmetric PSF $`h`$ on $`V_{1,0} \leftrightarrow V_{0,1}`$ |
| [AirgapBounds/CyclicGhost.lean](AirgapBounds/CyclicGhost.lean) | **Theorem `04` (`three_phase_cyclic_exposure_ghost_separation`):** Exact orthogonal separation of consecutive frame triples $`(F_{t-1}, F_t, F_{t+1})`$ under $`t \bmod 3`$ cyclic scheduling and arbitrary LCD-ghost + exposure-blend weights $`(\beta,\, \mathrm{scale} - \alpha - \beta,\, \alpha)`$ |
| [AirgapBounds/SumFinLemmas.lean](AirgapBounds/SumFinLemmas.lean) | Pure `Init`-only finite-sum (`sumRange`, `sumFin`), Fubini sum-exchange, reflection-bijection (`rev64`), `Int.tdiv` odd-symmetry, and $`64 \times 64`$ parity-orthogonality lemmas |
| [AirgapBounds/EvenEnvelope.lean](AirgapBounds/EvenEnvelope.lean) | **Theorem `05` (`even_envelope_v00_klein_parity_closure`):** Master $`V_{0,0}`$ even-envelope headroom & Klein-parity closure over $`\mathbb{Z}^{64 \times 64}`$ (`Q12` rail safety, linear/concave unification, $`V_{0,0}`$ envelope, `60 Hz` cross-grade orthogonality, dyadic block mean conservation, and parent-independent child-difference sign) |
| [AirgapBounds/ConcaveTube.lean](AirgapBounds/ConcaveTube.lean) | **Theorems `06..07` (`astra_concave_split_q12_bounds_and_variance`, `gamma_tube_minimum_fine_headroom_floor`):** Concave child-mean split `[0, 4096]` rail safety & Bernoulli detail-energy bound, plus arbitrary-depth $`[-\gamma_c, +\gamma_c]`$ coarse tube invariance and $`4096 - \gamma_c`$ fine-shell `Q12` headroom floor |
| [AirgapBounds/DpwTree4095.lean](AirgapBounds/DpwTree4095.lean) | **Theorem `08` (`dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality`):** Exact `1,365`-square (`2,730` Even + `1,365` Odd = `4,095` non-DC) `60 Hz` `DPW-Tree` DoF completeness, positive norms, universal pairwise orthogonality across all 6 dyadic scales, and arbitrary rolling-shutter row-tear $`\alpha(y)`$ zero cross-talk |
| [AirgapBounds/HeaderStraddle.lean](AirgapBounds/HeaderStraddle.lean) | **Theorem `09` (`klein_parity_header_pair_straddle_invariance`):** Exact `80 × 64` Klein-parity border header bit recovery across both intra-pair $`(2t, 2t+1)`$ and cross-pair straddled $`(2t+1, 2t+2)`$ exposures |
| [AirgapBounds/MinimaxDuality.lean](AirgapBounds/MinimaxDuality.lean) | **Theorem `10` (`minimax_lp_weak_duality_q24`):** Finite-simplex integer minimax LP weak duality ($`v \le u`$) via bilinear Fubini sum exchange |
| [AirgapBounds/LcdGhostPwl5.lean](AirgapBounds/LcdGhostPwl5.lean) | **Theorem `11` (`lcd_ghosting_dfe_and_pwl5_monotonic_inversion`):** Zero Even-refresh leakage under slow-LCD persistence, 2-patch differential step-pilot identification, 1-tap temporal DFE Odd-refresh cancellation, and 5-knot piecewise-linear (`PWL-5`) radiometric inverse LUT knot exactness, `[0, 4096]` bounds, and monotonicity |
| [Challenge.lean](Challenge.lean) | Definition-only specification ledger (`stmt_01 .. stmt_11`), importing `AirgapBounds.Defs` and `AirgapBounds.Fixtures` **only** |
| [Solution.lean](Solution.lean) | Direct `isDefEq` theorem bindings (`sol_01 .. sol_11`) exported for external multi-kernel verification via [comparator.json](comparator.json) |
| [AxiomAudit.lean](AxiomAudit.lean) | Fail-closed compile-time metaprogramming audit enforcing 6 kernel invariants + **11/11** unconditional ground non-vacuity witnesses (`witness_01 .. witness_11`) |
| [formalization.yaml](formalization.yaml) | Machine-readable `formalization.yaml` (`v0.4`) declaration manifest synchronized with [comparator.json](comparator.json) |

---

## 2. Complete Theorem Ledger (`01..11`)

| ID | Theorem (`AirgapBounds.*`) | Module | Core Verified Guarantee |
| :-: | :--- | :--- | :--- |
| `01` | `walsh8_reflection_parity_grading` | `ParityWalsh` | $`R^2 = \mathrm{id}`$, exact $`E_8 = \{0,3,5,6\}`$ / $`O_8 = \{1,2,4,7\}`$ eigenvalue split $`R w_u = \pm w_u`$, $`\langle W_{u,v}, W_{u',v'} \rangle = 64\,\delta_{(u,v),(u',v')}`$, universal orthogonality $`\langle f, g \rangle = 0`$ for $`f \in V_a, g \in V_b`$ ($`a \neq b`$), $`\sum_{a \in \mathbb{F}_2^2} \Pi_a^{(4)} f = 4 f`$, and $`\sigma \le 3`$, $`\ge 2\text{ px}`$ run-length certificate on $`\mathcal{B}_{1,0}, \mathcal{B}_{0,1}, \mathcal{B}_{1,1}`$ |
| `02` | `symmetric_psf_preserves_parity_orthogonality` | `SymmetricPsf` | Every $`(R_x, R_y)`$-commuting $`\mathbb{Z}`$-linear operator $`h`$ satisfies $`h(V_a) \subseteq V_a`$, $`\langle v_b, h(u_a) \rangle = 0`$ ($`a \neq b \in \mathbb{F}_2^2`$), and $`\Pi_a^{(4)}(h f) = h(\Pi_a^{(4)} f)`$; every shift-even 2D PSF $`K(x,y,x',y') = w(\lvert x - x'\rvert, \lvert y - y'\rvert)`$ is $`\mathbb{Z}`$-linear and $`(R_x, R_y)`$-commuting |
| `03` | `quadratic_gamma_zero_crosstalk_oe_eo` | `QuadraticGamma` | Pointwise product grading $`u \in V_a, v \in V_b \Rightarrow u \cdot v \in V_{a \oplus b}`$ ($`u^2 \in V_{0,0}`$, $`c_0 \in V_{0,0}`$, $`u_{1,0} \cdot u_{0,1} \in V_{1,1}`$), proving $`\Pi_{V_{1,0}}^{(4)}(h(\Phi(a_0 u_0 + a_1 u_1))) = 4 c_1 a_0\,h(u_0)`$ and $`\Pi_{V_{0,1}}^{(4)}(h(\Phi(a_0 u_0 + a_1 u_1))) = 4 c_1 a_1\,h(u_1)`$ with exact `0` interference from $`c_0`$ and $`c_2`$ |
| `04` | `three_phase_cyclic_exposure_ghost_separation` | `CyclicGhost` | Under $`\phi(t \bmod 3) \in \{V_{1,0}, V_{0,1}, V_{1,1}\}`$, consecutive triples $`(\phi(t-1), \phi(t), \phi(t+1))`$ are pairwise distinct and disjoint from $`V_{0,0}`$, and $`Y = h(\beta F_{t-1} + (\mathrm{scale} - \alpha - \beta) F_t + \alpha F_{t+1}) + G_{\mathrm{DC}}`$ separates orthogonally with exact `0` cross-frame leakage |
| `05` | `even_envelope_v00_klein_parity_closure` | `EvenEnvelope` | Both $`\Phi_{\mathrm{lin}}(u) = 4096 - \lvert u \rvert`$ and $`\Phi_{\mathrm{quad},g}(u)`$ ($`0 \le g \le 1024`$) satisfy `IsEvenHeadroomQ12` with $`\Phi_{\mathrm{quad},g} \le \Phi_{\mathrm{lin}}`$; for any even `Q12` envelope $`\Phi`$, `dpwStepTdivQ12` and `dpwStepScaledQ12` preserve $`\lvert X \rvert \le 4096`$, $`\Phi(C) \in V_{0,0}`$, $`X \in V_a`$, cross-grade orthogonality ($`a \neq b`$), block-constant mean on zero-sum refinements, and parent-independent child-difference sign |
| `06` | `astra_concave_split_q12_bounds_and_variance` | `ConcaveTube` | For $`m \in [0, 4096]`$ and $`g \in [0, 1024]`$, $`d = \mathrm{tdiv}(4 g m(4096 - m), 4096^2)`$ satisfies $`0 \le m - d`$, $`m + d \le 4096`$, $`(m - d) + (m + d) = 2 m`$, $`m(4096 - m) \le 2048^2`$, and $`m^2 + d^2 \le 4096 m`$ |
| `07` | `gamma_tube_minimum_fine_headroom_floor` | `ConcaveTube` | For $`0 \lt \gamma_c \lt 4096`$ and any arbitrary-depth cascade of valid $`[-\gamma_c, +\gamma_c]`$ concave coarse splits, $`\lvert C_k \rvert \le \gamma_c`$ and fine-shell headroom satisfies $`\Phi_{\mathrm{lin}}(C_k) \ge 4096 - \gamma_c \gt 0`$ |
| `08` | `dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality` | `DpwTree4095` | `1,365` dyadic squares (`2,730` Even + `1,365` Odd = `4,095` non-DC + `1` DC = `64 × 64`), zero DC sum, positive norms ($`2 p^2`$, $`4 p^2`$), universal pairwise orthogonality across all 6 levels, and exact `0` Even/Odd cross-talk under any row-dependent rolling-shutter profile $`\alpha : \mathrm{Fin}\,64 \to \mathbb{Z}`$ and horizontal-even row glare |
| `09` | `klein_parity_header_pair_straddle_invariance` | `HeaderStraddle` | On `80 × 64` Klein-parity border cells, horizontal and vertical half-differences recover $`(b_{\mathrm{even}}, b_{\mathrm{odd}})`$ with positive margin $`5120 \alpha A`$ and $`5120(\mathrm{scale} - \alpha) A`$ across both intra-pair $`(2t, 2t+1)`$ and straddled $`(2t+1, 2t+2)`$ blends |
| `10` | `minimax_lp_weak_duality_q24` | `MinimaxDuality` | Over finite integer simplexes ($`x, y \ge 0`$, $`\sum x = \sum y = S \gt 0`$), $`(\forall i,\, v S \le (Ax)_i)`$ and $`(\forall j,\, (y^\top A)_j \le u S)`$ imply bilinear Fubini equality and $`v \le u`$ |
| `11` | `lcd_ghosting_dfe_and_pwl5_monotonic_inversion` | `LcdGhostPwl5` | Under slow-LCD persistence $`Y = c_A A_t + c_B B_t + c_P B_{t-1} + G_{\mathrm{DC}}`$, Even refresh $`A_t \in V_{1,0}`$ suffers `0` $`B_{t-1}`$ leak, 2-patch differential pilots isolate $`2 A c_P`$, 1-tap DFE recovers $`c_B \langle v_{\mathrm{odd}}, B_t \rangle`$ identically, and the 5-knot `PWL-5` inverse LUT is exact at all 5 knots, bounded in $`[0, 4096]`$, and monotonically non-decreasing |

---

## 3. Key Mathematical Highlights

### 3.1 Center-Reflection Eigenspace Split & $`\ge 2\text{ px}`$ Low-Sequency Modes (`01`)

On $`\{0, \dots, 7\}`$, center reflection $`(\mathrm{rev}_8\,x) = 7 - x = 7 \oplus x`$ flips all three binary address bits. For Sylvester Walsh rows $`w_u(x) = (-1)^{\mathrm{popcount}(u \mathbin{\&} x)}`$, $`u \mathbin{\&} (7 \oplus x) = u \oplus (u \mathbin{\&} x)`$ yields $`w_u(7 - x) = (-1)^{\mathrm{popcount}(u)} w_u(x)`$, partitioning the 8 rows into four even-weight reflection-symmetric rows $`E_8 = \{0, 3, 5, 6\}`$ ($`R w_u = +w_u`$) and four odd-weight reflection-antisymmetric rows $`O_8 = \{1, 2, 4, 7\}`$ ($`R w_u = -w_u`$). Tensor products $`W_{u,v} = w_u \otimes w_v`$ partition $`\mathbb{Z}^{8 \times 8}`$ into four 16-mode pairwise-orthogonal eigenspaces $`V_{0,0}, V_{1,0}, V_{0,1}, V_{1,1}`$ with denominator-free integer projectors

```math
\big(\Pi_a^{(4)} f\big)(x, y) = f(x, y) + s_x f(7 - x, y) + s_y f(x, 7 - y) + s_x s_y f(7 - x, 7 - y), \qquad \sum_{a \in \mathbb{F}_2^2} \Pi_a^{(4)} f = 4 f.
```

Restricting modulation to indices with $`\mathrm{LSB} = 0`$ ($`u, v \in \{0, 2, 4, 6\}`$) selects the 4 lowest-sequency ($`\sigma \le 3`$) modes in each active quadrant ($`\mathcal{B}_{1,0}, \mathcal{B}_{0,1}, \mathcal{B}_{1,1}`$), guaranteeing dyadic $`2 \times 2`$ pixel constancy and minimum run length $`\ge 2\text{ px}`$ across every row and column.

### 3.2 Simultaneous Defocus-PSF & Unknown-Quadratic-Gamma Immunity (`02..03`)

Because $`\lvert (7 - x) - (7 - x') \rvert = \lvert x - x' \rvert`$ on $`\{0, \dots, 7\}`$, every radial or reflection-even spatial blur $`K(x,y,x',y') = w(\lvert x - x'\rvert, \lvert y - y'\rvert)`$ commutes with $`R_x`$ and $`R_y`$ and maps each $`V_a \to V_a`$. Under pointwise multiplication, reflection eigenvalues multiply ($`s_{p \oplus q} = s_p \cdot s_q`$), making $`\bigoplus_{a \in \mathbb{F}_2^2} V_a`$ an $`\mathbb{F}_2^2`$-graded commutative algebra ($`V_a \cdot V_b \subseteq V_{a \oplus b}`$). Expanding $`\Phi(a_0 u_0 + a_1 u_1) = c_0 + c_1(a_0 u_0 + a_1 u_1) + c_2(a_0 u_0 + a_1 u_1)^2`$ for $`u_0 \in V_{1,0}`$ and $`u_1 \in V_{0,1}`$ routes $`c_0 + c_2 a_0^2 u_0^2 + c_2 a_1^2 u_1^2 \in V_{0,0}`$ and $`2 c_2 a_0 a_1 (u_0 \cdot u_1) \in V_{1,1}`$:

```math
\Pi_{V_{1,0}}^{(4)}\!\Big(h\big(\Phi(a_0 u_0 + a_1 u_1)\big)\Big) = 4 c_1 a_0\,h(u_0), \qquad \Pi_{V_{0,1}}^{(4)}\!\Big(h\big(\Phi(a_0 u_0 + a_1 u_1)\big)\Big) = 4 c_1 a_1\,h(u_1),
```

proving exact zero second-order intermodulation cross-talk under simultaneous lens defocus and uncalibrated display/camera quadratic gamma curves.

---

## 4. Reproducing All Verification Gates

```bash
# 1. Strict warning-as-error build + 6-invariant compile-time AxiomAudit (4/4 witnesses)
lake build AirgapBounds Challenge Solution AxiomAudit -KleanArgs=-DwarningAsError=true

# 2. Standalone Lean kernel & leanchecker environment replay
lake env lean -DwarningAsError=true AxiomAudit.lean && lake env lean -DwarningAsError=true Solution.lean
lake env leanchecker AirgapBounds && lake env leanchecker Solution && lake env leanchecker AxiomAudit

# 3. Independent external proof-kernel verification (con-ron --verified)
lake env leanexport Solution -- \
  Solution.sol_01_walsh8_reflection_parity_grading \
  Solution.sol_02_symmetric_psf_preserves_parity_orthogonality \
  Solution.sol_03_quadratic_gamma_zero_crosstalk_oe_eo \
  Solution.sol_04_three_phase_cyclic_exposure_ghost_separation \
  Solution.sol_05_even_envelope_v00_klein_parity_closure \
  Solution.sol_06_astra_concave_split_q12_bounds_and_variance \
  Solution.sol_07_gamma_tube_minimum_fine_headroom_floor \
  Solution.sol_08_dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality \
  Solution.sol_09_klein_parity_header_pair_straddle_invariance \
  Solution.sol_10_minimax_lp_weak_duality_q24 \
  Solution.sol_11_lcd_ghosting_dfe_and_pwl5_monotonic_inversion > /tmp/airgap_cone.export
lake env con-ron --verified /tmp/airgap_cone.export
rm -f /tmp/airgap_cone.export
```
