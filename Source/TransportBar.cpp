#include "TransportBar.h"
#include "Theme.h"
#include "TimeFormat.h"

namespace TransportBar
{
torq::String tooltipFor (torq::ApplicationCommandManager& commands, int id)
{
    const auto* info = commands.getCommandForID (id);

    if (info == nullptr)
        return {};

    torq::StringArray keys;

    for (auto& k : commands.getKeyMappings()->getKeyPressesAssignedToCommand (id))
        keys.add (k.getTextDescriptionWithIcons());

    return info->shortName + (keys.isEmpty() ? torq::String() : " (" + keys.joinIntoString (", ") + ")");
}

//==============================================================================
namespace Icons
{
    namespace
    {
        torq::Path triangle (float left, float right, bool pointsRight)
        {
            torq::Path p;

            if (pointsRight)
                p.addTriangle (left, 0.15f, left, 0.85f, right, 0.5f);
            else
                p.addTriangle (right, 0.15f, right, 0.85f, left, 0.5f);

            return p;
        }

        /** A magnifier: its lens and handle, with the sign (or frame) drawn by the caller. */
        torq::Path magnifier()
        {
            torq::Path p;
            p.addEllipse (0.08f, 0.08f, 0.6f, 0.6f);
            torq::Path inner;
            inner.addEllipse (0.17f, 0.17f, 0.42f, 0.42f);
            p.addPath (inner);
            p.setUsingNonZeroWinding (false);
            torq::Path handle;
            handle.addRoundedRectangle (-0.06f, 0.0f, 0.12f, 0.36f, 0.05f);
            p.addPath (handle, torq::AffineTransform::rotation (-torq::MathConstants<float>::pi / 4.0f).translated (0.62f, 0.62f));
            return p;
        }
    }

    torq::Path goToStart()
    {
        auto p = triangle (0.3f, 0.85f, false);
        p.addRectangle (0.15f, 0.15f, 0.12f, 0.7f);
        return p;
    }

    torq::Path goToEnd()
    {
        auto p = triangle (0.15f, 0.7f, true);
        p.addRectangle (0.73f, 0.15f, 0.12f, 0.7f);
        return p;
    }

    torq::Path play()                { return triangle (0.22f, 0.88f, true); }

    torq::Path pause()
    {
        torq::Path p;
        p.addRectangle (0.2f, 0.15f, 0.2f, 0.7f);
        p.addRectangle (0.6f, 0.15f, 0.2f, 0.7f);
        return p;
    }

    torq::Path stop()
    {
        torq::Path p;
        p.addRectangle (0.2f, 0.2f, 0.6f, 0.6f);
        return p;
    }

    torq::Path record()
    {
        torq::Path p;
        p.addEllipse (0.18f, 0.18f, 0.64f, 0.64f);
        return p;
    }

    torq::Path loop()
    {
        // Two arcs chasing each other round, each ending in an arrowhead.
        torq::Path arcs;
        arcs.addCentredArc (0.5f, 0.5f, 0.32f, 0.32f, 0.0f, 0.35f, 2.8f, true);
        arcs.addCentredArc (0.5f, 0.5f, 0.32f, 0.32f, 0.0f, 3.5f, 5.95f, true);
        torq::Path p;
        torq::PathStrokeType (0.11f).createStrokedPath (p, arcs);
        p.addTriangle (0.62f, 0.66f, 0.92f, 0.62f, 0.78f, 0.9f);
        p.addTriangle (0.38f, 0.34f, 0.08f, 0.38f, 0.22f, 0.1f);
        return p;
    }

    torq::Path zoomIn()
    {
        auto p = magnifier();
        p.addRectangle (0.24f, 0.345f, 0.28f, 0.07f);
        p.addRectangle (0.345f, 0.24f, 0.07f, 0.28f);
        return p;
    }

    torq::Path zoomOut()
    {
        auto p = magnifier();
        p.addRectangle (0.24f, 0.345f, 0.28f, 0.07f);
        return p;
    }

    torq::Path zoomSelection()
    {
        // A span between two bars, arrows out to them.
        torq::Path p;
        p.addRectangle (0.08f, 0.15f, 0.08f, 0.7f);
        p.addRectangle (0.84f, 0.15f, 0.08f, 0.7f);
        p.addRectangle (0.3f, 0.46f, 0.4f, 0.08f);
        p.addTriangle (0.2f, 0.5f, 0.36f, 0.36f, 0.36f, 0.64f);
        p.addTriangle (0.8f, 0.5f, 0.64f, 0.36f, 0.64f, 0.64f);
        return p;
    }

    torq::Path zoomFit()
    {
        // Four corners of a frame, for "everything".
        torq::Path p;
        const float t = 0.08f, l = 0.28f;

        for (auto [x, y, dx, dy] : { std::tuple { 0.12f, 0.15f, 1.0f, 1.0f }, std::tuple { 0.88f, 0.15f, -1.0f, 1.0f },
                                     std::tuple { 0.12f, 0.85f, 1.0f, -1.0f }, std::tuple { 0.88f, 0.85f, -1.0f, -1.0f } })
        {
            p.addRectangle (torq::Rectangle<float> (torq::Point<float> (x, y), torq::Point<float> (x + dx * l, y + dy * t)));
            p.addRectangle (torq::Rectangle<float> (torq::Point<float> (x, y), torq::Point<float> (x + dx * t, y + dy * l)));
        }

        return p;
    }
}

//==============================================================================
IconButton::IconButton (const torq::String& name, torq::Path i, torq::Colour on)
    : Button (name), onColour (on), icon (std::move (i))
{
}

void IconButton::setIcon (torq::Path p)
{
    icon = std::move (p);
    repaint();
}

void IconButton::paintButton (torq::Graphics& g, bool highlighted, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    const auto on = getToggleState();
    auto fill = Theme::line;

    if (on)
        fill = onColour.withMultipliedBrightness (0.55f);
    else if (down)
        fill = fill.brighter (0.25f);
    else if (highlighted)
        fill = fill.brighter (0.12f);

    g.setColour (fill);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (Theme::lineStrong);
    g.drawRoundedRectangle (r, 5.0f, 1.0f);

    const auto side = torq::jmin (r.getWidth(), r.getHeight()) * 0.52f;
    const auto square = r.withSizeKeepingCentre (side, side);
    // White on the coloured fill of a button that is on; otherwise the theme's text.
    auto colour = on ? torq::Colours::white : tintedWhenOff ? onColour : Theme::text;

    if (! isEnabled())
        colour = colour.withAlpha (0.35f);

    g.setColour (colour);
    g.fillPath (icon, torq::AffineTransform::scale (square.getWidth(), square.getHeight()).translated (square.getX(), square.getY()));
}

//==============================================================================
Bar::Bar (torq::ApplicationCommandManager& c, Commands commandIds) : commands (c), ids (commandIds)
{
    const auto plain = torq::Colours::transparentBlack;
    const auto add = [this] (torq::OwnedArray<IconButton>& group, int id, torq::Path icon, torq::Colour on)
    {
        auto* b = group.add (new IconButton (commands.getNameOfCommand (id), std::move (icon), on));
        b->setComponentID (torq::String (id));
        b->onClick = [this, id] { commands.invokeDirectly (id, true); };
        addAndMakeVisible (b);
    };

    add (transport, ids.goToStart, Icons::goToStart(), plain);
    add (transport, ids.playPause, Icons::play(), Theme::good);
    add (transport, ids.stop, Icons::stop(), plain);
    add (transport, ids.record, Icons::record(), Theme::danger);
    add (transport, ids.loop, Icons::loop(), Theme::accent);
    add (transport, ids.goToEnd, Icons::goToEnd(), plain);
    add (zoom, ids.zoomIn, Icons::zoomIn(), plain);
    add (zoom, ids.zoomOut, Icons::zoomOut(), plain);
    add (zoom, ids.zoomSelection, Icons::zoomSelection(), plain);
    add (zoom, ids.zoomFit, Icons::zoomFit(), plain);

    // Play and Record show their colour on the icon while off; the rest light up only when on.
    getButton (ids.playPause).tintedWhenOff = true;
    getButton (ids.record).tintedWhenOff = true;

    if (ids.patternMode != 0)
    {
        patternButton = std::make_unique<torq::TextButton> ("SONG");
        patternButton->setComponentID (torq::String (ids.patternMode));
        patternButton->onClick = [this] { commands.invokeDirectly (ids.patternMode, true); };
        addAndMakeVisible (*patternButton);
    }

    commands.getKeyMappings()->addChangeListener (this);
    refreshTooltips();
    update (false, false, false, "0:00.000", false);
}

Bar::~Bar()
{
    commands.getKeyMappings()->removeChangeListener (this);
}

IconButton& Bar::getButton (int id)
{
    for (auto* group : { &transport, &zoom })
        for (auto* b : *group)
            if (b->getComponentID() == torq::String (id))
                return *b;

    jassertfalse;
    return *transport.getFirst();
}

void Bar::refreshTooltips()
{
    for (auto* group : { &transport, &zoom })
        for (auto* b : *group)
            b->setTooltip (tooltipFor (commands, b->getComponentID().getIntValue()));

    if (patternButton != nullptr)
        patternButton->setTooltip (tooltipFor (commands, ids.patternMode)
                                   + " (PAT loops the active Pattern Editor pattern; SONG plays the full Multitrack arrangement)");
}

void Bar::update (bool playing, bool recording, bool looping, const torq::String& time, bool patternModeOn)
{
    auto& play = getButton (ids.playPause);

    if (play.getToggleState() != playing)
    {
        play.setIcon (playing ? Icons::pause() : Icons::play());
        play.setToggleState (playing, torq::dontSendNotification);
    }

    getButton (ids.record).setToggleState (recording, torq::dontSendNotification);
    getButton (ids.loop).setToggleState (looping, torq::dontSendNotification);

    // Each button as usable as its menu item is now.
    for (auto* group : { &transport, &zoom })
    {
        for (auto* b : *group)
        {
            const auto id = b->getComponentID().getIntValue();
            torq::ApplicationCommandInfo info (id);
            const auto* target = commands.getTargetForCommand (id, info);
            b->setEnabled (target != nullptr && (info.flags & torq::ApplicationCommandInfo::isDisabled) == 0);
        }
    }

    if (patternButton != nullptr)
    {
        torq::ApplicationCommandInfo info (ids.patternMode);
        const auto* target = commands.getTargetForCommand (ids.patternMode, info);
        const bool enabled = target != nullptr && (info.flags & torq::ApplicationCommandInfo::isDisabled) == 0;
        patternButton->setEnabled (enabled);

        if (showingPatternMode != patternModeOn || patternButton->getButtonText() != (patternModeOn ? "PAT" : "SONG"))
        {
            showingPatternMode = patternModeOn;
            patternButton->setButtonText (patternModeOn ? "PAT" : "SONG");
        }

        const auto wantBg = patternModeOn ? Theme::brandOrange() : Theme::line;
        const auto wantFg = patternModeOn ? torq::Colours::white : Theme::text;

        if (! patternButton->isColourSpecified (torq::TextButton::buttonColourId)
            || patternButton->findColour (torq::TextButton::buttonColourId) != wantBg)
            patternButton->setColour (torq::TextButton::buttonColourId, wantBg);

        if (! patternButton->isColourSpecified (torq::TextButton::textColourOffId)
            || patternButton->findColour (torq::TextButton::textColourOffId) != wantFg)
            patternButton->setColour (torq::TextButton::textColourOffId, wantFg);
    }

    if (time != timeText || recording != showingRecording)
    {
        timeText = time;
        showingRecording = recording;
        repaint (timeArea);
    }
}

int Bar::getIdealWidth() const
{
    return (transport.size() + zoom.size()) * (height + 4) + (patternButton != nullptr ? 56 : 0) + 8 + timeWidth + 12;
}

void Bar::paint (torq::Graphics& g)
{
    // The time, large, in a panel of its own; red while recording.
    const auto r = timeArea.toFloat();
    g.setColour (Theme::inset);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (showingRecording ? Theme::danger : Theme::lineStrong);
    g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
    g.setColour (showingRecording ? torq::Colour (0xffff7a7e) : Theme::accentLight);
    g.setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), r.getHeight() * 0.62f, torq::Font::plain));
    g.drawText (timeText, timeArea.reduced (8, 0), torq::Justification::centred, false);
}

void Bar::resized()
{
    auto r = getLocalBounds();
    const auto side = r.getHeight();

    for (auto* b : transport)
    {
        b->setBounds (r.removeFromLeft (side));
        r.removeFromLeft (4);
    }

    if (patternButton != nullptr)
    {
        r.removeFromLeft (4);
        patternButton->setBounds (r.removeFromLeft (48));
        r.removeFromLeft (4);
    }

    r.removeFromLeft (8);
    timeArea = r.removeFromLeft (timeWidth);
    r.removeFromLeft (12);

    for (auto* b : zoom)
    {
        b->setBounds (r.removeFromLeft (side));
        r.removeFromLeft (4);
    }
}

//==============================================================================
SelectionPanel::SelectionPanel()
{
    set ({}, {}, 0.0);
    setMouseCursor (torq::MouseCursor::PointingHandCursor);
    setTooltip ("Click to set the selection by its times");
}

torq::String SelectionPanel::format (torq::int64 frames, double rate)
{
    return TimeFormat::format (frames, rate);
}

void SelectionPanel::set (torq::Range<torq::int64> selection, torq::Range<torq::int64> view, double rate, const TimeFormat::Timecode& timecode)
{
    std::array<std::array<torq::String, 3>, 2> next;
    const std::array<torq::Range<torq::int64>, 2> ranges { selection, view };

    for (size_t row = 0; row < 2; ++row)
    {
        const auto& range = ranges[row];
        const auto shown = ! range.isEmpty() && rate > 0.0;
        next[row] = { shown ? TimeFormat::format (range.getStart(), rate, timecode) : "-", shown ? TimeFormat::format (range.getEnd(), rate, timecode) : "-",
                      shown ? TimeFormat::format (range.getLength(), rate, timecode.withoutStart()) : "-" };
    }

    if (next != cells)
    {
        cells = next;
        repaint();
    }
}

void SelectionPanel::paint (torq::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (Theme::raised);
    g.fillRoundedRectangle (r, 4.0f);

    auto area = getLocalBounds().reduced (8, 2);
    const auto rowHeight = area.getHeight() / 3;
    auto header = area.removeFromTop (rowHeight);
    const auto labelWidth = 70;
    const auto columnWidth = (area.getWidth() - labelWidth) / 3;
    g.setFont (torq::FontOptions (11.0f));
    g.setColour (Theme::dimText);
    header.removeFromLeft (labelWidth);

    for (auto name : { "Start", "End", "Duration" })
        g.drawText (name, header.removeFromLeft (columnWidth), torq::Justification::centredRight, false);

    const char* rowNames[] = { "Selection", "View" };

    for (int row = 0; row < 2; ++row)
    {
        auto line = area.removeFromTop (rowHeight);
        g.setFont (torq::FontOptions (12.0f));
        g.setColour (Theme::text);
        g.drawText (rowNames[row], line.removeFromLeft (labelWidth), torq::Justification::centredLeft, false);
        g.setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 12.0f, torq::Font::plain));
        g.setColour (row == 0 ? Theme::accentLight : Theme::text);

        for (size_t column = 0; column < 3; ++column)
            g.drawText (cells[(size_t) row][column], line.removeFromLeft (columnWidth), torq::Justification::centredRight, false);
    }
}

void SelectionPanel::mouseUp (const torq::MouseEvent& e)
{
    if (onClick != nullptr && getLocalBounds().contains (e.getPosition()))
        onClick();
}
}
