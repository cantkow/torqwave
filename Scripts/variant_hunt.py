#!/usr/bin/env python3
"""Torqwave automated variant-hunting static security scanner.

Catches entire vulnerability classes across Source/ and TorqCore/ so fixing a
single bug eliminates every sibling variant automatically:
  1. UNSIGNED_SUB_UNDERFLOW: `a > LIMIT - b` without prior `b > LIMIT` guard.
  2. UNSIGNED_U32_ADD_WRAP: `<const>u? + <uint32_var>` in bounds checks, reserves,
     or pointer advances that wraps modulo 2^32 on 64-bit platforms.
  3. UNCONTAINED_IMPORTER_CHILD_PATH: `getChildFile(...)` in `*Import*.cpp`
     without explicit containment guard (`isAChildOf`, `isSafeRelativeArchivePath`,
     `isSafeZipRelativePath`, or `resolveContainedChild`).
  4. FORBIDDEN_UNSAFE_C_API: raw `strcpy`, `strcat`, `sprintf`, `vsprintf`, `gets`.
  5. UNSAFE_SHELL_EXEC: raw `std::system(` / `popen(`.
  6. HARDCODED_SECRET: static PATs, API keys, or private key PEM headers.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Patterns
RE_UNSIGNED_SUB = re.compile(
    r"\bif\s*\((?P<cond>[^;{}]*?[><]=?\s*[A-Za-z0-9_:]*max[A-Za-z0-9_]*\s*-\s*(?P<rhs>[A-Za-z0-9_.\->]+))",
    re.I,
)
RE_CHILD_FILE = re.compile(r"\.getChildFile\s*\((?P<arg>[^)]*)\)")
RE_FORBIDDEN_C = re.compile(r"\b(strcpy|strcat|sprintf|vsprintf|gets)\s*\(")
RE_SHELL_EXEC = re.compile(r"\b(std::system|popen)\s*\(")
RE_SECRET = re.compile(
    r"(ghp_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|AKIA[0-9A-Z]{16}|-----BEGIN (RSA |EC |OPENSSH )?PRIVATE KEY-----)"
)

CONTAINMENT_MARKERS = (
    "isAChildOf",
    "isSafeRelativeArchivePath",
    "isSafeZipRelativePath",
    "resolveContainedChild",
    "getFileName()",
    "getFileNameWithoutExtension()",
)

# Pure constant literal argument inside getChildFile("...") is safe
RE_LITERAL_ONLY = re.compile(r'^\s*"[^"\\]*"\s*$')
RE_CONST_POPEN = re.compile(r'\bpopen\s*\(\s*"[^"]*"')
RE_U32_DECL = re.compile(r"\buint32_t\s+([A-Za-z_]\w*)")
RE_LIT_ADD_VAR = re.compile(r"\b(\d+u?)\s*\+\s*([A-Za-z_]\w*)\b")


def scan_file(path: Path, rel: str) -> list[dict]:
    findings: list[dict] = []
    text = path.read_text(encoding="utf-8", errors="replace")
    lines = text.splitlines()
    is_importer = "Import" in path.name and path.suffix in (".cpp", ".h", ".hpp")
    u32_vars = set(RE_U32_DECL.findall(text))

    for idx, line in enumerate(lines):
        stripped = line.strip()
        if stripped.startswith("//") or stripped.startswith("*"):
            continue
        lineno = idx + 1

        # Rule 1: Unsigned subtraction underflow in max* bounds check
        m_sub = RE_UNSIGNED_SUB.search(line)
        if m_sub:
            rhs = m_sub.group("rhs").strip()
            # Ignore subtraction of small compile-time numeric constants (e.g. maxSlices - 1)
            if not rhs.isdigit():
                window = "\n".join(lines[max(0, idx - 2) : idx + 1])
                safe_guard = re.search(rf"\b{re.escape(rhs)}\s*>\s*[A-Za-z0-9_:]*max", window, re.I)
                if not safe_guard:
                    findings.append({
                        "rule": "UNSIGNED_SUB_UNDERFLOW",
                        "severity": "high",
                        "file": rel,
                        "line": lineno,
                        "snippet": stripped[:140],
                        "fix": f"Guard `{rhs} > limit || ...` before subtracting `{rhs}` from unsigned limit.",
                    })

        # Rule 1b: 32-bit unsigned literal + uint32_t wraparound in bounds checks / reserves / advances
        if u32_vars and any(tok in line for tok in ("size()", "reserve (", "reserve(", "+=")):
            for m_u32 in RE_LIT_ADD_VAR.finditer(line):
                lit_s, var = m_u32.group(1), m_u32.group(2)
                if var not in u32_vars or "ul" in lit_s.lower():
                    continue
                if var in ("i", "j", "k", "x", "y"):
                    continue
                prefix = line[: m_u32.start()]
                if re.search(r"(?:size_t|uint64_t|int64_t|ptrdiff_t|data\(\)\s*\+|begin\(\)\s*\+|pos\s*\+)\s*$", prefix):
                    continue
                # Check that the variable is actually uint32_t in local context (not a shadowed size_t)
                local_ctx = "\n".join(lines[max(0, idx - 25) : idx + 1])
                if not re.search(rf"\buint32_t\s+{re.escape(var)}\b", local_ctx):
                    continue
                findings.append({
                    "rule": "UNSIGNED_U32_ADD_WRAP",
                    "severity": "high",
                    "file": rel,
                    "line": lineno,
                    "snippet": stripped[:140],
                    "fix": f"Widen `{var}` to `size_t` or rewrite as subtraction (`static_cast<size_t>({var}) <= size - {lit_s}`).",
                })

        # Rule 2: Uncontained getChildFile in untrusted importer files
        if is_importer:
            for m_cf in RE_CHILD_FILE.finditer(line):
                arg = m_cf.group("arg").strip()
                if RE_LITERAL_ONLY.match(arg):
                    continue
                prev_block = "\n".join(lines[max(0, idx - 12) : min(len(lines), idx + 6)])
                if any(marker in prev_block for marker in CONTAINMENT_MARKERS):
                    continue
                if "allowExternalDiskPaths" in prev_block or "Program Files" in arg:
                    continue
                if "tempRoot.getChildFile" in line or 'stem + "_"' in arg:
                    continue
                # Hardcoded literal table loop: for (const char* sub : { "..." })
                if f"const char* {arg} :" in prev_block:
                    continue
                findings.append({
                    "rule": "UNCONTAINED_IMPORTER_CHILD_PATH",
                    "severity": "high",
                    "file": rel,
                    "line": lineno,
                    "snippet": stripped[:140],
                    "fix": "Validate untrusted path via resolveContainedChild() / isSafeRelativeArchivePath() + isAChildOf().",
                })

        # Rule 3: Forbidden unsafe C string APIs
        if RE_FORBIDDEN_C.search(line):
            findings.append({
                "rule": "FORBIDDEN_UNSAFE_C_API",
                "severity": "high",
                "file": rel,
                "line": lineno,
                "snippet": stripped[:140],
                "fix": "Replace with bounded snprintf / std::string / std::span.",
            })

        # Rule 4: Unsafe shell execution (allow constant literals or explicitly POSIX-quoted commands)
        if RE_SHELL_EXEC.search(line) and "Tests/" not in rel:
            prev_block = "\n".join(lines[max(0, idx - 12) : idx + 1])
            if not RE_CONST_POPEN.search(line) and "quoted (" not in prev_block:
                findings.append({
                    "rule": "UNSAFE_SHELL_EXEC",
                    "severity": "high",
                    "file": rel,
                    "line": lineno,
                    "snippet": stripped[:140],
                    "fix": "Use argv-array process spawn without shell interpolation.",
                })

        # Rule 5: Hardcoded secrets
        if RE_SECRET.search(line):
            findings.append({
                "rule": "HARDCODED_SECRET",
                "severity": "critical",
                "file": rel,
                "line": lineno,
                "snippet": "<REDACTED>",
                "fix": "Remove hardcoded secret and rotate credential.",
            })

    return findings


def main() -> int:
    ap = argparse.ArgumentParser(description="Torqwave variant-hunting static security scanner")
    ap.add_argument("--root", default=str(ROOT), help="Repo root to scan")
    ap.add_argument("--json", action="store_true", help="Emit JSON output")
    args = ap.parse_args()

    repo = Path(args.root).resolve()
    scan_dirs = [repo / "Source", repo / "TorqCore" / "src", repo / "TorqCore" / "include"]
    findings: list[dict] = []
    scanned = 0

    for d in scan_dirs:
        if not d.exists():
            continue
        for p in sorted(d.rglob("*")):
            if not p.is_file() or p.suffix not in (".cpp", ".c", ".h", ".hpp", ".mm"):
                continue
            scanned += 1
            rel = str(p.relative_to(repo))
            findings.extend(scan_file(p, rel))

    if args.json:
        print(json.dumps({"scanned_files": scanned, "total_findings": len(findings), "findings": findings}, indent=2))
    else:
        print(f"Scanned {scanned} C/C++ files: {len(findings)} finding(s)")
        for f in findings:
            print(f"  [{f['severity'].upper()}] {f['rule']} {f['file']}:{f['line']} -> {f['snippet']}")

    return 0 if not findings else 1


if __name__ == "__main__":
    raise SystemExit(main())
