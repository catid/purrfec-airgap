/-
  AirgapBounds/HeaderStraddle.lean
  Theorem `09` (`klein_parity_header_pair_straddle_invariance`).
-/

import AirgapBounds.Defs
import AirgapBounds.SumFinLemmas

namespace AirgapBounds

private theorem sumFin80_split40 (cL cR : Int) :
    sumFin (fun x : Fin 80 => if x.val < 40 then cL else cR) = 40 * cL + 40 * cR := by
  unfold sumFin
  have h80 : (80 : Nat) = 40 + 40 := rfl
  rw [h80, sumRange_split 40 40]
  have hL : sumRange 40 (fun k => if h : k < 40 + 40 then (if k < 40 then cL else cR) else 0) =
            sumRange 40 (fun _ => cL) := by
    apply sumRange_congr
    intro k hk
    have hk80 : k < 40 + 40 := by omega
    simp [hk80, hk]
  have hR : sumRange 40 (fun k => if h : 40 + k < 40 + 40 then (if 40 + k < 40 then cL else cR) else 0) =
            sumRange 40 (fun _ => cR) := by
    apply sumRange_congr
    intro k hk
    have hk80 : 40 + k < 40 + 40 := by omega
    have hnk : ¬ (40 + k < 40) := by omega
    simp [hk80, hnk]
  rw [hL, hR, sumRange_const, sumRange_const]; rfl

private theorem sumFin64_split32 (cT cB : Int) :
    sumFin (fun y : Fin 64 => if y.val < 32 then cT else cB) = 32 * cT + 32 * cB := by
  unfold sumFin
  have h64 : (64 : Nat) = 32 + 32 := rfl
  rw [h64, sumRange_split 32 32]
  have hT : sumRange 32 (fun k => if h : k < 32 + 32 then (if k < 32 then cT else cB) else 0) =
            sumRange 32 (fun _ => cT) := by
    apply sumRange_congr
    intro k hk
    have hk64 : k < 32 + 32 := by omega
    simp [hk64, hk]
  have hB : sumRange 32 (fun k => if h : 32 + k < 32 + 32 then (if 32 + k < 32 then cT else cB) else 0) =
            sumRange 32 (fun _ => cB) := by
    apply sumRange_congr
    intro k hk
    have hk64 : 32 + k < 32 + 32 := by omega
    have hnk : ¬ (32 + k < 32) := by omega
    simp [hk64, hnk]
  rw [hT, hB, sumRange_const, sumRange_const]; rfl

private theorem demod_even_core (wE wO sE sO dc : Int) :
    demodHeaderEven (fun x y =>
      wE * (if x.val < 40 then sE else -sE) +
      wO * (if y.val < 32 then sO else -sO) + dc) =
    5120 * (wE * sE) := by
  unfold demodHeaderEven
  have hRow : ∀ x : Fin 80,
      sumFin (fun y : Fin 64 =>
        if x.val < 40 then
          wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc
        else
          -(wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc)) =
      if x.val < 40 then 64 * (wE * sE + dc) else 64 * (wE * sE - dc) := by
    intro x
    by_cases hx : x.val < 40
    · have hc :
        sumFin (fun y : Fin 64 =>
          if x.val < 40 then
            wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc
          else
            -(wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc)) =
        sumFin (fun y : Fin 64 => if y.val < 32 then wE * sE + wO * sO + dc else wE * sE - wO * sO + dc) := by
        apply sumFin_congr; intro y; by_cases hy : y.val < 32 <;> simp [hx, hy, Int.mul_neg] <;> omega
      rw [hc, sumFin64_split32]; simp only [hx, ↓reduceIte]; omega
    · have hc :
        sumFin (fun y : Fin 64 =>
          if x.val < 40 then
            wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc
          else
            -(wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc)) =
        sumFin (fun y : Fin 64 => if y.val < 32 then wE * sE - wO * sO - dc else wE * sE + wO * sO - dc) := by
        apply sumFin_congr; intro y; by_cases hy : y.val < 32 <;> simp [hx, hy, Int.mul_neg] <;> omega
      rw [hc, sumFin64_split32]; simp only [hx, ↓reduceIte]; omega
  rw [sumFin_congr hRow, sumFin80_split40]; omega

private theorem demod_odd_core (wE wO sE sO dc : Int) :
    demodHeaderOdd (fun x y =>
      wE * (if x.val < 40 then sE else -sE) +
      wO * (if y.val < 32 then sO else -sO) + dc) =
    5120 * (wO * sO) := by
  unfold demodHeaderOdd
  have hRow : ∀ x : Fin 80,
      sumFin (fun y : Fin 64 =>
        if y.val < 32 then
          wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc
        else
          -(wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc)) =
      64 * (wO * sO) := by
    intro x
    by_cases hx : x.val < 40
    · have hc :
        sumFin (fun y : Fin 64 =>
          if y.val < 32 then
            wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc
          else
            -(wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc)) =
        sumFin (fun y : Fin 64 => if y.val < 32 then wE * sE + wO * sO + dc else -(wE * sE) + wO * sO - dc) := by
        apply sumFin_congr; intro y; by_cases hy : y.val < 32 <;> simp [hx, hy, Int.mul_neg] <;> omega
      rw [hc, sumFin64_split32]; omega
    · have hc :
        sumFin (fun y : Fin 64 =>
          if y.val < 32 then
            wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc
          else
            -(wE * (if x.val < 40 then sE else -sE) + wO * (if y.val < 32 then sO else -sO) + dc)) =
        sumFin (fun y : Fin 64 => if y.val < 32 then -(wE * sE) + wO * sO + dc else wE * sE + wO * sO - dc) := by
        apply sumFin_congr; intro y; by_cases hy : y.val < 32 <;> simp [hx, hy, Int.mul_neg] <;> omega
      rw [hc, sumFin64_split32]; omega
  rw [sumFin_congr hRow, sumFin_const]; omega

/-- Theorem `09` (`klein_parity_header_pair_straddle_invariance`):
    Demodulating `80 x 64` Klein-parity header cells recovers `(be, bo)` bit-exactly for BOTH
    intra-pair `(2t, 2t + 1)` and cross-pair straddled `(2t + 1, 2t + 2)` camera blends. -/
theorem klein_parity_header_pair_straddle_invariance :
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
      (0 < demodHeaderOdd  yStrad ↔ bo = true) := by
  intro scale alpha amp dc be bo beNext hamp ha0 ha1
  dsimp only
  have hStradEq :
    blendHeaderCell alpha (encodeHeaderOddBit amp bo) (scale - alpha) (encodeHeaderEvenBit amp beNext) dc =
    blendHeaderCell (scale - alpha) (encodeHeaderEvenBit amp beNext) alpha (encodeHeaderOddBit amp bo) dc := by
    funext x y; unfold blendHeaderCell; omega
  have hIE : demodHeaderEven (blendHeaderCell alpha (encodeHeaderEvenBit amp be)
      (scale - alpha) (encodeHeaderOddBit amp bo) dc) = 5120 * (alpha * amp) * bitSign be := by
    have h := demod_even_core alpha (scale - alpha) (amp * bitSign be) (amp * bitSign bo) dc
    have ha : 5120 * (alpha * (amp * bitSign be)) = 5120 * (alpha * amp) * bitSign be := by
      rw [← Int.mul_assoc alpha amp (bitSign be), ← Int.mul_assoc 5120 (alpha * amp) (bitSign be)]
    rw [← ha]; exact h
  have hIO : demodHeaderOdd (blendHeaderCell alpha (encodeHeaderEvenBit amp be)
      (scale - alpha) (encodeHeaderOddBit amp bo) dc) = 5120 * ((scale - alpha) * amp) * bitSign bo := by
    have h := demod_odd_core alpha (scale - alpha) (amp * bitSign be) (amp * bitSign bo) dc
    have ha : 5120 * ((scale - alpha) * (amp * bitSign bo)) = 5120 * ((scale - alpha) * amp) * bitSign bo := by
      rw [← Int.mul_assoc (scale - alpha) amp (bitSign bo), ← Int.mul_assoc 5120 ((scale - alpha) * amp) (bitSign bo)]
    rw [← ha]; exact h
  have hSE : demodHeaderEven (blendHeaderCell alpha (encodeHeaderOddBit amp bo)
      (scale - alpha) (encodeHeaderEvenBit amp beNext) dc) = 5120 * ((scale - alpha) * amp) * bitSign beNext := by
    rw [hStradEq]
    have h := demod_even_core (scale - alpha) alpha (amp * bitSign beNext) (amp * bitSign bo) dc
    have ha : 5120 * ((scale - alpha) * (amp * bitSign beNext)) = 5120 * ((scale - alpha) * amp) * bitSign beNext := by
      rw [← Int.mul_assoc (scale - alpha) amp (bitSign beNext), ← Int.mul_assoc 5120 ((scale - alpha) * amp) (bitSign beNext)]
    rw [← ha]; exact h
  have hSO : demodHeaderOdd (blendHeaderCell alpha (encodeHeaderOddBit amp bo)
      (scale - alpha) (encodeHeaderEvenBit amp beNext) dc) = 5120 * (alpha * amp) * bitSign bo := by
    rw [hStradEq]
    have h := demod_odd_core (scale - alpha) alpha (amp * bitSign beNext) (amp * bitSign bo) dc
    have ha : 5120 * (alpha * (amp * bitSign bo)) = 5120 * (alpha * amp) * bitSign bo := by
      rw [← Int.mul_assoc alpha amp (bitSign bo), ← Int.mul_assoc 5120 (alpha * amp) (bitSign bo)]
    rw [← ha]; exact h
  have hPosA : 0 < 5120 * (alpha * amp) := Int.mul_pos (by decide) (Int.mul_pos ha0 hamp)
  have hPosB : 0 < 5120 * ((scale - alpha) * amp) :=
    Int.mul_pos (by decide) (Int.mul_pos (by omega) hamp)
  have hSignIff : ∀ (c : Int) (b : Bool), 0 < c → (0 < c * bitSign b ↔ b = true) := by
    intro c b hc; cases b <;> simp [bitSign] <;> omega
  refine ⟨hIE, hIO, ?_, ?_, hSE, hSO, ?_, ?_⟩
  · rw [hIE]; exact hSignIff _ be hPosA
  · rw [hIO]; exact hSignIff _ bo hPosB
  · rw [hSE]; exact hSignIff _ beNext hPosB
  · rw [hSO]; exact hSignIff _ bo hPosA

end AirgapBounds
