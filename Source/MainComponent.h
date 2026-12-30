#pragma once

#include "AudioEdits.h"
#include "AudioEngine.h"
#include "SamplerTrack.h"
#include "AiAssistant.h"
#include "AiCatalogue.h"
#include "AuditionPreview.h"
#include "WindowPlaces.h"
#include "FileChecks.h"
#include "LoadingScreen.h"
#include "ClickRepair.h"
#include "LevelMeter.h"
#include "TransportBar.h"
#include "LoadReadout.h"
#include "TapTempo.h"
#include "TimeEntry.h"
#include "RecentFiles.h"
#include "Loudness.h"
#include "ControlSurface.h"
#include "TempoFollow.h"
#include "ClipEffectsPanel.h"
#include "SoundDesign.h"
#include "MultitrackView.h"
#include "NoiseReduction.h"
#include "ParametricEq.h"
#include "Dynamics.h"
#include "Multiband.h"
#include "DynamicEq.h"
#include "Exciter.h"
#include "Maximizer.h"
#include "TransientShaper.h"
#include "MatchEq.h"
#include "TonalBalance.h"
#include "Statistics.h"
#include "TimeFormat.h"
#include "Dither.h"
#include "DialogueIsolation.h"
#include "AdaptiveDenoise.h"
#include "Plosive.h"
#include "Breath.h"
#include "Spill.h"
#include "WowFlutter.h"
#include "SpectralRecovery.h"
#include "Rebalance.h"
#include "Ambience.h"
#include "DialogueContour.h"
#include "Azimuth.h"
#include "CodecPreview.h"
#include "Modulation.h"
#include "Reverb.h"
#include "Convolver.h"
#include "EffectPresets.h"
#include "EffectDialog.h"
#include "EffectPreview.h"
#include "RackView.h"
#include "SessionOverview.h"
#include "FileOverview.h"
#include "SessionRecording.h"
#include "WaveformView.h"
#include "Dock.h"
#include "Batch.h"
#include "EditorBar.h"
#include "TrackTools.h"
#include "PitchEditor.h"
#include "NoteEditor.h"
#include "Delivery.h"
#include "SoundLibraryView.h"
#include "SequenceLibraryView.h"
#include "SequencerView.h"
#include "IdeaBoardView.h"
#include "SettingsPanel.h"

namespace Resume { class Keeper; struct Loaded; struct Waiting; }

namespace Guide { class Window; }

namespace FlpImport { struct Options; struct Report; }
namespace DawProjectImport { struct Report; }

class ClipProperties;
class MainComponent final : public torq::Component,
                            public torq::ApplicationCommandTarget,
                            public torq::MenuBarModel,
                            public torq::FileDragAndDropTarget,
                            private torq::ChangeListener,
                            private torq::Timer,
                            private Dock::Host
{
public:
    MainComponent();
    ~MainComponent() override;

    /** Asks about unsaved changes to the file, then calls proceed unless the user cancels. */
    void confirmDiscardChanges (std::function<void()> proceed);

    /** Asks about unsaved changes to the file and then the session, then calls proceed. */
    void confirmQuit (std::function<void()> proceed);

    /** A file Finder, the Dock or the command line asked to open: a session in the multitrack, any
        other file in the editor, each after asking about unsaved changes. */
    void openDocument (const torq::File&);

    /** Opens several files at once, each beside the others (the last shows); a session among them
        is opened instead of the audio files. A sequence opens in the Sequencer and a kit goes into
        the session at the cursor. */
    void openDocuments (const torq::Array<torq::File>&);

   #if TORQ_IOS
    /** Automated live UI and subsystem QA harness for iPadOS Simulator screenshot verification. */
    void runIosQaSuite (const torq::File& outDir);
    /** Automated real-world .tqsession verification harness on iPadOS Simulator. */
    void runIosSessionQa (const torq::File& outDir);
   #endif

    std::function<void (const torq::String& title)> onTitleChanged;

    /** Shows the loading screen centred on where the main window will be; whenReady shows that
        window, once loading is done or Continue is pressed. */
    void showLoadingScreen (torq::Rectangle<int> windowBounds, std::function<void()> whenReady);

    /** Puts a window where it was left last time (under this name) and remembers where it goes. */
    void rememberPlace (torq::ResizableWindow& window, const torq::String& name)   { places->watch (window, name); }

    void paint (torq::Graphics&) override;
    void resized() override;

    // ApplicationCommandTarget
    ApplicationCommandTarget* getNextCommandTarget() override  { return nullptr; }
    void getAllCommands (torq::Array<torq::CommandID>&) override;
    void getCommandInfo (torq::CommandID, torq::ApplicationCommandInfo&) override;
    void describeCommand (torq::CommandID, torq::ApplicationCommandInfo&);
    bool perform (const InvocationInfo&) override;

    // MenuBarModel
    torq::StringArray getMenuBarNames() override;
    torq::PopupMenu getMenuForIndex (int index, const torq::String& name) override;
    void menuItemSelected (int menuItemId, int) override;

    // FileDragAndDropTarget
    bool isInterestedInFileDrag (const torq::StringArray& files) override;
    void filesDropped (const torq::StringArray& files, int x, int y) override;

private:
    class PluginEditorWindow;
    class EditorPanel;
    class SettingsWindow;
    class AskWindow;
    class CatalogueWindow;
    class EqWindow;
    class PluginListWindow;
    class RackRenderJob;
    class InstrumentRenderJob;
    struct BenchListener;
    class BackgroundJob;

    void changeListenerCallback (torq::ChangeBroadcaster*) override;
    void timerCallback() override;
    void updateInputs();
    bool isRecording();

    // File
    void openFile (const torq::File&);
    void chooseFile();
    torq::String openWildcard();
    void save();
    void saveAs (std::function<void (bool saved)> done = {});
    void saveSelectionAs();

    /** New Sampler Track from Selection: the selection (the whole file with none) as the sound of
        a new Torqwave Sampler track. A saved file as it stands is sampled where it is; anything
        else is written into the Samples folder first. */
    void samplerFromSelection();

    /** A new instrument track with Torqwave Sampler playing the sound (sliced: cut at its markers or
        hits, with a note clip at `position` playing the slices and the clip it came from muted),
        and its window opened. One undo step. */
    void addSamplerTrack (const SamplerTrack::Sound&, bool slices, torq::int64 position, torq::uint32 fromClip);
    void chooseFileRegionsFolder (bool betweenMarkers);
    void saveFileRegions (const torq::File& folder, bool betweenMarkers);   // through the rack when an effect is on in it

    /** Asks for a file to save audio to and its sample format, then calls chosen with them, or with
        no file when the person cancels or picks a type that can't be written. */
    void askForAudioTarget (const torq::String& title, const torq::File& suggested, std::function<void (const torq::File&, int)> chosen);

    /** The same with, when offerRack, a switch (on to start) to write the file through the effects
        rack as it plays; chosen's last argument is that switch. */
    void askForAudioTarget (const torq::String& title, const torq::File& suggested,
                            std::function<void (const torq::File&, int, bool throughRack)> chosen, bool offerRack);
    void writeFile (const torq::File&, int bitDepth, std::function<void (bool saved)> done);

    /** Writes the whole file through the effects rack, as it plays, leaving the open audio and the
        rack as they are; done gets false when the render is cancelled or fails. */
    void writeFileThroughRack (const torq::File&, int bitDepth, std::function<void (bool saved)> done);
    void noteWhatFileKeeps (const torq::File&);

    /** The audio to write out: the open audio, or, with throughRack and an effect on in the rack,
        the whole of it rendered through the rack as it plays (on a background thread, with a
        progress window); then gets null when that render is cancelled or fails. */
    void withSourceForWriting (bool throughRack, std::function<void (AudioDocument::Snapshot)> then);
    void saveFileRegionsFrom (AudioDocument::Snapshot, const torq::File& folder, bool betweenMarkers);

    /** After the document changed: undone back across a step that applied the rack, that rack comes
        back; redone forward across one, the rack is emptied again, as the apply did. */
    void followRackThroughUndo();
    void restoreRack (const torq::XmlElement&);
    int docStepSeen = 0, docResetSeen = 0;

    /** Whether the rack holds an effect that is on, so what plays goes through it. */
    bool isRackHeard() const;

    /** Adds the "Through the effects rack, as it plays" switch (on to start) to a dialog when the
        rack is heard; null otherwise. The dialog's callback keeps the pointer. */
    std::shared_ptr<torq::ToggleButton> rackSwitchFor (torq::AlertWindow&);

    // Edit
    torq::Range<torq::int64> selectionOrAll() const;
    void applyEdit (AudioDocument::Snapshot next, const torq::String& description, torq::Range<torq::int64> newSelection);
    void applyEdit (AudioDocument::Snapshot next, const torq::String& description, torq::Range<torq::int64> newSelection,
                    Markers);
    void cut();
    void copy();
    enum class PasteMode { insert, mix, fill };
    void paste (PasteMode);
    void pasteClip (const AudioClip&, PasteMode);
    void chooseSampleRate();
    /** File > Settings...: every setting of the app in one window, opened on a section by name
        (the one last shown when empty). The model lists each setting with how to read and set it. */
    void showSettings (const torq::String& section = {});
    void showAskTorqwave (bool onSequence = false);   // onSequence: on the Sequencer's sequence, until opened without it
    void showPluginCatalogue();
    std::optional<Ai::Workspace::Start> startAiPlan();
    std::vector<Ai::Workspace::UiEntry> buildAiUiCatalog();
    torq::String applyAiPlan (Ai::Workspace&, const torq::String& request);
    Settings::Model makeSettingsModel();
    void askToNewFile();   // File > New File...: a file of silence at a chosen rate, channels, bit depth and length
    void newFile (double sampleRate, int channels, int bitDepth, double seconds);
    void newFileFromClipboard (int bitDepth);   // a new file holding the clipboard: its length, rate and channels
    void convertSampleRate (double newRate);
    void deleteSelection();
    void cropToSelection();

    // Spectrogram
    void setDisplay (WaveformView::Display);
    void applySpectral (float gainDb);
    void healSpectral();   // the drawn shape, or the box, healed from the sound around it

    // Markers
    void addMarker();
    void goToMarker (bool forwards);
    void selectBetweenMarkers();
    void selectRegionAtCursor();
    void loopRegion();
    void selectAdjacentRegion (bool forwards);

    /** The open file's markers, or the session's while it shows. */
    Markers markersShown() const;
    void showMarkersAtIntervals();
    void regionsFromMarkers();
    void showRenameMarkers();
    void showGoToTime();

    // Effects
    void showInsertSilence();
    void insertSilence (torq::int64 frames);
    void trimSilence (float thresholdDb);
    void selectAudibleSpan();
    void findNextClipping();
    /** Asks for a silence level and shortest time (kept for next time), then calls found with the time in frames.
        With `rendered`, the dialog previews its request for the level (dB) and time (frames). */
    void askForSilence (const torq::String& title, std::function<void (torq::int64)> found,
                        std::function<std::optional<EffectPreview::Request> (float, torq::int64)> rendered = nullptr);
    void addMarkersAtSilences (torq::int64 minFrames);
    void shortenPauses (torq::int64 keepFrames);
    void noiseGate (torq::int64 minFrames);
    void repairSelection();
    void showFadeEdges (bool eachRegion);
    void showGainRamp();
    void showTremolo();
    void showEcho();
    void showEqBand();
    void showRemoveHum();
    void showDeclip();
    void showGenerateTone();
    void showGenerateNoise();
    void showGenerateTones();
    void showGenerateInstrument();

    /** The note clip dialog: notes for a track's instrument as a new clip at the cursor (clipId 0),
        or this clip's notes changed. */
    void showNoteClipDialog (torq::uint32 trackId, torq::uint32 clipId);
    void openPatternInEditor (torq::uint32 patternId);
    void placePatternAtCursor (torq::uint32 patternId);
    void savePatternToSequenceLibrary (torq::uint32 patternId, const torq::StringArray& folderPath = {});
    void quickRenderPatternClip (torq::uint32 clipId);
    void quickRenderPattern (torq::uint32 patternId);
    void exportSessionMidi();
    void exportPatternMidi (torq::uint32 patternId);
    void savePatternChannelToSequenceLibrary (torq::uint32 patternId, torq::uint32 trackId);
    void promptSaveToPatternLibrary (const torq::String& dialogTitle,
                                     const torq::String& defaultBaseName,
                                     const torq::StringArray& defaultFolderPath,
                                     bool explicitFolder,
                                     const torq::File& linkedFile,
                                     const char* extension,
                                     std::function<torq::String (const torq::String& finalName,
                                                                 const torq::StringArray& chosenPath,
                                                                 const torq::File& targetFile)> writeFn,
                                     std::function<void (const torq::File& savedFile)> onSavedLink);
    void importSequenceAsPattern (const torq::File& file, int placeOnPatternTrack = -1, torq::int64 placeFrame = -1, bool openEditor = false);
    void importProjectPattern (const torq::File& sessionFile, int patternIndex, int placeOnPatternTrack = -1, torq::int64 placeFrame = -1, bool openEditor = false);
    void saveProjectPatternToLibrary (const torq::File& sessionFile, int patternIndex);
    struct PatternChannelTarget
    {
        torq::uint32 patternId = 0;
        torq::uint32 trackId = 0;
        torq::String label;
    };
    PatternChannelTarget activePatternChannelTarget() const;
    void updateLibraryLinksForRename (const torq::File& oldFile, const torq::File& newFile);
    void clearLibraryLinksForDeleted (const torq::File& deletedFile);
    void ensureSequencePreview();
    torq::Array<torq::File> collectOtherProjectFiles() const;
    void loadSequenceIntoPatternChannel (const torq::File& file, torq::uint32 patternId, torq::uint32 trackId);
    void importMidiFilesAsPattern (const torq::StringArray& files, int patternTrackIndex, torq::int64 frame);
    void addInstrumentTrackWithDescription (const torq::PluginDescription&);
    void exportLossy();
    void askLossySettings (const torq::File&, torq::Range<torq::int64> selection);
    void exportWithFfmpeg();
    void batchProcess();
    void askForBatchSettings (const torq::Array<torq::File>&);
    void runBatch (const torq::Array<torq::File>&, const Batch::Settings&);
    /** Shows the Sound Library window (making it the first time), or brings it to the front. */
    void showSoundLibrary();
    void toggleSoundLibrary();   // Window > Sound Library (F5): shown, or hidden when it is showing
    std::unique_ptr<SoundLibraryWindow> soundLibrary;

    /** The formats the Sound Library lists (names as SoundLibrary::formatChoices() gives them; WAV
        alone to start with) and the folders it leaves out, kept as settings; the window follows a
        change at once. */
    torq::StringArray getLibraryShownFormats();
    void setLibraryShownFormats (const torq::StringArray&);
    torq::Array<torq::File> getLibraryFoldersLeftOut();
    void setLibraryFoldersLeftOut (const torq::Array<torq::File>&);

    void showBatchReport (const std::vector<Batch::Outcome>&, const torq::File& deliveryReport = {});

    // Recorded command sequences
    Sequences::Result runStep (const Sequences::Step&);   // a command's edit, through the step that plays it back

    /** A step that takes a while (Stretch, Shift Pitch) on the selection or the whole file, in
        the background with a progress window, applied as one undo step unless the file changed
        meanwhile; a selection is kept over the processed range. */
    void runStepInBackground (const Sequences::Step&, const torq::String& busy);
    void askToStretch();
    void askToShiftPitch();
    void askToExtremeStretch();
    void askToReduceReverb();
    void askForCentreChannel();
    void askForPhaseCorrection();
    void askForPitchCorrection();
    void moveNotesInBackground (const PitchEditor::Source&, const PitchCorrection::Track&, const std::vector<PitchCorrection::Note>&);

    /** The Pitch Editor on a session clip: the notes moved in the part of its audio it plays, saved
       as a file of its own and played by the clip from then on (as Shift Clip Pitch does), as one
       step to undo. */
    void moveClipNotesInBackground (const PitchEditor::Source&, const PitchCorrection::Track&, const std::vector<PitchCorrection::Note>&);

    /** Something that changes when the clip's audio, offset or length do (0 when it's gone). */
    torq::uint32 clipPitchVersion (torq::uint32 clipId) const;
    torq::uint32 pitchClipId = 0;   // the clip the Pitch Editor last analysed
    void askToLevelSpeech();
    void askForVideoStart();
    void detachVideo();
    void saveMixIntoVideo();
    static torq::StringArray stretchMethods();   // the Method menu of Stretch and Shift Pitch
    double stretchPercent = 100.0, pitchSemitones = 0.0, stretchMethod = 0.0;   // as last asked (method: 0 Signalsmith, 1 Torqwave)
    double extremeFactor = 8.0, extremeWindow = 0.25;                            // Extreme Stretch as last asked
    void recordStep (const Sequences::Step&);              // after the edit is applied
    void noticeUnrecordedEdits();
    void toggleSequenceRecording();
    void choosePlaySequence();
    void playSequence (const Sequences::Sequence&);
    Sequences::Recorder sequenceRecorder;

    // Surround files
    void saveChannels();
    void newFileFromChannels();
    void attachVideo();
    void saveIntoVideo();
    void showVideoPanel();
    void chooseProject();
    void openProject (const torq::File&);
    void restoreProject (const torq::File&);
    void saveProject (bool chooseFile);
    void writeProject (const torq::File&);

    /** Continue where you left off (see Resume): what was open is noted in leftOffFolder() while
        the app runs and when it quits, and brought back at start when Settings > Start asks for
        it, or by the command. */
    torq::File leftOffFolder();
    bool canContinueWhereLeftOff() const;
    void continueWhereLeftOff();              // the command: asks about changes, then brings it back
    void beginContinuing (bool atStart);      // reads the note and its files off the message thread
    void finishContinuing();                  // opens what was read, once the device and plug-in list are ready
    void keepLeftOff (bool now);              // notes what is open: every so often, or now (at quit)
    void showStartNotice();
    torq::String projectSuffix() const;
    void combineLoaded (const torq::Array<torq::File>&, const std::vector<AudioFileIO::Loaded>&);
    int sequencePosition = 0, sequenceResetCount = 0;      // where the document was after the last recorded step
    void showFileInfo();
    void insertGenerated (const torq::AudioBuffer<float>&, const torq::String& name);

    /** A preview of generated audio as Generate would put it in (at the cursor, or the start of
        the selection): make runs on the preview's thread; the first EffectPreview::longestSeconds play. */
    std::optional<EffectPreview::Request> generatedPreview (const torq::String& kind, const EffectPresets::Values&,
                                                            std::function<torq::AudioBuffer<float>()> make);
    int toneWave = 0;                // the generators' last settings
    double toneHz = 1000.0, toneEndHz = 1000.0, toneLevelDb = -12.0, toneSeconds = 1.0, toneFadeMs = 5.0;
    torq::String instrumentNotes = "C4";   // Generate from Instrument's last settings
    int instrumentPlay = 0;
    double instrumentVelocity = 100.0, instrumentHold = 1.0, instrumentSeconds = 2.0;

    /** The instrument on the bench: the one Generate from Instrument plays, kept with its settings
        from one use to the next, with its own window opened from the dialog. Loaded when first
        wanted (asynchronously, as AUv3 needs), and replaced when another instrument's window is
        asked for. What is rendered is a fresh instance given its state, so its window stays. */
    torq::PluginDescription benchDescription;
    std::unique_ptr<torq::AudioPluginInstance> benchInstrument;
    std::unique_ptr<BenchListener> benchListener;
    bool benchLoading = false;
    std::function<void()> benchChanged;   // what a change in the bench's window does: nudges the open dialog's preview
    void loadBench (const torq::PluginDescription&, std::function<void (const torq::String& error)> done);
    torq::MemoryBlock benchStateFor (const torq::PluginDescription&) const;   // the bench's state when it holds this instrument, else empty
    int noiseColour = 0;
    double noiseLevelDb = -20.0, noiseSeconds = 1.0, noiseFadeMs = 5.0;
    double declipThreshold = 0.99;   // Repair Clipping's last settings
    bool declipKeepPeak = true;
    int lossyMp3Choice = 1, lossyAacChoice = 1, ffmpegTargetChoice = 0;   // Export as MP3 or AAC's last settings
    bool humIs60 = false;   // Remove Hum's last settings
    int humHarmonics = 8;
    double humQ = 30.0;
    void toggleParametricEq();
    void showCompressor();
    void showLimiter();
    Dynamics::Compressor compressorSettings;
    Multiband::Compressor multibandSettings;
    Multiband::DeEsser deEsserSettings;
    Multiband::Width multibandWidthSettings;
    void showMultibandWidth();
    Exciter::Settings exciterSettings;
    void showExciter();
    Maximizer::Settings maximizerSettings;
    void showMaximizer();
    TransientShaper::Settings transientShaperSettings;
    void showTransientShaper();
    std::optional<MatchEq::Profile> matchReference;
    int matchReferenceCaptures = 0;   // counts captures, so a preview knows its reference
    MatchEq::Settings matchSettings;
    Dither::Settings ditherSettings;
    void showDither();
    DialogueIsolation::Settings dialogueSettings;
    AdaptiveDenoise::Settings adaptiveSettings;
    Plosive::Settings plosiveSettings;
    Breath::Settings breathSettings;
    Spill::Settings spillSettings;
    WowFlutter::Settings wowSettings;
    SpectralRecovery::Settings recoverySettings;
    Rebalance::Settings rebalanceSettings;
    std::optional<Ambience::Print> ambiencePrint;
    int ambienceCaptures = 0;
    Ambience::Settings ambienceSettings;
    DialogueContour::Settings contourSettings;
    Azimuth::Settings azimuthSettings;
    LossyFiles::Settings codecPreviewSettings;
    void showCodecPreview();
    void applyCodecPreview (LossyFiles::Settings);
    void showAzimuth();
    void correctAzimuth (Azimuth::Settings);
    void showDialogueContour();
    void reshapeContour (DialogueContour::Settings);
    void captureAmbience();
    void showAmbienceMatch();
    void showRebalance();
    void rebalance (Rebalance::Settings);
    void showSpectralRecovery();
    void recoverSpectrum (SpectralRecovery::Settings);
    void showWowFlutter();
    void correctWowFlutter (WowFlutter::Settings);
    void showSpill();
    void reduceSpill (Spill::Settings);
    void showBreathControl();
    void showMouthDeClick (bool crackle);
    void showDePlosive();
    void showAdaptiveDenoise();
    void reduceNoiseAdaptively (AdaptiveDenoise::Settings);
    void showDialogueIsolation();
    void isolateDialogue (DialogueIsolation::Settings);
    void captureMatchReference();
    void captureMatchReferenceFromFile();
    void showMatchEq();
    void applyMatchEq (MatchEq::Settings);
    DynamicEq::Settings dynamicEqSettings = DynamicEq::defaultSettings();
    void showMultiband();
    void showDynamicEq();
    void showDeEsser();
    Dynamics::Limiter limiterSettings;
    void showSweptDelay (bool flanger);
    void showPhaser();
    Modulation::Delay chorusSettings = Modulation::chorusDefaults(), flangerSettings = Modulation::flangerDefaults();
    Modulation::Phaser phaserSettings;
    void showReverb();
    RoomReverb::Settings reverbSettings;
    void showConvolutionReverb();
    void showConvolutionDialog (std::shared_ptr<const Convolver::Impulse>);
    torq::File lastImpulseFile;
    double convolutionMix = 30.0;
    void showGraphicEq (int numBands);
    void showAbout();
    std::vector<double> graphicEq10Gains = std::vector<double> (10, 0.0), graphicEq31Gains = std::vector<double> (31, 0.0);

    void applyParametricEq (const std::vector<Equalizer::Band>&, bool linearPhase);
    void previewParametricEq (const ParametricEq*);   // nullptr: stop
    ParametricEq::Settings eqSettings = ParametricEq::defaultSettings();
    bool eqLinearPhase = false;
    int eqBandType = 0;
    double eqBandHz = 1000.0, eqBandGainDb = 6.0, eqBandQ = 1.0;
    int echoDelayMs = 250, echoFeedbackPercent = 40;
    double tremoloRateHz = 5.0;
    int tremoloDepthPercent = 50;
    void showPanRamp();
    void showStereoWidth();
    int stereoWidthPercent = 50;
    int newFileRate = 0, newFileChannels = 2, newFileDepth = 24;   // New File's last choices (rate 0: the interface's)
    double newFileSeconds = 10.0;
    float rampFromDb = 0.0f, rampToDb = -6.0f;
    void showCropMargins();
    void showMoveMarkers();
    double cropMarginSeconds = 0.5;
    double edgeFadeMs = 10.0;
    void addMarkersAtClipping();
    void addRegionsOverSounds (torq::int64 minFrames);
    void selectNextSound();
    void selectPreviousSound();
    void addMarkersAt (const std::vector<torq::int64>& frames, const torq::String& title, const torq::String& noneFound);
    static constexpr double gateFadeSeconds = 0.01;
    void fitRegionsToSound();
    void findNextSilence (torq::int64 minFrames);

    /** What Find Next Clipping counts: samples within about 0.01 dB of full scale, three in a row. */
    static constexpr float clipLevel = 0.999f;
    static constexpr int clipRun = 3;
    void applyFade (bool out);
    void showCrossfadeLoop();
    void showRepeatSelection();
    static constexpr int maxRepeats = 100;
    void showBalance();
    void showSetSelection();
    void convertChannels (int numChannels);
    /** One level in the effect dialog, from min to max dB, with the presets under presetKey (empty: none)
        and, with `rendered`, a preview of its request for the level. */
    void askForDecibels (const torq::String& title, const torq::String& label, float initial, double min, double max,
                         const torq::String& presetKey, std::function<void (float)> onOk,
                         std::function<std::optional<EffectPreview::Request> (float)> rendered = nullptr);
    void applyGain();
    void applyNormalize();
    void applySimpleEffect (const torq::String& name,
                            AudioDocument::Snapshot (*effect) (const AudioSnapshot&, torq::int64, torq::int64),
                            bool needsSelection);
    void applyRackToSelection();

    // Loudness
    void measureLoudness (std::function<void (const Loudness::Result&, torq::Range<torq::int64>)> done);
    void showLoudness();
    void askForLoudnessTarget();

    /** Meet Delivery Spec: the selection or file brought to a chosen spec (Delivery::deliver) as
        one step to undo, then its report, which can be saved as a text file. */
    void askForDeliverySpec();
    void meetDeliverySpec (const Delivery::Spec&);
    void showDeliveryReport (const torq::String& report, const torq::File& suggested = {});
    void matchLoudness (double target, double ceiling, bool limitToTarget);

    // Noise reduction
    void captureNoisePrint();
    void askForNoiseReduction();
    void reduceNoise (NoiseReduction::Settings);
    void askForClickRepair();
    void repairClicks (ClickRepair::Settings);

    // Multitrack
    void setMultitrack (bool);
    void confirmDiscardSession (std::function<void()> proceed);
    void newSession();
    void chooseSession();
    /** Opens a session file. With `as`, the session takes that file as its own (none for an
        unsaved one) and starts with changes to save: a recovered copy. A session from before
        master tracks gets one with the rack's effects (or those of `rack`, a project's), which
        played on its whole mix until then. */
    void openSession (const torq::File&, std::optional<torq::File> as = std::nullopt, const torq::XmlElement* rack = nullptr);
    void chooseFlpProject();
    void importFlpProject (const torq::File& file);
    void importFlpProjectWithOptions (const torq::File& file, const FlpImport::Options& opts);
    void showFlpImportReport (FlpImport::Report report, const torq::File& sourceFile, const torq::String& statusBanner = {});
    void chooseDawProject();
    void importDawProject (const torq::File& file);
    void showDawProjectImportReport (DawProjectImport::Report report, const torq::File& sourceFile, const torq::String& statusBanner = {});
    void exportDawProject();

    /** Writes a recovery copy of the session when it has changes made since the last copy, at
        most every SessionRecovery::intervalSeconds; removes it as soon as there is nothing
        unsaved (the session was saved, or undone back to where it was). */
    void keepRecoveryCopy();

    /** At startup, offers the copy left by a session that wasn't closed normally. */
    void offerRecoveredSession();

    // Launch: a small loading screen stands where the window will be until the plug-in list is
    // read, the audio device is open and the last file is back (or Continue is pressed).
    std::unique_ptr<LoadingScreen> loading;
    std::function<void()> whenReady;
    bool booting() const                          { return loading != nullptr && ! loading->hasFinished(); }
    void readPluginList();
    void startOpeningDevice();
    void finishOpeningDevice (const torq::XmlElement* savedDevice);
    void bootFinished();
    torq::File recoveryFolder();
    void saveSession (std::function<void (bool saved)> done = {});
    void saveSessionAs (std::function<void (bool saved)> done = {});
    void saveSessionCopyWithAudio();
    void chooseFilesForSession();
    /** Adds the files as clips at the frame, the first on the track (or a new one) and the rest on
        new tracks, as one undo step; returns where the first one ends, or -1 when none could be read. */
    torq::int64 addFilesToSession (const torq::StringArray& files, int track, torq::int64 frame);
    /** Adds an open file (a row of the Files panel) as a clip at the frame, on the track or a new one. */
    void addOpenFileToSession (int index, int track, torq::int64 frame);

    // Working to picture
    void askForSessionTimecode();
    void findCuts();
    void markHit();
    void showFitTempoToHits();

    /** Adds the files as Picture::spotFiles does, each sound's sync point on the marker, as one undo step. */
    void spotFilesOnMarker (const torq::StringArray& files, int track, torq::int64 marker);
    void chooseMixDownFile();
    void askForMixDownFormat (const torq::File&);
    void mixDown (const torq::File&, int bitDepth, torq::Range<torq::int64>, std::optional<Delivery::Spec> spec = std::nullopt);
    void chooseExportAdmBwfFile (bool ituBs2076Profile = false);
    void chooseImportAdmBwfFile();
    void bounceTrack();
    void freezeOrUnfreezeTrack();

    /** Bounce Track and Freeze Track on a track by its id: over range (empty for the whole
        track) for a bounce. then runs once the job is over and gone, the render in the session
        or its error shown; not if it is cancelled. */
    void bounceTrackById (torq::uint32 trackId, torq::Range<torq::int64> range, std::function<void()> then = nullptr);
    void freezeTrackById (torq::uint32 trackId, std::function<void()> then = nullptr);

    /** Ask Torq's plan's chain changes for a track (Ai::SessionTools::getChainChanges), made on
        the live chain; done runs when its effects are loaded and it is all set. */
    void applyAiChain (const Ai::SessionTools::ChainChange&, std::function<void()> done);

    /** Runs the next of aiRenders, the plan's freezes and bounces, one after another. */
    void runNextAiRender();

    void duplicateTrack();
    void chooseTrackTemplateToSave();
    void chooseTrackTemplateToAdd();
    void reverseSelectedClip();
    void flattenComp (torq::uint32 clipId);

    // Sound design in the session.
    void editClipInPlace (torq::uint32 clipId);   // opens it in the editor, linked to it
    void saveClipEdit (std::function<void (bool saved)> done);   // the linked file in the editor, back into its clip
    void backToClip();                              // from a linked file to its clip in the session
    void showClipEffects (torq::uint32 clipId);
    void showCrossfadeEditor (std::vector<SessionEdits::Crossfade>);   // a window of its own, replacing one open
    void combineClips (const std::vector<torq::uint32>& clipIds);
    void askToAddToLibrary (torq::uint32 clipId);

    /** Add to Sequence Library...: asks for the sequence's name, folder, key and tags, then saves
        the note clip with its track's instrument and effects. */
    void askToAddToSequenceLibrary (torq::uint32 noteClipId);

    /** Puts a sequence in the session at the frame: on the track when onTrack and it is an
        instrument track, else on a new track from its voice, whose plug-ins then load. */
    void editInSequencer (const torq::File&);   // shows the Sequencer with it open
    void sendIdeaBoardToSession (const IdeaBoard&);
    void sendIdeaBoardSceneAsPattern (const IdeaBoard&, int sceneIndex);
    void addSequenceToSession (const torq::File&, int track, torq::int64 frame, bool onTrack);

    /** New Sequence (the Sequence Library's New...): asks for a name, folder, instrument and length,
        then makes an instrument track with an empty note clip that long at the cursor's bar and
        opens it in the Piano Roll. Add to Sequence Library on that clip saves it back to its file. */
    void askForNewSequence (const torq::String& folder);

    /** The library file a note clip was made for or last saved to, with what the dialog was given,
        so saving it again updates that file. Kept while the app is open. */
    struct SequenceLink
    {
        torq::File file;
        torq::String name, folder;
        SequenceLibrary::Properties properties;   // style, key, description and the rest, as given
    };
    std::map<torq::uint32, SequenceLink> sequenceLinks;
    std::map<torq::uint32, torq::File> patternLibraryLinks;
    std::map<std::pair<torq::uint32, torq::uint32>, torq::File> patternChannelLibraryLinks;
    torq::File libraryIndexFile() const;
    bool isEditingClip() const;                     // the file in the editor is linked to a clip

    /** True when no clip waits to be stretched to the tempo or for its effects' render; otherwise
        says so, and calls `again` once they are done. */
    bool rendersReady (std::function<void()> again);
    void askToStretchSelectedClip();
    void askToShiftSelectedClip();
    void processSelectedClip (const torq::String& action, const torq::String& suffix,
                              std::function<AudioDocument::Snapshot (const SessionClip&, const std::function<bool (float)>&)> process,
                              bool keepEnd = false);
    void chooseStemsFolder (bool folders);
    void exportStems (const torq::File& folder, torq::Range<torq::int64>, bool folders, std::optional<Delivery::Spec> spec = std::nullopt);

    /** "As mixed", then each delivery spec's name: the choices for a mixdown's or stems' loudness. */
    torq::StringArray loudnessChoices();
    std::optional<Delivery::Spec> loudnessChoice (int index);

    /** The delivery specs offered: Delivery::specs(), then the custom spec set in Meet Delivery
        Spec (kept in the settings; -20 LUFS +/- 1 LU at -1 dBTP until one is set). */
    std::vector<Delivery::Spec> deliverySpecs();
    static torq::String describe (const Delivery::Spec&);

    // Transport and windows
    void togglePlay();
    void toggleRecord();

    /** Record Notes: plays (from the cursor when stopped) and keeps the notes played live into
        the selected track's instrument, until stopped, as a note clip there. */
    void toggleRecordNotes();
    void finishRecordingNotes();
    void captureMidi();
    bool recordingNotes = false;
    torq::uint32 auditionTrack = 0;   // the track a note from the piano roll is sounding on, or 0
    void routeLiveMidi (const torq::AudioProcessor* preferredInstrument = nullptr);
    torq::int64 noteRecordStart = 0;
    torq::uint32 noteRecordPatternId = 0;   // non-zero: recording live MIDI directly into this SessionPattern in PAT mode

    /** Standard MIDI Files into the session: each file's tracks with notes as note clips on new
        tracks at the frame. */
    void chooseMidiFiles();
    void importMidiFiles (const torq::StringArray& files, torq::int64 frame);
    void startRecording();
    void stopRecording();
    void startSessionRecording();
    void finishSessionRecording (const std::map<Recorder*, Recorder::Take>&);
    torq::File recordingsFolder() const;
    void showAudioSettings();
    /** Asks for the session's tempo and beats in a bar from the start, or with atCursor, for a
        tempo change at the bar the cursor is in (offering to remove one there). */
    void showTempoDialog (bool atCursor);

    /** The Notes dialogs, each on the selected note clips' notes: Transpose Notes (semitones),
        Note Velocity (set to a value, or scale by a percentage) and Quantize Notes (a grid of the beat). */
    void showTransposeNotesDialog();
    void showNoteVelocityDialog();
    void showQuantizeNotesDialog();
    void showRecordingOptions();
    void showKeyShortcuts();
    void showGuide (const torq::String& page);

    /** Asks for a folder, then mixes each region of the session to a file of its own there. */
    void chooseRegionsFolder();
    void exportRegions (const torq::File& folder);

    /** Writes the markers of the session (in multitrack mode) or the open file as CSV. */
    void chooseMarkersCsv();
    void chooseMarkersToImport();
    void importMarkers (const torq::String& csv, const torq::String& fileName);
    void chooseClipsCsv();
    void showPluginList();
    void showEditor (int slotIndex);
    void showEditor (torq::AudioProcessor&);
    void closeEditorFor (torq::AudioProcessor*);
    void saveRack();
    void loadRack();
    void refreshOutputChoices();
    void refreshInputChoices();
    void refreshTitle();
    void refreshAskButton();
    void saveSettings();

    torq::ApplicationProperties appProperties;
    std::unique_ptr<WindowPlaces> places;   // where each window was left
    torq::uint32 recoveredVersion = 0;         // the session version last copied for recovery
    torq::uint32 lastRecoveryCheck = 0;        // when, in milliseconds since startup
    bool recoveryCopyKept = false;
    std::unique_ptr<Resume::Keeper> leftOffKeeper;
    std::shared_ptr<Resume::Loaded> leftOffLoaded;   // read, waiting to be opened
    std::unique_ptr<Resume::Waiting> leftOffWaiting; // what couldn't be reopened: kept in the note and tried again next start
    std::function<void()> placesAfterBoot;     // puts the views back where they were once the window has its size
    torq::String startNotice;                  // what couldn't be reopened, said once the start's other question is answered
    torq::uint32 lastLeftOffNote = 0;          // when, in milliseconds since startup
    torq::uint32 leftOffSessionVersion = 0, leftOffEffectsEdits = 0;   // the session as its unsaved changes were last kept
    bool leftOffOnOffer = false;               // a note from an earlier run was there at start
    bool continuing = false, continuingAtStart = false;
    bool deviceAsked = false, pluginListRead = false;
    bool recoveryOfferWaiting = false;         // the start finished while what was open was still being read
    torq::TooltipWindow tooltips { this, 700 };   // without one, no control's tooltip ever shows
    AudioEngine engine;
    torq::ApplicationCommandManager commands;
    AudioClip clipboard;

    torq::TextButton editorButton { "Editor" }, multitrackButton { "Multitrack" };   // a two-part switch, lit on the side in use
    torq::TextButton backToClipButton { "Back to Clip" };   // shown while the editor holds a clip opened in place
    torq::TextButton pluginsButton { "Plug-ins..." }, settingsButton { "Settings..." };
    torq::TextButton askButton;   // Ask Torq, shown while it is turned on in Settings > AI
    std::unique_ptr<TransportBar::Bar> transportBar;   // made once the commands are registered
    TransportBar::SelectionPanel selectionPanel;
    void stopTransport();
    torq::Label outputLabel { {}, "Output" };
    torq::ComboBox outputPair;
    torq::Label inputLabel { {}, "Input" };
    torq::ComboBox inputChoice;
    LevelMeter inputMeter, outputMeter;
    std::pair<float, float> outputPeaks;   // read for both channels at once, handed out one at a time
    bool wasPlayingOutputMeter = false;
    bool outputMeterEditsSynced = false;
    torq::uint32 lastOutputSessionVersion = 0;
    torq::uint32 lastOutputEffectsEdits = 0;
    torq::uint32 lastOutputRackEdits = 0;
    torq::Label fileLabel, deviceLabel, selectionLabel;   // selectionLabel: the selected clip, in the multitrack
    TapTempo tapper;
    torq::RecentlyOpenedFilesList recentFiles;
    FileChecks fileChecks;   // whether the recent files are there, found out off the message thread
    bool isThere (const torq::File& f)            { return fileChecks.check (f) == FileChecks::Known::exists; }
    static constexpr int recentBaseId = 0x7000;   // menu ids for File > Open Recent, clear of the command ids
    static constexpr int fadeShapeBaseId = 0x7100;   // menu ids for Effects > Fade Shape
    void noteRecent (const torq::File&);
    LoadReadout loadReadout { [this] { return LoadReadout::Reading { engine.deviceManager.getCpuUsage(), engine.deviceManager.getXRunCount(), (int) engine.getTrackEffects().getLockedOutBlocks() }; } };

    WaveformView waveform { engine };
    MultitrackView multitrack { engine };
    OpenFiles openFiles { engine };
    FileTabs fileTabs { openFiles };

    /** Shows another open file in the editor, where it was left. */
    void switchToFile (int index);

    /** Closes an open file, asking about its changes first. */
    void closeFile (int index);

    /** Asks about each open file with unsaved changes in turn (from the index given), then proceeds. */
    void confirmAllFiles (std::function<void()> proceed, int from = 0);
    SessionOverview overview { engine, multitrack };
    FileOverview fileOverview { engine, waveform };
    bool multitrackMode = false;
    FadeShape fadeShape = FadeShape::sCurve;   // the editor's Fade In and Fade Out
    bool normalizeChannelsApart = false;   // the Normalize dialog's last choice
    float silenceThresholdDb = -60.0f;   // Trim Silence's last level, also used by Select Audible Span and Find Next Silence
    double silenceMinSeconds = 0.5;      // Find Next Silence's last time
    RackView rackView { engine };

    std::unique_ptr<AuditionPreview> openPreview;   // before the chooser showing it, which outlives its callback
    std::unique_ptr<torq::FileChooser> chooser;
    AuditionPreview* makeOpenPreview();
    torq::OwnedArray<PluginEditorWindow> editorWindows;
    struct LiveKeys;                              // the on-screen keyboard's keys, heard from any window while it shows
    std::unique_ptr<LiveKeys> liveKeys;
    std::unique_ptr<PluginListWindow> pluginListWindow;
    std::unique_ptr<Guide::Window> guideWindow;
    std::unique_ptr<Home::Pictures> homePictures;   // the pictures on the home screen's cards
    std::unique_ptr<SettingsWindow> settingsWindow;
    std::unique_ptr<AskWindow> askWindow;
    std::unique_ptr<PluginCatalogue> pluginCatalogue;           // what Ask Torq knows of the plug-ins
    std::unique_ptr<Ai::CatalogueLearner> catalogueLearner;     // fills it, in the background
    std::unique_ptr<CatalogueWindow> catalogueWindow;
    torq::uint32 aiStartVersion = 0;        // the file as the latest Ask Torq request found it
    int aiStartReset = -1;
    Session::State aiStartSession;
    bool askOnSequence = false;             // Ask Torq works on the Sequencer's sequence (opened from its button)
    torq::AudioPluginInstance* selectedInstrument() const;   // the instrument of the selected instrument track, or null
    void showSaveInstrumentPreset();          // the session as the latest Ask Torq request on it found it
    std::unique_ptr<EqWindow> eqWindow;
    std::unique_ptr<RackRenderJob> renderJob;
    std::unique_ptr<InstrumentRenderJob> instrumentJob;
    std::unique_ptr<BackgroundJob> backgroundJob;
    std::function<void()> afterBackgroundJob;      // runs once the job is over and gone (a next job can start then)
    std::vector<Ai::SessionTools::Render> aiRenders;
    std::optional<NoiseReduction::Print> noisePrint;
    torq::File deadMansPedalFile;

    // The take in progress: where it goes in the document ([punchIn, punchOut), or open-ended when
    // punchOut < 0) and the round-trip latency measured when it started.
    torq::int64 punchIn = 0, punchOut = -1;
    int recordLatency = 0;

    // Takes going onto session tracks (the armed ones, or a new one) rather than into the document.
    bool recordingSession = false, recordChangedRate = false;
    bool loopRecording = false, recordingLoop = false;   // the option, and a take under way that loops
    bool loopPlayback = false;                 // the option: a selection or time range plays over and over (with none, the whole file or session)
    bool frameAccurateVideoSync = true;        // default on: sub-block audio-clock interpolation + host-time / smooth rate video sync
    double videoSyncOffsetMs = 0.0;            // -250..+250 ms display/HDMI latency compensation during video playback
    void applyVideoSyncSettings();
    torq::Range<torq::int64> playingLoop;      // the loop playing now (empty: none)

    /** Play with a box, lasso or brush selection in the spectrogram plays only what is inside it:
        the audio with everything else over the selection taken out (SpectralEdit::changeOutsideBand
        or changeOutsideShape), processed in the background, then played in place of the document
        (DocumentSource::setStandIn) until playback stops, the document changes or a preview
        starts; a new box or drawing while it plays (once the mouse has let go of it) plays its own
        inside once that is processed, the old one's sound staying until then, and a plain selection
        the file as it is; the transport shows "Processing..." in place of the time meanwhile.
        Files only. */
    void playInsideSpectral (torq::Range<torq::int64>);
    void stopPlayingInside();
    AudioDocument::Snapshot insideAudio;        // what plays in place of the document, while set
    torq::Range<torq::int64> insideRange;       // the selection it was made for
    torq::Range<double> insideBand;             // the box of frequencies it was made for (empty: a drawing)
    SpectralEdit::Shape insideShape;            // the drawing it was made for (empty: a box)
    torq::uint32 insideVersion = 0;             // the document's version it was made from
    bool insidePending = false;                 // being processed: plays once it is done

    /** Nudging the selection: its start or its end, later or earlier, by a pixel's worth of time at
        this zoom (a frame at the least), and on to the next zero crossing that way with Select at
        Zero Crossings on, which also lands the ends of a selection made with the mouse on the
        nearest crossing (waveform.snapSelectionFrame). */
    void nudgeSelection (bool start, bool later);
    torq::int64 zeroCrossingReach() const;      // 5 ms, in the file's frames
    bool selectZeroCrossings = false;           // the option, kept in the settings

    /** The selection (file) or time range (session) that plays when Play is pressed. */
    torq::Range<torq::int64> playRange() const;

    /** Loops the player over the play range while looping is on and something plays; else none. */
    void updatePlaybackLoop();

    /** Previewing an effect: the selection (or the whole file) plays over and over through it,
        before the rack, until stopPreview. A preview from another owner takes over, and the old
        one's ended callback is called (so it can untick its Preview button); stopPreview calls
        it too. An owner already previewing just has its effect swapped. Files only. */
    enum class PreviewOwner { none, parametricEq, compressor, limiter, chorus, flanger, phaser, reverb, convolution, graphicEq, multiband, deEsser, rendered, dynamicEq, multibandWidth, exciter, maximizer, transientShaper };
    void startPreview (PreviewOwner, std::unique_ptr<torq::AudioPluginInstance>, std::function<void()> ended);
    void stopPreview();
    torq::AudioPluginInstance* previewEffectOf (PreviewOwner) const;
    PreviewOwner previewOwner = PreviewOwner::none;
    std::function<void()> previewEnded;

    /** Previewing an effect that can't run live (PreviewOwner::rendered): the request is processed
        in the background on the selection (or the whole file; its first EffectPreview::longestSeconds
        unless the request needs it all), and the result plays over and over in place of the audio.
        A new request replaces the one playing once it is processed; until then the last one plays.
        status gets what it is doing ("Processing...") and anything that stops it. */
    void startRenderedPreview (const EffectPreview::Request&, std::function<void()> ended, std::function<void (const torq::String&)> status);
    EffectPreview effectPreview;
    AudioDocument::Snapshot renderedAudio;      // the preview's audio, once processed
    torq::Range<torq::int64> renderedLoop, renderedPart;   // where it plays processed, and the part as it was
    torq::String renderedKey;                   // the settings processed or being processed
    torq::uint32 renderedVersion = 0;           // the document's version it was processed from

    /** Bypass in a preview: the selection plays as it is, to compare, until put back. */
    void setPreviewBypassed (bool);
    bool previewBypassed = false;

    /** An effect's dialog (EffectDialog): a slider or menu for each setting (a menu's value is the
        choice's index), the effect's presets (under presetKey, the fields' IDs naming the values),
        and Preview and Bypass. The preview plays the selection through the live effect when `make`
        is given (made by `make` for the values, set by `setLive` as the fields change; setLive
        returns false when it needs a new one), else through `rendered`'s request for the values
        once they settle (none: no preview). Apply applies the effect when the values are valid
        (else shows invalidText); the preview ends whenever the dialog closes. */
    using EffectField = EffectDialog::Field;
    std::map<torq::String, torq::String> effectTexts;   // the text fields of the effect dialog being applied, while apply runs
    using EffectValues = EffectPresets::Values;
    /** True when an effect dialog opened now should start with its Preview on: the file is playing
        (not a session, not recording) and nothing else is previewing. */
    bool previewsFromStart();
    /** Returns the dialog (null once it has closed), for what must reach it later (a nudge). With
        extraText, a button of that name at the left of Apply and Cancel calls onExtra with the values. */
    torq::Component::SafePointer<EffectDialog>
    showEffectDialog (const torq::String& title, const torq::String& message, const std::vector<EffectField>&,
                      const torq::String& presetKey, PreviewOwner,
                      std::function<bool (const EffectValues&)> valid, const torq::String& invalidText,
                      std::function<std::unique_ptr<torq::AudioPluginInstance> (const EffectValues&)> make,
                      std::function<bool (torq::AudioPluginInstance&, const EffectValues&)> setLive,
                      std::function<void (const EffectValues&)> apply,
                      std::function<std::optional<EffectPreview::Request> (const EffectValues&)> rendered = nullptr,
                      const torq::String& applyText = "Apply",
                      const torq::String& extraText = {}, std::function<void (const EffectValues&)> onExtra = nullptr,
                      std::function<void (torq::Graphics&, torq::Rectangle<float>, const EffectValues&, bool bypassed)> drawPreview = nullptr);

    /** A step's request for the document's rate (nothing when the step can't run with these settings). */
    std::optional<EffectPreview::Request> previewOf (const Sequences::Step&, bool wholeRange = false) const;

    bool inputMonitoring = false;                        // the armed tracks play their inputs
    bool countIn = false;                                // record after a bar of clicks
    SessionRecording::Rolls rolls;                       // pre-roll and post-roll, kept in the settings
    std::vector<std::pair<torq::uint32, Recorder*>> recordTracks;   // the tracks recording (0: a new one), and from what
    torq::String lastInputError;

    // The dock: the editor with the panels around it, laid out by the current workspace.
    torq::Component* getPanel (const torq::String&) override;
    void panelHidden (const torq::String&) override;
    torq::String getTitle (const torq::String&) override;
    bool isMovable (const torq::String&) override;
    void layoutChanged() override;
    std::pair<torq::String, Dock::Side> defaultPlace (const torq::String&) override;
    double defaultShare (const torq::String&) override;
    void windowCreated (torq::DocumentWindow&) override;

    void selectWorkspace (const torq::String& name);
    void setTimeFormat (TimeFormat::Kind);
    void askToSaveWorkspace();
    void askToDeleteWorkspace();
    void resetWorkspace();
    static constexpr int workspaceBaseId = 0x7200;   // menu ids for Window > Workspace
    static constexpr int themeBaseId = 0x7300, accentBaseId = 0x7380, waveformColourBaseId = 0x73c0;   // menu ids for View > Theme
    static constexpr int gridSizeBaseId = 0x7400;   // menu ids for Multitrack > Grid
    static constexpr int midiClockBaseId = 0x7480;  // menu ids for Multitrack > MIDI Clock Out (0: none, then the ports)
    static constexpr int sceneBaseId = 0x7500, maxSceneItems = 64;   // menu ids for Multitrack > Mixer Scenes: recall each
    static constexpr int workspaceAccentBaseId = 0x7280;   // menu ids for Window > Workspace > Accent (0: the app's own)
    static constexpr int palettePresetBaseId = 0x7600, customizePaletteId = 0x767f;   // menu ids for View > Theme > Studio Palettes
    static constexpr int workspacePaletteBaseId = 0x7680;  // menu ids for Window > Workspace > Palette (0: the app's own)

    /** Folder storing user-saved .tqtheme palette files. */
    torq::File userPalettesFolder() const;

    /** Loads and saves the app's active CustomSpec (Option C palette configuration). */
    Theme::CustomSpec loadAppPaletteSpec() const;
    void saveAppPaletteSpec (const Theme::CustomSpec&);
    void applyPaletteSpec (const Theme::CustomSpec&);

    /** The accent in use: the current workspace's own, or the one chosen in View > Theme. */
    torq::String lookAccent();
    void applyLook();

    /** Puts a theme, accent and waveform colour into use and keeps them for next time. */
    void setTheme (const torq::String& theme, const torq::String& accentName, const torq::String& waveformName);

    int lastRepeatable = 0;   // the last command from the Effects menu, for Repeat
    std::unique_ptr<EditorBar> editorBar;   // made once the commands are registered
    std::unique_ptr<ClipProperties> infoLine;   // the selected clip's fields above the multitrack view, likewise
    std::unique_ptr<TrackTools> trackTools; // the toolbar under the multitrack view, likewise
    std::unique_ptr<EditorPanel> editorPanel;
    torq::File projectFile;   // the project last opened or saved (Save Project writes it)
    /** Plays sequences for the Sequence Library panel; made with the panel. After the engine it
        uses and before the panels that use it, so it goes after them and before the engine. */
    std::unique_ptr<SequencePreview> sequencePreview;
    std::map<torq::String, std::unique_ptr<torq::Component>> madePanels;   // the panels made when shown
    std::unique_ptr<ControlSurface> surface;   // a Mackie Control surface, when one is set up
    std::unique_ptr<MidiLearn> midiLearn;
    std::unique_ptr<TempoFollow::Renderer> tempoRenderer;   // stretches clips that follow the tempo, in the background
    std::unique_ptr<ClipEffects::Renderer> clipEffectsRenderer;   // renders clips' effects, in the background
    std::unique_ptr<torq::DocumentWindow> clipEffectsWindow;     // a clip's Clip Effects, when open
    std::unique_ptr<torq::DocumentWindow> crossfadeWindow;       // the crossfade editor, when open
    void transportFromController (ControlSurface::Transport);
    void addMidiLearnMenu (torq::PopupMenu&, torq::uint32 trackId);
    void startMidiLearn (const MidiBinding::Target&, const torq::String& what);
    void showControlSurfaceDialog();
    std::unique_ptr<Dock::Workspaces> workspaces;
    std::unique_ptr<Dock::Area> dock;   // last, so it lets go of the panels before they go
    void syncHomeMaximise();
    bool homeMaximised = false;
    bool wasOnHome = false;
    torq::Rectangle<int> headerBandBounds, footerBandBounds, modeWellBounds;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

