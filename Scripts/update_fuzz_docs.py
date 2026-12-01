#!/usr/bin/env python3
"""Syncs live campaign telemetry from build-fuzz/overnight-latest/SUMMARY.md into docs/FUZZING.md.

Usage:
    python3 Scripts/update_fuzz_docs.py [--summary path/to/SUMMARY.md] [--prior-execs 441100000]
"""
import argparse
import re
import sys
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_SUMMARY = ROOT / "build-fuzz" / "overnight-latest" / "SUMMARY.md"
FUZZ_DOC = ROOT / "docs" / "FUZZING.md"


def parse_summary(text: str):
    status_m = re.search(r"-\s+\*\*Status:\*\*\s+(.+)", text)
    started_m = re.search(r"-\s+\*\*Started:\*\*\s+(.+)", text)
    elapsed_m = re.search(r"-\s+\*\*Elapsed:\*\*\s+(.+)", text)
    stamp_m = re.search(r"Torqwave Overnight Fuzzing Report \(([^)]+)\)", text)

    rows = []
    total_execs = 0
    total_crashes = 0
    for line in text.splitlines():
        m = re.match(r"^\|\s*`([^`]+)`\s*\|\s*(\d+)\s*\|\s*(\d+)\s*\|\s*(\d+)\s*\|\s*(.+?)\s*\|$", line)
        if not m:
            continue
        tgt, runs, crashes, corpus, prog = m.groups()
        runs_i, crashes_i, corpus_i = int(runs), int(crashes), int(corpus)
        total_crashes += crashes_i
        execs_m = re.search(r"execs=(\d+)\s+\((\d+/s)\)", prog)
        cov_m = re.search(r"cov=(\d+)/(\d+)", prog)
        execs = int(execs_m.group(1)) if execs_m else 0
        speed = execs_m.group(2) if execs_m else "-"
        cov = f"{int(cov_m.group(1)):,} / {int(cov_m.group(2)):,}" if cov_m else "-"
        total_execs += execs
        rows.append({
            "target": tgt,
            "runs": runs_i,
            "crashes": crashes_i,
            "corpus": corpus_i,
            "execs": execs,
            "speed": speed,
            "cov": cov,
        })

    return {
        "stamp": stamp_m.group(1) if stamp_m else "latest",
        "status": status_m.group(1).strip() if status_m else "UNKNOWN",
        "started": started_m.group(1).strip() if started_m else "",
        "elapsed": elapsed_m.group(1).strip() if elapsed_m else "",
        "rows": rows,
        "total_execs": total_execs,
        "total_crashes": total_crashes,
    }


def fmt_short_execs(n: int) -> str:
    if n >= 1_000_000_000:
        return f"{n / 1_000_000_000:.2f}B+"
    if n >= 1_000_000:
        return f"{n / 1_000_000:.1f}M+"
    if n >= 1_000:
        return f"{n / 1_000:.0f}k+"
    return str(n)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--summary", type=Path, default=DEFAULT_SUMMARY)
    ap.add_argument("--prior-execs", type=int, default=1_213_369_568,
                    help="Cumulative executions from earlier completed campaigns (Smoke #1 + Campaign #1 + Campaign #2)")
    args = ap.parse_args()

    if not args.summary.exists():
        sys.exit(f"Summary not found: {args.summary}")
    if not FUZZ_DOC.exists():
        sys.exit(f"Doc not found: {FUZZ_DOC}")

    info = parse_summary(args.summary.read_text(encoding="utf-8"))
    if not info["rows"]:
        sys.exit("Could not parse target rows from summary.")

    doc = FUZZ_DOC.read_text(encoding="utf-8")
    now_str = datetime.now().strftime("%Y-%m-%d %H:%M")
    cum_execs = args.prior_execs + info["total_execs"]

    # Update cumulative exec KPI in <!-- fuzz-kpi:start --> .. <!-- fuzz-kpi:end -->
    doc = re.sub(
        r"(<div><b>)([^<]+)(</b><span>cumulative fuzz executions)",
        rf"\g<1>{fmt_short_execs(cum_execs)}\g<3>",
        doc,
        count=1,
    )

    # Build fresh live campaign table
    lines = [
        "<!-- fuzz-live:start -->",
        f"*Last synced from live campaign telemetry: **{now_str}** (`overnight-{info['stamp']}`, **{info['status']}**, elapsed: {info['elapsed']}).*",
        "",
        "### Current Campaign (#3: Continuous macOS `arm64`, Post-FUZZ-008 Remediation)",
        "",
        "| Target | Status | Executions | Speed | Edge Coverage | Corpus Files | Findings |",
        "|---|---|---:|---:|---:|---:|---:|",
    ]
    for r in info["rows"]:
        st = "**Running**" if "RUNNING" in info["status"] else info["status"]
        exec_str = f"{r['execs']:,}" if r["execs"] > 0 else "warming up"
        lines.append(
            f"| `{r['target']}` | {st} | {exec_str} | {r['speed']} | {r['cov']} | {r['corpus']:,} | **{r['crashes']}** |"
        )

    lines += [
        "",
        "### Completed Campaign Ledger",
        "",
        "| Campaign | Date | Platform & Mode | Total Executions | Findings & Outcome |",
        "|---|---|---|---:|---|",
        "| **Smoke Run #1** | 2026-12-01 | macOS `arm64`, standalone ASan+UBSan (5s/target) | 3.16M+ (post-fix verification) | Discovered **FUZZ-001**, **FUZZ-002**, **FUZZ-003**, **FUZZ-004** immediately; all 4 patched, replayed cleanly, and passed 3.16M+ post-fix smoke executions with 0 hits. |",
        "| **Overnight Campaign #1** | 2026-12-01 | macOS `arm64`, coverage-guided (`trace-pc-guard`) + ASan+UBSan, 6 parallel workers (109 min checkpoint) | 436.8M+ (`fuzz_truetype` 7.1M, `fuzz_ni_importers` 32.7M, `fuzz_sampler_importers` 42.2M, `fuzz_markers_csv` 354.8M, plus 1.15M post-fix audio/data check) | Zero findings across `fuzz_truetype`, `fuzz_ni_importers`, `fuzz_sampler_importers`, and `fuzz_markers_csv`. Caught **FUZZ-005** (`FlacCodec` UB, 30/30 hits) and **FUZZ-006** (`JpegCodec` 2.13 GB allocation bomb, 30/30 hits), plus proactive **FUZZ-007** (`ImageCodec` PNG pixel cap). All 60 saved artifacts replayed cleanly after fixes. |",
        "| **Continuous Campaign #2** | 2026-12-01 | macOS `arm64`, coverage-guided (`trace-pc-guard`) + ASan+UBSan, 6 parallel workers (45 min) | 772.3M+ (`fuzz_data_formats` 548.5M, `fuzz_markers_csv` 120.3M, `fuzz_audio_codecs` 75.4M, `fuzz_ni_importers` 13.3M, `fuzz_sampler_importers` 12.0M, `fuzz_truetype` 2.8M) | Zero findings across 5 targets (`fuzz_data_formats`, `fuzz_truetype`, `fuzz_ni_importers`, `fuzz_sampler_importers`, `fuzz_markers_csv`). Caught **FUZZ-008** (`FlacCodec` stereo decorrelation signed overflow & shift UB on a 225-byte input after 64.5M audio-codec execs); fixed, replayed cleanly, and passed `TorqCoreTests` (205/205). |",
        f"| **Continuous Campaign #3** | 2026-12-01 | macOS `arm64`, coverage-guided (`trace-pc-guard`) + ASan+UBSan, 6 parallel workers (`--forever`) | {fmt_short_execs(info['total_execs'])} and climbing | Running continuously on all 6 freshly patched targets, carrying forward all accumulated corpus seeds. Current findings: **{info['total_crashes']}**. |",
        "<!-- fuzz-live:end -->",
    ]
    new_block = "\n".join(lines)
    updated, count = re.subn(
        r"<!-- fuzz-live:start -->.*?<!-- fuzz-live:end -->",
        new_block,
        doc,
        flags=re.S,
    )
    if count != 1:
        sys.exit("Could not locate <!-- fuzz-live:start --> .. <!-- fuzz-live:end --> markers in docs/FUZZING.md")

    FUZZ_DOC.write_text(updated, encoding="utf-8")
    print(f"Updated {FUZZ_DOC.relative_to(ROOT)}: campaign #2 = {info['total_execs']:,} execs, cumulative = {cum_execs:,} execs, findings = {info['total_crashes']}")


if __name__ == "__main__":
    main()
