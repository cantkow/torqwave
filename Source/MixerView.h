#pragma once

#include "AudioEngine.h"
#include "TrackTemplate.h"

#include <optional>

class MultitrackView;
class SurroundPad;

/** The session as a mixing desk: a strip for each track and bus, in the session's order, with its
    meter, volume fader, pan, mute, polarity switch and solo, and a master strip metering what goes
    to the outputs. In a 5.1 master each strip is wider, with a surround pad, width and LFE beside its fader.

    The controls edit the session as the track headers do (each change an undo step, a fader's
    drag one step); an automated volume or pan follows its envelope and can't be moved here.
    The surround pad, width and LFE likewise follow their envelopes, and with automation being
    written (setAutomationWriter) they stay live and record into them while the session plays.
    Right-click a strip to make it solo safe, change its colour, or save or apply a channel-strip
    preset (ChannelStrips, TrackTemplate::apply).

    A column at the left stores mixer scenes (MixScene): Store Scene keeps the mix as a new scene,
    and a button for each scene, listed under it, recalls it, each an undo step; right-click a
    scene's button to store the mix into it again, rename it or delete it. The column takes width,
    not height, so the strips keep their full height in the Multitrack workspace.
    Meters show peaks after each track's volume and pan, falling back over about half a second. */
class MixerView final : public torq::Component,
                        private torq::ChangeListener,
                        private torq::Timer
{
public:
    explicit MixerView (AudioEngine&);
    ~MixerView() override;

    static constexpr int stripWidth = 84;
    static constexpr int surroundStripWidth = 132;   // a strip's in a 5.1 master, with its surround pad beside the fader

    /** Strips for tracks and buses (the master strip not counted). */
    int getNumStrips() const noexcept               { return (int) strips.size(); }

    /** A strip's controls, for the track or bus with this id (null when there is none). */
    torq::Slider* findFader (torq::uint32 trackId) const;
    torq::Label* findReadout (torq::uint32 trackId) const;

    /** A volume typed into a strip's readout: a number from -60 to +12, with or without "dB", rounded to
        0.1 dB as the fader sets it. Anything else gives nothing. */
    static std::optional<float> parseVolume (const torq::String&);
    torq::Slider* findPan (torq::uint32 trackId) const;

    /** A strip's surround controls, shown in a 5.1 master: the point, the width (0 to 100) and
        the LFE (-61 for off, then -60 to +10 dB). */
    SurroundPad* findSurroundPad (torq::uint32 trackId) const;
    torq::Slider* findSurroundWidth (torq::uint32 trackId) const;
    torq::Slider* findLfe (torq::uint32 trackId) const;
    torq::Button* findMute (torq::uint32 trackId) const;
    torq::Button* findSolo (torq::uint32 trackId) const;
    torq::Button* findPolarity (torq::uint32 trackId) const;

    /** The menu a strip shows when right-clicked: Solo Safe and a Colour submenu (each an undo
        step), the channel-strip items (addChannelStripItems) and MIDI learn's; empty for an
        unknown id. */
    torq::PopupMenu getStripMenu (torq::uint32 trackId) const;

    /** The scene column: Store Scene, and a button that recalls each scene (null for none). */
    torq::Button* findStoreSceneButton() const noexcept   { return storeScene.get(); }
    torq::Button* findSceneButton (torq::uint32 sceneId) const;

    /** A scene button's right-click menu: Update Scene, Rename Scene... and Delete Scene; empty
        for an unknown id. */
    torq::PopupMenu getSceneMenu (torq::uint32 sceneId);

    /** Renames a scene, as an undo step; false when nothing changed. */
    bool renameScene (torq::uint32 sceneId, const torq::String& name);

    /** Where the strip menus save channel-strip presets and find them (the user's, as made). */
    void setChannelStrips (ChannelStrips::Store& store)   { channelStrips = &store; }

    /** Saves a track's or bus's channel strip (TrackTemplate::create, with its effects) as a preset
        under a name; false when it can't be written. */
    bool saveChannelStrip (torq::uint32 trackId, const torq::String& name);

    /** Adds a strip menu's channel-strip items for a track: Save Channel Strip... (asking for a
        name), and an Apply Channel Strip submenu of the saved presets and Other File.... Failures
        are shown in a message box. */
    static void addChannelStripItems (torq::PopupMenu&, AudioEngine&, ChannelStrips::Store&, torq::uint32 trackId);

    /** Asks for a name and saves the track's channel strip under it. */
    static void askToSaveChannelStrip (AudioEngine&, ChannelStrips::Store&, torq::uint32 trackId);

    /** Applies a preset to a track (AudioEngine::applyChannelStrip), saying in a message box what
        could not be applied. */
    static void applyChannelStrip (AudioEngine&, torq::uint32 trackId, const torq::XmlElement&, const torq::String& presetName);

    /** Adds MIDI learn's items for a track to its strip's menu (the app's MidiLearn). */
    std::function<void (torq::PopupMenu&, torq::uint32 trackId)> addMidiLearnMenu;

    /** One-click instrument window open, instrument swap menu, and FX rack popover from mixer strips. */
    std::function<void (torq::uint32 trackId)> onOpenInstrument;
    std::function<void (torq::uint32 trackId, torq::Component& target)> onInstrumentMenu;
    std::function<void (torq::uint32 trackId, torq::Component& target)> onFxMenu;

    /** The level a meter shows (gain, not dB): a track's or bus's, or with id 0 the master's
        (channels 0 to 5, L R C LFE Ls Rs, in a 5.1 master). */
    float getShownLevel (torq::uint32 trackId, int channel) const;
    bool hasStripClipped (torq::uint32 trackId) const;
    void clearAllClips();

    /** How many channels the master's meter shows: 2, or 6 in a 5.1 master. */
    int getMasterMeterChannels() const;

    /** Takes the latest peaks into the meters (the view's timer does this 30 times a second). */
    void updateMeters();

    /** The multitrack view whose automation writing the surround controls follow: with writing on
        and the session playing, moving them records a pass into their envelopes (one undo step,
        "Write Surround Automation"). nullptr (as made) for none. */
    void setAutomationWriter (MultitrackView*);

    void paint (torq::Graphics&) override;
    void resized() override;
    void mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails&) override;

private:
    class Meter;
    class Strip;

    void changeListenerCallback (torq::ChangeBroadcaster*) override;
    void timerCallback() override                   { updateMeters(); }
    void rebuild();
    void rebuildScenes (const SessionState&);
    Strip* findStrip (torq::uint32 trackId) const;

    AudioEngine& engine;
    torq::Viewport viewport;
    torq::Component content;
    std::vector<std::unique_ptr<Strip>> strips;
    std::unique_ptr<Strip> master;
    std::vector<std::pair<torq::uint32, bool>> shownTracks;   // id and bus-ness of each strip, to see when to rebuild
    std::vector<int> stripTrackIndices;                       // session track index for each strip (skips Pattern tracks)
    int shownChannels = 2;                                    // the master's channels the strips are laid out for (wider past 2)
    Surround::Layout shownLayout = Surround::Layout::stereo;
    MultitrackView* writer = nullptr;
    ChannelStrips::Store* channelStrips = &ChannelStrips::userStore();

    // The scene column: Store Scene, and the scenes' buttons in a list that scrolls.
    static constexpr int sceneColumnWidth = 104;
    static constexpr int sceneButtonHeight = 24;
    std::unique_ptr<torq::TextButton> storeScene;
    torq::Component sceneList;                                // declared first: the viewport shows it
    torq::Viewport sceneViewport;
    std::vector<std::pair<torq::uint32, std::unique_ptr<torq::TextButton>>> sceneButtons;
    std::vector<std::pair<torq::uint32, torq::String>> shownScenes;
    bool shownWriting = false;                                // the controls set up for writing automation
    bool wasPlayingMeters = false;
    bool masterEditsSynced = false;
    torq::uint32 lastMasterFxEdits = 0;
    torq::uint32 lastMasterRackEdits = 0;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerView)
};
