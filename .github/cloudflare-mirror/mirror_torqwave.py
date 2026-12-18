#!/usr/bin/env python3
"""Build the complete Torqwave mirror for Cloudflare Workers (https://torqwave.c21r.com).

Produces a Cloudflare Build Output Specification v1 tree at:
  workers/torqwave/.cloudflare/output/v1/

Contents mirrored into the static asset bundle + edge Worker:
  1. Full Torqwave website rendered from docs/ (Jekyll-compatible layout, GFM Markdown,
     all 1,243 audio demos, screenshots, comparison matrix, verification, fuzzing, guide,
     with all GitHub/Pages URLs rewritten to https://torqwave.c21r.com).
  2. Releases & direct downloads (/releases/, /releases/latest, /releases/tag/<tag>/,
     and chunked binary installers for the latest release with SHA-256 verification).
  3. Full GitHub Wiki mirror (/wiki/ and /wiki/<Page>/) from torqwave.wiki.git.
  4. Top-level rendered repo docs (README, CHANGELOG, ROADMAP, LICENSE, AGENTS) plus
     an interactive source repository browser (/source/, /blob/main/..., /raw/main/...),
     plus a lightweight buildable source-only tarball (/archives/torqwave-src-<tag>.tar.gz).
  5. Git Smart HTTP static bundles for both torqwave.git and torqwave.wiki.git so
     `git clone https://torqwave.c21r.com/torqwave.git` works directly from Cloudflare.
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import html
import io
import json
import mimetypes
import os
import re
import shutil
import subprocess
import sys
import tarfile
import time
from pathlib import Path
from typing import Any

import yaml
from markdown_it import MarkdownIt

ROOT = Path(__file__).resolve().parent.parent
CACHE_DIR = ROOT / "cache" / "torqwave"
WORKER_DIR = ROOT / "workers" / "torqwave"
OUTPUT_V1 = WORKER_DIR / ".cloudflare" / "output" / "v1"
WORKER_OUT = OUTPUT_V1 / "workers" / "default"
ASSETS_DIR = WORKER_OUT / "assets"
BUNDLE_DIR = WORKER_OUT / "bundle"

GITHUB_OWNER = "cantkow"
GITHUB_REPO = "torqwave"
SITE_URL = "https://torqwave.c21r.com"
WORKER_NAME = "torqwave-c21r"

# Cloudflare Workers Static Assets hard limit is 25 MiB per file.
MAX_ASSET_BYTES = 24 * 1024 * 1024
RELEASE_CHUNK_BYTES = 20 * 1024 * 1024
GIT_DUMB_PACK_MAX = "20m"

SKIP_NAMES = frozenset({".DS_Store", "Thumbs.db"})
SKIP_DOCS_ROOT_FILES = frozenset({"_config.yml", "build_pages.py"})

TEXT_EXTS = frozenset({
    ".py", ".toml", ".md", ".txt", ".json", ".jsonl", ".yaml", ".yml", ".sh", ".bash", ".zsh",
    ".ps1", ".bat", ".cmd", ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".cu", ".cuh",
    ".metal", ".zig", ".rs", ".go", ".js", ".mjs", ".cjs", ".ts", ".tsx", ".jsx", ".css", ".scss",
    ".html", ".htm", ".xml", ".svg", ".csv", ".tsv", ".ini", ".cfg", ".conf", ".cmake", ".mk",
    ".gitignore", ".gitattributes", ".editorconfig", ".sql", ".rb", ".java", ".swift", ".mm", ".m",
    ".plist", ".patch", ".diff", ".in", ".rc", ".iss", ".desktop", ".manifest", ".icns",
})
TEXT_FILENAMES = frozenset({
    "README", "LICENSE", "NOTICE", "Makefile", "Dockerfile", "CMakeLists.txt",
    ".gitignore", ".gitattributes", "AGENTS.md", "CHANGELOG.md", "ROADMAP.md",
})
IMAGE_EXTS = frozenset({".png", ".jpg", ".jpeg", ".webp", ".gif", ".svg", ".bmp", ".ico"})
AUDIO_EXTS = frozenset({".wav", ".mp3", ".flac", ".ogg", ".m4a", ".opus"})

CONTENT_TYPES = {
    ".dmg": "application/x-apple-diskimage",
    ".exe": "application/vnd.microsoft.portable-executable",
    ".zip": "application/zip",
    ".gz": "application/gzip",
    ".tar.gz": "application/gzip",
    ".sha256": "text/plain; charset=utf-8",
    ".txt": "text/plain; charset=utf-8",
}

MD = MarkdownIt("gfm-like", {"html": True, "linkify": False, "typographer": False})


def _run_git(repo_dir: Path, *args: str, check: bool = True, text: bool = True) -> subprocess.CompletedProcess:
    env = dict(os.environ)
    env["GIT_TERMINAL_PROMPT"] = "0"
    return subprocess.run(
        ["git", "-C", str(repo_dir), *args],
        check=check,
        capture_output=True,
        text=text,
        env=env,
    )


def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def _human_bytes(n: int) -> str:
    val = float(n)
    for unit in ("B", "KB", "MB", "GB"):
        if val < 1024.0 or unit == "GB":
            return f"{val:.1f} {unit}" if unit != "B" else f"{int(val)} B"
        val /= 1024.0
    return f"{n} B"


def _guess_kind(rel_path: str) -> str:
    p = Path(rel_path)
    ext = p.suffix.lower()
    if ext in IMAGE_EXTS:
        return "image"
    if ext in AUDIO_EXTS:
        return "audio"
    if ext == ".pdf":
        return "pdf"
    if ext in TEXT_EXTS or p.name in TEXT_FILENAMES:
        return "text"
    return "binary"


def _guess_content_type(filename: str) -> str:
    lower = filename.lower()
    for suffix, ctype in CONTENT_TYPES.items():
        if lower.endswith(suffix):
            return ctype
    guessed, _ = mimetypes.guess_type(filename)
    return guessed or "application/octet-stream"


def _slugify_heading(text: str) -> str:
    plain = re.sub(r"<[^>]+>", "", text)
    plain = html.unescape(plain).strip().lower()
    plain = re.sub(r"[^\w\s-]", "", plain)
    plain = re.sub(r"[\s_]+", "-", plain)
    plain = re.sub(r"-+", "-", plain).strip("-")
    return plain or "section"


def _add_heading_ids(rendered_html: str) -> str:
    seen: dict[str, int] = {}

    def repl(match: re.Match[str]) -> str:
        tag = match.group(1)
        attrs = match.group(2) or ""
        inner = match.group(3)
        if "id=" in attrs:
            return match.group(0)
        base = _slugify_heading(inner)
        cnt = seen.get(base, 0)
        seen[base] = cnt + 1
        slug = base if cnt == 0 else f"{base}-{cnt}"
        return f"<{tag}{attrs} id=\"{slug}\">{inner}</{tag}>"

    return re.sub(r"<(h[1-6])([^>]*)>(.*?)</\1>", repl, rendered_html, flags=re.IGNORECASE | re.DOTALL)


def _strip_tags(s: str) -> str:
    return html.unescape(re.sub(r"<[^>]+>", "", s)).strip()


def _extract_first_h1(md_text: str) -> str:
    for line in md_text.splitlines():
        m = re.match(r"^\s*#\s+(.+?)\s*$", line)
        if m:
            return re.sub(r"[`*_]", "", m.group(1)).strip()
    return ""


def _split_front_matter(text: str) -> tuple[dict[str, Any], str]:
    if not text.startswith("---\n"):
        return {}, text
    end = text.find("\n---", 4)
    if end == -1:
        return {}, text
    raw_fm = text[4:end]
    rest = text[end + 4 :]
    if rest.startswith("\n"):
        rest = rest[1:]
    try:
        data = yaml.safe_load(raw_fm) or {}
        if not isinstance(data, dict):
            data = {}
    except yaml.YAMLError:
        data = {}
    return data, rest


def _rewrite_github_urls(content: str, *, site_url: str = SITE_URL) -> str:
    base = site_url.rstrip("/")
    # Rewrite GitHub Pages URLs to the mirror origin
    content = content.replace("https://cantkow.github.io/torqwave/", f"{base}/")
    content = content.replace("https://cantkow.github.io/torqwave", base)
    content = content.replace("https://bobclawblaw.github.io/torqwave/", f"{base}/")
    content = content.replace("https://bobclawblaw.github.io/torqwave", base)
    # Rewrite GitHub repo sub-paths to mirror routes (current owner + legacy owner for archived notes)
    for owner in (GITHUB_OWNER, "BobClawblaw"):
        replacements = [
            (f"https://github.com/{owner}/torqwave/releases/latest", "/releases/latest"),
            (f"https://github.com/{owner}/torqwave/releases/tag/", "/releases/tag/"),
            (f"https://github.com/{owner}/torqwave/releases/download/", "/releases/download/"),
            (f"https://github.com/{owner}/torqwave/releases", "/releases/"),
            (f"https://github.com/{owner}/torqwave/blob/main/", "/blob/main/"),
            (f"https://github.com/{owner}/torqwave/tree/main/", "/tree/main/"),
            (f"https://github.com/{owner}/torqwave/raw/main/", "/raw/main/"),
            (f"https://github.com/{owner}/torqwave/wiki/", "/wiki/"),
            (f"https://github.com/{owner}/torqwave/wiki", "/wiki/"),
        ]
        for old, new in replacements:
            content = content.replace(old, new)
    return content


def _rewrite_relative_md_links(rendered_html: str, rel_page_dir: str) -> str:
    """Mimic jekyll-relative-links: rewrite relative *.md hrefs to .html or directory indexes."""
    def repl(match: re.Match[str]) -> str:
        prefix = match.group(1)
        href = match.group(2)
        suffix = match.group(3)
        if href.startswith(("http://", "https://", "mailto:", "#", "/")):
            return match.group(0)
        path_part, sep, frag = href.partition("#")
        if not path_part.lower().endswith(".md"):
            return match.group(0)

        # Resolve relative to docs/<rel_page_dir>
        joined = os.path.normpath(os.path.join("docs", rel_page_dir, path_part)).replace("\\", "/")
        if joined.startswith("docs/"):
            inner = joined[len("docs/"):]
            if inner.endswith("/README.md") or inner == "README.md":
                dir_part = inner[: -len("README.md")]
                if dir_part == "releases/":
                    target = "/releases/kits/"
                else:
                    target = f"/{dir_part}"
            else:
                target = f"/{inner[:-3]}.html"
        elif not joined.startswith(".."):
            target = f"/blob/main/{joined}"
        else:
            return match.group(0)
        return f"{prefix}{target}{sep}{frag}{suffix}"

    return re.sub(r'(href=")([^"]+)(")', repl, rendered_html)


def _render_markdown(md_text: str, *, rel_page_dir: str | None = None) -> str:
    rendered = MD.render(md_text)
    rendered = _add_heading_ids(rendered)
    rendered = _rewrite_github_urls(rendered)
    if rel_page_dir is not None:
        rendered = _rewrite_relative_md_links(rendered, rel_page_dir)
    return rendered


def _compute_root_prefix(page_url: str) -> str:
    # page_url starts with / e.g. /index.html, /guide/01-getting-started.html, /wiki/index.html
    clean = page_url.lstrip("/")
    if not clean or "/" not in clean:
        return ""
    depth = clean.count("/")
    return "../" * depth


def _pick_social_card(section: str, fm: dict[str, Any], version: str) -> tuple[str, str]:
    if fm.get("card"):
        return (
            str(fm["card"]).lstrip("/"),
            str(
                fm.get("card_alt")
                or "Torqwave social share card on a dark studio background with the white TORQ and hot orange WAVE wordmark."
            ),
        )
    cards = {
        "home": ("assets/cards/home.png", f"Torqwave {version} overview card: free open-source audio editor and DAW on clean-room TorqCore with zero telemetry."),
        "torqcore": ("assets/cards/torqcore.png", "TorqCore verification card: zero JUCE modules, clean-room C++20 runtime, plug-in audit, and WaveSynth bit-identity."),
        "fuzzing": ("assets/cards/fuzzing.png", "Torqwave parser fuzzing card: continuous ASan and UBSan fuzzing across codecs, fonts, and session parsers."),
        "sounds": ("assets/cards/sounds.png", "Torqwave Sounds card: 1,243 built-in audio demos from Torqwave Synth, Complex patches, Basic Drums, Sampler, and StringSwarm."),
        "quality": ("assets/cards/quality.png", "Torqwave Quality card: measured before-and-after spectral repair, noise reduction, and EBU R128 loudness results."),
        "verification": ("assets/cards/verification.png", "Torqwave Formal Verification card: 20/20 Z3 SMT proofs, static analysis, real-time audio-thread safety, and zero telemetry."),
        "guide": ("assets/cards/guide.png", "Torqwave User Guide card: 14-chapter manual and keyboard shortcuts for editing, spectral repair, mastering, multitrack sessions, instruments, and video."),
        "compare": ("assets/cards/compare.png", "Torqwave 15-product feature comparison matrix card against audio editors and DAWs."),
        "releases": ("assets/cards/releases.png", f"Torqwave {version} releases and downloads for macOS, Windows, Linux, and iPadOS (source)."),
    }
    return cards.get(
        section,
        ("assets/social-card.png", "Torqwave: a ridged waveform drawn in white and hot orange lines over the TORQWAVE wordmark."),
    )


def render_page_shell(
    body_html: str,
    *,
    page_url: str,
    title: str,
    description: str,
    version: str,
    section: str = "",
    home: bool = False,
    wide: bool = False,
    fm: dict[str, Any] | None = None,
    custom_sidebar_html: str | None = None,
    extra_head_html: str = "",
) -> str:
    fm = fm or {}
    root = _compute_root_prefix(page_url)
    shared_title = _strip_tags(title) if title else "Torqwave"
    if title and not home:
        shared_title = f"{shared_title} · Torqwave"
    shared_desc = (description or "A free, open-source audio editor and DAW in one, for macOS, Windows and Linux.").strip()
    card_path, card_alt = _pick_social_card(section, fm, version)

    canonical_path = page_url.replace("index.html", "")
    if not canonical_path.startswith("/"):
        canonical_path = "/" + canonical_path

    def nav_attr(key: str) -> str:
        return ' aria-current="page"' if section == key else ""

    has_side = (section == "guide") or bool(custom_sidebar_html)
    body_class = ' class="has-side"' if has_side else ""

    home_href = f"{root}./" if root == "" else root

    if custom_sidebar_html:
        main_block = f"""<div class="with-side">
  <nav class="side" aria-label="Section navigation">
    {custom_sidebar_html}
  </nav>
  <main class="doc" id="doc">
{body_html}
  </main>
</div>"""
    elif section == "guide":
        main_block = f"""<div class="with-side">
  <nav class="side" aria-label="User guide">
    <details open>
      <summary>User guide</summary>
      <ol>
        <li><a href="{root}guide/01-getting-started.html">Getting started</a></li>
        <li><a href="{root}guide/02-editing-audio.html">Editing audio</a></li>
        <li><a href="{root}guide/03-spectral-editing-and-repair.html">Spectral editing and repair</a></li>
        <li><a href="{root}guide/04-effects-and-the-rack.html">Effects and the rack</a></li>
        <li><a href="{root}guide/05-loudness-and-mastering.html">Loudness and mastering</a></li>
        <li><a href="{root}guide/06-multitrack-sessions.html">Multitrack sessions</a></li>
        <li><a href="{root}guide/07-instruments-and-midi.html">Instruments and MIDI</a></li>
        <li><a href="{root}guide/08-recording.html">Recording</a></li>
        <li><a href="{root}guide/09-video-and-surround.html">Video and surround</a></li>
        <li><a href="{root}guide/10-sound-library.html">The Sound Library</a></li>
        <li><a href="{root}guide/11-projects-and-file-types.html">Projects and file types</a></li>
        <li><a href="{root}guide/12-customising-and-troubleshooting.html">Customising and troubleshooting</a></li>
        <li><a href="{root}guide/13-ask-torq.html">Ask Torq (experimental)</a></li>
        <li><a href="{root}guide/14-styles.html">Styles</a></li>
      </ol>
      <p><a href="{root}SHORTCUTS.html">Keyboard shortcuts</a></p>
    </details>
  </nav>
  <main class="doc" id="doc">
{body_html}
    <div class="pager" id="pager"></div>
  </main>
</div>"""
    elif wide:
        main_block = f"""<main class="page">
{body_html}
</main>"""
    else:
        main_block = f"""<main class="doc alone">
{body_html}
</main>"""

    return f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{html.escape(shared_title)}</title>
<meta name="description" content="{html.escape(shared_desc)}">
<meta property="og:type" content="website">
<meta property="og:site_name" content="Torqwave">
<meta property="og:title" content="{html.escape(shared_title)}">
<meta property="og:description" content="{html.escape(shared_desc)}">
<meta property="og:url" content="{SITE_URL}{canonical_path}">
<meta property="og:image" content="{SITE_URL}/{card_path}">
<meta property="og:image:width" content="1600">
<meta property="og:image:height" content="900">
<meta property="og:image:alt" content="{html.escape(card_alt)}">
<meta name="twitter:card" content="summary_large_image">
<meta name="twitter:title" content="{html.escape(shared_title)}">
<meta name="twitter:description" content="{html.escape(shared_desc)}">
<meta name="twitter:image" content="{SITE_URL}/{card_path}">
<meta name="twitter:image:alt" content="{html.escape(card_alt)}">
<link rel="icon" href="{root}favicon.ico" sizes="any">
<link rel="icon" type="image/svg+xml" href="{root}assets/favicon.svg">
<link rel="icon" type="image/png" sizes="32x32" href="{root}assets/favicon-32.png">
<link rel="apple-touch-icon" sizes="180x180" href="{root}assets/apple-touch-icon.png">
<link rel="stylesheet" href="{root}assets/site.css">
{extra_head_html}
</head>
<body{body_class}>
<header class="top">
  <div class="top-in">
    <a class="mark" href="{home_href}">TORQ<span>WAVE</span></a>
    <a class="ver-pill" href="{root}releases/latest">v{html.escape(version)}</a>
    <nav class="top-nav" aria-label="Site">
      <a href="{home_href}"{nav_attr('home')}>Overview</a>
      <a href="{root}TORQCORE_VERIFICATION.html"{nav_attr('torqcore')}>TorqCore</a>
      <a href="{root}sounds/"{nav_attr('sounds')}>Sounds</a>
      <a href="{root}quality/"{nav_attr('quality')}>Quality</a>
      <a href="{root}verification/"{nav_attr('verification')}>Verification</a>
      <a href="{root}FUZZING.html"{nav_attr('fuzzing')}>Fuzzing</a>
      <a href="{root}guide/"{nav_attr('guide')}>Guide</a>
      <a href="{root}compare/"{nav_attr('compare')}>Compare</a>
      <a href="{root}wiki/"{nav_attr('wiki')}>Wiki</a>
      <a href="{root}source/"{nav_attr('source')}>Source</a>
      <a class="get" href="{root}releases/latest">Download {html.escape(version)}</a>
    </nav>
  </div>
</header>
{main_block}
<footer class="foot">
  <div class="foot-in">
    <div>
      <a class="mark" href="{home_href}">TORQ<span>WAVE</span></a>
      <p>Free software under the GNU Affero General Public License, version 3 · Built on TorqCore (Zero JUCE) · Zero Telemetry &amp; Zero Tracking · Official c21r.com Mirror.</p>
    </div>
    <p><a href="{root}source/">Source &amp; Git Mirror</a> · <a href="{root}wiki/">Wiki</a> · <a href="{root}releases/">Releases &amp; Downloads</a> · <a href="{root}blob/main/CHANGELOG.md">Changelog</a> · <a href="https://github.com/{GITHUB_OWNER}/{GITHUB_REPO}">GitHub</a></p>
  </div>
</footer>
<script>window.torqwaveRoot = "{root}";</script>
<script src="{root}assets/site.js"></script>
</body>
</html>
"""


def sync_upstream_cache(latest_tag_override: str | None = None) -> None:
    CACHE_DIR.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    env["GIT_TERMINAL_PROMPT"] = "0"

    bare_main = CACHE_DIR / "torqwave.git"
    if bare_main.is_dir():
        print("Syncing torqwave.git ...")
        subprocess.run(["git", "-C", str(bare_main), "remote", "update", "--prune"], check=True, env=env)
    else:
        print("Cloning torqwave.git bare mirror ...")
        cmd = ["git", "clone", "--mirror"]
        local_ref = Path.home() / "torqwave"
        if (local_ref / ".git").is_dir():
            cmd += ["--reference-if-able", str(local_ref)]
        cmd += [f"https://github.com/{GITHUB_OWNER}/{GITHUB_REPO}.git", str(bare_main)]
        subprocess.run(cmd, check=True, env=env)
        alt = bare_main / "objects" / "info" / "alternates"
        if alt.exists():
            subprocess.run(["git", "-C", str(bare_main), "repack", "-a", "-d", "-q"], check=True, env=env)
            alt.unlink(missing_ok=True)

    bare_wiki = CACHE_DIR / "torqwave.wiki.git"
    if bare_wiki.is_dir():
        print("Syncing torqwave.wiki.git ...")
        subprocess.run(["git", "-C", str(bare_wiki), "remote", "update", "--prune"], check=True, env=env)
    else:
        print("Cloning torqwave.wiki.git bare mirror ...")
        subprocess.run(
            ["git", "clone", "--mirror", f"https://github.com/{GITHUB_OWNER}/{GITHUB_REPO}.wiki.git", str(bare_wiki)],
            check=True,
            env=env,
        )

    print("Fetching GitHub releases metadata via GraphQL ...")
    gql = """
query($owner: String!, $name: String!) {
  repository(owner: $owner, name: $name) {
    releases(first: 100, orderBy: {field: CREATED_AT, direction: DESC}) {
      nodes {
        tagName
        name
        publishedAt
        isDraft
        isPrerelease
        description
        releaseAssets(first: 20) {
          nodes {
            name
            size
          }
        }
      }
    }
  }
}
"""
    rel_json = subprocess.check_output(
        [
            "gh", "api", "graphql",
            "-f", f"query={gql}",
            "-f", f"owner={GITHUB_OWNER}",
            "-f", f"name={GITHUB_REPO}",
            "--jq",
            "[.data.repository.releases.nodes[] | select(.isDraft == false) | {tag_name: .tagName, name: .name, published_at: .publishedAt, prerelease: .isPrerelease, body: .description, assets: .releaseAssets.nodes}]",
        ],
        text=True,
    )
    releases_path = CACHE_DIR / "releases.json"
    fetched_releases = json.loads(rel_json)
    by_tag: dict[str, Any] = {}
    if releases_path.is_file():
        for old_rel in json.loads(releases_path.read_text(encoding="utf-8")):
            t = old_rel.get("tag_name")
            if t:
                by_tag[t] = old_rel
    for new_rel in fetched_releases:
        t = new_rel.get("tag_name")
        if t:
            by_tag[t] = new_rel
    def _tag_sort_key(item: dict[str, Any]) -> tuple[int, ...]:
        m = re.match(r"^v?(\d+)\.(\d+)\.(\d+)", str(item.get("tag_name") or ""))
        return tuple(int(g) for g in m.groups()) if m else (0, 0, 0)
    releases = sorted(by_tag.values(), key=lambda r: (_tag_sort_key(r), str(r.get("published_at") or "")), reverse=True)
    releases_path.write_text(json.dumps(releases, indent=2) + "\n", encoding="utf-8")
    latest_tag = latest_tag_override or (releases[0]["tag_name"] if releases else "v0.28.1")

    rel_dir = CACHE_DIR / "releases" / latest_tag
    rel_dir.mkdir(parents=True, exist_ok=True)
    print(f"Downloading {latest_tag} release binaries ...")
    subprocess.run(
        ["gh", "release", "download", latest_tag, "--repo", f"{GITHUB_OWNER}/{GITHUB_REPO}", "--dir", str(rel_dir), "--clobber"],
        check=True,
    )
    sums = rel_dir / "SHA256SUMS.txt"
    if sums.is_file():
        cmd = ["shasum", "-a", "256", "-c", "SHA256SUMS.txt"] if shutil.which("shasum") else ["sha256sum", "-c", "SHA256SUMS.txt"]
        subprocess.run(cmd, cwd=str(rel_dir), check=True)


def _pkt_line(data: bytes) -> bytes:
    return f"{len(data) + 4:04x}".encode("ascii") + data


def _default_branch(bare_repo: Path) -> str:
    res = _run_git(bare_repo, "symbolic-ref", "--short", "HEAD", check=False)
    if res.returncode == 0 and res.stdout.strip():
        return res.stdout.strip()
    for cand in ("main", "master"):
        if _run_git(bare_repo, "rev-parse", "--verify", f"refs/heads/{cand}", check=False).returncode == 0:
            return cand
    return "main"


def build_dumb_git_bundle(bare_repo: Path, repack_cache: Path, dest_dir: Path, name: str) -> dict[str, Any]:
    """Build a static CDN-served Git Dumb HTTP bare repo (--max-pack-size=20m + update-server-info).

    Every packfile is <= 20 MiB and served directly from Cloudflare Static Assets with zero Worker
    streaming invocations, zero CPU limits, and parallel HTTP/2 fetching.
    """
    head_branch = _default_branch(bare_repo)
    refs_raw = _run_git(
        bare_repo,
        "for-each-ref",
        "--sort=refname",
        "--format=%(objectname) %(refname)%0a%(*objectname) %(refname)^{}",
        "refs/heads/",
        "refs/tags/",
    ).stdout

    refs: list[tuple[str, str]] = []
    for raw_line in refs_raw.splitlines():
        if not raw_line or raw_line.startswith(" "):
            continue
        parts = raw_line.strip().split(" ", 1)
        if len(parts) == 2 and len(parts[0]) == 40:
            refs.append((parts[0], parts[1]))

    r_sha = _run_git(bare_repo, "rev-parse", f"refs/heads/{head_branch}", check=False)
    head_sha = r_sha.stdout.strip() if r_sha.returncode == 0 else (refs[0][0] if refs else "")
    head_date = ""
    if head_sha:
        r_date = _run_git(bare_repo, "show", "-s", "--format=%cs", head_sha, check=False)
        if r_date.returncode == 0:
            head_date = r_date.stdout.strip()

    fp = hashlib.sha256(
        f"dumb-v1\n{head_branch}\n{GIT_DUMB_PACK_MAX}\n{refs_raw}".encode("utf-8")
    ).hexdigest()[:16]

    cached_pub = repack_cache / f"{name}.dumb.git"
    stamp = cached_pub / ".mirror_fp"
    if not (stamp.is_file() and stamp.read_text().strip() == fp):
        print(f"Repacking static Dumb HTTP Git mirror for {name}.git (max-pack-size={GIT_DUMB_PACK_MAX}) ...")
        tmp_bare = repack_cache / f".{name}.dumb.work"
        if tmp_bare.exists():
            shutil.rmtree(tmp_bare)
        env = dict(os.environ)
        env["GIT_TERMINAL_PROMPT"] = "0"
        subprocess.run(
            ["git", "clone", "--bare", "--local", str(bare_repo), str(tmp_bare)],
            check=True,
            capture_output=True,
            env=env,
        )
        # Drop refs/pull/* so only public branches and tags are published
        pull_refs = _run_git(tmp_bare, "for-each-ref", "--format=%(refname)", "refs/pull/", check=False).stdout.splitlines()
        for pref in pull_refs:
            pref = pref.strip()
            if pref:
                _run_git(tmp_bare, "update-ref", "-d", pref, check=False)
        _run_git(tmp_bare, "symbolic-ref", "HEAD", f"refs/heads/{head_branch}")
        _run_git(tmp_bare, "repack", "-a", "-d", "-f", f"--max-pack-size={GIT_DUMB_PACK_MAX}", "-q")
        _run_git(tmp_bare, "prune")
        _run_git(tmp_bare, "update-server-info")

        clean = repack_cache / f".{name}.dumb.clean"
        if clean.exists():
            shutil.rmtree(clean)
        (clean / "info").mkdir(parents=True, exist_ok=True)
        (clean / "objects" / "info").mkdir(parents=True, exist_ok=True)
        (clean / "objects" / "pack").mkdir(parents=True, exist_ok=True)

        shutil.copy2(tmp_bare / "HEAD", clean / "HEAD")
        shutil.copy2(tmp_bare / "info" / "refs", clean / "info" / "refs")
        shutil.copy2(tmp_bare / "objects" / "info" / "packs", clean / "objects" / "info" / "packs")
        (clean / "objects" / "info" / "alternates").write_bytes(b"")
        (clean / "objects" / "info" / "http-alternates").write_bytes(b"")
        for pfile in sorted((tmp_bare / "objects" / "pack").iterdir()):
            if pfile.suffix in (".pack", ".idx"):
                if pfile.stat().st_size > MAX_ASSET_BYTES:
                    raise RuntimeError(f"Pack file exceeds 24 MiB cap: {pfile.name} ({pfile.stat().st_size} bytes)")
                shutil.copy2(pfile, clean / "objects" / "pack" / pfile.name)

        shutil.rmtree(tmp_bare)
        if cached_pub.exists():
            shutil.rmtree(cached_pub)
        clean.rename(cached_pub)
        stamp.write_text(fp, encoding="utf-8")

    if dest_dir.exists():
        shutil.rmtree(dest_dir)
    dest_dir.mkdir(parents=True, exist_ok=True)
    total_bytes = 0
    pack_count = 0
    for src in sorted(cached_pub.rglob("*")):
        if not src.is_file() or src.name == ".mirror_fp":
            continue
        rel = src.relative_to(cached_pub)
        dst = dest_dir / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dst)
        total_bytes += src.stat().st_size
        if src.suffix == ".pack":
            pack_count += 1
    (dest_dir / "objects" / "info" / "alternates").write_bytes(b"")
    (dest_dir / "objects" / "info" / "http-alternates").write_bytes(b"")

    branches = [ref.removeprefix("refs/heads/") for _, ref in refs if ref.startswith("refs/heads/")]
    tags = [ref.removeprefix("refs/tags/") for _, ref in refs if ref.startswith("refs/tags/") and not ref.endswith("^{}")]
    return {
        "name": name,
        "default_branch": head_branch,
        "head_sha": head_sha,
        "head_date": head_date,
        "branches": branches,
        "tags": tags,
        "pack_count": pack_count,
        "total_bytes": total_bytes,
    }


def build_docs_site(
    tar_members: dict[str, bytes],
    assets_dir: Path,
) -> tuple[str, dict[str, str]]:
    """Render Torqwave's docs/ Jekyll site into assets_dir. Returns (site_version, docs_html_map)."""
    cfg_raw = tar_members.get("docs/_config.yml", b"").decode("utf-8", errors="replace")
    cfg = yaml.safe_load(cfg_raw) or {}
    version = str(cfg.get("version") or "0.28.1")
    site_desc = str(cfg.get("description") or "A free, open-source audio editor and DAW in one, for macOS, Windows and Linux.")

    docs_html_map: dict[str, str] = {}
    docs_files = sorted(k for k in tar_members if k.startswith("docs/"))

    # Find which directories under docs/ already have an index.html
    dirs_with_index: set[str] = set()
    for rel in docs_files:
        sub = rel[len("docs/"):]
        if sub.endswith("/index.html") or sub == "index.html":
            dirs_with_index.add(str(Path(sub).parent).replace(".", ""))

    for rel in docs_files:
        sub = rel[len("docs/"):]
        parts = Path(sub).parts
        if not parts:
            continue
        if parts[0] == "_layouts" or sub in SKIP_DOCS_ROOT_FILES or parts[-1] in SKIP_NAMES:
            continue

        raw_bytes = tar_members[rel]
        p = Path(sub)

        if sub == "assets/site.js":
            js_text = raw_bytes.decode("utf-8", errors="replace")
            js_text = js_text.replace(
                f'const repo = "https://github.com/{GITHUB_OWNER}/torqwave/blob/main/";',
                'const repo = "/blob/main/";',
            ).replace(
                'const repo = "https://github.com/BobClawblaw/torqwave/blob/main/";',
                'const repo = "/blob/main/";',
            )
            js_text = js_text.replace(
                'const here = location.pathname.split("/").pop();',
                'const here = location.pathname.split("/").pop().replace(/\\.html$/, "");',
            )
            js_text = js_text.replace(
                'a.getAttribute("href").split("/").pop() === here',
                'a.getAttribute("href").split("/").pop().replace(/\\.html$/, "") === here',
            )
            js_text = js_text.replace(
                'here === "SHORTCUTS.html"',
                'here === "SHORTCUTS"',
            )
            dst = assets_dir / sub
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_text(js_text, encoding="utf-8")
            continue

        if p.suffix.lower() == ".md":
            text = raw_bytes.decode("utf-8", errors="replace")
            fm, body_md = _split_front_matter(text)
            body_md = body_md.replace("{{ site.version }}", version)
            rel_dir = "" if str(p.parent) == "." else str(p.parent)

            # Determine output URL
            if p.name == "README.md":
                if rel_dir == "releases":
                    out_rel = "releases/kits/index.html"
                elif rel_dir and rel_dir not in dirs_with_index:
                    out_rel = f"{rel_dir}/index.html"
                elif not rel_dir and "" not in dirs_with_index:
                    out_rel = "index.html"
                else:
                    out_rel = f"{rel_dir}/README.html" if rel_dir else "README.html"
            else:
                out_rel = str(p.with_suffix(".html")).replace("\\", "/")

            page_url = "/" + out_rel
            docs_html_map[rel] = page_url.replace("index.html", "") if page_url.endswith("/index.html") else page_url

            section = str(fm.get("section") or "")
            if sub.startswith("guide/") or sub == "SHORTCUTS.md":
                section = "guide"
            elif sub.startswith("compare/"):
                section = "compare"
            elif sub.startswith("releases/"):
                section = "releases"
            elif sub == "TORQCORE_VERIFICATION.md":
                section = "torqcore"
            elif sub == "FUZZING.md":
                section = "fuzzing"

            title = str(fm.get("title") or _extract_first_h1(body_md) or p.stem)
            desc = str(fm.get("description") or site_desc)
            body_html = _render_markdown(body_md, rel_page_dir=rel_dir)

            rendered = render_page_shell(
                body_html,
                page_url=page_url,
                title=title,
                description=desc,
                version=version,
                section=section,
                home=bool(fm.get("home")),
                wide=bool(fm.get("wide")),
                fm=fm,
            )
            dst = assets_dir / out_rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_text(rendered, encoding="utf-8")
            continue

        if p.suffix.lower() == ".html":
            text = raw_bytes.decode("utf-8", errors="replace")
            if text.startswith("---\n"):
                fm, body_html = _split_front_matter(text)
                body_html = body_html.replace("{{ site.version }}", version)
                body_html = _rewrite_github_urls(body_html)
                page_url = "/" + sub
                docs_html_map[rel] = page_url.replace("index.html", "") if page_url.endswith("/index.html") else page_url
                section = str(fm.get("section") or "")
                if sub.startswith("sounds/"):
                    section = section or "sounds"
                elif sub.startswith("quality/"):
                    section = section or "quality"
                elif sub.startswith("verification/"):
                    section = section or "verification"
                title = str(fm.get("title") or "Torqwave")
                desc = str(fm.get("description") or site_desc)
                rendered = render_page_shell(
                    body_html,
                    page_url=page_url,
                    title=title,
                    description=desc,
                    version=version,
                    section=section,
                    home=bool(fm.get("home")),
                    wide=bool(fm.get("wide")),
                    fm=fm,
                )
                dst = assets_dir / sub
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_text(rendered, encoding="utf-8")
            else:
                dst = assets_dir / sub
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_bytes(raw_bytes)
            continue

        # Binary / CSS / JSON / image / audio static asset
        if len(raw_bytes) > MAX_ASSET_BYTES:
            print(f"Warning: skipping oversized docs asset (>24 MiB): {rel}")
            continue
        dst = assets_dir / sub
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(raw_bytes)

    return version, docs_html_map


def build_releases_and_downloads(
    assets_dir: Path,
    version: str,
) -> tuple[str, dict[str, Any], list[dict[str, Any]]]:
    """Package latest release binaries (chunked <= 20 MiB) and render all release pages."""
    releases_path = CACHE_DIR / "releases.json"
    releases: list[dict[str, Any]] = json.loads(releases_path.read_text(encoding="utf-8")) if releases_path.is_file() else []
    latest_tag = releases[0]["tag_name"] if releases else f"v{version}"

    releases_assets_meta: dict[str, Any] = {}
    mirrored_assets_by_tag: dict[str, list[dict[str, Any]]] = {}

    releases_cache_root = CACHE_DIR / "releases"
    if releases_cache_root.is_dir():
        for tag_dir in sorted(releases_cache_root.iterdir()):
            if not tag_dir.is_dir():
                continue
            tag = tag_dir.name
            tag_items: list[dict[str, Any]] = []
            for fpath in sorted(tag_dir.iterdir()):
                if not fpath.is_file() or fpath.name in SKIP_NAMES:
                    continue
                fname = fpath.name
                fsize = fpath.stat().st_size
                sha = _sha256_file(fpath)
                ctype = _guess_content_type(fname)
                is_checksum = fname == "SHA256SUMS.txt" or fname.endswith(".sha256")

                if fsize <= RELEASE_CHUNK_BYTES:
                    rel_asset = f"/_releases/{tag}/{fname}"
                    dst = assets_dir / rel_asset.lstrip("/")
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(fpath, dst)
                    releases_assets_meta[f"{tag}/{fname}"] = {
                        "kind": "direct",
                        "asset_path": rel_asset,
                        "size": fsize,
                        "sha256": sha,
                        "content_type": ctype,
                        "attachment": not is_checksum,
                    }
                else:
                    safe_slug = re.sub(r"[^A-Za-z0-9._-]+", "_", fname)
                    base_path = f"/_chunks/releases/{tag}/{safe_slug}"
                    chunk_dir = assets_dir / base_path.lstrip("/")
                    chunk_dir.mkdir(parents=True, exist_ok=True)
                    chunks_meta: list[dict[str, Any]] = []
                    with fpath.open("rb") as src_f:
                        idx = 0
                        while True:
                            buf = src_f.read(RELEASE_CHUNK_BYTES)
                            if not buf:
                                break
                            cname = f"part-{idx:02d}.bin"
                            (chunk_dir / cname).write_bytes(buf)
                            chunks_meta.append({"name": cname, "size": len(buf)})
                            idx += 1
                    manifest = {
                        "filename": fname,
                        "tag": tag,
                        "size": fsize,
                        "sha256": sha,
                        "content_type": ctype,
                        "chunk_size": RELEASE_CHUNK_BYTES,
                        "base_path": base_path,
                        "chunks": chunks_meta,
                    }
                    manifest_rel = f"{base_path}/manifest.json"
                    (chunk_dir / "manifest.json").write_text(json.dumps(manifest, separators=(",", ":")), encoding="utf-8")
                    releases_assets_meta[f"{tag}/{fname}"] = {
                        "kind": "chunked",
                        "manifest_path": manifest_rel,
                        "size": fsize,
                        "sha256": sha,
                        "content_type": ctype,
                    }

                tag_items.append({
                    "name": fname,
                    "size": fsize,
                    "sha256": sha,
                    "url": f"/releases/download/{tag}/{fname}",
                    "is_checksum": is_checksum,
                })
            mirrored_assets_by_tag[tag] = tag_items

    def _platform_meta(fname: str) -> tuple[str, str, int]:
        low = fname.lower()
        if low.endswith(".dmg"):
            return ("macOS 13+ (Apple Silicon & Intel Universal)", "Drag Torqwave.app to Applications (ad-hoc signed; first launch: System Settings > Privacy & Security > Open Anyway)", 1)
        if low.endswith("setup.exe"):
            return ("Windows 10+ (64-bit Installer)", "Inno Setup installer, no VC++ redistributable required", 2)
        if low.endswith("windows-x64.zip"):
            return ("Windows 10+ (64-bit Portable ZIP)", "Unzip and run from any folder", 3)
        if low.endswith("linux-x86_64.tar.gz"):
            return ("Linux (x86_64 Tarball)", "Extract and run ./install.sh (or sudo ./install.sh --system)", 4)
        return (fname, "Release file", 9)

    def _render_download_cards(tag: str, items: list[dict[str, Any]]) -> str:
        installers = [x for x in items if not x["is_checksum"]]
        checksums = {x["name"]: x for x in items if x["is_checksum"]}
        installers.sort(key=lambda x: _platform_meta(x["name"])[2])

        cards_html = []
        for item in installers:
            plat, note, _ = _platform_meta(item["name"])
            sha_file = checksums.get(f"{item['name']}.sha256")
            sha_link = f' · <a href="{sha_file["url"]}">.sha256</a>' if sha_file else ""
            cards_html.append(f"""<div class="card">
  <div class="count">{html.escape(_human_bytes(item["size"]))}</div>
  <h3>{html.escape(plat)}</h3>
  <p>{html.escape(note)}</p>
  <p style="margin-top:12px"><a class="button primary" href="{html.escape(item['url'])}" style="display:inline-block;padding:8px 14px;font-size:14px">Download {html.escape(item['name'])}</a></p>
  <p style="font-size:12px;color:var(--dim);word-break:break-all;margin-top:8px"><code>sha256: {item["sha256"][:24]}...</code>{sha_link}</p>
</div>""")

        if tag == latest_tag:
            cards_html.append("""<div class="card">
  <div class="count">Source build</div>
  <h3>iPadOS 17+ (iPad-Only)</h3>
  <p>Public releases do not ship a signed .ipa. Build with Xcode via <code>bash Scripts/build-ios.sh --device --team &lt;TEAM_ID&gt;</code> (unsigned by default when omitted).</p>
  <p style="margin-top:12px"><a class="button plain" href="/guide/01-getting-started.html" style="display:inline-block;padding:8px 14px;font-size:14px">iPadOS Build Guide</a></p>
</div>""")

        sums_item = checksums.get("SHA256SUMS.txt")
        sums_html = ""
        if sums_item:
            sums_html = f"""<div class="raw-notice" style="margin-top:18px">
  <strong>Verify integrity:</strong> Download <a href="{html.escape(sums_item['url'])}"><code>SHA256SUMS.txt</code></a> and run <code>shasum -a 256 -c SHA256SUMS.txt</code> (macOS/Linux) or <code>certutil -hashfile &lt;file&gt; SHA256</code> (Windows).
</div>"""

        return f'<div class="grid">{"".join(cards_html)}</div>{sums_html}'

    # Render individual /releases/tag/<tag>/index.html pages
    for rel in releases:
        tag = str(rel.get("tag_name") or "")
        if not tag:
            continue
        rname = str(rel.get("name") or tag)
        pub = str(rel.get("published_at") or "")[:10]
        body_md = str(rel.get("body") or "")
        body_html = _render_markdown(body_md)
        mirrored_items = mirrored_assets_by_tag.get(tag, [])

        if mirrored_items:
            dl_section = f"""<section id="downloads" style="margin:24px 0 32px">
  <h2>Direct Mirror Downloads ({html.escape(tag)})</h2>
  <p class="lede">Served directly from Cloudflare edge at <code>torqwave.c21r.com</code> with byte-range resume and exact SHA-256 verification.</p>
  {_render_download_cards(tag, mirrored_items)}
</section>"""
        else:
            dl_section = f"""<div class="raw-notice" style="margin:18px 0 28px">
  <strong>Historical release ({html.escape(tag)}):</strong> Direct binary installers are mirrored for the latest release (<a href="/releases/tag/{html.escape(latest_tag)}/">{html.escape(latest_tag)}</a>). You can check out this exact tag from the Git mirror: <code>git clone {SITE_URL}/torqwave.git &amp;&amp; cd torqwave &amp;&amp; git checkout {html.escape(tag)}</code>.
</div>"""

        page_body = f"""<p><a href="/releases/">&larr; All Releases</a> · <a href="/source/">Source &amp; Git Mirror</a></p>
<h1>{html.escape(rname)}</h1>
<p class="lede">Tag <code>{html.escape(tag)}</code> · Published {html.escape(pub)}</p>
{dl_section}
<section>
  <h2>Release Notes</h2>
  {body_html}
</section>"""

        out_url = f"/releases/tag/{tag}/index.html"
        rendered = render_page_shell(
            page_body,
            page_url=out_url,
            title=f"{rname} ({tag})",
            description=f"Download Torqwave {tag} installers and read release notes on the official c21r.com mirror.",
            version=version,
            section="releases",
            wide=False,
        )
        dst = assets_dir / out_url.lstrip("/")
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(rendered, encoding="utf-8")

    # Render /releases/index.html hub
    latest_items = mirrored_assets_by_tag.get(latest_tag, [])
    latest_rel = releases[0] if releases else {"tag_name": latest_tag, "name": f"Torqwave {version}", "published_at": ""}
    history_rows = []
    for rel in releases:
        tag = str(rel.get("tag_name") or "")
        rname = str(rel.get("name") or tag)
        pub = str(rel.get("published_at") or "")[:10]
        badge = ' <span class="ver-pill" style="margin-left:8px">Latest · Direct Binaries</span>' if tag == latest_tag else ""
        history_rows.append(
            f'<li><a href="/releases/tag/{html.escape(tag)}/"><strong>{html.escape(tag)}</strong></a> ({html.escape(pub)}): {html.escape(rname)}{badge}</li>'
        )

    hub_body = f"""<div class="hero" style="padding-bottom:20px">
  <div class="hero-badge">Official Mirror · {html.escape(latest_tag)} · Zero Telemetry · AGPL-3.0</div>
  <h1>Releases &amp; <span>Downloads</span></h1>
  <p class="tag">Direct macOS, Windows, and Linux installers hosted on Cloudflare edge.</p>
  <p class="sub">All binaries are mirrored bit-for-bit from the published GitHub release and verified against <code>SHA256SUMS.txt</code>. Source code and full Git history are mirrored at <a href="/source/">/source/</a>.</p>
  <div class="actions">
    <a class="button primary" href="/releases/tag/{html.escape(latest_tag)}/">Full {html.escape(latest_tag)} Release Notes</a>
    <a class="button plain" href="/releases/download/{html.escape(latest_tag)}/torqwave-src-{html.escape(latest_tag)}.tar.gz">Source Tarball (.tar.gz)</a>
    <a class="button plain" href="/source/">Browse Source &amp; Git Clone</a>
    <a class="button plain" href="/releases/kits/">Release Marketing Kits</a>
  </div>
</div>

<section id="latest">
  <h2>Latest Release: {html.escape(str(latest_rel.get("name") or latest_tag))}</h2>
  <p class="lede">Published {html.escape(str(latest_rel.get("published_at") or "")[:10])} · Tag <code>{html.escape(latest_tag)}</code></p>
  {_render_download_cards(latest_tag, latest_items)}
</section>

<section id="history" style="margin-top:40px">
  <h2>All Releases ({len(releases)})</h2>
  <ul class="plain">
    {"".join(history_rows)}
  </ul>
</section>"""

    hub_html = render_page_shell(
        hub_body,
        page_url="/releases/index.html",
        title=f"Releases & Downloads ({latest_tag})",
        description=f"Download Torqwave {version} for macOS, Windows, and Linux directly from torqwave.c21r.com.",
        version=version,
        section="releases",
        wide=True,
    )
    dst_hub = assets_dir / "releases" / "index.html"
    dst_hub.parent.mkdir(parents=True, exist_ok=True)
    dst_hub.write_text(hub_html, encoding="utf-8")

    return latest_tag, releases_assets_meta, releases


def build_wiki_mirror(bare_wiki: Path, assets_dir: Path, version: str) -> dict[str, str]:
    """Render all pages from torqwave.wiki.git into /wiki/."""
    wiki_map: dict[str, str] = {}
    if not bare_wiki.is_dir():
        return wiki_map

    branch = _default_branch(bare_wiki)
    tar_res = _run_git(bare_wiki, "archive", "--format=tar", branch, text=False)
    pages: dict[str, str] = {}
    with tarfile.open(fileobj=io.BytesIO(tar_res.stdout), mode="r:") as tf:
        for m in tf.getmembers():
            if not m.isfile():
                continue
            name = Path(m.name).name
            if not name.endswith(".md"):
                continue
            fobj = tf.extractfile(m)
            if fobj:
                pages[name] = fobj.read().decode("utf-8", errors="replace")

    sidebar_md = pages.get("_Sidebar.md", "")
    footer_md = pages.get("_Footer.md", "")

    # Canonical map of wiki page stems
    stems = [k[:-3] for k in sorted(pages) if not k.startswith("_")]
    for stem in stems:
        wiki_map[stem.lower()] = "/wiki/" if stem == "Home" else f"/wiki/{stem}/"

    def _rewrite_wiki_links(md_src: str) -> str:
        # Handle [[Page Name]] and [[Label|Page-Name]]
        def repl_bracket(m: re.Match[str]) -> str:
            inner = m.group(1).strip()
            if "|" in inner:
                label, target = [x.strip() for x in inner.split("|", 1)]
            else:
                label, target = inner, inner
            slug = target.replace(" ", "-")
            dest = wiki_map.get(slug.lower(), f"/wiki/{slug}/")
            return f"[{label}]({dest})"

        out = re.sub(r"\[\[([^\]]+)\]\]", repl_bracket, md_src)
        out = _rewrite_github_urls(out)

        # Rewrite bare markdown links [Label](Page-Name) that match a known wiki stem
        def repl_md_link(m: re.Match[str]) -> str:
            label = m.group(1)
            href = m.group(2).strip()
            if href.startswith(("http://", "https://", "/", "#")):
                return m.group(0)
            path_part, sep, frag = href.partition("#")
            clean_stem = path_part.removesuffix(".md").rstrip("/")
            if clean_stem.lower() in wiki_map:
                return f"[{label}]({wiki_map[clean_stem.lower()]}{sep}{frag})"
            return m.group(0)

        return re.sub(r"\[([^\]]+)\]\(([^)]+)\)", repl_md_link, out)

    if sidebar_md:
        sb_html = _render_markdown(_rewrite_wiki_links(sidebar_md))
        sidebar_block = f"<details open><summary>Torqwave Wiki</summary>{sb_html}</details>"
    else:
        links = "".join(f'<li><a href="{wiki_map[s.lower()]}">{html.escape(s.replace("-", " "))}</a></li>' for s in stems)
        sidebar_block = f"<details open><summary>Torqwave Wiki</summary><ul>{links}</ul></details>"

    footer_html = f'<hr><div style="font-size:13px;color:var(--dim)">{_render_markdown(_rewrite_wiki_links(footer_md))}</div>' if footer_md else ""

    for stem in stems:
        md_src = _rewrite_wiki_links(pages[f"{stem}.md"])
        body = _render_markdown(md_src) + footer_html
        title = _extract_first_h1(md_src) or stem.replace("-", " ")
        targets = ["/wiki/index.html", f"/wiki/{stem}/index.html"] if stem == "Home" else [f"/wiki/{stem}/index.html"]
        for page_url in targets:
            rendered = render_page_shell(
                body,
                page_url=page_url,
                title=f"{title} (Wiki)",
                description=f"Torqwave Wiki: {title}",
                version=version,
                section="wiki",
                custom_sidebar_html=sidebar_block,
            )
            dst = assets_dir / page_url.lstrip("/")
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_text(rendered, encoding="utf-8")

    return wiki_map


def build_source_mirror(
    tar_members: dict[str, bytes],
    assets_dir: Path,
    version: str,
    latest_tag: str,
    git_info: dict[str, Any],
    wiki_git_info: dict[str, Any],
    releases_assets_meta: dict[str, Any],
) -> tuple[dict[str, str], dict[str, Any]]:
    """Export raw source files (non-docs/), render top-level docs, create source tarball, and build /source/."""
    root_docs_html: dict[str, str] = {}
    tree_entries: list[dict[str, Any]] = []
    skipped_large: list[str] = []

    raw_root = assets_dir / "_raw"
    raw_root.mkdir(parents=True, exist_ok=True)

    for rel in sorted(tar_members):
        parts = Path(rel).parts
        if not parts or parts[-1] in SKIP_NAMES:
            continue
        payload = tar_members[rel]
        size = len(payload)
        kind = _guess_kind(rel)
        if rel.startswith("docs/"):
            # Served directly from /<subpath> via /raw/main/docs/... with zero duplication
            if size <= MAX_ASSET_BYTES:
                tree_entries.append({"path": rel, "size": size, "kind": kind})
            continue
        if size > MAX_ASSET_BYTES:
            skipped_large.append(rel)
            continue
        dst = raw_root / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(payload)
        tree_entries.append({"path": rel, "size": size, "kind": kind})

    # Render top-level repo documentation files into /docs-root/*.html
    for doc_name, display_title in [
        ("README.md", "README"),
        ("CHANGELOG.md", "Changelog"),
        ("ROADMAP.md", "Roadmap"),
        ("AGENTS.md", "AGENTS.md"),
        ("LICENSE", "License (AGPL-3.0)"),
    ]:
        if doc_name not in tar_members:
            continue
        raw_text = tar_members[doc_name].decode("utf-8", errors="replace")
        stem = Path(doc_name).stem
        out_url = f"/docs-root/{stem}.html"
        root_docs_html[doc_name] = out_url

        if doc_name.endswith(".md"):
            body_inner = _render_markdown(raw_text)
        else:
            body_inner = f"<h1>{html.escape(display_title)}</h1><pre style=\"white-space:pre-wrap;font-size:13px\">{html.escape(raw_text)}</pre>"

        banner = (
            f'<p><a href="/source/">&larr; Back to Source Browser</a> · '
            f'<a href="/raw/main/{html.escape(doc_name)}">View Raw</a> · '
            f'<a href="/releases/latest">Download Torqwave {html.escape(version)}</a></p>'
        )
        rendered = render_page_shell(
            banner + body_inner,
            page_url=out_url,
            title=display_title,
            description=f"Torqwave {display_title} (mirrored on torqwave.c21r.com)",
            version=version,
            section="source",
        )
        dst = assets_dir / out_url.lstrip("/")
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(rendered, encoding="utf-8")

    # Build complete compilable source tarball (includes CMake-required docs/guide, docs/SHORTCUTS.md, docs/screenshots)
    archive_name = f"torqwave-src-{latest_tag}.tar.gz"
    buf = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", fileobj=buf, mtime=0) as gz_out, tarfile.open(fileobj=gz_out, mode="w:") as out_tf:
        for rel in sorted(tar_members):
            if rel.startswith("docs/"):
                keep_doc = (
                    rel.startswith("docs/guide/")
                    or rel.startswith("docs/screenshots/")
                    or rel == "docs/SHORTCUTS.md"
                )
                if not keep_doc:
                    continue
            payload = tar_members[rel]
            info = tarfile.TarInfo(name=f"torqwave-{latest_tag}/{rel}")
            info.size = len(payload)
            info.mode = 0o755 if rel.endswith(".sh") else 0o644
            info.mtime = 0
            out_tf.addfile(info, io.BytesIO(payload))
    archive_bytes = buf.getvalue()
    archive_sha = hashlib.sha256(archive_bytes).hexdigest()
    archive_url = f"/releases/download/{latest_tag}/{archive_name}"
    if len(archive_bytes) <= RELEASE_CHUNK_BYTES:
        rel_asset = f"/_releases/{latest_tag}/{archive_name}"
        dst_arch = assets_dir / rel_asset.lstrip("/")
        dst_arch.parent.mkdir(parents=True, exist_ok=True)
        dst_arch.write_bytes(archive_bytes)
        releases_assets_meta[f"{latest_tag}/{archive_name}"] = {
            "kind": "direct",
            "asset_path": rel_asset,
            "size": len(archive_bytes),
            "sha256": archive_sha,
            "content_type": "application/gzip",
            "attachment": True,
        }
    else:
        safe_slug = re.sub(r"[^A-Za-z0-9._-]+", "_", archive_name)
        base_path = f"/_chunks/releases/{latest_tag}/{safe_slug}"
        chunk_dir = assets_dir / base_path.lstrip("/")
        chunk_dir.mkdir(parents=True, exist_ok=True)
        chunks_meta: list[dict[str, Any]] = []
        for idx in range(0, len(archive_bytes), RELEASE_CHUNK_BYTES):
            cname = f"part-{idx // RELEASE_CHUNK_BYTES:02d}.bin"
            piece = archive_bytes[idx : idx + RELEASE_CHUNK_BYTES]
            (chunk_dir / cname).write_bytes(piece)
            chunks_meta.append({"name": cname, "size": len(piece)})
        manifest = {
            "filename": archive_name,
            "tag": latest_tag,
            "size": len(archive_bytes),
            "sha256": archive_sha,
            "content_type": "application/gzip",
            "chunk_size": RELEASE_CHUNK_BYTES,
            "base_path": base_path,
            "chunks": chunks_meta,
        }
        (chunk_dir / "manifest.json").write_text(json.dumps(manifest, separators=(",", ":")), encoding="utf-8")
        releases_assets_meta[f"{latest_tag}/{archive_name}"] = {
            "kind": "chunked",
            "manifest_path": f"{base_path}/manifest.json",
            "size": len(archive_bytes),
            "sha256": archive_sha,
            "content_type": "application/gzip",
        }
    archive_ok = True

    # Write repo-tree.json for client-side browser
    data_dir = assets_dir / "data"
    data_dir.mkdir(parents=True, exist_ok=True)
    tree_payload = {
        "repo": f"{GITHUB_OWNER}/{GITHUB_REPO}",
        "branch": git_info.get("default_branch", "main"),
        "head_sha": git_info.get("head_sha", ""),
        "head_date": git_info.get("head_date", ""),
        "latest_tag": latest_tag,
        "files_count": len(tree_entries),
        "archive_url": archive_url,
        "archive_bytes": len(archive_bytes),
        "archive_sha256": archive_sha,
        "git_clone_url": f"{SITE_URL}/torqwave.git",
        "wiki_clone_url": f"{SITE_URL}/torqwave.wiki.git",
        "files": tree_entries,
    }
    (data_dir / "repo-tree.json").write_text(json.dumps(tree_payload, separators=(",", ":")), encoding="utf-8")

    # Build interactive /source/index.html
    head_short = (git_info.get("head_sha") or "")[:10]
    head_date = git_info.get("head_date") or ""
    archive_btn = (
        f'<a class="button plain" href="{html.escape(archive_url)}">Source Tarball ({html.escape(_human_bytes(len(archive_bytes)))})</a>'
    )

    source_css = """<style>
.mirror-cmds { display:grid; gap:12px; margin:20px 0 28px; }
.cmd-box { background:var(--panel); border:1px solid var(--line); border-radius:12px; padding:14px 16px; }
.cmd-box label { display:block; font-size:12px; font-weight:700; text-transform:uppercase; letter-spacing:0.06em; color:var(--dim); margin-bottom:6px; }
.cmd-row { display:flex; gap:10px; align-items:center; flex-wrap:wrap; }
.cmd-row code { flex:1; min-width:240px; padding:9px 12px; border-radius:8px; background:var(--code); font-size:13px; overflow-x:auto; white-space:nowrap; }
.copy-btn { cursor:pointer; background:var(--brand-soft); color:var(--brand-hi); border:1px solid rgba(255,92,31,0.35); border-radius:8px; padding:8px 12px; font:600 13px/1 inherit; }
.copy-btn:hover { background:var(--brand); color:#fff; }
.src-bar { display:flex; gap:10px; align-items:center; flex-wrap:wrap; margin:18px 0 12px; }
.src-bar input { flex:1; min-width:220px; padding:9px 12px; border-radius:8px; border:1px solid var(--line-hi); background:var(--panel-solid); color:var(--strong); font:14px/1.4 inherit; }
.crumbs { display:flex; gap:6px; flex-wrap:wrap; align-items:center; font-size:14px; color:var(--dim); margin:10px 0; }
.crumbs a { text-decoration:none; }
.src-table { width:100%; border-collapse:collapse; background:var(--panel); border:1px solid var(--line); border-radius:12px; overflow:hidden; }
.src-table th, .src-table td { padding:9px 14px; border-bottom:1px solid var(--line); text-align:left; font-size:14px; }
.src-table tr:last-child td { border-bottom:none; }
.src-table tr:hover td { background:var(--panel-hi); }
.src-table .sz { text-align:right; color:var(--dim); font-family:ui-monospace,SFMono-Regular,Menlo,monospace; font-size:12.5px; white-space:nowrap; }
.viewer { margin-top:16px; background:var(--panel); border:1px solid var(--line); border-radius:12px; overflow:hidden; }
.viewer-head { display:flex; justify-content:space-between; align-items:center; gap:12px; flex-wrap:wrap; padding:12px 16px; border-bottom:1px solid var(--line); background:var(--panel-hi); }
.viewer pre { margin:0; padding:16px; overflow:auto; max-height:72vh; font:13px/1.55 ui-monospace,SFMono-Regular,Menlo,monospace; background:var(--shot); color:var(--strong); }
.viewer img { display:block; max-width:100%; margin:16px auto; }
</style>"""

    source_body = f"""<div class="hero" style="padding-bottom:18px">
  <div class="hero-badge">Git Mirror · {html.escape(head_short)} · {html.escape(head_date)} · {len(tree_entries):,} files</div>
  <h1>Torqwave <span>Source Mirror</span></h1>
  <p class="tag">Full static Git HTTP repository mirror, source browser, and downloadable archives on c21r.com.</p>
  <div class="actions">
    <a class="button primary" href="/releases/latest">Download {html.escape(version)} Binaries</a>
    {archive_btn}
    <a class="button plain" href="/docs-root/README.html">README</a>
    <a class="button plain" href="/docs-root/CHANGELOG.html">Changelog</a>
    <a class="button plain" href="/docs-root/ROADMAP.html">Roadmap</a>
    <a class="button plain" href="/docs-root/LICENSE.html">AGPL-3.0 License</a>
  </div>
</div>

<section>
  <h2>Clone via Git</h2>
  <p class="lede">Full commit history ({len(git_info.get("branches") or [])} branches, {len(git_info.get("tags") or [])} tags, {_human_bytes(int(git_info.get("total_bytes") or 0))}) served directly from Cloudflare edge CDN over standard Git HTTP.</p>
  <div class="mirror-cmds">
    <div class="cmd-box">
      <label>Clone Torqwave Repository</label>
      <div class="cmd-row">
        <code id="cmd-clone">git clone {SITE_URL}/torqwave.git</code>
        <button class="copy-btn" data-copy="cmd-clone">Copy</button>
      </div>
    </div>
    <div class="cmd-box">
      <label>Clone Torqwave Wiki ({_human_bytes(int(wiki_git_info.get("total_bytes") or 0))})</label>
      <div class="cmd-row">
        <code id="cmd-wiki">git clone {SITE_URL}/torqwave.wiki.git</code>
        <button class="copy-btn" data-copy="cmd-wiki">Copy</button>
      </div>
    </div>
    <div class="cmd-box">
      <label>Transparent Git Redirect (Optional)</label>
      <div class="cmd-row">
        <code id="cmd-inst">git config --global url."{SITE_URL}/git/torqwave.git".insteadOf "https://github.com/{GITHUB_OWNER}/{GITHUB_REPO}.git"</code>
        <button class="copy-btn" data-copy="cmd-inst">Copy</button>
      </div>
    </div>
  </div>
</section>

<section id="browser">
  <h2>Browse Repository Tree (<code>main</code>)</h2>
  <div class="src-bar">
    <input id="src-filter" type="search" placeholder="Filter files by path (e.g. Source/, TorqCore/, CMakeLists.txt)...">
  </div>
  <div class="crumbs" id="src-crumbs"></div>
  <div id="src-view">Loading repository index...</div>
</section>

<script>
(function () {{
  for (const btn of document.querySelectorAll(".copy-btn")) {{
    btn.addEventListener("click", async () => {{
      const el = document.getElementById(btn.dataset.copy);
      if (!el) return;
      try {{
        await navigator.clipboard.writeText(el.textContent);
        const orig = btn.textContent;
        btn.textContent = "Copied";
        setTimeout(() => (btn.textContent = orig), 1400);
      }} catch (_) {{}}
    }});
  }}

  const crumbsEl = document.getElementById("src-crumbs");
  const viewEl = document.getElementById("src-view");
  const filterEl = document.getElementById("src-filter");
  let allFiles = [];

  function fmtSize(n) {{
    if (n < 1024) return n + " B";
    if (n < 1048576) return (n / 1024).toFixed(1) + " KB";
    return (n / 1048576).toFixed(1) + " MB";
  }}

  function esc(s) {{
    return s.replace(/[&<>"]/g, c => ({{"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}})[c]);
  }}

  function setQuery(params) {{
    const u = new URL(location.href);
    u.search = "";
    for (const [k, v] of Object.entries(params)) {{
      if (v) u.searchParams.set(k, v);
    }}
    history.pushState(null, "", u.toString());
    render();
  }}

  function renderCrumbs(pathStr, isFile) {{
    const parts = pathStr ? pathStr.split("/").filter(Boolean) : [];
    let html = '<a href="/source/" data-dir="">torqwave</a>';
    let acc = "";
    parts.forEach((p, idx) => {{
      acc = acc ? acc + "/" + p : p;
      const last = idx === parts.length - 1;
      if (last && isFile) {{
        html += ' / <strong>' + esc(p) + '</strong>';
      }} else {{
        html += ' / <a href="?dir=' + encodeURIComponent(acc) + '" data-dir="' + esc(acc) + '">' + esc(p) + '</a>';
      }}
    }});
    crumbsEl.innerHTML = html;
    for (const a of crumbsEl.querySelectorAll("a[data-dir]")) {{
      a.addEventListener("click", e => {{
        e.preventDefault();
        filterEl.value = "";
        setQuery({{ dir: a.dataset.dir }});
      }});
    }}
  }}

  async function renderFile(filePath) {{
    const entry = allFiles.find(f => f.path === filePath);
    renderCrumbs(filePath, true);
    if (!entry) {{
      viewEl.innerHTML = '<p>File not found in mirrored tree: <code>' + esc(filePath) + '</code></p>';
      return;
    }}
    const rawUrl = "/raw/main/" + filePath.split("/").map(encodeURIComponent).join("/");
    const parentDir = filePath.includes("/") ? filePath.slice(0, filePath.lastIndexOf("/")) : "";
    let bodyHtml = "";
    if (entry.kind === "image") {{
      bodyHtml = '<img src="' + rawUrl + '" alt="' + esc(filePath) + '">';
    }} else if (entry.kind === "audio") {{
      bodyHtml = '<div style="padding:20px"><audio controls src="' + rawUrl + '" style="width:100%"></audio></div>';
    }} else if (entry.kind === "text" && entry.size <= 1500000) {{
      viewEl.innerHTML = '<div class="viewer"><div class="viewer-head"><strong>' + esc(filePath) + '</strong></div><pre>Loading file...</pre></div>';
      try {{
        const r = await fetch(rawUrl);
        const txt = await r.text();
        bodyHtml = '<pre>' + esc(txt) + '</pre>';
      }} catch (err) {{
        bodyHtml = '<pre>Failed to load file: ' + esc(String(err)) + '</pre>';
      }}
    }} else {{
      bodyHtml = '<div style="padding:20px"><p>Binary or large file (' + fmtSize(entry.size) + '). <a class="button primary" href="' + rawUrl + '">Download Raw File</a></p></div>';
    }}
    viewEl.innerHTML =
      '<div class="viewer"><div class="viewer-head">' +
      '<div><strong>' + esc(filePath) + '</strong> <span style="color:var(--dim);font-size:13px">(' + fmtSize(entry.size) + ')</span></div>' +
      '<div style="display:flex;gap:10px">' +
      '<a class="copy-btn" style="text-decoration:none" href="?dir=' + encodeURIComponent(parentDir) + '" id="back-dir">Up</a>' +
      '<a class="copy-btn" style="text-decoration:none" href="' + rawUrl + '">Raw</a>' +
      '</div></div>' + bodyHtml + '</div>';
    const up = document.getElementById("back-dir");
    if (up) {{
      up.addEventListener("click", e => {{
        e.preventDefault();
        setQuery({{ dir: parentDir }});
      }});
    }}
  }}

  function renderDir(dirPath, query) {{
    renderCrumbs(dirPath, false);
    const q = (query || "").trim().toLowerCase();
    if (q) {{
      const matches = allFiles.filter(f => f.path.toLowerCase().includes(q)).slice(0, 200);
      if (!matches.length) {{
        viewEl.innerHTML = '<p>No files matching <code>' + esc(q) + '</code>.</p>';
        return;
      }}
      let rows = matches.map(f =>
        '<tr><td><a href="?file=' + encodeURIComponent(f.path) + '" data-file="' + esc(f.path) + '">' + esc(f.path) + '</a></td><td class="sz">' + fmtSize(f.size) + '</td></tr>'
      ).join("");
      viewEl.innerHTML = '<table class="src-table"><thead><tr><th>Path (' + matches.length + ' shown)</th><th class="sz">Size</th></tr></thead><tbody>' + rows + '</tbody></table>';
      bindTableClicks();
      return;
    }}

    const prefix = dirPath ? dirPath + "/" : "";
    const subdirs = new Map();
    const files = [];
    for (const f of allFiles) {{
      if (prefix && !f.path.startsWith(prefix)) continue;
      const rest = prefix ? f.path.slice(prefix.length) : f.path;
      const slash = rest.indexOf("/");
      if (slash !== -1) {{
        const dname = rest.slice(0, slash);
        subdirs.set(dname, (subdirs.get(dname) || 0) + 1);
      }} else {{
        files.push({{ name: rest, path: f.path, size: f.size }});
      }}
    }}

    const dirRows = Array.from(subdirs.entries())
      .sort((a, b) => a[0].localeCompare(b[0]))
      .map(([name, cnt]) => {{
        const target = dirPath ? dirPath + "/" + name : name;
        return '<tr><td><strong><a href="?dir=' + encodeURIComponent(target) + '" data-dir="' + esc(target) + '">' + esc(name) + '/</a></strong></td><td class="sz">' + cnt + ' files</td></tr>';
      }});

    const fileRows = files
      .sort((a, b) => a.name.localeCompare(b.name))
      .map(f =>
        '<tr><td><a href="?file=' + encodeURIComponent(f.path) + '" data-file="' + esc(f.path) + '">' + esc(f.name) + '</a></td><td class="sz">' + fmtSize(f.size) + '</td></tr>'
      );

    const parentRow = dirPath
      ? '<tr><td><a href="?dir=' + encodeURIComponent(dirPath.includes("/") ? dirPath.slice(0, dirPath.lastIndexOf("/")) : "") + '" data-dir="' + esc(dirPath.includes("/") ? dirPath.slice(0, dirPath.lastIndexOf("/")) : "") + '">../</a></td><td class="sz"></td></tr>'
      : '';

    viewEl.innerHTML = '<table class="src-table"><thead><tr><th>Name</th><th class="sz">Size</th></tr></thead><tbody>' + parentRow + dirRows.join("") + fileRows.join("") + '</tbody></table>';
    bindTableClicks();
  }}

  function bindTableClicks() {{
    for (const a of viewEl.querySelectorAll("a[data-dir]")) {{
      a.addEventListener("click", e => {{
        e.preventDefault();
        setQuery({{ dir: a.dataset.dir }});
      }});
    }}
    for (const a of viewEl.querySelectorAll("a[data-file]")) {{
      a.addEventListener("click", e => {{
        e.preventDefault();
        setQuery({{ file: a.dataset.file }});
      }});
    }}
  }}

  function render() {{
    const sp = new URLSearchParams(location.search);
    const file = sp.get("file");
    const dir = (sp.get("dir") || "").replace(/^\\/+|\\/+$/g, "");
    if (file && !filterEl.value.trim()) {{
      renderFile(file);
    }} else {{
      renderDir(dir, filterEl.value);
    }}
  }}

  filterEl.addEventListener("input", () => render());
  window.addEventListener("popstate", () => render());

  fetch("/data/repo-tree.json")
    .then(r => r.json())
    .then(data => {{
      allFiles = data.files || [];
      render();
    }})
    .catch(err => {{
      viewEl.innerHTML = '<p>Failed to load repository index: ' + esc(String(err)) + '</p>';
    }});
}})();
</script>"""

    source_html = render_page_shell(
        source_body,
        page_url="/source/index.html",
        title="Source & Git Mirror",
        description="Browse Torqwave C++20 source code, download source archives, or clone via Git Smart HTTP from torqwave.c21r.com.",
        version=version,
        section="source",
        wide=True,
        extra_head_html=source_css,
    )
    dst_src = assets_dir / "source" / "index.html"
    dst_src.parent.mkdir(parents=True, exist_ok=True)
    dst_src.write_text(source_html, encoding="utf-8")

    return root_docs_html, {
        "files_count": len(tree_entries),
        "skipped_large": skipped_large,
        "archive_ok": archive_ok,
        "archive_name": archive_name if archive_ok else "",
        "archive_bytes": len(archive_bytes) if archive_ok else 0,
    }


def write_404_page(assets_dir: Path, version: str) -> None:
    body = """<div class="hero">
  <div class="hero-badge">404 · Not Found</div>
  <h1>Page Not <span>Found</span></h1>
  <p class="sub">That path does not exist on the Torqwave mirror. Try the homepage, releases and downloads, user guide, wiki, or source browser.</p>
  <div class="actions">
    <a class="button primary" href="/">Torqwave Home</a>
    <a class="button plain" href="/releases/latest">Download Latest</a>
    <a class="button plain" href="/source/">Source &amp; Git Mirror</a>
    <a class="button plain" href="/wiki/">Wiki</a>
  </div>
</div>"""
    rendered = render_page_shell(
        body,
        page_url="/404.html",
        title="Page Not Found",
        description="Page not found on torqwave.c21r.com",
        version=version,
        wide=True,
    )
    (assets_dir / "404.html").write_text(rendered, encoding="utf-8")


def write_build_output_v1() -> None:
    OUTPUT_V1.mkdir(parents=True, exist_ok=True)
    BUNDLE_DIR.mkdir(parents=True, exist_ok=True)

    root_cfg = {
        "producer": {"name": "c21r-mirror", "version": "1.0.0"},
        "buildContext": {"isPreview": False},
    }
    (OUTPUT_V1 / "config.json").write_text(json.dumps(root_cfg, indent=2) + "\n", encoding="utf-8")

    worker_cfg = {
        "name": WORKER_NAME,
        "compatibilityDate": "2026-12-11",
        "workersDev": True,
        "domains": ["torqwave.c21r.com"],
        "assets": {
            "htmlHandling": "auto-trailing-slash",
            "notFoundHandling": "none",
            "runWorkerFirst": [
                "/git/*",
                "/torqwave/info/refs",
                "/torqwave/HEAD",
                "/torqwave/objects/*",
                "/cantkow/*",
                "/Cantkow/*",
                "/BobClawblaw/*",
                "/bobclawblaw/*",
                "/releases/latest",
                "/releases/latest/*",
                "/releases/download/*",
                "/downloads",
                "/downloads/*",
                "/blob/*",
                "/tree/*",
                "/raw/*",
                "/wiki",
                "/wiki/*",
                "/_chunks/*",
            ],
        },
        "env": {
            "ASSETS": {"type": "assets"},
        },
        "observability": {
            "enabled": True,
            "traces": {"enabled": True},
        },
        "manifest": {
            "type": "complete",
            "mainModule": "worker.js",
            "modules": {
                "worker.js": {"type": "esm"},
            },
        },
    }
    (WORKER_OUT / "worker.config.json").write_text(json.dumps(worker_cfg, indent=2) + "\n", encoding="utf-8")
    shutil.copy2(WORKER_DIR / "worker.js", BUNDLE_DIR / "worker.js")


def audit_assets(assets_dir: Path) -> tuple[int, int, int]:
    file_count = 0
    total_bytes = 0
    max_file_bytes = 0
    oversized: list[tuple[str, int]] = []
    for p in assets_dir.rglob("*"):
        if not p.is_file():
            continue
        sz = p.stat().st_size
        file_count += 1
        total_bytes += sz
        if sz > max_file_bytes:
            max_file_bytes = sz
        if sz > 25 * 1024 * 1024:
            oversized.append((str(p.relative_to(assets_dir)), sz))
    if oversized:
        raise RuntimeError(f"Found {len(oversized)} assets exceeding Cloudflare 25 MiB limit: {oversized[:5]}")
    if file_count >= 20000:
        raise RuntimeError(f"Asset file count ({file_count}) reaches/exceeds Workers Free 20,000 file limit!")
    return file_count, total_bytes, max_file_bytes


def main() -> int:
    parser = argparse.ArgumentParser(description="Build Torqwave Cloudflare Workers mirror (torqwave.c21r.com)")
    parser.add_argument("--sync", action="store_true", help="Refresh bare git mirrors, wiki, and latest GitHub release assets before building")
    parser.add_argument("--tag", default=None, help="Override release tag to sync (default: latest release)")
    args = parser.parse_args()

    bare_main = CACHE_DIR / "torqwave.git"
    bare_wiki = CACHE_DIR / "torqwave.wiki.git"
    if args.sync or not bare_main.is_dir() or not (CACHE_DIR / "releases.json").is_file():
        sync_upstream_cache(latest_tag_override=args.tag)

    t0 = time.time()
    if ASSETS_DIR.exists():
        shutil.rmtree(ASSETS_DIR)
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)

    # Extract HEAD tree of torqwave.git into memory once (fast, ~400 MB)
    branch = _default_branch(bare_main)
    print(f"Extracting HEAD tree ({branch}) from {bare_main} ...")
    tar_res = _run_git(bare_main, "archive", "--format=tar", branch, text=False)
    tar_members: dict[str, bytes] = {}
    with tarfile.open(fileobj=io.BytesIO(tar_res.stdout), mode="r:") as tf:
        for member in tf.getmembers():
            if not member.isfile():
                continue
            rel = member.name.removeprefix("./").lstrip("/")
            if not rel or rel.startswith("/") or ".." in Path(rel).parts:
                continue
            fobj = tf.extractfile(member)
            if fobj is not None:
                tar_members[rel] = fobj.read()
    print(f"Loaded {len(tar_members):,} files from {branch}.")

    print("1/5 Building docs/ website ...")
    version, docs_html_map = build_docs_site(tar_members, ASSETS_DIR)

    print("2/5 Building static CDN Git HTTP mirrors ...")
    repack_cache = CACHE_DIR / "repacked"
    repack_cache.mkdir(parents=True, exist_ok=True)
    git_info = build_dumb_git_bundle(bare_main, repack_cache, ASSETS_DIR / "torqwave.git", "torqwave")
    wiki_git_info = build_dumb_git_bundle(bare_wiki, repack_cache, ASSETS_DIR / "torqwave.wiki.git", "torqwave.wiki")

    print("3/5 Packaging releases and direct downloads ...")
    latest_tag, releases_assets_meta, releases = build_releases_and_downloads(ASSETS_DIR, version)

    print("4/5 Rendering GitHub Wiki mirror ...")
    wiki_map = build_wiki_mirror(bare_wiki, ASSETS_DIR, version)

    print("5/5 Exporting source browser, top-level docs, and source tarball ...")
    root_docs_html, src_summary = build_source_mirror(
        tar_members, ASSETS_DIR, version, latest_tag, git_info, wiki_git_info, releases_assets_meta
    )
    write_404_page(ASSETS_DIR, version)

    mirror_meta = {
        "updated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "site_url": SITE_URL,
        "version": version,
        "latest_tag": latest_tag,
        "releases_count": len(releases),
        "git_repos": {
            "torqwave": "torqwave",
            "torqwave.wiki": "torqwave.wiki",
        },
        "git_info": {
            "torqwave": git_info,
            "torqwave.wiki": wiki_git_info,
        },
        "releases_assets": releases_assets_meta,
        "wiki_pages": wiki_map,
        "docs_html": docs_html_map,
        "root_docs_html": root_docs_html,
        "source_summary": src_summary,
    }
    (ASSETS_DIR / "data" / "mirror-meta.json").write_text(
        json.dumps(mirror_meta, separators=(",", ":")), encoding="utf-8"
    )
    # Empty .assetsignore overrides cf's default ignore list so no mirrored repo files are silently skipped
    (ASSETS_DIR / ".assetsignore").write_text("", encoding="utf-8")

    write_build_output_v1()
    fcount, total_bytes, max_bytes = audit_assets(ASSETS_DIR)
    elapsed = time.time() - t0
    print("")
    print(f"Torqwave mirror build complete in {elapsed:.1f}s:")
    print(f"  Output:       {OUTPUT_V1}")
    print(f"  Version/Tag:  {version} ({latest_tag}), {len(releases)} release pages")
    print(f"  Wiki pages:   {len(wiki_map)}")
    print(f"  Git packs:    torqwave.git={git_info['pack_count']} ({_human_bytes(git_info['total_bytes'])}), wiki={wiki_git_info['pack_count']}")
    print(f"  Source tar:   {src_summary['archive_name']} ({_human_bytes(src_summary['archive_bytes'])})")
    print(f"  Total assets: {fcount:,} files, {_human_bytes(total_bytes)} (max file {_human_bytes(max_bytes)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
