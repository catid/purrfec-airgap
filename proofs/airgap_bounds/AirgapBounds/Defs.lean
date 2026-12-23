/-
  AirgapBounds/Defs.lean
  Core Zero-Mathlib (`Init`-only) integer definitions for `purrfec-airgap` (`AIRGAP_1.0`):
    - 1D & 2D `8x8` integer signal domains (`Vec8`, `Cell8`, zero floating-point operations),
    - Center-reflection involutions (`rev8`, `reflect1D`, `reflectX`, `reflectY`),
    - Sylvester 1D & 2D Walsh-Hadamard basis (`H_8 = H_2 ⊗ H_2 ⊗ H_2`, `walsh8`, `walsh2D`),
    - `Z_2 x Z_2` (`Bool x Bool`) reflection-parity grading (`ParityGrade`, `gradeXor`,
      `inParitySubspace`, and exact 4x-scaled integer orthogonal projector `projParity4`),
    - Sequency & `>= 2 px` run-length predicates (`sequency1D`, `dyadicPairConst1D`,
      `noSingletonRun1D`, `minRunGe2_2D`),
    - Reflection-even linear 2D PSF operators & concrete radial/even spatial kernels
      (`IsLinearOp2D`, `CommutesWithReflections`, `applyKernel2D`, `radialPsfKernel`),
    - Unknown quadratic display/ISP gamma (`quadGamma`, `applyQuadGamma`), and
    - Three-phase `t mod 3` cyclic subspace schedule (`cyclicGrade3`).
-/

namespace AirgapBounds

/-- 1D 8-sample integer vector (`Z^8`, zero floats). -/
abbrev Vec8 := Fin 8 → Int

/-- 2D `8x8` macro-cell integer field (`Z^{8x8} ~= Z^64`, zero floats). -/
abbrev Cell8 := Fin 8 → Fin 8 → Int

/-- `F_2^2` reflection-parity grade `(p_x, p_y)` (`false` = even `+1`, `true` = odd `-1`):
    `(false, false)` = `V_{0,0}`, `(true, false)` = `V_{1,0}`,
    `(false, true)`  = `V_{0,1}`, `(true, true)`  = `V_{1,1}`. -/
abbrev ParityGrade := Bool × Bool

/-- Group addition (`XOR`) on `F_2^2` parity grades. -/
def gradeXor (a b : ParityGrade) : ParityGrade :=
  (xor a.1 b.1, xor a.2 b.2)

/-- Reflection eigenvalue (`+1` for even/`false`, `-1` for odd/`true`). -/
def paritySign (p : Bool) : Int :=
  if p then -1 else 1

/-- 1D center-reflection index involution `k |-> 7 - k` on `{0, ..., 7}`. -/
def rev8 (k : Fin 8) : Fin 8 :=
  ⟨7 - k.val, by omega⟩

/-- 1D center-reflection operator `(R f)[k] = f[7 - k]`. -/
def reflect1D (f : Vec8) : Vec8 :=
  fun k => f (rev8 k)

/-- 2D horizontal center-reflection `(R_x f)(x, y) = f(7 - x, y)`. -/
def reflectX (f : Cell8) : Cell8 :=
  fun x y => f (rev8 x) y

/-- 2D vertical center-reflection `(R_y f)(x, y) = f(x, 7 - y)`. -/
def reflectY (f : Cell8) : Cell8 :=
  fun x y => f x (rev8 y)

/-- Exact 3-bit Hamming weight (`popcount`) for `0 <= n < 8`. -/
def popcount3 (n : Nat) : Nat :=
  (n &&& 1) + ((n >>> 1) &&& 1) + ((n >>> 2) &&& 1)

/-- Reflection-parity bit of 1D Sylvester Walsh row `u` (`false` on `E_8`, `true` on `O_8`). -/
def walshParityBit (u : Fin 8) : Bool :=
  (popcount3 u.val) % 2 == 1

/-- 1D Sylvester Walsh-Hadamard matrix entry `(H_8)_{u, x} = (-1)^{popcount(u & x)} in {-1, +1}`. -/
def walsh8 (u x : Fin 8) : Int :=
  if (popcount3 (u.val &&& x.val)) % 2 == 1 then -1 else 1

/-- Row `u` of `H_8 = H_2 ⊗ H_2 ⊗ H_2` as a 1D vector in `Z^8`. -/
def walsh1D (u : Fin 8) : Vec8 :=
  fun x => walsh8 u x

/-- 2D tensor-product Walsh basis mode `W_{u, v}(x, y) = w_u(x) * w_v(y)` in `Z^{8x8}`. -/
def walsh2D (u v : Fin 8) : Cell8 :=
  fun x y => walsh8 u x * walsh8 v y

/-- `F_2^2` reflection-parity grade of 2D Walsh mode `(u, v)`. -/
def modeGrade (u v : Fin 8) : ParityGrade :=
  (walshParityBit u, walshParityBit v)

/-- Exact 8-point integer sum over `Fin 8`. -/
def sum8 (f : Fin 8 → Int) : Int :=
  f ⟨0, by decide⟩ + f ⟨1, by decide⟩ + f ⟨2, by decide⟩ + f ⟨3, by decide⟩ +
  f ⟨4, by decide⟩ + f ⟨5, by decide⟩ + f ⟨6, by decide⟩ + f ⟨7, by decide⟩

/-- Exact 1D Euclidean inner product on `Z^8`. -/
def inner1D (f g : Vec8) : Int :=
  sum8 (fun x => f x * g x)

/-- Exact 2D Frobenius inner product on `Z^{8x8}` (`Z^64`). -/
def inner2D (f g : Cell8) : Int :=
  sum8 (fun x => sum8 (fun y => f x y * g x y))

/-- 1D reflection-parity eigenspace predicate `R f = paritySign(p) * f`. -/
def inParitySubspace1D (p : Bool) (f : Vec8) : Prop :=
  ∀ k : Fin 8, reflect1D f k = paritySign p * f k

/-- 2D reflection-parity eigenspace `V_a` (`a = (p_x, p_y) in F_2^2`):
    `R_x f = paritySign(p_x) * f` and `R_y f = paritySign(p_y) * f`. -/
def inParitySubspace (a : ParityGrade) (f : Cell8) : Prop :=
  (∀ x y : Fin 8, reflectX f x y = paritySign a.1 * f x y) ∧
  (∀ x y : Fin 8, reflectY f x y = paritySign a.2 * f x y)

/-- Exact 4x-scaled integer orthogonal projector `4 * Pi_{V_a}` onto `V_a`:
    `(Id + s_x R_x)(Id + s_y R_y) f` (denominator-free in `Z^{8x8}`). -/
def projParity4 (a : ParityGrade) (f : Cell8) : Cell8 :=
  fun x y =>
    f x y +
    paritySign a.1 * f (rev8 x) y +
    paritySign a.2 * f x (rev8 y) +
    (paritySign a.1 * paritySign a.2) * f (rev8 x) (rev8 y)

/-- Number of sign changes (sequency `sigma in {0, ..., 7}`) of 1D Walsh row `u`. -/
def sequency1D (u : Fin 8) : Nat :=
  (if walsh8 u ⟨0, by decide⟩ != walsh8 u ⟨1, by decide⟩ then 1 else 0) +
  (if walsh8 u ⟨1, by decide⟩ != walsh8 u ⟨2, by decide⟩ then 1 else 0) +
  (if walsh8 u ⟨2, by decide⟩ != walsh8 u ⟨3, by decide⟩ then 1 else 0) +
  (if walsh8 u ⟨3, by decide⟩ != walsh8 u ⟨4, by decide⟩ then 1 else 0) +
  (if walsh8 u ⟨4, by decide⟩ != walsh8 u ⟨5, by decide⟩ then 1 else 0) +
  (if walsh8 u ⟨5, by decide⟩ != walsh8 u ⟨6, by decide⟩ then 1 else 0) +
  (if walsh8 u ⟨6, by decide⟩ != walsh8 u ⟨7, by decide⟩ then 1 else 0)

/-- Dyadic `2 px` pair constancy `f[2i] == f[2i + 1]` for `i in {0, 1, 2, 3}`. -/
def dyadicPairConst1D (f : Vec8) : Bool :=
  (f ⟨0, by decide⟩ == f ⟨1, by decide⟩) &&
  (f ⟨2, by decide⟩ == f ⟨3, by decide⟩) &&
  (f ⟨4, by decide⟩ == f ⟨5, by decide⟩) &&
  (f ⟨6, by decide⟩ == f ⟨7, by decide⟩)

/-- Absence of any isolated `1 px` singleton run across `0..7` (every maximal constant run has length `>= 2`). -/
def noSingletonRun1D (f : Vec8) : Bool :=
  (f ⟨0, by decide⟩ == f ⟨1, by decide⟩) &&
  ((f ⟨1, by decide⟩ == f ⟨0, by decide⟩) || (f ⟨1, by decide⟩ == f ⟨2, by decide⟩)) &&
  ((f ⟨2, by decide⟩ == f ⟨1, by decide⟩) || (f ⟨2, by decide⟩ == f ⟨3, by decide⟩)) &&
  ((f ⟨3, by decide⟩ == f ⟨2, by decide⟩) || (f ⟨3, by decide⟩ == f ⟨4, by decide⟩)) &&
  ((f ⟨4, by decide⟩ == f ⟨3, by decide⟩) || (f ⟨4, by decide⟩ == f ⟨5, by decide⟩)) &&
  ((f ⟨5, by decide⟩ == f ⟨4, by decide⟩) || (f ⟨5, by decide⟩ == f ⟨6, by decide⟩)) &&
  ((f ⟨6, by decide⟩ == f ⟨5, by decide⟩) || (f ⟨6, by decide⟩ == f ⟨7, by decide⟩)) &&
  (f ⟨7, by decide⟩ == f ⟨6, by decide⟩)

/-- 2D `>= 2 px` minimum bar-width certificate across all 8 rows and all 8 columns. -/
def minRunGe2_2D (f : Cell8) : Bool :=
  let idx8 : List (Fin 8) := [
    ⟨0, by decide⟩, ⟨1, by decide⟩, ⟨2, by decide⟩, ⟨3, by decide⟩,
    ⟨4, by decide⟩, ⟨5, by decide⟩, ⟨6, by decide⟩, ⟨7, by decide⟩
  ]
  idx8.all (fun r =>
    dyadicPairConst1D (fun x => f x r) &&
    noSingletonRun1D (fun x => f x r) &&
    dyadicPairConst1D (fun y => f r y) &&
    noSingletonRun1D (fun y => f r y))

/-- Identically zero `8x8` cell. -/
def cellZero : Cell8 :=
  fun _ _ => 0

/-- Spatially constant DC `8x8` cell. -/
def cellConst (c : Int) : Cell8 :=
  fun _ _ => c

/-- Pointwise sum of two `8x8` cells. -/
def cellAdd (f g : Cell8) : Cell8 :=
  fun x y => f x y + g x y

/-- Scalar multiple of an `8x8` cell. -/
def cellScale (c : Int) (f : Cell8) : Cell8 :=
  fun x y => c * f x y

/-- Pointwise (Hadamard/radiance) product `(f * g)(x, y) = f(x, y) * g(x, y)`. -/
def cellMul (f g : Cell8) : Cell8 :=
  fun x y => f x y * g x y

/-- Two-frame linear combination `a_0 u_0 + a_1 u_1`. -/
def cellLinComb2 (a0 : Int) (u0 : Cell8) (a1 : Int) (u1 : Cell8) : Cell8 :=
  fun x y => a0 * u0 x y + a1 * u1 x y

/-- Three-frame linear combination `w_0 f_0 + w_1 f_1 + w_2 f_2`. -/
def cellLinComb3 (w0 : Int) (f0 : Cell8) (w1 : Int) (f1 : Cell8) (w2 : Int) (f2 : Cell8) : Cell8 :=
  fun x y => w0 * f0 x y + w1 * f1 x y + w2 * f2 x y

/-- `Z`-linearity of a 2D spatial operator `h : Cell8 -> Cell8`. -/
def IsLinearOp2D (h : Cell8 → Cell8) : Prop :=
  (∀ (f g : Cell8) (x y : Fin 8), h (cellAdd f g) x y = h f x y + h g x y) ∧
  (∀ (c : Int) (f : Cell8) (x y : Fin 8), h (cellScale c f) x y = c * h f x y)

/-- Reflection-symmetry (`(R_x, R_y)`-equivariance) of a 2D operator `h : Cell8 -> Cell8`. -/
def CommutesWithReflections (h : Cell8 → Cell8) : Prop :=
  (∀ (f : Cell8) (x y : Fin 8), h (reflectX f) x y = reflectX (h f) x y) ∧
  (∀ (f : Cell8) (x y : Fin 8), h (reflectY f) x y = reflectY (h f) x y)

/-- Explicit 2D spatial kernel matrix `K(x, y, x', y')` on `8x8` cells. -/
abbrev Kernel2D := Fin 8 → Fin 8 → Fin 8 → Fin 8 → Int

/-- Application of a 2D spatial kernel `(K * f)(x, y) = sum_{x', y'} K(x, y, x', y') f(x', y')`. -/
def applyKernel2D (K : Kernel2D) (f : Cell8) : Cell8 :=
  fun x y => sum8 (fun x' => sum8 (fun y' => K x y x' y' * f x' y'))

/-- Unsigned absolute coordinate distance `|a - b|`. -/
def absDiffNat (a b : Nat) : Nat :=
  if a ≤ b then b - a else a - b

/-- Shift-even / radial optical PSF kernel `K(x, y, x', y') = w(|x - x'|, |y - y'|)`. -/
def radialPsfKernel (w : Nat → Nat → Int) : Kernel2D :=
  fun x y x' y' => w (absDiffNat x.val x'.val) (absDiffNat y.val y'.val)

/-- Quadratic display/camera gamma distortion `Phi(z) = c_0 + c_1 z + c_2 z^2`. -/
def quadGamma (c0 c1 c2 z : Int) : Int :=
  c0 + c1 * z + c2 * (z * z)

/-- Pointwise application of `Phi(z) = c_0 + c_1 z + c_2 z^2` to an `8x8` cell. -/
def applyQuadGamma (c0 c1 c2 : Int) (f : Cell8) : Cell8 :=
  fun x y => quadGamma c0 c1 c2 (f x y)

/-- `K = 3` (`Safe` mode) cyclic `t mod 3` subspace schedule:
    `0 |-> V_{1,0}`, `1 |-> V_{0,1}`, `2 |-> V_{1,1}`. -/
def cyclicGrade3 (t : Nat) : ParityGrade :=
  match t % 3 with
  | 0 => (true, false)
  | 1 => (false, true)
  | _ => (true, true)

end AirgapBounds
