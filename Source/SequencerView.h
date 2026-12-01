#pragma once

#include "Sequencer.h"
#include "NoteEditor.h"
#include "SequenceLibrary.h"

class AudioEngine;

/** The Sequencer window: one sequence from the library, open by itself to write and hear. The
    Piano Roll (or the drum grid) and the controller lanes edit the sequence file itself; it plays
    with its own transport (Play, Loop, Click) at its own tempo or the session's; its voice (the
    instrument and the effects it plays through) is down the right, to change and edit. New, Open,
    Presets (a factory preset, opened as a new copy), Properties (its style, energy, character, key and description), Save, Save As, Duplicate and Make Variation work on files in the Sequence Library; Undo and
    Redo (and Cmd-Z, Shift-Cmd-Z while it has the focus) step through its own edits. */
class SequencerView final : public torq::Component,
                            public torq::DragAndDropTarget,
                            public torq::FileDragAndDropTarget,
                            private torq::Timer
{
public:
    explicit SequencerView (AudioEngine&);
    ~SequencerView() override;

    /** Opens a sequence file, asking first about unsaved changes. A factory preset opens as a
        new copy, not yet saved, to be saved in the user's library under its role, sub-role and name. */
    void openFile (const torq::File&);

    /** The menu of the Presets button: the factory presets by role and sub-role, each item's ID
        its index in `files` plus one. */
    static torq::PopupMenu presetsMenu (torq::Array<torq::File>& files);

    /** Asks about unsaved changes, then calls `then` unless the asking was cancelled. */
    void whenSaved (std::function<void()> then);

    /** Called when a file was written, so the library can show it. */
    std::function<void (const torq::File&)> onSaved;
    std::function<void (torq::AudioPluginInstance&)> onEditPlugin;
    std::function<void (torq::AudioProcessor*)> onPluginRemoved;   // its window to close

    const SequencerDocument& getDocument() const noexcept { return doc; }
    SequencerPlayer& getPlayer() noexcept                 { return player; }
    NoteEditor& getEditor() noexcept                      { return editor; }
    double getTempo() const noexcept                      { return tempo; }

    /** For tests and the menus: the actions as the buttons do them. */
    void newSequence (const torq::String& name, const torq::StringArray& folder, int bars, const torq::PluginDescription* instrument);
    torq::String save();
    torq::String saveAs (const torq::String& name, const torq::StringArray& folder);
    torq::String duplicate (bool variation, const NoteTools::Vary* changes = nullptr);   // changes: the variation's notes varied
    void setTempo (double bpm);
    void undo();
    void redo();

    /** The voice to save: the track's chain as loaded, or the one it was opened with while that is still loading or didn't all load. */
    std::shared_ptr<const torq::XmlElement> currentVoice() const;

    /** The sequence as it is now, with currentVoice() as its voice. */
    SequenceFile::Sequence currentSequence() const;

    /** The track the voice plays on, in getPlayer().getEffects(). */
    torq::uint32 getTrackId() const noexcept              { return built.trackId; }

    /** An edit made outside the window (Ask Torq's): the sequence as given, as one undo step. A
        voice in it unlike the one playing (an effect added) is loaded, and undo or redo past the
        step loads the voice before or after it. */
    void applyEdit (const SequenceFile::Sequence&, const torq::String& description);

    /** Shows the button that asks Ask Torq about this sequence, named so, calling onClick. */
    void showAskButton (const torq::String& name, std::function<void()> onClick);

    /** The sequence's length, in bars (to the nearest beat, one at least), as an undo step. A
        loop the length of the sequence follows it, and a longer loop is cut to it; notes past
        the end are kept, silent, until it is made longer again. */
    void setLength (double bars);

    /** Properties... : Sequence Properties for the open sequence, applied as one undo step (saved with it). */
    void askForProperties();
    void setProperties (const SequenceLibrary::Properties&);

    /** The instrument the menu chose: loaded in place of the one there, its window opened. */
    void setInstrument (const torq::PluginDescription&);

    void resized() override;
    void paint (torq::Graphics&) override;
    void paintOverChildren (torq::Graphics&) override;

    /** A sequence dropped from the Sequence Library or the Finder opens here (asking about unsaved changes first). */
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;
    bool isInterestedInFileDrag (const torq::StringArray&) override;
    void fileDragEnter (const torq::StringArray&, int, int) override;
    void fileDragExit (const torq::StringArray&) override;
    void filesDropped (const torq::StringArray&, int, int) override;
    bool keyPressed (const torq::KeyPress&) override;

private:
    void timerCallback() override;
    void opened();                           // a sequence was opened: build its session and load its voice
    void refreshState();                     // an edit, undo or tempo: the session again from the sequence
    void refreshControls();
    void rebuildVoice();
    void loadVoice();                        // the chain made again from the sequence's voice
    void chooseInstrument();                 // the menu: the instruments by format and maker, as in the session
    void addEffect();
    void askForNew();
    void askToSaveAs();
    void askForVariation();
    void showOpenChooser();
    torq::StringArray folderOf (const torq::File&) const;
    double rate() const;
    torq::int64 passLength() const;        // the frames of a pass of the loop

    AudioEngine& engine;
    SequencerDocument doc;
    SequencerPlayer player;
    torq::AudioSourcePlayer devicePlayer;
    NoteEditor editor;

    SequencerDocument::Built built;
    std::shared_ptr<const SessionState> shown;
    bool holdOver = false;                 // the loop plays SequencerDocument::heldOver
    std::shared_ptr<bool> loadAlive;
    bool loading = false, voiceIncomplete = false, drums = false, followSession = false, dropping = false;
    double tempo = 120.0;
    torq::String loadError;

    torq::TextButton newButton { "New..." }, openButton { "Open..." }, presetsButton { "Presets" }, saveButton { "Save" }, saveAsButton { "Save As..." },
                     duplicateButton { "Duplicate" }, variationButton { "Make Variation" }, propertiesButton { "Properties..." }, undoButton { "Undo" }, redoButton { "Redo" },
                     playButton { "Play" }, askButton;
    torq::ToggleButton loopButton { "Loop" }, clickButton { "Click" }, sessionTempoButton { "Session tempo" };
    torq::Slider tempoSlider { torq::Slider::IncDecButtons, torq::Slider::TextBoxLeft },
                 lengthSlider { torq::Slider::IncDecButtons, torq::Slider::TextBoxLeft };
    torq::Label title, where;

    // The voice, down the right.
    torq::Label voiceTitle { {}, "Voice" }, instrumentName;
    torq::TextButton instrumentButton { "Instrument..." }, editInstrumentButton { "Edit" }, addEffectButton { "+ Effect" };
    torq::OwnedArray<torq::TextButton> effectButtons, removeButtons;
    torq::Label voiceNote;

    std::unique_ptr<torq::FileChooser> chooser;

    static constexpr int voiceWidth = 230, rowHeight = 30;

    TORQ_DECLARE_WEAK_REFERENCEABLE (SequencerView)
    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SequencerView)
};
