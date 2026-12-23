/-
  AirgapBounds/EvenEnvelope.lean
  Theorem `05` (`even_envelope_v00_klein_parity_closure`):
    Master `V_{0,0}` Even-Envelope Headroom & Klein-Parity Closure Theorem over `Z^{64x64}` (`Q12`).
-/

import AirgapBounds.Defs
import AirgapBounds.SumFinLemmas

namespace AirgapBounds

private theorem quad_envelope_le_linear {g u : Int}
    (_hg0 : 0 ≤ g) (hg1 : g ≤ 1024) (hu : (u.natAbs : Int) ≤ 4096) :
    2 * g * (4096 * 4096 - u * u) ≤ (4096 - (u.natAbs : Int)) * (4096 * 4096) := by
  have hAbsSq : u * u = (u.natAbs : Int) * (u.natAbs : Int) := by
    rcases Int.natAbs_eq u with h | h
    · conv => lhs; rw [h]
    · conv => lhs; rw [h]
      rw [Int.neg_mul, Int.mul_neg, Int.neg_neg]
  rw [hAbsSq]
  let a : Int := (u.natAbs : Int)
  have ha0 : 0 ≤ a := Int.natCast_nonneg _
  have hDiff : 4096 * 4096 - a * a = (4096 - a) * (4096 + a) := by
    have h1 : (4096 - a) * (4096 + a) = (4096 - a) * 4096 + (4096 - a) * a := Int.mul_add _ _ _
    have h2 : (4096 - a) * 4096 = 4096 * 4096 - a * 4096 := Int.sub_mul _ _ _
    have h3 : (4096 - a) * a = 4096 * a - a * a := Int.sub_mul _ _ _
    have h4 : a * 4096 = 4096 * a := Int.mul_comm _ _
    omega
  rw [hDiff]
  have h2g : 2 * g * (4096 + a) ≤ 4096 * 4096 := by
    have h4096a : 0 ≤ 4096 + a := by omega
    have hle1 : 2 * g ≤ 2048 := by omega
    have hle2 : (2 * g) * (4096 + a) ≤ 2048 * (4096 + a) :=
      Int.mul_le_mul_of_nonneg_right hle1 h4096a
    omega
  have h4096sub : 0 ≤ 4096 - a := by omega
  have hAssoc : 2 * g * ((4096 - a) * (4096 + a)) = (4096 - a) * (2 * g * (4096 + a)) := by
    have h1 : 2 * g * ((4096 - a) * (4096 + a)) = (2 * g * (4096 - a)) * (4096 + a) :=
      (Int.mul_assoc _ _ _).symm
    have h2 : 2 * g * (4096 - a) = (4096 - a) * (2 * g) := Int.mul_comm _ _
    rw [h1, h2, Int.mul_assoc]
  rw [hAssoc]
  exact Int.mul_le_mul_of_nonneg_left h2g h4096sub

theorem phiLinearQ12_isEvenHeadroom : IsEvenHeadroomQ12 phiLinearQ12 := by
  constructor
  · intro u
    simp [phiLinearQ12, Int.natAbs_neg]
  · intro u hu
    simp only [phiLinearQ12, hu, ↓reduceIte]
    omega

theorem phiConcaveQ12_isEvenHeadroom {g : Int} (hg0 : 0 ≤ g) (hg1 : g ≤ 1024) :
    IsEvenHeadroomQ12 (phiConcaveQ12 g) ∧ (∀ u : Int, phiConcaveQ12 g u ≤ phiLinearQ12 u) := by
  have hEven : ∀ u : Int, phiConcaveQ12 g (-u) = phiConcaveQ12 g u := by
    intro u
    have hsq : (-u) * (-u) = u * u := by
      rw [Int.neg_mul, Int.mul_neg, Int.neg_neg]
    simp [phiConcaveQ12, Int.natAbs_neg, hsq]
  have hBnd : ∀ u : Int, (u.natAbs : Int) ≤ 4096 →
      0 ≤ phiConcaveQ12 g u ∧ phiConcaveQ12 g u ≤ 4096 - (u.natAbs : Int) := by
    intro u hu
    simp only [phiConcaveQ12, hu, ↓reduceIte]
    have hAbsSq : u * u = (u.natAbs : Int) * (u.natAbs : Int) := by
      rcases Int.natAbs_eq u with h | h
      · conv => lhs; rw [h]
      · conv => lhs; rw [h]
        rw [Int.neg_mul, Int.mul_neg, Int.neg_neg]
    have huSq : u * u ≤ 4096 * 4096 := by
      rw [hAbsSq]
      have ha0 : 0 ≤ (u.natAbs : Int) := Int.natCast_nonneg _
      have h1 : (u.natAbs : Int) * (u.natAbs : Int) ≤ (u.natAbs : Int) * 4096 :=
        Int.mul_le_mul_of_nonneg_left hu ha0
      have h2 : (u.natAbs : Int) * 4096 ≤ 4096 * 4096 :=
        Int.mul_le_mul_of_nonneg_right hu (by decide)
      omega
    have hNum0 : 0 ≤ 2 * g * (4096 * 4096 - u * u) :=
      Int.mul_nonneg (by omega) (by omega)
    constructor
    · exact tdiv_nonneg_of_nonneg hNum0 (by decide)
    · exact tdiv_le_of_le_mul hNum0 (by decide) (by omega) (quad_envelope_le_linear hg0 hg1 hu)
  refine ⟨⟨hEven, hBnd⟩, ?_⟩
  intro u
  by_cases hu : (u.natAbs : Int) ≤ 4096
  · have hb := (hBnd u hu).2
    simpa [phiLinearQ12, hu] using hb
  · simp [phiConcaveQ12, phiLinearQ12, hu]

private theorem natAbs_add_le (a b : Int) :
    ((a + b).natAbs : Int) ≤ (a.natAbs : Int) + (b.natAbs : Int) := by
  have h := Int.natAbs_add_le a b
  omega

private theorem natAbs_mul_eq (a b : Int) :
    ((a * b).natAbs : Int) = (a.natAbs : Int) * (b.natAbs : Int) := by
  rw [Int.natAbs_mul, Int.natCast_mul]

/-- Theorem `05` (`even_envelope_v00_klein_parity_closure`):
    Master `V_{0,0}` Even-Envelope Headroom & Klein-Parity Closure Theorem over `Z^{64x64}` (`Q12`). -/
theorem even_envelope_v00_klein_parity_closure :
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
        diff = 2 * e * phi c0 ∧ (0 < diff ↔ e = 1))) := by
  refine ⟨phiLinearQ12_isEvenHeadroom, fun g hg0 hg1 => phiConcaveQ12_isEvenHeadroom hg0 hg1, ?_⟩
  intro phi hPhi
  have envLem : ∀ (a : ParityGrade) (c : Cell64),
      inParitySubspace64 a c → inParitySubspace64 (false, false) (fun x y => phi (c x y)) := by
    intro a c hc
    constructor
    · intro x y
      unfold reflectX64; simp [paritySign]
      have hcx := hc.1 x y; unfold reflectX64 at hcx; rw [hcx]
      cases a.1
      · simp [paritySign]
      · simp only [paritySign, ↓reduceIte]
        have hneg : (-1 : Int) * c x y = -(c x y) := by omega
        rw [hneg, hPhi.1]
    · intro x y
      unfold reflectY64; simp [paritySign]
      have hcy := hc.2 x y; unfold reflectY64 at hcy; rw [hcy]
      cases a.2
      · simp [paritySign]
      · simp only [paritySign, ↓reduceIte]
        have hneg : (-1 : Int) * c x y = -(c x y) := by omega
        rw [hneg, hPhi.1]
  have stepLem : ∀ (a : ParityGrade) (c f : Cell64),
      inParitySubspace64 a c → inParitySubspace64 a f →
      inParitySubspace64 a (dpwStepTdivQ12 phi c f) ∧
      inParitySubspace64 a (dpwStepScaledQ12 phi c f) := by
    intro a c f hc hf
    have hEnv := envLem a c hc
    constructor
    · constructor
      · intro x y
        unfold reflectX64 dpwStepTdivQ12
        have hcx := hc.1 x y; unfold reflectX64 at hcx
        have hfx := hf.1 x y; unfold reflectX64 at hfx
        have hex := hEnv.1 x y; unfold reflectX64 at hex; simp [paritySign] at hex
        rw [hex, hcx, hfx]
        have hm : phi (c x y) * (paritySign a.1 * f x y) = paritySign a.1 * (phi (c x y) * f x y) := by
          rw [← Int.mul_assoc, Int.mul_comm (phi (c x y)) (paritySign a.1), Int.mul_assoc]
        rw [hm, tdiv_paritySign_mul, ← Int.mul_add]
      · intro x y
        unfold reflectY64 dpwStepTdivQ12
        have hcy := hc.2 x y; unfold reflectY64 at hcy
        have hfy := hf.2 x y; unfold reflectY64 at hfy
        have hey := hEnv.2 x y; unfold reflectY64 at hey; simp [paritySign] at hey
        rw [hey, hcy, hfy]
        have hm : phi (c x y) * (paritySign a.2 * f x y) = paritySign a.2 * (phi (c x y) * f x y) := by
          rw [← Int.mul_assoc, Int.mul_comm (phi (c x y)) (paritySign a.2), Int.mul_assoc]
        rw [hm, tdiv_paritySign_mul, ← Int.mul_add]
    · constructor
      · intro x y
        unfold reflectX64 dpwStepScaledQ12
        have hcx := hc.1 x y; unfold reflectX64 at hcx
        have hfx := hf.1 x y; unfold reflectX64 at hfx
        have hex := hEnv.1 x y; unfold reflectX64 at hex; simp [paritySign] at hex
        rw [hex, hcx, hfx]
        cases a.1 <;> simp [paritySign, Int.mul_neg] <;> omega
      · intro x y
        unfold reflectY64 dpwStepScaledQ12
        have hcy := hc.2 x y; unfold reflectY64 at hcy
        have hfy := hf.2 x y; unfold reflectY64 at hfy
        have hey := hEnv.2 x y; unfold reflectY64 at hey; simp [paritySign] at hey
        rw [hey, hcy, hfy]
        cases a.2 <;> simp [paritySign, Int.mul_neg] <;> omega
  refine ⟨?railSafe, envLem, stepLem, ?orthog, ?blockMean, ?diffSign⟩
  case railSafe =>
    intro c f x y hc hf
    have ⟨hp0, hp1⟩ := hPhi.2 (c x y) hc
    have hphNat : ((phi (c x y)).natAbs : Int) = phi (c x y) := Int.natAbs_of_nonneg hp0
    have hProd : (((phi (c x y) * f x y).natAbs : Int)) ≤ (4096 - ((c x y).natAbs : Int)) * 4096 := by
      rw [natAbs_mul_eq, hphNat]
      have h1 : phi (c x y) * ((f x y).natAbs : Int) ≤ phi (c x y) * 4096 :=
        Int.mul_le_mul_of_nonneg_left hf hp0
      have h2 : phi (c x y) * 4096 ≤ (4096 - ((c x y).natAbs : Int)) * 4096 :=
        Int.mul_le_mul_of_nonneg_right hp1 (by decide)
      omega
    constructor
    · unfold dpwStepTdivQ12
      have hTdiv : (((Int.tdiv (phi (c x y) * f x y) 4096).natAbs : Int)) ≤ 4096 - ((c x y).natAbs : Int) :=
        natAbs_tdiv_le_of_le_mul (by decide) (by omega) hProd
      have hTri := natAbs_add_le (c x y) (Int.tdiv (phi (c x y) * f x y) 4096)
      omega
    · unfold dpwStepScaledQ12
      have hTri := natAbs_add_le (4096 * c x y) (phi (c x y) * f x y)
      have h4096c : (((4096 * c x y).natAbs : Int)) = 4096 * ((c x y).natAbs : Int) := by
        rw [natAbs_mul_eq]; rfl
      have hExpand : 4096 * ((c x y).natAbs : Int) + (4096 - ((c x y).natAbs : Int)) * 4096 = 4096 * 4096 := by
        rw [Int.sub_mul]
        omega
      omega
  case orthog =>
    intro a b c f g hab hc hf hg
    have ⟨hTdiv, hScaled⟩ := stepLem a c f hc hf
    exact ⟨paritySubspace64_orthog hab hTdiv hg, paritySubspace64_orthog hab hScaled hg⟩
  case blockMean =>
    intro x0 y0 w h c0 c f hcConst hxw hyh hfSum
    unfold blockSum64 dpwStepScaledQ12
    have hRewrite :
      sumRange w (fun dx => sumRange h (fun dy =>
        if hx : x0 + dx < 64 then
          if hy : y0 + dy < 64 then 4096 * c ⟨x0 + dx, hx⟩ ⟨y0 + dy, hy⟩ + phi (c ⟨x0 + dx, hx⟩ ⟨y0 + dy, hy⟩) * f ⟨x0 + dx, hx⟩ ⟨y0 + dy, hy⟩ else 0
        else 0)) =
      sumRange w (fun _ => sumRange h (fun _ => 4096 * c0)) +
      phi c0 * blockSum64 x0 y0 w h f := by
      unfold blockSum64
      rw [← sumRange_mul_left, ← sumRange_add]
      apply sumRange_congr
      intro dx hdx
      have hx : x0 + dx < 64 := by omega
      rw [← sumRange_mul_left, ← sumRange_add]
      apply sumRange_congr
      intro dy hdy
      have hy : y0 + dy < 64 := by omega
      simp only [hx, hy, ↓reduceDIte]
      have hcEq := hcConst ⟨x0 + dx, hx⟩ ⟨y0 + dy, hy⟩ (by dsimp; omega) (by dsimp; omega) (by dsimp; omega) (by dsimp; omega)
      rw [hcEq]
    rw [hRewrite, hfSum, Int.mul_zero, Int.add_zero]
    have hInner : sumRange w (fun _ => sumRange h (fun _ => 4096 * c0)) =
                  sumRange w (fun _ => (h : Int) * (4096 * c0)) :=
      sumRange_congr (fun _ _ => sumRange_const h (4096 * c0))
    rw [hInner, sumRange_const, ← Int.mul_assoc]
  case diffSign =>
    intro c0 e hpos he
    dsimp only
    rcases he with rfl | rfl <;> (constructor <;> omega)

end AirgapBounds
