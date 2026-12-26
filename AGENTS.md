# Agent Instructions (`catid/purrfec-airgap`)

## 1. Documentation, Math & Verification Policy

### README & Usage Editorial Standard
- **Welcoming & product-facing:** Keep `README.md` crisp, educational, and immediately clear to an engineer discovering `purrfec-airgap` for the first time, with short 2–3 sentence paragraphs, compact tables, and a working Quick Start.
- **Zero `$` math delimiters in `README.md` and `docs/USAGE.md`:** Never use LaTeX `$` tokens or `math` code blocks in `README.md` or `docs/USAGE.md`; use plain Unicode and inline code (`2^-40`, `SHA-256`, `RM-Polar`) so terminals, editors, and mobile views render cleanly. Reserve MathJax for `math.md`, `docs/BENCHMARKS.md`, and `proofs/airgap_bounds/README.md`.
- **Zero internal workflow jargon:** Never leak internal workflow tags, dev notes, or ticket IDs into `README.md` or `docs/USAGE.md`.

### Mandatory GitHub GFM + MathJax v3 Formatting Rules
1. **Inline math MUST use backtick-protected syntax `` $`...`$ ``** (never plain `$...$`).
2. **Never place a single italic `*` directly touching `` $` `` or `` `$ ``.**
3. **Display math MUST use flush-left (column-0) fenced ` ```math ` blocks** (never raw `$$ ... $$`, and never indent ` ```math ` inside a list item).
4. **Never put raw `<` or `>` inside `` $`...`$ `` inline math — always use `\lt` and `\gt`.**
5. **Keep `math.md` strictly `< 18 KiB`** and synchronize the 11-theorem Lean 4 ledger with `proofs/airgap_bounds/README.md`.
6. **Run the 3-stage live-GitHub + MathJax v3 verifier across all `.md` files before every push** (`local_errs=0, gfm_errs=0, mathjax_tex_errs=0`).

## 2. Build, ISA Isolation & Zero-Allocation Discipline

### Repo Spec Anchor (Compaction-Proof — Edit Only on Explicit User Instruction)
- **Unified Single-ABI `AIRGAP_4.0` (`AIRGAP_ABI_VERSION == 4`):** Exact `22` C99 ABI symbol exports synchronized across `include/airgap/airgap.h`, `src/airgap.map`, `src/airgap.exports`, and `bindings/wasm/airgap.d.ts`, mechanically enforced by `scripts/verify_perf_gates.py --check-source .` and `tests/audit_airgap.py`.
- **Zero-Allocation & Stack Invariants:** `0` hot-path heap allocations (caller-owned 64-byte-aligned arenas enforced via `-Wl,--wrap=malloc`), `<= 12,288 B` per-function `.su` stack frames, `0` mutable `.bss` globals (`consteval` `.rodata` LUTs only), and `-fno-exceptions -fno-rtti -fno-lto`.
- **Pure-Continuous 5-Shell Wavelet + `RM-Polar` + `SipHash-2-4` + `Wirehair V3` (`WIREHAIR_3.0`) Architecture:**
  - Any-crop spatial & temporal registration via the `13 x 7 = 91` circular bullseye + `16`-cell `H8`-Hadamard collar lattice (locks onto any `>= 15%` screen patch with `0` outer corners visible, local CMOS rolling-shutter exposure weights, and `728`-chip far-field defocus matcher).
  - Superposed 5-shell linear-radiance 2D Haar wavelet (`S-1`, `Sfar`, `S0`, `S1`, `S2`) carrying tail-shortened `RM-Polar` inner codewords (`B8 (224,104)`, `Boot142 (224,142)`, `H16 (224,168)`) with outlier-immune Winsorized-`L1` LLR normalization, vectorized `Fast-SSCL` (`L in {1, 4, 8}`), 3-tap temporal Wiener MRC, cross-shell + temporal Turbo-SIC, and 40-bit keyed `SipHash-2-4` integrity + whitening (`P_FA <= 2^-37` per unit; `AIRGAP_DISPLAY_UNIVERSAL` Period-2 `H16/B8` default + self-signaled `AIRGAP_DISPLAY_FAST_IPS_OLED` `Dual-H16` gear).
  - Outer rateless fountain recovery via `Wirehair V3` (`WIREHAIR_3.0`, `WHV3K002`) with `64 B` `"AGP4"` `SHA-256` manifest and self-contained dual-bullseye `SipHash-2-4` optical return ACK beacon (`0` external vision/block-code dependencies).
- **Strict Per-TU SIMD Isolation:** `Scalar`, `AVX2`, `AVX-512BW`, baseline `ARMv8.0-A NEON` (`0` SVE/Crypto/DotProd/SHA3 leaks), and freestanding zero-import `WASM SIMD128` (`0` relaxed-SIMD leaks, `0` host imports).
