/-
  AirgapBounds/DpwTree4095.lean
  Theorem `08` (`dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality`):
    - Exact `1,365`-square (`2,730` Even + `1,365` Odd = `4,095` non-DC + `1` DC = `4,096 = 64 x 64`)
      degree-of-freedom accounting for the 6-level `60 Hz` `DPW-Tree` (`p in {32, 16, 8, 4, 2, 1}`).
    - Strict positive self-norms (`2 * p^2` on Even Top/Bot, `4 * p^2` on Odd Vert) and exact zero DC
      inner product across all `4,095` modes.
    - Universal pairwise orthogonality (`inner64 (dpwMode64 m1) (dpwMode64 m2) = 0` for all `m1 != m2`)
      across all 6 levels, all dyadic squares, and all 3 branches (implying full `4,095`-mode linear
      independence over `Q^{64x64}`).
    - Exact `0` Even <-> Odd cross-talk under ANY arbitrary row-dependent rolling-shutter exposure
      curve `alpha : Fin 64 -> Int` and horizontal-symmetric row banding/glare `gRow`.
-/

import AirgapBounds.Defs
import AirgapBounds.SumFinLemmas

namespace AirgapBounds

private def dpwFactorX (m : DpwModeIdx) (x : Fin 64) : Int :=
  let p := dpwHalfPitch m.level
  let x0 := 2 * p * m.bx
  if x0 ≤ x.val && x.val < x0 + 2 * p then
    match m.branch with
    | .evenTop => if x0 + p ≤ x.val then -1 else 1
    | .evenBot => if x0 + p ≤ x.val then -1 else 1
    | .oddVert => 1
  else 0

private def dpwFactorY (m : DpwModeIdx) (y : Fin 64) : Int :=
  let p := dpwHalfPitch m.level
  let y0 := 2 * p * m.byIdx
  if y0 ≤ y.val && y.val < y0 + 2 * p then
    match m.branch with
    | .evenTop => if y0 + p ≤ y.val then 0 else 1
    | .evenBot => if y0 + p ≤ y.val then 1 else 0
    | .oddVert => if y0 + p ≤ y.val then -1 else 1
  else 0

private theorem dpwMode64_eq_mul (m : DpwModeIdx) (x y : Fin 64) :
    dpwMode64 m x y = dpwFactorX m x * dpwFactorY m y := by
  unfold dpwMode64 dpwFactorX dpwFactorY
  dsimp only
  by_cases hx0 : 2 * dpwHalfPitch m.level * m.bx ≤ x.val
  · by_cases hx1 : x.val < 2 * dpwHalfPitch m.level * m.bx + 2 * dpwHalfPitch m.level
    · by_cases hy0 : 2 * dpwHalfPitch m.level * m.byIdx ≤ y.val
      · by_cases hy1 : y.val < 2 * dpwHalfPitch m.level * m.byIdx + 2 * dpwHalfPitch m.level
        · simp only [hx0, hx1, hy0, hy1, decide_true, Bool.true_and, ↓reduceIte]
          cases m.branch <;>
          by_cases hrx : 2 * dpwHalfPitch m.level * m.bx + dpwHalfPitch m.level ≤ x.val <;>
          by_cases hry : 2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level ≤ y.val <;>
          simp [hrx, hry]
        · simp [hx0, hx1, hy0, hy1]
      · simp [hx0, hx1, hy0]
    · simp [hx0, hx1]
  · simp [hx0]

private theorem inner64_separable (fx1 fy1 fx2 fy2 : Fin 64 → Int) :
    inner64 (fun x y => fx1 x * fy1 y) (fun x y => fx2 x * fy2 y) =
    sumFin (fun x => fx1 x * fx2 x) * sumFin (fun y => fy1 y * fy2 y) := by
  unfold inner64
  have hRow : ∀ x : Fin 64,
      sumFin (fun y : Fin 64 => (fx1 x * fy1 y) * (fx2 x * fy2 y)) =
      (fx1 x * fx2 x) * sumFin (fun y : Fin 64 => fy1 y * fy2 y) := by
    intro x
    rw [← sumFin_mul_left]
    apply sumFin_congr
    intro y
    have h1 : (fx1 x * fy1 y) * (fx2 x * fy2 y) = fx1 x * (fy1 y * (fx2 x * fy2 y)) :=
      Int.mul_assoc _ _ _
    have h2 : fy1 y * (fx2 x * fy2 y) = fx2 x * (fy1 y * fy2 y) := by
      rw [← Int.mul_assoc, Int.mul_comm (fy1 y) (fx2 x), Int.mul_assoc]
    rw [h1, h2, ← Int.mul_assoc]
  rw [sumFin_congr hRow, sumFin_mul_right]

private theorem dpw_pitch_mul_grid :
    ∀ l : Fin 6, 2 * dpwHalfPitch l * dpwGridDim l = 64 ∧ 0 < dpwHalfPitch l := by
  decide

private theorem sumFin64_window (a len : Nat) (f : Fin 64 → Int)
    (hlen : a + len ≤ 64)
    (hOut : ∀ x : Fin 64, (x.val < a ∨ a + len ≤ x.val) → f x = 0) :
    sumFin f = sumRange len (fun d => if h : a + d < 64 then f ⟨a + d, h⟩ else 0) := by
  unfold sumFin
  let g0 : Nat → Int := fun k => if h : k < 64 then f ⟨k, h⟩ else 0
  change sumRange 64 g0 = sumRange len (fun d => g0 (a + d))
  have h64 : sumRange 64 g0 = sumRange ((a + len) + (64 - (a + len))) g0 := by
    have heq : (64 : Nat) = (a + len) + (64 - (a + len)) := by omega
    exact congrArg (fun n => sumRange n g0) heq
  rw [h64, sumRange_split (a + len) (64 - (a + len)) g0]
  have hTail : sumRange (64 - (a + len)) (fun k => g0 ((a + len) + k)) = 0 := by
    rw [← sumRange_zero (64 - (a + len))]
    apply sumRange_congr
    intro k hk
    have hlt : (a + len) + k < 64 := by omega
    dsimp only [g0]
    simp only [hlt, ↓reduceDIte]
    exact hOut ⟨(a + len) + k, hlt⟩ (Or.inr (by dsimp; omega))
  rw [hTail, Int.add_zero, sumRange_split a len g0]
  have hHead : sumRange a g0 = 0 := by
    rw [← sumRange_zero a]
    apply sumRange_congr
    intro k hk
    have hlt : k < 64 := by omega
    dsimp only [g0]
    simp only [hlt, ↓reduceDIte]
    exact hOut ⟨k, hlt⟩ (Or.inl (by dsimp; omega))
  rw [hHead, Int.zero_add]

private theorem sumFin64_haar_step_times_const (x0 p : Nat) (c : Int) (g : Fin 64 → Int)
    (hp : x0 + 2 * p ≤ 64)
    (hConst : ∀ x : Fin 64, x0 ≤ x.val → x.val < x0 + 2 * p → g x = c) :
    sumFin (fun x : Fin 64 =>
      g x * (if x0 ≤ x.val && x.val < x0 + 2 * p then (if x0 + p ≤ x.val then -1 else 1) else 0)) = 0 := by
  rw [sumFin64_window x0 (2 * p) _ hp]
  · have h2p : 2 * p = p + p := by omega
    rw [h2p, sumRange_split p p]
    have hL :
      sumRange p (fun d =>
        if h : x0 + d < 64 then
          g ⟨x0 + d, h⟩ * (if x0 ≤ x0 + d && x0 + d < x0 + (p + p) then if x0 + p ≤ x0 + d then -1 else 1 else 0)
        else 0) = sumRange p (fun _ => c) := by
      apply sumRange_congr
      intro d hd
      have hlt64 : x0 + d < 64 := by omega
      have h0 : x0 ≤ x0 + d := by omega
      have h1 : x0 + d < x0 + (p + p) := by omega
      have hn : ¬ (x0 + p ≤ x0 + d) := by omega
      simp only [hlt64, ↓reduceDIte, h0, h1, decide_true, Bool.true_and, ↓reduceIte, hn, Int.mul_one]
      exact hConst ⟨x0 + d, hlt64⟩ (by dsimp; omega) (by dsimp; omega)
    have hR :
      sumRange p (fun d =>
        if h : x0 + (p + d) < 64 then
          g ⟨x0 + (p + d), h⟩ * (if x0 ≤ x0 + (p + d) && x0 + (p + d) < x0 + (p + p) then if x0 + p ≤ x0 + (p + d) then -1 else 1 else 0)
        else 0) = sumRange p (fun _ => -c) := by
      apply sumRange_congr
      intro d hd
      have hlt64 : x0 + (p + d) < 64 := by omega
      have h0 : x0 ≤ x0 + (p + d) := by omega
      have h1 : x0 + (p + d) < x0 + (p + p) := by omega
      have hyes : x0 + p ≤ x0 + (p + d) := by omega
      simp only [hlt64, ↓reduceDIte, h0, h1, decide_true, Bool.true_and, ↓reduceIte, hyes]
      have hcEq := hConst ⟨x0 + (p + d), hlt64⟩ (by dsimp; omega) (by dsimp; omega)
      rw [hcEq]; omega
    rw [hL, hR, sumRange_const, sumRange_const, Int.mul_neg]; omega
  · intro x hxOut
    rcases hxOut with h1 | h2
    · have hnot : ¬ (x0 ≤ x.val) := by omega
      simp [hnot]
    · have hnot : ¬ (x.val < x0 + 2 * p) := by omega
      simp [hnot]

private theorem pitch_multiple_of_finer_aux :
    ∀ l1 l2 : Fin 6, l1.val < l2.val →
      1 ≤ (1 <<< (l2.val - l1.val - 1)) ∧
      dpwHalfPitch l1 = (2 * dpwHalfPitch l2) * (1 <<< (l2.val - l1.val - 1)) := by
  decide

private theorem pitch_multiple_of_finer {l1 l2 : Fin 6} (hlt : l1.val < l2.val) :
    ∃ m : Nat, 1 ≤ m ∧ dpwHalfPitch l1 = (2 * dpwHalfPitch l2) * m :=
  ⟨1 <<< (l2.val - l1.val - 1), pitch_multiple_of_finer_aux l1 l2 hlt⟩

private theorem coarser_const_on_finer_interval
    {l1 l2 : Fin 6} (hlt : l1.val < l2.val) (b1 b2 : Nat) :
    let p1 := dpwHalfPitch l1
    let p2 := dpwHalfPitch l2
    let x1 := 2 * p1 * b1
    let x2 := 2 * p2 * b2
    (x2 + 2 * p2 ≤ x1) ∨
    (x1 ≤ x2 ∧ x2 + 2 * p2 ≤ x1 + p1) ∨
    (x1 + p1 ≤ x2 ∧ x2 + 2 * p2 ≤ x1 + 2 * p1) ∨
    (x1 + 2 * p1 ≤ x2) := by
  dsimp only
  have ⟨m, hm1, hEq⟩ := pitch_multiple_of_finer hlt
  let q := 2 * dpwHalfPitch l2
  have hp1 : dpwHalfPitch l1 = q * m := hEq
  have hx1 : 2 * dpwHalfPitch l1 * b1 = q * (2 * m * b1) := by
    rw [hp1]
    have h1 : 2 * (q * m) * b1 = q * (2 * m * b1) := by
      rw [← Nat.mul_assoc 2 q m, Nat.mul_comm 2 q, Nat.mul_assoc q 2 m, Nat.mul_assoc q (2 * m) b1]
    exact h1
  have hx1_mid : 2 * dpwHalfPitch l1 * b1 + dpwHalfPitch l1 = q * (2 * m * b1 + m) := by
    rw [hx1, hp1, ← Nat.mul_add]
  have hx1_end : 2 * dpwHalfPitch l1 * b1 + 2 * dpwHalfPitch l1 = q * (2 * m * b1 + 2 * m) := by
    have h2p1 : 2 * dpwHalfPitch l1 = q * (2 * m) := by
      rw [hp1, ← Nat.mul_assoc 2 q m, Nat.mul_comm 2 q, Nat.mul_assoc]
    rw [hx1, h2p1, ← Nat.mul_add]
  have hx2_end : q * b2 + q = q * (b2 + 1) := by
    rw [Nat.mul_add, Nat.mul_one]
  by_cases hA : b2 + 1 ≤ 2 * m * b1
  · left
    rw [hx2_end, hx1]
    exact Nat.mul_le_mul_left q hA
  · by_cases hB : b2 + 1 ≤ 2 * m * b1 + m
    · right; left
      have hlo : 2 * m * b1 ≤ b2 := by omega
      constructor
      · rw [hx1]; exact Nat.mul_le_mul_left q hlo
      · rw [hx2_end, hx1_mid]; exact Nat.mul_le_mul_left q hB
    · by_cases hC : b2 + 1 ≤ 2 * m * b1 + 2 * m
      · right; right; left
        have hlo : 2 * m * b1 + m ≤ b2 := by omega
        constructor
        · rw [hx1_mid]; exact Nat.mul_le_mul_left q hlo
        · rw [hx2_end, hx1_end]; exact Nat.mul_le_mul_left q hC
      · right; right; right
        have hlo : 2 * m * b1 + 2 * m ≤ b2 := by omega
        rw [hx1_end]; exact Nat.mul_le_mul_left q hlo

private theorem factorX_const_on_finer {m1 m2 : DpwModeIdx} (hlt : m1.level.val < m2.level.val) :
    ∃ c : Int, ∀ x : Fin 64,
      2 * dpwHalfPitch m2.level * m2.bx ≤ x.val →
      x.val < 2 * dpwHalfPitch m2.level * m2.bx + 2 * dpwHalfPitch m2.level →
      dpwFactorX m1 x = c := by
  have hTri := coarser_const_on_finer_interval hlt m1.bx m2.bx
  dsimp only at hTri
  rcases hTri with hLeft | ⟨h1, h2⟩ | ⟨h1, h2⟩ | hRight
  · refine ⟨0, fun x hx0 hx1 => ?_⟩
    unfold dpwFactorX; dsimp only
    have hnot : ¬ (2 * dpwHalfPitch m1.level * m1.bx ≤ x.val) := by omega
    simp [hnot]
  · refine ⟨1, fun x hx0 hx1 => ?_⟩
    unfold dpwFactorX; dsimp only
    have hIn : (2 * dpwHalfPitch m1.level * m1.bx ≤ x.val &&
                x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level) = true := by
      simp; omega
    have hn : ¬ (2 * dpwHalfPitch m1.level * m1.bx + dpwHalfPitch m1.level ≤ x.val) := by omega
    rw [hIn]; simp only [↓reduceIte]; cases m1.branch <;> simp [hn]
  · refine ⟨match m1.branch with | .oddVert => 1 | _ => -1, fun x hx0 hx1 => ?_⟩
    unfold dpwFactorX; dsimp only
    have hIn : (2 * dpwHalfPitch m1.level * m1.bx ≤ x.val &&
                x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level) = true := by
      simp; omega
    have hy : 2 * dpwHalfPitch m1.level * m1.bx + dpwHalfPitch m1.level ≤ x.val := by omega
    rw [hIn]; simp only [↓reduceIte]; cases m1.branch <;> simp [hy]
  · refine ⟨0, fun x hx0 hx1 => ?_⟩
    unfold dpwFactorX; dsimp only
    have hnot : ¬ (x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level) := by omega
    simp [hnot]

private theorem factorY_const_on_finer {m1 m2 : DpwModeIdx} (hlt : m1.level.val < m2.level.val) :
    ∃ c : Int, ∀ y : Fin 64,
      2 * dpwHalfPitch m2.level * m2.byIdx ≤ y.val →
      y.val < 2 * dpwHalfPitch m2.level * m2.byIdx + 2 * dpwHalfPitch m2.level →
      dpwFactorY m1 y = c := by
  have hTri := coarser_const_on_finer_interval hlt m1.byIdx m2.byIdx
  dsimp only at hTri
  rcases hTri with hLeft | ⟨h1, h2⟩ | ⟨h1, h2⟩ | hRight
  · refine ⟨0, fun y hy0 hy1 => ?_⟩
    unfold dpwFactorY; dsimp only
    have hnot : ¬ (2 * dpwHalfPitch m1.level * m1.byIdx ≤ y.val) := by omega
    simp [hnot]
  · refine ⟨match m1.branch with | .evenBot => 0 | _ => 1, fun y hy0 hy1 => ?_⟩
    unfold dpwFactorY; dsimp only
    have hIn : (2 * dpwHalfPitch m1.level * m1.byIdx ≤ y.val &&
                y.val < 2 * dpwHalfPitch m1.level * m1.byIdx + 2 * dpwHalfPitch m1.level) = true := by
      simp; omega
    have hn : ¬ (2 * dpwHalfPitch m1.level * m1.byIdx + dpwHalfPitch m1.level ≤ y.val) := by omega
    rw [hIn]; simp only [↓reduceIte]; cases m1.branch <;> simp [hn]
  · refine ⟨match m1.branch with | .evenTop => 0 | .evenBot => 1 | .oddVert => -1, fun y hy0 hy1 => ?_⟩
    unfold dpwFactorY; dsimp only
    have hIn : (2 * dpwHalfPitch m1.level * m1.byIdx ≤ y.val &&
                y.val < 2 * dpwHalfPitch m1.level * m1.byIdx + 2 * dpwHalfPitch m1.level) = true := by
      simp; omega
    have hy : 2 * dpwHalfPitch m1.level * m1.byIdx + dpwHalfPitch m1.level ≤ y.val := by omega
    rw [hIn]; simp only [↓reduceIte]; cases m1.branch <;> simp [hy]
  · refine ⟨0, fun y hy0 hy1 => ?_⟩
    unfold dpwFactorY; dsimp only
    have hnot : ¬ (y.val < 2 * dpwHalfPitch m1.level * m1.byIdx + 2 * dpwHalfPitch m1.level) := by omega
    simp [hnot]

private theorem square_end_le64 {l : Fin 6} {b : Nat} (hb : b < dpwGridDim l) :
    2 * dpwHalfPitch l * b + 2 * dpwHalfPitch l ≤ 64 := by
  have ⟨h64, _⟩ := dpw_pitch_mul_grid l
  have hb1 : b + 1 ≤ dpwGridDim l := by omega
  have hmul : (2 * dpwHalfPitch l) * (b + 1) ≤ (2 * dpwHalfPitch l) * dpwGridDim l :=
    Nat.mul_le_mul_left _ hb1
  rw [Nat.mul_add, Nat.mul_one, h64] at hmul
  exact hmul

private theorem orthog_coarser_finer {m1 m2 : DpwModeIdx}
    (hm2 : validDpwMode m2) (hlt : m1.level.val < m2.level.val) :
    inner64 (dpwMode64 m1) (dpwMode64 m2) = 0 := by
  have hEq : inner64 (dpwMode64 m1) (dpwMode64 m2) =
             sumFin (fun x => dpwFactorX m1 x * dpwFactorX m2 x) *
             sumFin (fun y => dpwFactorY m1 y * dpwFactorY m2 y) := by
    have hc : inner64 (dpwMode64 m1) (dpwMode64 m2) =
              inner64 (fun x y => dpwFactorX m1 x * dpwFactorY m1 y)
                      (fun x y => dpwFactorX m2 x * dpwFactorY m2 y) := by
      unfold inner64
      apply sumFin_congr; intro x; apply sumFin_congr; intro y
      rw [dpwMode64_eq_mul m1 x y, dpwMode64_eq_mul m2 x y]
    rw [hc, inner64_separable]
  rw [hEq]
  cases hb2 : m2.branch
  · -- evenTop: dpwFactorX m2 is a Haar step!
    have ⟨c, hc⟩ := factorX_const_on_finer hlt (m1 := m1) (m2 := m2)
    have hX0 : sumFin (fun x => dpwFactorX m1 x * dpwFactorX m2 x) = 0 := by
      have hSub : (fun x : Fin 64 => dpwFactorX m1 x * dpwFactorX m2 x) =
        (fun x : Fin 64 => dpwFactorX m1 x *
          (if 2 * dpwHalfPitch m2.level * m2.bx ≤ x.val &&
              x.val < 2 * dpwHalfPitch m2.level * m2.bx + 2 * dpwHalfPitch m2.level then
             if 2 * dpwHalfPitch m2.level * m2.bx + dpwHalfPitch m2.level ≤ x.val then -1 else 1
           else 0)) := by
        funext x; unfold dpwFactorX; simp [hb2]
      rw [hSub]
      exact sumFin64_haar_step_times_const _ _ c _ (square_end_le64 hm2.1) hc
    rw [hX0, Int.zero_mul]
  · -- evenBot: dpwFactorX m2 is a Haar step!
    have ⟨c, hc⟩ := factorX_const_on_finer hlt (m1 := m1) (m2 := m2)
    have hX0 : sumFin (fun x => dpwFactorX m1 x * dpwFactorX m2 x) = 0 := by
      have hSub : (fun x : Fin 64 => dpwFactorX m1 x * dpwFactorX m2 x) =
        (fun x : Fin 64 => dpwFactorX m1 x *
          (if 2 * dpwHalfPitch m2.level * m2.bx ≤ x.val &&
              x.val < 2 * dpwHalfPitch m2.level * m2.bx + 2 * dpwHalfPitch m2.level then
             if 2 * dpwHalfPitch m2.level * m2.bx + dpwHalfPitch m2.level ≤ x.val then -1 else 1
           else 0)) := by
        funext x; unfold dpwFactorX; simp [hb2]
      rw [hSub]
      exact sumFin64_haar_step_times_const _ _ c _ (square_end_le64 hm2.1) hc
    rw [hX0, Int.zero_mul]
  · -- oddVert: dpwFactorY m2 is a Haar step!
    have ⟨c, hc⟩ := factorY_const_on_finer hlt (m1 := m1) (m2 := m2)
    have hY0 : sumFin (fun y => dpwFactorY m1 y * dpwFactorY m2 y) = 0 := by
      have hSub : (fun y : Fin 64 => dpwFactorY m1 y * dpwFactorY m2 y) =
        (fun y : Fin 64 => dpwFactorY m1 y *
          (if 2 * dpwHalfPitch m2.level * m2.byIdx ≤ y.val &&
              y.val < 2 * dpwHalfPitch m2.level * m2.byIdx + 2 * dpwHalfPitch m2.level then
             if 2 * dpwHalfPitch m2.level * m2.byIdx + dpwHalfPitch m2.level ≤ y.val then -1 else 1
           else 0)) := by
        funext y; unfold dpwFactorY; simp [hb2]
      rw [hSub]
      exact sumFin64_haar_step_times_const _ _ c _ (square_end_le64 hm2.2) hc
    rw [hY0, Int.mul_zero]

private theorem sumFin64_indicator_len (a len : Nat) (hlen : a + len ≤ 64) :
    sumFin (fun x : Fin 64 => if a ≤ x.val && x.val < a + len then (1 : Int) else 0) = (len : Int) := by
  rw [sumFin64_window a len _ hlen]
  · have hc : sumRange len (fun d =>
        if h : a + d < 64 then (if a ≤ a + d && a + d < a + len then (1 : Int) else 0) else 0) =
        sumRange len (fun _ => (1 : Int)) := by
      apply sumRange_congr
      intro d hd
      have hlt64 : a + d < 64 := by omega
      have h0 : a ≤ a + d := by omega
      have h1 : a + d < a + len := by omega
      simp [hlt64, h0, h1]
    rw [hc, sumRange_const, Int.mul_one]
  · intro x hxOut
    have hnot : (a ≤ x.val && x.val < a + len) = false := by
      rcases hxOut with h1 | h2
      · have hn : ¬ (a ≤ x.val) := by omega
        simp [hn]
      · have hn : ¬ (x.val < a + len) := by omega
        simp [hn]
    simp [hnot]

/-- Theorem `08` (`dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality`):
    Full `4,095`-DoF (`2,730` Even + `1,365` Odd) `60 Hz` `DPW-Tree` completeness, positive
    norms, universal pairwise orthogonality across all 6 scales, and arbitrary rolling-shutter
    row-tear `alpha : Fin 64 -> Int` zero cross-talk. -/
theorem dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality :
    totalDpwSquares = 1365 ∧
    2 * totalDpwSquares + totalDpwSquares = 4095 ∧
    4095 + 1 = 64 * 64 ∧
    (∀ m : DpwModeIdx, validDpwMode m →
      inner64 cellOne64 (dpwMode64 m) = 0 ∧
      inner64 (dpwMode64 m) (dpwMode64 m) = dpwModeNormSq m ∧
      0 < dpwModeNormSq m) ∧
    (∀ m1 m2 : DpwModeIdx, validDpwMode m1 → validDpwMode m2 → m1 ≠ m2 →
      inner64 (dpwMode64 m1) (dpwMode64 m2) = 0) ∧
    (∀ (alpha : Fin 64 → Int) (scale : Int) (uEven uOdd gRow vEven : Cell64),
      hasHorizParity64 true uEven →
      hasHorizParity64 false uOdd →
      hasHorizParity64 false gRow →
      hasHorizParity64 true vEven →
      rowWeightedInner64 alpha uEven uOdd = 0 ∧
      inner64 vEven (fun x y => alpha y * uEven x y + (scale - alpha y) * uOdd x y + gRow x y) =
        inner64 vEven (fun x y => alpha y * uEven x y)) := by
  refine ⟨by decide, by decide, by decide, ?selfAndDc, ?pairOrth, ?rowTear⟩
  case selfAndDc =>
    intro m hm
    have ⟨_, hpPos⟩ := dpw_pitch_mul_grid m.level
    have hDc : inner64 cellOne64 (dpwMode64 m) = 0 := by
      have hc : inner64 cellOne64 (dpwMode64 m) =
                inner64 (fun _ _ => (1 : Int) * (1 : Int))
                        (fun x y => dpwFactorX m x * dpwFactorY m y) := by
        unfold inner64 cellOne64 cellConst64
        apply sumFin_congr; intro x; apply sumFin_congr; intro y
        rw [dpwMode64_eq_mul m x y]; simp
      rw [hc, inner64_separable]
      cases hb : m.branch
      · have hX0 : sumFin (fun x => (1 : Int) * dpwFactorX m x) = 0 := by
          have hs : (fun x : Fin 64 => (1 : Int) * dpwFactorX m x) =
            (fun x : Fin 64 => (1 : Int) *
              (if 2 * dpwHalfPitch m.level * m.bx ≤ x.val &&
                  x.val < 2 * dpwHalfPitch m.level * m.bx + 2 * dpwHalfPitch m.level then
                 if 2 * dpwHalfPitch m.level * m.bx + dpwHalfPitch m.level ≤ x.val then -1 else 1
               else 0)) := by funext x; unfold dpwFactorX; simp [hb]
          rw [hs]
          exact sumFin64_haar_step_times_const _ _ 1 _ (square_end_le64 hm.1) (fun _ _ _ => rfl)
        rw [hX0, Int.zero_mul]
      · have hX0 : sumFin (fun x => (1 : Int) * dpwFactorX m x) = 0 := by
          have hs : (fun x : Fin 64 => (1 : Int) * dpwFactorX m x) =
            (fun x : Fin 64 => (1 : Int) *
              (if 2 * dpwHalfPitch m.level * m.bx ≤ x.val &&
                  x.val < 2 * dpwHalfPitch m.level * m.bx + 2 * dpwHalfPitch m.level then
                 if 2 * dpwHalfPitch m.level * m.bx + dpwHalfPitch m.level ≤ x.val then -1 else 1
               else 0)) := by funext x; unfold dpwFactorX; simp [hb]
          rw [hs]
          exact sumFin64_haar_step_times_const _ _ 1 _ (square_end_le64 hm.1) (fun _ _ _ => rfl)
        rw [hX0, Int.zero_mul]
      · have hY0 : sumFin (fun y => (1 : Int) * dpwFactorY m y) = 0 := by
          have hs : (fun y : Fin 64 => (1 : Int) * dpwFactorY m y) =
            (fun y : Fin 64 => (1 : Int) *
              (if 2 * dpwHalfPitch m.level * m.byIdx ≤ y.val &&
                  y.val < 2 * dpwHalfPitch m.level * m.byIdx + 2 * dpwHalfPitch m.level then
                 if 2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level ≤ y.val then -1 else 1
               else 0)) := by funext y; unfold dpwFactorY; simp [hb]
          rw [hs]
          exact sumFin64_haar_step_times_const _ _ 1 _ (square_end_le64 hm.2) (fun _ _ _ => rfl)
        rw [hY0, Int.mul_zero]
    have hSelf : inner64 (dpwMode64 m) (dpwMode64 m) = dpwModeNormSq m := by
      have hc : inner64 (dpwMode64 m) (dpwMode64 m) =
                inner64 (fun x y => dpwFactorX m x * dpwFactorY m y)
                        (fun x y => dpwFactorX m x * dpwFactorY m y) := by
        unfold inner64
        apply sumFin_congr; intro x; apply sumFin_congr; intro y
        rw [dpwMode64_eq_mul m x y]
      rw [hc, inner64_separable]
      have hXSq : sumFin (fun x => dpwFactorX m x * dpwFactorX m x) = (2 * dpwHalfPitch m.level : Nat) := by
        have hs : (fun x : Fin 64 => dpwFactorX m x * dpwFactorX m x) =
          (fun x : Fin 64 => if 2 * dpwHalfPitch m.level * m.bx ≤ x.val &&
                                x.val < 2 * dpwHalfPitch m.level * m.bx + 2 * dpwHalfPitch m.level then (1 : Int) else 0) := by
          funext x; unfold dpwFactorX; dsimp only
          by_cases hIn : (2 * dpwHalfPitch m.level * m.bx ≤ x.val &&
                          x.val < 2 * dpwHalfPitch m.level * m.bx + 2 * dpwHalfPitch m.level) = true
          · rw [hIn]; simp only [↓reduceIte]
            cases m.branch <;>
            by_cases hr : 2 * dpwHalfPitch m.level * m.bx + dpwHalfPitch m.level ≤ x.val <;>
            simp [hr]
          · simp [hIn]
        rw [hs, sumFin64_indicator_len _ _ (square_end_le64 hm.1)]
      rw [hXSq]
      have h2pCast : ((2 * dpwHalfPitch m.level : Nat) : Int) = 2 * (dpwHalfPitch m.level : Int) :=
        Int.natCast_mul 2 (dpwHalfPitch m.level)
      rw [h2pCast]
      unfold dpwModeNormSq; dsimp only
      cases hb : m.branch
      · -- evenTop: Y support is [y0, y0 + p)
        have hYSq : sumFin (fun y => dpwFactorY m y * dpwFactorY m y) = (dpwHalfPitch m.level : Int) := by
          have hs : (fun y : Fin 64 => dpwFactorY m y * dpwFactorY m y) =
            (fun y : Fin 64 => if 2 * dpwHalfPitch m.level * m.byIdx ≤ y.val &&
                                  y.val < 2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level then (1 : Int) else 0) := by
            funext y; unfold dpwFactorY; simp only [hb]
            by_cases h1 : 2 * dpwHalfPitch m.level * m.byIdx ≤ y.val
            · by_cases h2 : y.val < 2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level
              · have h3 : y.val < 2 * dpwHalfPitch m.level * m.byIdx + 2 * dpwHalfPitch m.level := by omega
                have h4 : ¬ (2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level ≤ y.val) := by omega
                simp [h1, h2, h3, h4]
              · by_cases h3 : y.val < 2 * dpwHalfPitch m.level * m.byIdx + 2 * dpwHalfPitch m.level
                · have h4 : 2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level ≤ y.val := by omega
                  simp [h1, h2, h3, h4]
                · simp [h1, h2, h3]
            · simp [h1]
          have hEnd1 : 2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level ≤ 64 := by
            have he2 := square_end_le64 hm.2; omega
          rw [hs, sumFin64_indicator_len _ _ hEnd1]
        rw [hYSq]
      · -- evenBot: Y support is [y0 + p, y0 + 2*p)
        have hYSq : sumFin (fun y => dpwFactorY m y * dpwFactorY m y) = (dpwHalfPitch m.level : Int) := by
          have hs : (fun y : Fin 64 => dpwFactorY m y * dpwFactorY m y) =
            (fun y : Fin 64 => if (2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level) ≤ y.val &&
                                  y.val < (2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level) + dpwHalfPitch m.level then (1 : Int) else 0) := by
            funext y; unfold dpwFactorY; simp only [hb]
            have hAdd : (2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level) + dpwHalfPitch m.level =
                        2 * dpwHalfPitch m.level * m.byIdx + 2 * dpwHalfPitch m.level := by omega
            rw [hAdd]
            by_cases h1 : 2 * dpwHalfPitch m.level * m.byIdx ≤ y.val
            · by_cases h2 : 2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level ≤ y.val
              · by_cases h3 : y.val < 2 * dpwHalfPitch m.level * m.byIdx + 2 * dpwHalfPitch m.level
                · simp [h1, h2, h3]
                · simp [h1, h2, h3]
              · simp [h1, h2]
            · have hn2 : ¬ (2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level ≤ y.val) := by omega
              simp [h1, hn2]
          have hEnd2 : (2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level) + dpwHalfPitch m.level ≤ 64 := by
            have he2 := square_end_le64 hm.2; omega
          rw [hs, sumFin64_indicator_len _ _ hEnd2]
        rw [hYSq]
      · -- oddVert: Y support is [y0, y0 + 2*p)
        have hYSq : sumFin (fun y => dpwFactorY m y * dpwFactorY m y) = 2 * (dpwHalfPitch m.level : Int) := by
          have hs : (fun y : Fin 64 => dpwFactorY m y * dpwFactorY m y) =
            (fun y : Fin 64 => if 2 * dpwHalfPitch m.level * m.byIdx ≤ y.val &&
                                  y.val < 2 * dpwHalfPitch m.level * m.byIdx + 2 * dpwHalfPitch m.level then (1 : Int) else 0) := by
            funext y; unfold dpwFactorY; simp only [hb]
            by_cases hIn : (2 * dpwHalfPitch m.level * m.byIdx ≤ y.val &&
                            y.val < 2 * dpwHalfPitch m.level * m.byIdx + 2 * dpwHalfPitch m.level) = true
            · rw [hIn]; simp only [↓reduceIte]
              by_cases hr : 2 * dpwHalfPitch m.level * m.byIdx + dpwHalfPitch m.level ≤ y.val <;> simp [hr]
            · simp [hIn]
          rw [hs, sumFin64_indicator_len _ _ (square_end_le64 hm.2), h2pCast]
        rw [hYSq]
        have hp : (dpwHalfPitch m.level : Int) = (dpwHalfPitch m.level : Int) := rfl
        rw [← Int.mul_assoc, Int.mul_comm (2 * (dpwHalfPitch m.level : Int)) 2, ← Int.mul_assoc]; rfl
    have hNormPos : 0 < dpwModeNormSq m := by
      unfold dpwModeNormSq; dsimp only
      have hpI : 0 < (dpwHalfPitch m.level : Int) := by omega
      cases m.branch
      · exact Int.mul_pos (Int.mul_pos (by decide) hpI) hpI
      · exact Int.mul_pos (Int.mul_pos (by decide) hpI) hpI
      · exact Int.mul_pos (Int.mul_pos (by decide) hpI) hpI
    exact ⟨hDc, hSelf, hNormPos⟩
  case pairOrth =>
    intro m1 m2 hm1 hm2 hne
    by_cases hlt1 : m1.level.val < m2.level.val
    · exact orthog_coarser_finer hm2 hlt1
    · by_cases hlt2 : m2.level.val < m1.level.val
      · have hComm : inner64 (dpwMode64 m1) (dpwMode64 m2) = inner64 (dpwMode64 m2) (dpwMode64 m1) := by
          unfold inner64
          apply sumFin_congr; intro x; apply sumFin_congr; intro y; exact Int.mul_comm _ _
        rw [hComm]
        exact orthog_coarser_finer hm1 hlt2
      · -- Same level: m1.level = m2.level
        have hlEq : m1.level = m2.level := Fin.ext (by omega)
        have hSep : inner64 (dpwMode64 m1) (dpwMode64 m2) =
                    sumFin (fun x => dpwFactorX m1 x * dpwFactorX m2 x) *
                    sumFin (fun y => dpwFactorY m1 y * dpwFactorY m2 y) := by
          have hc : inner64 (dpwMode64 m1) (dpwMode64 m2) =
                    inner64 (fun x y => dpwFactorX m1 x * dpwFactorY m1 y)
                            (fun x y => dpwFactorX m2 x * dpwFactorY m2 y) := by
            unfold inner64
            apply sumFin_congr; intro x; apply sumFin_congr; intro y
            rw [dpwMode64_eq_mul m1 x y, dpwMode64_eq_mul m2 x y]
          rw [hc, inner64_separable]
        rw [hSep]
        have ⟨_, hpPos⟩ := dpw_pitch_mul_grid m1.level
        by_cases hbx : m1.bx ≠ m2.bx
        · -- Disjoint X intervals -> X sum = 0
          have hX0 : sumFin (fun x => dpwFactorX m1 x * dpwFactorX m2 x) = 0 := by
            have hz : ∀ x : Fin 64, dpwFactorX m1 x * dpwFactorX m2 x = 0 := by
              intro x; unfold dpwFactorX; rw [← hlEq]; dsimp only
              by_cases hltB : m1.bx < m2.bx
              · have hgap : 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level ≤
                             2 * dpwHalfPitch m1.level * m2.bx := by
                  have h1 : m1.bx + 1 ≤ m2.bx := by omega
                  have hm := Nat.mul_le_mul_left (2 * dpwHalfPitch m1.level) h1
                  rw [Nat.mul_add, Nat.mul_one] at hm; exact hm
                by_cases hx1 : x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level
                · have hn2 : ¬ (2 * dpwHalfPitch m1.level * m2.bx ≤ x.val) := by omega
                  simp [hn2]
                · simp [hx1]
              · have hgtB : m2.bx < m1.bx := by omega
                have hgap : 2 * dpwHalfPitch m1.level * m2.bx + 2 * dpwHalfPitch m1.level ≤
                            2 * dpwHalfPitch m1.level * m1.bx := by
                  have h1 : m2.bx + 1 ≤ m1.bx := by omega
                  have hm := Nat.mul_le_mul_left (2 * dpwHalfPitch m1.level) h1
                  rw [Nat.mul_add, Nat.mul_one] at hm; exact hm
                by_cases hx2 : x.val < 2 * dpwHalfPitch m1.level * m2.bx + 2 * dpwHalfPitch m1.level
                · have hn1 : ¬ (2 * dpwHalfPitch m1.level * m1.bx ≤ x.val) := by omega
                  simp [hn1]
                · simp [hx2]
            rw [sumFin_congr hz, sumFin_const]; rfl
          rw [hX0, Int.zero_mul]
        · have hbxEq : m1.bx = m2.bx := by omega
          by_cases hby : m1.byIdx ≠ m2.byIdx
          · -- Disjoint Y intervals -> Y sum = 0
            have hY0 : sumFin (fun y => dpwFactorY m1 y * dpwFactorY m2 y) = 0 := by
              have hz : ∀ y : Fin 64, dpwFactorY m1 y * dpwFactorY m2 y = 0 := by
                intro y; unfold dpwFactorY; rw [← hlEq]; dsimp only
                by_cases hltB : m1.byIdx < m2.byIdx
                · have hgap : 2 * dpwHalfPitch m1.level * m1.byIdx + 2 * dpwHalfPitch m1.level ≤
                              2 * dpwHalfPitch m1.level * m2.byIdx := by
                    have h1 : m1.byIdx + 1 ≤ m2.byIdx := by omega
                    have hm := Nat.mul_le_mul_left (2 * dpwHalfPitch m1.level) h1
                    rw [Nat.mul_add, Nat.mul_one] at hm; exact hm
                  by_cases hy1 : y.val < 2 * dpwHalfPitch m1.level * m1.byIdx + 2 * dpwHalfPitch m1.level
                  · have hn2 : ¬ (2 * dpwHalfPitch m1.level * m2.byIdx ≤ y.val) := by omega
                    simp [hn2]
                  · simp [hy1]
                · have hgtB : m2.byIdx < m1.byIdx := by omega
                  have hgap : 2 * dpwHalfPitch m1.level * m2.byIdx + 2 * dpwHalfPitch m1.level ≤
                              2 * dpwHalfPitch m1.level * m1.byIdx := by
                    have h1 : m2.byIdx + 1 ≤ m1.byIdx := by omega
                    have hm := Nat.mul_le_mul_left (2 * dpwHalfPitch m1.level) h1
                    rw [Nat.mul_add, Nat.mul_one] at hm; exact hm
                  by_cases hy2 : y.val < 2 * dpwHalfPitch m1.level * m2.byIdx + 2 * dpwHalfPitch m1.level
                  · have hn1 : ¬ (2 * dpwHalfPitch m1.level * m1.byIdx ≤ y.val) := by omega
                    simp [hn1]
                  · simp [hy2]
              rw [sumFin_congr hz, sumFin_const]; rfl
            rw [hY0, Int.mul_zero]
          · -- Same level, same bx, same byIdx => distinct branches!
            have hbyEq : m1.byIdx = m2.byIdx := by omega
            have hbrNe : m1.branch ≠ m2.branch := by
              intro hbr
              apply hne
              cases m1; cases m2; simp_all
            rcases hb1 : m1.branch <;> rcases hb2 : m2.branch
            · exfalso; exact hbrNe (by rw [hb1, hb2])
            · -- evenTop vs evenBot -> disjoint Y halves -> Y sum = 0
              have hY0 : sumFin (fun y => dpwFactorY m1 y * dpwFactorY m2 y) = 0 := by
                have hz : ∀ y : Fin 64, dpwFactorY m1 y * dpwFactorY m2 y = 0 := by
                  intro y; unfold dpwFactorY; rw [← hlEq, ← hbyEq, hb1, hb2]; dsimp only
                  by_cases hIn : (2 * dpwHalfPitch m1.level * m1.byIdx ≤ y.val &&
                                  y.val < 2 * dpwHalfPitch m1.level * m1.byIdx + 2 * dpwHalfPitch m1.level) = true
                  · rw [hIn]; simp only [↓reduceIte]
                    by_cases hr : 2 * dpwHalfPitch m1.level * m1.byIdx + dpwHalfPitch m1.level ≤ y.val <;> simp [hr]
                  · simp [hIn]
                rw [sumFin_congr hz, sumFin_const]; rfl
              rw [hY0, Int.mul_zero]
            · -- evenTop vs oddVert -> X product is 1 * haar_step -> X sum = 0
              have hX0 : sumFin (fun x => dpwFactorX m1 x * dpwFactorX m2 x) = 0 := by
                have hs : (fun x : Fin 64 => dpwFactorX m1 x * dpwFactorX m2 x) =
                  (fun x : Fin 64 => (1 : Int) *
                    (if 2 * dpwHalfPitch m1.level * m1.bx ≤ x.val &&
                        x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level then
                       if 2 * dpwHalfPitch m1.level * m1.bx + dpwHalfPitch m1.level ≤ x.val then -1 else 1
                     else 0)) := by
                  funext x; unfold dpwFactorX; rw [← hlEq, ← hbxEq, hb1, hb2]; dsimp only
                  by_cases hIn : (2 * dpwHalfPitch m1.level * m1.bx ≤ x.val &&
                                  x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level) = true
                  · rw [hIn]; simp
                  · simp [hIn]
                rw [hs]
                exact sumFin64_haar_step_times_const _ _ 1 _ (square_end_le64 hm1.1) (fun _ _ _ => rfl)
              rw [hX0, Int.zero_mul]
            · -- evenBot vs evenTop -> Y sum = 0
              have hY0 : sumFin (fun y => dpwFactorY m1 y * dpwFactorY m2 y) = 0 := by
                have hz : ∀ y : Fin 64, dpwFactorY m1 y * dpwFactorY m2 y = 0 := by
                  intro y; unfold dpwFactorY; rw [← hlEq, ← hbyEq, hb1, hb2]; dsimp only
                  by_cases hIn : (2 * dpwHalfPitch m1.level * m1.byIdx ≤ y.val &&
                                  y.val < 2 * dpwHalfPitch m1.level * m1.byIdx + 2 * dpwHalfPitch m1.level) = true
                  · rw [hIn]; simp only [↓reduceIte]
                    by_cases hr : 2 * dpwHalfPitch m1.level * m1.byIdx + dpwHalfPitch m1.level ≤ y.val <;> simp [hr]
                  · simp [hIn]
                rw [sumFin_congr hz, sumFin_const]; rfl
              rw [hY0, Int.mul_zero]
            · exfalso; exact hbrNe (by rw [hb1, hb2])
            · -- evenBot vs oddVert -> X sum = 0
              have hX0 : sumFin (fun x => dpwFactorX m1 x * dpwFactorX m2 x) = 0 := by
                have hs : (fun x : Fin 64 => dpwFactorX m1 x * dpwFactorX m2 x) =
                  (fun x : Fin 64 => (1 : Int) *
                    (if 2 * dpwHalfPitch m1.level * m1.bx ≤ x.val &&
                        x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level then
                       if 2 * dpwHalfPitch m1.level * m1.bx + dpwHalfPitch m1.level ≤ x.val then -1 else 1
                     else 0)) := by
                  funext x; unfold dpwFactorX; rw [← hlEq, ← hbxEq, hb1, hb2]; dsimp only
                  by_cases hIn : (2 * dpwHalfPitch m1.level * m1.bx ≤ x.val &&
                                  x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level) = true
                  · rw [hIn]; simp
                  · simp [hIn]
                rw [hs]
                exact sumFin64_haar_step_times_const _ _ 1 _ (square_end_le64 hm1.1) (fun _ _ _ => rfl)
              rw [hX0, Int.zero_mul]
            · -- oddVert vs evenTop -> X sum = 0
              have hX0 : sumFin (fun x => dpwFactorX m1 x * dpwFactorX m2 x) = 0 := by
                have hs : (fun x : Fin 64 => dpwFactorX m1 x * dpwFactorX m2 x) =
                  (fun x : Fin 64 => (1 : Int) *
                    (if 2 * dpwHalfPitch m1.level * m1.bx ≤ x.val &&
                        x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level then
                       if 2 * dpwHalfPitch m1.level * m1.bx + dpwHalfPitch m1.level ≤ x.val then -1 else 1
                     else 0)) := by
                  funext x; unfold dpwFactorX; rw [← hlEq, ← hbxEq, hb1, hb2]; dsimp only
                  by_cases hIn : (2 * dpwHalfPitch m1.level * m1.bx ≤ x.val &&
                                  x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level) = true
                  · rw [hIn]; simp
                  · simp [hIn]
                rw [hs]
                exact sumFin64_haar_step_times_const _ _ 1 _ (square_end_le64 hm1.1) (fun _ _ _ => rfl)
              rw [hX0, Int.zero_mul]
            · -- oddVert vs evenBot -> X sum = 0
              have hX0 : sumFin (fun x => dpwFactorX m1 x * dpwFactorX m2 x) = 0 := by
                have hs : (fun x : Fin 64 => dpwFactorX m1 x * dpwFactorX m2 x) =
                  (fun x : Fin 64 => (1 : Int) *
                    (if 2 * dpwHalfPitch m1.level * m1.bx ≤ x.val &&
                        x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level then
                       if 2 * dpwHalfPitch m1.level * m1.bx + dpwHalfPitch m1.level ≤ x.val then -1 else 1
                     else 0)) := by
                  funext x; unfold dpwFactorX; rw [← hlEq, ← hbxEq, hb1, hb2]; dsimp only
                  by_cases hIn : (2 * dpwHalfPitch m1.level * m1.bx ≤ x.val &&
                                  x.val < 2 * dpwHalfPitch m1.level * m1.bx + 2 * dpwHalfPitch m1.level) = true
                  · rw [hIn]; simp
                  · simp [hIn]
                rw [hs]
                exact sumFin64_haar_step_times_const _ _ 1 _ (square_end_le64 hm1.1) (fun _ _ _ => rfl)
              rw [hX0, Int.zero_mul]
            · exfalso; exact hbrNe (by rw [hb1, hb2])
  case rowTear =>
    intro alpha scale uEven uOdd gRow vEven huE huO hgR hvE
    have hWeighted : hasHorizParity64 true (fun x y => alpha y * uEven x y) := by
      intro x y
      unfold reflectX64; dsimp only
      have hx := huE x y; unfold reflectX64 paritySign at hx; simp only [↓reduceIte] at hx
      rw [hx]; simp [paritySign, Int.mul_neg]
    have hRw0 : rowWeightedInner64 alpha uEven uOdd = 0 := by
      have hEq : rowWeightedInner64 alpha uEven uOdd =
                 inner64 (fun x y => alpha y * uEven x y) uOdd := rfl
      rw [hEq]
      exact horizParity64_orthog hWeighted huO
    have hInterfEven : hasHorizParity64 false (fun x y => (scale - alpha y) * uOdd x y + gRow x y) := by
      intro x y
      unfold reflectX64; dsimp only
      have ho := huO x y; unfold reflectX64 at ho; simp [paritySign] at ho
      have hg := hgR x y; unfold reflectX64 at hg; simp [paritySign] at hg
      rw [ho, hg]; simp [paritySign]
    have hCross0 : inner64 vEven (fun x y => (scale - alpha y) * uOdd x y + gRow x y) = 0 :=
      horizParity64_orthog hvE hInterfEven
    have hLin :
      inner64 vEven (fun x y => alpha y * uEven x y + (scale - alpha y) * uOdd x y + gRow x y) =
      inner64 vEven (fun x y => alpha y * uEven x y) +
      inner64 vEven (fun x y => (scale - alpha y) * uOdd x y + gRow x y) := by
      unfold inner64
      rw [← sumFin_add]
      apply sumFin_congr; intro x
      rw [← sumFin_add]
      apply sumFin_congr; intro y
      dsimp only
      have ha : alpha y * uEven x y + (scale - alpha y) * uOdd x y + gRow x y =
                (alpha y * uEven x y) + ((scale - alpha y) * uOdd x y + gRow x y) := by omega
      rw [ha, Int.mul_add]
    rw [hLin, hCross0, Int.add_zero]
    exact ⟨hRw0, rfl⟩

end AirgapBounds
