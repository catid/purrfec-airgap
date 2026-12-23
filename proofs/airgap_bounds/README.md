# `airgap_bounds` — Zero-Mathlib Lean 4 Formal Verification Suite for `AIRGAP_1.0`

`airgap_bounds` is a self-contained, **Zero-Mathlib (`Init`-only)** Lean 4 (`leanprover/lean4:v4.35.0-rc2`) formal proof package verifying all **4** foundational reflection-parity 2D Walsh modulation, optical defocus-PSF invariance, $`\mathbb{F}_2^2`$-graded unknown-quadratic-gamma immunity, and 3-phase cyclic exposure-blend + LCD-ghost orthogonal separation theorems underlying `purrfec-airgap` (`AIRGAP_1.0`).

Every theorem is checked over exact integer arithmetic (`Int`, zero floating-point approximations) with **`0` external dependencies** (`packages = []` in [lake-manifest.json](lake-manifest.json)), **`0` `sorry`**, **`0` custom axioms** (only Lean's standard kernel foundations `{propext, Quot.sound, Classical.choice}`), and **`0` compiler-trust reductions** (`0` `native_decide` / `Lean.ofReduceBool` / `Lean.trustCompiler`), and is independently verified by `leanchecker` and `con-ron --verified`.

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
| [Challenge.lean](Challenge.lean) | Definition-only specification ledger (`stmt_01 .. stmt_04`), importing `AirgapBounds.Defs` and `AirgapBounds.Fixtures` **only** |
| [Solution.lean](Solution.lean) | Direct `isDefEq` theorem bindings (`sol_01 .. sol_04`) exported for external multi-kernel verification via [comparator.json](comparator.json) |
| [AxiomAudit.lean](AxiomAudit.lean) | Fail-closed compile-time metaprogramming audit enforcing 6 kernel invariants + **4/4** unconditional ground non-vacuity witnesses (`witness_01 .. witness_04`) |
| [formalization.yaml](formalization.yaml) | Machine-readable `formalization.yaml` (`v0.4`) declaration manifest synchronized with [comparator.json](comparator.json) |

---

## 2. Complete Theorem Ledger (`01..04`)

| ID | Theorem (`AirgapBounds.*`) | Module | Core Verified Guarantee |
| :-: | :--- | :--- | :--- |
| `01` | `walsh8_reflection_parity_grading` | `ParityWalsh` | $`R^2 = \mathrm{id}`$, exact $`E_8 = \{0,3,5,6\}`$ / $`O_8 = \{1,2,4,7\}`$ eigenvalue split $`R w_u = \pm w_u`$, $`\langle W_{u,v}, W_{u',v'} \rangle = 64\,\delta_{(u,v),(u',v')}`$, universal orthogonality $`\langle f, g \rangle = 0`$ for $`f \in V_a, g \in V_b`$ ($`a \neq b`$), $`\sum_{a \in \mathbb{F}_2^2} \Pi_a^{(4)} f = 4 f`$, and $`\sigma \le 3`$, $`\ge 2\text{ px}`$ run-length certificate on $`\mathcal{B}_{1,0}, \mathcal{B}_{0,1}, \mathcal{B}_{1,1}`$ |
| `02` | `symmetric_psf_preserves_parity_orthogonality` | `SymmetricPsf` | Every $`(R_x, R_y)`$-commuting $`\mathbb{Z}`$-linear operator $`h`$ satisfies $`h(V_a) \subseteq V_a`$, $`\langle v_b, h(u_a) \rangle = 0`$ ($`a \neq b \in \mathbb{F}_2^2`$), and $`\Pi_a^{(4)}(h f) = h(\Pi_a^{(4)} f)`$; every shift-even 2D PSF $`K(x,y,x',y') = w(\lvert x - x'\rvert, \lvert y - y'\rvert)`$ is $`\mathbb{Z}`$-linear and $`(R_x, R_y)`$-commuting |
| `03` | `quadratic_gamma_zero_crosstalk_oe_eo` | `QuadraticGamma` | Pointwise product grading $`u \in V_a, v \in V_b \Rightarrow u \cdot v \in V_{a \oplus b}`$ ($`u^2 \in V_{0,0}`$, $`c_0 \in V_{0,0}`$, $`u_{1,0} \cdot u_{0,1} \in V_{1,1}`$), proving $`\Pi_{V_{1,0}}^{(4)}(h(\Phi(a_0 u_0 + a_1 u_1))) = 4 c_1 a_0\,h(u_0)`$ and $`\Pi_{V_{0,1}}^{(4)}(h(\Phi(a_0 u_0 + a_1 u_1))) = 4 c_1 a_1\,h(u_1)`$ with exact `0` interference from $`c_0`$ and $`c_2`$ |
| `04` | `three_phase_cyclic_exposure_ghost_separation` | `CyclicGhost` | Under $`\phi(t \bmod 3) \in \{V_{1,0}, V_{0,1}, V_{1,1}\}`$, consecutive triples $`(\phi(t-1), \phi(t), \phi(t+1))`$ are pairwise distinct and disjoint from $`V_{0,0}`$, and $`Y = h(\beta F_{t-1} + (\mathrm{scale} - \alpha - \beta) F_t + \alpha F_{t+1}) + G_{\mathrm{DC}}`$ separates orthogonally with exact `0` cross-frame leakage |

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
  Solution.sol_04_three_phase_cyclic_exposure_ghost_separation > /tmp/airgap_cone.export
lake env con-ron --verified /tmp/airgap_cone.export
rm -f /tmp/airgap_cone.export
```
