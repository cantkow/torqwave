# Plan: ARA 2 plug-ins

**Decided on 2026-12-01: out of scope for this project.** The scope below is kept as a record of what was looked at; nothing in it is planned. Torqwave's own Pitch Editor, spectral editing and repair tools stay as they are, and ARA plug-ins can still be used in a DAW that hosts them.

A scope, never started. Asked for on 2026-12-01: hosting ARA 2 plug-ins (Melodyne, SpectraLayers, RX Spectral Editor, VocAlign, Revoice Pro and the like) in the multitrack session. That is the `ara2` row of the [comparison](../compare/MATRIX.md), where Torqwave is marked **no**, and every release announcement since 0.23.0 lists it among the gaps. Nothing here is built, and nothing here is agreed: the decisions below each end with a recommendation and wait for a yes.

The first version this plan proposes: **VST3 ARA plug-ins on mono and stereo audio tracks, one ARA plug-in per track, with Torqwave's clip fades, gain and gain lines still heard, saved in the session, undone with the session, and bounced the same as played.** It is tested by hand on macOS only. Windows and Linux builds get the same code, tested only by the automated tests against the SDK's own test plug-in: no Windows machine with an ARA plug-in is available to test on, and there are next to no ARA plug-ins for Linux.

## Where things stand

- **No ARA anywhere.** No ARA header is vendored, `torq::PluginDescription` has no ARA flag, the scanner does not look for ARA factories, and no clip knows about a plug-in. The JUCE-era builds were configured with `JUCE_PLUGINHOST_ARA=0`, and since 0.25.0 JUCE is gone, so there is no library to switch on: an ARA host has to be written, clean-room, like the rest of TorqCore.
- **The plug-in formats are Torqwave's own code.** `TorqCore/src/plugins/Vst3Host.cpp` (2,295 lines) declares the VST3 COM interfaces it needs itself (its own `FUnknown`, IIDs and vtables); `AuHostMac.mm` hosts AUv2 and AUv3; `Source/ClapHost.cpp` hosts CLAP 1.2 against the vendored MIT headers in `ThirdParty/clap`. Scanning runs out of process (`ScannerWorker`); plug-ins themselves run in the app's process, which ARA needs (the plug-in's document controller and its instances share memory).
- **The session model is a good fit for ARA's in most places.**
  - A clip's audio is an `AudioDocument::Snapshot`, a `shared_ptr<const AudioSnapshot>`: immutable, so an ARA plug-in's analysis threads can read it at any time without a lock. ARA's audio reader asks for exactly that.
  - A clip has a position, an offset into its audio and a length: an ARA playback region, almost field for field.
  - Plug-in latency is already compensated across tracks (`TrackEffects`), and an ARA renderer reports latency like any VST3.
  - The session has a tempo map, bars and beats, and markers: what an ARA plug-in reads as musical context.
- **And awkward in four.** Each needs a rule in the first version (see Decision 4):
  - **Comps:** a clip may play different takes in different parts, crossfaded at the joins.
  - **Tempo-following clips:** their `audio` is a render, stretched by Torqwave from `tempoFollow.original`, and re-rendered whenever the tempo map changes.
  - **Clip effects:** `effects.chain` and `effects.semitones` are rendered in the background into `effects.rendered`, which playback reads in place of the audio.
  - **5.1 and 7.1 tracks:** `TrackEffects` runs each plug-in once per channel pair, on copies.
- **Torqwave already has a pitch editor.** The Pitch Editor finds notes and moves them by PSOLA, writing the result into the clip's own copy of its audio. ARA would not replace it; it would let users who own Melodyne (or similar) edit non-destructively with the tool they know.
- **Undo is whole-state.** `Session` keeps snapshots of `SessionState`; effects' settings live outside the undo steps. ARA plug-ins keep their own undo for their own edits (the SDK has postponed host undo integration to a later release), so the host only has to keep its own model and the plug-in's in step.

### What is installed on the development Mac

Checked on 2026-12-01: **SpectraLayers 13** (VST3 ARA, universal), and **RX 10 Spectral Editor** and **RX 10 Music Rebalance** (AU ARA, Intel only, so only under Rosetta). These three are the by-hand test set, all on macOS: SpectraLayers for VST3 (the first version's format), the two RX plug-ins for AU later. Melodyne is not needed to build or test this; without it, the testing notes say "not tested with Melodyne". No ARA plug-in can be tested on Windows.

## What the others do

From the comparison's own sources (snapshot 0.25.1):

| Product | `ara2` | How |
| :--- | :--- | :--- |
| Cubase | yes | ARA extensions per audio track or per event (Pro and Artist) |
| Pro Tools | yes | per track or per clip |
| REAPER | yes | ARA 2 VST3 plug-ins (not AU) |
| Fender Studio Pro | partial | ARA effects per event; the manual does not name ARA 2 |
| Logic Pro | not confirmed | no mention in the 13.0 guides |
| Ableton Live | no | listed as new in Live 13, announced for early 2027 |
| Bitwig, FL Studio, Reason, Ardour | no | |
| SpectraLayers, RX, WaveLab | yes / partial / partial | these are ARA plug-ins (or extensions), not hosts |

So among the ten DAWs, three host ARA 2 outright. The two models in use are **per track** (one plug-in sees every clip on the track) and **per clip**. Both come down to the same thing in the API, as below.

## What ARA 2 asks of a host

The ARA SDK is Celemony's, on GitHub, under the **Apache License 2.0** since 2021. The current release is **2.3.0** (2025-11-07), which made CLAP and AAX full companion APIs and added a notification that the plug-in's private state changed (`notifyDocumentDataChanged`), so the host knows to save. The API itself is C headers (`ARAInterface.h`, 3,798 lines) plus one small header per companion format. A C++ helper library (`ARA_Library`) and examples (`ARA_Examples`, including a test plug-in and a test host) are separate repositories.

In short:

- **A document controller** per plug-in product per session. The host describes its session to it as a graph: document, musical contexts, region sequences (usually tracks), audio sources (the audio files), audio modifications (the plug-in's edits of a source) and playback regions (where a modification plays on the timeline). Changes are sent between `beginEditing` and `endEditing`.
- **Interfaces the host implements:**
  - **Audio access:** random reads of any audio source, from any thread.
  - **Archiving:** stores and restores the plug-in's document state.
  - **Content access:** the host offers tempo entries, bar signatures, key signatures and chords.
  - **Model updates:** analysis progress, content changed, private state changed.
  - **Playback control:** the plug-in asks the host to start, stop or locate.
- **Plug-in instances bound to the document controller with roles:**
  - **Playback renderer:** renders the regions assigned to it, ignoring its audio input.
  - **Editor renderer:** previews while editing.
  - **Editor view:** shows the regions the host's selection points at.
- **The host must call `notifyModelUpdates` regularly** on the model thread, or the plug-in's analysis results never arrive.
- **Companion formats:**
  - **VST3:** a factory class of category `ARA Main Factory Class` (`ARA::IMainFactory`), and `ARA::IPlugInEntryPoint2::bindToDocumentControllerWithRoles` on the component, called before the processor is set up.
  - **AUv2:** the `kAudioUnitProperty_ARAFactory` ('AraF') and `kAudioUnitProperty_ARAPlugInExtensionBindingWithRoles` ('AraE') properties.
  - **CLAP:** `org.ara-audio.ara.factory/2` from the entry's `get_factory`, and `org.ara-audio.ara.pluginextension/2` from the plug-in.
  - **AUv3:** support is postponed in the SDK itself.

## The decisions that shape it

### 1. How the SDK comes in

- **A. Vendor the ARA_API headers only, into `ThirdParty/ara`** (as CLAP's are in `ThirdParty/clap`), pinned to the `releases/2.3.0` tag, with its `LICENSE.txt` and a NOTICE entry. The host side is written from the API's headers and its PDF documentation. `ARAInterface.h`, `ARAAudioUnit.h` and `ARACLAP.h` are C and can be included as they are. `ARAVST3.h` is C++ that needs Steinberg's own `FUnknown` headers, which Torqwave does not use; its three interfaces and their IIDs (`IMainFactory`, `IPlugInEntryPoint`, `IPlugInEntryPoint2`) are restated in `Vst3Host.cpp`, as the VST3 interfaces already are. This keeps TorqCore's first rule: only system APIs and pure C/COM plug-in ABI definitions.
- **B. Use `ARA_Library`'s host dispatch classes.** Less to write, and a third-party C++ library inside TorqCore, which its rules forbid.
- **Licence:** Apache 2.0 code may be combined into an AGPL-3.0 program (the one-way compatibility that holds for the GPL version 3 family). The obligations are to keep the licence and NOTICE text and mark changes.
- **Recommended: A.** One question for the maintainer: TorqCore's clean-room rule forbids reading JUCE's source. Reading Celemony's own `ARA_Library` and `ARA_Examples` (the spec owner's Apache 2.0 reference code) as documentation is a different case, and this plan assumes it is allowed. It is never to be copied without its licence.

### 2. Where an ARA plug-in sits in a session

- **Per track** (Cubase's track extension, REAPER's track FX): the user puts the plug-in on a track, and every audio clip on the track becomes one of its playback regions. One window shows the whole track, which is how Melodyne is mostly used.
- **Per clip** (Cubase's event extension): the user puts it on one clip. Useful for a fix on one phrase, and more clutter in the model.
- **Recommended: per track for the first version.** The plug-in is chosen from a new **ARA Extension** slot above the track's insert chain (in the Track Inspector and the rack), not as an ordinary insert, because it replaces what the track's clips play rather than processing the track. Per clip can follow with no change to the model below.

### 3. How it is rendered, so that clip fades and gain still work

An ARA renderer reads its regions straight from the audio sources and plays the result. If one renderer played every clip on a track, Torqwave could no longer apply each clip's fades, gain, gain line and mute, because they would arrive already summed. The SDK's documentation names this problem and two answers:

- **One renderer per clip.** The simplest, and one plug-in instance for every clip on the track.
- **Round-robin renderers per track:** as many renderer instances as there are clips sounding at once on the track (counting each region's head and tail time), with the clips dealt out so no renderer ever has two overlapping. Each renderer's output is then one clip's signal at a time, and the host applies that clip's fades and gain to it before summing.
- **Recommended: round-robin.** Most tracks need one or two renderers; a track of crossfaded clips needs two. The clip's signal then goes through the same fade, gain-line and gain code as a plain clip (`SessionSource`), into the track's inserts. One editor-view instance per track is bound for the plug-in's window. Bounces, mixdowns and stems use renderer instances of their own in offline mode, so a bounce can run while the session plays, and Phase 0 checks that they come out sample for sample as played.
- **Not recommended for the first version:** rendering ARA output in the background into a cache, as clip effects are. It would keep plug-in work off the audio thread, but a note dragged in Melodyne during playback must be heard at once, not after a re-render. Worth measuring later as an option for frozen tracks.

### 4. How Torqwave's clips map onto ARA's model

| Torqwave | ARA | Notes |
| :--- | :--- | :--- |
| the session | document | one per ARA plug-in product in use |
| session tempo map, bars, key (when it has one) | musical context | one, read through content readers (tempo entries, bar signatures) |
| a track with an ARA extension | region sequence | carries the track's name and colour |
| a clip's take (its `AudioDocument::Snapshot`) | audio source | its persistent ID is a UUID stored with the take, not the file path |
| a clip | audio modification | one per clip, so two copies of a phrase can be edited apart; a duplicated clip clones its modification |
| a clip's position, offset and length | playback region | in seconds, at the session's rate |

The first version's rules for the four awkward cases. Each is a message, never a silent change:

- **Comps:** the plug-in plays the active take only, and the clip says so; **Flatten Comp** (a new command, one undo step) makes one take of the comp first. Later: one region per comp segment, with the joins' crossfades applied as fades.
- **Tempo-following clips:** an ARA extension cannot be added to a track that has any, and following can't be turned on for a clip on a track that has one. The plug-in would be reading a render that changes with every tempo edit, and both would be stretching. Later: hand the tempo map to the plug-in and let it stretch, where it says it can (`kARAPlaybackTransformationTimestretchReflectingTempo`).
- **Clip effects:** a clip with clip effects on an ARA track plays without them, marked on the clip, until they are removed or the ARA output is rendered (below).
- **5.1 and 7.1 tracks:** the ARA Extension slot is offered on mono and stereo tracks only. ARA 2.2 has surround audio sources; Torqwave's per-pair copies do not fit them, so this waits for real use.
- **Destructive edits under a plug-in:** the editor's edits of a file, the Pitch Editor's Apply, and Replace with Bounce make a new snapshot. Doing that under an ARA plug-in loses that plug-in's edits of the clip, because they belong to the old audio. Torqwave asks first, and offers **Render ARA to Audio** instead.
- **Render ARA to Audio** (a clip, or every clip of the track): renders the clip through its plug-in, offline, into new audio for the clip, as one undo step, and detaches its modification. It is the way out of every rule above, and the way to hand a finished vocal to a machine that has no Melodyne.

### 5. Saving, undo and recovery

- **Saving:** the `.tqsession` gets one `ARA_DOCUMENT` element per plug-in product, holding:
  - its factory ID and the plug-in's description;
  - the archive the plug-in stored, as Base64;
  - the persistent IDs that tie the archive's objects to Torqwave's takes and clips.

  ARA 2's partial archiving (`storeObjectsToArchive` with a filter) also lets one clip's modification travel with the clip on copy and paste between sessions, and into clip and track templates. Old sessions load as before; a session with ARA data opened where the plug-in is missing keeps the data untouched, says which plug-in it needs, and plays the clips dry.
- **Saved when it changes:** 2.3's `notifyDocumentDataChanged` marks the session as needing a save, and `SessionRecovery`'s autosave includes the archive. With plug-ins older than 2.3, Torqwave asks for a store at each save and each autosave.
- **Undo:** after every change of `SessionState` (an edit, an undo, a redo), Torqwave diffs the ARA-relevant part of the old and new states. That part is the tracks with extensions, their clips and those clips' takes. It sends the plug-in the creates, updates and destroys in one `beginEditing`/`endEditing`.
  - A clip deleted and then brought back by undo must come back with its edits. So an audio modification is not destroyed while any step in the history still refers to its clip. It is only taken out of the model (its region destroyed), and destroyed for good when the history drops the last step that had it.
  - The plug-in's own edits stay in its own undo, in its own window, as in every other host until the SDK's undo integration ships.

### 6. Threads

- **Audio reads** come from the plug-in's own threads, at any time. They read the take's snapshot, which never changes once made. A source whose snapshot is replaced is first disabled for reading (`enableAudioSourceSamplesAccess`), then updated and re-enabled.
- **Model updates:** a timer on the message thread calls `notifyModelUpdates` (about 30 times a second) and turns what comes back into clip badges: analysis progress, and "content changed" (which redraws the clip, and marks the session for saving).
- **Playback control requests** go to the transport, on the message thread.
- **Plug-in instances** are created and bound on the message thread before `setupProcessing`, the order the VST3 companion API requires. Whether the hand-written VST3 host already holds to that order everywhere is one of Phase 0's questions.
- **The audio thread** sees only renderers and their regions. Region assignment changes are handed over as `TrackEffects` hands over chain changes: a track being changed plays silence for that block.

### 7. Scanning and the plug-in list

- **VST3:** a factory class of category `ARA Main Factory Class` (also listed in `moduleinfo.json` where a bundle has one; of the 390 VST3 bundles on the development Mac, only 9 have that file, so the scanner must ask the factory).
- **AUv2:** the component's `ARA` tag in its `AudioComponents` entry, then `kAudioUnitProperty_ARAFactory`.
- **CLAP:** `get_factory ("org.ara-audio.ara.factory/2")`, and the draft ID for older plug-ins.
- **What is kept:** `PluginDescription` gains `hasAraExtension` (written as an `ara` attribute only when true, so older caches load unchanged). It also keeps the factory's ID, its API generation, the content types it reads and gives, its playback transformations, and the archive IDs it can read (`compatibleDocumentArchiveIDs`, so an archive from an older version of the plug-in still opens).
- **Rescanning:** a cache written before this release has no ARA flags. The first scan after updating re-checks only VST3, AU and CLAP plug-ins whose files carry ARA's marks, rather than rescanning everything.
- **Choosing a plug-in:** the ARA Extension menu lists only plug-ins with the flag, and the Plug-ins window gets an ARA column. Ask Torq's catalogue learns the flag, so "open this vocal in Melodyne" can be a plan.

### 8. What the user sees

- **Track Inspector and rack:** an **ARA Extension** slot above the inserts, with the menu of ARA plug-ins, bypass, and Open.
- **On a clip:** a small ARA mark; the plug-in's analysis progress while it reads the clip; and right-click **Edit in (the plug-in's name)** (opens the editor view with that clip selected, through `notifySelection`), **Render ARA to Audio**, and **Detach** (drops the clip's edits, one undo step).
- **The selection follows:** selecting clips or a time range in the session selects them in the plug-in's window.
- **Later, notes and chords back into the session:** a plug-in that gives notes (`kARAContentTypeNotes`, Melodyne does) can be read back. **Notes to MIDI Clip** puts them on an instrument track, beside 0.23.0's own Audio to MIDI. Its chords and key can be shown in the session's bar ruler.

### 9. Zero telemetry

ARA makes no network calls of its own and Torqwave adds none. A plug-in's own licence checks are the plug-in's, as with any plug-in today. The SDK's licence-management calls (for using an ARA plug-in as an engine without its window) are not used.

## What is proposed

Sizes as in the other plans: days of work, one person, with tests.

### Phase 0: find out (about four days, no feature)

- Vendor ARA_API 2.3.0; build `ARA_Examples`' test plug-in (VST3 and CLAP) and the SDK's test host on macOS, Windows and Linux, as test fixtures only, never shipped.
- In a test, through `Vst3Host`: find the factory, make a document controller, describe one source and one region, bind a playback renderer, play the region, and check the output against the source, sample for sample. The test plug-in passes its source through.
- The same against **SpectraLayers 13** by hand on the development Mac: does it open, analyse, show the clip, and play it back edited?
- Measure the cost of round-robin: memory and start-up time per renderer instance for SpectraLayers, on a 40-clip vocal track.
- Write down what the hand-written VST3 host must change: its call order, `IPlugInEntryPoint2` on the component, and processing with no audio input.
- Ends with a yes or no, the numbers, and answers to the open questions below.

### Phase 1: the host core in TorqCore (about seven days)

- `TorqCore/src/plugins/AraHost.cpp` and `tq/AraHost.h`: document controller lifetime, the model graph and its edit cycle, the five host interfaces, the model-update timer, persistent IDs, archive store and restore (whole and partial), and its own tests against the test plug-in.

### Phase 2: VST3 companion and scanning (about three days)

- The three ARA interfaces in `Vst3Host.cpp`, binding with roles, the scanner's ARA check, `PluginDescription`'s new fields, and the targeted rescan.

### Phase 3: the session (about nine days)

- The ARA Extension slot in `TrackEffects` and its save format.
- The mapping and the state diff after every session change.
- Round-robin renderers in `SessionSource`, with fades, gain lines, gain and mute after them, and latency compensation.
- Offline renderers for bounces, mixdowns and stems.
- The `.tqsession` element, recovery, and missing-plug-in handling.
- The four rules of Decision 4, Flatten Comp, Render ARA to Audio, and Detach.

### Phase 4: the user's side (about five days)

- The slot, the clip mark and progress, Edit in, the selection sync, the Plug-ins window's ARA column, and Ask Torq's flag.
- The guide: a section in [Effects and the rack](../guide/04-effects-and-the-rack.md) and in [Multitrack sessions](../guide/06-multitrack-sessions.md), with screenshots.

### Phase 5: CLAP and AUv2 (about three days)

- CLAP's factory and plug-in extension. Small once VST3 works: CLAP is the only companion API with a test plug-in from the SDK on all three systems.
- AUv2's two properties, tested by hand with the RX 10 AU ARA plug-ins under Rosetta. The `x86_64` half of the universal build is tested under Rosetta already.

### Phase 6: release

- The comparison's `ara2` cell moves to **yes** only when VST3 ARA works on macOS as documented, tested by hand. Its note must say what is missing and what is untested: AUv3, surround, per-clip extensions, and Windows and Linux tested only with the SDK's test plug-in, never with a commercial ARA plug-in.
- CHANGELOG, README, TESTING.md, the Quality page, and a by-hand test list naming each plug-in and version that was actually opened, and each that was not.

**About 31 days in all**, behind the TorqCore 0.25.x stabilisation that the roadmap puts first.

## How it is tested

- **Automated, on all three systems in CI:** against the SDK's test plug-in, built from source in the test build.
  - Model sync after every kind of session edit: move, trim, split, duplicate, delete, undo, redo, track delete.
  - An archive round trip through save and load.
  - Audio reads checked against the snapshot, sample for sample.
  - Playback through round-robin renderers, with fades and gain lines, equal sample for sample to the same clips without ARA.
  - Bounce equal to playback at block sizes 32, 512 and 4,096.
  - A clip deleted and undone keeps its modification.
  - A missing plug-in keeps the data.
  - Under TSan on macOS: reads from the plug-in's threads while the session is edited.
- **By hand, written down in TESTING.md:** SpectraLayers 13 (VST3, `arm64` and Rosetta), RX 10 Spectral Editor and Music Rebalance (AU, Rosetta), on macOS. Windows is not tested by hand with any ARA plug-in. Anything not opened is listed as not tested.
- **Not touched:** WaveSynth, so synth bit-identity is unaffected. It is still run before release, as always.

## Risks

- **The hand-written VST3 host.** ARA binding has to happen at an exact point in the component's life. A wrong order is a crash inside someone else's plug-in, and plug-ins built against Cubase and Studio One may lean on habits those hosts have and the API does not state.
- **Few plug-ins to test on.** One VST3 ARA plug-in (SpectraLayers) and two AU ones (RX 10, Intel only) are installed today, all on the Mac. The SDK's test plug-in is thorough, but it is not Melodyne, and plug-ins differ in what they expect of a host.
- **Windows, untested by hand.** The code is the same and the SDK's tests run there, but no commercial ARA plug-in has been opened on Windows. Its first real test will be a user's, and the release notes must say so.
- **Instance cost.** If a heavy ARA plug-in costs too much per instance, round-robin falls back to one renderer per track for that plug-in. Clip fades and gain lines are then not heard, and the clip says so. Phase 0's measurement decides.
- **Linux.** It builds and passes the SDK's tests, and no commercial ARA plug-in is known to run there. The release notes must say exactly that.
- **Scope creep.** Notes into MIDI, per-clip extensions, surround and comps-as-regions are each worth doing, and none is in the first version.

## Not in the first version

- AUv3 ARA (not yet in the SDK), and AAX (Torqwave does not host AAX).
- ARA plug-ins on 5.1 and 7.1 tracks.
- Per-clip extensions, and comps as one region per segment.
- Host undo integration (postponed in the SDK).
- ARA plug-ins used as analysis engines without their window.
- Torqwave itself as an ARA plug-in (its editor opened from inside another DAW, as WaveLab and SpectraLayers are). A different project, worth a scope of its own.

## Open questions for the maintainer

1. Per track first (recommended), or per clip?
2. Is reading Celemony's Apache 2.0 `ARA_Library` and `ARA_Examples` as reference allowed under TorqCore's clean-room rule?
3. The first version's rules for comps, tempo-following clips and clip effects: refuse with a message (recommended), or attempt them?
4. On Windows: ship ARA support built and passing the SDK's tests, marked in the release notes as never tested with a commercial ARA plug-in (recommended), or keep it switched off there until someone can test it?
5. Can the comparison cell say **yes** with VST3 only and macOS the only system tested by hand, or should it stay **partial** until AU and CLAP are in, or until Windows has been tried?
