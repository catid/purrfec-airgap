/-
  AirgapBounds/SumFinLemmas.lean
  Zero-Mathlib (`Init`-only) algebraic helper lemmas for `sumRange`, `sumFin`, `Int.tdiv`,
  reflection bijections on `Fin 64`, and `F_2^2` parity orthogonality on `Cell64`.
-/

import AirgapBounds.Defs

namespace AirgapBounds

theorem sumRange_congr {n : Nat} {f g : Nat → Int} (h : ∀ k, k < n → f k = g k) :
    sumRange n f = sumRange n g := by
  induction n with
  | zero => rfl
  | succ m ih =>
    simp only [sumRange]
    rw [ih (fun k hk => h k (Nat.lt_succ_of_lt hk)), h m (Nat.lt_succ_self m)]

theorem sumRange_zero (n : Nat) : sumRange n (fun _ => 0) = 0 := by
  induction n with
  | zero => rfl
  | succ m ih => simp [sumRange, ih]

theorem sumRange_const (n : Nat) (c : Int) : sumRange n (fun _ => c) = (n : Int) * c := by
  induction n with
  | zero => simp [sumRange]
  | succ m ih =>
    simp only [sumRange, ih]
    have hcast : ((m + 1 : Nat) : Int) = (m : Int) + 1 := rfl
    rw [hcast, Int.add_mul, Int.one_mul]

theorem sumRange_add (n : Nat) (f g : Nat → Int) :
    sumRange n (fun k => f k + g k) = sumRange n f + sumRange n g := by
  induction n with
  | zero => rfl
  | succ m ih =>
    simp only [sumRange, ih]
    omega

theorem sumRange_neg (n : Nat) (f : Nat → Int) :
    sumRange n (fun k => -f k) = -sumRange n f := by
  induction n with
  | zero => rfl
  | succ m ih =>
    simp only [sumRange, ih]
    omega

theorem sumRange_mul_left (n : Nat) (c : Int) (f : Nat → Int) :
    sumRange n (fun k => c * f k) = c * sumRange n f := by
  induction n with
  | zero => simp [sumRange]
  | succ m ih =>
    simp only [sumRange, ih, Int.mul_add]

theorem sumRange_mul_right (n : Nat) (f : Nat → Int) (c : Int) :
    sumRange n (fun k => f k * c) = sumRange n f * c := by
  induction n with
  | zero => simp [sumRange]
  | succ m ih =>
    simp only [sumRange, ih, Int.add_mul]

theorem sumRange_le {n : Nat} {f g : Nat → Int} (h : ∀ k, k < n → f k ≤ g k) :
    sumRange n f ≤ sumRange n g := by
  induction n with
  | zero => simp [sumRange]
  | succ m ih =>
    simp only [sumRange]
    have h1 := ih (fun k hk => h k (Nat.lt_succ_of_lt hk))
    have h2 := h m (Nat.lt_succ_self m)
    omega

theorem sumRange_split (a b : Nat) (f : Nat → Int) :
    sumRange (a + b) f = sumRange a f + sumRange b (fun k => f (a + k)) := by
  induction b with
  | zero => simp [sumRange]
  | succ m ih =>
    have h1 : a + (m + 1) = (a + m) + 1 := by omega
    rw [h1]
    simp only [sumRange, ih]
    omega

theorem sumRange_succ_head (n : Nat) (f : Nat → Int) :
    sumRange (n + 1) f = f 0 + sumRange n (fun k => f (k + 1)) := by
  have h := sumRange_split 1 n f
  rw [Nat.add_comm 1 n] at h
  rw [h]
  simp only [sumRange]
  have hc : sumRange n (fun k => f (1 + k)) = sumRange n (fun k => f (k + 1)) :=
    sumRange_congr (fun k _ => by rw [Nat.add_comm 1 k])
  rw [hc]
  omega

theorem sumRange_rev (n : Nat) (f : Nat → Int) :
    sumRange n (fun k => f (n - 1 - k)) = sumRange n f := by
  induction n generalizing f with
  | zero => rfl
  | succ m ih =>
    have hHead := sumRange_succ_head m f
    simp only [sumRange]
    have h2 : sumRange m (fun k => f (m + 1 - 1 - k)) =
              sumRange m (fun k => (fun j => f (j + 1)) (m - 1 - k)) := by
      apply sumRange_congr
      intro k hk
      have hk2 : m + 1 - 1 - k = (m - 1 - k) + 1 := by omega
      rw [hk2]
    rw [h2, ih (fun j => f (j + 1))]
    have h3 : m + 1 - 1 - m = 0 := by omega
    rw [h3]
    simp only [sumRange] at hHead
    omega

theorem sumFin_congr {n : Nat} {f g : Fin n → Int} (h : ∀ i : Fin n, f i = g i) :
    sumFin f = sumFin g := by
  unfold sumFin
  apply sumRange_congr
  intro k hk
  simp [hk, h ⟨k, hk⟩]

theorem sumFin_const (n : Nat) (c : Int) :
    sumFin (fun _ : Fin n => c) = (n : Int) * c := by
  unfold sumFin
  have hc : sumRange n (fun k => if h : k < n then c else 0) = sumRange n (fun _ => c) :=
    sumRange_congr (fun k hk => by simp [hk])
  rw [hc, sumRange_const]

theorem sumFin_add {n : Nat} (f g : Fin n → Int) :
    sumFin (fun i => f i + g i) = sumFin f + sumFin g := by
  unfold sumFin
  rw [← sumRange_add]
  apply sumRange_congr
  intro k hk
  simp [hk]

theorem sumFin_neg {n : Nat} (f : Fin n → Int) :
    sumFin (fun i => -f i) = -sumFin f := by
  unfold sumFin
  rw [← sumRange_neg]
  apply sumRange_congr
  intro k hk
  simp [hk]

theorem sumFin_mul_left {n : Nat} (c : Int) (f : Fin n → Int) :
    sumFin (fun i => c * f i) = c * sumFin f := by
  unfold sumFin
  rw [← sumRange_mul_left]
  apply sumRange_congr
  intro k hk
  simp [hk]

theorem sumFin_mul_right {n : Nat} (f : Fin n → Int) (c : Int) :
    sumFin (fun i => f i * c) = sumFin f * c := by
  unfold sumFin
  rw [← sumRange_mul_right]
  apply sumRange_congr
  intro k hk
  simp [hk]

theorem sumFin_le {n : Nat} {f g : Fin n → Int} (h : ∀ i : Fin n, f i ≤ g i) :
    sumFin f ≤ sumFin g := by
  unfold sumFin
  apply sumRange_le
  intro k hk
  simp [hk, h ⟨k, hk⟩]

theorem sumRange_comm (m n : Nat) (f : Nat → Nat → Int) :
    sumRange m (fun i => sumRange n (fun j => f i j)) =
    sumRange n (fun j => sumRange m (fun i => f i j)) := by
  induction m with
  | zero =>
    simp [sumRange, sumRange_zero]
  | succ m' ih =>
    simp only [sumRange, ih, ← sumRange_add]

theorem sumFin_comm {m n : Nat} (f : Fin m → Fin n → Int) :
    sumFin (fun i => sumFin (fun j => f i j)) =
    sumFin (fun j => sumFin (fun i => f i j)) := by
  unfold sumFin
  have hL :
    sumRange m (fun i => if hi : i < m then sumRange n (fun j => if hj : j < n then f ⟨i, hi⟩ ⟨j, hj⟩ else 0) else 0) =
    sumRange m (fun i => sumRange n (fun j => if hi : i < m then if hj : j < n then f ⟨i, hi⟩ ⟨j, hj⟩ else 0 else 0)) := by
    apply sumRange_congr
    intro i hi
    simp only [hi, ↓reduceDIte]
  have hR :
    sumRange n (fun j => if hj : j < n then sumRange m (fun i => if hi : i < m then f ⟨i, hi⟩ ⟨j, hj⟩ else 0) else 0) =
    sumRange n (fun j => sumRange m (fun i => if hi : i < m then if hj : j < n then f ⟨i, hi⟩ ⟨j, hj⟩ else 0 else 0)) := by
    apply sumRange_congr
    intro j hj
    simp only [hj, ↓reduceDIte]
  rw [hL, hR, sumRange_comm]

theorem sumFin_rev64 (f : Fin 64 → Int) :
    sumFin (fun k : Fin 64 => f (rev64 k)) = sumFin f := by
  unfold sumFin
  rw [← sumRange_rev 64 (fun k => if h : k < 64 then f ⟨k, h⟩ else 0)]
  apply sumRange_congr
  intro k hk
  have hk' : 64 - 1 - k < 64 := by omega
  simp only [hk, hk', ↓reduceDIte]
  rfl

theorem paritySign_sq (p : Bool) : paritySign p * paritySign p = 1 := by
  cases p <;> rfl

theorem horizParity64_orthog {f g : Cell64}
    (hf : hasHorizParity64 true f) (hg : hasHorizParity64 false g) :
    inner64 f g = 0 := by
  unfold inner64
  have hRev :
    sumFin (fun x : Fin 64 => sumFin (fun y : Fin 64 => f x y * g x y)) =
    sumFin (fun x : Fin 64 => sumFin (fun y : Fin 64 => f (rev64 x) y * g (rev64 x) y)) :=
    (sumFin_rev64 (fun x : Fin 64 => sumFin (fun y : Fin 64 => f x y * g x y))).symm
  have hNeg :
    sumFin (fun x : Fin 64 => sumFin (fun y : Fin 64 => f (rev64 x) y * g (rev64 x) y)) =
    - sumFin (fun x : Fin 64 => sumFin (fun y : Fin 64 => f x y * g x y)) := by
    rw [← sumFin_neg]
    apply sumFin_congr
    intro x
    rw [← sumFin_neg]
    apply sumFin_congr
    intro y
    have hfx := hf x y
    have hgx := hg x y
    unfold reflectX64 paritySign at hfx hgx
    have hfx' : f (rev64 x) y = -(f x y) := by simpa using hfx
    have hgx' : g (rev64 x) y = g x y := by simpa using hgx
    rw [hfx', hgx', Int.neg_mul]
  omega

theorem vertParity64_orthog {f g : Cell64}
    (hf : ∀ x y : Fin 64, reflectY64 f x y = - f x y)
    (hg : ∀ x y : Fin 64, reflectY64 g x y = g x y) :
    inner64 f g = 0 := by
  unfold inner64
  have hEach : ∀ x : Fin 64, sumFin (fun y : Fin 64 => f x y * g x y) = 0 := by
    intro x
    have hRev := (sumFin_rev64 (fun y : Fin 64 => f x y * g x y)).symm
    have hNeg :
      sumFin (fun y : Fin 64 => f x (rev64 y) * g x (rev64 y)) =
      - sumFin (fun y : Fin 64 => f x y * g x y) := by
      rw [← sumFin_neg]
      apply sumFin_congr
      intro y
      have hfy := hf x y
      have hgy := hg x y
      unfold reflectY64 at hfy hgy
      rw [hfy, hgy, Int.neg_mul]
    omega
  have hc : sumFin (fun x : Fin 64 => sumFin (fun y : Fin 64 => f x y * g x y)) =
            sumFin (fun _ : Fin 64 => (0 : Int)) :=
    sumFin_congr hEach
  rw [hc, sumFin_const]
  rfl

theorem paritySubspace64_orthog {a b : ParityGrade} {f g : Cell64}
    (hab : a ≠ b) (hf : inParitySubspace64 a f) (hg : inParitySubspace64 b g) :
    inner64 f g = 0 := by
  rcases a with ⟨ax, ay⟩
  rcases b with ⟨bx, by_⟩
  by_cases hx : ax = bx
  · subst hx
    have hy : ay ≠ by_ := fun h => hab (by cases h; rfl)
    cases ay <;> cases by_
    · contradiction
    · have hgy : ∀ x y, reflectY64 g x y = - g x y := by
        intro x y; have h := hg.2 x y; simpa [paritySign] using h
      have hfy : ∀ x y, reflectY64 f x y = f x y := by
        intro x y; have h := hf.2 x y; simpa [paritySign] using h
      have hComm : inner64 f g = inner64 g f := by
        unfold inner64
        apply sumFin_congr; intro x; apply sumFin_congr; intro y; exact Int.mul_comm _ _
      rw [hComm]
      exact vertParity64_orthog hgy hfy
    · have hfy : ∀ x y, reflectY64 f x y = - f x y := by
        intro x y; have h := hf.2 x y; simpa [paritySign] using h
      have hgy : ∀ x y, reflectY64 g x y = g x y := by
        intro x y; have h := hg.2 x y; simpa [paritySign] using h
      exact vertParity64_orthog hfy hgy
    · contradiction
  · cases ax <;> cases bx
    · contradiction
    · have hComm : inner64 f g = inner64 g f := by
        unfold inner64
        apply sumFin_congr; intro x; apply sumFin_congr; intro y; exact Int.mul_comm _ _
      rw [hComm]
      exact horizParity64_orthog hg.1 hf.1
    · exact horizParity64_orthog hf.1 hg.1
    · contradiction

theorem tdiv_paritySign_mul (p : Bool) (z d : Int) :
    Int.tdiv (paritySign p * z) d = paritySign p * Int.tdiv z d := by
  cases p
  · simp [paritySign]
  · simp only [paritySign, ↓reduceIte]
    have h1 : (-1 : Int) * z = -z := by omega
    have h2 : (-1 : Int) * Int.tdiv z d = - Int.tdiv z d := by omega
    rw [h1, h2, Int.neg_tdiv]

theorem tdiv_nonneg_of_nonneg {a b : Int} (ha : 0 ≤ a) (hb : 0 ≤ b) :
    0 ≤ Int.tdiv a b := by
  have ⟨an, han⟩ := Int.eq_ofNat_of_zero_le ha
  have ⟨bn, hbn⟩ := Int.eq_ofNat_of_zero_le hb
  subst han; subst hbn
  exact Int.natCast_nonneg (an / bn)

theorem tdiv_le_of_le_mul {a b q : Int} (ha : 0 ≤ a) (hb : 0 < b) (hq : 0 ≤ q) (h : a ≤ q * b) :
    Int.tdiv a b ≤ q := by
  have ⟨an, han⟩ := Int.eq_ofNat_of_zero_le ha
  have ⟨bn, hbn⟩ := Int.eq_ofNat_of_zero_le (by omega : 0 ≤ b)
  have ⟨qn, hqn⟩ := Int.eq_ofNat_of_zero_le hq
  subst han; subst hbn; subst hqn
  have hbn_pos : 0 < bn := by omega
  have hmul : ((qn * bn : Nat) : Int) = (qn : Int) * (bn : Int) := Int.natCast_mul qn bn
  have han_le : an ≤ qn * bn := Int.ofNat_le.mp (by rw [hmul]; exact h)
  have hlt : an < (qn + 1) * bn := by
    rw [Nat.add_mul, Nat.one_mul]
    omega
  have hdiv : an / bn ≤ qn := Nat.lt_succ_iff.mp ((Nat.div_lt_iff_lt_mul hbn_pos).mpr hlt)
  exact Int.ofNat_le.mpr hdiv

theorem natAbs_tdiv_le_of_le_mul {z b q : Int} (hb : 0 < b) (hq : 0 ≤ q)
    (h : (z.natAbs : Int) ≤ q * b) :
    ((Int.tdiv z b).natAbs : Int) ≤ q := by
  have hz : z = (z.natAbs : Int) ∨ z = -(z.natAbs : Int) := Int.natAbs_eq z
  rcases hz with hpos | hneg
  · rw [hpos]
    have hnn : 0 ≤ Int.tdiv (z.natAbs : Int) b := tdiv_nonneg_of_nonneg (by omega) (by omega)
    have hle : Int.tdiv (z.natAbs : Int) b ≤ q := tdiv_le_of_le_mul (by omega) hb hq h
    omega
  · rw [hneg, Int.neg_tdiv, Int.natAbs_neg]
    have hnn : 0 ≤ Int.tdiv (z.natAbs : Int) b := tdiv_nonneg_of_nonneg (by omega) (by omega)
    have hle : Int.tdiv (z.natAbs : Int) b ≤ q := tdiv_le_of_le_mul (by omega) hb hq h
    omega

end AirgapBounds
