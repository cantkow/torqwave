---
layout: default
title: "Community Campaigns"
description: "Targeted, rule-respecting outreach plans for ten audio production communities, built only on verified product facts and verified community data."
---
# Community Campaigns: Audio Production, Audition-Replacement & Audacity-User Outreach

Plan date: 2026-12-01 (initial ten audio-production communities, Torqwave 0.25.1 at HEAD `07030a41`).
Positioning addendum: 2026-12-30 (Adobe Audition replacement + Audacity userbase channels, Torqwave 0.29.0).

**Verification standard.** Every number, rule, and product claim in this document was checked on 2026-12-01. Product claims were checked against the source code, tests, and docs in this repository. Community figures and rules were read directly from each community's own pages. Anything that could not be checked is listed under [Not verified: do not claim](#7-not-verified-do-not-claim) and does not appear in any campaign copy. Re-check community rules by hand on the day you post, because moderators change them.

---

## 1. Starting Point (GitHub API, 2026-12-01)

| Metric | Value |
|---|---|
| Stars / forks / open issues | 74 / 3 / 1 |
| Downloads, all assets: v0.25.1 / v0.25.0 / v0.24.3 | 9 / 22 / 19 |
| Top referrer, last 14 days | `news.ycombinator.com`: 869 views, 776 unique visitors |
| Audio community referrers, last 14 days | None in the top 10 |

Developers have found Torqwave through Hacker News. Musicians have not found it yet.

---

## 2. The Ten Communities

Communities report different metrics, so a single cross-site ranking would not be accurate. Traffic estimates from third-party services could not be verified and are left out. The table groups communities by the kind of figure each one publishes.

| Community | Verified size (as displayed, 2026-12-01) | Core audience | Phase |
|---|---|---|---|
| **KVR Audio** | 693,414 members, 6,699,185 posts, 414,267 topics | Plug-in users and developers | 1 |
| **HomeRecording.com** | 176,251 members, 4,338,838 messages, 376,502 threads | Project-studio musicians | 3 |
| **ModWiggler** | 55,022 members, 3,953,960 posts, 204,159 topics | Modular synth users | 2 |
| **Elektronauts** | 49,199 users, 2,568,061 posts; 4,517 active users and 19,496 posts in the last 30 days | Groovebox and hardware producers | 2 |
| **Reddit production cluster** | Weekly visitors: r/musicproduction 157K, r/FL_Studio 123K, r/ableton 97K, r/WeAreTheMusicMakers 84K. Relabelled figures: r/audioengineering "164K samples per second", r/edmproduction "88K knob twisters", r/linuxaudio "19K Penguins in Headphones" | Hobbyist and bedroom producers | 1 to 3 (per sub) |
| **Freesound.org** | 744,505 sounds in the library; the forum's "Production Techniques, Music Gear, Tips and Tricks" board has 1,338 threads and 7,153 posts | Sound designers, field recordists | 2 |
| **VI-Control** | No site-wide statistics shown to guests | Film, TV, and game composers | 2 |
| **Gearspace** | Not verified: automated visits get an anti-bot check | Professional engineers | 3 |
| **Cockos REAPER Forum** | Not verified: automated visits get an anti-bot check | REAPER power users | 3 |
| **Sound On Sound forum** | No statistics found on the forum pages | Serious home-studio and UK/EU engineers | 3 |

**Strong-fit smaller channel:** LinuxMusicians.com (8,518 members, 167,382 posts, 18,548 topics). It has a "Marketplace" board ("hardware or software, Free or proprietary, go wild!") and a "Linux Music News" board.

---

## 3. Verified Product Facts (the only claims campaigns may use)

| Area | Verified claim | Evidence |
|---|---|---|
| Pillars | Free, open source (AGPL-3.0), no account, no subscription | [LICENSE](https://github.com/cantkow/torqwave/blob/main/LICENSE), [README](https://github.com/cantkow/torqwave/blob/main/README.md) |
| Zero telemetry | Network code is used only by the optional Ask Torq client, which is off by default (`enabled = false`), and by links the user clicks. No update checks, telemetry, or downloads. | `Source/AiClient.h`, `Source/AiClient.cpp`, `Source/GuideView.cpp` |
| Spectral repair | Heal (box, lasso, brush), Remove Hum (50/60 Hz plus harmonics), Click and Pop Repair, Repair Clipping, Reduce Reverb, Noise Reduction (print-based), Adaptive Noise Reduction (no noise print), Dialogue Isolation (classic DSP, not machine learning), Mouth De-click, De-crackle, Wow and Flutter, De-plosive, Breath Control | `Source/MainComponent.cpp` menus; restoration test suites |
| Delivery | Meet Delivery Spec: EBU R128 (-23 LUFS ±0.5, -1 dBTP), ATSC A/85 (-24 LUFS ±2, -2 dBTP), Online -16 and -14, or a custom spec; adds a true-peak limiter only when gain alone would exceed the ceiling | `Source/Delivery.cpp`, `Source/Delivery.h` |
| Batch | Sample rate (keep, 44.1, 48, 88.2, 96, 192 kHz), channels (keep, mono, stereo), bit depth (keep, 16, 24, 32-bit float), peak or loudness normalization or delivery spec, WAV/AIFF/FLAC/MP3/AAC output | `Source/Batch.h`, `Tests/BatchTests.cpp` |
| WAV markers | Writes RIFF `cue ` points with `LIST adtl` labels and regions, also at 32-bit float; a test shows markers survive batch conversion to 48 kHz 32-bit float | `TorqCore/src/audio/codecs/WavCodec.cpp`, `Tests/BatchTests.cpp` |
| Plug-in hosting | VST3, AU, CLAP 1.2, LV2 (macOS and Linux); scans run in a separate worker process | `Source/PluginScanner.h`, `ThirdParty/clap` |
| Plug-in audit | 1,050 plug-ins tested on macOS arm64 with 0.25.0-preview: 954 working, 96 not (59 Intel-only, 22 timeouts, 14 initialization failures, 1 crash). Kontakt 8 VST3 and AU passed the deep sweep. Kontakt 7 VST3 crashed in that sweep but passed 7/7 standalone deep runs with the current build on 2026-12-01 (native editor opened, clean exit). | [plugin-audit-025.json](../verification/plugin-audit-025.json) |
| Composer tools | Docked video panel following the playhead; Find Cuts and Save Sound into Video need an ffmpeg the user installs; 5.1 and 7.1 surround with ITU-R BS.775 fold-down; Grand-Staff score with MusicXML 3.1 export | `Source/Video.h`, `Source/Ffmpeg.cpp`, `Source/Surround.h`, `Source/Notation.cpp` |
| Instruments | Torqwave Synth: 9 oscillators, 478 parameters, 3,685 factory patches, Decrypt audio-to-patch | `Source/WaveSynth.h`, `Tests/WaveSynthTests.cpp`, `Source/WaveSynthPatch*.cpp` |
| Recording | Loop recording into takes, punch in/out, take comping; Audio-to-MIDI (melody and drums) | `Source/SessionRecording.h`, `Source/Session.h`, `Source/AudioToMidi.h` |
| Kit import | Maschine (`.mxgrp`), Battery 4 (`.nbkt`), MPC (`.xpm` Drum and Keygroup) | `Source/MaschineKit.h`, `Source/BatteryKit.h`, `Source/MpcKit.h` |
| Sound library | UCS library indexes only folders you add, using UCS v8.2.1 categories; no network | `Source/SoundLibrary.h` |
| Linux audio | ALSA backend; PipeWire and PulseAudio are reached only through their ALSA plug-ins | `TorqCore/src/audio/hal/AlsaHal.cpp` |
| File handling | Opens files passed as absolute paths on the command line and through macOS open-document events; Save writes back in place in the same format and bit depth | `TorqCore/src/framework/TorqFramework.cpp`, `Source/Main.cpp`, `Source/MainComponent.cpp` |
| Audacity comparison & shortcuts (added 2026-12-30) | Side-by-side comparison vs. Audacity 4.0.2 cited from first-party docs (`docs/vs-audacity/`); `Audacity-Style Keys` key set shipped in `0.29.0` mapping `R`, `L`, `Shift-L`, `Option-Shift-L`, `Cmd-1/3/F/L/R/B/I`, `Z`, `Shift-Cmd-I`, `Shift-Cmd-U` | `docs/vs-audacity/index.html`, `Source/MainComponent.cpp`, `Scripts/check_commands.py` |
| Repair & loudness demos | Synthetic before/after repair and loudness clips with measurements (Clicks, Hiss, Mains hum, Spectral Recovery, Loudness) in `docs/quality/` (note: rendered from built-in instruments, not real field/voice recordings) | `docs/quality/index.html`, `docs/quality/facts.json` |
| Security & fuzzing (0.29.0) | 32.87B+ ASan+UBSan parser fuzz executions across 10 targets (12/12 fixed, 0 open crashes); `Scripts/variant_hunt.py` (0 findings across 548 C/C++ files); `10/10` ASan+UBSan security invariants; SHA-pinned CI security gate | `docs/FUZZING.md`, `VERIFICATION.md`, `Scripts/variant_hunt.py` |

**Limitations every campaign must state where relevant:**
- 0.26.x is in Feature Lock on the road to 1.0.0 (dogfooding and polishing rough edges before 1.0.0).
- macOS build is signed ad hoc and not notarized. The Windows build is unsigned, so SmartScreen warns.
- Windows and Linux builds are verified via headless test suites across every release, though Win32/X11 desktop GUIs have not had extended hand-testing on physical hardware yet.
- 32-bit plug-ins, AAX, AAF/OMF/Pro Tools session interchange, native JACK backend, and bundled ffmpeg are not included (clean-room 64-bit VST2, VST3, AU, CLAP 1.2, and LV2 are hosted).
- The 1,050-plug-in audit covers macOS arm64 only.

---

## 4. Rules for Every Campaign

1. **Posted by a person, under the developer's name.** Say "I'm the developer" in the first line. No sockpuppets, paid posters, or vote coordination.
2. **Every post carries the pillars:** zero telemetry and zero tracking, free, open-source AGPL-3.0, no account, no subscription.
3. **State the limitations** from §3 that matter to that audience.
4. **No tracking in campaigns:** no UTM tags or analytics scripts. Measure with §6.
5. **One thread per community, then stay in it.** Reply for at least 72 hours, move bug reports into GitHub issues, and post the issue links back in the thread.
6. **Trademarks:** Kontakt, Maschine, Battery, and MPC belong to their owners. Torqwave is not affiliated and ships none of their content.
7. **Brand mark (AGENTS.md §4):** graphics use white "TORQ" and Hot Orange `#ff5c1f` "WAVE". Reuse `docs/releases/0.25.1/` assets.

---

## 5. Campaigns

### Audition-Replacement & Audacity-User Channels (Addendum, verified 2026-12-30)

Torqwave originally started as a modern-day, zero-subscription Adobe Audition replacement while catering directly to the free-tools userbase of Audacity, and grew into a full multitrack DAW. The channels below reach people looking for a single-file audio editor, podcast/voiceover cleanup tool, field-recording editor, Adobe Audition replacement, or zero-telemetry Audacity alternative, highlighting both built-in **Audition-Style Keys** and **Audacity-Style Keys** and linking to [Torqwave vs. Audacity](../vs-audacity/) and [Compare vs 15 Editors & DAWs](../compare/).

#### AlternativeTo (Phase 1, high search intent)

- **Audience:** users actively searching for "Audacity alternative", "free open-source audio editor", and "offline audio editor".
- **Verified posting path (2026-12-30):** `alternativeto.net/software/audacity/` lists 100+ crowd-sourced alternatives (such as Tenacity, ocenaudio, REAPER, Cakewalk) and includes an **"Add Alternatives"** submission flow.
- **Hook:** free, open-source (AGPL-3.0), native C++20 offline alternative to Audacity for macOS, Windows, and Linux with built-in spectral Heal, loudness delivery spec, folder batch processing, and full multitrack DAW mode. Zero telemetry, no companion store, no account.
- **Link targets:** GitHub repository, `https://torqwave.c21r.com/vs-audacity/`.
- **Caveats to include in listing description:** pre-1.0 (`0.29.0`), installers currently unsigned/ad-hoc, no Nyquist/scripting API yet.

#### Podcasting: `r/podcasting` (Phase 2 / post-signing for general push)

- **Audience:** podcasters cleaning up speech, breaths, plosives, hum, and room noise, then hitting -16 LUFS.
- **Verified rule (2026-12-30):** standalone self-promotion posts are banned; sharing is restricted to moderator-posted weekly megathreads. Always re-check the sidebar on posting day.
- **Hook:** fast single-file podcast cleanup without subscriptions or telemetry: spectrogram Heal (box/lasso/brush for coughs and chair squeaks), Mouth De-click, De-plosive, Breath Control, Adaptive Noise Reduction, Dialogue Isolation, and one-step **Meet Delivery Spec** (Online -16 LUFS / EBU R128 with true-peak limiting).
- **Important timing caveat:** non-technical podcasters hit real friction with unsigned macOS Gatekeeper / Windows SmartScreen prompts. Keep early mentions factual inside relevant troubleshooting/weekly threads with explicit first-launch steps, and hold any broader push until desktop installers are signed/notarized.

#### Voiceover & Narration: `r/VoiceActing` (Phase 2 / weekly thread only)

- **Audience:** voice actors and audiobook narrators recording clean speech takes and removing mouth clicks, breaths, and hum.
- **Verified rule (2026-12-30):** strict "No Services / No Ads" policy on the main feed; project sharing is restricted to recurring threads (such as Friday "Almost Anything Goes"). Do not post standalone promos.
- **Hook:** offline, free, zero-telemetry voice cleanup (Mouth De-click, Breath Control, De-plosive, Remove Hum, Adaptive NR, Loudness Statistics, Meet Delivery Spec), plus **Audacity-Style Keys** (built into `0.29.0`) so `R`, `Cmd/Ctrl-L` (silence), `Z` (zero crossings), and `Cmd/Ctrl-R` (repeat last effect) work immediately.

#### Field Recording: `r/fieldrecording` (Phase 2, monthly "Share Mine" thread)

- **Audience:** field recordists editing location recordings, removing wind/hum/clicks, and organizing SFX libraries.
- **Verified rule (2026-12-30):** Rule 2 ("No self-promotion outside of the Share Mine Post") bans standalone tool/software posts on the main feed; software announcements must go exclusively inside the pinned monthly **"Share Mine"** thread.
- **Hook:** offline spectrogram editing with box/lasso/brush spectral Heal, batch folder conversion that preserves RIFF `cue ` markers and `LIST adtl` regions (including 32-bit float WAV), and a fast local **UCS v8.2.1 Sound Library** browser.
- **Caveat to state:** current before/after demos in `docs/quality/` are synthetic renders from built-in instruments, not real location recordings.

#### Open Source, FOSS & Developer Discovery (`Show HN`, `r/opensource`, `r/FOSS`, `r/audacity`)

- **Hacker News (`Show HN`, Phase 2 or 1.0.0 milestone):**
  - **Verified guidelines (2026-12-30, `news.ycombinator.com/showhn.html`):** must link something people can try out directly (GitHub repo or app page, not a marketing/signup page); routine minor version bumps are off-topic (save for a major milestone such as `1.0.0` or a substantial architectural milestone); title starts with `Show HN:`, plain non-hype language, personal account, seed the first comment with the true origin story ("started as a modern-day offline Adobe Audition replacement catering to Audacity users too, grew into a zero-JUCE C++20 editor + DAW"), never solicit upvotes.
- **`r/opensource` / `r/FOSS` (Phase 2):**
  - **Verified rule context (2026-12-30):** raw marketing link-dumps are removed as spam; technical engineering write-ups and genuine developer discussion are welcomed when affiliation is disclosed.
  - **Hook:** zero-JUCE clean-room C++20 runtime (`TorqCore`, 57,588 LOC), 32.87B+ ASan+UBSan fuzz executions, zero telemetry by design, AGPL-3.0, and the Audacity-alternative front door.
- **`r/audacity`:**
  - **Rule guidance (2026-12-30):** **do not post standalone promotional threads.** Only mention Torqwave when directly answering a user explicitly asking for an open-source Audacity alternative, disclosing developer affiliation and stating Torqwave's pre-1.0 limitations plainly.

---

### KVR Audio (Phase 1, start here)

- **Audience:** plug-in collectors and developers who value format support and compatibility data.
- **Verified posting path:**
  - KVR offers a Developer Account and a "Submit: News, Plugins, Hosts & Apps" page for listing products and sending news.
  - New developers must announce in **"New Developer Product Announcements"**. The forum description says: "Do NOT announce your products in the main Instrument, Effects or Host & Applications forums."
- **Hook:** VST3, AU, CLAP 1.2, and LV2 hosting with out-of-process scanning, plus a public audit: 954 of 1,050 plug-ins working on macOS arm64.
- **Offer:** "Tell us which plug-in fails and we'll work on it in the open." Link the audit JSON and the issue tracker.
- **Draft:**
  > **Torqwave: free, open-source audio editor + DAW with 64-bit VST2 / VST3 / AU / CLAP 1.2 / LV2 hosting**
  > I'm the developer. Torqwave is AGPL-3.0, free, with no account, no subscription, and zero telemetry. We publish our plug-in audit: 1,050 plug-ins tested on macOS arm64, 954 working; the 96 that don't are listed (mostly Intel-only builds and timeouts). Scans run in a separate process, so a bad plug-in can't take the app down while scanning. Honest status: 0.26.x is in Feature Lock as we dogfood toward 1.0.0, the Mac build isn't notarized, the Windows build is unsigned, and the audit covers Mac only. If your plug-in misbehaves, please open an issue.
- **Steps:** apply for the developer account, add the product listing, post the announcement, then submit a news item with each release.

### Reddit production cluster (Phases 1 to 3, per sub)

| Sub | Verified rule | Plan |
|---|---|---|
| r/linuxaudio | Rule 3: "All promotion of software must be limited to FOSS software"; expects disclosure of self-promotion | **Phase 1** standalone post: Linux build, ALSA (PipeWire through its ALSA plug-in), LV2 + CLAP + VST3 hosting. State plainly that there is no native JACK backend. |
| r/AudioProgramming | Rule 5 bans self-promotion posts; has a "Weekly Self-Promo Thread" | **Phase 1** comment in the weekly thread about TorqCore and the fuzzing ledger. |
| r/edmproduction | Rule 6: software you made goes in the Weekly Marketplace Thread, "with one exception: genuinely free and open source projects (e.g. hosted on GitHub, no paid tier, no sign-up wall, no data collection)" | **Phase 2** standalone post (Torqwave meets every condition): Torqwave Synth, 9 oscillators, 478 parameters, 3,685 patches, Decrypt. |
| r/musicproduction | Rule 3 allows sharing what you've made if users aren't charged and no sign-up is required; Rule 5 bans selling | **Phase 3** standalone post; ask the moderators first, because Rule 3's examples are presets and samples. |
| r/WeAreTheMusicMakers | Rule 2: "NO 'I BUILT A TOOL...'"; products only in the "/r/WATMM Weekly Promotion Thread" | **Phase 3**, weekly promotion thread only. Never post on its own. |
| r/audioengineering | Rule 7: no "promoting, giveaways, contests, surveys, or selling products" | **Do not promote here.** |
| r/FL_Studio, r/ableton | Advertising banned (FL Rule 12); r/ableton Rule 5: "be a redditor with a brand" | **Do not promote.** These are communities for other DAWs. |

**r/edmproduction draft (Rule 6 exception):**
> **Free & open-source (AGPL-3.0) wavetable synth inside a free DAW: 9 oscillators, 478 parameters, 3,685 patches**
> I'm the developer. It's on GitHub, with no paid tier, no sign-up, and zero data collection (the only network feature is an optional AI helper that's off by default). Torqwave Synth ships inside Torqwave, an audio editor + DAW for macOS, Windows, and Linux. Decrypt tries to build a patch from an audio clip. Honest status: 0.26.x is in Feature Lock on the road to 1.0.0, the Mac build isn't notarized, and the Windows build is unsigned...

### Freesound.org (Phase 2)

- **Audience:** sound designers, field recordists, and contributors to a library of 744,505 free sounds.
- **Verified context:** the "Production Techniques, Music Gear, Tips and Tricks" board already has developer posts about free tools ("Free EQ-matching plugin", "Improved version of spectral compressor plugin"). It also has open questions Torqwave addresses: "De-noise challenge", "How do you get away from noise?", "Clipping sections from long recordings".
- **Hook:** clean and deliver field recordings offline. Remove Hum, Click and Pop Repair, Adaptive Noise Reduction, Batch Process (sample rate, channels, bit depth, loudness), and a UCS library that indexes only your folders.
- **Asset note (updated 2026-12-30):** `docs/quality/` now includes measured before/after repair and loudness clips rendered from built-in instruments (Clicks, Hiss, Mains hum, Spectral Recovery, Loudness), not real field recordings. Record real field-recording before/after pairs before claiming real-world field repair examples.
- **Before posting:** read the Freesound forum rules by hand (not verified automatically).
- **Caveat to state:** Torqwave has no Freesound integration; it works on local files.

### Elektronauts (Phase 2)

- **Audience:** owners of Elektron hardware who use a computer for sample prep.
- **Verified context:** the top-level categories are Elektron Gear, Elektronauts, The Lounge, Elektron Software, Beta, News, and AMA. The FAQ asks people to "put things in the right place" and forbids spam. None of the categories is dedicated to third-party computer software, so ask a moderator where a post fits.
- **Hook:** batch-prep sample packs offline: resample to 48 kHz, fold to mono, write 16-bit WAV, normalize peaks or loudness, all in one pass.
- **Caveat to state:** no Elektron integration (no Overbridge, no Transfer). Torqwave works on plain audio files.

### ModWiggler (Phase 2)

- **Audience:** modular users recording long patches and preparing samples.
- **Verified context:** boards include "Music Software" and "Production Techniques". The rules threads ("Forum Rules & Guidelines", "ALL NOTE: People using this forum for business communication") could not be read automatically. **Read both by hand before posting.**
- **Hook:** record long jams with loop takes, clean them with spectral repair, and export WAV with markers and regions (`cue ` plus `LIST adtl`, including 32-bit float).
- **Do not claim** that markers work as splice points on any particular module (not tested on hardware).

### VI-Control (Phase 2)

- **Audience:** media composers.
- **Verified posting path:** the main "Commercial Announcements" board is "for paying advertisers" (from \$19/month per the rules thread). Free or non-paying developers post in **"Commercial Announcements Tier 2"**. A "Members Professional Updates & Self-Promotion" board also exists.
- **Hook:** docked video panel following the playhead; 5.1 and 7.1 surround with ITU-R BS.775 fold-down; MusicXML 3.1 score export; ATSC A/85 and EBU R128 delivery in one step; Kontakt 8 (VST3 and AU) passed our deep plug-in sweep on macOS, and Kontakt 7 VST3 passed 7/7 standalone deep runs with the current build.
- **Caveats to state:**
  - Find Cuts and saving audio back into video need ffmpeg installed separately.
  - No AAF, OMF, or EDL interchange.
  - No orchestral libraries are bundled.
  - The audit is macOS-only, and other sample players have not been tested.

### Gearspace (Phase 3)

- **Audience:** working engineers.
- **Verification gap:** automated visits got an anti-bot check, so rules and board names are unverified. **Read the rules and find the right board by hand.**
- **Hook:** evidence over adjectives. Delivery specs with exact targets, the public plug-in audit, and the fuzzing ledger ([FUZZING.md](../FUZZING.md)).
- **Why Phase 3:** a professional audience will judge unsigned, unnotarized installers harshly. Pass the stability gate in §6 first.

### Cockos REAPER Forum (Phase 3)

- **Audience:** REAPER power users.
- **Verification gap:** automated visits got an anti-bot check. **Read the rules by hand before posting.**
- **Angle:** a spectral repair companion rather than a REAPER replacement. Verified building blocks: Torqwave opens a file passed as an absolute path and Save writes it back in place in the same format.
- **Before claiming a REAPER workflow:** test REAPER's external-editor setting with Torqwave by hand on each OS. Until then, only describe the building blocks.

### HomeRecording.com (Phase 3)

- **Audience:** musicians recording real instruments at home.
- **Verified context:** boards include "Audio Software & DAWs", "Digital Recording & Computers", and "Newbies". The terms ban "spam or spam-like" content; no specific self-promotion rule was found, so ask the moderators.
- **Hook:** record loop takes, comp them, clean noise, and master to Online -14 or -16 LUFS, free, with no subscription.
- **Why Phase 3:** this audience needs installers that open without security warnings.

### Sound On Sound forum (Phase 3)

- **Audience:** serious home-studio owners and UK/EU engineers.
- **Verified context:** the forum has Mixing, Mastering, and Post Production sections, Windows Music, and Recording: Gear+Techniques, plus a Rules page. Rules on product posts were not found automatically. **Read the Rules page by hand.**
- **Hook:** EBU R128 delivery (-23 LUFS ±0.5, -1 dBTP) and published verification documents.
- **Editorial pitch:** after the stability gate, send SOS a press release written by a person, with the limitations list attached.

---

## 6. Rollout and Measurement

```mermaid
flowchart LR
    P1["Phase 1: Dec 2026<br/>KVR, r/linuxaudio,<br/>LinuxMusicians,<br/>r/AudioProgramming weekly"] --> P2["Phase 2: Jan to Feb 2027<br/>Freesound, r/edmproduction,<br/>Elektronauts, ModWiggler,<br/>VI-Control Tier 2"]
    P2 --> G{"Stability gate"}
    G --> P3["Phase 3<br/>Gearspace, REAPER forum,<br/>HomeRecording, SOS,<br/>r/musicproduction, r/WATMM weekly"]
```

**Stability gate (all must be true before Phase 3):**
- macOS build notarized.
- Windows build signed.
- Windows and Linux GUIs hand-tested on physical hardware.
- 0.26.x Feature Lock dogfooding round completed toward 1.0.0.

**Calendar notes:**
- Black Friday was 2026-11-27, so December posts arrive just after the plug-in sale season. "Free, no subscription" needs no sale.
- The 2027 NAMM Show runs January 26 to 30, 2027 (exhibits January 28 to 30, per namm.org). Don't schedule Phase 2 posts that week.

**Measurement (public data only, no tracking):**

| Signal | Source | 90-day goal |
|---|---|---|
| Downloads per release | `gh api repos/cantkow/torqwave/releases` | 10x the current 9 to 22 per release |
| Referring sites | GitHub Insights > Traffic (14-day window; take a snapshot weekly) | 5 or more audio communities among the top 10 referrers |
| Stars | GitHub | 74 → 500 |
| Actionable reports | New issues naming a plug-in or OS | 30 or more |
| Community health | Posts removed or warnings received | Zero |

Keep a weekly log: date, community, link, replies, issues opened, referrer count.

---

## 7. Not Verified: Do Not Claim

- Traffic rankings or monthly visit estimates for any site.
- Gearspace and REAPER forum sizes, rules, or board names; ModWiggler and Freesound forum rules; Sound On Sound rules on product posts.
- Total Reddit membership (Reddit now shows weekly visitors or custom labels).
- Torqwave as a REAPER external editor (not tested by hand).
- WAV markers acting as splice points on any hardware sampler or Eurorack module.
- Compatibility with Spitfire, BBC Symphony Orchestra, or other sample players not in the audit.
- Kontakt 7 in a full session or on Windows/Linux (only standalone deep runs on macOS arm64 are verified).
- Any Windows or Linux plug-in compatibility figures (the audit is macOS arm64 only).
- Single-instance behavior on Windows or Linux (not implemented).
- Native JACK support.
- Bit-identity for all 3,685 patches (the identity fixture covers 3,627).
- Subscriber counts or monthly traffic figures for AlternativeTo, `r/podcasting`, `r/VoiceActing`, `r/fieldrecording`, `r/opensource`, `r/FOSS`, or `r/audacity` (not read from live stats on 2026-12-30).
- Real-world field-recording or voice-recording before/after demos (the measured clips in `docs/quality/` are synthetic renders from Torqwave's built-in instruments).

---

## 8. Documentation Corrections (fixed 2026-12-01)

Campaigns link to these docs, so these errors found during verification were corrected:

1. **README "Platform notes"** said "ALSA (PipeWire/PulseAudio) and JACK". The JACK device type is a label over the ALSA backend with no libjack client. It now says there is no native JACK backend yet.
2. **README, `docs/index.html`, and `Source/AiAssistant.cpp`** said "bit-identity across all 3,627 patches". Torqwave ships 3,685; the identity fixture holds the 3,627 patches from 0.22.0, and the 58 Complex patches added in 0.22.1 are not covered. The wording now says so.
3. **`docs/TORQCORE_VERIFICATION.md` per-format "not working" split** (AU 34, VST3 62) contradicted `plugin-audit-025.json`. It now matches the JSON rows: AU 32 (5 Intel-only, 18 timeouts, 8 initialization failures, 1 crash) and VST3 64 (54 Intel-only, 4 timeouts, 6 initialization failures).
4. **Kontakt 7 status in `docs/TORQCORE_VERIFICATION.md`** now cites data: it crashed in the 0.25.0-preview deep sweep (exit 70), and with the current build it passed 7/7 standalone deep runs on 2026-12-01 (an earlier re-run that hung used an old JUCE-based 0.24.3 binary by mistake and is not counted). "0 VST3/CLAP crashes" claims now say they refer to the library sweep only.
5. **`Source/Main.cpp` comment** said a second Windows launch hands its files to the running instance. No code does this; the comment now says so.

---

## Sources (checked 2026-12-01)

- Community pages: kvraudio.com/forum, kvraudio.com/submissions, kvraudio.com/devs; homerecording.com/bbs (statistics and terms); modwiggler.com/forum (index); elektronauts.com (`/about.json`, `/categories.json`, `/faq`); freesound.org (home page and forum); vi-control.net/community (Commercial Announcements board and rules thread); linuxmusicians.com (index and posting guidelines); soundonsound.com/forum; reddit.com subreddit sidebars and rules for the subs listed above; namm.org/thenammshow.
- Anti-bot checks that blocked automated reading: gearspace.com, forum.cockos.com (and ModWiggler topic pages).
- Added 2026-12-30: `alternativeto.net/software/audacity/`, `news.ycombinator.com/showhn.html`, Reddit rules/moderation guidance for `r/podcasting`, `r/VoiceActing`, `r/fieldrecording`, `r/opensource`, `r/FOSS`, and `r/audacity`; repository evidence at `docs/vs-audacity/index.html`, `docs/quality/index.html`, `Source/MainComponent.cpp`, and `Scripts/check_commands.py`.
