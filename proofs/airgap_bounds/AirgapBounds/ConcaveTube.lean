/-
  AirgapBounds/ConcaveTube.lean
  Theorem `06` (`astra_concave_split_q12_bounds_and_variance`) &
  Theorem `07` (`gamma_tube_minimum_fine_headroom_floor`).
-/

import AirgapBounds.Defs
import AirgapBounds.SumFinLemmas

namespace AirgapBounds

/-- Theorem `06` (`astra_concave_split_q12_bounds_and_variance`):
    Exact `Q12` `[0, 4096]` bounds, zero parent-mean shift, midpoint concave bound, and
    Bernoulli-bounded quadratic child energy for `concaveSplitDeltaQ12`. -/
theorem astra_concave_split_q12_bounds_and_variance :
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
      m * m + d * d ≤ 4096 * m := by
  intro m g hm0 hm1 hg0 hg1
  dsimp only
  let d := concaveSplitDeltaQ12 g m
  have hNum0 : 0 ≤ 4 * g * m * (4096 - m) := by
    have h1 : 0 ≤ 4 * g := by omega
    have h2 : 0 ≤ 4 * g * m := Int.mul_nonneg h1 hm0
    exact Int.mul_nonneg h2 (by omega)
  have hd0 : 0 ≤ d := tdiv_nonneg_of_nonneg hNum0 (by decide)
  have hd_le_m : d ≤ m := by
    apply tdiv_le_of_le_mul hNum0 (by decide) hm0
    have h4g : 4 * g * (4096 - m) ≤ 4096 * 4096 := by
      have h1 : 4 * g ≤ 4096 := by omega
      have h2 : (4 * g) * (4096 - m) ≤ 4096 * (4096 - m) :=
        Int.mul_le_mul_of_nonneg_right h1 (by omega)
      omega
    have hAssoc : 4 * g * m * (4096 - m) = m * (4 * g * (4096 - m)) := by
      rw [Int.mul_assoc (4 * g) m (4096 - m), Int.mul_comm m (4096 - m),
          ← Int.mul_assoc (4 * g) (4096 - m) m, Int.mul_comm _ m]
    rw [hAssoc]
    exact Int.mul_le_mul_of_nonneg_left h4g hm0
  have hd_le_rem : d ≤ 4096 - m := by
    apply tdiv_le_of_le_mul hNum0 (by decide) (by omega)
    have h4gm : 4 * g * m ≤ 4096 * 4096 := by
      have h1 : 4 * g ≤ 4096 := by omega
      have h2 : (4 * g) * m ≤ 4096 * m := Int.mul_le_mul_of_nonneg_right h1 hm0
      omega
    have hComm : 4 * g * m * (4096 - m) = (4096 - m) * (4 * g * m) := Int.mul_comm _ _
    rw [hComm]
    exact Int.mul_le_mul_of_nonneg_left h4gm (by omega)
  have hMid : m * (4096 - m) ≤ 2048 * 2048 := by
    have hSq : 0 ≤ (m - 2048) * (m - 2048) := by
      by_cases h : 0 ≤ m - 2048
      · exact Int.mul_nonneg h h
      · have hn : 0 ≤ 2048 - m := by omega
        have heq : (m - 2048) * (m - 2048) = (2048 - m) * (2048 - m) := by
          have hneg : m - 2048 = -(2048 - m) := by omega
          rw [hneg, Int.neg_mul, Int.mul_neg, Int.neg_neg]
        rw [heq]
        exact Int.mul_nonneg hn hn
    have hExp : (m - 2048) * (m - 2048) = m * m - 4096 * m + 2048 * 2048 := by
      rw [Int.sub_mul, Int.mul_sub, Int.mul_sub]
      have hmc : 2048 * m = m * 2048 := Int.mul_comm _ _
      omega
    have hProd : m * (4096 - m) = 4096 * m - m * m := by
      rw [Int.mul_sub, Int.mul_comm m 4096]
    omega
  have hQuadId : (m - d) * (m - d) + (m + d) * (m + d) = 2 * (m * m + d * d) := by
    rw [Int.sub_mul, Int.mul_sub, Int.mul_sub, Int.add_mul, Int.mul_add, Int.mul_add]
    have hmd : d * m = m * d := Int.mul_comm d m
    omega
  have hEnergy : m * m + d * d ≤ 4096 * m := by
    have hdSq : d * d ≤ d * (4096 - m) := Int.mul_le_mul_of_nonneg_left hd_le_rem hd0
    have hdRem : d * (4096 - m) ≤ m * (4096 - m) :=
      Int.mul_le_mul_of_nonneg_right hd_le_m (by omega)
    have hProd : m * (4096 - m) = 4096 * m - m * m := by
      rw [Int.mul_sub, Int.mul_comm m 4096]
    omega
  refine ⟨hd0, hd_le_m, hd_le_rem, by omega, by omega, by omega, hMid, hQuadId, hEnergy⟩

private theorem tubeSplitStep_preserves_tube {gamma g e c : Int}
    (hgam0 : 0 < gamma) (_hgam1 : gamma < 4096)
    (hg0 : 0 ≤ g) (hg1 : g ≤ 1024) (he : e = 1 ∨ e = -1)
    (hc : (c.natAbs : Int) ≤ gamma) :
    ((tubeSplitStepQ12 gamma g e c).natAbs : Int) ≤ gamma := by
  unfold tubeSplitStepQ12
  let a : Int := (c.natAbs : Int)
  have ha0 : 0 ≤ a := Int.natCast_nonneg _
  have hcsq : c * c = a * a := by
    have heq : c = a ∨ c = -a := Int.natAbs_eq c
    rcases heq with h | h
    · rw [h]
    · rw [h, Int.neg_mul, Int.mul_neg, Int.neg_neg]
  rw [hcsq]
  have hDiff : gamma * gamma - a * a = (gamma - a) * (gamma + a) := by
    have h1 : (gamma - a) * (gamma + a) = (gamma - a) * gamma + (gamma - a) * a := Int.mul_add _ _ _
    have h2 : (gamma - a) * gamma = gamma * gamma - a * gamma := Int.sub_mul _ _ _
    have h3 : (gamma - a) * a = gamma * a - a * a := Int.sub_mul _ _ _
    have h4 : a * gamma = gamma * a := Int.mul_comm _ _
    omega
  have hNum0 : 0 ≤ 2 * g * (gamma * gamma - a * a) := by
    rw [hDiff]
    exact Int.mul_nonneg (by omega) (Int.mul_nonneg (by omega) (by omega))
  have hDenPos : 0 < 4096 * gamma := Int.mul_pos (by decide) hgam0
  have hDelta0 : 0 ≤ Int.tdiv (2 * g * (gamma * gamma - a * a)) (4096 * gamma) :=
    tdiv_nonneg_of_nonneg hNum0 (by omega)
  have hDeltaLe : Int.tdiv (2 * g * (gamma * gamma - a * a)) (4096 * gamma) ≤ gamma - a := by
    apply tdiv_le_of_le_mul hNum0 hDenPos (by omega)
    rw [hDiff]
    have hAssoc : 2 * g * ((gamma - a) * (gamma + a)) = (gamma - a) * (2 * g * (gamma + a)) := by
      rw [← Int.mul_assoc, Int.mul_comm (2 * g) (gamma - a), Int.mul_assoc]
    rw [hAssoc]
    have h2g : 2 * g * (gamma + a) ≤ 4096 * gamma := by
      have h1 : 2 * g ≤ 2048 := by omega
      have h2 : (2 * g) * (gamma + a) ≤ 2048 * (gamma + a) :=
        Int.mul_le_mul_of_nonneg_right h1 (by omega)
      have h3 : 2048 * (gamma + a) ≤ 2048 * (2 * gamma) :=
        Int.mul_le_mul_of_nonneg_left (by omega) (by decide)
      have h4 : 2048 * (2 * gamma) = 4096 * gamma := by
        rw [← Int.mul_assoc]; rfl
      omega
    exact Int.mul_le_mul_of_nonneg_left h2g (by omega)
  let delta := Int.tdiv (2 * g * (gamma * gamma - a * a)) (4096 * gamma)
  have hcBounds : -a ≤ c ∧ c ≤ a := by
    rcases Int.natAbs_eq c with h | h <;> omega
  rcases he with rfl | rfl
  · have hsumBounds : -gamma ≤ c + 1 * delta ∧ c + 1 * delta ≤ gamma := by omega
    rcases Int.natAbs_eq (c + 1 * delta) with h | h <;> omega
  · have hsumBounds : -gamma ≤ c + (-1) * delta ∧ c + (-1) * delta ≤ gamma := by omega
    rcases Int.natAbs_eq (c + (-1) * delta) with h | h <;> omega

/-- Theorem `07` (`gamma_tube_minimum_fine_headroom_floor`):
    Any `k`-depth cascade of inner `[-gamma_c, +gamma_c]` concave coarse splits preserves
    `|C_k| <= gamma_c` and guarantees strict positive fine-shell linear headroom `>= 4096 - gamma_c`. -/
theorem gamma_tube_minimum_fine_headroom_floor :
    ∀ (gamma : Int) (steps : List (Int × Int)) (c0 : Int),
      0 < gamma → gamma < 4096 →
      (c0.natAbs : Int) ≤ gamma →
      (∀ p ∈ steps, 0 ≤ p.1 ∧ p.1 ≤ 1024 ∧ (p.2 = 1 ∨ p.2 = -1)) →
      let ck := tubeCascadeQ12 gamma steps c0
      (ck.natAbs : Int) ≤ gamma ∧
      4096 - gamma ≤ phiLinearQ12 ck ∧
      0 < phiLinearQ12 ck := by
  intro gamma steps
  induction steps with
  | nil =>
    intro c0 hgam0 hgam1 hc0 _
    dsimp only [tubeCascadeQ12]
    have hle : (c0.natAbs : Int) ≤ 4096 := by omega
    simp only [phiLinearQ12, hle, ↓reduceIte]
    omega
  | cons hd tl ih =>
    intro c0 hgam0 hgam1 hc0 hAll
    rcases hd with ⟨g, e⟩
    have hge := hAll (g, e) (List.Mem.head tl)
    have hStep := tubeSplitStep_preserves_tube hgam0 hgam1 hge.1 hge.2.1 hge.2.2 hc0
    exact ih (tubeSplitStepQ12 gamma g e c0) hgam0 hgam1 hStep
      (fun p hp => hAll p (List.Mem.tail (g, e) hp))

end AirgapBounds
