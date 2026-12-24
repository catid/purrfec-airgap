# Agent Instructions (`catid/purrfec-airgap`)

## 1. Documentation, Math & Verification Policy

### README & Usage Editorial Standard
- **Welcoming & product-facing:** Keep `README.md` crisp, educational, and immediately clear to an engineer discovering `purrfec-airgap` for the first time, with short 2–3 sentence paragraphs, compact tables, and a working Quick Start.
- **Zero `$` math delimiters in `README.md` and `docs/USAGE.md`:** Never use LaTeX `$` tokens or `math` code blocks in `README.md` or `docs/USAGE.md`; use plain Unicode and inline code (`K = 2`, `V_{1,0}`, `2^-56`, `SHA-256`) so terminals, editors, and mobile views render cleanly. Reserve MathJax for `math.md`, `docs/BENCHMARKS.md`, and `proofs/airgap_bounds/README.md`.
- **Zero internal workflow jargon:** Never leak internal workflow tags or ticket IDs into `README.md` or `docs/USAGE.md`.

### Mandatory GitHub GFM + MathJax v3 Formatting Rules
1. **Inline math MUST use backtick-protected syntax `` $`...`$ ``** (never plain `$...$`).
2. **Never place a single italic `*` directly touching `` $` `` or `` `$ ``.**
3. **Display math MUST use flush-left (column-0) fenced ` ```math ` blocks** (never raw `$$ ... $$`, and never indent ` ```math ` inside a list item).
4. **Never put raw `<` or `>` inside `` $`...`$ `` inline math — always use `\lt` and `\gt`.**
5. **Keep `math.md` strictly `< 18 KiB`** and synchronize the 11-theorem Lean 4 ledger with `proofs/airgap_bounds/README.md`.
6. **Run the 3-stage live-GitHub + MathJax v3 verifier across all `.md` files before every push** (`local_errs=0, gfm_errs=0, mathjax_tex_errs=0`).

## 2. Build, ISA Isolation & Zero-Allocation Discipline

### Repo Spec Anchor (Compaction-Proof — Edit Only on Explicit User Instruction)
- **Unified Single-ABI `AIRGAP_1.0` (`AIRGAP_ABI_VERSION == 1`):** Exact `28` C99 ABI symbol exports synchronized across `include/airgap/airgap.h`, `src/airgap.map`, `src/airgap.exports`, and `bindings/wasm/airgap.d.ts`, mechanically enforced by `scripts/verify_perf_gates.py --check-source .` and `tests/audit_airgap.py`.
- **Zero-Allocation & Stack Invariants:** `0` hot-path heap allocations (caller-owned 64-byte-aligned arenas enforced via `-Wl,--wrap=malloc`), `<= 12,288 B` per-function `.su` stack frames, `0` mutable `.bss` globals (`consteval` `.rodata` LUTs only), and `-fno-exceptions -fno-rtti -fno-lto`.
- **Three-Cat Architecture (`CARACAL_1.0` + `BOBCAT_2.0` + `WIREHAIR_3.0`):**
  - Spatial registration via `Caracal v1.0` (`CARACAL_1.0`) 4-corner `CARACAL_FAR` anchors (`120..180 px`) + self-calibrating radial `k_1` + multi-resolution interior `X`-saddle mesh across 4 discrete grids (`69x40` `24 px`, `104x60` `16 px`, `138x80` `12 px`, `208x120` `8 px`, every strip carrying `2,048` data cells).
  - Photon-domain reflection-parity `8x8` Walsh modulation (`V_{1,0}`, `V_{0,1}`, `V_{1,1}`) with `YCoCg-R` lifting, 4 grids + 3 presets auto-detected from Corner BL `CARACAL_FAR` ID (`64..191`): `Safe` (`K = 3` monochrome `BOBCAT_LDPC_C2_1024_2048`, default `Wide 104x60`), `Balanced` (default `K = 2` `YCoCg-R` `BOBCAT_TPC_128X128_CRC32C`, default `Dense 208x120`), and `Turbo` (`K = 2` `YCoCg-R` `BOBCAT_CODEC_RS1B` `(255, 223)` `BOBCAT_RS_GMD_CHASE`), gated by `Bobcat` `VTC` + outer `CRC-32C` (`P_FA <= 2^-56` per strip).
  - Outer rateless fountain recovery via `Wirehair V3` (`WIREHAIR_3.0`, `WHV3K002`) with `64 B` `"AGP1"` `SHA-256` manifest, plus optional live two-laptop optical return beacon (`CARACAL_FAR` IDs `512..2559` + `CRC-4`) for continuous `496 B`-subblock grid/preset auto-stepping and cryptographic `SHA-256` `DONE` auto-stop.
- **Strict Per-TU SIMD Isolation:** `Scalar`, `AVX2`, `AVX-512BW`, baseline `ARMv8.0-A NEON` (`0` SVE/Crypto/DotProd/SHA3 leaks), and freestanding zero-import `WASM SIMD128` (`0` relaxed-SIMD leaks, `0` host imports).
