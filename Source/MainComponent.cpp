#include "MainComponent.h"
#include "PatternEditorView.h"
#include "PatternPickerView.h"
#include "BinaryData.h"
#include "InstrumentKeys.h"
#include "SoundDrops.h"
#include "SamplerTrack.h"
#include "WaveSynth.h"
#include "DrumMachine.h"
#include "AiDecrypt.h"
#include "SequencePropertiesDialog.h"
#include "InstrumentPresets.h"
#include "BuildStamp.h"
#include "CopyLine.h"
#include "Platform.h"
#include "PreviousName.h"
#include "Navigation.h"
#include "Restoration.h"
#include "CentreChannel.h"
#include "PhaseCorrection.h"
#include "PitchCorrection.h"
#include "PitchEditor.h"
#include "Dereverb.h"
#include "Leveller.h"
#include "Generator.h"
#include "Instrument.h"
#include "NoteTools.h"
#include "PluginMenu.h"
#include "LossyFiles.h"
#include "Ffmpeg.h"
#include "SoundControls.h"
#include "Theme.h"
#include "BuiltInEffects.h"
#include "AudioToMidi.h"
#include "AudioFileIO.h"
#include "Bounce.h"
#include "SoundCategories.h"
#include "ClipList.h"
#include "MarkerTable.h"
#include "ClipProperties.h"
#include "TrackInspector.h"
#include "Metronome.h"
#include "MixerView.h"
#include "OfflineRender.h"
#include "PluginScanner.h"
#include "SampleRateConverter.h"
#include "SessionCollect.h"
#include "SessionRecovery.h"
#include "SequenceMidi.h"
#include "KeyShortcuts.h"
#include "SessionRecording.h"
#include "SpectralEdit.h"
#include "TimeStretch.h"
#include "ExtremeStretch.h"
#include "TrackTemplate.h"
#include "SessionNotes.h"
#include "UndoHistory.h"
#include "LevelsPanel.h"
#include "Analysis.h"
#include "Surround.h"
#include "AdmBwf.h"
#include "FlpImport.h"
#include "SpatialMonitorView.h"
#include "Video.h"
#include "Picture.h"
#include "FitTempoPanel.h"
#include "CrossfadePanel.h"
#include "Project.h"
#include "Resume.h"
#include "GuideView.h"

namespace
{
    constexpr const char* knownPluginsKey = "knownPlugins";
    constexpr const char* audioDeviceKey  = "audioDevice";
    constexpr const char* outputPairKey   = "outputPairFirstChannel";
    constexpr const char* lastFileKey     = "lastFile";
    constexpr const char* inputFirstKey   = "inputFirstChannel";
    constexpr const char* inputCountKey   = "inputNumChannels";
    constexpr const char* displayKey      = "display";
    constexpr const char* fadeShapeKey    = "editorFadeShape";
    constexpr const char* snappingKey     = "snapping";
    constexpr const char* gridSizeKey     = "gridSize";
    constexpr const char* midiClockKey    = "midiClockPort";
    constexpr const char* surfaceInKey    = "controlSurfaceIn";
    constexpr const char* surfaceOutKey   = "controlSurfaceOut";
    constexpr const char* crossfadingKey  = "crossfading";
    constexpr const char* rippleKey       = "ripple";   // 0 off, 1 the clip's track, 2 every track
    constexpr const char* zeroCrossingsKey = "zeroCrossings";
    constexpr const char* selectZeroCrossingsKey = "selectZeroCrossings";
    constexpr const char* prerollKey      = "preroll";
    constexpr const char* postrollKey     = "postroll";
    constexpr const char* laneHeightKey   = "laneHeight";
    constexpr const char* trackListWidthKey = "trackListWidth";
    constexpr const char* loopPlaybackKey = "loopPlayback";
    constexpr const char* fileTabsKey = "fileTabs";
    constexpr const char* infoLineKey = "infoLine";
    constexpr const char* projectHistoryKey = "projectHistory";
    constexpr const char* rackShownKey    = "rackShown";
    constexpr const char* openPreviewKey  = "previewInOpenPanel";
    constexpr const char* waveShareKey    = "waveformShare";
    constexpr const char* workspacesKey   = "workspaces";
    constexpr const char* classicFilesMigratedKey = "classicFilesDefaultMigrated";
    constexpr const char* themeKey        = "theme";
    constexpr const char* accentKey       = "accent";
    constexpr const char* waveformColourKey = "waveformColour";
    constexpr const char* timeFormatKey   = "timeFormat";
    constexpr const char* libraryShownFormatsKey = "libraryShownFormats";
    constexpr const char* libraryFoldersLeftOutKey = "libraryFoldersLeftOut";
    constexpr const char* sequenceLibraryFolderKey = "sequenceLibraryFolder";
    constexpr const char* transposeDropsKey = "sequenceTransposeDrops";

    // The dock's panels.
    namespace Panels
    {
        const torq::String editor { "editor" }, rack { "rack" }, selection { "selection" }, mixer { "mixer" },
                           clipProperties { "clipProperties" }, clipList { "clipList" }, markers { "markers" },
                           history { "history" }, notes { "notes" }, files { "files" }, levels { "levels" },
                                spectrum { "spectrum" }, phase { "phase" }, video { "video" }, pitch { "pitch" }, tonalBalance { "tonalBalance" }, statistics { "statistics" },
                           pianoRoll { "pianoRoll" }, score { "score" }, spatial { "spatial" }, keyboard { "keyboard" }, inspector { "inspector" }, sequenceLibrary { "sequenceLibrary" },
                           sequencer { "sequencer" }, ideaBoard { "ideaBoard" }, patternEditor { "patternEditor" }, patternPicker { "patternPicker" };

        torq::StringArray all()
        {
            return { editor, rack, selection, mixer, clipProperties, clipList, markers, history, notes, files, levels, spectrum, phase, video, pitch, tonalBalance, statistics, pianoRoll, score, spatial, keyboard, inspector, sequenceLibrary, sequencer, ideaBoard, patternEditor, patternPicker };
        }
    }

    /** The workspaces Torqwave comes with: Classic, the editor with the open files on the left and
        the effects rack and selection on the right (matching Adobe Audition's default layout); Editing,
        adding the undo history among the rack's tabs and the levels along the bottom; Multitrack, with
        the mixer under the editor, the clip panels beside it, and the Track Inspector and Sequence
        Library as tabs on its left; Sequencer, the Sequencer window in front of the editor with the
        Sequence Library on its left and the Idea Board under it. */
    std::vector<std::pair<torq::String, Dock::Layout>> builtInWorkspaces()
    {
        using Dock::Side;
        auto classic = Dock::Layout::single (Panels::editor);
        classic.dock (Panels::files, Panels::editor, Side::left, 0.20);
        classic.dock (Panels::rack, Panels::editor, Side::right, 0.26);
        classic.dock (Panels::selection, Panels::rack, Side::bottom, 0.2);

        auto editing = classic;
        editing.dock (Panels::history, Panels::rack, Side::centre);
        editing.bringToFront (Panels::rack);
        editing.dockAtEdge (Panels::levels, Side::bottom, 0.12);

        auto multitrack = Dock::Layout::single (Panels::editor);
        multitrack.dock (Panels::rack, Panels::editor, Side::right, 0.26);
        multitrack.dock (Panels::markers, Panels::rack, Side::centre);
        multitrack.dock (Panels::clipList, Panels::rack, Side::centre);
        multitrack.bringToFront (Panels::rack);
        multitrack.dock (Panels::clipProperties, Panels::rack, Side::top, 0.4);
        multitrack.dockAtEdge (Panels::mixer, Side::bottom, 0.3);
        multitrack.dock (Panels::patternEditor, Panels::mixer, Side::centre);
        multitrack.bringToFront (Panels::mixer);
        multitrack.dock (Panels::inspector, Panels::editor, Side::left, 0.16);
        multitrack.dock (Panels::patternPicker, Panels::inspector, Side::centre);
        multitrack.dock (Panels::sequenceLibrary, Panels::inspector, Side::centre);   // a tab beside the inspector
        multitrack.bringToFront (Panels::inspector);

        auto analysis = Dock::Layout::single (Panels::editor);
        analysis.dock (Panels::rack, Panels::editor, Side::right, 0.26);
        analysis.dockAtEdge (Panels::spectrum, Side::bottom, 0.34);
        analysis.dock (Panels::phase, Panels::spectrum, Side::right, 0.22);
        analysis.dockAtEdge (Panels::levels, Side::bottom, 0.1);

        auto sequencer = Dock::Layout::single (Panels::editor);
        sequencer.dock (Panels::sequencer, Panels::editor, Side::centre);   // a tab in front of the editor
        sequencer.bringToFront (Panels::sequencer);
        sequencer.dock (Panels::sequenceLibrary, Panels::sequencer, Side::left, 0.2);
        sequencer.dock (Panels::ideaBoard, Panels::sequencer, Side::bottom, 0.35);

        return { { "Classic", classic }, { "Editing", editing }, { "Multitrack", multitrack }, { "Analysis", analysis }, { "Sequencer", sequencer } };
    }

    // Input choice IDs: none, a stereo pair from channel n, or mono channel n.
    constexpr int noInputId = 1, stereoInputBase = 1000, monoInputBase = 2000;

    enum CommandIDs
    {
        cmdOpen = 1, cmdSave, cmdSaveAs,
        cmdUndo, cmdRedo, cmdCut, cmdCopy, cmdPaste, cmdDelete, cmdSelectAll, cmdCrop,
        cmdGain, cmdNormalize, cmdFadeIn, cmdFadeOut, cmdSilence, cmdInvert, cmdReverse, cmdApplyRack,
        cmdPlayPause, cmdGoToStart, cmdGoToEnd,
        cmdZoomIn, cmdZoomOut, cmdZoomFit, cmdZoomSelection,
        cmdPlugins, cmdAudioSettings, cmdSaveRack, cmdLoadRack,
        cmdRecord,
        cmdAddMarker, cmdPreviousMarker, cmdNextMarker, cmdDeleteAllMarkers,
        cmdConvertRate,
        cmdShowWaveform, cmdShowSpectrogram, cmdShowBoth,
        cmdSpectralAttenuate, cmdSpectralRemove,
        cmdLoudnessStats, cmdMatchLoudness,
        cmdCaptureNoisePrint, cmdNoiseReduction, cmdClickRepair,
        cmdMultitrack, cmdNewSession, cmdOpenSession, cmdImportToSession, cmdAddTrack, cmdDeleteTrack, cmdSplitClip,
        cmdAddBus, cmdSnapping, cmdMixDown, cmdCrossfade, cmdWriteAutomation, cmdLoopRecording, cmdInputMonitoring, cmdMetronome, cmdCountIn, cmdTempo, cmdBarsAndBeats, cmdMixer,
        cmdDuplicateClip, cmdBounceTrack, cmdMoveTrackUp, cmdMoveTrackDown,
        cmdNudgeEarlier, cmdNudgeLater, cmdExportStems, cmdClipProperties,
        cmdRepeatClip, cmdReverseClip, cmdRecordingOptions,
        cmdTallerTracks, cmdShorterTracks, cmdLockClip, cmdMuteClip, cmdClipList, cmdDuplicateTrack, cmdHideTrack, cmdShowAllTracks, cmdSelectTrackClips, cmdSelectClipsAfter, cmdMoveClipsToCursor, cmdCloseGaps, cmdZeroCrossings, cmdStretchClip, cmdShiftPitch, cmdUndoHistory, cmdSaveTrackTemplate, cmdAddFromTemplate, cmdSaveCopyWithAudio,
        cmdClearRange, cmdDeleteTime, cmdInsertTime, cmdCutTime, cmdCopyTime, cmdPasteTime, cmdTempoChange, cmdMarkerList, cmdExportMarkers, cmdExportRegions, cmdQuantize, cmdLoopPlayback, cmdKeyShortcuts, cmdFreezeTrack, cmdGroupClips, cmdUngroupClips, cmdClipGainLines, cmdAddFolder, cmdExportFolderStems, cmdSessionNotes, cmdSelectBetweenMarkers, cmdSelectClipsInRange, cmdTapTempo, cmdGoToTime, cmdTrimStartToCursor, cmdTrimEndToCursor, cmdNextClip, cmdPreviousClip, cmdExportClips, cmdDuplicateTime, cmdRegionFromClips, cmdUnsoloAll, cmdUnmuteAll, cmdTrackAbove, cmdTrackBelow, cmdRemoveDc, cmdSwapChannels, cmdInsertSilence, cmdTrimSilence, cmdMixToMono, cmdMakeStereo, cmdSelectAudible, cmdBalance, cmdSetSelection, cmdPasteMix, cmdSaveSelection, cmdSaveRegions, cmdSelectRegion, cmdMarkersAtIntervals, cmdRegionsFromMarkers, cmdRenameMarkers, cmdImportMarkers, cmdFindClipping, cmdFindSilence, cmdMarkersAtSilences, cmdShortenPauses, cmdFitRegions, cmdRegionsOverClips, cmdSelectClipsInRegion, cmdLoopRegion, cmdNextRegion, cmdPreviousRegion, cmdCopySelectionTime, cmdStepSelectionLater, cmdStepSelectionEarlier, cmdDoubleSelection, cmdHalveSelection, cmdSelectionToZero, cmdCrossfadeLoop, cmdRepeatSelection, cmdPasteFill, cmdInvertLeft, cmdInvertRight, cmdSilenceLeft, cmdSilenceRight, cmdLeftToRight, cmdRightToLeft, cmdNoiseGate, cmdMarkClipping, cmdRepair, cmdFadeEdges, cmdCropMargins, cmdSavePieces, cmdDeleteMarkersInSelection, cmdMoveMarkersInSelection, cmdMarkersToZero, cmdGainRamp, cmdPanRamp, cmdStereoWidth, cmdRegionsOverSounds, cmdNextSound, cmdTremolo, cmdEcho, cmdSilenceOutside, cmdNormalizeRegions, cmdFadeRegions, cmdPreviousSound, cmdEqBand, cmdParametricEq, cmdCompressor, cmdLimiter, cmdChorus, cmdFlanger, cmdPhaser, cmdReverb, cmdConvolutionReverb, cmdGraphicEq10, cmdGraphicEq31, cmdAbout, cmdReverseRegions, cmdStop, cmdShowRack, cmdMultiband, cmdDeEsser,
        cmdShowSelectionPanel, cmdSaveWorkspace, cmdResetWorkspace, cmdDeleteWorkspace,
        cmdShowFiles, cmdCloseFile, cmdNextFile, cmdPreviousFile, cmdShowLevels, cmdShowSpectrum, cmdShowPhase,
        cmdMaximizeEditor, cmdResetVerticalZoom, cmdPreviousEdge, cmdNextEdge, cmdRepeatLast, cmdRemoveHum, cmdDeclip, cmdGenerateTone, cmdGenerateNoise,
        cmdBoxTool, cmdLassoTool, cmdBrushTool, cmdBrushLarger, cmdBrushSmaller, cmdSpectralHeal, cmdExportLossy, cmdShowFileTabs, cmdExportFfmpeg, cmdFileInfo, cmdBatchProcess, cmdRecordSequence, cmdPlaySequence,
        cmdSurroundFoldDown, cmdSurroundOutputs, cmdSaveChannels, cmdNewFromChannels,
        cmdShowVideo, cmdAttachVideo, cmdSaveIntoVideo, cmdOpenProject, cmdSaveProject, cmdSaveProjectAs, cmdKeepProjectHistory, cmdContinueLeftOff,
        cmdSurroundMaster, cmdStretch, cmdPitch, cmdDereverb, cmdLevelSpeech, cmdVideoStart, cmdDetachVideo, cmdCentreChannel, cmdPhaseCorrection, cmdGenerateTones, cmdPitchCorrection, cmdShowPitchEditor,
        cmdSevenOneMaster, cmdMeetDeliverySpec, cmdShowSoundLibrary, cmdDynamicEq, cmdMultibandWidth, cmdExciter, cmdMaximizer, cmdTransientShaper, cmdCaptureMatchReference, cmdCaptureMatchReferenceFromFile, cmdMatchEq, cmdShowTonalBalance, cmdDither, cmdDialogueIsolation, cmdAdaptiveDenoise, cmdMouthDeClick, cmdDeCrackle, cmdDePlosive, cmdBreathControl, cmdSpill, cmdWowFlutter, cmdSpectralRecovery, cmdRebalance, cmdCaptureAmbience, cmdAmbienceMatch, cmdDialogueContour, cmdAzimuth, cmdCodecPreview,
        cmdNudgeStartEarlier, cmdNudgeStartLater, cmdNudgeEndEarlier, cmdNudgeEndLater, cmdSelectZeroCrossings, cmdBrushLighter, cmdBrushHeavier, cmdShowStatistics,
        cmdTimeMinutesSeconds, cmdTimeDecimalSeconds, cmdTimeSamples, cmdTimeSmpte24, cmdTimeSmpte25, cmdTimeSmpte2997Drop, cmdTimeSmpte2997, cmdTimeSmpte30,   // one a TimeFormat::Kind, in its order
        cmdExtremeStretch, cmdNewFile, cmdSettings, cmdGenerateInstrument, cmdShowPianoRoll, cmdShowScore, cmdShowKeyboard, cmdRecordNotes, cmdCaptureMidi, cmdImportMidi, cmdExportMidi, cmdAddInstrumentTrack, cmdOpenTrackInstrument,
        cmdTrackToolSelect, cmdTrackToolDraw, cmdTrackToolSplit, cmdTrackToolStretch, cmdTrackToolGlue, cmdTrackToolRange, cmdTrackToolMute,   // one a MultitrackView::Tool, in its order
        cmdTimeWithBars, cmdMusicalTimebase, cmdTransposeNotes, cmdNoteVelocity, cmdQuantizeNotes, cmdTimeTool,
        cmdUserGuide, cmdShortcutList, cmdSplitAllTracks, cmdRippleOff, cmdRippleTrack, cmdRippleAll,
        cmdLayerClips, cmdClipToFront, cmdClipToBack,
        cmdTakeOutOfFolder,
        cmdAskTorqwave,
        cmdSaveInstrumentPreset,
        cmdLoopToSelection, cmdClearLoop, cmdInfoLine, cmdTrackInspector, cmdSilenceInstruments,
        cmdShowTakes, cmdFlattenComp,
        cmdAddSection, cmdPlayArrangement, cmdFlattenArrangement,
        cmdAddVca, cmdAllAutomationOff, cmdAllAutomationRead, cmdAllAutomationTouch, cmdAllAutomationLatch, cmdAllAutomationWrite,
        cmdControlSurface, cmdLearnPlay, cmdLearnStop, cmdLearnRecord, cmdForgetMidiLearn,
        cmdEditInPlace, cmdBackToClip, cmdClipEffects, cmdCombineSound, cmdAddToLibrary,
        cmdTimeSmpte23976, cmdSessionTimecode, cmdFindCuts, cmdMarkHit, cmdFitTempoToHits,
        cmdStoreScene, cmdSaveChannelStrip, cmdApplyChannelStrip,
        cmdShowSequenceLibrary, cmdAddToSequenceLibrary, cmdShowSequencer, cmdShowIdeaBoard,
        cmdCrossfadeSelected, cmdEditCrossfade,
        cmdNewFromClipboard, cmdHandTool,
        cmdSamplerFromSelection,
        cmdSpatialMaster, cmdShowSpatialMonitor, cmdReverseSpatialOrbit, cmdExportAdmBwf, cmdExportAdmBwfItu, cmdImportAdmBwf,
        cmdShowPatternEditor, cmdShowPatternPicker, cmdTogglePatternPlayMode, cmdAddPatternTrack,
        cmdImportFlp,
        cmdCount   // one past the last command: every id before it is registered
    };

    /** Commands that work on the open file only, off while the session is showing. */
    bool isEditorOnly (int id)
    {
        return (id >= cmdCut && id <= cmdApplyRack) || id == cmdZoomSelection
            || (id >= cmdAddMarker && id <= cmdConvertRate) || (id >= cmdSpectralAttenuate && id <= cmdClickRepair)
            || (id >= cmdRemoveDc && id <= cmdSaveRegions) || (id >= cmdFindClipping && id <= cmdShortenPauses)
            || (id >= cmdStepSelectionLater && id <= cmdSavePieces) || id == cmdMarkersToZero || (id >= cmdGainRamp && id <= cmdGraphicEq31) || id == cmdReverseRegions || id == cmdMultiband || id == cmdDeEsser || id == cmdDynamicEq || id == cmdMultibandWidth || id == cmdExciter || id == cmdMaximizer || id == cmdTransientShaper || (id >= cmdCaptureMatchReference && id <= cmdMatchEq) || id == cmdDither || id == cmdDialogueIsolation || id == cmdAdaptiveDenoise || (id >= cmdMouthDeClick && id <= cmdCodecPreview) || (id >= cmdNudgeStartEarlier && id <= cmdBrushHeavier)
            || id == cmdRemoveHum || id == cmdDeclip || id == cmdGenerateTone || id == cmdGenerateNoise
            || (id >= cmdBoxTool && id <= cmdExportLossy) || id == cmdTimeTool || id == cmdHandTool || id == cmdExportFfmpeg || id == cmdFileInfo
            || id == cmdRecordSequence || id == cmdPlaySequence || id == cmdSaveChannels
            || id == cmdStretch || id == cmdExtremeStretch || id == cmdPitch || id == cmdDereverb || id == cmdLevelSpeech || id == cmdCentreChannel || id == cmdPhaseCorrection || id == cmdGenerateTones || id == cmdPitchCorrection
            || id == cmdGenerateInstrument || id == cmdSamplerFromSelection;
    }

    /** View > Time Format's command for each TimeFormat::Kind, in its order (23.976 came later, so its id is out of line). */
    constexpr std::array<int, (size_t) TimeFormat::Kind::count> timeFormatCommands {
        cmdTimeMinutesSeconds, cmdTimeDecimalSeconds, cmdTimeSamples, cmdTimeSmpte23976, cmdTimeSmpte24, cmdTimeSmpte25, cmdTimeSmpte2997Drop, cmdTimeSmpte2997, cmdTimeSmpte30
    };

    TimeFormat::Kind timeFormatOf (int commandId)
    {
        const auto i = std::find (timeFormatCommands.begin(), timeFormatCommands.end(), commandId) - timeFormatCommands.begin();
        return (TimeFormat::Kind) torq::jlimit (0, (int) TimeFormat::Kind::count - 1, (int) i);
    }

    torq::String formatTime (torq::int64 frames, double sampleRate)
    {
        return TimeFormat::format (frames, torq::jmax (1.0, sampleRate));
    }

    /** A modal box with explicit result codes, so button order can never be misread. */
    void askThreeWay (const torq::String& title, const torq::String& message,
                      const torq::String& yes, const torq::String& no, std::function<void (int)> onResult)
    {
        torq::Logger::writeToLog ("Asking: " + title + ": " + message);
        auto* box = new torq::AlertWindow (title, message, torq::MessageBoxIconType::WarningIcon);
        box->addButton (yes, 1, torq::KeyPress (torq::KeyPress::returnKey));
        box->addButton (no, 2);
        box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
        box->enterModalState (true, torq::ModalCallbackFunction::create (std::move (onResult)), true);
    }

    void showError (const torq::String& title, const torq::String& message)
    {
        torq::Logger::writeToLog ("Error shown: " + title + ": " + message);
        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, title, message);
    }

    void showNote (const torq::String& title, const torq::String& message)
    {
        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::InfoIcon, title, message);
    }

    bool isFlpProjectFile (const torq::File& file)
    {
        return file.existsAsFile()
            && file.hasFileExtension ("flp;zip")
            && FlpImport::isFlpOrZipProject (file);
    }

    /** What Adaptive Noise Reduction says when sound stood clear of the tracked noise in under a
        tenth of the frames: the whole came down. Empty otherwise. */
    torq::String adaptiveDenoiseNote (const AdaptiveDenoise::Report& r)
    {
        if (r.signalShare >= 0.1f)
            return {};

        return "Sound stood 6 dB clear of the tracked noise in " + torq::String (torq::roundToInt (100.0f * r.signalShare)) + " % of the frames, so the typical stretch came down by "
               + torq::String (-r.loweredDb, 1) + " dB: either the selection is noise alone, or a sound that never pauses (a room full of voices, say) was itself taken for the noise.";
    }

    /** What Dialogue Isolation says when speech was found in under a tenth of the frames. */
    torq::String dialogueIsolationNote (const DialogueIsolation::Report& r)
    {
        if (r.speechShare >= 0.1f)
            return {};

        return "Speech was found in " + torq::String (torq::roundToInt (100.0f * r.speechShare)) + " % of the frames, so the typical stretch came down by "
               + torq::String (-r.loweredDb, 1) + " dB: speech is found by its pitch, and a crowd of voices, with no one pitch to follow, is not kept.";
    }
}

//==============================================================================
/** Every command and its keys, to change; the changes are saved as they are made. */
/** Keys as Adobe Audition's defaults have them, for people coming from it: the keys Adobe's own list
    of default shortcuts gives (helpx.adobe.com, "Default keyboard shortcuts", updated June 2026),
    and those its partial list leaves out where two published cheat sheets agree. Only commands
    Torqwave has; the rest are named in `about`. */
static KeyShortcuts::KeySet auditionStyleKeys()
{
    const auto cmd = torq::ModifierKeys::commandModifier;
    const auto shift = torq::ModifierKeys::shiftModifier;
    const auto alt = torq::ModifierKeys::altModifier;

    KeyShortcuts::KeySet set;
    set.name = "Audition-Style Keys";
    set.about = Platform::keys ("The keys Adobe Audition's defaults give these commands, from Adobe's published list (a partial one) and, where it "
                "says nothing, keys two cheat sheets agree on. 1 switches between the file and the multitrack session; = and - zoom; "
                "Option-Cmd-Left and Right go to markers; Option-comma and Option-period nudge; Shift-T converts the sample rate. "
                "Space, Home, End, M, Shift-P, Cmd-K, Cmd-T and S already match, as do Cmd-Left and Right (going to clip and selection "
                "edges) and Shift-R (repeating the last effect, its dialog opening again).\n\n"
                "Not carried over: Cmd-R stays Apply Effects Rack; vertical zoom keeps Torqwave's keys (Option-Cmd-= and minus), "
                "Audition's not having been checked; and, for want of a matching command, editing one channel (Up, Down), the spectral "
                "display's scale and resolution, nudging clips between tracks, and Return to Start on Stop (Shift-X).");
    set.keys = { { cmdPlayPause, torq::KeyPress (torq::KeyPress::spaceKey) },
                 { cmdGoToStart, torq::KeyPress (torq::KeyPress::homeKey) },
                 { cmdGoToEnd, torq::KeyPress (torq::KeyPress::endKey) },
                 { cmdMultitrack, torq::KeyPress ('1') },
                 { cmdZoomIn, torq::KeyPress ('=') },
                 { cmdZoomOut, torq::KeyPress ('-') },
                 { cmdAddMarker, torq::KeyPress ('m') },
                 { cmdPreviousMarker, torq::KeyPress (torq::KeyPress::leftKey, cmd | alt, 0) },
                 { cmdNextMarker, torq::KeyPress (torq::KeyPress::rightKey, cmd | alt, 0) },
                 { cmdConvertRate, torq::KeyPress ('t', shift, 0) },
                 { cmdCaptureNoisePrint, torq::KeyPress ('p', shift, 0) },
                 { cmdNudgeEarlier, torq::KeyPress (',', alt, 0) },
                 { cmdNudgeLater, torq::KeyPress ('.', alt, 0) },
                 { cmdSplitClip, torq::KeyPress ('k', cmd, 0) },
                 { cmdCrop, torq::KeyPress ('t', cmd, 0) },
                 { cmdSnapping, torq::KeyPress ('s') },
                 { cmdPreviousEdge, torq::KeyPress (torq::KeyPress::leftKey, cmd, 0) },
                 { cmdNextEdge, torq::KeyPress (torq::KeyPress::rightKey, cmd, 0) },
                 { cmdRepeatLast, torq::KeyPress ('r', shift, 0) } };
    return set;
}

//==============================================================================
/** File > Settings: every setting of the app, sections down the left. */
class MainComponent::SettingsWindow final : public torq::DocumentWindow
{
public:
    SettingsWindow (Settings::Model model, std::function<void()> onClose)
        : DocumentWindow ("Settings", Theme::surface, DocumentWindow::closeButton),
          closeCallback (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        panel = new Settings::Panel (std::move (model));
        setContentOwned (panel, true);
        setResizable (true, false);
        setResizeLimits (720, 480, 3000, 3000);   // Keys holds the shortcut list, which needs about 520 wide
        centreWithSize (860, 660);
        setVisible (true);
    }

    Settings::Panel& getPanel()                     { return *panel; }
    void closeButtonPressed() override              { closeCallback(); }

private:
    Settings::Panel* panel = nullptr;
    std::function<void()> closeCallback;
};

//==============================================================================
/** Ask Torq (experimental): the request, the model's work and its plan. */
class MainComponent::AskWindow final : public torq::DocumentWindow
{
public:
    AskWindow (std::unique_ptr<Ai::AskPanel> content, std::function<void()> onClose)
        : DocumentWindow (Ai::askName() + " (Experimental)", Theme::surface, DocumentWindow::closeButton),
          closeCallback (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (content.release(), true);
        setResizable (true, false);
        setResizeLimits (480, 420, 3000, 3000);
        centreWithSize (640, 600);
        setVisible (true);
    }

    void closeButtonPressed() override              { closeCallback(); }

private:
    std::function<void()> closeCallback;
};

//==============================================================================
/** Settings > AI > Plug-in Catalogue: what Ask Torq knows of each effect, and learning it. */
class MainComponent::CatalogueWindow final : public torq::DocumentWindow
{
public:
    CatalogueWindow (std::unique_ptr<Ai::CatalogueView> content, std::function<void()> onClose)
        : DocumentWindow ("Plug-in Catalogue (Experimental)", Theme::surface, DocumentWindow::closeButton),
          closeCallback (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (content.release(), true);
        setResizable (true, false);
        setResizeLimits (560, 480, 3000, 3000);
        centreWithSize (760, 680);
        setVisible (true);
    }

    void closeButtonPressed() override              { closeCallback(); }

private:
    std::function<void()> closeCallback;
};

//==============================================================================
/** The parametric EQ: its bands and curve, with Apply to filter the selection (or the whole file)
    and Flat to set every band back to 0 dB. It stays open, so it can be applied again. */
class MainComponent::EqWindow final : public torq::DocumentWindow
{
public:
    EqWindow (const ParametricEq::Settings& settings, bool linearPhase, double sampleRate, std::function<void (const ParametricEq&)> onApply,
              std::function<void (const ParametricEq::Settings&, bool)> onSettings, std::function<void (const ParametricEq*)> onPreview,
              std::function<void()> onClose)
        : DocumentWindow ("Parametric EQ", Theme::surface, DocumentWindow::closeButton),
          closeCallback (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        content = new Content (settings, linearPhase, sampleRate, std::move (onApply), std::move (onSettings), std::move (onPreview));
        setContentOwned (content, true);
        setResizable (true, false);
        setResizeLimits (780, 320, 3000, 2000);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    void closeButtonPressed() override              { closeCallback(); }

    /** Unticks Preview without asking for anything (the preview has ended elsewhere). */
    void previewEnded()                             { content->preview.setToggleState (false, torq::dontSendNotification); }

    /** Ticks Preview and starts it, as a click on it would. */
    void startPreviewing()                          { content->preview.setToggleState (true, torq::dontSendNotification); content->previewBands (content->panel.get()); }

    /** Where the drawing's spectrum comes from: the newest output, as for the analysis panels. */
    void setReadOutput (std::function<double (torq::AudioBuffer<float>&)> read)
    {
        content->readOutput = std::move (read);
        content->panel->readOutput = content->readOutput;
    }

private:
    struct Content final : public torq::Component
    {
        Content (const ParametricEq::Settings& settings, bool linearPhase, double sampleRate, std::function<void (const ParametricEq&)> onApply,
                 std::function<void (const ParametricEq::Settings&, bool)> onSettings, std::function<void (const ParametricEq*)> onPreview)
            : rate (sampleRate), remember (std::move (onSettings)), previewBands (std::move (onPreview))
        {
            makePanel (settings, linearPhase);
            apply.onClick = [this, applyBands = std::move (onApply)] { applyBands (*panel); };   // applying ends the preview
            preview.onClick = [this] { previewBands (preview.getToggleState() ? panel.get() : nullptr); };
            presets = std::make_unique<EffectPresets::Bar> (EffectPresets::userStore(), BuiltInEffects::parametricEqId,
                                                            [this] { return BuiltInEffects::eqPresetValues (panel->getSettings(), panel->isLinearPhase()); },
                                                            [this] (const EffectPresets::Values& v)
                                                            {
                                                                const auto s = BuiltInEffects::eqSettingsFrom (v, panel->getSettings());
                                                                const auto linear = BuiltInEffects::eqLinearPhaseFrom (v, panel->isLinearPhase());
                                                                makePanel (s, linear);
                                                                remember (s, linear);
                                                                changed();
                                                                resized();
                                                            });
            addAndMakeVisible (*presets);
            flat.onClick = [this]
            {
                auto s = panel->getSettings();

                for (auto& b : s)
                    b.band.gainDb = 0.0;

                const auto linear = panel->isLinearPhase();
                makePanel (s, linear);
                remember (s, linear);
                changed();
                resized();
            };
            addAndMakeVisible (apply);
            addAndMakeVisible (flat);
            addAndMakeVisible (preview);
            setSize (torq::jmax (820, panel->getWidth()), panel->getHeight() + 40);   // wide enough for the buttons and presets
        }

        void makePanel (const ParametricEq::Settings& settings, bool linearPhase)
        {
            panel = std::make_unique<ParametricEq> (settings, rate);
            panel->setLinearPhase (linearPhase);
            panel->readOutput = readOutput;
            panel->onChange = [this]
            {
                remember (panel->getSettings(), panel->isLinearPhase());
                changed();
            };
            addAndMakeVisible (*panel);
        }

        void changed()
        {
            if (preview.getToggleState())
                previewBands (panel.get());
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto buttons = r.removeFromBottom (40).reduced (8, 6);
            apply.setBounds (buttons.removeFromRight (90));
            buttons.removeFromRight (8);
            flat.setBounds (buttons.removeFromRight (90));
            preview.setBounds (buttons.removeFromLeft (200));
            buttons.removeFromLeft (8);
            presets->setBounds (buttons);
            panel->setBounds (r);
        }

        double rate;
        std::function<void (const ParametricEq::Settings&, bool)> remember;
        std::function<void (const ParametricEq*)> previewBands;
        std::function<double (torq::AudioBuffer<float>&)> readOutput;
        std::unique_ptr<ParametricEq> panel;
        torq::TextButton apply { "Apply" }, flat { "Flat" };
        torq::ToggleButton preview { "Preview on the selection" };
        std::unique_ptr<EffectPresets::Bar> presets;
    };

    Content* content = nullptr;
    std::function<void()> closeCallback;
};

//==============================================================================
/** Shows a plug-in's own editor, or a generic parameter editor when it has none. */
class MainComponent::PluginEditorWindow final : public torq::DocumentWindow
{
public:
    /** `send` given: an instrument's window, with the keys strip under the plug-in's own editor;
        notes played there go to `send`, and `otherKey` gets the keys the window has no use for
        (the transport's, for one). */
    PluginEditorWindow (torq::AudioProcessor& p, std::function<void (PluginEditorWindow*)> onClose,
                        std::function<void (const torq::MidiMessage&)> send = nullptr,
                        std::function<bool (const torq::KeyPress&)> otherKey = nullptr,
                        std::function<bool()> busy = nullptr)
        : DocumentWindow (p.getName(), Theme::surface, DocumentWindow::closeButton | DocumentWindow::minimiseButton),
          processor (p), closeCallback (std::move (onClose))
    {
        editor = p.hasEditor() ? p.createEditorAndMakeActive() : nullptr;

        if (editor == nullptr)
            editor = new torq::GenericAudioProcessorEditor (p);

        const auto resizable = editor->isResizable();

        if (send != nullptr)
            setContentOwned (new Holder (*this, editor, std::move (send), std::move (otherKey), std::move (busy)), true);
        else
            setContentOwned (editor, true);

        setResizable (resizable, false);
        setUsingNativeTitleBar (true);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);

        if (auto* holder = dynamic_cast<Holder*> (getContentComponent()))
            holder->grabKeyboardFocus();
    }

    ~PluginEditorWindow() override
    {
        // The editor must be deleted before the plug-in instance, and the plug-in told it has
        // gone: otherwise it keeps the editor as its active one and refuses to make another, and
        // the next window for it falls back to the generic parameter list.
        processor.editorBeingDeleted (editor);
        clearContentComponent();
    }

    void closeButtonPressed() override  { closeCallback (this); }

    /** The window in front or behind: behind, its keys let go of their notes. */
    void activeWindowStatusChanged() override
    {
        DocumentWindow::activeWindowStatusChanged();

        if (auto* holder = dynamic_cast<Holder*> (getContentComponent()); holder != nullptr && ! isActiveWindow())
            holder->strip.allUp();
    }

    /** The keys strip of an instrument's window; nullptr for an effect's. */
    InstrumentKeys::Strip* getKeys() const
    {
        auto* holder = dynamic_cast<Holder*> (getContentComponent());
        return holder != nullptr ? &holder->strip : nullptr;
    }

    torq::AudioProcessor& processor;

private:
    /** The plug-in's editor with the keys strip under it. The computer's keys reach it from
        wherever the keyboard focus is in the window (except while a number is being typed). */
    struct Holder final : public torq::Component,
                          private torq::Timer
    {
        Holder (PluginEditorWindow& w, torq::AudioProcessorEditor* e, std::function<void (const torq::MidiMessage&)> send,
                std::function<bool (const torq::KeyPress&)> other, std::function<bool()> busyNow)
            : window (w), editor (e), strip (std::move (send)), otherKey (std::move (other)), busy (std::move (busyNow))
        {
            addAndMakeVisible (*editor);
            addAndMakeVisible (strip);
            setWantsKeyboardFocus (true);
            setSize (editor->getWidth(), editor->getHeight() + InstrumentKeys::Strip::height);

            // Audition: a sound chosen in this window is played at once. The switch sits in the presets row.
            if (auto* row = InstrumentKeys::presetsRow (*editor))
            {
                row->showAudition (InstrumentKeys::getAudition(), [] (bool on)
                {
                    InstrumentKeys::setAudition (on);

                    if (InstrumentKeys::auditionChanged != nullptr)
                        InstrumentKeys::auditionChanged();
                });
                row->showAuditionLoop (InstrumentKeys::getAuditionLoop(), [this] (bool on)
                {
                    InstrumentKeys::setAuditionLoop (on);

                    if (InstrumentKeys::auditionChanged != nullptr)
                        InstrumentKeys::auditionChanged();

                    if (! on)
                        strip.stopAudition();
                }, [this] { strip.stopAudition(); });
                row->showPatterns ([this]
                {
                    torq::StringArray names;

                    for (auto& p : InstrumentKeys::patternsFor (InstrumentKeys::kindFor (window.processor)))
                        names.add (p.name);

                    return names;
                },
                [this] { return InstrumentKeys::getPattern (InstrumentKeys::kindFor (window.processor)); },
                [this] (int index)
                {
                    // A pattern chosen is heard at once, Audition on or off: choosing it is asking to hear it.
                    InstrumentKeys::setPattern (InstrumentKeys::kindFor (window.processor), index);

                    if (InstrumentKeys::auditionChanged != nullptr)
                        InstrumentKeys::auditionChanged();

                    if (busy == nullptr || ! busy())
                        play();
                });
                row->onChosen = [this] { chosen(); };
            }

            if (auto* synth = dynamic_cast<BuiltInEffects::BasicSynthProcessor*> (&window.processor))
                patch = synth->getPatchName();

            startTimerHz (10);
        }

        /** A sound was chosen: with Audition on, and nothing else playing the instrument, its phrase. */
        void chosen()
        {
            if (InstrumentKeys::getAudition() && (busy == nullptr || ! busy()))
                play();
        }

        /** Plays the sound's audition pattern; a kit's stays on its drums whatever the keys' octave. */
        void play()
        {
            const auto& pattern = InstrumentKeys::patternFor (window.processor);
            strip.audition (pattern.notes, InstrumentKeys::kindFor (window.processor) != InstrumentKeys::Kind::kit, pattern.lengthMs);
        }

        void timerCallback() override
        {
            // Torqwave Synth's patch changed (its browser, the arrow keys): that is a sound chosen too.
            if (auto* synth = dynamic_cast<BuiltInEffects::BasicSynthProcessor*> (&window.processor))
                if (synth->getPatchName() != patch)
                {
                    patch = synth->getPatchName();
                    chosen();
                }

            // Audition gives way to the session playing, and stops when it is turned off.
            if (strip.isAuditioning() && (! InstrumentKeys::getAudition() || (busy != nullptr && busy())))
                strip.stopAudition();

            // The switches are one for every window; Stop is lit while a phrase plays.
            if (auto* row = InstrumentKeys::presetsRow (*editor))
                row->setAuditionState (InstrumentKeys::getAudition(), InstrumentKeys::getAuditionLoop(), strip.isAuditioning());
        }

        ~Holder() override
        {
            // The window deletes the editor's parent; the editor itself belongs to this, as the content did before.
            delete editor;
        }

        void resized() override
        {
            auto area = getLocalBounds();
            strip.setBounds (area.removeFromBottom (InstrumentKeys::Strip::height));
            const torq::ScopedValueSetter<bool> setting (laying, true);
            editor->setBounds (area);
        }

        void childBoundsChanged (torq::Component* child) override
        {
            // The editor resizing itself (a plug-in changing its size): the window follows.
            if (child == editor && ! laying)
                setSize (editor->getWidth(), editor->getHeight() + InstrumentKeys::Strip::height);
        }

        static bool typing()
        {
            return dynamic_cast<torq::TextEditor*> (torq::Component::getCurrentlyFocusedComponent()) != nullptr;
        }

        bool keyStateChanged (bool) override
        {
            const auto mods = torq::ModifierKeys::currentModifiers;
            return strip.readKeys (window.isActiveWindow() && ! typing() && ! mods.isCommandDown() && ! mods.isCtrlDown() && ! mods.isAltDown());
        }

        bool keyPressed (const torq::KeyPress& k) override
        {
            if (typing())
                return false;

            const auto mods = k.getModifiers();

            if (! mods.isCommandDown() && ! mods.isCtrlDown() && ! mods.isAltDown())
            {
                if (k.getKeyCode() == torq::KeyPress::leftKey || k.getKeyCode() == torq::KeyPress::rightKey)
                {
                    InstrumentKeys::stepSound (window.processor, editor, k.getKeyCode() == torq::KeyPress::rightKey ? 1 : -1);
                    return true;
                }

                if (const auto c = k.getTextCharacter(); c != 0 && strip.keyDown (c))
                    return true;
            }

            return otherKey != nullptr && otherKey (k);
        }

        void mouseDown (const torq::MouseEvent&) override   { grabKeyboardFocus(); }

        PluginEditorWindow& window;
        torq::AudioProcessorEditor* editor;
        InstrumentKeys::Strip strip;
        std::function<bool (const torq::KeyPress&)> otherKey;
        std::function<bool()> busy;
        torq::String patch;
        bool laying = false;
        torq::TooltipWindow tooltips { this };     // an instrument's window shows its controls' tooltips
    };

    torq::AudioProcessorEditor* editor = nullptr;
    std::function<void (PluginEditorWindow*)> closeCallback;
};

//==============================================================================
/** The on-screen keyboard as Cubase has it: while the Keyboard panel is showing (docked or
    floating), the computer's playing keys play notes from whichever of Torqwave's windows has the
    keyboard, in place of the shortcuts on those keys. Not while a text is being typed, nor with
    Command, Control or Option held (so the shortcuts with them stay). */
struct MainComponent::LiveKeys final : public torq::KeyListener
{
    explicit LiveKeys (MainComponent& m) : main (m) {}

    InstrumentKeys::Strip* strip() const
    {
        if (auto it = main.madePanels.find (Panels::keyboard); it != main.madePanels.end())
            if (auto* panel = dynamic_cast<MidiIn::KeyboardPanel*> (it->second.get()); panel != nullptr && panel->isShowing())
                return &panel->keys();

        return nullptr;
    }

    static bool free()
    {
        const auto mods = torq::ModifierKeys::currentModifiers;
        return dynamic_cast<torq::TextEditor*> (torq::Component::getCurrentlyFocusedComponent()) == nullptr
                   && ! mods.isCommandDown() && ! mods.isCtrlDown() && ! mods.isAltDown();
    }

    bool keyPressed (const torq::KeyPress& k, torq::Component*) override
    {
        auto* keys = strip();
        const auto c = k.getTextCharacter();

        if (keys == nullptr || c == 0 || ! free())
            return false;

        main.routeLiveMidi();
        return keys->keyDown (c);
    }

    bool keyStateChanged (bool, torq::Component*) override
    {
        auto* keys = strip();
        return keys != nullptr && keys->readKeys (free());
    }

    MainComponent& main;
};

//==============================================================================
class MainComponent::PluginListWindow final : public torq::DocumentWindow
{
public:
    PluginListWindow (AudioEngine& audioEngine, const torq::File& deadMansPedal, torq::PropertiesFile* props,
                      std::function<void()> onClose)
        : DocumentWindow ("Plug-ins", Theme::surface, DocumentWindow::closeButton),
          closeCallback (std::move (onClose))
    {
        setContentOwned (new Panel (audioEngine, deadMansPedal, props), false);
        setUsingNativeTitleBar (true);
        setResizable (true, false);
        centreWithSize (760, 600);
        setVisible (true);
    }

    void closeButtonPressed() override  { closeCallback(); }

    /** The plug-in list, with scanning that never stops to ask: plug-ins that crash, hang or
        fail their check are marked not working (listed at the end) and logged. */
    class Panel final : public torq::Component,
                        private torq::Timer
    {
    public:
        Panel (AudioEngine& e, const torq::File& pedal, torq::PropertiesFile* props)
            : engine (e), list (e.pluginFormatManager, e.knownPlugins, pedal, props, true)
        {
            // Its own scan shows a modal progress window and a summary to dismiss; ours doesn't.
            list.getOptionsButton().setVisible (false);
            addAndMakeVisible (list);

            scanButton.setTooltip ("Find new " + Platform::pluginFormats() + " plug-ins, and check each one loads and plays");
            retryButton.setTooltip ("Check the plug-ins marked not working again");
            removeButton.setTooltip ("Remove the selected plug-ins from the list");
            scanButton.onClick = [this] { start (false); };
            retryButton.onClick = [this] { start (true); };
            removeButton.onClick = [this] { list.removeSelectedPlugins(); };
            stopButton.onClick = [this] { finish ("Scan stopped."); };

            for (auto* c : std::initializer_list<torq::Component*> { &scanButton, &retryButton, &removeButton, &stopButton, &progressBar, &status })
                addAndMakeVisible (c);

            Theme::follow (status, torq::Label::textColourId, Theme::text);
            showSummary ({});
            updateButtons();
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (8);
            auto bar = r.removeFromTop (26);
            const auto compact = bar.getWidth() < 560;
            const auto scanW = compact ? 118 : 140;
            const auto retryW = compact ? 126 : 150;
            const auto removeW = compact ? 118 : 140;

            scanButton.setBounds (bar.removeFromLeft (scanW));
            bar.removeFromLeft (6);
            retryButton.setBounds (bar.removeFromLeft (retryW));
            bar.removeFromLeft (6);
            removeButton.setBounds (bar.removeFromLeft (removeW));
            bar.removeFromLeft (6);
            stopButton.setBounds (bar.removeFromRight (56));
            bar.removeFromRight (6);
            if (bar.getWidth() >= 48)
            {
                progressBar.setBounds (bar);
                r.removeFromTop (6);
                status.setBounds (r.removeFromTop (22));
            }
            else
            {
                r.removeFromTop (6);
                auto statusRow = r.removeFromTop (22);
                progressBar.setBounds (statusRow.removeFromRight (torq::jmin (140, statusRow.getWidth() / 3)));
                statusRow.removeFromRight (6);
                status.setBounds (statusRow);
            }
            r.removeFromTop (4);
            list.setBounds (r);
        }

    private:
        void start (bool retryNotWorking)
        {
            if (scan != nullptr)
                return;

            torq::Logger::writeToLog (retryNotWorking ? "Plug-in scan: retrying plug-ins marked not working" : "Plug-in scan started");
            scan = std::make_unique<PluginScan> (engine.pluginFormatManager, engine.knownPlugins, retryNotWorking);
            updateButtons();
            startTimerHz (10);
        }

        void finish (const torq::String& how)
        {
            stopTimer();

            if (scan == nullptr)
                return;

            const auto checked = scan->getNumWorking(), failed = scan->getNumNotWorking();
            scan = nullptr;
            progress = 0.0;
            const auto summary = how + " " + torq::String (checked) + " new plug-in files work, " + torq::String (failed) + " don't.";
            torq::Logger::writeToLog ("Plug-in scan: " + summary);
            showSummary (summary);
            updateButtons();
        }

        void timerCallback() override
        {
            progress = scan->getProgress();

            if (scan->isFinished())
            {
                finish ("Scan finished.");
                return;
            }

            status.setText ("Checking " + scan->getCurrentName() + "  (" + torq::String (scan->getNumWorking()) + " work, "
                                + torq::String (scan->getNumNotWorking()) + " don't)", torq::dontSendNotification);
        }

        void showSummary (const torq::String& lastScan)
        {
            const auto working = engine.knownPlugins.getNumTypes();
            const auto failed = engine.knownPlugins.getBlacklistedFiles().size();
            auto text = torq::String (working) + " working plug-ins";

            if (failed > 0)
                text << ", " << failed << " not working (at the end of the list; reasons in the log)";

            status.setText (lastScan.isEmpty() ? text : lastScan + "  " + text, torq::dontSendNotification);
        }

        void updateButtons()
        {
            const auto scanning = scan != nullptr;
            scanButton.setEnabled (! scanning);
            retryButton.setEnabled (! scanning && ! engine.knownPlugins.getBlacklistedFiles().isEmpty());
            removeButton.setEnabled (! scanning);
            stopButton.setEnabled (scanning);
        }

        AudioEngine& engine;
        torq::PluginListComponent list;
        torq::TextButton scanButton { "Scan for Plug-ins" }, retryButton { "Retry Not Working" },
                         removeButton { "Remove Selected" }, stopButton { "Stop" };
        double progress = 0.0;
        torq::ProgressBar progressBar { progress };
        torq::Label status;
        std::unique_ptr<PluginScan> scan;
    };

private:
    std::function<void()> closeCallback;
};

//==============================================================================
/** Renders a range through fresh copies of the rack's plug-ins on a background thread. */
class MainComponent::RackRenderJob final : public torq::ThreadWithProgressWindow
{
public:
    /** With rendered set, the result goes there (null when cancelled, failed or stale) instead of
        into the document. */
    RackRenderJob (MainComponent& o, std::unique_ptr<torq::XmlElement> rack, torq::Range<torq::int64> r,
                   std::function<void (AudioDocument::Snapshot)> rendered = nullptr)
        : ThreadWithProgressWindow (rendered != nullptr ? "Saving through the effects rack..." : "Applying effects rack...", true, true, 30000, "Cancel", &o),
          owner (o), rackXml (std::move (rack)), range (r),
          snapshot (o.engine.document.getSnapshot()), version (o.engine.document.getVersion()),
          sampleRate (o.engine.document.getSampleRate()), handOver (std::move (rendered))
    {
    }

    void run() override
    {
        audio.setSize (snapshot->getNumChannels(), (int) range.getLength());
        snapshot->read (audio, 0, range.getStart(), audio.getNumSamples());

        error = OfflineRender::processThroughRack (*rackXml, owner.engine.pluginFormatManager, sampleRate, audio,
                                                   [this] (float p) { setProgress (p); return ! threadShouldExit(); });
    }

    void threadComplete (bool userPressedCancel) override
    {
        auto& doc = owner.engine.document;
        AudioDocument::Snapshot result;

        if (! userPressedCancel && error.isEmpty())
        {
            if (doc.getVersion() != version)
            {
                showError ("Effects rack", "The audio changed while rendering, so the result was discarded.");
            }
            else if (handOver != nullptr)
            {
                result = AudioEdits::fromBuffer (std::move (audio));
            }
            else
            {
                const auto length = (torq::int64) audio.getNumSamples();
                AudioClip rendered { audio.getNumChannels(), sampleRate, AudioEdits::fromBuffer (std::move (audio))->getSegments() };
                owner.applyEdit (AudioEdits::replaceWithClip (*snapshot, range.getStart(), range.getEnd(), rendered),
                                 "Apply Effects Rack", { range.getStart(), range.getStart() + length });
                const auto applied = std::make_shared<const torq::XmlElement> (*rackXml);
                owner.recordStep ({ "rack", {}, applied });

                // The rack is in the audio now: empty it, so what plays is not run through it twice.
                // The step remembers it, and undoing the step brings it back.
                doc.setRackApplied (applied);
                owner.engine.clearRack();
            }
        }
        else if (! userPressedCancel)
        {
            showError ("Effects rack", error);
        }

        // Deleting ourselves from inside our own callback is not safe; do it afterwards, and hand the
        // result over only then, so what follows may start a render of its own.
        torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (&owner), result, give = std::move (handOver)]
        {
            if (safe == nullptr)
                return;

            safe->renderJob = nullptr;

            if (give != nullptr)
                give (result);
        });
    }

private:
    MainComponent& owner;
    std::unique_ptr<torq::XmlElement> rackXml;
    torq::Range<torq::int64> range;
    AudioDocument::Snapshot snapshot;
    torq::uint32 version;
    double sampleRate;
    std::function<void (AudioDocument::Snapshot)> handOver;
    torq::AudioBuffer<float> audio;
    torq::String error;
};

//==============================================================================
/** Plays notes through a fresh copy of an instrument on a background thread, then puts the sound in
    at the cursor, or the start of the selection, as Generate does. */
class MainComponent::InstrumentRenderJob final : public torq::ThreadWithProgressWindow
{
public:
    InstrumentRenderJob (MainComponent& o, torq::PluginDescription d, torq::MemoryBlock s, Instrument::Phrase p, double rate, int channels)
        : ThreadWithProgressWindow ("Playing " + d.name + "...", true, true, 30000, "Cancel", &o),
          owner (o), description (std::move (d)), state (std::move (s)), phrase (std::move (p)), sampleRate (rate), numChannels (channels)
    {
    }

    void run() override
    {
        error = Instrument::render (owner.engine.pluginFormatManager, description, state, phrase, sampleRate, numChannels, audio,
                                    [this] (float p) { setProgress (p); return ! threadShouldExit(); });
    }

    void threadComplete (bool userPressedCancel) override
    {
        if (! userPressedCancel && error.isEmpty())
            owner.insertGenerated (audio, "Generate from Instrument");
        else if (! userPressedCancel)
            showError ("Generate from Instrument", error);

        // Deleting ourselves from inside our own callback is not safe; do it afterwards.
        torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (&owner)]
        {
            if (safe != nullptr)
                safe->instrumentJob = nullptr;
        });
    }

private:
    MainComponent& owner;
    torq::PluginDescription description;
    torq::MemoryBlock state;
    Instrument::Phrase phrase;
    double sampleRate;
    int numChannels;
    torq::AudioBuffer<float> audio;
    torq::String error;
};

//==============================================================================
/** Runs work on a background thread behind a progress window, then finish() on the message thread
    unless it was cancelled. Used for sample-rate conversion, loudness and restoration. */
class MainComponent::BackgroundJob final : public torq::ThreadWithProgressWindow
{
public:
    using Work = std::function<bool (const std::function<bool (float)>& progress)>;

    BackgroundJob (MainComponent& o, const torq::String& title, Work w, std::function<void()> f)
        : ThreadWithProgressWindow (title, true, true, 30000, "Cancel", &o),
          owner (o), work (std::move (w)), finish (std::move (f))
    {
    }

    void run() override
    {
        completed = work ([this] (float p) { setProgress (p); return ! threadShouldExit(); });
    }

    void threadComplete (bool userPressedCancel) override
    {
        if (completed && ! userPressedCancel)
            finish();

        torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (&owner)]
        {
            if (safe != nullptr)
            {
                safe->backgroundJob = nullptr;
                safe->commands.commandStatusChanged();

                if (auto next = std::exchange (safe->afterBackgroundJob, nullptr))
                    next();
            }
        });
    }

private:
    MainComponent& owner;
    Work work;
    std::function<void()> finish;
    bool completed = false;
};

//==============================================================================
/** The dock's middle: the open files' tabs over the file's waveform, or the session's overview over
    its tracks. */
class MainComponent::EditorPanel final : public torq::Component
{
public:
    EditorPanel (FileTabs& t, WaveformView& w, FileOverview& fo, EditorBar& b, SessionOverview& o, MultitrackView& m, TrackTools& tt,
                 ClipProperties& il)
        : tabs (t), waveform (w), fileOverview (fo), bar (b), overview (o), multitrack (m), trackTools (tt), infoLine (il)
    {
        addChildComponent (infoLine);
        addAndMakeVisible (tabs);
        addChildComponent (fileOverview);
        fileOverview.onHasAudioChanged = [this] { resized(); };
        addAndMakeVisible (waveform);
        addAndMakeVisible (bar);
        addChildComponent (overview);
        addChildComponent (multitrack);
        addChildComponent (trackTools);
    }

    /** Whether the open files show as tabs over the editor (the Files panel lists them either way). */
    void setTabsWanted (bool on)        { tabsWanted = on; resized(); }
    bool areTabsWanted() const          { return tabsWanted; }

    /** Whether the info line shows over the tracks (in the multitrack view). */
    void setInfoLineWanted (bool on)    { infoLineWanted = on; resized(); }
    bool isInfoLineWanted() const       { return infoLineWanted; }

    void resized() override
    {
        auto r = getLocalBounds();
        const auto showTabs = tabsWanted && waveform.isVisible() && tabs.hasTabs();
        tabs.setVisible (showTabs);
        tabs.setBounds (showTabs ? r.removeFromTop (FileTabs::height) : torq::Rectangle<int>());
        bar.setVisible (waveform.isVisible());
        bar.setBounds (waveform.isVisible() ? r.removeFromBottom (EditorBar::height) : torq::Rectangle<int>());

        // The file's time-view strip over the ruler, as the session's is over the lanes (not over the home screen).
        const auto showStrip = waveform.isVisible() && fileOverview.getTotalFrames() > 1.0;
        fileOverview.setVisible (showStrip);
        fileOverview.setBounds (showStrip ? r.removeFromTop (FileOverview::height) : torq::Rectangle<int>());

        if (showStrip)
            r.removeFromTop (4);

        waveform.setBounds (r);
        r = getLocalBounds();
        overview.setBounds (r.removeFromTop (SessionOverview::height));
        r.removeFromTop (4);
        const auto showInfo = infoLineWanted && multitrack.isVisible();
        infoLine.setVisible (showInfo);
        infoLine.setBounds (showInfo ? r.removeFromTop (ClipProperties::lineHeight) : torq::Rectangle<int>());
        trackTools.setVisible (multitrack.isVisible());
        trackTools.setBounds (multitrack.isVisible() ? r.removeFromBottom (TrackTools::height) : torq::Rectangle<int>());
        multitrack.setBounds (r);
    }

    void mouseWheelMove (const torq::MouseEvent& e, const torq::MouseWheelDetails& wheel) override
    {
        if (multitrack.isVisible() && e.eventComponent != &multitrack)
            multitrack.mouseWheelMove (e.getEventRelativeTo (&multitrack), wheel);
        else if (waveform.isVisible() && e.eventComponent != &waveform)
            waveform.mouseWheelMove (e.getEventRelativeTo (&waveform), wheel);
    }

private:
    bool tabsWanted = false, infoLineWanted = true;
    FileTabs& tabs;
    WaveformView& waveform;
    FileOverview& fileOverview;
    EditorBar& bar;
    SessionOverview& overview;
    MultitrackView& multitrack;
    TrackTools& trackTools;
    ClipProperties& infoLine;
};

//==============================================================================
MainComponent::MainComponent()
{
    torq::PropertiesFile::Options options;
    options.applicationName     = "Torqwave";
    options.filenameSuffix      = "settings";
    options.osxLibrarySubFolder = "Application Support";
    options.folderName          = "Torqwave";
    // The app used to be called SpectraBlade: bring its settings, presets and Sound Library across once.
    PreviousName::copyData (options);
    appProperties.setStorageParameters (options);

    auto* settings = appProperties.getUserSettings();
    Theme::apply (Theme::make (settings->getValue (themeKey, "Dark"), settings->getValue (accentKey, "Blue"),
                               settings->getValue (waveformColourKey, "Theme")));
    TimeFormat::set (TimeFormat::fromKey (settings->getValue (timeFormatKey, TimeFormat::key (TimeFormat::Kind::minutesSeconds))));

    if (const auto sequences = settings->getValue (sequenceLibraryFolderKey); torq::File::isAbsolutePath (sequences))
        SequenceLibrary::setChosenFolder (torq::File (sequences));

    SequenceLibrary::setTransposesDrops (settings->getBoolValue (transposeDropsKey, false));

    // The factory presets, unpacked the first time this version runs.
    if (const auto error = SequenceLibrary::unpackFactoryPresets(); error.isNotEmpty())
        DBG (error);

    deadMansPedalFile = settings->getFile().getSiblingFile ("RecentlyCrashedPluginsList");
    places = std::make_unique<WindowPlaces> (*settings);

    pluginCatalogue = std::make_unique<PluginCatalogue> (PluginCatalogue::defaultFile(),
                                                         torq::JSON::parse (torq::String::fromUTF8 (BinaryData::pluginknowledge_json,
                                                                                                    BinaryData::pluginknowledge_jsonSize)));
    catalogueLearner = std::make_unique<Ai::CatalogueLearner> (*pluginCatalogue, engine.pluginFormatManager,
                                                               [this] { return engine.knownPlugins.getTypes(); },
                                                               [this] { return Ai::Settings::load (*appProperties.getUserSettings()); });

    // Torqwave Synth's Decrypt asks Ask Torq's model for help when it is on, with the settings as they are then.
    Decrypt::setAdvisorMaker ([props = appProperties.getUserSettings()] { return Ai::DecryptAdvisor::fromSettings (Ai::Settings::load (*props)); });

    engine.knownPlugins.setCustomScanner (std::make_unique<OutOfProcessScanner>());
    engine.knownPlugins.addChangeListener (this);
    engine.addChangeListener (this);
    engine.document.addChangeListener (this);
    engine.session.addChangeListener (this);

    for (auto* b : { &editorButton, &multitrackButton, &pluginsButton, &settingsButton })
        addAndMakeVisible (b);

    addChildComponent (askButton);
    askButton.setButtonText (Ai::askName());
    askButton.setTooltip ("Experimental: describe an edit in words, for the language model on your own server to plan");
    askButton.onClick = [this] { showAskTorqwave(); };

    // The mode switch: the side in use is lit, the other is where a click goes.
    editorButton.setTooltip (Platform::keys ("Edit the file; the lit side is the mode in use (Cmd+4 switches)"));
    multitrackButton.setTooltip (Platform::keys ("Work in the multitrack session; the lit side is the mode in use (Cmd+4 switches)"));
    editorButton.setConnectedEdges (torq::Button::ConnectedOnRight);
    multitrackButton.setConnectedEdges (torq::Button::ConnectedOnLeft);
    Theme::follow (editorButton, torq::TextButton::buttonOnColourId, Theme::accentDeep);
    Theme::follow (multitrackButton, torq::TextButton::buttonOnColourId, Theme::accentDeep);
    editorButton.onClick = [this] { setMultitrack (false); };
    multitrackButton.onClick = [this] { setMultitrack (true); };

    // While the editor holds a clip opened in place: back to it in the session.
    addChildComponent (backToClipButton);
    backToClipButton.setTooltip (Platform::keys ("Back to the clip in the session (Option+B); Cmd+S puts the edit into it as a new take"));
    backToClipButton.onClick = [this] { backToClip(); };

    pluginsButton.onClick  = [this] { showPluginList(); };
    settingsButton.onClick = [this] { showSettings(); };
    selectionPanel.onClick = [this] { commands.invokeDirectly (cmdSetSelection, true); };

    addAndMakeVisible (outputLabel);
    addAndMakeVisible (outputPair);
    outputPair.setTooltip ("Device outputs that receive the rack's stereo signal");
    outputPair.onChange = [this]
    {
        if (outputPair.getSelectedId() > 0)
            engine.setOutputPair (outputPair.getSelectedId() - 1);
    };

    addAndMakeVisible (inputLabel);
    addAndMakeVisible (inputChoice);
    addAndMakeVisible (inputMeter);
    inputChoice.setTooltip ("Device inputs to record from");
    inputMeter.readPeak = [this] (int ch) { return engine.getRecorder().takePeak (ch); };
    addAndMakeVisible (outputMeter);
    outputMeter.setNumChannels (2);
    outputMeter.setTooltip ("What goes to the outputs, after the effects. Click to clear the clip lights.");
    outputMeter.readPeak = [this] (int ch)
    {
        if (ch == 0)
            outputPeaks = engine.takeMasterPeaks (AudioEngine::MasterReader::mainWindow);

        return ch == 0 ? outputPeaks.first : outputPeaks.second;
    };
    inputChoice.onChange = [this]
    {
        const auto id = inputChoice.getSelectedId();

        if (id <= 0 || isRecording())
            return;

        const auto first = id >= monoInputBase ? id - monoInputBase : id >= stereoInputBase ? id - stereoInputBase : 0;
        const auto count = id >= monoInputBase ? 1 : id >= stereoInputBase ? 2 : 0;

        if (const auto error = engine.setInput (first, count); error.isNotEmpty())
            showError ("Recording input", error);

        saveSettings();
    };

    // The status line: text at its own width, cut with an ellipsis when it doesn't fit, never squeezed.
    for (auto* l : { &fileLabel, &deviceLabel, &selectionLabel })
    {
        l->setMinimumHorizontalScale (1.0f);
        addAndMakeVisible (l);
    }

    addAndMakeVisible (loadReadout);

    Theme::follow (deviceLabel, torq::Label::textColourId, Theme::dimText);
    Theme::follow (selectionLabel, torq::Label::textColourId, Theme::text);
    selectionLabel.setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 12.0f, torq::Font::plain));

    waveform.setDisplay ((WaveformView::Display) torq::jlimit (0, 2, settings->getIntValue (displayKey, 0)));
    waveform.setWaveformShare (settings->getDoubleValue (waveShareKey, 0.35));
    waveform.onWaveformShareChanged = [settings] (double share) { settings->setValue (waveShareKey, share); };
    fadeShape = FadeShapes::fromId (settings->getValue (fadeShapeKey));
    waveform.onFilesDropped = [this] (const torq::Array<torq::File>& files) { openDocuments (files); };
    waveform.onSelectionChanged = [this] { commands.commandStatusChanged(); timerCallback(); };
    waveform.onContextMenu = [this]
    {
        torq::PopupMenu menu;

        for (int id : std::initializer_list<int> { cmdPlayPause, cmdLoopPlayback, 0, cmdCut, cmdCopy, cmdPaste, cmdDelete, cmdCrop, cmdSelectAll })
        {
            if (id == 0)
                menu.addSeparator();
            else
                menu.addCommandItem (&commands, id);
        }

        menu.addSeparator();
        menu.addSubMenu ("Effects", getMenuForIndex (2, "Effects"));
        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (&waveform).withMousePosition());
    };

    editorBar = std::make_unique<EditorBar> (commands, waveform, engine.document,
                                             EditorBar::Commands { cmdZoomOut, cmdZoomIn, cmdZoomFit, cmdShorterTracks, cmdTallerTracks,
                                                                   cmdResetVerticalZoom, cmdGoToTime, cmdSetSelection,
                                                                   cmdTimeTool, cmdBoxTool, cmdLassoTool, cmdBrushTool, cmdSpectralHeal, cmdHandTool });
    trackTools = std::make_unique<TrackTools> (commands, multitrack, engine,
                                               TrackTools::Commands { cmdTrackToolSelect, cmdTrackToolDraw, cmdTrackToolSplit, cmdTrackToolStretch, cmdTrackToolGlue,
                                                                      cmdTrackToolRange, cmdTrackToolMute, cmdTempo, cmdBarsAndBeats, cmdSnapping, cmdTapTempo });
    infoLine = std::make_unique<ClipProperties> (engine, [this] { return multitrack.isNoteClipLast() ? 0 : multitrack.getSelectedClip(); },
                                                 [this] { return multitrack.isNoteClipLast() ? multitrack.getSelectedNoteClip() : 0; });
    infoLine->setLine (true);
    editorPanel = std::make_unique<EditorPanel> (fileTabs, waveform, fileOverview, *editorBar, overview, multitrack, *trackTools, *infoLine);
    fileTabs.onChoose = [this] (int index) { switchToFile (index); };
    fileTabs.onClose = [this] (int index) { closeFile (index); };
    multitrack.setSnapping (settings->getBoolValue (snappingKey, true));
    multitrack.setGridSize ((MultitrackView::GridSize) torq::jlimit (0, MultitrackView::gridSizeNames().size() - 1, settings->getIntValue (gridSizeKey, 0)));
    trackTools->onGridSize = [this] (MultitrackView::GridSize g) { appProperties.getUserSettings()->setValue (gridSizeKey, (int) g); };
    multitrack.setCrossfading (settings->getBoolValue (crossfadingKey, true));
    multitrack.setRipple ((SessionEdits::Ripple) torq::jlimit (0, 2, settings->getIntValue (rippleKey, 0)));
    multitrack.setFindingZeroCrossings (settings->getBoolValue (zeroCrossingsKey, false));
    selectZeroCrossings = settings->getBoolValue (selectZeroCrossingsKey, false);
    waveform.snapSelectionFrame = [this] (torq::int64 frame)
    {
        return selectZeroCrossings ? AudioEdits::zeroCrossingNear (engine.document.getSnapshot(), frame, zeroCrossingReach()) : frame;
    };
    loopPlayback = settings->getBoolValue (loopPlaybackKey, false);
    editorPanel->setTabsWanted (settings->getBoolValue (fileTabsKey, false));
    editorPanel->setInfoLineWanted (settings->getBoolValue (infoLineKey, true));
    multitrack.setLaneHeight (settings->getIntValue (laneHeightKey, MultitrackView::trackHeight));
    multitrack.onLaneHeightChanged = [this] (int height) { appProperties.getUserSettings()->setValue (laneHeightKey, height); };
    multitrack.setListWidth (settings->getIntValue (trackListWidthKey, MultitrackView::headerWidth));
    multitrack.onListWidthChanged = [this] (int width) { appProperties.getUserSettings()->setValue (trackListWidthKey, width); };
    rolls.preroll = torq::jlimit (0.0, SessionRecording::Rolls::longest, settings->getDoubleValue (prerollKey, rolls.preroll));
    rolls.postroll = torq::jlimit (0.0, SessionRecording::Rolls::longest, settings->getDoubleValue (postrollKey, rolls.postroll));
    multitrack.onOpenInEditor = [this] (const torq::File& f) { openFile (f); };
    multitrack.onEditClip = [this] (torq::uint32 clipId) { editClipInPlace (clipId); };
    multitrack.onClipEffects = [this] (torq::uint32 clipId) { showClipEffects (clipId); };
    multitrack.onConvertToMidi = [this] (torq::uint32 clipId, bool drums)
    {
        const auto state = engine.session.getState();
        const auto where = state->findClip (clipId);
        if (! where.has_value())
            return;

        const auto& srcClip = state->tracks[(size_t) where->first].clips[(size_t) where->second];
        if (srcClip.audio == nullptr || srcClip.length <= 0)
            return;

        const auto sr = state->sampleRate;
        const auto bpm = state->tempoMap().tempoAt (srcClip.position);
        const auto extracted = drums
            ? AudioToMidi::extractDrums (*srcClip.audio, srcClip.offset, srcClip.offset + srcClip.length, sr, {}, bpm)
            : AudioToMidi::extractMelody (*srcClip.audio, srcClip.offset, srcClip.offset + srcClip.length, sr);

        if (extracted.notes.empty())
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::InfoIcon, "Audio to MIDI",
                                                    "No " + torq::String (drums ? "drum hits" : "pitched notes") + " were detected in this clip.");
            return;
        }

        auto next = *state;
        SessionTrack newTrack;
        newTrack.id = next.nextId++;
        newTrack.name = srcClip.name + (drums ? " (Drums MIDI)" : " (Melody MIDI)");
        newTrack.isInstrument = true;
        newTrack.musical = true;
        newTrack.drumGrid = drums;

        NoteClip nc;
        nc.id = next.nextId++;
        nc.name = srcClip.name + " MIDI";
        nc.position = srcClip.position;
        nc.length = srcClip.length;
        nc.notes = extracted.notes;
        newTrack.noteClips.push_back (std::move (nc));
        const auto newTrackId = newTrack.id;
        next.tracks.push_back (std::move (newTrack));

        const auto desc = drums ? BuiltInEffects::basicDrumsDescription() : BuiltInEffects::basicSynthDescription();
        torq::String err;
        if (auto inst = engine.getPluginFormats().createPluginInstance (desc, sr, TrackEffects::maxBlock, err))
            engine.getTrackEffects().add (newTrackId, std::move (inst));

        engine.session.apply (std::move (next), drums ? "Convert Audio to MIDI (Drums)" : "Convert Audio to MIDI (Melody)");
    };
    multitrack.onEditCrossfades = [this] (std::vector<SessionEdits::Crossfade> chosen) { showCrossfadeEditor (std::move (chosen)); };
    multitrack.onCombineClips = [this] (const std::vector<torq::uint32>& clipIds) { combineClips (clipIds); };
    multitrack.onAddToLibrary = [this] (torq::uint32 clipId) { askToAddToLibrary (clipId); };
    engine.session.ensureMaster();   // every session has a master track
    multitrack.onAddToSequenceLibrary = [this] (torq::uint32 clipId) { askToAddToSequenceLibrary (clipId); };
    multitrack.onSequenceDropped = [this] (const torq::File& file, int track, torq::int64 frame, bool onTrack) { addSequenceToSession (file, track, frame, onTrack); };
    multitrack.onFilesDropped = [this] (const torq::StringArray& files, int track, torq::int64 frame) { addFilesToSession (files, track, frame); };
    multitrack.onFilesSpotted = [this] (const torq::StringArray& files, int track, torq::int64 marker) { spotFilesOnMarker (files, track, marker); };
    multitrack.onOpenFileDropped = [this] (int index, int track, torq::int64 frame) { addOpenFileToSession (index, track, frame); };
    multitrack.onSamplerFromClip = [this] (torq::uint32 clipId, bool slices)
    {
        torq::String error;
        const auto state = engine.session.getState();

        if (const auto sound = SamplerTrack::soundOf (*state, clipId, error))
        {
            const auto where = state->findClip (clipId);
            addSamplerTrack (*sound, slices, where.has_value() ? state->tracks[(size_t) where->first].clips[(size_t) where->second].position : 0, slices ? clipId : 0);
        }
        else
        {
            showError (slices ? "Slice to Sampler Track" : "New Sampler Track from Clip", error);
        }
    };
    multitrack.onSelectionChanged = [this] { commands.commandStatusChanged(); timerCallback(); };
    multitrack.isLoopPlaybackOn = [this] { return loopPlayback; };
    multitrack.onSetLoopPlayback = [this] (bool on)
    {
        if (loopPlayback == on)
        {
            updatePlaybackLoop();
            return;
        }
        loopPlayback = on;
        if (auto* s = appProperties.getUserSettings())
            s->setValue (loopPlaybackKey, loopPlayback);
        updatePlaybackLoop();
        commands.commandStatusChanged();
        multitrack.repaint();
    };

    // Option-dragging a clip's edge: the clip (selected by the drag) stretched to where it was let go.
    multitrack.onStretchClip = [this] (torq::uint32 clipId, double ratio, bool keepEnd)
    {
        if (multitrack.getSelectedClip() != clipId)
            return;

        processSelectedClip ("Stretch Clip", "Stretched", [ratio, rate = engine.session.getSampleRate()] (const SessionClip& c, const auto& progress)
        {
            return SessionEdits::stretchedAudio (c, ratio, rate, progress);
        }, keepEnd);
    };
    multitrack.onFlattenComp = [this] (torq::uint32 clipId) { flattenComp (clipId); };
    multitrack.onEditPlugin = [this] (torq::AudioPluginInstance& p) { showEditor (p); };
    multitrack.onEditNotes = [this] (torq::uint32 trackId, torq::uint32 clipId) { showNoteClipDialog (trackId, clipId); };
    multitrack.onOpenSpatialMonitor = [this] { if (dock != nullptr) dock->show (Panels::spatial); };
    multitrack.onOpenPattern = [this] (torq::uint32 patternId) { openPatternInEditor (patternId); };
    multitrack.onOpenPatternChannel = [this] (torq::uint32 patternId, torq::uint32 trackId)
    {
        openPatternInEditor (patternId);
        if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
            pe->openPianoRollForPattern (patternId, trackId);
    };
    multitrack.onPatternDropped = [this] (torq::uint32 patternId, int track, torq::int64 frame)
    {
        if (! multitrackMode)
            setMultitrack (true);

        auto next = *engine.session.getState();
        if (const auto id = SessionEdits::placePattern (next, patternId, track, frame); id != 0)
        {
            engine.session.apply (std::move (next), "Drop Pattern");
            if (engine.getPlayer().getSoloPattern() != 0)
            {
                engine.getPlayer().setSoloPattern (0);
                commands.commandStatusChanged();
            }
            multitrack.selectNoteClip (id, false);
        }
    };
    multitrack.onProjectPatternDropped = [this] (const torq::File& sessionFile, int patternIndex, int track, torq::int64 frame)
    {
        importProjectPattern (sessionFile, patternIndex, track, frame);
    };
    multitrack.onSavePatternToLibrary = [this] (torq::uint32 patternId) { savePatternToSequenceLibrary (patternId); };
    multitrack.onQuickRenderPatternClip = [this] (torq::uint32 clipId) { quickRenderPatternClip (clipId); };
    multitrack.onOpenNotes = [this] (torq::uint32 clipId)
    {
        multitrack.selectNoteClip (clipId);
        dock->show (Panels::pianoRoll);

        if (auto* panel = dynamic_cast<NoteEditor*> (getPanel (Panels::pianoRoll)))
            panel->refresh();
        if (auto* scorePanel = dynamic_cast<NoteEditor*> (getPanel (Panels::score)))
            scorePanel->refresh();
    };
    multitrack.onOpenScore = [this] (torq::uint32 clipId)
    {
        multitrack.selectNoteClip (clipId);
        dock->show (Panels::score);

        if (auto* panel = dynamic_cast<NoteEditor*> (getPanel (Panels::score)))
            panel->refresh();
    };

    waveform.getRecentFiles = [this]
    {
        torq::Array<torq::File> files;

        for (int i = 0; i < recentFiles.getNumFiles(); ++i)
            if (isThere (recentFiles.getFile (i)))
                files.add (recentFiles.getFile (i));

        return files;
    };
    fileChecks.onChange = [this]
    {
        waveform.repaint();
        menuItemsChanged();
    };
    waveform.onRecentFileClicked = [this] (const torq::File& f) { openDocument (f); };
    homePictures = std::make_unique<Home::Pictures> (torq::File::getSpecialLocation (torq::File::userApplicationDataDirectory).getChildFile ("Torqwave/Thumbnails"));
    homePictures->onChange = [this] { waveform.repaint(); };
    waveform.setHomePictures (homePictures.get());
    waveform.onHomeAction = [this] (WaveformView::HomeAction action)
    {
        using A = WaveformView::HomeAction;
        commands.invokeDirectly (action == A::newFile ? cmdNewFile : action == A::open ? cmdOpen : action == A::newSession ? cmdNewSession
                                 : action == A::openProject ? cmdOpenProject
                                 : action == A::continueLeftOff ? cmdContinueLeftOff : cmdUserGuide, true);
    };
    waveform.canContinueLeftOff = [this] { return canContinueWhereLeftOff() && backgroundJob == nullptr; };
    rackView.onEditSlot = [this] (int index) { showEditor (index); };
    rackView.onEditPlugin = [this] (torq::AudioPluginInstance& p) { showEditor (p); };
    rackView.onApply = [this] { commands.invokeDirectly (cmdApplyRack, true); };
    engine.onPluginAboutToBeRemoved = [this] (torq::AudioProcessor* p) { closeEditorFor (p); };
    engine.onMidiPortsFailed = [] (const torq::StringArray& names)
    {
        showNote ("MIDI Out", names.joinIntoString (", ") + (names.size() == 1 ? " isn't" : " aren't")
                                  + " connected, so nothing goes out of " + (names.size() == 1 ? "it." : "them.")
                                  + " Connect it and choose it again in the track's MIDI Out menu.");
    };
    engine.setMidiClockPort (settings->getValue (midiClockKey));

    // Controllers: a Mackie Control surface, and MIDI learn for any knob.
    tempoRenderer = std::make_unique<TempoFollow::Renderer> (engine.session);
    clipEffectsRenderer = std::make_unique<ClipEffects::Renderer> (engine.session, engine.pluginFormatManager);
    clipEffectsRenderer->onFailed = [] (const torq::String& clipName, const torq::String& error)
    {
        showError ("Clip Effects", clipName + " plays without its effects, which could not be rendered:\n" + error);
    };
    surface = std::make_unique<ControlSurface> (engine, [this] { return &multitrack; });
    surface->onTransport = [this] (ControlSurface::Transport t) { transportFromController (t); };
    surface->selectedTrack = [this] { return multitrack.getSelectedTrackId(); };
    surface->onSelect = [this] (torq::uint32 id) { multitrack.selectTrackWithId (id); };
    surface->isArmed = [this] (torq::uint32 id) { return multitrack.isArmed (id); };
    surface->setArmed = [this] (torq::uint32 id, bool on) { multitrack.setArmed (id, on); };

    if (const auto in = settings->getValue (surfaceInKey), out = settings->getValue (surfaceOutKey); in.isNotEmpty() || out.isNotEmpty())
        if (const auto error = surface->open (in, out); error.isNotEmpty())
            torq::Logger::writeToLog (error);

    midiLearn = std::make_unique<MidiLearn> (engine, [this] { return &multitrack; });
    midiLearn->onTransport = [this] (ControlSurface::Transport t) { transportFromController (t); };
    midiLearn->onLearned = [] (const MidiBinding& b)
    {
        showNote ("MIDI Learn", "Controller " + torq::String (b.controller) + " on channel " + torq::String (b.channel) + " is learned.");
    };
    engine.setMidiLearn (midiLearn.get());
    multitrack.addMidiLearnMenu = [this] (torq::PopupMenu& menu, torq::uint32 id) { addMidiLearnMenu (menu, id); };
    engine.onEffectsNotCopied = [] (const torq::StringArray& names)
    {
        showNote ("Surround Effects", names.joinIntoString (", ") + (names.size() == 1 ? " couldn't" : " couldn't each")
                                          + " be opened again for the channels past left and right (centre, LFE and surrounds), which play silence through it.");
    };

    // The panels as the current workspace left them. Before there were workspaces the rack could be
    // hidden; it stays hidden.
    workspaces = std::make_unique<Dock::Workspaces> (builtInWorkspaces());

    if (auto saved = settings->getXmlValue (workspacesKey))
    {
        workspaces->restore (*saved, Panels::all(), Panels::editor);

        // One-time upgrade for existing Classic layouts saved before Files became part of Classic by default.
        if (! settings->getBoolValue (classicFilesMigratedKey, false))
        {
            if (workspaces->current().builtIn && workspaces->current().name == "Classic"
                && ! workspaces->current().now.isShown (Panels::files))
            {
                auto layout = workspaces->current().now;
                layout.dock (Panels::files, Panels::editor, Dock::Side::left, 0.20);
                workspaces->update (layout);
                if (auto xml = workspaces->toXml())
                    settings->setValue (workspacesKey, xml.get());
            }
            settings->setValue (classicFilesMigratedKey, true);
        }
    }
    else
    {
        settings->setValue (classicFilesMigratedKey, true);
        if (! settings->getBoolValue (rackShownKey, true))
        {
            auto layout = workspaces->current().now;
            layout.remove (Panels::rack);
            workspaces->update (layout);
        }
    }

    if (workspaces->current().accent.isNotEmpty())
        applyLook();

    dock = std::make_unique<Dock::Area> (static_cast<Dock::Host&> (*this));
    dock->setLayout (workspaces->current().now);
    addAndMakeVisible (*dock);

    commands.registerAllCommandsForTarget (this);
    commands.setFirstCommandTarget (this);
    transportBar = std::make_unique<TransportBar::Bar> (commands, TransportBar::Commands { cmdGoToStart, cmdPlayPause, cmdStop, cmdRecord, cmdLoopPlayback, cmdGoToEnd,
                                                                                         cmdZoomIn, cmdZoomOut, cmdZoomSelection, cmdZoomFit, cmdTogglePatternPlayMode });
    addAndMakeVisible (*transportBar);

    KeyShortcuts::restore (*commands.getKeyMappings(), *settings);
    editorBar->refreshTooltips();
    commands.getKeyMappings()->addChangeListener (this);
    addKeyListener (commands.getKeyMappings());
    liveKeys = std::make_unique<LiveKeys> (*this);
    addKeyListener (liveKeys.get());               // added after the shortcuts, so heard before them
    InstrumentKeys::setLayout (InstrumentKeys::layoutOf (settings->getValue ("playingKeys", "q")));
    InstrumentKeys::setAudition (settings->getBoolValue ("auditionOnBrowse", true));
    InstrumentKeys::setAuditionLoop (settings->getBoolValue ("auditionLoop", false));
    InstrumentKeys::setPatternChoices (settings->getValue ("auditionPatterns"));
    // An open file dragged from the Files panel onto an instrument's window (Decrypt, an oscillator's table).
    SoundDrops::isSound = [this] (const torq::var& description)
    {
        const auto row = FilesPanel::rowOfDrag (description);
        return torq::isPositiveAndBelow (row, openFiles.size()) && openFiles.documentAt (row).hasAudio();
    };
    SoundDrops::soundOf = [this] (const torq::var& description, double maxSeconds) -> std::optional<SoundDrops::Sound>
    {
        const auto row = FilesPanel::rowOfDrag (description);

        if (! torq::isPositiveAndBelow (row, openFiles.size()) || ! openFiles.documentAt (row).hasAudio())
            return std::nullopt;

        auto& document = openFiles.documentAt (row);
        const auto snapshot = document.getSnapshot();
        SoundDrops::Sound sound;
        sound.sampleRate = document.getSampleRate();
        sound.name = torq::File::createLegalFileName (openFiles.nameAt (row)).upToLastOccurrenceOf (".", false, false);
        const auto frames = (int) torq::jmin (snapshot->getNumFrames(), (torq::int64) (sound.sampleRate * maxSeconds));
        sound.audio.setSize (torq::jmin (2, snapshot->getNumChannels()), frames);
        snapshot->read (sound.audio, 0, 0, frames);
        sound.markers = document.getMarkers();

        // A saved file as it stands can be taken as the file it is (the sampler names its samples by their files).
        if (document.getFile().existsAsFile() && ! document.isDirty())
            sound.file = document.getFile();

        return sound;
    };

    InstrumentKeys::sessionTempo = [this]
    {
        const auto session = engine.session.getState();
        return session == nullptr || session->tracks.empty() ? 0.0 : session->tempoMap().tempoAt (engine.getPlayer().getPositionFrames());
    };
    InstrumentKeys::auditionChanged = [this]
    {
        appProperties.getUserSettings()->setValue ("auditionOnBrowse", InstrumentKeys::getAudition());
        appProperties.getUserSettings()->setValue ("auditionLoop", InstrumentKeys::getAuditionLoop());
        appProperties.getUserSettings()->setValue ("auditionPatterns", InstrumentKeys::getPatternChoices());
    };
    InstrumentKeys::layoutChanged = [this] { appProperties.getUserSettings()->setValue ("playingKeys", InstrumentKeys::keyOf (InstrumentKeys::getLayout())); };
    setApplicationCommandManagerToWatch (&commands);   // menus refresh when command state changes
   #if TORQ_MAC
    torq::PopupMenu appMenu;   // at the top of the application menu
    appMenu.addCommandItem (&commands, cmdAbout);
    appMenu.addSeparator();
    appMenu.addCommandItem (&commands, cmdSettings);
    torq::MenuBarModel::setMacMainMenu (this, &appMenu);
   #endif

    RecentFiles::restore (recentFiles, *settings);

    // The last file is reopened only when Settings > Start asks for it; by default the app starts
    // on the home screen. Reopening is quiet, and read off the message thread, so a slow or absent volume
    // doesn't hold up the window: it comes in when read, unless something else was opened, recorded
    // or edited first. One that can no longer be read is logged and forgotten; one that isn't there
    // (its volume not mounted) is kept for next time.
    loading = std::make_unique<LoadingScreen>();
    loading->onFinished = [this] { bootFinished(); };

    // What was open last time is on offer (File > Continue Where You Left Off, and the home screen)
    // until it is brought back or something else is opened; with Settings > Start asking for it, it
    // is brought back now, read off the message thread like the last file. A start that closed
    // while it was reopening is not tried again by itself: the app starts on the home screen and says so.
    leftOffKeeper = std::make_unique<Resume::Keeper> (leftOffFolder());
    leftOffWaiting = std::make_unique<Resume::Waiting>();
    leftOffOnOffer = Resume::isKept (leftOffFolder());
    const auto interrupted = Resume::wasInterrupted (leftOffFolder());
    Resume::markFinished (leftOffFolder());

    if (Home::startWith (*settings) == Home::Start::leftOff && leftOffOnOffer)
    {
        if (interrupted)
            startNotice = "Torqwave closed while it was reopening what you had open, so this time it has started without it.\n\n"
                          "File > Continue Where You Left Off tries again.";
        else
            beginContinuing (true);
    }

    if (const auto last = Home::fileToReopen (*settings, lastFileKey); last != torq::File())
    {
        loading->begin ("file", "Reopening " + last.getFileName(),
                        "The last file's volume isn't answering. Continue to use Torqwave now; the file opens when it can be read.");
        BackgroundLoad::start (last, [safe = torq::Component::SafePointer<MainComponent> (this), last] (AudioFileIO::Loaded loaded)
        {
            if (safe != nullptr)
                safe->loading->end ("file");

            if (safe == nullptr || (loaded.snapshot == nullptr && loaded.error.isEmpty()))
                return;

            auto& doc = safe->engine.document;

            if (doc.getFile() != torq::File() || doc.canUndo() || safe->isRecording() || safe->isEditingClip())
                return;

            if (const auto error = safe->engine.adoptFile (last, std::move (loaded)); error.isNotEmpty())
            {
                torq::Logger::writeToLog ("Could not reopen " + last.getFullPathName() + ": " + error);
                safe->appProperties.getUserSettings()->removeValue (lastFileKey);
            }
        });
    }

    startOpeningDevice();
    loading->begin ("plug-ins", "Reading the plug-in list");
    torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (this)]
    {
        if (safe != nullptr)
            safe->readPluginList();
    });

    refreshTitle();
    setWantsKeyboardFocus (true);
    setSize (1200, 680);
    startTimerHz (20);
    lastRecoveryCheck = torq::Time::getMillisecondCounter();
}

void MainComponent::readPluginList()
{
    if (auto xml = appProperties.getUserSettings()->getXmlValue (knownPluginsKey))
        engine.knownPlugins.recreateFromXml (*xml);

    BuiltInEffects::addTo (engine.knownPlugins);
    pluginListRead = true;
    finishContinuing();
    loading->end ("plug-ins");
}

void MainComponent::startOpeningDevice()
{
    // The audio system is asked on a thread of its own first: when its service doesn't answer,
    // that thread waits, not the window. Once it has answered, the device opens here as before.
    std::shared_ptr<const torq::XmlElement> saved (appProperties.getUserSettings()->getXmlValue (audioDeviceKey));
    const auto name = saved != nullptr ? saved->getStringAttribute ("audioOutputDeviceName") : torq::String();
    loading->begin ("device", name.isNotEmpty() ? "Opening " + name : torq::String ("Opening the audio device"),
                   #if TORQ_WINDOWS
                    "The audio device isn't answering. If other apps can't play sound either, the Windows Audio service has stopped: "
                    "restarting the interface, or the service (Windows Audio, in Services), clears it. "
                   #elif TORQ_LINUX
                    "The audio device isn't answering. If other apps can't play sound either, the sound server has stopped: "
                    "restarting the interface, or the server (systemctl --user restart pipewire, or pulseaudio -k), clears it. "
                   #else
                    "The audio device isn't answering. If other apps can't play sound either, the Mac's audio service has stopped: "
                    "restarting the interface, or the service (sudo killall coreaudiod in Terminal), clears it. "
                   #endif
                    "Continue to use Torqwave now; the device opens when it answers.");

    std::thread ([safe = torq::Component::SafePointer<MainComponent> (this), saved]
    {
        AudioEngine::probeDevice (saved.get());
        torq::MessageManager::callAsync ([safe, saved]
        {
            if (safe != nullptr)
                safe->finishOpeningDevice (saved.get());
        });
    }).detach();
}

void MainComponent::finishOpeningDevice (const torq::XmlElement* savedDevice)
{
    auto* settings = appProperties.getUserSettings();

    if (const auto error = engine.openDevice (savedDevice); error.isNotEmpty())
        showError ("Audio device", error);

    if (auto* device = engine.deviceManager.getCurrentAudioDevice())
        torq::Logger::writeToLog ("Audio device: " + device->getName() + ", " + torq::String (device->getCurrentSampleRate())
                                  + " Hz, " + torq::String (device->getCurrentBufferSizeSamples()) + " samples");
    else
        torq::Logger::writeToLog ("Audio device: none");

    engine.setOutputPair (settings->getIntValue (outputPairKey, 0));
    engine.setSurroundOutputs (settings->getBoolValue ("surroundOutputs", false));

    if (const auto count = settings->getIntValue (inputCountKey, 0); count > 0)
        if (const auto error = engine.setInput (settings->getIntValue (inputFirstKey, 0), count); error.isNotEmpty())
            showError ("Recording input", error);

    // A session nobody has touched yet plays at the device's rate.
    if (auto* device = engine.deviceManager.getCurrentAudioDevice();
        device != nullptr && ! engine.session.canUndo() && engine.session.getFile() == torq::File())
    {
        auto empty = SessionState::newEmpty (device->getCurrentSampleRate());
        engine.clearTrackEffects();
        engine.session.reset (std::move (empty), {});
        engine.session.ensureMaster();   // every session has a master track
    }

    refreshOutputChoices();
    refreshInputChoices();
    commands.commandStatusChanged();
    deviceAsked = true;
    finishContinuing();
    loading->end ("device");
}

void MainComponent::showLoadingScreen (torq::Rectangle<int> windowBounds, std::function<void()> ready)
{
    whenReady = std::move (ready);

    if (loading->hasFinished())
    {
        bootFinished();
        return;
    }

    // A quarter of the window's room: half its width and height, the logo's shape kept.
    loading->setBounds (torq::Rectangle<int> (600, 380).withCentre (windowBounds.getCentre()));
    loading->addToDesktop (torq::ComponentPeer::windowHasDropShadow);
    loading->setVisible (true);
    loading->toFront (true);
}

void MainComponent::bootFinished()
{
    commands.commandStatusChanged();

    if (whenReady == nullptr)   // finished before the window was placed: it shows when it is
        return;

    whenReady();
    loading->setVisible (false);

    if (auto place = std::exchange (placesAfterBoot, nullptr))
        place();

    // Called from inside the loading screen, so it goes on the next message.
    torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (this)]
    {
        if (safe == nullptr)
            return;

        safe->loading->removeFromDesktop();
        safe->grabKeyboardFocus();

        // One question at a time: with what was open still being read, the copy is offered after it.
        if (safe->continuing)
            safe->recoveryOfferWaiting = true;
        else
            safe->offerRecoveredSession();
    });
}

torq::File MainComponent::recoveryFolder()
{
    return appProperties.getUserSettings()->getFile().getParentDirectory().getChildFile ("Recovery");
}

void MainComponent::keepRecoveryCopy()
{
    if (! engine.session.isDirty())
    {
        if (recoveryCopyKept)
            SessionRecovery::clear (recoveryFolder());

        recoveryCopyKept = false;
        return;
    }

    const auto now = torq::Time::getMillisecondCounter();

    if (now - lastRecoveryCheck < (torq::uint32) SessionRecovery::intervalSeconds * 1000u)
        return;

    lastRecoveryCheck = now;

    // Not while recording: the takes aren't in the session until they stop.
    if (engine.session.getVersion() == recoveredVersion || isRecording())
        return;

    recoveredVersion = engine.session.getVersion();
    const auto error = SessionRecovery::write (*engine.session.getState(), engine.session.getFile(),
                                               [this] (torq::uint32 id) { return engine.getTrackEffects().createXml (id); }, recoveryFolder());
    recoveryCopyKept = error.isEmpty();

    if (error.isNotEmpty())
        torq::Logger::writeToLog ("Could not write the recovery copy: " + error);
}

void MainComponent::offerRecoveredSession()
{
    const auto copy = SessionRecovery::find (recoveryFolder());

    if (! copy.has_value())
    {
        showStartNotice();
        return;
    }

    const auto name = copy->original != torq::File() ? copy->original.getFileName() : torq::String ("an untitled session");
    torq::AlertWindow::showOkCancelBox (torq::MessageBoxIconType::QuestionIcon, "Recover Session",
                                        "Torqwave closed without saving changes to " + name + ". A copy from "
                                            + copy->written.toString (true, true, false) + " was kept. Open it?",
                                        "Open", "Discard", this,
                                        torq::ModalCallbackFunction::create ([this, found = *copy] (int result)
                                        {
                                            if (result == 1)
                                            {
                                                // Over the session it is a copy of, when that was reopened: the view stays where it was.
                                                const auto same = found.original != torq::File() && found.original == engine.session.getFile();
                                                const auto place = multitrack.getPlace();
                                                const auto inFront = multitrackMode;
                                                openSession (found.session, found.original);
                                                recoveryCopyKept = true;   // kept until the session is saved

                                                if (same)
                                                {
                                                    multitrack.setPlace (place);
                                                    setMultitrack (inFront);
                                                }
                                            }
                                            else
                                            {
                                                SessionRecovery::clear (recoveryFolder());
                                            }

                                            showStartNotice();
                                        }));
}

MainComponent::~MainComponent()
{
    Decrypt::setAdvisorMaker (nullptr);
    SoundDrops::isSound = nullptr;
    SoundDrops::soundOf = nullptr;
    InstrumentKeys::sessionTempo = nullptr;
    waveform.setHomePictures (nullptr);
   #if TORQ_MAC
    torq::MenuBarModel::setMacMainMenu (nullptr);
   #endif
    for (auto* r : engine.getRecorders())     // takes are lost: the app is closing
        if (r->isRecording())
            r->stop();

    saveSettings();
    keepLeftOff (true);
    Resume::markFinished (leftOffFolder());

    // A normal close: the user has saved or discarded the session's changes.
    SessionRecovery::clear (recoveryFolder());
    renderJob = nullptr;
    backgroundJob = nullptr;
    engine.onPluginAboutToBeRemoved = nullptr;
    engine.onEffectsNotCopied = nullptr;
    engine.onMidiPortsFailed = nullptr;
    engine.setMidiLearn (nullptr);
    multitrack.addMidiLearnMenu = nullptr;
    midiLearn = nullptr;
    surface = nullptr;
    clipEffectsWindow = nullptr;
    clipEffectsRenderer = nullptr;
    tempoRenderer = nullptr;
    engine.document.removeChangeListener (this);
    engine.session.removeChangeListener (this);
    engine.removeChangeListener (this);
    engine.knownPlugins.removeChangeListener (this);
    commands.getKeyMappings()->removeChangeListener (this);
    editorWindows.clear();
    pluginListWindow = nullptr;
    catalogueWindow = nullptr;
    catalogueLearner = nullptr;   // stops learning and saves what it learnt
    pluginCatalogue = nullptr;
    dock = nullptr;
    madePanels.clear();
    eqWindow = nullptr;
    settingsWindow = nullptr;
}

void MainComponent::saveSettings()
{
    auto* settings = appProperties.getUserSettings();

    // Only a device that is open is kept: with none open (its service stuck, say) the setup names
    // nothing, and the device that was chosen is asked for again next time.
    if (engine.deviceManager.getCurrentAudioDevice() != nullptr)
        if (auto xml = engine.deviceManager.createStateXml())
            settings->setValue (audioDeviceKey, xml.get());

    settings->setValue (outputPairKey, engine.getOutputPair());
    settings->setValue (inputFirstKey, engine.getInputFirstChannel());
    settings->setValue (inputCountKey, engine.getInputNumChannels());
    settings->setValue (displayKey, (int) waveform.getDisplay());
    settings->setValue (fadeShapeKey, FadeShapes::id (fadeShape));
    settings->setValue (lastFileKey, engine.document.getFile().getFullPathName());
    settings->saveIfNeeded();
}

//==============================================================================
void MainComponent::paint (torq::Graphics& g)
{
    g.fillAll (Theme::base);
}

void MainComponent::resized()
{
    auto r = getLocalBounds().reduced (6);

    // Top: the mode, the transport with the time and zoom in the middle, then the setup buttons.
    auto toolbar = r.removeFromTop (30);
    editorButton.setBounds (toolbar.removeFromLeft (64).reduced (0, 2));
    multitrackButton.setBounds (toolbar.removeFromLeft (86).reduced (0, 2));

    if (backToClipButton.isVisible())
    {
        toolbar.removeFromLeft (6);
        backToClipButton.setBounds (toolbar.removeFromLeft (100).reduced (0, 2));
    }
    settingsButton.setBounds (toolbar.removeFromRight (124).reduced (0, 2));
    toolbar.removeFromRight (6);
    pluginsButton.setBounds (toolbar.removeFromRight (96).reduced (0, 2));

    if (askButton.isVisible())
    {
        toolbar.removeFromRight (6);
        askButton.setBounds (toolbar.removeFromRight (104).reduced (0, 2));
    }

    toolbar.removeFromRight (12);
    toolbar.removeFromLeft (12);
    const auto barWidth = torq::jmin (toolbar.getWidth(), transportBar->getIdealWidth());
    transportBar->setBounds (toolbar.withSizeKeepingCentre (barWidth, TransportBar::Bar::height));

    // Bottom: the devices and the file over its status line, the selection and view beside them.
    r.removeFromTop (4);
    auto bottom = r.removeFromBottom (46);
    auto devices = bottom.removeFromTop (24).reduced (0, 1);
    outputLabel.setBounds (devices.removeFromLeft (52));
    outputPair.setBounds (devices.removeFromLeft (torq::jmin (200, devices.getWidth() / 4)));
    devices.removeFromLeft (6);
    outputMeter.setBounds (devices.removeFromLeft (torq::jmin (140, devices.getWidth() / 4)).reduced (0, 3));
    devices.removeFromLeft (14);
    inputLabel.setBounds (devices.removeFromLeft (42));
    inputChoice.setBounds (devices.removeFromLeft (torq::jmin (170, devices.getWidth() / 2)));
    devices.removeFromLeft (6);
    inputMeter.setBounds (devices.reduced (0, 3));
    auto status = bottom;
    loadReadout.setBounds (status.removeFromRight (150));
    deviceLabel.setBounds (status.removeFromRight (status.getWidth() / 3));
    selectionLabel.setBounds (status.removeFromRight (status.getWidth() / 2));
    fileLabel.setBounds (status);
    r.removeFromBottom (4);

    if (dock != nullptr)
        dock->setBounds (r);
}

//==============================================================================
void MainComponent::getAllCommands (torq::Array<torq::CommandID>& ids)
{
    for (int id = cmdOpen; id < cmdCount; ++id)
        ids.add (id);
}

void MainComponent::getCommandInfo (torq::CommandID id, torq::ApplicationCommandInfo& info)
{
    describeCommand (id, info);

    // While loading only About and the help pages work; afterwards, what plays, records or sets up the device waits for it.
    if ((booting() && id != cmdAbout && id != cmdUserGuide && id != cmdShortcutList) || (! engine.isDeviceOpen() && (id == cmdPlayPause || id == cmdRecord || id == cmdAudioSettings)))
        info.setActive (false);
}

void MainComponent::describeCommand (torq::CommandID id, torq::ApplicationCommandInfo& info)
{
    const auto cmd = torq::ModifierKeys::commandModifier;
    const auto shift = torq::ModifierKeys::shiftModifier;
    const auto alt = torq::ModifierKeys::altModifier;
    const auto& doc = engine.document;
    const auto hasAudio = doc.hasAudio();
    const auto hasSpectral = ! waveform.getSpectralShape().isEmpty() || (! waveform.getSelection().isEmpty() && ! waveform.getSpectralBand().isEmpty());
    const auto hasSelection = ! waveform.getSelection().isEmpty();

    switch (id)
    {
        case cmdOpen:       info.setInfo ("Open...", "Open an audio file", "File", 0); info.addDefaultKeypress ('o', cmd); break;
        case cmdSave:       info.setInfo ("Save", "Save the file", "File", 0); info.addDefaultKeypress ('s', cmd);
                            info.setActive (hasAudio && doc.isDirty());

                            if (isEditingClip())
                                info.shortName = "Save to Clip";

                            break;
        case cmdSaveAs:     info.setInfo ("Save As...", "Save to a new file or format", "File", 0); info.addDefaultKeypress ('s', cmd | shift);
                            info.setActive (hasAudio); break;

        case cmdUndo:       if (! multitrackMode && waveform.canUndoStroke())
                            {
                                info.setInfo ("Undo Stroke", "Take back the last stroke drawn in the spectrogram", "Edit", 0);
                                info.addDefaultKeypress ('z', cmd);
                                break;
                            }
                            info.setInfo (doc.canUndo() ? "Undo " + doc.getUndoDescription() : torq::String ("Undo"), "Undo", "Edit", 0);
                            info.addDefaultKeypress ('z', cmd); info.setActive (doc.canUndo()); break;
        case cmdRedo:       info.setInfo (doc.canRedo() ? "Redo " + doc.getRedoDescription() : torq::String ("Redo"), "Redo", "Edit", 0);
                            info.addDefaultKeypress ('z', cmd | shift); info.setActive (doc.canRedo()); break;
        case cmdCut:        info.setInfo ("Cut", "Cut the selection", "Edit", 0); info.addDefaultKeypress ('x', cmd); info.setActive (hasSelection); break;
        case cmdCopy:       info.setInfo ("Copy", "Copy the selection", "Edit", 0); info.addDefaultKeypress ('c', cmd); info.setActive (hasSelection); break;
        case cmdPaste:      info.setInfo ("Paste", "Paste at the cursor or over the selection", "Edit", 0); info.addDefaultKeypress ('v', cmd);
                            info.setActive (! clipboard.isEmpty()); break;
        case cmdSaveSelection: info.setInfo ("Save Selection As...", "Save the selection, and the markers in it, to a new file", "File", 0);
                            info.setActive (! waveform.getSelection().isEmpty()); break;
        case cmdSamplerFromSelection: info.setInfo ("New Sampler Track from Selection", "Make the selection (the whole file with none) the sound of a new Torqwave Sampler track in the session, its pitch found", "File", 0);
                            info.setActive (hasAudio); break;
        case cmdSavePieces: info.setInfo ("Save Pieces Between Markers As...", "Split the file at its markers and save each piece to a file of its own, in a folder", "File", 0);
                            info.setActive (hasAudio && std::any_of (doc.getMarkers().begin(), doc.getMarkers().end(),
                                                                     [&doc] (const Marker& m) { return ! m.isRegion() && m.start < doc.getNumFrames(); })); break;
        case cmdSaveRegions: info.setInfo ("Save Each Region As...", "Save every region of the file to a file of its own, in a folder", "File", 0);
                            info.setActive (hasAudio && std::any_of (doc.getMarkers().begin(), doc.getMarkers().end(),
                                                                     [] (const Marker& m) { return m.isRegion(); })); break;
        case cmdPasteMix:   info.setInfo ("Paste Mix", "Mix the clipboard into the audio from the cursor, or the start of the selection", "Edit", 0);
                            info.addDefaultKeypress ('v', cmd | shift); info.setActive (! clipboard.isEmpty() && hasAudio); break;
        case cmdPasteFill:  info.setInfo ("Paste to Fill Selection", "Replace the selection with the clipboard repeated to the same length", "Edit", 0);
                            info.setActive (! clipboard.isEmpty() && hasSelection); break;
        case cmdDelete:     info.setInfo ("Delete", hasSpectral ? "Remove what is inside the box, lasso or brush selection in the spectrogram, keeping the file's length"
                                                             : "Delete the selection, taking its time out of the file", "Edit", 0);
                            info.addDefaultKeypress (torq::KeyPress::backspaceKey, 0); info.addDefaultKeypress (torq::KeyPress::deleteKey, 0);
                            info.setActive (hasSelection || hasSpectral); break;
        case cmdSelectAll:  info.setInfo ("Select All", "Select the whole file", "Edit", 0); info.addDefaultKeypress ('a', cmd); info.setActive (hasAudio); break;
        case cmdCrop:       info.setInfo ("Crop to Selection", "Keep only the selection", "Edit", 0); info.addDefaultKeypress ('t', cmd); info.setActive (hasSelection); break;

        case cmdGain:       info.setInfo ("Gain...", "Change the level", "Effects", 0); info.setActive (hasAudio); break;
        case cmdNormalize:  info.setInfo ("Normalize...", "Set the peak level", "Effects", 0); info.setActive (hasAudio); break;
        case cmdFadeIn:     info.setInfo ("Fade In", "Fade in over the selection", "Effects", 0); info.setActive (hasSelection); break;
        case cmdFadeOut:    info.setInfo ("Fade Out", "Fade out over the selection", "Effects", 0); info.setActive (hasSelection); break;
        case cmdCropMargins: info.setInfo ("Crop with Margins...", "Crop to the selection plus a time either side of it", "Edit", 0);
                            info.setActive (hasSelection); break;
        case cmdStereoWidth: info.setInfo ("Stereo Width...", "Narrow or widen a stereo file, in the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio && doc.getNumChannels() == 2); break;
        case cmdPanRamp:    info.setInfo ("Pan Ramp...", "Move a stereo file's balance evenly from one position to another across the selection", "Effects", 0);
                            info.setActive (hasSelection && doc.getNumChannels() == 2); break;
        case cmdSilenceOutside: info.setInfo ("Silence Outside Selection", "Silence everything before and after the selection, keeping the length", "Effects", 0);
                            info.setActive (hasSelection && waveform.getSelection().getLength() < doc.getNumFrames()); break;
        case cmdFadeRegions: info.setInfo ("Fade Each Region...", "Fade in at the start and out at the end of every region", "Effects", 0);
                            info.setActive (hasAudio && std::any_of (doc.getMarkers().begin(), doc.getMarkers().end(), [] (const Marker& m) { return m.isRegion(); }));
                            break;
        case cmdNormalizeRegions: info.setInfo ("Normalize Each Region...", "Bring every region's peak to the same level, each on its own", "Effects", 0);
                            info.setActive (hasAudio && std::any_of (doc.getMarkers().begin(), doc.getMarkers().end(), [] (const Marker& m) { return m.isRegion(); }));
                            break;
        case cmdReverseRegions: info.setInfo ("Reverse Each Region", "Play every region backwards in place", "Effects", 0);
                            info.setActive (hasAudio && std::any_of (doc.getMarkers().begin(), doc.getMarkers().end(), [] (const Marker& m) { return m.isRegion(); }));
                            break;
        case cmdEcho:       info.setInfo ("Echo...", "Add repeats of the audio, each quieter than the last, in the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdEqBand:     info.setInfo ("EQ Band...", "Boost or cut a band of frequencies, or filter above or below one, in the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdParametricEq: info.setInfo ("Parametric EQ", "A window of five EQ bands over their response curve, applied to the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio || eqWindow != nullptr); info.setTicked (eqWindow != nullptr); break;
        case cmdCompressor: info.setInfo ("Compressor...", "Turn down what goes over a threshold by a ratio, in the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdLimiter:    info.setInfo ("Limiter...", "Keep every sample under a ceiling, with gain before it to make the audio louder", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdMultiband:  info.setInfo ("Multiband Compressor...", "Compress the lows, the middle and the highs each on its own", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdDeEsser:    info.setInfo ("De-esser...", "Turn down harsh S sounds: the highs, whenever they get loud", "Effects", 0);
        case cmdMouthDeClick:
            info.setInfo ("Mouth De-click...", "Find and rebuild the small clicks of lips and tongue in speech", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && backgroundJob == nullptr);
            break;
        case cmdDeCrackle:
            info.setInfo ("De-crackle...", "Find and rebuild dense tiny clicks: crackle", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && backgroundJob == nullptr);
            break;
        case cmdCodecPreview:
            info.setInfo ("Codec Preview...", "Hear the selection as it will come back from an MP3 or AAC file at a bit rate", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && engine.document.getNumChannels() <= 2 && backgroundJob == nullptr);
            break;
        case cmdAzimuth:
            info.setInfo ("Azimuth...", "Find the drifting time offset between the channels of a tape transfer and take it out", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && engine.document.getNumChannels() == 2 && backgroundJob == nullptr);
            break;
        case cmdDialogueContour:
            info.setInfo ("Dialogue Contour...", "Reshape the pitch of a phrase's ending: a fall or a lift over its last moments", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && backgroundJob == nullptr);
            break;
        case cmdCaptureAmbience: info.setInfo ("Capture Room Tone", "Learn the room tone from a selection of it alone, to lay under other parts", "Effects", 0); break;
        case cmdAmbienceMatch:
            info.setInfo ("Ambience Match...", "Lay the captured room tone under the selection", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && ambiencePrint.has_value() && backgroundJob == nullptr);
            break;
        case cmdRebalance:
            info.setInfo ("Rebalance...", "Turn the voice, the bass, the drums and the rest of a mix up or down", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && backgroundJob == nullptr);
            break;
        case cmdSpectralRecovery:
            info.setInfo ("Spectral Recovery...", "Rebuild the highs missing from band-limited audio from the band that is there", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && backgroundJob == nullptr);
            break;
        case cmdWowFlutter:
            info.setInfo ("Wow and Flutter...", "Find the pitch drift of a tape or a record and take it out", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && backgroundJob == nullptr);
            break;
        case cmdSpill:
            info.setInfo ("Wind, Rustle and Bleed...", "Lower gusts of wind, bursts of rustle and the bleed between words in a speech recording", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && backgroundJob == nullptr);
            break;
        case cmdBreathControl: info.setInfo ("Breath Control...", "Find the breaths between words and lower them", "Effects", 0); break;
        case cmdDePlosive: info.setInfo ("De-plosive...", "Lower the thumps a p or a b puts into the microphone", "Effects", 0); break;
        case cmdAdaptiveDenoise:
            info.setInfo ("Adaptive Noise Reduction...", "Reduce noise with no noise print, following the noise as it changes", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && backgroundJob == nullptr);
            break;
        case cmdDialogueIsolation:
            info.setInfo ("Dialogue Isolation...", "Keep the speech and lower everything else, in the selection or the whole file", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && backgroundJob == nullptr);
            break;
        case cmdDither:     info.setInfo ("Dither...", "Round the audio to 16 or 24 bits with dither, the last step before saving at that depth", "Effects", 0); break;
        case cmdCaptureMatchReference: info.setInfo ("Capture Match Reference", "Learn the tone of the selection, to match other sounds to it", "Effects", 0); break;
        case cmdCaptureMatchReferenceFromFile: info.setInfo ("Capture Match Reference from File...", "Learn the tone of an audio file, to match sounds to it", "Effects", 0); break;
        case cmdMatchEq:
            info.setInfo ("Match EQ...", "Take the captured reference's tone onto the selection or the whole file", "Effects", 0);
            info.setActive (engine.document.hasAudio() && ! multitrackMode && matchReference.has_value() && backgroundJob == nullptr);
            break;
        case cmdTransientShaper: info.setInfo ("Transient Shaper...", "Turn the attacks and the sustain of hits up or down on their own, in the lows, the middle and the highs", "Effects", 0); break;
        case cmdMaximizer:  info.setInfo ("Maximizer...", "Make the sound as loud as it can be under a true-peak ceiling, with a character and the hits kept", "Effects", 0); break;
        case cmdExciter:    info.setInfo ("Exciter...", "Drive the lows, the middle and the highs each into a saturation curve of its own: tube, tape or transistor", "Effects", 0); break;
        case cmdMultibandWidth: info.setInfo ("Multiband Stereo Width...", "Narrow or widen the lows, the middle and the highs each on its own: a mono low end, wider highs", "Effects", 0); break;
        case cmdDynamicEq:  info.setInfo ("Dynamic EQ...", "EQ bands that cut or boost only while their part of the sound is over (or under) a threshold", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdChorus:     info.setInfo ("Chorus...", "Thicken the sound with a slowly swept copy of it, a few milliseconds late", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdFlanger:    info.setInfo ("Flanger...", "Sweep a comb of notches through the sound with a very short swept delay fed back on itself", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdPhaser:     info.setInfo ("Phaser...", "Sweep notches through the sound with a chain of all-pass filters", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdReverb:     info.setInfo ("Reverb...", "Add a room's reverberation, ringing on past the selection", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdConvolutionReverb: info.setInfo ("Convolution Reverb...", "Add the reverberation of a recorded space from an impulse response file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdGraphicEq10: info.setInfo ("Graphic EQ (10 Bands)...", "Boost or cut ten bands an octave apart, in the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdAbout: info.setInfo ("About Torqwave", "Show the version, the copyright and the licence", "Help", 0); break;
        case cmdUserGuide: info.setInfo ("User Guide", "Open the user guide, with its pictures, in a window of its own", "Help", 0);
                           info.addDefaultKeypress (torq::KeyPress::F1Key, 0); break;
        case cmdShortcutList: info.setInfo ("Keyboard Shortcut List", "Open the list of the keys Torqwave ships with, in the user guide's window", "Help", 0); break;
        case cmdGraphicEq31: info.setInfo ("Graphic EQ (31 Bands)...", "Boost or cut 31 bands a third of an octave apart, in the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdTremolo:    info.setInfo ("Tremolo...", "Make the level rise and fall at a chosen rate and depth, in the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdGainRamp:   info.setInfo ("Gain Ramp...", "Change the gain evenly from one level to another across the selection", "Effects", 0);
                            info.setActive (hasSelection); break;
        case cmdFadeEdges:  info.setInfo ("Fade Selection Edges...", "Fade in at the start of the selection and out at its end", "Effects", 0);
                            info.setActive (hasSelection); break;
        case cmdSilence:    info.setInfo ("Silence", "Replace with silence", "Effects", 0); info.setActive (hasSelection); break;
        case cmdInvert:     info.setInfo ("Invert", "Flip the polarity", "Effects", 0); info.setActive (hasAudio); break;
        case cmdReverse:    info.setInfo ("Reverse", "Play backwards", "Effects", 0); info.setActive (hasAudio); break;
        case cmdStretch:    info.setInfo ("Stretch...", "Make the selection, or the whole file, longer or shorter, keeping its pitch", "Effects", 0);
                            info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdPitch:      info.setInfo ("Shift Pitch...", "Make the selection, or the whole file, higher or lower, keeping its length", "Effects", 0);
                            info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdExtremeStretch: info.setInfo ("Extreme Stretch...", "Smear the selection, or the whole file, to many times its length: a pad that keeps the pitch and colour, not the timing", "Effects", 0);
                            info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdRemoveDc:   info.setInfo ("Remove DC Offset", "Take each channel's average level out of the selection, or the whole file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdBalance:    info.setInfo ("Balance...", "Move the stereo balance of the selection, or the whole file, left or right", "Effects", 0);
                            info.setActive (hasAudio && doc.getNumChannels() == 2); break;
        case cmdSilenceLeft: info.setInfo ("Silence Left Channel", "Silence the left channel of the selection only", "Effects", 0);
                            info.setActive (hasSelection && doc.getNumChannels() == 2); break;
        case cmdSilenceRight: info.setInfo ("Silence Right Channel", "Silence the right channel of the selection only", "Effects", 0);
                            info.setActive (hasSelection && doc.getNumChannels() == 2); break;
        case cmdLeftToRight: info.setInfo ("Copy Left to Right", "Replace the right channel with the left, in the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio && doc.getNumChannels() == 2); break;
        case cmdRightToLeft: info.setInfo ("Copy Right to Left", "Replace the left channel with the right, in the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio && doc.getNumChannels() == 2); break;
        case cmdInvertLeft: info.setInfo ("Invert Left Channel", "Flip the polarity of the left channel only", "Effects", 0);
                            info.setActive (hasAudio && doc.getNumChannels() == 2); break;
        case cmdInvertRight: info.setInfo ("Invert Right Channel", "Flip the polarity of the right channel only", "Effects", 0);
                            info.setActive (hasAudio && doc.getNumChannels() == 2); break;
        case cmdSwapChannels: info.setInfo ("Swap Channels", "Exchange left and right in the selection, or the whole file", "Effects", 0);
                            info.setActive (hasAudio && doc.getNumChannels() == 2); break;
        case cmdSetSelection: info.setInfo ("Set Selection...", "Type the start and length of the selection", "Edit", 0);
                            info.setActive (hasAudio); break;
        case cmdRegionsOverClips: info.setInfo ("Add Regions over Clips", "Add a region over each stretch where clips run without a gap", "Markers", 0);
                            info.setActive (multitrackMode && engine.session.getState()->getLength() > 0); break;
        case cmdFitRegions: info.setInfo ("Fit Regions to Sound", "Shrink every region to the sound inside it, at the level Trim Silence last used", "Markers", 0);
                            info.setActive (hasAudio && std::any_of (doc.getMarkers().begin(), doc.getMarkers().end(), [] (const Marker& m) { return m.isRegion(); })); break;
        case cmdRepair:    info.setInfo ("Repair Selection", "Redraw a short selection as a smooth curve between the frames around it", "Effects", 0);
                            info.setActive (hasSelection && waveform.getSelection().getLength() <= AudioEdits::maxRepairFrames); break;
        case cmdNoiseGate: info.setInfo ("Noise Gate...", "Silence every stretch quieter than a level, in the selection or the whole file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdShortenPauses: info.setInfo ("Shorten Pauses...", "Cut every pause between sounds that is longer than a time down to that time", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdMarkersAtSilences: info.setInfo ("Add Markers at Silences...", "Put a marker in the middle of every pause between sounds, to split takes", "Markers", 0);
                            info.setActive (hasAudio); break;
        case cmdNextSound:  info.setInfo ("Select Next Sound", "Select the next stretch of sound between silences, at the settings Find Silence last used", "Edit", 0);
                            info.setActive (hasAudio); break;
        case cmdPreviousSound: info.setInfo ("Select Previous Sound", "Select the previous stretch of sound between silences, at the settings Find Silence last used", "Edit", 0);
                            info.setActive (hasAudio); break;
        case cmdFindSilence: info.setInfo ("Find Next Silence...", "Select the next stretch quieter than a level for at least a chosen time", "Edit", 0);
                            info.setActive (hasAudio); break;
        case cmdRegionsOverSounds: info.setInfo ("Add Regions over Sounds...", "Put a region over every stretch of sound between silences, to split takes", "Markers", 0);
                            info.setActive (hasAudio); break;
        case cmdMarkClipping: info.setInfo ("Add Markers at Clipping", "Put a marker at the start of every run of three or more samples at full scale", "Markers", 0);
                            info.setActive (hasAudio); break;
        case cmdFindClipping: info.setInfo ("Find Next Clipping", "Select the next run of three or more samples at full scale after the cursor", "Edit", 0);
                            info.setActive (hasAudio); break;
        case cmdSelectAudible: info.setInfo ("Select Audible Span", "Select from the first sound to the last, in the selection or the whole file, at the level Trim Silence last used", "Edit", 0);
                            info.setActive (hasAudio); break;
        case cmdMixToMono:  info.setInfo ("Mix to Mono", "Average the channels into one", "Effects", 0);
                            info.setActive (hasAudio && doc.getNumChannels() > 1); break;
        case cmdMakeStereo: info.setInfo ("Make Stereo", "Copy the one channel to left and right, or fold 5.1 or 7.1 down to stereo", "Effects", 0);
                            if (hasAudio && Surround::isSurround (doc.getNumChannels()))
                                info.shortName = "Fold Down to Stereo";
                            info.setActive (hasAudio && (doc.getNumChannels() == 1 || Surround::isSurround (doc.getNumChannels()))); break;
        case cmdTrimSilence: info.setInfo ("Trim Silence...", "Remove what is below a level from the start and end of the file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdGenerateTone: info.setInfo ("Generate Tone...", "Put a tone or sweep in at the cursor, or the start of the selection", "Effects", 0);
                              info.setActive (hasAudio); break;
        case cmdGenerateTones: info.setInfo ("Generate DTMF Tones...", "Put telephone signalling tones (DTMF or MF) for typed digits in at the cursor, or the start of the selection", "Effects", 0);
                               info.setActive (hasAudio); break;
        case cmdGenerateNoise: info.setInfo ("Generate Noise...", "Put white, pink or brown noise in at the cursor, or the start of the selection", "Effects", 0);
            break;
        case cmdGenerateInstrument: info.setInfo ("Generate from Instrument...", "Play notes on an instrument plug-in (a synthesizer) and put the sound in at the cursor, or the start of the selection", "Effects", 0);
                               info.setActive (hasAudio); break;
        case cmdInsertSilence: info.setInfo ("Insert Silence...", "Put a chosen length of silence in at the cursor, or the start of the selection", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdApplyRack:  info.setInfo ("Apply Effects Rack", "Render the rack's effects into the audio", "Effects", 0);
                            info.addDefaultKeypress ('r', cmd); info.setActive (hasAudio && engine.getNumRackSlots() > 0); break;

        case cmdPlayPause:  info.setInfo ("Play/Pause", "Play the selection (with a box, lasso or brush selection in the spectrogram, only what is inside it), or from the cursor", "Transport", 0);
                            info.addDefaultKeypress (torq::KeyPress::spaceKey, 0);
                            info.setActive (hasAudio || (sequencePreview != nullptr && sequencePreview->getState() != SequencePreview::State::stopped)); break;
        case cmdLoopPlayback: info.setInfo ("Loop Playback", "Play the loop (in a session that has one), the selection or time range over and over, or the whole file or session with nothing selected", "Transport", 0);
                            info.addDefaultKeypress ('l', cmd); info.setTicked (loopPlayback); break;
        case cmdNextRegion: case cmdPreviousRegion:
        {
            const auto shown = markersShown();
            info.setInfo (id == cmdNextRegion ? "Next Region" : "Previous Region",
                          id == cmdNextRegion ? "Select the next region" : "Select the region before", "Markers", 0);
            info.addDefaultKeypress (id == cmdNextRegion ? ']' : '[', cmd | shift);
            info.setActive (std::any_of (shown.begin(), shown.end(), [] (const Marker& m) { return m.isRegion(); }));
            break;
        }
        case cmdStepSelectionLater: case cmdStepSelectionEarlier:
            info.setInfo (id == cmdStepSelectionLater ? "Step Selection Later" : "Step Selection Earlier",
                          "Move the selection by its own length, to hear or edit the next stretch of the same size", "Edit", 0);
            info.addDefaultKeypress (id == cmdStepSelectionLater ? torq::KeyPress::rightKey : torq::KeyPress::leftKey, alt | shift);
            info.setActive (! waveform.getSelection().isEmpty());
            break;
        case cmdRepeatSelection: info.setInfo ("Repeat Selection...", "Put copies of the selection right after it", "Edit", 0);
                            info.setActive (! waveform.getSelection().isEmpty()); break;
        case cmdCrossfadeLoop: info.setInfo ("Crossfade Loop...", "Blend the end of the selection into the audio before it, so it loops without a click", "Effects", 0);
                            info.setActive (! waveform.getSelection().isEmpty()); break;
        case cmdSelectionToZero: info.setInfo ("Selection to Zero Crossings", "Move both ends of the selection to the nearest zero crossings, up to 5 ms away", "Edit", 0);
                            info.setActive (! waveform.getSelection().isEmpty()); break;
        case cmdNudgeStartEarlier: case cmdNudgeStartLater: case cmdNudgeEndEarlier: case cmdNudgeEndLater:
        {
            const auto start = id == cmdNudgeStartEarlier || id == cmdNudgeStartLater;
            const auto later = id == cmdNudgeStartLater || id == cmdNudgeEndLater;
            info.setInfo (torq::String ("Nudge Selection ") + (start ? "Start" : "End") + (later ? " Later" : " Earlier"),
                          torq::String ("Move the selection's ") + (start ? "start" : "end") + (later ? " later" : " earlier")
                              + " by a pixel's worth of time at this zoom (on to the next zero crossing, with Select at Zero Crossings on)", "Edit", 0);
            // Shift and an arrow move the end that way; with Command too, the start.
            info.addDefaultKeypress (later ? torq::KeyPress::rightKey : torq::KeyPress::leftKey, start ? cmd | shift : shift);
            info.setActive (! waveform.getSelection().isEmpty());
            break;
        }
        case cmdSelectZeroCrossings: info.setInfo ("Select at Zero Crossings", "Land the ends of a selection made with the mouse, and a nudged end, on the nearest zero crossing, up to 5 ms away", "Edit", 0);
                            info.setTicked (selectZeroCrossings); break;
        case cmdDoubleSelection: case cmdHalveSelection:
            info.setInfo (id == cmdDoubleSelection ? "Double Selection" : "Halve Selection",
                          id == cmdDoubleSelection ? "Make the selection twice as long, from its start" : "Make the selection half as long, from its start", "Edit", 0);
            info.addDefaultKeypress (id == cmdDoubleSelection ? torq::KeyPress::upKey : torq::KeyPress::downKey, alt | shift);
            info.setActive (! waveform.getSelection().isEmpty());
            break;
        case cmdCopySelectionTime: info.setInfo ("Copy Selection Time", "Put the selection's start, end and length on the clipboard as text", "Edit", 0);
                            info.setActive (multitrackMode ? ! multitrack.getTimeSelection().isEmpty() : ! waveform.getSelection().isEmpty()); break;
        case cmdLoopRegion: info.setInfo ("Loop Region", "Select the region at the cursor and play it over and over", "Transport", 0);
                        {
                            const auto shown = markersShown();
                            info.setActive (! isRecording() && std::any_of (shown.begin(), shown.end(), [] (const Marker& m) { return m.isRegion(); }));
                            break;
                        }
        case cmdStop:       info.setInfo ("Stop", "Stop playing or recording", "Transport", 0);
                            info.setActive (engine.getPlayer().isPlaying() || isRecording()
                                            || (sequencePreview != nullptr && sequencePreview->getState() != SequencePreview::State::stopped)); break;
        case cmdGoToStart:  info.setInfo ("Go to Start", "Move the cursor to the start", "Transport", 0);
                            info.addDefaultKeypress (torq::KeyPress::homeKey, 0); info.setActive (hasAudio); break;
        case cmdGoToEnd:    info.setInfo ("Go to End", "Move the cursor to the end", "Transport", 0);
                            info.addDefaultKeypress (torq::KeyPress::endKey, 0); info.setActive (hasAudio); break;
        case cmdRecord:     info.setInfo (isRecording() ? "Stop Recording" : "Record",
                                          "Record from the input", "Transport", 0);
                            info.addDefaultKeypress (torq::KeyPress::spaceKey, shift); break;

        case cmdTrackInspector: info.setInfo ("Track Inspector", "A panel with the selected track's name, volume, pan, mute and solo, output, instrument, inserts and sends", "Window", 0);
                            info.setTicked (dock->isShown (Panels::inspector)); break;
        case cmdInfoLine:   info.setInfo ("Info Line", "Show the selected clip's name, start, length, gain and fades in a line over the tracks, to read and type", "Window", 0);
                            info.setTicked (editorPanel != nullptr && editorPanel->isInfoLineWanted()); break;
        case cmdShowFileTabs: info.setInfo ("File Tabs", "Show the open files as tabs over the editor as well as in the Files panel", "Window", 0);
                              info.setTicked (editorPanel != nullptr && editorPanel->areTabsWanted()); break;
        case cmdShowRack:   info.setInfo (multitrackMode ? "Master Bus Effects" : "Effects Rack",
                                          multitrackMode ? "Show or hide the master bus's effects, which the whole session's mix goes through"
                                                         : "Show or hide the effects rack panel", "Window", 0);
                            info.addDefaultKeypress ('e', cmd | alt); info.setTicked (dock->isShown (Panels::rack)); break;
        case cmdShowSpectrum: info.setInfo ("Frequency Analysis", "Show or hide the spectrum of what goes to the outputs", "Window", 0);
                            info.setTicked (dock->isShown (Panels::spectrum)); break;
        case cmdShowTonalBalance: info.setInfo ("Tonal Balance", "Show or hide the long-term spectrum of what goes to the outputs against a target range for a style", "Window", 0);
                            info.setTicked (dock->isShown (Panels::tonalBalance)); break;
        case cmdTimeMinutesSeconds: case cmdTimeDecimalSeconds: case cmdTimeSamples: case cmdTimeSmpte23976: case cmdTimeSmpte24:
        case cmdTimeSmpte25: case cmdTimeSmpte2997Drop: case cmdTimeSmpte2997: case cmdTimeSmpte30:
        {
            const auto kind = timeFormatOf (id);
            const auto name = TimeFormat::names()[(int) kind];
            info.setInfo (name, "Show every time as " + (TimeFormat::isSmpte (kind) ? name + " timecode" : name.toLowerCase()), "View", 0);
            info.setTicked (TimeFormat::get() == kind);
            break;
        }
        case cmdShowStatistics: info.setInfo ("Amplitude Statistics", "Show or hide the numbers of the selection or the file: peaks, RMS, DC offset, bit depth and loudness", "Window", 0);
                            info.setTicked (dock->isShown (Panels::statistics)); break;
        case cmdShowPhase:  info.setInfo ("Phase Meter", "Show or hide the goniometer and correlation of what goes to the outputs", "Window", 0);
                            info.setTicked (dock->isShown (Panels::phase)); break;
        case cmdMaximizeEditor:
            info.setInfo (dock->getMaximised().isEmpty() ? "Maximize Editor" : "Restore All Panels",
                          "Show the editor alone, filling the window, or every panel again", "Window", 0);
            info.addDefaultKeypress ('f', cmd | shift); info.setTicked (dock->getMaximised().isNotEmpty()); break;
        case cmdShowLevels: info.setInfo ("Levels", "Show or hide the panel metering what goes to the outputs", "Window", 0);
                            info.setTicked (dock->isShown (Panels::levels)); break;
        case cmdShowFiles:  info.setInfo ("Files", "Show or hide the panel listing the open files", "Window", 0);
                            info.setTicked (dock->isShown (Panels::files)); break;
        case cmdCloseFile:  info.setInfo ("Close File", "Close the file in the editor, asking about unsaved changes", "File", 0);
                            info.addDefaultKeypress ('w', cmd);
                            info.setActive (! isRecording() && (engine.document.hasAudio() || openFiles.size() > 1)); break;
        case cmdNextFile:   info.setInfo ("Next File", "Show the next open file in the editor", "File", 0);
                            info.setActive (openFiles.size() > 1 && ! isRecording()); break;
        case cmdPreviousFile: info.setInfo ("Previous File", "Show the previous open file in the editor", "File", 0);
                            info.setActive (openFiles.size() > 1 && ! isRecording()); break;
        case cmdShowSelectionPanel: info.setInfo ("Selection/View", "Show or hide the panel with the selection's and the view's start, end and length", "Window", 0);
                            info.setTicked (dock->isShown (Panels::selection)); break;
        case cmdShowSoundLibrary: info.setInfo ("Sound Library", "Show or hide the Sound Library: the sounds in the folders you choose, to search, "
                                                                 "and drag into the multitrack view, the editor or other apps", "Window", 0);
                            info.addDefaultKeypress (torq::KeyPress::F5Key, 0); info.setTicked (soundLibrary != nullptr && soundLibrary->isVisible()); break;
        case cmdSaveWorkspace: info.setInfo ("Save Workspace As...", "Keep the panels as they are now as a workspace of your own", "Window", 0); break;
        case cmdResetWorkspace: info.setInfo ("Reset Workspace", "Put the current workspace's panels back as it was saved", "Window", 0); break;
        case cmdDeleteWorkspace: info.setInfo ("Delete Workspace...", "Delete the current workspace (the built-in ones can't be deleted)", "Window", 0);
                            info.setActive (! workspaces->current().builtIn); break;
        case cmdShowWaveform: info.setInfo ("Waveform", "Show each channel's waveform", "View", 0);
                            info.addDefaultKeypress ('1', cmd);
                            info.setTicked (waveform.getDisplay() == WaveformView::Display::waveform); break;
        case cmdShowSpectrogram: info.setInfo ("Spectrogram", "Show each channel's frequencies over time", "View", 0);
                            info.addDefaultKeypress ('2', cmd);
                            info.setTicked (waveform.getDisplay() == WaveformView::Display::spectrogram); break;
        case cmdShowBoth:   info.setInfo ("Waveform and Spectrogram", "Show both, one above the other", "View", 0);
                            info.addDefaultKeypress ('3', cmd);
                            info.setTicked (waveform.getDisplay() == WaveformView::Display::both); break;
        case cmdSpectralAttenuate: info.setInfo ("Attenuate Frequencies...", "Lower the level inside the box, lasso or brush selection in the spectrogram", "Effects", 0);
                            info.setActive (hasSpectral); break;
        case cmdSpectralRemove: info.setInfo ("Remove Frequencies", "Remove what is inside the box, lasso or brush selection in the spectrogram", "Effects", 0);
                            info.addDefaultKeypress (torq::KeyPress::backspaceKey, alt);
                            info.setActive (hasSpectral); break;
        case cmdFileInfo: info.setInfo ("File Info...", "See and change the file's title, artist, album and other details, and its broadcast-wave details", "File", 0);
                          info.setActive (hasAudio); break;
        case cmdBatchProcess: info.setInfo ("Batch Process...", "Put many files through the same steps (the effects rack, sample rate, channels, level) and write each as a new file", "File", 0);
                              info.setActive (backgroundJob == nullptr); break;
        case cmdRecordSequence:
            info.setInfo (sequenceRecorder.isRecording() ? "Stop Recording Sequence..." : "Record Sequence",
                          "Record the effects you apply, with their settings, as a sequence to play on other files or in a batch", "Sequences", 0);
            info.setTicked (sequenceRecorder.isRecording());
            break;
        case cmdSurroundFoldDown:
            info.setInfo ("Play Surround Folded Down", "Play a 5.1 or 7.1 file folded down to stereo on the output pair (centre and surrounds at -3 dB, "
                                                       "LFE left out), and a session's 5.1 or 7.1 master likewise; other files past stereo play their first two channels", "Transport", 0);
            info.setTicked (! engine.getSurroundOutputs());
            break;
        case cmdSurroundOutputs:
            info.setInfo ("Play Surround to Separate Outputs", "Play a file's first two channels on the output pair and the rest on the outputs "
                                                               "after it, one each (5.1: C, LFE, Ls, Rs; 7.1: C, LFE, Lrs, Rrs, Lss, Rss), up to 8 channels; a session's 5.1 or 7.1 master likewise", "Transport", 0);
            info.setTicked (engine.getSurroundOutputs());
            break;
        case cmdSaveChannels: info.setInfo ("Save Channels as Mono Files...", "Write each channel to a mono WAV file of its own (5.1: L, R, C, LFE, Ls, Rs; 7.1: L, R, C, LFE, Lrs, Rrs, Lss, Rss)", "File", 0);
                              info.setActive (hasAudio && doc.getNumChannels() > 1 && backgroundJob == nullptr); break;
        case cmdOpenProject: info.setInfo ("Open Project...", "Open a project: its files with where you were in each, the effects rack and the session", "File", 0);
                             info.setActive (backgroundJob == nullptr); break;
        case cmdContinueLeftOff: info.setInfo ("Continue Where You Left Off", "Reopen what was open when Torqwave last closed: the files, where you were in each, the effects rack and the session", "File", 0);
                                 info.setActive (canContinueWhereLeftOff() && backgroundJob == nullptr && ! isRecording()); break;
        case cmdSaveProject: info.setInfo ("Save Project", "Save everything open as a project: the files, where you are in each, the effects rack and the session", "File", 0);
                             if (projectFile != torq::File()) info.shortName = "Save Project (" + projectFile.getFileNameWithoutExtension() + ")";
                             info.setActive (backgroundJob == nullptr); break;
        case cmdSaveProjectAs: info.setInfo ("Save Project As...", "Save everything open as a new project", "File", 0);
                               info.setActive (backgroundJob == nullptr); break;
        case cmdKeepProjectHistory: info.setInfo ("Keep Undo History in Projects", "Save each file's undo steps with a project (writing the audio of every version they hold)", "File", 0);
                                    info.setTicked (appProperties.getUserSettings()->getBoolValue (projectHistoryKey, true)); break;
        case cmdShowPitchEditor: info.setInfo ("Pitch Editor", "Show or hide the panel for moving the notes of a voice or solo line by hand, in a file or a session clip", "Window", 0);
                           info.setTicked (dock->isShown (Panels::pitch)); break;
        case cmdShowPianoRoll: info.setInfo ("Piano Roll", "Show or hide the panel for editing the selected note clip's notes on a grid of pitch and time", "Window", 0);
                           info.setTicked (dock->isShown (Panels::pianoRoll)); break;
        case cmdShowScore: info.setInfo ("Score / Notation", "Show or hide the grand-staff music notation window for viewing, editing, and exporting the selected note clip to MusicXML", "Window", 0);
                           info.addDefaultKeypress ('s', torq::ModifierKeys::altModifier);
                           info.setTicked (dock->isShown (Panels::score)); break;
        case cmdShowSpatialMonitor: info.setInfo ("Spatial Renderer (3D / ADM)", "Show or hide the 3D Spatial Renderer monitor with live object room view, binaural/speaker monitoring, and ADM BWF export/import", "Window", 0);
                           info.setTicked (dock->isShown (Panels::spatial)); break;
        case cmdShowKeyboard: info.setInfo ("On-Screen Keyboard", "Show or hide the on-screen keyboard: while it shows, the computer's keys play the selected track's instrument from any window", "Window", 0);
                           info.addDefaultKeypress ('k', torq::ModifierKeys::altModifier);
                           info.setTicked (dock->isShown (Panels::keyboard)); break;
        case cmdCaptureMidi: info.setInfo ("Capture MIDI", "Make a note clip of what was played live in the last minute without recording: "
                                           "where it was played if the session was playing, else at the cursor", "Multitrack", 0);
                           info.addDefaultKeypress ('r', torq::ModifierKeys::altModifier | torq::ModifierKeys::shiftModifier);
                           info.setActive (multitrackMode && ! recordingNotes); break;
        case cmdRecordNotes: info.setInfo (recordingNotes ? "Stop Recording Notes" : "Record Notes",
                                           "Play (from the cursor) and keep the notes played live, from a MIDI input or the keyboard, into the selected track's instrument as a note clip",
                                           "Multitrack", 0);
                           info.addDefaultKeypress ('r', torq::ModifierKeys::altModifier);
                           info.setTicked (recordingNotes);
                           info.setActive (multitrackMode && (recordingNotes || (multitrack.getSelectedTrack() >= 0 && ! isRecording()))); break;
        case cmdImportMidi: info.setInfo ("Import MIDI File...", "Add a Standard MIDI File's tracks to the session as note clips, each on a new track, at the cursor", "Multitrack", 0);
                           info.setActive (multitrackMode); break;
        case cmdExportMidi: info.setInfo ("Export MIDI File...", "Write the session's tempo map, markers, instrument tracks, and placed pattern clips to a Standard MIDI File (.mid)", "Multitrack", 0);
                           info.setActive (multitrackMode && backgroundJob == nullptr); break;
        case cmdShowVideo: info.setInfo ("Video", "Show or hide the panel with the file's or session's video, following the playhead", "Window", 0);
                           info.setTicked (dock->isShown (Panels::video)); break;
        case cmdAttachVideo: info.setInfo ("Attach Video...", "Choose the video this file's sound goes with, to watch in the Video panel and to put the sound back into", "File", 0);
                             info.setActive (hasAudio); break;
        case cmdSaveIntoVideo: info.setInfo ("Save Sound into Video...", "Write a copy of the file's video with this sound in place of its own, the picture copied as it is (needs ffmpeg)", "File", 0);
                               info.setActive (hasAudio && doc.getVideo().existsAsFile() && backgroundJob == nullptr && Ffmpeg::find() != torq::File()); break;
        case cmdVideoStart: info.setInfo ("Video Start...", "Set where in the session the video's first frame plays", "File", 0);
                            info.setActive (false); break;   // a session's
        case cmdDetachVideo: info.setInfo ("Detach Video", "Stop showing a video with the file or session", "File", 0);
                             info.setActive (doc.getVideo() != torq::File()); break;
        case cmdNewFromClipboard: info.setInfo ("Paste Clipboard as New File", "Start a new file holding what was copied: its length, sample rate and channels, with no silence round it", "File", 0);
                            info.addDefaultKeypress ('n', cmd | alt); info.setActive (! clipboard.isEmpty()); break;
        case cmdNewFromChannels: info.setInfo ("New File from Mono Files...", "Put several files' channels side by side as one file, such as six mono files as 5.1 or eight as 7.1", "File", 0);
                                 info.setActive (backgroundJob == nullptr); break;
        case cmdPlaySequence: info.setInfo ("Play Sequence...", "Play a recorded sequence on the selection, or the whole file", "Sequences", 0);
                              info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdExportFfmpeg: info.setInfo ("Export with ffmpeg...", "Write the file, or the selection, as Opus, Apple Lossless, WavPack or AC-3 through an installed ffmpeg", "File", 0);
                              info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdExportLossy: info.setInfo ("Export as MP3 or AAC...", "Write the file, or the selection, to an MP3 or AAC (.m4a) file", "File", 0);
                             info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdSpectralHeal: info.setInfo ("Heal", "Replace what is inside the box, lasso or brush selection in the spectrogram with the sound around it", "Effects", 0);
                            info.addDefaultKeypress ('h', cmd | shift);
                            info.setActive (hasSpectral); break;
        case cmdHandTool:
            info.setInfo ("Hand", "Drag the waveform left and right to move along the file. Dragging with the middle button does the same with any tool, and Shift with the wheel scrolls along", "Edit", 0);
            info.addDefaultKeypress ('h', 0);
            info.setTicked (waveform.getSpectralTool() == WaveformView::SpectralTool::hand);
            info.setActive (! multitrackMode);
            break;
        case cmdTimeTool:
        case cmdBoxTool:
        case cmdLassoTool:
        case cmdBrushTool:
        {
            const auto t = id == cmdTimeTool ? WaveformView::SpectralTool::time : id == cmdBoxTool ? WaveformView::SpectralTool::box
                         : id == cmdLassoTool ? WaveformView::SpectralTool::lasso : WaveformView::SpectralTool::brush;
            info.setInfo (id == cmdTimeTool ? "Time Selection" : id == cmdBoxTool ? "Box Selection" : id == cmdLassoTool ? "Lasso Selection" : "Brush Selection",
                          Platform::keys (id == cmdTimeTool ? "Drag to select time across every frequency; Option-drag in a spectrogram selects a box of time and frequency"
                                          : id == cmdBoxTool ? "Drag in a spectrogram to select a box of time and frequency; Option-drag selects time across every frequency"
                                          : id == cmdLassoTool ? "Drag in a spectrogram to draw round what to select; Shift adds to it, Option takes from it"
                                                               : "Drag in a spectrogram to paint over what to select; Shift adds to it, Option takes from it"),
                          "Edit", 0);
            info.addDefaultKeypress (id == cmdTimeTool ? 'a' : id == cmdBoxTool ? 'e' : id == cmdLassoTool ? 'd' : 'p', 0);
            info.setTicked (waveform.getSpectralTool() == t);
            info.setActive (! multitrackMode);
            break;
        }
        case cmdBrushLarger:
        case cmdBrushSmaller:
            info.setInfo (id == cmdBrushLarger ? "Larger Brush" : "Smaller Brush", "Change the selection brush's size", "Edit", 0);
            info.addDefaultKeypress (id == cmdBrushLarger ? ']' : '[', 0);
            info.setActive (! multitrackMode && waveform.getSpectralTool() == WaveformView::SpectralTool::brush);
            break;
        case cmdBrushLighter:
        case cmdBrushHeavier:
        {
            const auto strength = torq::roundToInt (waveform.getBrushStrength() * 100.0f);
            info.setInfo (id == cmdBrushHeavier ? "Heavier Brush" : "Lighter Brush",
                          torq::String ("Change how much the selection brush selects, in steps of 10 % (now ") + torq::String (strength)
                              + " %): an effect on what only it painted applies by that much", "Edit", 0);
            info.addDefaultKeypress (id == cmdBrushHeavier ? '}' : '{', shift);   // Shift-] and Shift-[, the characters they type
            info.setActive (! multitrackMode && waveform.getSpectralTool() == WaveformView::SpectralTool::brush
                            && (id == cmdBrushHeavier ? strength < 100 : strength > 10));
            break;
        }

        case cmdLoudnessStats: info.setInfo ("Loudness Statistics...", "Measure loudness (EBU R128) and true peak of the selection or file", "Effects", 0);
            info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdMatchLoudness: info.setInfo ("Match Loudness...", "Set the integrated loudness of the selection or file", "Effects", 0);
            info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdMeetDeliverySpec: info.setInfo ("Meet Delivery Spec...", "Bring the selection or file to a loudness spec (EBU R128, ATSC A/85 or an online target) "
                                                                         "in one step, with a report of what it measures", "Effects", 0);
            info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdCaptureNoisePrint: info.setInfo ("Capture Noise Print", "Learn the noise from a selection of noise alone", "Effects", 0);
            info.addDefaultKeypress ('p', torq::ModifierKeys::shiftModifier);
            info.setActive (waveform.getSelection().getLength() >= NoiseReduction::frameSize); break;
        case cmdLevelSpeech: info.setInfo ("Level Speech...", "Even out the level of speech in the selection or file, raising quiet passages and lowering loud ones", "Effects", 0);
                            info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdCentreChannel: info.setInfo ("Centre Channel...", "Remove what is panned to the middle of a stereo file, or keep it alone, in the selection or file", "Effects", 0);
                            info.setActive (hasAudio && engine.document.getNumChannels() == 2 && backgroundJob == nullptr); break;
        case cmdPitchCorrection: info.setInfo ("Pitch Correction...", "Move the pitch of a voice or solo line to the nearest notes of a scale, in the selection or file", "Effects", 0);
                            info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdPhaseCorrection: info.setInfo ("Automatic Phase Correction...", "Find a time offset between the channels of a stereo file and take it out, in the selection or file", "Effects", 0);
                            info.setActive (hasAudio && engine.document.getNumChannels() == 2 && backgroundJob == nullptr); break;
        case cmdDereverb:   info.setInfo ("Reduce Reverb...", "Lower the room's reverberation in the selection or file, keeping the direct sound", "Effects", 0);
                            info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdNoiseReduction: info.setInfo ("Noise Reduction...", "Reduce the captured noise in the selection or file", "Effects", 0);
            info.addDefaultKeypress ('p', cmd | torq::ModifierKeys::shiftModifier);
            info.setActive (hasAudio && noisePrint.has_value() && backgroundJob == nullptr); break;
        case cmdDeclip:     info.setInfo ("Repair Clipping...", "Rebuild clipped peaks in the selection, or the whole file, from the audio around them", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdRemoveHum:  info.setInfo ("Remove Hum...", "Take mains hum (50 or 60 Hz and its harmonics) out of the selection, or the whole file", "Effects", 0);
                            info.setActive (hasAudio); break;
        case cmdClickRepair: info.setInfo ("Click and Pop Repair...", "Find clicks and pops in the selection or file and rebuild them", "Effects", 0);
            info.setActive (hasAudio && backgroundJob == nullptr); break;
        case cmdMultitrack: info.setInfo ("Multitrack Session", "Show the multitrack session instead of the file", "View", 0);
                            info.addDefaultKeypress ('4', cmd); info.setTicked (multitrackMode); break;
        case cmdNewFile:    info.setInfo ("New File...", "Start a new file: silence of a chosen length at a chosen sample rate, channels and bit depth, to record, paste or generate into", "File", 0);
                            info.addDefaultKeypress ('n', cmd); info.setActive (! isRecording()); break;
        case cmdNewSession: info.setInfo ("New Session", "Start an empty multitrack session", "File", 0);
                            info.addDefaultKeypress ('n', cmd | shift); break;
        case cmdOpenSession: info.setInfo ("Open Session...", "Open a multitrack session", "File", 0);
                            info.addDefaultKeypress ('o', cmd | shift); break;
        case cmdImportFlp:  info.setInfo ("Import FL Studio Project...",
                                          "Import an FL Studio project (.flp) or zipped loop package (.zip) as a new session", "File", 0);
                            info.setActive (backgroundJob == nullptr && ! isRecording()); break;
        case cmdImportToSession: info.setInfo ("Import Audio...", "Add audio files to the session, each on a new track, at the cursor", "Multitrack", 0);
                            info.addDefaultKeypress ('i', cmd); info.setActive (multitrackMode); break;
        case cmdAddInstrumentTrack: info.setInfo ("Add Instrument Track...", "Add a track with an instrument plug-in (chosen from a menu), named after it, for note clips and live MIDI to play", "Multitrack", 0);
                            info.setActive (multitrackMode && ! isRecording()); break;
        case cmdAddPatternTrack: info.setInfo ("Add Pattern Track", "Add a dedicated Pattern arrangement lane for multi-channel pattern clips", "Multitrack", 0);
                            info.setActive (multitrackMode && ! isRecording()); break;
        case cmdOpenTrackInstrument:
        {
            const auto trackId = multitrack.getSelectedTrackId();
            const auto* inst = trackId != 0 ? engine.getTrackEffects().getInstrument (trackId) : nullptr;
            info.setInfo (inst != nullptr ? ("Open " + inst->getName()) : torq::String ("Open Track Instrument"),
                          "Open or bring to front the selected instrument track's plug-in window", "Multitrack", 0);
            info.addDefaultKeypress ('i', alt);
            info.setActive (multitrackMode && inst != nullptr);
            break;
        }
        case cmdTrackToolSelect: case cmdTrackToolDraw: case cmdTrackToolSplit: case cmdTrackToolStretch: case cmdTrackToolGlue: case cmdTrackToolRange: case cmdTrackToolMute:
        {
            const auto t = (MultitrackView::Tool) (id - cmdTrackToolSelect);
            info.setInfo (t == MultitrackView::Tool::select ? "Select Tool" : t == MultitrackView::Tool::draw ? "Draw Tool" : t == MultitrackView::Tool::split ? "Split Tool"
                          : t == MultitrackView::Tool::stretch ? "Stretch Tool" : t == MultitrackView::Tool::glue ? "Glue Tool" : t == MultitrackView::Tool::range ? "Range Tool" : "Mute Tool",
                          t == MultitrackView::Tool::select ? "Click and drag clips in the multitrack view to select, move and trim them, or drag across empty lane to select the clips the band crosses"
                          : t == MultitrackView::Tool::draw ? "Drag along an instrument track's lane in the multitrack view to make a note clip there"
                          : t == MultitrackView::Tool::split ? "Click a clip in the multitrack view to cut it there"
                          : t == MultitrackView::Tool::stretch ? "Drag a clip's edge in the multitrack view to stretch what it plays, audio or notes"
                          : t == MultitrackView::Tool::glue ? "Click a note clip in the multitrack view to join it with the next one on its track"
                          : t == MultitrackView::Tool::range ? "Drag across the lanes in the multitrack view to select a time range, leaving the clips as they are"
                          : "Click a clip in the multitrack view, audio or notes, to silence it or let it be heard again",
                          "Multitrack", 0);
            info.addDefaultKeypress (id == cmdTrackToolSelect ? '1' : id == cmdTrackToolDraw ? '2' : id == cmdTrackToolSplit ? '3' : id == cmdTrackToolStretch ? '4'
                                     : id == cmdTrackToolGlue ? '5' : id == cmdTrackToolRange ? '6' : '7', 0);
            info.setTicked (multitrack.getTool() == t);
            info.setActive (multitrackMode);
            break;
        }
        case cmdAddTrack:   info.setInfo ("Add Track", "Add an empty track", "Multitrack", 0);
                            info.addDefaultKeypress ('t', cmd | shift); info.setActive (multitrackMode); break;
        case cmdAddFolder:  info.setInfo ("Add Folder", "Add a folder above the selected track, with it inside: its mute and solo act on its tracks, and it can be collapsed", "Multitrack", 0);
                            info.setActive (multitrackMode); break;
        case cmdAddBus:     info.setInfo ("Add Bus", "Add a bus for tracks to send to", "Multitrack", 0);
                            info.addDefaultKeypress ('b', cmd | shift); info.setActive (multitrackMode); break;
        case cmdSnapping:   info.setInfo ("Snapping", "Line dragged clips, edges, fades and points up with clip edges, the cursor and the ruler", "Multitrack", 0);
                            info.addDefaultKeypress ('s', 0); info.setTicked (multitrack.isSnapping()); info.setActive (multitrackMode); break;
        case cmdMetronome:  info.setInfo ("Metronome", "Click on each beat of the session's tempo while it plays", "Multitrack", 0);
                            info.addDefaultKeypress ('c', 0); info.setTicked (engine.getPlayer().isMetronomeOn()); info.setActive (multitrackMode); break;
        case cmdCountIn:    info.setInfo ("Count-In", "Record after one bar of clicks instead of the preroll", "Multitrack", 0);
                            info.setTicked (countIn); info.setActive (multitrackMode && ! isRecording()); break;
        case cmdMixer:      info.setInfo ("Mixer", "A panel with a strip for each track and bus, and the master meter", "Multitrack", 0);
                            info.addDefaultKeypress ('m', cmd | shift); info.setTicked (dock->isShown (Panels::mixer)); break;
        // In the session these size the tracks; with a file, they zoom the waveform vertically.
        case cmdTallerTracks:
            if (multitrackMode)
                info.setInfo ("Taller Tracks", "Make every track's lane taller", "View", 0);
            else
                info.setInfo ("Zoom In Vertically", "Draw the waveform taller, to see quiet audio", "View", 0);

            info.addDefaultKeypress ('=', cmd | alt);
            info.setActive (multitrackMode ? multitrack.getLaneHeight() < MultitrackView::maxLaneHeight
                                           : hasAudio && waveform.getVerticalZoom() < WaveformView::maxVerticalZoom);
            break;
        case cmdShorterTracks:
            if (multitrackMode)
                info.setInfo ("Shorter Tracks", "Make every track's lane shorter, to see more of them", "View", 0);
            else
                info.setInfo ("Zoom Out Vertically", "Draw the waveform less tall, back towards full scale", "View", 0);

            info.addDefaultKeypress ('-', cmd | alt);
            info.setActive (multitrackMode ? multitrack.getLaneHeight() > MultitrackView::minLaneHeight
                                           : hasAudio && waveform.getVerticalZoom() > 1.0);
            break;
        case cmdPreviousEdge:
        case cmdNextEdge:
        {
            const auto forwards = id == cmdNextEdge;
            info.setInfo (forwards ? "Go to Next Edge" : "Go to Previous Edge",
                          forwards ? "Move the cursor to the next clip or selection edge, or the end"
                                   : "Move the cursor to the previous clip or selection edge, or the start", "Transport", 0);
            info.addDefaultKeypress (forwards ? torq::KeyPress::rightKey : torq::KeyPress::leftKey, cmd);
            info.setActive (multitrackMode || hasAudio);
            break;
        }
        case cmdRepeatLast:
        {
            torq::ApplicationCommandInfo last (lastRepeatable);

            if (lastRepeatable != 0)
                describeCommand (lastRepeatable, last);

            info.setInfo (lastRepeatable != 0 ? "Repeat " + last.shortName.trimCharactersAtEnd (".") : torq::String ("Repeat Last Effect"),
                          "Run the last command from the Effects menu again (its dialog opens again, if it has one)", "Edit", 0);
            info.addDefaultKeypress ('r', shift);
            info.setActive (! multitrackMode && lastRepeatable != 0 && (last.flags & torq::ApplicationCommandInfo::isDisabled) == 0);
            break;
        }
        case cmdResetVerticalZoom:
            info.setInfo ("Full Scale Vertically", "Draw the waveform at full scale again (1x)", "View", 0);
            info.addDefaultKeypress ('0', cmd | alt);
            info.setActive (! multitrackMode && waveform.getVerticalZoom() > 1.0);
            break;
        case cmdRecordingOptions: info.setInfo ("Recording Options...", "How long playback runs before a punch-in and after a punch-out", "Transport", 0);
                            info.setActive (! isRecording()); break;
        case cmdRepeatClip: info.setInfo ("Repeat Clip to Range End", "Lay copies of the selected clip end to end up to the end of the time range", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.getSelectedClip() != 0 && ! multitrack.getTimeSelection().isEmpty()); break;
        case cmdReverseClip: info.setInfo ("Reverse Clip", "Play the selected clip back to front, from a new file", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.getSelectedClip() != 0); break;
        case cmdAddSection: info.setInfo ("Add Section from Range", "Make the time range a section on the Arranger strip", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.getTimeSelection().isEmpty()); break;
        case cmdPlayArrangement: info.setInfo ("Play Arrangement", "Play the sections in the arrangement chain's order", "Multitrack", 0);
                            info.setTicked (multitrack.isPlayingArrangement());
                            info.setActive (multitrackMode && ! engine.session.getState()->arrangement.empty()); break;
        case cmdFlattenArrangement: info.setInfo ("Flatten Arrangement", "Lay the session out in the arrangement chain's order", "Multitrack", 0);
                            info.setActive (multitrackMode && ! engine.session.getState()->arrangement.empty()); break;
        case cmdSessionTimecode: info.setInfo ("Session Timecode...", "Set the session's frame rate and the timecode at its start, or read them from its video: "
                                                                      "its clock, ruler and markers then show that timecode", "Multitrack", 0);
                            info.setActive (multitrackMode); break;
        case cmdFindCuts:   info.setInfo ("Find Cuts", "Add a marker at each cut in the session's video, found by ffmpeg's scene detection", "Multitrack", 0);
                            info.setActive (multitrackMode && engine.session.getState()->video.existsAsFile() && backgroundJob == nullptr && Ffmpeg::find() != torq::File()); break;
        case cmdMarkHit:    info.setInfo ("Mark Hit", "Add a hit marker where the session is playing (or at the cursor while stopped), for Fit Tempo to Hits", "Multitrack", 0);
                            info.addDefaultKeypress ('m', torq::ModifierKeys::shiftModifier);
                            info.setActive (multitrackMode); break;
        case cmdFitTempoToHits: info.setInfo ("Fit Tempo to Hits...", "Find the tempo, or a tempo map, that puts the markers chosen as hits on beats or bars, and show how far off each lands", "Multitrack", 0);
                            info.setActive (multitrackMode && std::any_of (engine.session.getState()->markers.begin(), engine.session.getState()->markers.end(),
                                                                           [] (const Marker& m) { return ! m.isRegion(); })); break;
        case cmdShowTakes:
        {
            info.setInfo ("Show Takes", "Show the selected track's take lanes, to comp its clips' takes: drag across a take to use that part of it", "Multitrack", 0);
            const auto trackId = multitrack.getSelectedTrackId();
            info.setTicked (trackId != 0 && multitrack.areTakeLanesShown (trackId));
            info.setActive (multitrackMode && trackId != 0);
            break;
        }
        case cmdFlattenComp:
        {
            info.setInfo ("Flatten Comp", "Render the selected clip's comp into a new take, from a new file", "Multitrack", 0);
            const auto state = engine.session.getState();
            const auto where = state->findClip (multitrack.getSelectedClip());
            info.setActive (multitrackMode && where.has_value() && ! state->tracks[(size_t) where->first].clips[(size_t) where->second].comp.empty());
            break;
        }
        case cmdEditInPlace:
        {
            info.setInfo ("Edit Clip in Place", "Open the selected clip's audio in the editor, linked to it: saving puts the edit back as a new take", "Multitrack", 0);
            info.addDefaultKeypress ('e', alt);
            const auto state = engine.session.getState();
            const auto where = state->findClip (multitrack.getSelectedClip());
            info.setActive (multitrackMode && where.has_value() && ! state->tracks[(size_t) where->first].clips[(size_t) where->second].locked);
            break;
        }
        case cmdBackToClip: info.setInfo ("Back to Clip", "Leave the clip opened in place and show it in the session", "File", 0);
                            info.addDefaultKeypress ('b', alt); info.setActive (! multitrackMode && isEditingClip()); break;
        case cmdClipEffects:
        {
            info.setInfo ("Clip Effects...", "Effects and a pitch shift on the selected clip alone, rendered in the background", "Multitrack", 0);
            const auto state = engine.session.getState();
            const auto where = state->findClip (multitrack.getSelectedClip());
            info.setActive (multitrackMode && where.has_value());
            break;
        }
        case cmdCombineSound: info.setInfo ("Combine to New Sound", "Render the selected clips, as they play together, into one new sound on a track of its own", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.getSelectedClips().empty() && backgroundJob == nullptr); break;
        case cmdAddToLibrary: info.setInfo ("Add to Library...", "File the selected clip's sound in the Sound Library, with a category and tags", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.getSelectedClip() != 0); break;
        case cmdAddToSequenceLibrary: info.setInfo ("Add to Sequence Library...", "Save the selected note clip, with its track's instrument and effects, as a sequence in the Sequence Library", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.isNoteClipLast() && multitrack.getSelectedNoteClip() != 0); break;
        case cmdShowSequenceLibrary: info.setInfo ("Sequence Library", "Show or hide the Sequence Library: MIDI parts with their instruments, to drop into the session", "Window", 0);
                            info.setTicked (dock->isShown (Panels::sequenceLibrary)); break;
        case cmdShowSequencer: info.setInfo ("Sequencer", "Show or hide the Sequencer: a sequence from the library open by itself, to write, hear and save with its own tempo, loop and click", "Window", 0);
                            info.setTicked (dock->isShown (Panels::sequencer)); break;
        case cmdShowIdeaBoard: info.setInfo ("Idea Board", "Show or hide the Idea Board: sequences in a grid of parts and scenes, launched on the bar to hear what works together, then sent to the session as sections", "Window", 0);
                            info.setTicked (dock->isShown (Panels::ideaBoard)); break;
        case cmdShowPatternEditor: info.setInfo ("Pattern Editor", "Show or hide the FL-style multi-channel Pattern Editor (Channel Rack + Piano Roll with ghost notes)", "Window", 0);
                            info.setTicked (dock->isShown (Panels::patternEditor)); break;
        case cmdShowPatternPicker: info.setInfo ("Pattern Picker", "Show or hide the Pattern Picker sidebar for dragging and painting linked multi-channel patterns onto the Multitrack timeline", "Window", 0);
                            info.setTicked (dock->isShown (Panels::patternPicker)); break;
        case cmdTogglePatternPlayMode: info.setInfo ("Pattern Play Mode (PAT / SONG)", "Switch playback between PAT mode (looping the active multi-channel pattern) and SONG mode (the full Multitrack timeline)", "Transport", 0);
                            info.setTicked (engine.getPlayer().getSoloPattern() != 0);
                            info.setActive (multitrackMode); break;
        case cmdClipGainLines: info.setInfo ("Clip Gain Lines", "Show each clip's gain line to edit it: click the line to add a point, drag one, Alt-click to remove it", "Multitrack", 0);
                            info.setTicked (multitrack.isShowingClipGain()); info.setActive (multitrackMode); break;
        case cmdGroupClips: info.setInfo ("Group Clips", "Group the selected clips, so clicking one selects them all, to move or delete together", "Multitrack", 0);
                            info.addDefaultKeypress ('g', cmd); info.setActive (multitrackMode && multitrack.canGroupSelectedClips()); break;
        case cmdUngroupClips: info.setInfo ("Ungroup Clips", "Break up the groups the selected clips are in", "Multitrack", 0);
                            info.addDefaultKeypress ('g', cmd | shift); info.setActive (multitrackMode && multitrack.areSelectedClipsGrouped()); break;
        case cmdLockClip:   info.setInfo ("Lock Clip", "Keep the selected clips from being moved, trimmed or deleted, or let them be again", "Multitrack", 0);
                            info.addDefaultKeypress ('l', cmd | shift); info.setTicked (multitrack.areSelectedClipsLocked());
                            info.setActive (multitrackMode && ! multitrack.getSelectedClips().empty()); break;
        case cmdClipList:   info.setInfo ("Clip List", "A panel listing every clip in the session; click one to go to it", "Multitrack", 0);
                            info.setTicked (dock->isShown (Panels::clipList)); break;
        case cmdMuteClip:   info.setInfo ("Mute Clip", "Keep the selected clips in place but silent, or let them be heard again", "Multitrack", 0);
                            info.setTicked (multitrack.areSelectedClipsMuted());
                            info.setActive (multitrackMode && multitrack.hasSelectedClip()); break;
        case cmdClipProperties: info.setInfo ("Clip Properties", "A panel with the selected clip's name, start, length, gain and fades, or a note clip's name, start, length and loop", "Multitrack", 0);
                            info.addDefaultKeypress ('i', cmd | shift); info.setTicked (dock->isShown (Panels::clipProperties)); break;
        case cmdExportFolderStems: info.setInfo ("Export Folder Stems...", "Write each folder's tracks and buses, mixed together through their effects, to a file of its own", "Multitrack", 0);
                            info.setActive (multitrackMode && backgroundJob == nullptr && ! Bounce::stemFolders (*engine.session.getState()).empty()); break;
        case cmdExportStems: info.setInfo ("Export Stems...", "Write each track, alone through its effects, to a file of its own", "Multitrack", 0);
                            info.setActive (multitrackMode && backgroundJob == nullptr && ! Bounce::stemTracks (*engine.session.getState()).empty());
                            break;
        case cmdExportRegions: info.setInfo ("Export Regions...", "Mix each region of the session to a file of its own", "Multitrack", 0);
                            info.setActive (multitrackMode && backgroundJob == nullptr
                                            && std::any_of (engine.session.getState()->markers.begin(), engine.session.getState()->markers.end(),
                                                            [] (auto& m) { return m.isRegion(); }));
                            break;
        case cmdNudgeEarlier: info.setInfo ("Nudge Earlier", "Move the selected clips, or the cursor, back to the grid point before", "Multitrack", 0);
                            info.addDefaultKeypress (',', 0); info.setActive (multitrackMode); break;
        case cmdNudgeLater: info.setInfo ("Nudge Later", "Move the selected clips, or the cursor, on to the next grid point", "Multitrack", 0);
                            info.addDefaultKeypress ('.', 0); info.setActive (multitrackMode); break;
        case cmdMoveTrackUp: info.setInfo ("Move Track Up", "Move the selected track or bus up the list", "Multitrack", 0);
                            info.addDefaultKeypress (torq::KeyPress::upKey, cmd | alt); info.setActive (multitrackMode && multitrack.getSelectedTrack() > 0); break;
        case cmdMoveTrackDown: info.setInfo ("Move Track Down", "Move the selected track or bus down the list", "Multitrack", 0);
                            info.addDefaultKeypress (torq::KeyPress::downKey, cmd | alt);
                            info.setActive (multitrackMode && multitrack.getSelectedTrack() >= 0
                                            && multitrack.getSelectedTrack() < (int) engine.session.getState()->tracks.size() - 1); break;
        case cmdBounceTrack:
        {
            info.setInfo ("Bounce Track", "Render the selected track through its effects onto a new track, and mute it", "Multitrack", 0);
            const auto state = engine.session.getState();
            const auto index = multitrack.getSelectedTrack();
            const auto* track = torq::isPositiveAndBelow (index, (int) state->tracks.size()) ? &state->tracks[(size_t) index] : nullptr;
            info.setActive (multitrackMode && backgroundJob == nullptr && track != nullptr
                            && ! track->isBus && ! track->isControl() && ! track->isPattern && track->hasClips());
            break;
        }
        case cmdFreezeTrack:
        {
            const auto state = engine.session.getState();
            const auto index = multitrack.getSelectedTrack();
            const auto* track = torq::isPositiveAndBelow (index, (int) state->tracks.size()) ? &state->tracks[(size_t) index] : nullptr;
            const auto frozen = track != nullptr && track->isFrozen();
            info.setInfo (frozen ? "Unfreeze Track" : "Freeze Track",
                          "Render the selected track through its effects to a file it plays instead, freeing the CPU; or play its clips live again", "Multitrack", 0);
            info.setTicked (frozen);
            info.setActive (multitrackMode && backgroundJob == nullptr && track != nullptr
                            && ! track->isBus && ! track->isControl() && ! track->isPattern && (frozen || track->hasClips()));
            break;
        }
        case cmdDuplicateClip: info.setInfo ("Duplicate Clip", "Place a copy of the selected clip (or note clip) right after it", "Multitrack", 0);
                            info.addDefaultKeypress ('d', cmd); info.setActive (multitrackMode && multitrack.hasSelectedClip()); break;
        case cmdSurroundMaster: info.setInfo ("5.1 Master", "Mix the session to 5.1 (L R C LFE Ls Rs) instead of stereo, placing each track "
                                                    "and bus with the surround pad on its mixer strip", "Multitrack", 0);
                                info.setTicked (! engine.session.getState()->spatial && engine.session.getState()->masterChannels() == 6); info.setActive (multitrackMode && ! isRecording()); break;
        case cmdSevenOneMaster: info.setInfo ("7.1 Master", "Mix the session to 7.1 (L R C LFE Lrs Rrs Lss Rss) instead of stereo, placing each track "
                                                    "and bus with the surround pad on its mixer strip", "Multitrack", 0);
                                info.setTicked (! engine.session.getState()->spatial && engine.session.getState()->masterChannels() == 8); info.setActive (multitrackMode && ! isRecording()); break;
        case cmdSpatialMaster: info.setInfo ("3D Spatial / ADM Master (7.1.2 + Objects)", "Mix the session in 3D object-based spatial mode (7.1.2 Bed + up to 118 dynamic objects) with clean-room headphone or multichannel monitoring and ADM BWF export", "Multitrack", 0);
                                info.setTicked (engine.session.getState()->spatial); info.setActive (multitrackMode && ! isRecording()); break;
        case cmdReverseSpatialOrbit: info.setInfo ("Reverse Left/Right 3D Room Rotation", "Reverse the horizontal mouse drag direction when rotating the 3D Spatial Room view", "Multitrack", 0);
                                info.setTicked (appProperties.getUserSettings()->getBoolValue ("reverseSpatialOrbit", false)); break;
        case cmdExportAdmBwf: info.setInfo ("Export ADM BWF (Dolby Atmos Profile v1.1)...", "Export a 24-bit ADM BWF (.wav) master following the published Dolby Atmos Master ADM Profile v1.1 (BS.2076-0, RF64 >= 4 GiB; independent clean-room writer; not affiliated with or certified by Dolby; no proprietary <dbmd> chunk)", "Multitrack", 0);
                                info.setActive (multitrackMode && backgroundJob == nullptr && (engine.session.getState()->getLength() > 0 || ! multitrack.getTimeSelection().isEmpty())); break;
        case cmdExportAdmBwfItu: info.setInfo ("Export ADM BWF (ITU-R BS.2076-3 / BW64)...", "Export a 24-bit open-standard ITU-R BS.2076-3 / BS.2094-2 ADM BWF (.wav) master with BW64 >= 4 GiB and loudnessMetadata", "Multitrack", 0);
                                info.setActive (multitrackMode && backgroundJob == nullptr && (engine.session.getState()->getLength() > 0 || ! multitrack.getTimeSelection().isEmpty())); break;
        case cmdImportAdmBwf: info.setInfo ("Import ADM BWF (.wav / .bw64)...", "Import an ITU-R BS.2076 / BS.2088 ADM BWF master (.wav or .bw64) into a 3D Spatial session with bed, objects, and 3D automation envelopes", "Multitrack", 0);
                                info.setActive (backgroundJob == nullptr && ! isRecording()); break;
        case cmdBarsAndBeats: info.setInfo ("Bars and Beats", "Count the ruler in bars and beats of the tempo, and snap to its beats", "Multitrack", 0);
                            info.addDefaultKeypress ('b', 0); info.setTicked (multitrack.isShowingBars()); info.setActive (multitrackMode); break;
        case cmdTimeWithBars: info.setInfo ("Time with Bars", "With the ruler counting bars and beats, show the time as well, in a row under them", "Multitrack", 0);
                            info.setTicked (multitrack.isShowingTimeWithBars()); info.setActive (multitrackMode && multitrack.isShowingBars()); break;
        case cmdTransposeNotes: info.setInfo ("Transpose Notes...", "Move the notes of the selected note clips up or down by semitones", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.getSelectedNoteClips().empty() && ! isRecording()); break;
        case cmdNoteVelocity: info.setInfo ("Note Velocity...", "Set the velocity of the selected note clips' notes, or scale it", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.getSelectedNoteClips().empty() && ! isRecording()); break;
        case cmdQuantizeNotes: info.setInfo ("Quantize Notes...", "Move the selected note clips' notes to the nearest line of a grid of the beat", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.getSelectedNoteClips().empty() && ! isRecording()); break;
        case cmdMusicalTimebase:
        {
            info.setInfo ("Musical Timebase", "Keep the selected track's clips on their bars and beats when the tempo changes, a note clip's notes scaled with them, or (off) at their times", "Multitrack", 0);
            const auto state = engine.session.getState();
            const auto index = multitrack.getSelectedTrack();
            const auto* t = multitrackMode && torq::isPositiveAndBelow (index, (int) state->tracks.size()) ? &state->tracks[(size_t) index] : nullptr;
            info.setTicked (t != nullptr && t->musical);
            info.setActive (t != nullptr && ! t->isBus && ! t->isControl() && ! t->isPattern && ! isRecording());
            break;
        }
        case cmdTempoChange: info.setInfo ("Tempo Change at Cursor...", "Change the tempo or beats in a bar from the bar the cursor is in, or remove a change there", "Multitrack", 0);
                            info.setActive (multitrackMode && ! isRecording()); break;
        case cmdTempo:      info.setInfo ("Tempo...", "The session's tempo and beats in a bar", "Multitrack", 0);
                            info.setActive (multitrackMode && ! isRecording()); break;
        case cmdTapTempo:   info.setInfo ("Tap Tempo", "Tap in time to set the session's tempo from the taps' spacing", "Multitrack", 0);
                            info.addDefaultKeypress ('t', 0); info.setActive (multitrackMode && ! isRecording()); break;
        case cmdInputMonitoring: info.setInfo ("Input Monitoring", "Hear each armed track's input through its effects, volume and pan", "Multitrack", 0);
                            info.addDefaultKeypress ('i', 0); info.setTicked (inputMonitoring); info.setActive (multitrackMode); break;
        case cmdLoopRecording: info.setInfo ("Loop Recording", "Record over the time range again and again, keeping each pass as a take", "Multitrack", 0);
                            info.addDefaultKeypress ('l', 0); info.setTicked (loopRecording);
                            info.setActive (multitrackMode && ! isRecording()); break;
        case cmdWriteAutomation: info.setInfo ("Write Automation", "Every track and bus to Touch (or those that write back to Read): while playing, moving a volume or pan writes its envelope", "Multitrack", 0);
                            info.addDefaultKeypress ('w', 0); info.setTicked (multitrack.isWritingAutomation()); info.setActive (multitrackMode); break;
        case cmdAllAutomationOff: case cmdAllAutomationRead: case cmdAllAutomationTouch: case cmdAllAutomationLatch: case cmdAllAutomationWrite:
        {
            const auto mode = (AutomationMode) ((int) AutomationMode::off + (id - cmdAllAutomationOff));
            const torq::String descriptions[] { "ignore their envelopes", "play their envelopes", "write while a control is held",
                                                "write from when a control is moved until playback stops", "write their volume and pan from play to stop" };
            info.setInfo ("All Tracks to " + automationModeName (mode), "Set every track and bus to " + automationModeName (mode) + ": "
                              + descriptions[(int) mode], "Multitrack", 0);
            const auto state = engine.session.getState();
            info.setTicked (std::all_of (state->tracks.begin(), state->tracks.end(), [mode] (auto& t) { return t.isFolder || t.automationMode == mode; })
                            && std::any_of (state->tracks.begin(), state->tracks.end(), [] (auto& t) { return ! t.isFolder; }));
            info.setActive (multitrackMode);
            break;
        }
        case cmdControlSurface: info.setInfo ("Control Surface...", "Choose the MIDI ports of a Mackie Control surface: its faders, V-pots, buttons and scribble strips work the session's tracks", "Multitrack", 0);
                            info.setTicked (surface != nullptr && surface->isOpen()); break;
        case cmdLearnPlay:   info.setInfo ("MIDI Learn Play", "The next controller button moved plays", "Multitrack", 0); info.setActive (multitrackMode); break;
        case cmdLearnStop:   info.setInfo ("MIDI Learn Stop", "The next controller button moved stops", "Multitrack", 0); info.setActive (multitrackMode); break;
        case cmdLearnRecord: info.setInfo ("MIDI Learn Record", "The next controller button moved starts or stops recording", "Multitrack", 0); info.setActive (multitrackMode); break;
        case cmdForgetMidiLearn: info.setInfo ("Forget All MIDI Learn", "Unbind every learned controller in the session", "Multitrack", 0);
                            info.setActive (multitrackMode && ! engine.session.getState()->midiBindings.empty()); break;
        case cmdStoreScene: info.setInfo ("Store Mixer Scene", "Keep the mix as it is now (every volume, pan, mute, solo, polarity and send) as a scene to recall later", "Multitrack", 0);
                            info.setActive (multitrackMode && ! engine.session.getState()->tracks.empty()); break;
        case cmdSaveChannelStrip:
        case cmdApplyChannelStrip:
        {
            const auto* t = engine.session.getState()->findTrack (multitrack.getSelectedTrackId());

            if (info.commandID == cmdSaveChannelStrip)
                info.setInfo ("Save Channel Strip...", "Save the selected track's effects, sends, volume, pan and output as a preset to apply to any track", "Multitrack", 0);
            else
                info.setInfo ("Apply Channel Strip...", "Give the selected track a saved channel strip's effects, sends, volume, pan and output", "Multitrack", 0);

            info.setActive (multitrackMode && t != nullptr && ! t->isFolder);
            break;
        }
        case cmdAddVca:     info.setInfo ("Add VCA Fader", "Add a VCA fader, with the selected track joining it: its volume is added to each member's, and its mute and solo act on them", "Multitrack", 0);
                            info.setActive (multitrackMode); break;
        case cmdCrossfade:  info.setInfo ("Crossfade Overlaps", "Crossfade a clip moved or trimmed over part of another", "Multitrack", 0);
                            info.addDefaultKeypress ('x', 0); info.setTicked (multitrack.isCrossfading()); info.setActive (multitrackMode); break;
        case cmdCrossfadeSelected: info.setInfo ("Crossfade Selected Clips", "Crossfade the selected clips that touch or overlap on a track: overlapping clips over their whole overlap, touching ones over 10 ms", "Multitrack", 0);
                            info.addDefaultKeypress ('x', torq::ModifierKeys::shiftModifier);
                            info.setActive (multitrackMode && multitrack.getSelectedClips().size() >= 2); break;
        case cmdEditCrossfade: info.setInfo ("Edit Crossfade...", "Open the crossfades between the selected clips (or in the time selection) in the crossfade editor", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.selectedCrossfades().empty()); break;
        case cmdLayerClips: info.setInfo ("Layer Overlapping Clips", "Where clips overlap on a track, hear the one on top rather than both (crossfades still sound both)", "Multitrack", 0);
                            info.setTicked (multitrack.isLayeringClips()); info.setActive (multitrackMode && ! isRecording()); break;
        case cmdClipToFront: info.setInfo ("Bring Clip to Front", "Put the selected clips on top of the clips they overlap", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.hasSelectedClip()); break;
        case cmdClipToBack: info.setInfo ("Send Clip to Back", "Put the selected clips under the clips they overlap", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.hasSelectedClip()); break;
        case cmdRippleOff:  info.setInfo ("No Ripple", "Deleting or cutting clips leaves the time they played over empty", "Multitrack", 0);
                            info.setTicked (multitrack.getRipple() == SessionEdits::Ripple::off); info.setActive (multitrackMode); break;
        case cmdRippleTrack: info.setInfo ("Ripple Track", "Deleting or cutting clips moves the later clips on their tracks back to close the gap", "Multitrack", 0);
                            info.setTicked (multitrack.getRipple() == SessionEdits::Ripple::track); info.setActive (multitrackMode); break;
        case cmdRippleAll:  info.setInfo ("Ripple All Tracks", "Deleting or cutting clips takes the time they leave empty out of every track, markers and all", "Multitrack", 0);
                            info.setTicked (multitrack.getRipple() == SessionEdits::Ripple::allTracks); info.setActive (multitrackMode); break;
        case cmdMixDown:    info.setInfo ("Mix Down...", "Mix the session, or its time range, to an audio file", "Multitrack", 0);
                            info.addDefaultKeypress ('e', cmd | shift);
                            info.setActive (multitrackMode && backgroundJob == nullptr
                                            && (engine.session.getState()->getLength() > 0 || ! multitrack.getTimeSelection().isEmpty()));
                            break;
        case cmdTakeOutOfFolder:
        {
            info.setInfo ("Take Out of Folder", "Take the selected track or bus out of its folder (or drag its header onto its folder's)", "Multitrack", 0);
            const auto t = multitrack.getSelectedTrack();
            const auto& tracks = engine.session.getState()->tracks;
            info.setActive (multitrackMode && torq::isPositiveAndBelow (t, (int) tracks.size()) && tracks[(size_t) t].folderId != 0);
            break;
        }
        case cmdDeleteTrack: info.setInfo ("Delete Track", "Delete the selected track, bus or folder (a folder's tracks stay, out of it)", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.getSelectedTrack() >= 0); break;
        case cmdSelectTrackClips: info.setInfo ("Select Clips on Track", "Select every clip on the selected track", "Edit", 0);
                            info.setActive (multitrackMode && multitrack.getSelectedTrack() >= 0); break;
        case cmdSelectClipsAfter: info.setInfo ("Select Clips After Cursor", "Select every clip that starts at or after the cursor", "Edit", 0);
                            info.setActive (multitrackMode); break;
        case cmdNextClip:   info.setInfo ("Select Next Clip", "Select the next clip along the selected clip's track", "Edit", 0);
                            info.addDefaultKeypress (torq::KeyPress::tabKey, 0); info.setActive (multitrackMode); break;
        case cmdPreviousClip: info.setInfo ("Select Previous Clip", "Select the clip before along the selected clip's track", "Edit", 0);
                            info.addDefaultKeypress (torq::KeyPress::tabKey, shift); info.setActive (multitrackMode); break;
        case cmdSelectClipsInRegion: info.setInfo ("Select Clips in Region", "Select the region at the cursor and every clip that plays part of it", "Edit", 0);
                            info.setActive (multitrackMode && std::any_of (engine.session.getState()->markers.begin(), engine.session.getState()->markers.end(),
                                                                           [] (const Marker& m) { return m.isRegion(); })); break;
        case cmdSelectClipsInRange: info.setInfo ("Select Clips in Time Range", "Select every clip that plays part of the time range", "Edit", 0);
                            info.setActive (multitrackMode && ! multitrack.getTimeSelection().isEmpty()); break;
        case cmdMoveClipsToCursor: info.setInfo ("Move Clips to Cursor", "Move the selected clips together so the earliest starts at the cursor", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.hasSelectedClip()); break;
        case cmdTrimStartToCursor: info.setInfo ("Trim Start to Cursor", "Make the selected clips the cursor is in start at the cursor", "Multitrack", 0);
                            info.addDefaultKeypress ('[', alt); info.setActive (multitrackMode && ! multitrack.getSelectedClips().empty()); break;
        case cmdTrimEndToCursor: info.setInfo ("Trim End to Cursor", "Make the selected clips the cursor is in end at the cursor", "Multitrack", 0);
                            info.addDefaultKeypress (']', alt); info.setActive (multitrackMode && ! multitrack.getSelectedClips().empty()); break;
        case cmdZeroCrossings: info.setInfo ("Cut at Zero Crossings", "Move splits and dragged clip edges to the nearest zero crossing, up to 5 ms away", "Multitrack", 0);
                            info.setTicked (multitrack.isFindingZeroCrossings()); info.setActive (multitrackMode); break;
        case cmdStretchClip: info.setInfo ("Stretch Clip...", "Make the selected clip longer or shorter without changing its pitch", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.getSelectedClip() != 0 && backgroundJob == nullptr); break;
        case cmdSaveCopyWithAudio: info.setInfo ("Save a Copy with Audio...", "Save a copy of the session with every audio file it uses in a folder beside it", "File", 0);
                            info.setActive (multitrackMode); break;
        case cmdSaveTrackTemplate:
        {
            info.setInfo ("Save Track as Template...", "Save the selected track's settings, sends, effects and automation to start new tracks from", "Multitrack", 0);
            const auto state = engine.session.getState();
            const auto index = multitrack.getSelectedTrack();
            const auto* t = torq::isPositiveAndBelow (index, (int) state->tracks.size()) ? &state->tracks[(size_t) index] : nullptr;
            info.setActive (multitrackMode && t != nullptr && ! t->isControl() && ! t->isPattern);
            break;
        }
        case cmdLoopToSelection: info.setInfo ("Loop to Selection", "Make the session's loop the time range, or the selected clips' span: the band along the top of the ruler that Loop Playback goes round", "Transport", 0);
                            info.addDefaultKeypress ('p', alt);
                            info.setActive (multitrackMode && (! multitrack.getTimeSelection().isEmpty() || ! multitrack.getSelectedClips().empty()
                                                               || ! multitrack.getSelectedNoteClips().empty())); break;
        case cmdSilenceInstruments: info.setInfo ("Silence All Instruments (Panic)", "Stop every note an instrument or a plug-in is still sounding: each gets its notes' offs, All Notes Off and All Sound Off, and the audition stops", "Transport", 0);
                            info.addDefaultKeypress ('.', cmd | shift); break;
        case cmdClearLoop: info.setInfo ("Clear Loop", "Remove the session's loop, so Loop Playback goes round the selection or the whole session", "Transport", 0);
                            info.setActive (multitrackMode && ! engine.session.getState()->loop.isEmpty()); break;
        case cmdSaveInstrumentPreset: info.setInfo ("Save Instrument Preset...", "Save the selected track's instrument as it sounds now (a drum kit, say), to choose again by name, and for Ask Torq", "Multitrack", 0);
                            info.setActive (multitrackMode && selectedInstrument() != nullptr); break;
        case cmdAddFromTemplate: info.setInfo ("Add Track from Template...", "Add a track or bus made from a saved template", "Multitrack", 0);
                            info.setActive (multitrackMode && ! isRecording()); break;
        case cmdSessionNotes: info.setInfo ("Session Notes", "A panel of free text kept with the session: lyrics, takes, things to do", "Multitrack", 0);
                            info.setTicked (dock->isShown (Panels::notes)); break;
        case cmdAskTorqwave: info.setInfo (Ai::askName() + "...", "Describe an edit in words: built-in offline commands run with no server, or connect a local LLM in Settings > AI for open-ended requests", "Edit", 0);
                            info.setActive (hasAudio || multitrackMode); break;
        case cmdUndoHistory: info.setInfo ("Undo History", "A panel listing the undo steps of the file or the session showing; click one to go back or forward to it", "Edit", 0);
                            info.setTicked (dock->isShown (Panels::history)); break;
        case cmdShiftPitch: info.setInfo ("Shift Clip Pitch...", "Raise or lower the selected clip's pitch without changing its length", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.getSelectedClip() != 0 && backgroundJob == nullptr); break;
        case cmdClearRange: info.setInfo ("Clear Range", "Clear the time range on every track, leaving the time empty", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.getTimeSelection().isEmpty()); break;
        case cmdDeleteTime: info.setInfo ("Delete Time", "Take the time range out of the session, moving what is after it back", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.getTimeSelection().isEmpty()); break;
        case cmdInsertTime: info.setInfo ("Insert Time", "Put as much empty time as the range is long in at its start, moving what is after it on", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.getTimeSelection().isEmpty()); break;
        case cmdMarkerList: info.setInfo ("Marker List", "A panel listing the session's markers and regions", "Multitrack", 0);
                            info.setTicked (dock->isShown (Panels::markers)); break;
        case cmdImportMarkers: info.setInfo ("Import Markers from CSV...", "Add the markers and regions from a CSV file written by Export Markers", "File", 0);
                            info.setActive (multitrackMode || hasAudio); break;
        case cmdExportMarkers: info.setInfo ("Export Markers as CSV...", "Write the markers and regions of the session or file to a CSV file", "File", 0);
                            info.setActive (multitrackMode ? ! engine.session.getState()->markers.empty() : ! engine.document.getMarkers().empty()); break;
        case cmdExportClips: info.setInfo ("Export Clip List as CSV...", "Write every clip in the session, with its track, times and file, to a CSV file", "File", 0);
                            info.setActive (multitrackMode && engine.session.getState()->getLength() > 0); break;
        case cmdQuantize:   info.setInfo ("Quantize Clips to Grid", "Move each selected clip so it starts on the nearest grid line", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.hasSelectedClip()); break;
        case cmdCutTime:    info.setInfo ("Cut Time", "Copy the time range from every track, then take it out of the session", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.getTimeSelection().isEmpty()); break;
        case cmdCopyTime:   info.setInfo ("Copy Time", "Copy the time range from every track: clips, envelopes and markers", "Multitrack", 0);
                            info.setActive (multitrackMode && ! multitrack.getTimeSelection().isEmpty()); break;
        case cmdDuplicateTime: info.setInfo ("Duplicate Time", "Repeat the time range right after it on every track, moving what follows on", "Multitrack", 0);
                            info.addDefaultKeypress ('d', cmd | alt); info.setActive (multitrackMode && ! multitrack.getTimeSelection().isEmpty()); break;
        case cmdPasteTime:  info.setInfo ("Paste Time", "Put the copied time in at the cursor, moving what is after it on", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.canPasteTime()); break;
        case cmdCloseGaps:  info.setInfo ("Close Gaps", "Move the selected track's clips back so each starts where the one before ends", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.getSelectedTrack() >= 0); break;
        case cmdHideTrack:  info.setInfo ("Hide Track", "Leave the selected track or bus out of the lanes; it still plays", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.getSelectedTrack() >= 0); break;
        case cmdShowAllTracks: info.setInfo ("Show All Tracks", "Show the hidden tracks in the lanes again", "View", 0);
                            info.setActive (multitrackMode && std::any_of (engine.session.getState()->tracks.begin(), engine.session.getState()->tracks.end(),
                                                                           [] (auto& t) { return t.hidden; })); break;
        case cmdDuplicateTrack: info.setInfo ("Duplicate Track", "Copy the selected track or bus, with its clips, effects and settings", "Multitrack", 0);
                            info.setActive (multitrackMode && multitrack.getSelectedTrack() >= 0 && ! isRecording()); break;
        case cmdSplitClip:  info.setInfo ("Split Clip", "Split the selected clips and note clips at the cursor", "Multitrack", 0);
                            info.addDefaultKeypress ('k', cmd); info.setActive (multitrackMode && multitrack.hasSelectedClip()); break;
        case cmdSplitAllTracks: info.setInfo ("Split All Tracks", "Split every clip and note clip the cursor crosses, on every track", "Multitrack", 0);
                            info.addDefaultKeypress ('k', cmd | shift); info.setActive (multitrackMode && ! isRecording()); break;
        case cmdConvertRate: info.setInfo ("Convert Sample Rate...", "Resample the whole file to another rate", "Edit", 0);
                            info.setActive (hasAudio && backgroundJob == nullptr); break;

        case cmdAddMarker:  info.setInfo (hasSelection ? "Add Region" : "Add Marker",
                                          "Mark the cursor or play position, or make a region of the selection", "Markers", 0);
                            info.addDefaultKeypress ('m', 0); info.setActive (hasAudio); break;
        case cmdPreviousMarker: info.setInfo ("Previous Marker", "Move the cursor to the previous marker", "Markers", 0);
                            info.addDefaultKeypress (torq::KeyPress::leftKey, alt); info.setActive (! doc.getMarkers().empty()); break;
        case cmdNextMarker: info.setInfo ("Next Marker", "Move the cursor to the next marker", "Markers", 0);
                            info.addDefaultKeypress (torq::KeyPress::rightKey, alt); info.setActive (! doc.getMarkers().empty()); break;
        case cmdGoToTime:   info.setInfo ("Go to Time...", "Move the cursor to a time typed in seconds, minutes and seconds, or bar and beat", "Transport", 0);
                            info.addDefaultKeypress ('j', cmd); info.setActive (multitrackMode || hasAudio); break;
        case cmdTrackAbove: info.setInfo ("Select Track Above", "Select the track above the selected one", "Multitrack", 0);
                            info.addDefaultKeypress (torq::KeyPress::upKey, 0); info.setActive (multitrackMode); break;
        case cmdTrackBelow: info.setInfo ("Select Track Below", "Select the track below the selected one", "Multitrack", 0);
                            info.addDefaultKeypress (torq::KeyPress::downKey, 0); info.setActive (multitrackMode); break;
        case cmdUnsoloAll:  info.setInfo ("Unsolo All", "Clear the solo of every track, bus, folder, and pattern track", "Multitrack", 0);
                            info.setActive (multitrackMode && (engine.session.getState()->anySolo() || engine.session.getState()->anyPatternSolo())); break;
        case cmdUnmuteAll:  info.setInfo ("Unmute All", "Clear the mute of every track, bus and folder", "Multitrack", 0);
                            info.setActive (multitrackMode && [state = engine.session.getState()]
                                            { return std::any_of (state->tracks.begin(), state->tracks.end(), [] (auto& t) { return t.mute; }); }()); break;
        case cmdRegionFromClips: info.setInfo ("Add Region from Clips", "Add a region from the start of the selected clips to their end", "Markers", 0);
                            info.setActive (multitrackMode && ! multitrack.getSelectedClips().empty()); break;
        case cmdSelectBetweenMarkers: info.setInfo ("Select Between Markers", "Select from the marker at or before the cursor to the next one", "Markers", 0);
                            info.setActive (! doc.getMarkers().empty()); break;
        case cmdMarkersAtIntervals: info.setInfo ("Add Markers at Intervals...", "Put a marker every so many seconds through the selection, or all of it", "Markers", 0);
                            info.setActive (hasAudio); break;
        case cmdRegionsFromMarkers: info.setInfo ("Regions from Markers", "Turn each marker into a region running to the next marker, or the end", "Markers", 0);
                            info.setActive (std::any_of (doc.getMarkers().begin(), doc.getMarkers().end(), [] (const Marker& m) { return ! m.isRegion(); })); break;
        case cmdRenameMarkers: info.setInfo ("Rename Markers in Sequence...", "Name every marker and region in time order from a typed name and a number", "Markers", 0);
                            info.setActive (! doc.getMarkers().empty()); break;
        case cmdSelectRegion: info.setInfo ("Select Region at Cursor", "Select the region the cursor is in, the shortest where regions overlap", "Markers", 0);
                            info.setActive (std::any_of (doc.getMarkers().begin(), doc.getMarkers().end(), [] (const Marker& m) { return m.isRegion(); })); break;
        case cmdDeleteAllMarkers: info.setInfo ("Delete All Markers", "Remove every marker and region", "Markers", 0);
                            info.setActive (! doc.getMarkers().empty()); break;
        case cmdMarkersToZero: info.setInfo ("Markers to Zero Crossings", "Move every marker and region end to the nearest zero crossing, up to 5 ms away", "Markers", 0);
                            info.setActive (hasAudio && ! doc.getMarkers().empty()); break;
        case cmdMoveMarkersInSelection: info.setInfo ("Move Markers in Selection...", "Move the markers and regions that start inside the selection by a typed time", "Markers", 0);
                            info.setActive (std::any_of (doc.getMarkers().begin(), doc.getMarkers().end(),
                                                         [sel = waveform.getSelection()] (const Marker& m) { return sel.contains (m.start); })); break;
        case cmdDeleteMarkersInSelection: info.setInfo ("Delete Markers in Selection", "Remove the markers and regions that start inside the selection", "Markers", 0);
                            info.setActive (std::any_of (doc.getMarkers().begin(), doc.getMarkers().end(),
                                                         [sel = waveform.getSelection()] (const Marker& m) { return sel.contains (m.start); })); break;

        case cmdZoomIn:     info.setInfo ("Zoom In", "Zoom in", "View", 0); info.addDefaultKeypress ('=', cmd); info.setActive (hasAudio); break;
        case cmdZoomOut:    info.setInfo ("Zoom Out", "Zoom out", "View", 0); info.addDefaultKeypress ('-', cmd); info.setActive (hasAudio); break;
        case cmdZoomFit:    info.setInfo ("Zoom to Fit", "Show the whole file", "View", 0); info.addDefaultKeypress ('0', cmd); info.setActive (hasAudio); break;
        case cmdZoomSelection: info.setInfo ("Zoom to Selection", "Fill the view with the selection", "View", 0);
                            info.addDefaultKeypress ('e', cmd); info.setActive (hasSelection); break;

        case cmdPlugins:    info.setInfo ("Plug-ins...", "Scan and manage plug-ins", "Window", 0); break;
        case cmdKeyShortcuts: info.setInfo ("Keyboard Shortcuts...", "See and change the keys for every command", "Window", 0); break;
        case cmdAudioSettings: info.setInfo ("Audio Interface...", "Choose the audio interface (the Audio page of Settings)", "Window", 0); break;
        case cmdSettings:   info.setInfo ("Settings...", "Every setting of the app in one place: look, editing, playback, multitrack, recording, audio, plug-ins and keys", "File", 0);
                            info.addDefaultKeypress (',', cmd); break;
        case cmdSaveRack:   info.setInfo ("Save Rack...", "Save the effects rack", "Window", 0); break;
        case cmdLoadRack:   info.setInfo ("Load Rack...", "Load an effects rack", "Window", 0); break;
        default: break;
    }

    if (multitrackMode)
    {
        const auto& session = engine.session;
        const auto hasClips = session.getState()->getLength() > 0;

        switch (id)
        {
            case cmdSave:   info.shortName = "Save Session"; info.setActive (session.isDirty() || session.getFile() == torq::File()); break;
            case cmdSaveAs: info.shortName = "Save Session As..."; info.setActive (true); break;
            case cmdUndo:   info.shortName = session.canUndo() ? "Undo " + session.getUndoDescription() : torq::String ("Undo");
                            info.setActive (session.canUndo()); break;
            case cmdRedo:   info.shortName = session.canRedo() ? "Redo " + session.getRedoDescription() : torq::String ("Redo");
                            info.setActive (session.canRedo()); break;
            case cmdDelete: info.shortName = multitrack.hasSelectedPoints() ? (multitrack.getNumSelectedPoints() > 1 ? "Delete Points" : "Delete Point")
                                           : multitrack.hasRangeForEdits() ? torq::String ("Delete Range") : torq::String ("Delete Clip");
                            info.setActive (multitrack.hasSelectedClip() || multitrack.hasSelectedPoints() || multitrack.hasRangeForEdits()); break;
            case cmdSelectAll: info.shortName = "Select All Clips"; info.setActive (hasClips); break;
            case cmdZoomSelection: info.shortName = "Zoom to Time Range"; info.setActive (! multitrack.getTimeSelection().isEmpty()); break;
            case cmdCut:    info.shortName = multitrack.hasRangeForEdits() ? "Cut Range" : "Cut Clip";
                            info.setActive (multitrack.hasSelectedClip() || multitrack.hasRangeForEdits()); break;
            case cmdCopy:   info.shortName = multitrack.hasRangeForEdits() ? "Copy Range" : "Copy Clip";
                            info.setActive (multitrack.hasSelectedClip() || multitrack.hasRangeForEdits()); break;
            case cmdPaste:  info.shortName = "Paste Clip"; info.setActive (multitrack.canPaste()); break;
            case cmdPlayPause: case cmdGoToStart: case cmdGoToEnd: case cmdZoomIn: case cmdZoomOut: case cmdZoomFit:
                            info.setActive (hasClips); break;
            case cmdShowWaveform: case cmdShowSpectrogram: case cmdShowBoth:
                            info.setTicked (false); break;
            case cmdGain:   info.shortName = "Clip Gain..."; info.description = "Set the selected clip's gain";
                            info.setActive (multitrack.getSelectedClip() != 0); break;
            case cmdNormalize: info.shortName = "Normalize Clip..."; info.description = "Set the selected clip's gain from its peak level";
                            info.setActive (multitrack.getSelectedClip() != 0); break;
            case cmdAddMarker: info.shortName = multitrack.getTimeSelection().isEmpty() ? "Add Marker" : "Add Region";
                            info.setActive (true); break;
            case cmdPreviousMarker: case cmdNextMarker: case cmdSelectBetweenMarkers: case cmdDeleteAllMarkers:
                            info.setActive (! session.getState()->markers.empty()); break;
            case cmdMarkersAtIntervals: info.setActive (hasClips); break;
            case cmdRegionsFromMarkers: info.setActive (std::any_of (session.getState()->markers.begin(), session.getState()->markers.end(),
                                                                     [] (const Marker& m) { return ! m.isRegion(); })); break;
            case cmdRenameMarkers: info.setActive (! session.getState()->markers.empty()); break;
            case cmdDeleteMarkersInSelection: case cmdMoveMarkersInSelection:
                            info.setActive (std::any_of (session.getState()->markers.begin(), session.getState()->markers.end(),
                                                         [sel = multitrack.getTimeSelection()] (const Marker& m) { return sel.contains (m.start); })); break;
            case cmdFitRegions: info.shortName = "Fit Regions to Clips"; info.description = "Shrink every region to the clips inside it";
                            info.setActive (std::any_of (session.getState()->markers.begin(), session.getState()->markers.end(),
                                                         [] (const Marker& m) { return m.isRegion(); })); break;
            case cmdSelectRegion: info.setActive (std::any_of (session.getState()->markers.begin(), session.getState()->markers.end(),
                                                               [] (const Marker& m) { return m.isRegion(); })); break;
            case cmdAttachVideo: info.description = "Choose the video this session goes with, to watch in the Video panel and to put the mix into";
                                 info.setActive (true); break;
            case cmdSaveIntoVideo: info.shortName = "Save Mix into Video...";
                                   info.description = "Write a copy of the session's video with the mix from the video's start in place of its sound, the picture copied as it is (needs ffmpeg)";
                                   info.setActive (session.getState()->video.existsAsFile() && backgroundJob == nullptr && Ffmpeg::find() != torq::File()); break;
            case cmdVideoStart: info.setActive (session.getState()->video != torq::File()); break;
            case cmdDetachVideo: info.setActive (session.getState()->video != torq::File()); break;
            default:        if (isEditorOnly (id)) info.setActive (false); break;
        }
    }

    // While recording, the document must stay as it is so the take lands where it was started.
    if (isRecording() && id != cmdRecord && id != cmdPlayPause && id != cmdAddMarker && id != cmdMarkHit)
        info.setActive (false);
}

bool MainComponent::perform (const InvocationInfo& info)
{
    // The last command from the Effects menu, for Repeat.
    if (info.commandID != cmdRepeatLast && ! multitrackMode)
    {
        torq::ApplicationCommandInfo described (info.commandID);
        describeCommand (info.commandID, described);

        if (described.categoryName == "Effects")
            lastRepeatable = info.commandID;
    }

    // What mixes the session to a file waits for clips still being stretched to the tempo, and
    // then for clips' effects still being rendered (a new stretch renders them again), then goes ahead.
    if (multitrackMode && (info.commandID == cmdMixDown || info.commandID == cmdBounceTrack || info.commandID == cmdFreezeTrack || info.commandID == cmdExportStems
                           || info.commandID == cmdExportFolderStems || info.commandID == cmdExportRegions))
    {
        const auto again = [safe = torq::Component::SafePointer<MainComponent> (this), id = info.commandID]
        {
            if (safe != nullptr)
                safe->commands.invokeDirectly (id, false);
        };

        if (tempoRenderer != nullptr && ! tempoRenderer->isUpToDate())
        {
            showNote ("Following the Tempo", "Clips are being stretched to the tempo. This goes ahead as soon as they are done.");
            tempoRenderer->whenDone (again);
            return true;
        }

        if (clipEffectsRenderer != nullptr && ! clipEffectsRenderer->isUpToDate())
        {
            showNote ("Clip Effects", "Clips' effects are being rendered. This goes ahead as soon as they are done.");
            clipEffectsRenderer->whenDone (again);
            return true;
        }
    }

    switch (info.commandID)
    {
        case cmdOpen:       chooseFile(); break;
        case cmdSave:       if (multitrackMode) saveSession(); else save(); break;
        case cmdSaveAs:     if (multitrackMode) saveSessionAs(); else saveAs(); break;
        case cmdUndo:       if (multitrackMode) engine.session.undo(); else if (! waveform.undoStroke()) engine.document.undo(); break;
        case cmdRedo:       if (multitrackMode) engine.session.redo(); else engine.document.redo(); break;
        case cmdCut:        if (! multitrackMode) cut();
                            else if (multitrack.hasRangeForEdits()) multitrack.deleteRange (true);
                            else multitrack.cutSelectedClip();
                            break;
        case cmdCopy:       if (! multitrackMode) { copy(); break; }
                            if (multitrack.hasRangeForEdits()) multitrack.copyRange(); else multitrack.copySelectedClip();
                            commands.commandStatusChanged();
                            break;
        case cmdPaste:      if (multitrackMode) multitrack.pasteClip(); else paste (PasteMode::insert); break;
        case cmdPasteMix:   paste (PasteMode::mix); break;
        case cmdPasteFill:  paste (PasteMode::fill); break;
        case cmdSaveSelection: saveSelectionAs(); break;
        case cmdSamplerFromSelection: samplerFromSelection(); break;
        case cmdSaveRegions: chooseFileRegionsFolder (false); break;
        case cmdSavePieces: chooseFileRegionsFolder (true); break;
        case cmdDuplicateClip: multitrack.duplicateSelectedClip(); break;
        case cmdDelete:     if (multitrackMode)
                            {
                                // Points, else a range drawn, else the clips: a range with nothing in it deletes nothing.
                                if (multitrack.hasSelectedPoints()) multitrack.deleteSelectedPoints();
                                else if (multitrack.hasRangeForEdits()) multitrack.deleteRange (false);
                                else multitrack.deleteSelectedClip();
                            }
                            else deleteSelection();
                            break;   // a spectral selection: its frequencies
        case cmdSelectAll:  if (multitrackMode) multitrack.selectAllClips(); else waveform.selectAll(); break;
        case cmdCrop:       cropToSelection(); break;
        case cmdGain:       applyGain(); break;
        case cmdNormalize:  applyNormalize(); break;
        case cmdFadeIn:     applyFade (false); break;
        case cmdFadeOut:    applyFade (true); break;
        case cmdFadeEdges:  showFadeEdges (false); break;
        case cmdGainRamp:   showGainRamp(); break;
        case cmdTremolo:    showTremolo(); break;
        case cmdEcho:       showEcho(); break;
        case cmdEqBand:     showEqBand(); break;
        case cmdParametricEq: toggleParametricEq(); break;
        case cmdCompressor: showCompressor(); break;
        case cmdLimiter:    showLimiter(); break;
        case cmdMultiband:  showMultiband(); break;
        case cmdDeEsser:    showDeEsser(); break;
        case cmdDynamicEq:  showDynamicEq(); break;
        case cmdMultibandWidth: showMultibandWidth(); break;
        case cmdExciter:    showExciter(); break;
        case cmdMaximizer:  showMaximizer(); break;
        case cmdTransientShaper: showTransientShaper(); break;
        case cmdDither:     showDither(); break;
        case cmdDialogueIsolation: showDialogueIsolation(); break;
        case cmdAdaptiveDenoise: showAdaptiveDenoise(); break;
        case cmdMouthDeClick: showMouthDeClick (false); break;
        case cmdDeCrackle:  showMouthDeClick (true); break;
        case cmdDePlosive:  showDePlosive(); break;
        case cmdBreathControl: showBreathControl(); break;
        case cmdSpill:      showSpill(); break;
        case cmdWowFlutter: showWowFlutter(); break;
        case cmdSpectralRecovery: showSpectralRecovery(); break;
        case cmdRebalance:  showRebalance(); break;
        case cmdCaptureAmbience: captureAmbience(); break;
        case cmdDialogueContour: showDialogueContour(); break;
        case cmdAzimuth:    showAzimuth(); break;
        case cmdCodecPreview: showCodecPreview(); break;
        case cmdAmbienceMatch: showAmbienceMatch(); break;
        case cmdCaptureMatchReference: captureMatchReference(); break;
        case cmdCaptureMatchReferenceFromFile: captureMatchReferenceFromFile(); break;
        case cmdMatchEq:    showMatchEq(); break;
        case cmdChorus:     showSweptDelay (false); break;
        case cmdFlanger:    showSweptDelay (true); break;
        case cmdPhaser:     showPhaser(); break;
        case cmdReverb:     showReverb(); break;
        case cmdConvolutionReverb: showConvolutionReverb(); break;
        case cmdGraphicEq10: showGraphicEq (10); break;
        case cmdGraphicEq31: showGraphicEq (31); break;
        case cmdAbout: showAbout(); break;
        case cmdUserGuide: showGuide ("docs/guide/README.md"); break;
        case cmdShortcutList: showGuide ("docs/SHORTCUTS.md"); break;
        case cmdFadeRegions: showFadeEdges (true); break;
        case cmdNormalizeRegions:
            askForDecibels ("Normalize Each Region", "Peak level (dBFS)", -0.1f, -48.0, 0.0, "torqwave:normalize-regions", [this] (float db)
            {
                auto skipped = 0;

                if (auto next = AudioEdits::normalizeRegions (*engine.document.getSnapshot(), engine.document.getMarkers(), torq::jmin (db, 0.0f), skipped))
                    applyEdit (std::move (next), "Normalize Each Region", waveform.getSelection());

                if (skipped > 0)
                    showError ("Normalize Each Region", torq::String (skipped) + (skipped == 1 ? " region was" : " regions were")
                                                            + " left as they were: silent, or overlapping a region before.");
            },
            [markers = engine.document.getMarkers()] (float db)
            {
                // Every region of the file, heard over the selection (or the whole file).
                return std::optional<EffectPreview::Request> ({ "normalizeRegions " + torq::String (db, 3),
                    [markers, db] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double, const std::function<bool (float)>&)
                    {
                        auto skipped = 0;
                        return EffectPreview::Rendered { AudioEdits::normalizeRegions (*audio, markers, torq::jmin (db, 0.0f), skipped), start, end, {} };
                    }, true });
            });
            break;
        case cmdSilenceOutside: applySimpleEffect ("Silence Outside Selection", &AudioEdits::silenceOutside, true); break;
        case cmdPanRamp:    showPanRamp(); break;
        case cmdStereoWidth: showStereoWidth(); break;
        case cmdCropMargins: showCropMargins(); break;
        case cmdSilence:    applySimpleEffect ("Silence", &AudioEdits::silence, true); break;
        case cmdInvert:     runStep ({ "invert", {}, nullptr }); break;
        case cmdReverse:    runStep ({ "reverse", {}, nullptr }); break;
        case cmdStretch:    askToStretch(); break;
        case cmdPitch:      askToShiftPitch(); break;
        case cmdExtremeStretch: askToExtremeStretch(); break;
        case cmdReverseRegions:
        {
            auto skipped = 0;

            if (auto next = AudioEdits::reverseRegions (*engine.document.getSnapshot(), engine.document.getMarkers(), skipped))
                applyEdit (std::move (next), "Reverse Each Region", waveform.getSelection());

            if (skipped > 0)
                showError ("Reverse Each Region", torq::String (skipped) + (skipped == 1 ? " region was" : " regions were")
                                                      + " left as they were: one frame long, or overlapping a region before.");
            break;
        }
        case cmdRemoveDc:   runStep ({ "removeDc", {}, nullptr }); break;
        case cmdBalance:    showBalance(); break;
        case cmdSilenceLeft: applySimpleEffect ("Silence Left Channel", [] (const AudioSnapshot& s, torq::int64 a, torq::int64 b)
                                                   { return AudioEdits::silenceChannel (s, a, b, 0); }, true); break;
        case cmdSilenceRight: applySimpleEffect ("Silence Right Channel", [] (const AudioSnapshot& s, torq::int64 a, torq::int64 b)
                                                    { return AudioEdits::silenceChannel (s, a, b, 1); }, true); break;
        case cmdLeftToRight: runStep ({ "leftToRight", {}, nullptr }); break;
        case cmdRightToLeft: runStep ({ "rightToLeft", {}, nullptr }); break;
        case cmdInvertLeft: runStep ({ "invertLeft", {}, nullptr }); break;
        case cmdInvertRight: runStep ({ "invertRight", {}, nullptr }); break;
        case cmdSwapChannels: runStep ({ "swapChannels", {}, nullptr }); break;
        case cmdInsertSilence: showInsertSilence(); break;
        case cmdGenerateTone: showGenerateTone(); break;
        case cmdGenerateNoise: showGenerateNoise(); break;
        case cmdGenerateTones: showGenerateTones(); break;
        case cmdGenerateInstrument: showGenerateInstrument(); break;
        case cmdSelectAudible: selectAudibleSpan(); break;
        case cmdFindClipping: findNextClipping(); break;
        case cmdMarkClipping: addMarkersAtClipping(); break;
        case cmdRegionsOverSounds: askForSilence ("Add Regions over Sounds", [this] (torq::int64 frames) { addRegionsOverSounds (frames); }); break;
        case cmdNextSound:  selectNextSound(); break;
        case cmdPreviousSound: selectPreviousSound(); break;
        case cmdFindSilence: askForSilence ("Find Next Silence", [this] (torq::int64 frames) { findNextSilence (frames); }); break;
        case cmdFitRegions: fitRegionsToSound(); break;
        case cmdRegionsOverClips:
        {
            auto next = *engine.session.getState();

            if (const auto added = SessionEdits::regionsOverClips (next); added > 0)
                engine.session.apply (std::move (next), "Add " + torq::String (added) + (added == 1 ? " Region" : " Regions"));

            break;
        }
        case cmdRepair:    repairSelection(); break;
        case cmdNoiseGate:
            askForSilence ("Noise Gate", [this] (torq::int64 frames) { noiseGate (frames); }, [] (float db, torq::int64 frames)
            {
                return std::optional<EffectPreview::Request> ({ "gate " + torq::String (db, 3) + " " + torq::String (frames),
                    [db, frames] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>&)
                    {
                        return EffectPreview::Rendered { AudioEdits::gateQuiet (*audio, start, end, torq::Decibels::decibelsToGain (db, -200.0f), frames,
                                                                                torq::roundToInt (sampleRate * gateFadeSeconds)),
                                                         start, end, {} };
                    } });
            });
            break;
        case cmdShortenPauses: askForSilence ("Shorten Pauses", [this] (torq::int64 frames) { shortenPauses (frames); }); break;
        case cmdMarkersAtSilences: askForSilence ("Add Markers at Silences", [this] (torq::int64 frames) { addMarkersAtSilences (frames); }); break;
        case cmdSetSelection: showSetSelection(); break;
        case cmdMixToMono:  convertChannels (1); break;
        case cmdMakeStereo: convertChannels (2); break;
        case cmdTrimSilence: askForDecibels ("Trim Silence", "Threshold (dB)", silenceThresholdDb, -120.0, 0.0, "torqwave:trim-silence", [this] (float db) { trimSilence (db); }); break;
        case cmdApplyRack:  applyRackToSelection(); break;
        case cmdPlayPause:  togglePlay(); break;
        case cmdLoopPlayback:
            loopPlayback = ! loopPlayback;
            appProperties.getUserSettings()->setValue (loopPlaybackKey, loopPlayback);
            updatePlaybackLoop();
            multitrack.repaint();   // the loop band shows whether it is on
            commands.commandStatusChanged();
            break;
        case cmdLoopRegion: loopRegion(); break;
        case cmdStepSelectionLater: case cmdStepSelectionEarlier:
        {
            const auto stepped = AudioEdits::stepSelection (waveform.getSelection(), engine.document.getNumFrames(), info.commandID == cmdStepSelectionLater);
            waveform.setSelection (stepped);
            waveform.showFrame (stepped.getStart());
            break;
        }
        case cmdCrossfadeLoop: showCrossfadeLoop(); break;
        case cmdRepeatSelection: showRepeatSelection(); break;
        case cmdSelectionToZero:
            waveform.setSelection (AudioEdits::toZeroCrossings (engine.document.getSnapshot(), waveform.getSelection(), zeroCrossingReach()));
            break;
        case cmdNudgeStartEarlier: case cmdNudgeStartLater: case cmdNudgeEndEarlier: case cmdNudgeEndLater:
            nudgeSelection (info.commandID == cmdNudgeStartEarlier || info.commandID == cmdNudgeStartLater,
                            info.commandID == cmdNudgeStartLater || info.commandID == cmdNudgeEndLater);
            break;
        case cmdSelectZeroCrossings:
            selectZeroCrossings = ! selectZeroCrossings;
            appProperties.getUserSettings()->setValue (selectZeroCrossingsKey, selectZeroCrossings);
            commands.commandStatusChanged();
            break;
        case cmdDoubleSelection: case cmdHalveSelection:
            waveform.setSelection (AudioEdits::resizeSelection (waveform.getSelection(), engine.document.getNumFrames(), info.commandID == cmdDoubleSelection));
            break;
        case cmdCopySelectionTime:
            torq::SystemClipboard::copyTextToClipboard (multitrackMode ? TimeEntry::describe (multitrack.getTimeSelection(), engine.session.getSampleRate())
                                                                       : TimeEntry::describe (waveform.getSelection(), engine.document.getSampleRate()));
            break;
        case cmdNextRegion: case cmdPreviousRegion: selectAdjacentRegion (info.commandID == cmdNextRegion); break;
        case cmdGoToStart:  if (multitrackMode) multitrack.setCursor (0); else waveform.setCursor (0); break;
        case cmdGoToEnd:    if (multitrackMode) multitrack.setCursor (engine.session.getState()->getLength());
                            else waveform.setCursor (engine.document.getNumFrames());
                            break;
        case cmdZoomIn:     if (multitrackMode) multitrack.zoomIn(); else waveform.zoomIn(); break;
        case cmdZoomOut:    if (multitrackMode) multitrack.zoomOut(); else waveform.zoomOut(); break;
        case cmdZoomFit:    if (multitrackMode) multitrack.zoomToFit(); else waveform.zoomToFit(); break;
        case cmdZoomSelection: if (multitrackMode) multitrack.zoomToRange (multitrack.getTimeSelection()); else waveform.zoomToSelection(); break;
        case cmdBounceTrack: bounceTrack(); break;
        case cmdFreezeTrack: freezeOrUnfreezeTrack(); break;
        case cmdExportStems: chooseStemsFolder (false); break;
        case cmdExportFolderStems: chooseStemsFolder (true); break;
        case cmdExportRegions: chooseRegionsFolder(); break;
        case cmdClipProperties: dock->toggle (Panels::clipProperties); break;
        case cmdClipList:   dock->toggle (Panels::clipList); break;
        case cmdRepeatClip: multitrack.repeatSelectedClip(); break;
        case cmdRecordingOptions: showRecordingOptions(); break;
        case cmdResetVerticalZoom: waveform.setVerticalZoom (1.0); break;
        case cmdRepeatLast: commands.invokeDirectly (lastRepeatable, true); break;
        case cmdPreviousEdge:
        case cmdNextEdge:
        {
            const auto forwards = info.commandID == cmdNextEdge;

            if (multitrackMode)
            {
                if (const auto to = Navigation::nextEdge (Navigation::sessionEdges (*engine.session.getState(), multitrack.getTimeSelection()),
                                                          multitrack.getCursor(), forwards))
                    multitrack.showFrame (*to);
            }
            else if (const auto to = Navigation::nextEdge (Navigation::fileEdges (engine.document.getNumFrames(), waveform.getSelection()),
                                                           waveform.getCursor(), forwards))
            {
                waveform.showFrame (*to);
            }

            break;
        }
        case cmdTallerTracks:
        case cmdShorterTracks:
            if (! multitrackMode)
            {
                if (info.commandID == cmdTallerTracks)
                    waveform.zoomInVertically();
                else
                    waveform.zoomOutVertically();

                break;
            }

            multitrack.setLaneHeight (multitrack.getLaneHeight()
                                      + (info.commandID == cmdTallerTracks ? 1 : -1) * MultitrackView::laneHeightStep);
            appProperties.getUserSettings()->setValue (laneHeightKey, multitrack.getLaneHeight());
            commands.commandStatusChanged();
            break;
        case cmdReverseClip: reverseSelectedClip(); break;
        case cmdShowTakes:
            if (const auto trackId = multitrack.getSelectedTrackId(); trackId != 0)
                multitrack.setTakeLanesShown (trackId, ! multitrack.areTakeLanesShown (trackId));

            commands.commandStatusChanged();
            break;
        case cmdFlattenComp: flattenComp (multitrack.getSelectedClip()); break;
        case cmdEditInPlace: editClipInPlace (multitrack.getSelectedClip()); break;
        case cmdBackToClip: backToClip(); break;
        case cmdClipEffects: showClipEffects (multitrack.getSelectedClip()); break;
        case cmdCombineSound: combineClips (multitrack.getSelectedClips()); break;
        case cmdAddToLibrary: askToAddToLibrary (multitrack.getSelectedClip()); break;
        case cmdAddToSequenceLibrary: askToAddToSequenceLibrary (multitrack.getSelectedNoteClip()); break;
        case cmdShowSequenceLibrary: dock->toggle (Panels::sequenceLibrary); break;
        case cmdShowSequencer: dock->toggle (Panels::sequencer); break;
        case cmdShowIdeaBoard: dock->toggle (Panels::ideaBoard); break;
        case cmdShowPatternEditor: dock->toggle (Panels::patternEditor); break;
        case cmdShowPatternPicker: dock->toggle (Panels::patternPicker); break;
        case cmdTogglePatternPlayMode:
        {
            const bool toPat = engine.getPlayer().getSoloPattern() == 0;
            if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
            {
                pe->setPatternPlayMode (toPat);
            }
            else if (toPat)
            {
                const auto s = engine.session.getState();
                torq::uint32 patId = s != nullptr && ! s->patterns.empty() ? s->patterns.front().id : 0u;
                if (patId == 0)
                {
                    auto next = *s;
                    patId = SessionEdits::addPattern (next);
                    if (patId != 0)
                        engine.session.apply (std::move (next), "New Pattern");
                }
                engine.getPlayer().setSoloPattern (patId);
            }
            else
            {
                engine.getPlayer().setSoloPattern (0);
            }
            commands.commandStatusChanged();
            break;
        }
        case cmdAddSection: multitrack.addSectionFromRange(); break;
        case cmdSessionTimecode: askForSessionTimecode(); break;
        case cmdFindCuts:   findCuts(); break;
        case cmdMarkHit:    markHit(); break;
        case cmdFitTempoToHits: showFitTempoToHits(); break;
        case cmdPlayArrangement: multitrack.setPlayArrangement (! multitrack.isPlayingArrangement()); commands.commandStatusChanged(); break;
        case cmdFlattenArrangement: multitrack.flattenArrangement(); break;
        case cmdClipGainLines: multitrack.setShowClipGain (! multitrack.isShowingClipGain()); commands.commandStatusChanged(); break;
        case cmdGroupClips: multitrack.groupSelectedClips(); break;
        case cmdUngroupClips: multitrack.ungroupSelectedClips(); break;
        case cmdLockClip:   multitrack.setSelectedClipsLocked (! multitrack.areSelectedClipsLocked()); commands.commandStatusChanged(); break;
        case cmdMuteClip:   multitrack.setSelectedClipsMuted (! multitrack.areSelectedClipsMuted()); commands.commandStatusChanged(); break;
        case cmdNudgeEarlier: multitrack.nudge (false); break;
        case cmdNudgeLater: multitrack.nudge (true); break;
        case cmdMoveTrackUp: multitrack.moveTrack (multitrack.getSelectedTrack(), multitrack.getSelectedTrack() - 1); break;
        case cmdMoveTrackDown: multitrack.moveTrack (multitrack.getSelectedTrack(), multitrack.getSelectedTrack() + 1); break;
        case cmdPlugins:    showPluginList(); break;
        case cmdAudioSettings: showSettings ("Audio"); break;
        case cmdSettings:   showSettings(); break;
        case cmdKeyShortcuts: showKeyShortcuts(); break;
        case cmdSaveRack:   saveRack(); break;
        case cmdLoadRack:   loadRack(); break;
        case cmdRecord:     toggleRecord(); break;
        case cmdStop:       stopTransport(); break;
        case cmdShowRack:   dock->toggle (Panels::rack); break;
        case cmdTrackInspector: dock->toggle (Panels::inspector); break;
        case cmdInfoLine:
            editorPanel->setInfoLineWanted (! editorPanel->isInfoLineWanted());
            appProperties.getUserSettings()->setValue (infoLineKey, editorPanel->isInfoLineWanted());
            commands.commandStatusChanged();
            break;
        case cmdShowFileTabs:
            editorPanel->setTabsWanted (! editorPanel->areTabsWanted());
            appProperties.getUserSettings()->setValue (fileTabsKey, editorPanel->areTabsWanted());
            commands.commandStatusChanged();
            break;
        case cmdShowFiles:  dock->toggle (Panels::files); break;
        case cmdShowLevels: dock->toggle (Panels::levels); break;
        case cmdShowSpectrum: dock->toggle (Panels::spectrum); break;
        case cmdShowPhase:  dock->toggle (Panels::phase); break;
        case cmdShowTonalBalance: dock->toggle (Panels::tonalBalance); break;
        case cmdShowStatistics: dock->toggle (Panels::statistics); break;
        case cmdTimeMinutesSeconds: case cmdTimeDecimalSeconds: case cmdTimeSamples: case cmdTimeSmpte23976: case cmdTimeSmpte24:
        case cmdTimeSmpte25: case cmdTimeSmpte2997Drop: case cmdTimeSmpte2997: case cmdTimeSmpte30:
            setTimeFormat (timeFormatOf (info.commandID));
            break;
        case cmdMaximizeEditor:
            if (dock->getMaximised().isEmpty())
                dock->maximise (Panels::editor);
            else
                dock->restore();
            break;
        case cmdCloseFile:  closeFile (openFiles.getActiveIndex()); break;
        case cmdNextFile:   switchToFile ((openFiles.getActiveIndex() + 1) % openFiles.size()); break;
        case cmdPreviousFile: switchToFile ((openFiles.getActiveIndex() + openFiles.size() - 1) % openFiles.size()); break;
        case cmdShowSelectionPanel: dock->toggle (Panels::selection); break;
        case cmdShowSoundLibrary: toggleSoundLibrary(); break;
        case cmdSaveWorkspace: askToSaveWorkspace(); break;
        case cmdResetWorkspace: resetWorkspace(); break;
        case cmdDeleteWorkspace: askToDeleteWorkspace(); break;
        case cmdAddMarker:  addMarker(); break;
        case cmdConvertRate: chooseSampleRate(); break;
        case cmdShowWaveform: setMultitrack (false); setDisplay (WaveformView::Display::waveform); break;
        case cmdShowSpectrogram: setMultitrack (false); setDisplay (WaveformView::Display::spectrogram); break;
        case cmdShowBoth:   setMultitrack (false); setDisplay (WaveformView::Display::both); break;
        case cmdMultitrack: setMultitrack (! multitrackMode); break;
        case cmdNewFile:    askToNewFile(); break;
        case cmdNewSession: confirmDiscardSession ([this] { newSession(); }); break;
        case cmdOpenSession: confirmDiscardSession ([this] { chooseSession(); }); break;
        case cmdImportFlp:  chooseFlpProject(); break;
        case cmdImportToSession: chooseFilesForSession(); break;
        case cmdTrackToolSelect: case cmdTrackToolDraw: case cmdTrackToolSplit: case cmdTrackToolStretch: case cmdTrackToolGlue: case cmdTrackToolRange: case cmdTrackToolMute:
            multitrack.setTool ((MultitrackView::Tool) (info.commandID - cmdTrackToolSelect));
            commands.commandStatusChanged();
            break;
        case cmdAddTrack:
        {
            auto next = *engine.session.getState();
            next.addTrack();
            engine.session.apply (std::move (next), "Add Track");
            break;
        }
        case cmdAddInstrumentTrack:
        {
            torq::PopupMenu menu;
            Instrument::addMenu (menu, Instrument::known (engine.knownPlugins), [this] (const torq::PluginDescription& d) { multitrack.addInstrumentTrack (d); });
            menu.showMenuAsync (torq::PopupMenu::Options().withMousePosition());
            break;
        }
        case cmdAddPatternTrack:
        {
            auto next = *engine.session.getState();
            const auto id = next.addPatternTrack().id;
            engine.session.apply (std::move (next), "Add Pattern Track");
            multitrack.selectTrackWithId (id);
            break;
        }
        case cmdOpenTrackInstrument:
            if (const auto trackId = multitrack.getSelectedTrackId(); trackId != 0)
                multitrack.showInstrumentWindow (trackId);
            break;
        case cmdAddBus:
        {
            auto next = *engine.session.getState();
            next.addBus();
            engine.session.apply (std::move (next), "Add Bus");
            break;
        }
        case cmdAddFolder: multitrack.addFolder(); break;
        case cmdAddVca:
        {
            const auto state = engine.session.getState();
            const auto* t = state->findTrack (multitrack.getSelectedTrackId());
            multitrack.addVca (t != nullptr && ! t->isControl() && ! t->isPattern ? t->id : 0u);
            break;
        }
        case cmdControlSurface: showControlSurfaceDialog(); break;
        case cmdLearnPlay:   startMidiLearn ({ MidiBinding::Kind::play, 0 }, "Play"); break;
        case cmdLearnStop:   startMidiLearn ({ MidiBinding::Kind::stop, 0 }, "Stop"); break;
        case cmdLearnRecord: startMidiLearn ({ MidiBinding::Kind::record, 0 }, "Record"); break;
        case cmdForgetMidiLearn:
        {
            auto next = *engine.session.getState();

            if (SessionEdits::unbindMidi (next, 0) > 0)
                engine.session.apply (std::move (next), "Forget MIDI Learn");

            break;
        }
        case cmdStoreScene:
        {
            auto next = *engine.session.getState();
            SessionEdits::storeScene (next);
            engine.session.apply (std::move (next), "Store Mixer Scene");
            break;
        }
        case cmdSaveChannelStrip: MixerView::askToSaveChannelStrip (engine, ChannelStrips::userStore(), multitrack.getSelectedTrackId()); break;
        case cmdApplyChannelStrip:
        {
            // The strip menu's Apply Channel Strip submenu, on its own.
            torq::PopupMenu items;
            MixerView::addChannelStripItems (items, engine, ChannelStrips::userStore(), multitrack.getSelectedTrackId());

            for (torq::PopupMenu::MenuItemIterator it (items); it.next();)
                if (it.getItem().subMenu != nullptr)
                    it.getItem().subMenu->showMenuAsync (torq::PopupMenu::Options());

            break;
        }
        case cmdAllAutomationOff: case cmdAllAutomationRead: case cmdAllAutomationTouch: case cmdAllAutomationLatch: case cmdAllAutomationWrite:
            multitrack.setAutomationMode (0, (AutomationMode) ((int) AutomationMode::off + (info.commandID - cmdAllAutomationOff)));
            commands.commandStatusChanged();
            break;
        case cmdDeleteTrack: multitrack.deleteSelectedTrack(); break;
        case cmdTakeOutOfFolder:
            if (const auto t = multitrack.getSelectedTrack(); torq::isPositiveAndBelow (t, (int) engine.session.getState()->tracks.size()))
                multitrack.setTrackFolder (engine.session.getState()->tracks[(size_t) t].id, 0);
            break;
        case cmdDuplicateTrack: duplicateTrack(); break;
        case cmdHideTrack:
            if (const auto index = multitrack.getSelectedTrack(); torq::isPositiveAndBelow (index, (int) engine.session.getState()->tracks.size()))
                multitrack.setTrackHidden (engine.session.getState()->tracks[(size_t) index].id, true);
            break;
        case cmdShowAllTracks: multitrack.showAllTracks(); break;
        case cmdSelectTrackClips: multitrack.selectClipsOnTrack(); break;
        case cmdSelectClipsAfter: multitrack.selectClipsAfterCursor(); break;
        case cmdSelectClipsInRange: multitrack.selectClipsInRange(); break;
        case cmdSelectClipsInRegion: multitrack.selectClipsInRegion(); break;
        case cmdNextClip: multitrack.selectAdjacentClip (true); break;
        case cmdPreviousClip: multitrack.selectAdjacentClip (false); break;
        case cmdMoveClipsToCursor: multitrack.moveSelectedClipsToCursor(); break;
        case cmdTrimStartToCursor: multitrack.trimSelectedClipsToCursor (true); break;
        case cmdTrimEndToCursor: multitrack.trimSelectedClipsToCursor (false); break;
        case cmdCloseGaps:  multitrack.closeGapsOnSelectedTrack(); break;
        case cmdClearRange: multitrack.clearTimeSelection(); break;
        case cmdDeleteTime: multitrack.deleteTimeSelection(); break;
        case cmdInsertTime: multitrack.insertTimeAtSelection(); break;
        case cmdCutTime:    multitrack.cutTimeSelection(); break;
        case cmdMarkerList: dock->toggle (Panels::markers); break;
        case cmdQuantize:   multitrack.quantizeSelectedClips(); break;
        case cmdExportMarkers: chooseMarkersCsv(); break;
        case cmdImportMarkers: chooseMarkersToImport(); break;
        case cmdExportClips: chooseClipsCsv(); break;
        case cmdCopyTime:   multitrack.copyTimeSelection(); break;
        case cmdPasteTime:  multitrack.pasteTime(); break;
        case cmdDuplicateTime: multitrack.duplicateTimeSelection(); break;
        case cmdStretchClip: askToStretchSelectedClip(); break;
        case cmdShiftPitch: askToShiftSelectedClip(); break;
        case cmdUndoHistory: dock->toggle (Panels::history); break;
        case cmdAskTorqwave: showAskTorqwave(); break;
        case cmdSessionNotes: dock->toggle (Panels::notes); break;
        case cmdSaveTrackTemplate: chooseTrackTemplateToSave(); break;
        case cmdSaveInstrumentPreset: showSaveInstrumentPreset(); break;
        case cmdLoopToSelection:
            if (multitrack.setLoopFromSelection() && ! loopPlayback)
            {
                loopPlayback = true;
                if (auto* s = appProperties.getUserSettings())
                    s->setValue (loopPlaybackKey, loopPlayback);
                commands.commandStatusChanged();
            }
            updatePlaybackLoop();
            break;
        case cmdClearLoop: multitrack.clearLoop(); updatePlaybackLoop(); break;
        case cmdSilenceInstruments: InstrumentKeys::silenceEveryStrip(); engine.getPlayer().silenceInstruments(); break;
        case cmdSaveCopyWithAudio: saveSessionCopyWithAudio(); break;
        case cmdAddFromTemplate: chooseTrackTemplateToAdd(); break;
        case cmdZeroCrossings:
            multitrack.setFindingZeroCrossings (! multitrack.isFindingZeroCrossings());
            appProperties.getUserSettings()->setValue (zeroCrossingsKey, multitrack.isFindingZeroCrossings());
            commands.commandStatusChanged();
            break;
        case cmdSnapping:
            multitrack.setSnapping (! multitrack.isSnapping());
            appProperties.getUserSettings()->setValue (snappingKey, multitrack.isSnapping());
            commands.commandStatusChanged();
            break;
        case cmdSplitClip:  multitrack.splitSelectedClip(); break;
        case cmdSplitAllTracks: multitrack.splitAllTracksAtCursor(); break;
        case cmdMixDown:    chooseMixDownFile(); break;
        case cmdMetronome:
            engine.getPlayer().setMetronome (! engine.getPlayer().isMetronomeOn());
            commands.commandStatusChanged();
            break;
        case cmdCountIn:
            countIn = ! countIn;
            commands.commandStatusChanged();
            break;
        case cmdTempo:
            showTempoDialog (false);
            break;
        case cmdTapTempo:
            tapSessionTempo (engine.session, tapper, torq::Time::getMillisecondCounterHiRes() / 1000.0);
            break;
        case cmdTempoChange:
            showTempoDialog (true);
            break;
        case cmdSurroundMaster:
        case cmdSevenOneMaster:
        {
            // Each turns its own on, or back to stereo when it is on already.
            auto next = *engine.session.getState();
            const auto wanted = info.commandID == cmdSevenOneMaster ? 8 : 6;
            const auto channels = (! next.spatial && next.masterChannels() == wanted) ? 2 : wanted;

            if (SessionEdits::setMasterChannels (next, channels))
                engine.session.apply (std::move (next), channels == 8 ? "7.1 Master" : channels == 6 ? "5.1 Master" : "Stereo Master");

            break;
        }
        case cmdSpatialMaster:
        {
            auto next = *engine.session.getState();
            const bool enable = ! next.spatial;
            if (SessionEdits::setSpatial (next, enable))
                engine.session.apply (std::move (next), enable ? "3D Spatial Master" : "Stereo Master");
            if (enable)
                dock->show (Panels::spatial);
            break;
        }
        case cmdShowSpatialMonitor:
            dock->toggle (Panels::spatial);
            break;
        case cmdReverseSpatialOrbit:
        {
            const bool rev = ! appProperties.getUserSettings()->getBoolValue ("reverseSpatialOrbit", false);
            appProperties.getUserSettings()->setValue ("reverseSpatialOrbit", rev);
            if (auto* sp = dynamic_cast<SpatialMonitorView*> (getPanel (Panels::spatial)))
                sp->setReverseHorizontalOrbit (rev);
            commands.commandStatusChanged();
            break;
        }
        case cmdExportAdmBwf:
            chooseExportAdmBwfFile (false);
            break;
        case cmdExportAdmBwfItu:
            chooseExportAdmBwfFile (true);
            break;
        case cmdImportAdmBwf:
            chooseImportAdmBwfFile();
            break;
        case cmdBarsAndBeats:
            multitrack.setShowBars (! multitrack.isShowingBars());
            commands.commandStatusChanged();
            break;
        case cmdTimeWithBars:
            multitrack.setShowTimeWithBars (! multitrack.isShowingTimeWithBars());
            commands.commandStatusChanged();
            break;
        case cmdTransposeNotes: showTransposeNotesDialog(); break;
        case cmdNoteVelocity: showNoteVelocityDialog(); break;
        case cmdQuantizeNotes: showQuantizeNotesDialog(); break;
        case cmdMusicalTimebase:
        {
            const auto state = engine.session.getState();
            const auto index = multitrack.getSelectedTrack();

            if (torq::isPositiveAndBelow (index, (int) state->tracks.size()))
                multitrack.setTrackMusical (state->tracks[(size_t) index].id, ! state->tracks[(size_t) index].musical);

            break;
        }
        case cmdMixer:      dock->toggle (Panels::mixer); break;
        case cmdInputMonitoring:
            inputMonitoring = ! inputMonitoring;
            updateInputs();
            commands.commandStatusChanged();
            break;
        case cmdLoopRecording:
            loopRecording = ! loopRecording;
            commands.commandStatusChanged();
            break;
        case cmdWriteAutomation:
            multitrack.setWritingAutomation (! multitrack.isWritingAutomation());
            commands.commandStatusChanged();
            break;
        case cmdCrossfadeSelected:
            if (const auto why = multitrack.crossfadeSelectedClips (0.010); why.isNotEmpty())
                showError ("Crossfade Selected Clips", why);
            break;
        case cmdEditCrossfade: showCrossfadeEditor (multitrack.selectedCrossfades()); break;
        case cmdLayerClips: multitrack.setLayeringClips (! multitrack.isLayeringClips()); commands.commandStatusChanged(); break;
        case cmdClipToFront: multitrack.restackSelectedClips (true); break;
        case cmdClipToBack: multitrack.restackSelectedClips (false); break;
        case cmdRippleOff: case cmdRippleTrack: case cmdRippleAll:
            multitrack.setRipple (info.commandID == cmdRippleTrack ? SessionEdits::Ripple::track
                                  : info.commandID == cmdRippleAll ? SessionEdits::Ripple::allTracks : SessionEdits::Ripple::off);
            appProperties.getUserSettings()->setValue (rippleKey, (int) multitrack.getRipple());
            commands.commandStatusChanged();
            break;
        case cmdCrossfade:
            multitrack.setCrossfading (! multitrack.isCrossfading());
            appProperties.getUserSettings()->setValue (crossfadingKey, multitrack.isCrossfading());
            commands.commandStatusChanged();
            break;
        case cmdSpectralAttenuate:
            askForDecibels ("Attenuate Frequencies", "Change (dB)", -12.0f, -60.0, 24.0, "torqwave:attenuate-frequencies", [this] (float db) { applySpectral (db); },
                            [sel = waveform.getSelection(), band = waveform.getSpectralBand(), shape = waveform.getSpectralShape()] (float db)
                            {
                                // What is drawn, or the selection's band, heard over the selection.
                                return std::optional<EffectPreview::Request> ({ "attenuate " + torq::String (db, 3),
                                    [sel, band, shape, db] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>&)
                                    {
                                        if (! shape.isEmpty())
                                            return EffectPreview::Rendered { SpectralEdit::changeShape (*audio, shape, sampleRate, db), start, end, {} };

                                        if (! sel.isEmpty() && ! band.isEmpty())
                                            return EffectPreview::Rendered { SpectralEdit::changeBand (*audio, sel.getStart(), sel.getEnd(), band, sampleRate, db), start, end, {} };

                                        return EffectPreview::Rendered { nullptr, start, end, "Nothing is drawn or selected in the spectrogram." };
                                    }, true });
                            });
            break;
        case cmdSpectralRemove: applySpectral (-std::numeric_limits<float>::infinity()); break;
        case cmdSpectralHeal: healSpectral(); break;
        case cmdExportLossy: exportLossy(); break;
        case cmdExportFfmpeg: exportWithFfmpeg(); break;
        case cmdFileInfo: showFileInfo(); break;
        case cmdBatchProcess: batchProcess(); break;
        case cmdRecordSequence: toggleSequenceRecording(); break;
        case cmdPlaySequence: choosePlaySequence(); break;
        case cmdSurroundFoldDown: case cmdSurroundOutputs:
            engine.setSurroundOutputs (info.commandID == cmdSurroundOutputs);
            appProperties.getUserSettings()->setValue ("surroundOutputs", engine.getSurroundOutputs());
            commands.commandStatusChanged();
            break;
        case cmdSaveChannels: saveChannels(); break;
        case cmdNewFromChannels: newFileFromChannels(); break;
        case cmdNewFromClipboard: newFileFromClipboard (newFileDepth); break;
        case cmdShowVideo: dock->toggle (Panels::video); break;
        case cmdShowPitchEditor: dock->toggle (Panels::pitch); break;
        case cmdShowPianoRoll: dock->toggle (Panels::pianoRoll); break;
        case cmdShowScore: dock->toggle (Panels::score); break;
        case cmdShowKeyboard: dock->toggle (Panels::keyboard); break;
        case cmdRecordNotes: toggleRecordNotes(); break;
        case cmdCaptureMidi: captureMidi(); break;
        case cmdImportMidi: chooseMidiFiles(); break;
        case cmdExportMidi: exportSessionMidi(); break;
        case cmdOpenProject: chooseProject(); break;
        case cmdContinueLeftOff: continueWhereLeftOff(); break;
        case cmdSaveProject: saveProject (false); break;
        case cmdSaveProjectAs: saveProject (true); break;
        case cmdKeepProjectHistory:
            appProperties.getUserSettings()->setValue (projectHistoryKey, ! appProperties.getUserSettings()->getBoolValue (projectHistoryKey, true));
            commands.commandStatusChanged();
            break;
        case cmdAttachVideo: attachVideo(); break;
        case cmdSaveIntoVideo: saveIntoVideo(); break;
        case cmdVideoStart: askForVideoStart(); break;
        case cmdDetachVideo: detachVideo(); break;
        case cmdTimeTool:   waveform.setSpectralTool (WaveformView::SpectralTool::time); commands.commandStatusChanged(); break;
        case cmdBoxTool:    waveform.setSpectralTool (WaveformView::SpectralTool::box); commands.commandStatusChanged(); break;
        case cmdLassoTool:  waveform.setSpectralTool (WaveformView::SpectralTool::lasso); commands.commandStatusChanged(); break;
        case cmdBrushTool:  waveform.setSpectralTool (WaveformView::SpectralTool::brush); commands.commandStatusChanged(); break;
        case cmdHandTool:   waveform.setSpectralTool (WaveformView::SpectralTool::hand); commands.commandStatusChanged(); break;
        case cmdBrushLarger: waveform.setBrushRadius (waveform.getBrushRadius() * 1.25f); break;
        case cmdBrushSmaller: waveform.setBrushRadius (waveform.getBrushRadius() / 1.25f); break;
        case cmdBrushLighter: waveform.setBrushStrength (waveform.getBrushStrength() - WaveformView::brushStrengthStep); commands.commandStatusChanged(); break;
        case cmdBrushHeavier: waveform.setBrushStrength (waveform.getBrushStrength() + WaveformView::brushStrengthStep); commands.commandStatusChanged(); break;
        case cmdLoudnessStats: showLoudness(); break;
        case cmdMatchLoudness: askForLoudnessTarget(); break;
        case cmdMeetDeliverySpec: askForDeliverySpec(); break;
        case cmdCaptureNoisePrint: captureNoisePrint(); break;
        case cmdNoiseReduction: askForNoiseReduction(); break;
        case cmdDereverb:   askToReduceReverb(); break;
        case cmdCentreChannel: askForCentreChannel(); break;
        case cmdPhaseCorrection: askForPhaseCorrection(); break;
        case cmdPitchCorrection: askForPitchCorrection(); break;
        case cmdLevelSpeech: askToLevelSpeech(); break;
        case cmdClickRepair: askForClickRepair(); break;
        case cmdRemoveHum:  showRemoveHum(); break;
        case cmdDeclip:     showDeclip(); break;
        case cmdPreviousMarker: goToMarker (false); break;
        case cmdNextMarker: goToMarker (true); break;
        case cmdSelectBetweenMarkers: selectBetweenMarkers(); break;
        case cmdSelectRegion: selectRegionAtCursor(); break;
        case cmdMarkersAtIntervals: showMarkersAtIntervals(); break;
        case cmdRegionsFromMarkers: regionsFromMarkers(); break;
        case cmdRenameMarkers: showRenameMarkers(); break;
        case cmdRegionFromClips: multitrack.addRegionFromSelectedClips(); break;
        case cmdUnsoloAll:  multitrack.clearAllSolos(); break;
        case cmdTrackAbove: multitrack.selectAdjacentTrack (false); break;
        case cmdTrackBelow: multitrack.selectAdjacentTrack (true); break;
        case cmdUnmuteAll:  multitrack.clearAllMutes(); break;
        case cmdGoToTime: showGoToTime(); break;
        case cmdMoveMarkersInSelection: showMoveMarkers(); break;
        case cmdMarkersToZero:
        {
            auto markers = engine.document.getMarkers();
            const auto reach = (torq::int64) std::llround (MultitrackView::zeroCrossingReach * engine.document.getSampleRate());

            if (const auto moved = AudioEdits::markersToZeroCrossings (engine.document.getSnapshot(), markers, reach); moved > 0)
                engine.document.setMarkers (std::move (markers), "Markers to Zero Crossings");
            else
                showError ("Markers to Zero Crossings", "Every marker is already on a zero crossing, or has none within 5 ms.");

            break;
        }
        case cmdDeleteMarkersInSelection:
            if (multitrackMode)
            {
                auto next = *engine.session.getState();

                if (const auto gone = MarkerEdits::removeStartingIn (next.markers, multitrack.getTimeSelection()); gone > 0)
                    engine.session.apply (std::move (next), "Delete " + torq::String (gone) + (gone == 1 ? " Marker" : " Markers"));
            }
            else
            {
                auto markers = engine.document.getMarkers();

                if (const auto gone = MarkerEdits::removeStartingIn (markers, waveform.getSelection()); gone > 0)
                    engine.document.setMarkers (std::move (markers), "Delete " + torq::String (gone) + (gone == 1 ? " Marker" : " Markers"));
            }
            break;
        case cmdDeleteAllMarkers:
            if (multitrackMode)
            {
                auto next = *engine.session.getState();
                next.markers.clear();
                engine.session.apply (std::move (next), "Delete All Markers");
            }
            else
            {
                engine.document.setMarkers ({}, "Delete All Markers");
            }
            break;
        default:            return false;
    }

    return true;
}

torq::StringArray MainComponent::getMenuBarNames()
{
    // About is in the Mac's application menu; elsewhere it ends the Help menu, and Exit ends File.
    return { "File", "Edit", "Effects", "View", "Multitrack", "Transport", "Markers", "Window", "Help" };
}

torq::PopupMenu MainComponent::getMenuForIndex (int index, const torq::String&)
{
    torq::PopupMenu menu;
    auto add = [&] (std::initializer_list<int> ids)
    {
        for (auto id : ids)
        {
            if (id == 0)
                menu.addSeparator();
            else
                menu.addCommandItem (&commands, id);
        }
    };

    // A submenu of commands grouped by what they do, so a long menu stays short (the Effects menu's
    // Fades group carries the Fade Shape submenu too).
    const auto group = [this, &menu] (const torq::String& name, std::initializer_list<int> ids, const torq::PopupMenu* fadeShapes = nullptr)
    {
        torq::PopupMenu sub;

        for (auto id : ids)
        {
            if (id == 0)
                sub.addSeparator();
            else
                sub.addCommandItem (&commands, id);
        }

        if (fadeShapes != nullptr)
            sub.addSubMenu ("Fade Shape", *fadeShapes, ! multitrackMode);

        menu.addSubMenu (name, sub);
    };

    switch (index)
    {
        case 0:
            add ({ cmdNewFile, cmdNewFromClipboard, cmdOpen });
            menu.addSubMenu ("Open Recent", RecentFiles::createMenu (recentFiles, recentBaseId, [this] (const torq::File& f) { return isThere (f); }), recentFiles.getNumFiles() > 0 && ! isRecording());
            add ({ cmdContinueLeftOff, cmdCloseFile, cmdBackToClip, cmdNextFile, cmdPreviousFile, 0, cmdSave, cmdSaveAs, cmdSaveSelection, cmdSaveRegions, cmdSavePieces, cmdSaveChannels, cmdSamplerFromSelection, cmdExportLossy, cmdExportFfmpeg, 0, cmdAttachVideo, cmdVideoStart, cmdDetachVideo, cmdSaveIntoVideo, 0, cmdBatchProcess, cmdNewFromChannels, 0, cmdFileInfo, cmdSettings, 0, cmdOpenProject, cmdSaveProject, cmdSaveProjectAs, cmdKeepProjectHistory, 0, cmdNewSession, cmdOpenSession, cmdImportFlp, cmdSaveCopyWithAudio, 0, cmdExportMarkers, cmdImportMarkers, cmdExportClips }); break;
        case 1: add ({ cmdUndo, cmdRedo, cmdUndoHistory, cmdRepeatLast, 0, cmdCut, cmdCopy, cmdPaste, cmdPasteMix, cmdPasteFill, cmdDelete, cmdRepeatSelection, 0, cmdSelectAll, cmdSelectAudible, cmdSetSelection, cmdStepSelectionEarlier, cmdStepSelectionLater, cmdDoubleSelection, cmdHalveSelection, cmdNudgeStartEarlier, cmdNudgeStartLater, cmdNudgeEndEarlier, cmdNudgeEndLater, cmdSelectionToZero, cmdSelectZeroCrossings, cmdCopySelectionTime, cmdFindClipping, cmdFindSilence, cmdNextSound, cmdPreviousSound, cmdSelectTrackClips, cmdSelectClipsAfter, cmdSelectClipsInRange, cmdSelectClipsInRegion, cmdNextClip, cmdPreviousClip, cmdCrop, cmdCropMargins, 0, cmdTimeTool, cmdBoxTool, cmdLassoTool, cmdBrushTool, cmdHandTool, cmdBrushLarger, cmdBrushSmaller, cmdBrushLighter, cmdBrushHeavier, 0, cmdConvertRate, 0, cmdAskTorqwave }); break;
        case 2:
        {
            torq::PopupMenu shapes;

            for (size_t i = 0; i < FadeShapes::all.size(); ++i)
                shapes.addItem (fadeShapeBaseId + (int) i, FadeShapes::displayName (FadeShapes::all[i]), true, FadeShapes::all[i] == fadeShape);

            group ("Level and Loudness", { cmdGain, cmdNormalize, cmdNormalizeRegions, cmdMatchLoudness, cmdMeetDeliverySpec, cmdLevelSpeech, 0, cmdLoudnessStats , 0, cmdDither, cmdCodecPreview });
            group ("Fades", { cmdFadeIn, cmdFadeOut, cmdFadeEdges, cmdFadeRegions, cmdGainRamp, 0 }, &shapes);
            group ("EQ", { cmdEqBand, cmdParametricEq, cmdDynamicEq, cmdGraphicEq10, cmdGraphicEq31, 0, cmdCaptureMatchReference, cmdCaptureMatchReferenceFromFile, cmdMatchEq });
            group ("Dynamics", { cmdCompressor, cmdLimiter, cmdMaximizer, cmdMultiband, cmdTransientShaper, cmdDeEsser, cmdNoiseGate });
            group ("Saturation", { cmdExciter });
            group ("Modulation and Delay", { cmdTremolo, cmdEcho, cmdChorus, cmdFlanger, cmdPhaser });
            group ("Reverb", { cmdReverb, cmdConvolutionReverb });
            group ("Time and Pitch", { cmdDialogueContour, 0,  cmdStretch, cmdExtremeStretch, cmdPitch, cmdPitchCorrection, 0, cmdReverse, cmdReverseRegions, cmdCrossfadeLoop });
            group ("Stereo and Channels", { cmdBalance, cmdPanRamp, cmdStereoWidth, cmdMultibandWidth, cmdCentreChannel, cmdPhaseCorrection, cmdAzimuth, 0, cmdSwapChannels, cmdLeftToRight, cmdRightToLeft,
                                            cmdMixToMono, cmdMakeStereo, 0, cmdInvert, cmdInvertLeft, cmdInvertRight });
            group ("Silence", { cmdSilence, cmdSilenceOutside, cmdSilenceLeft, cmdSilenceRight, cmdInsertSilence, 0, cmdTrimSilence, cmdShortenPauses });
            group ("Generate", { cmdGenerateTone, cmdGenerateTones, cmdGenerateNoise, cmdGenerateInstrument });
            menu.addSeparator();
            group ("Noise Reduction and Repair", { cmdCaptureNoisePrint, cmdNoiseReduction, cmdAdaptiveDenoise, cmdDialogueIsolation, 0, cmdDereverb, cmdClickRepair, cmdMouthDeClick, cmdDeCrackle, cmdDePlosive, cmdBreathControl, cmdSpill, cmdWowFlutter, cmdSpectralRecovery, 0, cmdCaptureAmbience, cmdAmbienceMatch, 0, cmdRemoveHum, cmdDeclip, cmdRepair, cmdRemoveDc });
            group ("Spectral", { cmdRebalance, 0,  cmdSpectralAttenuate, cmdSpectralRemove, cmdSpectralHeal });
            add ({ 0, cmdApplyRack, 0, cmdRecordSequence, cmdPlaySequence });
            break;
        }
        case 3:
        {
            add ({ cmdShowWaveform, cmdShowSpectrogram, cmdShowBoth, cmdMultitrack, cmdShowRack, 0, cmdZoomIn, cmdZoomOut, cmdZoomFit, cmdZoomSelection,
                   0, cmdTallerTracks, cmdShorterTracks, cmdResetVerticalZoom, cmdShowAllTracks });

            torq::PopupMenu themeMenu;
            const auto themes = Theme::themeNames(), accents = Theme::accentNames();

            // The dark themes, then the light ones, then High Contrast, a line between each group.
            for (int i = 0; i < themes.size(); ++i)
            {
                if (themes[i] == "Light" || themes[i] == "High Contrast")
                    themeMenu.addSeparator();

                themeMenu.addItem (themeBaseId + i, themes[i], true, themes[i] == Theme::current().name);
            }

            themeMenu.addSeparator();
            themeMenu.addSectionHeader ("Accent");

            for (int i = 0; i < accents.size(); ++i)
                themeMenu.addItem (accentBaseId + i, accents[i], true, accents[i] == appProperties.getUserSettings()->getValue (accentKey, "Blue"));

            themeMenu.addSeparator();
            themeMenu.addSectionHeader ("Waveform");
            const auto waveforms = Theme::waveformNames();

            for (int i = 0; i < waveforms.size(); ++i)
                themeMenu.addItem (waveformColourBaseId + i, i == 0 ? torq::String ("Theme's Own") : waveforms[i], true,
                                   waveforms[i] == appProperties.getUserSettings()->getValue (waveformColourKey, "Theme"));

            menu.addSeparator();
            menu.addSubMenu ("Theme", themeMenu);
            group ("Time Format", { cmdBarsAndBeats, cmdTimeWithBars, 0, cmdTimeMinutesSeconds, cmdTimeDecimalSeconds, cmdTimeSamples, 0,
                                    cmdTimeSmpte23976, cmdTimeSmpte24, cmdTimeSmpte25, cmdTimeSmpte2997Drop, cmdTimeSmpte2997, cmdTimeSmpte30 });
            break;
        }
        case 4:
            // The panels and Import at the top; the rest in groups by what they do.
            add ({ cmdMixer, cmdTrackInspector, cmdClipProperties, cmdClipList, cmdMarkerList, cmdSessionNotes, 0, cmdImportToSession, cmdImportMidi, cmdImportAdmBwf, cmdImportFlp, 0 });
            group ("Tracks", { cmdAddTrack, cmdAddInstrumentTrack, cmdAddPatternTrack, cmdOpenTrackInstrument, cmdAddBus, cmdAddFolder, cmdTakeOutOfFolder, cmdAddVca, cmdAddFromTemplate, cmdSaveTrackTemplate, cmdSaveInstrumentPreset, 0, cmdDuplicateTrack, cmdDeleteTrack, cmdMoveTrackUp, cmdMoveTrackDown, cmdHideTrack,
                               0, cmdTrackAbove, cmdTrackBelow, 0, cmdUnsoloAll, cmdUnmuteAll });
            group ("Tools", { cmdTrackToolSelect, cmdTrackToolDraw, cmdTrackToolSplit, cmdTrackToolStretch, cmdTrackToolGlue, cmdTrackToolRange, cmdTrackToolMute });
            group ("Clips", { cmdSplitClip, cmdSplitAllTracks, cmdDuplicateClip, cmdRepeatClip, cmdReverseClip, cmdStretchClip, cmdShiftPitch, 0, cmdShowTakes, cmdFlattenComp, 0, cmdEditInPlace, cmdClipEffects, cmdCombineSound, cmdAddToLibrary, cmdAddToSequenceLibrary, 0, cmdLockClip, cmdMuteClip, cmdGroupClips, cmdUngroupClips, cmdClipGainLines, 0, cmdClipToFront, cmdClipToBack });
            group ("Arrange", { cmdNudgeEarlier, cmdNudgeLater, cmdMoveClipsToCursor, cmdTrimStartToCursor, cmdTrimEndToCursor, cmdCloseGaps, cmdQuantize,
                                0, cmdAddSection, cmdPlayArrangement, cmdFlattenArrangement });
            group ("Notes", { cmdTransposeNotes, cmdNoteVelocity, cmdQuantizeNotes });
            group ("Time Range", { cmdClearRange, cmdDeleteTime, cmdInsertTime, 0, cmdCutTime, cmdCopyTime, cmdPasteTime, cmdDuplicateTime });
            group ("Editing and Recording", { cmdSnapping, cmdZeroCrossings, cmdCrossfade, cmdCrossfadeSelected, cmdEditCrossfade, cmdLayerClips, 0, cmdRippleOff, cmdRippleTrack, cmdRippleAll, 0, cmdInputMonitoring, cmdLoopRecording, cmdRecordNotes, cmdCaptureMidi });
            group ("Automation", { cmdWriteAutomation, 0, cmdAllAutomationOff, cmdAllAutomationRead, cmdAllAutomationTouch, cmdAllAutomationLatch, cmdAllAutomationWrite });
            {
                // Mixer scenes: store one, or recall one of the session's.
                torq::PopupMenu scenes;
                scenes.addCommandItem (&commands, cmdStoreScene);
                const auto state = engine.session.getState();

                if (! state->scenes.empty())
                    scenes.addSeparator();

                for (int i = 0; i < torq::jmin (maxSceneItems, (int) state->scenes.size()); ++i)
                    scenes.addItem (sceneBaseId + i, "Recall " + state->scenes[(size_t) i].name, multitrackMode);

                scenes.addSeparator();
                scenes.addCommandItem (&commands, cmdSaveChannelStrip);
                scenes.addCommandItem (&commands, cmdApplyChannelStrip);
                menu.addSubMenu ("Mixer Scenes and Channel Strips", scenes);
            }
            group ("Controllers", { cmdControlSurface, 0, cmdLearnPlay, cmdLearnStop, cmdLearnRecord, cmdForgetMidiLearn });
            group ("Tempo", { cmdMetronome, cmdCountIn, 0, cmdTempo, cmdTapTempo, cmdTempoChange, cmdBarsAndBeats, cmdTimeWithBars, 0, cmdMusicalTimebase });
            group ("Picture", { cmdSessionTimecode, 0, cmdFindCuts, cmdMarkHit, cmdFitTempoToHits });
            {
                // What snapping goes to in bars and beats, as the toolbar's Grid box.
                torq::PopupMenu grid;
                const auto names = MultitrackView::gridSizeNames();

                for (int i = 0; i < names.size(); ++i)
                    grid.addItem (gridSizeBaseId + i, names[i], multitrackMode && multitrack.isShowingBars(), (int) multitrack.getGridSize() == i);

                menu.addSubMenu ("Grid", grid);

                // MIDI clock and transport for other gear to follow (saved with the app's settings).
                torq::PopupMenu clock;
                const auto port = engine.getMidiClockPort();
                const auto outputs = torq::MidiOutput::getAvailableDevices();
                clock.addItem (midiClockBaseId, "None", true, port.isEmpty());

                for (int i = 0; i < torq::jmin (64, outputs.size()); ++i)
                    clock.addItem (midiClockBaseId + 1 + i, outputs[i].name, true, outputs[i].identifier == port);

                menu.addSubMenu ("MIDI Clock Out", clock);
            }
            group ("Surround", { cmdSurroundMaster, cmdSevenOneMaster, cmdSpatialMaster, 0, cmdReverseSpatialOrbit });
            group ("Render and Export", { cmdBounceTrack, cmdFreezeTrack, 0, cmdMixDown, cmdExportAdmBwf, cmdExportAdmBwfItu, cmdExportStems, cmdExportFolderStems, cmdExportRegions, 0, cmdExportMidi });
            break;
        case 5: add ({ cmdPlayPause, cmdStop, cmdTogglePatternPlayMode, cmdLoopPlayback, cmdLoopRegion, cmdLoopToSelection, cmdClearLoop, cmdRecord, cmdRecordingOptions, 0, cmdSilenceInstruments, 0, cmdGoToStart, cmdGoToEnd, cmdPreviousEdge, cmdNextEdge, cmdGoToTime, 0, cmdSurroundFoldDown, cmdSurroundOutputs }); break;
        case 6: add ({ cmdAddMarker, cmdRegionFromClips, cmdRegionsOverClips, cmdMarkersAtIntervals, cmdMarkersAtSilences, cmdRegionsOverSounds, cmdMarkClipping, cmdRegionsFromMarkers, cmdFitRegions, cmdRenameMarkers, 0, cmdPreviousMarker, cmdNextMarker, cmdSelectBetweenMarkers, cmdSelectRegion, cmdPreviousRegion, cmdNextRegion, cmdMarkersToZero, 0, cmdMoveMarkersInSelection, cmdDeleteMarkersInSelection, cmdDeleteAllMarkers }); break;
        case 7:
        {
            add ({ cmdMaximizeEditor });

            torq::PopupMenu workspaceMenu;

            for (size_t i = 0; i < workspaces->all().size(); ++i)
                workspaceMenu.addItem (workspaceBaseId + (int) i, workspaces->all()[i].name, true, (int) i == workspaces->getCurrentIndex());

            torq::PopupMenu accentMenu;
            const auto own = workspaces->current().accent;
            const auto accentChoices = Theme::accentNames();
            accentMenu.addItem (workspaceAccentBaseId, "The App's Own (" + appProperties.getUserSettings()->getValue (accentKey, "Blue") + ")", true, own.isEmpty());
            accentMenu.addSeparator();

            for (int i = 0; i < accentChoices.size(); ++i)
                accentMenu.addItem (workspaceAccentBaseId + 1 + i, accentChoices[i], true, accentChoices[i] == own);

            workspaceMenu.addSeparator();
            workspaceMenu.addSubMenu ("Accent for " + workspaces->current().name, accentMenu);
            workspaceMenu.addSeparator();
            workspaceMenu.addCommandItem (&commands, cmdSaveWorkspace);
            workspaceMenu.addCommandItem (&commands, cmdResetWorkspace);
            workspaceMenu.addCommandItem (&commands, cmdDeleteWorkspace);
            menu.addSubMenu ("Workspace", workspaceMenu);

            add ({ 0, cmdMixer, cmdTrackInspector, cmdShowRack, 0,
                   cmdShowPianoRoll, cmdShowScore, cmdShowSpatialMonitor, cmdShowKeyboard, 0 });

            group ("Sequencing & Libraries", { cmdShowPatternEditor, cmdShowPatternPicker, 0, cmdShowSoundLibrary, cmdShowSequenceLibrary, cmdShowSequencer, cmdShowIdeaBoard, 0, cmdShowFiles });
            group ("Meters & Analysis", { cmdShowLevels, cmdShowSpectrum, cmdShowPhase, cmdShowTonalBalance, cmdShowStatistics });
            group ("Session & Clips", { cmdClipProperties, cmdClipList, cmdMarkerList, cmdUndoHistory, cmdSessionNotes, 0, cmdInfoLine, cmdShowFileTabs });
            group ("Editing & Picture", { cmdShowPitchEditor, cmdShowVideo, cmdShowSelectionPanel });

            add ({ 0, cmdSaveRack, cmdLoadRack, 0, cmdPlugins, cmdAudioSettings, cmdKeyShortcuts });
            break;
        }
        case 8:
            add ({ cmdUserGuide, cmdShortcutList });
           #if ! TORQ_MAC
            menu.addSeparator();
            add ({ cmdAbout });   // in the application menu on the Mac
           #endif
            break;
        default: break;
    }

   #if ! TORQ_MAC
    // Quitting is in the Mac's application menu; elsewhere it ends the File menu.
    if (index == 0)
    {
        menu.addSeparator();
        menu.addItem ("Exit", [] { torq::TorqApplication::getInstance()->systemRequestedQuit(); });
    }
   #endif

    return menu;
}

//==============================================================================
void MainComponent::changeListenerCallback (torq::ChangeBroadcaster* source)
{
    if (source == commands.getKeyMappings())
    {
        KeyShortcuts::store (*commands.getKeyMappings(), *appProperties.getUserSettings());
        return;
    }

    if (source == &engine.knownPlugins)
    {
        // The Plug-ins window can clear the list; the built-in effects always stay in it. Adding one
        // that is already there changes nothing, so this settles at once.
        BuiltInEffects::addTo (engine.knownPlugins);

        if (auto xml = engine.knownPlugins.createXml())
        {
            appProperties.getUserSettings()->setValue (knownPluginsKey, xml.get());
            appProperties.saveIfNeeded();
        }

        return;
    }

    if (source == &engine.document || source == &engine.session)
    {
        if (source == &engine.document)
        {
            followRackThroughUndo();
            noticeUnrecordedEdits();
        }

        refreshTitle();
        commands.commandStatusChanged();
        return;
    }

    refreshOutputChoices();
    refreshInputChoices();
    commands.commandStatusChanged();
}

bool MainComponent::isRecording()
{
    const auto recorders = engine.getRecorders();
    return std::any_of (recorders.begin(), recorders.end(), [] (auto* r) { return r->isRecording(); });
}

void MainComponent::updateInputs()
{
    // Arming and track inputs can change at any time: keep the armed tracks' inputs on (not while
    // recording, when the recorders must stay as they are) and monitored when that is on.
    const auto state = engine.session.getState();
    std::vector<TrackInput> inputs;
    std::vector<std::pair<torq::uint32, TrackInput>> monitored;

    for (auto id : multitrack.getArmedTracks())
    {
        if (const auto* t = state->findTrack (id))
        {
            inputs.push_back (t->input);
            monitored.emplace_back (id, t->input);
        }
    }

    if (! isRecording())
    {
        if (const auto error = engine.setTrackInputs (inputs); error.isNotEmpty() && error != lastInputError)
            torq::Logger::writeToLog ("Track inputs: " + error);
        else if (error.isEmpty())
            lastInputError = {};
    }

    engine.setMonitoredTracks (inputMonitoring && multitrackMode ? monitored : std::vector<std::pair<torq::uint32, TrackInput>>());
}

void MainComponent::routeLiveMidi()
{
    // The selected track when it is an instrument track, else the track of the note clip in the
    // piano roll; a note sounding from the piano roll keeps its own track, and a recording the
    // track it began on.
    const auto state = engine.session.getState();
    const SessionTrack* target = nullptr;

    if (auditionTrack != 0)
        target = state->findTrack (auditionTrack);
    else if (multitrackMode && recordingNotes)
        target = state->findTrack (engine.getLiveMidi().getTrack());
    else if (multitrackMode)
    {
        const auto selected = multitrack.getSelectedTrack();

        if (torq::isPositiveAndBelow (selected, (int) state->tracks.size()) && state->tracks[(size_t) selected].isInstrument)
            target = &state->tracks[(size_t) selected];
        else if (const auto where = state->findNoteClip (multitrack.getSelectedNoteClip()); where.has_value())
            target = &state->tracks[(size_t) where->first];
    }

    // An instrument's window in front: what is played is for that instrument's track, whichever is
    // selected (not while a recording or a note from the piano roll holds its own), and with the
    // editor behind it too.
    if (auditionTrack == 0 && ! recordingNotes)
        for (auto* w : editorWindows)
            if (w->getKeys() != nullptr && w->isActiveWindow())
                for (auto& t : state->tracks)
                    if (engine.getTrackEffects().getInstrument (t.id) == &w->processor)
                        target = &t;

    engine.getLiveMidi().setTrack (target != nullptr ? target->id : 0u);

    // An instrument's window open: it may sound from its own keys, so the instruments keep running.
    for (auto* w : editorWindows)
        if (auto* p = dynamic_cast<torq::AudioPluginInstance*> (&w->processor); p != nullptr && TrackEffects::isInstrument (*p))
            engine.getLiveMidi().keepSounding();

    // The keyboard says what it plays, or why nothing.
    if (auto it = madePanels.find (Panels::keyboard); it != madePanels.end())
        if (auto* keyboard = dynamic_cast<MidiIn::KeyboardPanel*> (it->second.get()))
            keyboard->setStatus (! multitrackMode && target == nullptr ? torq::String ("Instruments play in the Multitrack view, or from their own windows.")
                                 : target == nullptr ? torq::String ("Select an instrument track to play its instrument.")
                                 : engine.getTrackEffects().getInstrument (target->id) == nullptr ? target->name + " has no instrument yet."
                                 : "Plays " + target->name + "'s instrument.");

    if (sequencePreview != nullptr)
        sequencePreview->refreshTarget();
}

void MainComponent::timerCallback()
{
    auto& player = engine.getPlayer();
    auto& recorder = engine.getRecorder();
    keepRecoveryCopy();
    keepLeftOff (false);

    // Live MIDI plays the instrument of the track being worked on; a note recording ends with playback.
    routeLiveMidi();

    if (recordingNotes && ! player.isPlaying())
        finishRecordingNotes();

    if (insideAudio != nullptr || insidePending)
    {
        const auto range = playRange();

        if ((insideAudio != nullptr && ! player.isPlaying()) || multitrackMode || engine.document.getVersion() != insideVersion)
            stopPlayingInside();
        else if ((range != insideRange || waveform.getSpectralBand() != insideBand || waveform.getSpectralShape() != insideShape)
                 && ! waveform.isMouseButtonDown())
        {
            // A new box or drawing while the inside of the old one plays (once the mouse has let
            // go of it): its own inside plays once it is processed, the old one's sound (nothing
            // outside its box) staying until then. A plain selection plays the file as it is.
            if (insideAudio != nullptr && ! range.isEmpty() && previewOwner == PreviewOwner::none
                && (! waveform.getSpectralShape().isEmpty() || ! waveform.getSpectralBand().isEmpty()))
                playInsideSpectral (range);
            else
                stopPlayingInside();
        }
    }

    updatePlaybackLoop();

    if (settingsWindow != nullptr)
        settingsWindow->getPanel().refresh();   // a setting changed from a menu shows at once

    updateInputs();

    if (multitrackMode)
    {
        const auto rate = engine.session.getSampleRate();
        if (isRecording() && recordingSession)
        {
            // The take so far, as it will land: what has come back through the input by now.
            const auto played = player.getPlayedFrame().load() - recordLatency;
            const auto end = punchOut >= 0 ? torq::jmin (played, punchOut) : played;
            multitrack.showRecording ({ punchIn, torq::jmax (punchIn, end) });

            // A loop records until it is stopped.
            if (! recordingLoop && rolls.isDone (played, punchOut, rate))
            {
                stopRecording();
                return;
            }
        }

        const bool patMode = player.getSoloPattern() != 0;
        const auto pos = (patMode && player.isPlaying()) ? player.getPatternPlayheadFrame()
                       : (player.isPlaying() ? player.getHeardFrame() : multitrack.getCursor());
        // Counting bars, the clock does too, as Cubase's (bar.beat.16th.tick).
        // The session's timecode, when it has one, in place of the app's time format.
        const auto state = engine.session.getState();
        const auto& timecode = state->timecode;
        const auto clock = multitrack.isShowingBars() ? Metronome::positionText (state->tempoMap(), pos) : TimeFormat::format (pos, rate, timecode);
        transportBar->update (player.isPlaying(), isRecording(), loopPlayback, (isRecording() ? "REC " : (patMode ? "PAT " : "")) + clock, patMode);
        const auto visible = multitrack.getVisibleFrames();
        selectionPanel.set (multitrack.getTimeSelection(), { (torq::int64) torq::jmax (0.0, visible.getStart()), (torq::int64) visible.getEnd() }, rate, timecode);

        torq::String clipText;

        if (const auto where = state->findClip (multitrack.getSelectedClip()))
        {
            const auto& clip = state->tracks[(size_t) where->first].clips[(size_t) where->second];
            clipText = clip.name + "  " + TimeFormat::format (clip.position, rate, timecode) + " - " + TimeFormat::format (clip.getEnd(), rate, timecode)
                       + "  (" + TimeFormat::format (clip.length, rate, timecode.withoutStart()) + ")";
        }

        selectionLabel.setText (clipText, torq::dontSendNotification);
        return;
    }

    const auto rate = engine.document.getSampleRate();

    if (recorder.isRecording())
    {
        // A punch-out stops by itself once the end of the range and the post-roll have come back through the input.
        if (rolls.isDone (player.getPlayedFrame().load() - recordLatency, punchOut, rate))
        {
            stopRecording();
            return;
        }

        transportBar->update (player.isPlaying(), true, loopPlayback, "REC " + formatTime (recorder.getRecordedFrames(), rate));
    }
    else
    {
        const auto pos = player.isPlaying() ? player.getHeardFrame() : waveform.getCursor();
        transportBar->update (player.isPlaying(), false, loopPlayback, insidePending ? torq::String ("Processing...") : formatTime (pos, rate));
    }

    // The view as far as the file goes; nothing to show without audio.
    const auto visible = waveform.getVisibleFrames();
    const auto length = engine.document.hasAudio() ? engine.document.getNumFrames() : (torq::int64) 0;
    selectionPanel.set (waveform.getSelection(),
                        { torq::jlimit ((torq::int64) 0, length, (torq::int64) visible.getStart()), torq::jlimit ((torq::int64) 0, length, (torq::int64) visible.getEnd()) },
                        rate);
    selectionLabel.setText ({}, torq::dontSendNotification);
}

void MainComponent::stopTransport()
{
    if (sequencePreview != nullptr && sequencePreview->getState() != SequencePreview::State::stopped)
        sequencePreview->stop();

    if (isRecording())
        stopRecording();
    else
        engine.getPlayer().pause();

    waveform.repaint();
    multitrack.repaint();
}

void MainComponent::refreshAskButton()
{
    // Ask Torq works on the file in the editor, or on the session in the multitrack view.
    const auto shown = Ai::Settings::load (*appProperties.getUserSettings()).enabled;
    askButton.setEnabled (multitrackMode || engine.document.hasAudio());

    if (shown != askButton.isVisible())
    {
        askButton.setVisible (shown);
        resized();
    }
}

void MainComponent::refreshTitle()
{
    refreshAskButton();

    if (const auto showBack = ! multitrackMode && isEditingClip(); showBack != backToClipButton.isVisible())
    {
        backToClipButton.setVisible (showBack);
        resized();
    }

    editorButton.setToggleState (! multitrackMode, torq::dontSendNotification);
    multitrackButton.setToggleState (multitrackMode, torq::dontSendNotification);

    if (multitrackMode)
    {
        auto& session = engine.session;
        const auto state = session.getState();
        const auto name = session.getFile() == torq::File() ? torq::String ("Untitled Session") : session.getFile().getFileName();
        fileLabel.setText ("Multitrack session: " + name + "  |  " + torq::String (state->sampleRate / 1000.0, 1) + " kHz, "
                               + torq::String ((int) state->tracks.size()) + (state->tracks.size() == 1 ? " track" : " tracks"),
                           torq::dontSendNotification);

        if (onTitleChanged != nullptr)
            onTitleChanged ((session.isDirty() ? "* " : "") + name + projectSuffix() + " - Torqwave");

        return;
    }

    auto& doc = engine.document;
    const auto editingClip = isEditingClip();
    const auto name = editingClip ? openFiles.nameAt (openFiles.getActiveIndex())
                    : doc.getFile() == torq::File() ? torq::String ("Untitled") : doc.getFile().getFileName();
    fileLabel.setText (editingClip ? "Editing a clip in place: " + name + "  |  Save puts it into the clip as a new take"
                     : doc.hasAudio() ? "Editing file: " + name + "  |  " + torq::String (doc.getSampleRate() / 1000.0, 1) + " kHz, "
                                          + torq::String (doc.getNumChannels()) + " ch, "
                                          + (doc.getSourceBitDepth() == 32 ? torq::String ("32-bit float")
                                                                            : torq::String (doc.getSourceBitDepth()) + "-bit")
                                      : torq::String(),
                       torq::dontSendNotification);

    if (sequenceRecorder.isRecording())
        fileLabel.setText (fileLabel.getText() + "  |  Recording a sequence: " + torq::String ((int) sequenceRecorder.steps().size())
                               + (sequenceRecorder.steps().size() == 1 ? " step" : " steps"),
                           torq::dontSendNotification);

    if (onTitleChanged != nullptr)
        onTitleChanged ((doc.isDirty() ? "* " : "") + name + projectSuffix() + " - Torqwave");
}

void MainComponent::refreshOutputChoices()
{
    outputPair.clear (torq::dontSendNotification);
    const auto names = engine.getDeviceOutputChannelNames();

    // Offer every adjacent pair, starting on odd channels (1/2, 3/4, ...) as interfaces label them.
    for (int ch = 0; ch < names.size(); ch += 2)
    {
        const auto label = ch + 1 < names.size() ? names[ch] + " / " + names[ch + 1] : names[ch] + " (mono)";
        outputPair.addItem (label, ch + 1);
    }

    outputPair.setSelectedId (engine.getOutputPair() + 1, torq::dontSendNotification);

    if (auto* device = engine.deviceManager.getCurrentAudioDevice())
    {
        deviceLabel.setText (device->getName()
                               + "  |  " + torq::String (device->getCurrentSampleRate() / 1000.0, 1) + " kHz"
                               + "  |  " + torq::String (device->getCurrentBufferSizeSamples()) + " samples"
                               + "  |  " + torq::String (device->getOutputLatencyInSamples()) + " out latency",
                             torq::dontSendNotification);
    }
    else
    {
        deviceLabel.setText (engine.isDeviceOpen() ? "No audio device" : "Opening the audio device", torq::dontSendNotification);
    }
}

void MainComponent::refreshInputChoices()
{
    inputChoice.clear (torq::dontSendNotification);
    inputChoice.addItem ("No input", noInputId);
    const auto names = engine.getDeviceInputChannelNames();

    for (int ch = 0; ch + 1 < names.size(); ch += 2)
        inputChoice.addItem (names[ch] + " / " + names[ch + 1], stereoInputBase + ch);

    inputChoice.addSeparator();

    for (int ch = 0; ch < names.size(); ++ch)
        inputChoice.addItem (names[ch] + " (mono)", monoInputBase + ch);

    const auto first = engine.getInputFirstChannel();
    const auto count = engine.getInputNumChannels();
    inputChoice.setSelectedId (count == 2 ? stereoInputBase + first : count == 1 ? monoInputBase + first : noInputId,
                               torq::dontSendNotification);
    inputChoice.setEnabled (! isRecording());
    inputMeter.setNumChannels (engine.getRecorder().isInputActive() ? count : 0);
}

//==============================================================================
void MainComponent::confirmDiscardChanges (std::function<void()> proceed)
{
    if (! engine.document.isDirty() || ! engine.document.hasAudio())
    {
        proceed();
        return;
    }

    askThreeWay ("Unsaved changes",
                 isEditingClip() ? "Put the changes to " + openFiles.nameAt (openFiles.getActiveIndex()) + " into the clip first, as a new take?"
                                 : "Save changes to " + engine.document.getFile().getFileName() + " first?",
                 "Save", "Don't Save",
                 [this, then = std::move (proceed)] (int result)
                 {
                     if (result == 2)
                     {
                         then();
                     }
                     else if (result == 1 && isEditingClip())
                     {
                         saveClipEdit ([then] (bool saved) { if (saved) then(); });
                     }
                     else if (result == 1)
                     {
                         const auto file = engine.document.getFile();
                         const auto depth = engine.document.getSourceBitDepth();

                         if (AudioFileIO::bitDepthsFor (file, engine.formatManager).contains (depth))
                             writeFile (file, depth, [then] (bool saved) { if (saved) then(); });
                         else
                             saveAs ([then] (bool saved) { if (saved) then(); });
                     }
                 });
}

void MainComponent::confirmQuit (std::function<void()> proceed)
{
    confirmAllFiles ([this, then = std::move (proceed)] { confirmDiscardSession (then); });
}

//==============================================================================
void MainComponent::setMultitrack (bool on)
{
    if (on == multitrackMode || isRecording())
        return;

    stopPreview();
    engine.getPlayer().pause();
    multitrackMode = on;
    engine.getPlayer().setMode (on ? DocumentPlayerProcessor::Mode::session : DocumentPlayerProcessor::Mode::document);
    engine.setRackInChain (! on);   // a session's master track has its master effects
    engine.useDeviceOutputs();
    waveform.setVisible (! on);
    multitrack.setVisible (on);
    overview.setVisible (on);
    editorPanel->resized();   // the file tabs show with the editor only
    rackView.setMasterBus (on);

    if (auto it = madePanels.find (Panels::history); it != madePanels.end())
        if (auto* history = dynamic_cast<UndoHistory*> (it->second.get()))
            history->refresh();   // the file's steps, or the session's
    refreshTitle();

    if (dock != nullptr)
        dock->repaint();   // the editor's tab is named for the mode

    timerCallback();
    commands.commandStatusChanged();
}

void MainComponent::confirmDiscardSession (std::function<void()> proceed)
{
    auto& session = engine.session;

    if (! session.isDirty() || session.getState()->tracks.empty())
    {
        proceed();
        return;
    }

    const auto name = session.getFile() == torq::File() ? torq::String ("the session") : session.getFile().getFileName();
    askThreeWay ("Unsaved session", "Save changes to " + name + " first?", "Save", "Don't Save",
                 [this, then = std::move (proceed)] (int result)
                 {
                     if (result == 2)
                         then();
                     else if (result == 1)
                         saveSession ([then] (bool saved) { if (saved) then(); });
                 });
}

void MainComponent::newSession()
{
    engine.getPlayer().pause();
    auto empty = SessionState::newEmpty (engine.deviceManager.getCurrentAudioDevice() != nullptr
                                             ? engine.deviceManager.getCurrentAudioDevice()->getCurrentSampleRate()
                                             : engine.session.getSampleRate());
    engine.clearTrackEffects();
    engine.session.reset (std::move (empty), {});
    engine.session.ensureMaster();   // every session has a master track
    multitrack.setCursor (0);
    setMultitrack (true);
    refreshTitle();
}

void MainComponent::chooseSession()
{
    chooser = std::make_unique<torq::FileChooser> ("Open session", engine.session.getFile().getParentDirectory(), "*.tqsession;*.sbsession");
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
                          {
                              if (fc.getResult().existsAsFile())
                                  openSession (fc.getResult());
                          });
}

void MainComponent::openSession (const torq::File& file, std::optional<torq::File> as, const torq::XmlElement* rack)
{
    auto loaded = SessionFile::load (file, engine.formatManager);

    if (loaded.error.isNotEmpty())
    {
        showError ("Can't open session", loaded.error);
        return;
    }

    // A session from before master tracks: its master gets the rack's effects, which played on
    // its whole mix until now, and 0 dB.
    auto movedRack = false;

    if (loaded.state.findMaster() == nullptr)
        if (auto effects = rack != nullptr ? std::make_unique<torq::XmlElement> (*rack) : engine.createRackXml();
            effects != nullptr && effects->getNumChildElements() > 0)
        {
            effects->setTagName ("EFFECTS");
            loaded.effects[loaded.state.addMaster().id] = std::move (effects);
            movedRack = true;
        }

    engine.getPlayer().pause();
    engine.clearTrackEffects();
    engine.session.reset (std::move (loaded.state), as.value_or (file));
    engine.session.ensureMaster();   // every session has a master track

    if (as.has_value() || movedRack)
        engine.session.markUnsaved();

    multitrack.setCursor (0);
    setMultitrack (true);
    multitrack.zoomToFit();
    if (engine.session.getState()->spatial && dock != nullptr)
        dock->show (Panels::spatial);
    refreshTitle();

    // A recovered copy isn't a file the user opened.
    if (! as.has_value())
        noteRecent (file);

    if (! loaded.missing.isEmpty())
        showError ("Missing audio", "These files could not be read, so their clips were left out:\n\n"
                                        + loaded.missing.joinIntoString ("\n"));

    engine.loadTrackEffects (std::move (loaded.effects), [this] (const torq::String& errors)
    {
        engine.session.sendChangeMessage();   // the track headers show the effects

        if (errors.isNotEmpty())
            showError ("Track effects", "Some track effects could not be loaded:\n\n" + errors);
    });
}

void MainComponent::chooseFlpProject()
{
    const auto start = engine.session.getFile() != torq::File()
                           ? engine.session.getFile().getParentDirectory()
                           : torq::File::getSpecialLocation (torq::File::userMusicDirectory);

    chooser = std::make_unique<torq::FileChooser> ("Import FL Studio project", start, "*.flp;*.zip");
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
                          {
                              const auto file = fc.getResult();
                              if (file.existsAsFile())
                                  confirmDiscardSession ([this, file] { importFlpProject (file); });
                          });
}

void MainComponent::importFlpProject (const torq::File& file)
{
    if (! file.existsAsFile())
        return;

    if (isRecording())
    {
        showError ("Can't import FL Studio project", "Stop recording first.");
        return;
    }

    const auto preview = FlpImport::inspectFile (file);
    if (! preview.ok())
    {
        showError ("Can't import FL Studio project", preview.error);
        return;
    }

    FlpImport::Options defaultOpts;
    if (preview.arrangementNames.size() <= 1)
    {
        importFlpProjectWithOptions (file, defaultOpts);
        return;
    }

    torq::String projectLabel = preview.title.isNotEmpty() ? preview.title : file.getFileName();
    if (preview.flVersion.isNotEmpty())
        projectLabel << " (FL Studio " << preview.flVersion << ")";

    const auto message = projectLabel + " contains "
                       + torq::String (preview.arrangementNames.size())
                       + " playlist arrangements. Choose which arrangement to import.";

    auto* box = new torq::AlertWindow ("Import FL Studio Project", message, torq::MessageBoxIconType::NoIcon, this);

    torq::StringArray arrangementChoices;
    for (int i = 0; i < preview.arrangementNames.size(); ++i)
    {
        const auto name = preview.arrangementNames[i].trim();
        arrangementChoices.add (torq::String (i + 1) + ". "
                                + (name.isNotEmpty() ? name : ("Arrangement " + torq::String (i + 1))));
    }
    const int allArrangementsIndex = arrangementChoices.size();
    arrangementChoices.add ("All Arrangements (as Arranger Sections)");

    box->addComboBox ("arrangement", arrangementChoices, "Arrangement");
    const int defaultIndex = torq::jlimit (0, preview.arrangementNames.size() - 1, preview.activeArrangement);
    if (auto* combo = box->getComboBoxComponent ("arrangement"))
        combo->setSelectedItemIndex (defaultIndex, torq::dontSendNotification);

    auto slidesToggle = std::make_shared<torq::ToggleButton> ("Convert monophonic slide notes to Pitch Bend");
    slidesToggle->setSize (388, 24);
    slidesToggle->setToggleState (true, torq::dontSendNotification);
    box->addCustomComponent (slidesToggle.get());

    box->addButton ("Import", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create (
        [safe = torq::Component::SafePointer<MainComponent> (this),
         box, file, slidesToggle, defaultIndex, allArrangementsIndex] (int result)
        {
            if (result != 1 || safe == nullptr)
                return;

            FlpImport::Options opts;
            int selected = defaultIndex;
            if (auto* combo = box->getComboBoxComponent ("arrangement"))
                selected = combo->getSelectedItemIndex();

            if (selected == allArrangementsIndex)
                opts.arrangementIndex = -2;
            else if (selected >= 0 && selected < allArrangementsIndex)
                opts.arrangementIndex = selected;
            else
                opts.arrangementIndex = -1;

            opts.convertMonophonicSlides = slidesToggle->getToggleState();
            safe->importFlpProjectWithOptions (file, opts);
        }), true);
}

void MainComponent::importFlpProjectWithOptions (const torq::File& file, const FlpImport::Options& opts)
{
    if (! file.existsAsFile())
        return;

    if (isRecording())
    {
        showError ("Can't import FL Studio project", "Stop recording first.");
        return;
    }

    auto effectiveOpts = opts;
    const auto rate = engine.session.getSampleRate();
    effectiveOpts.sampleRate = rate > 0.0 ? rate : 48000.0;
    effectiveOpts.knownPlugins = &engine.knownPlugins;

    auto result = FlpImport::importFile (file, engine.formatManager, effectiveOpts);

    if (! result.ok())
    {
        showError ("Can't import FL Studio project", result.loaded.error);
        return;
    }

    engine.getPlayer().pause();
    engine.clearTrackEffects();
    engine.session.reset (std::move (result.loaded.state), torq::File());
    engine.session.ensureMaster();
    engine.session.markUnsaved();

    multitrack.setCursor (0);
    setMultitrack (true);
    multitrack.zoomToFit();
    refreshTitle();

    engine.loadTrackEffects (std::move (result.loaded.effects), [this] (const torq::String& errors)
    {
        engine.session.sendChangeMessage();   // the track headers show the effects

        if (errors.isNotEmpty())
            showError ("Track effects", "Some track effects could not be loaded:\n\n" + errors);
    });

    showFlpImportReport (std::move (result.report), file);
}

void MainComponent::showFlpImportReport (FlpImport::Report report, const torq::File& sourceFile, const torq::String& statusBanner)
{
    auto reportPtr = std::make_shared<FlpImport::Report> (std::move (report));
    const auto summary = reportPtr->summaryText();

    const auto subtitle = statusBanner.isNotEmpty()
                              ? statusBanner
                              : (sourceFile != torq::File()
                                     ? "Imported " + sourceFile.getFileName() + " into an unsaved session. Save as a Torqwave session (.tqsession) to keep your changes."
                                     : torq::String ("Imported into an unsaved session. Save as a Torqwave session (.tqsession) to keep your changes."));

    auto* box = new torq::AlertWindow ("FL Studio Import Report", subtitle, torq::MessageBoxIconType::NoIcon, this);
    auto text = std::make_shared<torq::TextEditor>();
    text->setMultiLine (true);
    text->setReadOnly (true);
    text->setScrollbarsShown (true);
    text->setText (summary, false);
    text->setSize (560, 320);
    box->addCustomComponent (text.get());

    if (! reportPtr->missingSamples.isEmpty())
        box->addButton ("Locate Missing Samples...", 2);

    box->addButton ("Save Report...", 1);
    box->addButton ("OK", 0, torq::KeyPress (torq::KeyPress::returnKey), torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create (
        [safe = torq::Component::SafePointer<MainComponent> (this), text, reportPtr, summary, sourceFile] (int result)
        {
            if (safe == nullptr)
                return;

            if (result == 1)
            {
                const auto start = sourceFile != torq::File()
                                       ? sourceFile.getSiblingFile (sourceFile.getFileNameWithoutExtension() + " Import Report.txt")
                                       : torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile ("FL Studio Import Report.txt");
                safe->chooser = std::make_unique<torq::FileChooser> ("Save FL Studio import report", start, "*.txt");
                safe->chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                                                | torq::FileBrowserComponent::warnAboutOverwriting,
                                            [summary] (const torq::FileChooser& fc)
                                            {
                                                const auto file = fc.getResult();

                                                if (file != torq::File() && ! file.replaceWithText (summary + "\n"))
                                                    showError ("FL Studio Import Report", "Could not write " + file.getFullPathName());
                                            });
                return;
            }

            if (result == 2)
            {
                const auto start = sourceFile != torq::File() && sourceFile.getParentDirectory().isDirectory()
                                       ? sourceFile.getParentDirectory()
                                       : torq::File::getSpecialLocation (torq::File::userMusicDirectory);
                safe->chooser = std::make_unique<torq::FileChooser> ("Locate Missing FL Studio Samples", start);
                safe->chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectDirectories,
                                            [safe, reportPtr, sourceFile] (const torq::FileChooser& fc)
                                            {
                                                if (safe == nullptr)
                                                    return;

                                                const auto chosenFolder = fc.getResult();
                                                if (! chosenFolder.isDirectory())
                                                    return;

                                                auto next = *safe->engine.session.getState();
                                                const auto relinked = FlpImport::relinkMissingSamples (next,
                                                                                                       safe->engine.getTrackEffects(),
                                                                                                       safe->engine.formatManager,
                                                                                                       chosenFolder,
                                                                                                       *reportPtr);

                                                if (relinked.clipsRelinked > 0)
                                                    safe->engine.session.apply (std::move (next), "Relink FL Studio samples");

                                                if (relinked.samplerZonesRelinked > 0)
                                                {
                                                    safe->engine.session.markEffectsChanged();
                                                    safe->engine.session.sendChangeMessage();
                                                }

                                                torq::String status;
                                                const int totalRelinked = relinked.clipsRelinked + relinked.samplerZonesRelinked;
                                                if (totalRelinked > 0)
                                                {
                                                    torq::StringArray parts;
                                                    if (relinked.clipsRelinked > 0)
                                                        parts.add (torq::String (relinked.clipsRelinked)
                                                                   + (relinked.clipsRelinked == 1 ? " audio clip" : " audio clips"));
                                                    if (relinked.samplerZonesRelinked > 0)
                                                        parts.add (torq::String (relinked.samplerZonesRelinked)
                                                                   + (relinked.samplerZonesRelinked == 1 ? " sampler zone" : " sampler zones"));

                                                    status = "Relinked " + parts.joinIntoString (" and ")
                                                           + " from " + chosenFolder.getFileName() + ".";
                                                    if (relinked.stillMissing.isEmpty())
                                                        status << " All missing samples resolved.";
                                                    else
                                                        status << " " << torq::String (relinked.stillMissing.size())
                                                               << (relinked.stillMissing.size() == 1 ? " sample still missing." : " samples still missing.");
                                                }
                                                else
                                                {
                                                    status = "No matching samples found in " + chosenFolder.getFileName() + ".";
                                                    if (! relinked.stillMissing.isEmpty())
                                                        status << " " << torq::String (relinked.stillMissing.size())
                                                               << (relinked.stillMissing.size() == 1 ? " sample still missing." : " samples still missing.");
                                                }

                                                safe->showFlpImportReport (*reportPtr, sourceFile, status);
                                            });
            }
        }), true);
}

bool MainComponent::isInterestedInFileDrag (const torq::StringArray& files)
{
    if (isRecording() || backgroundJob != nullptr)
        return false;

    for (const auto& path : files)
        if (isFlpProjectFile (torq::File (path)))
            return true;

    return false;
}

void MainComponent::filesDropped (const torq::StringArray& files, int, int)
{
    if (isRecording() || backgroundJob != nullptr)
        return;

    for (const auto& path : files)
    {
        const torq::File file (path);
        if (isFlpProjectFile (file))
        {
            confirmDiscardSession ([this, file] { importFlpProject (file); });
            return;
        }
    }
}

void MainComponent::saveSession (std::function<void (bool)> done)
{
    const auto file = engine.session.getFile();

    if (file == torq::File())
    {
        saveSessionAs (std::move (done));
        return;
    }

    const auto error = SessionFile::save (*engine.session.getState(), file, [this] (torq::uint32 id) { return engine.getTrackEffects().createXml (id); });

    if (error.isNotEmpty())
    {
        showError ("Save Session", error);
    }
    else
    {
        engine.session.markSaved (file);
        noteRecent (file);
    }

    if (done != nullptr)
        done (error.isEmpty());
}

void MainComponent::chooseMixDownFile()
{
    const auto session = engine.session.getFile();
    const auto suggested = session != torq::File() ? session.withFileExtension ("wav")
                                                   : torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile ("Mixdown.wav");

    chooser = std::make_unique<torq::FileChooser> ("Mix down to", suggested, "*.wav;*.aif;*.aiff;*.flac");
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const torq::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == torq::File())
                                  return;

                              if (! file.hasFileExtension ("wav;aif;aiff;flac"))
                                  file = file.withFileExtension ("wav");

                              askForMixDownFormat (file);
                          });
}

void MainComponent::askForMixDownFormat (const torq::File& file)
{
    const auto depths = AudioFileIO::bitDepthsFor (file, engine.formatManager);

    if (depths.isEmpty())
    {
        showError ("Mix Down", "Torqwave can't write " + file.getFileExtension() + " files.");
        return;
    }

    // The time range if there is one, otherwise the whole session from its start.
    const auto timeRange = multitrack.getTimeSelection();
    const auto range = ! timeRange.isEmpty() ? timeRange : torq::Range<torq::int64> (0, engine.session.getState()->getLength());
    const auto rate = engine.session.getSampleRate();
    const auto seconds = [rate] (torq::int64 frame) { return torq::String ((double) frame / rate, 2) + " s"; };
    const auto what = ! timeRange.isEmpty() ? "the time range, " + seconds (range.getStart()) + " to " + seconds (range.getEnd())
                                            : "the whole session, " + seconds (range.getLength());

    auto* box = new torq::AlertWindow ("Mix Down", "Mixes " + what + ", as it plays, to " + file.getFileName() + ".",
                                       torq::MessageBoxIconType::NoIcon);
    torq::StringArray names;

    for (auto d : depths)
        names.add (d == 32 ? torq::String ("32-bit float") : torq::String (d) + "-bit (dithered)");

    box->addComboBox ("depth", names, "Sample format");
    box->getComboBoxComponent ("depth")->setSelectedItemIndex (0);

    // Effects such as reverbs ring on past the last clip: the tail keeps that.
    const std::array<double, 5> tails { 0.0, 1.0, 2.0, 5.0, 10.0 };
    box->addComboBox ("tail", { "None", "1 s", "2 s", "5 s", "10 s" }, "Tail after the end");
    box->getComboBoxComponent ("tail")->setSelectedItemIndex (0);

    // Loudness: as mixed, or brought to a delivery spec (as Meet Delivery Spec does), with its report.
    box->addComboBox ("loudness", loudnessChoices(), "Loudness");
    box->getComboBoxComponent ("loudness")->setSelectedItemIndex (0);
    box->addButton ("Mix Down", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create (
        [this, box, file, depths, range, rate, tails] (int result)
        {
            if (result != 1)
                return;

            const auto depth = depths[box->getComboBoxComponent ("depth")->getSelectedItemIndex()];
            const auto tail = (torq::int64) std::llround (tails[(size_t) box->getComboBoxComponent ("tail")->getSelectedItemIndex()] * rate);
            mixDown (file, depth, range.withEnd (range.getEnd() + tail), loudnessChoice (box->getComboBoxComponent ("loudness")->getSelectedItemIndex()));
        }), true);
}

void MainComponent::chooseExportAdmBwfFile (bool ituBs2076Profile)
{
    const auto session = engine.session.getFile();
    const auto extSuffix = ituBs2076Profile ? "itu-adm.wav" : "adm.wav";
    const auto defaultName = ituBs2076Profile ? "SpatialMaster-ITU-ADM.wav" : "SpatialMaster-ADM.wav";
    const auto suggested = session != torq::File() ? session.withFileExtension (extSuffix)
                                                   : torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile (defaultName);
    const auto dialogTitle = ituBs2076Profile
        ? "Export ADM BWF (ITU-R BS.2076-3 / BW64)"
        : "Export ADM BWF (Dolby Atmos Profile v1.1)";

    chooser = std::make_unique<torq::FileChooser> (dialogTitle, suggested, "*.wav");
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [this, ituBs2076Profile] (const torq::FileChooser& fc)
                          {
                              auto file = fc.getResult();
                              if (file == torq::File())
                                  return;
                              if (! file.hasFileExtension ("wav"))
                                  file = file.withFileExtension ("wav");

                              const auto state = engine.session.getState();
                              const auto timeRange = multitrack.getTimeSelection();
                              const auto range = ! timeRange.isEmpty() ? timeRange : torq::Range<torq::int64> (0, state->getLength());
                              const auto rate = engine.session.getSampleRate();

                              auto effects = std::make_shared<std::map<torq::uint32, std::unique_ptr<torq::XmlElement>>>();
                              for (auto& track : state->tracks)
                                  if (auto xml = engine.getTrackEffects().createXml (track.id))
                                      (*effects)[track.id] = std::move (xml);

                              auto inserts = std::make_shared<TrackEffects>();
                              auto res = std::make_shared<AdmBwf::ExportResult>();

                              backgroundJob = std::make_unique<BackgroundJob> (*this, "Exporting ADM BWF...",
                                  [this, state, rate, effects, inserts, res, file, range, ituBs2076Profile] (const std::function<bool (float)>& progress)
                                  {
                                      OfflineRender::loadTrackEffects (*effects, engine.pluginFormatManager, rate, *inserts);
                                      AdmBwf::ExportOptions opts;
                                      opts.programmeName = file.getFileNameWithoutExtension();
                                      opts.profile = ituBs2076Profile ? AdmBwf::ExportProfile::ituBs2076_3 : AdmBwf::ExportProfile::dolbyAtmosV1_1;
                                      opts.useBw64Header = ituBs2076Profile;
                                      opts.targetSampleRate = (int) std::llround (rate) == 96000 ? 96000 : 48000;
                                      if (state->timecode.isSet())
                                      {
                                          const auto realFrames = TimeFormat::isDropFrame (state->timecode.rate)
                                              ? TimeFormat::fromDropFrameCount (state->timecode.start)
                                              : state->timecode.start;
                                          const double fps = TimeFormat::framesPerSecond (state->timecode.rate);
                                          const double startSec = (fps > 0.0 ? (double) realFrames / fps : 0.0)
                                                                + (rate > 0.0 ? (double) range.getStart() / rate : 0.0);
                                          if (startSec > 0.0)
                                              opts.timeReferenceSamples = (uint64_t) std::llround (startSec * (double) opts.targetSampleRate);
                                      }
                                      else if (range.getStart() > 0 && rate > 0.0)
                                      {
                                          opts.timeReferenceSamples = (uint64_t) std::llround (((double) range.getStart() / rate) * (double) opts.targetSampleRate);
                                      }
                                      *res = AdmBwf::exportSession (*state, range, file, opts, inserts.get(), progress);
                                      return res->error != "Export cancelled.";
                                  },
                                  [this, res, file, ituBs2076Profile]
                                  {
                                      if (res->error.isNotEmpty())
                                      {
                                          showError ("Export ADM BWF", res->error);
                                          return;
                                      }
                                      const torq::String profileStr = ituBs2076Profile
                                          ? "ITU-R BS.2076-3 / BS.2094-2 (BW64 >= 4 GiB)"
                                          : "Dolby Atmos Master ADM Profile v1.1 (BS.2076-0, RF64 >= 4 GiB)";
                                      const torq::String lufsStr = std::isfinite (res->integratedLoudness)
                                          ? (torq::String (res->integratedLoudness, 1) + " LKFS") : "-inf LKFS";
                                      const torq::String tpStr = std::isfinite (res->maxTruePeak)
                                          ? (torq::String (res->maxTruePeak, 1) + " dBTP") : "-inf dBTP";
                                      const torq::String qcStr = res->meetsAtmosLoudnessSpec
                                          ? "PASS (<= -18.0 LKFS and <= -1.0 dBTP)"
                                          : "OVER TARGET (exceeds -18.0 LKFS or -1.0 dBTP)";
                                      const torq::String layoutStr = res->loudnessLayout.isNotEmpty()
                                          ? res->loudnessLayout : "5.1 (ITU-R BS.2051 System B)";
                                      const torq::String rendererStr = res->loudnessRenderer.isNotEmpty()
                                          ? res->loudnessRenderer : "Torqwave SpatialRenderer";
                                      const torq::String rateNote = (res->sampleRate == 96000 && ! ituBs2076Profile)
                                          ? "\nNote: Exported at 96 kHz (matching session); Dolby Atmos Music streaming delivery typically requires 48 kHz / 24-bit."
                                          : "";
                                      torq::AlertWindow::showMessageBoxAsync (
                                          res->meetsAtmosLoudnessSpec ? torq::MessageBoxIconType::InfoIcon : torq::MessageBoxIconType::WarningIcon,
                                          "ADM BWF Export Complete",
                                          file.getFileName() + "\n"
                                          + "Profile: " + profileStr + "\n"
                                          + torq::String (res->numChannels) + " ch @ " + torq::String (res->sampleRate) + " Hz / 24-bit"
                                          + " (7.1.2 bed + " + torq::String (res->numObjectTracks) + " object tracks)\n"
                                          + "Loudness QC (" + layoutStr + ", " + rendererStr + "): " + lufsStr + " | True Peak: " + tpStr + "\n"
                                          + "Delivery target: " + qcStr + rateNote + "\n"
                                          + "Note: Independent clean-room ADM BWF writer (not Dolby-certified; no proprietary <dbmd> chunk).");
                                  });
                              backgroundJob->launchThread();
                              commands.commandStatusChanged();
                          });
}

void MainComponent::chooseImportAdmBwfFile()
{
    const auto start = engine.session.getFile() != torq::File()
                           ? engine.session.getFile().getParentDirectory()
                           : torq::File::getSpecialLocation (torq::File::userMusicDirectory);

    chooser = std::make_unique<torq::FileChooser> ("Import ADM BWF (.wav / .bw64) Master", start, "*.wav;*.bw64");
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
                          {
                              const auto file = fc.getResult();
                              if (file == torq::File())
                                  return;

                              auto imported = std::make_shared<AdmBwf::ImportedSession>();
                              backgroundJob = std::make_unique<BackgroundJob> (*this, "Importing ADM BWF...",
                                  [imported, file] (const std::function<bool (float)>& progress)
                                  {
                                      *imported = AdmBwf::importFile (file, progress);
                                      return imported->error != "Import cancelled.";
                                  },
                                  [this, imported, file]
                                  {
                                      if (imported->error.isNotEmpty())
                                      {
                                          showError ("Import ADM BWF", imported->error);
                                          return;
                                      }
                                      engine.session.reset (std::move (imported->state), {});
                                      setMultitrack (true);
                                      dock->show (Panels::spatial);
                                  });
                              backgroundJob->launchThread();
                              commands.commandStatusChanged();
                          });
}

void MainComponent::duplicateTrack()
{
    const auto state = engine.session.getState();
    const auto index = multitrack.getSelectedTrack();

    if (! torq::isPositiveAndBelow (index, (int) state->tracks.size()))
        return;

    // The copy's effects load after it lands, from the source's chain as a session file holds it.
    auto effects = engine.getTrackEffects().createXml (state->tracks[(size_t) index].id);
    const auto copy = multitrack.duplicateSelectedTrack();

    if (copy == 0 || effects == nullptr)
        return;

    engine.session.markEffectsChanged();
    engine.loadTrackEffects ({ { copy, std::shared_ptr<torq::XmlElement> (std::move (effects)) } }, [this] (const torq::String& errors)
    {
        engine.session.sendChangeMessage();   // the track headers show the effects

        if (errors.isNotEmpty())
            showError ("Track effects", "Some of the track's effects could not be copied:\n\n" + errors);
    });
}

void MainComponent::chooseTrackTemplateToSave()
{
    const auto state = engine.session.getState();
    const auto index = multitrack.getSelectedTrack();

    if (! torq::isPositiveAndBelow (index, (int) state->tracks.size()))
        return;

    const auto trackId = state->tracks[(size_t) index].id;
    const auto suggested = torq::File::getSpecialLocation (torq::File::userMusicDirectory)
                               .getChildFile (torq::File::createLegalFileName (state->tracks[(size_t) index].name) + TrackTemplate::extension);

    chooser = std::make_unique<torq::FileChooser> ("Save track template", suggested, torq::String ("*") + TrackTemplate::extension);
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [this, trackId] (const torq::FileChooser& fc)
                          {
                              if (fc.getResult() == torq::File())
                                  return;

                              const auto file = fc.getResult().withFileExtension (TrackTemplate::extension);

                              const auto xml = TrackTemplate::create (*engine.session.getState(), trackId, engine.getTrackEffects().createXml (trackId));

                              if (xml == nullptr || ! xml->writeTo (file))
                                  showError ("Save Track as Template", "Could not write " + file.getFullPathName());
                          });
}

torq::AudioPluginInstance* MainComponent::selectedInstrument() const
{
    const auto state = engine.session.getState();
    const auto index = multitrack.getSelectedTrack();

    if (! torq::isPositiveAndBelow (index, (int) state->tracks.size()) || ! state->tracks[(size_t) index].isInstrument)
        return nullptr;

    return engine.getTrackEffects().getInstrument (state->tracks[(size_t) index].id);
}

void MainComponent::showSaveInstrumentPreset()
{
    auto* instrument = selectedInstrument();

    if (instrument == nullptr)
        return;

    const auto description = instrument->getPluginDescription();
    const auto saved = InstrumentPresets::userStore().getNames (description);
    auto* box = new torq::AlertWindow ("Save Instrument Preset",
                                       "Save " + description.name + " as it sounds now, kit and settings, to choose again by name. "
                                       + (saved.isEmpty() ? torq::String ("No presets are saved for it yet.")
                                                          : "Saved: " + saved.joinIntoString (", ") + ". The same name replaces one."),
                                       torq::MessageBoxIconType::NoIcon);
    box->addTextEditor ("name", "", "Name");
    box->addButton ("Save", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, description] (int result)
    {
        if (result != 1)
            return;

        const auto name = box->getTextEditorContents ("name").trim();
        auto* current = selectedInstrument();

        if (name.isEmpty())
        {
            showError ("Save Instrument Preset", "The preset needs a name.");
            return;
        }

        if (current == nullptr || current->getPluginDescription().createIdentifierString() != description.createIdentifierString())
        {
            showError ("Save Instrument Preset", "The selected track no longer plays " + description.name + ".");
            return;
        }

        torq::MemoryBlock state;
        current->getStateInformation (state);

        if (! InstrumentPresets::userStore().save (description, name, state))
            showError ("Save Instrument Preset", "Couldn't write the preset into " + InstrumentPresets::userStore().getFolder().getFullPathName() + ".");
    }), true);
}

void MainComponent::chooseTrackTemplateToAdd()
{
    chooser = std::make_unique<torq::FileChooser> ("Add track from template", torq::File::getSpecialLocation (torq::File::userMusicDirectory),
                                                   torq::String ("*") + TrackTemplate::extension);
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
                          {
                              const auto file = fc.getResult();

                              if (file == torq::File())
                                  return;

                              const auto xml = torq::XmlDocument::parse (file);
                              auto next = *engine.session.getState();
                              const auto added = xml != nullptr ? TrackTemplate::add (next, *xml) : TrackTemplate::Added {};

                              if (added.trackId == 0)
                              {
                                  showError ("Add Track from Template", file.getFileName() + " is not a track template.");
                                  return;
                              }

                              engine.session.apply (std::move (next), "Add Track from Template");

                              if (! added.missingBuses.isEmpty())
                                  showError ("Add Track from Template", "This session has no bus called " + added.missingBuses.joinIntoString (", ")
                                                                            + ", so the track doesn't send there.");

                              if (added.effects == nullptr)
                                  return;

                              engine.session.markEffectsChanged();
                              engine.loadTrackEffects ({ { added.trackId, added.effects } }, [this] (const torq::String& errors)
                              {
                                  engine.session.sendChangeMessage();   // the track headers show the effects

                                  if (errors.isNotEmpty())
                                      showError ("Track effects", "Some of the template's effects could not be loaded:\n\n" + errors);
                              });
                          });
}

void MainComponent::chooseMarkersCsv()
{
    // Taken now: what is shown when the command is chosen.
    const auto markers = multitrackMode ? engine.session.getState()->markers : engine.document.getMarkers();
    const auto rate = multitrackMode ? engine.session.getState()->sampleRate : engine.document.getSampleRate();
    const auto from = multitrackMode ? engine.session.getFile() : engine.document.getFile();
    const auto start = from != torq::File() ? from.getSiblingFile (from.getFileNameWithoutExtension() + " Markers.csv")
                                            : torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile ("Markers.csv");
    chooser = std::make_unique<torq::FileChooser> ("Export markers as CSV", start, "*.csv");
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [markers, rate] (const torq::FileChooser& fc)
                          {
                              const auto file = fc.getResult();

                              if (file != torq::File() && ! file.replaceWithText (MarkerEdits::toCsv (markers, rate)))
                                  showError ("Export Markers", "Couldn't write " + file.getFullPathName() + ".");
                          });
}

void MainComponent::chooseMarkersToImport()
{
    const auto from = multitrackMode ? engine.session.getFile() : engine.document.getFile();
    chooser = std::make_unique<torq::FileChooser> ("Import markers from CSV", from != torq::File() ? from.getParentDirectory()
                                                                                                 : torq::File::getSpecialLocation (torq::File::userMusicDirectory),
                                                   "*.csv");
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
                          {
                              if (const auto file = fc.getResult(); file != torq::File())
                                  importMarkers (file.loadFileAsString(), file.getFileName());
                          });
}

void MainComponent::importMarkers (const torq::String& csv, const torq::String& fileName)
{
    const auto rate = multitrackMode ? engine.session.getSampleRate() : engine.document.getSampleRate();
    const auto length = multitrackMode ? std::numeric_limits<torq::int64>::max() : engine.document.getNumFrames();
    const auto read = MarkerEdits::fromCsv (csv, rate, length);

    if (! read)
    {
        showError ("Import Markers", fileName + " is not a marker list written by Export Markers as CSV.");
        return;
    }

    if (multitrackMode)
    {
        auto next = *engine.session.getState();

        if (MarkerEdits::merge (next.markers, *read) > 0)
            engine.session.apply (std::move (next), "Import Markers");
    }
    else
    {
        auto markers = engine.document.getMarkers();

        if (MarkerEdits::merge (markers, *read) > 0)
            engine.document.setMarkers (std::move (markers), "Import Markers");
    }
}

void MainComponent::chooseClipsCsv()
{
    // Taken now: the session as it is when the command is chosen.
    const auto csv = ClipList::toCsv (*engine.session.getState());
    const auto from = engine.session.getFile();
    const auto start = from != torq::File() ? from.getSiblingFile (from.getFileNameWithoutExtension() + " Clips.csv")
                                            : torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile ("Clips.csv");
    chooser = std::make_unique<torq::FileChooser> ("Export clip list as CSV", start, "*.csv");
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [csv] (const torq::FileChooser& fc)
                          {
                              const auto file = fc.getResult();

                              if (file != torq::File() && ! file.replaceWithText (csv))
                                  showError ("Export Clip List", "Couldn't write " + file.getFullPathName() + ".");
                          });
}

void MainComponent::showTransposeNotesDialog()
{
    auto* box = new torq::AlertWindow ("Transpose Notes", "Move the notes of the selected note clips up or down, in semitones (12 an octave).",
                                       torq::MessageBoxIconType::NoIcon);
    box->addTextEditor ("semitones", "0", "Semitones (-48 to 48)");
    box->getTextEditor ("semitones")->setInputRestrictions (3, "-0123456789");
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        if (result != 1)
            return;

        const auto semitones = box->getTextEditorContents ("semitones").trim().getIntValue();

        if (semitones < -48 || semitones > 48)
        {
            showError ("Transpose Notes", "The transpose must be from -48 to 48 semitones.");
            return;
        }

        multitrack.transposeSelectedNotes (semitones);
    }), true);
}

void MainComponent::showNoteVelocityDialog()
{
    auto* box = new torq::AlertWindow ("Note Velocity", "Give every note of the selected note clips a velocity, or leave that blank and scale the velocities they have.",
                                       torq::MessageBoxIconType::NoIcon);
    box->addTextEditor ("velocity", "", "Set to (1 to 127)");
    box->addTextEditor ("scale", "100", "Or scale by (%)");
    box->getTextEditor ("velocity")->setInputRestrictions (3, "0123456789");
    box->getTextEditor ("scale")->setInputRestrictions (6, ".0123456789");
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        if (result != 1)
            return;

        const auto velocity = box->getTextEditorContents ("velocity").trim();
        const auto scale = box->getTextEditorContents ("scale").trim().getDoubleValue();

        if (velocity.isNotEmpty())
        {
            if (velocity.getIntValue() < 1 || velocity.getIntValue() > 127)
            {
                showError ("Note Velocity", "The velocity must be from 1 to 127.");
                return;
            }

            multitrack.setSelectedNotesVelocity (velocity.getIntValue(), 1.0);
            return;
        }

        if (scale <= 0.0 || scale > 1000.0)
        {
            showError ("Note Velocity", "The scale must be above 0 and up to 1000 percent.");
            return;
        }

        multitrack.setSelectedNotesVelocity (0, scale / 100.0);
    }), true);
}

void MainComponent::showQuantizeNotesDialog()
{
    auto* box = new torq::AlertWindow ("Quantize Notes", "Move the selected note clips' notes toward the nearest line of a grid of the beat. "
                                       "Swing moves every second line of a 1/2 or 1/4 beat grid later; strength sets how far notes go.",
                                       torq::MessageBoxIconType::NoIcon);
    box->addComboBox ("grid", { "1 beat", "1/2 beat", "1/3 beat", "1/4 beat", "1/6 beat", "1/8 beat", "1/12 beat", "1/16 beat" }, "Grid");
    box->getComboBoxComponent ("grid")->setSelectedItemIndex (3);
    box->addTextEditor ("swing", "50", "Swing (50 to 75 %)");
    box->addTextEditor ("strength", "100", "Strength (0 to 100 %)");
    box->addComboBox ("lengths", { "Starts only", "Starts and ends" }, "Move");
    box->getComboBoxComponent ("lengths")->setSelectedItemIndex (0);
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        if (result != 1)
            return;

        static constexpr int divisions[] = { 1, 2, 3, 4, 6, 8, 12, 16 };
        NoteQuantize q;
        q.division = divisions[torq::jlimit (0, 7, box->getComboBoxComponent ("grid")->getSelectedItemIndex())];
        q.swing = torq::jlimit (50.0, NoteQuantize::maxSwing * 100.0, box->getTextEditorContents ("swing").getDoubleValue()) / 100.0;
        q.strength = torq::jlimit (0.0, 100.0, box->getTextEditorContents ("strength").trim().isEmpty() ? 100.0
                                                                                                       : box->getTextEditorContents ("strength").getDoubleValue()) / 100.0;
        q.lengths = box->getComboBoxComponent ("lengths")->getSelectedItemIndex() == 1;
        multitrack.quantizeSelectedNotes (q);
    }), true);
}

void MainComponent::showRecordingOptions()
{
    auto* box = new torq::AlertWindow ("Recording Options",
                                       "Over a selection or time range, playback starts the pre-roll before the punch-in and "
                                       "recording stops the post-roll after the punch-out. A count-in replaces the pre-roll.",
                                       torq::MessageBoxIconType::NoIcon);
    const auto text = [] (double seconds) { return torq::String (seconds, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."); };
    const auto limit = torq::String ((int) SessionRecording::Rolls::longest);
    box->addTextEditor ("preroll", text (rolls.preroll), "Pre-roll (seconds, 0 to " + limit + ")");
    box->addTextEditor ("postroll", text (rolls.postroll), "Post-roll (seconds, 0 to " + limit + ")");
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        if (result != 1)
            return;

        const auto read = [box] (const torq::String& name, double& into)
        {
            const auto value = box->getTextEditorContents (name).trim();

            if (value.isNotEmpty() && value.containsOnly ("0123456789."))
                into = torq::jlimit (0.0, SessionRecording::Rolls::longest, value.getDoubleValue());
        };

        read ("preroll", rolls.preroll);
        read ("postroll", rolls.postroll);
        appProperties.getUserSettings()->setValue (prerollKey, rolls.preroll);
        appProperties.getUserSettings()->setValue (postrollKey, rolls.postroll);
    }), true);
}

void MainComponent::showTempoDialog (bool atCursor)
{
    const auto state = engine.session.getState();
    const auto map = state->tempoMap();
    const auto bar = atCursor ? map.barAt (multitrack.getCursor()) : (torq::int64) 0;
    const auto existing = std::find_if (state->tempoChanges.begin(), state->tempoChanges.end(), [bar] (auto& c) { return c.bar == bar; });
    const auto hasChange = existing != state->tempoChanges.end();
    const auto barFrame = map.barFrame (bar);
    auto* box = new torq::AlertWindow (bar == 0 ? "Tempo" : "Tempo Change at Bar " + torq::String (bar + 1),
                                       (bar == 0 ? torq::String ("The metronome clicks on this tempo from the start of the session, up to the first tempo change.")
                                                 : "The tempo and beats in a bar from the start of bar " + torq::String (bar + 1)
                                                       + " (where the cursor is) up to the next change.")
                                           + " The clips of a track with Musical Timebase keep their bars and beats; the clips of a track in time stay where they are.",
                                       torq::MessageBoxIconType::NoIcon);
    box->addTextEditor ("tempo", torq::String (hasChange ? existing->tempo : map.tempoAt (barFrame), 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."),
                        "Beats a minute (20 to 400)");
    box->addTextEditor ("beats", torq::String (hasChange ? existing->beatsPerBar : map.beatsPerBarAt (barFrame)), "Beats in a bar (1 to 16)");
    box->getTextEditor ("tempo")->setInputRestrictions (7, ".0123456789");
    box->getTextEditor ("beats")->setInputRestrictions (2, "0123456789");

    if (bar == 0)
        box->addTextEditor ("key", state->musicalKey, "Key (such as A minor; empty for none)");

    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));

    if (hasChange)
        box->addButton ("Remove", 2);

    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create (
        [this, box, bar] (int result)
        {
            if (result == 2)
            {
                auto next = *engine.session.getState();

                if (SessionEdits::removeTempoChange (next, bar))
                    engine.session.apply (std::move (next), "Remove Tempo Change");

                return;
            }

            if (result != 1)
                return;

            const auto tempo = box->getTextEditorContents ("tempo").getDoubleValue();
            const auto beats = box->getTextEditorContents ("beats").getIntValue();

            if (tempo < 20.0 || tempo > 400.0 || beats < 1 || beats > 16)
            {
                showError ("Tempo", "The tempo must be from 20 to 400 beats a minute, with 1 to 16 beats in a bar.");
                return;
            }

            auto next = *engine.session.getState();

            if (bar > 0)
            {
                if (SessionEdits::setTempoChange (next, { bar, tempo, beats }))
                    engine.session.apply (std::move (next), "Tempo Change");

                return;
            }

            // The key goes in the same step as the tempo.
            const auto key = box->getTextEditorContents ("key").trim();

            if (key.isNotEmpty() && ! NoteTools::parseKey (key).has_value())
            {
                showError ("Tempo", key + " is not a key: write a note and a scale, such as A minor, F# dorian or Bb major.");
                return;
            }

            const auto tempoChanged = SessionEdits::setTempo (next, tempo, beats);
            const auto keyChanged = SessionEdits::setKey (next, key);

            if (tempoChanged || keyChanged)
                engine.session.apply (std::move (next), tempoChanged && keyChanged ? "Tempo and Key" : tempoChanged ? "Tempo" : "Key");
        }), true);
}

std::vector<Delivery::Spec> MainComponent::deliverySpecs()
{
    auto* settings = appProperties.getUserSettings();
    auto all = Delivery::specs();
    auto own = Delivery::specFor (settings->getDoubleValue ("deliveryOwnLufs", -20.0), settings->getDoubleValue ("deliveryOwnTolerance", 1.0),
                                  settings->getDoubleValue ("deliveryOwnCeiling", -1.0));

    if (! Delivery::isValid (own.targetLufs, own.toleranceLu, own.maxTruePeak))
        own = Delivery::specFor (-20.0, 1.0, -1.0);

    own.name = "Custom spec";
    all.push_back (own);
    return all;
}

torq::String MainComponent::describe (const Delivery::Spec& spec)
{
    return spec.name + ": " + Loudness::format (spec.targetLufs, "LUFS") + " +/- " + torq::String (spec.toleranceLu, 1) + " LU, true peak "
           + Loudness::format (spec.maxTruePeak, "dBTP");
}

torq::StringArray MainComponent::loudnessChoices()
{
    torq::StringArray names { "As mixed" };

    for (auto& spec : deliverySpecs())
        names.add (describe (spec));

    return names;
}

std::optional<Delivery::Spec> MainComponent::loudnessChoice (int index)
{
    const auto all = deliverySpecs();

    if (! torq::isPositiveAndBelow (index - 1, (int) all.size()))
        return std::nullopt;

    return all[(size_t) index - 1];
}

void MainComponent::mixDown (const torq::File& file, int bitDepth, torq::Range<torq::int64> range, std::optional<Delivery::Spec> spec)
{
    const auto state = engine.session.getState();
    const auto rate = engine.session.getSampleRate();
    auto effects = std::make_shared<std::map<torq::uint32, std::unique_ptr<torq::XmlElement>>>();

    for (auto& track : state->tracks)
        if (auto xml = engine.getTrackEffects().createXml (track.id))
            (*effects)[track.id] = std::move (xml);

    // Fresh plug-ins, made and run on the job's thread. The job is deleted on the message thread,
    // and these with it, as some plug-ins require. The master track's effects are among them: the
    // mix goes through them and the master volume as it plays.
    auto inserts = std::make_shared<TrackEffects>();
    auto error = std::make_shared<torq::String>();
    auto warnings = std::make_shared<torq::String>();
    auto report = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Mixing down...",
        [this, state, rate, effects, inserts, error, warnings, report, file, bitDepth, range, spec] (const std::function<bool (float)>& progress)
        {
            *warnings = OfflineRender::loadTrackEffects (*effects, engine.pluginFormatManager, rate, *inserts);
            torq::AudioBuffer<float> mix;
            const auto mixShare = spec.has_value() ? 0.5f : 1.0f;

            if (! OfflineRender::mixSession (*state, range, mix, inserts.get(), [&progress, mixShare] (float p) { return progress (mixShare * p); }))
                return false;

            auto audio = AudioEdits::fromBuffer (std::move (mix));

            // To the spec, as Meet Delivery Spec brings a file to it.
            if (spec.has_value())
            {
                const auto d = Delivery::deliver (*audio, 0, audio->getNumFrames(), rate, *spec, [&progress] (float p) { return progress (0.5f + 0.5f * p); });

                if (d.snapshot == nullptr && d.error.isEmpty())
                    return false;

                if (d.snapshot == nullptr)
                {
                    *error = d.error;
                    return true;
                }

                audio = d.snapshot;
                *report = Delivery::report (*spec, d, file.getFileName());
            }

            // The session's markers go with it, where the format holds them.
            *error = AudioFileIO::save (*audio, rate, file, bitDepth, engine.formatManager,
                                        MarkerEdits::afterCrop (state->markers, range.getStart(), range.getEnd()));
            return true;
        },
        [this, error, warnings, report, file]
        {
            if (error->isNotEmpty())
                showError ("Mix Down", *error);
            else if (warnings->isNotEmpty())
                showError ("Mix Down", file.getFileName() + " was written without these effects, which could not be loaded:\n" + *warnings);

            if (error->isEmpty() && report->isNotEmpty())
                showDeliveryReport (*report, file);
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::bounceTrack()
{
    const auto state = engine.session.getState();
    const auto index = multitrack.getSelectedTrack();

    if (! torq::isPositiveAndBelow (index, (int) state->tracks.size()) || state->tracks[(size_t) index].isBus)
        return;

    bounceTrackById (state->tracks[(size_t) index].id, multitrack.getTimeSelection());
}

void MainComponent::bounceTrackById (torq::uint32 trackId, torq::Range<torq::int64> timeRange, std::function<void()> then)
{
    const auto state = engine.session.getState();
    const auto* found = state->findTrack (trackId);

    if (found == nullptr || found->isBus || found->isControl() || found->isPattern || backgroundJob != nullptr)
        return;

    // The time range if there is one, otherwise from the start to the track's last clip.
    const auto& track = *found;
    const auto end = track.clipsEnd();
    const auto range = ! timeRange.isEmpty() ? timeRange : torq::Range<torq::int64> (0, end);
    const auto rate = engine.session.getSampleRate();
    const auto file = recordingsFolder().getNonexistentChildFile (torq::File::createLegalFileName (track.name) + " Bounce "
                                                                      + torq::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"),
                                                                  ".wav", false);
    auto alone = std::make_shared<SessionState> (Bounce::isolate (*state, trackId));
    // The track's own stereo sound, which the new track's surround pan places; a 5.1 or 7.1
    // track's own channels in a surround master (whichever that is).
    alone->surround = state->surround && track.isWide();
    alone->sevenOne = alone->surround && track.sevenOne;
    auto effects = std::make_shared<std::map<torq::uint32, std::unique_ptr<torq::XmlElement>>>();

    for (auto& t : alone->tracks)   // the track's, and its keys'
        if (auto xml = engine.getTrackEffects().createXml (t.id))
            (*effects)[t.id] = std::move (xml);

    auto inserts = std::make_shared<TrackEffects>();
    auto audio = std::make_shared<AudioDocument::Snapshot>();
    auto error = std::make_shared<torq::String>();
    auto warnings = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Bouncing " + track.name + "...",
        [this, alone, effects, inserts, audio, error, warnings, file, rate, range] (const std::function<bool (float)>& progress)
        {
            *warnings = OfflineRender::loadTrackEffects (*effects, engine.pluginFormatManager, rate, *inserts);
            torq::AudioBuffer<float> mix;

            if (! OfflineRender::mixSession (*alone, range, mix, inserts.get(), progress))
                return false;

            *audio = AudioEdits::fromBuffer (std::move (mix));

            if (! file.getParentDirectory().createDirectory())
                *error = "Could not make the folder " + file.getParentDirectory().getFullPathName();
            else
                *error = AudioFileIO::save (**audio, rate, file, 32, engine.formatManager);

            return true;
        },
        [this, audio, error, warnings, file, trackId, range, then]
        {
            afterBackgroundJob = then;

            if (error->isNotEmpty())
            {
                showError ("Bounce Track", *error);
                return;
            }

            auto next = *engine.session.getState();

            if (Bounce::land (next, trackId, file, *audio, range.getStart()) == 0)
            {
                showError ("Bounce Track", "The track was deleted while it was bouncing; the bounce is in " + file.getFullPathName() + ".");
                return;
            }

            engine.session.apply (std::move (next), "Bounce Track");

            if (warnings->isNotEmpty())
                showError ("Bounce Track", file.getFileName() + " was bounced without these effects, which could not be loaded:\n" + *warnings);
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::quickRenderPatternClip (torq::uint32 clipId)
{
    const auto state = engine.session.getState();
    if (state == nullptr || backgroundJob != nullptr)
        return;

    const auto where = state->findNoteClip (clipId);
    if (! where.has_value())
        return;

    const auto& clip = state->tracks[(size_t) where->first].noteClips[(size_t) where->second];
    if (! clip.isPattern() || clip.length <= 0)
        return;

    const auto* pat = state->findPattern (clip.patternId);
    const torq::String label = pat != nullptr ? pat->name : (clip.name.isNotEmpty() ? clip.name : torq::String ("Pattern"));
    auto alone = std::make_shared<SessionState> (Bounce::isolatePatternClip (*state, clipId));
    if (alone->tracks.empty())
        return;

    const auto range = torq::Range<torq::int64> (clip.position, clip.getEnd());
    const auto rate = engine.session.getSampleRate();
    const auto file = recordingsFolder().getNonexistentChildFile (torq::File::createLegalFileName (label) + " Render "
                                                                      + torq::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"),
                                                                  ".wav", false);

    auto effects = std::make_shared<std::map<torq::uint32, std::unique_ptr<torq::XmlElement>>>();
    for (auto& t : alone->tracks)
        if (auto xml = engine.getTrackEffects().createXml (t.id))
            (*effects)[t.id] = std::move (xml);

    auto inserts = std::make_shared<TrackEffects>();
    auto audio = std::make_shared<AudioDocument::Snapshot>();
    auto error = std::make_shared<torq::String>();
    auto warnings = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Rendering " + label + "...",
        [this, alone, effects, inserts, audio, error, warnings, file, rate, range] (const std::function<bool (float)>& progress)
        {
            *warnings = OfflineRender::loadTrackEffects (*effects, engine.pluginFormatManager, rate, *inserts);
            torq::AudioBuffer<float> mix;

            if (! OfflineRender::mixSession (*alone, range, mix, inserts.get(), progress))
                return false;

            *audio = AudioEdits::fromBuffer (std::move (mix));

            if (! file.getParentDirectory().createDirectory())
                *error = "Could not make the folder " + file.getParentDirectory().getFullPathName();
            else
                *error = AudioFileIO::save (**audio, rate, file, 32, engine.formatManager);

            return true;
        },
        [this, audio, error, warnings, file, clipId, label, range]
        {
            if (error->isNotEmpty())
            {
                showError ("Quick Render Pattern", *error);
                return;
            }

            auto next = *engine.session.getState();
            Bounce::landPatternRender (next, clipId, label + " Audio", file, *audio, range.getStart(), true);
            engine.session.apply (std::move (next), "Quick Render Pattern as Audio Clip");

            if (warnings->isNotEmpty())
                showError ("Quick Render Pattern", file.getFileName() + " was rendered without these effects:\n" + *warnings);
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::quickRenderPattern (torq::uint32 patternId)
{
    const auto state = engine.session.getState();
    if (state == nullptr || backgroundJob != nullptr)
        return;

    const auto* pat = state->findPattern (patternId);
    if (pat == nullptr)
        return;

    const torq::String label = pat->name.isNotEmpty() ? pat->name : torq::String ("Pattern");
    const auto patLen = torq::jmax ((torq::int64) 1, pat->lengthFrames (state->tempoMap()));
    auto alone = std::make_shared<SessionState> (Bounce::isolatePattern (*state, patternId));
    if (alone->tracks.empty())
        return;

    const auto range = torq::Range<torq::int64> (0, patLen);
    const auto rate = engine.session.getSampleRate();
    const auto cursorPos = torq::jmax ((torq::int64) 0, multitrack.getCursor());
    const auto file = recordingsFolder().getNonexistentChildFile (torq::File::createLegalFileName (label) + " Render "
                                                                      + torq::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"),
                                                                  ".wav", false);

    auto effects = std::make_shared<std::map<torq::uint32, std::unique_ptr<torq::XmlElement>>>();
    for (auto& t : alone->tracks)
        if (auto xml = engine.getTrackEffects().createXml (t.id))
            (*effects)[t.id] = std::move (xml);

    auto inserts = std::make_shared<TrackEffects>();
    auto audio = std::make_shared<AudioDocument::Snapshot>();
    auto error = std::make_shared<torq::String>();
    auto warnings = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Rendering " + label + "...",
        [this, alone, effects, inserts, audio, error, warnings, file, rate, range] (const std::function<bool (float)>& progress)
        {
            *warnings = OfflineRender::loadTrackEffects (*effects, engine.pluginFormatManager, rate, *inserts);
            torq::AudioBuffer<float> mix;

            if (! OfflineRender::mixSession (*alone, range, mix, inserts.get(), progress))
                return false;

            *audio = AudioEdits::fromBuffer (std::move (mix));

            if (! file.getParentDirectory().createDirectory())
                *error = "Could not make the folder " + file.getParentDirectory().getFullPathName();
            else
                *error = AudioFileIO::save (**audio, rate, file, 32, engine.formatManager);

            return true;
        },
        [this, audio, error, warnings, file, label, cursorPos]
        {
            if (error->isNotEmpty())
            {
                showError ("Quick Render Pattern", *error);
                return;
            }

            auto next = *engine.session.getState();
            Bounce::landPatternRender (next, 0, label + " Audio", file, *audio, cursorPos, false);
            engine.session.apply (std::move (next), "Quick Render Pattern as Audio Clip");

            if (warnings->isNotEmpty())
                showError ("Quick Render Pattern", file.getFileName() + " was rendered without these effects:\n" + *warnings);
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::exportSessionMidi()
{
    const auto state = engine.session.getState();
    if (state == nullptr)
        return;

    const auto sessionFile = engine.session.getFile();
    const auto baseName = sessionFile != torq::File() ? sessionFile.getFileNameWithoutExtension() : torq::String ("Session");
    const auto startDir = sessionFile != torq::File() ? sessionFile.getParentDirectory()
                                                      : torq::File::getSpecialLocation (torq::File::userDesktopDirectory);
    const auto initial = startDir.getChildFile (torq::File::createLegalFileName (baseName) + ".mid");

    chooser = std::make_unique<torq::FileChooser> ("Export MIDI File", initial, "*.mid");
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [state] (const torq::FileChooser& fc)
    {
        auto target = fc.getResult();
        if (target == torq::File())
            return;

        if (! target.hasFileExtension ("mid") && ! target.hasFileExtension ("midi"))
            target = target.withFileExtension ("mid");

        const auto error = SequenceMidi::exportSession (*state, target);
        if (error.isNotEmpty())
            showError ("Export MIDI File", error);
    });
}

void MainComponent::exportPatternMidi (torq::uint32 patternId)
{
    const auto state = engine.session.getState();
    if (state == nullptr)
        return;

    const auto* pat = state->findPattern (patternId);
    if (pat == nullptr)
        return;

    const auto baseName = pat->name.isNotEmpty() ? pat->name : torq::String ("Pattern");
    const auto sessionFile = engine.session.getFile();
    const auto startDir = sessionFile != torq::File() ? sessionFile.getParentDirectory()
                                                      : torq::File::getSpecialLocation (torq::File::userDesktopDirectory);
    const auto initial = startDir.getChildFile (torq::File::createLegalFileName (baseName) + ".mid");

    chooser = std::make_unique<torq::FileChooser> ("Export Pattern as MIDI", initial, "*.mid");
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [state, patternId] (const torq::FileChooser& fc)
    {
        auto target = fc.getResult();
        if (target == torq::File())
            return;

        if (! target.hasFileExtension ("mid") && ! target.hasFileExtension ("midi"))
            target = target.withFileExtension ("mid");

        const auto error = SequenceMidi::exportPattern (*state, patternId, target);
        if (error.isNotEmpty())
            showError ("Export Pattern as MIDI", error);
    });
}

void MainComponent::freezeOrUnfreezeTrack()
{
    const auto state = engine.session.getState();
    const auto index = multitrack.getSelectedTrack();

    if (! torq::isPositiveAndBelow (index, (int) state->tracks.size()) || state->tracks[(size_t) index].isBus)
        return;

    const auto& track = state->tracks[(size_t) index];
    const auto trackId = track.id;

    if (track.isFrozen())
    {
        auto next = *state;
        SessionEdits::unfreezeTrack (next, trackId);
        engine.session.apply (std::move (next), "Unfreeze Track");
        return;
    }

    freezeTrackById (trackId);
}

void MainComponent::freezeTrackById (torq::uint32 trackId, std::function<void()> then)
{
    const auto state = engine.session.getState();
    const auto* found = state->findTrack (trackId);

    if (found == nullptr || found->isBus || found->isControl() || found->isPattern || found->isFrozen() || backgroundJob != nullptr)
        return;

    const auto& track = *found;

    // From frame 0, so the frozen audio lines up with the session, to the last clip's end (an
    // audio or a note clip) plus a tail for reverbs, delays and releases to ring out.
    const auto end = track.clipsEnd();

    if (end == 0)
        return;

    const auto rate = engine.session.getSampleRate();
    const auto range = torq::Range<torq::int64> (0, end + (torq::int64) (SessionEdits::freezeTailSeconds * rate));
    const auto file = recordingsFolder().getNonexistentChildFile (torq::File::createLegalFileName (track.name) + " Frozen "
                                                                      + torq::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"),
                                                                  ".wav", false);
    auto alone = std::make_shared<SessionState> (SessionEdits::frozenSource (*state, trackId));
    auto effects = std::make_shared<std::map<torq::uint32, std::unique_ptr<torq::XmlElement>>>();

    for (auto& t : alone->tracks)   // the track's, and its keys'
        if (auto xml = engine.getTrackEffects().createXml (t.id))
            (*effects)[t.id] = std::move (xml);

    auto inserts = std::make_shared<TrackEffects>();
    auto audio = std::make_shared<AudioDocument::Snapshot>();
    auto error = std::make_shared<torq::String>();
    auto warnings = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Freezing " + track.name + "...",
        [this, alone, effects, inserts, audio, error, warnings, file, rate, range] (const std::function<bool (float)>& progress)
        {
            *warnings = OfflineRender::loadTrackEffects (*effects, engine.pluginFormatManager, rate, *inserts);
            torq::AudioBuffer<float> mix;

            if (! OfflineRender::mixSession (*alone, range, mix, inserts.get(), progress))
                return false;

            *audio = AudioEdits::fromBuffer (std::move (mix));

            if (! file.getParentDirectory().createDirectory())
                *error = "Could not make the folder " + file.getParentDirectory().getFullPathName();
            else
                *error = AudioFileIO::save (**audio, rate, file, 32, engine.formatManager);

            return true;
        },
        [this, audio, error, warnings, file, trackId, then]
        {
            afterBackgroundJob = then;

            if (error->isNotEmpty())
            {
                showError ("Freeze Track", *error);
                return;
            }

            auto next = *engine.session.getState();

            if (! SessionEdits::freezeTrack (next, trackId, file, *audio))
            {
                showError ("Freeze Track", "The track was deleted while it was freezing; its audio is in " + file.getFullPathName() + ".");
                return;
            }

            engine.session.apply (std::move (next), "Freeze Track");

            if (warnings->isNotEmpty())
                showError ("Freeze Track", file.getFileName() + " was frozen without these effects, which could not be loaded:\n" + *warnings);
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::reverseSelectedClip()
{
    const auto state = engine.session.getState();
    const auto clipId = multitrack.getSelectedClip();
    const auto where = state->findClip (clipId);

    if (! where.has_value())
        return;

    // The reversed audio is written to a file of its own, so the session can be saved and opened again.
    const auto& clip = state->tracks[(size_t) where->first].clips[(size_t) where->second];

    if (clip.locked)
        return;

    const auto reversed = SessionEdits::reversedAudio (clip);
    const auto folder = recordingsFolder();
    const auto file = folder.getNonexistentChildFile (torq::File::createLegalFileName (clip.name) + " Reversed", ".wav", false);
    auto error = reversed == nullptr ? torq::String ("The clip has no audio.")
                                     : ! folder.createDirectory() ? "Could not make the folder " + folder.getFullPathName()
                                                                  : AudioFileIO::save (*reversed, state->sampleRate, file, 32, engine.formatManager);

    // Its other takes reversed alike, each to a file of its own.
    std::vector<SessionClip::Take> takes (clip.takes.size());

    for (int i = 0; i < (int) takes.size() && error.isEmpty(); ++i)
    {
        if (i == clip.activeTake)
            continue;

        auto audio = SessionEdits::reversedAudio (SessionEdits::takeAsPlayed (clip, i));
        const auto takeFile = folder.getNonexistentChildFile (torq::File::createLegalFileName (clip.name) + " Reversed Take " + torq::String (i + 1),
                                                              ".wav", false);
        error = audio == nullptr ? torq::String ("Take " + torq::String (i + 1) + " has no audio.")
                                 : AudioFileIO::save (*audio, state->sampleRate, takeFile, 32, engine.formatManager);
        takes[(size_t) i] = { takeFile, std::move (audio), 0 };
    }

    if (error.isNotEmpty())
    {
        showError ("Reverse Clip", error);
        return;
    }

    auto next = *state;
    SessionEdits::reverseClip (next, clipId, file, reversed, std::move (takes));
    engine.session.apply (std::move (next), "Reverse Clip");
}

void MainComponent::flattenComp (torq::uint32 clipId)
{
    const auto state = engine.session.getState();
    const auto where = state->findClip (clipId);

    if (! where.has_value())
        return;

    // The comp is written to a file of its own, as a take, so the session can be saved and opened again.
    const auto& clip = state->tracks[(size_t) where->first].clips[(size_t) where->second];

    if (clip.locked || clip.comp.empty())
        return;

    const auto audio = SessionEdits::compAudio (clip);
    const auto folder = recordingsFolder();
    const auto file = folder.getNonexistentChildFile (torq::File::createLegalFileName (clip.name) + " Comp", ".wav", false);
    const auto error = audio == nullptr ? torq::String ("The clip has no audio.")
                                        : ! folder.createDirectory() ? "Could not make the folder " + folder.getFullPathName()
                                                                     : AudioFileIO::save (*audio, state->sampleRate, file, 32, engine.formatManager);

    if (error.isNotEmpty())
    {
        showError ("Flatten Comp", error);
        return;
    }

    auto next = *state;

    if (SessionEdits::flattenComp (next, clipId, file, audio))
        engine.session.apply (std::move (next), "Flatten Comp");
}

//==============================================================================
bool MainComponent::isEditingClip() const
{
    return openFiles.linkAt (openFiles.getActiveIndex()) != nullptr;
}

bool MainComponent::rendersReady (std::function<void()> again)
{
    if (tempoRenderer != nullptr && ! tempoRenderer->isUpToDate())
    {
        showNote ("Following the Tempo", "Clips are being stretched to the tempo. This goes ahead as soon as they are done.");
        tempoRenderer->whenDone (std::move (again));
        return false;
    }

    if (clipEffectsRenderer != nullptr && ! clipEffectsRenderer->isUpToDate())
    {
        showNote ("Clip Effects", "Clips' effects are being rendered. This goes ahead as soon as they are done.");
        clipEffectsRenderer->whenDone (std::move (again));
        return false;
    }

    return true;
}

void MainComponent::editClipInPlace (torq::uint32 clipId)
{
    if (isRecording() || clipId == 0)
        return;

    // A clip already open in place is switched to.
    if (const auto index = openFiles.indexOfClip (clipId); index >= 0)
    {
        switchToFile (index);
        return;
    }

    const auto state = engine.session.getState();
    auto edit = std::make_shared<SoundDesign::ClipEdit> (SoundDesign::editClip (*state, clipId));

    if (edit->audio == nullptr)
    {
        showError ("Edit in Place", edit->error);
        return;
    }

    // A file of its own beside the files open, at the session's rate, linked to the clip.
    stopPreview();
    AudioFileIO::Loaded loaded;
    loaded.snapshot = edit->audio;
    loaded.sampleRate = state->sampleRate;
    loaded.bitDepth = 32;
    openFiles.prepareForAnother (waveform.getPlace());
    engine.adoptFile ({}, std::move (loaded));
    openFiles.setLink (openFiles.getActiveIndex(), edit);
    setMultitrack (false);
    waveform.setPlace ({});
    waveform.zoomToFit();
    refreshTitle();
    timerCallback();
    commands.commandStatusChanged();
}

void MainComponent::saveClipEdit (std::function<void (bool)> done)
{
    const auto finish = [done] (bool saved) { if (done != nullptr) done (saved); };
    const auto index = openFiles.getActiveIndex();
    const auto link = openFiles.linkAt (index);

    if (link == nullptr || ! engine.document.hasAudio())
    {
        finish (false);
        return;
    }

    // Back at the session's rate, if the editor changed it.
    auto& doc = engine.document;
    const auto rate = engine.session.getSampleRate();
    auto edited = doc.getSnapshot();

    if (! torq::exactlyEqual (doc.getSampleRate(), rate))
        edited = SampleRateConverter::convert (*edited, doc.getSampleRate(), rate);

    torq::String error;
    const auto audio = SoundDesign::toSave (*link, edited, error);
    const auto folder = recordingsFolder();
    const auto file = folder.getNonexistentChildFile (torq::File::createLegalFileName (link->clipName) + " Edit", ".wav", false);

    if (error.isEmpty())
        error = ! folder.createDirectory() ? "Could not make the folder " + folder.getFullPathName()
                                           : AudioFileIO::save (*audio, rate, file, 32, engine.formatManager);

    auto next = *engine.session.getState();

    if (error.isEmpty())
        SoundDesign::putBack (next, *link, file, audio, error);

    if (error.isNotEmpty())
    {
        showError ("Edit in Place", error);
        finish (false);
        return;
    }

    engine.session.apply (std::move (next), "Edit in Place");
    doc.markSaved ({}, doc.getSourceBitDepth());

    // A following clip's original is now the one saved, which a later save edits again.
    if (link->original)
    {
        auto now = std::make_shared<SoundDesign::ClipEdit> (*link);
        now->from = audio;
        openFiles.setLink (index, now);
    }

    refreshTitle();
    commands.commandStatusChanged();
    finish (true);
}

void MainComponent::backToClip()
{
    const auto link = openFiles.linkAt (openFiles.getActiveIndex());

    if (link == nullptr)
        return;

    setMultitrack (true);

    if (! multitrack.showClip (link->clipId))
        showNote ("Back to Clip", link->clipName + " is no longer in the session.");
}

void MainComponent::showClipEffects (torq::uint32 clipId)
{
    if (! engine.session.getState()->findClip (clipId).has_value())
        return;

    // One window, for the clip asked for; closing it closes an effect's window opened from it.
    struct Window final : public torq::DocumentWindow
    {
        explicit Window (std::function<void()> onClose)
            : DocumentWindow ("Clip Effects", Theme::surface, DocumentWindow::closeButton), closed (std::move (onClose)) {}

        void closeButtonPressed() override   { closed(); }
        std::function<void()> closed;
    };

    auto* window = new Window ([safe = torq::Component::SafePointer<MainComponent> (this)]
    {
        torq::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->clipEffectsWindow = nullptr; });
    });
    window->setUsingNativeTitleBar (true);
    window->setContentOwned (new ClipEffectsPanel (engine, clipId), true);
    window->setResizable (true, false);
    window->centreWithSize (window->getWidth(), window->getHeight());
    clipEffectsWindow.reset (window);
    window->setVisible (true);
    window->toFront (true);
}

void MainComponent::showCrossfadeEditor (std::vector<SessionEdits::Crossfade> chosen)
{
    if (chosen.empty())
        return;

    struct Window final : public torq::DocumentWindow
    {
        explicit Window (CrossfadePanel& p)
            : DocumentWindow ("Crossfade", Theme::surface, DocumentWindow::closeButton), panel (p) {}

        void closeButtonPressed() override   { panel.done(); }
        CrossfadePanel& panel;
    };

    // One open at a time: the one open is done with (its changes kept) and goes.
    if (crossfadeWindow != nullptr)
        if (auto* open = dynamic_cast<CrossfadePanel*> (crossfadeWindow->getContentComponent()))
        {
            open->onClose = nullptr;
            open->done();
        }

    auto* panel = new CrossfadePanel (engine, std::move (chosen));
    auto* window = new Window (*panel);

    // Done or Cancel close it, after the click that did so has finished.
    panel->onClose = [safe = torq::Component::SafePointer<MainComponent> (this), window]
    {
        torq::MessageManager::callAsync ([safe, window]
        {
            if (safe != nullptr && safe->crossfadeWindow.get() == window)
                safe->crossfadeWindow = nullptr;
        });
    };
    window->setUsingNativeTitleBar (true);
    window->setContentOwned (panel, true);
    window->centreWithSize (window->getWidth(), window->getHeight());
    crossfadeWindow.reset (window);
    window->setVisible (true);
    window->toFront (true);
}

void MainComponent::combineClips (const std::vector<torq::uint32>& clipIds)
{
    const auto state = engine.session.getState();
    std::vector<torq::uint32> ids;

    for (auto id : clipIds)
        if (state->findClip (id).has_value())
            ids.push_back (id);

    if (ids.empty() || backgroundJob != nullptr)
        return;

    // Every clip heard as it plays: stretched to the tempo and through its effects.
    if (! rendersReady ([safe = torq::Component::SafePointer<MainComponent> (this), ids] { if (safe != nullptr) safe->combineClips (ids); }))
        return;

    const auto range = SoundDesign::combineRange (*state, ids);
    const auto rate = engine.session.getSampleRate();
    const auto first = state->findClip (ids.front());
    const auto name = state->tracks[(size_t) first->first].clips[(size_t) first->second].name + " Combined";
    const auto file = recordingsFolder().getNonexistentChildFile (torq::File::createLegalFileName (name), ".wav", false);
    auto alone = std::make_shared<SessionState> (SoundDesign::combineSource (*state, ids));
    auto effects = std::make_shared<std::map<torq::uint32, std::unique_ptr<torq::XmlElement>>>();

    for (auto& t : alone->tracks)   // the clips' tracks', and their keys'
        if (auto xml = engine.getTrackEffects().createXml (t.id))
            (*effects)[t.id] = std::move (xml);

    auto inserts = std::make_shared<TrackEffects>();
    auto audio = std::make_shared<AudioDocument::Snapshot>();
    auto error = std::make_shared<torq::String>();
    auto warnings = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Combining " + torq::String ((int) ids.size()) + (ids.size() == 1 ? " clip..." : " clips..."),
        [this, alone, effects, inserts, audio, error, warnings, file, rate, range] (const std::function<bool (float)>& progress)
        {
            *warnings = OfflineRender::loadTrackEffects (*effects, engine.pluginFormatManager, rate, *inserts);
            torq::AudioBuffer<float> mix;

            if (! OfflineRender::mixSession (*alone, range, mix, inserts.get(), progress))
                return false;

            *audio = AudioEdits::fromBuffer (std::move (mix));

            if (! file.getParentDirectory().createDirectory())
                *error = "Could not make the folder " + file.getParentDirectory().getFullPathName();
            else
                *error = AudioFileIO::save (**audio, rate, file, 32, engine.formatManager);

            return true;
        },
        [this, audio, error, warnings, file, ids, range, name]
        {
            if (error->isNotEmpty())
            {
                showError ("Combine to New Sound", *error);
                return;
            }

            auto next = *engine.session.getState();
            const auto clipId = SoundDesign::landCombined (next, ids, file, *audio, range.getStart(), name);

            if (clipId == 0)
            {
                showError ("Combine to New Sound", "The clips were deleted while they were combined; the sound is in " + file.getFullPathName() + ".");
                return;
            }

            engine.session.apply (std::move (next), "Combine to New Sound");
            multitrack.showClip (clipId);

            if (warnings->isNotEmpty())
                showError ("Combine to New Sound", file.getFileName() + " was made without these effects, which could not be loaded:\n" + *warnings);
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

torq::File MainComponent::libraryIndexFile() const
{
    return torq::File::getSpecialLocation (torq::File::userApplicationDataDirectory)
        .getChildFile ("Torqwave").getChildFile ("Sound Library").getChildFile ("Index.sqlite");
}

void MainComponent::openPatternInEditor (torq::uint32 patternId)
{
    if (! multitrackMode)
        setMultitrack (true);

    if (dock != nullptr)
        dock->show (Panels::patternEditor);

    if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
    {
        if (patternId != 0)
            pe->setActivePattern (patternId);
        pe->refreshNow();
    }
}

void MainComponent::placePatternAtCursor (torq::uint32 patternId)
{
    if (patternId == 0)
        return;

    if (! multitrackMode)
        setMultitrack (true);

    const auto state = engine.session.getState();
    int trackIdx = -1;
    const auto selTrackId = multitrack.getSelectedTrackId();

    for (size_t i = 0; i < state->tracks.size(); ++i)
        if (state->tracks[i].id == selTrackId && state->tracks[i].takesPatternClips())
        {
            trackIdx = (int) i;
            break;
        }

    auto next = *state;
    if (const auto clipId = SessionEdits::placePattern (next, patternId, trackIdx, multitrack.getCursor()); clipId != 0)
    {
        engine.session.apply (std::move (next), "Place Pattern");
        if (engine.getPlayer().getSoloPattern() != 0)
        {
            engine.getPlayer().setSoloPattern (0);
            commands.commandStatusChanged();
        }
        multitrack.selectNoteClip (clipId, false);
    }
}

void MainComponent::addInstrumentTrackWithDescription (const torq::PluginDescription& desc)
{
    if (! multitrackMode)
        setMultitrack (true);

    torq::uint32 trackId = 0;
    {
        auto next = *engine.session.getState();
        auto& t = next.addInstrumentTrack();
        t.name = desc.name;
        t.rackOnly = true;
        if (desc.fileOrIdentifier == BuiltInEffects::basicDrumsId)
            t.drumGrid = true;
        trackId = t.id;
        engine.session.apply (std::move (next), "Add Instrument Track");
    }

    if (trackId == 0)
        return;

    engine.addTrackPlugin (trackId, desc, [this, trackId] (const torq::String& error)
    {
        engine.session.sendChangeMessage();
        if (error.isNotEmpty())
            showError ("Add Instrument", error);
        else if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
            pe->refreshNow();

        multitrack.selectTrackWithId (trackId);
    });
}

void MainComponent::savePatternToSequenceLibrary (torq::uint32 patternId, const torq::StringArray& folderPath)
{
    const auto state = engine.session.getState();
    const auto* pat = state != nullptr ? state->findPattern (patternId) : nullptr;

    if (pat == nullptr || pat->isEmpty())
    {
        showNote ("Save Pattern to Pattern Library", "Add at least one note or step to this pattern before saving it to your Pattern Library.");
        return;
    }

    SequenceLibrary library;
    library.makeFolders();
    const auto patLen = pat->lengthFrames (state->tempoMap());
    std::vector<SequenceFile::Sequence> parts;
    bool firstChannelIsDrum = false;

    for (auto& ch : pat->channels)
    {
        if (ch.muted || (ch.notes.empty() && ch.lanes.empty()))
            continue;

        const auto* track = state->findTrack (ch.trackId);
        if (track == nullptr)
            continue;

        SessionState temp = SessionState::newEmpty (state->sampleRate);
        temp.tempo = state->tempo;
        temp.beatsPerBar = state->beatsPerBar;
        auto& t = temp.addInstrumentTrack();
        t.name = track->name;
        t.drumGrid = track->drumGrid;
        t.drumMap = track->drumMap;

        NoteClip nc;
        nc.id = temp.nextId++;
        nc.name = pat->name + " - " + track->name;
        nc.position = 0;
        nc.length = patLen;
        nc.loopLength = patLen;
        nc.notes = ch.notes;
        nc.lanes = ch.lanes;
        nc.channel = ch.channel;
        t.noteClips.push_back (nc);

        if (auto q = SequenceFile::fromClip (temp, nc.id, engine.getTrackEffects().createXml (ch.trackId)))
        {
            if (parts.empty())
                firstChannelIsDrum = track->drumGrid;
            q->name = parts.empty() && pat->activeChannelCount() == 1 ? pat->name : (pat->name + " - " + track->name);
            q->role = ! folderPath.isEmpty() ? folderPath[0] : (track->drumGrid ? torq::String ("Drums") : torq::String ("Inbox"));
            q->subRole = folderPath.size() > 1 ? folderPath[1] : torq::String();
            q->key = state->musicalKey;
            parts.push_back (std::move (*q));
        }
    }

    if (parts.empty())
        return;

    torq::String error;
    torq::File savedFile;

    if (parts.size() == 1)
    {
        const torq::StringArray targetPath = ! folderPath.isEmpty()
            ? folderPath
            : (firstChannelIsDrum ? torq::StringArray { "Drums" } : torq::StringArray { "Inbox" });
        const auto targetDir = library.folderAt (targetPath);
        targetDir.createDirectory();
        savedFile = SequenceLibrary::newFileIn (targetDir, parts.front().name);
        error = SequenceFile::save (parts.front(), savedFile);
    }
    else
    {
        SequenceKit::Kit kit;
        kit.name = pat->name;
        kit.key = state->musicalKey;
        kit.parts = std::move (parts);
        const torq::StringArray targetPath = ! folderPath.isEmpty() ? folderPath : torq::StringArray { "Kits" };
        const auto targetDir = library.folderAt (targetPath);
        targetDir.createDirectory();
        savedFile = SequenceLibrary::newFileIn (targetDir, kit.name, SequenceKit::extension);
        error = SequenceKit::save (kit, savedFile);
    }

    if (error.isNotEmpty())
    {
        showError ("Save Pattern to Pattern Library", error);
        return;
    }

    if (auto* libView = dynamic_cast<SequenceLibraryView*> (getPanel (Panels::sequenceLibrary)))
        libView->refresh();
    if (auto* picker = dynamic_cast<PatternPickerView*> (getPanel (Panels::patternPicker)))
        picker->refreshLibrary();

    showNote ("Save Pattern to Pattern Library", "Saved \"" + savedFile.getFileName() + "\" to your Pattern Library.");
}

void MainComponent::savePatternChannelToSequenceLibrary (torq::uint32 patternId, torq::uint32 trackId)
{
    const auto state = engine.session.getState();
    const auto* pat = state != nullptr ? state->findPattern (patternId) : nullptr;
    const auto* track = state != nullptr ? state->findTrack (trackId) : nullptr;
    const auto* ch = pat != nullptr ? pat->findChannel (trackId) : nullptr;

    if (pat == nullptr || track == nullptr || ch == nullptr || (ch->notes.empty() && ch->lanes.empty()))
    {
        showError ("Save Channel to Sequence Library", "This pattern channel has no notes yet.");
        return;
    }

    const auto patLen = pat->lengthFrames (state->tempoMap());
    SessionState temp = SessionState::newEmpty (state->sampleRate);
    temp.tempo = state->tempo;
    temp.beatsPerBar = state->beatsPerBar;
    auto& t = temp.addInstrumentTrack();
    t.name = track->name;
    t.drumGrid = track->drumGrid;
    t.drumMap = track->drumMap;

    NoteClip nc;
    nc.id = temp.nextId++;
    nc.name = pat->name + " - " + track->name;
    nc.position = 0;
    nc.length = patLen;
    nc.loopLength = patLen;
    nc.notes = ch->notes;
    nc.lanes = ch->lanes;
    nc.channel = ch->channel;
    t.noteClips.push_back (nc);

    auto q = SequenceFile::fromClip (temp, nc.id, engine.getTrackEffects().createXml (trackId));
    if (! q.has_value())
    {
        showError ("Save Channel to Sequence Library", "Could not serialize this channel.");
        return;
    }

    q->name = pat->name + " - " + track->name;
    q->role = track->drumGrid ? "Drums" : "Inbox";
    q->key = state->musicalKey;

    SequenceLibrary library;
    const torq::StringArray folderPath = track->drumGrid ? torq::StringArray { "Drums" } : torq::StringArray { "Inbox" };
    library.folderAt (folderPath).createDirectory();
    const auto savedFile = SequenceLibrary::newFileIn (library.folderAt (folderPath), q->name);
    const auto error = SequenceFile::save (*q, savedFile);

    if (error.isNotEmpty())
    {
        showError ("Save Channel to Sequence Library", error);
        return;
    }

    if (auto* libView = dynamic_cast<SequenceLibraryView*> (getPanel (Panels::sequenceLibrary)))
        libView->refresh();
    if (auto* picker = dynamic_cast<PatternPickerView*> (getPanel (Panels::patternPicker)))
        picker->refreshLibrary();

    showNote ("Save Channel to Sequence Library", "Saved \"" + savedFile.getFileName() + "\" to your Sequence Library.");
}

void MainComponent::importSequenceAsPattern (const torq::File& file, int placeOnPatternTrack, torq::int64 placeFrame)
{
    torq::String error;
    std::vector<SequenceFile::Sequence> parts;
    torq::String patName;

    if (file.hasFileExtension (SequenceKit::extension))
    {
        auto kit = SequenceKit::load (file, error);
        if (! kit.has_value())
        {
            showError ("Import Kit as Pattern", error);
            return;
        }
        patName = kit->name;
        parts = std::move (kit->parts);
    }
    else
    {
        auto q = SequenceFile::load (file, error);
        if (! q.has_value())
        {
            showError ("Import Sequence as Pattern", error);
            return;
        }
        patName = q->name;
        parts.push_back (std::move (*q));
    }

    if (parts.empty())
        return;

    if (! multitrackMode)
        setMultitrack (true);

    auto next = *engine.session.getState();

    if (SequenceLibrary::transposesDrops())
        for (auto& part : parts)
            part = SequenceFile::transposedTo (part, next.musicalKey);

    double maxBars = 1.0;
    for (auto& part : parts)
        maxBars = torq::jmax (maxBars, part.bars());

    const int bars = torq::jlimit (1, 16, (int) std::ceil (maxBars));
    const auto patId = SessionEdits::addPattern (next, patName, bars, 16);
    std::map<torq::uint32, std::shared_ptr<torq::XmlElement>> voicesToLoad;

    for (auto& part : parts)
    {
        // Place onto a temporary track to convert beat-ticks cleanly to session frames, then move notes into the pattern channel.
        auto& tr = next.addInstrumentTrack();
        const auto trId = tr.id;
        tr.name = part.name.isNotEmpty() ? part.name : patName;
        tr.drumGrid = part.role.equalsIgnoreCase ("Drums");
        const auto placed = SequenceFile::place (next, part, (int) next.tracks.size() - 1, 0, true);

        if (const auto where = next.findNoteClip (placed.clipId); where.has_value())
        {
            auto nc = next.tracks[(size_t) where->first].noteClips[(size_t) where->second];
            next.tracks[(size_t) where->first].noteClips.erase (next.tracks[(size_t) where->first].noteClips.begin() + where->second);
            SessionEdits::setPatternChannelNotes (next, patId, trId, std::move (nc.notes), std::move (nc.lanes));
        }

        if (placed.effects != nullptr)
            voicesToLoad[trId] = placed.effects;
    }

    torq::uint32 placedClipId = 0;
    if (placeOnPatternTrack >= 0)
        placedClipId = SessionEdits::placePattern (next, patId, placeOnPatternTrack, torq::jmax ((torq::int64) 0, placeFrame), 1);

    engine.session.apply (std::move (next), placedClipId != 0 ? "Drop Sequence onto Pattern Track" : "Import Sequence as Pattern");

    if (placedClipId != 0)
    {
        if (engine.getPlayer().getSoloPattern() != 0)
        {
            engine.getPlayer().setSoloPattern (0);
            commands.commandStatusChanged();
        }
        multitrack.selectNoteClip (placedClipId, false);
    }

    if (! voicesToLoad.empty())
    {
        engine.session.markEffectsChanged();
        engine.loadTrackEffects (voicesToLoad, [this] (const torq::String&) { engine.session.sendChangeMessage(); });
    }

    if (auto* picker = dynamic_cast<PatternPickerView*> (getPanel (Panels::patternPicker)))
        picker->setSelectedPattern (patId, false);
    if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
        pe->setActivePattern (patId);
}

void MainComponent::importProjectPattern (const torq::File& sessionFile, int patternIndex, int placeOnPatternTrack, torq::int64 placeFrame)
{
    auto extracted = SessionFile::extractPattern (sessionFile, patternIndex);
    if (! extracted.has_value())
    {
        showError ("Import Pattern", "Could not read that pattern from \"" + sessionFile.getFileName() + "\".");
        return;
    }

    if (! multitrackMode)
        setMultitrack (true);

    auto next = *engine.session.getState();
    const double frameScale = (next.sampleRate / torq::jmax (1.0, extracted->sampleRate))
                            * (extracted->tempo / torq::jmax (1.0, next.tempo));
    const auto scaleFrame = [frameScale] (torq::int64 f) -> torq::int64
    {
        return (torq::int64) std::llround ((double) f * frameScale);
    };

    const auto patId = SessionEdits::addPattern (next, extracted->name, extracted->bars, extracted->stepsPerBar);
    if (auto* pat = next.findPattern (patId))
    {
        pat->swing = extracted->swing;
        pat->colour = extracted->colour;
    }

    std::map<torq::uint32, std::shared_ptr<torq::XmlElement>> voicesToLoad;

    for (auto& ch : extracted->channels)
    {
        auto& tr = next.addInstrumentTrack();
        const auto trId = tr.id;
        tr.name = ch.trackName.isNotEmpty() ? ch.trackName : extracted->name;
        tr.drumGrid = ch.drumGrid;
        tr.drumMap = ch.drumMap;
        tr.colour = ch.trackColour;

        std::vector<ClipNote> scaledNotes;
        scaledNotes.reserve (ch.notes.size());
        for (auto n : ch.notes)
        {
            n.start = torq::jmax ((torq::int64) 0, scaleFrame (n.start));
            n.length = torq::jmax ((torq::int64) 1, scaleFrame (n.length));
            n.microTiming = (int) scaleFrame (n.microTiming);
            scaledNotes.push_back (n);
        }

        std::vector<ControllerLane> scaledLanes;
        scaledLanes.reserve (ch.lanes.size());
        for (auto lane : ch.lanes)
        {
            for (auto& pt : lane.envelope.points)
                pt.frame = torq::jmax ((torq::int64) 0, scaleFrame (pt.frame));
            scaledLanes.push_back (std::move (lane));
        }

        SessionEdits::setPatternChannelNotes (next, patId, trId, std::move (scaledNotes), std::move (scaledLanes));
        if (auto* pat = next.findPattern (patId))
            if (auto* patCh = pat->findChannel (trId))
            {
                patCh->channel = ch.midiChannel;
                patCh->muted = ch.muted;
            }

        if (ch.effects != nullptr)
            voicesToLoad[trId] = ch.effects;
    }

    torq::uint32 placedClipId = 0;
    if (placeFrame >= 0)
        placedClipId = SessionEdits::placePattern (next, patId, placeOnPatternTrack, torq::jmax ((torq::int64) 0, placeFrame), 1);

    engine.session.apply (std::move (next), placedClipId != 0 ? "Drop Project Pattern" : "Import Project Pattern");

    if (placedClipId != 0)
    {
        if (engine.getPlayer().getSoloPattern() != 0)
        {
            engine.getPlayer().setSoloPattern (0);
            commands.commandStatusChanged();
        }
        multitrack.selectNoteClip (placedClipId, false);
    }

    if (! voicesToLoad.empty())
    {
        engine.session.markEffectsChanged();
        engine.loadTrackEffects (voicesToLoad, [this] (const torq::String&) { engine.session.sendChangeMessage(); });
    }

    if (auto* picker = dynamic_cast<PatternPickerView*> (getPanel (Panels::patternPicker)))
        picker->setSelectedPattern (patId, false);
    if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
        pe->setActivePattern (patId);
}

void MainComponent::saveProjectPatternToLibrary (const torq::File& sessionFile, int patternIndex)
{
    auto extracted = SessionFile::extractPattern (sessionFile, patternIndex);
    if (! extracted.has_value())
    {
        showError ("Save Pattern to Pattern Library", "Could not read that pattern from \"" + sessionFile.getFileName() + "\".");
        return;
    }

    SequenceLibrary library;
    library.makeFolders();
    SessionState temp = SessionState::newEmpty (extracted->sampleRate);
    temp.tempo = extracted->tempo;
    temp.beatsPerBar = extracted->beatsPerBar;
    const auto map = temp.tempoMap();
    const auto patLen = (torq::int64) std::llround ((double) (extracted->bars * extracted->beatsPerBar) * 60.0 / extracted->tempo * extracted->sampleRate);
    std::vector<SequenceFile::Sequence> parts;
    bool firstChannelIsDrum = false;

    for (auto& ch : extracted->channels)
    {
        if (ch.muted || (ch.notes.empty() && ch.lanes.empty()))
            continue;

        SessionState chSession = SessionState::newEmpty (extracted->sampleRate);
        chSession.tempo = extracted->tempo;
        chSession.beatsPerBar = extracted->beatsPerBar;
        auto& t = chSession.addInstrumentTrack();
        t.name = ch.trackName;
        t.drumGrid = ch.drumGrid;
        t.drumMap = ch.drumMap;

        NoteClip nc;
        nc.id = chSession.nextId++;
        nc.name = extracted->name + " - " + ch.trackName;
        nc.position = 0;
        nc.length = torq::jmax ((torq::int64) 1, patLen);
        nc.loopLength = nc.length;
        nc.notes = ch.notes;
        nc.lanes = ch.lanes;
        nc.channel = ch.midiChannel;
        t.noteClips.push_back (nc);

        std::unique_ptr<torq::XmlElement> fxCopy;
        if (ch.effects != nullptr)
            fxCopy = std::make_unique<torq::XmlElement> (*ch.effects);

        if (auto q = SequenceFile::fromClip (chSession, nc.id, std::move (fxCopy)))
        {
            if (parts.empty())
                firstChannelIsDrum = ch.drumGrid;
            q->name = parts.empty() && extracted->channels.size() == 1 ? extracted->name : (extracted->name + " - " + ch.trackName);
            q->role = ch.drumGrid ? "Drums" : "Inbox";
            q->key = extracted->musicalKey;
            parts.push_back (std::move (*q));
        }
    }

    (void) map;
    if (parts.empty())
    {
        showNote ("Save Pattern to Pattern Library", "That pattern has no notes to save.");
        return;
    }

    torq::String error;
    torq::File savedFile;
    if (parts.size() == 1)
    {
        const auto dir = library.folderAt (firstChannelIsDrum ? torq::StringArray { "Drums" } : torq::StringArray { "Inbox" });
        dir.createDirectory();
        savedFile = SequenceLibrary::newFileIn (dir, parts.front().name);
        error = SequenceFile::save (parts.front(), savedFile);
    }
    else
    {
        SequenceKit::Kit kit;
        kit.name = extracted->name;
        kit.key = extracted->musicalKey;
        kit.parts = std::move (parts);
        const auto dir = library.folderAt ({ "Kits" });
        dir.createDirectory();
        savedFile = SequenceLibrary::newFileIn (dir, kit.name, SequenceKit::extension);
        error = SequenceKit::save (kit, savedFile);
    }

    if (error.isNotEmpty())
    {
        showError ("Save Pattern to Pattern Library", error);
        return;
    }

    if (auto* libView = dynamic_cast<SequenceLibraryView*> (getPanel (Panels::sequenceLibrary)))
        libView->refresh();
    if (auto* picker = dynamic_cast<PatternPickerView*> (getPanel (Panels::patternPicker)))
        picker->refreshLibrary();

    showNote ("Save Pattern to Pattern Library", "Saved \"" + savedFile.getFileName() + "\" to your Pattern Library.");
}

void MainComponent::ensureSequencePreview()
{
    if (sequencePreview != nullptr)
        return;

    sequencePreview = std::make_unique<SequencePreview> (engine);
    sequencePreview->setPlayOn (SequencePreview::PlayOn::load (*appProperties.getUserSettings()));
    sequencePreview->getSelectedTrackId = [this]() -> torq::uint32
    {
        if (! multitrackMode)
            return 0;

        if (const auto trackId = multitrack.getSelectedTrackId(); trackId != 0)
            return trackId;

        const auto state = engine.session.getState();

        if (const auto where = state->findNoteClip (multitrack.getSelectedNoteClip()); where.has_value())
            return state->tracks[(size_t) where->first].id;

        return 0;
    };
    sequencePreview->getSelectedTrackVoice = [this]() -> std::unique_ptr<torq::XmlElement>
    {
        if (! multitrackMode)
            return nullptr;

        const auto state = engine.session.getState();
        auto trackId = multitrack.getSelectedTrackId();

        if (trackId == 0)
            if (const auto where = state->findNoteClip (multitrack.getSelectedNoteClip()); where.has_value())
                trackId = state->tracks[(size_t) where->first].id;

        if (trackId == 0 || engine.getTrackEffects().getInstrument (trackId) == nullptr)
            return nullptr;

        return SequenceFile::voiceOf (*state, trackId, engine.getTrackEffects().createXml (trackId));
    };
}

torq::Array<torq::File> MainComponent::collectOtherProjectFiles() const
{
    torq::Array<torq::File> files;
    const auto currentSession = engine.session.getFile();

    auto addIfSession = [&] (const torq::File& f)
    {
        if (! f.existsAsFile() || ! f.hasFileExtension (".tqsession"))
            return;
        if (currentSession != torq::File() && f == currentSession)
            return;
        if (! files.contains (f))
            files.add (f);
    };

    for (int i = 0; i < recentFiles.getNumFiles(); ++i)
        addIfSession (recentFiles.getFile (i));

    // Also include any .tqsession files saved under ~/Music/Torqwave
    const auto musicDir = SequenceLibrary::standardFolder().getParentDirectory();
    if (musicDir.isDirectory())
        for (const auto& entry : torq::RangedDirectoryIterator (musicDir, true, "*.tqsession", torq::File::findFiles))
            addIfSession (entry.getFile());

    return files;
}

void MainComponent::loadSequenceIntoPatternChannel (const torq::File& file, torq::uint32 patternId, torq::uint32 trackId)
{
    if (file.hasFileExtension (SequenceKit::extension) || trackId == 0)
    {
        importSequenceAsPattern (file);
        return;
    }

    torq::String error;
    auto q = SequenceFile::load (file, error);
    if (! q.has_value())
    {
        showError ("Load Sequence into Pattern Channel", error);
        return;
    }

    auto next = *engine.session.getState();
    const auto* tr = next.findTrack (trackId);
    if (tr == nullptr)
        return;

    if (patternId == 0 || next.findPattern (patternId) == nullptr)
        patternId = next.patterns.empty() ? SessionEdits::addPattern (next, "Pattern 1", 1, 16) : next.patterns.front().id;

    const auto* pat = next.findPattern (patternId);
    if (pat == nullptr)
        return;

    if (SequenceLibrary::transposesDrops() && ! tr->drumGrid)
        q = SequenceFile::transposedTo (*q, next.musicalKey);

    const int neededBars = torq::jlimit (1, 16, (int) std::ceil (q->bars()));
    if (neededBars > pat->bars)
        SessionEdits::setPatternGrid (next, patternId, neededBars, pat->stepsPerBar, pat->swing);

    // Use a scratch instrument track to convert sequence beat-ticks into exact session-frame ClipNotes.
    auto& scratch = next.addInstrumentTrack();
    const auto scratchIdx = (int) next.tracks.size() - 1;
    const auto placed = SequenceFile::place (next, *q, scratchIdx, 0, true);
    NoteClip converted;
    if (const auto where = next.findNoteClip (placed.clipId); where.has_value())
        converted = next.tracks[(size_t) where->first].noteClips[(size_t) where->second];
    next.tracks.erase (next.tracks.begin() + scratchIdx);

    if (SessionEdits::setPatternChannelNotes (next, patternId, trackId, std::move (converted.notes), std::move (converted.lanes)))
    {
        engine.session.apply (std::move (next), "Load Sequence into Pattern Channel");
        if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
        {
            pe->setActivePattern (patternId);
            pe->setSelectedChannel (trackId, false);
        }
    }
}

void MainComponent::importMidiFilesAsPattern (const torq::StringArray& files, int patternTrackIndex, torq::int64 frame)
{
    auto next = *engine.session.getState();
    torq::StringArray errors;
    torq::uint32 lastPatternId = 0, lastClipId = 0;
    const auto map = next.tempoMap();
    const double barFrames = (double) torq::jmax ((torq::int64) 1, map.frameAtBeatPosition ((double) torq::jmax (1, next.beatsPerBar)));

    for (auto& path : files)
    {
        const torq::File midiFile (path);
        auto imported = MidiIn::importFile (midiFile, next.sampleRate);

        if (imported.error.isNotEmpty())
        {
            errors.add (imported.error);
            continue;
        }

        if (imported.clips.empty())
            continue;

        torq::int64 maxLen = 0;
        for (auto& c : imported.clips)
            maxLen = torq::jmax (maxLen, c.length);

        const int bars = torq::jlimit (1, 16, (int) std::ceil ((double) maxLen / barFrames));
        const auto patId = SessionEdits::addPattern (next, midiFile.getFileNameWithoutExtension(), bars, 16);

        for (auto& clip : imported.clips)
        {
            auto& tr = next.addInstrumentTrack();
            const auto trId = tr.id;
            tr.name = clip.name.isNotEmpty() ? clip.name : midiFile.getFileNameWithoutExtension();
            tr.drumGrid = clip.channel == 10;
            SessionEdits::setPatternChannelNotes (next, patId, trId, std::move (clip.notes), std::move (clip.lanes));
        }

        const auto cid = SessionEdits::placePattern (next, patId, patternTrackIndex, torq::jmax ((torq::int64) 0, frame), 1);
        if (cid != 0)
        {
            lastPatternId = patId;
            lastClipId = cid;
        }
    }

    if (lastClipId != 0)
    {
        engine.session.apply (std::move (next), "Drop MIDI onto Pattern Track");
        if (engine.getPlayer().getSoloPattern() != 0)
        {
            engine.getPlayer().setSoloPattern (0);
            commands.commandStatusChanged();
        }
        multitrack.selectNoteClip (lastClipId, false);
        if (auto* picker = dynamic_cast<PatternPickerView*> (getPanel (Panels::patternPicker)))
            picker->setSelectedPattern (lastPatternId, false);
        if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
            pe->setActivePattern (lastPatternId);
    }

    if (! errors.isEmpty())
        showError ("Import MIDI onto Pattern Track", errors.joinIntoString ("\n"));
}

void MainComponent::askToAddToSequenceLibrary (torq::uint32 noteClipId)
{
    const auto state = engine.session.getState();
    const auto where = state->findNoteClip (noteClipId);

    if (! where.has_value())
        return;

    const auto& track = state->tracks[(size_t) where->first];
    const auto& clip = track.noteClips[(size_t) where->second];

    // Every folder, as "Drums > Kick > Mine"; the Inbox first.
    SequenceLibrary{}.makeFolders();
    const auto folders = SequenceLibrary{}.folderNames();

    // A clip made by New Sequence, or saved before, offers what it was given and saves over its file.
    const auto link = sequenceLinks.find (noteClipId);
    const auto linked = link != sequenceLinks.end() ? std::optional<SequenceLink> (link->second) : std::nullopt;

    SequencePropertiesDialog::Options options;
    options.title = "Add to Sequence Library";
    options.intro = "Saves the notes with " + track.name + "'s instrument and effects, in beats, to drop into any session at its tempo."
                  + (linked.has_value() && linked->file.existsAsFile() ? " With the same name and folder, it replaces " + linked->file.getFileName() + "." : torq::String());
    options.okText = "Save";
    options.askName = true;
    options.name = linked.has_value() ? linked->name : clip.name.isNotEmpty() ? clip.name : track.name;
    options.folders = folders;
    options.folder = linked.has_value() ? linked->folder : torq::String();

    SequencePropertiesDialog::show (this, options, linked.has_value() ? linked->properties : SequenceLibrary::Properties {},
                                    [safe = torq::Component::SafePointer<MainComponent> (this), noteClipId, trackId = track.id, linked] (const SequencePropertiesDialog::Result& given)
    {
        if (safe == nullptr)
            return;

        auto& self = *safe;
        auto q = SequenceFile::fromClip (*self.engine.session.getState(), noteClipId, self.engine.getTrackEffects().createXml (trackId));

        if (! q.has_value())
        {
            showError ("Add to Sequence Library", "The note clip is gone.");
            return;
        }

        const auto folder = given.folder;
        const auto path = SequenceLibrary::pathOf (folder);
        const auto& p = given.properties;
        q->role = path[0];
        q->subRole = path[1];
        q->name = given.name.isNotEmpty() ? given.name : q->name;
        q->key = p.key;
        q->tags = p.tags;
        q->style = p.style;
        q->energy = p.energy;
        q->character = p.character;
        q->note = p.description;

        SequenceLibrary library;
        library.makeFolders();
        const auto same = linked.has_value() && linked->file != torq::File() && linked->name == q->name && linked->folder == folder;
        library.folderAt (path).createDirectory();
        const auto file = same ? linked->file : SequenceLibrary::newFileIn (library.folderAt (path), q->name);

        if (const auto error = SequenceFile::save (*q, file); error.isNotEmpty())
        {
            showError ("Add to Sequence Library", error);
            return;
        }

        self.sequenceLinks[noteClipId] = { file, q->name, folder, p };

        if (auto it = self.madePanels.find (Panels::sequenceLibrary); it != self.madePanels.end())
            if (auto* view = dynamic_cast<SequenceLibraryView*> (it->second.get()))
                view->refresh();

        // Shown in the panel when it is open; otherwise said.
        if (! self.dock->isShown (Panels::sequenceLibrary) || SequenceFile::instrumentOf (*q).isEmpty())
            showNote ("Add to Sequence Library", "Saved " + q->name + " in " + folder + " (Window > Sequence Library shows it)."
                                                     + (SequenceFile::instrumentOf (*q).isEmpty() ? torq::String ("\n\nIts track has no instrument, so it will play on the instrument of the track it is dropped on.")
                                                                                               : torq::String()));
    });
}

void MainComponent::askForNewSequence (const torq::String& folder)
{
    SequenceLibrary{}.makeFolders();
    const auto folders = SequenceLibrary{}.folderNames();
    const auto instruments = Instrument::known (engine.knownPlugins);
    torq::StringArray names;

    for (auto& d : instruments)
        names.add (Instrument::title (d));

    if (names.isEmpty())
    {
        showError ("New Sequence", "No instruments are known: scan with Plug-ins... first.");
        return;
    }

    const torq::StringArray lengths { "1 bar", "2 bars", "4 bars", "8 bars", "16 bars" };
    auto* box = new torq::AlertWindow ("New Sequence",
                                       "Makes an instrument track with an empty clip at the cursor's bar and opens it in the Piano Roll. "
                                       "Write the notes (draw them, type them, or play them in), then save it with Add to Sequence Library on the clip.",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", "New Sequence", "Name");
    box->addComboBox ("folder", folders, "Folder");
    box->getComboBoxComponent ("folder")->setSelectedItemIndex (torq::jmax (0, folders.indexOf (folder)));
    box->addComboBox ("instrument", names, "Instrument");
    box->getComboBoxComponent ("instrument")->setSelectedItemIndex (0);
    box->addComboBox ("bars", lengths, "Length");
    box->getComboBoxComponent ("bars")->setSelectedItemIndex (2);
    box->addTextEditor ("key", {}, "Key (such as A minor; optional)");
    box->addButton ("Make", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe = torq::Component::SafePointer<MainComponent> (this), box, folders, instruments, lengths] (int result)
    {
        if (result != 1 || safe == nullptr)
            return;

        auto& self = *safe;
        const auto name = box->getTextEditorContents ("name").trim().isNotEmpty() ? box->getTextEditorContents ("name").trim() : torq::String ("New Sequence");
        const auto chosen = folders[box->getComboBoxComponent ("folder")->getSelectedItemIndex()];
        const auto instrument = instruments[torq::jmax (0, box->getComboBoxComponent ("instrument")->getSelectedItemIndex())];
        const auto bars = lengths[box->getComboBoxComponent ("bars")->getSelectedItemIndex()].getIntValue();

        if (! self.multitrackMode)
            self.setMultitrack (true);

        auto next = *self.engine.session.getState();
        const auto placed = SequenceFile::blank (next, name, bars, self.multitrack.getCursor());

        if (placed.clipId == 0)
            return;

        self.engine.session.apply (std::move (next), "New Sequence " + name);
        self.multitrack.chooseTrack (placed.trackId);
        self.multitrack.setTrackInstrument (placed.trackId, instrument);
        self.multitrack.selectNoteClip (placed.clipId);
        SequenceLibrary::Properties given;
        given.key = box->getTextEditorContents ("key").trim();
        self.sequenceLinks[placed.clipId] = { {}, name, chosen, given };
        self.dock->show (Panels::pianoRoll);

        if (auto* panel = dynamic_cast<NoteEditor*> (self.getPanel (Panels::pianoRoll)))
            panel->refresh();
    }), true);
}

void MainComponent::editInSequencer (const torq::File& file)
{
    dock->show (Panels::sequencer);

    if (auto* sequencer = dynamic_cast<SequencerView*> (getPanel (Panels::sequencer)))
        sequencer->openFile (file);
}

void MainComponent::sendIdeaBoardToSession (const IdeaBoard& board)
{
    if (board.cells.empty())
    {
        showError ("Send to Session", "The board has no sequences on it yet.");
        return;
    }

    if (! multitrackMode)
        setMultitrack (true);

    auto next = *engine.session.getState();
    const auto sent = IdeaBoard::sendToSession (board, next, multitrack.getCursor(), [] (const torq::File& f)
    {
        torq::String error;
        return SequenceFile::load (f, error);
    });

    if (sent.clips == 0)
    {
        showError ("Send to Session", "None of the board's sequences could be read:\n\n" + sent.missing.joinIntoString ("\n"));
        return;
    }

    engine.session.apply (std::move (next), "Send Idea Board to Session");

    if (! sent.missing.isEmpty())
        showError ("Send to Session", "These sequences couldn't be read and were left out:\n\n" + sent.missing.joinIntoString ("\n"));

    if (sent.effects.empty())
        return;

    engine.session.markEffectsChanged();
    engine.loadTrackEffects (sent.effects, [this] (const torq::String& errors)
    {
        engine.session.sendChangeMessage();

        if (errors.isNotEmpty())
            showError ("Send to Session", "Some of the instruments and effects could not be loaded:\n\n" + errors);
    });
}

void MainComponent::sendIdeaBoardSceneAsPattern (const IdeaBoard& board, int sceneIndex)
{
    if (! torq::isPositiveAndBelow (sceneIndex, board.scenes.size()))
        return;

    struct LoadedPart
    {
        torq::String partName;
        SequenceFile::Sequence seq;
    };

    std::vector<LoadedPart> parts;
    torq::StringArray missing;

    for (int part = 0; part < board.parts.size(); ++part)
    {
        const auto f = board.fileAt (part, sceneIndex);
        if (f == torq::File())
            continue;

        torq::String err;
        if (auto q = SequenceFile::load (f, err); q.has_value())
            parts.push_back ({ board.parts[part], std::move (*q) });
        else
            missing.add (f.getFileName() + ": " + err);
    }

    if (parts.empty())
    {
        showError ("Send Scene as Pattern", missing.isEmpty() ? "This scene has no sequences on it yet."
                                                              : ("None of the scene's sequences could be read:\n\n" + missing.joinIntoString ("\n")));
        return;
    }

    if (! multitrackMode)
        setMultitrack (true);

    auto next = *engine.session.getState();

    if (SequenceLibrary::transposesDrops())
        for (auto& lp : parts)
            lp.seq = SequenceFile::transposedTo (lp.seq, next.musicalKey);

    double maxBars = 1.0;
    for (auto& lp : parts)
        maxBars = torq::jmax (maxBars, lp.seq.bars());

    const int bars = torq::jlimit (1, 16, (int) std::ceil (maxBars));
    const auto patName = board.scenes[sceneIndex].isNotEmpty() ? board.scenes[sceneIndex] : torq::String ("Scene Pattern");
    const auto patId = SessionEdits::addPattern (next, patName, bars, 16);
    std::map<torq::uint32, std::shared_ptr<torq::XmlElement>> voicesToLoad;

    for (auto& lp : parts)
    {
        auto& tr = next.addInstrumentTrack();
        const auto trId = tr.id;
        tr.name = lp.partName.isNotEmpty() ? lp.partName : lp.seq.name;
        tr.drumGrid = lp.seq.role.equalsIgnoreCase ("Drums");
        const auto placed = SequenceFile::place (next, lp.seq, (int) next.tracks.size() - 1, 0, true);
        if (const auto where = next.findNoteClip (placed.clipId); where.has_value())
        {
            auto nc = next.tracks[(size_t) where->first].noteClips[(size_t) where->second];
            next.tracks[(size_t) where->first].noteClips.erase (next.tracks[(size_t) where->first].noteClips.begin() + where->second);
            SessionEdits::setPatternChannelNotes (next, patId, trId, std::move (nc.notes), std::move (nc.lanes));
        }
        if (placed.effects != nullptr)
            voicesToLoad[trId] = placed.effects;
    }

    int patTrackIdx = -1;
    for (size_t i = 0; i < next.tracks.size(); ++i)
        if (next.tracks[i].takesPatternClips())
        {
            patTrackIdx = (int) i;
            break;
        }

    const auto placedClipId = SessionEdits::placePattern (next, patId, patTrackIdx, torq::jmax ((torq::int64) 0, multitrack.getCursor()), 1);
    engine.session.apply (std::move (next), "Send Scene as Pattern");

    if (placedClipId != 0)
        multitrack.selectNoteClip (placedClipId, false);

    if (! voicesToLoad.empty())
    {
        engine.session.markEffectsChanged();
        engine.loadTrackEffects (voicesToLoad, [this] (const torq::String& errs)
        {
            engine.session.sendChangeMessage();
            if (errs.isNotEmpty())
                showError ("Send Scene as Pattern", "Some instruments could not be loaded:\n\n" + errs);
        });
    }

    if (! missing.isEmpty())
        showError ("Send Scene as Pattern", "These sequences couldn't be read and were left out:\n\n" + missing.joinIntoString ("\n"));

    if (auto* picker = dynamic_cast<PatternPickerView*> (getPanel (Panels::patternPicker)))
        picker->setSelectedPattern (patId, false);
    if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
        pe->setActivePattern (patId);
}

void MainComponent::addSequenceToSession (const torq::File& file, int track, torq::int64 frame, bool onTrack)
{
    // Dropping a Sequence Library item (.tqseq or .tqkit) directly onto a Pattern Track imports it
    // as a linked SessionPattern and places it right onto that Pattern Track lane.
    if (const auto cur = engine.session.getState();
        cur != nullptr && torq::isPositiveAndBelow (track, (int) cur->tracks.size()) && cur->tracks[(size_t) track].takesPatternClips())
    {
        importSequenceAsPattern (file, track, frame);
        return;
    }

    torq::String error;

    // A kit: a track for each part under a folder track, wherever it is dropped.
    if (file.hasFileExtension (SequenceKit::extension))
    {
        auto kit = SequenceKit::load (file, error);

        if (! kit.has_value())
        {
            showError ("Add Kit", error);
            return;
        }

        // In the session's key, when the setting asks for it (drums stay as they are).
        if (SequenceLibrary::transposesDrops())
            for (auto& part : kit->parts)
                part = SequenceFile::transposedTo (part, engine.session.getState()->musicalKey);

        if (! multitrackMode)
            setMultitrack (true);

        SequenceKit::addToSession (engine, *kit, frame, [this, name = kit->name] (const torq::String& errors)
        {
            engine.session.sendChangeMessage();   // the track headers show the instruments

            if (errors.isNotEmpty())
                showError ("Add Kit", "Some of " + name + "'s instruments and effects could not be loaded:\n\n" + errors);
        });
        return;
    }

    auto q = SequenceFile::load (file, error);

    if (! q.has_value())
    {
        showError ("Add Sequence", error);
        return;
    }

    if (SequenceLibrary::transposesDrops())
        q = SequenceFile::transposedTo (*q, engine.session.getState()->musicalKey);

    if (! multitrackMode)
        setMultitrack (true);

    auto next = *engine.session.getState();
    const auto placed = SequenceFile::place (next, *q, track, frame, onTrack);

    if (placed.clipId == 0)
    {
        showError ("Add Sequence", q->name + " couldn't be put on that track.");
        return;
    }

    engine.session.apply (std::move (next), "Add Sequence " + q->name);
    multitrack.selectNoteClip (placed.clipId);

    if (placed.effects == nullptr)
        return;

    engine.session.markEffectsChanged();
    engine.loadTrackEffects ({ { placed.trackId, placed.effects } }, [this, name = q->name] (const torq::String& errors)
    {
        engine.session.sendChangeMessage();   // the track headers show the instrument

        if (errors.isNotEmpty())
            showError ("Add Sequence", "Some of " + name + "'s instrument and effects could not be loaded:\n\n" + errors);
    });
}

void MainComponent::askToAddToLibrary (torq::uint32 clipId)
{
    const auto state = engine.session.getState();
    const auto where = state->findClip (clipId);

    if (! where.has_value())
        return;

    // The sound as the clip plays it: through its effects, so their render must be there.
    if (! rendersReady ([safe = torq::Component::SafePointer<MainComponent> (this), clipId] { if (safe != nullptr) safe->askToAddToLibrary (clipId); }))
        return;

    const auto clip = state->tracks[(size_t) where->first].clips[(size_t) where->second];
    auto index = std::make_shared<SoundLibrary::Index> (libraryIndexFile());

    // The folders: those the library watches, or else one of its own in the Music folder.
    auto folders = index->getFolders();
    const auto own = torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile ("Torqwave").getChildFile ("Sounds");

    if (! folders.contains (own))
        folders.add (own);

    torq::StringArray folderNames, categoryNames { "None" };

    for (auto& f : folders)
        folderNames.add (f.getFullPathName());

    for (auto& e : Ucs::list())
        categoryNames.add (e.describe() + "  (" + e.catId + ")");

    const auto guessed = Ucs::fromName (clip.name);
    auto* box = new torq::AlertWindow ("Add to Library", "Files the clip's sound, as it plays (its effects, fades and gain), in the Sound Library: "
                                                         "a WAV file in the folder, with its category and tags in the file and in the library.",
                                       torq::MessageBoxIconType::NoIcon);
    box->addTextEditor ("name", clip.name, "Name");
    box->addComboBox ("category", categoryNames, "Category (UCS)");
    box->getComboBoxComponent ("category")->setSelectedItemIndex (guessed != nullptr ? (int) (guessed - Ucs::list().data()) + 1 : 0);
    box->addTextEditor ("tags", {}, "Tags (separated by commas)");
    box->addComboBox ("folder", folderNames, "Folder");
    box->getComboBoxComponent ("folder")->setSelectedItemIndex (0);
    box->addButton ("Add", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, clip, index, folders] (int result)
    {
        if (result != 1)
            return;

        const auto category = box->getComboBoxComponent ("category")->getSelectedItemIndex();
        const auto catId = category > 0 ? Ucs::list()[(size_t) category - 1].catId : torq::String();
        const auto folder = folders[torq::jmax (0, box->getComboBoxComponent ("folder")->getSelectedItemIndex())];
        const auto tags = SoundDesign::tagsFrom (box->getTextEditorContents ("tags"));
        const auto sound = SoundDesign::clipSound (clip);

        if (sound == nullptr)
        {
            showError ("Add to Library", "The clip plays no audio.");
            return;
        }

        const auto filed = SoundDesign::addToLibrary (*index, *sound, engine.session.getSampleRate(), folder,
                                                      box->getTextEditorContents ("name"), catId, tags, engine.formatManager);

        if (filed.error.isNotEmpty())
        {
            showError ("Add to Library", filed.error);
            return;
        }

        if (soundLibrary != nullptr)
            soundLibrary->getView().rescan();

        showNote ("Add to Library", filed.file.getFileName() + " is in the Sound Library"
                                        + (catId.isNotEmpty() ? ", in " + Ucs::byCatId (catId)->describe() : torq::String())
                                        + (tags.isEmpty() ? torq::String() : ", tagged " + tags.joinIntoString (", ")) + ".");
    }), true);
}

void MainComponent::askToStretchSelectedClip()
{
    auto* box = new torq::AlertWindow ("Stretch Clip", "The clip's new length, keeping its pitch.", torq::MessageBoxIconType::NoIcon);
    box->addTextEditor ("percent", "100", "Length (% of now, " + torq::String (torq::roundToInt (TimeStretch::shortest * 100.0)) + " to "
                                              + torq::String (torq::roundToInt (TimeStretch::longest * 100.0)) + ")");
    box->getTextEditor ("percent")->setInputRestrictions (6, ".0123456789");
    box->addButton ("Stretch", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        const auto ratio = box->getTextEditorContents ("percent").getDoubleValue() / 100.0;

        if (result != 1)
            return;

        if (ratio < TimeStretch::shortest || ratio > TimeStretch::longest)
            showError ("Stretch Clip", "The length must be from 50 % to 200 % of what it is now.");
        else if (std::abs (ratio - 1.0) > 1.0e-9)
            processSelectedClip ("Stretch Clip", "Stretched", [ratio, rate = engine.session.getSampleRate()] (const SessionClip& c, const auto& progress)
            {
                return SessionEdits::stretchedAudio (c, ratio, rate, progress);
            });
    }), true);
}

void MainComponent::askToShiftSelectedClip()
{
    auto* box = new torq::AlertWindow ("Shift Clip Pitch", "The clip's pitch, keeping its length.", torq::MessageBoxIconType::NoIcon);
    box->addTextEditor ("semitones", "0", "Semitones (-12 to +12)");
    box->getTextEditor ("semitones")->setInputRestrictions (6, "-+.0123456789");
    box->addButton ("Shift", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        const auto semitones = box->getTextEditorContents ("semitones").getDoubleValue();

        if (result != 1)
            return;

        if (std::abs (semitones) > TimeStretch::widestShift)
            showError ("Shift Clip Pitch", "The shift must be from -12 to +12 semitones.");
        else if (std::abs (semitones) > 1.0e-9)
            processSelectedClip ("Shift Clip Pitch", "Shifted", [semitones, rate = engine.session.getSampleRate()] (const SessionClip& c, const auto& progress)
            {
                return SessionEdits::pitchedAudio (c, semitones, rate, progress);
            });
    }), true);
}

void MainComponent::processSelectedClip (const torq::String& action, const torq::String& suffix,
                                         std::function<AudioDocument::Snapshot (const SessionClip&, const std::function<bool (float)>&)> process,
                                         bool keepEnd)
{
    const auto state = engine.session.getState();
    const auto clipId = multitrack.getSelectedClip();
    const auto where = state->findClip (clipId);

    if (! where.has_value())
        return;

    // Like a reversed clip, the processed audio gets a file of its own.
    const auto& clip = state->tracks[(size_t) where->first].clips[(size_t) where->second];

    if (clip.locked)
        return;

    if (clip.audio == nullptr || backgroundJob != nullptr)
        return;

    // Processed and written on a thread of its own, with a progress window and Cancel.
    const auto folder = recordingsFolder();
    const auto file = folder.getNonexistentChildFile (torq::File::createLegalFileName (clip.name) + " " + suffix, ".wav", false);
    const auto rate = state->sampleRate;
    auto stretched = std::make_shared<AudioDocument::Snapshot>();
    auto takes = std::make_shared<std::vector<SessionClip::Take>> (clip.takes.size());
    auto error = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, action + ": " + clip.name + "...",
        [this, clip, process, rate, folder, file, stretched, takes, error, suffix] (const std::function<bool (float)>& progress)
        {
            // The active take, then each other take alike, from the part the clip plays.
            const auto count = (float) torq::jmax ((size_t) 1, takes->size());
            const auto share = [&progress, count] (int i) { return [&progress, count, i] (float p) { return progress (((float) i + p) / count); }; };
            *stretched = process (clip, share (0));

            if (*stretched == nullptr)
                return false;

            if (! folder.createDirectory())
            {
                *error = "Could not make the folder " + folder.getFullPathName();
                return true;
            }

            *error = AudioFileIO::save (**stretched, rate, file, 32, engine.formatManager);
            auto done = 1;

            for (int i = 0; i < (int) takes->size() && error->isEmpty(); ++i)
            {
                if (i == clip.activeTake)
                    continue;

                auto audio = process (SessionEdits::takeAsPlayed (clip, i), share (done++));

                if (audio == nullptr)
                    return false;

                const auto takeFile = folder.getNonexistentChildFile (torq::File::createLegalFileName (clip.name) + " " + suffix
                                                                          + " Take " + torq::String (i + 1), ".wav", false);
                *error = AudioFileIO::save (*audio, rate, takeFile, 32, engine.formatManager);
                (*takes)[(size_t) i] = { takeFile, std::move (audio), 0 };
            }

            return true;
        },
        [this, clipId, file, stretched, takes, error, action, keepEnd]
        {
            if (error->isNotEmpty())
            {
                showError (action, *error);
                return;
            }

            auto next = *engine.session.getState();

            if (SessionEdits::stretchClip (next, clipId, file, *stretched, keepEnd, *takes))
                engine.session.apply (std::move (next), action);
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::chooseStemsFolder (bool folders)
{
    const auto session = engine.session.getFile();
    chooser = std::make_unique<torq::FileChooser> (folders ? "Export folder stems to" : "Export stems to", session != torq::File() ? session.getParentDirectory()
                                                                                          : torq::File::getSpecialLocation (torq::File::userMusicDirectory));
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectDirectories,
                          [this, folders] (const torq::FileChooser& fc)
                          {
                              const auto folder = fc.getResult();

                              if (folder == torq::File())
                                  return;

                              // The time range if there is one, otherwise the whole session from its start.
                              const auto timeRange = multitrack.getTimeSelection();
                              const auto range = ! timeRange.isEmpty() ? timeRange
                                                                       : torq::Range<torq::int64> (0, engine.session.getState()->getLength());

                              // Loudness: as mixed, or each stem given the one gain that brings the whole mix to a spec.
                              auto* box = new torq::AlertWindow (folders ? "Export Folder Stems" : "Export Stems",
                                                                 "To a delivery spec, every stem gets the same gain: the one that brings the "
                                                                 "whole mix to the spec's loudness, so the stems still add up to that mix. "
                                                                 "No limiter is used, and the report says when the mix would need one.",
                                                                 torq::MessageBoxIconType::NoIcon, this);
                              box->addComboBox ("loudness", loudnessChoices(), "Loudness");
                              box->getComboBoxComponent ("loudness")->setSelectedItemIndex (0);
                              box->addButton ("Export", 1, torq::KeyPress (torq::KeyPress::returnKey));
                              box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
                              box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, folder, range, folders] (int result)
                              {
                                  if (result == 1)
                                      exportStems (folder, range, folders, loudnessChoice (box->getComboBoxComponent ("loudness")->getSelectedItemIndex()));
                              }), true);
                          });
}

void MainComponent::chooseRegionsFolder()
{
    const auto session = engine.session.getFile();
    chooser = std::make_unique<torq::FileChooser> ("Export regions to", session != torq::File() ? session.getParentDirectory()
                                                                                           : torq::File::getSpecialLocation (torq::File::userMusicDirectory));
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectDirectories,
                          [this] (const torq::FileChooser& fc)
                          {
                              if (const auto folder = fc.getResult(); folder != torq::File())
                                  exportRegions (folder);
                          });
}

void MainComponent::exportRegions (const torq::File& folder)
{
    const auto state = engine.session.getState();
    const auto rate = engine.session.getSampleRate();
    const auto sessionName = engine.session.getFile() != torq::File() ? engine.session.getFile().getFileNameWithoutExtension()
                                                                      : torq::String ("Session");
    const auto regions = std::make_shared<const std::vector<std::pair<torq::Range<torq::int64>, torq::File>>> (Bounce::regionFiles (*state, sessionName, folder));
    auto effects = std::make_shared<std::map<torq::uint32, std::unique_ptr<torq::XmlElement>>>();

    for (auto& track : state->tracks)
        if (auto xml = engine.getTrackEffects().createXml (track.id))
            (*effects)[track.id] = std::move (xml);

    // Fresh plug-ins for each region, so none carries another's tail; kept until the job is
    // deleted on the message thread.
    auto inserts = std::make_shared<std::vector<std::unique_ptr<TrackEffects>>>();
    auto errors = std::make_shared<torq::StringArray>();
    auto warnings = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Exporting regions...",
        [this, state, regions, effects, inserts, errors, warnings, rate] (const std::function<bool (float)>& progress)
        {
            const auto count = (float) regions->size();

            for (size_t i = 0; i < regions->size(); ++i)
            {
                const auto& [range, file] = (*regions)[i];
                inserts->push_back (std::make_unique<TrackEffects>());
                const auto missing = OfflineRender::loadTrackEffects (*effects, engine.pluginFormatManager, rate, *inserts->back());

                if (i == 0)
                    *warnings = missing;

                torq::AudioBuffer<float> mix;
                const auto part = [&progress, i, count] (float p) { return progress (((float) i + p) / count); };

                if (! OfflineRender::mixSession (*state, range, mix, inserts->back().get(), part))
                    return false;

                if (const auto error = AudioFileIO::save (*AudioEdits::fromBuffer (std::move (mix)), rate, file, 32, engine.formatManager);
                    error.isNotEmpty())
                    errors->add (error);
            }

            return true;
        },
        [errors, warnings, folder]
        {
            if (! errors->isEmpty())
                showError ("Export Regions", errors->joinIntoString ("\n"));
            else if (warnings->isNotEmpty())
                showError ("Export Regions", "The regions were written to " + folder.getFullPathName()
                                                 + " without these effects, which could not be loaded:\n" + *warnings);
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::exportStems (const torq::File& folder, torq::Range<torq::int64> range, bool folders, std::optional<Delivery::Spec> spec)
{
    const auto state = engine.session.getState();
    const auto rate = engine.session.getSampleRate();
    const auto sessionName = engine.session.getFile() != torq::File() ? engine.session.getFile().getFileNameWithoutExtension()
                                                                      : torq::String ("Session");
    struct Stem
    {
        // Move only: MSVC's std::map isn't nothrow-movable, so without this a growing vector
        // would try to copy the plug-in states.
        Stem() = default;
        Stem (Stem&&) = default;
        Stem& operator= (Stem&&) = default;
        Stem (const Stem&) = delete;
        Stem& operator= (const Stem&) = delete;

        std::shared_ptr<const SessionState> alone;
        std::map<torq::uint32, std::unique_ptr<torq::XmlElement>> effects;   // of each track and bus in it
        torq::File file;
    };

    // A track alone, or a folder with what is in it.
    auto stems = std::make_shared<std::vector<Stem>>();
    const auto ids = folders ? Bounce::stemFolders (*state) : Bounce::stemTracks (*state);

    for (size_t i = 0; i < ids.size(); ++i)
    {
        Stem stem;
        stem.alone = std::make_shared<const SessionState> (folders ? Bounce::isolateFolder (*state, ids[i]) : Bounce::isolate (*state, ids[i]));
        stem.file = folder.getChildFile (Bounce::stemFileName (sessionName, (int) i + 1, state->findTrack (ids[i])->name));

        for (auto& t : stem.alone->tracks)
            if (auto xml = engine.getTrackEffects().createXml (t.id))
                stem.effects[t.id] = std::move (xml);

        stems->push_back (std::move (stem));
    }

    // To a delivery spec: the whole mix too, measured for the one gain they all get.
    std::map<torq::uint32, std::unique_ptr<torq::XmlElement>> mixEffects;

    if (spec.has_value())
        for (auto& t : state->tracks)
            if (auto xml = engine.getTrackEffects().createXml (t.id))
                mixEffects[t.id] = std::move (xml);

    auto mixChains = std::make_shared<decltype (mixEffects)> (std::move (mixEffects));

    // Fresh plug-ins for each stem, kept until the job is deleted on the message thread.
    auto inserts = std::make_shared<std::vector<std::unique_ptr<TrackEffects>>>();
    auto errors = std::make_shared<torq::StringArray>();
    auto warnings = std::make_shared<torq::String>();
    auto report = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Exporting stems...",
        [this, state, stems, inserts, errors, warnings, report, mixChains, rate, range, spec, sessionName] (const std::function<bool (float)>& progress)
        {
            const auto count = (float) stems->size() + (spec.has_value() ? 1.0f : 0.0f);
            auto gainDb = 0.0;

            if (spec.has_value())
            {
                inserts->push_back (std::make_unique<TrackEffects>());
                *warnings += OfflineRender::loadTrackEffects (*mixChains, engine.pluginFormatManager, rate, *inserts->back());
                torq::AudioBuffer<float> mix;

                if (! OfflineRender::mixSession (*state, range, mix, inserts->back().get(), [&progress, count] (float p) { return progress (p / count); }))
                    return false;

                const auto plan = Delivery::planStems (*spec, mix, rate, (int) stems->size(), sessionName + " stems");

                if (plan.error.isNotEmpty())
                {
                    errors->add (plan.error + " The stems were not written.");
                    return true;
                }

                gainDb = plan.gainDb;
                *report = plan.report;
            }

            const auto first = spec.has_value() ? 1.0f : 0.0f;

            for (size_t i = 0; i < stems->size(); ++i)
            {
                auto& stem = (*stems)[i];
                inserts->push_back (std::make_unique<TrackEffects>());
                *warnings += OfflineRender::loadTrackEffects (stem.effects, engine.pluginFormatManager, rate, *inserts->back());
                torq::AudioBuffer<float> mix;
                const auto part = [&progress, i, count, first] (float p) { return progress ((first + (float) i + p) / count); };

                if (! OfflineRender::mixSession (*stem.alone, range, mix, inserts->back().get(), part))
                    return false;

                if (spec.has_value())
                    mix.applyGain ((float) torq::Decibels::decibelsToGain (gainDb, -1000.0));

                if (const auto error = AudioFileIO::save (*AudioEdits::fromBuffer (std::move (mix)), rate, stem.file, 32, engine.formatManager);
                    error.isNotEmpty())
                    errors->add (error);
            }

            return true;
        },
        [this, errors, warnings, report, folder, sessionName]
        {
            if (! errors->isEmpty())
                showError ("Export Stems", errors->joinIntoString ("\n"));
            else if (warnings->isNotEmpty())
                showError ("Export Stems", "The stems were written to " + folder.getFullPathName()
                                               + " without these effects, which could not be loaded:\n" + *warnings);

            if (errors->isEmpty() && report->isNotEmpty())
                showDeliveryReport (*report, folder.getChildFile (sessionName + ".wav"));
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::saveSessionCopyWithAudio()
{
    const auto current = engine.session.getFile();
    const auto name = current != torq::File() ? current.getFileNameWithoutExtension() : torq::String ("Untitled");
    chooser = std::make_unique<torq::FileChooser> ("Save a copy with audio, in a new folder",
                                                   torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile (name + " Copy"));
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
                          {
                              const auto folder = fc.getResult();

                              if (folder == torq::File())
                                  return;

                              // A folder of its own: the session file and its Audio folder inside.
                              if (folder.exists() || ! folder.createDirectory())
                              {
                                  showError ("Save a Copy with Audio", folder.getFullPathName() + " already exists or can't be made; choose a new name.");
                                  return;
                              }

                              torq::StringArray missing;
                              const auto file = folder.getChildFile (folder.getFileName() + ".tqsession");
                              const auto error = SessionCollect::save (*engine.session.getState(), file,
                                                                       [this] (torq::uint32 id) { return engine.getTrackEffects().createXml (id); }, missing);

                              if (error.isNotEmpty())
                                  showError ("Save a Copy with Audio", error);
                              else if (! missing.isEmpty())
                                  showError ("Save a Copy with Audio", "The copy was saved, but these files were missing and could not go with it:\n\n"
                                                                           + missing.joinIntoString ("\n"));
                          });
}

void MainComponent::saveSessionAs (std::function<void (bool)> done)
{
    const auto current = engine.session.getFile();
    chooser = std::make_unique<torq::FileChooser> ("Save session",
                                                   current != torq::File() ? current
                                                                           : torq::File::getSpecialLocation (torq::File::userMusicDirectory)
                                                                                 .getChildFile ("Untitled.tqsession"),
                                                   "*.tqsession");
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [this, done] (const torq::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == torq::File())
                              {
                                  if (done != nullptr) done (false);
                                  return;
                              }

                              file = file.withFileExtension ("tqsession");
                              const auto error = SessionFile::save (*engine.session.getState(), file, [this] (torq::uint32 id) { return engine.getTrackEffects().createXml (id); });

                              if (error.isNotEmpty())
                              {
                                  showError ("Save Session", error);
                              }
                              else
                              {
                                  engine.session.markSaved (file);
                                  noteRecent (file);
                              }

                              if (done != nullptr)
                                  done (error.isEmpty());
                          });
}

void MainComponent::chooseFilesForSession()
{
    auto* preview = makeOpenPreview();
    chooser = std::make_unique<torq::FileChooser> ("Import audio", engine.document.getFile().getParentDirectory(),
                                                   openWildcard());
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const torq::FileChooser& fc)
                          {
                              engine.auditionFile ({});
                              torq::StringArray paths;

                              for (auto& f : fc.getResults())
                                  paths.add (f.getFullPathName());

                              if (! paths.isEmpty())
                                  addFilesToSession (paths, -1, multitrack.getCursor());
                          },
                          preview);
}

void MainComponent::toggleRecordNotes()
{
    if (recordingNotes)
    {
        finishRecordingNotes();
        return;
    }

    const auto state = engine.session.getState();
    auto& player = engine.getPlayer();
    const auto soloPat = player.getSoloPattern();

    torq::uint32 targetTrackId = 0;

    if (soloPat != 0)
    {
        // In PAT mode, prefer the highlighted Pattern Editor channel, else the selected Multitrack
        // instrument track, else the first instrument track in the session.
        if (auto it = madePanels.find (Panels::patternEditor); it != madePanels.end())
            if (auto* pe = dynamic_cast<PatternEditorView*> (it->second.get()))
                if (const auto chId = pe->getSelectedChannelTrackId(); chId != 0)
                    if (const auto* tr = state->findTrack (chId); tr != nullptr && tr->takesNoteClips())
                        targetTrackId = chId;

        if (targetTrackId == 0)
        {
            const auto track = multitrack.getSelectedTrack();
            if (torq::isPositiveAndBelow (track, (int) state->tracks.size()) && state->tracks[(size_t) track].takesNoteClips())
                targetTrackId = state->tracks[(size_t) track].id;
        }

        if (targetTrackId == 0)
            for (auto& tr : state->tracks)
                if (tr.takesNoteClips())
                {
                    targetTrackId = tr.id;
                    break;
                }
    }
    else
    {
        const auto track = multitrack.getSelectedTrack();
        if (torq::isPositiveAndBelow (track, (int) state->tracks.size()) && state->tracks[(size_t) track].takesNoteClips())
            targetTrackId = state->tracks[(size_t) track].id;
    }

    if (! multitrackMode || targetTrackId == 0)
    {
        showError ("Record Notes", "Select an instrument track to record notes onto (Multitrack > Add Instrument Track... makes one).");
        return;
    }

    engine.getLiveMidi().setTrack (targetTrackId);
    noteRecordPatternId = soloPat;
    noteRecordStart = soloPat != 0 ? 0 : (player.isPlaying() ? player.getPositionFrames() : multitrack.getCursor());
    engine.getLiveMidi().startCapture();
    recordingNotes = true;

    if (! player.isPlaying())
        togglePlay();

    commands.commandStatusChanged();
}

void MainComponent::finishRecordingNotes()
{
    if (! recordingNotes)
        return;

    auto& player = engine.getPlayer();
    const auto patId = noteRecordPatternId;
    noteRecordPatternId = 0;

    if (patId != 0)
    {
        auto next = *engine.session.getState();
        const auto* pat = next.findPattern (patId);
        const auto patLen = pat != nullptr ? torq::jmax ((torq::int64) 1, pat->lengthFrames (next.tempoMap())) : (torq::int64) 96000;
        const auto capture = engine.getLiveMidi().stopCapture (patLen);
        recordingNotes = false;
        commands.commandStatusChanged();

        if (capture.notes.empty())
        {
            showNote ("Record into Pattern", "No notes were played, so the pattern was left unchanged.");
            return;
        }

        auto clip = MidiIn::clipOf (capture, 0);
        const auto trackId = engine.getLiveMidi().getTrack();
        if (SessionEdits::mergePatternChannelNotes (next, patId, trackId, clip.notes, clip.lanes))
        {
            engine.session.apply (std::move (next), "Record into Pattern");
            if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
            {
                pe->setActivePattern (patId);
                pe->setSelectedChannel (trackId, false);
            }
        }
        return;
    }

    const auto end = torq::jmax (noteRecordStart + 1, player.isPlaying() ? player.getPositionFrames() : multitrack.getCursor());
    const auto capture = engine.getLiveMidi().stopCapture (end);
    recordingNotes = false;
    commands.commandStatusChanged();

    if (capture.notes.empty())
    {
        showNote ("Record Notes", "No notes were played, so no clip was made.");
        return;
    }

    auto clip = MidiIn::clipOf (capture, noteRecordStart);
    auto next = *engine.session.getState();

    if (const auto id = SessionEdits::addNoteClip (next, engine.getLiveMidi().getTrack(), std::move (clip)); id != 0)
    {
        engine.session.apply (std::move (next), "Record Notes");
        multitrack.selectNoteClip (id);
    }
}

void MainComponent::transportFromController (ControlSurface::Transport t)
{
    switch (t)
    {
        case ControlSurface::Transport::play:    if (! engine.getPlayer().isPlaying()) togglePlay(); break;
        case ControlSurface::Transport::stop:    stopTransport(); break;
        case ControlSurface::Transport::record:  toggleRecord(); break;
        case ControlSurface::Transport::rewind:  commands.invokeDirectly (cmdGoToStart, true); break;
        case ControlSurface::Transport::forward: commands.invokeDirectly (cmdGoToEnd, true); break;
    }
}

void MainComponent::addMidiLearnMenu (torq::PopupMenu& menu, torq::uint32 trackId)
{
    const auto state = engine.session.getState();
    const auto* t = state->findTrack (trackId);

    if (t == nullptr || midiLearn == nullptr)
        return;

    torq::PopupMenu learn;
    auto any = false;

    for (auto [kind, name] : { std::pair { MidiBinding::Kind::volume, "Volume" }, std::pair { MidiBinding::Kind::pan, "Pan" },
                               std::pair { MidiBinding::Kind::mute, "Mute" }, std::pair { MidiBinding::Kind::solo, "Solo" } })
    {
        if (kind == MidiBinding::Kind::pan && t->isControl())
            continue;

        const MidiBinding::Target target { kind, trackId };
        torq::String text (name);

        for (auto& b : state->midiBindings)
            if (b.target == target)
            {
                text << " (CC " << b.controller << ", channel " << b.channel << ")";
                any = true;
            }

        learn.addItem (text + "...", [this, target, what = t->name + "'s " + torq::String (name).toLowerCase()] { startMidiLearn (target, what); });
    }

    learn.addSeparator();
    learn.addItem ("Forget", any, false, [this, trackId]
    {
        auto next = *engine.session.getState();

        if (SessionEdits::unbindMidi (next, trackId) > 0)
            engine.session.apply (std::move (next), "Forget MIDI Learn");
    });

    menu.addSubMenu ("MIDI Learn", learn);
}

void MainComponent::startMidiLearn (const MidiBinding::Target& target, const torq::String& what)
{
    if (midiLearn == nullptr)
        return;

    midiLearn->learn (target);
    showNote ("MIDI Learn", "Move a knob, fader or button on your controller (an input turned on in Settings > Audio): it will move " + what + ".");
}

void MainComponent::showControlSurfaceDialog()
{
    const auto inputs = torq::MidiInput::getAvailableDevices();
    const auto outputs = torq::MidiOutput::getAvailableDevices();
    auto* settings = appProperties.getUserSettings();
    const auto in = settings->getValue (surfaceInKey), out = settings->getValue (surfaceOutKey);

    torq::StringArray inNames { "None" }, outNames { "None" };
    int inIndex = 0, outIndex = 0;

    for (int i = 0; i < inputs.size(); ++i)
    {
        inNames.add (inputs[i].name);
        inIndex = inputs[i].identifier == in ? i + 1 : inIndex;
    }

    for (int i = 0; i < outputs.size(); ++i)
    {
        outNames.add (outputs[i].name);
        outIndex = outputs[i].identifier == out ? i + 1 : outIndex;
    }

    auto* window = new torq::AlertWindow ("Control Surface", "A Mackie Control surface, or one in its Mackie Control (MCU) mode: the MIDI port it "
                                                             "sends on, and the one it listens on.", torq::MessageBoxIconType::NoIcon);
    window->addComboBox ("in", inNames, "From the surface");
    window->addComboBox ("out", outNames, "To the surface");
    window->getComboBoxComponent ("in")->setSelectedItemIndex (inIndex, torq::dontSendNotification);
    window->getComboBoxComponent ("out")->setSelectedItemIndex (outIndex, torq::dontSendNotification);
    window->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    window->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    const torq::Component::SafePointer<MainComponent> safe (this);

    window->enterModalState (true, torq::ModalCallbackFunction::create ([safe, window, inputs, outputs] (int result)
    {
        if (result != 1 || safe == nullptr || safe->surface == nullptr)
            return;

        const auto i = window->getComboBoxComponent ("in")->getSelectedItemIndex() - 1;
        const auto o = window->getComboBoxComponent ("out")->getSelectedItemIndex() - 1;
        const auto inId = torq::isPositiveAndBelow (i, inputs.size()) ? inputs[i].identifier : torq::String();
        const auto outId = torq::isPositiveAndBelow (o, outputs.size()) ? outputs[o].identifier : torq::String();
        auto* s = safe->appProperties.getUserSettings();
        s->setValue (surfaceInKey, inId);
        s->setValue (surfaceOutKey, outId);

        if (const auto error = safe->surface->open (inId, outId); error.isNotEmpty())
            showNote ("Control Surface", error);

        safe->commands.commandStatusChanged();
    }), true);
}

void MainComponent::captureMidi()
{
    auto& live = engine.getLiveMidi();
    const auto recent = live.takeRecent();
    const auto state = engine.session.getState();
    const auto clip = MidiIn::clipOfRecent (recent, multitrack.getCursor(), state->sampleRate);

    if (clip.notes.empty())
    {
        showNote ("Capture MIDI", "No notes were played in the last minute, so no clip was made.");
        return;
    }

    // Onto the track the notes played (the selected one's instrument), or a new instrument track.
    auto next = *state;
    const auto* track = next.findTrack (live.getTrack());
    const auto trackId = track != nullptr && track->takesNoteClips() ? track->id : next.addInstrumentTrack().id;

    if (const auto id = SessionEdits::addNoteClip (next, trackId, clip); id != 0)
    {
        engine.session.apply (std::move (next), "Capture MIDI");
        multitrack.selectNoteClip (id);
    }
}

void MainComponent::chooseMidiFiles()
{
    chooser = std::make_unique<torq::FileChooser> ("Import MIDI file", engine.document.getFile().getParentDirectory(), "*.mid;*.midi");
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const torq::FileChooser& fc)
                          {
                              torq::StringArray paths;

                              for (auto& f : fc.getResults())
                                  paths.add (f.getFullPathName());

                              if (! paths.isEmpty())
                                  importMidiFiles (paths, multitrack.getCursor());
                          });
}

void MainComponent::importMidiFiles (const torq::StringArray& files, torq::int64 frame)
{
    auto next = *engine.session.getState();
    torq::StringArray errors;
    int added = 0;
    torq::uint32 first = 0;

    for (auto& path : files)
    {
        auto imported = MidiIn::importFile (torq::File (path), next.sampleRate);

        if (imported.error.isNotEmpty())
        {
            errors.add (imported.error);
            continue;
        }

        for (auto& clip : imported.clips)
        {
            auto& track = next.addInstrumentTrack();
            track.name = clip.name;
            clip.position = torq::jmax ((torq::int64) 0, frame);

            if (const auto id = SessionEdits::addNoteClip (next, track.id, std::move (clip)); id != 0)
            {
                first = first == 0 ? id : first;
                ++added;
            }
        }
    }

    if (added > 0)
    {
        engine.session.apply (std::move (next), added == 1 ? "Import MIDI" : "Import " + torq::String (added) + " MIDI Tracks");
        multitrack.selectNoteClip (first);
    }

    if (! errors.isEmpty())
        showError ("Import MIDI File", errors.joinIntoString ("\n"));
}

torq::int64 MainComponent::addFilesToSession (const torq::StringArray& files, int track, torq::int64 frame)
{
    auto next = *engine.session.getState();
    torq::StringArray errors;
    int added = 0;
    torq::int64 firstEnd = -1;
    torq::StringArray midiFiles;

    for (auto& path : files)
    {
        const torq::File file (path);

        // MIDI files go in as note clips, after the audio.
        if (file.hasFileExtension ("mid;midi"))
        {
            midiFiles.add (path);
            continue;
        }

        auto loaded = AudioFileIO::load (file, engine.formatManager);

        if (loaded.error.isNotEmpty())
        {
            errors.add (file.getFileName() + ": " + loaded.error);
            continue;
        }

        // An empty session takes the first file's rate; later files are converted to it.
        if (next.getLength() == 0 && added == 0)
            next.sampleRate = loaded.sampleRate;
        else if (! torq::exactlyEqual (loaded.sampleRate, next.sampleRate))
            loaded.snapshot = SampleRateConverter::convert (*loaded.snapshot, loaded.sampleRate, next.sampleRate);

        // The first file goes on the track it was dropped on; the rest on new tracks.
        if (added == 0)
            firstEnd = frame + loaded.snapshot->getNumFrames();

        SessionEdits::addClip (next, added == 0 ? track : -1, file, loaded.snapshot, frame);
        ++added;
    }

    if (added > 0)
    {
        engine.getPlayer().pause();
        engine.session.apply (std::move (next), added == 1 ? "Import Audio" : "Import " + torq::String (added) + " Files");
        setMultitrack (true);
    }

    if (! errors.isEmpty())
        showError ("Import Audio", errors.joinIntoString ("\n"));

    if (! midiFiles.isEmpty())
    {
        setMultitrack (true);
        const auto cur = engine.session.getState();
        if (cur != nullptr && torq::isPositiveAndBelow (track, (int) cur->tracks.size()) && cur->tracks[(size_t) track].takesPatternClips())
            importMidiFilesAsPattern (midiFiles, track, frame);
        else
            importMidiFiles (midiFiles, frame);
    }

    return firstEnd;
}

void MainComponent::addOpenFileToSession (int index, int track, torq::int64 frame)
{
    if (! torq::isPositiveAndBelow (index, openFiles.size()))
        return;

    if (! openFiles.documentAt (index).hasAudio())
    {
        showError ("Add to Session", openFiles.nameAt (index) + " is empty: there is nothing to add.");
        return;
    }

    auto next = *engine.session.getState();

    if (openFiles.addToSession (next, index, track, frame) == 0)
        return;

    engine.getPlayer().pause();
    engine.session.apply (std::move (next), "Add " + openFiles.nameAt (index));
    setMultitrack (true);
}

void MainComponent::openDocument (const torq::File& file)
{
    if (! file.existsAsFile())
        return;

    if (isRecording())
    {
        showError ("Can't open " + file.getFileName(), "Stop recording first.");
        return;
    }

    if (RecentFiles::isSession (file))
        confirmDiscardSession ([this, file] { openSession (file); });
    else if (Project::isProject (file))
        openProject (file);
    else if (isFlpProjectFile (file))
        confirmDiscardSession ([this, file] { importFlpProject (file); });
    else
        openFile (file);
}

void MainComponent::openDocuments (const torq::Array<torq::File>& chosen)
{
    torq::Array<torq::File> audio;
    torq::File sequence;

    for (auto& file : chosen)
    {
        if (! file.existsAsFile())
            continue;

        if (RecentFiles::isSession (file) || Project::isProject (file) || isFlpProjectFile (file))
        {
            openDocument (file);   // a session or project takes the place of the rest
            return;
        }

        if (file.hasFileExtension (SequenceFile::extension))
            sequence = file;   // the Sequencer holds one: the last one named opens
        else if (file.hasFileExtension (SequenceKit::extension))
        {
            addSequenceToSession (file, (int) engine.session.getState()->tracks.size(), multitrack.getCursor(), true);
            dock->show (Panels::editor);   // the session it went into, in front of the Sequencer
        }
        else
            audio.add (file);
    }

    // A sequence opens in the Sequencer (a factory preset as a new copy), as Edit in Sequencer
    // does; a kit goes into the session at the cursor, as a double-click in the library puts it.
    if (sequence != torq::File())
        editInSequencer (sequence);

    if (audio.isEmpty())
        return;

    if (isRecording())
    {
        showError ("Can't open files", "Stop recording first.");
        return;
    }

    // All but the last are read and set aside unseen, so each is fitted to the window when first
    // shown; the one showing now keeps its place. The ones that can't be read are listed once.
    torq::StringArray errors;
    auto opened = 0;
    auto showingUnseen = false;   // the editor holds a file adopted here that hasn't been laid out yet
    stopPreview();

    for (auto& file : audio)
    {
        if (const auto index = openFiles.indexOf (file); index >= 0)
        {
            switchToFile (index);
            showingUnseen = false;
            ++opened;
            continue;
        }

        auto loaded = AudioFileIO::load (file, engine.formatManager);

        if (loaded.error.isNotEmpty())
        {
            errors.add (file.getFileName() + ": " + loaded.error);
            continue;
        }

        openFiles.prepareForAnother (showingUnseen ? FilePlace {} : waveform.getPlace());
        engine.adoptFile (file, std::move (loaded));
        showingUnseen = true;

        if (Video::isVideoFile (file))
            showVideoPanel();
        noteRecent (file);
        ++opened;
    }

    if (opened > 0)
    {
        setMultitrack (false);
        refreshTitle();
    }

    if (! errors.isEmpty())
        showError (errors.size() == 1 ? torq::String ("Can't open file") : torq::String ("Can't open some files"), errors.joinIntoString ("\n"));
}

void MainComponent::openFile (const torq::File& file)
{
    if (isRecording())
        return;

    // A file already open is switched to; another opens beside the files open.
    if (const auto index = openFiles.indexOf (file); index >= 0)
    {
        switchToFile (index);
        setMultitrack (false);
        return;
    }

    stopPreview();
    auto loaded = AudioFileIO::load (file, engine.formatManager);

    if (loaded.error.isNotEmpty())
    {
        showError ("Can't open file", file.getFullPathName() + "\n\n" + loaded.error);
        return;
    }

    openFiles.prepareForAnother (waveform.getPlace());
    engine.adoptFile (file, std::move (loaded));
    setMultitrack (false);
    noteRecent (file);

    if (Video::isVideoFile (file))
        showVideoPanel();
    refreshTitle();
}

void MainComponent::switchToFile (int index)
{
    if (isRecording())
        return;

    stopPreview();

    if (const auto place = openFiles.activate (index, waveform.getPlace()))
        waveform.setPlace (*place);

    setMultitrack (false);
    refreshTitle();
    timerCallback();
    commands.commandStatusChanged();
}

void MainComponent::closeFile (int index)
{
    if (isRecording() || ! torq::isPositiveAndBelow (index, openFiles.size()))
        return;

    const auto finish = [this]
    {
        stopPreview();

        if (const auto place = openFiles.close (openFiles.getActiveIndex()))
            waveform.setPlace (*place);

        refreshTitle();
        timerCallback();
        commands.commandStatusChanged();
    };

    // One without changes closes where it is; one with them is shown first, to be asked about.
    const auto& doc = openFiles.documentAt (index);

    if (doc.isDirty() && doc.hasAudio())
    {
        switchToFile (index);
        confirmDiscardChanges (finish);
    }
    else if (index == openFiles.getActiveIndex())
    {
        finish();
    }
    else
    {
        openFiles.close (index);
        commands.commandStatusChanged();
    }
}

void MainComponent::confirmAllFiles (std::function<void()> proceed, int from)
{
    for (auto index : openFiles.unsaved())
    {
        if (index < from)
            continue;

        switchToFile (index);
        confirmDiscardChanges ([this, proceed, index] { confirmAllFiles (proceed, index + 1); });
        return;
    }

    proceed();
}

void MainComponent::noteRecent (const torq::File& file)
{
    RecentFiles::note (recentFiles, file, *appProperties.getUserSettings());
    menuItemsChanged();
}

void MainComponent::setTheme (const torq::String& theme, const torq::String& accentName, const torq::String& waveformName)
{
    auto* settings = appProperties.getUserSettings();

    // Choosing an accent here shows it: the current workspace gives up one of its own.
    if (accentName != settings->getValue (accentKey, "Blue") && workspaces->current().accent.isNotEmpty())
    {
        workspaces->setAccent ({});
        layoutChanged();
    }

    settings->setValue (themeKey, theme);
    settings->setValue (accentKey, accentName);
    settings->setValue (waveformColourKey, waveformName);
    applyLook();
    menuItemsChanged();
}

torq::String MainComponent::lookAccent()
{
    const auto own = workspaces != nullptr ? workspaces->current().accent : torq::String();
    return Theme::accentNames().contains (own) ? own : appProperties.getUserSettings()->getValue (accentKey, "Blue");
}

void MainComponent::applyLook()
{
    auto* settings = appProperties.getUserSettings();
    Theme::apply (Theme::make (settings->getValue (themeKey, "Dark"), lookAccent(), settings->getValue (waveformColourKey, "Theme")));
}

void MainComponent::menuItemSelected (int menuItemId, int)
{
    if (const auto themes = Theme::themeNames(); torq::isPositiveAndBelow (menuItemId - themeBaseId, themes.size()))
    {
        setTheme (themes[menuItemId - themeBaseId], appProperties.getUserSettings()->getValue (accentKey, "Blue"),
                  appProperties.getUserSettings()->getValue (waveformColourKey, "Theme"));
        return;
    }

    if (const auto accents = Theme::accentNames(); torq::isPositiveAndBelow (menuItemId - accentBaseId, accents.size()))
    {
        setTheme (Theme::current().name, accents[menuItemId - accentBaseId], appProperties.getUserSettings()->getValue (waveformColourKey, "Theme"));
        return;
    }

    if (const auto waveforms = Theme::waveformNames(); torq::isPositiveAndBelow (menuItemId - waveformColourBaseId, waveforms.size()))
    {
        setTheme (Theme::current().name, appProperties.getUserSettings()->getValue (accentKey, "Blue"), waveforms[menuItemId - waveformColourBaseId]);
        return;
    }

    if (torq::isPositiveAndBelow (menuItemId - midiClockBaseId, 65))
    {
        const auto outputs = torq::MidiOutput::getAvailableDevices();
        const auto index = menuItemId - midiClockBaseId - 1;
        const auto port = torq::isPositiveAndBelow (index, outputs.size()) ? outputs[index].identifier : torq::String();
        engine.setMidiClockPort (port);
        appProperties.getUserSettings()->setValue (midiClockKey, port);
        return;
    }

    if (torq::isPositiveAndBelow (menuItemId - sceneBaseId, maxSceneItems))
    {
        auto next = *engine.session.getState();
        const auto index = (size_t) (menuItemId - sceneBaseId);

        if (index < next.scenes.size() && SessionEdits::recallScene (next, next.scenes[index].id))
            engine.session.apply (std::move (next), "Recall Mixer Scene");

        return;
    }

    if (torq::isPositiveAndBelow (menuItemId - gridSizeBaseId, MultitrackView::gridSizeNames().size()))
    {
        multitrack.setGridSize ((MultitrackView::GridSize) (menuItemId - gridSizeBaseId));
        appProperties.getUserSettings()->setValue (gridSizeKey, menuItemId - gridSizeBaseId);
        return;
    }

    if (const auto accents = Theme::accentNames(); torq::isPositiveAndBelow (menuItemId - workspaceAccentBaseId, accents.size() + 1))
    {
        workspaces->setAccent (menuItemId == workspaceAccentBaseId ? torq::String() : accents[menuItemId - workspaceAccentBaseId - 1]);
        layoutChanged();
        applyLook();
        menuItemsChanged();
        return;
    }

    if (torq::isPositiveAndBelow (menuItemId - workspaceBaseId, (int) workspaces->all().size()))
    {
        selectWorkspace (workspaces->all()[(size_t) (menuItemId - workspaceBaseId)].name);
        return;
    }

    if (torq::isPositiveAndBelow (menuItemId - fadeShapeBaseId, (int) FadeShapes::all.size()))
    {
        fadeShape = FadeShapes::all[(size_t) (menuItemId - fadeShapeBaseId)];
        saveSettings();
        menuItemsChanged();
        return;
    }

    if (menuItemId == recentBaseId + RecentFiles::maxFiles)
    {
        RecentFiles::clear (recentFiles, *appProperties.getUserSettings());
        menuItemsChanged();
        return;
    }

    if (! torq::isPositiveAndBelow (menuItemId - recentBaseId, recentFiles.getNumFiles()))
        return;

    const auto file = recentFiles.getFile (menuItemId - recentBaseId);

    if (! file.existsAsFile())
        showError ("Can't open", file.getFullPathName() + " is no longer there.");
    else if (RecentFiles::isSession (file))
        confirmDiscardSession ([this, file] { openSession (file); });
    else if (Project::isProject (file))
        openProject (file);
    else
        openFile (file);
}

AuditionPreview* MainComponent::makeOpenPreview()
{
    chooser.reset();   // the last panel lets go of its preview first
    auto* settings = appProperties.getUserSettings();
    openPreview = std::make_unique<AuditionPreview> (engine.formatManager,
                                                     AuditionPreview::Player { [this] (const torq::File& f) { return engine.auditionFile (f); },
                                                                               [this] { return engine.getPlayer().isAuditioning(); } },
                                                     settings->getBoolValue (openPreviewKey, false));
    openPreview->onPreviewChanged = [settings] (bool on) { settings->setValue (openPreviewKey, on); };
    return openPreview.get();
}

torq::String MainComponent::openWildcard()
{
    auto wildcard = engine.formatManager.getWildcardForAllFormats();

    // With ffmpeg installed, the formats it reads too.
    if (Ffmpeg::find() != torq::File())
        for (const auto& e : Ffmpeg::importExtensions())
            if (! wildcard.containsIgnoreCase ("*." + e + ";") && ! wildcard.endsWithIgnoreCase ("*." + e))
                wildcard << ";*." << e;

    return wildcard;
}

void MainComponent::chooseFile()
{
    auto* preview = makeOpenPreview();
    // Audio files, and sessions and projects (each opened as such by openDocuments).
    chooser = std::make_unique<torq::FileChooser> ("Open audio file, session or project", engine.document.getFile().getParentDirectory(),
                                                   RecentFiles::openPatterns (openWildcard(), Project::extension));
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const torq::FileChooser& fc)
                          {
                              engine.auditionFile ({});
                              openDocuments (fc.getResults());
                          },
                          preview);
}

void MainComponent::save()
{
    auto& doc = engine.document;

    if (isEditingClip())
    {
        saveClipEdit ({});
        return;
    }

    // Formats we can't write (MP3, for example) or a depth the format can't hold go through Save As.
    if (doc.getFile().existsAsFile() && AudioFileIO::bitDepthsFor (doc.getFile(), engine.formatManager).contains (doc.getSourceBitDepth()))
        writeFile (doc.getFile(), doc.getSourceBitDepth(), {});
    else
        saveAs();
}

void MainComponent::saveAs (std::function<void (bool)> done)
{
    auto& doc = engine.document;
    const auto suggested = doc.getFile().withFileExtension (doc.getFile().hasFileExtension ("mp3;ogg") ? "wav" : doc.getFile().getFileExtension());

    askForAudioTarget ("Save As", suggested, [this, done] (const torq::File& file, int depth, bool throughRack)
    {
        if (file == torq::File())
        {
            if (done != nullptr) done (false);
            return;
        }

        if (throughRack)
            writeFileThroughRack (file, depth, done);
        else
            writeFile (file, depth, done);
    }, isRackHeard() && doc.hasAudio() && renderJob == nullptr);
}

void MainComponent::saveSelectionAs()
{
    const auto sel = waveform.getSelection();

    if (sel.isEmpty())
        return;

    const auto& doc = engine.document;
    const auto suggested = doc.getFile().getSiblingFile (doc.getFile().getFileNameWithoutExtension() + " selection").withFileExtension ("wav");

    askForAudioTarget ("Save Selection As", suggested, [this, sel] (const torq::File& file, int depth, bool throughRack)
    {
        if (file == torq::File())
            return;

        withSourceForWriting (throughRack, [this, sel, file, depth] (AudioDocument::Snapshot source)
        {
            if (source == nullptr)
                return;

            const auto& d = engine.document;

            if (const auto error = AudioFileIO::saveRange (*source, d.getSampleRate(), sel.getStart(), sel.getEnd(), file, depth,
                                                            engine.formatManager, d.getMarkers(), d.getInfo()); error.isNotEmpty())
                showError ("Save failed", error);
        });
    }, isRackHeard() && renderJob == nullptr);
}

void MainComponent::samplerFromSelection()
{
    const auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    const auto snapshot = doc.getSnapshot();
    const auto sel = waveform.getSelection();
    const auto part = sel.isEmpty() ? torq::Range<torq::int64> (0, snapshot->getNumFrames()) : sel;
    const auto name = (doc.getFile() != torq::File() ? doc.getFile().getFileNameWithoutExtension() : torq::String ("Untitled")) + (sel.isEmpty() ? "" : " selection");

    // A saved file as it stands is sampled where it is, the selection as the part played.
    if (doc.getFile().existsAsFile() && ! doc.isDirty())
    {
        addSamplerTrack ({ doc.getFile(), sel.isEmpty() ? torq::Range<torq::int64>() : part, name }, false, 0, 0);
        return;
    }

    if ((double) part.getLength() / doc.getSampleRate() > Sampler::longestSampleSeconds)
    {
        showError ("New Sampler Track from Selection", "A sample can be up to " + torq::String (torq::roundToInt (Sampler::longestSampleSeconds / 60.0))
                                                           + " minutes long: samples are held in memory, not played from disk. Select less.");
        return;
    }

    // Anything else is written into the Samples folder first, with the markers inside it.
    torq::AudioBuffer<float> audio (torq::jmin (2, snapshot->getNumChannels()), (int) part.getLength());
    snapshot->read (audio, 0, part.getStart(), (int) part.getLength());
    Markers markers;

    for (auto m : doc.getMarkers())
        if (m.start >= part.getStart() && m.start < part.getEnd())
        {
            m.length = torq::jmin (m.length, part.getEnd() - m.start);
            m.start -= part.getStart();
            markers.push_back (m);
        }

    torq::String error;

    if (const auto sound = SamplerTrack::written (audio, doc.getSampleRate(), name, markers, error))
        addSamplerTrack (*sound, false, 0, 0);
    else
        showError ("New Sampler Track from Selection", error);
}

void MainComponent::addSamplerTrack (const SamplerTrack::Sound& sound, bool slices, torq::int64 position, torq::uint32 fromClip)
{
    const auto title = slices ? "Slice to Sampler Track" : "New Sampler Track";
    const auto made = SamplerTrack::make (sound, slices);

    if (made.error.isNotEmpty() || made.effects == nullptr)
    {
        showError (title, made.error.isNotEmpty() ? made.error : sound.name + " could not be sampled.");
        return;
    }

    auto next = *engine.session.getState();
    const auto placed = SamplerTrack::place (next, made, position, fromClip);

    if (placed.trackId == 0)
        return;

    if (! multitrackMode)
        setMultitrack (true);

    engine.session.apply (std::move (next), title);
    engine.session.markEffectsChanged();
    engine.loadTrackEffects ({ { placed.trackId, made.effects } }, [this, trackId = placed.trackId, heading = torq::String (title)] (const torq::String& errors)
    {
        engine.session.sendChangeMessage();   // the track header shows the instrument

        if (errors.isNotEmpty())
            showError (heading, errors);
        else
            multitrack.showInstrumentWindow (trackId);
    });
}

void MainComponent::chooseFileRegionsFolder (bool betweenMarkers)
{
    const auto file = engine.document.getFile();
    chooser = std::make_unique<torq::FileChooser> (betweenMarkers ? "Save pieces to" : "Save regions to", file != torq::File() ? file.getParentDirectory()
                                                                                          : torq::File::getSpecialLocation (torq::File::userMusicDirectory));
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectDirectories,
                          [this, betweenMarkers] (const torq::FileChooser& fc)
                          {
                              if (const auto folder = fc.getResult(); folder != torq::File())
                                  saveFileRegions (folder, betweenMarkers);
                          });
}

void MainComponent::saveFileRegions (const torq::File& folder, bool betweenMarkers)
{
    if (backgroundJob != nullptr)
        return;

    withSourceForWriting (true, [this, folder, betweenMarkers] (AudioDocument::Snapshot source)
    {
        if (source != nullptr && backgroundJob == nullptr)
            saveFileRegionsFrom (std::move (source), folder, betweenMarkers);
    });
}

void MainComponent::saveFileRegionsFrom (AudioDocument::Snapshot snapshot, const torq::File& folder, bool betweenMarkers)
{
    const auto& doc = engine.document;
    const auto markers = doc.getMarkers();
    const auto rate = doc.getSampleRate();
    const auto name = doc.getFile() != torq::File() ? doc.getFile().getFileNameWithoutExtension() : torq::String ("Untitled");
    const auto regions = Bounce::regionFiles (betweenMarkers ? MarkerEdits::piecesBetweenPoints (markers, snapshot->getNumFrames()) : markers, name, folder);
    const auto title = torq::String (betweenMarkers ? "Save Pieces Between Markers As" : "Save Each Region As");
    const auto depths = AudioFileIO::bitDepthsFor (folder.getChildFile ("x.wav"), engine.formatManager);
    const auto depth = depths.contains (doc.getSourceBitDepth()) ? doc.getSourceBitDepth() : 32;
    auto errors = std::make_shared<torq::StringArray>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, betweenMarkers ? "Saving pieces..." : "Saving regions...",
        [this, snapshot, markers, rate, regions, depth, errors] (const std::function<bool (float)>& progress)
        {
            for (size_t i = 0; i < regions.size(); ++i)
            {
                if (! progress ((float) i / (float) regions.size()))
                    return false;

                const auto& [range, file] = regions[i];

                if (const auto error = AudioFileIO::saveRange (*snapshot, rate, range.getStart(), range.getEnd(), file, depth,
                                                               engine.formatManager, markers); error.isNotEmpty())
                    errors->add (error);
            }

            return true;
        },
        [errors, title]
        {
            if (! errors->isEmpty())
                showError (title, errors->joinIntoString ("\n"));
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::exportLossy()
{
    const auto& doc = engine.document;

    if (doc.getSnapshot() == nullptr || doc.getNumFrames() == 0 || backgroundJob != nullptr)
        return;

    const auto selection = waveform.getSelection();
    const auto base = doc.getFile() != torq::File() ? doc.getFile() : torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile ("Untitled");
    chooser = std::make_unique<torq::FileChooser> ("Export as MP3 or AAC", base.withFileExtension ("mp3"), "*.mp3;*.m4a");
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::warnAboutOverwriting,
                          [this, selection] (const torq::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == torq::File())
                                  return;

                              if (! LossyFiles::isLossy (file))
                                  file = file.withFileExtension ("mp3");

                              askLossySettings (file, selection);
                          });
}

void MainComponent::askLossySettings (const torq::File& file, torq::Range<torq::int64> selection)
{
    const auto kind = LossyFiles::kindFor (file);
    const auto isMp3 = kind == LossyFiles::Kind::mp3;
    const auto& doc = engine.document;
    std::vector<LossyFiles::Settings> choices;
    torq::StringArray names;

    if (isMp3)
        for (auto q : { 0, 2, 4 })
        {
            choices.push_back ({ kind, 0, true, q });
            names.add ("Variable, V" + torq::String (q) + (q == 0 ? " (best)" : ""));
        }

    for (auto kbps : LossyFiles::bitRates())
    {
        choices.push_back ({ kind, kbps });
        names.add ((isMp3 ? "Constant, " : "") + torq::String (kbps) + " kbps");
    }

    const auto rate = doc.getSampleRate();
    const auto written = LossyFiles::outputRate (rate);
    torq::String about = (isMp3 ? "MP3" : "AAC") + torq::String (" file: ") + file.getFileName() + ".";

    if (! torq::exactlyEqual (written, rate))
        about << "\nWritten at " << torq::String (written / 1000.0, 3).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") << " kHz.";

    if (! doc.getMarkers().empty())
        about << "\nMarkers are not kept.";

    auto* box = new torq::AlertWindow ("Export as MP3 or AAC", about, torq::MessageBoxIconType::NoIcon);
    box->addComboBox ("quality", names, isMp3 ? "Bit rate" : "Average bit rate");
    box->getComboBoxComponent ("quality")->setSelectedItemIndex (torq::jlimit (0, names.size() - 1, isMp3 ? lossyMp3Choice : lossyAacChoice));

    if (! selection.isEmpty())
    {
        box->addComboBox ("range", { "The selection", "The whole file" }, "What");
        box->getComboBoxComponent ("range")->setSelectedItemIndex (0);
    }

    const auto throughRack = rackSwitchFor (*box);
    box->addButton ("Export", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, file, selection, choices, isMp3, throughRack] (int result)
    {
        if (result != 1 || backgroundJob != nullptr)
            return;

        const auto index = box->getComboBoxComponent ("quality")->getSelectedItemIndex();
        (isMp3 ? lossyMp3Choice : lossyAacChoice) = index;
        const auto settings = choices[(size_t) index];
        const auto onlySelection = ! selection.isEmpty() && box->getComboBoxComponent ("range")->getSelectedItemIndex() == 0;

        withSourceForWriting (throughRack != nullptr && throughRack->getToggleState(),
                              [this, file, settings, onlySelection, selection] (AudioDocument::Snapshot source)
        {
            if (source == nullptr || backgroundJob != nullptr)
                return;

            const auto& d = engine.document;
            const auto snapshot = onlySelection ? AudioEdits::crop (*source, selection.getStart(), selection.getEnd()) : source;
            const auto sampleRate = d.getSampleRate();
            auto error = std::make_shared<torq::String>();
            const auto info = d.getInfo();

            backgroundJob = std::make_unique<BackgroundJob> (*this, "Exporting...",
                [snapshot, sampleRate, file, settings, error, info] (const std::function<bool (float)>& progress)
                {
                    *error = LossyFiles::write (*snapshot, sampleRate, file, settings, progress, info);
                    return *error != "Stopped.";
                },
                [error]
                {
                    if (error->isNotEmpty() && *error != "Stopped.")
                        showError ("Export as MP3 or AAC", *error);
                });
            backgroundJob->launchThread();
            commands.commandStatusChanged();
        });
    }), true);
}

std::shared_ptr<torq::ToggleButton> MainComponent::rackSwitchFor (torq::AlertWindow& box)
{
    if (! isRackHeard() || renderJob != nullptr)
        return nullptr;

    auto toggle = std::make_shared<torq::ToggleButton> ("Through the effects rack, as it plays");
    toggle->setSize (300, 24);
    toggle->setToggleState (true, torq::dontSendNotification);
    box.addCustomComponent (toggle.get());
    return toggle;
}

void MainComponent::exportWithFfmpeg()
{
    const auto& doc = engine.document;

    if (doc.getSnapshot() == nullptr || doc.getNumFrames() == 0 || backgroundJob != nullptr)
        return;

    const auto ffmpeg = Ffmpeg::find();

    if (ffmpeg == torq::File())
    {
        showError ("Export with ffmpeg", "This needs ffmpeg, which isn't installed. With Homebrew: brew install ffmpeg");
        return;
    }

    const auto selection = waveform.getSelection();
    const auto& targets = Ffmpeg::targets();
    torq::StringArray names;

    for (const auto& t : targets)
        names.add (t.name + " (." + t.extension + ")");

    auto* box = new torq::AlertWindow ("Export with ffmpeg", "Written by " + ffmpeg.getFullPathName() + ".", torq::MessageBoxIconType::NoIcon);
    box->addComboBox ("format", names, "Format");
    box->addComboBox ("rate", {}, "Bit rate");
    auto* format = box->getComboBoxComponent ("format");
    auto* bitRate = box->getComboBoxComponent ("rate");

    format->onChange = [format, bitRate, &targets]
    {
        const auto& t = targets[(size_t) torq::jmax (0, format->getSelectedItemIndex())];
        bitRate->clear (torq::dontSendNotification);

        for (auto kbps : t.bitRates)
            bitRate->addItem (torq::String (kbps) + " kbps", kbps);

        if (! t.hasBitRate)
            bitRate->addItem ("Lossless", 1);

        bitRate->setSelectedId (t.hasBitRate ? t.defaultBitRate : 1, torq::dontSendNotification);
        bitRate->setEnabled (t.hasBitRate);
    };
    format->setSelectedItemIndex (torq::jlimit (0, (int) targets.size() - 1, ffmpegTargetChoice), torq::sendNotificationSync);

    if (! selection.isEmpty())
    {
        box->addComboBox ("range", { "The selection", "The whole file" }, "What");
        box->getComboBoxComponent ("range")->setSelectedItemIndex (0);
    }

    const auto throughRack = rackSwitchFor (*box);
    box->addButton ("Export...", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, ffmpeg, selection, throughRack] (int result)
    {
        if (result != 1)
            return;

        ffmpegTargetChoice = box->getComboBoxComponent ("format")->getSelectedItemIndex();
        const auto target = Ffmpeg::targets()[(size_t) ffmpegTargetChoice];
        const auto kbps = box->getComboBoxComponent ("rate")->getSelectedId();
        const auto onlySelection = ! selection.isEmpty() && box->getComboBoxComponent ("range")->getSelectedItemIndex() == 0;
        const auto viaRack = throughRack != nullptr && throughRack->getToggleState();
        const auto& d = engine.document;
        const auto base = d.getFile() != torq::File() ? d.getFile() : torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile ("Untitled");

        chooser = std::make_unique<torq::FileChooser> ("Export as " + target.name, base.withFileExtension (target.extension), "*." + target.extension);
        chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::warnAboutOverwriting,
                              [this, ffmpeg, target, kbps, onlySelection, selection, viaRack] (const torq::FileChooser& fc)
        {
            auto file = fc.getResult();

            if (file == torq::File() || backgroundJob != nullptr)
                return;

            file = file.withFileExtension (target.extension);

            withSourceForWriting (viaRack, [this, ffmpeg, target, kbps, onlySelection, selection, file] (AudioDocument::Snapshot source)
            {
                if (source == nullptr || backgroundJob != nullptr)
                    return;

                const auto& current = engine.document;
                const auto snapshot = onlySelection ? AudioEdits::crop (*source, selection.getStart(), selection.getEnd()) : source;
                const auto sampleRate = current.getSampleRate();
                auto error = std::make_shared<torq::String>();
                const auto info = current.getInfo();

                backgroundJob = std::make_unique<BackgroundJob> (*this, "Exporting with ffmpeg...",
                    [this, snapshot, sampleRate, ffmpeg, file, target, kbps, error, info] (const std::function<bool (float)>& progress)
                    {
                        torq::TemporaryFile wav (".wav");
                        *error = AudioFileIO::save (*snapshot, sampleRate, wav.getFile(), 32, engine.formatManager);

                        if (error->isEmpty() && progress (0.3f))
                            *error = Ffmpeg::encode (ffmpeg, wav.getFile(), file, target, kbps, [&progress] { return progress (0.3f); }, info);

                        return *error != "Stopped.";
                    },
                    [error]
                    {
                        if (error->isNotEmpty() && *error != "Stopped.")
                            showError ("Export with ffmpeg", *error);
                    });
                backgroundJob->launchThread();
                commands.commandStatusChanged();
            });
        });
    }), true);
}

namespace
{
    /** The File Info dialog's cover: a thumbnail, its size and type, and buttons to choose an image or
        remove it. */
    class CoverPicker final : public torq::Component
    {
    public:
        explicit CoverPicker (std::shared_ptr<const torq::MemoryBlock> initial) : cover (std::move (initial))
        {
            choose.onClick = [this] { chooseImage(); };
            remove.onClick = [this] { set (nullptr); };
            addAndMakeVisible (choose);
            addAndMakeVisible (remove);
            addAndMakeVisible (details);
            Theme::follow (details, torq::Label::textColourId, Theme::dimText);
            setSize (360, 120);
            set (cover);
        }

        std::shared_ptr<const torq::MemoryBlock> getCover() const  { return cover; }

        void paint (torq::Graphics& g) override
        {
            const auto area = thumbArea().toFloat();
            g.setColour (Theme::lineStrong);
            g.drawRect (area);

            if (thumbnail.isValid())
            {
                g.drawImage (thumbnail, area.reduced (2.0f), torq::RectanglePlacement::centred);
                return;
            }

            g.setColour (Theme::dimText);
            g.setFont (12.0f);
            g.drawText ("No cover", area, torq::Justification::centred);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            r.removeFromLeft (thumbArea().getRight() + 12);
            details.setBounds (r.removeFromTop (44));
            r.removeFromTop (6);
            choose.setBounds (r.removeFromTop (26).removeFromLeft (130));
            r.removeFromTop (6);
            remove.setBounds (r.removeFromTop (26).removeFromLeft (130));
        }

    private:
        std::shared_ptr<const torq::MemoryBlock> cover;
        torq::Image thumbnail;
        torq::Label details;
        torq::TextButton choose { "Choose Image..." }, remove { "Remove" };
        std::unique_ptr<torq::FileChooser> chooser;

        torq::Rectangle<int> thumbArea() const  { return { 0, 0, 120, 120 }; }

        void set (std::shared_ptr<const torq::MemoryBlock> next)
        {
            cover = std::move (next);
            thumbnail = cover != nullptr ? torq::ImageFileFormat::loadFrom (cover->getData(), cover->getSize()) : torq::Image();
            FileInfo probe;
            probe.cover = cover;
            details.setText (thumbnail.isValid() ? "Front cover: " + torq::String (thumbnail.getWidth()) + " x " + torq::String (thumbnail.getHeight())
                                                       + (probe.coverMime() == "image/png" ? " PNG, " : " JPEG, ")
                                                       + torq::File::descriptionOfSizeInBytes ((torq::int64) cover->getSize())
                                                 : torq::String ("Front cover: none. A JPEG or PNG image, up to 8 MB."),
                             torq::dontSendNotification);
            remove.setEnabled (cover != nullptr);
            repaint();
        }

        void chooseImage()
        {
            chooser = std::make_unique<torq::FileChooser> ("Choose a cover image", torq::File(), "*.jpg;*.jpeg;*.png");
            chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                                  [safe = torq::Component::SafePointer<CoverPicker> (this)] (const torq::FileChooser& fc)
            {
                if (safe == nullptr || fc.getResult() == torq::File())
                    return;

                torq::MemoryBlock data;
                const auto file = fc.getResult();

                if (! file.loadFileAsData (data) || ! FileInfoIO::isCoverImage (data.getData(), data.getSize())
                    || ! torq::ImageFileFormat::loadFrom (data.getData(), data.getSize()).isValid())
                {
                    showError ("Not a cover image", file.getFileName() + " isn't a JPEG or PNG image of up to 8 MB.");
                    return;
                }

                safe->set (std::make_shared<const torq::MemoryBlock> (std::move (data)));
            });
        }
    };

    /** The File Info dialog's fields, each with its label beside its box. An alert window's own text
        boxes take 50 points each and the window is cut to the screen's height, which put its buttons
        over the last fields. */
    class InfoFields final : public torq::Component
    {
    public:
        void add (const torq::String& label, const torq::String& value, int limit)
        {
            auto& row = *rows.emplace_back (std::make_unique<Row>());
            row.label.setText (label, torq::dontSendNotification);
            row.editor.setSelectAllWhenFocused (true);
            row.editor.setEscapeAndReturnKeysConsumed (false);   // Return and Escape reach the dialog's buttons
            row.editor.setColour (torq::TextEditor::outlineColourId, getLookAndFeel().findColour (torq::ComboBox::outlineColourId));
            row.editor.setFont (getLookAndFeel().getAlertWindowMessageFont());
            row.editor.setText (value, false);

            if (limit > 0)
                row.editor.setInputRestrictions (limit);

            addAndMakeVisible (row.label);
            addAndMakeVisible (row.editor);
            setSize (650, (int) rows.size() * rowHeight);
        }

        torq::String getText (size_t index) const  { return rows[index]->editor.getText(); }

        void resized() override
        {
            auto r = getLocalBounds();

            for (auto& row : rows)
            {
                auto line = r.removeFromTop (rowHeight).withTrimmedBottom (4);
                row->label.setBounds (line.removeFromLeft (labelWidth));
                row->editor.setBounds (line);
            }
        }

    private:
        struct Row { torq::Label label; torq::TextEditor editor; };
        std::vector<std::unique_ptr<Row>> rows;
        static constexpr int rowHeight = 30, labelWidth = 290;
    };
}

void MainComponent::batchProcess()
{
    if (backgroundJob != nullptr)
        return;

    auto* settings = appProperties.getUserSettings();
    const torq::File start (settings->getValue ("batchSources", torq::File::getSpecialLocation (torq::File::userMusicDirectory).getFullPathName()));
    chooser = std::make_unique<torq::FileChooser> ("Batch Process: choose files or folders", start, openWildcard());
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::canSelectDirectories | torq::FileBrowserComponent::canSelectMultipleItems,
                          [this, settings] (const torq::FileChooser& fc)
                          {
                              const auto chosen = fc.getResults();

                              if (chosen.isEmpty())
                                  return;

                              settings->setValue ("batchSources", (chosen[0].isDirectory() ? chosen[0] : chosen[0].getParentDirectory()).getFullPathName());
                              const auto files = Batch::collect (chosen, engine.formatManager);

                              if (files.isEmpty())
                                  showError ("Batch Process", "There are no audio files there.");
                              else
                                  askForBatchSettings (files);
                          });
}

void MainComponent::askForBatchSettings (const torq::Array<torq::File>& files)
{
    auto* settings = appProperties.getUserSettings();
    const auto withFfmpeg = Ffmpeg::find() != torq::File();
    const auto types = Batch::types (withFfmpeg);
    const auto rackSlots = engine.getNumRackSlots();
    static const torq::Array<double> rates { 0.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 };
    static const torq::Array<int> depths { 0, 16, 24, 32 };

    torq::String what = torq::String (files.size()) + (files.size() == 1 ? " file: " : " files: ") + files[0].getFileName();

    if (files.size() > 1)
        what << (files.size() == 2 ? " and " : ", ") << files[1].getFileName() << (files.size() > 2 ? ", ..." : "");

    auto* box = new torq::AlertWindow ("Batch Process",
                                       what + "\nEach file goes through these steps in order and is written as a new file; the files "
                                              "themselves are left as they are.",
                                       torq::MessageBoxIconType::NoIcon, this);

    torq::StringArray rackChoices { "Leave out the effects rack" };

    if (rackSlots > 0)
        rackChoices.add ("Through the effects rack (" + torq::String (rackSlots) + (rackSlots == 1 ? " effect)" : " effects)"));

    box->addComboBox ("rack", rackChoices, "Effects");

    torq::StringArray sequenceChoices { "None" };
    sequenceChoices.addArray (Sequences::userStore().names());
    box->addComboBox ("sequence", sequenceChoices, "Recorded sequence (on the whole file)");
    box->addComboBox ("rate", { "Keep each file's", "44.1 kHz", "48 kHz", "88.2 kHz", "96 kHz", "192 kHz" }, "Sample rate");
    box->addComboBox ("channels", { "Keep each file's", "Mono", "Stereo" }, "Channels");
    // Then each delivery spec, as Meet Delivery Spec does it.
    torq::StringArray levels { "Leave it", "Normalize the peak", "Match loudness, stopping at the ceiling", "Match loudness, limiting at the ceiling" };

    for (auto& spec : deliverySpecs())
        levels.add ("Meet " + describe (spec));

    box->addComboBox ("level", levels, "Level");
    box->addTextEditor ("peak", torq::String (settings->getDoubleValue ("batchPeak", -1.0), 1), "Peak (dBFS)");
    box->addTextEditor ("lufs", torq::String (settings->getDoubleValue ("batchLufs", -16.0), 1), "Loudness (LUFS)");
    box->addTextEditor ("ceiling", torq::String (settings->getDoubleValue ("batchCeiling", -1.0), 1), "True peak ceiling (dBTP)");

    torq::StringArray typeNames;

    for (auto& t : types)
        typeNames.add (Batch::nameOf (t));

    box->addComboBox ("type", typeNames, "File type");
    box->addComboBox ("depth", { "Keep each file's", "16-bit", "24-bit", "32-bit float" }, "Bit depth (WAV, AIFF, FLAC)");

    torq::StringArray rateNames;

    for (auto r : LossyFiles::bitRates())
        rateNames.add (torq::String (r) + " kbps");

    box->addComboBox ("kbps", rateNames, "Bit rate (MP3, AAC, Opus, AC-3)");
    box->addTextEditor ("suffix", settings->getValue ("batchSuffix"), "Added to each name");
    box->addComboBox ("folder", { "Beside each file", "In a folder, chosen next" }, "Write them");

    const auto pick = [box] (const char* name, int index) { box->getComboBoxComponent (name)->setSelectedItemIndex (torq::jmax (0, index)); };
    pick ("rack", torq::jmin (rackChoices.size() - 1, settings->getIntValue ("batchRack", 0)));
    pick ("sequence", sequenceChoices.indexOf (settings->getValue ("batchSequence")));
    pick ("rate", rates.indexOf (settings->getDoubleValue ("batchRate", 0.0)));
    pick ("channels", settings->getIntValue ("batchChannels", 0));
    pick ("level", settings->getIntValue ("batchLevel", 0));
    pick ("type", types.indexOf (settings->getValue ("batchType", "wav")));
    pick ("depth", depths.indexOf (settings->getIntValue ("batchDepth", 0)));
    pick ("kbps", LossyFiles::bitRates().indexOf (settings->getIntValue ("batchKbps", 192)));
    pick ("folder", settings->getIntValue ("batchFolderMode", 0));

    for (auto* name : { "peak", "lufs", "ceiling" })
        box->getTextEditor (name)->setInputRestrictions (8, "-.0123456789");

    box->addButton ("Process", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, settings, files, types] (int result)
    {
        if (result != 1)
            return;

        const auto index = [box] (const char* name) { return box->getComboBoxComponent (name)->getSelectedItemIndex(); };
        Batch::Settings s;
        s.applyRack = index ("rack") == 1;
        s.sampleRate = rates[index ("rate")];
        s.channels = index ("channels");
        const auto level = index ("level");
        s.level = level == 0 ? Batch::Level::none : level == 1 ? Batch::Level::peak : level <= 3 ? Batch::Level::loudness : Batch::Level::spec;

        if (s.level == Batch::Level::spec)
        {
            const auto specs = deliverySpecs();
            const auto& spec = specs[(size_t) torq::jlimit (0, (int) specs.size() - 1, level - 4)];
            s.specLufs = spec.targetLufs;
            s.specToleranceLu = spec.toleranceLu;
            s.specCeilingDbtp = spec.maxTruePeak;
        }
        s.limit = index ("level") == 3;
        s.peakDb = (float) box->getTextEditorContents ("peak").getDoubleValue();
        s.lufs = box->getTextEditorContents ("lufs").getDoubleValue();
        s.ceilingDbtp = box->getTextEditorContents ("ceiling").getDoubleValue();
        s.type = types[index ("type")];
        s.bitDepth = depths[index ("depth")];
        s.lossy.kbps = LossyFiles::bitRates()[index ("kbps")];
        s.ffmpegKbps = s.lossy.kbps;
        s.suffix = box->getTextEditorContents ("suffix");

        if (index ("sequence") > 0)
        {
            const auto name = box->getComboBoxComponent ("sequence")->getText();
            const auto sequence = Sequences::userStore().load (name);

            if (! sequence.has_value())
            {
                showError ("Batch Process", name + " can't be read: it may hold a step from a later version.");
                return;
            }

            s.sequence = std::make_shared<const Sequences::Sequence> (*sequence);
        }

        settings->setValue ("batchSequence", index ("sequence") > 0 ? box->getComboBoxComponent ("sequence")->getText() : torq::String());
        settings->setValue ("batchRack", index ("rack"));
        settings->setValue ("batchRate", s.sampleRate);
        settings->setValue ("batchChannels", s.channels);
        settings->setValue ("batchLevel", index ("level"));
        settings->setValue ("batchPeak", s.peakDb);
        settings->setValue ("batchLufs", s.lufs);
        settings->setValue ("batchCeiling", s.ceilingDbtp);
        settings->setValue ("batchType", s.type);
        settings->setValue ("batchDepth", s.bitDepth);
        settings->setValue ("batchKbps", s.lossy.kbps);
        settings->setValue ("batchSuffix", s.suffix);
        settings->setValue ("batchFolderMode", index ("folder"));

        if (index ("folder") == 0)
        {
            runBatch (files, s);
            return;
        }

        const torq::File start (settings->getValue ("batchFolder", files[0].getParentDirectory().getFullPathName()));
        chooser = std::make_unique<torq::FileChooser> ("Batch Process: the folder to write into", start);
        chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectDirectories,
                              [this, settings, files, s] (const torq::FileChooser& fc) mutable
                              {
                                  if (! fc.getResult().isDirectory())
                                      return;

                                  settings->setValue ("batchFolder", fc.getResult().getFullPathName());
                                  s.folder = fc.getResult();
                                  runBatch (files, s);
                              });
    }), true);
}

void MainComponent::runBatch (const torq::Array<torq::File>& files, const Batch::Settings& settings)
{
    if (const auto problem = settings.problem(); problem.isNotEmpty())
    {
        showError ("Batch Process", problem);
        return;
    }

    if (backgroundJob != nullptr)
        return;

    std::shared_ptr<const torq::XmlElement> rack;

    if (settings.applyRack)
        rack = engine.createRackXml();

    auto outcomes = std::make_shared<std::vector<Batch::Outcome>>();
    backgroundJob = std::make_unique<BackgroundJob> (*this, "Batch processing...",
        [this, files, settings, rack, outcomes] (const std::function<bool (float)>& progress)
        {
            for (int i = 0; i < files.size(); ++i)
            {
                auto outcome = Batch::process (files[i], settings, engine.formatManager, rack.get(), &engine.pluginFormatManager,
                                               [&progress, i, n = files.size()] (float p) { return progress (((float) i + p) / (float) n); });

                if (outcome.error == "Stopped.")
                    return false;

                outcomes->push_back (std::move (outcome));
            }

            return true;
        },
        [this, outcomes, settings]
        {
            // With a delivery spec, every file's report goes in a text file beside them.
            const auto delivery = Batch::writeDeliveryReport (*outcomes, settings, torq::Time::getCurrentTime());
            showBatchReport (*outcomes, delivery);
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::showSoundLibrary()
{
    if (soundLibrary == nullptr)
    {
        // The index lives with the app's settings; only folders added in the window are scanned.
        soundLibrary = std::make_unique<SoundLibraryWindow> (torq::File::getSpecialLocation (torq::File::userApplicationDataDirectory)
                                                                 .getChildFile ("Torqwave").getChildFile ("Sound Library").getChildFile ("Index.sqlite"));
        soundLibrary->getView().onOpen = [this] (const torq::File& file) { openFile (file); };
        soundLibrary->getView().onInsert = [this] (const torq::StringArray& files)
        {
            const auto end = addFilesToSession (files, multitrack.getSelectedTrack(), multitrack.getCursor());

            if (end >= 0)
                multitrack.setCursor (end);

            return end >= 0;
        };
        soundLibrary->getView().setAudioDevice (&engine.deviceManager);
        soundLibrary->getView().setPaneWidth (appProperties.getUserSettings()->getIntValue ("libraryPaneWidth", 0));
        soundLibrary->getView().onPaneWidthChanged = [this] (int width) { appProperties.getUserSettings()->setValue ("libraryPaneWidth", width); };
        soundLibrary->getView().showFormats (getLibraryShownFormats());
        soundLibrary->getView().onShownFormatsChanged = [this] (const torq::StringArray& formats) { setLibraryShownFormats (formats); };
        soundLibrary->getView().setFoldersLeftOut (getLibraryFoldersLeftOut());
        soundLibrary->getView().onFoldersLeftOutChanged = [this] (const torq::Array<torq::File>& folders) { setLibraryFoldersLeftOut (folders); };
        rememberPlace (*soundLibrary, "Sound Library");
    }

    soundLibrary->setVisible (true);
    soundLibrary->toFront (true);
}

torq::StringArray MainComponent::getLibraryShownFormats()
{
    auto formats = torq::StringArray::fromTokens (appProperties.getUserSettings()->getValue (libraryShownFormatsKey, "WAV file"), "|", {});
    formats.removeEmptyStrings();
    return formats.isEmpty() ? torq::StringArray { "WAV file" } : formats;
}

void MainComponent::setLibraryShownFormats (const torq::StringArray& formats)
{
    appProperties.getUserSettings()->setValue (libraryShownFormatsKey, formats.joinIntoString ("|"));

    if (soundLibrary != nullptr && soundLibrary->getView().getShownFormats() != formats)
        soundLibrary->getView().showFormats (formats);
}

torq::Array<torq::File> MainComponent::getLibraryFoldersLeftOut()
{
    torq::Array<torq::File> folders;

    if (const auto xml = appProperties.getUserSettings()->getXmlValue (libraryFoldersLeftOutKey))
        for (const auto* folder : xml->getChildWithTagNameIterator ("folder"))
            if (const auto path = folder->getStringAttribute ("path"); path.isNotEmpty())
                folders.addIfNotAlreadyThere (torq::File (path));

    return folders;
}

void MainComponent::setLibraryFoldersLeftOut (const torq::Array<torq::File>& folders)
{
    torq::XmlElement xml ("foldersLeftOut");

    for (const auto& folder : folders)
        xml.createNewChildElement ("folder")->setAttribute ("path", folder.getFullPathName());

    appProperties.getUserSettings()->setValue (libraryFoldersLeftOutKey, &xml);

    if (soundLibrary != nullptr && soundLibrary->getView().getFoldersLeftOut() != folders)
        soundLibrary->getView().setFoldersLeftOut (folders);
}

void MainComponent::toggleSoundLibrary()
{
    if (soundLibrary != nullptr && soundLibrary->isVisible())
    {
        soundLibrary->setVisible (false);
        commands.commandStatusChanged();
        return;
    }

    showSoundLibrary();
    commands.commandStatusChanged();
}

void MainComponent::showBatchReport (const std::vector<Batch::Outcome>& outcomes, const torq::File& deliveryReport)
{
    torq::File firstWritten;

    for (auto& o : outcomes)
        if (o.written != torq::File() && firstWritten == torq::File())
            firstWritten = o.written;

    auto* box = new torq::AlertWindow ("Batch Process", {}, torq::MessageBoxIconType::NoIcon, this);
    auto* text = new torq::TextEditor();
    text->setMultiLine (true);
    text->setReadOnly (true);
    text->setScrollbarsShown (true);
    text->setText (Batch::report (outcomes)
                   + (deliveryReport != torq::File() ? "\n\nThe delivery report, with each file's measurements against the spec, is in "
                                                           + deliveryReport.getFullPathName() + "."
                                                     : torq::String()));
    text->setSize (560, 300);
    box->addCustomComponent (text);
    box->addButton ("OK", 0, torq::KeyPress (torq::KeyPress::returnKey));

    if (firstWritten != torq::File())
        box->addButton (Platform::showInFileManager(), 1);

    box->enterModalState (true, torq::ModalCallbackFunction::create ([text, firstWritten] (int result)
    {
        delete text;

        if (result == 1)
            firstWritten.revealToUser();
    }), true);
}

Sequences::Result MainComponent::runStep (const Sequences::Step& step)
{
    auto& doc = engine.document;
    const auto r = selectionOrAll();
    auto result = Sequences::apply (step, doc.getSnapshot(), r.getStart(), r.getEnd(), doc.getSampleRate(), doc.getMarkers(), nullptr);

    if (result.error.isNotEmpty())
    {
        showError (step.name(), result.error);
        return result;
    }

    if (result.snapshot != nullptr)
    {
        applyEdit (result.snapshot, step.name(), waveform.getSelection());
        recordStep (step);
    }

    return result;
}

void MainComponent::runStepInBackground (const Sequences::Step& step, const torq::String& busy)
{
    auto& doc = engine.document;

    if (! doc.hasAudio() || backgroundJob != nullptr)
        return;

    engine.getPlayer().pause();

    const auto range = selectionOrAll();
    const auto selected = ! waveform.getSelection().isEmpty();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto markers = doc.getMarkers();
    const auto version = doc.getVersion();
    auto result = std::make_shared<Sequences::Result>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, busy,
        [result, step, snapshot, range, rate, markers] (const std::function<bool (float)>& progress)
        {
            *result = Sequences::apply (step, snapshot, range.getStart(), range.getEnd(), rate, markers, nullptr, progress);
            return result->error.isEmpty();
        },
        [this, result, step, selected, version]
        {
            if (engine.document.getVersion() != version)
            {
                showError (step.name(), "The audio changed meanwhile, so the result was discarded.");
                return;
            }

            if (result->snapshot != nullptr)
            {
                applyEdit (result->snapshot, step.name(), selected ? torq::Range<torq::int64> (result->start, result->end) : torq::Range<torq::int64>(),
                           result->markers);
                recordStep (step);
            }

            // What the step found or left, each as a sentence.
            if (! result->notes.isEmpty())
            {
                torq::StringArray lines;

                for (auto& note : result->notes)
                    lines.add (note.substring (0, 1).toUpperCase() + note.substring (1) + ".");

                showNote (step.name(), lines.joinIntoString ("\n"));
            }
        });
    backgroundJob->launchThread();
}

torq::StringArray MainComponent::stretchMethods()
{
    return { "Signalsmith Stretch", "Torqwave Stretch (sharper attacks)" };
}

void MainComponent::askToStretch()
{
    const auto range = selectionOrAll();
    const auto seconds = (double) range.getLength() / engine.document.getSampleRate();

    showEffectDialog ("Stretch", torq::String (waveform.getSelection().isEmpty() ? "The whole file" : "The selection") + " ("
                                     + torq::String (seconds, 2) + " s) longer or shorter, keeping its pitch. Markers in it keep their place in it.",
                      { { "percent", "Length (% of now)", stretchPercent, 2, {}, TimeStretch::shortest * 100.0, TimeStretch::longest * 100.0, 1.0 },
                        { "method", "Method", stretchMethod, 0, stretchMethods() } },
                      "torqwave:stretch", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this] (const EffectValues& v)
                      {
                          stretchPercent = v.at ("percent");
                          stretchMethod = v.at ("method");

                          if (std::abs (stretchPercent - 100.0) >= 0.005)
                              runStepInBackground ({ "stretch", v, nullptr }, "Stretching...");
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "stretch", v, nullptr }); },
                      "Stretch");
}

void MainComponent::askToExtremeStretch()
{
    const auto range = selectionOrAll();
    const auto seconds = (double) range.getLength() / engine.document.getSampleRate();
    const auto toSettings = [] (const EffectValues& v) { return ExtremeStretch::Settings { v.at ("factor"), v.at ("window") }; };

    showEffectDialog ("Extreme Stretch", torq::String (waveform.getSelection().isEmpty() ? "The whole file" : "The selection") + " ("
                                             + torq::String (seconds, 2) + " s) smeared to many times its length. Each window of the sound keeps "
                                             "its pitch and colour and loses its timing, so a texture or a chord becomes a pad and attacks, words "
                                             "and rhythm melt away. A longer window smears more smoothly and loses more of the movement; a "
                                             "shorter one keeps more of it and sounds grainier. Markers in it keep their place in it.",
                      { { "factor", "Stretch (times)", extremeFactor, 1, {}, ExtremeStretch::shortestFactor, ExtremeStretch::longestFactor, 1.0 },
                        { "window", "Window (s)", extremeWindow, 2, {}, ExtremeStretch::shortestWindow, ExtremeStretch::longestWindow, 0.05 } },
                      "torqwave:extreme-stretch", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return ExtremeStretch::isValid (toSettings (v)); },
                      "The stretch must be from 1 to 1,000 times, and the window from 0.05 to 2 seconds.", nullptr, nullptr,
                      [this] (const EffectValues& v)
                      {
                          extremeFactor = v.at ("factor");
                          extremeWindow = v.at ("window");
                          runStepInBackground ({ "extremeStretch", v, nullptr }, "Stretching...");
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "extremeStretch", v, nullptr }); },
                      "Stretch");
}

void MainComponent::askToShiftPitch()
{
    showEffectDialog ("Shift Pitch", torq::String (waveform.getSelection().isEmpty() ? "The whole file" : "The selection")
                                         + " higher or lower, keeping its length (12 semitones is an octave).",
                      { { "semitones", "Semitones", pitchSemitones, 2, {}, -TimeStretch::widestShift, TimeStretch::widestShift, 1.0 },
                        { "method", "Method", stretchMethod, 0, stretchMethods() } },
                      "torqwave:shift-pitch", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this] (const EffectValues& v)
                      {
                          pitchSemitones = v.at ("semitones");
                          stretchMethod = v.at ("method");

                          if (std::abs (pitchSemitones) >= 0.005)
                              runStepInBackground ({ "pitch", v, nullptr }, "Shifting the pitch...");
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "pitch", v, nullptr }); },
                      "Shift");
}

void MainComponent::askToLevelSpeech()
{
    auto* settings = appProperties.getUserSettings();
    const auto toSettings = [] (const EffectValues& v)
    {
        return Leveller::Settings { (float) v.at ("target"), (float) v.at ("boost"), (float) v.at ("cut"), (float) v.at ("silence"), (float) v.at ("speed") };
    };

    showEffectDialog ("Level Speech",
                      "Raises quiet passages and lowers loud ones towards the target, smoothly over about a second. Pauses "
                      "quieter than the silence threshold take the gain of the speech around them rather than being raised "
                      "themselves, and no sample comes out above -1 dBFS. The fastest change holds the gain to that many dB a "
                      "second (at 30 it moves as fast as the smoothing lets it, 5 to 13 dB a second on real speech, at pauses and "
                      "changes of speaker): lower it if the levelling is heard to pump.",
                      { { "target", "Target (LUFS)", settings->getDoubleValue ("levelTarget", -20.0), 1, {}, -40.0, -5.0, 0.5 },
                        { "boost", "Largest boost (dB)", settings->getDoubleValue ("levelBoost", 12.0), 1, {}, 0.0, 30.0, 0.5 },
                        { "cut", "Largest cut (dB)", settings->getDoubleValue ("levelCut", 12.0), 1, {}, 0.0, 30.0, 0.5 },
                        { "silence", "Silence below (LUFS)", settings->getDoubleValue ("levelSilence", -50.0), 1, {}, -80.0, -20.0, 1.0 },
                        { "speed", "Fastest change (dB/s)", settings->getDoubleValue ("levelSpeed", 30.0), 0, {}, 1.0, 30.0, 1.0 } },
                      "torqwave:level-speech", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return Leveller::isValid (toSettings (v)); },
                      "The target must be from -40 to -5 LUFS, the boost and cut from 0 to 30 dB, the silence threshold from -80 to -20 LUFS, and the fastest change from 1 to 30 dB a second.",
                      nullptr, nullptr,
                      [this, settings] (const EffectValues& v)
                      {
                          settings->setValue ("levelTarget", v.at ("target"));
                          settings->setValue ("levelBoost", v.at ("boost"));
                          settings->setValue ("levelCut", v.at ("cut"));
                          settings->setValue ("levelSilence", v.at ("silence"));
                          settings->setValue ("levelSpeed", v.at ("speed"));
                          runStepInBackground ({ "levelSpeech", v, nullptr }, "Levelling speech...");
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "levelSpeech", v, nullptr }); },
                      "Level");
}

void MainComponent::moveNotesInBackground (const PitchEditor::Source& source, const PitchCorrection::Track& track,
                                           const std::vector<PitchCorrection::Note>& notes)
{
    auto& doc = engine.document;

    if (multitrackMode || ! doc.hasAudio() || backgroundJob != nullptr)
        return;

    engine.getPlayer().pause();
    const auto selected = ! waveform.getSelection().isEmpty();
    auto result = std::make_shared<AudioDocument::Snapshot>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Moving the notes...",
        [result, source, track, notes] (const std::function<bool (float)>& progress)
        {
            *result = PitchCorrection::moveNotes (*source.audio, source.start, source.end, source.sampleRate, track, notes, progress);
            return *result != nullptr;
        },
        [this, result, source, selected]
        {
            auto* panel = dynamic_cast<PitchEditor*> (madePanels.count (Panels::pitch) > 0 ? madePanels[Panels::pitch].get() : nullptr);

            if (engine.document.getVersion() != source.version)
            {
                showError ("Pitch Editor", "The audio changed meanwhile, so the result was discarded.");
                return;
            }

            if (*result == nullptr)
                return;

            applyEdit (*result, "Move Notes", selected ? torq::Range<torq::int64> (source.start, source.end) : torq::Range<torq::int64>());

            if (panel != nullptr)
                panel->clear ("Applied. Analyse again to move more.");
        });
    backgroundJob->launchThread();
}

torq::uint32 MainComponent::clipPitchVersion (torq::uint32 clipId) const
{
    const auto state = engine.session.getState();
    const auto where = state->findClip (clipId);

    if (! where.has_value())
        return 0;

    const auto& c = state->tracks[(size_t) where->first].clips[(size_t) where->second];
    auto h = std::hash<const void*>() (c.audio.get());
    h = h * 1000003u ^ std::hash<torq::int64>() (c.offset);
    h = h * 1000003u ^ std::hash<torq::int64>() (c.length);
    h = h * 1000003u ^ clipId;
    return (torq::uint32) (h ^ (h >> 32)) | 1u;
}

void MainComponent::moveClipNotesInBackground (const PitchEditor::Source& source, const PitchCorrection::Track& track,
                                               const std::vector<PitchCorrection::Note>& notes)
{
    const auto state = engine.session.getState();
    const auto clipId = pitchClipId;
    const auto where = state->findClip (clipId);

    if (! where.has_value() || backgroundJob != nullptr || clipPitchVersion (clipId) != source.version)
        return;

    engine.getPlayer().pause();
    const auto clip = state->tracks[(size_t) where->first].clips[(size_t) where->second];
    const auto folder = recordingsFolder();
    const auto file = folder.getNonexistentChildFile (torq::File::createLegalFileName (clip.name) + " Notes", ".wav", false);
    auto part = std::make_shared<AudioDocument::Snapshot>();
    auto error = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Moving the notes...",
        [this, source, track, notes, clip, folder, file, part, error] (const std::function<bool (float)>& progress)
        {
            const auto moved = PitchCorrection::moveNotes (*source.audio, source.start, source.end, source.sampleRate, track, notes, progress);
            *part = SessionEdits::playedPart (clip, moved);

            if (*part == nullptr)
                return false;

            *error = ! folder.createDirectory() ? "Could not make the folder " + folder.getFullPathName()
                                                : AudioFileIO::save (**part, source.sampleRate, file, 32, engine.formatManager);
            return true;
        },
        [this, clipId, source, file, part, error]
        {
            auto* panel = dynamic_cast<PitchEditor*> (madePanels.count (Panels::pitch) > 0 ? madePanels[Panels::pitch].get() : nullptr);

            if (error->isNotEmpty())
            {
                showError ("Pitch Editor", *error);
                return;
            }

            if (clipPitchVersion (clipId) != source.version)
            {
                showError ("Pitch Editor", "The clip changed meanwhile, so the result was discarded.");
                return;
            }

            auto next = *engine.session.getState();

            // The other takes stay as they were: the notes moved are the active take's.
            if (*part == nullptr || ! SessionEdits::replaceActiveTake (next, clipId, file, *part))
                return;

            engine.session.apply (std::move (next), "Move Notes");

            if (panel != nullptr)
                panel->clear ("Applied. Analyse again to move more.");
        });
    backgroundJob->launchThread();
}

void MainComponent::askForPitchCorrection()
{
    auto* settings = appProperties.getUserSettings();

    showEffectDialog ("Pitch Correction",
                      "For one voice or instrument at a time: finds its pitch every 5 ms (60 to 1,000 Hz) and moves it to the "
                      "nearest note of the scale (A = 440 Hz), keeping its length. The speed is how long a correction takes "
                      "to settle: 0 moves it at once, slower keeps more of the slides and vibrato. Breaths, consonants and "
                      "noise are left as they are.",
                      { { "key", "Key", (double) torq::jlimit (0, 11, settings->getIntValue ("tuneKey", 0)), 0,
                          { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" } },
                        { "scale", "Scale", (double) torq::jlimit (0, 2, settings->getIntValue ("tuneScale", 0)), 0, { "Chromatic (every note)", "Major", "Minor" } },
                        { "speed", "Speed (ms)", settings->getDoubleValue ("tuneSpeed", 20.0), 0, {}, 0.0, 500.0, 5.0 },
                        { "strength", "Strength (%)", settings->getDoubleValue ("tuneStrength", 100.0), 0, {}, 0.0, 100.0, 1.0 } },
                      "torqwave:pitch-correction", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, settings] (const EffectValues& v)
                      {
                          settings->setValue ("tuneKey", (int) v.at ("key"));
                          settings->setValue ("tuneScale", (int) v.at ("scale"));
                          settings->setValue ("tuneSpeed", v.at ("speed"));
                          settings->setValue ("tuneStrength", v.at ("strength"));

                          if (v.at ("strength") > 0.0)
                              runStepInBackground ({ "pitchCorrect", v, nullptr }, "Correcting the pitch...");
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "pitchCorrect", v, nullptr }); },
                      "Correct");
}

void MainComponent::askForPhaseCorrection()
{
    auto* settings = appProperties.getUserSettings();
    const auto toStep = [] (const EffectValues& v)
    {
        return Sequences::Step { "phase", { { "most", v.at ("most") }, { "turnOver", v.at ("polarity") < 0.5 ? 1.0 : 0.0 } }, nullptr };
    };

    // The offset is found across the whole selection, so the preview processes all of it.
    showEffectDialog ("Automatic Phase Correction",
                      "Finds how far the right channel is late or early on the left (as with two microphones at different "
                      "distances, or a tape head out of line), to a small fraction of a frame, and moves each channel half of "
                      "that so they line up. It looks up to the most offset either way.",
                      { { "most", "Most offset (ms)", settings->getDoubleValue ("phaseMost", 5.0), 1, {}, PhaseCorrection::shortestMs, PhaseCorrection::longestMs, 0.1 },
                        { "polarity", "Polarity", settings->getBoolValue ("phaseTurnOver", true) ? 0.0 : 1.0, 0,
                          { "Turn over a channel found upside down", "Leave a channel found upside down" } } },
                      "torqwave:phase-correction", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, settings, toStep] (const EffectValues& v)
                      {
                          settings->setValue ("phaseMost", v.at ("most"));
                          settings->setValue ("phaseTurnOver", v.at ("polarity") < 0.5);
                          runStepInBackground (toStep (v), "Lining up the channels...");
                      },
                      [this, toStep] (const EffectValues& v) { return previewOf (toStep (v), true); },
                      "Correct");
}

void MainComponent::askForCentreChannel()
{
    auto* settings = appProperties.getUserSettings();
    const auto toSettings = [] (const EffectValues& v)
    {
        return CentreChannel::Settings { v.at ("keep") > 0.5, (float) v.at ("low"), (float) v.at ("high"), (float) v.at ("reduction") };
    };

    showEffectDialog ("Centre Channel",
                      "Finds what is panned to the middle of the mix (a voice, dialogue, a lead instrument) band by band, "
                      "from what the two channels share, and either removes it or keeps it alone, lowering the rest. "
                      "Only the frequencies between the low and high are changed. A sound off to the side at the same "
                      "moment and pitch can't be told apart fully, so some of each stays with the other.",
                      { { "keep", "Centre", settings->getBoolValue ("centreKeep", false) ? 1.0 : 0.0, 0, { "Remove the centre", "Keep the centre alone" } },
                        { "low", "Low (Hz)", settings->getDoubleValue ("centreLow", 100.0), 0, {}, 20.0, 20000.0, 10.0 },
                        { "high", "High (Hz)", settings->getDoubleValue ("centreHigh", 8000.0), 0, {}, 20.0, 20000.0, 10.0 },
                        { "reduction", "Reduction (dB)", settings->getDoubleValue ("centreReduction", 20.0), 1, {}, 0.0, 40.0, 0.5 } },
                      "torqwave:centre-channel", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return CentreChannel::isValid (toSettings (v)); },
                      "The low must be below the high.", nullptr, nullptr,
                      [this, settings, toSettings] (const EffectValues& v)
                      {
                          const auto s = toSettings (v);
                          settings->setValue ("centreKeep", s.keepCentre);
                          settings->setValue ("centreLow", s.lowHz);
                          settings->setValue ("centreHigh", s.highHz);
                          settings->setValue ("centreReduction", s.reductionDb);

                          if (s.reductionDb > 0.0f)
                              runStepInBackground ({ "centre", v, nullptr }, s.keepCentre ? "Extracting the centre..." : "Removing the centre...");
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "centre", v, nullptr }); });
}

void MainComponent::askToReduceReverb()
{
    auto* settings = appProperties.getUserSettings();

    showEffectDialog ("Reduce Reverb",
                      "Lowers the room's reverberation after each sound by up to the reduction, keeping the sound itself and "
                      "notes held steady. The reverb time is how long the room takes to die away: set it shorter to leave more "
                      "of the tail. The recording's own time is measured first (how its sounds typically fall over 80 ms after "
                      "they stop), and a time set longer than that is taken as that: with a longer one, every sound that stops "
                      "faster, a dry voice's syllables included, would read as a tail and be cut.",
                      { { "time", "Reverb time (s)", settings->getDoubleValue ("dereverbTime", 1.0), 2, {}, 0.1, 10.0, 0.05 },
                        { "reduction", "Reduction (dB)", settings->getDoubleValue ("dereverbReduction", 12.0), 1, {}, 0.0, 30.0, 0.5 } },
                      "torqwave:reduce-reverb", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, settings] (const EffectValues& v)
                      {
                          settings->setValue ("dereverbTime", v.at ("time"));
                          settings->setValue ("dereverbReduction", v.at ("reduction"));

                          if (v.at ("reduction") > 0.0)
                              runStepInBackground ({ "dereverb", v, nullptr }, "Reducing reverb...");
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "dereverb", v, nullptr }); },
                      "Reduce");
}

void MainComponent::recordStep (const Sequences::Step& step)
{
    if (! sequenceRecorder.isRecording())
        return;

    sequenceRecorder.add (step);
    sequencePosition = engine.document.getPosition();
    sequenceResetCount = engine.document.getResetCount();
    refreshTitle();
}

void MainComponent::noticeUnrecordedEdits()
{
    auto& doc = engine.document;

    if (! sequenceRecorder.isRecording())
        return;

    // Another file: what it has done before isn't part of the recording.
    if (doc.getResetCount() != sequenceResetCount)
    {
        sequenceResetCount = doc.getResetCount();
        sequencePosition = doc.getPosition();
        return;
    }

    const auto position = doc.getPosition();

    if (position > sequencePosition)
    {
        const auto history = doc.getHistory();

        for (int i = sequencePosition + 1; i <= position && i < history.size(); ++i)
            sequenceRecorder.skip (history[i]);
    }
    else if (position < sequencePosition)
    {
        sequenceRecorder.skip ("Undo " + doc.getRedoDescription());
    }

    sequencePosition = position;
}

void MainComponent::toggleSequenceRecording()
{
    if (! sequenceRecorder.isRecording())
    {
        sequenceRecorder.start();
        sequencePosition = engine.document.getPosition();
        sequenceResetCount = engine.document.getResetCount();
        refreshTitle();
        commands.commandStatusChanged();
        return;
    }

    const auto skipped = sequenceRecorder.skipped();
    auto sequence = sequenceRecorder.stop();
    refreshTitle();
    commands.commandStatusChanged();

    torq::String unrecorded;

    if (! skipped.isEmpty())
        unrecorded = "\n\nNot recorded (these commands can't be): " + skipped.joinIntoString (", ") + ".";

    if (sequence.steps.empty())
    {
        showNote ("Record Sequence", "No steps were recorded." + unrecorded);
        return;
    }

    torq::StringArray lines;

    for (auto& step : sequence.steps)
        lines.add (step.name() + (step.settingsText().isNotEmpty() ? " (" + step.settingsText() + ")" : torq::String()));

    auto* box = new torq::AlertWindow ("Save Sequence", torq::String ((int) sequence.steps.size()) + (sequence.steps.size() == 1 ? " step: " : " steps: ")
                                                             + lines.joinIntoString ("; ") + "." + unrecorded,
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", "Sequence " + torq::String (Sequences::userStore().names().size() + 1), "Name");
    box->addButton ("Save", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Discard", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, sequence] (int result) mutable
    {
        if (result != 1)
            return;

        sequence.name = box->getTextEditorContents ("name").trim();

        if (sequence.name.isEmpty())
        {
            showError ("Save Sequence", "A sequence needs a name.");
            return;
        }

        const auto save = [sequence]
        {
            if (! Sequences::userStore().save (sequence))
                showError ("Save Sequence", "The sequence couldn't be saved.");
        };

        if (! Sequences::userStore().contains (sequence.name))
        {
            save();
            return;
        }

        torq::AlertWindow::showOkCancelBox (torq::MessageBoxIconType::QuestionIcon, "Save Sequence",
                                            "There is already a sequence called " + sequence.name + ". Replace it?", "Replace", "Cancel", this,
                                            torq::ModalCallbackFunction::create ([save] (int replace) { if (replace == 1) save(); }));
    }), true);
}

void MainComponent::choosePlaySequence()
{
    auto& store = Sequences::userStore();
    const auto names = store.names();

    if (names.isEmpty())
    {
        showNote ("Play Sequence", "There are no sequences yet. Effects > Record Sequence records one: the effects you apply until you "
                                   "stop it, with their settings.");
        return;
    }

    auto* box = new torq::AlertWindow ("Play Sequence", "It plays on the selection, or on the whole file without one, as one step to undo.",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addComboBox ("sequence", names, "Sequence");
    auto* steps = new torq::TextEditor();
    steps->setMultiLine (true);
    steps->setReadOnly (true);
    steps->setSize (460, 160);
    box->addCustomComponent (steps);

    auto* combo = box->getComboBoxComponent ("sequence");
    const auto show = [combo, steps]
    {
        torq::StringArray lines;

        if (const auto seq = Sequences::userStore().load (combo->getText()))
            for (auto& step : seq->steps)
                lines.add (step.name() + (step.settingsText().isNotEmpty() ? " (" + step.settingsText() + ")" : torq::String()));
        else
            lines.add ("This sequence can't be read.");

        steps->setText (lines.joinIntoString ("\n"));
    };
    combo->onChange = show;
    combo->setSelectedItemIndex (torq::jmax (0, names.indexOf (appProperties.getUserSettings()->getValue ("lastSequence"))));
    show();

    box->addButton ("Play", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Delete", 2);
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, steps] (int result)
    {
        const auto name = box->getComboBoxComponent ("sequence")->getText();
        delete steps;

        if (result == 2)
        {
            torq::AlertWindow::showOkCancelBox (torq::MessageBoxIconType::QuestionIcon, "Delete Sequence", "Delete " + name + "?", "Delete", "Cancel", this,
                                                torq::ModalCallbackFunction::create ([name] (int sure)
                                                {
                                                    if (sure == 1)
                                                        Sequences::userStore().remove (name);
                                                }));
            return;
        }

        if (result != 1)
            return;

        appProperties.getUserSettings()->setValue ("lastSequence", name);

        if (const auto seq = Sequences::userStore().load (name))
            playSequence (*seq);
        else
            showError ("Play Sequence", name + " can't be read: it may hold a step from a later version.");
    }), true);
}

void MainComponent::playSequence (const Sequences::Sequence& sequence)
{
    auto& doc = engine.document;

    if (! doc.hasAudio() || backgroundJob != nullptr || sequence.steps.empty())
        return;

    engine.getPlayer().pause();
    const auto range = selectionOrAll();
    const auto hadSelection = ! waveform.getSelection().isEmpty();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto version = doc.getVersion();
    const auto markers = doc.getMarkers();
    auto result = std::make_shared<Sequences::Result>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Playing " + sequence.name + "...",
        [this, result, sequence, snapshot, range, rate, markers] (const std::function<bool (float)>& progress)
        {
            *result = Sequences::run (sequence, snapshot, range.getStart(), range.getEnd(), rate, markers, &engine.pluginFormatManager, progress);
            return result->error != "Stopped.";
        },
        [this, result, sequence, version, hadSelection, rate, snapshot]
        {
            auto& d = engine.document;

            if (result->error.isNotEmpty())
            {
                showError ("Play Sequence", result->error + " Nothing was changed.");
                return;
            }

            if (d.getVersion() != version)
            {
                showError ("Play Sequence", "The audio changed while the sequence played, so the result was discarded.");
                return;
            }

            if (result->snapshot == snapshot)
            {
                showNote ("Play Sequence", "The sequence left the audio as it was." + (result->notes.isEmpty() ? torq::String()
                                                                                                                 : "\n\n" + result->notes.joinIntoString ("\n")));
                return;
            }

            const auto description = "Sequence: " + sequence.name;
            stopPreview();

            if (! torq::exactlyEqual (result->sampleRate, rate))
                d.applyNewRate (result->snapshot, result->sampleRate, result->markers, description);
            else
                d.apply (result->snapshot, description, result->markers);

            waveform.setSelection (hadSelection ? torq::Range<torq::int64> (result->start, result->end) : torq::Range<torq::int64>());

            // Played while recording, its steps go into the recording.
            for (auto& step : sequence.steps)
                recordStep (step);

            if (! result->notes.isEmpty())
                showNote ("Play Sequence", result->notes.joinIntoString ("\n"));
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

torq::String MainComponent::projectSuffix() const
{
    return projectFile != torq::File() ? " (" + projectFile.getFileNameWithoutExtension() + ")" : torq::String();
}

void MainComponent::chooseProject()
{
    const auto start = projectFile != torq::File() ? projectFile.getParentDirectory() : engine.document.getFile().getParentDirectory();
    chooser = std::make_unique<torq::FileChooser> ("Open Project", start, torq::String ("*.") + Project::extension + ";*." + PreviousName::projectExtension);
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
                          {
                              if (fc.getResult().existsAsFile())
                                  openProject (fc.getResult());
                          });
}

void MainComponent::openProject (const torq::File& file)
{
    if (isRecording() || backgroundJob != nullptr)
        return;

    if (const auto loaded = Project::load (file); loaded.error.isNotEmpty())
    {
        showError ("Can't open project", file.getFullPathName() + "\n\n" + loaded.error);
        return;
    }

    // Everything open is replaced: changes are asked about first.
    confirmAllFiles ([this, file] { confirmDiscardSession ([this, file] { restoreProject (file); }); });
}

void MainComponent::restoreProject (const torq::File& file)
{
    auto loaded = Project::load (file);

    if (loaded.error.isNotEmpty())
    {
        showError ("Can't open project", file.getFullPathName() + "\n\n" + loaded.error);
        return;
    }

    stopPreview();
    engine.getPlayer().pause();
    const auto restored = Project::restoreFiles (loaded.state, openFiles, engine);
    waveform.setPlace (restored.place);

    if (loaded.state.session != torq::File())
    {
        openSession (loaded.state.session, std::nullopt, loaded.state.rack.get());
    }
    else
    {
        // No session in the project: an empty one, as New Session leaves.
        auto empty = SessionState::newEmpty (engine.deviceManager.getCurrentAudioDevice() != nullptr
                                                 ? engine.deviceManager.getCurrentAudioDevice()->getCurrentSampleRate()
                                                 : engine.session.getSampleRate());
        engine.clearTrackEffects();
        engine.session.reset (std::move (empty), {});
        engine.session.ensureMaster();   // every session has a master track
        multitrack.setCursor (0);
    }

    setMultitrack (loaded.state.multitrack);
    engine.clearRack();

    if (loaded.state.rack != nullptr)
        engine.loadRackXml (*loaded.state.rack, [] (const torq::String& errors)
        {
            if (errors.isNotEmpty())
                showError ("Some rack effects did not load", errors);
        });

    projectFile = file;
    noteRecent (file);
    refreshTitle();
    commands.commandStatusChanged();

    auto missing = loaded.missing;
    missing.addArray (restored.missing);

    if (! missing.isEmpty())
        showError ("Missing from the project", "These could not be opened, so they were left out:\n\n" + missing.joinIntoString ("\n"));
}

//==============================================================================
torq::File MainComponent::leftOffFolder()
{
    return appProperties.getUserSettings()->getFile().getParentDirectory().getChildFile ("Left Off");
}

bool MainComponent::canContinueWhereLeftOff() const
{
    return leftOffOnOffer && ! continuing && leftOffKeeper != nullptr && leftOffKeeper->keepsEarlier();
}

void MainComponent::continueWhereLeftOff()
{
    if (! canContinueWhereLeftOff() || isRecording() || backgroundJob != nullptr)
        return;

    // Everything open is replaced: changes are asked about first.
    confirmAllFiles ([this] { confirmDiscardSession ([this] { beginContinuing (false); }); });
}

void MainComponent::beginContinuing (bool atStart)
{
    if (continuing || (! atStart && backgroundJob != nullptr))
        return;

    continuing = true;
    continuingAtStart = atStart;
    leftOffLoaded = nullptr;
    const auto folder = leftOffFolder();
    Resume::markStarted (folder);

    if (atStart)
    {
        loading->begin ("left off", "Reopening what you had open",
                        "A file's volume isn't answering. Continue to use Torqwave now; what you had open comes back when it can be read.");
        std::thread ([safe = torq::Component::SafePointer<MainComponent> (this), folder]
        {
            auto loaded = std::make_shared<Resume::Loaded> (Resume::load (folder));
            torq::MessageManager::callAsync ([safe, loaded]
            {
                if (safe != nullptr)
                {
                    safe->leftOffLoaded = loaded;
                    safe->finishContinuing();
                }
            });
        }).detach();
        return;
    }

    // From the menu: behind a progress window, which can be cancelled (then nothing is changed).
    auto loaded = std::make_shared<Resume::Loaded>();
    afterBackgroundJob = [this] { finishContinuing(); };
    backgroundJob = std::make_unique<BackgroundJob> (*this, "Reopening what you had open...",
        [loaded, folder] (const std::function<bool (float)>& progress)
        {
            auto read = 0;
            *loaded = Resume::load (folder, BackgroundLoad::readIfThere, [&progress, &read] { return progress (1.0f - 1.0f / (float) ++read); });
            return progress (1.0f);
        },
        [this, loaded] { leftOffLoaded = loaded; });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::finishContinuing()
{
    if (! continuing)
        return;

    const auto atStart = continuingAtStart;

    // At start the note is read while the device opens and the plug-in list is read; a session
    // needs both, so whichever comes last calls this again.
    if (atStart && (leftOffLoaded == nullptr || ! deviceAsked || ! pluginListRead))
        return;

    // From the menu, only once its progress window is gone (the start's own calls can come while it reads).
    if (! atStart && backgroundJob != nullptr)
        return;

    const auto loaded = std::exchange (leftOffLoaded, nullptr);
    const auto done = [this, atStart]
    {
        continuing = false;
        Resume::markFinished (leftOffFolder());
        commands.commandStatusChanged();
        waveform.repaint();

        if (atStart)
            loading->end ("left off");

        if (std::exchange (recoveryOfferWaiting, false))
            offerRecoveredSession();
        else if (! atStart)
            showStartNotice();
    };

    // Cancelled from its progress window, or no note after all: nothing is changed.
    if (loaded == nullptr || ! loaded->found)
    {
        done();
        return;
    }

    // Behind a slow volume the app may already be in use (Continue on the loading screen): what
    // was opened, recorded or edited since is left alone, and what was kept stays on offer.
    if (atStart && (engine.document.getFile() != torq::File() || engine.document.canUndo() || isRecording() || isEditingClip()
                    || engine.session.getFile() != torq::File() || engine.session.canUndo()))
    {
        torq::Logger::writeToLog ("What was open last time was read after work had started, so it was not reopened.");
        done();
        return;
    }

    stopPreview();
    engine.getPlayer().pause();
    const auto place = Resume::restoreFiles (*loaded, openFiles, engine);
    const auto& state = loaded->state;
    waveform.setPlace (place);

    if (state.sessionCopy || state.open.session != torq::File())
    {
        if (state.sessionCopy)
        {
            // The session as it was left, changes not saved: under its own file's name or none,
            // and still to be saved. After a crash there may be a recovery copy of the same
            // session as well: the later of the two is opened, and nothing more is asked.
            auto copy = Resume::sessionCopy (leftOffFolder());

            if (const auto recovered = atStart ? SessionRecovery::find (recoveryFolder()) : std::nullopt;
                recovered.has_value() && recovered->original == state.open.session)
            {
                if (recovered->written > copy.getLastModificationTime())
                    copy = recovered->session;

                recoveryCopyKept = true;   // kept until the session is saved
                recoveryOfferWaiting = false;
            }

            openSession (copy, state.open.session, state.open.rack.get());
        }
        else
        {
            openSession (state.open.session, std::nullopt, state.open.rack.get());
        }

        multitrack.setPlace (state.sessionPlace);

        // And once the view has heard of the new session, which drops a selected track it no longer finds.
        torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (this), file = state.open.session,
                                          sessionPlace = state.sessionPlace]
        {
            if (safe != nullptr && safe->engine.session.getFile() == file && ! safe->engine.session.canUndo())
                safe->multitrack.setPlace (sessionPlace);
        });
    }
    else
    {
        // No session was open: an empty one, as New Session leaves.
        auto empty = SessionState::newEmpty (engine.deviceManager.getCurrentAudioDevice() != nullptr
                                                 ? engine.deviceManager.getCurrentAudioDevice()->getCurrentSampleRate()
                                                 : engine.session.getSampleRate());
        engine.clearTrackEffects();
        engine.session.reset (std::move (empty), {});
        engine.session.ensureMaster();   // every session has a master track
        multitrack.setCursor (0);
    }

    setMultitrack (state.open.multitrack);
    engine.clearRack();

    if (state.open.rack != nullptr)
        engine.loadRackXml (*state.open.rack, [] (const torq::String& errors)
        {
            if (errors.isNotEmpty())
                showError ("Some rack effects did not load", errors);
        });

    projectFile = state.project;
    leftOffKeeper->restored();
    refreshTitle();

    // The views' zoom and scroll are limited by their size, which the window gives them when it
    // is placed: they are put back again then.
    if (atStart && ! loading->hasFinished())
        placesAfterBoot = [this, place, session = state.sessionCopy || state.open.session != torq::File(), sessionPlace = state.sessionPlace]
        {
            waveform.setPlace (place);

            if (session)
                multitrack.setPlace (sessionPlace);
        };

    // What couldn't be reopened stays in the note, to be tried again at the next start.
    *leftOffWaiting = state.waiting;

    if (! loaded->missing.isEmpty())
        startNotice = "These could not be reopened:\n\n" + loaded->missing.joinIntoString ("\n")
                          + "\n\nTorqwave will try them again the next time it starts. Forget Them stops that.";

    done();
}

void MainComponent::keepLeftOff (bool now)
{
    // Not while what was kept is being brought back, and not during playback, a recording or a job.
    if (continuing || leftOffKeeper == nullptr)
        return;

    const auto time = torq::Time::getMillisecondCounter();

    if (! now && (time - lastLeftOffNote < (torq::uint32) Resume::intervalSeconds * 1000u
                  || isRecording() || engine.getPlayer().isPlaying() || backgroundJob != nullptr || renderJob != nullptr))
        return;

    // Nor while a session's effects are still loading: kept now, it would be kept without them.
    if (engine.isLoadingTrackEffects())
        return;

    lastLeftOffNote = time;
    const auto couldContinue = canContinueWhereLeftOff();

    // A session with unsaved changes is kept whole. Asking every plug-in for its state is not
    // free, so between quits it is written again only when the session or its effects are known
    // to have changed; at quit, always.
    auto& session = engine.session;
    const auto sessionChanged = now || session.getVersion() != leftOffSessionVersion || session.getEffectsEdits() != leftOffEffectsEdits;
    leftOffSessionVersion = session.getVersion();
    leftOffEffectsEdits = session.getEffectsEdits();

    const auto error = leftOffKeeper->note (Resume::gather (openFiles, waveform.getPlace(), engine, multitrackMode,
                                                            multitrack.getPlace(), projectFile, *leftOffWaiting),
                                            [this] (const torq::File& target)
                                            {
                                                return SessionFile::save (*engine.session.getState(), target,
                                                                          [this] (torq::uint32 id) { return engine.getTrackEffects().createXml (id); });
                                            },
                                            sessionChanged);

    if (error.isNotEmpty())
        torq::Logger::writeToLog ("Could not note what is open: " + error);

    if (! now && couldContinue != canContinueWhereLeftOff())
        commands.commandStatusChanged();
}

void MainComponent::showStartNotice()
{
    const auto notice = std::exchange (startNotice, {});

    if (notice.isEmpty())
        return;

    if (leftOffWaiting->isEmpty())
    {
        showError ("Continue Where You Left Off", notice);
        return;
    }

    torq::Logger::writeToLog ("Could not be reopened: " + notice);
    // OK on Return and Escape: forgetting is only ever a click on its own button.
    auto* box = new torq::AlertWindow ("Continue Where You Left Off", notice, torq::MessageBoxIconType::WarningIcon, this);
    box->addButton ("OK", 0, torq::KeyPress (torq::KeyPress::returnKey), torq::KeyPress (torq::KeyPress::escapeKey));
    box->addButton ("Forget Them", 1);
    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe = torq::Component::SafePointer<MainComponent> (this)] (int result)
    {
        if (safe != nullptr && result == 1)
            *safe->leftOffWaiting = {};
    }), true);
}

void MainComponent::saveProject (bool chooseFile)
{
    if (isRecording() || backgroundJob != nullptr)
        return;

    if (! chooseFile && projectFile != torq::File())
    {
        writeProject (projectFile);
        return;
    }

    const auto& doc = engine.document;
    const auto suggested = projectFile != torq::File() ? projectFile
                         : (doc.getFile() != torq::File() ? doc.getFile().withFileExtension (Project::extension)
                                                          : torq::File::getSpecialLocation (torq::File::userMusicDirectory)
                                                                .getChildFile (torq::String ("Untitled.") + Project::extension));
    chooser = std::make_unique<torq::FileChooser> ("Save Project", suggested, torq::String ("*.") + Project::extension);
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const torq::FileChooser& fc)
                          {
                              if (fc.getResult() != torq::File())
                                  writeProject (fc.getResult().withFileExtension (Project::extension));
                          });
}

void MainComponent::writeProject (const torq::File& project)
{
    if (backgroundJob != nullptr)
        return;

    const auto copies = Project::copiesNeeded (openFiles, project);

    // Each file's undo history, unless turned off: its steps as they are now.
    const auto keepHistory = appProperties.getUserSettings()->getBoolValue (projectHistoryKey, true);
    std::vector<std::shared_ptr<Project::History>> histories ((size_t) openFiles.size());

    if (keepHistory)
        for (int i = 0; i < openFiles.size(); ++i)
            histories[(size_t) i] = Project::historyOf (openFiles.documentAt (i));

    const auto finish = [this, project, copies, histories]
    {
        Project::adoptCopies (openFiles, copies);
        const auto [session, sessionError] = Project::saveSession (engine, project);

        if (sessionError.isNotEmpty())
        {
            showError ("Save Project", "The session could not be saved: " + sessionError);
            return;
        }

        auto state = Project::gather (openFiles, waveform.getPlace(), engine, multitrackMode, session);

        Project::attachHistories (state, openFiles, histories);

        if (const auto error = Project::save (state, project); error.isNotEmpty())
        {
            showError ("Save Project", error);
            return;
        }

        projectFile = project;
        noteRecent (project);
        refreshTitle();
        commands.commandStatusChanged();
    };

    const auto anyHistory = std::any_of (histories.begin(), histories.end(), [] (auto& h) { return h != nullptr; });

    if (copies.empty() && ! anyHistory)
    {
        Project::historyFolder (project).deleteRecursively();   // none kept now
        finish();
        return;
    }

    auto error = std::make_shared<torq::String>();
    backgroundJob = std::make_unique<BackgroundJob> (*this, "Saving project...",
        [this, copies, histories, project, error] (const std::function<bool (float)>& progress)
        {
            *error = Project::writeCopies (copies, engine.formatManager, [&progress] (float p) { return progress (0.5f * p); });

            // The histories written afresh each time.
            const auto folder = Project::historyFolder (project);
            folder.deleteRecursively();

            for (size_t i = 0; i < histories.size() && error->isEmpty(); ++i)
                if (auto h = histories[i])
                    *error = Project::writeHistory (*h, folder.getChildFile (torq::String ((int) i + 1)), engine.formatManager,
                                                    [&progress, i, n = histories.size()] { return progress (0.5f + 0.5f * (float) i / (float) n); });

            return *error != "Stopped.";
        },
        [error, finish]
        {
            if (error->isNotEmpty())
                showError ("Save Project", *error);
            else
                finish();
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::showVideoPanel()
{
    if (! dock->isShown (Panels::video))
        dock->toggle (Panels::video);
}

void MainComponent::attachVideo()
{
    if (multitrackMode)
    {
        const auto state = engine.session.getState();
        const auto start = state->video != torq::File() ? state->video
                                                        : engine.session.getFile() != torq::File() ? engine.session.getFile().getParentDirectory()
                                                                                                   : torq::File::getSpecialLocation (torq::File::userMoviesDirectory);
        chooser = std::make_unique<torq::FileChooser> ("Attach Video to the Session", start, "*." + Video::extensions().joinIntoString (";*."));
        chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                              [this] (const torq::FileChooser& fc)
        {
            if (const auto video = fc.getResult(); video.existsAsFile() && Video::isVideoFile (video))
            {
                auto next = *engine.session.getState();
                next.video = video;

                // A session without a timecode takes the video's.
                if (const auto ffmpeg = Ffmpeg::find(); ! next.timecode.isSet() && ffmpeg != torq::File())
                    if (const auto tc = Picture::timecodeOf (Ffmpeg::probePicture (ffmpeg, video), next.videoStart))
                        next.timecode = *tc;

                engine.session.apply (std::move (next), "Attach Video");
                showVideoPanel();
                commands.commandStatusChanged();
            }
        });
        return;
    }

    if (! engine.document.hasAudio())
        return;

    const auto& doc = engine.document;
    const auto start = doc.getVideo() != torq::File() ? doc.getVideo() : doc.getFile().getParentDirectory();
    chooser = std::make_unique<torq::FileChooser> ("Attach Video", start, "*." + Video::extensions().joinIntoString (";*."));
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
    {
        if (const auto video = fc.getResult(); video.existsAsFile() && Video::isVideoFile (video))
        {
            engine.document.setVideo (video);
            showVideoPanel();
            commands.commandStatusChanged();
        }
    });
}

void MainComponent::askForVideoStart()
{
    const auto state = engine.session.getState();

    if (! multitrackMode || state->video == torq::File())
        return;

    const auto cursor = (double) multitrack.getCursor() / engine.session.getSampleRate();
    auto* box = new torq::AlertWindow ("Video Start",
                                       "Where in the session " + state->video.getFileName() + " starts: its first frame plays at this time, and "
                                           "Save Mix into Video puts the mix from here into it. The cursor is at " + torq::String (cursor, 3) + " s.",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("start", torq::String (state->videoStart, 3), "Start (seconds into the session)");
    box->getTextEditor ("start")->setInputRestrictions (12, ".0123456789");
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("At the Cursor", 2);
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, cursor] (int result)
    {
        if (result == 0)
            return;

        const auto start = result == 2 ? cursor : box->getTextEditorContents ("start").getDoubleValue();

        if (! std::isfinite (start) || start < 0.0)
            return;

        auto next = *engine.session.getState();
        next.videoStart = start;
        engine.session.apply (std::move (next), "Video Start");
    }), true);
}

void MainComponent::detachVideo()
{
    if (multitrackMode)
    {
        auto next = *engine.session.getState();

        if (next.video == torq::File())
            return;

        next.video = torq::File();
        next.videoStart = 0.0;
        engine.session.apply (std::move (next), "Detach Video");
    }
    else
        engine.document.setVideo ({});

    commands.commandStatusChanged();
}

void MainComponent::askForSessionTimecode()
{
    if (! multitrackMode)
        return;

    const auto state = engine.session.getState();
    const auto& now = state->timecode;
    const std::vector<TimeFormat::Kind> kinds { TimeFormat::Kind::smpte23976, TimeFormat::Kind::smpte24, TimeFormat::Kind::smpte25,
                                                TimeFormat::Kind::smpte2997Drop, TimeFormat::Kind::smpte2997, TimeFormat::Kind::smpte30 };
    torq::StringArray rates { "None (the app's time format)" };

    for (auto k : kinds)
        rates.add (TimeFormat::names()[(int) k].fromFirstOccurrenceOf ("SMPTE ", false, false));

    const auto canRead = state->video.existsAsFile() && Ffmpeg::find() != torq::File();
    auto* box = new torq::AlertWindow ("Session Timecode",
                                       "The frame rate of the session's picture and the timecode at the session's start. With one, the clock, the ruler, "
                                       "the markers and the lists show the session's times as that timecode."
                                           + torq::String (canRead ? " From Video reads both from " + state->video.getFileName() + "." : ""),
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addComboBox ("rate", rates, "Frame rate");
    const auto chosen = std::find (kinds.begin(), kinds.end(), now.rate);
    box->getComboBoxComponent ("rate")->setSelectedItemIndex (chosen == kinds.end() ? 0 : 1 + (int) (chosen - kinds.begin()), torq::dontSendNotification);
    box->addTextEditor ("start", now.isSet() ? TimeFormat::countedText (now.start, now.rate) : torq::String ("00:00:00:00"), "Timecode at the start");
    box->getTextEditor ("start")->setInputRestrictions (12, "0123456789:;");
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));

    if (canRead)
        box->addButton ("From Video", 2);

    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, kinds] (int result)
    {
        if (result == 0)
            return;

        auto next = *engine.session.getState();
        TimeFormat::Timecode timecode;

        if (result == 2)
        {
            const auto picture = Ffmpeg::probePicture (Ffmpeg::find(), next.video);
            const auto read = Picture::timecodeOf (picture, next.videoStart, next.timecode.start);

            if (! read)
            {
                showError ("Session Timecode", "The frame rate of " + next.video.getFileName() + " ("
                                                   + (picture.frameRate > 0.0 ? torq::String (picture.frameRate, 3) + " fps" : torq::String ("not read"))
                                                   + ") is not one timecode counts: 23.976, 24, 25, 29.97 or 30 fps, or twice one of those.");
                return;
            }

            timecode = *read;
        }
        else if (const auto index = box->getComboBoxComponent ("rate")->getSelectedItemIndex(); index > 0)
        {
            const auto kind = kinds[(size_t) index - 1];
            const auto typed = box->getTextEditorContents ("start");
            const auto start = TimeFormat::parseCounted (typed, kind);

            if (! start)
            {
                showError ("Session Timecode", "\"" + typed.trim() + "\" is not a timecode at " + TimeFormat::names()[(int) kind].fromFirstOccurrenceOf ("SMPTE ", false, false)
                                                   + ": hours, minutes, seconds and frames, as 01:00:00:00.");
                return;
            }

            timecode = { kind, *start };
        }

        if (SessionEdits::setTimecode (next, timecode))
            engine.session.apply (std::move (next), "Session Timecode");
    }), true);
}

void MainComponent::findCuts()
{
    const auto video = engine.session.getState()->video;
    const auto ffmpeg = Ffmpeg::find();

    if (! multitrackMode || ! video.existsAsFile() || ffmpeg == torq::File() || backgroundJob != nullptr)
        return;

    auto times = std::make_shared<std::vector<double>>();
    auto picture = std::make_shared<Ffmpeg::Picture>();
    auto error = std::make_shared<torq::String>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Finding the cuts in " + video.getFileName() + "...",
        [times, picture, error, ffmpeg, video] (const std::function<bool (float)>& progress)
        {
            progress (-1.0f);
            *picture = Ffmpeg::probePicture (ffmpeg, video);
            *error = Ffmpeg::findSceneChanges (ffmpeg, video, Picture::cutThreshold, *times, [&progress] { return progress (-1.0f); });
            return *error != "Stopped.";
        },
        [this, times, picture, error, video]
        {
            if (error->isNotEmpty())
            {
                showError ("Find Cuts", *error);
                return;
            }

            auto next = *engine.session.getState();

            if (next.video != video)
                return;

            if (const auto added = SessionEdits::addCutMarkers (next, *times, picture->frameRate); added > 0)
                engine.session.apply (std::move (next), added == 1 ? "Find Cuts: 1 Marker" : "Find Cuts: " + torq::String (added) + " Markers");
            else
                showNote ("Find Cuts", times->empty() ? "No cuts were found in " + video.getFileName() + "."
                                                      : "Each cut found in " + video.getFileName() + " already has a marker.");
        });
    backgroundJob->launchThread();
    commands.commandStatusChanged();
}

void MainComponent::markHit()
{
    if (! multitrackMode)
        return;

    auto& player = engine.getPlayer();
    const auto playing = player.isPlaying() && player.getMode() == DocumentPlayerProcessor::Mode::session;
    auto next = *engine.session.getState();
    SessionEdits::addHitMarker (next, playing ? player.getHeardFrame() : multitrack.getCursor());
    engine.session.apply (std::move (next), "Mark Hit");
}

void MainComponent::showFitTempoToHits()
{
    if (! multitrackMode)
        return;

    auto panel = std::make_shared<FitTempoPanel> (*engine.session.getState(), multitrack.getTimeSelection());
    auto* box = new torq::AlertWindow ("Fit Tempo to Hits",
                                       "Click the markers that should land on the beat, choose what they land on and the tempos to look between. "
                                       "Each hit shows how far from its beat or bar it lands.",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addCustomComponent (panel.get());
    box->addButton ("Apply", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, panel] (int result)
    {
        auto next = *engine.session.getState();

        if (result == 1 && SessionEdits::applyTempoFit (next, panel->getFit()))
            engine.session.apply (std::move (next), "Fit Tempo to Hits");
    }), true);
}

void MainComponent::spotFilesOnMarker (const torq::StringArray& files, int track, torq::int64 marker)
{
    torq::StringArray sounds, midiFiles;

    for (auto& path : files)
        (torq::File (path).hasFileExtension ("mid;midi") ? midiFiles : sounds).add (path);

    auto next = *engine.session.getState();
    int added = 0;
    const auto errors = Picture::spotFiles (next, sounds, track, marker, engine.formatManager, added);

    if (added > 0)
    {
        engine.getPlayer().pause();
        engine.session.apply (std::move (next), added == 1 ? "Spot Sound on Marker" : "Spot " + torq::String (added) + " Sounds on Marker");
        setMultitrack (true);
    }

    if (! errors.isEmpty())
        showError ("Spot on Marker", errors.joinIntoString ("\n"));

    if (! midiFiles.isEmpty())
        importMidiFiles (midiFiles, marker);
}

void MainComponent::saveMixIntoVideo()
{
    const auto video = engine.session.getState()->video;
    const auto ffmpeg = Ffmpeg::find();

    if (! video.existsAsFile() || ffmpeg == torq::File() || backgroundJob != nullptr)
        return;

    const auto extension = video.getFileExtension();
    const auto suggested = video.getSiblingFile (video.getFileNameWithoutExtension() + " (mix)" + extension);
    chooser = std::make_unique<torq::FileChooser> ("Save Mix into Video", suggested, "*" + extension);
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [this, video, ffmpeg, extension] (const torq::FileChooser& fc)
    {
        auto target = fc.getResult();

        if (target == torq::File() || backgroundJob != nullptr)
            return;

        target = target.withFileExtension (extension);

        if (target == video)
        {
            showError ("Save Mix into Video", "The new video needs a name of its own: the original is read while it is written.");
            return;
        }

        const auto state = engine.session.getState();
        const auto rate = engine.session.getSampleRate();
        auto effects = std::make_shared<std::map<torq::uint32, std::unique_ptr<torq::XmlElement>>>();

        for (auto& track : state->tracks)
            if (auto xml = engine.getTrackEffects().createXml (track.id))
                (*effects)[track.id] = std::move (xml);

        auto inserts = std::make_shared<TrackEffects>();
        auto error = std::make_shared<torq::String>();
        auto warnings = std::make_shared<torq::String>();

        backgroundJob = std::make_unique<BackgroundJob> (*this, "Saving mix into video...",
            [this, state, rate, effects, inserts, error, warnings, ffmpeg, target] (const std::function<bool (float)>& progress)
            {
                *warnings = OfflineRender::loadTrackEffects (*effects, engine.pluginFormatManager, rate, *inserts);
                *error = Video::saveMixInto (*state, inserts.get(), ffmpeg, target, engine.formatManager, progress);
                return *error != "Stopped.";
            },
            [error, warnings, target, video]
            {
                const auto audio = Ffmpeg::audioForVideo (video);

                if (error->isNotEmpty())
                    showError ("Save Mix into Video", *error);
                else
                    showNote ("Save Mix into Video", "Written: " + target.getFileName() + ", with the picture of " + video.getFileName()
                                                         + " as it was and the mix from the video's start as " + audio.description
                                                         + (audio.kbps > 0 ? " at " + torq::String (audio.kbps) + " kbps." : torq::String ("."))
                                                         + (warnings->isNotEmpty() ? "\n\nThese effects could not be loaded and were left out:\n" + *warnings
                                                                                   : torq::String()));
            });
        backgroundJob->launchThread();
        commands.commandStatusChanged();
    });
}

void MainComponent::saveIntoVideo()
{
    if (multitrackMode)
    {
        saveMixIntoVideo();
        return;
    }

    const auto& doc = engine.document;
    const auto video = doc.getVideo();
    const auto ffmpeg = Ffmpeg::find();

    if (! doc.hasAudio() || ! video.existsAsFile() || ffmpeg == torq::File() || backgroundJob != nullptr)
        return;

    const auto extension = video.getFileExtension();
    const auto suggested = video.getSiblingFile (video.getFileNameWithoutExtension() + " (new sound)" + extension);
    chooser = std::make_unique<torq::FileChooser> ("Save Sound into Video", suggested, "*" + extension);
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::warnAboutOverwriting,
                          [this, video, ffmpeg, extension] (const torq::FileChooser& fc)
    {
        auto target = fc.getResult();
        const auto& d = engine.document;

        if (target == torq::File() || ! d.hasAudio() || backgroundJob != nullptr)
            return;

        target = target.withFileExtension (extension);   // the picture is copied into the same type of file

        if (target == video)
        {
            showError ("Save Sound into Video", "The new video needs a name of its own: the original is read while it is written.");
            return;
        }

        const auto snapshot = d.getSnapshot();
        const auto rate = d.getSampleRate();
        const auto map = d.getPictureMap();
        auto error = std::make_shared<torq::String>();

        backgroundJob = std::make_unique<BackgroundJob> (*this, "Saving sound into video...",
            [this, snapshot, rate, map, ffmpeg, video, target, error] (const std::function<bool (float)>& progress)
            {
                torq::TemporaryFile wav (".wav");
                *error = AudioFileIO::save (*snapshot, rate, wav.getFile(), 32, engine.formatManager);

                if (error->isEmpty() && progress (0.3f))
                    *error = Ffmpeg::replaceAudio (ffmpeg, video, wav.getFile(), target, [&progress] { return progress (0.3f); },
                                                   map, (double) snapshot->getNumFrames() / rate);

                return *error != "Stopped.";
            },
            [error, target, video, recut = ! map.isIdentity()]
            {
                const auto audio = Ffmpeg::audioForVideo (video);

                if (error->isNotEmpty())
                    showError ("Save Sound into Video", *error);
                else
                    showNote ("Save Sound into Video", "Written: " + target.getFileName() + ", with the picture of " + video.getFileName()
                                                         + (recut ? " cut to follow the edits (and encoded again)" : " as it was")
                                                         + " and this sound as " + audio.description
                                                         + (audio.kbps > 0 ? " at " + torq::String (audio.kbps) + " kbps." : torq::String (".")));
            });
        backgroundJob->launchThread();
        commands.commandStatusChanged();
    });
}

void MainComponent::saveChannels()
{
    const auto& doc = engine.document;

    if (! doc.hasAudio() || doc.getNumChannels() < 2 || backgroundJob != nullptr)
        return;

    const auto start = doc.getFile() != torq::File() ? doc.getFile().getParentDirectory()
                                                     : torq::File::getSpecialLocation (torq::File::userMusicDirectory);
    chooser = std::make_unique<torq::FileChooser> ("Save Channels as Mono Files: the folder to write into", start);
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectDirectories,
                          [this] (const torq::FileChooser& fc)
    {
        const auto folder = fc.getResult();
        const auto& d = engine.document;

        if (! folder.isDirectory() || ! d.hasAudio() || backgroundJob != nullptr)
            return;

        const auto snapshot = d.getSnapshot();
        const auto rate = d.getSampleRate();
        const auto markers = d.getMarkers();
        const auto info = d.getInfo();
        const auto stem = d.getFile() != torq::File() ? d.getFile().getFileNameWithoutExtension() : torq::String ("Untitled");
        const auto depths = AudioFileIO::bitDepthsFor (folder.getChildFile ("x.wav"), engine.formatManager);
        const auto depth = depths.contains (d.getSourceBitDepth()) ? d.getSourceBitDepth() : 24;
        auto written = std::make_shared<torq::StringArray>();
        auto error = std::make_shared<torq::String>();

        backgroundJob = std::make_unique<BackgroundJob> (*this, "Saving channels...",
            [this, snapshot, rate, markers, info, stem, depth, folder, written, error] (const std::function<bool (float)>& progress)
            {
                const auto channels = snapshot->getNumChannels();

                for (int ch = 0; ch < channels; ++ch)
                {
                    if (! progress ((float) ch / (float) channels))
                        return false;

                    const auto name = Surround::channelFileName (stem, channels, ch);
                    auto target = folder.getChildFile (name + ".wav");

                    for (int n = 2; target.exists(); ++n)
                        target = folder.getChildFile (name + " " + torq::String (n) + ".wav");

                    *error = AudioFileIO::save (*AudioEdits::extractChannel (*snapshot, ch), rate, target, depth, engine.formatManager, markers, info);

                    if (error->isNotEmpty())
                        return true;

                    written->add (target.getFileName());
                }

                return true;
            },
            [written, error, folder]
            {
                if (error->isNotEmpty())
                    showError ("Save Channels as Mono Files", *error + (written->isEmpty() ? torq::String() : "\n\nWritten before that: " + written->joinIntoString (", ")));
                else
                    showNote ("Save Channels as Mono Files", "Written in " + folder.getFileName() + ": " + written->joinIntoString (", ") + ".");
            });
        backgroundJob->launchThread();
        commands.commandStatusChanged();
    });
}

void MainComponent::newFileFromChannels()
{
    if (backgroundJob != nullptr || isRecording())
        return;

    const auto start = engine.document.getFile() != torq::File() ? engine.document.getFile().getParentDirectory()
                                                                 : torq::File::getSpecialLocation (torq::File::userMusicDirectory);
    chooser = std::make_unique<torq::FileChooser> ("New File from Mono Files: choose the files", start, openWildcard());
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles
                              | torq::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const torq::FileChooser& fc)
    {
        const auto files = Surround::orderForCombining (fc.getResults());

        if (files.isEmpty() || backgroundJob != nullptr)
            return;

        if (files.size() < 2)
        {
            showError ("New File from Mono Files", "Choose two or more files: their channels go side by side, in name order "
                                                   "(or 5.1 order, for six named ... L, R, C, LFE, Ls and Rs, or 7.1 order, for eight named ... L, R, C, LFE, Lrs, Rrs, Lss and Rss).");
            return;
        }

        auto loaded = std::make_shared<std::vector<AudioFileIO::Loaded>>();

        backgroundJob = std::make_unique<BackgroundJob> (*this, "Reading files...",
            [this, files, loaded] (const std::function<bool (float)>& progress)
            {
                for (int i = 0; i < files.size(); ++i)
                {
                    if (! progress ((float) i / (float) files.size()))
                        return false;

                    loaded->push_back (AudioFileIO::load (files[i], engine.formatManager));
                }

                return true;
            },
            [this, files, loaded] { combineLoaded (files, *loaded); });
        backgroundJob->launchThread();
        commands.commandStatusChanged();
    });
}

void MainComponent::combineLoaded (const torq::Array<torq::File>& files, const std::vector<AudioFileIO::Loaded>& loaded)
{
    std::vector<const AudioSnapshot*> parts;
    int channels = 0, depth = 0;
    torq::int64 shortest = std::numeric_limits<torq::int64>::max(), longest = 0;

    for (size_t i = 0; i < loaded.size(); ++i)
    {
        const auto& l = loaded[i];
        const auto name = files[(int) i].getFileName();

        if (l.snapshot == nullptr)
        {
            showError ("New File from Mono Files", name + ": " + l.error);
            return;
        }

        if (! torq::exactlyEqual (l.sampleRate, loaded[0].sampleRate))
        {
            showError ("New File from Mono Files", name + " is at " + torq::String (l.sampleRate / 1000.0, 1) + " kHz and "
                                                       + files[0].getFileName() + " at " + torq::String (loaded[0].sampleRate / 1000.0, 1)
                                                       + " kHz. Convert them to one rate first.");
            return;
        }

        parts.push_back (l.snapshot.get());
        channels += l.snapshot->getNumChannels();
        depth = torq::jmax (depth, l.bitDepth);
        shortest = torq::jmin (shortest, l.snapshot->getNumFrames());
        longest = torq::jmax (longest, l.snapshot->getNumFrames());
    }

    if (channels > SessionTrack::maxDeviceOutputs)
    {
        showError ("New File from Mono Files", "That makes " + torq::String (channels) + " channels; a file here has at most "
                                                   + torq::String (SessionTrack::maxDeviceOutputs) + ".");
        return;
    }

    auto combined = AudioEdits::combineChannels (parts);

    if (combined == nullptr)
        return;

    // An empty file first, then the channels as one step, so the new file has changes to save.
    AudioFileIO::Loaded blank;
    blank.snapshot = AudioEdits::fromBuffer (torq::AudioBuffer<float> (channels, 0));
    blank.sampleRate = loaded[0].sampleRate;
    blank.bitDepth = depth;
    stopPreview();
    openFiles.prepareForAnother (waveform.getPlace());
    engine.adoptFile ({}, std::move (blank));
    engine.document.apply (std::move (combined), "New File from " + torq::String (files.size()) + " Files");
    setMultitrack (false);
    refreshTitle();

    if (shortest != longest)
        showNote ("New File from Mono Files", "The files aren't the same length: the shorter ones end in silence.");
}

void MainComponent::showFileInfo()
{
    const auto& doc = engine.document;
    const auto current = doc.getInfo();

    struct Field { const char* label; torq::String FileInfo::* field; int limit; };
    static const Field fields[] {
        { "Title", &FileInfo::title, 0 }, { "Artist", &FileInfo::artist, 0 }, { "Album", &FileInfo::album, 0 },
        { "Genre", &FileInfo::genre, 0 }, { "Year", &FileInfo::year, 0 }, { "Track (3 or 3/12)", &FileInfo::track, 0 },
        { "Comment", &FileInfo::comment, 0 },
        { "Broadcast: description", &FileInfo::description, 256 }, { "Broadcast: originator", &FileInfo::originator, 32 },
        { "Broadcast: originator reference", &FileInfo::originatorReference, 32 },
        { "Broadcast: origination date (yyyy-mm-dd)", &FileInfo::originationDate, 10 },
        { "Broadcast: origination time (hh:mm:ss)", &FileInfo::originationTime, 8 } };

    auto* box = new torq::AlertWindow ("File Info", "WAV, AIFF and FLAC files, and MP3 and AAC exports, keep the cover and the first seven; "
                                                    "WAV files keep the broadcast details too (in their bext chunk); exports through ffmpeg keep "
                                                    "the first seven. Time reference: " + torq::String (current.timeReference) + " frames since midnight.",
                                       torq::MessageBoxIconType::NoIcon);
    auto picker = std::make_shared<CoverPicker> (current.cover);
    box->addCustomComponent (picker.get());

    auto boxes = std::make_shared<InfoFields>();

    for (const auto& f : fields)
        boxes->add (f.label, current.*f.field, f.limit);

    box->addCustomComponent (boxes.get());

    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, current, picker, boxes] (int result)
    {
        if (result != 1)
            return;

        auto next = current;

        for (size_t i = 0; i < std::size (fields); ++i)
            next.*fields[i].field = boxes->getText (i).trim();

        next.cover = picker->getCover();

        if (next != current)
            engine.document.setInfo (next, "File Info");
    }), true);
}

void MainComponent::askForAudioTarget (const torq::String& title, const torq::File& suggested,
                                       std::function<void (const torq::File&, int)> chosen)
{
    askForAudioTarget (title, suggested, [chosen] (const torq::File& file, int depth, bool) { chosen (file, depth); }, false);
}

void MainComponent::askForAudioTarget (const torq::String& title, const torq::File& suggested,
                                       std::function<void (const torq::File&, int, bool)> chosen, bool offerRack)
{
    chooser = std::make_unique<torq::FileChooser> (title, suggested, "*.wav;*.aif;*.aiff;*.flac");
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::warnAboutOverwriting,
                          [this, title, chosen, offerRack] (const torq::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == torq::File())
                              {
                                  chosen ({}, 0, false);
                                  return;
                              }

                              if (! file.hasFileExtension ("wav;aif;aiff;flac"))
                                  file = file.withFileExtension ("wav");

                              const auto depths = AudioFileIO::bitDepthsFor (file, engine.formatManager);

                              if (depths.isEmpty())
                              {
                                  showError (title, "Torqwave can't write " + file.getFileExtension() + " files.");
                                  chosen ({}, 0, false);
                                  return;
                              }

                              auto* box = new torq::AlertWindow (title, "Sample format for " + file.getFileName()
                                                                            + (offerRack ? "\n\nThe effects rack has effects on. With the switch below, the file is written "
                                                                                           "through them, as you hear it; the open audio and the rack stay as they are."
                                                                                         : torq::String()),
                                                                 torq::MessageBoxIconType::NoIcon);
                              torq::StringArray names;

                              for (auto d : depths)
                                  names.add (d == 32 ? torq::String ("32-bit float") : torq::String (d) + "-bit (dithered)");

                              box->addComboBox ("depth", names);
                              const auto current = depths.indexOf (engine.document.getSourceBitDepth());
                              box->getComboBoxComponent ("depth")->setSelectedItemIndex (current >= 0 ? current : 0);

                              const auto throughRack = offerRack ? rackSwitchFor (*box) : nullptr;

                              box->addButton ("Save", 1, torq::KeyPress (torq::KeyPress::returnKey));
                              box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

                              box->enterModalState (true, torq::ModalCallbackFunction::create (
                                  [box, file, depths, chosen, throughRack] (int result)
                                  {
                                      if (result != 1)
                                          chosen ({}, 0, false);
                                      else
                                          chosen (file, depths[box->getComboBoxComponent ("depth")->getSelectedItemIndex()],
                                                  throughRack != nullptr && throughRack->getToggleState());
                                  }), true);
                          });
}

void MainComponent::writeFile (const torq::File& file, int bitDepth, std::function<void (bool)> done)
{
    auto& doc = engine.document;
    const auto error = AudioFileIO::save (*doc.getSnapshot(), doc.getSampleRate(), file, bitDepth, engine.formatManager,
                                          doc.getMarkers(), doc.getInfo());

    if (error.isNotEmpty())
    {
        showError ("Save failed", error);
    }
    else
    {
        doc.markSaved (file, bitDepth);
        noteWhatFileKeeps (file);
        noteRecent (file);
    }

    if (done != nullptr)
        done (error.isEmpty());
}

void MainComponent::noteWhatFileKeeps (const torq::File& file)
{
    const auto& doc = engine.document;

    if (! doc.getMarkers().empty() && ! AudioFileIO::canStoreMarkers (file))
        showError ("Markers not saved", file.getFileExtension().toUpperCase().trimCharactersAtStart (".")
                                          + " files cannot hold markers. Save as WAV to keep them.");
    else if (doc.getInfo().hasTags() && ! AudioFileIO::canStoreInfo (file))
        showError ("File info not saved", file.getFileExtension().toUpperCase().trimCharactersAtStart (".")
                                              + " files here don't keep the title, artist and so on. Save as WAV, AIFF or FLAC, or export as MP3 or AAC, to keep them.");
    else if (doc.getInfo().hasBroadcast() && ! AudioFileIO::canStoreBroadcast (file))
        showError ("Broadcast details not saved", file.getFileExtension().toUpperCase().trimCharactersAtStart (".")
                                                      + " files don't keep the broadcast-wave details (description, originator and so on); "
                                                        "the tags were saved. Save as WAV to keep them too.");
}

void MainComponent::followRackThroughUndo()
{
    const auto& doc = engine.document;
    const auto now = doc.getPosition();

    if (doc.getResetCount() == docResetSeen)
    {
        if (now < docStepSeen)
        {
            // The earliest step crossed is the rack that was live before any of them.
            std::shared_ptr<const torq::XmlElement> comeBack;

            for (int step = docStepSeen; step > now; --step)
                if (const auto rack = doc.getRackAppliedAt (step))
                    comeBack = rack;

            if (comeBack != nullptr)
                restoreRack (*comeBack);
        }
        else
        {
            for (int step = docStepSeen + 1; step <= now; ++step)
                if (doc.getRackAppliedAt (step) != nullptr)
                    engine.clearRack();
        }
    }

    docStepSeen = now;
    docResetSeen = doc.getResetCount();
}

void MainComponent::restoreRack (const torq::XmlElement& rack)
{
    engine.clearRack();
    engine.loadRackXml (rack, [] (const torq::String& errors)
    {
        if (errors.isNotEmpty())
            showError ("Some rack effects did not load", errors);
    });
}

bool MainComponent::isRackHeard() const
{
    for (int i = 0; i < engine.getNumRackSlots(); ++i)
        if (! engine.isRackSlotBypassed (i))
            return true;

    return false;
}

void MainComponent::withSourceForWriting (bool throughRack, std::function<void (AudioDocument::Snapshot)> then)
{
    auto& doc = engine.document;
    const torq::Range<torq::int64> whole { 0, doc.getNumFrames() };

    if (! throughRack || ! isRackHeard() || whole.isEmpty() || renderJob != nullptr)
    {
        then (doc.getSnapshot());
        return;
    }

    if (whole.getLength() > std::numeric_limits<int>::max())
    {
        showError ("Effects rack", "The file is too long to write through the effects rack in one pass.");
        then (nullptr);
        return;
    }

    engine.getPlayer().pause();
    renderJob = std::make_unique<RackRenderJob> (*this, engine.createRackXml(), whole, std::move (then));
    renderJob->launchThread();
}

void MainComponent::writeFileThroughRack (const torq::File& file, int bitDepth, std::function<void (bool)> done)
{
    if (! isRackHeard() || renderJob != nullptr)
    {
        writeFile (file, bitDepth, done);
        return;
    }

    withSourceForWriting (true, [this, file, bitDepth, done] (AudioDocument::Snapshot rendered)
    {
        if (rendered == nullptr)
        {
            if (done != nullptr) done (false);
            return;
        }

        const auto& doc = engine.document;
        const auto error = AudioFileIO::save (*rendered, doc.getSampleRate(), file, bitDepth, engine.formatManager,
                                              doc.getMarkers(), doc.getInfo());

        if (error.isNotEmpty())
        {
            showError ("Save failed", error);
        }
        else
        {
            noteWhatFileKeeps (file);
            noteRecent (file);
        }

        if (done != nullptr)
            done (error.isEmpty());
    });
}

//==============================================================================
torq::Range<torq::int64> MainComponent::selectionOrAll() const
{
    const auto sel = waveform.getSelection();
    return sel.isEmpty() ? torq::Range<torq::int64> (0, engine.document.getNumFrames()) : sel;
}

void MainComponent::applyEdit (AudioDocument::Snapshot next, const torq::String& description, torq::Range<torq::int64> newSelection)
{
    if (next == nullptr)
        return;

    stopPreview();   // an edit ends any preview, so it isn't heard through the effect twice
    engine.document.apply (std::move (next), description);
    waveform.setSelection (newSelection);
}

void MainComponent::applyEdit (AudioDocument::Snapshot next, const torq::String& description,
                               torq::Range<torq::int64> newSelection, Markers markers)
{
    if (next == nullptr)
        return;

    stopPreview();   // an edit ends any preview, so it isn't heard through the effect twice
    engine.document.apply (std::move (next), description, std::move (markers));
    waveform.setSelection (newSelection);
}

void MainComponent::setDisplay (WaveformView::Display d)
{
    waveform.setDisplay (d);
    commands.commandStatusChanged();
    saveSettings();
}

void MainComponent::applySpectral (float gainDb)
{
    const auto sel = waveform.getSelection();
    const auto band = waveform.getSpectralBand();
    const auto& shape = waveform.getSpectralShape();
    auto& doc = engine.document;
    const auto name = std::isinf (gainDb) ? torq::String ("Remove Frequencies")
                                          : "Attenuate Frequencies " + torq::String (gainDb, 1) + " dB";

    if (! shape.isEmpty())
        applyEdit (SpectralEdit::changeShape (*doc.getSnapshot(), shape, doc.getSampleRate(), gainDb), name, sel);
    else if (! sel.isEmpty() && ! band.isEmpty())
        applyEdit (SpectralEdit::changeBand (*doc.getSnapshot(), sel.getStart(), sel.getEnd(), band, doc.getSampleRate(), gainDb),
                   name, sel);
    else
        return;

    // Removed, there is nothing inside the drawing to play or remove again: the time selection
    // stays, the drawing goes, so Space plays the selection as it now sounds. Attenuated, the
    // drawing stays for another step or a listen to what is inside.
    if (std::isinf (gainDb))
        waveform.clearSpectralSelection();
}

void MainComponent::healSpectral()
{
    const auto sel = waveform.getSelection();
    const auto band = waveform.getSpectralBand();
    auto shape = waveform.getSpectralShape();

    // A box heals as the outline of itself.
    if (shape.isEmpty() && ! sel.isEmpty() && ! band.isEmpty())
    {
        const auto lo = std::log2 (torq::jmax (1.0, band.getStart())), hi = std::log2 (band.getEnd());
        SpectralEdit::Stroke outline;
        outline.lasso = { { (double) sel.getStart(), lo }, { (double) sel.getEnd(), lo }, { (double) sel.getEnd(), hi }, { (double) sel.getStart(), hi } };
        shape.strokes.push_back (std::move (outline));
    }

    if (shape.isEmpty())
        return;

    auto& doc = engine.document;
    const auto version = doc.getVersion();
    applyEdit (SpectralEdit::heal (*doc.getSnapshot(), shape, doc.getSampleRate()), "Heal", sel);

    if (doc.getVersion() != version)   // healed: the drawing has done its work
        waveform.clearSpectralSelection();
}

void MainComponent::addMarker()
{
    if (multitrackMode)
    {
        multitrack.addMarker();
        return;
    }

    auto& doc = engine.document;
    auto& player = engine.getPlayer();
    const auto sel = waveform.getSelection();
    auto markers = doc.getMarkers();

    // During playback (or recording) M marks what is playing; otherwise the cursor or selection.
    Marker m;

    if (player.isPlaying())
        m.start = torq::jlimit ((torq::int64) 0, doc.getNumFrames(), player.getHeardFrame());
    else if (! sel.isEmpty())
        m = { sel.getStart(), sel.getLength(), {} };
    else
        m.start = waveform.getCursor();

    m.name = MarkerEdits::nextName (markers, m.isRegion());
    markers.push_back (m);
    doc.setMarkers (std::move (markers), "Add " + m.name);
}

void MainComponent::goToMarker (bool forwards)
{
    if (multitrackMode)
    {
        multitrack.goToMarker (forwards);
        return;
    }

    if (const auto target = MarkerEdits::nextStop (engine.document.getMarkers(), waveform.getCursor(), forwards))
        waveform.setCursor (*target);
}

void MainComponent::showGoToTime()
{
    const auto rate = multitrackMode ? engine.session.getSampleRate() : engine.document.getSampleRate();
    const auto cursor = multitrackMode ? multitrack.getCursor() : waveform.getCursor();
    const auto timecode = multitrackMode ? engine.session.getState()->timecode : TimeFormat::Timecode();
    auto* box = new torq::AlertWindow ("Go to Time",
                                       torq::String (timecode.isSet() ? "The session's timecode (01:00:10:00), seconds" : "Seconds")
                                           + (multitrackMode ? " (83.5), minutes and seconds (1:23.5), or bar and beat (5|3)."
                                                             : " (83.5) or minutes and seconds (1:23.5)."),
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("time", TimeFormat::format (cursor, torq::jmax (1.0, rate), timecode));
    box->addButton ("Go", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, rate] (int result)
    {
        if (result != 1)
            return;

        const auto typed = box->getTextEditorContents ("time");
        const auto state = engine.session.getState();
        const auto map = state->tempoMap();
        // The session's timecode first, when it has one; then seconds, minutes and seconds, or bars and beats.
        auto frame = multitrackMode && state->timecode.isSet() ? TimeFormat::parse (typed, rate, state->timecode) : std::nullopt;

        if (! frame)
            frame = TimeEntry::parse (typed, rate, multitrackMode ? &map : nullptr);

        if (! frame)
            showError ("Go to Time", "\"" + typed.trim() + "\" is not a time this can go to.");
        else if (multitrackMode)
            multitrack.showFrame (*frame);
        else
            waveform.showFrame (torq::jmin (*frame, engine.document.getNumFrames()));
    }), true);
}

void MainComponent::showInsertSilence()
{
    showEffectDialog ("Insert Silence", "Length in seconds (2.5) or minutes and seconds (1:30).",
                      { EffectField::textField ("length", "Length", "1.0", "0123456789.:", 12) },
                      {}, PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this] (const EffectValues&)
                      {
                          const auto typed = effectTexts["length"];
                          const auto frames = TimeEntry::parse (typed, engine.document.getSampleRate(), nullptr);

                          if (! frames || *frames <= 0 || *frames >= std::numeric_limits<int>::max())
                              showError ("Insert Silence", "\"" + typed + "\" is not a length that can be inserted.");
                          else
                              insertSilence (*frames);
                      },
                      nullptr, "Insert");
}

void MainComponent::insertGenerated (const torq::AudioBuffer<float>& audio, const torq::String& name)
{
    auto& doc = engine.document;

    if (! doc.hasAudio() || audio.getNumSamples() == 0)
        return;

    const auto sel = waveform.getSelection();
    const auto at = sel.isEmpty() ? waveform.getCursor() : sel.getStart();
    const auto frames = (torq::int64) audio.getNumSamples();

    if (auto next = Generator::insert (*doc.getSnapshot(), at, audio))
        applyEdit (std::move (next), name, { at, at + frames }, MarkerEdits::afterReplace (doc.getMarkers(), at, at, frames));
}

std::optional<EffectPreview::Request> MainComponent::generatedPreview (const torq::String& kind, const EffectValues& values,
                                                                      std::function<torq::AudioBuffer<float>()> make)
{
    if (! engine.document.hasAudio())
        return std::nullopt;

    const auto sel = waveform.getSelection();
    const auto at = sel.isEmpty() ? waveform.getCursor() : sel.getStart();
    auto key = kind + " at=" + torq::String (at);

    for (const auto& [id, value] : values)
        key << " " << id << "=" << torq::String (value, 9);

    for (const auto& [id, text] : effectTexts)
        key << " " << id << "=" << text;

    return EffectPreview::generated (key, at, std::move (make));
}

void MainComponent::showGenerateTone()
{
    const auto rate = engine.document.getSampleRate();
    const auto channels = engine.document.getSnapshot()->getNumChannels();
    const auto toTone = [] (const EffectValues& v)
    {
        Generator::Tone t;
        t.wave = (Generator::Wave) torq::jlimit (0, 3, (int) v.at ("wave"));
        t.frequency = v.at ("frequency");
        t.endFrequency = v.at ("end");
        t.levelDb = v.at ("level");
        t.fadeMs = v.at ("fade");
        return t;
    };

    showEffectDialog ("Generate Tone", "Puts a tone in at the cursor, or the start of the selection, the same on every channel, moving "
                                       "what follows on. An end frequency unlike the start sweeps evenly in octaves from one to the other. "
                                       "The level is the peak, from -96 to 0 dBFS; the ends fade over the time given (0 for none, up to "
                                       "1,000 ms). Length up to ten minutes.",
                      { { "wave", "Wave", (double) toneWave, 0, { "Sine", "Square", "Triangle", "Sawtooth" } },
                        { "frequency", "Frequency (Hz)", toneHz, 1, {}, 1, torq::jmin (20000.0, 0.5 * rate - 1.0), 1 }, { "end", "End frequency (Hz)", toneEndHz, 1, {}, 1, torq::jmin (20000.0, 0.5 * rate - 1.0), 1 },
                        { "level", "Level (dBFS peak)", toneLevelDb, 1, {}, -96, 0, 0.5 }, { "length", "Length (s)", toneSeconds, 3, {}, 0.001, 600, 0.1 },
                        { "fade", "Fade ends (ms)", toneFadeMs, 1, {}, 0, 1000, 1 } },
                      "torqwave:generate-tone", PreviewOwner::rendered,
                      [toTone, rate] (const EffectValues& v) { return Generator::isValid (toTone (v), rate) && v.at ("length") > 0.0 && v.at ("length") <= 600.0; },
                      "The frequencies must be from 1 Hz to below " + torq::String (0.5 * rate, 0) + " Hz, the level from -96 to 0 dBFS, "
                          "the length above 0 and up to 600 s, and the fade from 0 to 1000 ms.",
                      nullptr, nullptr,
                      [this, toTone, rate, channels] (const EffectValues& v)
                      {
                          const auto t = toTone (v);
                          toneWave = (int) t.wave;
                          toneHz = t.frequency;
                          toneEndHz = t.endFrequency;
                          toneLevelDb = t.levelDb;
                          toneSeconds = v.at ("length");
                          toneFadeMs = t.fadeMs;
                          insertGenerated (Generator::tone (t, channels, (int) std::round (toneSeconds * rate), rate), "Generate Tone");
                      },
                      [this, toTone, rate, channels] (const EffectValues& v)
                      {
                          const auto t = toTone (v);
                          const auto frames = (int) std::round (v.at ("length") * rate);
                          return generatedPreview ("tone", v, [t, channels, frames, rate] { return Generator::tone (t, channels, frames, rate); });
                      });
}

/** What the bench instrument reports from its window (a knob moved, a program changed): the open
    dialog is nudged on the message thread, so its preview plays the new settings. A plug-in may
    report from any thread. */
struct MainComponent::BenchListener final : public torq::AudioProcessorListener
{
    explicit BenchListener (MainComponent& o) : owner (o) {}

    void audioProcessorParameterChanged (torq::AudioProcessor*, int, float) override    { changed(); }
    void audioProcessorChanged (torq::AudioProcessor*, const ChangeDetails&) override   { changed(); }

    void changed()
    {
        torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (&owner)]
        {
            if (safe != nullptr && safe->benchChanged != nullptr)
                safe->benchChanged();
        });
    }

    MainComponent& owner;
};

void MainComponent::loadBench (const torq::PluginDescription& description, std::function<void (const torq::String&)> done)
{
    if (benchInstrument != nullptr && benchDescription.createIdentifierString() == description.createIdentifierString())
    {
        done ({});
        return;
    }

    if (benchLoading)
    {
        done ("The instrument is still loading.");
        return;
    }

    closeEditorFor (benchInstrument.get());
    benchInstrument = nullptr;
    benchLoading = true;

    engine.createPlugin (description, engine.document.getSampleRate(),
                         [this, description, done] (std::unique_ptr<torq::AudioPluginInstance> instance, const torq::String& error)
                         {
                             benchLoading = false;

                             if (instance == nullptr)
                             {
                                 done (error);
                                 return;
                             }

                             // Prepared, as some instruments' windows expect, though nothing is played through it.
                             instance->setNonRealtime (true);
                             instance->prepareToPlay (engine.document.getSampleRate(), 1024);

                             if (benchListener == nullptr)
                                 benchListener = std::make_unique<BenchListener> (*this);

                             instance->addListener (benchListener.get());
                             benchDescription = description;
                             benchInstrument = std::move (instance);
                             done ({});
                         });
}

torq::MemoryBlock MainComponent::benchStateFor (const torq::PluginDescription& description) const
{
    torq::MemoryBlock state;

    if (benchInstrument != nullptr && benchDescription.createIdentifierString() == description.createIdentifierString())
        benchInstrument->getStateInformation (state);

    return state;
}

void MainComponent::showGenerateInstrument()
{
    // The instruments known: the built-in first, then the scanned ones by name.
    const auto instruments = Instrument::known (engine.knownPlugins);
    torq::StringArray names;
    int chosen = 0;

    for (int i = 0; i < instruments.size(); ++i)
    {
        names.add (Instrument::title (instruments.getReference (i)));

        if (instruments.getReference (i).createIdentifierString() == benchDescription.createIdentifierString())
            chosen = i;
    }

    const auto rate = engine.document.getSampleRate();
    const auto channels = engine.document.getSnapshot() != nullptr ? engine.document.getSnapshot()->getNumChannels() : 2;
    const auto chosenInstrument = [instruments] (const EffectValues& v)
    {
        return instruments[torq::jlimit (0, instruments.size() - 1, (int) v.at ("instrument"))];
    };

    // The notes as typed (effectTexts holds the dialog's text while its settings are judged, previewed or applied).
    const auto phraseOf = [this] (const EffectValues& v, double longest) -> std::optional<Instrument::Phrase>
    {
        const auto pitches = Instrument::parsePitches (effectTexts["notes"]);

        if (! pitches.has_value())
            return std::nullopt;

        const auto hold = v.at ("hold");
        const auto length = torq::jmin (v.at ("length"), longest);
        const auto velocity = (float) (v.at ("velocity") / 127.0);
        auto phrase = v.at ("play") > 0.5 ? Instrument::inTurn (*pitches, hold, length, velocity)
                                          : Instrument::together (*pitches, hold, length, velocity);
        return Instrument::isValid (phrase) ? std::optional<Instrument::Phrase> (std::move (phrase)) : std::nullopt;
    };

    const auto dialog = showEffectDialog (
        "Generate from Instrument",
        "Plays notes on an instrument plug-in (a synthesizer) and puts the sound in at the cursor, or the start of the selection, "
        "moving what follows on. Notes by name (C4, F#3, Bb2: C4 is middle C) or MIDI number (60), separated by commas, played "
        "together or one after another, each held for the hold time; the length is the whole sound, tails included, up to ten minutes. "
        "The instrument's own window opens with this dialog (Instrument Window... brings it back): what is set there is played, and kept until another instrument's window is opened.",
        { { "instrument", "Instrument", (double) chosen, 0, names },
          EffectField::textField ("notes", "Notes", instrumentNotes, "ABCDEFGabcdefg#0123456789-,", 200),
          { "play", "Play", (double) instrumentPlay, 0, { "Together", "One after another" } },
          { "velocity", "Velocity (1 to 127)", instrumentVelocity, 0, {}, 1, 127, 1 },
          { "hold", "Hold each note (s)", instrumentHold, 3, {}, 0.001, 600, 0.1 },
          { "length", "Length (s)", instrumentSeconds, 3, {}, 0.001, 600, 0.1 } },
        "torqwave:generate-instrument", PreviewOwner::rendered,
        [phraseOf] (const EffectValues& v) { return phraseOf (v, Instrument::longestSeconds).has_value(); },
        "The notes must be names (C4, F#3, Bb2) or MIDI numbers (0 to 127) separated by commas, the hold above 0, and the length above 0 and up to 600 s.",
        nullptr, nullptr,
        [this, phraseOf, chosenInstrument, rate, channels] (const EffectValues& v)
        {
            const auto phrase = phraseOf (v, Instrument::longestSeconds);

            if (! phrase.has_value())
                return;

            const auto d = chosenInstrument (v);
            instrumentNotes = effectTexts["notes"];
            instrumentPlay = v.at ("play") > 0.5 ? 1 : 0;
            instrumentVelocity = v.at ("velocity");
            instrumentHold = v.at ("hold");
            instrumentSeconds = v.at ("length");
            instrumentJob = std::make_unique<InstrumentRenderJob> (*this, d, benchStateFor (d), *phrase, rate, channels);
            instrumentJob->launchThread();
        },
        [this, phraseOf, chosenInstrument, rate, channels] (const EffectValues& v) -> std::optional<EffectPreview::Request>
        {
            const auto phrase = phraseOf (v, EffectPreview::longestSeconds);

            if (! phrase.has_value())
                return std::nullopt;

            const auto d = chosenInstrument (v);
            const auto state = benchStateFor (d);
            auto& formats = engine.pluginFormatManager;

            // The state in the preview's key (FNV-1a), so a change in the instrument's window renders anew.
            torq::uint64 hash = 14695981039346656037ull;

            for (size_t i = 0; i < state.getSize(); ++i)
                hash = (hash ^ (torq::uint64) ((const torq::uint8*) state.getData())[i]) * 1099511628211ull;

            return generatedPreview ("instrument " + d.createIdentifierString() + " state=" + torq::String::toHexString ((torq::int64) hash) + "/" + torq::String ((torq::int64) state.getSize()), v,
                                     [&formats, d, state, p = *phrase, rate, channels]
                                     {
                                         torq::AudioBuffer<float> out;
                                         Instrument::render (formats, d, state, p, rate, channels, out);
                                         return out;
                                     });
        },
        "Insert", "Instrument Window...",
        [this, chosenInstrument] (const EffectValues& v)
        {
            loadBench (chosenInstrument (v), [this] (const torq::String& error)
            {
                if (error.isNotEmpty())
                    showError ("Generate from Instrument", error);
                else if (benchInstrument != nullptr)
                    showEditor (*benchInstrument);
            });
        });

    benchChanged = [dialog]
    {
        if (dialog != nullptr)
            dialog->nudge();
    };

    // The instrument's window opens with the dialog, and again when another instrument is chosen,
    // so its sound can be shaped before anything is inserted.
    if (dialog != nullptr)
    {
        const auto openWindow = [this, chosenInstrument] (const EffectValues& v)
        {
            const auto d = chosenInstrument (v);

            if (d.createIdentifierString() == benchDescription.createIdentifierString() && benchInstrument != nullptr)
                return;

            loadBench (d, [this] (const torq::String& error)
            {
                if (error.isEmpty() && benchInstrument != nullptr)
                    showEditor (*benchInstrument);
            });
        };

        auto previous = std::move (dialog->onChange);
        dialog->onChange = [previous, openWindow] (const EffectValues& v)
        {
            if (previous != nullptr)
                previous (v);

            openWindow (v);
        };
        openWindow (dialog->getValues());
    }
}

void MainComponent::showNoteClipDialog (torq::uint32 trackId, torq::uint32 clipId)
{
    const auto state = engine.session.getState();
    const auto* track = state->findTrack (trackId);

    if (track == nullptr)
        return;

    const auto rate = engine.session.getSampleRate();
    const auto where = clipId != 0 ? state->findNoteClip (clipId) : std::nullopt;
    const auto* existing = where.has_value() ? &state->tracks[(size_t) where->first].noteClips[(size_t) where->second] : nullptr;

    if (clipId != 0 && existing == nullptr)
        return;

    // The dialog starts from the clip's notes as it can show them (pitches in order, one hold and
    // velocity, the first note's), or from what it was last given.
    auto notes = instrumentNotes;
    auto play = instrumentPlay;
    auto velocity = instrumentVelocity, hold = instrumentHold, seconds = instrumentSeconds;
    auto repeats = 1.0;

    if (existing != nullptr && ! existing->notes.empty())
    {
        torq::StringArray pitches;

        for (auto& n : existing->notes)
            pitches.add (Instrument::pitchName (n.pitch));

        notes = pitches.joinIntoString (", ");
        const auto& first = existing->notes.front();
        play = std::all_of (existing->notes.begin(), existing->notes.end(), [&first] (const ClipNote& n) { return n.start == first.start; }) ? 0 : 1;
        velocity = std::round (first.velocity * 127.0f);
        hold = (double) first.length / rate;
        const auto period = existing->loopLength > 0 ? existing->loopLength : existing->length;
        seconds = (double) period / rate;
        repeats = existing->loopLength > 0 ? std::round ((double) existing->length / (double) existing->loopLength) : 1.0;
    }

    const auto clipOf = [this, rate] (const EffectValues& v) -> std::optional<NoteClip>
    {
        const auto pitches = Instrument::parsePitches (effectTexts["notes"]);
        const auto holdSeconds = v.at ("hold"), patternSeconds = v.at ("length");

        if (! pitches.has_value() || holdSeconds <= 0.0 || patternSeconds <= 0.0)
            return std::nullopt;

        const auto phrase = v.at ("play") > 0.5 ? Instrument::inTurn (*pitches, holdSeconds, patternSeconds, (float) (v.at ("velocity") / 127.0))
                                                : Instrument::together (*pitches, holdSeconds, patternSeconds, (float) (v.at ("velocity") / 127.0));
        NoteClip clip;
        const auto period = torq::jmax ((torq::int64) 1, (torq::int64) std::llround (patternSeconds * rate));
        const auto times = (torq::int64) torq::jlimit (1.0, 1000.0, std::round (v.at ("repeats")));
        clip.length = period * times;
        clip.loopLength = times > 1 ? period : 0;

        for (auto& n : phrase.notes)
            clip.notes.push_back ({ n.pitch, (torq::int64) std::llround (n.start * rate), torq::jmax ((torq::int64) 1, (torq::int64) std::llround (n.hold * rate)), n.velocity });

        torq::StringArray names;

        for (auto p : *pitches)
            names.add (Instrument::pitchName (p));

        clip.name = names.joinIntoString (", ");

        if (clip.name.length() > 40)
            clip.name = clip.name.substring (0, 37).trimEnd() + "...";

        return clip;
    };

    showEffectDialog (
        existing != nullptr ? "Edit Notes" : "Add Notes",
        "Notes for the track's instrument (its Inst button, or Instrument in its menu), as a clip on the track"
        + torq::String (existing != nullptr ? "." : " at the cursor.")
        + " Notes by name (C4, F#3, Bb2: C4 is middle C) or MIDI number (60), separated by commas, played together or one after "
          "another, each held for the hold time, within the pattern's length; the pattern plays once, or repeats that many times. "
          "The clip plays nothing until the track has an instrument, and its notes move with it.",
        { EffectField::textField ("notes", "Notes", notes, "ABCDEFGabcdefg#0123456789-,", 200),
          { "play", "Play", (double) play, 0, { "Together", "One after another" } },
          { "velocity", "Velocity (1 to 127)", velocity, 0, {}, 1, 127, 1 },
          { "hold", "Hold each note (s)", hold, 3, {}, 0.001, 600, 0.1 },
          { "length", "Pattern length (s)", seconds, 3, {}, 0.001, 600, 0.1 },
          { "repeats", "Repeats", repeats, 0, {}, 1, 1000, 1 } },
        "torqwave:note-clip", PreviewOwner::none,
        [clipOf] (const EffectValues& v) { return clipOf (v).has_value(); },
        "The notes must be names (C4, F#3, Bb2) or MIDI numbers (0 to 127) separated by commas, the hold and the pattern length above 0.",
        nullptr, nullptr,
        [this, clipOf, trackId, clipId] (const EffectValues& v)
        {
            auto clip = clipOf (v);

            if (! clip.has_value())
                return;

            instrumentNotes = effectTexts["notes"];
            instrumentPlay = v.at ("play") > 0.5 ? 1 : 0;
            instrumentVelocity = v.at ("velocity");
            instrumentHold = v.at ("hold");
            instrumentSeconds = v.at ("length");

            auto next = *engine.session.getState();

            if (clipId != 0)
            {
                if (SessionEdits::replaceNoteClip (next, clipId, *clip))
                    engine.session.apply (std::move (next), "Edit Notes");

                return;
            }

            clip->position = multitrack.getCursor();

            if (const auto id = SessionEdits::addNoteClip (next, trackId, std::move (*clip)); id != 0)
            {
                engine.session.apply (std::move (next), "Add Notes");
                multitrack.selectNoteClip (id);
            }
        },
        nullptr, existing != nullptr ? "Change" : "Add");
}

void MainComponent::showGenerateTones()
{
    auto* settings = appProperties.getUserSettings();

    showEffectDialog ("Generate DTMF Tones",
                      "Puts a pair of tones for each digit in at the cursor, or the start of the selection, the same on every "
                      "channel, moving what follows on. DTMF (touch-tone) has 0-9, * and #, and A-D; MF (R1, between "
                      "exchanges) has 0-9, K for KP and S for ST. A comma is a pause as long as a tone. The level is the "
                      "pair's peak, each tone at half of it; each pair rises and falls over 2 ms.",
                      { { "kind", "Signalling", settings->getIntValue ("tonesKind", 0) == 1 ? 1.0 : 0.0, 0, { "DTMF", "MF (R1)" } },
                        EffectField::textField ("characters", "Digits", settings->getValue ("tonesCharacters", "5551234"),
                                                "0123456789*#ABCDabcdKSks,", Generator::ToneSequence::maxCharacters),
                        { "tone", "Each tone (ms)", settings->getDoubleValue ("tonesToneMs", 100.0), 0, {}, 20.0, 2000.0, 10.0 },
                        { "gap", "Between (ms)", settings->getDoubleValue ("tonesGapMs", 100.0), 0, {}, 0.0, 2000.0, 10.0 },
                        { "level", "Level (dBFS peak)", settings->getDoubleValue ("tonesLevel", -6.0), 1, {}, -96.0, 0.0, 0.5 } },
                      "torqwave:dtmf-tones", PreviewOwner::rendered, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, settings] (const EffectValues& v)
                      {
                          if (! engine.document.hasAudio())
                              return;

                          const auto rate = engine.document.getSampleRate();
                          Generator::ToneSequence t;
                          t.kind = v.at ("kind") > 0.5 ? Generator::Signalling::mf : Generator::Signalling::dtmf;
                          t.characters = effectTexts["characters"].removeCharacters (" ");
                          t.toneMs = v.at ("tone");
                          t.gapMs = v.at ("gap");
                          t.levelDb = v.at ("level");

                          if (! Generator::isValid (t, rate))
                          {
                              showError ("Generate DTMF Tones", torq::String (t.kind == Generator::Signalling::dtmf ? "DTMF takes 0-9, *, # and A-D" : "MF takes 0-9, K and S")
                                                                    + " (and commas for pauses), at least one digit.");
                              return;
                          }

                          settings->setValue ("tonesKind", t.kind == Generator::Signalling::mf ? 1 : 0);
                          settings->setValue ("tonesCharacters", t.characters);
                          settings->setValue ("tonesToneMs", t.toneMs);
                          settings->setValue ("tonesGapMs", t.gapMs);
                          settings->setValue ("tonesLevel", t.levelDb);
                          insertGenerated (Generator::toneSequence (t, engine.document.getSnapshot()->getNumChannels(), rate), "Generate DTMF Tones");
                      },
                      [this] (const EffectValues& v) -> std::optional<EffectPreview::Request>
                      {
                          if (! engine.document.hasAudio())
                              return std::nullopt;

                          const auto rate = engine.document.getSampleRate();
                          const auto channels = engine.document.getSnapshot()->getNumChannels();
                          Generator::ToneSequence t;
                          t.kind = v.at ("kind") > 0.5 ? Generator::Signalling::mf : Generator::Signalling::dtmf;
                          t.characters = effectTexts["characters"].removeCharacters (" ");
                          t.toneMs = v.at ("tone");
                          t.gapMs = v.at ("gap");
                          t.levelDb = v.at ("level");

                          if (! Generator::isValid (t, rate))
                              return std::nullopt;

                          return generatedPreview ("dtmf", v, [t, channels, rate] { return Generator::toneSequence (t, channels, rate); });
                      },
                      "Generate");
}

void MainComponent::showGenerateNoise()
{
    const auto rate = engine.document.getSampleRate();
    const auto channels = engine.document.getSnapshot()->getNumChannels();
    const auto toNoise = [] (const EffectValues& v)
    {
        Generator::Noise n;
        n.colour = (Generator::Colour) torq::jlimit (0, 2, (int) v.at ("colour"));
        n.levelDb = v.at ("level");
        n.fadeMs = v.at ("fade");
        return n;
    };

    // One seed for the dialog, so what is put in starts as the preview did.
    const auto seed = torq::Random::getSystemRandom().nextInt64();

    showEffectDialog ("Generate Noise", "Puts noise in at the cursor, or the start of the selection, moving what follows on; each channel "
                                        "gets its own. White is even across frequencies, pink falls 3 dB an octave (as much in every "
                                        "octave) and brown 6 dB. The level is the RMS: white up to -6 dBFS, pink and brown up to -20, "
                                        "so the peaks stay below full scale. The ends fade over the time given. Length up to ten minutes.",
                      { { "colour", "Colour", (double) noiseColour, 0, { "White", "Pink", "Brown" } },
                        { "level", "Level (dBFS RMS)", noiseLevelDb, 1, {}, -96, -6, 0.5 }, { "length", "Length (s)", noiseSeconds, 3, {}, 0.001, 600, 0.1 },
                        { "fade", "Fade ends (ms)", noiseFadeMs, 1, {}, 0, 1000, 1 } },
                      "torqwave:generate-noise", PreviewOwner::rendered,
                      [toNoise] (const EffectValues& v) { return Generator::isValid (toNoise (v)) && v.at ("length") > 0.0 && v.at ("length") <= 600.0; },
                      "The level must be from -96 dBFS to -6 for white noise or -20 for pink and brown, the length above 0 and up to "
                      "600 s, and the fade from 0 to 1000 ms.",
                      nullptr, nullptr,
                      [this, toNoise, rate, channels, seed] (const EffectValues& v)
                      {
                          auto n = toNoise (v);
                          n.seed = seed;
                          noiseColour = (int) n.colour;
                          noiseLevelDb = n.levelDb;
                          noiseSeconds = v.at ("length");
                          noiseFadeMs = n.fadeMs;
                          insertGenerated (Generator::noise (n, channels, (int) std::round (noiseSeconds * rate), rate), "Generate Noise");
                      },
                      [this, toNoise, rate, channels, seed] (const EffectValues& v)
                      {
                          auto n = toNoise (v);
                          n.seed = seed;
                          const auto frames = (int) std::round (v.at ("length") * rate);
                          return generatedPreview ("noise", v, [n, channels, frames, rate] { return Generator::noise (n, channels, frames, rate); });
                      });
}

void MainComponent::insertSilence (torq::int64 frames)
{
    auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    const auto sel = waveform.getSelection();
    const auto at = sel.isEmpty() ? waveform.getCursor() : sel.getStart();
    applyEdit (AudioEdits::insertSilence (*doc.getSnapshot(), at, frames), "Insert Silence", { at, at + frames },
               MarkerEdits::afterReplace (doc.getMarkers(), at, at, frames));
}

void MainComponent::trimSilence (float thresholdDb)
{
    auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    silenceThresholdDb = thresholdDb;
    const auto snapshot = doc.getSnapshot();
    const auto audible = AudioEdits::audibleRange (*snapshot, torq::Decibels::decibelsToGain (thresholdDb, -200.0f));
    const auto level = torq::String (thresholdDb, 1) + " dB";

    if (! audible)
        showError ("Trim Silence", "The whole file is at or below " + level + ", so nothing was trimmed.");
    else if (audible->getLength() == snapshot->getNumFrames())
        showError ("Trim Silence", "Neither end is at or below " + level + ", so nothing was trimmed.");
    else
        applyEdit (AudioEdits::crop (*snapshot, audible->getStart(), audible->getEnd()), "Trim Silence", {},
                   MarkerEdits::afterCrop (doc.getMarkers(), audible->getStart(), audible->getEnd()));
}

void MainComponent::askForSilence (const torq::String& title, std::function<void (torq::int64)> found,
                                   std::function<std::optional<EffectPreview::Request> (float, torq::int64)> rendered)
{
    const auto framesOf = [this] (const EffectValues& v)
    {
        return (torq::int64) std::llround (v.at ("length") * engine.document.getSampleRate());
    };

    showEffectDialog (title, "Silence is every channel at or below the level for at least the time.",
                      { { "level", "Level (dB)", (double) silenceThresholdDb, 1, {}, -120.0, 0.0, 1.0 },
                        { "length", "At least (s)", silenceMinSeconds, 3, {}, 0.001, 600.0, 0.05 } },
                      "torqwave:silence", PreviewOwner::none,
                      [framesOf] (const EffectValues& v) { return framesOf (v) > 0; }, "The time must be at least one frame.", nullptr, nullptr,
                      [this, found, framesOf] (const EffectValues& v)
                      {
                          silenceThresholdDb = (float) v.at ("level");
                          silenceMinSeconds = v.at ("length");
                          found (framesOf (v));
                      },
                      rendered == nullptr ? std::function<std::optional<EffectPreview::Request> (const EffectValues&)>()
                                          : [rendered, framesOf] (const EffectValues& v) { return rendered ((float) v.at ("level"), framesOf (v)); },
                      title == "Noise Gate" ? "Apply" : "Find");
}

void MainComponent::fitRegionsToSound()
{
    if (multitrackMode)
    {
        auto next = *engine.session.getState();

        if (SessionEdits::fitRegionsToClips (next) > 0)
            engine.session.apply (std::move (next), "Fit Regions to Clips");
        else
            showError ("Fit Regions to Clips", "Every region already starts and ends with its clips, or holds none.");

        return;
    }

    auto& doc = engine.document;
    auto markers = doc.getMarkers();

    if (AudioEdits::fitRegionsToSound (*doc.getSnapshot(), markers, torq::Decibels::decibelsToGain (silenceThresholdDb, -200.0f)) > 0)
        doc.setMarkers (std::move (markers), "Fit Regions to Sound");
    else
        showError ("Fit Regions to Sound", "Every region already starts and ends with sound above " + torq::String (silenceThresholdDb, 1)
                                               + " dB, or holds none.");
}

void MainComponent::repairSelection()
{
    const auto sel = waveform.getSelection();

    if (auto next = AudioEdits::repair (*engine.document.getSnapshot(), sel.getStart(), sel.getEnd()))
        applyEdit (std::move (next), "Repair Selection", sel);
    else
        showError ("Repair Selection", "Select from 1 to " + torq::String (AudioEdits::maxRepairFrames)
                                         + " frames with at least two frames of audio on each side.");
}

void MainComponent::noiseGate (torq::int64 minFrames)
{
    auto& doc = engine.document;
    const auto r = selectionOrAll();

    if (r.isEmpty())
        return;

    const auto fade = torq::roundToInt (doc.getSampleRate() * gateFadeSeconds);

    if (auto next = AudioEdits::gateQuiet (*doc.getSnapshot(), r.getStart(), r.getEnd(), torq::Decibels::decibelsToGain (silenceThresholdDb, -200.0f),
                                           minFrames, fade))
        applyEdit (std::move (next), "Noise Gate", waveform.getSelection());
    else
        showError ("Noise Gate", "Nothing there stays at or below " + torq::String (silenceThresholdDb, 1) + " dB for that long.");
}

void MainComponent::shortenPauses (torq::int64 keepFrames)
{
    auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    // Pauses longer than the time are found, then each cut down to it, last first so earlier
    // frames keep their places while the later cuts are made.
    auto snapshot = doc.getSnapshot();
    const auto cuts = AudioEdits::pauseCuts (AudioEdits::pauses (*snapshot, torq::Decibels::decibelsToGain (silenceThresholdDb, -200.0f),
                                                                 keepFrames + 1, std::numeric_limits<size_t>::max()),
                                             keepFrames);

    if (cuts.empty())
    {
        showError ("Shorten Pauses", "No pause between sounds stays at or below " + torq::String (silenceThresholdDb, 1) + " dB for longer than that.");
        return;
    }

    auto markers = doc.getMarkers();

    for (auto cut = cuts.rbegin(); cut != cuts.rend(); ++cut)
    {
        snapshot = AudioEdits::remove (*snapshot, cut->getStart(), cut->getEnd());
        markers = MarkerEdits::afterReplace (markers, cut->getStart(), cut->getEnd(), 0);
    }

    applyEdit (std::move (snapshot), "Shorten Pauses", {}, std::move (markers));
}

void MainComponent::addMarkersAtSilences (torq::int64 minFrames)
{
    auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    addMarkersAt (AudioEdits::quietMiddles (*doc.getSnapshot(), torq::Decibels::decibelsToGain (silenceThresholdDb, -200.0f), minFrames,
                                            (size_t) MarkerEdits::maxIntervalMarkers),
                  "Add Markers at Silences", "No pause between sounds stays at or below " + torq::String (silenceThresholdDb, 1) + " dB for that long.");
}

void MainComponent::addRegionsOverSounds (torq::int64 minFrames)
{
    auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    const auto sounds = AudioEdits::soundsBetween (*doc.getSnapshot(), torq::Decibels::decibelsToGain (silenceThresholdDb, -200.0f), minFrames,
                                                   (size_t) MarkerEdits::maxIntervalMarkers);
    auto markers = doc.getMarkers();
    auto added = 0;

    for (auto sound : sounds)
    {
        if (std::any_of (markers.begin(), markers.end(), [sound] (const Marker& m) { return m.start == sound.getStart() && m.getEnd() == sound.getEnd(); }))
            continue;

        markers.push_back ({ sound.getStart(), sound.getLength(), MarkerEdits::nextName (markers, true) });
        ++added;
    }

    if (added == 0)
    {
        showError ("Add Regions over Sounds", sounds.empty() ? "The whole file is at or below " + torq::String (silenceThresholdDb, 1) + " dB."
                                                             : torq::String ("Every sound already has a region."));
        return;
    }

    MarkerEdits::sort (markers);
    doc.setMarkers (std::move (markers), "Add " + torq::String (added) + (added == 1 ? " Region" : " Regions"));
}

void MainComponent::addMarkersAtClipping()
{
    auto& doc = engine.document;

    if (doc.hasAudio())
        addMarkersAt (AudioEdits::clippingStarts (*doc.getSnapshot(), clipLevel, clipRun, (size_t) MarkerEdits::maxIntervalMarkers),
                      "Add Markers at Clipping", "No run of " + torq::String (clipRun) + " or more samples at full scale, or each already has a marker.");
}

void MainComponent::addMarkersAt (const std::vector<torq::int64>& frames, const torq::String& title, const torq::String& noneFound)
{
    auto& doc = engine.document;
    auto markers = doc.getMarkers();
    auto added = 0;

    for (auto frame : frames)
    {
        if (std::any_of (markers.begin(), markers.end(), [frame] (const Marker& m) { return ! m.isRegion() && m.start == frame; }))
            continue;

        markers.push_back ({ frame, 0, MarkerEdits::nextName (markers, false) });
        ++added;
    }

    if (added == 0)
    {
        showError (title, noneFound);
        return;
    }

    MarkerEdits::sort (markers);
    doc.setMarkers (std::move (markers), "Add " + torq::String (added) + (added == 1 ? " Marker" : " Markers"));
}

void MainComponent::findNextSilence (torq::int64 minFrames)
{
    auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    const auto sel = waveform.getSelection();
    const auto from = sel.isEmpty() ? waveform.getCursor() : sel.getEnd();
    const auto level = torq::Decibels::decibelsToGain (silenceThresholdDb, -200.0f);

    if (const auto run = AudioEdits::nextQuiet (*doc.getSnapshot(), from, level, minFrames))
    {
        waveform.setSelection (*run);
        waveform.showFrame (run->getStart());
    }
    else
    {
        showError ("Find Next Silence", "Nothing after the cursor stays at or below " + torq::String (silenceThresholdDb, 1) + " dB for that long.");
    }
}

void MainComponent::selectNextSound()
{
    auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    // From the end of the selection, so choosing it again moves on to the sound after.
    const auto sel = waveform.getSelection();
    const auto from = sel.isEmpty() ? waveform.getCursor() : sel.getEnd();
    const auto minFrames = torq::jmax ((torq::int64) 1, (torq::int64) std::llround (silenceMinSeconds * doc.getSampleRate()));

    if (const auto sound = AudioEdits::nextSound (*doc.getSnapshot(), from, torq::Decibels::decibelsToGain (silenceThresholdDb, -200.0f), minFrames))
    {
        waveform.setSelection (*sound);
        waveform.showFrame (sound->getStart());
    }
    else
    {
        showError ("Select Next Sound", "No sound follows a silence (at or below " + torq::String (silenceThresholdDb, 1) + " dB for "
                                          + torq::String (silenceMinSeconds, 2) + " s) after the cursor.");
    }
}

void MainComponent::selectPreviousSound()
{
    auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    // Up to the start of the selection, so choosing it again moves back to the sound before.
    const auto sel = waveform.getSelection();
    const auto to = sel.isEmpty() ? waveform.getCursor() : sel.getStart();
    const auto minFrames = torq::jmax ((torq::int64) 1, (torq::int64) std::llround (silenceMinSeconds * doc.getSampleRate()));

    if (const auto sound = AudioEdits::previousSound (*doc.getSnapshot(), to, torq::Decibels::decibelsToGain (silenceThresholdDb, -200.0f), minFrames))
    {
        waveform.setSelection (*sound);
        waveform.showFrame (sound->getStart());
    }
    else
    {
        showError ("Select Previous Sound", "No sound ends at a silence (at or below " + torq::String (silenceThresholdDb, 1) + " dB for "
                                              + torq::String (silenceMinSeconds, 2) + " s) before the cursor.");
    }
}

void MainComponent::findNextClipping()
{
    auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    // From just past the current selection, so choosing it again moves on to the next run.
    const auto sel = waveform.getSelection();
    const auto from = sel.isEmpty() ? waveform.getCursor() : sel.getEnd();

    if (const auto run = AudioEdits::nextClipping (*doc.getSnapshot(), from, clipLevel, clipRun))
    {
        waveform.setSelection (*run);
        waveform.showFrame (run->getStart());
    }
    else
    {
        showError ("Find Next Clipping", "No run of " + torq::String (clipRun) + " or more samples at full scale after the cursor.");
    }
}

void MainComponent::selectAudibleSpan()
{
    auto& doc = engine.document;

    if (! doc.hasAudio())
        return;

    // Inside the selection when there is one, so choosing it again keeps the same span.
    const auto r = selectionOrAll();

    if (const auto audible = AudioEdits::audibleRange (*doc.getSnapshot(), r.getStart(), r.getEnd(), torq::Decibels::decibelsToGain (silenceThresholdDb, -200.0f)))
        waveform.setSelection (*audible);
    else
        showError ("Select Audible Span", (waveform.getSelection().isEmpty() ? "The whole file" : "The whole selection")
                                            + torq::String (" is at or below ") + torq::String (silenceThresholdDb, 1) + " dB.");
}

void MainComponent::showSetSelection()
{
    const auto rate = engine.document.getSampleRate();
    const auto sel = waveform.getSelection();
    auto* box = new torq::AlertWindow ("Set Selection", "Seconds (83.5) or minutes and seconds (1:23.5).",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("start", formatTime (sel.isEmpty() ? waveform.getCursor() : sel.getStart(), rate), "Start");
    box->addTextEditor ("length", formatTime (sel.getLength(), rate), "Length");
    box->addButton ("Select", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, rate] (int result)
    {
        if (result != 1)
            return;

        if (const auto range = TimeEntry::parseRange (box->getTextEditorContents ("start"), box->getTextEditorContents ("length"),
                                                      rate, engine.document.getNumFrames()))
        {
            waveform.setSelection (*range);
            waveform.showFrame (range->getStart());
        }
        else
        {
            showError ("Set Selection", "That start and length don't name part of the file: the start must be before its end and the length more than 0.");
        }
    }), true);
}

void MainComponent::showBalance()
{
    showEffectDialog ("Balance", "From -100 (all left) to 100 (all right). The side moved away from is lowered.",
                      { { "pan", "Balance", 0.0, 0, {}, -100.0, 100.0, 1.0 } },
                      "torqwave:balance", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this] (const EffectValues& v) { runStep ({ "balance", v, nullptr }); },
                      [this] (const EffectValues& v) { return previewOf ({ "balance", v, nullptr }); });
}

void MainComponent::showStereoWidth()
{
    // Two channels the same over the range have no difference to scale: say so rather than do nothing.
    const auto alike = [this]
    {
        const auto r = selectionOrAll();
        const auto snapshot = engine.document.getSnapshot();
        torq::AudioBuffer<float> block (2, 65536);

        for (auto at = r.getStart(); at < r.getEnd(); at += block.getNumSamples())
        {
            const auto n = (int) torq::jmin ((torq::int64) block.getNumSamples(), r.getEnd() - at);
            snapshot->read (block, 0, at, n);

            if (std::memcmp (block.getReadPointer (0), block.getReadPointer (1), (size_t) n * sizeof (float)) != 0)
                return false;
        }

        return true;
    }();

    showEffectDialog ("Stereo Width", torq::String ("0 % makes it mono, 100 % leaves it as it is, and up to 200 % widens it, "
                                                    "by scaling the difference between the channels.")
                                          + (alike ? " The two channels here are the same, so there is no difference to scale: nothing would change." : ""),
                      { { "width", "Width (%)", (double) stereoWidthPercent, 0, {}, 0.0, 200.0, 1.0 } },
                      "torqwave:stereo-width", PreviewOwner::none, [alike] (const EffectValues&) { return ! alike; },
                      "The two channels are the same here (a mono sound in a stereo file), so there is no stereo width to change.", nullptr, nullptr,
                      [this] (const EffectValues& v)
                      {
                          stereoWidthPercent = torq::roundToInt (v.at ("width"));
                          runStep ({ "stereoWidth", v, nullptr });
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "stereoWidth", v, nullptr }); });
}

void MainComponent::showPanRamp()
{
    // The ramp spans the whole selection, so the preview processes all of it.
    showEffectDialog ("Pan Ramp", "The balance moves evenly from the first position at the start of the selection to the second "
                                  "at its end, each from -100 (all left) to 100 (all right). The side moved away from is lowered.",
                      { { "from", "Start", -100.0, 0, {}, -100.0, 100.0, 1.0 }, { "to", "End", 100.0, 0, {}, -100.0, 100.0, 1.0 } },
                      "torqwave:pan-ramp", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this] (const EffectValues& v)
                      {
                          const auto sel = waveform.getSelection();

                          if (! sel.isEmpty())
                              if (auto next = AudioEdits::balanceRamp (*engine.document.getSnapshot(), sel.getStart(), sel.getEnd(),
                                                                       (float) v.at ("from") / 100.0f, (float) v.at ("to") / 100.0f))
                                  applyEdit (std::move (next), "Pan Ramp", sel);
                      },
                      [] (const EffectValues& v)
                      {
                          const auto from = (float) v.at ("from") / 100.0f, to = (float) v.at ("to") / 100.0f;
                          return std::optional<EffectPreview::Request> ({ "panRamp " + torq::String (from, 3) + " " + torq::String (to, 3),
                              [from, to] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double, const std::function<bool (float)>&)
                              {
                                  return EffectPreview::Rendered { AudioEdits::balanceRamp (*audio, start, end, from, to), start, end, {} };
                              }, true });
                      });
}

void MainComponent::showRepeatSelection()
{
    auto* box = new torq::AlertWindow ("Repeat Selection", "How many copies to put after the selection (1 to " + torq::String (maxRepeats) + ").",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("times", "1", "Copies");
    box->getTextEditor ("times")->setInputRestrictions (3, "0123456789");
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        if (result != 1)
            return;

        const auto times = torq::jlimit (1, maxRepeats, box->getTextEditorContents ("times").getIntValue());
        const auto sel = waveform.getSelection();
        auto& doc = engine.document;

        if (auto next = AudioEdits::repeatRange (*doc.getSnapshot(), sel.getStart(), sel.getEnd(), times))
            applyEdit (std::move (next), "Repeat Selection", { sel.getEnd(), sel.getEnd() + sel.getLength() * times },
                       MarkerEdits::afterReplace (doc.getMarkers(), sel.getEnd(), sel.getEnd(), sel.getLength() * times));
    }), true);
}

void MainComponent::showCrossfadeLoop()
{
    const auto rate = engine.document.getSampleRate();
    const auto framesOf = [rate] (const EffectValues& v) { return (torq::int64) std::llround (v.at ("ms") / 1000.0 * rate); };
    const auto invalid = torq::String ("The crossfade must be longer than 0, at most half the selection, and no longer than the audio before it.");

    // The preview loops the selection as it would be, seam and all.
    showEffectDialog ("Crossfade Loop", "The end of the selection fades into the audio just before it, over this many "
                                        "milliseconds, so the selection loops seamlessly. It needs that much audio before the selection.",
                      { { "ms", "Crossfade (ms)", 50.0, 1, {}, 0.1, 10000.0, 5.0 } },
                      "torqwave:crossfade-loop", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, framesOf, invalid] (const EffectValues& v)
                      {
                          const auto sel = waveform.getSelection();

                          if (auto next = AudioEdits::crossfadeLoop (*engine.document.getSnapshot(), sel.getStart(), sel.getEnd(), framesOf (v)))
                              applyEdit (std::move (next), "Crossfade Loop", sel);
                          else
                              showError ("Crossfade Loop", invalid);
                      },
                      [framesOf, invalid] (const EffectValues& v)
                      {
                          const auto fade = framesOf (v);
                          return std::optional<EffectPreview::Request> ({ "crossfadeLoop " + torq::String (fade),
                              [fade, invalid] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double, const std::function<bool (float)>&)
                              {
                                  auto next = AudioEdits::crossfadeLoop (*audio, start, end, fade);
                                  return EffectPreview::Rendered { next, start, end, next == nullptr ? invalid : torq::String() };
                              }, true });
                      },
                      "Crossfade");
}

void MainComponent::showMoveMarkers()
{
    auto* box = new torq::AlertWindow ("Move Markers in Selection", "Move the markers and regions that start inside the selection by this time: "
                                       "seconds (0.5) or minutes and seconds (1:30), with a minus sign to move them earlier.",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("offset", "0.1", "Move by");
    box->addButton ("Move", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        if (result != 1)
            return;

        const auto title = torq::String ("Move Markers in Selection");
        const auto rate = multitrackMode ? engine.session.getState()->sampleRate : engine.document.getSampleRate();
        const auto offset = TimeEntry::parseOffset (box->getTextEditorContents ("offset"), rate);

        if (! offset || *offset == 0)
        {
            showError (title, "Type a time other than 0, such as 0.5 or -0.5.");
            return;
        }

        const auto describe = [] (int moved) { return "Move " + torq::String (moved) + (moved == 1 ? " Marker" : " Markers"); };
        const auto refused = "That would move a marker or region past the start or the end.";

        if (multitrackMode)
        {
            auto next = *engine.session.getState();
            const auto total = std::numeric_limits<torq::int64>::max() / 2;

            if (const auto moved = MarkerEdits::moveStartingIn (next.markers, multitrack.getTimeSelection(), *offset, total); moved > 0)
                engine.session.apply (std::move (next), describe (moved));
            else
                showError (title, refused);
        }
        else
        {
            auto markers = engine.document.getMarkers();

            if (const auto moved = MarkerEdits::moveStartingIn (markers, waveform.getSelection(), *offset, engine.document.getNumFrames()); moved > 0)
                engine.document.setMarkers (std::move (markers), describe (moved));
            else
                showError (title, refused);
        }
    }), true);
}

void MainComponent::showCropMargins()
{
    auto* box = new torq::AlertWindow ("Crop with Margins", "Keep the selection and this much audio either side of it (as far as the file goes). "
                                       "Seconds (0.5) or minutes and seconds (1:30).",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("margin", torq::String (cropMarginSeconds, 3), "Margin");
    box->addButton ("Crop", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        if (result != 1)
            return;

        auto& doc = engine.document;
        const auto rate = doc.getSampleRate();
        const auto margin = TimeEntry::parse (box->getTextEditorContents ("margin"), rate, nullptr);

        if (! margin || *margin < 0)
        {
            showError ("Crop with Margins", "Type a time of 0 or more.");
            return;
        }

        cropMarginSeconds = (double) *margin / rate;
        const auto sel = waveform.getSelection();
        const auto keep = AudioEdits::withMargins (sel, *margin, doc.getNumFrames());
        applyEdit (AudioEdits::crop (*doc.getSnapshot(), keep.getStart(), keep.getEnd()), "Crop with Margins", sel - keep.getStart(),
                   MarkerEdits::afterCrop (doc.getMarkers(), keep.getStart(), keep.getEnd()));
    }), true);
}

void MainComponent::showEcho()
{
    showEffectDialog ("Echo", "Each repeat comes this long after the one before at this share of its level. The repeats stop at "
                              "the end of the selection, so leave room after the sound.",
                      { { "delay", "Delay (ms)", (double) echoDelayMs, 0, {}, 1.0, 5000.0, 10.0 },
                        { "feedback", "Feedback (%)", (double) echoFeedbackPercent, 0, {}, 0.0, 95.0, 1.0 } },
                      "torqwave:echo", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this] (const EffectValues& v)
                      {
                          echoDelayMs = torq::roundToInt (v.at ("delay"));
                          echoFeedbackPercent = torq::roundToInt (v.at ("feedback"));
                          runStep ({ "echo", v, nullptr });
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "echo", v, nullptr }); });
}

void MainComponent::showRemoveHum()
{
    const auto rate = engine.document.getSampleRate();
    const auto toHum = [] (const EffectValues& v)
    {
        Restoration::Hum h;
        h.frequency = v.at ("mains") < 0.5 ? 50.0 : 60.0;
        h.harmonics = torq::roundToInt (v.at ("harmonics"));
        h.q = v.at ("q");
        return h;
    };

    showEffectDialog ("Remove Hum", "Takes out mains hum: a narrow notch at the mains frequency and at each of its harmonics up to the "
                                    "number given, each as wide in hertz as the first (the mains frequency divided by the narrowness: "
                                    "1.7 Hz at 50 Hz and 30). Harmonics 1 to 40, narrowness 5 (wide) to 200 (narrow).",
                      { { "mains", "Mains", humIs60 ? 1.0 : 0.0, 0, { "50 Hz", "60 Hz" } },
                        { "harmonics", "Harmonics", (double) humHarmonics, 0, {}, 1, 40, 1 }, { "q", "Narrowness (Q)", humQ, 0, {}, 5, 200, 1 } },
                      "torqwave:remove-hum", PreviewOwner::none,
                      [toHum, rate] (const EffectValues& v) { return Restoration::isValid (toHum (v), rate); },
                      "The harmonics must be from 1 to 40 and the narrowness from 5 to 200.",
                      nullptr, nullptr,
                      [this, toHum, rate] (const EffectValues& v)
                      {
                          const auto hum = toHum (v);
                          humIs60 = hum.frequency > 55.0;
                          humHarmonics = hum.harmonics;
                          humQ = hum.q;
                          const auto r = selectionOrAll();

                          if (auto next = Restoration::removeHum (*engine.document.getSnapshot(), r.getStart(), r.getEnd(), rate, hum))
                              applyEdit (std::move (next), "Remove Hum", waveform.getSelection());
                      },
                      [toHum] (const EffectValues& v)
                      {
                          const auto hum = toHum (v);
                          return std::optional<EffectPreview::Request> ({ "hum " + torq::String (hum.frequency) + " " + torq::String (hum.harmonics) + " " + torq::String (hum.q),
                              [hum] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>&)
                              {
                                  return EffectPreview::Rendered { Restoration::removeHum (*audio, start, end, sampleRate, hum), start, end, {} };
                              } });
                      });
}

void MainComponent::showDeclip()
{
    const auto rate = engine.document.getSampleRate();
    const auto toSettings = [] (const EffectValues& v)
    {
        Restoration::Declip d;
        d.threshold = v.at ("threshold") / 100.0;
        d.keepPeak = v.at ("keep") < 0.5;
        return d;
    };

    showEffectDialog ("Repair Clipping", "Finds clipped peaks, two or more samples in a row held level at or above the share of each "
                                         "channel's peak given, and rebuilds each as the curve that best fits the samples on either side. "
                                         "Rebuilt peaks rise above the clipped level; Keep the peak level lowers the selection so they "
                                         "reach it, and no higher. Clipping longer than 5 ms is left as it is.",
                      { { "threshold", "Clipped at or above (% of the peak)", declipThreshold * 100.0, 1, {}, 50, 100, 0.5 },
                        { "keep", "Keep the peak level", declipKeepPeak ? 0.0 : 1.0, 0, { "Yes", "No" } } },
                      "torqwave:declip", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { const auto d = toSettings (v); return d.threshold >= 0.5 && d.threshold <= 1.0; },
                      "The share of the peak must be from 50 to 100 %.",
                      nullptr, nullptr,
                      [this, toSettings, rate] (const EffectValues& v)
                      {
                          const auto d = toSettings (v);
                          declipThreshold = d.threshold;
                          declipKeepPeak = d.keepPeak;
                          const auto r = selectionOrAll();
                          auto result = Restoration::declip (*engine.document.getSnapshot(), r.getStart(), r.getEnd(), rate, d);
                          const auto tooLong = result.tooLong > 0 ? "\n\n" + torq::String (result.tooLong) + " clipped stretches longer than 5 ms were left as they were."
                                                                  : torq::String();

                          if (result.audio == nullptr)
                          {
                              showNote ("Repair Clipping", "No clipped peaks were found that could be rebuilt." + tooLong);
                              return;
                          }

                          applyEdit (std::move (result.audio), "Repair Clipping", waveform.getSelection());

                          if (tooLong.isNotEmpty())
                              showNote ("Repair Clipping", torq::String (result.repaired) + " clipped peaks were rebuilt." + tooLong);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          // Keeping the peak level lowers the whole selection by what its loudest rebuilt peak needs.
                          const auto d = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "declip " + torq::String (d.threshold, 9) + (d.keepPeak ? " keep" : ""),
                              [d] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>&)
                              {
                                  return EffectPreview::Rendered { Restoration::declip (*audio, start, end, sampleRate, d).audio, start, end, {} };
                              }, d.keepPeak });
                      });
}

void MainComponent::showEqBand()
{
    const auto nyquist = engine.document.getSampleRate() / 2.0;
    const auto toBand = [] (const EffectValues& v)
    {
        return Equalizer::Band { (Equalizer::BandType) torq::jlimit (0, 4, (int) v.at ("type")), v.at ("frequency"), v.at ("gain"), v.at ("q") };
    };

    showEffectDialog ("EQ Band", "A bell boosts or cuts around the frequency (a higher Q is narrower); a shelf boosts or cuts "
                                 "everything below or above it, half as much at the frequency; a high-pass or low-pass removes what is "
                                 "below or above it, 3 dB down at the frequency with a Q of 0.71. Gain -48 to +48 dB, Q 0.05 to 50.",
                      { { "type", "Type", (double) eqBandType, 0, { "Bell", "Low Shelf", "High Shelf", "High-Pass", "Low-Pass" } },
                        { "frequency", "Frequency (Hz)", eqBandHz, 1, {}, 20, torq::jmin (20000.0, nyquist - 1.0), 1 }, { "gain", "Gain (dB)", eqBandGainDb, 1, {}, -48, 48, 0.5 }, { "q", "Q", eqBandQ, 2, {}, 0.05, 50, 0.05 } },
                      "torqwave:eq-band", PreviewOwner::none,
                      [this, toBand] (const EffectValues& v) { return Equalizer::isValid (toBand (v), engine.document.getSampleRate()); },
                      "The frequency must be above 0 and below " + torq::String (nyquist, 0) + " Hz, the gain within 48 dB either way, and the Q from 0.05 to 50.",
                      nullptr, nullptr,
                      [this, toBand] (const EffectValues& v)
                      {
                          const auto band = toBand (v);
                          eqBandType = (int) band.type;
                          eqBandHz = band.frequency;
                          eqBandGainDb = band.gainDb;
                          eqBandQ = band.q;
                          runStep ({ "eqBand", v, nullptr });
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "eqBand", v, nullptr }); },
                      "Apply", {}, nullptr,
                      [rate = engine.document.getSampleRate(), toBand] (torq::Graphics& g, torq::Rectangle<float> well, const EffectValues& v, bool bypassed)
                      {
                          const auto band = toBand (v);
                          const auto plot = well.reduced (8.0f, 6.0f);
                          const auto midY = plot.getCentreY();
                          const float dashes[] { 3.0f, 3.0f };
                          g.setColour (Theme::dimText.withAlpha (0.40f));
                          g.drawDashedLine ({ plot.getX(), midY, plot.getRight(), midY }, dashes, 2, 1.0f);

                          const auto logMin = std::log (20.0), logMax = std::log (20000.0);
                          const auto xForHz = [&] (double hz)
                          {
                              const auto t = (std::log (torq::jlimit (20.0, 20000.0, hz)) - logMin) / (logMax - logMin);
                              return plot.getX() + (float) t * plot.getWidth();
                          };

                          const auto fx = xForHz (band.frequency);
                          g.setColour (Theme::warn.withAlpha (0.55f));
                          g.drawDashedLine ({ fx, plot.getY(), fx, plot.getBottom() }, dashes, 2, 1.0f);

                          torq::Path curve;
                          constexpr int pts = 96;
                          for (int i = 0; i <= pts; ++i)
                          {
                              const auto t = (double) i / (double) pts;
                              const auto hz = std::exp (logMin + t * (logMax - logMin));
                              const auto db = bypassed ? 0.0 : Equalizer::responseDb (band, rate, hz);
                              const auto normY = (float) torq::jlimit (-1.0, 1.0, db / 24.0);
                              const auto px = plot.getX() + (float) t * plot.getWidth();
                              const auto py = midY - normY * (plot.getHeight() * 0.46f);
                              if (i == 0) curve.startNewSubPath (px, py);
                              else        curve.lineTo (px, py);
                          }

                          const auto col = bypassed ? Theme::dimText : Theme::accent;
                          SoundControls::drawGlowingCurve (g, curve, col, plot, true);

                          const auto mono = torq::Font (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 10.0f, torq::Font::bold));
                          g.setFont (mono);
                          g.setColour (Theme::dimText);
                          g.drawText (bypassed ? "BYPASSED" : SoundControls::formatValue ((float) band.frequency, "Hz") + "  Q " + torq::String (band.q, 2),
                                      plot.toNearestInt(), torq::Justification::topLeft, false);
                          g.setColour (Theme::accentLight.withAlpha (bypassed ? 0.45f : 0.90f));
                          g.drawText ((band.gainDb > 0.0 ? "+" : "") + torq::String (band.gainDb, 1) + " dB",
                                      plot.toNearestInt(), torq::Justification::topRight, false);
                      });
}

void MainComponent::toggleParametricEq()
{
    // Deleted later, not inside its own close button's callback.
    if (eqWindow != nullptr)
    {
        if (previewOwner == PreviewOwner::parametricEq)
            stopPreview();

        eqWindow = nullptr;
        return;
    }

    const auto rate = engine.document.hasAudio() ? engine.document.getSampleRate() : 48000.0;
    eqWindow = std::make_unique<EqWindow> (eqSettings, eqLinearPhase, rate, [this] (const ParametricEq& eq) { applyParametricEq (eq.getActiveBands(), eq.isLinearPhase()); },
                                           [this] (const ParametricEq::Settings& s, bool linear) { eqSettings = s; eqLinearPhase = linear; },
                                           [this] (const ParametricEq* eq) { previewParametricEq (eq); },
                                           [this]
    {
        torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr)
                safe->toggleParametricEq();
        });
    });
    eqWindow->setReadOutput ([this] (torq::AudioBuffer<float>& b) { engine.copyRecentOutput (b); return engine.getOutputSampleRate(); });
    places->watch (*eqWindow, "Parametric EQ");

    if (previewsFromStart())   // opened while the file plays: heard from the start
        eqWindow->startPreviewing();
}

void MainComponent::previewParametricEq (const ParametricEq* eq)
{
    if (eq == nullptr)
    {
        if (previewOwner == PreviewOwner::parametricEq)
            stopPreview();

        return;
    }

    // The live EQ with the window's bands: a new one to start, else the one playing, set again.
    const auto settings = eq->getSettings();
    auto* live = dynamic_cast<BuiltInEffects::ParametricEqProcessor*> (previewEffectOf (PreviewOwner::parametricEq));
    std::unique_ptr<BuiltInEffects::ParametricEqProcessor> made;

    if (live == nullptr)
    {
        made = std::make_unique<BuiltInEffects::ParametricEqProcessor>();
        live = made.get();
    }

    for (int i = 0; i < BuiltInEffects::ParametricEqProcessor::numBands; ++i)
        live->setBand (i, settings[(size_t) i].on, settings[(size_t) i].band);

    live->linearPhaseParameter().setValueNotifyingHost (eq->isLinearPhase() ? 1.0f : 0.0f);

    if (made != nullptr)
    {
        startPreview (PreviewOwner::parametricEq, std::move (made), [this]
        {
            if (eqWindow != nullptr)
                eqWindow->previewEnded();
        });

        if (previewOwner != PreviewOwner::parametricEq && eqWindow != nullptr)
            eqWindow->previewEnded();   // nothing to preview (no file, or the session showing)
    }
}

void MainComponent::applyParametricEq (const std::vector<Equalizer::Band>& bands, bool linearPhase)
{
    auto& doc = engine.document;

    if (! doc.hasAudio() || multitrackMode)
        return;

    if (bands.empty())
    {
        showError ("Parametric EQ", "Every band is off or at 0 dB, so there is nothing to apply.");
        return;
    }

    for (auto& band : bands)
        if (! Equalizer::isValid (band, doc.getSampleRate()))
        {
            showError ("Parametric EQ", "A band at " + torq::String (band.frequency, 0) + " Hz is at or past half this file's sample rate. "
                                        "Close and reopen the window to fit the bands to this file.");
            return;
        }

    const auto r = selectionOrAll();

    auto next = linearPhase ? Equalizer::applyLinearPhase (*doc.getSnapshot(), r.getStart(), r.getEnd(), doc.getSampleRate(), bands)
                            : Equalizer::apply (*doc.getSnapshot(), r.getStart(), r.getEnd(), doc.getSampleRate(), bands);

    if (next != nullptr)
        applyEdit (std::move (next), linearPhase ? "Parametric EQ (Linear Phase)" : "Parametric EQ", waveform.getSelection());
}

void MainComponent::showCompressor()
{
    const auto& s = compressorSettings;
    const auto toSettings = [] (const EffectValues& v)
    {
        return Dynamics::Compressor { v.at ("threshold"), v.at ("ratio"), v.at ("knee"), v.at ("attack"), v.at ("release"), v.at ("makeup") };
    };

    showEffectDialog ("Compressor", "Above the threshold, each ratio dB in comes out as 1 dB, eased in over the knee's width. "
                                    "The gain falls with the attack time and recovers with the release time, the same on every channel. "
                                    "Threshold -80 to 0 dB, ratio 1 to 100, knee 0 to 24 dB, attack 0.01 to 1,000 ms, release 1 to 5,000 ms, makeup within 48 dB.",
                      { { "threshold", "Threshold (dB)", s.thresholdDb, 1, {}, -80, 0, 0.5 }, { "ratio", "Ratio (to 1)", s.ratio, 1, {}, 1, 100, 0.1 }, { "knee", "Knee (dB)", s.kneeDb, 1, {}, 0, 24, 0.5 },
                        { "attack", "Attack (ms)", s.attackMs, 2, {}, 0.01, 1000, 0.1 }, { "release", "Release (ms)", s.releaseMs, 0, {}, 1, 5000, 5 }, { "makeup", "Makeup gain (dB)", s.makeupDb, 1, {}, -48, 48, 0.5 } },
                      BuiltInEffects::compressorId, PreviewOwner::compressor,
                      [toSettings] (const EffectValues& v) { return Dynamics::isValid (toSettings (v)); },
                      "A setting is out of range: threshold -80 to 0 dB, ratio 1 to 100, knee 0 to 24 dB, attack 0.01 to 1,000 ms, release 1 to 5,000 ms, makeup within 48 dB.",
                      [] (const EffectValues&) { return std::make_unique<BuiltInEffects::CompressorProcessor>(); },
                      [toSettings] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          auto* live = dynamic_cast<BuiltInEffects::CompressorProcessor*> (&p);

                          if (live != nullptr)
                              live->setSettings (toSettings (v));

                          return live != nullptr;
                      },
                      [this, toSettings] (const EffectValues& v)
                      {
                          compressorSettings = toSettings (v);
                          runStep ({ "compressor", v, nullptr });
                      },
                      nullptr, "Apply", {}, nullptr,
                      [toSettings] (torq::Graphics& g, torq::Rectangle<float> well, const EffectValues& v, bool bypassed)
                      {
                          const auto c = toSettings (v);
                          const auto plot = well.reduced (8.0f, 6.0f);
                          const auto xForDb = [&] (double db) { return plot.getX() + (float) torq::jlimit (0.0, 1.0, (db + 80.0) / 80.0) * plot.getWidth(); };
                          const auto yForDb = [&] (double db) { return plot.getBottom() - (float) torq::jlimit (0.0, 1.0, (db + 80.0) / 80.0) * plot.getHeight(); };
                          const float dashes[] { 3.0f, 3.0f };

                          g.setColour (Theme::dimText.withAlpha (0.40f));
                          g.drawDashedLine ({ plot.getX(), plot.getBottom(), plot.getRight(), plot.getY() }, dashes, 2, 1.0f);

                          const auto tx = xForDb (c.thresholdDb);
                          g.setColour (Theme::warn.withAlpha (0.60f));
                          g.drawDashedLine ({ tx, plot.getY(), tx, plot.getBottom() }, dashes, 2, 1.0f);

                          torq::Path curve;
                          constexpr int pts = 80;
                          for (int i = 0; i <= pts; ++i)
                          {
                              const auto inDb = -80.0 + 80.0 * ((double) i / (double) pts);
                              const auto outDb = bypassed ? inDb : (inDb + Dynamics::staticGainDb (c, inDb) + c.makeupDb);
                              const auto px = xForDb (inDb), py = yForDb (outDb);
                              if (i == 0) curve.startNewSubPath (px, py);
                              else        curve.lineTo (px, py);
                          }

                          SoundControls::drawGlowingCurve (g, curve, bypassed ? Theme::dimText : Theme::accent, plot, true);

                          const auto mono = torq::Font (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 10.0f, torq::Font::bold));
                          g.setFont (mono);
                          g.setColour (Theme::dimText);
                          g.drawText (bypassed ? "BYPASSED" : "THR " + torq::String (c.thresholdDb, 1) + " dB   " + torq::String (c.ratio, 1) + ":1",
                                      plot.toNearestInt(), torq::Justification::topLeft, false);
                          g.setColour (Theme::warn.withAlpha (0.85f));
                          g.drawText ("KNEE " + torq::String (c.kneeDb, 1) + " dB",
                                      plot.toNearestInt(), torq::Justification::topRight, false);
                      });
}

void MainComponent::showMultiband()
{
    auto* box = new torq::AlertWindow ("Multiband Compressor",
                                       "The sound is split into lows, middle and highs at the two crossovers (24 dB an octave), each band "
                                       "compressed on its own as the Compressor does (6 dB knee), and the bands added back up: at a ratio of 1 "
                                       "everywhere, every frequency keeps its level. The high crossover stays at least an octave above the low one. The "
                                       "band split is minimum phase to start: no delay, but it turns the phase, which can lift the peaks of a sound already "
                                       "at its ceiling (6 dB on a limited master). Linear phase splits with symmetric impulses instead, so the bands add back "
                                       "to the sound exactly as it was and its peaks hold, at the cost of 8,703 frames of delay when played live (181 ms at "
                                       "48 kHz), as the linear-phase EQ.",
                                       torq::MessageBoxIconType::NoIcon, this);
    auto panel = std::make_shared<Multiband::Panel>();
    panel->setSettings (multibandSettings);
    box->addCustomComponent (panel.get());

    auto preview = std::make_shared<torq::ToggleButton> ("Preview on the selection");
    preview->setSize (260, 24);
    box->addCustomComponent (preview.get());

    // The live multiband compressor with the panel's settings, on the selection over and over.
    const auto update = [this, p = panel.get(), toggle = preview.get()]
    {
        if (! toggle->getToggleState())
        {
            if (previewOwner == PreviewOwner::multiband)
                stopPreview();

            return;
        }

        if (auto* live = dynamic_cast<BuiltInEffects::MultibandProcessor*> (previewEffectOf (PreviewOwner::multiband)))
        {
            live->setSettings (p->getSettings());
            return;
        }

        auto made = std::make_unique<BuiltInEffects::MultibandProcessor>();
        made->setSettings (p->getSettings());
        startPreview (PreviewOwner::multiband, std::move (made), [toggle] { toggle->setToggleState (false, torq::dontSendNotification); });

        if (previewOwner != PreviewOwner::multiband)
            toggle->setToggleState (false, torq::dontSendNotification);
    };
    preview->onClick = update;
    panel->onChange = update;

    if (previewsFromStart())   // opened while the file plays: heard from the start
    {
        preview->setToggleState (true, torq::dontSendNotification);
        update();
    }

    // Presets under the live effect's parameter IDs, shared with it.
    auto presets = std::make_shared<EffectPresets::Bar> (EffectPresets::userStore(), BuiltInEffects::multibandId,
                                                         [p = panel.get()]
                                                         {
                                                             BuiltInEffects::MultibandProcessor holder;
                                                             holder.setSettings (p->getSettings());
                                                             return holder.getPresetValues();
                                                         },
                                                         [p = panel.get(), update] (const EffectPresets::Values& v)
                                                         {
                                                             BuiltInEffects::MultibandProcessor holder;
                                                             holder.setSettings (p->getSettings());
                                                             holder.setPresetValues (v);
                                                             p->setSettings (holder.getSettings());
                                                             update();
                                                         });
    box->addCustomComponent (presets.get());
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, panel, preview, presets] (int result)
    {
        if (previewOwner == PreviewOwner::multiband)
            stopPreview();

        if (result != 1)
            return;

        const auto rate = engine.document.getSampleRate();
        multibandSettings = Multiband::spaced (panel->getSettings(), rate);
        const auto r = selectionOrAll();

        if (auto next = Multiband::compress (*engine.document.getSnapshot(), r.getStart(), r.getEnd(), rate, multibandSettings))
            applyEdit (std::move (next), "Multiband Compressor", waveform.getSelection());
    }), true);
}

void MainComponent::showDynamicEq()
{
    auto* box = new torq::AlertWindow ("Dynamic EQ",
                                       "Five bands, each a bell or a shelf that moves only while its own part of the sound is over (or under) its "
                                       "threshold, by as much as that part is past it (at the ratio), up to the band's gain: a cut at 3 kHz over "
                                       "-30 dB leaves the sound alone until the 3 kHz part gets loud. Drag a handle for its frequency and gain, the "
                                       "wheel for a bell's Q, the line on the meter for the picked band's threshold. A band at 0 dB changes nothing.",
                                       torq::MessageBoxIconType::NoIcon, this);
    const auto rate = engine.document.getSampleRate();
    auto panel = std::make_shared<DynamicEq::Panel> (dynamicEqSettings, rate);
    panel->readOutput = [this] (torq::AudioBuffer<float>& b) { engine.copyRecentOutput (b); return engine.getOutputSampleRate(); };
    box->addCustomComponent (panel.get());

    auto preview = std::make_shared<torq::ToggleButton> ("Preview on the selection");
    preview->setSize (260, 24);
    box->addCustomComponent (preview.get());

    // The live dynamic EQ with the panel's settings, on the selection over and over; its gains and
    // levels drawn on the panel as it plays.
    const auto update = [this, p = panel.get(), toggle = preview.get()]
    {
        if (! toggle->getToggleState())
        {
            if (previewOwner == PreviewOwner::dynamicEq)
                stopPreview();

            p->readLive = nullptr;
            p->setReadings ({});
            return;
        }

        if (auto* live = dynamic_cast<BuiltInEffects::DynamicEqProcessor*> (previewEffectOf (PreviewOwner::dynamicEq)))
        {
            live->setSettings (p->getSettings());
            return;
        }

        auto made = std::make_unique<BuiltInEffects::DynamicEqProcessor>();
        made->setSettings (p->getSettings());
        auto* live = made.get();
        startPreview (PreviewOwner::dynamicEq, std::move (made), [toggle, p] { toggle->setToggleState (false, torq::dontSendNotification); p->readLive = nullptr; });

        if (previewOwner != PreviewOwner::dynamicEq)
            toggle->setToggleState (false, torq::dontSendNotification);
        else
            p->readLive = [live] { return live->getReadings(); };
    };
    preview->onClick = update;
    panel->onChange = update;

    if (previewsFromStart())   // opened while the file plays: heard from the start
    {
        preview->setToggleState (true, torq::dontSendNotification);
        update();
    }

    auto presets = std::make_shared<EffectPresets::Bar> (EffectPresets::userStore(), BuiltInEffects::dynamicEqId,
                                                         [p = panel.get()]
                                                         {
                                                             BuiltInEffects::DynamicEqProcessor holder;
                                                             holder.setSettings (p->getSettings());
                                                             return holder.getPresetValues();
                                                         },
                                                         [p = panel.get(), update] (const EffectPresets::Values& v)
                                                         {
                                                             BuiltInEffects::DynamicEqProcessor holder;
                                                             holder.setSettings (p->getSettings());
                                                             holder.setPresetValues (v);
                                                             p->setSettings (holder.getParameterSettings());
                                                             update();
                                                         });
    box->addCustomComponent (presets.get());
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, panel, preview, presets] (int result)
    {
        if (previewOwner == PreviewOwner::dynamicEq)
            stopPreview();

        panel->readLive = nullptr;

        if (result != 1)
            return;

        const auto fileRate = engine.document.getSampleRate();
        dynamicEqSettings = DynamicEq::withinRate (panel->getSettings(), fileRate);
        const auto r = selectionOrAll();

        if (auto next = DynamicEq::apply (*engine.document.getSnapshot(), r.getStart(), r.getEnd(), fileRate, dynamicEqSettings))
            applyEdit (std::move (next), "Dynamic EQ", waveform.getSelection());
    }), true);
}

void MainComponent::showMouthDeClick (bool crackle)
{
    // Click and Pop Repair with settings for the job: mouth clicks are faint and up to 8 ms long,
    // crackle fainter still and under a millisecond; remembered on their own.
    auto* settings = appProperties.getUserSettings();
    const torq::String prefix = crackle ? "crackle" : "mouthClick";
    const auto toSettings = [] (const EffectValues& v)
    {
        ClickRepair::Settings s;
        s.voice = true;
        s.thresholdDb = (float) v.at ("threshold");
        s.maxLengthMs = (float) v.at ("length");
        return s;
    };

    showEffectDialog (crackle ? "De-crackle" : "Mouth De-click",
                      crackle ? torq::String ("Finds dense tiny clicks (crackle from a worn record, a dirty contact, a dry mouth) and rebuilds those samples "
                                              "from the audio around them, as Click and Pop Repair does with a lower threshold and a shorter longest click. "
                                              "Lower the threshold to catch fainter crackle; raise it if the sound's own detail is being taken for it.")
                              : torq::String ("Finds the small clicks lips and tongue make in speech and rebuilds those samples from the audio around them, "
                                              "as Click and Pop Repair does with a lower threshold and a longer longest click. Lower the threshold to "
                                              "catch fainter clicks; raise it if consonants are being taken for clicks."),
                      { { "threshold", "Threshold (dB above the background)", settings->getDoubleValue (prefix + "Threshold", crackle ? 8.0 : 10.0), 1, {}, 3.0, 60.0, 0.5 },
                        { "length", "Longest click (ms)", settings->getDoubleValue (prefix + "MaxLength", crackle ? 0.8 : 8.0), 1, {}, 0.1, 20.0, 0.1 } },
                      crackle ? "torqwave:de-crackle" : "torqwave:mouth-declick", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, settings, prefix, toSettings] (const EffectValues& v)
                      {
                          const auto s = toSettings (v);
                          settings->setValue (prefix + "Threshold", s.thresholdDb);
                          settings->setValue (prefix + "MaxLength", s.maxLengthMs);
                          repairClicks (s);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          const auto s = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "clicks " + torq::String (s.thresholdDb, 3) + " " + torq::String (s.maxLengthMs, 3),
                              [s] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  const auto r = ClickRepair::repair (*audio, start, end, sampleRate, s, progress);
                                  return EffectPreview::Rendered { r.has_value() ? r->snapshot : nullptr, start, end,
                                                                   r.has_value() ? torq::String() : torq::String ("Stopped.") };
                              } });
                      },
                      "Repair");
}

void MainComponent::showCodecPreview()
{
    const auto& s = codecPreviewSettings;
    const auto toSettings = [] (const EffectValues& v)
    {
        LossyFiles::Settings settings;
        settings.kind = torq::roundToInt (v.at ("kind")) == 1 ? LossyFiles::Kind::aac : LossyFiles::Kind::mp3;
        settings.kbps = torq::roundToInt (v.at ("kbps"));
        return settings;
    };
    torq::StringArray rates;

    for (auto r : LossyFiles::bitRates())
        rates.add (torq::String (r) + " kbps");

    const auto rateIndex = torq::jmax (0, LossyFiles::bitRates().indexOf (s.kbps));
    const auto toSettingsFromIndex = [toSettings] (const EffectValues& v)
    {
        auto values = v;
        values["kbps"] = (double) LossyFiles::bitRates()[torq::jlimit (0, LossyFiles::bitRates().size() - 1, torq::roundToInt (v.at ("rate")))];
        return toSettings (values);
    };

    showEffectDialog ("Codec Preview",
                      "The selection as it will come back from an MP3 or an AAC file at the bit rate: written through the real encoder to a temporary "
                      "file, read back, lined up with the original and put in its place, so what plays is the codec's own output. Apply keeps "
                      "that output in the file, for an A/B or to work on what a listener will hear.",
                      { { "kind", "Format", s.kind == LossyFiles::Kind::aac ? 1.0 : 0.0, 0, { "MP3", "AAC" } },
                        { "rate", "Bit rate", (double) rateIndex, 0, rates } },
                      "torqwave:codec-preview", PreviewOwner::none,
                      [toSettingsFromIndex] (const EffectValues& v) { return toSettingsFromIndex (v).isValid(); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettingsFromIndex] (const EffectValues& v)
                      {
                          codecPreviewSettings = toSettingsFromIndex (v);
                          applyCodecPreview (codecPreviewSettings);
                      },
                      [toSettingsFromIndex] (const EffectValues& v)
                      {
                          const auto settings = toSettingsFromIndex (v);
                          return std::optional<EffectPreview::Request> ({ "codec " + torq::String (settings.kind == LossyFiles::Kind::aac ? "aac" : "mp3") + " " + torq::String (settings.kbps),
                              [settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  torq::String error;
                                  const auto r = CodecPreview::roundTrip (*audio, start, end, sampleRate, settings, error, progress);
                                  return EffectPreview::Rendered { r.has_value() ? r->snapshot : nullptr, start, end, r.has_value() ? torq::String() : error };
                              } });
                      },
                      "Keep");
}

void MainComponent::applyCodecPreview (LossyFiles::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr)
        return;

    auto result = std::make_shared<std::optional<CodecPreview::Result>>();
    auto error = std::make_shared<torq::String>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Encoding and decoding...",
        [result, error, snapshot, rate, range, s] (const std::function<bool (float)>& progress)
        {
            *result = CodecPreview::roundTrip (*snapshot, range.getStart(), range.getEnd(), rate, s, *error, progress);
            return result->has_value();
        },
        [this, result, error, version, s]
        {
            if (engine.document.getVersion() != version)
                showError ("Codec Preview", "The audio changed during processing, so the result was discarded.");
            else if (! result->has_value())
            {
                if (error->isNotEmpty())
                    showError ("Codec Preview", *error);
            }
            else
                applyEdit ((*result)->snapshot, torq::String (s.kind == LossyFiles::Kind::aac ? "AAC" : "MP3") + " " + torq::String (s.kbps) + " kbps", waveform.getSelection());
        });
    backgroundJob->launchThread();
}

void MainComponent::showAzimuth()
{
    const auto& s = azimuthSettings;
    const auto toSettings = [] (const EffectValues& v) { return Azimuth::Settings { v.at ("most"), v.at ("amount") }; };

    showEffectDialog ("Azimuth",
                      "The time offset between the two channels of a tape transfer (a head out of line with the tracks) found as it drifts and taken "
                      "out: measured over windows of two seconds, a second apart, as Automatic Phase Correction measures it, with unclear windows "
                      "filled from their neighbours and the readings smoothed; the channels are then moved by half the offset each, the late one "
                      "earlier and the other later, by a fractional delay that follows the drift sample by sample. For a transfer of a tape: on a "
                      "recording made in stereo the readings follow whatever is loudest and move with it, which is not azimuth.",
                      { { "most", "Most offset looked for (ms)", s.mostMs, 1, {}, 0.5, 50, 0.1 }, { "amount", "Amount (%)", s.amountPercent, 0, {}, 0, 100, 1 } },
                      "torqwave:azimuth", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return Azimuth::isValid (toSettings (v)); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          azimuthSettings = toSettings (v);
                          correctAzimuth (azimuthSettings);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          const auto settings = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "azimuth " + torq::String (settings.mostMs, 3) + " " + torq::String (settings.amountPercent, 3),
                              [settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  auto result = Azimuth::correct (*audio, start, end, sampleRate, settings, progress);
                                  return EffectPreview::Rendered { result, start, end, result == nullptr ? torq::String ("No clear offset read: two channels and at least two seconds are needed.") : torq::String() };
                              } });
                      },
                      "Correct");
}

void MainComponent::correctAzimuth (Azimuth::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr)
        return;

    auto result = std::make_shared<AudioDocument::Snapshot>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Correcting the azimuth...",
        [result, snapshot, rate, range, s] (const std::function<bool (float)>& progress)
        {
            *result = Azimuth::correct (*snapshot, range.getStart(), range.getEnd(), rate, s, progress);
            return *result != nullptr;
        },
        [this, result, version]
        {
            if (engine.document.getVersion() != version)
                showError ("Azimuth", "The audio changed during processing, so the result was discarded.");
            else if (*result == nullptr)
                showError ("Azimuth", "No clear offset was read: the audio must have two channels and the selection be at least two seconds, with the channels related.");
            else
                applyEdit (*result, "Azimuth", waveform.getSelection());
        });
    backgroundJob->launchThread();
}

void MainComponent::showDialogueContour()
{
    const auto& s = contourSettings;
    const auto toSettings = [] (const EffectValues& v) { return DialogueContour::Settings { (float) v.at ("semitones"), (float) v.at ("ending"), (float) v.at ("curve") }; };

    showEffectDialog ("Dialogue Contour",
                      "The pitch of a phrase's ending reshaped: over the last stretch of pitched sound before the end of the selection, as long as "
                      "the ending asked for, the pitch is moved by a ramp from nothing at the ending's start to the full move at its end, so a line "
                      "that trails up can be made to land, or a flat ending given a lift. The curve bends the ramp: most of the move early (under 0) "
                      "or late (over 0). Everything before the ending is left as it is.",
                      { { "semitones", "Move (semitones)", s.semitones, 1, {}, -12, 12, 0.5 }, { "ending", "Ending (s)", s.endingSeconds, 2, {}, 0.1, 1.5, 0.05 },
                        { "curve", "Curve", s.curve, 2, {}, -1, 1, 0.1 } },
                      "torqwave:dialogue-contour", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return DialogueContour::isValid (toSettings (v)); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          contourSettings = toSettings (v);
                          reshapeContour (contourSettings);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          const auto settings = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "contour " + torq::String (settings.semitones, 3) + " " + torq::String (settings.endingSeconds, 3) + " " + torq::String (settings.curve, 3),
                              [settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  auto result = DialogueContour::apply (*audio, start, end, sampleRate, settings, progress);
                                  return EffectPreview::Rendered { result, start, end, result == nullptr ? torq::String ("No pitched sound found to reshape.") : torq::String() };
                              } });
                      },
                      "Reshape");
}

void MainComponent::reshapeContour (DialogueContour::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr)
        return;

    auto result = std::make_shared<AudioDocument::Snapshot>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Reshaping the ending...",
        [result, snapshot, rate, range, s] (const std::function<bool (float)>& progress)
        {
            *result = DialogueContour::apply (*snapshot, range.getStart(), range.getEnd(), rate, s, progress);
            return *result != nullptr;
        },
        [this, result, version]
        {
            if (engine.document.getVersion() != version)
                showError ("Dialogue Contour", "The audio changed during processing, so the result was discarded.");
            else if (*result == nullptr)
                showError ("Dialogue Contour", "No pitched sound was found in the selection to reshape.");
            else
                applyEdit (*result, "Dialogue Contour", waveform.getSelection());
        });
    backgroundJob->launchThread();
}

void MainComponent::captureAmbience()
{
    const auto sel = selectionOrAll();
    auto& doc = engine.document;
    const auto print = Ambience::capture (*doc.getSnapshot(), sel.getStart(), sel.getEnd(), doc.getSampleRate());

    if (! print.has_value())
    {
        showError ("Capture Room Tone", "Select at least " + formatTime (Ambience::frameSize, doc.getSampleRate()) + " of room tone alone, then capture it.");
        return;
    }

    ambiencePrint = print;
    ++ambienceCaptures;
    commands.commandStatusChanged();
}

void MainComponent::showAmbienceMatch()
{
    if (! ambiencePrint.has_value())
        return;

    if (! torq::exactlyEqual (ambiencePrint->sampleRate, engine.document.getSampleRate()))
    {
        showError ("Ambience Match", "The room tone was captured at " + torq::String (ambiencePrint->sampleRate / 1000.0, 1) + " kHz. Capture it again from this file.");
        return;
    }

    const auto& s = ambienceSettings;
    const auto toSettings = [] (const EffectValues& v) { return Ambience::Settings { (float) v.at ("level"), torq::roundToInt (v.at ("where")) == 0 }; };

    showEffectDialog ("Ambience Match",
                      "The captured room tone laid under the selection: new tone made from the print (its magnitudes with random phase, so it is "
                      "steady and never repeats), scaled by the level, added and eased in and out at the edges. Fill only the quiet adds tone only "
                      "where the selection is quieter than the print, by the shortfall, so a background is evened out rather than doubled.",
                      { { "level", "Level (dB against the print)", s.levelDb, 1, {}, -24, 12, 0.5 },
                        { "where", "Where", s.fillOnlyTheQuiet ? 0.0 : 1.0, 0, { "Fill only the quiet", "Add regardless" } } },
                      "torqwave:ambience-match", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return Ambience::isValid (toSettings (v)); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          ambienceSettings = toSettings (v);
                          const auto r = selectionOrAll();

                          if (auto next = Ambience::apply (*engine.document.getSnapshot(), r.getStart(), r.getEnd(), engine.document.getSampleRate(), *ambiencePrint, ambienceSettings))
                              applyEdit (std::move (next), "Ambience Match", waveform.getSelection());
                      },
                      [print = *ambiencePrint, captures = ambienceCaptures, toSettings] (const EffectValues& v)
                      {
                          const auto settings = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "ambience " + torq::String (captures) + " " + torq::String (settings.levelDb, 3) + (settings.fillOnlyTheQuiet ? " quiet" : " all"),
                              [print, settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>&)
                              {
                                  return EffectPreview::Rendered { Ambience::apply (*audio, start, end, sampleRate, print, settings), start, end, {} };
                              } });
                      },
                      "Lay Under");
}

void MainComponent::showRebalance()
{
    const auto& s = rebalanceSettings;
    const auto toSettings = [] (const EffectValues& v) { return Rebalance::Settings { v.at ("voice"), v.at ("bass"), v.at ("drums"), v.at ("rest"), v.at ("corner") }; };

    showEffectDialog ("Rebalance",
                      "The voice, the bass, the drums and the rest of a mix each turned up or down. Each bin of each frame is shared among the four "
                      "by soft masks that add up to one: drums are what is percussive (standing out across frequency more than across time); of the "
                      "rest, the bass is what lies below the corner, the voice is the mid's harmonics in a frame that reads as voiced, and the rest "
                      "is what is left, the sides included. A reading of the mix, not a separation: a steady chord in the middle reads as voice, a "
                      "kick's body as bass.",
                      { { "voice", "Voice (dB)", s.voiceDb, 1, {}, -40, 12, 0.5 }, { "bass", "Bass (dB)", s.bassDb, 1, {}, -40, 12, 0.5 },
                        { "drums", "Drums (dB)", s.drumsDb, 1, {}, -40, 12, 0.5 }, { "rest", "The rest (dB)", s.restDb, 1, {}, -40, 12, 0.5 },
                        { "corner", "Bass corner (Hz)", s.bassCornerHz, 0, {}, 60, 300, 1 } },
                      "torqwave:rebalance", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return Rebalance::isValid (toSettings (v)); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          rebalanceSettings = toSettings (v);
                          rebalance (rebalanceSettings);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          const auto settings = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "rebalance " + torq::String (settings.voiceDb, 3) + " " + torq::String (settings.bassDb, 3) + " "
                                                                              + torq::String (settings.drumsDb, 3) + " " + torq::String (settings.restDb, 3) + " " + torq::String (settings.bassCornerHz, 3),
                              [settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  return EffectPreview::Rendered { Rebalance::apply (*audio, start, end, sampleRate, settings, progress), start, end, {} };
                              } });
                      });
}

void MainComponent::rebalance (Rebalance::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr)
        return;

    auto result = std::make_shared<AudioDocument::Snapshot>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Rebalancing...",
        [result, snapshot, rate, range, s] (const std::function<bool (float)>& progress)
        {
            *result = Rebalance::apply (*snapshot, range.getStart(), range.getEnd(), rate, s, progress);
            return *result != nullptr;
        },
        [this, result, version]
        {
            if (engine.document.getVersion() != version)
                showError ("Rebalance", "The audio changed during processing, so the result was discarded.");
            else if (*result != nullptr)
                applyEdit (*result, "Rebalance", waveform.getSelection());
        });
    backgroundJob->launchThread();
}

void MainComponent::showSpectralRecovery()
{
    const auto& s = recoverySettings;
    const auto rate = engine.document.getSampleRate();
    const auto toSettings = [] (const EffectValues& v)
    {
        return SpectralRecovery::Settings { torq::roundToInt (v.at ("auto")) == 1 ? 0.0 : v.at ("cutoff"), v.at ("level"), v.at ("highest") };
    };

    showEffectDialog ("Spectral Recovery",
                      "The highs missing from band-limited audio (a phone line, a low-rate MP3, an old transfer) rebuilt from the band that is there: "
                      "the octave below the cutoff copied up an octave (a partial's harmonics where they would lie), continuing the spectrum's slope "
                      "just below the cutoff, then again an octave higher, up to the top asked for. The cutoff is found from the audio or given. "
                      "Nothing below the cutoff changes. Rebuilt highs are a likeness, not the original.",
                      { { "auto", "Cutoff", torq::exactlyEqual (s.cutoffHz, 0.0) ? 1.0 : 0.0, 0, { "As given below", "Found from the audio" } },
                        { "cutoff", "Cutoff if given (Hz)", s.cutoffHz > 0.0 ? s.cutoffHz : 6000.0, 0, {}, 1000, 16000, 10 },
                        { "level", "Level (dB against the continued slope)", s.levelDb, 1, {}, -24, 6, 0.5 },
                        { "highest", "Rebuild up to (Hz)", s.highestHz, 0, {}, 2000, 20000, 100 } },
                      "torqwave:spectral-recovery", PreviewOwner::none,
                      [toSettings, rate] (const EffectValues& v) { return SpectralRecovery::isValid (toSettings (v), rate); }, "A setting is out of range (the top must be under half the sample rate).", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          recoverySettings = toSettings (v);
                          recoverSpectrum (recoverySettings);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          const auto settings = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "recover " + torq::String (settings.cutoffHz, 1) + " " + torq::String (settings.levelDb, 3) + " " + torq::String (settings.highestHz, 1),
                              [settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  auto result = SpectralRecovery::recover (*audio, start, end, sampleRate, settings, progress);
                                  return EffectPreview::Rendered { result, start, end, result == nullptr ? torq::String ("No cutoff found: the audio reaches the top.") : torq::String() };
                              } });
                      },
                      "Rebuild");
}

void MainComponent::recoverSpectrum (SpectralRecovery::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr)
        return;

    auto result = std::make_shared<AudioDocument::Snapshot>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Rebuilding the highs...",
        [result, snapshot, rate, range, s] (const std::function<bool (float)>& progress)
        {
            *result = SpectralRecovery::recover (*snapshot, range.getStart(), range.getEnd(), rate, s, progress);
            return *result != nullptr;
        },
        [this, result, version]
        {
            if (engine.document.getVersion() != version)
                showError ("Spectral Recovery", "The audio changed during processing, so the result was discarded.");
            else if (*result == nullptr)
                showError ("Spectral Recovery", "No cutoff was found: the audio reaches the top, or the selection is shorter than a window. Give a cutoff to rebuild above anyway.");
            else
                applyEdit (*result, "Spectral Recovery", waveform.getSelection());
        });
    backgroundJob->launchThread();
}

void MainComponent::showWowFlutter()
{
    const auto& s = wowSettings;
    const auto toSettings = [] (const EffectValues& v) { return WowFlutter::Settings { v.at ("fastest"), v.at ("amount") }; };

    showEffectDialog ("Wow and Flutter",
                      "The pitch drift of a tape or a record found and taken out. The drift is read from the partials, each against its own "
                      "course: what every held note does together is the machine's speed, what one voice does on its own (vibrato, a slide) is "
                      "not, and where they don't agree, or only a voice is moving, nothing is read. The speed curve is low-passed to what moves "
                      "no faster than the fastest drift, and the audio is played back at its inverse, pitch and time together. The length is kept. "
                      "Works on music with sustained notes; little can be read from speech or drums alone.",
                      { { "fastest", "Fastest drift (Hz)", s.fastestHz, 1, {}, 0.5, 20, 0.1 }, { "amount", "Amount (%)", s.amountPercent, 0, {}, 0, 100, 1 } },
                      "torqwave:wow-flutter", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return WowFlutter::isValid (toSettings (v)); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          wowSettings = toSettings (v);
                          correctWowFlutter (wowSettings);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          const auto settings = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "wow " + torq::String (settings.fastestHz, 3) + " " + torq::String (settings.amountPercent, 3),
                              [settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  return EffectPreview::Rendered { WowFlutter::correct (*audio, start, end, sampleRate, settings, progress), start, end, {} };
                              } });
                      },
                      "Correct");
}

void MainComponent::correctWowFlutter (WowFlutter::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr)
        return;

    auto result = std::make_shared<AudioDocument::Snapshot>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Correcting wow and flutter...",
        [result, snapshot, rate, range, s] (const std::function<bool (float)>& progress)
        {
            *result = WowFlutter::correct (*snapshot, range.getStart(), range.getEnd(), rate, s, progress);
            return *result != nullptr;
        },
        [this, result, version]
        {
            if (engine.document.getVersion() != version)
                showError ("Wow and Flutter", "The audio changed during processing, so the result was discarded.");
            else if (*result == nullptr)
                showError ("Wow and Flutter", "The selection is under half a second, too short to read the drift from.");
            else
                applyEdit (*result, "Wow and Flutter", waveform.getSelection());
        });
    backgroundJob->launchThread();
}

void MainComponent::showSpill()
{
    const auto& s = spillSettings;
    const auto rate = engine.document.getSampleRate();
    const auto toSettings = [] (const EffectValues& v)
    {
        return Spill::Settings { v.at ("wind"), v.at ("corner"), v.at ("rustle"), v.at ("bleed"), v.at ("bleedThreshold") };
    };

    showEffectDialog ("Wind, Rustle and Bleed",
                      "Three jobs on a speech recording. Wind: the lows below the corner lowered while they gust (over their typical level in a "
                      "block without voice). Rustle: the highs above 1 kHz lowered during a burst of them (20 to 400 ms, without voice and away "
                      "from it; a fricative sits next to a vowel, rustle does not). Bleed: everything lowered between the words, where the sound "
                      "lies more than the bleed threshold under the speech round it and away from voice. A reduction at 0 leaves that job out.",
                      { { "wind", "Wind reduction (dB)", s.windReductionDb, 1, {}, 0, 40, 0.5 }, { "corner", "Wind corner (Hz)", s.windCornerHz, 0, {}, 60, 400, 1 },
                        { "rustle", "Rustle reduction (dB)", s.rustleReductionDb, 1, {}, 0, 40, 0.5 },
                        { "bleed", "Bleed reduction (dB)", s.bleedReductionDb, 1, {}, 0, 40, 0.5 }, { "bleedThreshold", "Bleed threshold (dB under the speech)", s.bleedThresholdDb, 1, {}, 6, 40, 0.5 } },
                      "torqwave:wind-rustle-bleed", PreviewOwner::none,
                      [toSettings, rate] (const EffectValues& v) { return Spill::isValid (toSettings (v), rate); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          spillSettings = toSettings (v);
                          reduceSpill (spillSettings);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          const auto settings = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "spill " + torq::String (settings.windReductionDb, 3) + " " + torq::String (settings.windCornerHz, 3) + " "
                                                                              + torq::String (settings.rustleReductionDb, 3) + " " + torq::String (settings.bleedReductionDb, 3) + " "
                                                                              + torq::String (settings.bleedThresholdDb, 3),
                              [settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  return EffectPreview::Rendered { Spill::apply (*audio, start, end, sampleRate, settings, progress), start, end, {} };
                              } });
                      },
                      "Reduce");
}

void MainComponent::reduceSpill (Spill::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr)
        return;

    auto result = std::make_shared<AudioDocument::Snapshot>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Reducing wind, rustle and bleed...",
        [result, snapshot, rate, range, s] (const std::function<bool (float)>& progress)
        {
            *result = Spill::apply (*snapshot, range.getStart(), range.getEnd(), rate, s, progress);
            return *result != nullptr;
        },
        [this, result, version]
        {
            if (engine.document.getVersion() != version)
                showError ("Wind, Rustle and Bleed", "The audio changed during processing, so the result was discarded.");
            else if (*result != nullptr)
                applyEdit (*result, "Wind, Rustle and Bleed", waveform.getSelection());
        });
    backgroundJob->launchThread();
}

void MainComponent::showBreathControl()
{
    const auto& s = breathSettings;
    const auto toSettings = [] (const EffectValues& v) { return Breath::Settings { (float) v.at ("threshold"), (float) v.at ("reduction") }; };

    showEffectDialog ("Breath Control",
                      "The breaths between words found and lowered: a stretch of 80 to 800 ms that lies more than the threshold under the speech "
                      "round it and over the room noise, and sounds like air rather than voice (its zero-crossing rate), is lowered by the "
                      "reduction, eased in and out over 20 ms. Words and pauses that are only room noise are left alone.",
                      { { "threshold", "Threshold (dB under the speech)", s.thresholdDb, 1, {}, 6, 40, 0.5 }, { "reduction", "Reduction (dB)", s.reductionDb, 1, {}, 0, 40, 0.5 } },
                      "torqwave:breath-control", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return Breath::isValid (toSettings (v)); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          breathSettings = toSettings (v);
                          const auto r = selectionOrAll();

                          if (Breath::find (*engine.document.getSnapshot(), r.getStart(), r.getEnd(), engine.document.getSampleRate(), breathSettings).empty())
                          {
                              showError ("Breath Control", "No breaths were found in the selection. Lower the threshold to catch quieter ones.");
                              return;
                          }

                          runStep ({ "breath", v, nullptr });
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "breath", v, nullptr }); });
}

void MainComponent::showDePlosive()
{
    const auto& s = plosiveSettings;
    const auto rate = engine.document.getSampleRate();
    const auto toSettings = [] (const EffectValues& v) { return Plosive::Settings { v.at ("corner"), v.at ("threshold"), v.at ("reduction") }; };

    showEffectDialog ("De-plosive",
                      "The thumps a p or a b puts into a microphone (a burst of air, mostly below the corner, a few tens of milliseconds long) found "
                      "and lowered, the rest left alone. Where the lows stand over their own typical level by the threshold while the sound above "
                      "the corner does not rise with them, the lows are lowered by the reduction for as long as it lasts. A steady bass, however "
                      "loud, is left as it is.",
                      { { "corner", "Corner (Hz)", s.cornerHz, 0, {}, 60, 400, 1 }, { "threshold", "Threshold (dB over the typical lows)", s.thresholdDb, 1, {}, 3, 30, 0.5 },
                        { "reduction", "Reduction (dB)", s.reductionDb, 1, {}, 0, 40, 0.5 } },
                      "torqwave:de-plosive", PreviewOwner::none,
                      [toSettings, rate] (const EffectValues& v) { return Plosive::isValid (toSettings (v), rate); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          plosiveSettings = toSettings (v);
                          runStep ({ "deplosive", v, nullptr });
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "deplosive", v, nullptr }); });
}

void MainComponent::showAdaptiveDenoise()
{
    const auto& s = adaptiveSettings;
    const auto toSettings = [] (const EffectValues& v) { return AdaptiveDenoise::Settings { (float) v.at ("reduction"), (float) v.at ("threshold"), (float) v.at ("tracking") }; };

    showEffectDialog ("Adaptive Noise Reduction",
                      "Noise reduced with no noise print: each frequency's noise is taken as the least it has been over the tracking span (what is "
                      "always there, even under speech), so the estimate follows the noise as it changes. The reduction is how far noise is lowered at "
                      "most; the threshold how far above the tracked noise a sound must be to count as signal. A longer span is steadier, a shorter one "
                      "follows faster. It needs moments when the noise is there alone: a sound that never pauses (a room full of voices, say) is "
                      "itself taken as the noise and lowered as a whole; when sound stands clear of the noise in under a tenth of the frames, the "
                      "preview and the result say so.",
                      { { "reduction", "Reduction (dB)", s.reductionDb, 1, {}, 0, 40, 0.5 }, { "threshold", "Threshold (dB)", s.thresholdDb, 1, {}, 0, 12, 0.5 },
                        { "tracking", "Tracking span (s)", s.trackingSeconds, 1, {}, 0.5, 5, 0.1 } },
                      "torqwave:adaptive-noise-reduction", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return AdaptiveDenoise::isValid (toSettings (v)); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          adaptiveSettings = toSettings (v);
                          reduceNoiseAdaptively (adaptiveSettings);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          const auto settings = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "adaptive " + torq::String (settings.reductionDb, 3) + " " + torq::String (settings.thresholdDb, 3) + " " + torq::String (settings.trackingSeconds, 3),
                              [settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  AdaptiveDenoise::Report report;
                                  const auto out = AdaptiveDenoise::reduce (*audio, start, end, sampleRate, settings, progress, &report);
                                  return EffectPreview::Rendered { out, start, end, {}, out != nullptr ? adaptiveDenoiseNote (report) : torq::String() };
                              } });
                      },
                      "Reduce");
}

void MainComponent::reduceNoiseAdaptively (AdaptiveDenoise::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr)
        return;

    auto result = std::make_shared<AudioDocument::Snapshot>();
    auto report = std::make_shared<AdaptiveDenoise::Report>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Reducing noise...",
        [result, report, snapshot, rate, range, s] (const std::function<bool (float)>& progress)
        {
            *result = AdaptiveDenoise::reduce (*snapshot, range.getStart(), range.getEnd(), rate, s, progress, report.get());
            return *result != nullptr;
        },
        [this, result, report, version, s]
        {
            if (engine.document.getVersion() != version)
                showError ("Adaptive Noise Reduction", "The audio changed during processing, so the result was discarded.");
            else if (*result != nullptr)
            {
                applyEdit (*result, "Adaptive Noise Reduction " + torq::String (s.reductionDb, 1) + " dB", waveform.getSelection());

                if (const auto note = adaptiveDenoiseNote (*report); note.isNotEmpty())
                    showNote ("Adaptive Noise Reduction", note);
            }
        });
    backgroundJob->launchThread();
}

void MainComponent::showDialogueIsolation()
{
    const auto& s = dialogueSettings;
    const auto toSettings = [] (const EffectValues& v) { return DialogueIsolation::Settings { (float) v.at ("reduction"), (float) v.at ("sensitivity") }; };

    showEffectDialog ("Dialogue Isolation",
                      "Speech kept and everything else lowered. Each frame is judged for speech by its pitch and how much of its power sits on that "
                      "pitch's harmonics (and fricatives by their highs standing over the background); what is kept is the harmonics and the highs "
                      "over the background, and all else comes down by the reduction. The background is what is always there, bin by bin, over the "
                      "last second and a half. A higher sensitivity counts frames as speech more readily (more of the voice kept, more of the rest with it). "
                      "Speech is found by its pitch, so a crowd of voices, with no one pitch to follow, is not kept; when speech is found in under a "
                      "tenth of the frames, the preview and the result say so.",
                      { { "reduction", "Reduction (dB)", s.reductionDb, 1, {}, 0, 40, 0.5 }, { "sensitivity", "Sensitivity (%)", s.sensitivity, 0, {}, 0, 100, 1 } },
                      "torqwave:dialogue-isolation", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return DialogueIsolation::isValid (toSettings (v)); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          dialogueSettings = toSettings (v);
                          isolateDialogue (dialogueSettings);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          const auto settings = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "dialogue " + torq::String (settings.reductionDb, 3) + " " + torq::String (settings.sensitivity, 3),
                              [settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  DialogueIsolation::Report report;
                                  const auto out = DialogueIsolation::isolate (*audio, start, end, sampleRate, settings, progress, &report);
                                  return EffectPreview::Rendered { out, start, end, {}, out != nullptr ? dialogueIsolationNote (report) : torq::String() };
                              } });
                      },
                      "Isolate");
}

void MainComponent::isolateDialogue (DialogueIsolation::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr)
        return;

    auto result = std::make_shared<AudioDocument::Snapshot>();
    auto report = std::make_shared<DialogueIsolation::Report>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Isolating dialogue...",
        [result, report, snapshot, rate, range, s] (const std::function<bool (float)>& progress)
        {
            *result = DialogueIsolation::isolate (*snapshot, range.getStart(), range.getEnd(), rate, s, progress, report.get());
            return *result != nullptr;
        },
        [this, result, report, version, s]
        {
            if (engine.document.getVersion() != version)
                showError ("Dialogue Isolation", "The audio changed during processing, so the result was discarded.");
            else if (*result != nullptr)
            {
                applyEdit (*result, "Dialogue Isolation " + torq::String (s.reductionDb, 1) + " dB", waveform.getSelection());

                if (const auto note = dialogueIsolationNote (*report); note.isNotEmpty())
                    showNote ("Dialogue Isolation", note);
            }
        });
    backgroundJob->launchThread();
}

void MainComponent::showDither()
{
    const auto& s = ditherSettings;
    const auto toSettings = [] (const EffectValues& v)
    {
        return Dither::Settings { torq::roundToInt (v.at ("bits")) == 1 ? 24 : 16, (Dither::Shaping) torq::jlimit (0, 2, torq::roundToInt (v.at ("shaping"))) };
    };

    showEffectDialog ("Dither",
                      "The audio rounded to the depth with triangular dither, so the rounding's error is noise rather than distortion that follows "
                      "the sound: the last step before saving at that depth, after every other change. Shaping moves the noise up where hearing "
                      "is least sensitive: Light 12 dB an octave, Strong 18; shaped noise is louder in all but quieter below a few kilohertz.",
                      { { "bits", "Depth", s.bits == 24 ? 1.0 : 0.0, 0, { "16 bits", "24 bits" } },
                        { "shaping", "Noise shaping", (double) (int) s.shaping, 0, Dither::shapingNames() } },
                      "torqwave:dither", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          ditherSettings = toSettings (v);
                          runStep ({ "dither", v, nullptr });
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "dither", v, nullptr }); });
}

void MainComponent::captureMatchReference()
{
    const auto sel = selectionOrAll();
    auto& doc = engine.document;
    const auto profile = MatchEq::measure (*doc.getSnapshot(), sel.getStart(), sel.getEnd(), doc.getSampleRate());

    if (! profile.has_value())
    {
        showError ("Capture Match Reference", "Select at least " + formatTime (Analysis::fftSize, doc.getSampleRate()) + " of sound (not silence), then capture it.");
        return;
    }

    matchReference = profile;
    ++matchReferenceCaptures;
    commands.commandStatusChanged();
}

void MainComponent::captureMatchReferenceFromFile()
{
    chooser = std::make_unique<torq::FileChooser> ("Choose a reference", torq::File::getSpecialLocation (torq::File::userMusicDirectory), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.m4a;*.ogg");
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
                          {
                              const auto file = fc.getResult();

                              if (file == torq::File())
                                  return;

                              std::unique_ptr<torq::AudioFormatReader> reader (engine.formatManager.createReaderFor (file));

                              if (reader == nullptr || reader->numChannels < 1 || reader->lengthInSamples < 1)
                              {
                                  showError ("Capture Match Reference", file.getFileName() + " isn't an audio file Torqwave can read.");
                                  return;
                              }

                              // At most ten minutes of it, at this file's rate.
                              const auto rate = engine.document.hasAudio() ? engine.document.getSampleRate() : reader->sampleRate;
                              const auto frames = (int) torq::jmin (reader->lengthInSamples, (torq::int64) (600.0 * reader->sampleRate));
                              torq::AudioBuffer<float> read ((int) reader->numChannels, frames);
                              reader->read (&read, 0, frames, 0, true, true);
                              torq::AudioBuffer<float> atRate;

                              if (! torq::exactlyEqual (reader->sampleRate, rate))
                                  SampleRateConverter::convert (read, reader->sampleRate, rate, atRate);
                              else
                                  atRate = std::move (read);

                              const auto snapshot = AudioEdits::fromBuffer (std::move (atRate));
                              const auto profile = MatchEq::measure (*snapshot, 0, snapshot->getNumFrames(), rate);

                              if (! profile.has_value())
                              {
                                  showError ("Capture Match Reference", file.getFileName() + " is too short (under " + formatTime (Analysis::fftSize, rate) + ") or silent.");
                                  return;
                              }

                              matchReference = profile;
                              ++matchReferenceCaptures;
                              commands.commandStatusChanged();
                          });
}

void MainComponent::showMatchEq()
{
    if (! matchReference.has_value())
        return;

    if (! torq::exactlyEqual (matchReference->sampleRate, engine.document.getSampleRate()))
    {
        showError ("Match EQ", "The reference was captured at " + torq::String (matchReference->sampleRate / 1000.0, 1) + " kHz. Capture it again for this file.");
        return;
    }

    const auto& s = matchSettings;
    const auto toSettings = [] (const EffectValues& v)
    {
        return MatchEq::Settings { v.at ("amount"), v.at ("smoothing") / 12.0, v.at ("most") };
    };

    showEffectDialog ("Match EQ",
                      "The tone of the captured reference taken onto the sound: the reference's long-term spectrum less the sound's, smoothed over "
                      "the width, with the overall level left as it is and no frequency moved by more than the most, scaled by the amount, and "
                      "applied in linear phase. Capture a reference from a selection or a file first.",
                      { { "amount", "Amount (%)", s.amountPercent, 0, {}, 0, 100, 1 }, { "smoothing", "Smoothing (twelfths of an octave)", s.smoothingOctaves * 12.0, 0, {}, 1, 24, 1 },
                        { "most", "Most (dB)", s.mostDb, 1, {}, 0, 24, 0.5 } },
                      "torqwave:match-eq", PreviewOwner::none,
                      [toSettings] (const EffectValues& v) { return MatchEq::isValid (toSettings (v)); }, "A setting is out of range.", nullptr, nullptr,
                      [this, toSettings] (const EffectValues& v)
                      {
                          matchSettings = toSettings (v);
                          applyMatchEq (matchSettings);
                      },
                      [reference = *matchReference, captures = matchReferenceCaptures, toSettings] (const EffectValues& v)
                      {
                          const auto settings = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "match " + torq::String (captures) + " " + torq::String (settings.amountPercent, 3) + " "
                                                                              + torq::String (settings.smoothingOctaves, 4) + " " + torq::String (settings.mostDb, 3),
                              [reference, settings] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>&)
                              {
                                  return EffectPreview::Rendered { MatchEq::apply (*audio, start, end, sampleRate, reference, settings), start, end, {} };
                              } });
                      },
                      "Match");
}

void MainComponent::applyMatchEq (MatchEq::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr || ! matchReference.has_value())
        return;

    auto result = std::make_shared<AudioDocument::Snapshot>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Matching...",
        [result, snapshot, rate, range, reference = *matchReference, s] (const std::function<bool (float)>&)
        {
            *result = MatchEq::apply (*snapshot, range.getStart(), range.getEnd(), rate, reference, s);
            return *result != nullptr;
        },
        [this, result, version]
        {
            if (engine.document.getVersion() != version)
                showError ("Match EQ", "The audio changed during processing, so the result was discarded.");
            else if (*result == nullptr)
                showError ("Match EQ", "The selection is too short to measure (under " + formatTime (Analysis::fftSize, engine.document.getSampleRate()) + ") or silent.");
            else
                applyEdit (*result, "Match EQ", waveform.getSelection());
        });
    backgroundJob->launchThread();
}

void MainComponent::showTransientShaper()
{
    const auto& s = transientShaperSettings;
    const auto rate = engine.document.getSampleRate();
    const auto toSettings = [] (const EffectValues& v)
    {
        TransientShaper::Settings t;
        t.lowCrossover = v.at ("lowCrossover");
        t.highCrossover = v.at ("highCrossover");
        t.outputDb = v.at ("output");
        t.linearPhase = torq::roundToInt (v.at ("linearPhase")) == 1;
        const std::array<const char*, 3> ids { "low", "mid", "high" };

        for (size_t b = 0; b < 3; ++b)
            t.bands[b] = { v.at (ids[b] + torq::String ("Attack")), v.at (ids[b] + torq::String ("Sustain")) };

        return t;
    };
    std::vector<EffectField> fields { { "lowCrossover", "Low crossover (Hz)", s.lowCrossover, 0, {}, 20, 10000, 1 },
                                      { "highCrossover", "High crossover (Hz)", s.highCrossover, 0, {}, 40, 20000, 1 },
                                      { "linearPhase", "Band split", s.linearPhase ? 1.0 : 0.0, 0, { "Minimum phase (no delay)", "Linear phase (peaks held)" } } };
    const std::array<const char*, 3> ids { "low", "mid", "high" }, names { "Lows", "Middle", "Highs" };

    for (size_t b = 0; b < 3; ++b)
    {
        const torq::String id (ids[b]), name (names[b]);
        fields.push_back ({ id + "Attack", name + ": attack (dB)", s.bands[b].attackDb, 1, {}, -12, 12, 0.5 });
        fields.push_back ({ id + "Sustain", name + ": sustain (dB)", s.bands[b].sustainDb, 1, {}, -12, 12, 0.5 });
    }

    fields.push_back ({ "output", "Output (dB)", s.outputDb, 1, {}, -24, 24, 0.5 });

    showEffectDialog ("Transient Shaper",
                      "The sound is split into lows, middle and highs at the two crossovers (24 dB an octave), and in each band the attacks (the "
                      "first moments of a hit, where a fast envelope stands over a slow one) and the sustain (what rings on after, where the slow "
                      "stands over the fast) are turned up or down on their own, by up to 12 dB. A steady sound is left as it is. The high "
                      "crossover stays at least an octave above the low one. The band split is minimum phase to start: no delay, but it turns the phase, which can lift the peaks of a sound already at its ceiling (6 dB on a limited master). Linear phase splits with symmetric impulses instead, so the bands add back to the sound exactly as it was and its peaks hold, at the cost of 8,703 frames of delay when played live (181 ms at 48 kHz), as the linear-phase EQ.",
                      fields, BuiltInEffects::transientShaperId, PreviewOwner::transientShaper,
                      [toSettings, rate] (const EffectValues& v) { return TransientShaper::isValid (toSettings (v), rate); },
                      "A setting is out of range: crossovers from 20 Hz to 20 kHz (below half the rate), the high one at least an octave above the low; attack and sustain within 12 dB, output within 24 dB.",
                      [] (const EffectValues&) { return std::make_unique<BuiltInEffects::TransientShaperProcessor>(); },
                      [toSettings] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          auto* live = dynamic_cast<BuiltInEffects::TransientShaperProcessor*> (&p);

                          if (live != nullptr)
                              live->setSettings (toSettings (v));

                          return live != nullptr;
                      },
                      [this, toSettings] (const EffectValues& v)
                      {
                          transientShaperSettings = toSettings (v);
                          runStep ({ "transientShaper", v, nullptr });
                      });
}

void MainComponent::showMaximizer()
{
    const auto& s = maximizerSettings;
    const auto toSettings = [] (const EffectValues& v)
    {
        return Maximizer::Settings { v.at ("gain"), v.at ("ceiling"), (Maximizer::Character) torq::jlimit (0, 2, torq::roundToInt (v.at ("character"))), v.at ("emphasis") };
    };

    showEffectDialog ("Maximizer",
                      "The gain drives the sound into the ceiling, and nothing comes out above it, the peaks between samples held under it too. "
                      "Character sets how the limiter moves: Transparent looks 10 ms ahead and recovers slowly, so little pumps or distorts; Loud "
                      "looks 2 ms ahead and recovers fast, louder and rougher; Balanced sits between. Transient Emphasis lifts the attacks before "
                      "the limiter (by up to 6 dB), so hits keep their edge through it.",
                      { { "gain", "Gain (dB)", s.gainDb, 1, {}, 0, 24, 0.1 }, { "ceiling", "Ceiling (dBTP)", s.ceilingDb, 1, {}, -24, 0, 0.1 },
                        { "character", "Character", (double) (int) s.character, 0, Maximizer::characterNames() },
                        { "emphasis", "Transient emphasis (%)", s.emphasisPercent, 0, {}, 0, 100, 1 } },
                      BuiltInEffects::maximizerId, PreviewOwner::maximizer,
                      [toSettings] (const EffectValues& v) { return Maximizer::isValid (toSettings (v)); },
                      "A setting is out of range: gain 0 to 24 dB, ceiling -24 to 0 dBTP, emphasis 0 to 100 %.",
                      [] (const EffectValues&) { return std::make_unique<BuiltInEffects::MaximizerProcessor>(); },
                      [toSettings] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          auto* live = dynamic_cast<BuiltInEffects::MaximizerProcessor*> (&p);

                          if (live != nullptr)
                              live->setSettings (toSettings (v));

                          return live != nullptr;
                      },
                      [this, toSettings] (const EffectValues& v)
                      {
                          maximizerSettings = toSettings (v);
                          runStep ({ "maximizer", v, nullptr });
                      });
}

void MainComponent::showExciter()
{
    const auto& s = exciterSettings;
    const auto rate = engine.document.getSampleRate();
    const auto toSettings = [] (const EffectValues& v)
    {
        Exciter::Settings e;
        e.lowCrossover = v.at ("lowCrossover");
        e.highCrossover = v.at ("highCrossover");
        e.outputDb = v.at ("output");
        e.linearPhase = torq::roundToInt (v.at ("linearPhase")) == 1;
        const std::array<const char*, 3> ids { "low", "mid", "high" };

        for (size_t b = 0; b < 3; ++b)
            e.bands[b] = { v.at (ids[b] + torq::String ("Drive")), (Exciter::Curve) torq::jlimit (0, 2, torq::roundToInt (v.at (ids[b] + torq::String ("Curve")))),
                           v.at (ids[b] + torq::String ("Mix")) };

        return e;
    };
    std::vector<EffectField> fields { { "lowCrossover", "Low crossover (Hz)", s.lowCrossover, 0, {}, 20, 10000, 1 },
                                      { "highCrossover", "High crossover (Hz)", s.highCrossover, 0, {}, 40, 20000, 1 },
                                      { "linearPhase", "Band split", s.linearPhase ? 1.0 : 0.0, 0, { "Minimum phase (no delay)", "Linear phase (peaks held)" } } };
    const std::array<const char*, 3> ids { "low", "mid", "high" }, names { "Lows", "Middle", "Highs" };

    for (size_t b = 0; b < 3; ++b)
    {
        const torq::String id (ids[b]), name (names[b]);
        fields.push_back ({ id + "Drive", name + ": drive (dB)", s.bands[b].driveDb, 1, {}, 0, 36, 0.5 });
        fields.push_back ({ id + "Curve", name + ": curve", (double) (int) s.bands[b].curve, 0, Exciter::curveNames() });
        fields.push_back ({ id + "Mix", name + ": mix (%)", s.bands[b].mixPercent, 0, {}, 0, 100, 1 });
    }

    fields.push_back ({ "output", "Output (dB)", s.outputDb, 1, {}, -24, 24, 0.5 });

    showEffectDialog ("Exciter",
                      "The sound is split into lows, middle and highs at the two crossovers (24 dB an octave), each band driven into a saturation "
                      "curve of its own and mixed back with the band as it was. Tube rounds the halves unevenly (even and odd harmonics), Tape rounds "
                      "them alike (odd harmonics), Transistor clips harder. The drive sets how far the band goes into the curve; the level stays "
                      "about where it was. The shaping runs at four times the rate, so what it makes above the audible band is filtered off rather "
                      "than folded back. The high crossover stays at least an octave above the low one. The band split is minimum phase to start: no delay, but it turns the phase, which can lift the peaks of a sound already at its ceiling (6 dB on a limited master). Linear phase splits with symmetric impulses instead, so the bands add back to the sound exactly as it was and its peaks hold, at the cost of 8,703 frames of delay when played live (181 ms at 48 kHz), as the linear-phase EQ.",
                      fields, BuiltInEffects::exciterId, PreviewOwner::exciter,
                      [toSettings, rate] (const EffectValues& v) { return Exciter::isValid (toSettings (v), rate); },
                      "A setting is out of range: crossovers from 20 Hz to 20 kHz (below half the rate), the high one at least an octave above the low; drive 0 to 36 dB, mix 0 to 100 %, output within 24 dB.",
                      [] (const EffectValues&) { return std::make_unique<BuiltInEffects::ExciterProcessor>(); },
                      [toSettings] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          auto* live = dynamic_cast<BuiltInEffects::ExciterProcessor*> (&p);

                          if (live != nullptr)
                              live->setSettings (toSettings (v));

                          return live != nullptr;
                      },
                      [this, toSettings] (const EffectValues& v)
                      {
                          exciterSettings = toSettings (v);
                          runStep ({ "exciter", v, nullptr });
                      });
}

void MainComponent::showMultibandWidth()
{
    const auto& s = multibandWidthSettings;
    const auto toSettings = [] (const EffectValues& v)
    {
        return Multiband::Width { v.at ("lowCrossover"), v.at ("highCrossover"), { v.at ("low"), v.at ("mid"), v.at ("high") }, torq::roundToInt (v.at ("linearPhase")) == 1 };
    };
    const auto rate = engine.document.getSampleRate();

    showEffectDialog ("Multiband Stereo Width",
                      "The sound is split into lows, middle and highs at the two crossovers (24 dB an octave), and each band's width set on its "
                      "own: 0 % makes the band mono (its side taken out: the low band at 0 % is a mono low end), 100 % leaves it, and up to 200 % "
                      "doubles its side. What the channels share is never touched. The high crossover stays at least an octave above the low one. The band split is minimum phase to start: no delay, but it turns the phase, which can lift the peaks of a sound already at its ceiling (6 dB on a limited master). Linear phase splits with symmetric impulses instead, so the bands add back to the sound exactly as it was and its peaks hold, at the cost of 8,703 frames of delay when played live (181 ms at 48 kHz), as the linear-phase EQ.",
                      { { "lowCrossover", "Low crossover (Hz)", s.lowCrossover, 0, {}, 20, 10000, 1 }, { "highCrossover", "High crossover (Hz)", s.highCrossover, 0, {}, 40, 20000, 1 },
                        { "linearPhase", "Band split", s.linearPhase ? 1.0 : 0.0, 0, { "Minimum phase (no delay)", "Linear phase (peaks held)" } },
                        { "low", "Lows (%)", s.percent[0], 0, {}, 0, 200, 1 }, { "mid", "Middle (%)", s.percent[1], 0, {}, 0, 200, 1 },
                        { "high", "Highs (%)", s.percent[2], 0, {}, 0, 200, 1 } },
                      BuiltInEffects::multibandWidthId, PreviewOwner::multibandWidth,
                      [toSettings, rate] (const EffectValues& v) { return Multiband::isValid (toSettings (v), rate); },
                      "A setting is out of range: crossovers from 20 Hz to 20 kHz (below half the rate), the high one at least an octave above the low; widths 0 to 200 %.",
                      [] (const EffectValues&) { return std::make_unique<BuiltInEffects::MultibandWidthProcessor>(); },
                      [toSettings] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          auto* live = dynamic_cast<BuiltInEffects::MultibandWidthProcessor*> (&p);

                          if (live != nullptr)
                              live->setSettings (toSettings (v));

                          return live != nullptr;
                      },
                      [this, toSettings] (const EffectValues& v)
                      {
                          multibandWidthSettings = toSettings (v);
                          runStep ({ "multibandWidth", v, nullptr });
                      });
}

void MainComponent::showDeEsser()
{
    const auto& s = deEsserSettings;
    const auto toSettings = [] (const EffectValues& v)
    {
        return Multiband::DeEsser { v.at ("frequency"), v.at ("threshold"), v.at ("reduction"), torq::roundToInt (v.at ("mode")) == 1, torq::roundToInt (v.at ("linearPhase")) == 1 };
    };
    const auto rate = engine.document.getSampleRate();

    showEffectDialog ("De-esser",
                      "Whenever the highs above the frequency are louder than the threshold, they are turned down by however far they are over, "
                      "up to the reduction, within a millisecond, coming back over 60 ms. Turn down the high band alone (the rest of the voice "
                      "untouched) or the whole sound. Frequency 1 to 16 kHz, threshold -60 to 0 dB, reduction 0 to 24 dB. "
                      "Listen plays only what it takes out, to set the frequency and threshold by ear; OK always applies the result. The band split is minimum phase to start: no delay, but it turns the phase, which can lift the peaks of a sound already at its ceiling (6 dB on a limited master). Linear phase splits with symmetric impulses instead, so the bands add back to the sound exactly as it was and its peaks hold, at the cost of 8,703 frames of delay when played live (181 ms at 48 kHz), as the linear-phase EQ.",
                      { { "frequency", "Frequency (Hz)", s.frequency, 0, {}, 1000, 16000, 50 }, { "threshold", "Threshold (dB)", s.thresholdDb, 1, {}, -60, 0, 0.5 },
                        { "reduction", "Reduction (dB)", s.maxReductionDb, 1, {}, 0, 24, 0.5 },
                        { "mode", "Turn down", s.wholeSound ? 1.0 : 0.0, 0, { "The high band", "The whole sound" } },
                        { "linearPhase", "Band split", s.linearPhase ? 1.0 : 0.0, 0, { "Minimum phase (no delay)", "Linear phase (peaks held)" } },
                        { "listen", "Listen", 0.0, 0, { "To the result", "Only to what it takes out" } } },
                      BuiltInEffects::deEsserId, PreviewOwner::deEsser,
                      [toSettings, rate] (const EffectValues& v) { return Multiband::isValid (toSettings (v), rate); },
                      "A setting is out of range: frequency 1 to 16 kHz (below half the rate), threshold -60 to 0 dB, reduction 0 to 24 dB.",
                      [] (const EffectValues&) { return std::make_unique<BuiltInEffects::DeEsserProcessor>(); },
                      [toSettings] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          auto* live = dynamic_cast<BuiltInEffects::DeEsserProcessor*> (&p);

                          if (live != nullptr)
                          {
                              live->setSettings (toSettings (v));
                              *live->listen = torq::roundToInt (v.at ("listen")) == 1;
                          }

                          return live != nullptr;
                      },
                      [this, toSettings] (const EffectValues& v)
                      {
                          deEsserSettings = toSettings (v);
                          runStep ({ "deEsser", v, nullptr });
                      });
}

void MainComponent::showLimiter()
{
    const auto& s = limiterSettings;
    const auto toSettings = [] (const EffectValues& v)
    {
        return Dynamics::Limiter { v.at ("gain"), v.at ("ceiling"), v.at ("release"), v.at ("lookahead"), v.at ("peaks") > 0.5 };
    };

    showEffectDialog ("Limiter", "No sample comes out above the ceiling, or with true peaks, nothing between samples either. "
                                 "Gain before the limiter makes the audio louder into it. "
                                 "The gain starts falling the look-ahead time before each peak and recovers with the release time. "
                                 "Gain within 48 dB, ceiling -48 to 0 dBFS, release 1 to 5,000 ms, look-ahead 0.1 to 50 ms. "
                                 "The preview holds sample peaks.",
                      { { "gain", "Gain before (dB)", s.inputGainDb, 1, {}, -48, 48, 0.5 }, { "ceiling", "Ceiling (dBFS)", s.ceilingDb, 1, {}, -48, 0, 0.1 },
                        { "release", "Release (ms)", s.releaseMs, 0, {}, 1, 5000, 5 }, { "lookahead", "Look-ahead (ms)", s.lookaheadMs, 1, {}, 0.1, 50, 0.1 },
                        { "peaks", "Hold under the ceiling", s.truePeak ? 1.0 : 0.0, 0, { "Sample peaks", "True peaks (between samples)" } } },
                      BuiltInEffects::limiterId, PreviewOwner::limiter,
                      [toSettings] (const EffectValues& v) { return Dynamics::isValid (toSettings (v)); },
                      "A setting is out of range: gain within 48 dB, ceiling -48 to 0 dBFS, release 1 to 5,000 ms, look-ahead 0.1 to 50 ms.",
                      [toSettings] (const EffectValues& v) { return std::make_unique<BuiltInEffects::LimiterProcessor> (toSettings (v).lookaheadMs); },
                      [toSettings] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          // A limiter is made with its look-ahead; another look-ahead needs a new one.
                          const auto settings = toSettings (v);
                          auto* live = dynamic_cast<BuiltInEffects::LimiterProcessor*> (&p);

                          if (live == nullptr || ! torq::exactlyEqual (live->getSettings().lookaheadMs, settings.lookaheadMs))
                              return false;

                          live->setSettings (settings);
                          return true;
                      },
                      [this, toSettings] (const EffectValues& v)
                      {
                          limiterSettings = toSettings (v);
                          runStep ({ "limiter", v, nullptr });
                      },
                      nullptr, "Apply", {}, nullptr,
                      [toSettings] (torq::Graphics& g, torq::Rectangle<float> well, const EffectValues& v, bool bypassed)
                      {
                          const auto lim = toSettings (v);
                          const auto plot = well.reduced (8.0f, 6.0f);
                          const auto xForDb = [&] (double db) { return plot.getX() + (float) torq::jlimit (0.0, 1.0, (db + 48.0) / 48.0) * plot.getWidth(); };
                          const auto yForDb = [&] (double db) { return plot.getBottom() - (float) torq::jlimit (0.0, 1.0, (db + 48.0) / 48.0) * plot.getHeight(); };
                          const float dashes[] { 3.0f, 3.0f };

                          g.setColour (Theme::dimText.withAlpha (0.40f));
                          g.drawDashedLine ({ plot.getX(), plot.getBottom(), plot.getRight(), plot.getY() }, dashes, 2, 1.0f);

                          const auto cy = yForDb (lim.ceilingDb);
                          g.setColour (Theme::warn.withAlpha (0.65f));
                          g.drawDashedLine ({ plot.getX(), cy, plot.getRight(), cy }, dashes, 2, 1.0f);

                          torq::Path curve;
                          constexpr int pts = 80;
                          for (int i = 0; i <= pts; ++i)
                          {
                              const auto inDb = -48.0 + 48.0 * ((double) i / (double) pts);
                              const auto outDb = bypassed ? inDb : torq::jmin (lim.ceilingDb, inDb + lim.inputGainDb);
                              const auto px = xForDb (inDb), py = yForDb (outDb);
                              if (i == 0) curve.startNewSubPath (px, py);
                              else        curve.lineTo (px, py);
                          }

                          SoundControls::drawGlowingCurve (g, curve, bypassed ? Theme::dimText : Theme::accent, plot, true);

                          const auto mono = torq::Font (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 10.0f, torq::Font::bold));
                          g.setFont (mono);
                          g.setColour (Theme::dimText);
                          g.drawText (bypassed ? "BYPASSED" : "DRIVE " + torq::String (lim.inputGainDb >= 0.0 ? "+" : "") + torq::String (lim.inputGainDb, 1) + " dB",
                                      plot.toNearestInt(), torq::Justification::topLeft, false);
                          g.setColour (Theme::warn.withAlpha (0.90f));
                          g.drawText ("CEIL " + torq::String (lim.ceilingDb, 1) + " dBFS",
                                      plot.toNearestInt(), torq::Justification::topRight, false);
                      });
}

bool MainComponent::previewsFromStart()
{
    return ! multitrackMode && ! isRecording() && previewOwner == PreviewOwner::none && engine.getPlayer().isPlaying();
}

torq::Component::SafePointer<EffectDialog>
MainComponent::showEffectDialog (const torq::String& title, const torq::String& message, const std::vector<EffectField>& fields,
                                 const torq::String& presetKey, PreviewOwner owner,
                                 std::function<bool (const EffectValues&)> valid, const torq::String& invalidText,
                                 std::function<std::unique_ptr<torq::AudioPluginInstance> (const EffectValues&)> make,
                                 std::function<bool (torq::AudioPluginInstance&, const EffectValues&)> setLive,
                                 std::function<void (const EffectValues&)> apply,
                                 std::function<std::optional<EffectPreview::Request> (const EffectValues&)> rendered,
                                 const torq::String& applyText,
                                 const torq::String& extraText, std::function<void (const EffectValues&)> onExtra,
                                 std::function<void (torq::Graphics&, torq::Rectangle<float>, const EffectValues&, bool bypassed)> drawPreview)
{
    const auto live = make != nullptr && owner != PreviewOwner::none;
    auto dialog = std::make_unique<EffectDialog> (EffectDialog::Options { message, fields, presetKey, live || rendered != nullptr, applyText, extraText, std::move (drawPreview) });
    torq::Component::SafePointer<EffectDialog> safe (dialog.get());
    dialog->onExtra = std::move (onExtra);

    const auto previewEndedHere = [safe]
    {
        if (safe != nullptr)
            safe->setPreviewOn (false, torq::dontSendNotification);
    };

    // The live effect with the dialog's settings (the last valid ones while they are out of range);
    // a new one when setLive can't take the settings (the limiter's look-ahead).
    const auto updateLive = [this, owner, valid, make, setLive, safe, previewEndedHere] (const EffectValues& values)
    {
        if (safe == nullptr || ! safe->isPreviewOn())
        {
            if (previewOwner == owner)
                stopPreview();

            return;
        }

        if (! valid (values))
            return;

        if (auto* effect = previewEffectOf (owner); effect != nullptr && setLive (*effect, values))
            return;

        auto made = make (values);
        setLive (*made, values);
        startPreview (owner, std::move (made), previewEndedHere);

        if (previewOwner != owner)
            safe->setPreviewOn (false, torq::dontSendNotification);
    };

    // The effect processed with the settings once they settle; the last ones play meanwhile.
    const auto updateRendered = [this, valid, invalidText, rendered, safe, previewEndedHere] (const EffectValues& values)
    {
        if (safe == nullptr || ! safe->isPreviewOn())
        {
            if (previewOwner == PreviewOwner::rendered)
                stopPreview();

            if (safe != nullptr)
                safe->setStatus ({});

            return;
        }

        effectTexts = safe->getTexts();   // a generator's typed digits, as applying sees them
        const auto request = valid (values) ? rendered (values) : std::nullopt;
        effectTexts.clear();

        if (! request.has_value())
        {
            safe->setStatus (invalidText.isNotEmpty() ? invalidText : torq::String ("These settings can't be previewed."));
            return;
        }

        if (previewOwner == PreviewOwner::rendered && request->key == renderedKey)
            return;

        startRenderedPreview (*request, previewEndedHere, [safe] (const torq::String& text)
        {
            if (safe != nullptr)
                safe->setStatus (text);
        });
    };

    if (live)
    {
        dialog->onPreview = [updateLive, safe] (bool) { if (safe != nullptr) updateLive (safe->getValues()); };
        dialog->onChange = updateLive;
    }
    else if (rendered != nullptr)
    {
        dialog->onPreview = [updateRendered, safe] (bool) { if (safe != nullptr) updateRendered (safe->getValues()); };
        dialog->onSettled = updateRendered;
    }

    dialog->onBypass = [this] (bool bypassed) { setPreviewBypassed (bypassed); };
    dialog->onApply = [this, valid, invalidText, apply, title, safe] (const EffectValues& values)
    {
        previewEnded = {};
        stopPreview();
        effectTexts = safe != nullptr ? safe->getTexts() : std::map<torq::String, torq::String>();

        if (! valid (values))
        {
            torq::MessageManager::callAsync ([title, invalidText] { showError (title, invalidText); });
            return;
        }

        if (apply != nullptr)
            apply (values);

        effectTexts.clear();
    };
    dialog->onClose = [this]
    {
        previewEnded = {};
        stopPreview();
    };

    // Opened while the file plays, the dialog previews from the start, so its settings are heard
    // as they move (Preview off, the play underneath would go on unchanged).
    if (previewsFromStart())
        dialog->setPreviewOn (true, torq::sendNotification);

    EffectDialog::show (std::move (dialog), title, this);
    return safe;
}

void MainComponent::showSweptDelay (bool flanger)
{
    const auto& s = flanger ? flangerSettings : chorusSettings;
    const auto title = flanger ? torq::String ("Flanger") : torq::String ("Chorus");
    const auto toDelay = [] (const EffectValues& v)
    {
        return Modulation::Delay { v.at ("rate"), v.at ("delay"), v.at ("depth"), v.at ("feedback"), v.at ("mix"), v.at ("spread") };
    };
    const auto kind = flanger ? BuiltInEffects::SweptDelayProcessor::Kind::flanger : BuiltInEffects::SweptDelayProcessor::Kind::chorus;

    showEffectDialog (title,
                      torq::String (flanger ? "A very short delay, fed back on itself, sweeps a comb of notches through the sound. "
                                            : "A copy of the sound a few milliseconds late, its delay slowly swept, thickens it. ")
                          + "The delay moves between its shortest and that plus the depth at the rate; the second channel's sweep runs the spread behind. "
                            "Rate 0.01 to 10 Hz, delay and depth 0 to 50 ms, feedback -0.95 to 0.95, mix 0 to 100 %, spread 0 to 180 degrees.",
                      { { "rate", "Rate (Hz)", s.rateHz, 2, {}, 0.01, 10, 0.01 }, { "delay", "Delay (ms)", s.delayMs, 1, {}, 0, 50, 0.1 }, { "depth", "Depth (ms)", s.depthMs, 1, {}, 0, 50, 0.1 },
                        { "feedback", "Feedback (-0.95 to 0.95)", s.feedback, 2, {}, -0.95, 0.95, 0.01 }, { "mix", "Mix (%)", s.mixPercent, 0, {}, 0, 100, 1 },
                        { "spread", "Stereo spread (degrees)", s.spreadDegrees, 0, {}, 0, 180, 1 } },
                      flanger ? BuiltInEffects::flangerId : BuiltInEffects::chorusId, flanger ? PreviewOwner::flanger : PreviewOwner::chorus,
                      [toDelay] (const EffectValues& v) { return Modulation::isValid (toDelay (v)); },
                      "A setting is out of range: rate 0.01 to 10 Hz, delay and depth 0 to 50 ms, feedback -0.95 to 0.95, mix 0 to 100 %, spread 0 to 180 degrees.",
                      [kind] (const EffectValues&) { return std::make_unique<BuiltInEffects::SweptDelayProcessor> (kind); },
                      [toDelay] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          auto* d = dynamic_cast<BuiltInEffects::SweptDelayProcessor*> (&p);

                          if (d != nullptr)
                              d->setSettings (toDelay (v));

                          return d != nullptr;
                      },
                      [this, flanger, toDelay, title] (const EffectValues& v)
                      {
                          const auto settings = toDelay (v);
                          (flanger ? flangerSettings : chorusSettings) = settings;
                          runStep ({ flanger ? "flanger" : "chorus", v, nullptr });
                      });
}

void MainComponent::showPhaser()
{
    const auto& s = phaserSettings;
    const auto toPhaser = [] (const EffectValues& v)
    {
        return Modulation::Phaser { v.at ("rate"), v.at ("low"), v.at ("high"), 2 * ((int) std::lround (v.at ("stages")) + 1),
                                    v.at ("feedback"), v.at ("mix"), v.at ("spread") };
    };

    showEffectDialog ("Phaser",
                      "A chain of all-pass filters, swept between the low and high frequencies at the rate and mixed with the sound, "
                      "sweeps notches through it (one for every two stages; deepest at a 50 % mix). The second channel's sweep runs the spread behind. "
                      "Rate 0.01 to 10 Hz, frequencies 20 Hz to 20 kHz (low up to high), 2 to 12 stages, feedback -0.95 to 0.95, mix 0 to 100 %, spread 0 to 180 degrees.",
                      { { "rate", "Rate (Hz)", s.rateHz, 2, {}, 0.01, 10, 0.01 }, { "low", "Low frequency (Hz)", s.lowHz, 0, {}, 20, 20000, 10 }, { "high", "High frequency (Hz)", s.highHz, 0, {}, 20, 20000, 10 },
                        { "stages", "Stages", (double) (s.stages / 2 - 1), 0, { "2", "4", "6", "8", "10", "12" } }, { "feedback", "Feedback (-0.95 to 0.95)", s.feedback, 2, {}, -0.95, 0.95, 0.01 },
                        { "mix", "Mix (%)", s.mixPercent, 0, {}, 0, 100, 1 }, { "spread", "Stereo spread (degrees)", s.spreadDegrees, 0, {}, 0, 180, 1 } },
                      BuiltInEffects::phaserId, PreviewOwner::phaser,
                      [toPhaser] (const EffectValues& v) { return Modulation::isValid (toPhaser (v)); },
                      "A setting is out of range: rate 0.01 to 10 Hz, frequencies 20 Hz to 20 kHz with the low one no higher than the high, "
                      "feedback -0.95 to 0.95, mix 0 to 100 %, spread 0 to 180 degrees.",
                      [] (const EffectValues&) { return std::make_unique<BuiltInEffects::PhaserProcessor>(); },
                      [toPhaser] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          auto* ph = dynamic_cast<BuiltInEffects::PhaserProcessor*> (&p);

                          if (ph != nullptr)
                              ph->setSettings (toPhaser (v));

                          return ph != nullptr;
                      },
                      [this, toPhaser] (const EffectValues& v)
                      {
                          phaserSettings = toPhaser (v);
                          runStep ({ "phaser", v, nullptr });
                      });
}

void MainComponent::showReverb()
{
    const auto& s = reverbSettings;
    const auto toSettings = [] (const EffectValues& v)
    {
        return RoomReverb::Settings { v.at ("preDelay"), v.at ("decay"), v.at ("size"), v.at ("damping"), v.at ("width"), v.at ("mix") };
    };

    showEffectDialog ("Reverb",
                      "The sound rings on as in a room, falling 60 dB over the decay time after the pre-delay, and carries on past the "
                      "selection (added to what follows) for the pre-delay plus the decay. Size scales the room; damping takes the highs away "
                      "faster; width spreads the reverb across the sides. Pre-delay 0 to 200 ms, decay 0.1 to 20 s, size 50 to 150 %, "
                      "damping, width and mix 0 to 100 %.",
                      { { "preDelay", "Pre-delay (ms)", s.preDelayMs, 0, {}, 0, 200, 1 }, { "decay", "Decay (s)", s.decaySeconds, 2, {}, 0.1, 20, 0.05 }, { "size", "Size (%)", s.sizePercent, 0, {}, 50, 150, 1 },
                        { "damping", "Damping (%)", s.dampingPercent, 0, {}, 0, 100, 1 }, { "width", "Width (%)", s.widthPercent, 0, {}, 0, 100, 1 }, { "mix", "Mix (%)", s.mixPercent, 0, {}, 0, 100, 1 } },
                      BuiltInEffects::reverbId, PreviewOwner::reverb,
                      [toSettings] (const EffectValues& v) { return RoomReverb::isValid (toSettings (v)); },
                      "A setting is out of range: pre-delay 0 to 200 ms, decay 0.1 to 20 s, size 50 to 150 %, damping, width and mix 0 to 100 %.",
                      [] (const EffectValues&) { return std::make_unique<BuiltInEffects::ReverbProcessor>(); },
                      [toSettings] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          auto* r = dynamic_cast<BuiltInEffects::ReverbProcessor*> (&p);

                          if (r != nullptr)
                              r->setSettings (toSettings (v));

                          return r != nullptr;
                      },
                      [this, toSettings] (const EffectValues& v)
                      {
                          reverbSettings = toSettings (v);
                          runStep ({ "reverb", v, nullptr });
                      });
}

void MainComponent::showConvolutionReverb()
{
    chooser = std::make_unique<torq::FileChooser> ("Choose an impulse response", lastImpulseFile, "*.wav;*.aif;*.aiff;*.flac");
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
                          {
                              const auto file = fc.getResult();

                              if (! file.existsAsFile())
                                  return;

                              torq::String error;
                              auto impulse = Convolver::read (file, engine.formatManager, error);

                              if (error.isNotEmpty())
                              {
                                  showError ("Convolution Reverb", error);
                                  return;
                              }

                              lastImpulseFile = file;
                              showConvolutionDialog (std::make_shared<const Convolver::Impulse> (std::move (impulse)));
                          });
}

void MainComponent::showConvolutionDialog (std::shared_ptr<const Convolver::Impulse> impulse)
{
    const auto seconds = impulse->samples.getNumSamples() / impulse->sampleRate;

    showEffectDialog ("Convolution Reverb",
                      "The sound convolved with " + impulse->name.quoted() + " (" + torq::String (seconds, 2) + " s, "
                          + (impulse->samples.getNumChannels() == 1 ? "mono" : "stereo") + "), scaled so noise comes out about as loud, "
                          "ringing on past the selection (added to what follows) for the impulse's length. Mix 0 to 100 %.",
                      { { "mix", "Mix (%)", convolutionMix, 0, {}, 0, 100, 1 } },
                      BuiltInEffects::convolutionId, PreviewOwner::convolution,
                      [] (const EffectValues& v) { return v.at ("mix") >= 0.0 && v.at ("mix") <= 100.0; },
                      "The mix must be from 0 to 100 %.",
                      [impulse] (const EffectValues&)
                      {
                          auto c = std::make_unique<BuiltInEffects::ConvolutionProcessor>();
                          c->setImpulse (*impulse);
                          return c;
                      },
                      [] (torq::AudioPluginInstance& p, const EffectValues& v)
                      {
                          auto* c = dynamic_cast<BuiltInEffects::ConvolutionProcessor*> (&p);

                          if (c != nullptr)
                              BuiltInEffects::setExactly (*c->mix, (float) v.at ("mix"));

                          return c != nullptr;
                      },
                      [this, impulse] (const EffectValues& v)
                      {
                          convolutionMix = v.at ("mix");
                          const auto r = selectionOrAll();

                          if (auto next = Convolver::apply (*engine.document.getSnapshot(), r.getStart(), r.getEnd(), engine.document.getSampleRate(), *impulse, convolutionMix))
                              applyEdit (std::move (next), "Convolution Reverb", waveform.getSelection());
                      });
}

void MainComponent::showAbout()
{
    const auto version = BuildStamp::describe (torq::TorqApplication::getInstance() != nullptr ? torq::TorqApplication::getInstance()->getApplicationVersion() : torq::String());
    // The text laid out at a set width (the window sized to it), its last line the address,
    // which copies itself when clicked.
    auto* box = new torq::AlertWindow ("About Torqwave", {}, torq::MessageBoxIconType::NoIcon, this);
    const torq::String address ("bc1qtxtm7jquj97c9lcsvcm47kfcfszya47f6vueu5");
    auto* text = new CopyLine ("Torqwave " + version + "\n"
              "Copyright (C) 2026 BobClawblaw\n\n"
              "An audio editor for macOS 13 or later (Apple silicon and Intel), 64-bit Windows 10 or later and 64-bit Linux.\n\n"
              "This program is free software: you can redistribute it and/or modify it under the terms of the "
              "GNU Affero General Public License, version 3, as published by the Free Software Foundation.\n\n"
              "It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied "
              "warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the licence for more details: "
             #if TORQ_WINDOWS
              "LICENSE.txt beside Torqwave.exe, or https://www.gnu.org/licenses/agpl-3.0.html\n\n"
             #elif TORQ_LINUX
              "LICENSE.txt beside the Torqwave program, or https://www.gnu.org/licenses/agpl-3.0.html\n\n"
             #else
              "LICENSE.txt in the disk image, or https://www.gnu.org/licenses/agpl-3.0.html\n\n"
             #endif
              "Source code: https://github.com/BobClawblaw/torqwave\n\n"
              "Built with JUCE (under the AGPLv3), the LAME MP3 encoder (LGPL 2 or later), Signalsmith Stretch and Signalsmith Linear "
              "(MIT licence), and the Universal Category System's list, v8.2.1 (public domain).\n\n"
              "If Torqwave proves useful in your work, a Bitcoin donation is appreciated:", address, 480);
    box->addCustomComponent (text);
    box->addButton ("OK", 0, torq::KeyPress (torq::KeyPress::returnKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([text] (int) { delete text; }), true);
}

void MainComponent::showGraphicEq (int numBands)
{
    auto& remembered = numBands == 31 ? graphicEq31Gains : graphicEq10Gains;
    const auto title = "Graphic EQ (" + torq::String (numBands) + " Bands)";
    auto* box = new torq::AlertWindow (title, "Each slider boosts or cuts a band around its frequency by up to 12 dB, "
                                              "as wide as the spacing; neighbouring bands overlap, so moving several together adds up. "
                                              "Double-click a slider for 0 dB.",
                                       torq::MessageBoxIconType::NoIcon, this);
    auto panel = std::make_shared<GraphicEq::Panel> (numBands);
    panel->setGains (remembered);
    box->addCustomComponent (panel.get());

    auto preview = std::make_shared<torq::ToggleButton> ("Preview on the selection");
    preview->setSize (260, 24);
    box->addCustomComponent (preview.get());

    // The live graphic EQ with the sliders' gains, on the selection over and over.
    const auto update = [this, numBands, p = panel.get(), toggle = preview.get()]
    {
        if (! toggle->getToggleState())
        {
            if (previewOwner == PreviewOwner::graphicEq)
                stopPreview();

            return;
        }

        if (auto* live = dynamic_cast<BuiltInEffects::GraphicEqProcessor*> (previewEffectOf (PreviewOwner::graphicEq)))
        {
            live->setGains (p->getGains());
            return;
        }

        auto made = std::make_unique<BuiltInEffects::GraphicEqProcessor> (numBands);
        made->setGains (p->getGains());
        startPreview (PreviewOwner::graphicEq, std::move (made), [toggle] { toggle->setToggleState (false, torq::dontSendNotification); });

        if (previewOwner != PreviewOwner::graphicEq)
            toggle->setToggleState (false, torq::dontSendNotification);
    };
    preview->onClick = update;
    panel->onChange = update;

    if (previewsFromStart())   // opened while the file plays: heard from the start
    {
        preview->setToggleState (true, torq::dontSendNotification);
        update();
    }

    // Presets under the live effect's IDs (band1 ... bandN), shared with it.
    auto presets = std::make_shared<EffectPresets::Bar> (EffectPresets::userStore(), numBands == 31 ? BuiltInEffects::graphicEq31Id : BuiltInEffects::graphicEq10Id,
                                                         [p = panel.get()]
                                                         {
                                                             EffectPresets::Values v;
                                                             const auto g = p->getGains();

                                                             for (size_t i = 0; i < g.size(); ++i)
                                                                 v["band" + torq::String ((int) i + 1)] = g[i];

                                                             return v;
                                                         },
                                                         [p = panel.get(), update] (const EffectPresets::Values& v)
                                                         {
                                                             auto g = p->getGains();

                                                             for (size_t i = 0; i < g.size(); ++i)
                                                                 if (const auto f = v.find ("band" + torq::String ((int) i + 1)); f != v.end() && std::isfinite (f->second))
                                                                     g[i] = f->second;

                                                             p->setGains (g);
                                                             update();
                                                         });
    box->addCustomComponent (presets.get());
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, numBands, title, panel, preview, presets] (int result)
    {
        if (previewOwner == PreviewOwner::graphicEq)
            stopPreview();

        if (result != 1)
            return;

        const auto gains = panel->getGains();
        (numBands == 31 ? graphicEq31Gains : graphicEq10Gains) = gains;
        const auto r = selectionOrAll();

        if (auto next = GraphicEq::apply (*engine.document.getSnapshot(), r.getStart(), r.getEnd(), engine.document.getSampleRate(), gains))
            applyEdit (std::move (next), title, waveform.getSelection());
    }), true);
}

void MainComponent::showTremolo()
{
    showEffectDialog ("Tremolo", "The level dips by the depth and comes back this many times a second, starting at full level.",
                      { { "rate", "Rate (Hz)", tremoloRateHz, 2, {}, 0.1, 50.0, 0.1 },
                        { "depth", "Depth (%)", (double) tremoloDepthPercent, 0, {}, 0.0, 100.0, 1.0 } },
                      "torqwave:tremolo", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this] (const EffectValues& v)
                      {
                          tremoloRateHz = v.at ("rate");
                          tremoloDepthPercent = torq::roundToInt (v.at ("depth"));
                          runStep ({ "tremolo", v, nullptr });
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "tremolo", v, nullptr }); });
}

void MainComponent::showGainRamp()
{
    // The ramp spans the whole selection, so the preview processes all of it.
    showEffectDialog ("Gain Ramp", "The gain moves evenly in decibels from the first level at the start of the selection "
                                   "to the second at its end.",
                      { { "from", "Start (dB)", rampFromDb, 1, {}, -96.0, 24.0, 0.5 }, { "to", "End (dB)", rampToDb, 1, {}, -96.0, 24.0, 0.5 } },
                      "torqwave:gain-ramp", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this] (const EffectValues& v)
                      {
                          rampFromDb = (float) v.at ("from");
                          rampToDb = (float) v.at ("to");
                          const auto sel = waveform.getSelection();

                          if (! sel.isEmpty())
                              applyEdit (AudioEdits::gainRamp (*engine.document.getSnapshot(), sel.getStart(), sel.getEnd(), rampFromDb, rampToDb), "Gain Ramp", sel);
                      },
                      [] (const EffectValues& v)
                      {
                          const auto from = (float) v.at ("from"), to = (float) v.at ("to");
                          return std::optional<EffectPreview::Request> ({ "gainRamp " + torq::String (from, 3) + " " + torq::String (to, 3),
                              [from, to] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double, const std::function<bool (float)>&)
                              {
                                  return EffectPreview::Rendered { AudioEdits::gainRamp (*audio, start, end, from, to), start, end, {} };
                              }, true });
                      });
}

void MainComponent::showFadeEdges (bool eachRegion)
{
    const auto title = torq::String (eachRegion ? "Fade Each Region" : "Fade Selection Edges");
    const auto what = torq::String (eachRegion ? "Every region" : "The selection");
    const auto rate = engine.document.getSampleRate();
    const auto framesOf = [rate] (const EffectValues& v) { return (torq::int64) std::llround (v.at ("ms") / 1000.0 * rate); };

    showEffectDialog (title, what + " fades in over this many milliseconds at its start and out over as many at its end "
                                    "(each at most half its length), with the fade shape chosen in Effects.",
                      { { "ms", "Fade (ms)", edgeFadeMs, 1, {}, 0.1, 10000.0, 5.0 } },
                      "torqwave:fade-edges", PreviewOwner::none,
                      [framesOf] (const EffectValues& v) { return framesOf (v) > 0; }, "The fade must be at least one frame.", nullptr, nullptr,
                      [this, title, eachRegion, framesOf] (const EffectValues& v)
                      {
                          const auto sel = waveform.getSelection();
                          const auto fade = framesOf (v);

                          if (eachRegion)
                          {
                              auto skipped = 0;

                              if (auto next = AudioEdits::fadeRegions (*engine.document.getSnapshot(), engine.document.getMarkers(), fade, fadeShape, skipped))
                              {
                                  edgeFadeMs = v.at ("ms");
                                  applyEdit (std::move (next), title, sel);
                              }

                              if (skipped > 0)
                                  showError (title, torq::String (skipped) + (skipped == 1 ? " region was" : " regions were")
                                                        + " left as they were: one frame long, or overlapping a region before.");

                              return;
                          }

                          if (auto next = AudioEdits::fadeEdges (*engine.document.getSnapshot(), sel.getStart(), sel.getEnd(), fade, fadeShape))
                          {
                              edgeFadeMs = v.at ("ms");
                              applyEdit (std::move (next), "Fade Selection Edges", sel);
                          }
                          else
                          {
                              showError ("Fade Selection Edges", "The fade must be at least one frame, and the selection at least two frames long.");
                          }
                      },
                      [eachRegion, framesOf, shape = fadeShape, markers = engine.document.getMarkers()] (const EffectValues& v)
                      {
                          // The fades reach from the range's ends (or every region's), so the preview processes all of it.
                          const auto fade = framesOf (v);
                          return std::optional<EffectPreview::Request> ({ "fade " + torq::String (fade),
                              [eachRegion, fade, shape, markers] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double, const std::function<bool (float)>&)
                              {
                                  auto skipped = 0;
                                  return EffectPreview::Rendered { eachRegion ? AudioEdits::fadeRegions (*audio, markers, fade, shape, skipped)
                                                                              : AudioEdits::fadeEdges (*audio, start, end, fade, shape),
                                                                   start, end, {} };
                              }, true });
                      });
}

void MainComponent::applyFade (bool out)
{
    const auto r = waveform.getSelection();

    if (! r.isEmpty())
        applyEdit ((out ? AudioEdits::fadeOut : AudioEdits::fadeIn) (*engine.document.getSnapshot(), r.getStart(), r.getEnd(), fadeShape),
                   out ? "Fade Out" : "Fade In", r);
}

void MainComponent::convertChannels (int numChannels)
{
    auto& doc = engine.document;

    if (doc.hasAudio() && doc.getNumChannels() != numChannels)
        runStep ({ numChannels == 1 ? "mono" : "stereo", {}, nullptr });
}

void MainComponent::selectBetweenMarkers()
{
    if (multitrackMode)
    {
        multitrack.selectBetweenMarkers();
        return;
    }

    const auto& doc = engine.document;

    if (const auto span = MarkerEdits::spanAround (doc.getMarkers(), waveform.getCursor(), doc.getSnapshot()->getNumFrames()))
        waveform.setSelection (*span);
}

void MainComponent::showMarkersAtIntervals()
{
    auto* box = new torq::AlertWindow ("Add Markers at Intervals", "A marker every so many seconds (30) or minutes and seconds (1:30), "
                                       "through the selection or all of it. At most " + torq::String (MarkerEdits::maxIntervalMarkers) + ".",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("step", "30");
    box->addButton ("Add", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        if (result != 1)
            return;

        const auto rate = multitrackMode ? engine.session.getSampleRate() : engine.document.getSampleRate();
        const auto step = TimeEntry::parse (box->getTextEditorContents ("step"), rate, nullptr);
        auto added = 0;

        if (step && *step > 0)
        {
            if (multitrackMode)
            {
                added = multitrack.addMarkersAtIntervals (*step);
            }
            else
            {
                auto& doc = engine.document;
                auto markers = doc.getMarkers();
                added = MarkerEdits::addAtIntervals (markers, selectionOrAll(), *step);

                if (added > 0)
                    doc.setMarkers (std::move (markers), "Add " + torq::String (added) + (added == 1 ? " Marker" : " Markers"));
            }
        }

        if (added == 0)
            showError ("Add Markers at Intervals", "No markers were added: the interval must be a time more than 0, give at most "
                                                       + torq::String (MarkerEdits::maxIntervalMarkers) + " markers, and reach a frame without one.");
    }), true);
}

void MainComponent::showRenameMarkers()
{
    auto* box = new torq::AlertWindow ("Rename Markers in Sequence", "Every marker and region, in time order, gets this name and a number: Take 01, Take 02, ...",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("base", "Take");
    box->addButton ("Rename", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box] (int result)
    {
        if (result != 1)
            return;

        const auto base = box->getTextEditorContents ("base");

        if (multitrackMode)
        {
            multitrack.renameMarkersInSequence (base);
            return;
        }

        auto& doc = engine.document;
        auto markers = doc.getMarkers();

        if (MarkerEdits::renameInSequence (markers, base) && markers != doc.getMarkers())
            doc.setMarkers (std::move (markers), "Rename Markers");
    }), true);
}

void MainComponent::regionsFromMarkers()
{
    if (multitrackMode)
    {
        multitrack.regionsFromMarkers();
        return;
    }

    auto& doc = engine.document;
    auto markers = doc.getMarkers();

    if (MarkerEdits::regionsFromPoints (markers, doc.getNumFrames()) > 0)
        doc.setMarkers (std::move (markers), "Regions from Markers");
}

Markers MainComponent::markersShown() const
{
    return multitrackMode ? engine.session.getState()->markers : engine.document.getMarkers();
}

void MainComponent::selectAdjacentRegion (bool forwards)
{
    if (multitrackMode)
    {
        multitrack.selectAdjacentRegion (forwards);
        return;
    }

    const auto sel = waveform.getSelection();

    if (const auto region = MarkerEdits::adjacentRegion (engine.document.getMarkers(), sel.isEmpty() ? waveform.getCursor() : sel.getStart(), forwards))
    {
        waveform.setSelection (*region);
        waveform.showFrame (region->getStart());
    }
}

void MainComponent::loopRegion()
{
    if (isRecording())
        return;

    const auto cursor = multitrackMode ? multitrack.getCursor() : waveform.getCursor();
    const auto region = MarkerEdits::regionAt (markersShown(), cursor);

    if (! region)
    {
        showError ("Loop Region", "The cursor is not in a region.");
        return;
    }

    if (multitrackMode)
        multitrack.setTimeSelection (*region);
    else
        waveform.setSelection (*region);

    if (! loopPlayback)
    {
        loopPlayback = true;
        appProperties.getUserSettings()->setValue (loopPlaybackKey, loopPlayback);
    }

    // Start again from the region's start, whatever was playing.
    if (engine.getPlayer().isPlaying())
        togglePlay();

    updatePlaybackLoop();
    togglePlay();
    commands.commandStatusChanged();
}

void MainComponent::selectRegionAtCursor()
{
    if (multitrackMode)
        multitrack.selectRegionAtCursor();
    else if (const auto region = MarkerEdits::regionAt (engine.document.getMarkers(), waveform.getCursor()))
        waveform.setSelection (*region);
}

void MainComponent::copy()
{
    const auto sel = waveform.getSelection();

    if (! sel.isEmpty())
        clipboard = AudioEdits::copy (*engine.document.getSnapshot(), sel.getStart(), sel.getEnd(), engine.document.getSampleRate());

    commands.commandStatusChanged();
}

void MainComponent::cut()
{
    const auto sel = waveform.getSelection();

    if (sel.isEmpty())
        return;

    copy();
    applyEdit (AudioEdits::remove (*engine.document.getSnapshot(), sel.getStart(), sel.getEnd()), "Cut", { sel.getStart(), sel.getStart() },
               MarkerEdits::afterReplace (engine.document.getMarkers(), sel.getStart(), sel.getEnd(), 0));
}

void MainComponent::paste (PasteMode mode)
{
    if (clipboard.isEmpty())
        return;

    auto& doc = engine.document;

    if (doc.hasAudio() && ! torq::exactlyEqual (clipboard.sampleRate, doc.getSampleRate()))
    {
        // Convert a copy of the clipboard to this file's rate first, then paste it.
        if (backgroundJob != nullptr)
            return;

        auto converted = std::make_shared<AudioClip>();
        const auto source = clipboard;
        const auto rate = doc.getSampleRate();
        const auto version = doc.getVersion();

        backgroundJob = std::make_unique<BackgroundJob> (*this, "Converting the clipboard to " + torq::String (rate / 1000.0, 1) + " kHz...",
            [converted, source, rate] (const std::function<bool (float)>& progress)
            {
                *converted = SampleRateConverter::convert (source, rate, progress);
                return converted->numChannels > 0;
            },
            [this, converted, version, mode]
            {
                if (engine.document.getVersion() != version)
                    showError ("Paste", "The audio changed while the clipboard was converted, so nothing was pasted.");
                else
                    pasteClip (*converted, mode);
            });
        backgroundJob->launchThread();
        return;
    }

    pasteClip (clipboard, mode);
}

void MainComponent::pasteClip (const AudioClip& clip, PasteMode mode)
{
    auto& doc = engine.document;
    auto sel = waveform.getSelection();

    if (mode == PasteMode::fill)
    {
        if (auto next = AudioEdits::fillWithClip (*doc.getSnapshot(), sel.getStart(), sel.getEnd(), clip))
            applyEdit (std::move (next), "Paste to Fill Selection", sel);
        else if (! sel.isEmpty())
            showError ("Paste to Fill Selection", "The clipboard is too short to fill this selection: it would take more than "
                                                   + torq::String (AudioEdits::maxFillCopies) + " copies.");

        return;
    }

    if (mode == PasteMode::mix)
    {
        const auto at = sel.isEmpty() ? waveform.getCursor() : sel.getStart();

        if (auto next = AudioEdits::mixClip (*doc.getSnapshot(), at, clip))
            applyEdit (std::move (next), "Paste Mix", { at, at + clip.getNumFrames() });
        else
            showError ("Paste Mix", "The clipboard is too long to mix in one pass.");

        return;
    }

    if (sel.isEmpty())
        sel = { waveform.getCursor(), waveform.getCursor() };

    applyEdit (AudioEdits::replaceWithClip (*doc.getSnapshot(), sel.getStart(), sel.getEnd(), clip),
               "Paste", { sel.getStart(), sel.getStart() + clip.getNumFrames() },
               MarkerEdits::afterReplace (doc.getMarkers(), sel.getStart(), sel.getEnd(), clip.getNumFrames()));
}

void MainComponent::deleteSelection()
{
    const auto sel = waveform.getSelection();

    // With a box, lasso or brush selection in the spectrogram, Delete removes what is inside it
    // (as Remove Frequencies does), keeping the file's length; a plain selection takes its time out.
    if (! waveform.getSpectralShape().isEmpty() || (! sel.isEmpty() && ! waveform.getSpectralBand().isEmpty()))
    {
        applySpectral (-std::numeric_limits<float>::infinity());
        return;
    }

    if (! sel.isEmpty())
        applyEdit (AudioEdits::remove (*engine.document.getSnapshot(), sel.getStart(), sel.getEnd()), "Delete", { sel.getStart(), sel.getStart() },
                   MarkerEdits::afterReplace (engine.document.getMarkers(), sel.getStart(), sel.getEnd(), 0));
}

void MainComponent::cropToSelection()
{
    const auto sel = waveform.getSelection();

    if (! sel.isEmpty())
        applyEdit (AudioEdits::crop (*engine.document.getSnapshot(), sel.getStart(), sel.getEnd()), "Crop", { 0, sel.getLength() },
                   MarkerEdits::afterCrop (engine.document.getMarkers(), sel.getStart(), sel.getEnd()));
}

//==============================================================================
void MainComponent::askForDecibels (const torq::String& title, const torq::String& label, float initial, double min, double max,
                                    const torq::String& presetKey, std::function<void (float)> onOk,
                                    std::function<std::optional<EffectPreview::Request> (float)> rendered)
{
    showEffectDialog (title, {}, { { "db", label, torq::jlimit (min, max, (double) initial), 1, {}, min, max, 0.5 } },
                      presetKey, PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [onOk] (const EffectValues& v) { onOk ((float) v.at ("db")); },
                      rendered == nullptr ? std::function<std::optional<EffectPreview::Request> (const EffectValues&)>()
                                          : [rendered] (const EffectValues& v) { return rendered ((float) v.at ("db")); });
}

void MainComponent::applyGain()
{
    if (multitrackMode)
    {
        const auto state = engine.session.getState();
        const auto where = state->findClip (multitrack.getSelectedClip());

        if (! where.has_value())
            return;

        const auto clipId = multitrack.getSelectedClip();
        askForDecibels ("Clip Gain", "Gain (dB)", state->tracks[(size_t) where->first].clips[(size_t) where->second].gainDb,
                        SessionClip::minGainDb, SessionClip::maxGainDb, {}, [this, clipId] (float db)
        {
            auto next = *engine.session.getState();

            if (SessionEdits::setClipGain (next, clipId, db))
                engine.session.apply (std::move (next), "Clip Gain");
        });
        return;
    }

    showEffectDialog ("Gain", "Raises or lowers the selection, or the whole file, by this many decibels.",
                      { { "db", "Gain (dB)", 0.0, 1, {}, -48.0, 48.0, 0.5 } },
                      "torqwave:gain", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this] (const EffectValues& v) { runStep ({ "gain", v, nullptr }); },
                      [this] (const EffectValues& v) { return previewOf ({ "gain", v, nullptr }); });
}

void MainComponent::applyNormalize()
{
    if (multitrackMode)
    {
        const auto clipId = multitrack.getSelectedClip();
        askForDecibels ("Normalize Clip", "Peak level (dBFS)", -0.1f, -48.0, 0.0, "torqwave:normalize-regions", [this, clipId] (float db)
        {
            auto next = *engine.session.getState();

            if (! next.findClip (clipId).has_value())
                return;

            if (SessionEdits::normalizeClip (next, clipId, torq::jmin (db, 0.0f)))
                engine.session.apply (std::move (next), "Normalize Clip");
            else
                showError ("Normalize Clip", "The clip is silent.");
        });
        return;
    }

    // Its peak is found across the whole selection, so the preview processes all of it.
    const auto toStep = [] (const EffectValues& v)
    {
        return Sequences::Step { "normalize", { { "db", torq::jmin (v.at ("db"), 0.0) }, { "apart", v.count ("apart") > 0 ? v.at ("apart") : 0.0 } }, nullptr };
    };

    std::vector<EffectField> fields { { "db", "Peak level (dBFS)", -0.1, 2, {}, -48.0, 0.0, 0.1 } };

    if (engine.document.getNumChannels() > 1)
        fields.push_back ({ "apart", "Channels", normalizeChannelsApart ? 1.0 : 0.0, 0, { "All together", "Each on its own" } });

    showEffectDialog ("Normalize", "Raises or lowers the selection, or the whole file, so its highest peak reaches the level; with "
                                   "Each on its own, each channel's peak does.",
                      fields, "torqwave:normalize", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, toStep] (const EffectValues& v)
                      {
                          const auto step = toStep (v);
                          normalizeChannelsApart = step.values.at ("apart") > 0.5;

                          if (runStep (step).snapshot == nullptr)
                              showError ("Normalize", "The selection is silent.");
                      },
                      [this, toStep] (const EffectValues& v) { return previewOf (toStep (v), true); });
}

void MainComponent::measureLoudness (std::function<void (const Loudness::Result&, torq::Range<torq::int64>)> done)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr || doc.getNumFrames() == 0)
        return;

    auto result = std::make_shared<Loudness::Result>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Measuring loudness...",
        [result, snapshot, rate, range] (const std::function<bool (float)>& progress)
        {
            const auto r = Loudness::measure (*snapshot, range.getStart(), range.getEnd(), rate, progress);

            if (r.has_value())
                *result = *r;

            return r.has_value();
        },
        [this, result, range, version, done]
        {
            if (engine.document.getVersion() != version)
                showError ("Loudness", "The audio changed while it was measured, so the result was discarded.");
            else
                done (*result, range);
        });
    backgroundJob->launchThread();
}

void MainComponent::showLoudness()
{
    measureLoudness ([this] (const Loudness::Result& r, torq::Range<torq::int64> range)
    {
        const auto whole = range.getLength() == engine.document.getNumFrames();
        const auto rows = torq::StringArray {
            "Integrated loudness:   " + Loudness::format (r.integrated, "LUFS"),
            "Loudness range:        " + torq::String (r.range, 1) + " LU",
            "Max momentary:         " + Loudness::format (r.maxMomentary, "LUFS"),
            "Max short-term:        " + Loudness::format (r.maxShortTerm, "LUFS"),
            "True peak:             " + Loudness::format (r.truePeak, "dBTP"),
            "Sample peak:           " + Loudness::format (r.samplePeak, "dBFS"),
        };

        auto all = rows;
        const auto levels = AudioEdits::channelLevels (*engine.document.getSnapshot(), range.getStart(), range.getEnd());
        const auto db = [] (double gain) { return gain > 0.0 ? torq::String (torq::Decibels::gainToDecibels (gain), 2) + " dB" : torq::String ("-inf dB"); };

        for (size_t ch = 0; ch < levels.size(); ++ch)
        {
            const auto label = levels.size() == 2 ? torq::String (ch == 0 ? "Left" : "Right") : "Channel " + torq::String ((int) ch + 1);
            all.add ({});
            all.add (label + " peak:" + torq::String::repeatedString (" ", torq::jmax (1, 17 - label.length())) + db (levels[ch].peak));
            all.add (label + " RMS:" + torq::String::repeatedString (" ", torq::jmax (1, 18 - label.length())) + db (levels[ch].rms));
            all.add (label + " DC offset:" + torq::String::repeatedString (" ", torq::jmax (1, 12 - label.length()))
                     + torq::String (levels[ch].mean * 100.0, 4) + " %");
        }

        auto* box = new torq::AlertWindow ("Loudness Statistics",
                                           (whole ? torq::String ("Whole file") : torq::String ("Selection")) + ", "
                                               + formatTime (range.getLength(), engine.document.getSampleRate())
                                               + ". EBU R128 / ITU-R BS.1770-4.",
                                           torq::MessageBoxIconType::NoIcon, this);
        auto* text = new torq::TextEditor();
        text->setMultiLine (true);
        text->setReadOnly (true);
        text->setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 14.0f, torq::Font::plain));
        if (const auto correlation = AudioEdits::stereoCorrelation (*engine.document.getSnapshot(), range.getStart(), range.getEnd()))
        {
            all.add ({});
            all.add ("Stereo correlation:    " + torq::String (*correlation >= 0.0 ? "+" : "") + torq::String (*correlation, 3));
        }

        text->setText (all.joinIntoString ("\n"));
        text->setSize (360, 150 + 72 * (int) levels.size());
        box->addCustomComponent (text);
        box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
        box->enterModalState (true, torq::ModalCallbackFunction::create ([text] (int) { delete text; }), true);
    });
}

void MainComponent::askForLoudnessTarget()
{
    auto* settings = appProperties.getUserSettings();

    // The loudness is measured across the whole selection, so the preview processes all of it.
    showEffectDialog ("Match Loudness",
                      "Common targets: EBU R128 -23, ATSC A/85 -24, podcasts -16, streaming -14 LUFS.\n"
                      "When the true peak would pass the ceiling, the gain either stops short of the target, or goes all "
                      "the way with a true-peak limiter holding the peaks at the ceiling.",
                      { { "target", "Target (LUFS)", settings->getDoubleValue ("loudnessTarget", -23.0), 1, {}, -70.0, 0.0, 0.5 },
                        { "ceiling", "True peak ceiling (dBTP)", settings->getDoubleValue ("truePeakCeiling", -1.0), 1, {}, -30.0, 0.0, 0.1 },
                        { "limit", "When the ceiling stops the gain", settings->getBoolValue ("loudnessLimit", false) ? 1.0 : 0.0, 0,
                          { "Stop short of the target", "Limit to reach the target" } } },
                      "torqwave:match-loudness", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, settings] (const EffectValues& v)
                      {
                          settings->setValue ("loudnessTarget", v.at ("target"));
                          settings->setValue ("truePeakCeiling", v.at ("ceiling"));
                          settings->setValue ("loudnessLimit", v.at ("limit") > 0.5);
                          matchLoudness (v.at ("target"), v.at ("ceiling"), v.at ("limit") > 0.5);
                      },
                      [this] (const EffectValues& v) { return previewOf ({ "matchLoudness", v, nullptr }, true); },
                      "Match");
}

void MainComponent::askForDeliverySpec()
{
    auto* settings = appProperties.getUserSettings();
    const auto specs = deliverySpecs();
    const auto& own = specs.back();
    torq::StringArray names;

    for (auto& spec : specs)
        names.add (&spec == &own ? torq::String ("Custom spec, as set below") : describe (spec));

    // The spec chosen, the custom one with the values set below.
    const auto specOf = [specs] (const EffectValues& v)
    {
        const auto index = torq::jlimit (0, (int) specs.size() - 1, (int) v.at ("spec"));
        auto spec = specs[(size_t) index];

        if (index == (int) specs.size() - 1)
        {
            spec.targetLufs = v.at ("target");
            spec.toleranceLu = v.at ("tolerance");
            spec.maxTruePeak = v.at ("ceiling");
        }

        return spec;
    };

    // The loudness is measured across the whole selection, so the preview processes all of it.
    showEffectDialog ("Meet Delivery Spec",
                      "Brings the selection (or the whole file) to the spec's loudness in one step: gain, and a true-peak "
                      "limiter only where the gain alone would take the true peak past the ceiling. Then it is measured "
                      "again and checked against the spec. The custom spec is kept for Mix Down, Export Stems and Batch Process.",
                      { { "spec", "Spec", (double) torq::jlimit (0, names.size() - 1, settings->getIntValue ("deliverySpec", 0)), 0, names },
                        { "target", "Custom: target (LUFS)", own.targetLufs, 1, {}, -70.0, 0.0, 0.5 },
                        { "tolerance", "Custom: tolerance (LU)", own.toleranceLu, 1, {}, 0.1, 10.0, 0.1 },
                        { "ceiling", "Custom: true peak at most (dBTP)", own.maxTruePeak, 1, {}, -30.0, 0.0, 0.1 } },
                      {}, PreviewOwner::none,
                      [specOf] (const EffectValues& v) { const auto s = specOf (v); return Delivery::isValid (s.targetLufs, s.toleranceLu, s.maxTruePeak); },
                      "The custom spec needs a target from -70 to 0 LUFS, a tolerance from 0.1 to 10 LU and a true-peak ceiling from -30 to 0 dBTP.",
                      nullptr, nullptr,
                      [this, settings, specOf] (const EffectValues& v)
                      {
                          if (Delivery::isValid (v.at ("target"), v.at ("tolerance"), v.at ("ceiling")))
                          {
                              settings->setValue ("deliveryOwnLufs", v.at ("target"));
                              settings->setValue ("deliveryOwnTolerance", v.at ("tolerance"));
                              settings->setValue ("deliveryOwnCeiling", v.at ("ceiling"));
                          }

                          settings->setValue ("deliverySpec", (int) v.at ("spec"));
                          meetDeliverySpec (specOf (v));
                      },
                      [this, specOf] (const EffectValues& v)
                      {
                          const auto s = specOf (v);
                          return previewOf ({ "deliverySpec", { { "target", s.targetLufs }, { "tolerance", s.toleranceLu }, { "ceiling", s.maxTruePeak } }, nullptr }, true);
                      },
                      "Meet");
}

void MainComponent::meetDeliverySpec (const Delivery::Spec& spec)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr || doc.getNumFrames() == 0)
        return;

    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();
    auto delivered = std::make_shared<Delivery::Delivered>();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Meeting " + spec.name + "...",
        [delivered, snapshot, rate, range, spec] (const std::function<bool (float)>& progress)
        {
            *delivered = Delivery::deliver (*snapshot, range.getStart(), range.getEnd(), rate, spec, progress);
            return delivered->snapshot != nullptr || delivered->error.isNotEmpty();
        },
        [this, delivered, version, spec]
        {
            if (delivered->error.isNotEmpty())
            {
                showError ("Meet Delivery Spec", delivered->error);
                return;
            }

            if (engine.document.getVersion() != version)
            {
                showError ("Meet Delivery Spec", "The audio changed meanwhile, so the result was discarded.");
                return;
            }

            const auto name = engine.document.getFile().getFileName();
            applyEdit (std::move (delivered->snapshot), "Meet " + spec.name, waveform.getSelection());
            recordStep ({ "deliverySpec", { { "target", spec.targetLufs }, { "tolerance", spec.toleranceLu }, { "ceiling", spec.maxTruePeak } }, nullptr });
            showDeliveryReport (Delivery::report (spec, *delivered, name.isNotEmpty() ? name : torq::String ("Untitled")));
        });
    backgroundJob->launchThread();
}

void MainComponent::showDeliveryReport (const torq::String& report, const torq::File& suggested)
{
    auto* box = new torq::AlertWindow ("Delivery Report", {}, torq::MessageBoxIconType::NoIcon, this);
    box->addTextBlock (report);
    box->addButton ("Save Report...", 1);
    box->addButton ("OK", 0, torq::KeyPress (torq::KeyPress::returnKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, report, suggested] (int result)
    {
        if (result != 1)
            return;

        const auto from = suggested != torq::File() ? suggested : engine.document.getFile();
        const auto start = from != torq::File() ? from.getSiblingFile (from.getFileNameWithoutExtension() + " Delivery Report.txt")
                                                : torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile ("Delivery Report.txt");
        chooser = std::make_unique<torq::FileChooser> ("Save the delivery report", start, "*.txt");
        chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles
                                  | torq::FileBrowserComponent::warnAboutOverwriting,
                              [report] (const torq::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();

                                  if (file != torq::File() && ! file.replaceWithText (report + "\n"))
                                      showError ("Delivery Report", "Could not write " + file.getFullPathName());
                              });
    }), true);
}

void MainComponent::matchLoudness (double target, double ceiling, bool limitToTarget)
{
    measureLoudness ([this, target, ceiling, limitToTarget] (const Loudness::Result& r, torq::Range<torq::int64> range)
    {
        if (! std::isfinite (r.integrated))
        {
            showError ("Match Loudness", "There is nothing above the -70 LUFS gate to measure.");
            return;
        }

        const auto wanted = target - r.integrated;
        const auto gain = torq::jmin (wanted, ceiling - r.truePeak);

        if (limitToTarget && gain < wanted)
        {
            auto& doc = engine.document;
            auto matched = Dynamics::matchLoudness (*doc.getSnapshot(), range.getStart(), range.getEnd(), doc.getSampleRate(), r.integrated, target, ceiling);

            if (matched.snapshot == nullptr)
                return;

            applyEdit (std::move (matched.snapshot), "Match Loudness " + Loudness::format (target, "LUFS"), waveform.getSelection());
            recordStep ({ "matchLoudness", { { "target", target }, { "ceiling", ceiling }, { "limit", limitToTarget ? 1.0 : 0.0 } }, nullptr });

            if (std::abs (matched.integrated - target) > 0.05)
                showError ("Match Loudness", "With " + torq::String (matched.gainDb, 1) + " dB of gain into the limiter, the result is "
                                                 + Loudness::format (matched.integrated, "LUFS") + " instead of " + Loudness::format (target, "LUFS") + ".");

            return;
        }

        applyEdit (AudioEdits::gain (*engine.document.getSnapshot(), range.getStart(), range.getEnd(), (float) gain),
                   "Match Loudness " + Loudness::format (target, "LUFS"), waveform.getSelection());
        recordStep ({ "matchLoudness", { { "target", target }, { "ceiling", ceiling }, { "limit", limitToTarget ? 1.0 : 0.0 } }, nullptr });

        if (gain < wanted - 0.05)
            showError ("Match Loudness", "The true peak ceiling of " + Loudness::format (ceiling, "dBTP") + " allowed only "
                                             + torq::String (gain, 1) + " dB of gain, so the result is "
                                             + Loudness::format (r.integrated + gain, "LUFS") + " instead of "
                                             + Loudness::format (target, "LUFS") + ".");
    });
}

void MainComponent::captureNoisePrint()
{
    const auto sel = waveform.getSelection();
    auto& doc = engine.document;
    noisePrint = NoiseReduction::capture (*doc.getSnapshot(), sel.getStart(), sel.getEnd(), doc.getSampleRate());

    if (! noisePrint.has_value())
        showError ("Capture Noise Print", "Select at least " + formatTime (NoiseReduction::frameSize, doc.getSampleRate())
                                              + " of noise alone, then capture it.");

    commands.commandStatusChanged();
}

void MainComponent::askForNoiseReduction()
{
    if (! noisePrint.has_value())
        return;

    if (! torq::exactlyEqual (noisePrint->sampleRate, engine.document.getSampleRate()))
    {
        showError ("Noise Reduction", "The noise print was captured at " + torq::String (noisePrint->sampleRate / 1000.0, 1)
                                          + " kHz. Capture a new one from this file.");
        return;
    }

    auto* settings = appProperties.getUserSettings();
    const auto toSettings = [] (const EffectValues& v)
    {
        NoiseReduction::Settings s;
        s.reductionDb = (float) v.at ("reduction");
        s.thresholdDb = (float) v.at ("threshold");
        return s;
    };

    showEffectDialog ("Noise Reduction",
                      "Lowers whatever matches the captured noise print by up to the reduction. Raise the "
                      "threshold if noise is left between sounds; lower it if quiet sounds are thinned.",
                      { { "reduction", "Reduction (dB)", settings->getDoubleValue ("noiseReduction", 12.0), 1, {}, 0.0, 60.0, 0.5 },
                        { "threshold", "Threshold above the print (dB)", settings->getDoubleValue ("noiseThreshold", 3.0), 1, {}, -10.0, 20.0, 0.5 } },
                      "torqwave:noise-reduction", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, settings, toSettings] (const EffectValues& v)
                      {
                          const auto s = toSettings (v);
                          settings->setValue ("noiseReduction", s.reductionDb);
                          settings->setValue ("noiseThreshold", s.thresholdDb);
                          reduceNoise (s);
                      },
                      [print = *noisePrint, toSettings] (const EffectValues& v)
                      {
                          const auto s = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "noise " + torq::String (s.reductionDb, 3) + " " + torq::String (s.thresholdDb, 3),
                              [print, s] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  return EffectPreview::Rendered { NoiseReduction::reduce (*audio, start, end, sampleRate, print, s, progress), start, end, {} };
                              } });
                      },
                      "Reduce", {}, nullptr,
                      [print = *noisePrint, toSettings] (torq::Graphics& g, torq::Rectangle<float> well, const EffectValues& v, bool bypassed)
                      {
                          const auto s = toSettings (v);
                          const auto plot = well.reduced (8.0f, 6.0f);
                          const auto sr = print.sampleRate > 0.0 ? print.sampleRate : 48000.0;
                          const auto bins = print.power.empty() ? 0 : (int) print.power.front().size();
                          const auto logMin = std::log (40.0), logMax = std::log (torq::jmax (1000.0, sr * 0.5));
                          const auto yForDb = [&] (double db)
                          {
                              return plot.getBottom() - (float) torq::jlimit (0.0, 1.0, (db + 96.0) / 96.0) * plot.getHeight();
                          };

                          torq::Path printCurve, thrCurve, reducedCurve;
                          constexpr int pts = 84;
                          for (int i = 0; i <= pts; ++i)
                          {
                              const auto t = (double) i / (double) pts;
                              const auto hz = std::exp (logMin + t * (logMax - logMin));
                              double power = 1.0e-10;

                              if (bins > 1)
                              {
                                  const auto bin = torq::jlimit (0, bins - 1, torq::roundToInt (hz * (double) NoiseReduction::frameSize / sr));
                                  double sum = 0.0;
                                  for (const auto& ch : print.power)
                                      if (bin < (int) ch.size())
                                          sum += ch[(size_t) bin];
                                  power = torq::jmax (1.0e-10, sum / (double) print.power.size());
                              }

                              const auto printDb = 10.0 * std::log10 (power);
                              const auto px = plot.getX() + (float) t * plot.getWidth();
                              const auto pyPrint = yForDb (printDb);
                              const auto pyThr = yForDb (printDb + (double) s.thresholdDb);
                              const auto pyRed = yForDb (bypassed ? printDb : printDb - (double) s.reductionDb);

                              if (i == 0)
                              {
                                  printCurve.startNewSubPath (px, pyPrint);
                                  thrCurve.startNewSubPath (px, pyThr);
                                  reducedCurve.startNewSubPath (px, pyRed);
                              }
                              else
                              {
                                  printCurve.lineTo (px, pyPrint);
                                  thrCurve.lineTo (px, pyThr);
                                  reducedCurve.lineTo (px, pyRed);
                              }
                          }

                          g.setColour (Theme::dimText.withAlpha (0.55f));
                          g.strokePath (printCurve, torq::PathStrokeType (1.1f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
                          g.setColour (Theme::warn.withAlpha (0.65f));
                          g.strokePath (thrCurve, torq::PathStrokeType (1.0f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
                          SoundControls::drawGlowingCurve (g, reducedCurve, bypassed ? Theme::dimText : Theme::accent, plot, true);

                          const auto mono = torq::Font (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 10.0f, torq::Font::bold));
                          g.setFont (mono);
                          g.setColour (Theme::dimText);
                          g.drawText (bypassed ? "BYPASSED" : "NOISE PRINT  -" + torq::String (s.reductionDb, 1) + " dB",
                                      plot.toNearestInt(), torq::Justification::topLeft, false);
                          g.setColour (Theme::warn.withAlpha (0.88f));
                          g.drawText ("THR " + torq::String (s.thresholdDb >= 0.0f ? "+" : "") + torq::String (s.thresholdDb, 1) + " dB",
                                      plot.toNearestInt(), torq::Justification::topRight, false);
                      });
}

void MainComponent::reduceNoise (NoiseReduction::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr || ! noisePrint.has_value())
        return;

    auto result = std::make_shared<AudioDocument::Snapshot>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Reducing noise...",
        [result, snapshot, rate, range, print = *noisePrint, s] (const std::function<bool (float)>& progress)
        {
            *result = NoiseReduction::reduce (*snapshot, range.getStart(), range.getEnd(), rate, print, s, progress);
            return *result != nullptr;
        },
        [this, result, version, s]
        {
            if (engine.document.getVersion() != version)
                showError ("Noise Reduction", "The audio changed during processing, so the result was discarded.");
            else
                applyEdit (*result, "Noise Reduction " + torq::String (s.reductionDb, 1) + " dB", waveform.getSelection());
        });
    backgroundJob->launchThread();
}

void MainComponent::askForClickRepair()
{
    auto* settings = appProperties.getUserSettings();
    const auto toSettings = [] (const EffectValues& v)
    {
        ClickRepair::Settings s;
        s.thresholdDb = (float) v.at ("threshold");
        s.maxLengthMs = (float) v.at ("length");
        return s;
    };

    showEffectDialog ("Click and Pop Repair",
                      "Finds clicks and pops and rebuilds those samples from the audio around them; nothing else "
                      "changes. Lower the threshold to catch fainter clicks; raise it if drums or plucks are "
                      "being taken for clicks.",
                      { { "threshold", "Threshold (dB above the background)", settings->getDoubleValue ("clickThreshold", 18.0), 1, {}, 6.0, 60.0, 0.5 },
                        { "length", "Longest click (ms)", settings->getDoubleValue ("clickMaxLength", 3.0), 1, {}, 0.1, 20.0, 0.1 } },
                      "torqwave:click-repair", PreviewOwner::none, [] (const EffectValues&) { return true; }, {}, nullptr, nullptr,
                      [this, settings, toSettings] (const EffectValues& v)
                      {
                          const auto s = toSettings (v);
                          settings->setValue ("clickThreshold", s.thresholdDb);
                          settings->setValue ("clickMaxLength", s.maxLengthMs);
                          repairClicks (s);
                      },
                      [toSettings] (const EffectValues& v)
                      {
                          const auto s = toSettings (v);
                          return std::optional<EffectPreview::Request> ({ "clicks " + torq::String (s.thresholdDb, 3) + " " + torq::String (s.maxLengthMs, 3),
                              [s] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>& progress)
                              {
                                  const auto r = ClickRepair::repair (*audio, start, end, sampleRate, s, progress);
                                  return EffectPreview::Rendered { r.has_value() ? r->snapshot : nullptr, start, end,
                                                                   r.has_value() ? torq::String() : torq::String ("Stopped.") };
                              } });
                      },
                      "Repair");
}

void MainComponent::repairClicks (ClickRepair::Settings s)
{
    auto& doc = engine.document;

    if (backgroundJob != nullptr || doc.getNumFrames() == 0)
        return;

    auto result = std::make_shared<ClickRepair::Result>();
    const auto snapshot = doc.getSnapshot();
    const auto rate = doc.getSampleRate();
    const auto range = selectionOrAll();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Repairing clicks...",
        [result, snapshot, rate, range, s] (const std::function<bool (float)>& progress)
        {
            const auto r = ClickRepair::repair (*snapshot, range.getStart(), range.getEnd(), rate, s, progress);

            if (r.has_value())
                *result = *r;

            return r.has_value();
        },
        [this, result, version]
        {
            if (engine.document.getVersion() != version)
            {
                showError ("Click and Pop Repair", "The audio changed during processing, so the result was discarded.");
                return;
            }

            const auto skipped = result->skipped > 0 ? " " + torq::String (result->skipped) + " longer event"
                                                           + (result->skipped == 1 ? " was" : "s were") + " left alone."
                                                     : torq::String();

            if (result->snapshot == nullptr)
            {
                showNote ("Click and Pop Repair", "No clicks found." + skipped);
                return;
            }

            applyEdit (result->snapshot, "Click Repair (" + torq::String (result->repaired) + ")", waveform.getSelection());

            if (result->skipped > 0)
                showNote ("Click and Pop Repair", "Repaired " + torq::String (result->repaired) + " click"
                                                      + (result->repaired == 1 ? "." : "s.") + skipped);
        });
    backgroundJob->launchThread();
}

void MainComponent::applySimpleEffect (const torq::String& name,
                                       AudioDocument::Snapshot (*effect) (const AudioSnapshot&, torq::int64, torq::int64),
                                       bool needsSelection)
{
    const auto r = needsSelection ? waveform.getSelection() : selectionOrAll();

    if (! r.isEmpty())
        applyEdit (effect (*engine.document.getSnapshot(), r.getStart(), r.getEnd()), name, waveform.getSelection());
}

void MainComponent::applyRackToSelection()
{
    const auto r = selectionOrAll();

    if (r.isEmpty() || engine.getNumRackSlots() == 0 || renderJob != nullptr)
        return;

    if (r.getLength() > std::numeric_limits<int>::max())
    {
        showError ("Effects rack", "The range is too long to render in one pass.");
        return;
    }

    engine.getPlayer().pause();
    renderJob = std::make_unique<RackRenderJob> (*this, engine.createRackXml(), r);
    renderJob->launchThread();
}

//==============================================================================
void MainComponent::togglePlay()
{
    if (sequencePreview != nullptr && sequencePreview->getState() != SequencePreview::State::stopped)
    {
        sequencePreview->stop();
        if (engine.getPlayer().isPlaying())
        {
            engine.getPlayer().pause();
            stopPlayingInside();
        }
        commands.commandStatusChanged();
        return;
    }

    if (! engine.isDeviceOpen())
        return;

    if (isRecording())
    {
        stopRecording();
        return;
    }

    auto& player = engine.getPlayer();

    if (player.isPlaying())
    {
        player.pause();
        stopPlayingInside();
        return;
    }

    if (insidePending)
    {
        // Play again while the inside of a spectral selection is still being processed: don't.
        stopPlayingInside();
        return;
    }

    if (multitrackMode && player.getSoloPattern() != 0)
    {
        if (const auto s = engine.session.getState(); s != nullptr && s->findPattern (player.getSoloPattern()) != nullptr)
        {
            player.clearLoop();
            player.play (0, -1);
            return;
        }
    }

    // A selection or time range plays and stops at its end (or, looping, starts again);
    // otherwise play from the cursor to the end (or, looping, round the whole file or session).
    const auto range = playRange();
    const auto cursor = multitrackMode ? multitrack.getCursor() : waveform.getCursor();
    const auto length = multitrackMode ? engine.session.getState()->getLength() : engine.document.getNumFrames();

    if (! range.isEmpty())
    {
        // A spectral selection plays only what is inside it, once that is processed.
        if (! multitrackMode && previewOwner == PreviewOwner::none
            && (! waveform.getSpectralShape().isEmpty() || ! waveform.getSpectralBand().isEmpty()))
        {
            playInsideSpectral (range);
            return;
        }

        player.play (range.getStart(), range.getEnd());
    }
    else
    {
        player.play (cursor >= length ? 0 : cursor, -1);
    }

    playingLoop = {};
    updatePlaybackLoop();
}

void MainComponent::playInsideSpectral (torq::Range<torq::int64> range)
{
    auto& doc = engine.document;
    insideRange = range;
    insideBand = waveform.getSpectralBand();
    insideShape = waveform.getSpectralShape();
    insideVersion = doc.getVersion();
    insidePending = true;

    const EffectPreview::Request request { "inside",
        [shape = waveform.getSpectralShape(), band = waveform.getSpectralBand(), sel = range]
        (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double sampleRate, const std::function<bool (float)>&)
        {
            constexpr auto gone = -std::numeric_limits<float>::infinity();
            return EffectPreview::Rendered { ! shape.isEmpty() ? SpectralEdit::changeOutsideShape (*audio, shape, sampleRate, gone)
                                                                : SpectralEdit::changeOutsideBand (*audio, sel.getStart(), sel.getEnd(), band, sampleRate, gone),
                                             start, end, {} };
        }, true };

    effectPreview.render (request, doc.getSnapshot(), range, doc.getSampleRate(), [this, range] (const EffectPreview::Rendered& r)
    {
        if (! insidePending || range != insideRange || engine.document.getVersion() != insideVersion || previewOwner != PreviewOwner::none || multitrackMode)
            return;

        insidePending = false;
        insideAudio = r.snapshot;   // null (nothing to take out): the document plays as it is
        auto& player = engine.getPlayer();
        player.setStandIn (insideAudio);
        player.play (range.getStart(), range.getEnd());
        playingLoop = {};
        updatePlaybackLoop();
    });
}

void MainComponent::stopPlayingInside()
{
    if (insidePending && previewOwner == PreviewOwner::none)
        effectPreview.cancel();

    insidePending = false;

    if (insideAudio != nullptr)
    {
        insideAudio = nullptr;

        if (previewOwner == PreviewOwner::none)
            engine.getPlayer().setStandIn (nullptr);
    }
}

torq::Range<torq::int64> MainComponent::playRange() const
{
    return multitrackMode ? multitrack.getTimeSelection() : waveform.getSelection();
}

torq::int64 MainComponent::zeroCrossingReach() const
{
    return (torq::int64) std::llround (MultitrackView::zeroCrossingReach * engine.document.getSampleRate());
}

void MainComponent::nudgeSelection (bool start, bool later)
{
    const auto sel = waveform.getSelection();

    if (multitrackMode || sel.isEmpty())
        return;

    // A pixel's worth of time at this zoom, a frame at the least.
    const auto step = torq::jmax ((torq::int64) 1, (torq::int64) std::llround (waveform.getVisibleFrames().getLength() / torq::jmax (1, waveform.getWidth())));
    auto r = AudioEdits::nudgeSelection (sel, engine.document.getNumFrames(), start, later, step);

    if (selectZeroCrossings)
    {
        // On to the next crossing the way it moved, stopping a frame short of the other end.
        const auto moved = AudioEdits::zeroCrossingFrom (engine.document.getSnapshot(), start ? r.getStart() : r.getEnd(), later, zeroCrossingReach());
        r = start ? torq::Range<torq::int64> (torq::jmin (moved, r.getEnd() - 1), r.getEnd())
                  : torq::Range<torq::int64> (r.getStart(), torq::jmax (moved, r.getStart() + 1));
    }

    waveform.setSelection (r);
}

void MainComponent::updatePlaybackLoop()
{
    auto& player = engine.getPlayer();

    // Loop recording keeps its own loop, and a preview its own.
    if (isRecording() || previewOwner != PreviewOwner::none)
        return;

    // A session's loop; else the selection or time range; with none, the whole file or session.
    const auto sessionLoop = multitrackMode ? engine.session.getState()->loop : torq::Range<torq::int64>();
    const auto range = playRange();
    const auto whole = ! sessionLoop.isEmpty() ? sessionLoop
                     : ! range.isEmpty() ? range
                     : torq::Range<torq::int64> (0, multitrackMode ? engine.session.getState()->getLength() : engine.document.getNumFrames());
    const auto wanted = loopPlayback && player.isPlaying() ? whole : torq::Range<torq::int64>();

    if (wanted == playingLoop)
        return;

    playingLoop = wanted;

    if (wanted.isEmpty())
    {
        // Loop off, or nothing to loop: the play goes on to its stop (the end of the last loop, or the end).
        player.clearLoop();
        return;
    }

    // Round a selection, the play stops by itself where it started, the selection's end then; a
    // selection changed while looping moves the stop to its new end first, so the sound carries on
    // past the old one (and the view does not stop the play there). Round the whole file or session
    // there is no stop: the loop goes round at the end, and with the loop turned off the play runs
    // on to the end. A play now outside the loop (the selection shortened behind it, or moved)
    // starts the loop again from its start.
    //
    // A session's loop works as a cycle between locators: the play goes on from where it is, into
    // the loop and round it from its end, or past it when it starts after the loop; no stop.
    if (! sessionLoop.isEmpty())
    {
        player.setStopFrame (-1);
        player.setLoop (wanted.getStart(), wanted.getEnd());
        return;
    }

    player.setStopFrame (range.isEmpty() ? -1 : wanted.getEnd());
    player.setLoop (wanted.getStart(), wanted.getEnd());

    if (! wanted.contains (player.getPositionFrames()))
        player.setPositionFrames (wanted.getStart());
}

void MainComponent::startPreview (PreviewOwner owner, std::unique_ptr<torq::AudioPluginInstance> effect, std::function<void()> ended)
{
    if (multitrackMode || isRecording() || ! engine.document.hasAudio() || owner == PreviewOwner::none || owner == PreviewOwner::rendered)
        return;

    stopPlayingInside();

    if (previewOwner == PreviewOwner::rendered)
        stopPreview();

    const auto already = previewOwner != PreviewOwner::none;

    if (already && owner != previewOwner)
        if (auto old = std::exchange (previewEnded, {}))
            old();

    previewOwner = owner;
    previewEnded = std::move (ended);
    engine.setPreviewEffect (std::move (effect));
    engine.setPreviewBypassed (previewBypassed);

    if (already)
        return;

    auto r = selectionOrAll();
    auto& player = engine.getPlayer();
    player.setLoop (r.getStart(), r.getEnd());
    player.play (r.getStart(), -1);
    playingLoop = r;
}

void MainComponent::startRenderedPreview (const EffectPreview::Request& request, std::function<void()> ended,
                                          std::function<void (const torq::String&)> status)
{
    auto& doc = engine.document;

    if (multitrackMode || isRecording() || ! doc.hasAudio())
        return;

    stopPlayingInside();

    if (previewOwner != PreviewOwner::rendered)
    {
        stopPreview();
        previewOwner = PreviewOwner::rendered;
    }

    previewEnded = std::move (ended);
    renderedKey = request.key;
    renderedVersion = doc.getVersion();

    const auto range = selectionOrAll();
    const auto rate = doc.getSampleRate();
    const auto part = EffectPreview::partOf (range, rate, request.wholeRange);
    const auto shortened = part.getLength() < range.getLength();

    if (status != nullptr)
        status (request.generates ? "Generating..."
                : request.wholeRange && range.getLength() > (torq::int64) (EffectPreview::longestSeconds * rate)
                    ? "Processing all of it (as long as applying)..." : "Processing...");

    const auto generates = request.generates;
    effectPreview.render (request, doc.getSnapshot(), range, rate, [this, part, shortened, status, generates] (const EffectPreview::Rendered& r)
    {
        if (previewOwner != PreviewOwner::rendered || engine.document.getVersion() != renderedVersion)
            return;

        if (r.error.isNotEmpty())
        {
            if (status != nullptr)
                status ("Can't preview: " + r.error);

            return;
        }

        renderedAudio = r.snapshot != nullptr ? r.snapshot : engine.document.getSnapshot();
        renderedLoop = { r.start, torq::jmax (r.start + 1, r.end) };
        renderedPart = generates ? renderedLoop : part;   // bypassed, a generator plays what is there now

        auto& player = engine.getPlayer();
        const auto loop = previewBypassed ? renderedPart : renderedLoop;
        player.setStandIn (previewBypassed ? nullptr : renderedAudio);
        player.setLoop (loop.getStart(), loop.getEnd());
        playingLoop = loop;

        // A preview loops until the dialog ends it: the play's own stop (the selection's end when
        // Play was pressed) would stop it where the rendered audio runs past that, and a play
        // outside the loop would never come round to it.
        if (! player.isPlaying())
            player.play (loop.getStart(), -1);
        else
        {
            player.setStopFrame (-1);

            if (! loop.contains (player.getPositionFrames()))
                player.setPositionFrames (loop.getStart());
        }

        if (status != nullptr)
            status (r.note.isNotEmpty() ? r.note : ! generates && shortened ? "Playing the first " + torq::String ((int) EffectPreview::longestSeconds) + " s" : torq::String());
    });
}

void MainComponent::setPreviewBypassed (bool bypassed)
{
    previewBypassed = bypassed;

    if (previewOwner == PreviewOwner::rendered)
    {
        if (renderedAudio == nullptr)
            return;

        auto& player = engine.getPlayer();
        const auto loop = bypassed ? renderedPart : renderedLoop;
        player.setStandIn (bypassed ? nullptr : renderedAudio);
        player.setLoop (loop.getStart(), loop.getEnd());
        playingLoop = loop;

        if (! loop.contains (player.getPositionFrames()))
            player.setPositionFrames (loop.getStart());
    }
    else if (previewOwner != PreviewOwner::none)
    {
        engine.setPreviewBypassed (bypassed);
    }
}

void MainComponent::stopPreview()
{
    if (previewOwner == PreviewOwner::none)
        return;

    auto& player = engine.getPlayer();
    player.pause();
    player.clearLoop();
    playingLoop = {};

    if (previewOwner == PreviewOwner::rendered)
    {
        effectPreview.cancel();
        player.setStandIn (nullptr);
        renderedAudio = nullptr;
        renderedKey = {};
    }
    else
    {
        engine.setPreviewEffect (nullptr);
    }

    previewOwner = PreviewOwner::none;
    previewBypassed = false;

    if (auto ended = std::exchange (previewEnded, {}))
        ended();
}

std::optional<EffectPreview::Request> MainComponent::previewOf (const Sequences::Step& step, bool wholeRange) const
{
    return EffectPreview::ofStep (step, engine.document.getSampleRate(), wholeRange);
}

torq::AudioPluginInstance* MainComponent::previewEffectOf (PreviewOwner owner) const
{
    return owner != PreviewOwner::none && owner == previewOwner ? engine.getPreviewEffect() : nullptr;
}

void MainComponent::showSettings (const torq::String& section)
{
    if (settingsWindow == nullptr)
    {
        // Deleted later, not inside its own close button's callback.
        settingsWindow = std::make_unique<SettingsWindow> (makeSettingsModel(), [this]
        {
            torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (this)]
            {
                if (safe != nullptr)
                    safe->settingsWindow = nullptr;
            });
        });
        places->watch (*settingsWindow, "Settings");
    }

    if (section.isNotEmpty())
        settingsWindow->getPanel().showSection (section);

    settingsWindow->setVisible (true);
    settingsWindow->toFront (true);
}

void MainComponent::showPluginCatalogue()
{
    // Deleted later, not inside its own close button's callback; learning goes on without it.
    if (catalogueWindow == nullptr)
    {
        catalogueWindow = std::make_unique<CatalogueWindow> (std::make_unique<Ai::CatalogueView> (*pluginCatalogue, *catalogueLearner,
                                                                                                  [this] { return engine.knownPlugins.getTypes(); },
                                                                                                  [this] { return Ai::Settings::load (*appProperties.getUserSettings()); }),
                                                             [this]
                                                             {
                                                                 torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (this)]
                                                                 {
                                                                     if (safe != nullptr)
                                                                         safe->catalogueWindow = nullptr;
                                                                 });
                                                             });
        places->watch (*catalogueWindow, "Plug-in Catalogue");
    }

    catalogueWindow->toFront (true);
}

namespace
{
    /** In-memory AudioFormatReader over an immutable AudioDocument::Snapshot for plan auditioning. */
    class SnapshotAudioReader final : public torq::AudioFormatReader
    {
    public:
        SnapshotAudioReader (AudioDocument::Snapshot snap, double rate)
            : torq::AudioFormatReader (nullptr, "Plan Audition"), snapshot (std::move (snap))
        {
            sampleRate = rate > 0.0 ? rate : 48000.0;
            bitsPerSample = 32;
            usesFloatingPointData = true;
            numChannels = snapshot != nullptr ? (unsigned int) snapshot->getNumChannels() : 0u;
            lengthInSamples = snapshot != nullptr ? snapshot->getNumFrames() : 0;
        }

        bool readFloatSamples (torq::AudioBuffer<float>& dest, int startSampleInDestBuffer,
                               int numSamples, torq::int64 readerStartSample) override
        {
            if (snapshot == nullptr || numSamples <= 0)
                return true;

            const int destCh = dest.getNumChannels();
            const int srcCh = snapshot->getNumChannels();
            if (destCh <= 0 || srcCh <= 0)
                return true;

            dest.clear (startSampleInDestBuffer, numSamples);

            if (readerStartSample >= lengthInSamples || readerStartSample + numSamples <= 0)
                return true;

            int destOff = startSampleInDestBuffer;
            torq::int64 srcPos = readerStartSample;
            int remaining = numSamples;

            if (srcPos < 0)
            {
                const int skip = (int) torq::jmin<torq::int64> (remaining, -srcPos);
                destOff += skip;
                srcPos += skip;
                remaining -= skip;
            }

            const int toRead = (int) torq::jmin<torq::int64> (remaining, lengthInSamples - srcPos);
            if (toRead <= 0)
                return true;

            if (srcCh == destCh)
            {
                snapshot->read (dest, destOff, srcPos, toRead);
            }
            else
            {
                torq::AudioBuffer<float> tmp (srcCh, toRead);
                snapshot->read (tmp, 0, srcPos, toRead);
                for (int c = 0; c < destCh; ++c)
                    dest.copyFrom (c, destOff, tmp, torq::jmin (c, srcCh - 1), 0, toRead);
            }

            return true;
        }

        bool readSamples (int* const* destChannels, int numDestChannels, int startOffsetInDestBuffer,
                          torq::int64 startSampleInFile, int numSamples) override
        {
            clearSamplesBeyondAvailableLength (destChannels, numDestChannels, startOffsetInDestBuffer,
                                               startSampleInFile, numSamples, lengthInSamples);
            if (numSamples <= 0 || snapshot == nullptr)
                return true;

            torq::AudioBuffer<float> tmp (torq::jmax (1, numDestChannels), numSamples);
            if (! readFloatSamples (tmp, 0, numSamples, startSampleInFile))
                return false;

            for (int c = 0; c < numDestChannels; ++c)
                if (destChannels[c] != nullptr)
                    std::memcpy (destChannels[c] + startOffsetInDestBuffer, tmp.getReadPointer (c),
                                 (size_t) numSamples * sizeof (float));

            return true;
        }

    private:
        AudioDocument::Snapshot snapshot;
    };
}

void MainComponent::showAskTorqwave (bool onSequence)
{
    const auto settings = Ai::Settings::load (*appProperties.getUserSettings());

    // Open directly in built-in offline command mode when no LLM is configured, or connected to the
    // configured local LLM server. Refresh settings if the window is already open.
    if (askWindow == nullptr)
    {
        askWindow = std::make_unique<AskWindow> (std::make_unique<Ai::AskPanel> (settings, [this] { return startAiPlan(); },
                                                                                  [this] (Ai::Workspace& w, const torq::String& request) { return applyAiPlan (w, request); }),
                                                 [this]
                                                 {
                                                     torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (this)]
                                                     {
                                                         if (safe != nullptr)
                                                             safe->askWindow = nullptr;
                                                     });
                                                 });
    }
    else if (auto* existing = dynamic_cast<Ai::AskPanel*> (askWindow->getContentComponent()); existing != nullptr && ! existing->isWorking())
    {
        existing->setSettings (settings);
    }

    askOnSequence = onSequence;

    if (auto* panel = dynamic_cast<Ai::AskPanel*> (askWindow->getContentComponent()))
    {
        panel->applySuggestions = [this] (Ai::Workspace& w, const std::vector<int>& which) -> torq::String
        {
            if (auto* sequencer = dynamic_cast<SequencerView*> (getPanel (Panels::sequencer)))
                return Ai::SequencerLink::applySuggestions (*sequencer, w, which);

            return "The Sequencer isn't open.";
        };

        panel->onOpenSettings = [this] { showSettings ("AI"); };

        panel->onAudition = [this] (Ai::Workspace& w, bool play) -> bool
        {
            if (! play)
            {
                engine.getPlayer().audition (nullptr);
                return false;
            }

            if (! w.isSession() && ! w.isSequence() && w.audioChanged() && w.getAudio() != nullptr)
            {
                auto reader = std::make_unique<SnapshotAudioReader> (w.getAudio(), engine.document.getSampleRate());
                engine.getPlayer().audition (std::move (reader));
                return true;
            }

            if (w.isSession() && w.getSession() != nullptr)
            {
                const auto& sess = *w.getSession();
                const double rate = sess.sampleRate > 0.0 ? sess.sampleRate : engine.session.getSampleRate();
                const torq::int64 maxFrames = (torq::int64) std::llround (10.0 * rate);
                const torq::int64 renderFrames = torq::jmin (sess.getLength(), maxFrames);

                if (renderFrames <= 0)
                    return false;

                torq::AudioBuffer<float> mix (2, (int) renderFrames);
                mix.clear();
                SessionMixer::Buffers buffers;
                constexpr int blockSize = 1024;

                for (int done = 0; done < (int) renderFrames; done += blockSize)
                {
                    const int count = torq::jmin (blockSize, (int) renderFrames - done);
                    SessionMixer::render (sess, (torq::int64) done, mix, done, count, buffers, nullptr);
                }

                auto snap = AudioEdits::fromBuffer (std::move (mix));
                auto reader = std::make_unique<SnapshotAudioReader> (std::move (snap), rate);
                engine.getPlayer().audition (std::move (reader));
                return true;
            }

            return false;
        };

        if (onSequence)
            panel->setSubject ("What should it write, or look at, in the sequence in the Sequencer?",
                               "e.g. two bars of broken-beat hats, or: review this and suggest how to make it groove");
        else
            panel->setSubject ("What should change?", "e.g. trim the silence at both ends, bring it to -16 LUFS and fade out the last second");
    }

    askWindow->setVisible (true);
    askWindow->toFront (true);
}

std::vector<Ai::Workspace::UiEntry> MainComponent::buildAiUiCatalog()
{
    std::vector<Ai::Workspace::UiEntry> catalog;

    // Map command IDs to open_panel IDs where applicable so Ask Torq knows which menus can be opened directly.
    const auto panelIdForCommand = [] (torq::CommandID id) -> torq::String
    {
        switch (id)
        {
            case cmdShowScore:           return "score";
            case cmdShowPianoRoll:       return "pianoRoll";
            case cmdShowSpatialMonitor:  return "spatial";
            case cmdMixer:               return "mixer";
            case cmdTrackInspector:      return "inspector";
            case cmdShowRack:            return "rack";
            case cmdShowKeyboard:        return "keyboard";
            case cmdShowSequencer:       return "sequencer";
            case cmdShowSequenceLibrary: return "sequenceLibrary";
            case cmdShowIdeaBoard:       return "ideaBoard";
            case cmdShowPatternEditor:   return "patternEditor";
            case cmdShowPatternPicker:   return "patternPicker";
            case cmdShowSoundLibrary:    return "soundLibrary";
            case cmdShowFiles:           return "files";
            case cmdShowLevels:          return "levels";
            case cmdShowSpectrum:        return "spectrum";
            case cmdShowPhase:           return "phase";
            case cmdShowTonalBalance:    return "tonalBalance";
            case cmdShowStatistics:      return "statistics";
            case cmdShowVideo:           return "video";
            case cmdShowPitchEditor:     return "pitch";
            case cmdShowSelectionPanel:  return "selection";
            case cmdClipProperties:      return "clipProperties";
            case cmdClipList:            return "clipList";
            case cmdMarkerList:          return "markers";
            case cmdUndoHistory:         return "history";
            case cmdSessionNotes:        return "notes";
            case cmdOpenTrackInstrument: return "trackInstrument";
            case cmdControlSurface:      return "controlSurface";
            case cmdAudioSettings:       return "audioSettings";
            case cmdPlugins:             return "plugins";
            case cmdKeyShortcuts:        return "shortcuts";
            case cmdSettings:            return "settings";
            case cmdUserGuide:           return "userGuide";
            default:                     return {};
        }
    };

    std::function<void (const torq::PopupMenu&, const torq::String&)> walkMenu;
    walkMenu = [this, &catalog, &panelIdForCommand, &walkMenu] (const torq::PopupMenu& menu, const torq::String& prefix)
    {
        torq::String section;

        for (const auto& it : menu.getItems())
        {
            if (it.isSeparator)
                continue;

            if (it.isSectionHeader)
            {
                section = it.text.trim();
                continue;
            }

            const auto label = it.text.trim();
            if (label.isEmpty())
                continue;

            const auto path = prefix + (section.isNotEmpty() ? " > [" + section + "] > " : " > ") + label;

            if (it.subMenu != nullptr && it.subMenu->getNumItems() > 0)
            {
                walkMenu (*it.subMenu, path);
                continue;
            }

            Ai::Workspace::UiEntry entry;
            entry.kind = "menu";
            entry.path = path;
            entry.enabled = it.isEnabled;
            entry.ticked = it.isTicked;

            if (it.commandId != 0)
            {
                entry.panelId = panelIdForCommand (it.commandId);

                if (const auto* info = commands.getCommandForID (it.commandId))
                    entry.description = info->description;

                if (auto* km = commands.getKeyMappings())
                {
                    const auto keys = km->getKeyPressesAssignedToCommand (it.commandId);
                    torq::StringArray keyNames;
                    for (const auto& k : keys)
                        keyNames.add (KeyShortcuts::describe (k));
                    entry.shortcut = keyNames.joinIntoString (", ");
                }
            }

            if (entry.shortcut.isEmpty() && it.shortcutKeyDescription.isNotEmpty())
                entry.shortcut = it.shortcutKeyDescription;

            catalog.push_back (std::move (entry));
        }
    };

    // 1. Walk every live top-level menu in the application menu bar.
    const auto topMenus = getMenuBarNames();
    for (int i = 0; i < topMenus.size(); ++i)
        walkMenu (getMenuForIndex (i, topMenus[i]), topMenus[i]);

    // 2. Walk every section and option in File > Settings... (live values & help text).
    const auto model = makeSettingsModel();
    for (const auto& sec : model)
    {
        for (const auto& item : sec.items)
        {
            if (item.label.isEmpty())
                continue;

            Ai::Workspace::UiEntry entry;
            entry.kind = "settings";
            entry.path = "File > Settings... > " + sec.name + " > " + item.label;
            entry.panelId = "settings";

            torq::String desc = item.help;
            if (item.kind == Settings::Item::Kind::toggle && item.getBool != nullptr)
                desc << (desc.isNotEmpty() ? " " : "") << "(Currently: " << (item.getBool() ? "On" : "Off") << ")";
            else if (item.kind == Settings::Item::Kind::choice && item.getChoice != nullptr)
            {
                const int cur = item.getChoice();
                const auto curName = torq::isPositiveAndBelow (cur, item.choices.size()) ? item.choices[cur] : torq::String();
                if (curName.isNotEmpty())
                    desc << (desc.isNotEmpty() ? " " : "") << "(Currently: " << curName << "; choices: " << item.choices.joinIntoString (", ") << ")";
            }
            else if (item.kind == Settings::Item::Kind::number && item.getNumber != nullptr)
            {
                desc << (desc.isNotEmpty() ? " " : "") << "(Currently: " << torq::String (item.getNumber(), item.decimals)
                     << (item.unit.isNotEmpty() ? " " + item.unit : torq::String()) << ")";
            }

            entry.description = desc.trim();
            catalog.push_back (std::move (entry));
        }
    }

    return catalog;
}

std::optional<Ai::Workspace::Start> MainComponent::startAiPlan()
{
    auto& doc = engine.document;

    if (askOnSequence)
    {
        auto* sequencer = dynamic_cast<SequencerView*> (getPanel (Panels::sequencer));

        if (sequencer == nullptr)
            return std::nullopt;

        // The session's tempo at its playhead and its key, when a session is open.
        const auto session = engine.session.getState();
        const auto sessionTempo = session->tracks.empty() ? 0.0 : session->tempoMap().tempoAt (engine.getPlayer().getPositionFrames());

        Ai::Workspace::Start start;
        start.sequence = Ai::SequencerLink::contextFor (*sequencer, pluginCatalogue.get(), sessionTempo, session->tracks.empty() ? torq::String() : session->musicalKey);
        start.plugins = engine.knownPlugins.getTypes();
        start.catalogue = pluginCatalogue.get();
        start.uiCatalog = buildAiUiCatalog();
        return start;
    }

    if (multitrackMode)
    {
        aiStartSession = engine.session.getState();

        Ai::Workspace::Start start;
        start.session = *aiStartSession;
        start.sessionName = engine.session.getFile() != torq::File() ? engine.session.getFile().getFileNameWithoutExtension() : torq::String ("Untitled");
        start.sampleRate = engine.session.getSampleRate();
        start.plugins = engine.knownPlugins.getTypes();

        for (auto& t : aiStartSession->tracks)
            if (auto* instrument = t.isInstrument ? engine.getTrackEffects().getInstrument (t.id) : nullptr)
                start.instruments[t.id] = instrument->getPluginDescription();

        start.instrumentPresets = [] (const torq::PluginDescription& d) { return InstrumentPresets::userStore().getNames (d); };
        start.library = Ai::Library::standard();

        // Each chain as it stands, with its plug-ins' parameters read here, on the message thread.
        for (auto& t : aiStartSession->tracks)
            if (auto chain = Ai::readChain (engine.getTrackEffects(), t.id); ! chain.empty())
                start.effects[t.id] = std::move (chain);

        start.catalogue = pluginCatalogue.get();
        start.uiCatalog = buildAiUiCatalog();
        return start;
    }

    if (! doc.hasAudio())
        return std::nullopt;

    aiStartVersion = doc.getVersion();
    aiStartReset = doc.getResetCount();

    Ai::Workspace::Start start;
    start.audio = doc.getSnapshot();
    start.sampleRate = doc.getSampleRate();
    start.selection = waveform.getSelection();
    start.markers = doc.getMarkers();
    start.fileName = doc.getFile().getFileName();
    start.plugins = engine.knownPlugins.getTypes();
    start.rack = engine.createRackXml();
    start.formats = &engine.pluginFormatManager;
    start.catalogue = pluginCatalogue.get();
    start.uiCatalog = buildAiUiCatalog();
    return start;
}

torq::String MainComponent::applyAiPlan (Ai::Workspace& w, const torq::String& request)
{
    auto& doc = engine.document;

    const auto applyPanels = [this, &w]
    {
        for (const auto& action : w.getPanelActions())
        {
            if (action.panel == "trackInstrument")
            {
                if (action.show)
                    commands.invokeDirectly (cmdOpenTrackInstrument, true);
            }
            else if (action.panel == "controlSurface")
            {
                if (action.show)
                    commands.invokeDirectly (cmdControlSurface, true);
            }
            else if (action.panel == "audioSettings")
            {
                if (action.show)
                    commands.invokeDirectly (cmdAudioSettings, true);
            }
            else if (action.panel == "plugins")
            {
                if (action.show)
                    commands.invokeDirectly (cmdPlugins, true);
            }
            else if (action.panel == "shortcuts")
            {
                if (action.show)
                    commands.invokeDirectly (cmdKeyShortcuts, true);
            }
            else if (action.panel == "settings")
            {
                if (action.show)
                    commands.invokeDirectly (cmdSettings, true);
            }
            else if (action.panel == "userGuide")
            {
                if (action.show)
                    commands.invokeDirectly (cmdUserGuide, true);
            }
            else if (action.panel == "soundLibrary")
            {
                const bool visible = soundLibrary != nullptr && soundLibrary->isVisible();
                if (action.show != visible)
                    commands.invokeDirectly (cmdShowSoundLibrary, true);
            }
            else if (Panels::all().contains (action.panel))
            {
                if (action.show)
                    dock->show (action.panel);
                else
                    dock->hide (action.panel);
            }
        }
    };

    if (w.isSequence())
    {
        applyPanels();
        if (auto* sequencer = dynamic_cast<SequencerView*> (getPanel (Panels::sequencer)))
            return Ai::SequencerLink::applyPlan (*sequencer, w, request);

        if (! w.getPanelActions().empty())
            return {};

        return "The Sequencer isn't open, so the plan wasn't applied.";
    }

    if (w.isSession())
    {
        if (engine.session.getState() != aiStartSession)
            return "The session changed while the plan was made, so it wasn't applied. Ask again.";

        applyPanels();

        if (w.sessionChanged())
        {
            const auto words = request.length() > 40 ? request.substring (0, 40).trimEnd() + "..." : request;
            engine.session.apply (*w.getSession(), "Ask Torq: " + words);
        }

        // Instruments load and chains change; once every load is done, the freezes and bounces
        // render one after another, so they hear the plan's plug-ins.
        auto pending = std::make_shared<int> (1);
        aiRenders = w.getRenders();
        const auto oneDone = [this, pending]
        {
            if (--*pending == 0 && ! aiRenders.empty())
                runNextAiRender();
        };

        for (auto& load : w.getInstrumentLoads())
        {
            torq::String unread;
            const auto state = Ai::stateFor (load, unread);

            if (unread.isNotEmpty())
            {
                showError ("Ask Torq", unread);
                continue;
            }

            if (load.onlyPreset)
            {
                if (! engine.setInstrumentState (load.trackId, *state))
                    showError ("Ask Torq", "The track no longer plays " + load.plugin.name + ", so the preset wasn't loaded.");

                continue;
            }

            if (load.replace)
            {
                // Replace only the existing instrument slot while keeping any non-instrument FX slots intact.
                const int numSlots = engine.getTrackEffects().getNumSlots (load.trackId);
                for (int s = 0; s < numSlots; ++s)
                {
                    if (auto* inst = engine.getTrackEffects().getPlugin (load.trackId, s);
                        inst != nullptr && TrackEffects::isInstrument (*inst))
                    {
                        engine.removeTrackPlugin (load.trackId, s);
                        break;
                    }
                }

                engine.session.markEffectsChanged();
                ++*pending;
                engine.addTrackPlugin (load.trackId, load.plugin,
                                       [this, trackId = load.trackId, name = load.plugin.name, state, oneDone] (const torq::String& error)
                                       {
                                           if (error.isEmpty() && state)
                                               engine.setInstrumentState (trackId, *state);

                                           engine.session.sendChangeMessage();

                                           if (error.isNotEmpty())
                                               showError ("Ask Torq", name + " couldn't be loaded:\n\n" + error);

                                           oneDone();
                                       });
                continue;
            }

            // As a track's effects load: the plug-in, then its saved state.
            auto effects = std::make_shared<torq::XmlElement> ("EFFECTS");
            auto* slot = effects->createNewChildElement ("SLOT");
            slot->addChildElement (load.plugin.createXml().release());

            if (state)
                slot->createNewChildElement ("STATE")->addTextElement (state->toBase64Encoding());

            engine.session.markEffectsChanged();
            ++*pending;
            engine.loadTrackEffects ({ { load.trackId, effects } }, [this, name = load.plugin.name, oneDone] (const torq::String& errors)
            {
                engine.session.sendChangeMessage();   // the track headers show the instrument

                if (errors.isNotEmpty())
                    showError ("Ask Torq", name + " couldn't be loaded:\n\n" + errors);

                oneDone();
            });
        }

        // The voices that factory sequences and kits brought, as a drop loads them.
        if (const auto voices = w.getVoiceLoads(); ! voices.empty())
        {
            ++*pending;
            Ai::loadVoices (engine, voices, [this, oneDone] (const torq::String& errors)
            {
                engine.session.sendChangeMessage();   // the track headers show the instruments

                if (errors.isNotEmpty())
                    showError ("Ask Torq", "Some of the sequences' instruments and effects could not be loaded:\n\n" + errors);

                oneDone();
            });
        }

        for (auto& change : w.getChainChanges())
        {
            ++*pending;
            applyAiChain (change, oneDone);
        }

        // Torqwave Synth's patch (Decrypt) and tables made from clips, on the synths the tracks play now.
        for (auto& change : w.getSynthChanges())
            if (! Ai::applySynthChange (engine, change))
                showError ("Ask Torq", "The track no longer plays Torqwave Synth, so this wasn't made: " + change.step);

        oneDone();
        return {};
    }

    if (multitrackMode || doc.getVersion() != aiStartVersion || doc.getResetCount() != aiStartReset)
        return "The file changed while the plan was made, so it wasn't applied. Ask again.";

    if (w.audioChanged() || w.markersChanged())
    {
        const auto words = request.length() > 40 ? request.substring (0, 40).trimEnd() + "..." : request;
        applyEdit (w.getAudio(), "Ask Torq: " + words, w.getSelection(), w.getMarkers());

        // A chain rendered into the audio comes back to the rack when the step is undone, as after Apply Effects Rack.
        if (const auto rendered = w.getRackRendered())
            doc.setRackApplied (rendered);
    }

    if (w.rackChanged())
    {
        if (const auto rack = w.createRackXml(); rack != nullptr && rack->getNumChildElements() > 0)
            restoreRack (*rack);
        else
            engine.clearRack();
    }

    applyPanels();
    return {};
}

void MainComponent::applyAiChain (const Ai::SessionTools::ChainChange& change, std::function<void()> done)
{
    Ai::applyChainChange (engine, change,
                          [this, trackId = change.trackId, then = std::move (done)]
                          (const torq::String& errors, const std::map<torq::uint32, torq::uint32>& slotIdMap)
    {
        if (! slotIdMap.empty())
        {
            auto remapped = *engine.session.getState();
            bool changed = false;

            for (auto& track : remapped.tracks)
            {
                if (track.id != trackId)
                    continue;

                for (auto& env : track.effectEnvelopes)
                {
                    if (const auto it = slotIdMap.find (env.slotId); it != slotIdMap.end())
                    {
                        env.slotId = it->second;
                        changed = true;
                    }
                }

                for (auto& sc : track.sidechains)
                {
                    if (const auto it = slotIdMap.find (sc.slotId); it != slotIdMap.end())
                    {
                        sc.slotId = it->second;
                        changed = true;
                    }
                }

                break;
            }

            if (changed)
                engine.session.refresh (std::move (remapped));
        }

        if (errors.isNotEmpty())
            showError ("Ask Torq", "Not every change to the track's effects could be made:\n\n" + errors);

        engine.session.sendChangeMessage();
        then();
    });
}

void MainComponent::runNextAiRender()
{
    if (aiRenders.empty())
        return;

    const auto render = aiRenders.front();
    aiRenders.erase (aiRenders.begin());
    const auto* track = engine.session.getState()->findTrack (render.trackId);
    const auto what = torq::String (render.freeze ? "freeze " : "bounce ") + (track != nullptr ? track->name.quoted() : torq::String ("a track"));

    if (track == nullptr || track->clipsEnd() == 0 || (render.freeze && track->isFrozen()) || backgroundJob != nullptr)
    {
        showError ("Ask Torq", "Couldn't " + what + (backgroundJob != nullptr ? torq::String (": another job is running") : torq::String (": the track has changed"))
                                   + (aiRenders.empty() ? torq::String() : ", so the rest of the plan's renders weren't made either") + ".");
        aiRenders.clear();
        return;
    }

    const auto next = [this] { runNextAiRender(); };

    if (render.freeze)
        freezeTrackById (render.trackId, next);
    else
        bounceTrackById (render.trackId, render.range, next);
}

Settings::Model MainComponent::makeSettingsModel()
{
    using Item = Settings::Item;
    auto* settings = appProperties.getUserSettings();
    const auto changed = [this] { commands.commandStatusChanged(); refreshAskButton(); };

    // Look: the theme, its accent and waveform colour, the time format and the editor's display.
    const auto themes = Theme::themeNames(), accents = Theme::accentNames(), waveforms = Theme::waveformNames();
    torq::StringArray waveformChoices (waveforms);
    waveformChoices.set (0, "Theme's Own");
    torq::StringArray fadeNames;

    for (auto shape : FadeShapes::all)
        fadeNames.add (FadeShapes::id (shape));

    Settings::Model model;

    model.push_back ({ "Start", "What Torqwave shows when it opens.",
        { Item::choice ("On start", "The home screen with your recent files, the file that was open when you quit, or everything that was open, as you left it",
                        { "Show the home screen", "Reopen the last file", "Continue where you left off" },
                        [settings] { return (int) Home::startWith (*settings); },
                        [settings, changed] (int i) { settings->setValue (Home::startKey, i); changed(); }) } });

    model.push_back ({ "Look", "How the app looks, and how times read. Each change shows at once.",
        { Item::choice ("Theme", "The colours of every window", themes,
                        [themes] { return torq::jmax (0, themes.indexOf (Theme::current().name)); },
                        [this, themes, settings] (int i) { setTheme (themes[i], settings->getValue (accentKey, "Blue"), settings->getValue (waveformColourKey, "Theme")); }),
          Item::choice ("Accent", "The colour of the selection, the cursor and what is on", accents,
                        [accents, settings] { return torq::jmax (0, accents.indexOf (settings->getValue (accentKey, "Blue"))); },
                        [this, accents, settings] (int i) { setTheme (Theme::current().name, accents[i], settings->getValue (waveformColourKey, "Theme")); }),
          Item::choice ("Waveform colour", "The waveform's colour, or the theme's own", waveformChoices,
                        [waveforms, settings] { return torq::jmax (0, waveforms.indexOf (settings->getValue (waveformColourKey, "Theme"))); },
                        [this, waveforms, settings] (int i) { setTheme (Theme::current().name, settings->getValue (accentKey, "Blue"), waveforms[i]); }),
          Item::choice ("Time format", "How every time reads: the rulers, the transport, the lists and the dialogs", TimeFormat::names(),
                        [] { return (int) TimeFormat::get(); },
                        [this] (int i) { setTimeFormat ((TimeFormat::Kind) torq::jlimit (0, (int) TimeFormat::Kind::count - 1, i)); }),
          Item::choice ("Editor shows", "The waveform, the spectrogram, or both one over the other", { "Waveform", "Spectrogram", "Waveform and spectrogram" },
                        [this] { return (int) waveform.getDisplay(); },
                        [this] (int i) { setDisplay ((WaveformView::Display) torq::jlimit (0, 2, i)); }) } });

    model.push_back ({ "Editing", "How edits in the file editor behave.",
        { Item::toggle ("Select at zero crossings", "Every selection end you drag or nudge lands on a zero crossing, so cuts don't click",
                        [this] { return selectZeroCrossings; },
                        [this, settings, changed] (bool on) { selectZeroCrossings = on; settings->setValue (selectZeroCrossingsKey, on); changed(); }),
          Item::choice ("Fade shape", "The curve of Fade In and Fade Out in the editor", fadeNames,
                        [this] { return (int) std::distance (FadeShapes::all.begin(), std::find (FadeShapes::all.begin(), FadeShapes::all.end(), fadeShape)); },
                        [this, settings] (int i) { fadeShape = FadeShapes::all[(size_t) torq::jlimit (0, (int) FadeShapes::all.size() - 1, i)]; settings->setValue (fadeShapeKey, FadeShapes::id (fadeShape)); }),
          Item::toggle ("File tabs over the editor", "A tab for each open file above the editor, as well as the Files panel",
                        [this] { return editorPanel != nullptr && editorPanel->areTabsWanted(); },
                        [this, settings, changed] (bool on) { if (editorPanel != nullptr) editorPanel->setTabsWanted (on); settings->setValue (fileTabsKey, on); changed(); }),
          Item::toggle ("Keep project history", "A project keeps each file's undo history, so it can be undone after it is opened again",
                        [settings] { return settings->getBoolValue (projectHistoryKey, true); },
                        [settings, changed] (bool on) { settings->setValue (projectHistoryKey, on); changed(); }),
          Item::toggle ("Preview in the open panel", "Hear files as you select them in File > Open",
                        [settings] { return settings->getBoolValue (openPreviewKey, false); },
                        [this, settings] (bool on) { settings->setValue (openPreviewKey, on); if (openPreview != nullptr) openPreview->setPreviewOn (on); }) } });

    model.push_back ({ "Playback", "How the file and the session play.",
        { Item::toggle ("Loop playback", "A selection or time range plays over and over; with none, the whole file or session",
                        [this] { return loopPlayback; },
                        [this, settings, changed] (bool on) { loopPlayback = on; settings->setValue (loopPlaybackKey, on); updatePlaybackLoop(); changed(); }),
          Item::choice ("Surround files play", "5.1 and 7.1 folded down to stereo, or to separate outputs after the output pair", { "Folded down to stereo", "To separate outputs" },
                        [this] { return engine.getSurroundOutputs() ? 1 : 0; },
                        [this, settings, changed] (int i) { engine.setSurroundOutputs (i == 1); settings->setValue ("surroundOutputs", i == 1); changed(); }) } });

    model.push_back ({ "Multitrack", "How clips are edited in the session.",
        { Item::toggle ("Snapping", "Clip edges, the cursor and the time selection snap to markers, clip edges and the grid",
                        [this] { return multitrack.isSnapping(); },
                        [this, settings, changed] (bool on) { multitrack.setSnapping (on); settings->setValue (snappingKey, on); changed(); }),
          Item::toggle ("Zero crossings on drags", "A clip edge or a split you drag lands on a zero crossing",
                        [this] { return multitrack.isFindingZeroCrossings(); },
                        [this, settings, changed] (bool on) { multitrack.setFindingZeroCrossings (on); settings->setValue (zeroCrossingsKey, on); changed(); }),
          Item::toggle ("Crossfade at edits", "Clips that overlap after an edit get a short crossfade",
                        [this] { return multitrack.isCrossfading(); },
                        [this, settings, changed] (bool on) { multitrack.setCrossfading (on); settings->setValue (crossfadingKey, on); changed(); }),
          Item::choice ("Ripple", "What deleting or cutting clips does to the time they played over", { "Leave it empty", "Close it on their tracks", "Close it on every track" },
                        [this] { return (int) multitrack.getRipple(); },
                        [this, settings, changed] (int i) { multitrack.setRipple ((SessionEdits::Ripple) i); settings->setValue (rippleKey, i); changed(); }),
          Item::toggle ("Write automation", "Moves on the mixer and in effect windows are written as automation while playing",
                        [this] { return multitrack.isWritingAutomation(); },
                        [this, changed] (bool on) { multitrack.setWritingAutomation (on); changed(); }),
          Item::toggle ("Reverse Left/Right 3D Room Rotation", "Reverse the horizontal mouse drag direction when rotating the 3D Spatial Room view",
                        [settings] { return settings->getBoolValue ("reverseSpatialOrbit", false); },
                        [this, settings, changed] (bool on)
                        {
                            settings->setValue ("reverseSpatialOrbit", on);
                            if (auto* sp = dynamic_cast<SpatialMonitorView*> (getPanel (Panels::spatial)))
                                sp->setReverseHorizontalOrbit (on);
                            changed();
                        }) } });

    model.push_back ({ "Recording", "How a take starts and ends in the session.",
        { Item::number ("Pre-roll", "Playback runs this long before a punch-in (a count-in replaces it)", 0.0, SessionRecording::Rolls::longest, 0.1, 1, "s",
                        [this] { return rolls.preroll; },
                        [this, settings] (double v) { rolls.preroll = v; settings->setValue (prerollKey, v); }),
          Item::number ("Post-roll", "Recording runs this long after a punch-out", 0.0, SessionRecording::Rolls::longest, 0.1, 1, "s",
                        [this] { return rolls.postroll; },
                        [this, settings] (double v) { rolls.postroll = v; settings->setValue (postrollKey, v); }),
          Item::toggle ("Count-in", "A bar of clicks before recording starts, in place of the pre-roll",
                        [this] { return countIn; },
                        [this, changed] (bool on) { countIn = on; changed(); }),
          Item::toggle ("Metronome", "Clicks on the beat while the session plays",
                        [this] { return engine.getPlayer().isMetronomeOn(); },
                        [this, changed] (bool on) { engine.getPlayer().setMetronome (on); changed(); }),
          Item::toggle ("Input monitoring", "Armed tracks play their inputs",
                        [this] { return inputMonitoring; },
                        [this, changed] (bool on) { inputMonitoring = on; updateInputs(); changed(); }),
          Item::toggle ("Loop recording", "Record over the time range again and again, keeping each pass as a take",
                        [this] { return loopRecording; },
                        [this, changed] (bool on) { loopRecording = on; changed(); }) } });

    model.push_back ({ "Audio", "The audio interface, its sample rate and buffer size. The output pair and the input are chosen at the bottom of the main window.",
        { Item::component ({}, 440, [this] () -> std::unique_ptr<torq::Component>
                           {
                               if (! engine.isDeviceOpen())
                                   return std::make_unique<torq::Label> ("none", "No audio device is open.");

                               return std::make_unique<torq::AudioDeviceSelectorComponent> (engine.deviceManager, 0, 0, 1, 256, true, false, true, false);
                           }) } });

    model.push_back ({ "Plug-ins", Platform::pluginFormats() + " plug-ins found by scanning. Scan for new plug-ins, retry any that failed, or remove selected entries.",
        { Item::component ({}, Item::fillPage, [this] () -> std::unique_ptr<torq::Component>
                           {
                               return std::make_unique<PluginListWindow::Panel> (engine, deadMansPedalFile, appProperties.getUserSettings());
                           }) } });

    model.push_back ({ "AI", "Experimental. Ask Torq (its button at the top, or the Edit menu) sends your words, and audio only if you let it hear clips, "
                             "to a language model on a server you run, on this computer or your network, and shows its plan before anything changes. "
                             "With it on, the model also helps Torqwave Synth's Decrypt. Torqwave ships no model.",
        { Item::toggle (Ai::askName(), "Use the language model on the server below",
                        [settings] { return Ai::Settings::load (*settings).enabled; },
                        [settings, changed] (bool on) { auto s = Ai::Settings::load (*settings); s.enabled = on; s.save (*settings); changed(); }),
          Item::component ({}, Ai::SettingsView::preferredHeight, [settings, changed] () -> std::unique_ptr<torq::Component>
                           {
                               return std::make_unique<Ai::SettingsView> ([settings] { return Ai::Settings::load (*settings); },
                                                                          [settings, changed] (const Ai::Settings& s) { s.save (*settings); changed(); });
                           }),
          Item::toggle ("Let the model hear clips", "Decrypt sends the note it is matching to the server once, for a model that takes audio to describe it. "
                        "Off: nothing but text is sent",
                        [settings] { return Ai::Settings::load (*settings).hearClips; },
                        [settings, changed] (bool on) { auto s = Ai::Settings::load (*settings); s.hearClips = on; s.save (*settings); changed(); }),
          Item::button ("Plug-in Catalogue...", "What Ask Torq knows of each effect: have the model learn them all, and read or edit what it wrote",
                        [this] { showPluginCatalogue(); }) } });

    model.push_back ({ "Keys", "Every command's keys, to change, export and import, or to take from another key set.",
        { Item::component ({}, Item::fillPage, [this]() -> std::unique_ptr<torq::Component>
                           {
                               return std::make_unique<KeyShortcuts::Editor> (commands, std::vector<KeyShortcuts::KeySet> { auditionStyleKeys() });
                           }) } });

    Settings::Section library { "Sound Library", "The folders the Sound Library indexes are chosen in its own window (F5). Its list shows WAV "
                                                 "files to start with, so the same sounds as WAV and AIFF show once; add the other formats here, "
                                                 "and bring back a folder left out of the list.", {} };

    for (const auto& choice : SoundLibrary::formatChoices())
        library.items.push_back (Item::toggle ("Show " + choice.label + " files", choice.detail,
                                               [this, name = choice.name] { return getLibraryShownFormats().contains (name); },
                                               [this, name = choice.name] (bool on)
                                               {
                                                   auto shown = getLibraryShownFormats();

                                                   if (on)
                                                       shown.addIfNotAlreadyThere (name);
                                                   else if (shown.size() > 1)
                                                       shown.removeString (name);   // the last one shown stays

                                                   setLibraryShownFormats (shown);
                                               }));

    library.items.push_back (Item::button ("Folders Left Out...", "Bring a folder left out of the Sound Library's list back into it", [this]
    {
        torq::PopupMenu menu;
        const auto folders = getLibraryFoldersLeftOut();

        if (folders.isEmpty())
            menu.addItem (1, "No folder is left out", false);

        for (int i = 0; i < folders.size(); ++i)
        {
            torq::PopupMenu sub;
            sub.addItem (100 + i, "Show in the List Again");
            menu.addSubMenu (folders[i].getFullPathName(), sub);
        }

        menu.showMenuAsync (torq::PopupMenu::Options(), [this, folders] (int result)
        {
            if (! torq::isPositiveAndBelow (result - 100, folders.size()))
                return;

            auto kept = folders;
            kept.remove (result - 100);
            setLibraryFoldersLeftOut (kept);
        });
    }));
    library.items.push_back (Item::button ("Sound Library...", "Show the Sound Library", [this] { showSoundLibrary(); }));
    model.push_back (std::move (library));

    model.push_back ({ "Sequence Library", "The folder the Sequence Library keeps its sequences and kits in. Changing it doesn't move "
                                           "the sequences already saved: copy them across in the Finder, or open a pack of them.",
        { Item::component ("Folder", 30, [this]() -> std::unique_ptr<torq::Component>
                           {
                               return std::make_unique<SequenceLibraryView::FolderSetting> ([this] (const torq::File& folder)
                               {
                                   SequenceLibrary::setChosenFolder (folder);
                                   appProperties.getUserSettings()->setValue (sequenceLibraryFolderKey, folder.getFullPathName());

                                   if (auto it = madePanels.find (Panels::sequenceLibrary); it != madePanels.end())
                                       if (auto* view = dynamic_cast<SequenceLibraryView*> (it->second.get()))
                                           view->setFolder (SequenceLibrary::defaultFolder());
                               });
                           }) } });

    return model;
}

void MainComponent::askToNewFile()
{
    if (isRecording())
        return;

    const torq::Array<int> rates { 8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000 };
    const torq::Array<int> channelCounts { 1, 2, 6, 8 }, depths { 16, 24, 32 };
    constexpr double shortest = 0.1, longest = 3600.0;

    auto* box = new torq::AlertWindow ("New File", "A new file of silence to record, paste or generate into. It opens beside the files open, "
                                                   "unsaved until Save As. Length " + torq::String (shortest, 1) + " to 3,600 s.",
                                       torq::MessageBoxIconType::NoIcon, this);
    torq::StringArray rateNames, channelNames { "Mono", "Stereo", "5.1 (6 channels)", "7.1 (8 channels)" }, depthNames { "16-bit", "24-bit", "32-bit float" };

    for (auto r : rates)
        rateNames.add (torq::String (r) + " Hz");

    // The interface's rate to start with, as a recording would take it.
    auto rate = newFileRate;

    if (rate == 0)
        if (auto* device = engine.deviceManager.getCurrentAudioDevice())
            rate = (int) std::llround (device->getCurrentSampleRate());

    box->addComboBox ("rate", rateNames, "Sample rate");
    box->addComboBox ("channels", channelNames, "Channels");
    box->addComboBox ("depth", depthNames, "Bit depth");
    box->addTextEditor ("seconds", torq::String (newFileSeconds, 1), "Length (s)");
    box->getComboBoxComponent ("rate")->setSelectedItemIndex (torq::jmax (0, rates.indexOf (rates.contains (rate) ? rate : 48000)));
    box->getComboBoxComponent ("channels")->setSelectedItemIndex (torq::jmax (0, channelCounts.indexOf (newFileChannels)));
    box->getComboBoxComponent ("depth")->setSelectedItemIndex (torq::jmax (0, depths.indexOf (newFileDepth)));
    box->addButton ("Create", 1, torq::KeyPress (torq::KeyPress::returnKey));

    // What was copied, as a file of its own: its length exactly, so there is no silence to trim off.
    if (! clipboard.isEmpty())
        box->addButton ("From Clipboard (" + torq::String ((double) clipboard.getNumFrames() / clipboard.sampleRate, 2) + " s)", 2);

    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, rates, channelCounts, depths] (int result)
    {
        if (result == 2)
        {
            newFileDepth = depths[box->getComboBoxComponent ("depth")->getSelectedItemIndex()];
            newFileFromClipboard (newFileDepth);
            return;
        }

        if (result != 1)
            return;

        const auto seconds = box->getTextEditorContents ("seconds").getDoubleValue();

        if (! (seconds >= shortest && seconds <= longest))
        {
            torq::MessageManager::callAsync ([] { showError ("New File", "The length must be from 0.1 to 3,600 s."); });
            return;
        }

        newFileRate = rates[box->getComboBoxComponent ("rate")->getSelectedItemIndex()];
        newFileChannels = channelCounts[box->getComboBoxComponent ("channels")->getSelectedItemIndex()];
        newFileDepth = depths[box->getComboBoxComponent ("depth")->getSelectedItemIndex()];
        newFileSeconds = seconds;
        newFile (newFileRate, newFileChannels, newFileDepth, seconds);
    }), true);
}

void MainComponent::newFile (double sampleRate, int channels, int bitDepth, double seconds)
{
    if (isRecording())
        return;

    // Beside the files open, as an opened file goes; the editor starts at the file's start.
    stopPreview();
    openFiles.prepareForAnother (waveform.getPlace());
    engine.newDocument (channels, sampleRate, bitDepth, (torq::int64) std::llround (seconds * sampleRate));
    setMultitrack (false);
    waveform.setPlace ({});
    waveform.zoomToFit();
    refreshTitle();
    timerCallback();
    commands.commandStatusChanged();
}

void MainComponent::newFileFromClipboard (int bitDepth)
{
    if (isRecording() || clipboard.isEmpty())
        return;

    // A file as long as the clipboard at its rate and channels, then the clipboard in place of its silence.
    const auto clip = clipboard;
    newFile (clip.sampleRate, clip.numChannels, bitDepth, (double) clip.getNumFrames() / clip.sampleRate);
    auto& doc = engine.document;
    applyEdit (AudioEdits::replaceWithClip (*doc.getSnapshot(), 0, doc.getNumFrames(), clip), "Paste Clipboard as New File", { 0, 0 });
    waveform.zoomToFit();
}

void MainComponent::chooseSampleRate()
{
    auto& doc = engine.document;
    const torq::Array<int> rates { 8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000 };

    auto* box = new torq::AlertWindow ("Convert Sample Rate",
                                       "This file is " + torq::String (doc.getSampleRate()) + " Hz. Convert it to:",
                                       torq::MessageBoxIconType::NoIcon, this);
    torq::StringArray names;

    for (auto r : rates)
        names.add (torq::String (r) + " Hz");

    box->addComboBox ("rate", names);
    auto* combo = box->getComboBoxComponent ("rate");

    // Offer the interface's rate first, since that is usually why a file is converted.
    auto suggested = rates.indexOf (48000);

    if (auto* device = engine.deviceManager.getCurrentAudioDevice())
        if (const auto i = rates.indexOf ((int) std::llround (device->getCurrentSampleRate()));
            i >= 0 && ! torq::exactlyEqual ((double) rates[i], doc.getSampleRate()))
            suggested = i;

    combo->setSelectedItemIndex (suggested);
    box->addButton ("Convert", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, rates] (int result)
    {
        if (result == 1)
            convertSampleRate ((double) rates[box->getComboBoxComponent ("rate")->getSelectedItemIndex()]);
    }), true);
}

void MainComponent::convertSampleRate (double newRate)
{
    auto& doc = engine.document;

    if (torq::exactlyEqual (newRate, doc.getSampleRate()) || backgroundJob != nullptr)
        return;

    engine.getPlayer().pause();

    auto result = std::make_shared<AudioDocument::Snapshot>();
    const auto snapshot = doc.getSnapshot();
    const auto oldRate = doc.getSampleRate();
    const auto version = doc.getVersion();

    backgroundJob = std::make_unique<BackgroundJob> (*this, "Converting to " + torq::String (newRate / 1000.0, 1) + " kHz...",
        [result, snapshot, oldRate, newRate] (const std::function<bool (float)>& progress)
        {
            *result = SampleRateConverter::convert (*snapshot, oldRate, newRate, progress);
            return *result != nullptr;
        },
        [this, result, oldRate, newRate, version]
        {
            auto& d = engine.document;

            if (d.getVersion() != version)
            {
                showError ("Convert Sample Rate", "The audio changed during the conversion, so the result was discarded.");
                return;
            }

            const auto scale = [&] (torq::int64 frame) { return (torq::int64) std::llround ((double) frame * newRate / oldRate); };
            const auto sel = waveform.getSelection();
            d.applyNewRate (*result, newRate, SampleRateConverter::convert (d.getMarkers(), oldRate, newRate),
                            "Convert to " + torq::String (newRate / 1000.0, 1) + " kHz");
            waveform.setSelection ({ scale (sel.getStart()), scale (sel.getEnd()) });
            recordStep ({ "convertRate", { { "rate", newRate } }, nullptr });
        });
    backgroundJob->launchThread();
}

void MainComponent::toggleRecord()
{
    if (! engine.isDeviceOpen())
        return;

    if (isRecording())
        stopRecording();
    else
        startRecording();
}

void MainComponent::startRecording()
{
    stopPreview();
    auto& recorder = engine.getRecorder();
    auto& player = engine.getPlayer();
    auto& doc = engine.document;
    auto* device = engine.deviceManager.getCurrentAudioDevice();

    if (device == nullptr)
    {
        showError ("Record", "No audio device is open.");
        return;
    }

    if (multitrackMode)
    {
        startSessionRecording();
        return;
    }

    if (! recorder.isInputActive())
    {
        showError ("Record", "Choose an input to record from first (Input, at the bottom of the window).");
        return;
    }

    const auto deviceRate = device->getCurrentSampleRate();

    if (! doc.hasAudio())
    {
        // A new recording takes the interface's rate and the input's channel count.
        if (! torq::exactlyEqual (doc.getSampleRate(), deviceRate) || doc.getNumChannels() != engine.getInputNumChannels())
        {
            doc.reset (std::make_shared<const AudioSnapshot> (engine.getInputNumChannels(), std::vector<AudioSnapshot::Segment>()),
                       deviceRate, {}, 24);
            player.resetSource();
        }
    }
    else if (! torq::exactlyEqual (doc.getSampleRate(), deviceRate))
    {
        showError ("Record", "This file is " + torq::String (doc.getSampleRate()) + " Hz but the interface runs at "
                               + torq::String (deviceRate) + " Hz. Set the interface to the file's rate in Settings > Audio, "
                               "or convert the file to " + torq::String (deviceRate) + " Hz (Edit > Convert Sample Rate).");
        return;
    }

    const auto sel = waveform.getSelection();
    punchIn = sel.isEmpty() ? torq::jmin (waveform.getCursor(), doc.getNumFrames()) : sel.getStart();
    punchOut = sel.isEmpty() ? -1 : sel.getEnd();
    recordLatency = engine.getRoundTripLatency();

    player.pause();

    if (! recorder.start())
    {
        showError ("Record", "The recorder could not start.");
        return;
    }

    // Over existing audio, play from the preroll so the performer hears what comes before the
    // punch-in; the player's frame counter is also what lines the take up. A new file just records.
    if (doc.hasAudio())
        player.play (rolls.startFrame (punchIn, deviceRate), -1);

    torq::Logger::writeToLog ("Recording: input " + torq::String (engine.getInputFirstChannel() + 1) + " x"
                              + torq::String (engine.getInputNumChannels()) + ", punch in " + torq::String (punchIn)
                              + ", punch out " + torq::String (punchOut) + (recordingLoop ? ", looping" : "")
                              + ", round trip " + torq::String (recordLatency));
    refreshInputChoices();
    commands.commandStatusChanged();
}

void MainComponent::stopRecording()
{
    if (! isRecording())
        return;

    std::map<Recorder*, Recorder::Take> takes;

    for (auto* r : engine.getRecorders())
        if (r->isRecording())
            takes[r] = r->stop();

    engine.getPlayer().pause();
    engine.getPlayer().clearLoop();
    engine.getPlayer().setCountIn (-1);
    refreshInputChoices();
    commands.commandStatusChanged();
    torq::int64 dropped = 0;

    for (auto& [r, t] : takes)
    {
        torq::Logger::writeToLog ("Recorded " + torq::String (t.clip.getNumFrames()) + " frames from input "
                                  + torq::String (r->getInputFirstChannel() + 1) + " x" + torq::String (r->getInputNumChannels())
                                  + ", anchor " + torq::String (t.anchorRecorded) + " -> " + torq::String (t.anchorPlayed)
                                  + ", dropped " + torq::String (t.droppedFrames));
        dropped += t.droppedFrames;
    }

    if (dropped > 0)
        showError ("Record", torq::String (dropped) + " frames were lost because the computer could not keep up. "
                               "Listen to the take before keeping it.");

    if (recordingSession)
    {
        recordingSession = false;
        multitrack.showRecording ({});
        finishSessionRecording (takes);
        return;
    }

    const auto& take = takes.begin()->second;
    const auto placement = Recorder::place (take, punchIn, punchOut, recordLatency);

    if (placement.takeEnd <= placement.takeStart)
        return;

    const AudioSnapshot takeAudio (take.clip.numChannels, take.clip.segments);
    const auto clip = AudioEdits::copy (takeAudio, placement.takeStart, placement.takeEnd, take.clip.sampleRate);

    auto& doc = engine.document;
    const auto snapshot = doc.getSnapshot();
    const auto start = torq::jmin (placement.destStart, snapshot->getNumFrames());
    const auto end = torq::jmin (start + clip.getNumFrames(), snapshot->getNumFrames());

    applyEdit (AudioEdits::replaceWithClip (*snapshot, start, end, clip), "Record", { start, start + clip.getNumFrames() },
               MarkerEdits::afterReplace (doc.getMarkers(), start, end, clip.getNumFrames()));
}

void MainComponent::startSessionRecording()
{
    auto& player = engine.getPlayer();
    auto& session = engine.session;
    const auto deviceRate = engine.deviceManager.getCurrentAudioDevice()->getCurrentSampleRate();

    // Each armed track records from its input's recorder; with none armed, the take goes onto a
    // new track from the recording input.
    updateInputs();
    recordTracks.clear();

    for (auto id : multitrack.getArmedTracks())
    {
        const auto* t = session.getState()->findTrack (id);
        auto* r = engine.getRecorderFor (t->input);

        if (r == nullptr || ! r->isInputActive())
        {
            showError ("Record", "The input " + t->name + " records from is not on. Choose one with its In button, "
                                 "or the recording input at the bottom of the window.");
            return;
        }

        recordTracks.emplace_back (id, r);
    }

    if (recordTracks.empty())
    {
        if (! engine.getRecorder().isInputActive())
        {
            showError ("Record", "Choose an input to record from first (Input, at the bottom of the window).");
            return;
        }

        recordTracks.emplace_back (0, &engine.getRecorder());
    }

    const auto rateDiffers = ! torq::exactlyEqual (session.getSampleRate(), deviceRate);

    if (rateDiffers && session.getState()->getLength() > 0)
    {
        showError ("Record", "This session is " + torq::String (session.getSampleRate()) + " Hz but the interface runs at "
                               + torq::String (deviceRate) + " Hz. Set the interface to the session's rate in Settings > Audio.");
        return;
    }

    // A session with no audio yet takes the interface's rate, as a Record step that the take
    // replaces when it lands (see finishSessionRecording).
    recordChangedRate = rateDiffers;

    if (rateDiffers)
    {
        auto next = *session.getState();
        next.sampleRate = deviceRate;
        session.apply (std::move (next), "Record");
        player.resetSource();
    }

    const auto range = multitrack.getTimeSelection();
    punchIn = range.isEmpty() ? multitrack.getCursor() : range.getStart();
    punchOut = range.isEmpty() ? -1 : range.getEnd();
    recordLatency = engine.getRoundTripLatency();
    recordingLoop = loopRecording && ! range.isEmpty();

    // A count-in starts a bar (as long as the one the punch-in is in) before the punch-in, with
    // clicks up to it; otherwise the pre-roll.
    const auto now = session.getState();
    const auto map = now->tempoMap();
    const auto bar = map.barAt (punchIn);
    const auto from = countIn ? torq::jmax ((torq::int64) 0, punchIn - (map.barFrame (bar + 1) - map.barFrame (bar)))
                              : rolls.startFrame (punchIn, deviceRate);
    player.setCountIn (countIn ? punchIn : -1);

    player.pause();
    std::set<Recorder*> started;

    for (auto& [id, r] : recordTracks)
    {
        if (started.count (r) > 0)
            continue;

        if (! r->start())
        {
            for (auto* s : started)
                s->stop();

            showError ("Record", "The recorder could not start.");
            return;
        }

        started.insert (r);
    }

    // Always play, from the preroll: the performer hears the session, and the player's frame
    // counter lines the take up. Past the end of the session it plays silence until stopped.
    recordingSession = true;
    player.play (from, std::numeric_limits<torq::int64>::max() / 4);

    // A playback loop gives way: a take loops only with loop recording.
    playingLoop = {};

    if (recordingLoop)
        player.setLoop (punchIn, punchOut);
    else
        player.clearLoop();

    torq::Logger::writeToLog ("Recording to the session: " + torq::String ((int) recordTracks.size()) + " track(s) from "
                              + torq::String ((int) started.size()) + " input(s), punch in " + torq::String (punchIn)
                              + ", punch out " + torq::String (punchOut) + (recordingLoop ? ", looping" : "")
                              + ", round trip " + torq::String (recordLatency));
    refreshInputChoices();
    commands.commandStatusChanged();
}

torq::File MainComponent::recordingsFolder() const
{
    // Beside a saved session, in a folder of its own; otherwise in the user's Music folder.
    const auto file = engine.session.getFile();

    if (file != torq::File())
        return file.getSiblingFile (file.getFileNameWithoutExtension() + " Recordings");

    return torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile ("Torqwave").getChildFile ("Recordings");
}

void MainComponent::finishSessionRecording (const std::map<Recorder*, Recorder::Take>& takes)
{
    const auto looped = recordingLoop;
    recordingLoop = false;

    const auto folder = recordingsFolder();

    if (const auto made = folder.createDirectory(); made.failed())
    {
        showError ("Record", "Could not make the recordings folder " + folder.getFullPathName() + ": " + made.getErrorMessage());
        return;
    }

    // Takes are kept as 32-bit float WAVs, so they are exactly what came in.
    auto state = *engine.session.getState();
    const auto stamp = torq::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S");
    const auto save = [&] (const AudioDocument::Snapshot& audio, const torq::String& trackName, torq::String& error)
    {
        const auto file = folder.getNonexistentChildFile (torq::File::createLegalFileName (trackName) + " " + stamp, ".wav", false);
        error = AudioFileIO::save (*audio, state.sampleRate, file, 32, engine.formatManager);
        return file;
    };

    const auto result = SessionRecording::land (state, recordTracks, takes, punchIn, punchOut, recordLatency, looped, save);

    if (result.error.isNotEmpty())
    {
        showError ("Record", "Could not save the take: " + result.error);
        return;
    }

    if (result.landed == 0)
        return;

    // One undo step, which also takes back the rate change of a session that had no audio yet.
    engine.session.apply (std::move (state), SessionRecording::describe (result, looped), recordChangedRate);
    multitrack.setTimeSelection ({});
}

void MainComponent::showAudioSettings()
{
    if (! engine.isDeviceOpen())
        return;

    auto* selector = new torq::AudioDeviceSelectorComponent (engine.deviceManager, 0, 0, 1, 256,
                                                             true, false, true, false);
    selector->setSize (520, 520);

    torq::DialogWindow::LaunchOptions o;
    o.content.setOwned (selector);
    o.dialogTitle = "Audio Settings";
    o.dialogBackgroundColour = Theme::surface;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

void MainComponent::showKeyShortcuts()
{
    showSettings ("Keys");
}

void MainComponent::showGuide (const torq::String& page)
{
    // Deleted later, not inside its own close button's callback.
    if (guideWindow == nullptr)
    {
        guideWindow = std::make_unique<Guide::Window> ([this]
        {
            torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<MainComponent> (this)]
            {
                if (safe != nullptr)
                    safe->guideWindow = nullptr;
            });
        });
        places->watch (*guideWindow, "User Guide");
    }

    guideWindow->getBrowser().show (page);
    guideWindow->toFront (true);
}

void MainComponent::showPluginList()
{
    if (pluginListWindow == nullptr)
    {
        pluginListWindow = std::make_unique<PluginListWindow> (engine, deadMansPedalFile, appProperties.getUserSettings(),
                                                              [this] { pluginListWindow = nullptr; });
        places->watch (*pluginListWindow, "Plug-ins");
    }
    else
    {
        pluginListWindow->toFront (true);
    }
}

void MainComponent::showEditor (int slotIndex)
{
    if (auto* plugin = engine.getRackPlugin (slotIndex))
        showEditor (*plugin);
}

void MainComponent::showEditor (torq::AudioProcessor& p)
{
    auto* plugin = &p;

    for (auto* w : editorWindows)
    {
        if (&w->processor == plugin)
        {
            w->toFront (true);
            return;
        }
    }

    // An instrument's window has keys to play it by: the computer's, and a strip to click.
    const auto* asInstance = dynamic_cast<torq::AudioPluginInstance*> (plugin);
    const auto playable = asInstance != nullptr && TrackEffects::isInstrument (*asInstance);

    if (auto* drums = dynamic_cast<BuiltInEffects::BasicDrumsProcessor*> (plugin))
    {
        drums->onDropPattern = [this, drums] (const torq::MidiFile& midi, const torq::String& clipName) -> bool
        {
            auto next = *engine.session.getState();
            torq::uint32 targetTrackId = 0;

            for (auto& track : next.tracks)
            {
                if (engine.getTrackEffects().getInstrument (track.id) == drums)
                {
                    targetTrackId = track.id;
                    break;
                }
            }

            if (targetTrackId == 0)
                return false;

            torq::MemoryOutputStream mos;
            if (! midi.writeTo (mos))
                return false;

            torq::MemoryInputStream mis (mos.getData(), mos.getDataSize(), false);
            auto imported = MidiIn::importFile (mis, next.sampleRate);
            if (imported.clips.empty())
                return false;

            auto clip = std::move (imported.clips.front());
            if (clipName.isNotEmpty())
                clip.name = clipName;
            clip.position = torq::jmax ((torq::int64) 0, multitrack.getCursor());

            const auto id = SessionEdits::addNoteClip (next, targetTrackId, std::move (clip));
            if (id == 0)
                return false;

            engine.session.apply (std::move (next), "Drop Maschine Pattern");
            multitrack.selectNoteClip (id);
            return true;
        };
    }

    editorWindows.add (new PluginEditorWindow (*plugin, [this] (PluginEditorWindow* w)
    {
        torq::MessageManager::callAsync ([this, safe = torq::Component::SafePointer<PluginEditorWindow> (w)]
        {
            if (safe != nullptr)
            {
                // A 5.1 track's copies of the effect take what was changed in its window.
                engine.refreshEffectCopies (safe->processor);
                editorWindows.removeObject (safe.getComponent());
            }
        });
    },
    playable ? std::function<void (const torq::MidiMessage&)> ([this] (const torq::MidiMessage& m) { engine.getLiveMidi().addMessage (m); }) : nullptr,
    playable ? std::function<bool (const torq::KeyPress&)> ([this] (const torq::KeyPress& k) { return commands.getKeyMappings()->keyPressed (k, this); }) : nullptr,
    playable ? std::function<bool()> ([this] { return engine.getPlayer().isPlaying() || isRecording(); }) : nullptr));

    if (auto* keys = editorWindows.getLast()->getKeys())
        keys->aboutToPlay = [this] { routeLiveMidi(); };

    const auto* instance = dynamic_cast<torq::AudioPluginInstance*> (plugin);
    places->watch (*editorWindows.getLast(), "Plug-in " + (instance != nullptr ? instance->getPluginDescription().createIdentifierString()
                                                                                : plugin->getName()), true);
}

void MainComponent::closeEditorFor (torq::AudioProcessor* processor)
{
    for (int i = editorWindows.size(); --i >= 0;)
        if (&editorWindows[i]->processor == processor)
            editorWindows.remove (i);
}

void MainComponent::saveRack()
{
    chooser = std::make_unique<torq::FileChooser> ("Save effects rack", torq::File(), "*.tqrack");
    chooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const torq::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == torq::File())
                                  return;

                              if (! engine.createRackXml()->writeTo (file.withFileExtension ("tqrack")))
                                  showError ("Save failed", "Could not write " + file.getFullPathName());
                          });
}

void MainComponent::loadRack()
{
    chooser = std::make_unique<torq::FileChooser> ("Load effects rack", torq::File(), "*.tqrack;*.sbrack");
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [this] (const torq::FileChooser& fc)
                          {
                              auto xml = torq::parseXML (fc.getResult());

                              if (xml == nullptr)
                                  return;

                              engine.loadRackXml (*xml, [] (const torq::String& errors)
                              {
                                  if (errors.isNotEmpty())
                                      showError ("Some plug-ins did not load", errors);
                              });
                          });
}

//==============================================================================
torq::Component* MainComponent::getPanel (const torq::String& id)
{
    if (id == Panels::editor)       return editorPanel.get();
    if (id == Panels::rack)         return &rackView;
    if (id == Panels::selection)    return &selectionPanel;

    if (! Panels::all().contains (id))
        return nullptr;

    auto& made = madePanels[id];

    if (made != nullptr)
        return made.get();

    const auto selectedClip = [this] { return multitrack.getSelectedClip(); };

    if (id == Panels::files)
    {
        auto panel = std::make_unique<FilesPanel> (openFiles);
        panel->onChoose = [this] (int index) { switchToFile (index); };
        panel->onClose = [this] (int index) { closeFile (index); };
        made = std::move (panel);
    }
    else if (id == Panels::mixer)
    {
        auto mixer = std::make_unique<MixerView> (engine);
        mixer->setAutomationWriter (&multitrack);
        mixer->addMidiLearnMenu = [this] (torq::PopupMenu& menu, torq::uint32 trackId) { addMidiLearnMenu (menu, trackId); };
        mixer->onOpenInstrument = [this] (torq::uint32 trackId) { multitrack.selectTrackWithId (trackId); multitrack.showInstrumentWindow (trackId); };
        mixer->onInstrumentMenu = [this] (torq::uint32 trackId, torq::Component& target) { multitrack.selectTrackWithId (trackId); multitrack.showInstrumentMenu (trackId, target); };
        made = std::move (mixer);
    }
    else if (id == Panels::clipProperties)
        made = std::make_unique<ClipProperties> (engine, [this] { return multitrack.isNoteClipLast() ? 0 : multitrack.getSelectedClip(); },
                                                 [this] { return multitrack.isNoteClipLast() ? multitrack.getSelectedNoteClip() : 0; });
    else if (id == Panels::sequenceLibrary)
    {
        auto panel = std::make_unique<SequenceLibraryView>();
        ensureSequencePreview();
        panel->setPreview (sequencePreview.get());
        panel->onPlayOnChanged = [this] (const SequencePreview::PlayOn& on) { on.save (*appProperties.getUserSettings()); };
        panel->onUse = [this] (const torq::File& file)
        {
            // When the Pattern Editor is open with a highlighted instrument channel, double-clicking
            // a single sequence loads it directly into that pattern channel using that track's instrument.
            if (dock != nullptr && dock->isShown (Panels::patternEditor) && ! file.hasFileExtension (SequenceKit::extension))
            {
                if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
                {
                    if (const auto targetTrackId = pe->getSelectedChannelTrackId(); targetTrackId != 0)
                    {
                        loadSequenceIntoPatternChannel (file, pe->getActivePatternId(), targetTrackId);
                        return;
                    }
                }
            }

            const auto state = engine.session.getState();
            int track = (int) state->tracks.size();

            for (size_t i = 0; i < state->tracks.size(); ++i)
                if (state->tracks[i].id == multitrack.getSelectedTrackId())
                    track = (int) i;

            addSequenceToSession (file, track, multitrack.getCursor(), true);
        };
        panel->getPatternTargetLabel = [this] () -> torq::String
        {
            auto it = madePanels.find (Panels::patternEditor);
            if (it == madePanels.end())
                return {};
            auto* pe = dynamic_cast<PatternEditorView*> (it->second.get());
            if (pe == nullptr)
                return {};
            const auto trackId = pe->getSelectedChannelTrackId();
            if (trackId == 0)
                return {};
            const auto s = engine.session.getState();
            if (s == nullptr)
                return {};
            const auto* tr = s->findTrack (trackId);
            if (tr == nullptr)
                return {};
            const auto* pat = s->findPattern (pe->getActivePatternId());
            const auto patName = pat != nullptr ? pat->name : torq::String ("Pattern 1");
            return patName + " : " + tr->name;
        };
        panel->onLoadIntoPatternChannel = [this] (const torq::File& file)
        {
            auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor));
            if (pe == nullptr)
                return;
            const auto trackId = pe->getSelectedChannelTrackId();
            if (trackId != 0)
                loadSequenceIntoPatternChannel (file, pe->getActivePatternId(), trackId);
        };
        panel->onImportAsPattern = [this] (const torq::File& file)
        {
            importSequenceAsPattern (file);
        };
        panel->onNew = [this] (const torq::String& folder) { askForNewSequence (folder); };
        panel->onEdit = [this] (const torq::File& file) { editInSequencer (file); };
        panel->getSessionKey = [this] { return engine.session.getState()->musicalKey; };
        panel->onTransposeDropsChanged = [this] (bool on) { appProperties.getUserSettings()->setValue (transposeDropsKey, on); };
        panel->getInstruments = [this] { return Instrument::known (engine.knownPlugins); };
        made = std::move (panel);
    }
    else if (id == Panels::sequencer)
    {
        auto panel = std::make_unique<SequencerView> (engine);
        panel->onEditPlugin = [this] (torq::AudioPluginInstance& p) { showEditor (p); };
        panel->onPluginRemoved = [this] (torq::AudioProcessor* p) { closeEditorFor (p); };
        panel->showAskButton (Ai::askName(), [this] { showAskTorqwave (true); });
        panel->onSaved = [this] (const torq::File&)
        {
            if (auto* library = dynamic_cast<SequenceLibraryView*> (getPanel (Panels::sequenceLibrary)))
                library->refresh();
        };
        made = std::move (panel);
    }
    else if (id == Panels::ideaBoard)
    {
        auto panel = std::make_unique<IdeaBoardView> (engine);
        panel->onPluginRemoved = [this] (torq::AudioProcessor* p) { closeEditorFor (p); };
        panel->onEdit = [this] (const torq::File& file) { editInSequencer (file); };
        panel->onSendToSession = [this] (const IdeaBoard& board) { sendIdeaBoardToSession (board); };
        panel->onSendSceneAsPattern = [this] (const IdeaBoard& board, int sceneIndex) { sendIdeaBoardSceneAsPattern (board, sceneIndex); };
        made = std::move (panel);
    }
    else if (id == Panels::patternEditor)
    {
        auto panel = std::make_unique<PatternEditorView> (engine);
        panel->onActivePatternChanged = [this] (torq::uint32 patId)
        {
            if (auto* picker = dynamic_cast<PatternPickerView*> (getPanel (Panels::patternPicker)))
                picker->setSelectedPattern (patId, false);
        };
        panel->onSelectedChannelChanged = [this] (torq::uint32 trackId)
        {
            if (trackId != 0)
            {
                multitrack.selectTrackWithId (trackId);
                if (sequencePreview != nullptr)
                    sequencePreview->refreshTarget();
            }

            if (auto it = madePanels.find (Panels::pianoRoll); it != madePanels.end())
                if (auto* pr = dynamic_cast<NoteEditor*> (it->second.get()))
                    pr->refresh();
            if (auto it = madePanels.find (Panels::score); it != madePanels.end())
                if (auto* sc = dynamic_cast<NoteEditor*> (it->second.get()))
                    sc->refresh();
        };
        panel->onOpenTrackInstrument = [this] (torq::uint32 trackId)
        {
            multitrack.selectTrackWithId (trackId);
            multitrack.showInstrumentWindow (trackId);
        };
        panel->onOpenTrackEffects = [this] (torq::uint32 trackId, torq::Component& anchor)
        {
            multitrack.selectTrackWithId (trackId);
            multitrack.showEffectsMenu (trackId, anchor);
        };
        panel->onAddInstrumentTrack = [this] (const torq::PluginDescription& d)
        {
            addInstrumentTrackWithDescription (d);
        };
        panel->onSavePatternToLibrary = [this] (torq::uint32 patId) { savePatternToSequenceLibrary (patId); };
        panel->onSaveChannelToLibrary = [this] (torq::uint32 patId, torq::uint32 trackId) { savePatternChannelToSequenceLibrary (patId, trackId); };
        panel->onQuickRenderPattern = [this] (torq::uint32 patId) { quickRenderPattern (patId); };
        panel->onExportPatternMidi = [this] (torq::uint32 patId) { exportPatternMidi (patId); };
        panel->onPlacePatternAtCursor = [this] (torq::uint32 patId) { placePatternAtCursor (patId); };
        panel->onPlayModeChanged = [this] (bool) { commands.commandStatusChanged(); };
        panel->onTogglePlay = [this]
        {
            if (! multitrackMode)
                setMultitrack (true);
            togglePlay();
        };
        panel->getInstruments = [this] { return Instrument::known (engine.knownPlugins); };
        panel->onAuditionNote = [this] (torq::uint32 trackId, int pitch, float velocity)
        {
            auto& live = engine.getLiveMidi();
            if (velocity <= 0.0f)
            {
                live.addMessage (torq::MidiMessage::noteOff (1, pitch));
                auditionTrack = 0;
            }
            else if (trackId != 0)
            {
                auditionTrack = trackId;
                live.setTrack (trackId);
                live.addMessage (torq::MidiMessage::noteOn (1, pitch, velocity));
            }
        };
        panel->onDropSequenceOnChannel = [this] (const torq::File& file, torq::uint32 patternId, torq::uint32 trackId)
        {
            loadSequenceIntoPatternChannel (file, patternId, trackId);
        };
        made = std::move (panel);
    }
    else if (id == Panels::patternPicker)
    {
        auto panel = std::make_unique<PatternPickerView> (engine);
        ensureSequencePreview();
        panel->setPreview (sequencePreview.get());
        panel->onPatternSelected = [this] (torq::uint32 patId)
        {
            if (auto* pe = dynamic_cast<PatternEditorView*> (getPanel (Panels::patternEditor)))
                pe->setActivePattern (patId);
        };
        panel->onOpenPatternEditor = [this] (torq::uint32 patId) { openPatternInEditor (patId); };
        panel->onPlacePatternAtCursor = [this] (torq::uint32 patId) { placePatternAtCursor (patId); };
        panel->onSavePatternToLibrary = [this] (torq::uint32 patId) { savePatternToSequenceLibrary (patId); };
        panel->onSavePatternToLibraryFolder = [this] (torq::uint32 patId, const torq::StringArray& folder) { savePatternToSequenceLibrary (patId, folder); };
        panel->onQuickRenderPattern = [this] (torq::uint32 patId) { quickRenderPattern (patId); };
        panel->onExportPatternMidi = [this] (torq::uint32 patId) { exportPatternMidi (patId); };
        panel->onImportSequenceAsPattern = [this] (const torq::File& file) { importSequenceAsPattern (file); };
        panel->onImportProjectPattern = [this] (const torq::File& file, int idx) { importProjectPattern (file, idx); };
        panel->onSaveProjectPatternToLibrary = [this] (const torq::File& file, int idx) { saveProjectPatternToLibrary (file, idx); };
        panel->getOtherProjectFiles = [this] { return collectOtherProjectFiles(); };
        panel->onBrushChanged = [this] (bool armed, torq::uint32 patId)
        {
            multitrack.setPatternBrush (armed ? patId : 0u);
        };
        panel->refreshLibrary();
        made = std::move (panel);
    }
    else if (id == Panels::inspector)
    {
        auto inspector = std::make_unique<TrackInspector> (engine, [this] { return multitrack.getSelectedTrackId(); });
        inspector->showEditor = [this] (torq::AudioProcessor& p) { showEditor (p); };
        inspector->showInstrumentMenu = [this] (torq::uint32 trackId, torq::Component& target) { multitrack.showInstrumentMenu (trackId, target); };
        made = std::move (inspector);
    }
    else if (id == Panels::clipList)
        made = std::make_unique<ClipList> (engine, selectedClip, [this] (torq::uint32 clip) { multitrack.showClip (clip); });
    else if (id == Panels::markers)
        made = std::make_unique<MarkerTable> (engine.session, MarkerTable::Actions { [this] (int i) { multitrack.showMarker (i); },
                                                                                    [this] (int i) { multitrack.renameMarker (i); },
                                                                                    [this] (int i) { multitrack.deleteMarker (i); } });
    else if (id == Panels::history)
        made = std::make_unique<UndoHistory> (engine.session, engine.document, [this] { return multitrackMode; });
    else if (id == Panels::levels)
    {
        auto panel = std::make_unique<LevelsPanel>();
        panel->readPeaks = [this] { return engine.takeMasterPeaks (AudioEngine::MasterReader::levels); };
        made = std::move (panel);
    }
    else if (id == Panels::spectrum)
    {
        auto panel = std::make_unique<Analysis::SpectrumPanel>();
        panel->readOutput = [this] (torq::AudioBuffer<float>& b) { engine.copyRecentOutput (b); return engine.getOutputSampleRate(); };
        made = std::move (panel);
    }
    else if (id == Panels::phase)
    {
        auto panel = std::make_unique<Analysis::PhasePanel>();
        panel->readOutput = [this] (torq::AudioBuffer<float>& b) { engine.copyRecentOutput (b); return engine.getOutputSampleRate(); };
        made = std::move (panel);
    }
    else if (id == Panels::tonalBalance)
    {
        auto panel = std::make_unique<TonalBalance::Panel>();
        panel->readOutput = [this] (torq::AudioBuffer<float>& b) { engine.copyRecentOutput (b); return engine.getOutputSampleRate(); };
        made = std::move (panel);
    }
    else if (id == Panels::notes)
        made = std::make_unique<SessionNotes> (engine.session);
    else if (id == Panels::statistics)
    {
        auto panel = std::make_unique<Statistics::Panel>();
        panel->readSource = [this]() -> std::optional<Statistics::Panel::Source>
        {
            auto& doc = engine.document;

            // In a session: the selected clip, under the time selection or all it plays.
            if (multitrackMode)
            {
                const auto state = engine.session.getState();
                const auto where = state->findClip (multitrack.getSelectedClip());

                if (! where.has_value())
                    return std::nullopt;

                const auto& clip = state->tracks[(size_t) where->first].clips[(size_t) where->second];

                if (clip.audio == nullptr)
                    return std::nullopt;

                const auto range = SessionEdits::pitchRange (clip, multitrack.getTimeSelection());
                return Statistics::Panel::Source { clip.audio, range.getStart(), range.getEnd(), state->sampleRate };
            }

            if (! doc.hasAudio())
                return std::nullopt;

            const auto range = selectionOrAll();
            return Statistics::Panel::Source { doc.getSnapshot(), range.getStart(), range.getEnd(), doc.getSampleRate() };
        };
        panel->formatTime = [this] (torq::int64 frame)
        {
            return TransportBar::SelectionPanel::format (frame, multitrackMode ? engine.session.getSampleRate() : engine.document.getSampleRate());
        };
        made = std::move (panel);
    }
    else if (id == Panels::keyboard)
        made = std::make_unique<MidiIn::KeyboardPanel> (engine.getLiveMidi());
    else if (id == Panels::spatial)
    {
        auto panel = std::make_unique<SpatialMonitorView> (engine, [this]() -> torq::uint32
        {
            const auto state = engine.session.getState();
            const int idx = multitrack.getSelectedTrack();
            return torq::isPositiveAndBelow (idx, (int) state->tracks.size()) ? state->tracks[(size_t) idx].id : 0u;
        });
        panel->onExportAdmBwf = [this] { chooseExportAdmBwfFile(); };
        panel->onImportAdmBwf = [this] { chooseImportAdmBwfFile(); };
        panel->setReverseHorizontalOrbit (appProperties.getUserSettings()->getBoolValue ("reverseSpatialOrbit", false));
        made = std::move (panel);
    }
    else if (id == Panels::pianoRoll || id == Panels::score)
    {
        auto panel = std::make_unique<NoteEditor>();
        if (id == Panels::score)
            panel->setScoreOnlyMode (true);
        panel->readNoteIn = [this] { return std::pair<torq::uint32, int> { engine.getLiveMidi().getNotesIn(), engine.getLiveMidi().getLastNoteIn() }; };
        panel->readPlayhead = [this]() -> std::optional<torq::int64>
        {
            auto& p = engine.getPlayer();
            return multitrackMode && p.isPlaying() ? std::optional<torq::int64> (p.getHeardFrame()) : std::nullopt;
        };
        // Resolves which instrument track to show/edit when a linked PAT clip is selected in Multitrack.
        const auto resolvePatternTrack = [this] (const SessionState& state, const SessionPattern& pat) -> torq::uint32
        {
            if (auto it = madePanels.find (Panels::patternEditor); it != madePanels.end())
                if (auto* pe = dynamic_cast<PatternEditorView*> (it->second.get()))
                    if (const auto chId = pe->getSelectedChannelTrackId(); chId != 0)
                        if (const auto* tr = state.findTrack (chId); tr != nullptr && tr->takesNoteClips())
                            return chId;

            for (const auto& ch : pat.channels)
                if (! ch.notes.empty() || ! ch.lanes.empty())
                    if (const auto* tr = state.findTrack (ch.trackId); tr != nullptr && tr->takesNoteClips())
                        return ch.trackId;

            for (const auto& tr : state.tracks)
                if (tr.takesNoteClips())
                    return tr.id;

            return 0u;
        };

        panel->readClip = [this, resolvePatternTrack]() -> std::optional<NoteEditor::Shown>
        {
            if (! multitrackMode)
                return std::nullopt;

            const auto state = engine.session.getState();
            const auto where = state->findNoteClip (multitrack.getSelectedNoteClip());

            if (! where.has_value())
                return std::nullopt;

            const auto& track = state->tracks[(size_t) where->first];
            const auto& clip = track.noteClips[(size_t) where->second];

            // Linked PAT clip on a Pattern Track: show the active pattern channel's real notes,
            // with sibling channels in the same pattern as ghost notes!
            if (clip.isPattern())
            {
                const auto* pat = state->findPattern (clip.patternId);
                if (pat == nullptr)
                    return std::nullopt;

                const auto chTrackId = resolvePatternTrack (*state, *pat);
                const auto* chTrack = state->findTrack (chTrackId);
                if (chTrack == nullptr)
                    return std::nullopt;

                const auto map = state->tempoMap();
                const auto patLen = pat->lengthFrames (map);
                const auto* ch = pat->findChannel (chTrackId);

                NoteClip synthetic = clip;
                synthetic.position = clip.position;
                synthetic.offset = 0;
                synthetic.length = patLen;
                synthetic.loopLength = patLen;
                synthetic.notes = ch != nullptr ? ch->notes : std::vector<ClipNote> {};
                synthetic.lanes = ch != nullptr ? ch->lanes : std::vector<ControllerLane> {};
                synthetic.channel = ch != nullptr ? ch->channel : 1;

                NoteEditor::Shown shown;
                shown.clip = std::move (synthetic);
                shown.sampleRate = state->sampleRate;
                shown.beatSeconds = 60.0 / torq::jmax (1.0, map.tempoAt (clip.position));
                shown.trackName = pat->name + " : " + chTrack->name;
                shown.hasInstrument = engine.getTrackEffects().getInstrument (chTrackId) != nullptr;
                shown.drums = chTrack->drumGrid;
                shown.drumMap = chTrack->drumSounds();

                if (chTrack->drumMap.empty())
                    if (const auto* drums = dynamic_cast<BuiltInEffects::BasicDrumsProcessor*> (engine.getTrackEffects().getInstrument (chTrackId)))
                        shown.drumMap = drums->drumSounds();

                shown.beatsPerBar = map.beatsPerBarAt (clip.position);
                shown.key = state->musicalKey;

                for (const auto& other : pat->channels)
                    if (other.trackId != chTrackId && ! other.muted)
                        for (const auto& gn : other.notes)
                            shown.ghostNotes.push_back (gn);

                return shown;
            }

            NoteEditor::Shown shown;
            shown.clip = clip;
            shown.sampleRate = state->sampleRate;
            shown.beatSeconds = 60.0 / torq::jmax (1.0, state->tempoMap().tempoAt (clip.position));
            shown.trackName = track.name;
            shown.hasInstrument = engine.getTrackEffects().getInstrument (track.id) != nullptr;
            shown.drums = track.drumGrid;
            shown.drumMap = track.drumSounds();

            // A Basic Drums track with no map of its own lists the kit as it is: its user pads and the names given to its pads.
            if (track.drumMap.empty())
                if (const auto* drums = dynamic_cast<BuiltInEffects::BasicDrumsProcessor*> (engine.getTrackEffects().getInstrument (track.id)))
                    shown.drumMap = drums->drumSounds();

            shown.beatsPerBar = state->tempoMap().beatsPerBarAt (clip.position);

            if (const auto link = sequenceLinks.find (clip.id); link != sequenceLinks.end())
                shown.key = link->second.properties.key;

            // Ghost notes: notes from other unmuted instrument tracks overlapping this clip's span.
            const auto clipOrigin = clip.getOrigin();
            for (const auto& other : state->tracks)
            {
                if (other.id == track.id || ! other.isInstrument || other.mute)
                    continue;
                for (const auto& oc : other.noteClips)
                {
                    if (oc.muted || oc.getEnd() <= clip.position || oc.position >= clip.getEnd())
                        continue;
                    const auto shift = oc.getOrigin() - clipOrigin;
                    for (const auto& gn : oc.notes)
                    {
                        auto copy = gn;
                        copy.start += shift;
                        if (copy.start + copy.length > 0 && copy.start < clip.offset + clip.length)
                            shown.ghostNotes.push_back (copy);
                    }
                }
            }

            return shown;
        };
        // The drum grid and its map belong to the clip's track (or resolved pattern channel track).
        const auto changeTrack = [this, resolvePatternTrack] (const torq::String& description, std::function<void (SessionTrack&)> change)
        {
            auto next = *engine.session.getState();

            if (const auto where = next.findNoteClip (multitrack.getSelectedNoteClip()); where.has_value() && multitrackMode)
            {
                const auto& nc = next.tracks[(size_t) where->first].noteClips[(size_t) where->second];
                if (nc.isPattern())
                {
                    if (const auto* pat = next.findPattern (nc.patternId))
                    {
                        const auto chTrackId = resolvePatternTrack (next, *pat);
                        for (auto& t : next.tracks)
                            if (t.id == chTrackId)
                            {
                                change (t);
                                engine.session.apply (std::move (next), description);
                                return;
                            }
                    }
                    return;
                }

                change (next.tracks[(size_t) where->first]);
                engine.session.apply (std::move (next), description);
            }
        };
        panel->showDrums = [changeTrack] (bool drums)
        {
            changeTrack (drums ? "Drum Grid" : "Piano Roll", [drums] (SessionTrack& t) { t.drumGrid = drums; });
        };
        panel->applyDrumMap = [changeTrack] (const std::vector<DrumSound>& map, const torq::String& description)
        {
            changeTrack (description, [map] (SessionTrack& t) { t.drumMap = map; });
        };
        panel->apply = [this, resolvePatternTrack] (const NoteClip& clip, const torq::String& description)
        {
            auto next = *engine.session.getState();

            if (clip.isPattern())
            {
                if (const auto* pat = next.findPattern (clip.patternId))
                {
                    const auto chTrackId = resolvePatternTrack (next, *pat);
                    if (chTrackId != 0 && SessionEdits::setPatternChannelNotes (next, pat->id, chTrackId, clip.notes, clip.lanes))
                        engine.session.apply (std::move (next), description.isNotEmpty() ? description : "Edit Pattern Notes");
                }
                return;
            }

            if (SessionEdits::replaceNoteClip (next, clip.id, clip))
                engine.session.apply (std::move (next), description);
        };
        panel->audition = [this, resolvePatternTrack] (int pitch, float velocity)
        {
            auto& live = engine.getLiveMidi();

            if (velocity <= 0.0f)
            {
                live.addMessage (torq::MidiMessage::noteOff (1, pitch));
                auditionTrack = 0;
                return;
            }

            // The clip's own instrument (or resolved pattern channel instrument, or selected instrument track).
            const auto state = engine.session.getState();

            if (multitrackMode)
            {
                torq::uint32 targetTrack = 0;
                if (const auto where = state->findNoteClip (multitrack.getSelectedNoteClip()); where.has_value())
                {
                    const auto& nc = state->tracks[(size_t) where->first].noteClips[(size_t) where->second];
                    if (nc.isPattern())
                    {
                        if (const auto* pat = state->findPattern (nc.patternId))
                            targetTrack = resolvePatternTrack (*state, *pat);
                    }
                    else
                    {
                        targetTrack = state->tracks[(size_t) where->first].id;
                    }
                }
                else if (const auto* tr = state->findTrack (multitrack.getSelectedTrackId()); tr != nullptr && tr->isInstrument)
                {
                    targetTrack = tr->id;
                }

                if (targetTrack != 0)
                {
                    auditionTrack = targetTrack;
                    live.setTrack (auditionTrack);
                    live.addMessage (torq::MidiMessage::noteOn (1, pitch, velocity));
                }
            }
        };
        made = std::move (panel);
    }
    else if (id == Panels::pitch)
    {
        auto panel = std::make_unique<PitchEditor>();
        panel->readSource = [this]() -> std::optional<PitchEditor::Source>
        {
            auto& doc = engine.document;

            // In a session: the selected clip, under the time selection or all it plays.
            if (multitrackMode)
            {
                const auto state = engine.session.getState();
                const auto clipId = multitrack.getSelectedClip();
                const auto where = state->findClip (clipId);

                if (! where.has_value())
                    return std::nullopt;

                const auto& clip = state->tracks[(size_t) where->first].clips[(size_t) where->second];

                if (clip.audio == nullptr || clip.locked)
                    return std::nullopt;

                pitchClipId = clipId;
                const auto range = SessionEdits::pitchRange (clip, multitrack.getTimeSelection());
                return PitchEditor::Source { clip.audio, range.getStart(), range.getEnd(), state->sampleRate, clipPitchVersion (clipId) };
            }

            if (! doc.hasAudio())
                return std::nullopt;

            const auto range = selectionOrAll();
            return PitchEditor::Source { doc.getSnapshot(), range.getStart(), range.getEnd(), doc.getSampleRate(), doc.getVersion() };
        };
        panel->readVersion = [this] { return multitrackMode ? clipPitchVersion (pitchClipId) : engine.document.getVersion(); };
        panel->apply = [this] (const PitchEditor::Source& source, const PitchCorrection::Track& track, const std::vector<PitchCorrection::Note>& notes)
        {
            if (multitrackMode)
                moveClipNotesInBackground (source, track, notes);
            else
                moveNotesInBackground (source, track, notes);
        };
        made = std::move (panel);
    }
    else if (id == Panels::video)
    {
        auto panel = std::make_unique<Video::Panel>();
        panel->readVideo = [this] { return multitrackMode ? engine.session.getState()->video : engine.document.getVideo(); };
        panel->readPlayhead = [this]() -> std::optional<Video::Panel::Playhead>
        {
            if (multitrackMode)
            {
                const auto state = engine.session.getState();
                const auto rate = engine.session.getSampleRate();

                if (rate <= 0.0)
                    return std::nullopt;

                auto& player = engine.getPlayer();
                const auto playing = player.isPlaying() && player.getMode() == DocumentPlayerProcessor::Mode::session;
                const auto at = Video::sessionPicture ((double) (playing ? player.getHeardFrame() : multitrack.getCursor()) / rate, state->videoStart);
                return Video::Panel::Playhead { at.picture, playing && ! at.blank, at.blank };
            }

            const auto rate = engine.document.getSampleRate();

            if (rate <= 0.0)
                return std::nullopt;

            auto& player = engine.getPlayer();
            const auto playing = player.isPlaying() && player.getMode() == DocumentPlayerProcessor::Mode::document;
            const auto sound = (double) (playing ? player.getHeardFrame() : waveform.getCursor()) / rate;
            const auto picture = engine.document.getPictureMap().pictureAt (sound);
            return Video::Panel::Playhead { picture.value_or (0.0), playing, ! picture.has_value() };
        };
        made = std::move (panel);
    }

    return made.get();
}

void MainComponent::panelHidden (const torq::String& id)
{
    madePanels.erase (id);
}

torq::String MainComponent::getTitle (const torq::String& id)
{
    if (id == Panels::editor)          return multitrackMode ? "Multitrack" : "Editor";   // named for the side in use
    if (id == Panels::rack)            return multitrackMode ? "Master Bus Effects" : "Effects Rack";   // the session's mix goes through it
    if (id == Panels::selection)       return "Selection/View";
    if (id == Panels::mixer)           return "Mixer";
    if (id == Panels::clipProperties)  return "Clip Properties";
    if (id == Panels::inspector)       return "Track Inspector";
    if (id == Panels::sequenceLibrary) return "Sequence Library";
    if (id == Panels::sequencer)       return "Sequencer";
    if (id == Panels::ideaBoard)       return "Idea Board";
    if (id == Panels::patternEditor)   return "Pattern Editor";
    if (id == Panels::patternPicker)   return "Patterns";
    if (id == Panels::clipList)        return "Clip List";
    if (id == Panels::markers)         return "Markers";
    if (id == Panels::history)         return "Undo History";
    if (id == Panels::notes)           return "Session Notes";
    if (id == Panels::files)           return "Files";
    if (id == Panels::levels)          return "Levels";
    if (id == Panels::spectrum)        return "Frequency Analysis";
    if (id == Panels::phase)           return "Phase Meter";
    if (id == Panels::tonalBalance)    return "Tonal Balance";
    if (id == Panels::statistics)      return "Amplitude Statistics";
    if (id == Panels::video)           return "Video";
    if (id == Panels::pitch)           return "Pitch Editor";
    if (id == Panels::pianoRoll)       return "Piano Roll";
    if (id == Panels::score)           return "Score / Notation";
    if (id == Panels::spatial)         return "Spatial Renderer";
    if (id == Panels::keyboard)        return "Keyboard";
    return id;
}

bool MainComponent::isMovable (const torq::String& id)
{
    return id != Panels::editor;
}

void MainComponent::layoutChanged()
{
    workspaces->update (dock->getLayout());

    if (auto xml = workspaces->toXml())
        appProperties.getUserSettings()->setValue (workspacesKey, xml.get());

    commands.commandStatusChanged();
}

double MainComponent::defaultShare (const torq::String& id)
{
    return id == Panels::levels ? 0.12 : id == Panels::files ? 0.2 : id == Panels::video ? 0.45 : (id == Panels::score || id == Panels::spatial) ? 0.36 : 0.3;
}

std::pair<torq::String, Dock::Side> MainComponent::defaultPlace (const torq::String& id)
{
    if (id == Panels::mixer)       return { Panels::editor, Dock::Side::bottom };
    if (id == Panels::rack)        return { Panels::editor, Dock::Side::right };
    if (id == Panels::selection)   return { Panels::rack, Dock::Side::bottom };
    if (id == Panels::files)       return { Panels::editor, Dock::Side::left };
    if (id == Panels::sequenceLibrary) return { Panels::editor, Dock::Side::left };
    if (id == Panels::sequencer)   return { Panels::editor, Dock::Side::centre };
    if (id == Panels::ideaBoard)   return { Panels::editor, Dock::Side::bottom };
    if (id == Panels::patternEditor) return { Panels::editor, Dock::Side::bottom };
    if (id == Panels::patternPicker) return { Panels::editor, Dock::Side::left };
    if (id == Panels::levels)      return { {}, Dock::Side::bottom };
    if (id == Panels::video)       return { Panels::rack, Dock::Side::top };
    if (id == Panels::spectrum)    return { Panels::editor, Dock::Side::bottom };
    if (id == Panels::statistics)  return { Panels::editor, Dock::Side::bottom };
    if (id == Panels::pianoRoll)   return { Panels::editor, Dock::Side::bottom };
    if (id == Panels::score)       return { Panels::editor, Dock::Side::bottom };
    if (id == Panels::spatial)     return { Panels::editor, Dock::Side::bottom };
    if (id == Panels::keyboard)    return { Panels::editor, Dock::Side::bottom };
    if (id == Panels::phase)       return { dock->getLayout().isDocked (Panels::spectrum) ? Panels::spectrum : Panels::editor,
                                            dock->getLayout().isDocked (Panels::spectrum) ? Dock::Side::right : Dock::Side::bottom };
    if (id == Panels::tonalBalance) return { dock->getLayout().isDocked (Panels::spectrum) ? Panels::spectrum : Panels::editor,
                                             dock->getLayout().isDocked (Panels::spectrum) ? Dock::Side::right : Dock::Side::bottom };

    // Lists and the rest join the rack's tabs, or sit at the right without it.
    return { Panels::rack, Dock::Side::centre };
}

void MainComponent::windowCreated (torq::DocumentWindow& window)
{
    window.addKeyListener (commands.getKeyMappings());   // the keys work with a floating panel in front

    if (liveKeys != nullptr)
        window.addKeyListener (liveKeys.get());
}

void MainComponent::setTimeFormat (TimeFormat::Kind kind)
{
    TimeFormat::set (kind);
    appProperties.getUserSettings()->setValue (timeFormatKey, TimeFormat::key (kind));

    // Everything that shows a time draws it from the format when it paints: every window again.
    auto& desktop = torq::Desktop::getInstance();

    for (int i = 0; i < desktop.getNumComponents(); ++i)
        if (auto* c = desktop.getComponent (i))
            c->repaint();

    commands.commandStatusChanged();
}

void MainComponent::selectWorkspace (const torq::String& name)
{
    if (! workspaces->select (name))
        return;

    dock->setLayout (workspaces->current().now);
    applyLook();   // its accent, or the app's own

    layoutChanged();
    menuItemsChanged();
}

void MainComponent::resetWorkspace()
{
    workspaces->reset();
    dock->setLayout (workspaces->current().now);
    layoutChanged();
}

void MainComponent::askToSaveWorkspace()
{
    auto* box = new torq::AlertWindow ("Save Workspace", "Keep the panels as they are now under a name of your own. "
                                                         "One of yours with the same name is replaced.",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", workspaces->current().builtIn ? torq::String() : workspaces->current().name, "Name");
    box->addButton ("Save", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe = torq::Component::SafePointer<MainComponent> (this), box] (int result)
    {
        if (safe == nullptr || result != 1)
            return;

        const auto name = box->getTextEditorContents ("name").trim();

        if (! safe->workspaces->saveAs (name, safe->dock->getLayout()))
        {
            showError ("Save Workspace", name.isEmpty() ? "The workspace needs a name."
                                                              : "\"" + name + "\" is a built-in workspace; choose another name.");
            return;
        }

        safe->layoutChanged();
        safe->menuItemsChanged();
    }), true);
}

void MainComponent::askToDeleteWorkspace()
{
    const auto name = workspaces->current().name;

    if (workspaces->current().builtIn)
        return;

    auto* box = new torq::AlertWindow ("Delete Workspace", "Delete the workspace \"" + name + "\"?", torq::MessageBoxIconType::QuestionIcon, this);
    box->addButton ("Delete", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe = torq::Component::SafePointer<MainComponent> (this), name] (int result)
    {
        if (safe == nullptr || result != 1 || ! safe->workspaces->remove (name))
            return;

        safe->dock->setLayout (safe->workspaces->current().now);
        safe->layoutChanged();
        safe->menuItemsChanged();
    }), true);
}
