#pragma once

#include <torq/TorqHeader.h>

/** The user's own keyboard shortcuts, kept in the settings as the changes from the defaults, so
    shortcuts added in later versions still arrive; and the window for changing them. */
namespace KeyShortcuts
{
    constexpr const char* settingsKey = "keyMappings";
    constexpr const char* fileSuffix = ".sbkeys";

    /** Saves the mappings that differ from the defaults (removing the entry when none do). */
    void store (torq::KeyPressMappingSet&, torq::PropertiesFile&);

    /** Applies the saved changes over the defaults. False when there were none to apply. */
    bool restore (torq::KeyPressMappingSet&, torq::PropertiesFile&);

    /** A command as the window lists it. */
    struct Row
    {
        torq::CommandID id = 0;  // a command's, or below 0 for a panel's fixed key (see panelKeys)
        torq::String name, menu, description;
        torq::Array<torq::KeyPress> keys;
        torq::String fixedKeys;  // a panel's fixed key, as text
        bool changed = false;    // its keys differ from its defaults
        bool readOnly = false;   // the command's keys can't be changed
    };

    /** A key a panel handles itself while it has the focus (not a command: it can't be changed,
        and clashes with no command's key since it works only there). */
    struct PanelKey
    {
        torq::String panel, keys, action;
    };

    /** Every panel key, by panel, as docs/SHORTCUTS.md lists them under "Inside panels" and the
        window lists them after the commands. */
    std::vector<PanelKey> panelKeys();

    /** The commands, by menu then name, that match every word of the query (in the name, the menu,
        the description or a key, ignoring case); only those changed from the defaults if asked.
        Commands hidden from key editors are left out. */
    std::vector<Row> rows (torq::ApplicationCommandManager&, const torq::String& query, bool changedOnly);

    /** How a key reads, e.g. "Shift + Cmd + S". */
    torq::String describe (const torq::KeyPress&);

    /** Gives the key to the command (taking it from any command that had it), replacing the key at
        `replaceIndex`, or adding it when that is -1. Returns the command it was taken from, or 0. */
    torq::CommandID assign (torq::KeyPressMappingSet&, torq::CommandID, const torq::KeyPress&, int replaceIndex = -1);

    /** Puts back the command's default keys. A default now used by another command stays with it;
        those keys are returned. */
    torq::Array<torq::KeyPress> resetCommand (torq::ApplicationCommandManager&, torq::CommandID);

    /** Writes the changes from the defaults to a file (an empty set when there are none). */
    torq::Result exportTo (torq::KeyPressMappingSet&, const torq::File&);

    /** Replaces the shortcuts with a file's: the defaults with its changes over them. A file that
        isn't a shortcut set changes nothing. */
    torq::Result importFrom (torq::KeyPressMappingSet&, const torq::File&);

    /** A ready-made set of keys: given to their commands over the defaults. */
    struct KeySet
    {
        torq::String name;    // as the Key Sets menu lists it
        torq::String about;   // where the keys come from and what the set leaves out, shown before applying it
        std::vector<std::pair<torq::CommandID, torq::KeyPress>> keys;
    };

    /** Puts the defaults back, then gives each of the set's keys to its command, taking it from any
        command that had it (the command keeps its other keys). Returns each key so taken, as
        "Key (from Command)". */
    torq::StringArray applySet (torq::ApplicationCommandManager&, const KeySet&);

    /** The window's contents: a search box, the commands with their keys, and for the chosen one
        its keys to change, add or remove; Key Sets (when there are any), Import, Export and Reset All. */
    class Editor final : public torq::Component,
                         private torq::ListBoxModel,
                         private torq::ChangeListener
    {
    public:
        explicit Editor (torq::ApplicationCommandManager&, std::vector<KeySet> sets = {});

        /** Applies a set after asking (as choosing it from Key Sets does). */
        void offerSet (size_t index);
        ~Editor() override;

        /** Lists the commands again (after a key change elsewhere or a new search). */
        void refresh();

        torq::TextEditor& getSearchBox() noexcept                 { return search; }
        torq::ListBox& getList() noexcept                         { return list; }
        int getNumShown() const noexcept                          { return (int) shown.size(); }
        void choose (torq::CommandID);
        torq::CommandID getChosen() const noexcept                { return chosen; }

        void paint (torq::Graphics&) override;
        void resized() override;

    private:
        class KeyEntry;

        int getNumRows() override                                 { return (int) shown.size(); }
        void paintListBoxItem (int row, torq::Graphics&, int width, int height, bool selected) override;
        void selectedRowsChanged (int lastRowSelected) override;
        void changeListenerCallback (torq::ChangeBroadcaster*) override  { refresh(); }

        void showDetails();
        void askForKey (int replaceIndex);
        void importSet();
        void exportSet();
        void chooseSet();

        torq::ApplicationCommandManager& commands;
        torq::TextEditor search;
        torq::ToggleButton changedOnly { "Changed only" };
        torq::ListBox list { "Commands", this };
        torq::Label title, description;
        torq::OwnedArray<torq::TextButton> keyButtons;
        torq::TextButton addKey { "Add Key..." }, resetOne { "Reset" }, importButton { "Import..." }, exportButton { "Export..." },
                         resetAll { "Reset All..." }, setsButton { "Key Sets..." };
        std::vector<KeySet> sets;
        std::vector<Row> shown;
        torq::CommandID chosen = 0;
        std::unique_ptr<torq::FileChooser> chooser;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Editor)
    };
}
