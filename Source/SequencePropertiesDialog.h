#pragma once

#include "SequenceLibrary.h"

/** Sequence Properties: a sequence's (or kit's) style, energy, character, key, description and
    tags, and for Add to Sequence Library its name and folder. Style and key take a choice or
    what is typed ("Techno/Dark", "F# minor"); a kit has no energy or character of its own. */
class SequencePropertiesDialog final : public torq::Component
{
public:
    struct Options
    {
        torq::String title { "Sequence Properties" }, intro, okText { "OK" };
        bool isKit = false;
        bool askName = false;             // a name and a folder too
        torq::String name, folder;
        torq::StringArray folders;
        torq::StringArray styles;         // offered; empty: those in the presets and the library
    };

    struct Result
    {
        SequenceLibrary::Properties properties;
        torq::String name, folder;
    };

    SequencePropertiesDialog (Options, const SequenceLibrary::Properties&);

    /** What is filled in now (a style, key and description trimmed; "Techno › Dark" read back as "Techno/Dark"). */
    Result result() const;

    /** For tests: the editors and choices, by name ("style", "key", "energy", "description",
        "tags", "name", "folder", and each pair's first pole, "Dark" ...). */
    torq::Component* find (const torq::String& name) const;

    /** Opens it in a window over `parent`; `onOk` gets what was filled in. */
    static void show (torq::Component* parent, Options, const SequenceLibrary::Properties&, std::function<void (const Result&)> onOk);

    void resized() override;
    void paint (torq::Graphics&) override;

    std::function<void (const Result&)> onOk;

private:
    void addRow (const torq::String& label, torq::Component&);

    Options options;
    torq::Label intro;
    torq::TextEditor name, description, tags;
    torq::ComboBox folder, style, key, energy;
    torq::OwnedArray<torq::ComboBox> character;   // one per pair: none, its first pole, its second
    torq::OwnedArray<torq::Label> labels;
    std::vector<torq::Component*> rows;
    torq::TextButton ok, cancel { "Cancel" };

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SequencePropertiesDialog)
};
