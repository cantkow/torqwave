#pragma once

#include "AudioEngine.h"

/** The selected clip's settings as numbers to read and type: its name, where it starts, how
    long it is, its gain, its fades and a note; for a note clip, its name, start, length and loop
    length (0 plays the notes once), the other fields put away. Return (or leaving a field)
    applies a field as an undo step; a value that can't apply shows the clip's setting again.
    Follows the session, so undo and edits elsewhere show here at once. */
class ClipProperties final : public torq::Component,
                             private torq::ChangeListener,
                             private torq::Timer
{
public:
    /** clipToShow says which clip is selected, noteClipToShow which note clip (shown in its
        place when there is one); both are asked again a few times a second. */
    ClipProperties (AudioEngine&, std::function<torq::uint32()> clipToShow, std::function<torq::uint32()> noteClipToShow = {});
    ~ClipProperties() override;

    /** The fields, in the order of their rows; a note clip's loop length takes the gain's row. */
    enum class Field { name, start, length, gain, fadeIn, fadeOut, note, loop = gain };

    /** A field's editor, for typing into (as the tests do). */
    torq::TextEditor& getEditor (Field);

    /** The clip shown, or 0 when none is selected (or a note clip is shown). */
    torq::uint32 getShownClip() const noexcept      { return shownClip; }

    /** The note clip shown, or 0. */
    torq::uint32 getShownNoteClip() const noexcept  { return shownNoteClip; }

    /** The summary line text (notes/lanes or pattern channel summary). */
    torq::String getInfoText() const                { return info.getText(); }

    /** Applies what a field holds now, as Return does. */
    void apply (Field);

    /** As an info line, Cubase's: the fields in one row along a strip lineHeight high, and only
        "No clip selected" while there is none. Otherwise (the panel) a field a row. */
    void setLine (bool);
    bool isLine() const noexcept                    { return asLine; }
    static constexpr int lineHeight = 28;

    void paint (torq::Graphics&) override;
    void resized() override;

private:
    bool asLine = false;

    void changeListenerCallback (torq::ChangeBroadcaster*) override;
    void timerCallback() override;
    void refresh();

    AudioEngine& engine;
    std::function<torq::uint32()> clipToShow, noteClipToShow;
    torq::uint32 shownClip = 0, shownNoteClip = 0;

    struct Row   // in the order of Field
    {
        torq::Label label;
        torq::TextEditor editor;
    };

    std::array<Row, 7> rows;
    torq::Label info;   // the file and take, or "No clip selected"

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClipProperties)
};
