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
    auto r = getLocalBounds().toFloat().reduced (1.5f);
    const auto on = getToggleState();
    const auto light = Theme::current().light;
    const auto enabled = isEnabled();
    const auto alpha = enabled ? 1.0f : 0.42f;
    const auto cr = 4.5f;

    if (on && enabled && ! light)
    {
        g.setColour (onColour.withAlpha (highlighted ? 0.30f : 0.20f));
        g.fillRoundedRectangle (r.expanded (1.0f), cr + 1.0f);
    }

    auto baseFill = on ? onColour.withMultipliedBrightness (light ? 0.88f : 0.62f)
                       : (down ? Theme::raised.darker (light ? 0.06f : 0.12f)
                               : highlighted ? Theme::hover
                                             : Theme::raised);
    baseFill = baseFill.withMultipliedAlpha (alpha);

    const auto topCol = down ? baseFill.darker (0.06f) : baseFill.brighter (on ? 0.16f : (light ? 0.08f : 0.08f));
    const auto botCol = down ? baseFill.brighter (0.04f) : baseFill.darker (on ? 0.22f : (light ? 0.06f : 0.14f));
    g.setGradientFill (torq::ColourGradient (topCol, 0.0f, r.getY(), botCol, 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, cr);

    if (! down)
    {
        g.setColour (torq::Colours::white.withAlpha ((on ? 0.24f : (light ? 0.65f : 0.09f)) * alpha));
        g.drawHorizontalLine ((int) std::round (r.getY() + 1.0f), r.getX() + cr, r.getRight() - cr);
    }
    else
    {
        g.setColour (torq::Colours::black.withAlpha ((light ? 0.12f : 0.35f) * alpha));
        g.drawHorizontalLine ((int) std::round (r.getY() + 1.0f), r.getX() + cr, r.getRight() - cr);
    }

    const auto rim = on ? onColour.brighter (light ? 0.0f : 0.25f)
                        : highlighted ? Theme::lineStrong.brighter (0.18f)
                                      : (light ? Theme::lineStrong : Theme::line.interpolatedWith (Theme::lineStrong, 0.65f));
    g.setColour (rim.withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (r, cr, 1.0f);

    const auto side = torq::jmin (r.getWidth(), r.getHeight()) * 0.50f;
    const auto square = r.withSizeKeepingCentre (side, side);
    auto colour = on ? torq::Colours::white : tintedWhenOff ? onColour.withAlpha (highlighted ? 1.0f : 0.88f) : Theme::text;

    if (! enabled)
        colour = colour.withAlpha (0.35f);

    if (on && enabled && ! light)
    {
        g.setColour (torq::Colours::white.withAlpha (0.20f));
        g.fillPath (icon, torq::AffineTransform::scale (square.getWidth() + 1.5f, square.getHeight() + 1.5f)
                              .translated (square.getX() - 0.75f, square.getY() - 0.75f));
    }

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

    if (time != timeText || recording != showingRecording || playing != showingPlaying)
    {
        timeText = time;
        showingPlaying = playing;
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
    const auto light = Theme::current().light;

    // Unified recessed Console Precision transport deck behind all buttons and OLED readout.
    const auto deck = getLocalBounds().toFloat();
    g.setColour ((light ? Theme::base.darker (0.04f) : Theme::inset.brighter (0.03f)).withAlpha (0.92f));
    g.fillRoundedRectangle (deck, 6.5f);
    g.setColour (torq::Colours::white.withAlpha (light ? 0.50f : 0.04f));
    g.drawHorizontalLine ((int) std::round (deck.getY() + 1.0f), deck.getX() + 6.0f, deck.getRight() - 6.0f);
    g.setColour (Theme::line.withAlpha (light ? 0.80f : 0.90f));
    g.drawRoundedRectangle (deck.reduced (0.5f), 6.5f, 1.0f);

    // Subtle divider rules separating transport, pattern mode, OLED clock, and zoom bays.
    const auto drawBay = [&] (const torq::OwnedArray<IconButton>& group)
    {
        if (group.isEmpty())
            return;

        auto bay = group.getFirst()->getBounds().getUnion (group.getLast()->getBounds()).toFloat();
        g.setColour ((light ? Theme::raised.withAlpha (0.55f) : Theme::surface.withAlpha (0.70f)));
        g.fillRoundedRectangle (bay, 5.0f);
    };

    drawBay (transport);
    drawBay (zoom);

    // Recessed studio OLED time readout; glows red while recording.
    const auto r = timeArea.toFloat();

    if (showingRecording && ! light)
    {
        g.setColour (Theme::danger.withAlpha (0.22f));
        g.fillRoundedRectangle (r.expanded (1.0f), 6.0f);
    }

    g.setColour (light ? Theme::inset : Theme::inset.darker (0.28f));
    g.fillRoundedRectangle (r, 5.5f);

    // Subtle inner top shadow + faint upper glass glint on dark themes.
    g.setGradientFill (torq::ColourGradient (torq::Colours::black.withAlpha (light ? 0.08f : 0.45f), 0.0f, r.getY(),
                                             torq::Colours::transparentBlack, 0.0f, r.getY() + 5.0f, false));
    g.fillRoundedRectangle (r.withHeight (torq::jmin (5.0f, r.getHeight())), 5.5f);

    if (! light)
    {
        g.setGradientFill (torq::ColourGradient (torq::Colours::white.withAlpha (0.045f), 0.0f, r.getY() + 1.0f,
                                                 torq::Colours::transparentWhite, 0.0f, r.getCentreY(), false));
        g.fillRoundedRectangle (r.reduced (1.0f).withHeight (r.getHeight() * 0.45f), 4.5f);
    }

    // Status LED on the left side of the readout.
    const auto led = torq::Rectangle<float> (5.5f, 5.5f).withCentre ({ r.getX() + 11.0f, r.getCentreY() });

    if (showingRecording)
    {
        g.setColour (Theme::danger.withAlpha (0.38f));
        g.fillEllipse (led.expanded (2.5f));
        g.setColour (Theme::danger);
        g.fillEllipse (led);
    }
    else if (showingPlaying)
    {
        g.setColour (Theme::good.withAlpha (0.36f));
        g.fillEllipse (led.expanded (2.2f));
        g.setColour (Theme::good);
        g.fillEllipse (led);
    }
    else
    {
        g.setColour (Theme::lineStrong.withAlpha (0.55f));
        g.fillEllipse (led);
    }

    g.setColour (showingRecording ? Theme::danger : (light ? Theme::lineStrong : Theme::lineStrong.withAlpha (0.85f)));
    g.drawRoundedRectangle (r.reduced (0.5f), 5.5f, 1.0f);

    g.setColour (showingRecording ? torq::Colour (0xffff7a7e) : Theme::accentLight);
    const auto compactTime = timeArea.getWidth() < 120;
    g.setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), r.getHeight() * (compactTime ? 0.50f : 0.60f), torq::Font::bold));
    g.drawFittedText (timeText, timeArea.withTrimmedLeft (compactTime ? 14 : 18).withTrimmedRight (compactTime ? 4 : 8), torq::Justification::centred, 1, 0.78f);
}

void Bar::resized()
{
    auto r = getLocalBounds();
    const auto fullW = r.getWidth();
    const bool compact = fullW < getIdealWidth();

    if (! compact)
    {
        const auto side = r.getHeight();

        for (auto* b : transport)
        {
            b->setVisible (true);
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
            b->setVisible (true);
            b->setBounds (r.removeFromLeft (side));
            r.removeFromLeft (4);
        }
        return;
    }

    // Compact layout (narrow Split View / Stage Manager): keep all transport buttons,
    // SONG/PAT toggle, Time LCD, and zoom controls visible without overflow.
    const auto side = torq::jlimit (22, r.getHeight(), fullW < 400 ? 23 : 26);
    const auto gap  = fullW < 460 ? 2 : 3;
    const auto patW = (patternButton != nullptr && patternButton->isVisible()) ? (fullW < 450 ? 46 : 48) : 0;
    const auto showAllZoom = fullW >= 460;
    const int zoomSlots = showAllZoom ? zoom.size() : torq::jmin (3, zoom.size());
    const int neededButtons = transport.size() * (side + gap) + (patW > 0 ? patW + gap * 2 : 0) + zoomSlots * (side + gap) + 12;
    const int lcdW = torq::jlimit (76, timeWidth, fullW - neededButtons);
    const int yOff = (r.getHeight() - side) / 2;

    for (auto* b : transport)
    {
        b->setVisible (true);
        b->setBounds (r.removeFromLeft (side).withY (yOff).withHeight (side));
        r.removeFromLeft (gap);
    }

    if (patternButton != nullptr)
    {
        if (patW > 0)
        {
            r.removeFromLeft (gap);
            patternButton->setBounds (r.removeFromLeft (patW).withY (yOff).withHeight (side));
            r.removeFromLeft (gap);
        }
        else
        {
            patternButton->setBounds ({});
        }
    }

    r.removeFromLeft (4);
    timeArea = r.removeFromLeft (torq::jmax (64, lcdW)).withY (yOff).withHeight (side);
    r.removeFromLeft (4);

    for (int i = 0; i < zoom.size(); ++i)
    {
        auto* b = zoom[i];
        // On ultra-narrow portrait (< 460 pt), keep Zoom In, Zoom Out, and Zoom Fit (drop Zoom Selection index 2).
        const bool keep = showAllZoom || i != 2;
        b->setVisible (keep);
        if (keep)
        {
            b->setBounds (r.removeFromLeft (side).withY (yOff).withHeight (side));
            r.removeFromLeft (gap);
        }
        else
        {
            b->setBounds ({});
        }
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
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const auto light = Theme::current().light;
    g.setGradientFill (torq::ColourGradient (Theme::surface.brighter (light ? 0.02f : 0.04f), 0.0f, r.getY(),
                                             Theme::surface.darker (light ? 0.02f : 0.05f), 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (torq::Colours::white.withAlpha (light ? 0.55f : 0.06f));
    g.drawHorizontalLine ((int) std::round (r.getY() + 1.0f), r.getX() + 5.0f, r.getRight() - 5.0f);
    g.setColour (Theme::line);
    g.drawRoundedRectangle (r, 5.0f, 1.0f);

    auto area = getLocalBounds().reduced (6, 3);
    const auto rowHeight = area.getHeight() / 3;
    auto header = area.removeFromTop (rowHeight);
    const auto labelWidth = area.getWidth() < 220 ? 50 : (area.getWidth() < 275 ? 58 : 72);
    const auto columnWidth = (area.getWidth() - labelWidth) / 3;
    g.setFont (torq::FontOptions (columnWidth < 56 ? 8.5f : (columnWidth < 66 ? 9.5f : 10.5f), torq::Font::bold));
    g.setColour (Theme::dimText);
    header.removeFromLeft (labelWidth);

    const char* colHeaders[] = { "START", "END", columnWidth < 62 ? "DUR" : "DURATION" };
    for (int i = 0; i < 3; ++i)
        g.drawFittedText (colHeaders[i], header.removeFromLeft (columnWidth).reduced (2, 0), torq::Justification::centredRight, 1, 0.8f);

    g.setColour (Theme::line.withAlpha (0.65f));
    g.drawHorizontalLine (header.getBottom(), (float) area.getX(), (float) area.getRight());

    const char* rowNames[] = { "Selection", "View" };
    const float rowLabelFont = area.getWidth() < 220 ? 10.5f : 12.0f;
    const float cellFont = columnWidth < 52 ? 8.0f : (columnWidth < 60 ? 9.0f : (columnWidth < 68 ? 10.5f : 12.0f));

    for (int row = 0; row < 2; ++row)
    {
        auto line = area.removeFromTop (rowHeight);
        if (row == 0)
        {
            g.setColour (Theme::accent);
            g.fillRoundedRectangle ((float) line.getX(), (float) line.getCentreY() - 5.0f, 2.5f, 10.0f, 1.25f);
        }
        g.setFont (torq::FontOptions (rowLabelFont, row == 0 ? torq::Font::bold : torq::Font::plain));
        g.setColour (row == 0 ? Theme::textStrong : Theme::dimText);
        g.drawFittedText (rowNames[row], line.removeFromLeft (labelWidth).withTrimmedLeft (row == 0 ? 6 : 0).withTrimmedRight (2), torq::Justification::centredLeft, 1, 0.85f);
        g.setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), cellFont, torq::Font::plain));
        g.setColour (row == 0 ? Theme::accentLight : Theme::text);

        for (size_t column = 0; column < 3; ++column)
            g.drawFittedText (cells[(size_t) row][column], line.removeFromLeft (columnWidth).reduced (2, 0), torq::Justification::centredRight, 1, 0.72f);
    }
}

void SelectionPanel::mouseUp (const torq::MouseEvent& e)
{
    if (onClick != nullptr && getLocalBounds().contains (e.getPosition()))
        onClick();
}
}
