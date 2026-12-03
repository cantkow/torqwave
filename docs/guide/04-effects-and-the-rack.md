# Effects and the rack

[Guide](README.md) › Effects and the rack

There are two ways to put an effect on a file:

- **Apply it straight away from the Effects menu.** Choose the effect, set it up while you listen to a preview, and apply it. The audio changes there and then, as one step you can undo.
- **Put it in the effects rack.** The rack is live: you hear the file through it while you play, and nothing in the audio changes until you apply the rack. Use it to stack several effects and adjust them together, or to use plug-ins.

## Effects from the menu

The **Effects** menu groups the effects by what they do:

| Group | What is in it |
|---|---|
| Level and Loudness | Gain, Normalize, Match Loudness, Meet Delivery Spec, Level Speech, Loudness Statistics, Dither, Codec Preview |
| Fades | Fade In, Fade Out, Fade Selection Edges, Fade Each Region, Gain Ramp, and the Fade Shape |
| EQ | EQ Band, Parametric EQ, Dynamic EQ, Graphic EQ (10 and 31 bands), and Match EQ with its reference |
| Dynamics | Compressor, Limiter, Maximizer, Multiband Compressor, Transient Shaper, De-esser, Noise Gate |
| Saturation | Exciter |
| Modulation and Delay | Tremolo, Echo, Chorus, Flanger, Phaser |
| Reverb | Reverb, Convolution Reverb |
| Time and Pitch | Dialogue Contour, Stretch, Extreme Stretch, Shift Pitch, Pitch Correction, Reverse, Crossfade Loop |
| Stereo and Channels | Balance, Pan Ramp, Stereo Width, Multiband Stereo Width, Centre Channel, phase and azimuth correction, and the channel commands (swap, copy, mix to mono, make stereo, invert) |
| Silence | Silence, Insert Silence, Trim Silence, Shorten Pauses |
| Generate | Tones and sweeps, telephone tones, noise, and notes played on an instrument |
| Noise Reduction and Repair | See [Spectral editing and repair](03-spectral-editing-and-repair.md) |
| Spectral | Rebalance, and Attenuate, Remove and Heal for a spectral selection |

Each one works on the selection, or on the whole file when nothing is selected.

Every effect dialog works the same way, as [Editing audio](02-editing-audio.md#using-an-effect-dialog) shows:

- **Space** previews the effect.
- **Bypass** compares it with the original.
- **Return** applies it.
- **Presets** hold the factory recipes and your own.

### Presets

Most dialogs have a **Presets** list with two sections:

- **Factory** holds 201 presets for common jobs, such as dialogue cleanup, vocals, mastering to a loudness target and vinyl repair. Use them as starting points, then adjust by ear.
- **Yours** holds your own. **Save...** beside the list keeps the current settings under a name, and **Delete** removes one of yours.

The two arrows before the list step to the **previous** and the **next** preset, in the list's order and round its ends, so you can try one after another without opening the list. The left and right arrow keys do the same once you have clicked the row, and so does the mouse wheel over the list. The built-in instruments' windows have the same row.

### Effects that need the whole sound

Some effects can't be heard live, because they work out their result from the audio around each moment: noise reduction, stretch, pitch correction, and the repair effects. Their preview is worked out in the background before it plays.

- Most of them preview the selection's first 30 seconds.
- Those whose result depends on all of the audio, such as Normalize and Match Loudness, work out the whole selection first.

## The effects rack

The rack is the **Effects Rack** panel beside the editor. Window > Effects Rack (Option-Cmd-E) shows or hides it. In a multitrack session the same panel shows the **Master Bus Effects**, the session's master track's effects, which are saved in the session: the whole mix plays through them, and Mix Down writes through them (see [The master track](06-multitrack-sessions.md#the-master-track)). The editor's rack is not played on a session.

### Build a chain

1. Click **+ Add Effect**. The menu lists effects by format, then by maker:
   - **Torqwave**: the built-in effects. These are Parametric EQ, Dynamic EQ, both Graphic EQs, Compressor, Multiband Compressor, Limiter, Maximizer, De-esser, Transient Shaper, Noise Gate, Exciter, Multiband Stereo Width, Delay (Stereo, Ping-Pong and Tape with wet ducking), Shimmer Delay (tempo-synced or free stereo delay with pitch-shifted shimmer grains, diffusion, damping and stereo spread), Distortion (Tape, Tube, Soft/Hard Clip, Wavefold and Bitcrush with 4x oversampling), Auto-Filter (LFO, envelope follower and sidechain), Volume Shaper (tempo-synced sidechain pump and custom 8-step curve with low-band split), Frequency Shifter (Hilbert single-sideband frequency shift, stereo split, ring mod, LFO and feedback), Vocoder (24-band filterbank vocoder with internal Saw/Pulse/Noise chord carrier or external sidechain carrier, formant shift and unvoiced sibilance), Spectral Freeze (real-time 2048-pt STFT freeze hold, spectral blur, pitch shift and brightness tilt), Tremolo & Auto-Pan, Chorus, Flanger, Phaser, Reverb, Convolution Reverb, four live MIDI FX (MIDI Arpeggiator, Chord Trigger, Scale Lock, Note Echo, for instrument tracks), and Hardware Insert (outboard gear through the interface; see [Hardware inserts](06-multitrack-sessions.md#hardware-inserts)).
   - **CLAP** (1.2), **VST3**, **64-bit VST2**, **Audio Units** on the Mac and **LV2** on the Mac and Linux: the plug-ins your scan found.
2. The new effect's window opens in front. Set it up while you play the file.
3. Add more effects. They run from top to bottom.

<img src="../screenshots/guide-eq-dialog.png" width="720" alt="The Parametric EQ window with dual-layer thermal heatmap, frosted FFT histogram, C1-C9 octave and mix-band header, and five bands drawn on the curve">

*The Parametric EQ's window with its dual-layer thermal heatmap, frosted FFT histogram, and octave / mix-band header. Drag a band's point on the curve, or type its values in the list.*

Each effect has a row of controls:

| Control | What it does |
|---|---|
| The drag grip (`⋮⋮`) or dragging the slot | Drag vertically above or below other slots to reorder the chain (shown by a live orange drop line) |
| The switch at the left | Turns the effect on or off (bypass), to compare |
| Clicking the plug-in slot | Opens its editor window |
| **▼** (swap dropdown) or right-click | Swaps the slot's plug-in in place (keeping exact chain order), opens sidechain/move options, or removes it |
| **x** | Removes it |

![The Effects Rack holding 1. Parametric EQ, 2. Compressor and 3. Limiter beside the editor](../screenshots/guide-rack.png)

*A mastering chain of three built-in effects. Every slot in the Effects Rack, Master Bus Effects, Track FX popover, and Track Inspector supports drag-to-reorder, bypass, click-to-open, in-place plug-in swapping, and one-click remove.*

### Apply it, or keep it live

- **Apply** on the panel, or **Effects > Apply Effects Rack** (Cmd-R), writes the chain into the selection, or into the whole file. The rack then empties, so you don't hear the effects twice. Undo brings back both the audio and the rack as they were.
- **Leave it live** and save through it instead. With an effect on in the rack, these all have a switch, on to start with, that writes the new file through the rack:
  - Save As...
  - Save Selection As...
  - Export as MP3 or AAC...
  - Export with ffmpeg...

  Your open audio is left as it was.

### Save a chain for later

- **Window > Save Rack...** writes the chain, with every setting, to a `.tqrack` file.
- **Window > Load Rack...** brings it back, onto this file or any other.
- A project saves the rack too (see [Getting started](01-getting-started.md#save)).

**Batch Process...** in the File menu can run the current rack over a whole folder of files.

## Plug-ins

Torqwave hosts **64-bit VST2** (via a clean-room AGPL-3.0 host with native Cocoa/Win32/X11 UIs, sidechain, MIDI, and `.fxp`/`.fxb`/chunk state), **CLAP 1.2** (with embedded custom plug-in UIs on macOS, Windows and Linux, falling back to a generic parameter list when a plug-in has no embeddable window) and **VST3** plug-ins everywhere, **Audio Units** (v2 and v3) on the Mac, and **LV2** plug-ins on the Mac and Linux. 32-bit plug-ins are not supported.

1. Click **Plug-ins...** in the toolbar (or Window > Plug-ins...), then **Scan for Plug-ins**.
2. Each plug-in is loaded in a separate worker while it is checked. One that crashes, or hangs for more than 60 seconds, is marked as not working, and Torqwave keeps running.
3. Effects then appear under **+ Add Effect** in the rack, and in a track's **FX** menu in a session. Instruments go on instrument tracks; see [Instruments and MIDI](07-instruments-and-midi.md).

Where Torqwave looks for plug-ins:

| Format | Folders |
|---|---|
| Audio Units (Mac) | `/Library/Audio/Plug-Ins/Components`, `~/Library/Audio/Plug-Ins/Components`, and AUv3 app extensions |
| CLAP (Mac) | `/Library/Audio/Plug-Ins/CLAP`, `~/Library/Audio/Plug-Ins/CLAP`, and folders in `CLAP_PATH` |
| CLAP (Windows) | `C:\Program Files\Common Files\CLAP`, `%LOCALAPPDATA%\Programs\Common\CLAP`, and `CLAP_PATH` |
| CLAP (Linux) | `~/.clap`, `/usr/lib/clap`, `/usr/local/lib/clap`, and folders in `CLAP_PATH` |
| VST3 (Mac) | `/Library/Audio/Plug-Ins/VST3`, `~/Library/Audio/Plug-Ins/VST3` |
| VST3 (Windows) | `C:\Program Files\Common Files\VST3` |
| VST3 (Linux) | `~/.vst3`, `/usr/lib/vst3`, `/usr/local/lib/vst3` |
| VST2 64-bit (Mac) | `/Library/Audio/Plug-Ins/VST`, `~/Library/Audio/Plug-Ins/VST` |
| VST2 64-bit (Windows) | `C:\Program Files\VstPlugins`, `C:\Program Files\Steinberg\VstPlugins`, `C:\Program Files\Common Files\VST2` |
| VST2 64-bit (Linux) | `~/.vst`, `/usr/lib/vst`, `/usr/local/lib/vst`, and folders in `VST_PATH` |
| LV2 (Mac) | `~/Library/Audio/Plug-Ins/LV2`, `~/.lv2`, `/Library/Audio/Plug-Ins/LV2`, `/usr/local/lib/lv2`, `/usr/lib/lv2`, and the folders in `LV2_PATH` |
| LV2 (Linux) | `~/.lv2`, `/usr/local/lib/lv2`, `/usr/lib/lv2` (`lib64` where the system has it), and the folders in `LV2_PATH` |

## Recorded sequences

To use the same steps on many files, record them once:

1. Choose **Effects > Record Sequence**.
2. Apply the effects you want, in order, with their settings.
3. Choose **Stop Recording Sequence...** in the same place, and give the sequence a name.

**Effects > Play Sequence...** plays it back on the selection or the whole file, as one step to undo. Batch Process can play it on every file in a batch.

Most effects can be recorded, including Gain, Normalize, Match Loudness, the EQs and dynamics, the reverbs, Stretch, Shift Pitch, Pitch Correction, Convert Sample Rate and Apply Effects Rack. When you stop recording, Torqwave lists any edits made in the meantime that it could not record.

Next: [Loudness and mastering](05-loudness-and-mastering.md).
