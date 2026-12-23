/-
  AirgapBounds/CyclicGhost.lean
  Theorem 04 (`three_phase_cyclic_exposure_ghost_separation`):
    - Under `t mod 3` cyclic subspace assignment `(V_{1,0}, V_{0,1}, V_{1,1})`, every triple
      of consecutive display frames `(F_{t-1}, F_t, F_{t+1})` occupies three mutually distinct,
      non-DC (`!= V_{0,0}`) parity subspaces,
    - Any mixture `(beta, scale - alpha - beta, alpha)` (LCD ghost + primary exposure + rolling-shutter
      next-frame blend, including `scale = 1` -> `(beta, 1 - alpha - beta, alpha)`) blurred by any
      `(R_x, R_y)`-symmetric linear PSF `h` plus arbitrary `V_{0,0}` DC/glare `gDc` separates
      orthogonally with exact zero cross-frame leakage under both `projParity4` and `inner2D`.
-/

import AirgapBounds.Defs
import AirgapBounds.Fixtures
import AirgapBounds.ParityWalsh
import AirgapBounds.SymmetricPsf

namespace AirgapBounds

theorem cyclicGrade3_non_dc (t : Nat) :
    cyclicGrade3 t ≠ (false, false) := by
  unfold cyclicGrade3
  have hMod : t % 3 = 0 ∨ t % 3 = 1 ∨ t % 3 = 2 := by omega
  rcases hMod with h0 | h1 | h2
  · rw [h0]; decide
  · rw [h1]; decide
  · rw [h2]; decide

theorem cyclicGrade3_window3 (t : Nat) :
    cyclicGrade3 t ≠ (false, false) ∧
    cyclicGrade3 t ≠ cyclicGrade3 (t + 1) ∧
    cyclicGrade3 (t + 1) ≠ cyclicGrade3 (t + 2) ∧
    cyclicGrade3 t ≠ cyclicGrade3 (t + 2) := by
  have hMod : t % 3 = 0 ∨ t % 3 = 1 ∨ t % 3 = 2 := by omega
  rcases hMod with h0 | h1 | h2
  · have h01 : (t + 1) % 3 = 1 := by omega
    have h02 : (t + 2) % 3 = 2 := by omega
    unfold cyclicGrade3
    rw [h0, h01, h02]
    decide
  · have h11 : (t + 1) % 3 = 2 := by omega
    have h12 : (t + 2) % 3 = 0 := by omega
    unfold cyclicGrade3
    rw [h1, h11, h12]
    decide
  · have h21 : (t + 1) % 3 = 0 := by omega
    have h22 : (t + 2) % 3 = 1 := by omega
    unfold cyclicGrade3
    rw [h2, h21, h22]
    decide

theorem cyclicGrade3_centered (t : Nat) (ht : 1 ≤ t) :
    cyclicGrade3 (t - 1) ≠ cyclicGrade3 t ∧
    cyclicGrade3 t ≠ cyclicGrade3 (t + 1) ∧
    cyclicGrade3 (t - 1) ≠ cyclicGrade3 (t + 1) := by
  have hw := cyclicGrade3_window3 (t - 1)
  have heq1 : t - 1 + 1 = t := by omega
  have heq2 : t - 1 + 2 = t + 1 := by omega
  rw [heq1, heq2] at hw
  exact ⟨hw.2.1, hw.2.2.1, hw.2.2.2⟩

/-- Public Theorem 04: `three_phase_cyclic_exposure_ghost_separation` -/
theorem three_phase_cyclic_exposure_ghost_separation :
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
        alpha * inner2D vNext (h fNext))) := by
  refine ⟨cyclicGrade3_window3, cyclicGrade3_centered, ?_⟩
  intro t h scale alpha beta fPrev fCurr fNext gDc ht hLin hRef hfP hfC hfN hgDc
  have hDist := cyclicGrade3_centered t ht
  have hPrevDC : cyclicGrade3 (t - 1) ≠ (false, false) := cyclicGrade3_non_dc (t - 1)
  have hCurrDC : cyclicGrade3 t ≠ (false, false) := cyclicGrade3_non_dc t
  have hNextDC : cyclicGrade3 (t + 1) ≠ (false, false) := cyclicGrade3_non_dc (t + 1)
  let wC : Int := scale - alpha - beta
  have hCombEq :
      cellLinComb3 beta fPrev wC fCurr alpha fNext =
      cellAdd (cellAdd (cellScale beta fPrev) (cellScale wC fCurr)) (cellScale alpha fNext) := by
    funext x y
    rfl
  have hObsEq :
      cellAdd (h (cellLinComb3 beta fPrev wC fCurr alpha fNext)) gDc =
      cellAdd
        (cellAdd
          (cellAdd (cellScale beta (h fPrev)) (cellScale wC (h fCurr)))
          (cellScale alpha (h fNext)))
        gDc := by
    rw [hCombEq]
    funext x y
    dsimp [cellAdd]
    rw [hLin.1 _ _ x y, hLin.1 _ _ x y, hLin.2 _ _ x y, hLin.2 _ _ x y, hLin.2 _ _ x y]
    rfl
  have hhP : inParitySubspace (cyclicGrade3 (t - 1)) (cellScale beta (h fPrev)) :=
    inParitySubspace_scale beta (linear_reflect_preserves_subspace h hLin hRef _ fPrev hfP)
  have hhC : inParitySubspace (cyclicGrade3 t) (cellScale wC (h fCurr)) :=
    inParitySubspace_scale wC (linear_reflect_preserves_subspace h hLin hRef _ fCurr hfC)
  have hhN : inParitySubspace (cyclicGrade3 (t + 1)) (cellScale alpha (h fNext)) :=
    inParitySubspace_scale alpha (linear_reflect_preserves_subspace h hLin hRef _ fNext hfN)
  refine ⟨?_, ?_, ?_, ?_, ?_, ?_⟩
  · intro x y
    change projParity4 (cyclicGrade3 (t - 1))
      (cellAdd (h (cellLinComb3 beta fPrev wC fCurr alpha fNext)) gDc) x y =
      4 * beta * h fPrev x y
    rw [hObsEq, projParity4_add, projParity4_add, projParity4_add]
    rw [projParity4_self (cyclicGrade3 (t - 1)) _ hhP x y]
    rw [projParity4_other (cyclicGrade3 (t - 1)) (cyclicGrade3 t) _ hDist.1 hhC x y]
    rw [projParity4_other (cyclicGrade3 (t - 1)) (cyclicGrade3 (t + 1)) _ hDist.2.2 hhN x y]
    rw [projParity4_other (cyclicGrade3 (t - 1)) (false, false) _ hPrevDC hgDc x y]
    dsimp [cellScale]
    have e1 : 4 * (beta * h fPrev x y) = (4 * beta) * h fPrev x y := by ac_rfl
    omega
  · intro x y
    change projParity4 (cyclicGrade3 t)
      (cellAdd (h (cellLinComb3 beta fPrev wC fCurr alpha fNext)) gDc) x y =
      4 * wC * h fCurr x y
    rw [hObsEq, projParity4_add, projParity4_add, projParity4_add]
    rw [projParity4_other (cyclicGrade3 t) (cyclicGrade3 (t - 1)) _ (Ne.symm hDist.1) hhP x y]
    rw [projParity4_self (cyclicGrade3 t) _ hhC x y]
    rw [projParity4_other (cyclicGrade3 t) (cyclicGrade3 (t + 1)) _ hDist.2.1 hhN x y]
    rw [projParity4_other (cyclicGrade3 t) (false, false) _ hCurrDC hgDc x y]
    dsimp [cellScale]
    have e1 : 4 * (wC * h fCurr x y) = (4 * wC) * h fCurr x y := by ac_rfl
    omega
  · intro x y
    change projParity4 (cyclicGrade3 (t + 1))
      (cellAdd (h (cellLinComb3 beta fPrev wC fCurr alpha fNext)) gDc) x y =
      4 * alpha * h fNext x y
    rw [hObsEq, projParity4_add, projParity4_add, projParity4_add]
    rw [projParity4_other (cyclicGrade3 (t + 1)) (cyclicGrade3 (t - 1)) _ (Ne.symm hDist.2.2) hhP x y]
    rw [projParity4_other (cyclicGrade3 (t + 1)) (cyclicGrade3 t) _ (Ne.symm hDist.2.1) hhC x y]
    rw [projParity4_self (cyclicGrade3 (t + 1)) _ hhN x y]
    rw [projParity4_other (cyclicGrade3 (t + 1)) (false, false) _ hNextDC hgDc x y]
    dsimp [cellScale]
    have e1 : 4 * (alpha * h fNext x y) = (4 * alpha) * h fNext x y := by ac_rfl
    omega
  · intro vPrev hvP
    change inner2D vPrev (cellAdd (h (cellLinComb3 beta fPrev wC fCurr alpha fNext)) gDc) =
      beta * inner2D vPrev (h fPrev)
    rw [hObsEq, inner2D_add_right, inner2D_add_right, inner2D_add_right]
    rw [inner2D_orthog_of_ne_grade _ _ vPrev _ hDist.1 hvP hhC]
    rw [inner2D_orthog_of_ne_grade _ _ vPrev _ hDist.2.2 hvP hhN]
    rw [inner2D_orthog_of_ne_grade _ _ vPrev _ hPrevDC hvP hgDc]
    rw [inner2D_scale_right]
    omega
  · intro vCurr hvC
    change inner2D vCurr (cellAdd (h (cellLinComb3 beta fPrev wC fCurr alpha fNext)) gDc) =
      wC * inner2D vCurr (h fCurr)
    rw [hObsEq, inner2D_add_right, inner2D_add_right, inner2D_add_right]
    rw [inner2D_orthog_of_ne_grade _ _ vCurr _ (Ne.symm hDist.1) hvC hhP]
    rw [inner2D_orthog_of_ne_grade _ _ vCurr _ hDist.2.1 hvC hhN]
    rw [inner2D_orthog_of_ne_grade _ _ vCurr _ hCurrDC hvC hgDc]
    rw [inner2D_scale_right]
    omega
  · intro vNext hvN
    change inner2D vNext (cellAdd (h (cellLinComb3 beta fPrev wC fCurr alpha fNext)) gDc) =
      alpha * inner2D vNext (h fNext)
    rw [hObsEq, inner2D_add_right, inner2D_add_right, inner2D_add_right]
    rw [inner2D_orthog_of_ne_grade _ _ vNext _ (Ne.symm hDist.2.2) hvN hhP]
    rw [inner2D_orthog_of_ne_grade _ _ vNext _ (Ne.symm hDist.2.1) hvN hhC]
    rw [inner2D_orthog_of_ne_grade _ _ vNext _ hNextDC hvN hgDc]
    rw [inner2D_scale_right]
    omega

end AirgapBounds
