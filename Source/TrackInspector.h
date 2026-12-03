#pragma once

#include "AudioEngine.h"

/** The selected track at a glance, as Cubase's inspector: its name (type a new one), what it is,
    its volume, pan, mute and solo, where it plays (the master or a bus), its instrument, its
    inserts and its sends with their levels and pre-fader switches. Changes are undo steps as in
    the mixer (a slider's drag one step) and follow the track's group. A click on the instrument
    or an insert opens its window; effects are added with the track's FX button.

    Follows the session and the selection, so undo and edits elsewhere show here at once. */
class TrackInspector final : public torq::Component,
                             private torq::ChangeListener,
                             private torq::Timer
{
public:
    /** trackToShow gives the selected track's id (0 for none); asked a few times a second. */
    TrackInspector (AudioEngine&, std::function<torq::uint32()> trackToShow);
    ~TrackInspector() override;

    /** Opens a plug-in's window (the instrument's or an insert's). */
    std::function<void (torq::AudioProcessor&)> showEditor;

    /** Opens the instrument picker/swap menu for a track. */
    std::function<void (torq::uint32 trackId, torq::Component& target)> showInstrumentMenu;

    torq::uint32 getShownTrack() const noexcept     { return shownTrack; }

    // The controls, for typing into and clicking (as the tests do).
    torq::TextEditor& getNameEditor()               { return name; }
    torq::Slider& getVolume()                       { return volume; }
    torq::Slider& getPan()                          { return pan; }
    torq::ToggleButton& getMute()                   { return mute; }
    torq::ToggleButton& getSolo()                   { return solo; }
    torq::ComboBox& getOutput()                     { return output; }
    int getNumInserts() const noexcept              { return (int) inserts.size(); }
    torq::TextButton& getInsert (int i);
    torq::TextButton& getAddEffectButton()          { return addFxButton; }
    torq::TextButton& getInstrumentButton()         { return instrument; }
    int getNumSends() const noexcept                { return (int) sends.size(); }
    torq::Slider& getSendLevel (int i)              { return sends[(size_t) i]->level; }
    torq::ToggleButton& getSendPre (int i)          { return sends[(size_t) i]->pre; }

    /** What the panel says beside the track's name: "Audio track", "Instrument track", "Bus", "Folder". */
    torq::String getKindText() const                { return kind.getText(); }

    void paint (torq::Graphics&) override;
    void resized() override;

private:
    struct InsertRow;
    struct ContentArea;

    struct Send
    {
        torq::uint32 busId = 0;
        torq::Label name;
        torq::Slider level;
        torq::ToggleButton pre { "Pre" };
    };

    void changeListenerCallback (torq::ChangeBroadcaster*) override  { refresh(); }
    void timerCallback() override                                   { refresh(); }

    /** Shows the selected track; rebuilds the insert and send rows when they have changed. */
    void refresh();
    void showAddEffectMenu (torq::Component& anchor);
    void showSwapEffectMenu (torq::uint32 fxOwnerId, int slotIdx, const torq::String& currentName, torq::Component& anchor);
    torq::uint32 resolveFxTrackId (bool createPatternBusIfNeeded);
    int computeInsertDropGap (int contentY) const;
    void updateInsertDrag (int rowIdx, int contentY);
    void finishInsertDrag (torq::uint32 fxOwnerId);

    /** Changes the shown track (and its group) as one undo step; merged with the last for a drag. */
    void edit (const torq::String& description, bool merge, const std::function<void (SessionTrack&)>& change);

    /** What the insert and send rows were built for: the plug-ins' names and states, the sends' buses. */
    torq::String layoutKey (const SessionState&) const;

    AudioEngine& engine;
    std::function<torq::uint32()> trackToShow;
    torq::uint32 shownTrack = 0;
    torq::String shownLayout;
    int dragFromRow = -1;
    int dropGap = -1;

    std::unique_ptr<ContentArea> content;
    torq::Label empty { {}, "No track selected" }, kind;
    torq::TextEditor name;
    torq::Label volumeLabel { {}, "Volume" }, panLabel { {}, "Pan" }, outputLabel { {}, "Output" };
    torq::Slider volume, pan;
    torq::ToggleButton mute { "Mute" }, solo { "Solo" };
    torq::ComboBox output;
    std::vector<torq::uint32> outputIds;   // the bus each output item plays into (0: the master)
    torq::Label instrumentLabel { {}, "Instrument" }, insertsLabel { {}, "Effects (FX)" }, sendsLabel { {}, "Sends" };
    torq::TextButton instrument, instrumentMenu { torq::String (torq::CharPointer_UTF8 ("\xe2\x96\xbe")) };
    torq::TextButton addFxButton { "+ Add" }, emptyAddFxButton { "+ Add Effect..." };
    std::vector<std::unique_ptr<InsertRow>> inserts;
    torq::Label noSends { {}, "None" };
    std::vector<std::unique_ptr<Send>> sends;
    torq::Viewport viewport;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TrackInspector)
};
