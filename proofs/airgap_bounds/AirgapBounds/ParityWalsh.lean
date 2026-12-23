/-
  AirgapBounds/ParityWalsh.lean
  Theorem 01 (`walsh8_reflection_parity_grading`) & core `Z^8` / `Z^{8x8}` reflection-parity
  sum, inner-product, and orthogonal-projector lemmas (`Init`-only, zero floats, zero `native_decide`).
-/

import AirgapBounds.Defs
import AirgapBounds.Fixtures

namespace AirgapBounds

/-- Exhaustive 8-case eliminator for `Fin 8` (builds compact proof terms without `ofReduceBool`). -/
theorem forallFin8 {P : Fin 8 → Prop}
    (h0 : P ⟨0, by decide⟩) (h1 : P ⟨1, by decide⟩)
    (h2 : P ⟨2, by decide⟩) (h3 : P ⟨3, by decide⟩)
    (h4 : P ⟨4, by decide⟩) (h5 : P ⟨5, by decide⟩)
    (h6 : P ⟨6, by decide⟩) (h7 : P ⟨7, by decide⟩) :
    ∀ u : Fin 8, P u := by
  intro ⟨n, hn⟩
  match n with
  | 0 => exact h0
  | 1 => exact h1
  | 2 => exact h2
  | 3 => exact h3
  | 4 => exact h4
  | 5 => exact h5
  | 6 => exact h6
  | 7 => exact h7
  | m + 8 => omega

theorem rev8_involutive (k : Fin 8) : rev8 (rev8 k) = k := by
  apply Fin.ext
  dsimp [rev8]
  omega

theorem reflect1D_involutive (f : Vec8) (k : Fin 8) :
    reflect1D (reflect1D f) k = f k := by
  dsimp [reflect1D]
  rw [rev8_involutive]

theorem reflectX_involutive (f : Cell8) (x y : Fin 8) :
    reflectX (reflectX f) x y = f x y := by
  dsimp [reflectX]
  rw [rev8_involutive]

theorem reflectY_involutive (f : Cell8) (x y : Fin 8) :
    reflectY (reflectY f) x y = f x y := by
  dsimp [reflectY]
  rw [rev8_involutive]

theorem paritySign_sq (p : Bool) : paritySign p * paritySign p = 1 := by
  cases p <;> decide

theorem paritySign_mul_opp {p q : Bool} (hne : p ≠ q) :
    paritySign p * paritySign q = -1 := by
  cases p <;> cases q
  · exact False.elim (hne rfl)
  · decide
  · decide
  · exact False.elim (hne rfl)

theorem sum8_congr {f g : Fin 8 → Int} (h : ∀ k : Fin 8, f k = g k) :
    sum8 f = sum8 g := by
  unfold sum8
  rw [h ⟨0, by decide⟩, h ⟨1, by decide⟩, h ⟨2, by decide⟩, h ⟨3, by decide⟩,
      h ⟨4, by decide⟩, h ⟨5, by decide⟩, h ⟨6, by decide⟩, h ⟨7, by decide⟩]

theorem sum8_rev8 (f : Fin 8 → Int) :
    sum8 (fun k => f (rev8 k)) = sum8 f := by
  have r0 : rev8 0 = 7 := by decide
  have r1 : rev8 1 = 6 := by decide
  have r2 : rev8 2 = 5 := by decide
  have r3 : rev8 3 = 4 := by decide
  have r4 : rev8 4 = 3 := by decide
  have r5 : rev8 5 = 2 := by decide
  have r6 : rev8 6 = 1 := by decide
  have r7 : rev8 7 = 0 := by decide
  dsimp [sum8]
  rw [r0, r1, r2, r3, r4, r5, r6, r7]
  omega

theorem sum8_add (f g : Fin 8 → Int) :
    sum8 (fun k => f k + g k) = sum8 f + sum8 g := by
  dsimp [sum8]
  omega

theorem sum8_neg (f : Fin 8 → Int) :
    sum8 (fun k => -(f k)) = -(sum8 f) := by
  dsimp [sum8]
  omega

theorem sum8_mul_left (c : Int) (f : Fin 8 → Int) :
    sum8 (fun k => c * f k) = c * sum8 f := by
  dsimp [sum8]
  repeat rw [Int.mul_add]

theorem sum8_mul_right (f : Fin 8 → Int) (c : Int) :
    sum8 (fun k => f k * c) = sum8 f * c := by
  dsimp [sum8]
  repeat rw [Int.add_mul]

theorem inner2D_add_right (v f g : Cell8) :
    inner2D v (cellAdd f g) = inner2D v f + inner2D v g := by
  unfold inner2D cellAdd
  have hRow : ∀ x : Fin 8,
      sum8 (fun y => v x y * (f x y + g x y)) =
      sum8 (fun y => v x y * f x y) + sum8 (fun y => v x y * g x y) := by
    intro x
    rw [← sum8_add]
    apply sum8_congr
    intro y
    exact Int.mul_add (v x y) (f x y) (g x y)
  rw [sum8_congr hRow, sum8_add]

theorem inner2D_scale_right (c : Int) (v f : Cell8) :
    inner2D v (cellScale c f) = c * inner2D v f := by
  unfold inner2D cellScale
  have hRow : ∀ x : Fin 8,
      sum8 (fun y => v x y * (c * f x y)) =
      c * sum8 (fun y => v x y * f x y) := by
    intro x
    rw [← sum8_mul_left]
    apply sum8_congr
    intro y
    ac_rfl
  rw [sum8_congr hRow, sum8_mul_left]

theorem inner2D_orthog_of_ne_grade (a b : ParityGrade) (f g : Cell8)
    (hne : a ≠ b) (hf : inParitySubspace a f) (hg : inParitySubspace b g) :
    inner2D f g = 0 := by
  cases a with
  | mk ax ay =>
    cases b with
    | mk bx by_ =>
      by_cases hax : ax = bx
      · subst hax
        have hay : ay ≠ by_ := fun h => hne (by rw [h])
        have hSign : paritySign ay * paritySign by_ = -1 := paritySign_mul_opp hay
        have hRowZero : ∀ x : Fin 8, sum8 (fun y => f x y * g x y) = 0 := by
          intro x
          have hRef : sum8 (fun y => f x y * g x y) = -(sum8 (fun y => f x y * g x y)) := by
            calc
              sum8 (fun y => f x y * g x y)
                  = sum8 (fun y => f x (rev8 y) * g x (rev8 y)) := (sum8_rev8 _).symm
              _ = sum8 (fun y => -(f x y * g x y)) := by
                  apply sum8_congr
                  intro y
                  have hfy := hf.2 x y
                  have hgy := hg.2 x y
                  dsimp [reflectY] at hfy hgy
                  rw [hfy, hgy]
                  calc
                    (paritySign ay * f x y) * (paritySign by_ * g x y)
                        = (paritySign ay * paritySign by_) * (f x y * g x y) := by ac_rfl
                    _ = (-1) * (f x y * g x y) := by rw [hSign]
                    _ = -(f x y * g x y) := by omega
              _ = -(sum8 (fun y => f x y * g x y)) := sum8_neg _
          omega
        unfold inner2D
        rw [sum8_congr hRowZero]
        rfl
      · have hSign : paritySign ax * paritySign bx = -1 := paritySign_mul_opp hax
        have hRef : inner2D f g = -(inner2D f g) := by
          unfold inner2D
          calc
            sum8 (fun x => sum8 (fun y => f x y * g x y))
                = sum8 (fun x => sum8 (fun y => f (rev8 x) y * g (rev8 x) y)) :=
                    (sum8_rev8 (fun x => sum8 (fun y => f x y * g x y))).symm
            _ = sum8 (fun x => -(sum8 (fun y => f x y * g x y))) := by
                apply sum8_congr
                intro x
                rw [← sum8_neg]
                apply sum8_congr
                intro y
                have hfx := hf.1 x y
                have hgx := hg.1 x y
                dsimp [reflectX] at hfx hgx
                rw [hfx, hgx]
                calc
                  (paritySign ax * f x y) * (paritySign bx * g x y)
                      = (paritySign ax * paritySign bx) * (f x y * g x y) := by ac_rfl
                  _ = (-1) * (f x y * g x y) := by rw [hSign]
                  _ = -(f x y * g x y) := by omega
            _ = -(sum8 (fun x => sum8 (fun y => f x y * g x y))) := sum8_neg _
        omega

theorem projParity4_sum_four (f : Cell8) (x y : Fin 8) :
    projParity4 (false, false) f x y + projParity4 (true, false) f x y +
    projParity4 (false, true) f x y + projParity4 (true, true) f x y = 4 * f x y := by
  dsimp [projParity4, paritySign]
  omega

theorem projParity4_in_subspace (a : ParityGrade) (f : Cell8) :
    inParitySubspace a (projParity4 a f) := by
  cases a with
  | mk ax ay =>
    constructor
    · intro x y
      dsimp [reflectX, projParity4]
      rw [rev8_involutive]
      cases ax <;> cases ay <;> dsimp [paritySign] <;> omega
    · intro x y
      dsimp [reflectY, projParity4]
      rw [rev8_involutive]
      cases ax <;> cases ay <;> dsimp [paritySign] <;> omega

theorem projParity4_add (a : ParityGrade) (f g : Cell8) (x y : Fin 8) :
    projParity4 a (cellAdd f g) x y = projParity4 a f x y + projParity4 a g x y := by
  dsimp [projParity4, cellAdd]
  rw [Int.mul_add, Int.mul_add, Int.mul_add]
  omega

theorem projParity4_scale (a : ParityGrade) (c : Int) (f : Cell8) (x y : Fin 8) :
    projParity4 a (cellScale c f) x y = c * projParity4 a f x y := by
  dsimp [projParity4, cellScale]
  have e1 : paritySign a.1 * (c * f (rev8 x) y) = c * (paritySign a.1 * f (rev8 x) y) := by ac_rfl
  have e2 : paritySign a.2 * (c * f x (rev8 y)) = c * (paritySign a.2 * f x (rev8 y)) := by ac_rfl
  have e3 : (paritySign a.1 * paritySign a.2) * (c * f (rev8 x) (rev8 y)) =
      c * ((paritySign a.1 * paritySign a.2) * f (rev8 x) (rev8 y)) := by ac_rfl
  rw [e1, e2, e3]
  repeat rw [Int.mul_add]

theorem inParitySubspace_revXY {b : ParityGrade} {u : Cell8}
    (hu : inParitySubspace b u) (x y : Fin 8) :
    u (rev8 x) (rev8 y) = (paritySign b.1 * paritySign b.2) * u x y := by
  have hx := hu.1 x (rev8 y)
  have hy := hu.2 x y
  dsimp [reflectX, reflectY] at hx hy
  rw [hx, hy]
  ac_rfl

theorem projParity4_self (a : ParityGrade) (u : Cell8)
    (hu : inParitySubspace a u) (x y : Fin 8) :
    projParity4 a u x y = 4 * u x y := by
  have hx : u (rev8 x) y = paritySign a.1 * u x y := hu.1 x y
  have hy : u x (rev8 y) = paritySign a.2 * u x y := hu.2 x y
  have hxy : u (rev8 x) (rev8 y) = (paritySign a.1 * paritySign a.2) * u x y :=
    inParitySubspace_revXY hu x y
  dsimp [projParity4]
  rw [hx, hy, hxy]
  cases a with
  | mk ax ay =>
    cases ax <;> cases ay <;> dsimp [paritySign] <;> omega

theorem projParity4_other (a b : ParityGrade) (u : Cell8)
    (hne : a ≠ b) (hu : inParitySubspace b u) (x y : Fin 8) :
    projParity4 a u x y = 0 := by
  have hx : u (rev8 x) y = paritySign b.1 * u x y := hu.1 x y
  have hy : u x (rev8 y) = paritySign b.2 * u x y := hu.2 x y
  have hxy : u (rev8 x) (rev8 y) = (paritySign b.1 * paritySign b.2) * u x y :=
    inParitySubspace_revXY hu x y
  dsimp [projParity4]
  rw [hx, hy, hxy]
  cases a with
  | mk ax ay =>
    cases b with
    | mk bx by_ =>
      cases ax <;> cases ay <;> cases bx <;> cases by_
      · exact False.elim (hne rfl)
      · dsimp [paritySign]; omega
      · dsimp [paritySign]; omega
      · dsimp [paritySign]; omega
      · dsimp [paritySign]; omega
      · exact False.elim (hne rfl)
      · dsimp [paritySign]; omega
      · dsimp [paritySign]; omega
      · dsimp [paritySign]; omega
      · dsimp [paritySign]; omega
      · exact False.elim (hne rfl)
      · dsimp [paritySign]; omega
      · dsimp [paritySign]; omega
      · dsimp [paritySign]; omega
      · dsimp [paritySign]; omega
      · exact False.elim (hne rfl)

private theorem walsh1D_reflect_all :
    ∀ (u k : Fin 8), reflect1D (walsh1D u) k = paritySign (walshParityBit u) * walsh1D u k := by
  apply forallFin8 <;> (apply forallFin8 <;> decide)

private theorem walsh1D_orthog_all :
    ∀ (u v : Fin 8), inner1D (walsh1D u) (walsh1D v) = if u = v then 8 else 0 := by
  apply forallFin8 <;> (apply forallFin8 <;> decide)

private theorem inner2D_walsh2D_factor (u v u' v' : Fin 8) :
    inner2D (walsh2D u v) (walsh2D u' v') =
    inner1D (walsh1D u) (walsh1D u') * inner1D (walsh1D v) (walsh1D v') := by
  unfold inner2D inner1D walsh2D walsh1D
  have hRow : ∀ x : Fin 8,
      sum8 (fun y => (walsh8 u x * walsh8 v y) * (walsh8 u' x * walsh8 v' y)) =
      (walsh8 u x * walsh8 u' x) * sum8 (fun y => walsh8 v y * walsh8 v' y) := by
    intro x
    rw [← sum8_mul_left]
    apply sum8_congr
    intro y
    ac_rfl
  rw [sum8_congr hRow, sum8_mul_right]

/-- Public Theorem 01: `walsh8_reflection_parity_grading` -/
theorem walsh8_reflection_parity_grading :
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
        minRunGe2_2D (walsh2D m.1 m.2) = true)) := by
  refine ⟨reflect1D_involutive, ?_, walsh1D_reflect_all, walsh1D_orthog_all,
          ?_, ?_, ?_, inner2D_orthog_of_ne_grade, projParity4_sum_four,
          projParity4_in_subspace, ?_⟩
  · refine ⟨by decide, by decide, ?_⟩
    apply forallFin8 <;> decide
  · intro ⟨ax, ay⟩
    cases ax <;> cases ay <;> decide
  · intro u v
    constructor
    · intro x y
      have hx := walsh1D_reflect_all u x
      dsimp [reflectX, walsh2D, modeGrade]
      dsimp [reflect1D, walsh1D] at hx
      rw [hx]
      ac_rfl
    · intro x y
      have hy := walsh1D_reflect_all v y
      dsimp [reflectY, walsh2D, modeGrade]
      dsimp [reflect1D, walsh1D] at hy
      rw [hy]
      ac_rfl
  · intro u v u' v'
    rw [inner2D_walsh2D_factor, walsh1D_orthog_all u u', walsh1D_orthog_all v v']
    by_cases hu : u = u'
    · subst hu
      by_cases hv : v = v'
      · subst hv; simp
      · simp [hv]
    · simp [hu]
  · refine ⟨by decide, by decide, by decide⟩

end AirgapBounds
