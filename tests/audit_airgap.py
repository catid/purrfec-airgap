#!/usr/bin/env python3
"""
Strict binary, ISA isolation, stack-usage (.su <= 12,288 B), .bss, ABI export,
and freestanding zero-import WASM auditor for purrfec-airgap (AIRGAP_1.0).

Note: Uses `ensure()` exclusively (zero `assert` statements) so execution under
`PYTHONOPTIMIZE=1 python3 -O` enforces 100% of checks.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path


def ensure(cond: bool, msg: str) -> None:
    if not cond:
        raise RuntimeError(str(msg))


ROOT = Path(__file__).resolve().parents[1]
MAP_TEXT = (ROOT / "src" / "airgap.map").read_text(encoding="utf-8")
EXP_TEXT = (ROOT / "src" / "airgap.exports").read_text(encoding="utf-8")

EXPECTED_EXPORTS = set(re.findall(r"\bairgap_[a-z0-9_]+(?=;)", MAP_TEXT))
ensure(
    len(EXPECTED_EXPORTS) == 24,
    f"Expected 24 AIRGAP_1.0 exports in src/airgap.map, got {len(EXPECTED_EXPORTS)}",
)
ensure(
    {"_" + s for s in EXPECTED_EXPORTS} == set(EXP_TEXT.split()),
    "src/airgap.map and src/airgap.exports symbol sets differ",
)

LINKER_MARKER_SYMS = {
    "_edata",
    "_end",
    "__bss_start",
    "__bss_start__",
    "__bss_end__",
    "__end__",
    "_bss_end__",
    "__dso_handle",
    "__TMC_END__",
}

WASM_SIMD_RE = re.compile(
    r"\b(?:v128\.|i8x16\.|u8x16\.|i16x8\.|u16x8\.|i32x4\.|u32x4\.|i64x2\.|u64x2\.|f32x4\.|f64x2\.)[a-z0-9_]+\b"
)
WASM_RELAXED_RE = re.compile(
    r"\b(?:i8x16|i16x8|i32x4|i64x2|f32x4|f64x2)\.relaxed_[a-z0-9_]+\b"
)


def pick_tool(llvm_names: list[str], gnu_name: str) -> tuple[str, bool]:
    for name in llvm_names:
        found = shutil.which(name)
        if found:
            return found, True
    found = shutil.which(gnu_name)
    if found:
        return found, False
    raise RuntimeError(f"Required binary inspection tool '{gnu_name}' (or {llvm_names}) not found")


OBJDUMP, IS_LLVM_OBJDUMP = pick_tool(
    ["llvm-objdump-20", "llvm-objdump-19", "llvm-objdump-18", "llvm-objdump"], "objdump"
)
NM, _ = pick_tool(["llvm-nm-20", "llvm-nm-19", "llvm-nm-18", "llvm-nm"], "nm")
READELF, _ = pick_tool(
    ["llvm-readelf-20", "llvm-readelf-19", "llvm-readelf-18", "llvm-readelf"], "readelf"
)


def run_cmd(cmd: list[str]) -> str:
    return subprocess.check_output(cmd, text=True)


def disasm(paths: list[str], is_wasm: bool = False) -> str:
    args = [OBJDUMP, "-d", "-C"]
    if IS_LLVM_OBJDUMP and not is_wasm:
        args.append("--x86-asm-syntax=att")
    return run_cmd([*args, *paths])


def audit_native_build(build_dir: Path, require_shared: bool) -> None:
    ensure(build_dir.is_dir(), f"Build directory not found: {build_dir}")

    # 1. Locate airgap own object files (core + per-ISA kernels)
    core_dir = build_dir / "CMakeFiles" / "airgap_core_obj.dir"
    ensure(core_dir.is_dir(), f"Missing airgap_core_obj.dir in {build_dir}")
    core_objs = sorted(str(p) for p in core_dir.rglob("*.o"))
    ensure(len(core_objs) >= 6, f"Expected >= 6 core .o files, got {len(core_objs)}")

    simd_objs: dict[str, list[str]] = {}
    for kname in ["airgap_k_avx2", "airgap_k_avx512", "airgap_k_neon"]:
        kdir = build_dir / "CMakeFiles" / f"{kname}.dir"
        if kdir.is_dir():
            simd_objs[kname] = sorted(str(p) for p in kdir.rglob("*.o"))

    all_airgap_objs = list(core_objs)
    for v in simd_objs.values():
        all_airgap_objs.extend(v)

    # 2. Audit .su stack frame sizes (<= 12,288 B, zero unbounded frames)
    frames: list[tuple[int, str]] = []
    for obj in all_airgap_objs:
        su = Path(obj).with_suffix(".su")
        ensure(su.is_file(), f"Missing .su stack usage report: {su}")
        for line in su.read_text(encoding="utf-8").splitlines():
            parts = line.rsplit("\t", 2)
            ensure(len(parts) == 3, f"Malformed .su line: {line}")
            fn_name, sz_str, kind = parts
            ensure(kind in {"static", "dynamic,bounded"}, f"Unbounded stack frame in {su}: {line}")
            frames.append((int(sz_str), fn_name))
    ensure(len(frames) > 0, "No .su stack frames parsed")
    max_sz, max_fn = max(frames)
    ensure(
        max_sz <= 12288,
        f"Stack frame exceeds 12,288 B budget: {max_sz} B in {max_fn}",
    )

    # 3. Zero mutable .bss globals & zero weak executable .text COMDATs in airgap TUs
    for obj in all_airgap_objs:
        nm_out = run_cmd([NM, obj])
        for line in nm_out.splitlines():
            toks = line.split()
            if len(toks) >= 2:
                sym_type = toks[-2]
                sym_name = toks[-1]
                if sym_type in {"B", "b"} and sym_name not in LINKER_MARKER_SYMS:
                    if not sym_name.startswith("completed."):
                        raise RuntimeError(f"Mutable .bss symbol '{sym_name}' in {obj}")
                # Forbid weak SIMD COMDAT leaks in SIMD kernel TUs [CAR-15]
                if "airgap_k_" in obj and sym_type in {"W", "w"}:
                    raise RuntimeError(f"Weak .text COMDAT '{sym_name}' leaked in SIMD TU {obj}")

        # Zero C++ exceptions / RTTI symbols
        ensure(
            "__cxa_throw" not in nm_out and "_ZTI" not in nm_out,
            f"Exceptions or RTTI symbol leaked in {obj}",
        )

    # 4. Per-TU SIMD ISA isolation & register spill checks
    core_asm = disasm(core_objs)
    if "airgap_k_avx2" in simd_objs:
        # x86-64 baseline core TUs MUST have zero %ymm / %zmm registers
        ensure("%ymm" not in core_asm, "AVX2 %ymm register leaked into baseline airgap_core_obj!")
        ensure("%zmm" not in core_asm, "AVX-512 %zmm register leaked into baseline airgap_core_obj!")

        avx2_asm = disasm(simd_objs["airgap_k_avx2"])
        ensure("%ymm" in avx2_asm, "Expected %ymm instructions in airgap_k_avx2")
        ensure("%zmm" not in avx2_asm, "AVX-512 %zmm register leaked into airgap_k_avx2!")
        ensure(
            not re.search(r"vmovdqu\s+%ymm\d+,\s*-?\d*\(%r[sb]p\)", avx2_asm),
            "YMM stack spill detected in airgap_k_avx2!",
        )

    if "airgap_k_avx512" in simd_objs:
        avx512_asm = disasm(simd_objs["airgap_k_avx512"])
        ensure("%zmm" in avx512_asm, "Expected %zmm instructions in airgap_k_avx512")
        ensure(
            not re.search(r"vmovdqu(?:16|32|64)\s+%zmm\d+,\s*-?\d*\(%r[sb]p\)", avx512_asm),
            "ZMM stack spill detected in airgap_k_avx512!",
        )

    if "airgap_k_neon" in simd_objs:
        # Baseline ARMv8.0-A NEON: zero SVE (z0..z31), zero SHA3 (eor3/bcax), zero PMULL64 (pmull2?.1q)
        for label, objs in [("core", core_objs), ("neon", simd_objs["airgap_k_neon"])]:
            arm_asm = disasm(objs)
            ensure(
                not re.search(r"\b(?:eor3|bcax|xar|rax1)\b", arm_asm),
                f"ARMv8.2-SHA3 instruction leaked into baseline {label} TU!",
            )
            ensure(
                not re.search(r"\bpmull2?\s+v\d+\.1q\b", arm_asm),
                f"ARMv8-Crypto PMULL64 leaked into baseline {label} TU!",
            )
            ensure(
                not re.search(r"\bz\d+\.[bhsdq]\b", arm_asm),
                f"SVE instruction leaked into baseline {label} TU!",
            )

    # 5. Shared ELF export table & PT_LOAD page alignment audit
    so_files = sorted(build_dir.glob("libairgap.so*"))
    if require_shared:
        ensure(len(so_files) > 0, f"Expected shared libairgap.so in {build_dir}")
    if so_files:
        so_path = str(so_files[0].resolve())
        dyn_nm = run_cmd([NM, "-D", "--defined-only", so_path])
        exported = set()
        for line in dyn_nm.splitlines():
            toks = line.split()
            if len(toks) >= 2 and toks[-2] in {"T", "R", "D", "V", "W"}:
                sym = toks[-1].split("@")[0]
                if sym not in LINKER_MARKER_SYMS and not sym.startswith("_"):
                    exported.add(sym)
        ensure(
            exported == EXPECTED_EXPORTS,
            f"Shared ELF exports mismatch!\n  extra={sorted(exported - EXPECTED_EXPORTS)}\n  missing={sorted(EXPECTED_EXPORTS - exported)}",
        )
        # Verify AIRGAP_1.0 symbol version tag & PT_LOAD alignment >= 16384
        readelf_v = run_cmd([READELF, "--dyn-syms", "-l", so_path])
        ensure("AIRGAP_1.0" in readelf_v, "Missing AIRGAP_1.0 symbol version in libairgap.so")
        aligns = [int(x, 16) for x in re.findall(r"LOAD\s+0x[0-9a-fA-F]+.*?(0x[0-9a-fA-F]+)\s*$", readelf_v, re.M)]
        ensure(aligns and min(aligns) >= 0x4000, f"ELF PT_LOAD align < 16 KiB: {aligns}")

    print(
        f"audit_airgap(native): PASS — {len(all_airgap_objs)} TUs, max_stack={max_sz} B <= 12288 B ({max_fn}), "
        f"exports={len(EXPECTED_EXPORTS)}/24, simd_tus={sorted(simd_objs.keys())}"
    )


def parse_wasm_sections(wasm_bytes: bytes) -> tuple[int, set[str]]:
    ensure(wasm_bytes[:8] == b"\x00asm\x01\x00\x00\x00", "Invalid WebAssembly magic/version")
    pos = 8
    import_count = 0
    func_exports: set[str] = set()

    def read_leb(p: int) -> tuple[int, int]:
        val = 0
        shift = 0
        while True:
            b = wasm_bytes[p]
            p += 1
            val |= (b & 0x7F) << shift
            if (b & 0x80) == 0:
                return val, p
            shift += 7

    while pos < len(wasm_bytes):
        sec_id = wasm_bytes[pos]
        pos += 1
        sec_len, pos = read_leb(pos)
        sec_end = pos + sec_len
        if sec_id == 2:  # Import section
            cnt, p = read_leb(pos)
            import_count += cnt
        elif sec_id == 7:  # Export section
            cnt, p = read_leb(pos)
            for _ in range(cnt):
                nlen, p = read_leb(p)
                name = wasm_bytes[p : p + nlen].decode("utf-8")
                p += nlen
                kind = wasm_bytes[p]
                p += 1
                _, p = read_leb(p)
                if kind == 0:  # function export
                    func_exports.add(name)
        pos = sec_end
    return import_count, func_exports


def audit_wasm_module(wasm_path: Path, obj_dir: Path, expect_simd128: bool) -> None:
    ensure(wasm_path.is_file(), f"Missing WASM module: {wasm_path}")
    raw = wasm_path.read_bytes()
    imports, fn_exports = parse_wasm_sections(raw)
    ensure(imports == 0, f"Freestanding WASM MUST have 0 host imports, got {imports} in {wasm_path}")

    want_exports = EXPECTED_EXPORTS | {"malloc", "free"}
    ensure(
        fn_exports == want_exports,
        f"WASM function exports mismatch in {wasm_path}!\n  extra={sorted(fn_exports - want_exports)}\n  missing={sorted(want_exports - fn_exports)}",
    )

    wasm_asm = disasm([str(wasm_path)], is_wasm=True)
    ensure(
        not WASM_RELAXED_RE.search(wasm_asm),
        f"Banned relaxed-SIMD opcode leaked into {wasm_path}",
    )
    has_simd = bool(WASM_SIMD_RE.search(wasm_asm))
    if expect_simd128:
        ensure(has_simd, f"Expected W3C SIMD128 opcodes in {wasm_path}")
    else:
        ensure(not has_simd, f"Forbidden SIMD128 opcode leaked into scalar module {wasm_path}")

    # Verify baseline airgap wasm .o files have zero SIMD128 leaks
    if obj_dir.is_dir():
        base_objs = [
            str(p)
            for p in sorted(obj_dir.glob("airgap_*.o"))
            if "wasm_simd128" not in p.name
        ]
        if base_objs:
            base_asm = disasm(base_objs, is_wasm=True)
            ensure(
                not WASM_SIMD_RE.search(base_asm),
                f"SIMD128 leaked into baseline airgap WASM object in {obj_dir}",
            )

    print(
        f"audit_airgap(wasm): PASS — {wasm_path.name} ({len(raw)} B = {len(raw)/1024.0:.1f} KiB, "
        f"0 imports, {len(fn_exports)} exports, simd128={has_simd})"
    )


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--build-dir", type=Path, default=None)
    ap.add_argument("--require-shared", action="store_true")
    ap.add_argument("--wasm-module", type=Path, default=None)
    ap.add_argument("--wasm-obj-dir", type=Path, default=Path("."))
    ap.add_argument("--expect-simd128", action="store_true")
    ap.add_argument("--forbid-simd128", action="store_true")
    args = ap.parse_args()

    ensure(args.build_dir is not None or args.wasm_module is not None, "Specify --build-dir or --wasm-module")
    if args.build_dir is not None:
        audit_native_build(args.build_dir, args.require_shared)
    if args.wasm_module is not None:
        ensure(args.expect_simd128 ^ args.forbid_simd128, "Specify --expect-simd128 or --forbid-simd128")
        audit_wasm_module(args.wasm_module, args.wasm_obj_dir, args.expect_simd128)
    return 0


if __name__ == "__main__":
    sys.exit(main())
