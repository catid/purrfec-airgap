# AirGap proofs in Lean 4

Take two rows of pixels, `(3, 5, 5, 3)` and `(2, 1, −1, −2)`. What happens if you measure the first pattern with a detector matched to the second?

```text
3 × 2 + 5 × 1 + 5 × (−1) + 3 × (−2) = 6 + 5 − 5 − 6 = 0
```

**The two sides cancel in pairs.** The first row stays the same in a mirror and the second changes sign. Any common row weight preserves that sum, but changing just the leftmost weight can break the cancellation.

This is the idea behind the row-weighted part of theorem 08. The `airgap_bounds` package proves eleven results about integer models of light, patterns and decoding. The [codec guide](../../codec_details.md) shows which patterns AirGap actually draws, and the [mathematical guide](../../math.md) relates the models to the receiver.

[Run the proofs](#how-do-i-check-the-proofs) · [Theorem ledger](#which-statements-are-checked) · [Find a proof](#where-is-the-proof-of-each-result) · [Assumptions](#when-do-the-hypotheses-matter) · [Audit](#what-does-the-audit-check)

## How do I check the proofs?

Use the toolchain pinned in [lean-toolchain](lean-toolchain), `leanprover/lean4:v4.35.0-rc2`. The package uses Lean's own libraries. The [Lake manifest](lake-manifest.json) lists no external packages.

Run from the repository root with Lean and Lake available.

```bash
cd proofs/airgap_bounds
lake build AirgapBounds Challenge Solution AxiomAudit -KleanArgs=-DwarningAsError=true
lake env lean -DwarningAsError=true Solution.lean
lake env lean -DwarningAsError=true AxiomAudit.lean
```

The build checks the statements, proofs, bindings and audit. The last command explicitly runs the audit even when Lake already has the build outputs. Check the exit status because a successful standalone check can be silent.

<details>
<summary>How can I replay the compiled declarations?</summary>

From the same package directory, run the toolchain's `leanchecker` after the build.

```bash
lake env leanchecker AirgapBounds
lake env leanchecker Solution
lake env leanchecker AxiomAudit
```

The [comparator configuration](comparator.json) lists the module names, fully qualified theorems and permitted axioms. The declaration list in [formalization.yaml](formalization.yaml) maps them to modules. For the precise proposition being checked, follow [Challenge.lean](Challenge.lean).

</details>

<details>
<summary>Can I check the proofs with a second checker?</summary>

Yes. With `leanexport` and `con-ron` available in the Lake environment, export the eleven `Solution.sol_` theorems and their dependencies. Run these commands in Bash from the package directory after the build.

```bash
set -eo pipefail
sed -n 's/^theorem \(sol_[0-9][0-9]_[[:alnum:]_]*\) .*/Solution.\1/p' Solution.lean |
  xargs lake env leanexport Solution -- > .lake/build/airgap.ndjson
lake env con-ron --verified .lake/build/airgap.ndjson
```

The first command in the pipeline selects the theorem names directly from [Solution.lean](Solution.lean). The verified checker accepted 2,784 declarations with the pinned toolchain. This includes the dependencies of all eleven proofs.

</details>

## Which statements are checked?

A **parity class** specifies whether each center reflection, horizontal or vertical, preserves or negates a pattern. For example, $`V_{1,0}`$ changes sign in the horizontal coordinate and remains unchanged in the vertical coordinate. $`V_{0,0}`$ can include nonconstant, mirror-symmetric glare.

| ID | Theorem in `AirgapBounds` | What follows under its hypotheses |
| --- | --- | --- |
| 01 | `walsh8_reflection_parity_grading` | Walsh rows split by reflection. Four orthogonal classes have 16 modes each. The integer projections sum to four times the input. Selected modes have runs of at least two pixels. |
| 02 | `symmetric_psf_preserves_parity_orthogonality` | A linear blur that commutes with both reflections preserves each class and commutes with its projection. |
| 03 | `quadratic_gamma_zero_crosstalk_oe_eo` | Products combine classes by XOR. For the two specified inputs, constant and quadratic terms vanish from their two projections after a symmetric linear blur. |
| 04 | `three_phase_cyclic_exposure_ghost_separation` | Three consecutive signals in distinct cyclic classes separate after symmetric linear blur and the addition of reflection-even glare. Each retains its weight. |
| 05 | `even_envelope_v00_klein_parity_closure` | A bounded even envelope preserves range and common parity. The scaled update preserves block means for zero-sum detail. Positive headroom preserves the split sign. |
| 06 | `astra_concave_split_q12_bounds_and_variance` | The two children stay in [0, 4096], average to their parent and satisfy `m² + d² ≤ 4096m`. |
| 07 | `gamma_tube_minimum_fine_headroom_floor` | Any finite sequence of admissible splits stays within radius `γ` and leaves at least `4096 − γ` of linear headroom. |
| 08 | `dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality` | The six levels give 4095 orthogonal, nonzero, zero-mean modes. Opposite horizontal parities remain orthogonal under row weights. |
| 09 | `klein_parity_header_pair_straddle_invariance` | The 80 × 64 model cell recovers both signs across either pair boundary for positive amplitude and two strictly positive weights. |
| 10 | `minimax_lp_weak_duality_q24` | Feasible finite integer row and column bounds with equal positive total weight imply `v ≤ u`. |
| 11 | `lcd_ghosting_dfe_and_pwl5_monotonic_inversion` | A known previous contribution cancels in the model. Differential pilots isolate its coefficient times a known factor. The five-knot inverse is bounded, monotone and exact at the knots. |

## Where is the proof of each result?

For 06, start at [`Challenge.stmt_06_astra_concave_split_q12_bounds_and_variance`](Challenge.lean#L178). Follow [`Solution.sol_06_astra_concave_split_q12_bounds_and_variance`](Solution.lean#L33) to [the theorem in `ConcaveTube`](AirgapBounds/ConcaveTube.lean#L15). The names follow the same pattern for all eleven entries.

| ID | Proof module | What to inspect |
| --- | --- | --- |
| 01 | [ParityWalsh](AirgapBounds/ParityWalsh.lean#L299) | Reflection, Walsh inner products and scaled projections |
| 02 | [SymmetricPsf](AirgapBounds/SymmetricPsf.lean#L171) | Operators and a kernel defined by absolute coordinate differences |
| 03 | [QuadraticGamma](AirgapBounds/QuadraticGamma.lean#L84) | Which products survive each projection |
| 04 | [CyclicGhost](AirgapBounds/CyclicGhost.lean#L63) | The three coefficients after projection |
| 05 | [EvenEnvelope](AirgapBounds/EvenEnvelope.lean#L100) | Scaled arithmetic versus division toward zero |
| 06, 07 | [ConcaveTube](AirgapBounds/ConcaveTube.lean) | A single split and induction over a list of splits |
| 08 | [DpwTree4095](AirgapBounds/DpwTree4095.lean#L362) | Valid mode addresses, norms and weighted row sums |
| 09 | [HeaderStraddle](AirgapBounds/HeaderStraddle.lean#L124) | The order of the two positive exposure weights |
| 10 | [MinimaxDuality](AirgapBounds/MinimaxDuality.lean#L13) | Two orders of summation and the common scale |
| 11 | [LcdGhostPwl5](AirgapBounds/LcdGhostPwl5.lean#L60) | Known ghost subtraction and ordered calibration knots |

[Defs.lean](AirgapBounds/Defs.lean) defines the mathematical objects and [Fixtures.lean](AirgapBounds/Fixtures.lean) gives the index sets and selected Walsh pairs. [SumFinLemmas.lean](AirgapBounds/SumFinLemmas.lean) supplies finite-sum and reflection lemmas. [AirgapBounds.lean](AirgapBounds.lean) imports the proof modules.

## When do the hypotheses matter?

### Why does a projection have a factor of four?

Reflect an eight-sample row by replacing $`x`$ with $`7-x`$. This complements all three index bits. For the Sylvester Walsh row $`w_u(x)=(-1)^{\operatorname{popcount}(u\mathbin{\&}x)}`$, the sign change is $`(-1)^{\operatorname{popcount}(u)}`$.

Rows 0, 3, 5 and 6 are even under reflection. Rows 1, 2, 4 and 7 are odd.

For signs $`s_x,s_y\in\{-1,1\}`$, the integer projection adds four reflected copies with signs.

```math
P_s f=f+s_xR_xf+s_yR_yf+s_xs_yR_xR_yf,
\qquad \sum_s P_s f=4f.
```

An input already in the chosen class gives four copies of itself. This avoids division in the integer model. A blur that commutes with the reflections leaves this reasoning intact, although it may attenuate the desired signal.

#### Which nonlinear terms disappear in theorem 03?

Take $`u\in V_{1,0}`$ and $`v\in V_{0,1}`$. Squaring either one makes it even in both coordinates. Their product changes sign in both. In

```math
c_0+c_1(au+bv)+c_2(a^2u^2+2abuv+b^2v^2)
```

only the linear terms contribute to the original two classes after a reflection-commuting linear blur. The third term can still contribute to other classes. An arbitrary camera response, a shifted crop or general clipping falls outside this identity.

### Does a safe split always create detail?

No. In theorem 06, use $`0\le m\le4096`$, $`0\le g\le1024`$ and

```math
d=\left\lfloor\frac{4gm(4096-m)}{4096^2}\right\rfloor .
```

With $`m=2048`$ and $`g=1024`$, we get $`d=1024`$. The children 1024 and 3072 average to 2048. At either endpoint, or with zero gain, $`d=0`$ is allowed.

In theorem 07, $`0\lt\gamma\lt4096`$ is a bound on the coarse signal magnitude, distinct from a display's power-law exponent.

In theorem 05 the block-sum identity uses `dpwStepScaledQ12`, a constant parent across the block and zero-sum detail. The range and parity results cover both that scaled expression and `dpwStepTdivQ12`, which divides toward zero.

### How do 4095 modes fit a 64 × 64 tile?

The six levels have $`1+4+16+64+256+1024=1365`$ squares. Each contributes a horizontal difference in the top half, another in the bottom half and one vertical difference. Their squared norms for a square of side $`2p`$ are $`2p^2,2p^2,4p^2`$.

Those 4095 zero-mean patterns plus one constant account for 4096 dimensions. The row-weighted statement in 08 assumes opposite horizontal parities, so the cancellation works row by row just as in the opening example. It does not extend to arbitrary pixel weights or every pair of distinct modes under row weighting.

### What does this say about a camera transfer?

Theorems 04 and 09 isolate specific ways of separating blended patterns. In 09 the two margins are proportional to $`5120\alpha A`$ and $`5120(S-\alpha)A`$. The sign claim needs $`A\gt0`$ and $`0\lt\alpha\lt S`$ because a contribution with zero exposure has zero margin.

The running receiver uses eight dynamic collar cells per hub to find timing and estimates the interference it subtracts. Theorem 11 assumes the previous term and coefficient are available exactly, and its five-knot inverse assumes strictly increasing input knots. AirGap's pixel conversion uses a power-law table.

Theorem 10 certifies a bound when both feasible weight vectors are supplied. The proofs leave implementation correctness, camera lock, throughput and file recovery to separate analysis and [tests](../../docs/BENCHMARKS.md).

## What does the audit check?

[Challenge.lean](Challenge.lean) imports only the definitions and fixtures as project dependencies. [Solution.lean](Solution.lean) binds each proposition to its proof. [AxiomAudit.lean](AxiomAudit.lean) checks the following when Lean elaborates its final command.

- The eleven entries are distinct, the proof types agree definitionally with the propositions and the solution bindings match.
- Each entry has a concrete witness, `witness_01` through `witness_11`. The audit checks that it uses the stated theorem and shares definitions with the claim.
- The permitted foundations are `propext`, `Quot.sound` and `Classical.choice`. The audit checks transitive axiom dependencies and rejects proof holes, compiler-trust shortcuts and forbidden declarations in the scanned modules.

[AirGap](../../README.md) · [Equations and bounds](../../math.md) · [Codec details](../../codec_details.md)
