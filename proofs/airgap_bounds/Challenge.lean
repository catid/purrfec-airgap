/-
  Challenge.lean
  Definition-only specification ledger for `airgap_bounds` (`AIRGAP_1.0`, `4/4` Closure).
  Imports `AirgapBounds.Defs` and `AirgapBounds.Fixtures` ONLY (`0` implementation imports,
  `0` custom postulates, `0` unfinished proof holes). Stores all 4 closed public theorem
  statements (`01..04`) as named `Prop` definitions.
-/

import AirgapBounds.Defs
import AirgapBounds.Fixtures

namespace Challenge

open AirgapBounds

/-- Ledger 01: Exact `E_8 = {0, 3, 5, 6}` / `O_8 = {1, 2, 4, 7}` center-reflection `(R f)[k] = f[7 - k]`
    eigenspace split of 1D `H_8`, inducing 4 pairwise-orthogonal 16-mode subspaces
    `V_{0,0}, V_{1,0}, V_{0,1}, V_{1,1}` of `Z^64`, exact 4-projector decomposition, and
    `B_{1,0}, B_{0,1}, B_{1,1}` low-sequency (`<= 3`) `>= 2 px` run-length certificate. -/
def stmt_01_walsh8_reflection_parity_grading : Prop :=
  (∀ (f : Vec8) (k : Fin 8), reflect1D (reflect1D f) k = f k) ∧
  (kEven8.length = 4 ∧ kOdd8.length = 4 ∧
    (∀ u : Fin 8,
      (u ∈ kEven8 ↔ walshParityBit u = false) ∧
      (u ∈ kOdd8 ↔ walshParityBit u = true))) ∧
  (∀ (u k : Fin 8), reflect1D (walsh1D u) k = paritySign (walshParityBit u) * walsh1D u k) ∧
  (∀ (u v : Fin 8), inner1D (walsh1D u) (walsh1D v) = if u = v then 8 else 0) ∧
  (∀ a : ParityGrade, (modeBasis2D a).length = 16) ∧
  (∀ (u v : Fin 8), inParitySubspace (modeGrade u v) (walsh2D u v)) ∧
  (∀ (u v u' v' : Fin 8),
    inner2D (walsh2D u v) (walsh2D u' v') = if (u, v) = (u', v') then 64 else 0) ∧
  (∀ (a b : ParityGrade) (f g : Cell8),
    a ≠ b → inParitySubspace a f → inParitySubspace b g → inner2D f g = 0) ∧
  (∀ (f : Cell8) (x y : Fin 8),
    projParity4 (false, false) f x y + projParity4 (true, false) f x y +
    projParity4 (false, true) f x y + projParity4 (true, true) f x y = 4 * f x y) ∧
  (∀ (a : ParityGrade) (f : Cell8), inParitySubspace a (projParity4 a f)) ∧
  ((∀ m ∈ kModes10,
      modeGrade m.1 m.2 = (true, false) ∧
      sequency1D m.1 ≤ 3 ∧ sequency1D m.2 ≤ 3 ∧
      minRunGe2_2D (walsh2D m.1 m.2) = true) ∧
   (∀ m ∈ kModes01,
      modeGrade m.1 m.2 = (false, true) ∧
      sequency1D m.1 ≤ 3 ∧ sequency1D m.2 ≤ 3 ∧
      minRunGe2_2D (walsh2D m.1 m.2) = true) ∧
   (∀ m ∈ kModes11,
      modeGrade m.1 m.2 = (true, true) ∧
      sequency1D m.1 ≤ 3 ∧ sequency1D m.2 ≤ 3 ∧
      minRunGe2_2D (walsh2D m.1 m.2) = true))

/-- Ledger 02: For ANY `(R_x, R_y)`-symmetric 2D linear operator `h` commuting with `R_x` and `R_y`,
    `h` maps `V_a -> V_a`, yields `inner2D v (h u) = 0` for all `a != b in F_2^2`, and commutes with
    `projParity4`, with concrete realization for every shift-even / radial 2D spatial PSF kernel. -/
def stmt_02_symmetric_psf_preserves_parity_orthogonality : Prop :=
  (∀ (h : Cell8 → Cell8),
    IsLinearOp2D h → CommutesWithReflections h →
    (∀ (a : ParityGrade) (u : Cell8), inParitySubspace a u → inParitySubspace a (h u)) ∧
    (∀ (a b : ParityGrade) (u v : Cell8),
      a ≠ b → inParitySubspace a u → inParitySubspace b v → inner2D v (h u) = 0) ∧
    (∀ (a : ParityGrade) (f : Cell8) (x y : Fin 8),
      projParity4 a (h f) x y = h (projParity4 a f) x y)) ∧
  (∀ (w : Nat → Nat → Int),
    IsLinearOp2D (applyKernel2D (radialPsfKernel w)) ∧
    CommutesWithReflections (applyKernel2D (radialPsfKernel w)))

/-- Ledger 03: `F_2^2`-graded algebra pointwise multiplication `u in V_a, v in V_b -> u * v in V_{a xor b}`,
    proving that for ANY unknown quadratic display/ISP gamma `Phi(z) = c_0 + c_1 z + c_2 z^2` and ANY
    `(R_x, R_y)`-symmetric linear PSF `h`, projecting `h(Phi(a_0 u_0 + a_1 u_1))` (`u_0 in V_{1,0}`,
    `u_1 in V_{0,1}`) onto `V_{1,0}` and `V_{0,1}` has exact `0` interference from `c_0` and `c_2`
    (self-squares land in `V_{0,0}`, cross-terms in `V_{1,1}`). -/
def stmt_03_quadratic_gamma_zero_crosstalk_oe_eo : Prop :=
  (∀ (a b : ParityGrade) (u v : Cell8),
    inParitySubspace a u → inParitySubspace b v →
    inParitySubspace (gradeXor a b) (cellMul u v)) ∧
  (∀ (a : ParityGrade) (u : Cell8),
    inParitySubspace a u → inParitySubspace (false, false) (cellMul u u)) ∧
  (∀ (c0 : Int), inParitySubspace (false, false) (cellConst c0)) ∧
  (∀ (h : Cell8 → Cell8) (c0 c1 c2 a0 a1 : Int) (u0 u1 : Cell8),
    IsLinearOp2D h → CommutesWithReflections h →
    inParitySubspace (true, false) u0 →
    inParitySubspace (false, true) u1 →
    (∀ x y : Fin 8,
      projParity4 (true, false) (h (applyQuadGamma c0 c1 c2 (cellLinComb2 a0 u0 a1 u1))) x y =
      4 * (c1 * a0) * h u0 x y) ∧
    (∀ x y : Fin 8,
      projParity4 (false, true) (h (applyQuadGamma c0 c1 c2 (cellLinComb2 a0 u0 a1 u1))) x y =
      4 * (c1 * a1) * h u1 x y) ∧
    (∀ x y : Fin 8,
      projParity4 (true, true) (h (applyQuadGamma c0 c1 c2 (cellLinComb2 a0 u0 a1 u1))) x y =
      4 * (2 * c2 * a0 * a1) * h (cellMul u0 u1) x y) ∧
    (∀ v10 : Cell8, inParitySubspace (true, false) v10 →
      inner2D v10 (h (applyQuadGamma c0 c1 c2 (cellLinComb2 a0 u0 a1 u1))) =
      (c1 * a0) * inner2D v10 (h u0)) ∧
    (∀ v01 : Cell8, inParitySubspace (false, true) v01 →
      inner2D v01 (h (applyQuadGamma c0 c1 c2 (cellLinComb2 a0 u0 a1 u1))) =
      (c1 * a1) * inner2D v01 (h u1)))

/-- Ledger 04: Under `t mod 3` cyclic subspace assignment `(V_{1,0}, V_{0,1}, V_{1,1})`, every triple
    of consecutive frames `(F_{t-1}, F_t, F_{t+1})` occupies three mutually orthogonal non-DC subspaces,
    and any linear mixture `(beta, scale - alpha - beta, alpha)` (LCD ghost + exposure blend, including
    `scale = 1` -> `(beta, 1 - alpha - beta, alpha)`) blurred by any symmetric PSF `h` plus `V_{0,0}` DC
    glare `gDc` decomposes orthogonally onto `(V_{1,0}, V_{0,1}, V_{1,1})` with exact zero cross-frame leakage. -/
def stmt_04_three_phase_cyclic_exposure_ghost_separation : Prop :=
  (∀ t : Nat,
    cyclicGrade3 t ≠ (false, false) ∧
    cyclicGrade3 t ≠ cyclicGrade3 (t + 1) ∧
    cyclicGrade3 (t + 1) ≠ cyclicGrade3 (t + 2) ∧
    cyclicGrade3 t ≠ cyclicGrade3 (t + 2)) ∧
  (∀ t : Nat, 1 ≤ t →
    cyclicGrade3 (t - 1) ≠ cyclicGrade3 t ∧
    cyclicGrade3 t ≠ cyclicGrade3 (t + 1) ∧
    cyclicGrade3 (t - 1) ≠ cyclicGrade3 (t + 1)) ∧
  (∀ (t : Nat) (h : Cell8 → Cell8) (scale alpha beta : Int) (fPrev fCurr fNext gDc : Cell8),
    1 ≤ t →
    IsLinearOp2D h → CommutesWithReflections h →
    inParitySubspace (cyclicGrade3 (t - 1)) fPrev →
    inParitySubspace (cyclicGrade3 t) fCurr →
    inParitySubspace (cyclicGrade3 (t + 1)) fNext →
    inParitySubspace (false, false) gDc →
    (∀ x y : Fin 8,
      projParity4 (cyclicGrade3 (t - 1))
        (cellAdd (h (cellLinComb3 beta fPrev (scale - alpha - beta) fCurr alpha fNext)) gDc) x y =
      4 * beta * h fPrev x y) ∧
    (∀ x y : Fin 8,
      projParity4 (cyclicGrade3 t)
        (cellAdd (h (cellLinComb3 beta fPrev (scale - alpha - beta) fCurr alpha fNext)) gDc) x y =
      4 * (scale - alpha - beta) * h fCurr x y) ∧
    (∀ x y : Fin 8,
      projParity4 (cyclicGrade3 (t + 1))
        (cellAdd (h (cellLinComb3 beta fPrev (scale - alpha - beta) fCurr alpha fNext)) gDc) x y =
      4 * alpha * h fNext x y) ∧
    (∀ vPrev : Cell8, inParitySubspace (cyclicGrade3 (t - 1)) vPrev →
      inner2D vPrev
        (cellAdd (h (cellLinComb3 beta fPrev (scale - alpha - beta) fCurr alpha fNext)) gDc) =
      beta * inner2D vPrev (h fPrev)) ∧
    (∀ vCurr : Cell8, inParitySubspace (cyclicGrade3 t) vCurr →
      inner2D vCurr
        (cellAdd (h (cellLinComb3 beta fPrev (scale - alpha - beta) fCurr alpha fNext)) gDc) =
      (scale - alpha - beta) * inner2D vCurr (h fCurr)) ∧
    (∀ vNext : Cell8, inParitySubspace (cyclicGrade3 (t + 1)) vNext →
      inner2D vNext
        (cellAdd (h (cellLinComb3 beta fPrev (scale - alpha - beta) fCurr alpha fNext)) gDc) =
      alpha * inner2D vNext (h fNext)))


/-- Ledger `05`: Master `V_{0,0}` Even-Envelope Headroom & Klein-Parity Closure Theorem (`Q12`). -/
def stmt_05_even_envelope_v00_klein_parity_closure : Prop :=
  IsEvenHeadroomQ12 phiLinearQ12 ∧
  (∀ g : Int, 0 ≤ g → g ≤ 1024 →
    IsEvenHeadroomQ12 (phiConcaveQ12 g) ∧ (∀ u : Int, phiConcaveQ12 g u ≤ phiLinearQ12 u)) ∧
  (∀ (phi : Int → Int), IsEvenHeadroomQ12 phi →
    (∀ (c f : Cell64) (x y : Fin 64),
      ((c x y).natAbs : Int) ≤ 4096 → ((f x y).natAbs : Int) ≤ 4096 →
      (((dpwStepTdivQ12 phi c f x y).natAbs : Int) ≤ 4096 ∧
       ((dpwStepScaledQ12 phi c f x y).natAbs : Int) ≤ 4096 * 4096)) ∧
    (∀ (a : ParityGrade) (c : Cell64),
      inParitySubspace64 a c →
      inParitySubspace64 (false, false) (fun x y => phi (c x y))) ∧
    (∀ (a : ParityGrade) (c f : Cell64),
      inParitySubspace64 a c → inParitySubspace64 a f →
      inParitySubspace64 a (dpwStepTdivQ12 phi c f) ∧
      inParitySubspace64 a (dpwStepScaledQ12 phi c f)) ∧
    (∀ (a b : ParityGrade) (c f g : Cell64),
      a ≠ b → inParitySubspace64 a c → inParitySubspace64 a f → inParitySubspace64 b g →
      inner64 (dpwStepTdivQ12 phi c f) g = 0 ∧
      inner64 (dpwStepScaledQ12 phi c f) g = 0) ∧
    (∀ (x0 y0 w h : Nat) (c0 : Int) (c f : Cell64),
      (∀ x y : Fin 64, x0 ≤ x.val → x.val < x0 + w → y0 ≤ y.val → y.val < y0 + h → c x y = c0) →
      x0 + w ≤ 64 → y0 + h ≤ 64 →
      blockSum64 x0 y0 w h f = 0 →
      blockSum64 x0 y0 w h (dpwStepScaledQ12 phi c f) = (w : Int) * (h : Int) * (4096 * c0)) ∧
    (∀ (c0 e : Int),
      0 < phi c0 → (e = 1 ∨ e = -1) →
      let diff := (c0 + e * phi c0) - (c0 - e * phi c0)
      diff = 2 * e * phi c0 ∧ (0 < diff ↔ e = 1)))

/-- Ledger `06`: `[0, 4096]` Concave Child-Mean Split Rail Safety & Quadratic Energy Bound. -/
def stmt_06_astra_concave_split_q12_bounds_and_variance : Prop :=
  ∀ (m g : Int),
    0 ≤ m → m ≤ 4096 → 0 ≤ g → g ≤ 1024 →
    let d := concaveSplitDeltaQ12 g m
    0 ≤ d ∧
    d ≤ m ∧
    d ≤ 4096 - m ∧
    0 ≤ m - d ∧
    m + d ≤ 4096 ∧
    (m - d) + (m + d) = 2 * m ∧
    m * (4096 - m) ≤ 2048 * 2048 ∧
    (m - d) * (m - d) + (m + d) * (m + d) = 2 * (m * m + d * d) ∧
    m * m + d * d ≤ 4096 * m

/-- Ledger `07`: Arbitrary-Depth Inner `[-gamma_c, +gamma_c]` Concave Tube & Fine Headroom Floor. -/
def stmt_07_gamma_tube_minimum_fine_headroom_floor : Prop :=
  ∀ (gamma : Int) (steps : List (Int × Int)) (c0 : Int),
    0 < gamma → gamma < 4096 →
    (c0.natAbs : Int) ≤ gamma →
    (∀ p ∈ steps, 0 ≤ p.1 ∧ p.1 ≤ 1024 ∧ (p.2 = 1 ∨ p.2 = -1)) →
    let ck := tubeCascadeQ12 gamma steps c0
    (ck.natAbs : Int) ≤ gamma ∧
    4096 - gamma ≤ phiLinearQ12 ck ∧
    0 < phiLinearQ12 ck

/-- Ledger `08`: `4,095`-DoF (`2,730 + 1,365`) `60 Hz` `DPW-Tree` Completeness & Rolling-Tear Zero Cross-Talk. -/
def stmt_08_dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality : Prop :=
  totalDpwSquares = 1365 ∧
  2 * totalDpwSquares + totalDpwSquares = 4095 ∧
  4095 + 1 = 64 * 64 ∧
  (∀ m : DpwModeIdx, validDpwMode m →
    inner64 cellOne64 (dpwMode64 m) = 0 ∧
    inner64 (dpwMode64 m) (dpwMode64 m) = dpwModeNormSq m ∧
    0 < dpwModeNormSq m) ∧
  (∀ m1 m2 : DpwModeIdx, validDpwMode m1 → validDpwMode m2 → m1 ≠ m2 →
    inner64 (dpwMode64 m1) (dpwMode64 m2) = 0) ∧
  (∀ (alpha : Fin 64 → Int) (scale : Int) (uEven uOdd gRow vEven : Cell64),
    hasHorizParity64 true uEven →
    hasHorizParity64 false uOdd →
    hasHorizParity64 false gRow →
    hasHorizParity64 true vEven →
    rowWeightedInner64 alpha uEven uOdd = 0 ∧
    inner64 vEven (fun x y => alpha y * uEven x y + (scale - alpha y) * uOdd x y + gRow x y) =
      inner64 vEven (fun x y => alpha y * uEven x y))

/-- Ledger `09`: `80 x 64` Klein-Parity Border Header Intra-Pair & Cross-Pair Straddle Invariance. -/
def stmt_09_klein_parity_header_pair_straddle_invariance : Prop :=
  ∀ (scale alpha amp dc : Int) (be bo beNext : Bool),
    0 < amp → 0 < alpha → alpha < scale →
    let yIntra := blendHeaderCell alpha (encodeHeaderEvenBit amp be)
                    (scale - alpha) (encodeHeaderOddBit amp bo) dc
    let yStrad := blendHeaderCell alpha (encodeHeaderOddBit amp bo)
                    (scale - alpha) (encodeHeaderEvenBit amp beNext) dc
    demodHeaderEven yIntra = 5120 * (alpha * amp) * bitSign be ∧
    demodHeaderOdd  yIntra = 5120 * ((scale - alpha) * amp) * bitSign bo ∧
    (0 < demodHeaderEven yIntra ↔ be = true) ∧
    (0 < demodHeaderOdd  yIntra ↔ bo = true) ∧
    demodHeaderEven yStrad = 5120 * ((scale - alpha) * amp) * bitSign beNext ∧
    demodHeaderOdd  yStrad = 5120 * (alpha * amp) * bitSign bo ∧
    (0 < demodHeaderEven yStrad ↔ beNext = true) ∧
    (0 < demodHeaderOdd  yStrad ↔ bo = true)

/-- Ledger `10`: Finite-Simplex Integer Minimax LP Weak Duality (`priceBound`). -/
def stmt_10_minimax_lp_weak_duality_q24 : Prop :=
  ∀ {M N : Nat} (A : Fin M → Fin N → Int) (x : Fin N → Int) (y : Fin M → Int) (S v u : Int),
    0 < S →
    (∀ j : Fin N, 0 ≤ x j) →
    (∀ i : Fin M, 0 ≤ y i) →
    sumFin x = S →
    sumFin y = S →
    (∀ i : Fin M, v * S ≤ sumFin (fun j : Fin N => A i j * x j)) →
    (∀ j : Fin N, sumFin (fun i : Fin M => y i * A i j) ≤ u * S) →
    let val := sumFin (fun i : Fin M => y i * sumFin (fun j : Fin N => A i j * x j))
    val = sumFin (fun j : Fin N => sumFin (fun i : Fin M => y i * A i j) * x j) ∧
    v * (S * S) ≤ val ∧
    val ≤ u * (S * S) ∧
    v ≤ u


/-- Ledger `11`: Slow-LCD Intra-Parity Ghosting 1-Tap DFE Cancellation + 2-Patch Pilot & Zero-Parameter 5-Knot PWL Radiometric Inverse LUT Monotonicity (`Q12`). -/
def stmt_11_lcd_ghosting_dfe_and_pwl5_monotonic_inversion : Prop :=
  (∀ (cA cB cP : Int) (aCurr bCurr bPrev gDc vEven vOdd : Cell64),
    inParitySubspace64 (true, false) aCurr →
    inParitySubspace64 (false, true) bCurr →
    inParitySubspace64 (false, true) bPrev →
    inParitySubspace64 (false, false) gDc →
    inParitySubspace64 (true, false) vEven →
    inParitySubspace64 (false, true) vOdd →
    let yObs := lcdGhostPairObs64 cA aCurr cB bCurr cP bPrev gDc
    inner64 vEven yObs = cA * inner64 vEven aCurr ∧
    lcdGhostDfeDemod64 vOdd yObs bPrev cP = cB * inner64 vOdd bCurr) ∧
  (∀ (amp cP dc : Int),
    ((dc + cP * amp) - (dc - cP * amp)) = 2 * amp * cP) ∧
  (∀ (k : Pwl5Knots), validPwl5Knots k →
    (pwl5InvQ12 k k.knot0 = 0 ∧
     pwl5InvQ12 k k.knot1 = 1024 ∧
     pwl5InvQ12 k k.knot2 = 2048 ∧
     pwl5InvQ12 k k.knot3 = 3072 ∧
     pwl5InvQ12 k k.knot4 = 4096) ∧
    (∀ z : Int, 0 ≤ pwl5InvQ12 k z ∧ pwl5InvQ12 k z ≤ 4096) ∧
    (∀ z1 z2 : Int, z1 ≤ z2 → pwl5InvQ12 k z1 ≤ pwl5InvQ12 k z2))

end Challenge
