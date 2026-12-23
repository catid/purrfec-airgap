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

end Challenge
