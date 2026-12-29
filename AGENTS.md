# Agent Instructions (`catid/purrfec-airgap`)

## 1. Documentation, Math & Verification Policy

### README & Usage Editorial Standard
- **Welcoming & product-facing:** Keep `README.md` crisp, educational, and immediately clear to an engineer discovering `purrfec-airgap` for the first time, with short 2–3 sentence paragraphs, compact tables, and a working Quick Start.
- **Zero `$` math delimiters in `README.md` and `docs/USAGE.md`:** Never use LaTeX `$` tokens or `math` code blocks in `README.md` or `docs/USAGE.md`; use plain Unicode and inline code (`2^-40`, `SHA-256`, `Bobcat`) so terminals, editors, and mobile views render cleanly. Reserve MathJax for `math.md`, `docs/BENCHMARKS.md`, and `proofs/airgap_bounds/README.md`.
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
- **`AIRGAP_1.0` (`AIRGAP_ABI_VERSION == 1`)** exposes exactly 22 C99 functions. `python3 -B scripts/verify_perf_gates.py --check-source .` compares `include/airgap/airgap.h`, `src/airgap.map` and `src/airgap.exports`. `tests/audit_airgap.py` checks binary exports. Separately, `node bindings/wasm/test_node.mjs build/wasm` checks that each C name appears in `bindings/wasm/airgap.d.ts`. Run `tsc --noEmit --strict bindings/wasm/airgap.d.ts` to type-check the declarations.
- **Zero-Allocation & Stack Invariants:** `0` hot-path heap allocations (caller-owned 64-byte-aligned arenas), `<= 12,288 B` per-function `.su` stack frames, `0 B` mutable `.bss` globals (`consteval` `.rodata` LUTs only), and `-fno-exceptions -fno-rtti -fno-lto`. Run the [static Linux allocation check](docs/BENCHMARKS.md#7-how-can-i-check-my-build) separately from the shared export audit.
- **Pure-Continuous 5-Shell Wavelet + `Bobcat 1.0` (`BOBCAT_1.0`) + `SipHash-2-4` + `Wirehair V3` (`WIREHAIR_3.0`) Architecture:**
  - Registration uses 13 × 7 = 91 bullseyes with 16-cell `H8` Hadamard collars, local rolling-shutter exposure weights and a 728-chip far-field defocus matcher. Both profiles recovered the sample photo in all 13 simulated crops without outer corners, including five 15% views. Initial lock needs enough sharp landmarks spread across rows and columns. A 1,664 × 144 strip centered on the hub row at `y = 448` did not lock.
  - Superposed 5-shell linear-radiance 2D Haar wavelet (`S-1`, `Sfar`, `S0`, `S1`, `S2`) carrying `Bobcat 1.0` (`-DBOBCAT_SLIM_ZT=ON`, `<= 32 KiB` L1 Zero-Tail trellis) inner codewords (`B8 (224,104)`, `Boot142 (224,142)`, `H16 (224,168)`) with `O(N)` zero-trellis `BOBCAT_FLAG_GREEDY_ONLY` Stage-1 decoding, Winsorized-`L1` Q4 LLR calibration + token-governed `BOBCAT_EFFORT_FAST` (`B = 8`) Stage-2 trellis/Fano escalation, 3-tap temporal Wiener MRC, cross-shell + temporal Turbo-SIC, and 40-bit keyed `SipHash-2-4` integrity + whitening. `AIRGAP_DISPLAY_UNIVERSAL` alternates `H16/B8` by default. `AIRGAP_DISPLAY_FAST_IPS_OLED` signals `Dual-H16`.
  - Assuming uniform 40-bit tags for wrong candidates, `P_FA <= 2^-37` covers **one list of at most eight checks**. Count single-path attempts, retries, additional timing hypotheses and later captures separately.
  - Outer rateless fountain recovery via `Wirehair V3` (`WIREHAIR_3.0`, `WHV3K002`) with `64 B` `"AGP1"` `SHA-256` manifest and self-contained dual-bullseye `SipHash-2-4` optical return ACK beacon (`<= 31 Dec 2005` patent-clean across all source & ELFs).
- **Strict Per-TU SIMD Isolation:** `Scalar`, `AVX2`, `AVX-512BW`, baseline `ARMv8.0-A NEON` (`0` SVE/Crypto/DotProd/SHA3 leaks), and freestanding zero-import `WASM SIMD128` (`0` relaxed-SIMD leaks, `0` host imports).
