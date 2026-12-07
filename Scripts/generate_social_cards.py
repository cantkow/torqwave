#!/usr/bin/env python3
"""Generates bespoke 1600x900 Open Graph / X social share cards for every page in the Torqwave site.

Usage:
    python3 Scripts/generate_social_cards.py [--version 0.25.1]

Outputs:
  - docs/assets/cards/<slug>.png   (live GitHub Pages og:image / twitter:image cards)
  - docs/assets/social-card.png    (default fallback card, synced from home.png)
  - docs/releases/<version>/cards/<slug>.png  (release archive copies)
"""
import argparse
import re
import shutil
import subprocess
import sys
from html import escape
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DOCS = ROOT / "docs"
CARDS_OUT = DOCS / "assets" / "cards"
RELEASES_DIR = DOCS / "releases"


def find_chrome():
    candidates = [
        shutil.which("google-chrome"),
        shutil.which("chromium"),
        shutil.which("chromium-browser"),
        "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
        "/Applications/Chromium.app/Contents/MacOS/Chromium",
        "/Applications/Brave Browser.app/Contents/MacOS/Brave Browser",
    ]
    for c in candidates:
        if c and Path(c).exists():
            return c
    return None


def read_project_version():
    cm = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"^project\(Torqwave VERSION ([0-9.]+)", cm, re.M)
    return m.group(1) if m else "0.25.1"


def build_cards_spec(ver):
    return [
        {
            "slug": "home",
            "eyebrow": f"RELEASE v{ver} · STUDIO POLISH TOWARD 1.0.0 · ZERO TELEMETRY",
            "title_top": "Audio editor &amp; DAW",
            "title_accent": "Hardware Console UI.",
            "sub": "4-tier Hardware Console UI across 10 themes, default-on frame-accurate video sync, Pattern Library direct editing, Pattern Editor polish, zero JUCE, zero telemetry.",
            "chips": [("49 / 53", "Matrix Rows"), ("32.87B+", "ASan+UBSan Fuzz Runs"), ("0", "JUCE / Telemetry")],
            "url": "bobclawblaw.github.io/torqwave/",
            "accent": "#ff5c1f",
            "accent2": "#ff9c59",
            "right_kind": "shot",
            "shot": "../../screenshots/multitrack.png",
            "shot_label": f"TORQWAVE {ver} · HARDWARE CONSOLE UI &amp; TORQCORE",
        },
        {
            "slug": "torqcore",
            "eyebrow": "ENGINE ARCHITECTURE &amp; AUDIT",
            "title_top": "Zero-JUCE",
            "title_accent": "TorqCore C++20.",
            "sub": "51,388 LOC clean-room runtime replacing all 13 JUCE modules while keeping 100% WaveSynth bit-identity across 3,627 patches.",
            "chips": [("954 / 991", "Apple-Silicon Plug-ins"), ("81 / 83", "Native Cocoa GUIs"), ("29 / 29", "Video Checks")],
            "url": "bobclawblaw.github.io/torqwave/TORQCORE_VERIFICATION.html",
            "accent": "#ff5c1f",
            "accent2": "#ffb26b",
            "right_kind": "shot",
            "shot": "../../screenshots/multitrack.png",
            "shot_label": "1,050-PLUG-IN AUDIT · 0 VST3/CLAP CRASHES",
        },
        {
            "slug": "fuzzing",
            "eyebrow": "CONTINUOUS ASAN + UBSAN HARDENING",
            "title_top": "Parser Fuzzing",
            "title_accent": "32.87B+ Executions.",
            "sub": "10 coverage-guided sanitizing fuzzers hammering clean-room WAV, BW64, FLAC, JPEG, PNG, XML, TrueType, NI, Sampler, Marker, ADM BWF, FLP, and DAWproject parsers.",
            "chips": [("12 / 12", "Bugs Fixed"), ("10 Targets", "Incl. fuzz_dawproject"), ("0", "Open Crashes")],
            "url": "bobclawblaw.github.io/torqwave/FUZZING.html",
            "accent": "#34e8a8",
            "accent2": "#38d9f5",
            "right_kind": "metrics",
            "panel_title": "REMEDIATED PARSER BUGS (FUZZ-001..012)",
            "rows": [
                ("FUZZ-001 / 002", "WAV heap OOB &amp; XML EOF 1-byte read"),
                ("FUZZ-003 / 012", "TrueType OOB &amp; compound-glyph DoS"),
                ("FUZZ-004 / 011", "Markers O(N^3) hang &amp; CSV overflow"),
                ("FUZZ-005 / 008", "FLAC Rice INT32_MIN &amp; stereo decorr UB"),
                ("FUZZ-006 / 007", "JPEG 2.13 GB alloc bomb &amp; PNG 32 MP cap"),
                ("FUZZ-009 / 010", "FLP fs walk &amp; LV2 Turtle stack-overflow"),
            ],
        },
        {
            "slug": "sounds",
            "eyebrow": "BUILT-IN AUDIO SHOWCASE",
            "title_top": "Hear 1,243",
            "title_accent": "built-in clips.",
            "sub": "Rendered straight out of Torqwave Synth, 116 Complex 9-osc patches, Basic Drums, Torqwave Sampler, StringSwarm, and starter kits.",
            "chips": [("3,685", "Synth Patches"), ("1,024", "Unique Sequences"), ("116", "Starter Kits")],
            "url": "bobclawblaw.github.io/torqwave/sounds/",
            "accent": "#ff8c5a",
            "accent2": "#f4ca53",
            "right_kind": "shot",
            "shot": "../../screenshots/guide-synth.png",
            "shot_label": "TORQWAVE SYNTH · 9 OSCILLATORS · 478 PARAMS",
        },
        {
            "slug": "quality",
            "eyebrow": "MEASURED RESULTS · BEFORE &amp; AFTER",
            "title_top": "Spectral Repair",
            "title_accent": "&amp; Loudness Proof.",
            "sub": "Audio clips rendered by Torqwave and measured by its own code: Heal, Noise Reduction, Dialogue Isolation, De-clip, and EBU R128.",
            "chips": [("EBU R128", "True-Peak Spec"), ("ATSC A/85", "Broadcast Ready"), ("Honest", "Gaps Listed Plainly")],
            "url": "bobclawblaw.github.io/torqwave/quality/",
            "accent": "#38d9f5",
            "accent2": "#a78bfa",
            "right_kind": "shot",
            "shot": "../../screenshots/guide-lasso.png",
            "shot_label": "SPECTRAL LASSO · HEAL · NOISE REDUCTION",
        },
        {
            "slug": "verification",
            "eyebrow": "FORMAL METHODS &amp; RT AUDIO SAFETY",
            "title_top": "20 / 20 Z3 Proofs",
            "title_accent": "&amp; Static Audits.",
            "sub": "SMT-verified mixer acyclicity and PDC alignment, Clang Static Analyzer sweeps, ASan+UBSan checks, and audio-thread RT safety.",
            "chips": [("20 / 20", "Z3 SMT Proofs"), ("0", "Audio-Thread Allocs"), ("0", "Telemetry Calls")],
            "url": "bobclawblaw.github.io/torqwave/verification/",
            "accent": "#a78bfa",
            "accent2": "#38d9f5",
            "right_kind": "metrics",
            "panel_title": "ASSURANCE PILLARS",
            "rows": [
                ("Z3 SMT", "20/20 formal mixer &amp; PDC proofs"),
                ("Static Analysis", "Clang Static Analyzer across core modules"),
                ("Sanitizers", "ASan + UBSan tests &amp; 32.87B+ fuzz runs"),
                ("DSP Identity", "100% bit-identical across 3,627 patches"),
                ("RT Safety", "Zero audio-thread allocations &amp; lock-free"),
                ("Privacy", "Zero telemetry, zero phone-home audit"),
            ],
        },
        {
            "slug": "guide",
            "eyebrow": "COMPLETE MANUAL &amp; SHORTCUTS",
            "title_top": "14-Chapter",
            "title_accent": "User Guide.",
            "sub": "From waveform and spectral repair to mastering, multitrack sessions, Piano Roll, Grand-Staff Score, 4 instruments, and video.",
            "chips": [("14", "Guide Chapters"), ("Option-S", "Score + MusicXML"), ("F1", "Built-in Help")],
            "url": "bobclawblaw.github.io/torqwave/guide/",
            "accent": "#ff5c1f",
            "accent2": "#ff9c59",
            "right_kind": "shot",
            "shot": "../../screenshots/guide-score.png",
            "shot_label": "EDITING · REPAIR · MULTITRACK · SCORE · VIDEO",
        },
        {
            "slug": "compare",
            "eyebrow": "15-PRODUCT FEATURE COMPARISON",
            "title_top": "49 of 53 Rows.",
            "title_accent": "Honest Gaps.",
            "sub": "Every cell sourced directly from each editor and DAW's own documentation, listing what Torqwave lacks as plainly as what ships.",
            "chips": [("15", "Editors &amp; DAWs"), ("49 / 53", "Documented Rows"), ("AGPL-3.0", "Free Forever")],
            "url": "bobclawblaw.github.io/torqwave/compare/",
            "accent": "#ff5c1f",
            "accent2": "#f4ca53",
            "right_kind": "shot",
            "shot": "../../compare/graphics/5-where-torqwave-stands.png",
            "shot_label": "VS 5 AUDIO EDITORS &amp; 10 FULL DAWS",
        },
        {
            "slug": "dogfooding",
            "eyebrow": f"STUDIO FIX LOG · RELEASE {ver}",
            "title_top": "173 Real Bugs",
            "title_accent": "Caught &amp; Fixed.",
            "sub": "Every studio snag logged in the open. #169-#173 ship Hardware Console UI, default-on frame-accurate video sync, Pattern Editor/Library polish &amp; FUZZ-012.",
            "chips": [("173 Fixes", "Shipped to 0.27.4"), ("0.0 ms", "Video Sync Lock"), ("Open Log", "Every Fix Tracked")],
            "url": "bobclawblaw.github.io/torqwave/DOGFOODING.html",
            "accent": "#f4ca53",
            "accent2": "#ff5c1f",
            "right_kind": "metrics",
            "panel_title": f"HIGHLIGHTED {ver} FIXES (#169-#173)",
            "rows": [
                ("#173 UI Pass", "4-tier Hardware Console UI across 10 themes"),
                ("#172 Video Sync", "Default-on 60 Hz frame-locked sync + offset"),
                ("#171 Patterns", "Double-click / Edit button direct Pattern Edit"),
                ("#169 Pat UX", "Key picker, pitch pads &amp; scroll-wheel pitch"),
                ("#170 FUZZ-012", "TrueType compound-glyph DoS 20.5 s -&gt; 1 ms"),
                ("Road to 1.0", "173 studio issues resolved in the open"),
            ],
        },
        {
            "slug": "testing",
            "eyebrow": "CROSS-PLATFORM TEST SUITE",
            "title_top": "3,382+ Checks",
            "title_accent": "on 3 Platforms.",
            "sub": "Universal macOS (Apple Silicon + Rosetta x86_64), Windows x64, and Linux x86_64 headless CI, plus 100% WaveSynth bit-identity.",
            "chips": [("arm64 + x64", "macOS Universal"), ("Win + Linux", "Headless CI"), ("ASan/UBSan", "10 Fuzz Targets")],
            "url": "bobclawblaw.github.io/torqwave/TESTING.html",
            "accent": "#38d9f5",
            "accent2": "#34e8a8",
            "right_kind": "metrics",
            "panel_title": "AUTOMATED VERIFICATION TARGETS",
            "rows": [
                ("macOS arm64", "Full native app, audio, video &amp; plug-in checks"),
                ("macOS x86_64", "Full Rosetta pass on packaged universal app"),
                ("Windows x64", "TorqwaveTests --headless + Inno Setup pack"),
                ("Linux x86_64", "TorqwaveTests --headless under xvfb-run"),
                ("Synth DSP", "--synth-identity on 3,627 patches &amp; renders"),
                ("Fuzzing", "10 ASan+UBSan targets · 32.87B+ runs (0 open)"),
            ],
        },
        {
            "slug": "ai",
            "eyebrow": "OPTIONAL · OFF BY DEFAULT · LOCAL ONLY",
            "title_top": "Ask Torq:",
            "title_accent": "Your Own Model.",
            "sub": "Point to Ollama, LM Studio, or llama.cpp for one-step-undo plans plus live menu, shortcut, and settings search (search_ui). Ships no model.",
            "chips": [("Off", "By Default"), ("search_ui", "Live Menus &amp; Options"), ("1-Step", "Full Undo Plans")],
            "url": "bobclawblaw.github.io/torqwave/AI.html",
            "accent": "#a78bfa",
            "accent2": "#ff8c5a",
            "right_kind": "metrics",
            "panel_title": "ASK TORQ PRIVACY &amp; UI CAPABILITIES",
            "rows": [
                ("Default State", "Disabled out of the box; zero network calls"),
                ("Server Target", "User-configured local or LAN endpoint only"),
                ("Live UI Pass", "search_ui walks all 9 menus &amp; File > Settings"),
                ("Open Panels", "Spatial, Mixer, Score, Control Surface &amp; Settings"),
                ("Safety Gate", "Preview every typed tool plan before apply"),
                ("Reversibility", "Every applied plan reverts in one Cmd-Z"),
            ],
        },
        {
            "slug": "releases",
            "eyebrow": f"MARKETING KIT &amp; CHANGELOG · v{ver}",
            "title_top": f"Torqwave {ver}",
            "title_accent": "Release Kit.",
            "sub": "4-tier Hardware Console UI across 10 themes, default-on frame-accurate video sync, Pattern Library direct edit, 32.87B+ fuzz runs, X &amp; IG kits.",
            "chips": [("X.com", "8x 1600x900 PNGs"), ("Instagram", "7x 1080x1350 Slides"), ("12 Cards", "Per-Page OG Art")],
            "url": "bobclawblaw.github.io/torqwave/releases/",
            "accent": "#ff5c1f",
            "accent2": "#ff9c59",
            "right_kind": "shot",
            "shot": "../../compare/graphics/0-release-hero.png",
            "shot_label": f"RELEASE v{ver} · COMPLETE MEDIA &amp; COPY KIT",
        },
    ]


def render_card_section(card, ver):
    chips_html = "".join(
        f'<div class="chip"><b>{k}</b><span>{v}</span></div>' for k, v in card["chips"]
    )
    if card["right_kind"] == "shot":
        right_html = f"""
        <div class="visual-frame">
          <div class="visual-bar">
            <span class="dots-mac"><i></i><i></i><i></i></span>
            <span class="visual-label">{card['shot_label']}</span>
          </div>
          <div class="visual-img-wrap">
            <img src="{card['shot']}" alt="">
          </div>
        </div>"""
    else:
        rows_html = "".join(
            f'<div class="mrow"><span class="mk">{k}</span><span class="mv">{v}</span></div>'
            for k, v in card["rows"]
        )
        right_html = f"""
        <div class="metrics-panel">
          <div class="mp-head">{card['panel_title']}</div>
          <div class="mp-rows">{rows_html}</div>
        </div>"""

    return f"""
<section class="card-canvas" data-slug="{escape(card['slug'])}" style="--a:{card['accent']};--a2:{card['accent2']}">
  <div class="bg-grid"></div>
  <div class="glow-tr"></div>
  <div class="glow-bl"></div>
  <header class="topbar">
    <div class="brand">
      <div class="bar"></div>
      <span>TORQ<em>WAVE</em></span>
      <span class="ver-badge">v{escape(ver)}</span>
    </div>
    <div class="pill">{card['eyebrow']}</div>
  </header>
  <div class="main-grid">
    <div class="left-col">
      <h1>{card['title_top']}<br><em>{card['title_accent']}</em></h1>
      <p class="sub">{card['sub']}</p>
      <div class="chips">{chips_html}</div>
    </div>
    <div class="right-col">
      {right_html}
    </div>
  </div>
  <footer class="footbar">
    <span class="url">{escape(card['url'])}</span>
    <span class="meta">FREE · OPEN SOURCE (AGPL-3.0) · ZERO TELEMETRY · macOS / WINDOWS / LINUX</span>
  </footer>
</section>"""


def build_html(ver, cards):
    sections = "\n".join(render_card_section(c, ver) for c in cards)
    return f"""<!doctype html>
<!-- Torqwave {escape(ver)} Per-Page Open Graph / Social Share Cards (1600x900). Generated by Scripts/generate_social_cards.py. -->
<html><head><meta charset="utf-8"><style>
*{{box-sizing:border-box;margin:0;padding:0}}
html,body{{width:1600px;height:900px;overflow:hidden;background:#080b11}}
body{{font-family:"SF Pro Display",-apple-system,BlinkMacSystemFont,"Helvetica Neue",sans-serif;color:#f8fafc;-webkit-font-smoothing:antialiased}}
.card-canvas{{display:none;position:relative;width:1600px;height:900px;overflow:hidden;background:linear-gradient(155deg,#080b11 0%,#0d1320 58%,#080c14 100%)}}
.card-canvas.on{{display:block}}
.bg-grid{{position:absolute;inset:0;background-image:linear-gradient(rgba(255,255,255,.032) 1px,transparent 1px),linear-gradient(90deg,rgba(255,255,255,.032) 1px,transparent 1px);background-size:48px 48px;mask-image:linear-gradient(180deg,rgba(0,0,0,.9),rgba(0,0,0,.22) 72%,transparent)}}
.glow-tr{{position:absolute;right:-120px;top:-140px;width:820px;height:620px;background:radial-gradient(circle,color-mix(in srgb,var(--a) 26%,transparent),transparent 66%);pointer-events:none}}
.glow-bl{{position:absolute;left:-140px;bottom:-180px;width:760px;height:560px;background:radial-gradient(circle,rgba(255,92,31,.20),transparent 66%);pointer-events:none}}
.topbar{{position:absolute;left:64px;right:64px;top:44px;display:flex;justify-content:space-between;align-items:center}}
.brand{{display:flex;align-items:center;gap:14px;font:800 30px/1 "SF Pro Display",-apple-system,sans-serif;letter-spacing:.14em}}
.brand .bar{{width:8px;height:34px;border-radius:4px;background:linear-gradient(180deg,#ff5c1f,#ff8a3d);box-shadow:0 0 20px rgba(255,92,31,.55)}}
.brand em{{font-style:normal;color:#ff5c1f}}
.ver-badge{{font:700 17px/1 "SF Mono",Menlo,monospace;letter-spacing:.06em;color:#ffb48a;background:rgba(255,92,31,.15);border:1.5px solid rgba(255,92,31,.55);padding:7px 14px;border-radius:999px;margin-left:6px}}
.pill{{font:700 16px/1 "SF Mono",Menlo,monospace;letter-spacing:.10em;color:var(--a);background:rgba(16,22,34,.88);border:1.5px solid color-mix(in srgb,var(--a) 68%,transparent);border-radius:999px;padding:11px 20px}}
.main-grid{{position:absolute;left:64px;right:64px;top:132px;bottom:108px;display:grid;grid-template-columns:1.12fr .88fr;gap:48px;align-items:center}}
.left-col{{display:flex;flex-direction:column;gap:26px}}
h1{{font-weight:800;font-size:80px;line-height:1.01;letter-spacing:-.035em;color:#ffffff}}
h1 em{{font-style:normal;background:linear-gradient(95deg,var(--a),var(--a2));-webkit-background-clip:text;-webkit-text-fill-color:transparent}}
.sub{{font-size:27px;line-height:1.38;color:#b8c5d9;font-weight:450;max-width:760px}}
.chips{{display:grid;grid-template-columns:repeat(3,1fr);gap:14px;margin-top:6px}}
.chip{{background:linear-gradient(180deg,rgba(22,31,48,.92),rgba(13,19,30,.92));border:1.5px solid rgba(255,255,255,.11);border-radius:16px;padding:18px 18px;display:flex;flex-direction:column;gap:5px;position:relative;overflow:hidden}}
.chip:before{{content:"";position:absolute;left:16px;top:0;width:54px;height:3px;border-radius:2px;background:linear-gradient(90deg,var(--a),var(--a2))}}
.chip b{{font-size:26px;font-weight:800;color:#ffffff;letter-spacing:-.02em}}
.chip span{{font-size:16px;font-weight:600;color:#93a4be}}
.right-col{{display:flex;align-items:center;justify-content:center;height:100%}}
.visual-frame{{width:100%;border-radius:20px;background:#0c111b;border:1.5px solid rgba(255,255,255,.16);box-shadow:0 36px 90px rgba(0,0,0,.78),0 0 80px color-mix(in srgb,var(--a) 22%,transparent);overflow:hidden}}
.visual-bar{{display:flex;align-items:center;justify-content:space-between;padding:12px 18px;background:rgba(18,25,39,.96);border-bottom:1px solid rgba(255,255,255,.09)}}
.dots-mac{{display:flex;gap:7px}}
.dots-mac i{{display:block;width:10px;height:10px;border-radius:999px;background:#2e3d57}}
.dots-mac i:first-child{{background:#ff5c1f}}
.visual-label{{font:700 13px/1 "SF Mono",Menlo,monospace;letter-spacing:.10em;color:#9db0cb}}
.visual-img-wrap{{width:100%;height:392px;overflow:hidden;background:#0a0e16;display:flex;align-items:center;justify-content:center}}
.visual-img-wrap img{{width:100%;height:100%;object-fit:contain;object-position:center center;display:block}}
.metrics-panel{{width:100%;border-radius:20px;background:linear-gradient(180deg,rgba(20,29,45,.95),rgba(12,17,28,.96));border:1.5px solid color-mix(in srgb,var(--a) 45%,rgba(255,255,255,.12));box-shadow:0 36px 90px rgba(0,0,0,.75),0 0 80px color-mix(in srgb,var(--a) 18%,transparent);padding:26px 28px}}
.mp-head{{font:700 15px/1 "SF Mono",Menlo,monospace;letter-spacing:.12em;color:var(--a);margin-bottom:18px;padding-bottom:14px;border-bottom:1px solid rgba(255,255,255,.10)}}
.mp-rows{{display:flex;flex-direction:column;gap:12px}}
.mrow{{display:grid;grid-template-columns:150px 1fr;gap:14px;align-items:center;background:rgba(9,13,22,.65);border:1px solid rgba(255,255,255,.08);border-radius:12px;padding:13px 16px}}
.mk{{font:700 15px/1.2 "SF Mono",Menlo,monospace;color:var(--a2)}}
.mv{{font-size:18px;font-weight:550;color:#e2e8f2;line-height:1.25}}
.footbar{{position:absolute;left:64px;right:64px;bottom:38px;display:flex;justify-content:space-between;align-items:center;padding-top:18px;border-top:1px solid rgba(255,255,255,.10)}}
.url{{font:700 20px/1 "SF Mono",Menlo,monospace;color:#ff8a4d;letter-spacing:-.01em}}
.meta{{font:600 15px/1 "SF Mono",Menlo,monospace;letter-spacing:.09em;color:#8e9cb2}}
</style></head><body>
{sections}
<script>
const slug = new URLSearchParams(location.search).get('c') || 'home';
const el = document.querySelector(`.card-canvas[data-slug="${{slug}}"]`) || document.querySelector('.card-canvas');
if (el) el.classList.add('on');
</script>
</body></html>
"""


def main():
    ap = argparse.ArgumentParser(description="Generate bespoke 1600x900 social share cards for all Torqwave docs pages.")
    ap.add_argument("--version", default=None, help="Release version (default: from CMakeLists.txt)")
    args = ap.parse_args()

    ver = args.version or read_project_version()
    chrome = find_chrome()
    if not chrome:
        sys.exit("Error: Chrome/Chromium not found; cannot render PNG social cards.")

    CARDS_OUT.mkdir(parents=True, exist_ok=True)
    rel_cards_dir = RELEASES_DIR / ver / "cards"
    rel_cards_dir.mkdir(parents=True, exist_ok=True)

    cards = build_cards_spec(ver)
    html_path = CARDS_OUT / "cards.html"
    html_text = build_html(ver, cards)
    assert "\u2014" not in html_text and "\u2013" not in html_text, "Dash found in cards HTML!"
    html_path.write_text(html_text, encoding="utf-8")

    file_url = html_path.resolve().as_uri()
    written = []
    for c in cards:
        slug = c["slug"]
        out_png = CARDS_OUT / f"{slug}.png"
        cmd = [
            chrome,
            "--headless=new",
            "--disable-gpu",
            "--hide-scrollbars",
            "--force-device-scale-factor=1",
            "--window-size=1600,900",
            f"--screenshot={out_png}",
            f"{file_url}?c={slug}",
        ]
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        shutil.copy2(out_png, rel_cards_dir / f"{slug}.png")
        written.append(out_png)
        print("wrote", out_png.relative_to(ROOT))

    # Sync default fallback social-card.png to the current release home card
    shutil.copy2(CARDS_OUT / "home.png", DOCS / "assets" / "social-card.png")
    print("synced docs/assets/social-card.png from home.png")
    # Remove temporary cards.html from docs/assets/cards/ (keep clean assets dir; save copy in release cards dir)
    shutil.copy2(html_path, rel_cards_dir / "cards.html")
    html_path.unlink()
    print(f"Generated {len(written)} page social cards -> docs/assets/cards/ and docs/releases/{ver}/cards/")


if __name__ == "__main__":
    main()
