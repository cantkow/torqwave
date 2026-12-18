#include "EffectPresets.h"
#include "PreviousName.h"
#include "Theme.h"

#include <sstream>

namespace EffectPresets
{
namespace
{
    /** 17 significant digits, which reads back as the same double. */
    torq::String exactly (double v)
    {
        std::ostringstream s;
        s.imbue (std::locale::classic());
        s.precision (17);
        s << v;
        return s.str();
    }

    double parse (const torq::String& text)
    {
        std::istringstream s (text.toStdString());
        s.imbue (std::locale::classic());
        double v = 0.0;
        s >> v;
        return v;
    }
}

Store::Store (torq::File f) : folder (std::move (f)) {}

torq::File Store::fileFor (const torq::String& effectKey) const
{
    // "torqwave:compressor" keeps its presets in compressor.xml.
    return folder.getChildFile (torq::File::createLegalFileName (effectKey.fromLastOccurrenceOf (":", false, false)) + ".xml");
}

std::unique_ptr<torq::XmlElement> Store::read (const torq::String& effectKey) const
{
    auto xml = torq::XmlDocument::parse (fileFor (effectKey));

    if (xml == nullptr || ! PreviousName::hasTag (*xml, "TORQWAVE_PRESETS"))
        return std::make_unique<torq::XmlElement> ("TORQWAVE_PRESETS");

    // Presets saved by SpectraBlade name their effect "spectrablade:compressor".
    if (const auto effect = xml->getStringAttribute ("effect");
        effect != effectKey && effect != "spectrablade:" + effectKey.fromFirstOccurrenceOf (":", false, false))
        return std::make_unique<torq::XmlElement> ("TORQWAVE_PRESETS");

    xml->setTagName ("TORQWAVE_PRESETS");
    xml->setAttribute ("effect", effectKey);
    return xml;
}

torq::StringArray Store::getNames (const torq::String& effectKey) const
{
    torq::StringArray names;
    const auto xml = read (effectKey);

    for (auto* p : xml->getChildWithTagNameIterator ("PRESET"))
        names.addIfNotAlreadyThere (p->getStringAttribute ("name"));

    names.removeEmptyStrings();
    names.sortNatural();
    return names;
}

std::optional<Values> Store::load (const torq::String& effectKey, const torq::String& name) const
{
    const auto xml = read (effectKey);

    for (auto* p : xml->getChildWithTagNameIterator ("PRESET"))
    {
        if (p->getStringAttribute ("name") != name)
            continue;

        Values v;

        for (auto* value : p->getChildWithTagNameIterator ("VALUE"))
            v[value->getStringAttribute ("id")] = parse (value->getStringAttribute ("value"));

        return v;
    }

    return std::nullopt;
}

Texts Store::loadTexts (const torq::String& effectKey, const torq::String& name) const
{
    Texts t;
    const auto xml = read (effectKey);

    for (auto* p : xml->getChildWithTagNameIterator ("PRESET"))
        if (p->getStringAttribute ("name") == name)
        {
            for (auto* text : p->getChildWithTagNameIterator ("TEXT"))
                t[text->getStringAttribute ("id")] = text->getStringAttribute ("value");

            break;
        }

    return t;
}

bool Store::save (const torq::String& effectKey, const torq::String& name, const Values& values, const Texts& texts)
{
    if (name.trim().isEmpty())
        return false;

    auto xml = read (effectKey);
    xml->setAttribute ("effect", effectKey);

    if (auto* old = xml->getChildByAttribute ("name", name))
        xml->removeChildElement (old, true);

    auto* p = xml->createNewChildElement ("PRESET");
    p->setAttribute ("name", name);

    for (auto& [id, v] : values)
    {
        auto* e = p->createNewChildElement ("VALUE");
        e->setAttribute ("id", id);
        e->setAttribute ("value", exactly (v));
    }

    for (auto& [id, text] : texts)
    {
        auto* e = p->createNewChildElement ("TEXT");
        e->setAttribute ("id", id);
        e->setAttribute ("value", text);
    }

    return folder.createDirectory().wasOk() && xml->writeTo (fileFor (effectKey));
}

bool Store::remove (const torq::String& effectKey, const torq::String& name)
{
    auto xml = read (effectKey);
    auto* old = xml->getChildByAttribute ("name", name);

    if (old == nullptr)
        return false;

    xml->removeChildElement (old, true);
    return xml->writeTo (fileFor (effectKey));
}

Store& userStore()
{
    static Store store (torq::File::getSpecialLocation (torq::File::userApplicationDataDirectory)
                            .getChildFile ("Torqwave").getChildFile ("Presets"));
    return store;
}

//==============================================================================
Bar::Bar (Store& s, torq::String effectKey, std::function<Values()> current, std::function<void (const Values&)> apply)
    : store (s), key (std::move (effectKey)), currentValues (std::move (current)), applyValues (std::move (apply))
{
    list.setTextWhenNothingSelected ("Presets");
    list.setTextWhenNoChoicesAvailable ("No presets saved");
    list.setTooltip ("Saved presets: click to choose one, or use the arrows or scroll wheel to step through them");
    list.onChange = [this]
    {
        const auto id = list.getSelectedId();
        remove.setEnabled (id > userBase);

        if (id > userBase)
        {
            if (const auto v = store.load (key, list.getText()))
            {
                applyValues (*v);

                if (applyTexts != nullptr)
                    applyTexts (store.loadTexts (key, list.getText()));
            }
        }
        else if (id > 0)
        {
            const auto& made = factory (key);

            if (torq::isPositiveAndNotGreaterThan (id, (int) made.size()))
            {
                applyValues (made[(size_t) id - 1].values);

                if (applyTexts != nullptr)
                    applyTexts (made[(size_t) id - 1].texts);
            }
        }

        if (id > 0 && onChosen != nullptr)
            onChosen();
    };
    save.setTooltip ("Save the current settings as a named user preset");
    remove.setTooltip ("Delete the selected user preset");
    save.onClick = [this] { saveAs(); };
    remove.onClick = [this] { removeChosen(); };
    addAndMakeVisible (list);
    addAndMakeVisible (save);
    addAndMakeVisible (remove);
    previous.onClick = [this] { step (-1); };
    next.onClick = [this] { step (1); };
    previous.setTooltip ("Previous preset (left arrow key)");
    next.setTooltip ("Next preset (right arrow key)");
    previous.setWantsKeyboardFocus (false);
    next.setWantsKeyboardFocus (false);
    addAndMakeVisible (previous);
    addAndMakeVisible (next);
    audition.setClickingTogglesState (true);
    audition.setWantsKeyboardFocus (false);
    audition.setTooltip ("Audition: with this on, each sound plays as you choose it (the arrows, the list, the left and right keys)");
    audition.onClick = [this]
    {
        if (auditionChanged != nullptr)
            auditionChanged (audition.getToggleState());
    };
    addChildComponent (audition);
    loop.setClickingTogglesState (true);
    loop.setTooltip ("Loop the audition: the phrase goes round until you press Stop or choose another sound");
    stop.setTooltip ("Stop the audition that is playing");
    loop.onClick = [this]
    {
        if (loopChanged != nullptr)
            loopChanged (loop.getToggleState());
    };
    stop.onClick = [this]
    {
        if (stopNow != nullptr)
            stopNow();
    };

    pattern.onClick = [this]
    {
        if (patternNames == nullptr)
            return;

        torq::PopupMenu menu;
        menu.addSectionHeader ("Audition Pattern");
        const auto names = patternNames();
        const auto now = patternChosen != nullptr ? patternChosen() : 0;

        for (int i = 0; i < names.size(); ++i)
            menu.addItem (i + 1, names[i], true, i == now);

        torq::Component::SafePointer<Bar> safe (this);
        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (&pattern), [safe] (int id)
        {
            if (safe != nullptr && id > 0 && safe->choosePattern != nullptr)
            {
                safe->choosePattern (id - 1);
                safe->showPatternName();
            }
        });
    };

    for (auto* b : { &loop, &stop, &pattern })
    {
        b->setWantsKeyboardFocus (false);
        addChildComponent (*b);
    }

    list.addMouseListener (this, false);
    setWantsKeyboardFocus (true);
    refresh();
    setSize (320, 28);
}

Bar::~Bar() = default;

void Bar::refresh()
{
    const auto chosenId = list.getSelectedId();
    const auto chosen = list.getText();
    list.clear (torq::dontSendNotification);
    const auto& made = factory (key);
    const auto names = store.getNames (key);

    if (! made.empty())
    {
        list.addSectionHeading ("Factory");

        // Those with a category in a sub-menu each, in the order the categories first come; the rest in the list.
        torq::StringArray categories;

        for (auto& f : made)
            if (f.category.isNotEmpty())
                categories.addIfNotAlreadyThere (f.category);

        for (auto& c : categories)
        {
            torq::PopupMenu sub;

            for (size_t i = 0; i < made.size(); ++i)
                if (made[i].category == c)
                    sub.addItem ((int) i + 1, made[i].name);

            list.getRootMenu()->addSubMenu (c, sub);
        }

        for (size_t i = 0; i < made.size(); ++i)
            if (made[i].category.isEmpty())
                list.addItem (made[i].name, (int) i + 1);
    }

    if (! names.isEmpty())
    {
        if (! made.empty())
            list.addSectionHeading ("Yours");

        for (int i = 0; i < names.size(); ++i)
            list.addItem (names[i], userBase + i + 1);
    }

    // The same one chosen again: a factory preset by its place, one of the user's by its name.
    if (chosenId > 0 && chosenId <= userBase && chosenId <= (int) made.size())
        list.setSelectedId (chosenId, torq::dontSendNotification);
    else if (names.contains (chosen))
        list.setSelectedId (userBase + names.indexOf (chosen) + 1, torq::dontSendNotification);

    remove.setEnabled (list.getSelectedId() > userBase);
    const auto any = ! made.empty() || ! names.isEmpty();
    previous.setEnabled (any);
    next.setEnabled (any);
}

void Bar::showAudition (bool on, std::function<void (bool)> changed)
{
    auditionChanged = std::move (changed);
    audition.setToggleState (on, torq::dontSendNotification);
    audition.setVisible (true);
    resized();
    if (auto* p = getParentComponent())
        p->repaint();
}

void Bar::showAuditionLoop (bool on, std::function<void (bool)> changed, std::function<void()> stopping)
{
    loopChanged = std::move (changed);
    stopNow = std::move (stopping);
    loop.setToggleState (on, torq::dontSendNotification);
    loop.setVisible (true);
    stop.setVisible (true);
    stop.setEnabled (false);
    resized();
    if (auto* p = getParentComponent())
        p->repaint();
}

void Bar::showPatterns (std::function<torq::StringArray()> names, std::function<int()> chosen, std::function<void (int)> choose)
{
    patternNames = std::move (names);
    patternChosen = std::move (chosen);
    choosePattern = std::move (choose);
    pattern.setVisible (true);
    showPatternName();
    resized();
    if (auto* p = getParentComponent())
        p->repaint();
}

void Bar::showPatternName()
{
    if (patternNames == nullptr)
        return;

    const auto names = patternNames();
    const auto name = names[patternChosen != nullptr ? patternChosen() : 0];
    pattern.setTooltip ("Audition pattern: " + name + ". Click to choose what the audition plays (basses, leads and chords have a dozen each, kits twenty)");

    if (pattern.getWidth() >= 80)
        pattern.setButtonText (name + torq::String::fromUTF8 (" \xe2\x96\xbe"));
    else
        pattern.setButtonText (torq::String::fromUTF8 ("\xe2\x96\xbe"));
}

void Bar::setAuditionState (bool on, bool looping, bool playing)
{
    audition.setToggleState (on, torq::dontSendNotification);
    loop.setToggleState (looping, torq::dontSendNotification);
    stop.setEnabled (playing);
}

void Bar::setEmptyText (const torq::String& whenNothingSelected, const torq::String& whenNoChoices)
{
    list.setTextWhenNothingSelected (whenNothingSelected);
    list.setTextWhenNoChoicesAvailable (whenNoChoices);
    list.repaint();
}

void Bar::setListTooltip (const torq::String& tooltip)
{
    list.setTooltip (tooltip);
}

void Bar::setMaxListWidth (int pixels)
{
    maxListWidth = torq::jmax (0, pixels);
    resized();
}

std::vector<int> Bar::orderedIds() const
{
    // As the menu shows them: each category's in turn, then the factory ones without one, then the user's.
    std::vector<int> ids;
    const auto& made = factory (key);
    torq::StringArray categories;

    for (auto& f : made)
        if (f.category.isNotEmpty())
            categories.addIfNotAlreadyThere (f.category);

    for (auto& c : categories)
        for (size_t i = 0; i < made.size(); ++i)
            if (made[i].category == c)
                ids.push_back ((int) i + 1);

    for (size_t i = 0; i < made.size(); ++i)
        if (made[i].category.isEmpty())
            ids.push_back ((int) i + 1);

    for (int i = 0; i < store.getNames (key).size(); ++i)
        ids.push_back (userBase + i + 1);

    return ids;
}

torq::StringArray Bar::getOrder() const
{
    torq::StringArray order;
    const auto& made = factory (key);
    const auto names = store.getNames (key);

    for (auto id : orderedIds())
        order.add (id > userBase ? names[id - userBase - 1] : made[(size_t) id - 1].name);

    return order;
}

bool Bar::step (int by)
{
    const auto ids = orderedIds();

    if (ids.empty() || by == 0)
        return false;

    const auto count = (int) ids.size();
    const auto found = std::find (ids.begin(), ids.end(), list.getSelectedId());
    const auto at = found != ids.end() ? (int) (found - ids.begin()) + by : (by > 0 ? 0 : count - 1);
    list.setSelectedId (ids[(size_t) (((at % count) + count) % count)], torq::sendNotificationSync);
    return true;
}

bool Bar::keyPressed (const torq::KeyPress& k)
{
    if (k == torq::KeyPress::leftKey || k == torq::KeyPress::rightKey)
        return step (k == torq::KeyPress::rightKey ? 1 : -1);

    return false;
}

void Bar::mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails& d)
{
    // A notch of a wheel, or a third of a line's worth of a trackpad's glide, is one preset.
    wheel += d.deltaY;

    while (std::abs (wheel) >= 0.3f)
    {
        step (wheel > 0.0f ? -1 : 1);
        wheel -= wheel > 0.0f ? 0.3f : -0.3f;
    }
}

void Bar::carryTexts (std::function<Texts()> current, std::function<void (const Texts&)> apply)
{
    currentTexts = std::move (current);
    applyTexts = std::move (apply);
}

void Bar::saveAs()
{
    auto* box = new torq::AlertWindow ("Save Preset", "A name for these settings (an existing name is replaced).", torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", list.getText(), "Name");
    box->addButton ("Save", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe = torq::Component::SafePointer<Bar> (this), box] (int result)
    {
        const auto name = box->getTextEditorContents ("name").trim();

        if (safe == nullptr || result != 1 || name.isEmpty())
            return;

        if (! safe->store.save (safe->key, name, safe->currentValues(), safe->currentTexts != nullptr ? safe->currentTexts() : Texts {}))
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Save Preset",
                                                    "The preset couldn't be written to " + safe->store.getFolder().getFullPathName() + ".");
            return;
        }

        safe->list.setSelectedId (0, torq::dontSendNotification);
        safe->refresh();
        safe->list.setSelectedId (userBase + safe->store.getNames (safe->key).indexOf (name) + 1, torq::dontSendNotification);
        safe->remove.setEnabled (true);
    }), true);
}

void Bar::removeChosen()
{
    const auto name = list.getText();

    if (list.getSelectedId() <= userBase || ! store.getNames (key).contains (name))
        return;

    torq::AlertWindow::showOkCancelBox (torq::MessageBoxIconType::QuestionIcon, "Delete Preset", "Delete the preset " + name.quoted() + "?",
                                        "Delete", "Cancel", this,
                                        torq::ModalCallbackFunction::create ([safe = torq::Component::SafePointer<Bar> (this), name] (int result)
    {
        if (safe == nullptr || result != 1)
            return;

        safe->store.remove (safe->key, name);
        safe->list.setSelectedId (0, torq::dontSendNotification);
        safe->refresh();
    }));
}

void Bar::paint (torq::Graphics& g)
{
    if (dividerX >= 0)
    {
        g.setColour (Theme::line.withAlpha (0.85f));
        g.fillRect (dividerX, 4, 1, torq::jmax (0, getHeight() - 8));
    }
}

void Bar::resized()
{
    auto r = getLocalBounds();
    dividerX = -1;

    constexpr int arrowW = 24, arrowGap = 2, afterArrows = 4;
    constexpr int beforeSave = 6, saveW = 70, saveGap = 4, removeW = 64;
    constexpr int presetsFixed = arrowW + arrowGap + arrowW + afterArrows + beforeSave + saveW + saveGap + removeW;
    constexpr int menuRoom = 180;
    constexpr int divGap = 12;

    // Keep the preset controls (< > [list] Save... Delete) together on the left, and the
    // audition transport (Audition, Loop, Stop, pattern) grouped together on the right.
    if (audition.isVisible())
    {
        // Show full labels only while the preset menu keeps room for a long name (Loop, Stop and
        // the pattern's name drop to icons first, then Audition): a fixed width would leave the
        // menu showing "..." in a narrower bar such as StringSwarm's.
        const auto audWidth = [this] (bool named, bool words)
        {
            return (named ? 86 : 26)
                 + (loop.isVisible() ? (words ? (2 + 46 + 2 + 44) : (2 + 26 + 2 + 26)) : 0)
                 + (pattern.isVisible() ? (words ? (2 + 144) : (2 + 24)) : 0);
        };

        const auto avail = r.getWidth() - presetsFixed - divGap;
        const auto words = avail - audWidth (true, true) >= menuRoom;
        const auto named = avail - audWidth (true, words) >= menuRoom;
        auto right = r.removeFromRight (audWidth (named, words));
        r.removeFromRight (divGap);

        audition.setButtonText (named ? torq::String::fromUTF8 ("\xe2\x99\xaa Audition") : torq::String::fromUTF8 ("\xe2\x99\xaa"));
        audition.setBounds (right.removeFromLeft (named ? 86 : 26));

        if (loop.isVisible())
        {
            loop.setButtonText (words ? torq::String ("Loop") : torq::String::fromUTF8 ("\xe2\x86\xbb"));
            stop.setButtonText (words ? torq::String ("Stop") : torq::String::fromUTF8 ("\xe2\x96\xa0"));
            right.removeFromLeft (2);
            loop.setBounds (right.removeFromLeft (words ? 46 : 26));
            right.removeFromLeft (2);
            stop.setBounds (right.removeFromLeft (words ? 44 : 26));
        }

        if (pattern.isVisible())
        {
            right.removeFromLeft (2);
            pattern.setBounds (right.removeFromLeft (words ? 144 : 24));
            showPatternName();
        }
    }

    previous.setBounds (r.removeFromLeft (arrowW));
    r.removeFromLeft (arrowGap);
    next.setBounds (r.removeFromLeft (arrowW));
    r.removeFromLeft (afterArrows);

    const auto actionsW = beforeSave + saveW + saveGap + removeW;
    const auto rawListW = torq::jmax (0, r.getWidth() - actionsW);
    const auto listW = maxListWidth > 0 ? torq::jmin (rawListW, maxListWidth) : rawListW;
    list.setBounds (r.removeFromLeft (listW));
    r.removeFromLeft (beforeSave);
    save.setBounds (r.removeFromLeft (saveW));
    r.removeFromLeft (saveGap);
    remove.setBounds (r.removeFromLeft (removeW));

    if (audition.isVisible() && audition.getX() - remove.getRight() < 40)
        dividerX = remove.getRight() + (audition.getX() - remove.getRight()) / 2;

    repaint();
}
}
