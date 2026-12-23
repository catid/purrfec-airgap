/-
  AirgapBounds/Fixtures.lean
  Canonical `AIRGAP_1.0` index tables (`E_8 = {0, 3, 5, 6}`, `O_8 = {1, 2, 4, 7}`),
  16-mode 2D parity basis enumerators, and active low-sequency (`sigma <= 3`, `>= 2 px` run)
  subspace modulation sets `B_{1,0}`, `B_{0,1}`, `B_{1,1}`.
-/

import AirgapBounds.Defs

namespace AirgapBounds

/-- Canonical enumeration of `Fin 8`. -/
def kAllFin8 : List (Fin 8) := [
  ⟨0, by decide⟩, ⟨1, by decide⟩, ⟨2, by decide⟩, ⟨3, by decide⟩,
  ⟨4, by decide⟩, ⟨5, by decide⟩, ⟨6, by decide⟩, ⟨7, by decide⟩
]

/-- `E_8 = {0, 3, 5, 6}`: the four `R`-even 1D Sylvester Walsh row indices (`R w_u = +w_u`). -/
def kEven8 : List (Fin 8) := [
  ⟨0, by decide⟩, ⟨3, by decide⟩, ⟨5, by decide⟩, ⟨6, by decide⟩
]

/-- `O_8 = {1, 2, 4, 7}`: the four `R`-odd 1D Sylvester Walsh row indices (`R w_u = -w_u`). -/
def kOdd8 : List (Fin 8) := [
  ⟨1, by decide⟩, ⟨2, by decide⟩, ⟨4, by decide⟩, ⟨7, by decide⟩
]

/-- Select `kOdd8` when `p = true`, `kEven8` when `p = false`. -/
def kParityIndices1D (p : Bool) : List (Fin 8) :=
  if p then kOdd8 else kEven8

/-- All 16 2D Walsh index pairs `(u, v)` belonging to parity grade `a = (p_x, p_y)`. -/
def modeBasis2D (a : ParityGrade) : List (Fin 8 × Fin 8) :=
  (kParityIndices1D a.1).flatMap (fun u =>
    (kParityIndices1D a.2).map (fun v => (u, v)))

/-- Active low-sequency basis modes `B_{1,0}` (`sequencies (1,0), (1,2), (3,0), (3,2)`). -/
def kModes10 : List (Fin 8 × Fin 8) := [
  (⟨4, by decide⟩, ⟨0, by decide⟩),
  (⟨4, by decide⟩, ⟨6, by decide⟩),
  (⟨2, by decide⟩, ⟨0, by decide⟩),
  (⟨2, by decide⟩, ⟨6, by decide⟩)
]

/-- Active low-sequency basis modes `B_{0,1}` (`sequencies (0,1), (2,1), (0,3), (2,3)`). -/
def kModes01 : List (Fin 8 × Fin 8) := [
  (⟨0, by decide⟩, ⟨4, by decide⟩),
  (⟨6, by decide⟩, ⟨4, by decide⟩),
  (⟨0, by decide⟩, ⟨2, by decide⟩),
  (⟨6, by decide⟩, ⟨2, by decide⟩)
]

/-- Active low-sequency basis modes `B_{1,1}` (`sequencies (1,1), (1,3), (3,1), (3,3)`). -/
def kModes11 : List (Fin 8 × Fin 8) := [
  (⟨4, by decide⟩, ⟨4, by decide⟩),
  (⟨4, by decide⟩, ⟨2, by decide⟩),
  (⟨2, by decide⟩, ⟨4, by decide⟩),
  (⟨2, by decide⟩, ⟨2, by decide⟩)
]

/-- All 4 `F_2^2` parity grades `{V_{0,0}, V_{1,0}, V_{0,1}, V_{1,1}}`. -/
def kAllGrades : List ParityGrade := [
  (false, false), (true, false), (false, true), (true, true)
]

end AirgapBounds
