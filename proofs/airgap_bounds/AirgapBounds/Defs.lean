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
    - Three-slot `t mod 3` cyclic subspace schedule (`cyclicGrade3`).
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

/-! ### `AIRGAP_1.0` (`DPW-Tree`) Scale-Continuous `64x64` Super-Cell & `Q12` Definitions -/

/-- Exact finite integer range sum `sum_{k = 0}^{n - 1} g(k)`. -/
def sumRange : Nat → (Nat → Int) → Int
  | 0, _ => 0
  | n + 1, g => sumRange n g + g n

/-- Exact finite integer sum over `Fin n`. -/
def sumFin {n : Nat} (f : Fin n → Int) : Int :=
  sumRange n (fun k => if h : k < n then f ⟨k, h⟩ else 0)

/-- 2D `64x64` super-cell integer field (`Z^{64x64} ~= Z^{4096}`, zero floats). -/
abbrev Cell64 := Fin 64 → Fin 64 → Int

/-- Spatially constant DC `64x64` super-cell. -/
def cellConst64 (c : Int) : Cell64 :=
  fun _ _ => c

/-- Unit DC `64x64` super-cell (`1` everywhere). -/
def cellOne64 : Cell64 :=
  cellConst64 1

/-- 1D center-reflection index involution `k |-> 63 - k` on `Fin 64`. -/
def rev64 (k : Fin 64) : Fin 64 :=
  ⟨63 - k.val, by omega⟩

/-- 2D horizontal center-reflection `(R_x f)(x, y) = f(63 - x, y)` on `Cell64`. -/
def reflectX64 (f : Cell64) : Cell64 :=
  fun x y => f (rev64 x) y

/-- 2D vertical center-reflection `(R_y f)(x, y) = f(x, 63 - y)` on `Cell64`. -/
def reflectY64 (f : Cell64) : Cell64 :=
  fun x y => f x (rev64 y)

/-- `F_2^2` Klein-four reflection-parity eigenspace `V_a` on `Cell64`. -/
def inParitySubspace64 (a : ParityGrade) (f : Cell64) : Prop :=
  (∀ x y : Fin 64, reflectX64 f x y = paritySign a.1 * f x y) ∧
  (∀ x y : Fin 64, reflectY64 f x y = paritySign a.2 * f x y)

/-- Horizontal-only reflection-parity predicate `R_x f = paritySign(p_x) * f` on `Cell64`. -/
def hasHorizParity64 (px : Bool) (f : Cell64) : Prop :=
  ∀ x y : Fin 64, reflectX64 f x y = paritySign px * f x y

/-- Exact 2D Frobenius inner product on `Z^{64x64}` (`Z^{4096}`). -/
def inner64 (f g : Cell64) : Int :=
  sumFin (fun x : Fin 64 => sumFin (fun y : Fin 64 => f x y * g x y))

/-- Rolling-shutter row-weighted 2D inner product `sum_{x, y} alpha(y) * f(x, y) * g(x, y)`. -/
def rowWeightedInner64 (alpha : Fin 64 → Int) (f g : Cell64) : Int :=
  sumFin (fun x : Fin 64 => sumFin (fun y : Fin 64 => alpha y * f x y * g x y))

/-- `Q12` full-scale rail (`4096` represents `1.0` in centered `[-1, +1]` or `[0, 1]` coordinates). -/
def q12Scale : Int := 4096

/-- Master `V_{0,0}` even-headroom envelope predicate in `Q12`:
    `phi(-u) = phi(u)` for all `u`, and `0 <= phi(u) <= 4096 - |u|` on `[-4096, +4096]`. -/
def IsEvenHeadroomQ12 (phi : Int → Int) : Prop :=
  (∀ u : Int, phi (-u) = phi u) ∧
  (∀ u : Int, (u.natAbs : Int) ≤ 4096 → 0 ≤ phi u ∧ phi u ≤ 4096 - (u.natAbs : Int))

/-- maximal piecewise-linear `V_{0,0}` headroom envelope `Phi_lin(u) = max(0, 4096 - |u|)`. -/
def phiLinearQ12 (u : Int) : Int :=
  if (u.natAbs : Int) ≤ 4096 then 4096 - (u.natAbs : Int) else 0

/-- smooth concave quadratic `V_{0,0}` envelope `Phi_quad(g, u) = tdiv(2 * g * (4096^2 - u^2), 4096^2)`. -/
def phiConcaveQ12 (g u : Int) : Int :=
  if (u.natAbs : Int) ≤ 4096 then
    Int.tdiv (2 * g * (4096 * 4096 - u * u)) (4096 * 4096)
  else
    0

/-- Denominator-free `Q24`-scaled `V_{0,0}` headroom update `4096 * C + phi(C) * F`. -/
def dpwStepScaledQ12 (phi : Int → Int) (c f : Cell64) : Cell64 :=
  fun x y => 4096 * c x y + phi (c x y) * f x y

/-- Symmetric-truncating (`Int.tdiv`, matching C++20 `/ 4096`) `Q12` headroom update `C + tdiv(phi(C) * F, 4096)`. -/
def dpwStepTdivQ12 (phi : Int → Int) (c f : Cell64) : Cell64 :=
  fun x y => c x y + Int.tdiv (phi (c x y) * f x y) 4096

/-- Rectangular sub-block pixel sum on `Cell64` over `[x0, x0 + w) x [y0, y0 + h)`. -/
def blockSum64 (x0 y0 w h : Nat) (f : Cell64) : Int :=
  sumRange w (fun dx =>
    sumRange h (fun dy =>
      if hx : x0 + dx < 64 then
        if hy : y0 + dy < 64 then f ⟨x0 + dx, hx⟩ ⟨y0 + dy, hy⟩ else 0
      else 0))

/-- `[0, 4096]` (`[0, 1]`) concave child-mean split step `tdiv(4 * g * m * (4096 - m), 4096^2)`. -/
def concaveSplitDeltaQ12 (g m : Int) : Int :=
  Int.tdiv (4 * g * m * (4096 - m)) (4096 * 4096)

/-- Single inner `gamma_c`-tube concave split step `c + e * tdiv(2 * g * (gamma^2 - c^2), 4096 * gamma)`. -/
def tubeSplitStepQ12 (gamma g e c : Int) : Int :=
  c + e * Int.tdiv (2 * g * (gamma * gamma - c * c)) (4096 * gamma)

/-- Arbitrary-depth recursive `gamma_c`-tube coarse split cascade (`steps` = list of `(g_l, e_l)`). -/
def tubeCascadeQ12 (gamma : Int) : List (Int × Int) → Int → Int
  | [], c => c
  | (g, e) :: rest, c => tubeCascadeQ12 gamma rest (tubeSplitStepQ12 gamma g e c)

/-- The 3 local `DPW-Tree` basis branches on each dyadic `2p x 2p` square (`2` Even + `1` Odd). -/
inductive DpwBranch where
  | evenTop
  | evenBot
  | oddVert
deriving DecidableEq, Repr

/-- Mode address `(level l in 0..5, square (bx, byIdx), branch)` in the `4,095`-DoF `DPW-Tree`. -/
structure DpwModeIdx where
  level  : Fin 6
  bx     : Nat
  byIdx  : Nat
  branch : DpwBranch
deriving DecidableEq, Repr

/-- Half-square quadrant pitch `p = 32 >> l in {32, 16, 8, 4, 2, 1}` at tree level `l`. -/
def dpwHalfPitch (l : Fin 6) : Nat :=
  32 >>> l.val

/-- Number of `2p x 2p` squares along each axis `2^l in {1, 2, 4, 8, 16, 32}` at level `l`. -/
def dpwGridDim (l : Fin 6) : Nat :=
  1 <<< l.val

/-- Total number of `2p x 2p` dyadic squares across all 6 levels (`1 + 4 + 16 + 64 + 256 + 1024 = 1365`). -/
def totalDpwSquares : Nat :=
  (dpwGridDim ⟨0, by decide⟩) * (dpwGridDim ⟨0, by decide⟩) +
  (dpwGridDim ⟨1, by decide⟩) * (dpwGridDim ⟨1, by decide⟩) +
  (dpwGridDim ⟨2, by decide⟩) * (dpwGridDim ⟨2, by decide⟩) +
  (dpwGridDim ⟨3, by decide⟩) * (dpwGridDim ⟨3, by decide⟩) +
  (dpwGridDim ⟨4, by decide⟩) * (dpwGridDim ⟨4, by decide⟩) +
  (dpwGridDim ⟨5, by decide⟩) * (dpwGridDim ⟨5, by decide⟩)

/-- Validity predicate `0 <= bx, byIdx < 2^l` for a `DPW-Tree` mode address. -/
def validDpwMode (m : DpwModeIdx) : Prop :=
  m.bx < dpwGridDim m.level ∧ m.byIdx < dpwGridDim m.level

/-- Realization of `DPW-Tree` Haar-parity basis mode `m` on `Cell64`. -/
def dpwMode64 (m : DpwModeIdx) : Cell64 :=
  let p := dpwHalfPitch m.level
  let x0 := 2 * p * m.bx
  let y0 := 2 * p * m.byIdx
  fun x y =>
    if x0 ≤ x.val && x.val < x0 + 2 * p && y0 ≤ y.val && y.val < y0 + 2 * p then
      let rightHalf := x0 + p ≤ x.val
      let botHalf   := y0 + p ≤ y.val
      match m.branch with
      | .evenTop => if !botHalf then (if rightHalf then -1 else 1) else 0
      | .evenBot => if botHalf  then (if rightHalf then -1 else 1) else 0
      | .oddVert => if botHalf  then -1 else 1
    else
      0

/-- Norm value `2 * p^2` for Even-Top/Bot and `4 * p^2` for Odd-Vert. -/
def dpwModeNormSq (m : DpwModeIdx) : Int :=
  let p : Int := (dpwHalfPitch m.level : Int)
  match m.branch with
  | .evenTop => 2 * p * p
  | .evenBot => 2 * p * p
  | .oddVert => 4 * p * p

/-- `80 x 64` border metadata bit cell (`Z^{80x64}`) for Klein-parity `(t_even, t_odd)` sync. -/
abbrev HeaderCell := Fin 80 → Fin 64 → Int

/-- Antipodal bit sign (`true |-> +1`, `false |-> -1`). -/
def bitSign (b : Bool) : Int :=
  if b then 1 else -1

/-- Even-refresh (`2t`) horizontal-split border bit cell (`+amp * bitSign(be)` on `lx < 40`, negated on `lx >= 40`). -/
def encodeHeaderEvenBit (amp : Int) (be : Bool) : HeaderCell :=
  fun x _ => if x.val < 40 then amp * bitSign be else -(amp * bitSign be)

/-- Odd-refresh (`2t + 1`) vertical-split border bit cell (`+amp * bitSign(bo)` on `y < 32`, negated on `y >= 32`). -/
def encodeHeaderOddBit (amp : Int) (bo : Bool) : HeaderCell :=
  fun _ y => if y.val < 32 then amp * bitSign bo else -(amp * bitSign bo)

/-- Blended border observation `w0 * f0 + w1 * f1 + dc`. -/
def blendHeaderCell (w0 : Int) (f0 : HeaderCell) (w1 : Int) (f1 : HeaderCell) (dc : Int) : HeaderCell :=
  fun x y => w0 * f0 x y + w1 * f1 x y + dc

/-- Horizontal half-difference demodulator on an `80 x 64` Klein-parity header cell. -/
def demodHeaderEven (f : HeaderCell) : Int :=
  sumFin (fun x : Fin 80 =>
    sumFin (fun y : Fin 64 =>
      if x.val < 40 then f x y else -(f x y)))

/-- Vertical half-difference demodulator on an `80 x 64` Klein-parity header cell. -/
def demodHeaderOdd (f : HeaderCell) : Int :=
  sumFin (fun x : Fin 80 =>
    sumFin (fun y : Fin 64 =>
      if y.val < 32 then f x y else -(f x y)))


/-- Slow-LCD pair-exposure observation `cA * aCurr + cB * bCurr + cP * bPrev + gDc` on `Cell64`,
    modeling persistence `cP` of previous Odd refresh `bPrev in V_{0,1}` across `A_t -> B_t`. -/
def lcdGhostPairObs64 (cA : Int) (aCurr : Cell64) (cB : Int) (bCurr : Cell64)
    (cP : Int) (bPrev : Cell64) (gDc : Cell64) : Cell64 :=
  fun x y => cA * aCurr x y + cB * bCurr x y + cP * bPrev x y + gDc x y

/-- 1-tap temporal decision-feedback equalizer (DFE) correlator subtracting `cP * inner64 v bPrev`
    from raw `V_{0,1}` correlation `inner64 v yObs`. -/
def lcdGhostDfeDemod64 (v yObs bPrev : Cell64) (cP : Int) : Int :=
  inner64 v yObs - cP * inner64 v bPrev

/-- Strictly increasing 5-patch radiometric stair knot vector `(knot0 < knot1 < knot2 < knot3 < knot4)`. -/
structure Pwl5Knots where
  knot0 : Int
  knot1 : Int
  knot2 : Int
  knot3 : Int
  knot4 : Int

/-- Strict monotonicity predicate `knot0 < knot1 < knot2 < knot3 < knot4` for measured static calibration patches. -/
def validPwl5Knots (k : Pwl5Knots) : Prop :=
  k.knot0 < k.knot1 ∧ k.knot1 < k.knot2 ∧ k.knot2 < k.knot3 ∧ k.knot3 < k.knot4

/-- Zero-parameter 5-knot piecewise-linear inverse LUT mapping measured sensor intensity `z`
    into `[0, 4096]` (`Q12` `{0, 1024, 2048, 3072, 4096}` at `{knot0, knot1, knot2, knot3, knot4}`). -/
def pwl5InvQ12 (k : Pwl5Knots) (z : Int) : Int :=
  if z ≤ k.knot0 then 0
  else if z ≤ k.knot1 then (1024 * (z - k.knot0)) / (k.knot1 - k.knot0)
  else if z ≤ k.knot2 then 1024 + (1024 * (z - k.knot1)) / (k.knot2 - k.knot1)
  else if z ≤ k.knot3 then 2048 + (1024 * (z - k.knot2)) / (k.knot3 - k.knot2)
  else if z ≤ k.knot4 then 3072 + (1024 * (z - k.knot3)) / (k.knot4 - k.knot3)
  else 4096

end AirgapBounds
