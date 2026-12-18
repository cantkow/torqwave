#pragma once

#include <torq/TorqHeader.h>

/** Named presets for effects. A preset is a set of named values (each a setting's plain value: Hz,
    dB, ms, a percentage, a choice's index, 1 or 0 for on or off), kept under the effect's key in a
    file of its own. An effect's dialog and its live built-in effect use the same key and the same
    names for their settings (the live effect's parameter IDs), so a preset saved in one loads in
    the other. Values round-trip exactly.

    A preset may also carry texts, named the same way: what isn't a number (Torqwave Synth's
    Sampled tables and its macros' names). A preset saved without any has none, and one saved with
    them reads the same as before where texts aren't asked for. */
namespace EffectPresets
{
    using Values = std::map<torq::String, double>;
    using Texts = std::map<torq::String, torq::String>;

    class Store
    {
    public:
        /** Presets kept as one file an effect in this folder (made when the first is saved). */
        explicit Store (torq::File folder);

        /** The effect's presets' names, sorted, ignoring case. */
        torq::StringArray getNames (const torq::String& effectKey) const;

        std::optional<Values> load (const torq::String& effectKey, const torq::String& name) const;

        /** The named preset's texts: empty if it has none (or there is no such preset). */
        Texts loadTexts (const torq::String& effectKey, const torq::String& name) const;

        /** Saves (or replaces) the named preset; false if the file can't be written or the name is empty. */
        bool save (const torq::String& effectKey, const torq::String& name, const Values&, const Texts& = {});

        /** Removes the named preset; false if there was none or the file can't be written. */
        bool remove (const torq::String& effectKey, const torq::String& name);

        torq::File getFolder() const                    { return folder; }

    private:
        torq::File fileFor (const torq::String& effectKey) const;
        std::unique_ptr<torq::XmlElement> read (const torq::String& effectKey) const;

        torq::File folder;
    };

    /** The user's presets, in the app's data folder (Application Support/Torqwave/Presets). */
    Store& userStore();

    /** A preset that comes with Torqwave: a starting point for a common job. It can't be
        changed or deleted; one of the user's own may have the same name. */
    struct Factory
    {
        torq::String name;
        Values values;
        torq::String category = {};    // a sub-menu of the list to show it in; none, the list itself
        Texts texts = {};              // what it carries besides its values (the sampler's zones), given to carryTexts' apply
    };

    /** The effect's factory presets, in the order they are listed (none for an effect without any). */
    const std::vector<Factory>& factory (const torq::String& effectKey);

    /** Every effect key with factory presets. */
    torq::StringArray factoryKeys();

    /** A row for a dialog or window: the effect's presets in a menu, the factory ones first, then
        the user's (choosing one loads it through `apply`), Save... (asks for a name and saves
        `current()` as one of the user's) and Delete (asks, then removes the user's preset chosen).
        Two arrows before the menu step to the previous and the next preset in the menu's order
        (through the factory ones' sub-menus in turn, then the user's), round from the last to the
        first; so do the left and right arrow keys while the row has the keyboard, and the mouse
        wheel over the menu. */
    class Bar final : public torq::Component
    {
    public:
        Bar (Store&, torq::String effectKey, std::function<Values()> current, std::function<void (const Values&)> apply);
        ~Bar() override;

        /** Reads the names again (another window may have saved one). */
        void refresh();

        /** Loads the preset `by` places on in the menu's order (1 the next, -1 the previous), round
            the ends; with none chosen, the first (or the last, going back). False with no presets. */
        bool step (int by);

        /** The presets' names in the order the arrows go through them. */
        torq::StringArray getOrder() const;

        /** For an effect with texts in its presets: saving takes `current()`'s with the values, and
            loading one of the user's presets hands its texts to `apply` after its values (empty for
            one saved without them, and for a factory preset). */
        void carryTexts (std::function<Texts()> current, std::function<void (const Texts&)> apply);

        /** Called after a preset is loaded, from the menu or by a step. */
        std::function<void()> onChosen;

        /** Shows a toggle after the arrows (an instrument's window: "play each sound as it is
            chosen"), set to `on`; `changed` is told when it is clicked. */
        void showAudition (bool on, std::function<void (bool)> changed);
        void setAudition (bool on)                  { audition.setToggleState (on, torq::dontSendNotification); }

        /** Shows Loop (a toggle: the audition goes round until stopped) and Stop beside the
            audition toggle; `loopChanged` is told when Loop is clicked, `stopNow` when Stop is. */
        void showAuditionLoop (bool loop, std::function<void (bool)> loopChanged, std::function<void()> stopNow);

        /** Shows the audition's pattern menu after Stop: `names` the patterns the instrument's
            sound can be auditioned by, `chosen` the one it is on, `choose` told of a choice. */
        void showPatterns (std::function<torq::StringArray()> names, std::function<int()> chosen, std::function<void (int)> choose);

        /** Sets the audition toggle, Loop, and whether Stop has anything to stop. */
        void setAuditionState (bool on, bool loop, bool playing);

        /** Overrides the menu's placeholder labels when nothing is chosen and when no presets exist. */
        void setEmptyText (const torq::String& whenNothingSelected, const torq::String& whenNoChoices);

        /** Overrides the preset menu's tooltip. */
        void setListTooltip (const torq::String& tooltip);

        /** Caps the preset menu's width in wide bars so Save... and Delete stay beside it (0 fills). */
        void setMaxListWidth (int pixels);

        bool isAuditionVisible() const noexcept     { return audition.isVisible(); }
        int getAuditionX() const noexcept           { return audition.getX(); }

        /** The chosen preset's name; empty with none chosen. */
        torq::String getChosen() const              { return list.getSelectedId() > 0 ? list.getText() : torq::String(); }

        void paint (torq::Graphics&) override;
        void resized() override;
        bool keyPressed (const torq::KeyPress&) override;
        void mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails&) override;

    private:
        std::vector<int> orderedIds() const;
        void saveAs();
        void removeChosen();

        static constexpr int userBase = 1000;   // the user's presets' item IDs come after this; factory ones from 1

        Store& store;
        torq::String key;
        std::function<Values()> currentValues;
        std::function<void (const Values&)> applyValues;
        std::function<Texts()> currentTexts;
        std::function<void (const Texts&)> applyTexts;
        torq::ComboBox list;
        torq::TextButton save { "Save..." }, remove { "Delete" };
        torq::TextButton audition { torq::String::fromUTF8 ("\xe2\x99\xaa") };
        std::function<void (bool)> auditionChanged;
        torq::TextButton loop, stop, pattern;
        std::function<torq::StringArray()> patternNames;
        std::function<int()> patternChosen;
        std::function<void (int)> choosePattern;
        void showPatternName();
        std::function<void (bool)> loopChanged;
        std::function<void()> stopNow;
        torq::TextButton previous { torq::String::fromUTF8 ("\xe2\x80\xb9") }, next { torq::String::fromUTF8 ("\xe2\x80\xba") };
        float wheel = 0.0f;
        int maxListWidth = 0;
        int dividerX = -1;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Bar)
    };
}
