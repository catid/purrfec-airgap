/-
  AirgapBounds/MinimaxDuality.lean
  Theorem `10` (`minimax_lp_weak_duality_q24`).
-/

import AirgapBounds.Defs
import AirgapBounds.SumFinLemmas

namespace AirgapBounds

/-- Theorem `10` (`minimax_lp_weak_duality_q24`):
    Integer simplex minimax LP weak-duality and bilinear Fubini exchange certificate. -/
theorem minimax_lp_weak_duality_q24 :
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
      v ≤ u := by
  intro M N A x y S v u hS hx0 hy0 hxSum hySum hPrimal hDual
  dsimp only
  have hFubini :
    sumFin (fun i : Fin M => y i * sumFin (fun j : Fin N => A i j * x j)) =
    sumFin (fun j : Fin N => sumFin (fun i : Fin M => y i * A i j) * x j) := by
    have hL :
      sumFin (fun i : Fin M => y i * sumFin (fun j : Fin N => A i j * x j)) =
      sumFin (fun i : Fin M => sumFin (fun j : Fin N => (y i * A i j) * x j)) := by
      apply sumFin_congr
      intro i
      rw [← sumFin_mul_left]
      apply sumFin_congr
      intro j
      rw [Int.mul_assoc]
    have hR :
      sumFin (fun j : Fin N => sumFin (fun i : Fin M => y i * A i j) * x j) =
      sumFin (fun j : Fin N => sumFin (fun i : Fin M => (y i * A i j) * x j)) := by
      apply sumFin_congr
      intro j
      rw [← sumFin_mul_right]
    rw [hL, hR, sumFin_comm]
  have hLo : v * (S * S) ≤ sumFin (fun i : Fin M => y i * sumFin (fun j : Fin N => A i j * x j)) := by
    have h1 :
      sumFin (fun i : Fin M => y i * (v * S)) ≤
      sumFin (fun i : Fin M => y i * sumFin (fun j : Fin N => A i j * x j)) :=
      sumFin_le (fun i => Int.mul_le_mul_of_nonneg_left (hPrimal i) (hy0 i))
    rw [sumFin_mul_right, hySum] at h1
    have hAssoc : S * (v * S) = v * (S * S) := by
      rw [← Int.mul_assoc, Int.mul_comm S v, Int.mul_assoc]
    rw [hAssoc] at h1
    exact h1
  have hHi : sumFin (fun i : Fin M => y i * sumFin (fun j : Fin N => A i j * x j)) ≤ u * (S * S) := by
    rw [hFubini]
    have h1 :
      sumFin (fun j : Fin N => sumFin (fun i : Fin M => y i * A i j) * x j) ≤
      sumFin (fun j : Fin N => (u * S) * x j) :=
      sumFin_le (fun j => Int.mul_le_mul_of_nonneg_right (hDual j) (hx0 j))
    rw [sumFin_mul_left, hxSum, Int.mul_assoc] at h1
    exact h1
  have _hSS : 0 < S * S := Int.mul_pos hS hS
  have hvu : v ≤ u := by
    have hle : v * (S * S) ≤ u * (S * S) := Int.le_trans hLo hHi
    if hvu0 : v ≤ u then
      exact hvu0
    else
      have huv : u + 1 ≤ v := by omega
      have hmul : (u + 1) * (S * S) ≤ v * (S * S) :=
        Int.mul_le_mul_of_nonneg_right huv (by omega)
      rw [Int.add_mul, Int.one_mul] at hmul
      omega
  exact ⟨hFubini, hLo, hHi, hvu⟩

end AirgapBounds
