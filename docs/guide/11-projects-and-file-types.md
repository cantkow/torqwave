# Projects and file types

[Guide](README.md) › Projects and file types

## Torqwave's own files

| File | What it holds | Made by |
|---|---|---|
| `.tqproject` | Everything open: the files in the editor (with each one's selection, cursor, zoom and video), which one was showing, the effects rack and its settings, the multitrack session, and whether the editor or the session was in front | File > Save Project |
| `.tqsession` | A multitrack session: tracks, clips, buses, sends, effects, automation, markers, tempo and its video | File > Save Session (in the multitrack view) |
| `.tqrack` | An effects rack chain with every setting | Window > Save Rack... |

**From SpectraBlade:** Torqwave also opens the old name's files (`.sbproject`, `.sbsession` and `.sbrack`) and its presets.

None of them hold audio. They point to your audio files.

## Projects

A project brings everything back as you left it. Use **File > Save Project** and **File > Open Project...**, or open a `.tqproject` with File > Open.

To have Torqwave start with what was open last time without saving a project, see [Continue where you left off](01-getting-started.md#continue-where-you-left-off). That reopens the files as they are on disk, and the session with its unsaved changes; a project also keeps unsaved audio and undo steps.

**What happens to your audio:**

- Saving a project doesn't change the files you opened.
- A file with unsaved changes, or one that was never saved, is written as a 32-bit float WAV into a folder beside the project, named "<project> Files". The open file then becomes that copy.
- A session that was never saved on its own is kept in that folder too, and the samples its [Torqwave Sampler](07-instruments-and-midi.md#torqwave-sampler) tracks play are copied into "<project> Files/Samples" with it. A session with a file of its own keeps naming its samples where they are: **Save a Copy with Audio** gathers them. The sampler's factory samples are never copied; every Torqwave has them.
- An untitled session with tracks is saved into the same folder.
- **Keep the folder with the project.** Paths inside the project's own folder are stored relative to it, so you can move or copy the folder as a whole.

**Undo history:**

- Each file's undo history is kept too, so undo and redo carry on after you reopen the project.
- The audio of every step is written to "<project> Files/History", once for each block the steps share. That can take a lot of room: every version of the audio the history holds.
- Turn it off with **File > Keep Undo History in Projects**.

## Sessions and their audio

A session refers to the audio files its clips play. If you move or delete those files, the session can't find them.

To move a session to another computer, or hand it on, use **File > Save a Copy with Audio...**. It writes a copy of the session with every audio file it uses in a folder beside it.

While a session has unsaved changes, Torqwave writes a copy of it every two minutes. If the app closes without saving, from a crash or a power cut, it offers to recover the session the next time it starts. Saving the session, or quitting normally, removes the copy.

## Other things Torqwave keeps

| What | How to keep or share it |
|---|---|
| Effect presets | **Save...** beside a dialog's Presets list |
| Track templates | **Multitrack > Tracks > Save Track as Template...**, used with **Add Track from Template...** |
| Instrument presets (a drum kit, a sound) | **Multitrack > Tracks > Save Instrument Preset...** with the instrument track selected; one `.tqinstrument` file each in `Instrument Presets` in the Torqwave folder of your user library (on the Mac, `~/Library/Torqwave`): copy them. Ask Torq chooses among them by name |
| Workspaces | **Window > Workspace > Save Workspace As...** |
| Keyboard shortcuts | **Settings > Keys** (or **Window > Keyboard Shortcuts...**): export and import |
| Plug-in catalogue (Ask Torq) | `Plug-in Catalogue.json` in the Torqwave folder of your user library (on the Mac, `~/Library/Torqwave`): copy it |
| Recorded sequences | **Effects > Record Sequence**, played with **Play Sequence...** |
| Markers and regions | **File > Export Markers as CSV...** and **Import Markers from CSV...** |

## Importing and exporting DAWproject (`.dawproject`)

Torqwave includes clean-room **DAWproject v1.0** import and export for open-standard session interchange with **Cubase 14/15**, **Cubasis 3.7.5+**, **Bitwig Studio**, and **Studio One / Fender Studio Pro**.

- **Import (`File > Import DAWproject...`, `File > Open`, or drag and drop):** loads `metadata.xml` and `project.xml` along with embedded audio files, MIDI note clips, CC and pitch-bend lanes, AudioWarp markers (`Warps`), clip gain envelopes, folders, submix/FX buses, pre/post-fader sends, VCA faders, markers, tempo/time-signature maps, volume/pan/effect automation, standard built-in devices (`Equalizer`, `Compressor`, `Limiter`, `NoiseGate`), and matched **VST3, CLAP, Audio Unit, and 64-bit VST2** plug-ins with their preset state files. External missing audio files can be restored with the interactive **Relink Missing Audio** dialog.
- **Export (`Multitrack > Render and Export > Export DAWproject...`):** packages tracks, folders, buses, VCAs, sends, embedded audio clips, MIDI/pattern clips, fades, warp markers, markers, tempo maps, volume/pan automation, standard built-in EQ/dynamics devices, and third-party VST3 (`.vstpreset`), VST2 (`.fxb`), CLAP, and AU preset states into a single portable `.dawproject` archive.
- **Honest limits:** DAW-specific proprietary native devices (such as HALion Sonic, Retrologue, or Bitwig Polymer) cannot be reproduced natively and are listed plainly in the post-import report; sub-bar or ramped tempo points are quantized to bar boundaries.

## Importing FL Studio projects (`.flp` and `.zip`)

Torqwave includes a clean-room **FL Studio `.flp` and `.zip` project importer**: open a project via **File > Open** or drag and drop an `.flp` or zipped loop package directly onto the window.

- **Patterns, Playlist & multi-arrangement picker:** imports multi-channel patterns (up to 256 bars), Playlist placements onto Pattern Tracks, Automation Clips, Pattern Edit Events, monophonic slide pitch-bends, and lets you choose which arrangement to load when a project has more than one.
- **Audio & missing-sample relinker:** resolves packed `.zip` audio and clean-room **Ogg-in-WAV** samples automatically; if samples are missing from disk, the interactive **Missing-Sample Relinker** lets you point Torqwave at a folder or individual files.
- **Routing, FX & plug-ins:** preserves mixer routing including **acyclic bus-to-bus parallel sends** with full latency compensation, translates core FL stock FX (`Parametric EQ 2`, `Reeverb 2`, `Delay 3`, `Limiter`, `Compressor`, `Chorus`, `Flanger`, `Phaser`, distortion, filters, stereo tools) and FL generators (`3xOsc`, `FPC`, `Slicex`, `Layer`), and matches **Fruity Wrapper** third-party plug-ins to your installed **64-bit VST2, VST3, CLAP, or Audio Unit** plug-ins (including raw VST2 / `.fxp` / `.fxb` chunk state transfer).
- **Honest limits:** proprietary FL native synths (such as Sytrus, Harmor, FLEX, and Patcher) cannot be reproduced natively and are listed plainly in the post-import report.

## Audio file types

| Format | Opens | Writes |
|---|---|---|
| WAV (RF64, BW64, Ogg-in-WAV, ADM BWF) | Yes, with markers, regions and ADM metadata | 8, 16 or 24-bit, 32-bit float, or 24-bit ADM BWF |
| AIFF | Yes, with markers and tags | 8, 16 or 24-bit, with markers and tags |
| FLAC | Yes, with tags | 16 or 24-bit, with tags |
| MP3 | Yes | Export as MP3 or AAC: constant 96 to 320 kbps, or variable V0, V2 or V4 |
| AAC (.m4a) | Yes | Export as MP3 or AAC: 96 to 320 kbps |
| Ogg Vorbis | Yes | No |
| Opus | Yes, with tags | Export with ffmpeg |
| Standard MIDI (`.mid`) | Yes (tracks and Sequence Library) | Type 1 `.mid` (Multitrack > Render and Export > Export MIDI File..., or per-pattern export) |
| DAWproject (`.dawproject`) | Yes (clean-room v1.0 import) | Yes (clean-room v1.0 export with embedded audio) |
| FL Studio (`.flp` / `.zip`) | Yes (clean-room project import) | No |
| Apple Lossless, WavPack, AC-3 | Through ffmpeg | Export with ffmpeg |
| WMA, E-AC-3, Monkey's Audio, TTA, MKA, MP2, AMR, DTS | Through ffmpeg | No |
| The sound of a video | Through ffmpeg | Save Sound into Video... |

The [README](../../README.md#file-formats) has the details: which tags each type keeps, and how ffmpeg is found on each system.

### Tags and file info

**File > File Info** shows and changes a file's details:

- the title, artist, album, genre, year, track and comment;
- a front cover: a JPEG or PNG image of up to 8 MB;
- the broadcast-wave (BWF) details.

WAV keeps all of them. AIFF, FLAC, MP3 and AAC keep the tags and the cover.

<img src="../screenshots/guide-fileinfo.png" width="812" alt="The File Info dialog: the front cover, then Title, Artist, Album, Genre, Year, Track and Comment filled in, and the broadcast-wave fields below">

Next: [Customising and troubleshooting](12-customising-and-troubleshooting.md).
