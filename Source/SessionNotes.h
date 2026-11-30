#pragma once

#include "Session.h"

/** The session's notes: a page of free text kept with the session (lyrics, which take is
    which, things to do). Typing changes them as an undo step, one for a run of typing, and
    undo and redo show here as they happen. */
class SessionNotes final : public torq::Component,
                           private torq::ChangeListener
{
public:
    explicit SessionNotes (Session&);
    ~SessionNotes() override;

    torq::TextEditor& getEditor() noexcept          { return editor; }
    void resized() override;

private:
    void changeListenerCallback (torq::ChangeBroadcaster*) override;

    Session& session;
    torq::TextEditor editor;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SessionNotes)
};
