#include "SequencerView.h"
#include "SequencePropertiesDialog.h"
#include "AudioEngine.h"
#include "Instrument.h"
#include "PluginMenu.h"
#include "SequenceLibrary.h"
#include "SequenceLibraryView.h"
#include "Theme.h"

namespace
{
    constexpr double minTempo = 20.0, maxTempo = 400.0;
}

SequencerView::SequencerView (AudioEngine& e) : engine (e)
{
    player.getEffects().prepare (rate());
    devicePlayer.setSource (&player);
    engine.deviceManager.addAudioCallback (&devicePlayer);

    for (auto* b : { &newButton, &openButton, &presetsButton, &propertiesButton, &saveButton, &saveAsButton, &duplicateButton, &variationButton, &undoButton, &redoButton, &playButton,
                     &instrumentButton, &editInstrumentButton, &addEffectButton })
        addAndMakeVisible (b);

    for (auto* b : { &loopButton, &clickButton, &sessionTempoButton })
        addAndMakeVisible (b);

    addChildComponent (askButton);
    askButton.setTooltip ("Opens Ask Torq on this sequence: to write it, or to review it and suggest changes to apply");

    for (auto* l : { &title, &where, &voiceTitle, &instrumentName, &voiceNote })
        addAndMakeVisible (l);

    addAndMakeVisible (tempoSlider);
    addAndMakeVisible (lengthSlider);
    lengthSlider.setTooltip ("The sequence's length in bars, by the beat (an undo step)");
    lengthSlider.setTextBoxStyle (torq::Slider::TextBoxLeft, false, 80, 24);
    lengthSlider.textFromValueFunction = [] (double bars) { return torq::String (bars, torq::exactlyEqual (bars, std::round (bars)) ? 0 : 2) + (torq::exactlyEqual (bars, 1.0) ? " bar" : " bars"); };
    lengthSlider.valueFromTextFunction = [] (const torq::String& text) { return text.getDoubleValue(); };
    lengthSlider.onValueChange = [this] { setLength (lengthSlider.getValue()); };
    addAndMakeVisible (editor);

    title.setFont (torq::FontOptions (15.0f, torq::Font::bold));
    voiceTitle.setFont (torq::FontOptions (15.0f, torq::Font::bold));
    voiceNote.setJustificationType (torq::Justification::topLeft);
    voiceNote.setFont (torq::FontOptions (12.0f));
    where.setJustificationType (torq::Justification::centredRight);

    newButton.setTooltip ("A new sequence in a folder of the library, with an instrument to write it for");
    openButton.setTooltip ("Opens a sequence from the library (or double-click one there, or Edit in Sequencer on its menu)");
    propertiesButton.setTooltip ("The sequence's style, energy, character, key, description and tags, as the library shows and filters them");
    presetsButton.setTooltip ("Opens one of the factory presets as a new copy, to change and save in your library");
    saveButton.setTooltip ("Writes the sequence to its file, with its voice as it is now");
    saveAsButton.setTooltip ("Writes it under another name or in another folder, and goes on with that file");
    duplicateButton.setTooltip ("Saves a copy of what is here beside it and opens the copy");
    variationButton.setTooltip ("Saves a copy named as a variation of it (the file says which sequence it is a variation of) and opens the copy");
    loopButton.setTooltip ("Plays the sequence round and round; off, it plays once");
    clickButton.setTooltip ("A click on every beat while it plays");
    sessionTempoButton.setTooltip ("Plays at the session's tempo at its playhead, instead of the window's own");
    tempoSlider.setTooltip ("The window's own tempo: the notes stay on their beats at any tempo");

    loopButton.setToggleState (true, torq::dontSendNotification);
    tempoSlider.setRange (minTempo, maxTempo, 0.1);
    tempoSlider.setTextValueSuffix (" BPM");
    tempoSlider.setTextBoxStyle (torq::Slider::TextBoxLeft, false, 80, 24);
    tempoSlider.setValue (tempo, torq::dontSendNotification);
    tempoSlider.onValueChange = [this] { setTempo (tempoSlider.getValue()); };

    newButton.onClick = [this] { askForNew(); };
    openButton.onClick = [this] { showOpenChooser(); };
    presetsButton.onClick = [this]
    {
        auto files = std::make_shared<torq::Array<torq::File>>();
        auto menu = presetsMenu (*files);
        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (presetsButton),
                            [safe = torq::WeakReference<SequencerView> (this), files] (int result)
        {
            if (auto* self = safe.get(); self != nullptr && result > 0 && result <= files->size())
                self->openFile ((*files)[result - 1]);
        });
    };
    propertiesButton.onClick = [this] { askForProperties(); };
    saveButton.onClick = [this]
    {
        if (doc.getFile() == torq::File())
            askToSaveAs();
        else if (const auto error = save(); error.isNotEmpty())
            torq::AlertWindow::showAsync (torq::MessageBoxOptions().withIconType (torq::MessageBoxIconType::WarningIcon).withTitle ("Save").withMessage (error).withButton ("OK"), nullptr);
    };
    saveAsButton.onClick = [this] { askToSaveAs(); };
    duplicateButton.onClick = [this] { duplicate (false); };
    variationButton.onClick = [this] { askForVariation(); };
    undoButton.onClick = [this] { undo(); };
    redoButton.onClick = [this] { redo(); };
    playButton.onClick = [this]
    {
        if (player.isPlaying())
            player.stop();
        else
            player.play();

        refreshControls();
    };
    loopButton.onClick = [this]
    {
        player.setLooping (loopButton.getToggleState());
        refreshState();
    };
    clickButton.onClick = [this] { player.setClick (clickButton.getToggleState()); };
    sessionTempoButton.onClick = [this]
    {
        followSession = sessionTempoButton.getToggleState();

        if (! followSession)
            setTempo (tempoSlider.getValue());

        timerCallback();
    };
    instrumentButton.onClick = [this] { chooseInstrument(); };
    editInstrumentButton.onClick = [this]
    {
        if (auto* p = player.getEffects().getInstrument (built.trackId); p != nullptr && onEditPlugin != nullptr)
            onEditPlugin (*p);
    };
    addEffectButton.onClick = [this] { addEffect(); };

    editor.readClip = [this]() -> std::optional<NoteEditor::Shown>
    {
        if (shown == nullptr || built.clipId == 0)
            return std::nullopt;

        const auto found = shown->findNoteClip (built.clipId);

        if (! found.has_value())
            return std::nullopt;

        NoteEditor::Shown s;
        s.clip = shown->tracks[(size_t) found->first].noteClips[(size_t) found->second];
        s.sampleRate = shown->sampleRate;
        s.beatSeconds = 60.0 / tempo;
        s.trackName = doc.get().name;
        s.hasInstrument = player.getEffects().getInstrument (built.trackId) != nullptr;
        s.drums = drums;
        s.beatsPerBar = doc.get().beatsPerBar;
        s.key = doc.get().key;
        s.holdOver = holdOver;
        return s;
    };
    editor.readPlayhead = [this]() -> std::optional<torq::int64>
    {
        if (! player.isPlaying())
            return std::nullopt;

        // Held over, the loop runs on: its place in the pass.
        const auto position = player.getPosition();
        const auto pass = shown != nullptr && holdOver ? passLength() : 0;
        return pass > 0 ? position % pass : position;
    };
    editor.apply = [this] (const NoteClip& clip, const torq::String& description)
    {
        if (shown == nullptr)
            return;

        auto s = *shown;

        if (SessionEdits::replaceNoteClip (s, clip.id, clip))
        {
            doc.apply (SequencerDocument::withClip (doc.get(), s, built.clipId), description);
            refreshState();
        }
    };
    editor.onKeyChosen = [this] (const torq::String& key)
    {
        auto q = doc.get();
        q.key = key;
        doc.apply (q, "Key " + key);
        refreshControls();
    };
    editor.audition = [this] (int pitch, float velocity) { player.audition (pitch, velocity); };
    editor.showDrums = [this] (bool on)
    {
        drums = on;
        editor.refresh();
    };

    // An empty sequence to start with, as New would make one.
    doc.open (SequencerDocument::blank ("New Sequence", 2, 4, tempo), {});
    opened();
    setWantsKeyboardFocus (true);
    startTimerHz (10);
}

SequencerView::~SequencerView()
{
    stopTimer();

    if (loadAlive != nullptr)
        *loadAlive = false;

    engine.deviceManager.removeAudioCallback (&devicePlayer);
    devicePlayer.setSource (nullptr);

    if (onPluginRemoved != nullptr)
        for (auto* p : player.getEffects().getAllPlugins())
            onPluginRemoved (p);
}

double SequencerView::rate() const
{
    const auto r = engine.getOutputSampleRate();
    return r > 0.0 ? r : engine.session.getSampleRate();
}

torq::StringArray SequencerView::folderOf (const torq::File& file) const
{
    const auto library = SequenceLibrary{}.getFolder();

    if (file == torq::File() || ! file.isAChildOf (library))
        return { "Inbox" };

    return torq::StringArray::fromTokens (file.getParentDirectory().getRelativePathFrom (library), "/\\", {});
}

//==============================================================================
void SequencerView::whenSaved (std::function<void()> then)
{
    if (! doc.isDirty())
    {
        then();
        return;
    }

    const auto options = torq::MessageBoxOptions().withIconType (torq::MessageBoxIconType::QuestionIcon).withTitle ("Sequencer")
                             .withMessage ("Save the changes to " + doc.get().name + " first?")
                             .withButton ("Save").withButton ("Don't Save").withButton ("Cancel").withAssociatedComponent (this);

    torq::AlertWindow::showAsync (options, [safe = torq::WeakReference<SequencerView> (this), then] (int result)
    {
        auto* self = safe.get();

        if (self == nullptr || result == 0)
            return;

        if (result == 1)
        {
            const auto error = self->doc.getFile() == torq::File() ? torq::String ("It has no file yet: use Save As first.") : self->save();

            if (error.isNotEmpty())
            {
                torq::AlertWindow::showAsync (torq::MessageBoxOptions().withIconType (torq::MessageBoxIconType::WarningIcon).withTitle ("Save").withMessage (error).withButton ("OK"), nullptr);
                return;
            }
        }

        then();
    });
}

void SequencerView::openFile (const torq::File& file)
{
    whenSaved ([safe = torq::WeakReference<SequencerView> (this), file]
    {
        auto* self = safe.get();

        if (self == nullptr)
            return;

        torq::String error;
        auto q = SequenceFile::load (file, error);

        if (! q.has_value())
        {
            torq::AlertWindow::showAsync (torq::MessageBoxOptions().withIconType (torq::MessageBoxIconType::WarningIcon).withTitle ("Open Sequence").withMessage (error).withButton ("OK"), nullptr);
            return;
        }

        // A factory preset becomes a new sequence of the user's, saved where its role and sub-role say.
        if (SequenceLibrary::isFactory (file))
        {
            SequenceLibrary library;
            library.makeFolders();
            const auto target = library.newFileFor (q->role, q->subRole, q->name);
            self->doc.open (std::move (*q), target);
            self->doc.markVoiceChanged();   // nothing is on disk yet
        }
        else
        {
            self->doc.open (std::move (*q), file);
        }

        self->opened();
    });
}

torq::PopupMenu SequencerView::presetsMenu (torq::Array<torq::File>& files)
{
    const auto entries = SequenceLibrary (SequenceLibrary::factoryFolder()).scan();
    torq::PopupMenu menu;

    for (auto& role : SequenceLibrary::roles())
    {
        torq::PopupMenu roleMenu;

        for (auto& sub : role.subRoles)
        {
            torq::PopupMenu subMenu;

            for (auto& e : entries)
                if (! e.isKit && e.path[0] == role.name && e.path[1] == sub)
                {
                    files.add (e.file);
                    subMenu.addItem (files.size(), e.name);
                }

            if (subMenu.getNumItems() > 0)
                roleMenu.addSubMenu (sub, subMenu);
        }

        if (roleMenu.getNumItems() > 0)
            menu.addSubMenu (role.name, roleMenu);
    }

    if (menu.getNumItems() == 0)
        menu.addItem (-1, "No presets", false);

    return menu;
}

void SequencerView::opened()
{
    player.stop();
    const auto& q = doc.get();

    if (! followSession)
    {
        tempo = torq::jlimit (minTempo, maxTempo, q.writtenTempo);
        tempoSlider.setValue (tempo, torq::dontSendNotification);
    }

    built = SequencerDocument::sessionFor (q, tempo, rate());
    drums = q.role == "Drums";
    loadVoice();
    editor.showAnew();   // the new sequence's notes in view, not where the last one's were
    refreshState();
    editor.showPattern();
}

void SequencerView::loadVoice()
{
    if (loadAlive != nullptr)
        *loadAlive = false;   // a voice still loading for the sequence before goes no further

    loadAlive = std::make_shared<bool> (true);

    if (onPluginRemoved != nullptr)
        for (auto* p : player.getEffects().getAllPlugins())
            onPluginRemoved (p);

    player.getEffects().clear();
    built.effects = SequencerDocument::sessionFor (doc.get(), tempo, rate()).effects;
    loading = built.effects != nullptr;
    voiceIncomplete = false;
    loadError.clear();

    if (loading)
        engine.loadEffectsInto (player.getEffects(), rate(), { { built.trackId, built.effects } },
                                [safe = torq::WeakReference<SequencerView> (this), alive = loadAlive] (const torq::String& error)
                                {
                                    auto* self = safe.get();

                                    if (self == nullptr || ! *alive)
                                        return;

                                    self->loading = false;
                                    self->voiceIncomplete = error.isNotEmpty();
                                    self->loadError = error;
                                    self->rebuildVoice();
                                    self->editor.refresh();
                                },
                                loadAlive);

    rebuildVoice();
}

void SequencerView::refreshState()
{
    shown = std::make_shared<const SessionState> (SequencerDocument::withSequence (built, doc.get(), tempo));

    // Looping, the notes crossing the loop's end sound on into the next pass.
    auto looped = loopButton.getToggleState() ? SequencerDocument::heldOver (*shown, built.clipId) : std::nullopt;
    holdOver = looped.has_value();
    player.setFreeRunning (holdOver);
    player.setState (holdOver ? std::make_shared<const SessionState> (std::move (*looped)) : shown, built.trackId);
    editor.refresh();
    refreshControls();
}

torq::int64 SequencerView::passLength() const
{
    if (shown != nullptr)
        if (const auto found = shown->findNoteClip (built.clipId))
            return shown->tracks[(size_t) found->first].noteClips[(size_t) found->second].length;

    return 0;
}

void SequencerView::refreshControls()
{
    const auto& q = doc.get();
    title.setText (q.name + (doc.isDirty() ? " *" : "") + (q.variationOf.isNotEmpty() ? "   (a variation of " + q.variationOf + ")" : torq::String()),
                   torq::dontSendNotification);
    undoButton.setEnabled (doc.canUndo());
    redoButton.setEnabled (doc.canRedo());
    undoButton.setTooltip (doc.canUndo() ? "Undo " + doc.getUndoDescription() : torq::String());
    redoButton.setTooltip (doc.canRedo() ? "Redo " + doc.getRedoDescription() : torq::String());
    playButton.setButtonText (player.isPlaying() ? "Stop" : "Play");
    tempoSlider.setEnabled (! followSession);

    const auto beat = 1.0 / torq::jmax (1, q.beatsPerBar);
    lengthSlider.setRange (beat, 256.0, beat);
    lengthSlider.setValue (q.bars(), torq::dontSendNotification);
}

void SequencerView::setLength (double bars)
{
    auto q = doc.get();
    const auto beats = torq::jmax ((torq::int64) 1, (torq::int64) std::llround (bars * torq::jmax (1, q.beatsPerBar)));
    const auto length = beats * SequenceFile::ticksPerBeat;

    if (length == q.length)
        return;

    if (q.loopLength > 0 && (q.loopLength == q.length || q.loopLength > length))
        q.loopLength = length;

    q.length = length;
    doc.apply (q, "Length " + lengthSlider.getTextFromValue ((double) beats / torq::jmax (1, q.beatsPerBar)));
    refreshState();
}

void SequencerView::rebuildVoice()
{
    auto& effects = player.getEffects();
    const auto* instrument = effects.getInstrument (built.trackId);
    instrumentName.setText (instrument != nullptr ? instrument->getName()
                                : loading ? "Loading " + SequenceFile::instrumentOf (doc.get()) + "..."
                                          : torq::String ("No instrument: choose one to hear it"),
                            torq::dontSendNotification);
    editInstrumentButton.setEnabled (instrument != nullptr);

    effectButtons.clear();
    removeButtons.clear();
    const auto first = instrument != nullptr ? 1 : 0;

    for (int i = first; i < effects.getNumSlots (built.trackId); ++i)
    {
        auto* plugin = effects.getPlugin (built.trackId, i);

        if (plugin == nullptr)
            continue;

        auto* edit = effectButtons.add (new torq::TextButton (plugin->getName()));
        edit->setTooltip ("Opens its window");
        edit->onClick = [this, slotId = effects.getSlotId (built.trackId, i)]
        {
            if (auto* p = player.getEffects().findSlot (built.trackId, slotId); p != nullptr && onEditPlugin != nullptr)
                onEditPlugin (*p);
        };

        auto* remove = removeButtons.add (new torq::TextButton (torq::String::fromUTF8 ("\xc3\x97")));
        remove->setTooltip ("Takes it out of the voice");
        remove->onClick = [this, slot = i]
        {
            torq::MessageManager::callAsync ([safe = torq::WeakReference<SequencerView> (this), slot]
            {
                auto* self = safe.get();

                if (self == nullptr)
                    return;

                if (auto* p = self->player.getEffects().getPlugin (self->built.trackId, slot); p != nullptr && self->onPluginRemoved != nullptr)
                    self->onPluginRemoved (p);

                auto removed = self->player.getEffects().remove (self->built.trackId, slot);
                self->doc.markVoiceChanged();
                self->voiceIncomplete = false;
                self->rebuildVoice();
                self->refreshControls();
            });
        };

        addAndMakeVisible (edit);
        addAndMakeVisible (remove);
    }

    voiceNote.setText (voiceIncomplete ? "Some of the voice didn't load (" + loadError.trim() + "). Saving keeps it as it was in the file until you change it."
                                       : "The instrument and effects saved with the sequence: a drop makes its track from them.",
                       torq::dontSendNotification);
    resized();
}

//==============================================================================
void SequencerView::chooseInstrument()
{
    const auto instruments = Instrument::known (engine.knownPlugins);
    std::optional<torq::PluginDescription> current;

    if (auto* p = player.getEffects().getInstrument (built.trackId))
        current = p->getPluginDescription();

    torq::PopupMenu menu;
    Instrument::addMenu (menu, instruments, [safe = torq::WeakReference<SequencerView> (this)] (const torq::PluginDescription& d)
    {
        if (auto* self = safe.get())
            self->setInstrument (d);
    }, current.has_value() ? &*current : nullptr);

    if (instruments.isEmpty())
        menu.addItem ("No instruments are known: scan with Plug-ins... first", false, false, nullptr);

    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (instrumentButton));
}

void SequencerView::setInstrument (const torq::PluginDescription& d)
{
    engine.createPlugin (d, rate(), [safe = torq::WeakReference<SequencerView> (this)] (std::unique_ptr<torq::AudioPluginInstance> instance, const torq::String& error)
    {
        auto* view = safe.get();

        if (view == nullptr)
            return;

        if (instance == nullptr)
        {
            torq::AlertWindow::showAsync (torq::MessageBoxOptions().withIconType (torq::MessageBoxIconType::WarningIcon).withTitle ("Instrument").withMessage (error).withButton ("OK"), nullptr);
            return;
        }

        auto& effects = view->player.getEffects();

        if (auto* old = effects.getInstrument (view->built.trackId))
        {
            if (view->onPluginRemoved != nullptr)
                view->onPluginRemoved (old);

            auto removed = effects.remove (view->built.trackId, 0);
        }

        effects.add (view->built.trackId, std::move (instance));
        view->doc.markVoiceChanged();
        view->voiceIncomplete = false;
        view->rebuildVoice();
        view->refreshControls();
        view->editor.refresh();

        // Its window, to hear and set it at once.
        if (auto* p = effects.getInstrument (view->built.trackId); p != nullptr && view->onEditPlugin != nullptr)
            view->onEditPlugin (*p);
    });
}

void SequencerView::addEffect()
{
    torq::Array<torq::PluginDescription> types;

    for (auto& type : engine.knownPlugins.getTypes())
        if (! type.isInstrument)
            types.add (type);

    torq::PopupMenu menu;
    PluginMenu::add (menu, types);

    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (addEffectButton),
                        [safe = torq::WeakReference<SequencerView> (this), types] (int result)
    {
        auto* self = safe.get();

        if (self == nullptr || result <= 0 || result > types.size())
            return;

        self->engine.createPlugin (types.getReference (result - 1), self->rate(),
                                   [safe] (std::unique_ptr<torq::AudioPluginInstance> instance, const torq::String& error)
        {
            auto* view = safe.get();

            if (view == nullptr)
                return;

            if (instance == nullptr)
            {
                torq::AlertWindow::showAsync (torq::MessageBoxOptions().withIconType (torq::MessageBoxIconType::WarningIcon).withTitle ("Effect").withMessage (error).withButton ("OK"), nullptr);
                return;
            }

            auto& added = *instance;
            view->player.getEffects().add (view->built.trackId, std::move (instance));
            view->doc.markVoiceChanged();
            view->voiceIncomplete = false;
            view->rebuildVoice();
            view->refreshControls();

            if (view->onEditPlugin != nullptr)
                view->onEditPlugin (added);
        });
    });
}

std::shared_ptr<const torq::XmlElement> SequencerView::currentVoice() const
{
    // Until the voice is all in, the file's stays as it was.
    if (loading || voiceIncomplete)
        return doc.get().voice;

    if (shown == nullptr)
        return nullptr;

    auto voice = SequenceFile::voiceOf (*shown, built.trackId, player.getEffects().createXml (built.trackId));
    return voice != nullptr ? std::shared_ptr<const torq::XmlElement> (voice.release()) : nullptr;
}

//==============================================================================
torq::String SequencerView::save()
{
    if (doc.getFile() == torq::File())
        return "It has no file yet: use Save As.";

    const auto error = doc.saveTo (doc.getFile(), currentVoice());

    if (error.isEmpty() && onSaved != nullptr)
        onSaved (doc.getFile());

    refreshControls();
    return error;
}

torq::String SequencerView::saveAs (const torq::String& name, const torq::StringArray& folder)
{
    SequenceLibrary library;
    library.makeFolders();
    auto q = doc.get();
    q.name = name.trim().isNotEmpty() ? name.trim() : q.name;
    SequenceLibrary::setRoleFrom (q, folder);
    doc.apply (q, "Save As " + q.name);

    const auto target = SequenceLibrary::newFileIn (library.folderAt (folder), q.name);
    const auto error = doc.saveTo (target, currentVoice());

    if (error.isEmpty() && onSaved != nullptr)
        onSaved (target);

    refreshState();
    return error;
}

torq::String SequencerView::duplicate (bool variation, const NoteTools::Vary* changes)
{
    SequenceLibrary library;
    auto q = variation ? SequencerDocument::variationOf (doc.get()) : doc.get();

    // Its notes varied: as a clip of the window's session, then back into ticks.
    if (changes != nullptr && shown != nullptr)
        if (const auto found = shown->findNoteClip (built.clipId))
        {
            auto s = *shown;
            auto clip = s.tracks[(size_t) found->first].noteClips[(size_t) found->second];
            clip.notes = NoteTools::vary (clip.notes, *changes, clip.offset + clip.length);
            SessionEdits::replaceNoteClip (s, clip.id, clip);
            const auto varied = SequencerDocument::withClip (q, s, built.clipId);
            q.notes = varied.notes;
        }

    q.voice = currentVoice();
    const auto dir = doc.getFile() != torq::File() ? doc.getFile().getParentDirectory() : library.folderAt (folderOf (doc.getFile()));
    const auto target = SequenceLibrary::newFileIn (dir, q.name);

    if (const auto error = SequenceFile::save (q, target); error.isNotEmpty())
        return error;

    // The copy is open now, its voice as loaded here.
    const auto keepIncomplete = voiceIncomplete;
    doc.open (q, target);
    voiceIncomplete = keepIncomplete;

    if (onSaved != nullptr)
        onSaved (target);

    refreshState();
    return {};
}

void SequencerView::newSequence (const torq::String& name, const torq::StringArray& folder, int bars, const torq::PluginDescription* instrument)
{
    SequenceLibrary library;
    library.makeFolders();
    auto q = SequencerDocument::blank (name.trim().isNotEmpty() ? name.trim() : torq::String ("New Sequence"), bars, 4, tempo);
    SequenceLibrary::setRoleFrom (q, folder);
    doc.open (q, SequenceLibrary::newFileIn (library.folderAt (folder), q.name));
    doc.markVoiceChanged();   // nothing is on disk yet
    opened();

    if (instrument == nullptr)
        return;

    engine.createPlugin (*instrument, rate(), [safe = torq::WeakReference<SequencerView> (this)] (std::unique_ptr<torq::AudioPluginInstance> instance, const torq::String&)
    {
        auto* self = safe.get();

        if (self == nullptr || instance == nullptr)
            return;

        self->player.getEffects().add (self->built.trackId, std::move (instance));
        self->rebuildVoice();
        self->editor.refresh();
    });
}

void SequencerView::setTempo (double bpm)
{
    tempo = torq::jlimit (minTempo, maxTempo, bpm);

    if (! followSession)
        tempoSlider.setValue (tempo, torq::dontSendNotification);

    refreshState();
}

void SequencerView::undo()
{
    doc.keepVoice (currentVoice());
    const auto voice = doc.get().voice;
    doc.undo();

    if (doc.get().voice != voice)
        loadVoice();

    refreshState();
}

void SequencerView::redo()
{
    doc.keepVoice (currentVoice());
    const auto voice = doc.get().voice;
    doc.redo();

    if (doc.get().voice != voice)
        loadVoice();

    refreshState();
}

SequenceFile::Sequence SequencerView::currentSequence() const
{
    auto q = doc.get();
    q.voice = currentVoice();
    return q;
}

void SequencerView::applyEdit (const SequenceFile::Sequence& edited, const torq::String& description)
{
    const auto live = currentVoice();
    doc.keepVoice (live);
    const auto voice = doc.get().voice;
    auto q = edited;

    if (q.voice == live || (q.voice != nullptr && live != nullptr && q.voice->isEquivalentTo (live.get(), false)))
        q.voice = voice;

    doc.apply (std::move (q), description);

    if (doc.get().voice != voice)
        loadVoice();

    refreshState();
}

void SequencerView::askForProperties()
{
    const auto& q = doc.get();
    SequenceLibrary::Properties p { q.style, q.key, q.note, q.energy, q.character, q.tags };
    SequencePropertiesDialog::Options options;
    options.intro = q.name;

    SequencePropertiesDialog::show (this, options, p, [safe = torq::WeakReference<SequencerView> (this)] (const SequencePropertiesDialog::Result& r)
    {
        if (auto* self = safe.get())
            self->setProperties (r.properties);
    });
}

void SequencerView::setProperties (const SequenceLibrary::Properties& p)
{
    auto q = doc.get();
    q.style = p.style;
    q.key = p.key;
    q.note = p.description;
    q.energy = p.energy;
    q.character = p.character;
    q.tags = p.tags;
    applyEdit (q, "Properties");
}

void SequencerView::showAskButton (const torq::String& name, std::function<void()> onClick)
{
    askButton.setButtonText (name);
    askButton.onClick = std::move (onClick);
    askButton.setVisible (true);
    resized();
}

//==============================================================================
void SequencerView::askForNew()
{
    SequenceLibrary{}.makeFolders();
    const auto folders = SequenceLibrary{}.folderNames();
    const auto instruments = Instrument::known (engine.knownPlugins);
    torq::StringArray names { "None" };

    for (auto& d : instruments)
        names.add (Instrument::title (d));

    const torq::StringArray lengths { "1 bar", "2 bars", "4 bars", "8 bars", "16 bars" };
    auto* box = new torq::AlertWindow ("New Sequence", "A new sequence in the Sequencer, saved in the folder chosen when you save it.",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", "New Sequence", "Name");
    box->addComboBox ("folder", folders, "Folder");
    box->getComboBoxComponent ("folder")->setSelectedItemIndex (torq::jmax (0, folders.indexOf (SequenceLibrary::nameOf (folderOf (doc.getFile())))));
    box->addComboBox ("instrument", names, "Instrument");
    box->getComboBoxComponent ("instrument")->setSelectedItemIndex (names.size() > 1 ? 1 : 0);
    box->addComboBox ("bars", lengths, "Length");
    box->getComboBoxComponent ("bars")->setSelectedItemIndex (2);
    box->addButton ("Make", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe = torq::WeakReference<SequencerView> (this), box, folders, instruments, lengths] (int result)
    {
        if (result != 1 || safe.get() == nullptr)
            return;

        const auto name = box->getTextEditorContents ("name");
        const auto folder = SequenceLibrary::pathOf (folders[box->getComboBoxComponent ("folder")->getSelectedItemIndex()]);
        const auto choice = box->getComboBoxComponent ("instrument")->getSelectedItemIndex();
        const auto bars = lengths[box->getComboBoxComponent ("bars")->getSelectedItemIndex()].getIntValue();
        const auto instrument = choice > 0 && choice <= instruments.size() ? std::optional<torq::PluginDescription> (instruments[choice - 1]) : std::nullopt;

        safe->whenSaved ([safe, name, folder, bars, instrument]
        {
            if (auto* self = safe.get())
                self->newSequence (name, folder, bars, instrument.has_value() ? &*instrument : nullptr);
        });
    }), true);
}

void SequencerView::askForVariation()
{
    const torq::StringArray amounts { "None", "A little", "Some", "A lot" };
    const torq::StringArray densities { "Much thinner", "Thinner", "The same", "Denser", "Much denser" };
    auto* dialog = new torq::AlertWindow ("Make Variation",
                                          "Saves a copy named as a variation of " + doc.get().name + ", with its notes changed as chosen here "
                                          "(by chance: each time is different), and opens it. Notes move within " + editor.getKey().name() + ".",
                                          torq::MessageBoxIconType::NoIcon, this);
    dialog->addComboBox ("velocity", amounts, "Velocity");
    dialog->addComboBox ("pitch", amounts, "Notes in the key");
    dialog->addComboBox ("density", densities, "Density");
    dialog->getComboBoxComponent ("velocity")->setSelectedItemIndex (0);
    dialog->getComboBoxComponent ("pitch")->setSelectedItemIndex (0);
    dialog->getComboBoxComponent ("density")->setSelectedItemIndex (2);
    dialog->addButton ("Make", 1, torq::KeyPress (torq::KeyPress::returnKey));
    dialog->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    dialog->enterModalState (true, torq::ModalCallbackFunction::create ([safe = torq::WeakReference<SequencerView> (this), dialog] (int result)
    {
        auto* self = safe.get();

        if (result != 1 || self == nullptr)
            return;

        const float shares[] = { 0.0f, 0.1f, 0.25f, 0.5f };
        const float density[] = { -0.5f, -0.25f, 0.0f, 0.25f, 0.5f };
        NoteTools::Vary changes;
        changes.velocity = shares[torq::jlimit (0, 3, dialog->getComboBoxComponent ("velocity")->getSelectedItemIndex())];
        changes.pitch = shares[torq::jlimit (0, 3, dialog->getComboBoxComponent ("pitch")->getSelectedItemIndex())];
        changes.density = density[torq::jlimit (0, 4, dialog->getComboBoxComponent ("density")->getSelectedItemIndex())];
        changes.step = self->editor.gridStepFrames() > 0 ? self->editor.gridStepFrames()
                                                         : (torq::int64) std::llround (15.0 / self->tempo * self->rate());   // a quarter beat
        changes.scale = self->editor.getKey();
        changes.seed = (torq::uint32) torq::Random::getSystemRandom().nextInt();

        if (const auto error = self->duplicate (true, &changes); error.isNotEmpty())
            torq::AlertWindow::showAsync (torq::MessageBoxOptions().withIconType (torq::MessageBoxIconType::WarningIcon).withTitle ("Make Variation").withMessage (error).withButton ("OK"), nullptr);
    }), true);
}

void SequencerView::askToSaveAs()
{
    SequenceLibrary{}.makeFolders();
    const auto folders = SequenceLibrary{}.folderNames();
    auto* box = new torq::AlertWindow ("Save Sequence As", "Saves it under this name in this folder, and goes on with that file.",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", doc.get().name, "Name");
    box->addComboBox ("folder", folders, "Folder");
    box->getComboBoxComponent ("folder")->setSelectedItemIndex (torq::jmax (0, folders.indexOf (SequenceLibrary::nameOf (folderOf (doc.getFile())))));
    box->addButton ("Save", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe = torq::WeakReference<SequencerView> (this), box, folders] (int result)
    {
        auto* self = safe.get();

        if (result != 1 || self == nullptr)
            return;

        const auto error = self->saveAs (box->getTextEditorContents ("name"), SequenceLibrary::pathOf (folders[box->getComboBoxComponent ("folder")->getSelectedItemIndex()]));

        if (error.isNotEmpty())
            torq::AlertWindow::showAsync (torq::MessageBoxOptions().withIconType (torq::MessageBoxIconType::WarningIcon).withTitle ("Save As").withMessage (error).withButton ("OK"), nullptr);
    }), true);
}

void SequencerView::showOpenChooser()
{
    chooser = std::make_unique<torq::FileChooser> ("Open Sequence", SequenceLibrary{}.getFolder(), torq::String ("*") + SequenceFile::extension);
    chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                          [safe = torq::WeakReference<SequencerView> (this)] (const torq::FileChooser& c)
    {
        if (auto* self = safe.get(); self != nullptr && c.getResult() != torq::File())
            self->openFile (c.getResult());
    });
}

//==============================================================================
void SequencerView::timerCallback()
{
    if (followSession)
    {
        const auto session = engine.session.getState();   // held: the map refers to its tempo changes
        const auto t = session->tempoMap().tempoAt (engine.getPlayer().getPositionFrames());

        if (! torq::exactlyEqual (t, tempo))
            setTempo (t);
    }

    if (shown != nullptr)
    {
        const auto map = shown->tempoMap();
        where.setText (Metronome::positionText (map, player.getPosition()), torq::dontSendNotification);
    }

    if (playButton.getButtonText() != (player.isPlaying() ? "Stop" : "Play"))
        refreshControls();
}

bool SequencerView::keyPressed (const torq::KeyPress& key)
{
    const auto command = torq::ModifierKeys::commandModifier;

    if (key == torq::KeyPress ('z', command, 0))
    {
        undo();
        return true;
    }

    if (key == torq::KeyPress ('z', command | torq::ModifierKeys::shiftModifier, 0))
    {
        redo();
        return true;
    }

    if (key == torq::KeyPress::spaceKey)
    {
        playButton.triggerClick();
        return true;
    }

    return false;
}

void SequencerView::paintOverChildren (torq::Graphics& g)
{
    if (! dropping)
        return;

    g.setColour (Theme::accent);
    g.drawRect (getLocalBounds(), 3);
}

namespace
{
    bool isSequence (const torq::File& f) { return f.hasFileExtension (SequenceFile::extension); }
}

bool SequencerView::isInterestedInDragSource (const SourceDetails& details)
{
    return isSequence (SequenceLibraryView::fileOfDrag (details.description));
}

void SequencerView::itemDragEnter (const SourceDetails&)    { dropping = true; repaint(); }
void SequencerView::itemDragExit (const SourceDetails&)     { dropping = false; repaint(); }

void SequencerView::itemDropped (const SourceDetails& details)
{
    dropping = false;
    repaint();
    openFile (SequenceLibraryView::fileOfDrag (details.description));
}

bool SequencerView::isInterestedInFileDrag (const torq::StringArray& files)
{
    return files.size() == 1 && isSequence (torq::File (files[0]));
}

void SequencerView::fileDragEnter (const torq::StringArray&, int, int)   { dropping = true; repaint(); }
void SequencerView::fileDragExit (const torq::StringArray&)               { dropping = false; repaint(); }

void SequencerView::filesDropped (const torq::StringArray& files, int, int)
{
    dropping = false;
    repaint();
    openFile (torq::File (files[0]));
}

void SequencerView::paint (torq::Graphics& g)
{
    g.fillAll (getLookAndFeel().findColour (torq::ResizableWindow::backgroundColourId));
    g.setColour (getLookAndFeel().findColour (torq::ResizableWindow::backgroundColourId).contrasting (0.15f));
    g.drawVerticalLine (getWidth() - voiceWidth - 1, (float) (2 * rowHeight + 8), (float) getHeight());
}

void SequencerView::resized()
{
    auto area = getLocalBounds().reduced (4);
    const auto place = [] (torq::Rectangle<int>& row, torq::Component& c, int width)
    {
        c.setBounds (row.removeFromLeft (width).reduced (2));
    };

    auto files = area.removeFromTop (rowHeight);
    place (files, newButton, 64);
    place (files, openButton, 70);
    place (files, presetsButton, 70);
    place (files, propertiesButton, 90);
    place (files, saveButton, 54);
    place (files, saveAsButton, 84);
    place (files, duplicateButton, 84);
    place (files, variationButton, 116);
    files.removeFromLeft (8);
    place (files, undoButton, 54);
    place (files, redoButton, 54);
    files.removeFromLeft (8);
    title.setBounds (files);

    auto transport = area.removeFromTop (rowHeight);
    place (transport, playButton, 60);
    place (transport, loopButton, 64);
    place (transport, clickButton, 64);
    place (transport, tempoSlider, 170);
    place (transport, lengthSlider, 150);
    place (transport, sessionTempoButton, 124);

    if (askButton.isVisible())
        askButton.setBounds (transport.removeFromRight (120).reduced (2));

    where.setBounds (transport);
    area.removeFromTop (4);

    auto voice = area.removeFromRight (voiceWidth).reduced (6, 0);
    voiceTitle.setBounds (voice.removeFromTop (24));
    instrumentName.setBounds (voice.removeFromTop (24));
    auto instrumentRow = voice.removeFromTop (rowHeight);
    place (instrumentRow, instrumentButton, 110);
    place (instrumentRow, editInstrumentButton, 54);
    voice.removeFromTop (6);

    for (int i = 0; i < effectButtons.size(); ++i)
    {
        auto row = voice.removeFromTop (rowHeight);
        removeButtons[i]->setBounds (row.removeFromRight (28).reduced (2));
        effectButtons[i]->setBounds (row.reduced (2));
    }

    addEffectButton.setBounds (voice.removeFromTop (rowHeight).removeFromLeft (100).reduced (2));
    voice.removeFromTop (6);
    voiceNote.setBounds (voice.removeFromTop (80));

    editor.setBounds (area.withTrimmedRight (4));
}
