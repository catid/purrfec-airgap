#!/usr/bin/env python3
"""
Machine-checked Repo Spec Anchor, 23-symbol AIRGAP_1.0 ABI parity across
airgap.h / airgap.map / airgap.exports, zero hardcoded user paths,
and clean-slate source hygiene verifier for purrfec-airgap.

Uses `ensure()` exclusively (zero `assert` statements) so `PYTHONOPTIMIZE=1 python3 -O`
executes every check without elision.
"""
import argparse
import re
import sys
import tempfile
from pathlib import Path


def ensure(cond: bool, msg: str) -> None:
    if not cond:
        raise RuntimeError(str(msg))


EXPECTED_EXPORTS = {
    "airgap_abi_version",
    "airgap_active_backend",
    "airgap_available_backends",
    "airgap_backend_available",
    "airgap_backend_name",
    "airgap_beacon_render",
    "airgap_receiver_config_init",
    "airgap_sender_config_init",
    "airgap_receiver_copy_payload",
    "airgap_receiver_diagnostics",
    "airgap_receiver_feedback",
    "airgap_receiver_push_frame",
    "airgap_receiver_init",
    "airgap_receiver_manifest",
    "airgap_receiver_reset",
    "airgap_receiver_workspace_size",
    "airgap_sender_push_beacon",
    "airgap_sender_init",
    "airgap_sender_manifest",
    "airgap_sender_render_frame",
    "airgap_sender_workspace_size",
    "airgap_status_string",
    "airgap_version_string",
}

REQUIRED_ANCHOR_PHRASES = [
    "### Repo Spec Anchor",
    "AIRGAP_1.0",
    "AIRGAP_ABI_VERSION",
    "12,288 B",
    "Bobcat 1.0",
    "SipHash-2-4",
    "WIREHAIR_3.0",
]

REQUIRED_KERNEL_SLOTS = [
    "dpw_tree64_q12",
    "dpw_tree64_batch_q12",
    "pyr_downsample_2x_q12",
    "resample_tile56_q12",
]

BANNED_JARGON_IN_README_USAGE = [
    r"\bWave\s+\d+\b",
    r"\bPhase\s+\d+\b",
    r"\bCycle\s+\d+\b",
    r"\bINV-[A-Z0-9]+\b",
]

def _w(codes: list[int]) -> str:
    return "".join(chr(c) for c in codes)


BANNED_CODE_CLEAN_SLATE_PATTERNS = [
    r"\b" + _w([82, 77, 45, 80, 111, 108, 97, 114]) + r"\b",
    r"\bFast-SSCL?\b",
    r"\bgrey_goo\b",
    r"\bGrey\s+Goo\b",
    r"\bAIRGAP_[234]\.0\b",
    r"\bAGP4\b",
    r"\b4\.0\.[01]\b",
]

CODE_CLEAN_SLATE_SKIP_PREFIXES = (
    ".git/",
    "build",
    "proofs/airgap_bounds/.lake/",
    "docs/",
    "README.md",
    "math.md",
    "codec_details.md",
    "simd_details.md",
    "PATENTS.md",
    "scripts/verify_perf_gates.py",
)


def parse_map_exports(map_text: str) -> set[str]:
    m = re.search(r"AIRGAP_1\.0\s*\{.*?global:(.*?)local:", map_text, re.S)
    if not m:
        return set()
    return {tok.strip().rstrip(";") for tok in m.group(1).split() if tok.strip().rstrip(";")}


def parse_exports_list(txt: str) -> set[str]:
    out: set[str] = set()
    for line in txt.splitlines():
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        out.add(s.lstrip("_"))
    return out


def parse_header_exports(hdr_text: str) -> set[str]:
    return set(re.findall(r"AIRGAP_API\s+[^;(]+?\b(airgap_[a-z0-9_]+)\s*\(", hdr_text, re.S))


def check_source_tree(repo: Path) -> list[str]:
    errs: list[str] = []

    # 1. AGENTS.md Spec Anchor check
    agents = repo / "AGENTS.md"
    if not agents.is_file():
        errs.append("Missing AGENTS.md")
    else:
        atxt = agents.read_text(encoding="utf-8")
        for phrase in REQUIRED_ANCHOR_PHRASES:
            if phrase not in atxt:
                errs.append(f"AGENTS.md Spec Anchor missing required phrase: {phrase!r}")

    # 2. Exact 23-symbol AIRGAP_1.0 ABI sync across airgap.h, airgap.map, airgap.exports
    hdr_path = repo / "include" / "airgap" / "airgap.h"
    map_path = repo / "src" / "airgap.map"
    exp_path = repo / "src" / "airgap.exports"
    for p in [hdr_path, map_path, exp_path]:
        if not p.is_file():
            errs.append(f"Missing ABI file: {p}")
    if hdr_path.is_file() and map_path.is_file() and exp_path.is_file():
        h_syms = parse_header_exports(hdr_path.read_text(encoding="utf-8"))
        m_syms = parse_map_exports(map_path.read_text(encoding="utf-8"))
        e_syms = parse_exports_list(exp_path.read_text(encoding="utf-8"))
        for label, s in [
            ("include/airgap/airgap.h", h_syms),
            ("src/airgap.map", m_syms),
            ("src/airgap.exports", e_syms),
        ]:
            if s != EXPECTED_EXPORTS:
                errs.append(
                    f"{label} export mismatch: extra={sorted(s - EXPECTED_EXPORTS)}, "
                    f"missing={sorted(EXPECTED_EXPORTS - s)}"
                )

    # 3. Verify zero `$` math decorators & zero workflow jargon in README.md & docs/USAGE.md
    for doc_rel in ["README.md", "docs/USAGE.md"]:
        dp = repo / doc_rel
        if not dp.is_file():
            errs.append(f"Missing required documentation file: {doc_rel}")
        else:
            dtxt = dp.read_text(encoding="utf-8")
            if "$" in dtxt:
                errs.append(f"{doc_rel} contains banned '$' token (zero LaTeX delimiters allowed)")
            for pat in BANNED_JARGON_IN_README_USAGE:
                if re.search(pat, dtxt):
                    errs.append(f"{doc_rel} contains banned workflow jargon matching {pat!r}")

    # 4. Verify math.md exists and stays < 18 KiB
    mp = repo / "math.md"
    if not mp.is_file():
        errs.append("Missing math.md")
    else:
        msz = mp.stat().st_size
        if msz >= 18 * 1024:
            errs.append(f"math.md size {msz} B >= 18 KiB limit (18432 B)")

    # 5. Verify zero hardcoded user home paths, zero `assert ` in Python scripts, and clean-slate 1.0 code/tests/web
    banned_home = "/" + "home" + "/" + "catid"
    for p in sorted(repo.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(repo).as_posix()
        if rel.startswith((".git/", ".beads/", "build", "proofs/airgap_bounds/.lake/")):
            continue
        if p.suffix in {".wasm", ".png", ".jpg", ".jpeg", ".o", ".a", ".so"}:
            continue
        try:
            txt = p.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            continue
        if banned_home in txt:
            errs.append(f"Hardcoded host path {banned_home!r} found in {rel}")
        if p.suffix == ".py" and re.search(r"^\s*assert\b", txt, re.M):
            errs.append(f"Python script {rel} uses bare 'assert' (fails under python3 -O)")
        if not rel.startswith(CODE_CLEAN_SLATE_SKIP_PREFIXES):
            for pat in BANNED_CODE_CLEAN_SLATE_PATTERNS:
                if re.search(pat, txt):
                    errs.append(f"Banned non-clean-slate token matching {pat!r} found in {rel}")

    # 6. Verify every kernel table slot in KernelTable has non-test production callers
    recv_cpp = repo / "src" / "airgap_receiver.cpp"
    comm_cpp = repo / "src" / "airgap_common.cpp"
    cont_cpp = repo / "src" / "airgap_continuous.cpp"
    if recv_cpp.is_file() and comm_cpp.is_file() and cont_cpp.is_file():
        combined = (
            recv_cpp.read_text(encoding="utf-8")
            + "\n"
            + comm_cpp.read_text(encoding="utf-8")
            + "\n"
            + cont_cpp.read_text(encoding="utf-8")
        )
        for fn in REQUIRED_KERNEL_SLOTS:
            if fn not in combined:
                errs.append(f"Kernel slot {fn!r} has zero production callers in src/")

    return errs


def run_self_test() -> None:
    with tempfile.TemporaryDirectory() as td:
        troot = Path(td)
        (troot / "include" / "airgap").mkdir(parents=True)
        (troot / "src").mkdir(parents=True)
        (troot / "docs").mkdir(parents=True)

        errs0 = check_source_tree(troot)
        ensure(len(errs0) > 0, "Self-test expected errors on empty directory")

        (troot / "AGENTS.md").write_text("\n".join(REQUIRED_ANCHOR_PHRASES) + "\n", encoding="utf-8")
        (troot / "README.md").write_text("# purrfec-airgap\nClean product overview.\n", encoding="utf-8")
        (troot / "docs" / "USAGE.md").write_text("# Usage\nClean API guide.\n", encoding="utf-8")
        (troot / "math.md").write_text("# Math\nShort overview.\n", encoding="utf-8")
        (troot / "include" / "airgap" / "airgap.h").write_text(
            "\n".join(f"AIRGAP_API int {s}(void);" for s in sorted(EXPECTED_EXPORTS)) + "\n",
            encoding="utf-8",
        )
        (troot / "src" / "airgap.map").write_text(
            "AIRGAP_1.0 {\n  global:\n"
            + "\n".join(f"    {s};" for s in sorted(EXPECTED_EXPORTS))
            + "\n  local:\n    *;\n};\n",
            encoding="utf-8",
        )
        (troot / "src" / "airgap.exports").write_text(
            "\n".join(f"_{s}" for s in sorted(EXPECTED_EXPORTS)) + "\n",
            encoding="utf-8",
        )
        (troot / "src" / "airgap_common.cpp").write_text("\n", encoding="utf-8")
        (troot / "src" / "airgap_receiver.cpp").write_text("\n", encoding="utf-8")
        (troot / "src" / "airgap_continuous.cpp").write_text(
            "\n".join(f"{fn}();" for fn in REQUIRED_KERNEL_SLOTS) + "\n",
            encoding="utf-8",
        )

        errs_ok = check_source_tree(troot)
        ensure(len(errs_ok) == 0, f"Self-test expected 0 errors on valid skeleton, got: {errs_ok}")

        (troot / "README.md").write_text("Bad math $x$ in README.\n", encoding="utf-8")
        ensure(len(check_source_tree(troot)) > 0, "Self-test failed to catch '$' in README.md")

    print("verify_perf_gates(self-test): PASS")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--check-source", type=Path, default=None)
    args = ap.parse_args()

    ensure(args.self_test or args.check_source is not None, "Pass --self-test and/or --check-source <dir>")
    if args.self_test:
        run_self_test()
    if args.check_source is not None:
        errs = check_source_tree(args.check_source.resolve())
        if errs:
            for e in errs:
                print(f"ERROR: {e}", file=sys.stderr)
            return 1
        print("verify_perf_gates(check-source): PASS — 23/23 AIRGAP_1.0 exports & spec anchor verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
