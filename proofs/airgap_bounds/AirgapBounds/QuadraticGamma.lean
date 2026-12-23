/-
  AirgapBounds/QuadraticGamma.lean
  Theorem 03 (`quadratic_gamma_zero_crosstalk_oe_eo`):
    - `F_2^2`-graded pointwise multiplication `u in V_a, v in V_b -> u * v in V_{a xor b}`,
    - Self-squares `u * u in V_{0,0}` and DC constants `c_0 in V_{0,0}`,
    - Exact zero interference from unknown quadratic display/ISP gamma
      `Phi(z) = c_0 + c_1 z + c_2 z^2` followed by any reflection-symmetric linear PSF `h`
      when projecting `h(Phi(a_0 u_0 + a_1 u_1))` (`u_0 in V_{1,0}`, `u_1 in V_{0,1}`)
      onto `V_{1,0}` and `V_{0,1}`, plus exact closed-form `V_{1,1}` cross-modulation.
-/

import AirgapBounds.Defs
import AirgapBounds.Fixtures
import AirgapBounds.ParityWalsh
import AirgapBounds.SymmetricPsf

namespace AirgapBounds

theorem paritySign_xor (p q : Bool) :
    paritySign (xor p q) = paritySign p * paritySign q := by
  cases p <;> cases q <;> decide

theorem gradeXor_self (a : ParityGrade) :
    gradeXor a a = (false, false) := by
  cases a with
  | mk ax ay =>
    cases ax <;> cases ay <;> decide

theorem cellMul_graded (a b : ParityGrade) (u v : Cell8)
    (hu : inParitySubspace a u) (hv : inParitySubspace b v) :
    inParitySubspace (gradeXor a b) (cellMul u v) := by
  constructor
  · intro x y
    dsimp [reflectX, cellMul, gradeXor]
    have hux := hu.1 x y
    have hvx := hv.1 x y
    dsimp [reflectX] at hux hvx
    rw [hux, hvx, paritySign_xor]
    ac_rfl
  · intro x y
    dsimp [reflectY, cellMul, gradeXor]
    have huy := hu.2 x y
    have hvy := hv.2 x y
    dsimp [reflectY] at huy hvy
    rw [huy, hvy, paritySign_xor]
    ac_rfl

theorem cellMul_self_in_v00 (a : ParityGrade) (u : Cell8)
    (hu : inParitySubspace a u) :
    inParitySubspace (false, false) (cellMul u u) := by
  have h := cellMul_graded a a u u hu hu
  rw [gradeXor_self a] at h
  exact h

theorem cellConst_in_v00 (c0 : Int) :
    inParitySubspace (false, false) (cellConst c0) := by
  constructor
  · intro x y; dsimp [reflectX, cellConst, paritySign]; omega
  · intro x y; dsimp [reflectY, cellConst, paritySign]; omega

private theorem quadGamma_pointwise_expand (c0 c1 c2 a0 a1 z0 z1 : Int) :
    quadGamma c0 c1 c2 (a0 * z0 + a1 * z1) =
    ((c0 + (c2 * (a0 * a0)) * (z0 * z0) + (c2 * (a1 * a1)) * (z1 * z1)) + (c1 * a0) * z0) +
    ((c1 * a1) * z1 + (2 * c2 * a0 * a1) * (z0 * z1)) := by
  unfold quadGamma
  rw [Int.mul_add c1 (a0 * z0) (a1 * z1)]
  rw [Int.add_mul (a0 * z0) (a1 * z1) (a0 * z0 + a1 * z1)]
  rw [Int.mul_add (a0 * z0) (a0 * z0) (a1 * z1)]
  rw [Int.mul_add (a1 * z1) (a0 * z0) (a1 * z1)]
  rw [Int.mul_add c2 _ _]
  rw [Int.mul_add c2 ((a0 * z0) * (a0 * z0)) ((a0 * z0) * (a1 * z1))]
  rw [Int.mul_add c2 ((a1 * z1) * (a0 * z0)) ((a1 * z1) * (a1 * z1))]
  have m1 : c1 * (a0 * z0) = (c1 * a0) * z0 := by ac_rfl
  have m2 : c1 * (a1 * z1) = (c1 * a1) * z1 := by ac_rfl
  have m3 : c2 * ((a0 * z0) * (a0 * z0)) = (c2 * (a0 * a0)) * (z0 * z0) := by ac_rfl
  have m4 : c2 * ((a0 * z0) * (a1 * z1)) = (c2 * a0 * a1) * (z0 * z1) := by ac_rfl
  have m5 : c2 * ((a1 * z1) * (a0 * z0)) = (c2 * a0 * a1) * (z0 * z1) := by ac_rfl
  have m6 : c2 * ((a1 * z1) * (a1 * z1)) = (c2 * (a1 * a1)) * (z1 * z1) := by ac_rfl
  have m7 : (2 * c2 * a0 * a1) * (z0 * z1) = 2 * ((c2 * a0 * a1) * (z0 * z1)) := by ac_rfl
  rw [m1, m2, m3, m4, m5, m6, m7]
  omega

/-- Public Theorem 03: `quadratic_gamma_zero_crosstalk_oe_eo` -/
theorem quadratic_gamma_zero_crosstalk_oe_eo :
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
        (c1 * a1) * inner2D v01 (h u1))) := by
  refine ⟨cellMul_graded, cellMul_self_in_v00, cellConst_in_v00, ?_⟩
  intro h c0 c1 c2 a0 a1 u0 u1 hLin hRef hu0 hu1
  let p00 : Cell8 :=
    cellAdd
      (cellAdd (cellConst c0) (cellScale (c2 * (a0 * a0)) (cellMul u0 u0)))
      (cellScale (c2 * (a1 * a1)) (cellMul u1 u1))
  let p10 : Cell8 := cellScale (c1 * a0) u0
  let p01 : Cell8 := cellScale (c1 * a1) u1
  let p11 : Cell8 := cellScale (2 * c2 * a0 * a1) (cellMul u0 u1)
  have hSplit :
      applyQuadGamma c0 c1 c2 (cellLinComb2 a0 u0 a1 u1) =
      cellAdd (cellAdd p00 p10) (cellAdd p01 p11) := by
    funext x y
    dsimp [applyQuadGamma, cellLinComb2, p00, p10, p01, p11, cellAdd, cellScale, cellMul, cellConst]
    exact quadGamma_pointwise_expand c0 c1 c2 a0 a1 (u0 x y) (u1 x y)
  have hp00 : inParitySubspace (false, false) p00 :=
    inParitySubspace_add
      (inParitySubspace_add (cellConst_in_v00 c0)
        (inParitySubspace_scale _ (cellMul_self_in_v00 (true, false) u0 hu0)))
      (inParitySubspace_scale _ (cellMul_self_in_v00 (false, true) u1 hu1))
  have hu01 : inParitySubspace (true, true) (cellMul u0 u1) :=
    cellMul_graded (true, false) (false, true) u0 u1 hu0 hu1
  have hhp00 : inParitySubspace (false, false) (h p00) :=
    linear_reflect_preserves_subspace h hLin hRef (false, false) p00 hp00
  have hhu0 : inParitySubspace (true, false) (h u0) :=
    linear_reflect_preserves_subspace h hLin hRef (true, false) u0 hu0
  have hhu1 : inParitySubspace (false, true) (h u1) :=
    linear_reflect_preserves_subspace h hLin hRef (false, true) u1 hu1
  have hhu01 : inParitySubspace (true, true) (h (cellMul u0 u1)) :=
    linear_reflect_preserves_subspace h hLin hRef (true, true) (cellMul u0 u1) hu01
  have hhp10 : inParitySubspace (true, false) (cellScale (c1 * a0) (h u0)) :=
    inParitySubspace_scale (c1 * a0) hhu0
  have hhp01 : inParitySubspace (false, true) (cellScale (c1 * a1) (h u1)) :=
    inParitySubspace_scale (c1 * a1) hhu1
  have hhp11 : inParitySubspace (true, true) (cellScale (2 * c2 * a0 * a1) (h (cellMul u0 u1))) :=
    inParitySubspace_scale (2 * c2 * a0 * a1) hhu01
  have hRxEq :
      h (applyQuadGamma c0 c1 c2 (cellLinComb2 a0 u0 a1 u1)) =
      cellAdd
        (cellAdd (h p00) (cellScale (c1 * a0) (h u0)))
        (cellAdd (cellScale (c1 * a1) (h u1))
                 (cellScale (2 * c2 * a0 * a1) (h (cellMul u0 u1)))) := by
    rw [hSplit]
    funext x y
    rw [hLin.1 (cellAdd p00 p10) (cellAdd p01 p11) x y,
        hLin.1 p00 p10 x y,
        hLin.1 p01 p11 x y]
    dsimp [p10, p01, p11, cellAdd, cellScale]
    rw [hLin.2 (c1 * a0) u0 x y,
        hLin.2 (c1 * a1) u1 x y,
        hLin.2 (2 * c2 * a0 * a1) (cellMul u0 u1) x y]
  refine ⟨?_, ?_, ?_, ?_, ?_⟩
  · intro x y
    rw [hRxEq, projParity4_add, projParity4_add, projParity4_add]
    rw [projParity4_other (true, false) (false, false) _ (by decide) hhp00 x y]
    rw [projParity4_self (true, false) _ hhp10 x y]
    rw [projParity4_other (true, false) (false, true) _ (by decide) hhp01 x y]
    rw [projParity4_other (true, false) (true, true) _ (by decide) hhp11 x y]
    dsimp [cellScale]
    ac_rfl
  · intro x y
    rw [hRxEq, projParity4_add, projParity4_add, projParity4_add]
    rw [projParity4_other (false, true) (false, false) _ (by decide) hhp00 x y]
    rw [projParity4_other (false, true) (true, false) _ (by decide) hhp10 x y]
    rw [projParity4_self (false, true) _ hhp01 x y]
    rw [projParity4_other (false, true) (true, true) _ (by decide) hhp11 x y]
    dsimp [cellScale]
    have e : 0 + 0 + (4 * ((c1 * a1) * h u1 x y) + 0) = (4 * (c1 * a1)) * h u1 x y := by
      have e1 : 4 * ((c1 * a1) * h u1 x y) = (4 * (c1 * a1)) * h u1 x y := by ac_rfl
      omega
    exact e
  · intro x y
    rw [hRxEq, projParity4_add, projParity4_add, projParity4_add]
    rw [projParity4_other (true, true) (false, false) _ (by decide) hhp00 x y]
    rw [projParity4_other (true, true) (true, false) _ (by decide) hhp10 x y]
    rw [projParity4_other (true, true) (false, true) _ (by decide) hhp01 x y]
    rw [projParity4_self (true, true) _ hhp11 x y]
    dsimp [cellScale]
    have e1 : 4 * ((2 * c2 * a0 * a1) * h (cellMul u0 u1) x y) =
        (4 * (2 * c2 * a0 * a1)) * h (cellMul u0 u1) x y := by ac_rfl
    omega
  · intro v10 hv10
    rw [hRxEq, inner2D_add_right, inner2D_add_right, inner2D_add_right]
    rw [inner2D_orthog_of_ne_grade (true, false) (false, false) v10 _ (by decide) hv10 hhp00]
    rw [inner2D_orthog_of_ne_grade (true, false) (false, true) v10 _ (by decide) hv10 hhp01]
    rw [inner2D_orthog_of_ne_grade (true, false) (true, true) v10 _ (by decide) hv10 hhp11]
    rw [inner2D_scale_right]
    omega
  · intro v01 hv01
    rw [hRxEq, inner2D_add_right, inner2D_add_right, inner2D_add_right]
    rw [inner2D_orthog_of_ne_grade (false, true) (false, false) v01 _ (by decide) hv01 hhp00]
    rw [inner2D_orthog_of_ne_grade (false, true) (true, false) v01 _ (by decide) hv01 hhp10]
    rw [inner2D_orthog_of_ne_grade (false, true) (true, true) v01 _ (by decide) hv01 hhp11]
    rw [inner2D_scale_right]
    omega

end AirgapBounds
