---
layout: default
title: "Release Marketing Kits"
description: "Announcement copy, 1600x900 X graphics, 1080x1350 Instagram carousels, and per-page Open Graph social cards for every Torqwave release."
section: releases
card: assets/cards/releases.png
card_alt: "Torqwave 0.25.1 Release Marketing Kits card: X graphics, Instagram carousels, announcement copy, and per-page social share cards."
---
# Release Marketing Kits (`docs/releases/`)

Every Torqwave release stores its marketing copy, comparison & social graphics, per-page social share cards, and optional announcement tracking in `docs/releases/<version>/`:

```text
docs/releases/<version>/
├── ANNOUNCEMENT.md      # Full Markdown reference (long post, verified 280-char thread, Instagram caption & alt texts)
├── manifest.json        # Release date, matrix score, generated asset list, and optional X / Instagram posting status
├── cards/               # Per-page 1600x900 Open Graph / X social cards mirrored to docs/assets/cards/
├── x/                   # Numbered 1600x900 PNGs + pure plaintext post-long.txt and post-thread.txt (zero Markdown)
└── instagram/           # 7-slide 1080x1350 carousel (slides.html + slide-1.png..slide-7.png) + pure plaintext caption.txt
```

## Generating a Release Kit

1. Add/update the comparison snapshot in `docs/compare/data/snapshots/<version>.json` (including `hero_tagline` and `hero_cards`).
2. Run the pipeline script:

```bash
python3 Scripts/release_kit.py --version <version> --open
```

Or include it directly during macOS release packaging:

```bash
bash Scripts/package.sh --jobs 8 --release-kit
```

3. Visually inspect the generated graphics in `docs/releases/<version>/x/` and `docs/releases/<version>/instagram/`.
4. Posting to X.com and Instagram is optional; when posted, record the post URL and `"posted": true` in `docs/releases/<version>/manifest.json`.
