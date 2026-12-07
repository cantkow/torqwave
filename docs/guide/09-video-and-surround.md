# Video and surround

[Guide](README.md) › Video and surround

## Working to picture

Torqwave edits the sound of a video while you watch its picture, then writes the new sound back into a copy of the video. Most of this needs [ffmpeg](https://ffmpeg.org) installed (see [Getting started](01-getting-started.md#install-it)).

### A video's sound in the editor

1. **Open the video** with File > Open, as you would an audio file. Its sound opens in the editor. ffmpeg reads the first audio stream from MP4, M4V, MOV, MKV, WebM or AVI.
2. **Show the picture:** **Window > Video**. The picture follows the cursor and plays along.
3. **Edit the sound.** The picture keeps up with edits that change the length:
   - a cut jumps the picture;
   - audio pasted from elsewhere in the file brings its picture with it;
   - inserted silence or generated audio shows black.
4. **Write it back:** **File > Save Sound into Video...** writes a copy of the video with your sound in place of its own.
   - If the length is unchanged, the picture is copied exactly as it was.
   - If the length changed, the picture is cut to match and encoded again: H.264, or VP9 for WebM and MPEG-4 for AVI.

![The editor with the Video panel docked beside it, showing the frame at the cursor, 6 seconds in](../screenshots/guide-video.png)

*The Video panel shows the frame at the cursor (the test picture's own clock reads 00:00:06.000). Its foot names the video and its size.*

To give an audio file a video to go with it, use **File > Attach Video...**. **Detach Video** removes it.

### A video in a session

1. In the multitrack view, **File > Attach Video...** gives the session a video.
2. **File > Video Start...** sets where in the session its first frame plays. Type the time, or use the cursor.
3. The Video panel follows the session's playhead, and shows black before the video starts.
4. **File > Save Mix into Video...** writes a copy of the video with the session's mix, from that start, for the video's length. The picture is copied as it is.

To bring the video's own sound into the session, import the video as you would an audio file. The video and its start are saved in the session file.

### Session timecode

A session can count its time in the timecode of its picture. Choose **Multitrack > Picture > Session Timecode...** and set:

- **the frame rate:** 23.976, 24, 25, 29.97 drop frame, 29.97 or 30 frames a second;
- **the timecode at the session's start,** such as 01:00:00:00.

**From Video** reads both from the session's video (it needs ffmpeg): the frame rate from its picture, drop frame when the video's own timecode is counted that way, and the start so that the video's first frame shows its own timecode. A video at 50, 59.94 or 60 frames a second is counted at 25, 29.97 or 30. When you attach a video to a session that has no timecode yet, the session takes the video's.

With a timecode, the session's clock, its time ruler, the marker list, the clip list, the selection's times and **Go to Time** all show and take timecode, whatever **View > Time Format** says. Times run on through midnight back to 00:00:00:00. Choose **None** to go back to the app's time format. The timecode is saved with the session; sessions from before it open as they were. **View > Time Format** now has 23.976 too.

### Cuts and hits

- **Multitrack > Picture > Find Cuts** runs ffmpeg's scene detection over the session's video and puts a marker (Cut 01, Cut 02 and so on) at the first frame of each new shot. It finds hard cuts and leaves camera moves alone. Running it again adds only the cuts that have no marker yet.
- **Mark Hit** (Shift-M) puts a marker (Hit 01 and on) where the session is playing, or at the cursor when it is stopped. Tap it along with the picture to mark the moments the music should catch.

Both are ordinary point markers: move, rename or delete them as any other.

### Fitting the tempo to hits

**Multitrack > Picture > Fit Tempo to Hits...** finds the tempo that puts the hits on the beat.

1. **Choose the hits.** Every point marker is listed with its time; click a row to leave it in or out. With a time range selected, the markers inside it start chosen; otherwise all of them do.
2. **Choose what they land on:**
   - **Beats** or **Bars:** one tempo for the whole session, from its start, that lands the most hits within a frame of a beat (or of a bar's first beat), with the farthest one as near as it can be. Any tempo changes in the session are replaced.
   - **Bar lines:** a tempo map, with each hit on the first beat of a bar. Between two hits the tempo is as near the best one-tempo fit as a whole number of beats allows. Beats left over from whole bars go into a shorter bar just before the hit, so the first bar is a pickup when the first hit comes early.
3. **Set the tempos to look between.** They start at 80 % and 125 % of the session's tempo.

Each hit shows how far from its beat or bar it lands, in milliseconds and in frames; one more than a frame off shows in the warning colour. A frame is one of the session's timecode, or of 25 fps without one. The line under the list sums the fit up. **Apply** sets the tempo as one undo step. Clips on musical tracks keep their beats, as with any tempo change.

Ask Torq can do the same with its `fit_tempo_to_hits` tool, given the markers' names.

### Spotting sounds

Drop a sound on a marker, from the Sound Library or from the Finder, and it lands with its **sync point** on the marker. A drop counts as on a marker when it is within a few pixels of the marker's line, in the track lanes or the marker lane. The sync point is:

1. the sound's cue point named "Sync" (or any cue whose name holds the word);
2. otherwise its first cue point;
3. otherwise its loudest sample: the hit of an impact, the middle of a pass-by.

A sound whose sync point is further into it than the marker is into the session starts at the session's start, with its head left out. Of several sounds dropped together, the first goes on the track it is dropped on and the others on new tracks, all synced on the marker.

### Frame-accurate video sync and display offset

**Frame-accurate video sync** is enabled by default in **File > Settings > Playback**. While playing, Torqwave interpolates the heard audio playhead inside each audio callback block (subtracting plug-in delay compensation and hardware output latency) and updates the Video panel at 60 Hz:

- On **macOS**, `AVPlayer` disables muted audio tracks, locks its timebase to the host clock (`CMClockGetHostTimeClock`), anchors starts and jumps via `setRate:1.0 time:target atHostTime:hostNow`, and coalesces rapid scrubs so the picture stays locked to the sound (measured to `0.0 ms` drift in automated live playback checks).
- On **Windows** and **Linux**, `FramePlayer` decodes frames via `ffmpeg` with microsecond seeking and paces frame presentation directly to the live interpolated audio clock.
- **Video sync offset (`-250` to `+250 ms`):** in **File > Settings > Playback**, calibrate for external monitor, TV, or HDMI display latency (positive values advance the picture slightly ahead of the audio during playback). You can also switch off Frame-accurate video sync there to use standard 30 Hz drift-learning mode.

### What shows the picture

| System | How the picture is shown |
|---|---|
| Mac | macOS (`AVPlayer`) shows MP4, M4V and MOV (and some AVI) itself. For MKV, WebM and the rest, ffmpeg makes a preview, labelled "preview" in the panel |
| Windows | `FramePlayer` decodes every picture format with ffmpeg, so the panel needs ffmpeg |
| Linux | `FramePlayer` decodes every picture format with ffmpeg, so the panel needs ffmpeg |

## Surround files

Files with more than two channels open and edit like any other. Each lane is named:

- **5.1:** L R C LFE Ls Rs
- **7.1:** L R C LFE Lrs Rrs Lss Rss

**Listening:** the **Transport** menu has two ways to play surround.

- **Play Surround Folded Down** plays it on two speakers. The centre and surrounds are at -3 dB, and the LFE is left out.
- **Play Surround to Separate Outputs** sends L and R to your output pair, and each other channel to the outputs after it, up to 8 channels.
- Both play through the effects rack. Its built-in compressor and limiter hear every channel at once; other effects run on each pair.

**Splitting and joining:**

- **File > Save Channels as Mono Files...** writes one mono WAV for each channel.
- **File > New File from Mono Files...** puts mono files back together as one. Files named ... L, R, C, LFE, Ls, Rs go in 5.1 order, and ... L, R, C, LFE, Lrs, Rrs, Lss, Rss in 7.1 order.
- **Effects > Stereo and Channels > Make Stereo** folds 5.1 or 7.1 down to stereo for good.

A 7.1 WAV is saved with its speakers marked.

## Surround sessions

A session mixes in stereo unless you choose **Multitrack > Surround > 5.1 Master** or **7.1 Master**.

**Placing tracks:**

- Each track and bus is placed with the **surround pad** on its mixer strip. The pad also sets a width and how much goes to the LFE.
- The surround pan can be automated like volume and pan: Left-Right, Front-Back, Width and LFE.

**Surround tracks:**

- **A 5.1 track** plays 5.1 clips straight to the speakers. Make one from a track's right-click menu.
  - Its effects run as three stereo pairs (L R, C LFE, Ls Rs).
  - The built-in compressor and limiter link all six channels.
  - It freezes to six channels.
- **A 7.1 track** does the same for 7.1 clips, as four pairs, with the compressor and limiter linking all eight.

**Mixing between formats:**

- In a 7.1 master, a 5.1 track's surrounds play from the side surrounds.
- In a 5.1 master, a 7.1 track's rear and side surrounds both go to Ls and Rs at -3 dB.

**Listening and output:**

- The master plays folded down or to separate outputs, as a surround file does, through the effects rack on every pair.
- A mixdown writes six or eight channels.

## 3D spatial mixing and ADM BWF

For object-based immersive mixing built on ITU-R BS.2076 (ADM), ITU-R BS.2088 (BW64/RF64), ITU-R BS.2094-2 (Common Definitions), ITU-R BS.2051-3 (Speaker Layouts), ITU-R BS.2127-1 (Cartesian/Allocentric Renderer), and ITU-R BS.1770-5 (Multichannel Loudness), enable **Multitrack > Surround > 3D Spatial / ADM Master (7.1.2 + Objects)** and open **Window > Spatial Monitor**.

- **Architecture:** 10-channel **7.1.2 Bed** (`L, R, C, LFE, Lss, Rss, Lrs, Rrs, Ltm, Rtm`) plus up to **118 dynamic object channels** (128 total ADM channels). Audio and instrument tracks can be routed either into the shared 7.1.2 Bed or as a discrete 3D Object (mono or stereo object pair); buses remain bed-routed to match ADM export topology.
- **Per-track controls:** Automate 3D coordinates (`X`, `Y`, elevation `Z` across the full `[-1.0, 1.0]` range, and isotropic `Size` in `[0.0, 1.0]`), and set per-track **Binaural Distance** (`Off`, `Near`, `Mid`, `Far`) for Torqwave's live headphone monitor.
- **Real-time monitoring:** Switch live between **Binaural (Headphones)**, **Stereo**, **5.1** (`0+5+0`), **5.1.4** (`4+5+0`), **7.1** (`0+7+0`), **7.1.2** (`2+7+0`), **7.1.4** (`4+7+0`), and **9.1.6** (`6+9+0`) layouts (up to 16 hardware outputs and 16-channel master metering/effects), using a clean-room ITU-R BS.2127-1 Cartesian/allocentric 3D dual-balance point-source and extent panner (with polar VBAP retained for imported polar ADM objects).
- **Live 5.1 BS.1770-5 loudness metering:** The Spatial Monitor runs a dedicated 5.1 (ITU-R BS.2051 System B) re-render post-master-fader through a K-weighted 400 ms BS.1770-5 loudness meter and `>= 192 kHz` oversampled true-peak meter targeting the `-18.0 LKFS / -1.0 dBTP` Atmos Music reference window.
- **Dual ADM BWF export profiles:**
  - **File > Export ADM BWF (Dolby Atmos Profile v1.1)...** (default): streams a 24-bit `48 kHz` or `96 kHz` ADM BWF `.wav` master following the published Dolby Atmos Master ADM Profile v1.1 (strict BS.2076-0 XML whitelist, custom `RoomCentric*` 7.1.2 bed with `RC_*` labels, dynamic objects starting at `AO_100b` with stereo objects split into two single-channel `audioObject`s, mandatory `jumpPosition`, EBU Tech 3285 v2 `bext`, exact 40-byte `chna`, `RIFF` below 4 GiB and `RF64` at/above 4 GiB, and stateful 44.1-to-48 kHz resampling). Reports 5.1 BS.1770-5 integrated loudness and true-peak QC on completion.
  - **File > Export ADM BWF (ITU-R BS.2076-3 / BW64)...**: streams an open-standard ITU-R BS.2076-3 / BS.2094-2 ADM master referencing BS.2094 Common Definitions (`AP_00010816`), PCM track shortcuts (`AC_..._00`), `<loudnessMetadata>` with `<renderer>`, and `BW64` container promotion at/above 4 GiB.
- **Importing ADM BWF masters:** **File > Import ADM BWF (.wav / .bw64)...** imports external `RIFF`, `RF64`, and `BW64` ADM masters (both Cartesian and Polar trajectories, BS.2094-2 Common Definitions, BS.2076-2/3 PCM shortcuts, fractional `S` timestamps, `dB` gains, and `jumpPosition` step/hold envelopes).
- **Clean-room transparency & known limitations:**
  - Torqwave's ADM writer, reader, BS.2127-1 Cartesian renderer, and analytical binaural headphone monitor are 100% clean-room AGPL-3.0 code with zero proprietary SDKs and zero telemetry. Torqwave is **not affiliated with or certified by Dolby**, and exported files have **not yet been validated by hand in Dolby Atmos Renderer**.
  - **Binaural Distance (`Off`/`Near`/`Mid`/`Far`) is session-local:** Dolby stores binaural render mode in an undocumented proprietary `<dbmd>` extension segment, and placing it in `<axml>` violates the Dolby profile whitelist. Torqwave saves it in the session file for live headphone monitoring and omits `<dbmd>` on export; set binaural render modes downstream in Dolby Atmos Renderer if delivering to Atmos platforms.
  - Multichannel effects run as linked stereo pairs (up to 8 pairs / 16 channels); native multichannel VST3/CLAP/AU speaker-arrangement negotiation is not yet implemented.
  - Optional BS.2127-1 features not yet wired into the UI (`screenRef`, `objectDivergence`, `zoneExclusion` rendering, `channelLock` rendering, 512-tap diffuse decorrelators, `<bxml>`/`<sxml>` body decoding) are deferred; see [ADM Compliance Report](../verification/ADM-COMPLIANCE.md).

Next: [The Sound Library](10-sound-library.md).
