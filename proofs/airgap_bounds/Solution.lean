/-
  Solution.lean
  Binds all 4 machine-checked `AirgapBounds` public theorem constants (`01..04`) directly to the
  definition-only `Challenge` propositions, enforcing kernel definitional equality (`isDefEq`)
  on every theorem statement.
-/

import Challenge
import AirgapBounds

namespace Solution

theorem sol_01_walsh8_reflection_parity_grading :
    Challenge.stmt_01_walsh8_reflection_parity_grading := by
  exact @AirgapBounds.walsh8_reflection_parity_grading

theorem sol_02_symmetric_psf_preserves_parity_orthogonality :
    Challenge.stmt_02_symmetric_psf_preserves_parity_orthogonality := by
  exact @AirgapBounds.symmetric_psf_preserves_parity_orthogonality

theorem sol_03_quadratic_gamma_zero_crosstalk_oe_eo :
    Challenge.stmt_03_quadratic_gamma_zero_crosstalk_oe_eo := by
  exact @AirgapBounds.quadratic_gamma_zero_crosstalk_oe_eo

theorem sol_04_three_phase_cyclic_exposure_ghost_separation :
    Challenge.stmt_04_three_phase_cyclic_exposure_ghost_separation := by
  exact @AirgapBounds.three_phase_cyclic_exposure_ghost_separation

end Solution
