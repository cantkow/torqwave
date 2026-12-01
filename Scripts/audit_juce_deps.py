#!/usr/bin/env python3
"""Audit JUCE dependency footprint across Source/, Tests/, and TorqCore/.

Run after every TorqCore migration phase to verify monotonic shrinkage of JUCE
usage and enforce zero JUCE references inside TorqCore/.
"""

import collections
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CODE_EXTS = (".cpp", ".h", ".mm", ".m", ".c")


def iter_files(rel_dir):
    base = os.path.join(ROOT, rel_dir)
    if not os.path.isdir(base):
        return []
    out = []
    for root, _, names in os.walk(base):
        for n in sorted(names):
            if n.endswith(CODE_EXTS):
                out.append(os.path.join(root, n))
    return out


def audit_tree(rel_dir):
    files = iter_files(rel_dir)
    loc = 0
    files_with_juce = 0
    juce_tokens = 0
    includes = collections.Counter()
    symbols = collections.Counter()

    for path in files:
        text = open(path, errors="ignore").read()
        loc += text.count("\n") + (1 if text and not text.endswith("\n") else 0)
        has_juce = False
        for m in re.finditer(r"#include\s+[<\"]([^>\"]+)[>\"]", text):
            inc = m.group(1)
            if "juce" in inc.lower():
                includes[inc] += 1
                has_juce = True
        for m in re.finditer(r"\bjuce::([A-Za-z_][A-Za-z0-9_]*(?:::[A-Za-z_][A-Za-z0-9_]*)?)", text):
            sym = m.group(1)
            parts = sym.split("::")
            key = sym if parts[0] == "dsp" else parts[0]
            symbols[key] += 1
            juce_tokens += 1
            has_juce = True
        if has_juce:
            files_with_juce += 1

    return {
        "files": len(files),
        "loc": loc,
        "files_with_juce": files_with_juce,
        "juce_tokens": juce_tokens,
        "includes": includes,
        "symbols": symbols,
    }


def main():
    src = audit_tree("Source")
    tst = audit_tree("Tests")
    core = audit_tree("TorqCore")

    print("=== Torqwave JUCE Dependency Audit ===")
    print(f"Source/   : {src['files']:4d} files | {src['loc']:7,d} LOC | {src['files_with_juce']:3d} files with JUCE | {src['juce_tokens']:6,d} juce:: tokens | {len(src['symbols']):3d} unique symbols")
    print(f"Tests/    : {tst['files']:4d} files | {tst['loc']:7,d} LOC | {tst['files_with_juce']:3d} files with JUCE | {tst['juce_tokens']:6,d} juce:: tokens | {len(tst['symbols']):3d} unique symbols")
    print(f"TorqCore/ : {core['files']:4d} files | {core['loc']:7,d} LOC | {core['files_with_juce']:3d} files with JUCE | {core['juce_tokens']:6,d} juce:: tokens")
    print()
    print("JUCE #includes in Source/:")
    for inc, count in src["includes"].most_common():
        print(f"  {inc:35s} {count:4d}")
    print()
    print("Top 25 juce:: symbols in Source/:")
    for sym, count in src["symbols"].most_common(25):
        print(f"  {sym:35s} {count:5d}")

    if core["files_with_juce"] > 0 or core["juce_tokens"] > 0:
        print("\nERROR: TorqCore/ must have ZERO JUCE references!", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
