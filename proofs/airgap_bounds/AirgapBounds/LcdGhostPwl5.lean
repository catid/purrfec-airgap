/-
  AirgapBounds/LcdGhostPwl5.lean
  Theorem `11` (`lcd_ghosting_dfe_and_pwl5_monotonic_inversion`):
    - Exact zero leakage of slow-LCD Odd-refresh persistence `cP * bPrev` into Even refresh `aCurr`,
      differential 2-patch step-pilot identification of `(cP, cB)` free of ambient DC glare, and
      exact 1-tap temporal DFE cancellation `lcdGhostDfeDemod64 v yObs bPrev cP = cB * inner64 v bCurr`
      (covering both pair-aligned `(A_t, B_t)` and straddled `(B_t, A_{t+1})` exposures).
    - Exact knot interpolation (`0, 1024, 2048, 3072, 4096`), `[0, 4096]` rail safety, and universal
      monotonicity (`z1 <= z2 -> pwl5InvQ12 k z1 <= pwl5InvQ12 k z2`) of the zero-parameter 5-knot
      piecewise-linear radiometric inverse LUT.
-/

import AirgapBounds.Defs
import AirgapBounds.SumFinLemmas

namespace AirgapBounds

private theorem inner64_add_right (v f g : Cell64) :
    inner64 v (fun x y => f x y + g x y) = inner64 v f + inner64 v g := by
  unfold inner64
  rw [← sumFin_add]
  apply sumFin_congr; intro x
  rw [← sumFin_add]
  apply sumFin_congr; intro y
  exact Int.mul_add (v x y) (f x y) (g x y)

private theorem inner64_scale_right (c : Int) (v f : Cell64) :
    inner64 v (fun x y => c * f x y) = c * inner64 v f := by
  unfold inner64
  rw [← sumFin_mul_left]
  apply sumFin_congr; intro x
  rw [← sumFin_mul_left]
  apply sumFin_congr; intro y
  rw [← Int.mul_assoc, Int.mul_comm (v x y) c, Int.mul_assoc]

private theorem ediv_segment_bounds {z a b : Int} (hab : a < b) (hlo : a ≤ z) (hhi : z ≤ b) :
    0 ≤ (1024 * (z - a)) / (b - a) ∧ (1024 * (z - a)) / (b - a) ≤ 1024 := by
  have hdPos : 0 < b - a := by omega
  have hNum0 : 0 ≤ 1024 * (z - a) := Int.mul_nonneg (by decide) (by omega)
  have hNumHi : 1024 * (z - a) ≤ 1024 * (b - a) :=
    Int.mul_le_mul_of_nonneg_left (by omega) (by decide)
  constructor
  · exact Int.ediv_nonneg hNum0 (by omega)
  · have hEq : (1024 * (b - a)) / (b - a) = 1024 :=
      Int.mul_ediv_cancel 1024 (by omega)
    have hMono := Int.ediv_le_ediv hdPos hNumHi
    omega

private theorem ediv_segment_mono {z1 z2 a b : Int} (hab : a < b) (hz : z1 ≤ z2) :
    (1024 * (z1 - a)) / (b - a) ≤ (1024 * (z2 - a)) / (b - a) := by
  have hdPos : 0 < b - a := by omega
  have hNum : 1024 * (z1 - a) ≤ 1024 * (z2 - a) :=
    Int.mul_le_mul_of_nonneg_left (by omega) (by decide)
  exact Int.ediv_le_ediv hdPos hNum

/-- Theorem `11` (`lcd_ghosting_dfe_and_pwl5_monotonic_inversion`):
    Slow-LCD intra-parity ghosting 1-tap DFE cancellation + 2-patch step-pilot identification,
    paired with 5-knot piecewise-linear (`PWL-5`) radiometric inverse LUT knot exactness,
    `[0, 4096]` rail safety, and universal monotonicity. -/
theorem lcd_ghosting_dfe_and_pwl5_monotonic_inversion :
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
      (∀ z1 z2 : Int, z1 ≤ z2 → pwl5InvQ12 k z1 ≤ pwl5InvQ12 k z2)) := by
  refine ⟨?dfe, ?pilot, ?pwl5⟩
  case dfe =>
    intro cA cB cP aCurr bCurr bPrev gDc vEven vOdd ha hb hbp hg hvE hvO
    dsimp only
    have hExpand : ∀ v : Cell64,
        inner64 v (lcdGhostPairObs64 cA aCurr cB bCurr cP bPrev gDc) =
        cA * inner64 v aCurr + cB * inner64 v bCurr + cP * inner64 v bPrev + inner64 v gDc := by
      intro v
      have h1 : lcdGhostPairObs64 cA aCurr cB bCurr cP bPrev gDc =
                (fun x y => ((cA * aCurr x y + cB * bCurr x y) + cP * bPrev x y) + gDc x y) := by
        funext x y; unfold lcdGhostPairObs64; omega
      rw [h1, inner64_add_right, inner64_add_right, inner64_add_right,
          inner64_scale_right, inner64_scale_right, inner64_scale_right]
    have hEB0 : inner64 vEven bCurr = 0 := paritySubspace64_orthog (by decide) hvE hb
    have hEBP0 : inner64 vEven bPrev = 0 := paritySubspace64_orthog (by decide) hvE hbp
    have hEDC0 : inner64 vEven gDc = 0 := paritySubspace64_orthog (by decide) hvE hg
    have hOA0 : inner64 vOdd aCurr = 0 := paritySubspace64_orthog (by decide) hvO ha
    have hODC0 : inner64 vOdd gDc = 0 := paritySubspace64_orthog (by decide) hvO hg
    constructor
    · rw [hExpand vEven, hEB0, hEBP0, hEDC0]; omega
    · unfold lcdGhostDfeDemod64
      rw [hExpand vOdd, hOA0, hODC0]; omega
  case pilot =>
    intro amp cP dc
    rw [Int.mul_assoc 2 amp cP, Int.mul_comm amp cP]; omega
  case pwl5 =>
    intro k hk
    rcases hk with ⟨h01, h12, h23, h34⟩
    have hKnots :
        pwl5InvQ12 k k.knot0 = 0 ∧
        pwl5InvQ12 k k.knot1 = 1024 ∧
        pwl5InvQ12 k k.knot2 = 2048 ∧
        pwl5InvQ12 k k.knot3 = 3072 ∧
        pwl5InvQ12 k k.knot4 = 4096 := by
      refine ⟨?_, ?_, ?_, ?_, ?_⟩
      · unfold pwl5InvQ12; simp
      · unfold pwl5InvQ12
        have hn0 : ¬ (k.knot1 ≤ k.knot0) := by omega
        have hy1 : k.knot1 ≤ k.knot1 := Int.le_refl _
        simp only [hn0, hy1, ↓reduceIte]
        exact Int.mul_ediv_cancel 1024 (by omega)
      · unfold pwl5InvQ12
        have hn0 : ¬ (k.knot2 ≤ k.knot0) := by omega
        have hn1 : ¬ (k.knot2 ≤ k.knot1) := by omega
        have hy2 : k.knot2 ≤ k.knot2 := Int.le_refl _
        simp only [hn0, hn1, hy2, ↓reduceIte]
        have hd := Int.mul_ediv_cancel 1024 (by omega : k.knot2 - k.knot1 ≠ 0)
        omega
      · unfold pwl5InvQ12
        have hn0 : ¬ (k.knot3 ≤ k.knot0) := by omega
        have hn1 : ¬ (k.knot3 ≤ k.knot1) := by omega
        have hn2 : ¬ (k.knot3 ≤ k.knot2) := by omega
        have hy3 : k.knot3 ≤ k.knot3 := Int.le_refl _
        simp only [hn0, hn1, hn2, hy3, ↓reduceIte]
        have hd := Int.mul_ediv_cancel 1024 (by omega : k.knot3 - k.knot2 ≠ 0)
        omega
      · unfold pwl5InvQ12
        have hn0 : ¬ (k.knot4 ≤ k.knot0) := by omega
        have hn1 : ¬ (k.knot4 ≤ k.knot1) := by omega
        have hn2 : ¬ (k.knot4 ≤ k.knot2) := by omega
        have hn3 : ¬ (k.knot4 ≤ k.knot3) := by omega
        have hy4 : k.knot4 ≤ k.knot4 := Int.le_refl _
        simp only [hn0, hn1, hn2, hn3, hy4, ↓reduceIte]
        have hd := Int.mul_ediv_cancel 1024 (by omega : k.knot4 - k.knot3 ≠ 0)
        omega
    have hBnd : ∀ z : Int, 0 ≤ pwl5InvQ12 k z ∧ pwl5InvQ12 k z ≤ 4096 := by
      intro z; unfold pwl5InvQ12
      by_cases c0 : z ≤ k.knot0
      · simp [c0]
      · by_cases c1 : z ≤ k.knot1
        · simp only [c0, c1, ↓reduceIte]
          have hb := ediv_segment_bounds h01 (by omega) c1; omega
        · by_cases c2 : z ≤ k.knot2
          · simp only [c0, c1, c2, ↓reduceIte]
            have hb := ediv_segment_bounds h12 (by omega) c2; omega
          · by_cases c3 : z ≤ k.knot3
            · simp only [c0, c1, c2, c3, ↓reduceIte]
              have hb := ediv_segment_bounds h23 (by omega) c3; omega
            · by_cases c4 : z ≤ k.knot4
              · simp only [c0, c1, c2, c3, c4, ↓reduceIte]
                have hb := ediv_segment_bounds h34 (by omega) c4; omega
              · simp [c0, c1, c2, c3, c4]
    have hSegTier : ∀ z : Int,
        (z ≤ k.knot0 → pwl5InvQ12 k z = 0) ∧
        (k.knot0 < z → z ≤ k.knot1 → 0 ≤ pwl5InvQ12 k z ∧ pwl5InvQ12 k z ≤ 1024) ∧
        (k.knot1 < z → z ≤ k.knot2 → 1024 ≤ pwl5InvQ12 k z ∧ pwl5InvQ12 k z ≤ 2048) ∧
        (k.knot2 < z → z ≤ k.knot3 → 2048 ≤ pwl5InvQ12 k z ∧ pwl5InvQ12 k z ≤ 3072) ∧
        (k.knot3 < z → z ≤ k.knot4 → 3072 ≤ pwl5InvQ12 k z ∧ pwl5InvQ12 k z ≤ 4096) ∧
        (k.knot4 < z → pwl5InvQ12 k z = 4096) := by
      intro z
      refine ⟨?_, ?_, ?_, ?_, ?_, ?_⟩
      · intro h; unfold pwl5InvQ12; simp [h]
      · intro hlo hhi; unfold pwl5InvQ12
        have hn0 : ¬ (z ≤ k.knot0) := by omega
        simp only [hn0, hhi, ↓reduceIte]
        exact ediv_segment_bounds h01 (by omega) hhi
      · intro hlo hhi; unfold pwl5InvQ12
        have hn0 : ¬ (z ≤ k.knot0) := by omega
        have hn1 : ¬ (z ≤ k.knot1) := by omega
        simp only [hn0, hn1, hhi, ↓reduceIte]
        have hb := ediv_segment_bounds h12 (by omega) hhi; omega
      · intro hlo hhi; unfold pwl5InvQ12
        have hn0 : ¬ (z ≤ k.knot0) := by omega
        have hn1 : ¬ (z ≤ k.knot1) := by omega
        have hn2 : ¬ (z ≤ k.knot2) := by omega
        simp only [hn0, hn1, hn2, hhi, ↓reduceIte]
        have hb := ediv_segment_bounds h23 (by omega) hhi; omega
      · intro hlo hhi; unfold pwl5InvQ12
        have hn0 : ¬ (z ≤ k.knot0) := by omega
        have hn1 : ¬ (z ≤ k.knot1) := by omega
        have hn2 : ¬ (z ≤ k.knot2) := by omega
        have hn3 : ¬ (z ≤ k.knot3) := by omega
        simp only [hn0, hn1, hn2, hn3, hhi, ↓reduceIte]
        have hb := ediv_segment_bounds h34 (by omega) hhi; omega
      · intro hlo; unfold pwl5InvQ12
        have hn0 : ¬ (z ≤ k.knot0) := by omega
        have hn1 : ¬ (z ≤ k.knot1) := by omega
        have hn2 : ¬ (z ≤ k.knot2) := by omega
        have hn3 : ¬ (z ≤ k.knot3) := by omega
        have hn4 : ¬ (z ≤ k.knot4) := by omega
        simp [hn0, hn1, hn2, hn3, hn4]
    have hMono : ∀ z1 z2 : Int, z1 ≤ z2 → pwl5InvQ12 k z1 ≤ pwl5InvQ12 k z2 := by
      intro z1 z2 hz
      have t1 := hSegTier z1
      have t2 := hSegTier z2
      have b2 := (hBnd z2).1
      have b1 := (hBnd z1).2
      by_cases a0 : z1 ≤ k.knot0
      · rw [t1.1 a0]; exact b2
      · by_cases a1 : z1 ≤ k.knot1
        · have u1 := (t1.2.1 (by omega) a1).2
          by_cases d1 : z2 ≤ k.knot1
          · have hn0_1 : ¬ (z1 ≤ k.knot0) := a0
            have hn0_2 : ¬ (z2 ≤ k.knot0) := by omega
            unfold pwl5InvQ12; simp only [hn0_1, a1, hn0_2, d1, ↓reduceIte]
            exact ediv_segment_mono h01 hz
          · by_cases d2 : z2 ≤ k.knot2
            · have l2 := (t2.2.2.1 (by omega) d2).1; omega
            · by_cases d3 : z2 ≤ k.knot3
              · have l2 := (t2.2.2.2.1 (by omega) d3).1; omega
              · by_cases d4 : z2 ≤ k.knot4
                · have l2 := (t2.2.2.2.2.1 (by omega) d4).1; omega
                · have l2 := t2.2.2.2.2.2 (by omega); omega
        · by_cases a2 : z1 ≤ k.knot2
          · have u1 := (t1.2.2.1 (by omega) a2).2
            by_cases d2 : z2 ≤ k.knot2
            · have hn0_1 : ¬ (z1 ≤ k.knot0) := a0
              have hn1_1 : ¬ (z1 ≤ k.knot1) := a1
              have hn0_2 : ¬ (z2 ≤ k.knot0) := by omega
              have hn1_2 : ¬ (z2 ≤ k.knot1) := by omega
              unfold pwl5InvQ12; simp only [hn0_1, hn1_1, a2, hn0_2, hn1_2, d2, ↓reduceIte]
              have hm := ediv_segment_mono h12 hz; omega
            · by_cases d3 : z2 ≤ k.knot3
              · have l2 := (t2.2.2.2.1 (by omega) d3).1; omega
              · by_cases d4 : z2 ≤ k.knot4
                · have l2 := (t2.2.2.2.2.1 (by omega) d4).1; omega
                · have l2 := t2.2.2.2.2.2 (by omega); omega
          · by_cases a3 : z1 ≤ k.knot3
            · have u1 := (t1.2.2.2.1 (by omega) a3).2
              by_cases d3 : z2 ≤ k.knot3
              · have hn0_1 : ¬ (z1 ≤ k.knot0) := a0
                have hn1_1 : ¬ (z1 ≤ k.knot1) := a1
                have hn2_1 : ¬ (z1 ≤ k.knot2) := a2
                have hn0_2 : ¬ (z2 ≤ k.knot0) := by omega
                have hn1_2 : ¬ (z2 ≤ k.knot1) := by omega
                have hn2_2 : ¬ (z2 ≤ k.knot2) := by omega
                unfold pwl5InvQ12; simp only [hn0_1, hn1_1, hn2_1, a3, hn0_2, hn1_2, hn2_2, d3, ↓reduceIte]
                have hm := ediv_segment_mono h23 hz; omega
              · by_cases d4 : z2 ≤ k.knot4
                · have l2 := (t2.2.2.2.2.1 (by omega) d4).1; omega
                · have l2 := t2.2.2.2.2.2 (by omega); omega
            · by_cases a4 : z1 ≤ k.knot4
              · have u1 := (t1.2.2.2.2.1 (by omega) a4).2
                by_cases d4 : z2 ≤ k.knot4
                · have hn0_1 : ¬ (z1 ≤ k.knot0) := a0
                  have hn1_1 : ¬ (z1 ≤ k.knot1) := a1
                  have hn2_1 : ¬ (z1 ≤ k.knot2) := a2
                  have hn3_1 : ¬ (z1 ≤ k.knot3) := a3
                  have hn0_2 : ¬ (z2 ≤ k.knot0) := by omega
                  have hn1_2 : ¬ (z2 ≤ k.knot1) := by omega
                  have hn2_2 : ¬ (z2 ≤ k.knot2) := by omega
                  have hn3_2 : ¬ (z2 ≤ k.knot3) := by omega
                  unfold pwl5InvQ12
                  simp only [hn0_1, hn1_1, hn2_1, hn3_1, a4, hn0_2, hn1_2, hn2_2, hn3_2, d4, ↓reduceIte]
                  have hm := ediv_segment_mono h34 hz; omega
                · have l2 := t2.2.2.2.2.2 (by omega); omega
              · have e1 := t1.2.2.2.2.2 (by omega)
                have e2 := t2.2.2.2.2.2 (by omega)
                omega
    exact ⟨hKnots, hBnd, hMono⟩

end AirgapBounds
