#!/usr/bin/env python3
"""Fail-closed AIRGAP_1.0 patent & lookalike exclusion auditor (source, docs, AST tokens & compiled ELFs)."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
import tempfile
import unicodedata
from pathlib import Path
from typing import Any, Dict, FrozenSet, List, Optional, Sequence, Set, Tuple

# Construct denied stems via ASCII codepoints so this script itself contains zero literal denied tokens.
def _w(codes: Sequence[int]) -> str:
    return "".join(chr(c) for c in codes)

TOK_FAM_A1     = _w([103, 114, 97, 110, 100])
TOK_FAM_A2  = _w([111, 114, 98, 103, 114, 97, 110, 100])
TOK_FAM_A3    = _w([115, 103, 114, 97, 110, 100])
TOK_FAM_A4   = _w([115, 111, 103, 114, 97, 110, 100])
TOK_FAM_A5   = _w([103, 114, 97, 110, 100, 97, 98])
TOK_FAM_A6   = _w([103, 114, 97, 110, 100, 109, 111])
TOK_FAM_B1     = _w([112, 111, 108, 97, 114])
TOK_FAM_B2   = _w([98, 105, 112, 111, 108, 97, 114])
TOK_FAM_B3   = _w([112, 111, 108, 97, 114, 105, 122, 97, 116, 105, 111, 110])
TOK_FAM_B4   = _w([112, 111, 108, 97, 114, 105, 115, 97, 116, 105, 111, 110])
TOK_FAM_B5    = _w([97, 114, 105, 107, 97, 110])
TOK_FAM_B6     = _w([99, 97, 115, 99, 108])
TOK_ORD_SIGN_1 = _w([112, 111, 108, 97, 114, 105, 116, 121])
TOK_ORD_SIGN_2 = _w([112, 111, 108, 97, 114, 105, 116, 105, 101, 115])
TOK_FAM_C1       = _w([112, 97, 99])
TOK_FAM_D1   = _w([114, 97, 112, 116, 111, 114, 113])

EXACT_NOISE_TOKENS: Set[str] = {
    TOK_FAM_A1,
    TOK_FAM_A2,
    TOK_FAM_A3,
    TOK_FAM_A4,
    TOK_FAM_A5,
    TOK_FAM_A6,
    TOK_FAM_A1 + "soft",
    TOK_FAM_A1 + "markov",
    "landslide" + TOK_FAM_A1,
    "sr" + TOK_FAM_A1,
}

EXACT_FAM_B_TOKENS: Set[str] = {
    TOK_FAM_B1,
    TOK_FAM_B1 + "s",
    "ca" + TOK_FAM_B1,
    "nr" + TOK_FAM_B1,
    "5gnr" + TOK_FAM_B1,
    TOK_FAM_B5,
    TOK_FAM_B6,
}

FAM_C_NEIGHBORS: Set[str] = {
    "code", "codes", "coder", "codec", "coding",
    "decode", "decoder", "decoding",
    "encode", "encoder", "encoding",
    "list", "conv", "convolutional", "fec", "search", "trellis", "simd",
}

PROSE_FAM_B_DISQUALIFIERS: Set[str] = {
    "code", "codes", "coding", "decoder", "decoders", "decoding",
    "encoder", "encoders", "encoding", "construction", "channel",
    "transform", "adjusted", "convolutional", "5g", "nr", TOK_FAM_B5, "scl", "list",
}

FORBIDDEN_BIDI_CHARS: Set[str] = {
    "\u200b", "\u200c", "\u200d", "\u200e", "\u200f",
    "\u202a", "\u202b", "\u202c", "\u202d", "\u202e",
    "\u2066", "\u2067", "\u2068", "\u2069",
}

ALLOWED_PIN_PREFIXES: Tuple[str, ...] = (
    "AGENTS.md",
    "docs/plans/",
    "docs/papers/",
    "research/",
)

ALLOWED_BINARY_SUFFIXES: Set[str] = {
    ".png", ".jpg", ".jpeg", ".gif", ".pdf", ".bin", ".wasm", ".o", ".a", ".so", ".dylib", ".dll", ".su",
}

WORD_SPAN_RE = re.compile(r"[A-Za-z0-9_\u0080-\uffff]+")
CAMEL_SPLIT_RE = re.compile(r"[A-Z]+(?=[A-Z][a-z])|[A-Z]?[a-z]+|[A-Z]+|[0-9]+")


def fold_token(raw: str) -> str:
    s = raw.replace("\u0131", "i").replace("\u0130", "I")
    nfkd = unicodedata.normalize("NFKD", s)
    stripped = "".join(ch for ch in nfkd if not unicodedata.combining(ch))
    return stripped.lower()


def split_subtokens(word: str) -> List[str]:
    ascii_norm = word.replace("\u0131", "i").replace("\u0130", "I")
    nfkd = unicodedata.normalize("NFKD", ascii_norm)
    clean = "".join(ch for ch in nfkd if not unicodedata.combining(ch))
    out: List[str] = []
    for chunk in clean.split("_"):
        if not chunk:
            continue
        for m in CAMEL_SPLIT_RE.finditer(chunk):
            out.append(m.group(0).lower())
    return out


ALLOWED_ORDINARY_SUBTOKENS: FrozenSet[str] = frozenset({TOK_ORD_SIGN_1, TOK_ORD_SIGN_2})


def compute_policy_digest(disambig: Sequence[str], entries: Sequence[Dict[str, Any]]) -> str:
    bound = {
        "disambiguated_ordinary_subtokens": list(disambig),
        "pinned_mentions": list(entries),
    }
    return hashlib.sha256(json.dumps(bound, sort_keys=True, separators=(",", ":")).encode("utf-8")).hexdigest()


def classify_subtokens(
    subs: Sequence[str],
    *,
    is_prose_outside_code: bool,
    sentence_folded_words: Set[str],
    disambiguated_subtokens: FrozenSet[str] = ALLOWED_ORDINARY_SUBTOKENS,
) -> Optional[str]:
    if not subs:
        return None
    joined = "".join(subs)

    for st in subs:
        if st in EXACT_NOISE_TOKENS:
            return "NOISE_GUESS"
        if TOK_FAM_A2 in st or TOK_FAM_A3 in st or TOK_FAM_A4 in st or TOK_FAM_A5 in st:
            return "NOISE_GUESS"
    if joined in EXACT_NOISE_TOKENS or TOK_FAM_A2 in joined or TOK_FAM_A5 in joined:
        return "NOISE_GUESS"
    for wlen in range(2, min(8, len(subs)) + 1):
        for i in range(0, len(subs) - wlen + 1):
            w = "".join(subs[i : i + wlen])
            if w in EXACT_NOISE_TOKENS or w in (
                _w([103,117,101,115,115,105,110,103,114,97,110,100,111,109,97,100,100,105,116,105,118,101,110,111,105,115,101]),
                _w([103,117,101,115,115,105,110,103,114,97,110,100,111,109,97,100,100,105,116,105,118,101,110,111,105,115,101,100,101,99,111,100,105,110,103]),
                _w([114,97,110,107,101,100,110,111,105,115,101,109,97,115,107]),
                _w([110,111,105,115,101,109,97,115,107,103,117,101,115,115]),
                _w([99,114,99,110,111,105,115,101,103,117,101,115,115]),
            ):
                return "NOISE_GUESS"

    for st in subs:
        if st in EXACT_FAM_B_TOKENS:
            return "CHANNEL_SPLIT"
        if st in (TOK_FAM_B2, TOK_FAM_B3, TOK_FAM_B4):
            if not is_prose_outside_code:
                return "CHANNEL_SPLIT"
            if sentence_folded_words & PROSE_FAM_B_DISQUALIFIERS:
                return "CHANNEL_SPLIT"
            continue
        if st in disambiguated_subtokens:
            continue
        if TOK_FAM_B1 in st:
            return "CHANNEL_SPLIT"
    for wlen in range(2, min(8, len(subs)) + 1):
        for i in range(0, len(subs) - wlen + 1):
            w = "".join(subs[i : i + wlen])
            if w in EXACT_FAM_B_TOKENS or w == (TOK_FAM_B3 + _w([97,100,106,117,115,116,101,100,99,111,110,118,111,108,117,116,105,111,110,97,108])):
                return "CHANNEL_SPLIT"

    if len(subs) == 1 and subs[0] == TOK_FAM_C1:
        return "PRECODED_LIST"
    for idx, st in enumerate(subs):
        if st == TOK_FAM_C1:
            prev_t = subs[idx - 1] if idx > 0 else ""
            next_t = subs[idx + 1] if idx + 1 < len(subs) else ""
            if (
                prev_t in FAM_C_NEIGHBORS
                or next_t in FAM_C_NEIGHBORS
                or prev_t.isdigit()
                or next_t.isdigit()
                or len(subs) >= 2
            ):
                return "PRECODED_LIST"

    for st in subs:
        if st == TOK_FAM_D1 or TOK_FAM_D1 in st:
            return "SEP_EXCLUDED"
        if st in (_w([98,97,115,101,103,114,97,112,104,49]), _w([98,97,115,101,103,114,97,112,104,50]), _w([51,103,112,112,98,103,49]), _w([51,103,112,112,98,103,50])):
            return "SEP_EXCLUDED"
    for wlen in range(2, min(8, len(subs)) + 1):
        for i in range(len(subs) - wlen + 1):
            w = "".join(subs[i : i + wlen])
            if w in (TOK_FAM_D1, _w([98,97,115,101,103,114,97,112,104,49]), _w([98,97,115,101,103,114,97,112,104,50]), _w([110,114,98,103,49]), _w([110,114,98,103,50]), _w([51,103,112,112,98,103,49]), _w([51,103,112,112,98,103,50])):
                return "SEP_EXCLUDED"
            if w in (_w([98,103,49]), _w([98,103,50])):
                if not is_prose_outside_code or (sentence_folded_words & {"ldpc", "3gpp", "nr", "5g"}) or any(t in ("ldpc", "nr", "3gpp") for t in subs):
                    return "SEP_EXCLUDED"

    return None


MULTIWORD_PHRASES: Tuple[Tuple[Tuple[str, ...], str], ...] = (
    ((_w([103,117,101,115,115,105,110,103]), _w([114,97,110,100,111,109]), _w([97,100,100,105,116,105,118,101]), _w([110,111,105,115,101])), "NOISE_GUESS"),
    ((_w([111,114,100,101,114,101,100]), _w([114,101,108,105,97,98,105,108,105,116,121]), _w([98,105,116,115]), _w([110,111,105,115,101])), "NOISE_GUESS"),
    ((_w([114,97,110,107,101,100]), _w([97,100,100,105,116,105,118,101]), _w([110,111,105,115,101]), _w([109,97,115,107])), "NOISE_GUESS"),
    ((_w([114,97,110,107,101,100]), _w([110,111,105,115,101]), _w([109,97,115,107])), "NOISE_GUESS"),
    ((TOK_FAM_B3, _w([97,100,106,117,115,116,101,100]), _w([99,111,110,118,111,108,117,116,105,111,110,97,108])), "PRECODED_LIST"),
    ((TOK_FAM_B4, _w([97,100,106,117,115,116,101,100]), _w([99,111,110,118,111,108,117,116,105,111,110,97,108])), "PRECODED_LIST"),
    (("p", "a", "c"), "PRECODED_LIST"),
)


class Finding:
    def __init__(
        self,
        rel_path: str,
        line_no: int,
        col_byte: int,
        byte_len: int,
        matched_text: str,
        family: str,
        line_sha256: str,
    ) -> None:
        self.rel_path = rel_path
        self.line_no = line_no
        self.col_byte = col_byte
        self.byte_len = byte_len
        self.matched_text = matched_text
        self.family = family
        self.line_sha256 = line_sha256

    def key(self) -> Tuple[str, int, int, int, str]:
        return (self.rel_path, self.line_no, self.col_byte, self.byte_len, self.family)


def scan_text_content(
    rel_path: str,
    text: str,
    disambiguated_subtokens: FrozenSet[str] = ALLOWED_ORDINARY_SUBTOKENS,
) -> Tuple[List[Finding], List[str]]:
    findings: List[Finding] = []
    errors: List[str] = []

    for idx_ch, ch in enumerate(text):
        if ch in FORBIDDEN_BIDI_CHARS or (ch == "\ufeff" and idx_ch > 0):
            errors.append(f"{rel_path}: forbidden invisible/bidi character U+{ord(ch):04X} at char {idx_ch}")
            break

    is_markdown = rel_path.endswith(".md")
    is_c_family = rel_path.endswith((".c", ".h", ".cpp", ".hpp", ".cc", ".cxx", ".inl", ".inc"))

    if is_c_family:
        joined_src = re.sub(r"\\\r?\n", "", text)
        joined_src = re.sub(r"\s*##\s*", "", joined_src)
        joined_src = re.sub(r'"\s+"', "", joined_src)
        if joined_src != text:
            for m in WORD_SPAN_RE.finditer(joined_src):
                fam = classify_subtokens(
                    split_subtokens(m.group(0)),
                    is_prose_outside_code=False,
                    sentence_folded_words=set(),
                    disambiguated_subtokens=disambiguated_subtokens,
                )
                if fam is not None:
                    raw_hit = any(
                        classify_subtokens(split_subtokens(rm.group(0)), is_prose_outside_code=False, sentence_folded_words=set(), disambiguated_subtokens=disambiguated_subtokens) is not None
                        for rm in WORD_SPAN_RE.finditer(text)
                    )
                    if not raw_hit:
                        lh = hashlib.sha256(joined_src.encode("utf-8")).hexdigest()
                        findings.append(Finding(rel_path, 1, 0, len(m.group(0).encode("utf-8")), m.group(0), fam, lh))
                        break

    in_fence = False
    fence_ticks = 0
    lines = text.splitlines()

    for line_idx, line in enumerate(lines, start=1):
        line_bytes = line.encode("utf-8")
        line_sha = hashlib.sha256(line_bytes).hexdigest()

        if is_markdown:
            stripped = line.lstrip()
            m_fence = re.match(r"^(`{3,}|~{3,})", stripped)
            if m_fence:
                ticks = len(m_fence.group(1))
                if not in_fence:
                    in_fence = True
                    fence_ticks = ticks
                elif ticks >= fence_ticks:
                    in_fence = False
                    fence_ticks = 0

        code_char_mask = [not is_markdown or in_fence] * len(line)
        if is_markdown and not in_fence:
            i = 0
            n = len(line)
            while i < n:
                if line[i] == "`":
                    j = i
                    while j < n and line[j] == "`":
                        j += 1
                    tick_len = j - i
                    close = line.find("`" * tick_len, j)
                    if close != -1:
                        for k in range(i, close + tick_len):
                            code_char_mask[k] = True
                        i = close + tick_len
                        continue
                i += 1

        line_words_folded = {fold_token(m.group(0)) for m in WORD_SPAN_RE.finditer(line)}

        word_spans: List[Tuple[int, int, str, List[str], bool]] = []
        for m in WORD_SPAN_RE.finditer(line):
            cs, ce = m.start(), m.end()
            w_str = m.group(0)
            in_code = any(code_char_mask[k] for k in range(cs, ce)) if len(code_char_mask) >= ce else True
            subs = split_subtokens(w_str)
            word_spans.append((cs, ce, w_str, subs, in_code))

            fam = classify_subtokens(
                subs,
                is_prose_outside_code=(is_markdown and not in_code),
                sentence_folded_words=line_words_folded,
                disambiguated_subtokens=disambiguated_subtokens,
            )
            if fam is not None:
                b_start = len(line[:cs].encode("utf-8"))
                b_len = len(w_str.encode("utf-8"))
                findings.append(Finding(rel_path, line_idx, b_start, b_len, w_str, fam, line_sha))

        flat_tokens: List[Tuple[str, int, int]] = []
        for cs, ce, _, subs, _ in word_spans:
            for st in subs:
                flat_tokens.append((st, cs, ce))

        for i in range(len(flat_tokens)):
            for phrase, fam in MULTIWORD_PHRASES:
                plen = len(phrase)
                if i + plen <= len(flat_tokens):
                    window = tuple(flat_tokens[i + k][0] for k in range(plen))
                    if window == phrase:
                        c0 = flat_tokens[i][1]
                        c1 = flat_tokens[i + plen - 1][2]
                        between = line[c0:c1]
                        if phrase == ("p", "a", "c") and not re.fullmatch(r"[Pp][-.][Aa][-.][Cc]", between):
                            continue
                        b_start = len(line[:c0].encode("utf-8"))
                        b_len = len(between.encode("utf-8"))
                        rec = Finding(rel_path, line_idx, b_start, b_len, between, fam, line_sha)
                        if all(not (f.line_no == line_idx and f.col_byte <= b_start and f.col_byte + f.byte_len >= b_start + b_len) for f in findings):
                            findings.append(rec)

    return findings, errors


MACHO64_LE = b"\xcf\xfa\xed\xfe"
ANY_MACHO_MAGICS = (
    b"\xcf\xfa\xed\xfe",
    b"\xfe\xed\xfa\xcf",
    b"\xce\xfa\xed\xfe",
    b"\xfe\xed\xfa\xce",
    b"\xca\xfe\xba\xbe",
    b"\xbe\xba\xfe\xca",
    b"\xca\xfe\xba\xbf",
    b"\xbf\xba\xfe\xca",
)


def scan_elf_artifact(
    elf_path: Path,
    disambiguated_subtokens: FrozenSet[str] = ALLOWED_ORDINARY_SUBTOKENS,
) -> List[str]:
    errors: List[str] = []
    if not elf_path.is_file():
        return [f"{elf_path}: missing ELF artifact"]

    nm_bin = shutil.which("nm") or shutil.which("llvm-nm-20") or shutil.which("llvm-nm")
    readelf_bin = shutil.which("readelf")
    raw_head = elf_path.read_bytes()[:8]
    is_archive = (raw_head == b"!<arch>\n")
    is_elf = (raw_head[:4] == b"\x7fELF")
    is_macho = raw_head[:4] == MACHO64_LE
    if raw_head[:4] in ANY_MACHO_MAGICS and not is_macho:
        return [f"{elf_path}: unsupported universal/fat or non-arm64-LE Mach-O binary ({raw_head[:4].hex()})"]
    if not is_archive and not is_elf and not is_macho:
        return [f"{elf_path}: unrecognized binary artifact magic"]
    if is_macho or is_archive:
        # GNU nm can silently skip Mach-O archive members on ELF hosts.
        nm_bin = shutil.which("llvm-nm") or shutil.which("llvm-nm-18") or nm_bin
    if not nm_bin or (is_elf and not readelf_bin):
        return ["missing nm or readelf required for --require-elf audit"]

    commands = [[nm_bin, "-a"], [nm_bin, "-a", "-C"]]
    if is_elf:
        commands.extend([[nm_bin, "-D"], [nm_bin, "-D", "-C"]])
    if is_macho or is_archive:
        strings_bin = shutil.which("strings")
        if not strings_bin:
            return [f"{elf_path}: missing strings for binary audit"]
        commands.append([strings_bin, "-a"])
    for cmd in commands:
        proc = subprocess.run([*cmd, str(elf_path)], capture_output=True, text=True, encoding="utf-8", errors="replace")
        if proc.returncode != 0:
            if "-D" in cmd:
                continue
            return [f"{elf_path}: {cmd} failed: {proc.stderr.strip()}"]
        for ln in proc.stdout.splitlines():
            for m in WORD_SPAN_RE.finditer(ln):
                fam = classify_subtokens(
                    split_subtokens(m.group(0)),
                    is_prose_outside_code=False,
                    sentence_folded_words=set(),
                    disambiguated_subtokens=disambiguated_subtokens,
                )
                if fam is not None:
                    errors.append(f"{elf_path.name}: forbidden {fam} symbol/token '{m.group(0)}' in {Path(cmd[0]).name} output: {ln.strip()}")
                    if len(errors) >= 10:
                        return errors

    if is_elf:
        sec_out = subprocess.run([readelf_bin, "-SW", str(elf_path)], capture_output=True, text=True, encoding="utf-8", errors="replace")
        if sec_out.returncode != 0 or not sec_out.stdout.strip():
            return [f"{elf_path}: readelf -SW failed"]
        target_secs: List[str] = []
        for sln in sec_out.stdout.splitlines():
            sm = re.search(r"\[\s*\d+\]\s+(\S+)\s+(PROGBITS|NOTE)\b", sln)
            if not sm:
                continue
            sname = sm.group(1)
            if sname.startswith((".rodata", ".data", ".comment", ".sdata", ".lrodata")):
                if sname not in target_secs:
                    target_secs.append(sname)
        if target_secs:
            p_cmd: List[str] = [readelf_bin]
            for sname in target_secs:
                p_cmd.extend(["-p", sname])
            p_cmd.append(str(elf_path))
            p_out = subprocess.run(p_cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
            if p_out.returncode != 0:
                return [f"{elf_path}: readelf -p failed ({p_out.returncode}): {p_out.stderr.strip()}"]
            cur_sec = target_secs[0]
            for ln in p_out.stdout.splitlines():
                hdr_m = re.match(r"String dump of section '([^']+)'", ln.strip())
                if hdr_m:
                    cur_sec = hdr_m.group(1)
                    continue
                for m in WORD_SPAN_RE.finditer(ln):
                    fam = classify_subtokens(
                        split_subtokens(m.group(0)),
                        is_prose_outside_code=False,
                        sentence_folded_words=set(),
                        disambiguated_subtokens=disambiguated_subtokens,
                    )
                    if fam is not None:
                        errors.append(f"{elf_path.name}({cur_sec}): forbidden {fam} string '{m.group(0)}'")
                        if len(errors) >= 10:
                            return errors

    return errors


def load_and_verify_policy(
    policy_path: Path,
) -> Tuple[Dict[Tuple[str, int, int, int, str], Dict[str, Any]], FrozenSet[str], List[str]]:
    if not policy_path.is_file():
        return {}, frozenset(), [f"Missing required patent policy manifest {policy_path}"]
    try:
        data = json.loads(policy_path.read_text(encoding="utf-8"))
    except Exception as exc:
        return {}, frozenset(), [f"{policy_path}: invalid JSON: {exc}"]

    if (
        not isinstance(data, dict)
        or data.get("version") != 1
        or not isinstance(data.get("pinned_mentions"), list)
        or not isinstance(data.get("disambiguated_ordinary_subtokens"), list)
    ):
        return {}, frozenset(), [f"{policy_path}: malformed top-level schema"]

    disambig_raw = data["disambiguated_ordinary_subtokens"]
    if (
        not all(isinstance(x, str) for x in disambig_raw)
        or len(disambig_raw) != len(set(disambig_raw))
    ):
        return {}, frozenset(), [f"{policy_path}: invalid or duplicate disambiguated_ordinary_subtokens"]
    unapproved_ord = sorted(set(disambig_raw) - set(ALLOWED_ORDINARY_SUBTOKENS))
    if unapproved_ord:
        return {}, frozenset(), [
            f"{policy_path}: unapproved disambiguated_ordinary_subtokens {unapproved_ord}"
        ]

    entries = data["pinned_mentions"]
    expected_digest = compute_policy_digest(disambig_raw, entries)
    if data.get("entries_sha256") != expected_digest:
        return {}, frozenset(), [f"{policy_path}: entries_sha256 mismatch (tampered or unapproved policy edit)"]

    pin_map: Dict[Tuple[str, int, int, int, str], Dict[str, Any]] = {}
    errors: List[str] = []
    for idx, ent in enumerate(entries):
        if not isinstance(ent, dict):
            errors.append(f"{policy_path}[{idx}]: entry is not an object")
            continue
        rel = str(ent.get("path", ""))
        if not any(rel == pfx or (pfx.endswith("/") and rel.startswith(pfx)) for pfx in ALLOWED_PIN_PREFIXES):
            errors.append(f"{policy_path}[{idx}]: forbidden pin path '{rel}' (pins prohibited outside AGENTS.md, docs/plans/, docs/papers/, research/)")
            continue
        key = (
            rel,
            int(ent.get("line", -1)),
            int(ent.get("col_byte", -1)),
            int(ent.get("byte_length", -1)),
            str(ent.get("family", "")),
        )
        if key in pin_map:
            errors.append(f"{policy_path}[{idx}]: duplicate pin {key}")
            continue
        pin_map[key] = ent

    return pin_map, frozenset(disambig_raw), errors


def audit_tree(
    source_dir: Path,
    build_dir: Optional[Path],
    require_elf: bool,
    extra_elfs: Sequence[Path],
) -> Tuple[int, int, List[str]]:
    source_dir = source_dir.resolve()
    policy_path = source_dir / "scripts" / "patent_policy.json"
    pin_map, disambig_set, pol_errs = load_and_verify_policy(policy_path)
    errors: List[str] = list(pol_errs)
    if errors:
        return 0, 0, errors

    consumed_pins: Set[Tuple[str, int, int, int, str]] = set()
    scanned_files = 0

    for p in sorted(source_dir.rglob("*")):
        if p.is_symlink():
            target = p.resolve()
            if not target.is_relative_to(source_dir):
                errors.append(f"Symlink escapes repository root: {p} -> {target}")
                continue
        if not p.is_file():
            continue
        rel_parts = p.relative_to(source_dir).parts
        if ".git" in rel_parts or "__pycache__" in rel_parts:
            continue
        if any(part == "build" or part.startswith("build-") or part == ".lake" for part in rel_parts):
            continue
        rel_str = "/".join(rel_parts)
        if rel_str == "scripts/patent_policy.json":
            continue

        if p.suffix.lower() in ALLOWED_BINARY_SUFFIXES:
            continue

        raw = p.read_bytes()
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError:
            errors.append(f"{rel_str}: non-UTF-8 or unapproved binary blob")
            continue

        scanned_files += 1
        fnds, f_errs = scan_text_content(rel_str, text, disambig_set)
        errors.extend(f_errs)

        for fn in fnds:
            k = fn.key()
            pin = pin_map.get(k)
            if pin is None:
                errors.append(
                    f"UNPINNED PATENT-EXCLUSION HIT: {fn.rel_path}:{fn.line_no}:{fn.col_byte} "
                    f"[{fn.family}] token='{fn.matched_text}'"
                )
                continue
            if pin.get("matched_text") != fn.matched_text or pin.get("line_sha256") != fn.line_sha256:
                errors.append(
                    f"STALE/SHIFTED PIN: {fn.rel_path}:{fn.line_no}:{fn.col_byte} "
                    f"matched='{fn.matched_text}' sha={fn.line_sha256[:16]} != pinned"
                )
                continue
            consumed_pins.add(k)

    unused = sorted(set(pin_map.keys()) - consumed_pins)
    for uk in unused:
        errors.append(f"UNUSED/STALE PATENT POLICY PIN: {uk[0]}:{uk[1]}:{uk[2]} [{uk[4]}]")

    elf_targets: List[Path] = []
    if build_dir is not None:
        b_res = build_dir.resolve()
        if b_res.is_dir():
            for cand in sorted(b_res.rglob("*")):
                if not cand.is_file():
                    continue
                if cand.suffix in (".o", ".a", ".so", ".dylib") or ".so." in cand.name:
                    if "CompilerIdC" in cand.parts or "CompilerIdCXX" in cand.parts:
                        continue
                    elf_targets.append(cand.resolve())
                elif cand.name.startswith(("test_", "airgap", "bobcat", "bench_")) and (cand.stat().st_mode & 0o111):
                    if cand.read_bytes()[:4] in (b"\x7fELF", *ANY_MACHO_MAGICS):
                        elf_targets.append(cand)
    for xelf in extra_elfs:
        elf_targets.append(xelf.resolve())

    if require_elf and not elf_targets:
        return scanned_files, 0, ["--require-elf specified, but 0 compiled ELF/archive artifacts were found"]

    seen_elf: Set[Path] = set()
    audited_elfs = 0
    for ep in elf_targets:
        if ep in seen_elf:
            continue
        seen_elf.add(ep)
        audited_elfs += 1
        errors.extend(scan_elf_artifact(ep, disambig_set))

    return scanned_files, audited_elfs, errors


def run_selftest() -> None:
    failures: List[str] = []

    def expect(cond: bool, msg: str) -> None:
        if not cond:
            failures.append(msg)

    neg_code_samples = [
        ("src/bad1.cpp", f"int {TOK_FAM_A2}_decode(void);"),
        ("src/bad2.cpp", f"struct S_{TOK_FAM_A1.upper()}_State {{}};"),
        ("src/bad3.cpp", "void Ar\u0131kanTransform() {}"),
        ("src/bad4.cpp", f"enum {{ MODE_{TOK_FAM_B6.upper()} = 1 }};"),
        ("src/bad5.cpp", f"int pack_{TOK_FAM_C1}_decode(int x);"),
        ("src/bad6.cpp", f"int {TOK_FAM_C1.upper()}128_step();"),
        ("src/bad7.cpp", f"int {TOK_FAM_B1.capitalize()}Code128();"),
        ("src/bad8.cpp", f"int {TOK_FAM_B2}_metric;"),
        ("src/bad9.cpp", f"int {TOK_FAM_D1}_peel();"),
        ("src/bad10.cpp", _w([105,110,116,32,110,114,95,98,103,49,95,108,100,112,99,95,116,97,98,108,101,91,52,93,59])),
        ("src/bad11.cpp", f"#define BAD(a,b) a ## b\nint BAD(orb, {TOK_FAM_A1}) = 0;"),
        ("src/bad12.cpp", f"const char *s = \"{TOK_FAM_B1[:2]}\" \"{TOK_FAM_B1[2:]}\";"),
        ("src/bad14.cpp", f"int {TOK_FAM_B1}_{TOK_ORD_SIGN_1}_fn();"),
        ("src/bad13.cpp", f"int po\\\n{TOK_FAM_B1[2:]}_fn();"),
        ("docs/bad_md.md", f"We implement {TOK_FAM_B2} {TOK_FAM_B1} channel code decoding."),
        ("docs/bad_hyph.md", f"Using {TOK_FAM_C1[0].upper()}-{TOK_FAM_C1[1].upper()}-{TOK_FAM_C1[2].upper()} list decoding."),
    ]
    for path_s, sample in neg_code_samples:
        fnds, errs = scan_text_content(path_s, sample)
        expect(bool(fnds) or bool(errs), f"Failed to reject negative sample {path_s}: {sample!r}")

    _, bidi_errs = scan_text_content("src/bidi.cpp", "int x\u200b = 0;")
    expect(bool(bidi_errs), "Failed to reject zero-width U+200B character")

    pos_samples = [
        ("src/good.cpp", "size_t packed_bit_bytes(size_t workspace_capacity, size_t packet_spaces) { return 0; }"),
        ("src/sign.cpp", f"uint8_t {TOK_ORD_SIGN_1}_flipped = 0u;"),
        ("docs/good.md", f"For coherent PPM normalize the difference to a unit {TOK_FAM_B2} variable on vertical {TOK_FAM_B3} antennas."),
    ]
    for path_s, sample in pos_samples:
        fnds, errs = scan_text_content(path_s, sample)
        expect(not fnds and not errs, f"False positive on benign sample {path_s}: {fnds} {errs}")

    with tempfile.TemporaryDirectory(prefix="bobcat-patent-st-") as td:
        troot = Path(td)
        (troot / "scripts").mkdir()
        (troot / "src").mkdir()
        ban_line = f"HARD BAN: No {TOK_FAM_A2.upper()} allowed."
        (troot / "AGENTS.md").write_text(ban_line + "\n", encoding="utf-8")
        line_sha = hashlib.sha256(ban_line.encode("utf-8")).hexdigest()
        col_b = len("HARD BAN: No ".encode("utf-8"))
        tok_s = TOK_FAM_A2.upper()
        entries = [{
            "byte_length": len(tok_s.encode("utf-8")),
            "col_byte": col_b,
            "family": "NOISE_GUESS",
            "line": 1,
            "line_sha256": line_sha,
            "matched_text": tok_s,
            "path": "AGENTS.md",
            "rationale": "Governance exclusion statement",
        }]
        ord_list = [TOK_ORD_SIGN_1, TOK_ORD_SIGN_2]
        pol = {
            "version": 1,
            "disambiguated_ordinary_subtokens": ord_list,
            "entries_sha256": compute_policy_digest(ord_list, entries),
            "pinned_mentions": entries,
        }
        (troot / "scripts/patent_policy.json").write_text(json.dumps(pol), encoding="utf-8")

        _, _, ok_errs = audit_tree(troot, None, False, [])
        expect(not ok_errs, f"Intact pinned AGENTS.md failed: {ok_errs}")

        (troot / "AGENTS.md").write_text(" " + ban_line + "\n", encoding="utf-8")
        _, _, shift_errs = audit_tree(troot, None, False, [])
        expect(bool(shift_errs), "Shifted pinned passage did NOT fail closed!")
        (troot / "AGENTS.md").write_text(ban_line + "\n", encoding="utf-8")

        bad_entries = list(entries) + [{
            "byte_length": 5, "col_byte": 4, "family": "NOISE_GUESS",
            "line": 1, "line_sha256": "0" * 64, "matched_text": TOK_FAM_A1,
            "path": "src/illegal.cpp", "rationale": "forbidden",
        }]
        bad_pol = {
            "version": 1,
            "disambiguated_ordinary_subtokens": ord_list,
            "entries_sha256": compute_policy_digest(ord_list, bad_entries),
            "pinned_mentions": bad_entries,
        }
        (troot / "scripts/patent_policy.json").write_text(json.dumps(bad_pol), encoding="utf-8")
        _, _, src_pin_errs = audit_tree(troot, None, False, [])
        expect(bool(src_pin_errs), "Pinning src/ path was NOT rejected!")

        # Tampering with disambiguated_ordinary_subtokens without digest update must fail closed
        tamper_ord = dict(pol)
        tamper_ord["disambiguated_ordinary_subtokens"] = [TOK_ORD_SIGN_1]
        (troot / "scripts/patent_policy.json").write_text(json.dumps(tamper_ord), encoding="utf-8")
        _, _, tamper_ord_errs = audit_tree(troot, None, False, [])
        expect(bool(tamper_ord_errs), "Tampered disambiguated_ordinary_subtokens did NOT fail digest check!")

        # Adding an unapproved token to disambiguated_ordinary_subtokens (even with valid digest) must fail closed
        rogue_ord = [TOK_ORD_SIGN_1, TOK_FAM_B1]
        rogue_pol = {
            "version": 1,
            "disambiguated_ordinary_subtokens": rogue_ord,
            "entries_sha256": compute_policy_digest(rogue_ord, entries),
            "pinned_mentions": entries,
        }
        (troot / "scripts/patent_policy.json").write_text(json.dumps(rogue_pol), encoding="utf-8")
        _, _, rogue_errs = audit_tree(troot, None, False, [])
        expect(bool(rogue_errs), "Unapproved token in disambiguated_ordinary_subtokens was NOT rejected!")

        # Removing TOK_ORD_SIGN_1 from disambiguated_ordinary_subtokens must actively flag TOK_ORD_SIGN_1 in source!
        (troot / "src/sign_use.cpp").write_text(f"int {TOK_ORD_SIGN_1}_flag = 0;\n", encoding="utf-8")
        empty_ord_pol = {
            "version": 1,
            "disambiguated_ordinary_subtokens": [],
            "entries_sha256": compute_policy_digest([], entries),
            "pinned_mentions": entries,
        }
        (troot / "scripts/patent_policy.json").write_text(json.dumps(empty_ord_pol), encoding="utf-8")
        _, _, active_ord_errs = audit_tree(troot, None, False, [])
        expect(any("CHANNEL_SPLIT" in e for e in active_ord_errs),
               "Policy disambiguated_ordinary_subtokens removal did NOT change scanner behavior!")
        (troot / "src/sign_use.cpp").unlink()
        (troot / "scripts/patent_policy.json").write_text(json.dumps(pol), encoding="utf-8")

        cxx = shutil.which("g++") or shutil.which("clang++")
        if cxx:
            bad_cpp = troot / "bad_elf.cpp"
            bad_obj = troot / "bad_elf.o"
            bad_cpp.write_text(
                f"template<int N> __attribute__((noinline)) static int helper_{TOK_FAM_A2}() {{ asm volatile(\"\"); return N; }}\n"
                f"int entry() {{ return helper_{TOK_FAM_A2}<4>(); }}\n",
                encoding="utf-8",
            )
            subprocess.run([cxx, "-O2", "-c", str(bad_cpp), "-o", str(bad_obj)], check=True)
            elf_errs = scan_elf_artifact(bad_obj)
            expect(any("forbidden" in err for err in elf_errs), "Denied template symbol was not detected!")

        # Exercise Mach-O symbols and literal data on Linux too, when
        # the local Clang and LLVM tools support the cross target.
        clang = shutil.which("clang++")
        if clang and (shutil.which("llvm-nm") or shutil.which("llvm-nm-18") or sys.platform == "darwin"):
            for source in (f"int helper_{TOK_FAM_A2}() {{ return 1; }}",
                           f'const char *message = "{TOK_FAM_A2}";'):
                obj = troot / "bad_macho.o"
                subprocess.run([clang, "--target=arm64-apple-macos11", "-x", "c++",
                                "-c", "-", "-o", str(obj)], input=source, text=True, check=True)
                expect(any("forbidden" in e for e in scan_elf_artifact(obj)),
                       "Mach-O denied symbol or string missed")

        # P2-01: 64-bit universal Mach-O executables (CAFEBABF & BFBAFECA) in build_dir must be discovered & rejected
        fat_bdir = troot / "fat64_build"
        fat_bdir.mkdir(parents=True, exist_ok=True)
        for tag, mag in (("be", b"\xca\xfe\xba\xbf"), ("le", b"\xbf\xba\xfe\xca")):
            expect(mag in ANY_MACHO_MAGICS, f"64-bit fat Mach-O magic {mag.hex()} missing from ANY_MACHO_MAGICS")
            fp = fat_bdir / f"test_fat64_{tag}"
            fp.write_bytes(mag + (b"\x00" * 28))
            fp.chmod(0o755)
        clean_src = troot / "fat64_src"
        (clean_src / "scripts").mkdir(parents=True, exist_ok=True)
        (clean_src / "scripts" / "patent_policy.json").write_text(
            json.dumps({
                "version": 1,
                "disambiguated_ordinary_subtokens": [TOK_ORD_SIGN_1, TOK_ORD_SIGN_2],
                "entries_sha256": compute_policy_digest([TOK_ORD_SIGN_1, TOK_ORD_SIGN_2], []),
                "pinned_mentions": [],
            }),
            encoding="utf-8",
        )
        _, n_fat_elfs, fat_audit_errs = audit_tree(clean_src, fat_bdir, True, [])
        expect(n_fat_elfs == 2, f"Expected 2 fat64 executables discovered in build_dir, got {n_fat_elfs}")
        expect(
            sum(1 for e in fat_audit_errs if "unsupported universal/fat" in e) == 2,
            f"Expected both CAFEBABF and BFBAFECA fat64 binaries rejected fail-closed, got {fat_audit_errs}",
        )

    if failures:
        raise RuntimeError("verify_patent_clean.py self-test failed:\n  - " + "\n  - ".join(failures))


def main(argv: Optional[Sequence[str]] = None) -> int:
    try:
        run_selftest()
    except Exception as exc:
        print(f"SELF-TEST FAILURE: {exc}", file=sys.stderr)
        return 1

    ap = argparse.ArgumentParser(description="Fail-closed AIRGAP_1.0 patent & lookalike exclusion scanner.")
    ap.add_argument("--source-dir", type=Path, default=Path(__file__).resolve().parent.parent)
    ap.add_argument("--build-dir", type=Path, default=None)
    ap.add_argument("--require-elf", action="store_true")
    ap.add_argument("--elf", action="append", type=Path, default=[])
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--selftest-only", action="store_true")
    args = ap.parse_args(argv)

    if args.selftest_only or (args.self_test and args.build_dir is None and not args.require_elf and not args.elf):
        print("PASS: verify_patent_clean.py self-tests (lexical, Unicode/NFKD, macro-paste, pin-tamper & binary checks) passed.")
        return 0

    if not args.source_dir.is_dir():
        print(f"ERROR: invalid --source-dir {args.source_dir}", file=sys.stderr)
        return 2
    if args.require_elf and args.build_dir is None and not args.elf:
        print("ERROR: --require-elf requires --build-dir or --elf", file=sys.stderr)
        return 2

    n_files, n_elfs, errs = audit_tree(args.source_dir, args.build_dir, args.require_elf, args.elf)
    if errs:
        if any(e.startswith("--require-elf") or "missing nm or readelf" in e for e in errs):
            for e in errs:
                print(f"ERROR: {e}", file=sys.stderr)
            return 2
        for e in errs:
            print(f"VIOLATION: {e}", file=sys.stderr)
        return 1

    print(
        f"PASS: verify_patent_clean.py verified {n_files} source/doc file(s) and {n_elfs} ELF/Mach-O/archive artifact(s) "
        f"(0 unpinned patent/lookalike tokens, 0 binary symbol/string leaks)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
