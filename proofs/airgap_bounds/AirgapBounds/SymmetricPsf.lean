/-
  AirgapBounds/SymmetricPsf.lean
  Theorem 02 (`symmetric_psf_preserves_parity_orthogonality`):
    - Any `(R_x, R_y)`-symmetric `Z`-linear 2D operator `h` preserves every reflection-parity
      eigenspace `V_a`, enforces exact zero cross-subspace correlation `inner2D v (h u) = 0`
      for all `a != b in F_2^2`, and commutes with `projParity4`.
    - Every radial / shift-even 2D spatial PSF convolution `applyKernel2D (radialPsfKernel w)`
      (`w(|x - x'|, |y - y'|)`) is `Z`-linear and commutes with `R_x` and `R_y`.
-/

import AirgapBounds.Defs
import AirgapBounds.Fixtures
import AirgapBounds.ParityWalsh

namespace AirgapBounds

theorem inParitySubspace_add {a : ParityGrade} {f g : Cell8}
    (hf : inParitySubspace a f) (hg : inParitySubspace a g) :
    inParitySubspace a (cellAdd f g) := by
  constructor
  · intro x y
    dsimp [reflectX, cellAdd]
    have hfx := hf.1 x y
    have hgx := hg.1 x y
    dsimp [reflectX] at hfx hgx
    rw [hfx, hgx, Int.mul_add]
  · intro x y
    dsimp [reflectY, cellAdd]
    have hfy := hf.2 x y
    have hgy := hg.2 x y
    dsimp [reflectY] at hfy hgy
    rw [hfy, hgy, Int.mul_add]

theorem inParitySubspace_scale {a : ParityGrade} (c : Int) {f : Cell8}
    (hf : inParitySubspace a f) :
    inParitySubspace a (cellScale c f) := by
  constructor
  · intro x y
    dsimp [reflectX, cellScale]
    have hfx := hf.1 x y
    dsimp [reflectX] at hfx
    rw [hfx]
    ac_rfl
  · intro x y
    dsimp [reflectY, cellScale]
    have hfy := hf.2 x y
    dsimp [reflectY] at hfy
    rw [hfy]
    ac_rfl

theorem linear_reflect_preserves_subspace
    (h : Cell8 → Cell8) (hLin : IsLinearOp2D h) (hRef : CommutesWithReflections h)
    (a : ParityGrade) (u : Cell8) (hu : inParitySubspace a u) :
    inParitySubspace a (h u) := by
  constructor
  · intro x y
    rw [← hRef.1 u x y]
    have hEq : reflectX u = cellScale (paritySign a.1) u := by
      funext x' y'
      exact hu.1 x' y'
    rw [hEq, hLin.2 (paritySign a.1) u x y]
  · intro x y
    rw [← hRef.2 u x y]
    have hEq : reflectY u = cellScale (paritySign a.2) u := by
      funext x' y'
      exact hu.2 x' y'
    rw [hEq, hLin.2 (paritySign a.2) u x y]

theorem linear_reflect_commutes_projParity4
    (h : Cell8 → Cell8) (hLin : IsLinearOp2D h) (hRef : CommutesWithReflections h)
    (a : ParityGrade) (f : Cell8) (x y : Fin 8) :
    projParity4 a (h f) x y = h (projParity4 a f) x y := by
  have hDecomp :
      projParity4 a f =
      cellAdd
        (cellAdd f (cellScale (paritySign a.1) (reflectX f)))
        (cellAdd
          (cellScale (paritySign a.2) (reflectY f))
          (cellScale (paritySign a.1 * paritySign a.2) (reflectX (reflectY f)))) := by
    funext x' y'
    dsimp [projParity4, cellAdd, cellScale, reflectX, reflectY]
    omega
  have hRefXY : ∀ x' y' : Fin 8,
      h (reflectX (reflectY f)) x' y' = (h f) (rev8 x') (rev8 y') := by
    intro x' y'
    rw [hRef.1 (reflectY f) x' y']
    dsimp [reflectX]
    rw [hRef.2 f (rev8 x') y']
    rfl
  rw [hDecomp]
  rw [hLin.1 _ _ x y, hLin.1 _ _ x y, hLin.1 _ _ x y]
  rw [hLin.2 _ _ x y, hLin.2 _ _ x y, hLin.2 _ _ x y]
  rw [hRef.1 f x y, hRef.2 f x y, hRefXY x y]
  dsimp [projParity4, reflectX, reflectY]
  omega

private theorem absDiffNat_rev8 (a b : Fin 8) :
    absDiffNat (rev8 a).val (rev8 b).val = absDiffNat a.val b.val := by
  dsimp [rev8, absDiffNat]
  split <;> split <;> omega

theorem radialPsfKernel_isLinear (w : Nat → Nat → Int) :
    IsLinearOp2D (applyKernel2D (radialPsfKernel w)) := by
  constructor
  · intro f g x y
    unfold applyKernel2D cellAdd
    have hOuter : ∀ x' : Fin 8,
        sum8 (fun y' => radialPsfKernel w x y x' y' * (f x' y' + g x' y')) =
        sum8 (fun y' => radialPsfKernel w x y x' y' * f x' y') +
        sum8 (fun y' => radialPsfKernel w x y x' y' * g x' y') := by
      intro x'
      rw [← sum8_add]
      apply sum8_congr
      intro y'
      exact Int.mul_add _ _ _
    rw [sum8_congr hOuter, sum8_add]
  · intro c f x y
    unfold applyKernel2D cellScale
    have hOuter : ∀ x' : Fin 8,
        sum8 (fun y' => radialPsfKernel w x y x' y' * (c * f x' y')) =
        c * sum8 (fun y' => radialPsfKernel w x y x' y' * f x' y') := by
      intro x'
      rw [← sum8_mul_left]
      apply sum8_congr
      intro y'
      ac_rfl
    rw [sum8_congr hOuter, sum8_mul_left]

theorem radialPsfKernel_commutes (w : Nat → Nat → Int) :
    CommutesWithReflections (applyKernel2D (radialPsfKernel w)) := by
  constructor
  · intro f x y
    unfold applyKernel2D reflectX
    calc
      sum8 (fun x' => sum8 (fun y' => radialPsfKernel w x y x' y' * f (rev8 x') y'))
          = sum8 (fun x' => sum8 (fun y' =>
              radialPsfKernel w x y (rev8 x') y' * f (rev8 (rev8 x')) y')) :=
            (sum8_rev8 (fun x' => sum8 (fun y' => radialPsfKernel w x y x' y' * f (rev8 x') y'))).symm
      _ = sum8 (fun x' => sum8 (fun y' => radialPsfKernel w (rev8 x) y x' y' * f x' y')) := by
          apply sum8_congr
          intro x'
          apply sum8_congr
          intro y'
          rw [rev8_involutive]
          dsimp [radialPsfKernel]
          have hEq : absDiffNat x.val (rev8 x').val = absDiffNat (rev8 x).val x'.val := by
            have h1 := absDiffNat_rev8 x (rev8 x')
            rw [rev8_involutive] at h1
            exact h1.symm
          rw [hEq]
  · intro f x y
    unfold applyKernel2D reflectY
    apply sum8_congr
    intro x'
    calc
      sum8 (fun y' => radialPsfKernel w x y x' y' * f x' (rev8 y'))
          = sum8 (fun y' => radialPsfKernel w x y x' (rev8 y') * f x' (rev8 (rev8 y'))) :=
            (sum8_rev8 (fun y' => radialPsfKernel w x y x' y' * f x' (rev8 y'))).symm
      _ = sum8 (fun y' => radialPsfKernel w x (rev8 y) x' y' * f x' y') := by
          apply sum8_congr
          intro y'
          rw [rev8_involutive]
          dsimp [radialPsfKernel]
          have hEq : absDiffNat y.val (rev8 y').val = absDiffNat (rev8 y).val y'.val := by
            have h1 := absDiffNat_rev8 y (rev8 y')
            rw [rev8_involutive] at h1
            exact h1.symm
          rw [hEq]

/-- Public Theorem 02: `symmetric_psf_preserves_parity_orthogonality` -/
theorem symmetric_psf_preserves_parity_orthogonality :
    (∀ (h : Cell8 → Cell8),
      IsLinearOp2D h → CommutesWithReflections h →
      (∀ (a : ParityGrade) (u : Cell8), inParitySubspace a u → inParitySubspace a (h u)) ∧
      (∀ (a b : ParityGrade) (u v : Cell8),
        a ≠ b → inParitySubspace a u → inParitySubspace b v → inner2D v (h u) = 0) ∧
      (∀ (a : ParityGrade) (f : Cell8) (x y : Fin 8),
        projParity4 a (h f) x y = h (projParity4 a f) x y)) ∧
    (∀ (w : Nat → Nat → Int),
      IsLinearOp2D (applyKernel2D (radialPsfKernel w)) ∧
      CommutesWithReflections (applyKernel2D (radialPsfKernel w))) := by
  refine ⟨?_, fun w => ⟨radialPsfKernel_isLinear w, radialPsfKernel_commutes w⟩⟩
  intro h hLin hRef
  refine ⟨linear_reflect_preserves_subspace h hLin hRef, ?_,
          linear_reflect_commutes_projParity4 h hLin hRef⟩
  intro a b u v hne hu hv
  have hhu : inParitySubspace a (h u) :=
    linear_reflect_preserves_subspace h hLin hRef a u hu
  exact inner2D_orthog_of_ne_grade b a v (h u) (Ne.symm hne) hv hhu

end AirgapBounds
