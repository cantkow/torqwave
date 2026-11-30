#include "OpenFiles.h"
#include "SampleRateConverter.h"
#include "Theme.h"

OpenFiles::OpenFiles (AudioEngine& e) : engine (e)
{
    entries.push_back ({ std::make_unique<AudioDocument>(), {} });
    engine.document.addChangeListener (this);
}

OpenFiles::~OpenFiles()
{
    engine.document.removeChangeListener (this);
}

const AudioDocument& OpenFiles::documentAt (int index) const
{
    jassert (torq::isPositiveAndBelow (index, size()));
    return index == active ? engine.document : *entries[(size_t) index].aside;
}

AudioDocument& OpenFiles::documentAt (int index)
{
    jassert (torq::isPositiveAndBelow (index, size()));
    return index == active ? engine.document : *entries[(size_t) index].aside;
}

void OpenFiles::closeAll()
{
    while (size() > 1)
        close (active == size() - 1 ? 0 : size() - 1);

    close (0);
}

torq::String OpenFiles::nameAt (int index) const
{
    if (const auto link = linkAt (index))
        return link->clipName + " (Clip)";

    const auto file = documentAt (index).getFile();
    return file == torq::File() ? torq::String ("Untitled") : file.getFileName();
}

torq::uint32 OpenFiles::addToSession (SessionState& s, int index, int track, torq::int64 position) const
{
    if (! torq::isPositiveAndBelow (index, size()) || ! documentAt (index).hasAudio())
        return 0;

    const auto& doc = documentAt (index);
    auto audio = doc.getSnapshot();

    if (s.getLength() == 0)
        s.sampleRate = doc.getSampleRate();
    else if (! torq::exactlyEqual (doc.getSampleRate(), s.sampleRate))
        audio = SampleRateConverter::convert (*audio, doc.getSampleRate(), s.sampleRate);

    const auto id = SessionEdits::addClip (s, track, doc.getFile(), std::move (audio), position);

    if (const auto where = s.findClip (id))
        s.tracks[(size_t) where->first].clips[(size_t) where->second].name = doc.getFile() != torq::File() ? doc.getFile().getFileNameWithoutExtension()
                                                                                                             : nameAt (index);

    return id;
}

int OpenFiles::indexOf (const torq::File& file) const
{
    if (file == torq::File())
        return -1;

    for (int i = 0; i < size(); ++i)
        if (documentAt (i).getFile() == file)
            return i;

    return -1;
}

void OpenFiles::setLink (int index, std::shared_ptr<const SoundDesign::ClipEdit> link)
{
    if (! torq::isPositiveAndBelow (index, size()))
        return;

    entries[(size_t) index].link = std::move (link);
    sendChangeMessage();
}

std::shared_ptr<const SoundDesign::ClipEdit> OpenFiles::linkAt (int index) const
{
    return torq::isPositiveAndBelow (index, size()) ? entries[(size_t) index].link : nullptr;
}

int OpenFiles::indexOfClip (torq::uint32 clipId) const
{
    for (int i = 0; i < size(); ++i)
        if (entries[(size_t) i].link != nullptr && entries[(size_t) i].link->clipId == clipId)
            return i;

    return -1;
}

bool OpenFiles::isBlank (const AudioDocument& doc) const
{
    return ! doc.hasAudio() && doc.getFile() == torq::File() && ! doc.isDirty();
}

void OpenFiles::prepareForAnother (const FilePlace& place)
{
    if (isBlank (engine.document))
        return;

    entries[(size_t) active].place = place;
    engine.swapDocument (*entries[(size_t) active].aside);   // the open file goes aside; an empty one comes in
    entries.insert (entries.begin() + active + 1, Entry { std::make_unique<AudioDocument>(), {} });
    ++active;
    sendChangeMessage();
}

std::optional<FilePlace> OpenFiles::activate (int index, const FilePlace& place)
{
    if (index == active || ! torq::isPositiveAndBelow (index, size()))
        return std::nullopt;

    entries[(size_t) active].place = place;
    engine.swapDocument (*entries[(size_t) index].aside);

    // The file that left is now in the arriving one's spare document; the leaving entry takes it,
    // and the arriving one takes the leaving entry's empty spare.
    std::swap (entries[(size_t) active].aside, entries[(size_t) index].aside);
    active = index;
    sendChangeMessage();
    return entries[(size_t) index].place;
}

std::optional<FilePlace> OpenFiles::close (int index)
{
    if (! torq::isPositiveAndBelow (index, size()))
        return std::nullopt;

    if (index != active)
    {
        entries.erase (entries.begin() + index);

        if (index < active)
            --active;

        sendChangeMessage();
        return std::nullopt;
    }

    if (size() == 1)
    {
        AudioDocument closed;
        engine.swapDocument (closed);   // the editor is left empty; the closed file goes with this
        entries[0].place = {};
        entries[0].link = nullptr;
        sendChangeMessage();
        return FilePlace {};
    }

    const auto neighbour = index + 1 < size() ? index + 1 : index - 1;
    auto place = activate (neighbour, {});
    entries.erase (entries.begin() + index);

    if (index < active)
        --active;

    sendChangeMessage();
    return place;
}

torq::Array<int> OpenFiles::unsaved() const
{
    torq::Array<int> out;

    for (int i = 0; i < size(); ++i)
        if (documentAt (i).isDirty() && documentAt (i).hasAudio())
            out.add (i);

    return out;
}

//==============================================================================
namespace
{
    torq::String lengthText (torq::int64 frames, double rate)
    {
        const auto ms = rate > 0.0 ? (torq::int64) std::llround ((double) frames * 1000.0 / rate) : 0;
        return torq::String::formatted ("%d:%02d.%03d", (int) (ms / 60000), (int) ((ms / 1000) % 60), (int) (ms % 1000));
    }

    torq::String rateText (double rate)
    {
        return torq::String (rate / 1000.0, 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " kHz";
    }
}

FilesPanel::FilesPanel (OpenFiles& f) : files (f)
{
    list.setRowHeight (rowHeight);
    list.setRowSelectedOnMouseDown (false);   // a click switches on mouse up, so a drag does not switch
    list.setColour (torq::ListBox::backgroundColourId, torq::Colours::transparentBlack);
    list.setOutlineThickness (0);
    addAndMakeVisible (list);
    files.addChangeListener (this);
}

FilesPanel::~FilesPanel()
{
    files.removeChangeListener (this);
}

torq::String FilesPanel::describeRow (int row) const
{
    if (! torq::isPositiveAndBelow (row, files.size()))
        return {};

    const auto& doc = files.documentAt (row);
    auto text = files.nameAt (row) + (doc.isDirty() && doc.hasAudio() ? " *" : "");

    if (! doc.hasAudio())
        return text + " - empty";

    const auto channels = doc.getNumChannels();
    return text + " - " + lengthText (doc.getNumFrames(), doc.getSampleRate()) + ", " + rateText (doc.getSampleRate()) + ", "
           + (channels == 1 ? torq::String ("mono") : channels == 2 ? torq::String ("stereo") : torq::String (channels) + " ch")
           + ", " + torq::String (doc.getSourceBitDepth()) + "-bit";
}

void FilesPanel::clickRow (int row, bool close)
{
    if (! torq::isPositiveAndBelow (row, files.size()))
        return;

    if (close)
    {
        if (onClose != nullptr)
            onClose (row);
    }
    else if (onChoose != nullptr)
    {
        onChoose (row);
    }
}

torq::var FilesPanel::dragDescription (int row)
{
    return "openfile:" + torq::String (row);
}

int FilesPanel::rowOfDrag (const torq::var& description)
{
    const auto text = description.toString();

    if (! description.isString() || ! text.startsWith ("openfile:"))
        return -1;

    const auto rest = text.fromFirstOccurrenceOf ("openfile:", false, false);
    return rest.containsOnly ("0123456789") && rest.isNotEmpty() ? rest.getIntValue() : -1;
}

torq::var FilesPanel::getDragSourceDescription (const torq::SparseSet<int>& rows)
{
    if (rows.size() != 1 || ! torq::isPositiveAndBelow (rows[0], files.size()) || ! files.documentAt (rows[0]).hasAudio())
        return {};

    return dragDescription (rows[0]);
}

void FilesPanel::resized()
{
    auto r = getLocalBounds().reduced (8, 6);
    list.setBounds (r);
}

void FilesPanel::paint (torq::Graphics& g)
{
    g.fillAll (Theme::base);

    if (files.size() == 1 && ! files.documentAt (0).hasAudio())
    {
        g.setColour (Theme::dimText);
        g.setFont (torq::FontOptions (13.0f));
        g.drawFittedText ("No files open. Open some with File > Open, or drop them on the editor.", list.getBounds().reduced (6), torq::Justification::centredTop, 3);
    }
}

void FilesPanel::paintListBoxItem (int row, torq::Graphics& g, int width, int height, bool)
{
    if (! torq::isPositiveAndBelow (row, files.size()) || (files.size() == 1 && ! files.documentAt (0).hasAudio()))
        return;

    const auto isActive = row == files.getActiveIndex();
    const auto& doc = files.documentAt (row);
    auto r = torq::Rectangle<int> (width, height).reduced (0, 2);

    g.setColour (isActive ? Theme::accentDeep : Theme::raised);
    g.fillRoundedRectangle (r.toFloat(), 4.0f);

    if (isActive)
    {
        g.setColour (Theme::accent);
        g.fillRect (r.removeFromLeft (3));
    }
    else
    {
        r.removeFromLeft (3);
    }

    r.removeFromLeft (8);
    r.removeFromRight (30);
    const auto unsaved = doc.isDirty() && doc.hasAudio();
    g.setColour (isActive ? Theme::textStrong : Theme::text);
    g.setFont (torq::FontOptions (14.0f, isActive ? torq::Font::bold : torq::Font::plain));
    g.drawText (files.nameAt (row) + (unsaved ? torq::String (" " + torq::String::charToString (0x2022)) : torq::String()),
                r.removeFromTop (r.getHeight() / 2 + 1), torq::Justification::bottomLeft, true);

    g.setColour (Theme::dimText);
    g.setFont (torq::FontOptions (12.0f));
    g.drawText (describeRow (row).fromFirstOccurrenceOf (" - ", false, false), r, torq::Justification::topLeft, true);

    const auto c = closeBounds (width).toFloat().reduced (5.0f);
    g.setColour (Theme::dimText);
    g.drawLine ({ c.getTopLeft(), c.getBottomRight() }, 1.4f);
    g.drawLine ({ c.getTopRight(), c.getBottomLeft() }, 1.4f);
}

void FilesPanel::listBoxItemClicked (int row, const torq::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        torq::PopupMenu menu;
        menu.addItem ("Show in Editor", [this, row] { clickRow (row, false); });
        menu.addItem ("Close " + files.nameAt (row), [this, row] { clickRow (row, true); });
        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());
        return;
    }

    clickRow (row, closeBounds (list.getVisibleRowWidth()).contains (e.getPosition()));
}

void FilesPanel::changeListenerCallback (torq::ChangeBroadcaster*)
{
    list.updateContent();
    list.repaint();
    repaint();
}

//==============================================================================
FileTabs::FileTabs (OpenFiles& f) : files (f)
{
    files.addChangeListener (this);
}

FileTabs::~FileTabs()
{
    files.removeChangeListener (this);
}

bool FileTabs::hasTabs() const
{
    return files.size() > 1 || files.documentAt (0).hasAudio() || files.documentAt (0).getFile() != torq::File();
}

int FileTabs::tabWidth (int index) const
{
    // Each wants room for its name and its ×; when they don't all fit, they share the width.
    const auto wanted = [this] (int i)
    {
        const auto name = files.nameAt (i) + " *";
        return torq::jlimit (narrowest, widest,
                             torq::GlyphArrangement::getStringWidthInt (torq::Font (torq::FontOptions (12.0f)), name) + 38);
    };

    auto total = 0;

    for (int i = 0; i < files.size(); ++i)
        total += wanted (i);

    if (total <= getWidth())
        return wanted (index);

    return torq::jmax (narrowest / 2, getWidth() / torq::jmax (1, files.size()));
}

torq::Rectangle<int> FileTabs::getTabBounds (int index) const
{
    if (! torq::isPositiveAndBelow (index, files.size()))
        return {};

    auto x = 0;

    for (int i = 0; i < index; ++i)
        x += tabWidth (i);

    return { x, 0, tabWidth (index), getHeight() };
}

torq::Rectangle<int> FileTabs::getCloseBounds (int index) const
{
    const auto tab = getTabBounds (index);
    return tab.isEmpty() ? tab : torq::Rectangle<int> (tab.getRight() - 20, tab.getCentreY() - 7, 14, 14);
}

int FileTabs::tabAt (torq::Point<int> p) const
{
    for (int i = 0; i < files.size(); ++i)
        if (getTabBounds (i).contains (p))
            return i;

    return -1;
}

void FileTabs::paint (torq::Graphics& g)
{
    g.fillAll (Theme::surface);

    if (! hasTabs())
        return;

    for (int i = 0; i < files.size(); ++i)
    {
        const auto tab = getTabBounds (i);
        const auto active = i == files.getActiveIndex();
        const auto& doc = files.documentAt (i);
        const auto unsaved = doc.isDirty() && doc.hasAudio();

        g.setColour (active ? Theme::base : i == hovered ? Theme::hover : Theme::raised);
        g.fillRect (tab.withTrimmedRight (1));

        if (active)
        {
            g.setColour (Theme::accent);
            g.fillRect (tab.withHeight (2).withTrimmedRight (1));
        }

        auto text = tab.withTrimmedLeft (10).withTrimmedRight (24);
        g.setColour (active ? Theme::textStrong : Theme::dimText);
        g.setFont (torq::FontOptions (12.0f, active ? torq::Font::bold : torq::Font::plain));
        g.drawText (files.nameAt (i), text, torq::Justification::centredLeft, true);

        // The ×, or a dot in its place while unsaved and not under the mouse.
        const auto c = getCloseBounds (i).toFloat();

        if (unsaved && i != hovered)
        {
            g.setColour (active ? Theme::text : Theme::dimText);
            g.fillEllipse (c.withSizeKeepingCentre (7.0f, 7.0f));
        }
        else if (active || i == hovered)
        {
            const auto x = c.reduced (4.0f);
            g.setColour (Theme::dimText);
            g.drawLine ({ x.getTopLeft(), x.getBottomRight() }, 1.4f);
            g.drawLine ({ x.getTopRight(), x.getBottomLeft() }, 1.4f);
        }
    }

    g.setColour (Theme::line);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
}

void FileTabs::mouseDown (const torq::MouseEvent& e)
{
    pressed = tabAt (e.getPosition());
    pressedClose = pressed >= 0 && getCloseBounds (pressed).contains (e.getPosition());

    if (pressed < 0)
        return;

    if (e.mods.isPopupMenu())
    {
        const auto index = std::exchange (pressed, -1);
        torq::PopupMenu menu;
        menu.addItem ("Close " + files.nameAt (index), [this, index] { if (onClose != nullptr) onClose (index); });
        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());
        return;
    }

    // A tab is shown as it is pressed; its × closes it when released over it.
    if (! pressedClose && onChoose != nullptr)
        onChoose (pressed);
}

void FileTabs::mouseUp (const torq::MouseEvent& e)
{
    const auto index = std::exchange (pressed, -1);

    if (index >= 0 && pressedClose && getCloseBounds (index).contains (e.getPosition()) && onClose != nullptr)
        onClose (index);
}

void FileTabs::mouseMove (const torq::MouseEvent& e)
{
    if (const auto over = tabAt (e.getPosition()); over != hovered)
    {
        hovered = over;
        setTooltip (over >= 0 ? files.documentAt (over).getFile().getFullPathName() : torq::String());
        repaint();
    }
}

void FileTabs::mouseExit (const torq::MouseEvent&)
{
    hovered = -1;
    repaint();
}

void FileTabs::changeListenerCallback (torq::ChangeBroadcaster*)
{
    repaint();

    if (auto* parent = getParentComponent())
        parent->resized();   // the tabs come and go with the files
}
