/-
  Solution.lean
  Binds all 10 machine-checked `AirgapBounds` public theorem constants (`01..10`) directly to the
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

theorem sol_05_even_envelope_v00_klein_parity_closure :
    Challenge.stmt_05_even_envelope_v00_klein_parity_closure := by
  exact @AirgapBounds.even_envelope_v00_klein_parity_closure

theorem sol_06_astra_concave_split_q12_bounds_and_variance :
    Challenge.stmt_06_astra_concave_split_q12_bounds_and_variance := by
  exact @AirgapBounds.astra_concave_split_q12_bounds_and_variance

theorem sol_07_gamma_tube_minimum_fine_headroom_floor :
    Challenge.stmt_07_gamma_tube_minimum_fine_headroom_floor := by
  exact @AirgapBounds.gamma_tube_minimum_fine_headroom_floor

theorem sol_08_dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality :
    Challenge.stmt_08_dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality := by
  exact @AirgapBounds.dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality

theorem sol_09_klein_parity_header_pair_straddle_invariance :
    Challenge.stmt_09_klein_parity_header_pair_straddle_invariance := by
  exact @AirgapBounds.klein_parity_header_pair_straddle_invariance

theorem sol_10_minimax_lp_weak_duality_q24 :
    Challenge.stmt_10_minimax_lp_weak_duality_q24 := by
  exact @AirgapBounds.minimax_lp_weak_duality_q24


theorem sol_11_lcd_ghosting_dfe_and_pwl5_monotonic_inversion :
    Challenge.stmt_11_lcd_ghosting_dfe_and_pwl5_monotonic_inversion := by
  exact @AirgapBounds.lcd_ghosting_dfe_and_pwl5_monotonic_inversion

end Solution
