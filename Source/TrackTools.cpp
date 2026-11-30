#include "TrackTools.h"
#include "Theme.h"
#include "Metronome.h"
#include "TimeFormat.h"

using Tool = MultitrackView::Tool;

class TrackTools::ToolButton final : public torq::Button
{
public:
    ToolButton (Tool t, int commandId) : torq::Button ({}), tool (t)
    {
        setComponentID (torq::String (commandId));
        setClickingTogglesState (false);
    }

    void paintButton (torq::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced (1.0f);
        const auto on = getToggleState();

        if (on || highlighted || down)
        {
            g.setColour (on ? Theme::accentDeep : Theme::hover);
            g.fillRoundedRectangle (r, 3.0f);
        }

        const auto ink = ! isEnabled() ? Theme::faintText : on ? Theme::textStrong : Theme::text;
        g.setColour (ink);
        const auto box = torq::Rectangle<float> (16.0f, 16.0f).withCentre (r.getCentre());
        const auto stroke = torq::PathStrokeType (1.5f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded);

        switch (tool)
        {
            case Tool::select:
            {
                // A pointer: an arrowhead with its tail.
                torq::Path arrow;
                arrow.startNewSubPath (box.getX() + 3.0f, box.getY() + 1.5f);
                arrow.lineTo (box.getX() + 3.0f, box.getBottom() - 3.5f);
                arrow.lineTo (box.getX() + 6.5f, box.getBottom() - 6.5f);
                arrow.lineTo (box.getX() + 9.0f, box.getBottom() - 1.0f);
                arrow.lineTo (box.getX() + 11.0f, box.getBottom() - 2.0f);
                arrow.lineTo (box.getX() + 8.5f, box.getBottom() - 7.5f);
                arrow.lineTo (box.getRight() - 3.0f, box.getBottom() - 7.5f);
                arrow.closeSubPath();
                g.fillPath (arrow);
                break;
            }

            case Tool::draw:
            {
                // A pencil, slanted, its tip at the bottom left.
                const auto centre = box.getCentre();
                const auto turn = torq::AffineTransform::rotation (torq::MathConstants<float>::pi / 4.0f, centre.x, centre.y);
                torq::Path body;
                body.addRoundedRectangle (torq::Rectangle<float> (5.0f, 11.0f).withCentre ({ centre.x, centre.y - 1.5f }), 1.0f);
                g.fillPath (body, turn);
                torq::Path tip;
                tip.addTriangle (centre.x - 2.5f, centre.y + 4.5f, centre.x + 2.5f, centre.y + 4.5f, centre.x, centre.y + 8.0f);
                g.fillPath (tip, turn);
                break;
            }

            case Tool::split:
            {
                // Scissors: two blades crossing, their rings below.
                torq::Path blades;
                blades.startNewSubPath (box.getX() + 4.0f, box.getBottom() - 4.0f);
                blades.lineTo (box.getRight() - 3.0f, box.getY() + 1.5f);
                blades.startNewSubPath (box.getRight() - 4.0f, box.getBottom() - 4.0f);
                blades.lineTo (box.getX() + 3.0f, box.getY() + 1.5f);
                g.strokePath (blades, stroke);
                g.drawEllipse (box.getX() + 1.0f, box.getBottom() - 5.5f, 5.0f, 5.0f, 1.5f);
                g.drawEllipse (box.getRight() - 6.0f, box.getBottom() - 5.5f, 5.0f, 5.0f, 1.5f);
                break;
            }

            case Tool::stretch:
            {
                // A two-headed arrow between two bars.
                const auto y = box.getCentreY();
                torq::Path arrows;
                arrows.startNewSubPath (box.getX() + 3.5f, y);
                arrows.lineTo (box.getRight() - 3.5f, y);
                arrows.startNewSubPath (box.getX() + 6.5f, y - 3.0f);
                arrows.lineTo (box.getX() + 3.5f, y);
                arrows.lineTo (box.getX() + 6.5f, y + 3.0f);
                arrows.startNewSubPath (box.getRight() - 6.5f, y - 3.0f);
                arrows.lineTo (box.getRight() - 3.5f, y);
                arrows.lineTo (box.getRight() - 6.5f, y + 3.0f);
                g.strokePath (arrows, stroke);
                g.fillRect (box.getX() + 0.5f, box.getY() + 2.0f, 1.5f, box.getHeight() - 4.0f);
                g.fillRect (box.getRight() - 2.0f, box.getY() + 2.0f, 1.5f, box.getHeight() - 4.0f);
                break;
            }

            case Tool::glue:
            {
                // Two blocks joined by a band.
                g.fillRoundedRectangle (box.getX() + 1.0f, box.getY() + 4.0f, 6.0f, 8.0f, 1.5f);
                g.fillRoundedRectangle (box.getRight() - 7.0f, box.getY() + 4.0f, 6.0f, 8.0f, 1.5f);
                g.fillRect (box.getX() + 6.0f, box.getY() + 6.5f, 4.0f, 3.0f);
                break;
            }

            case Tool::range:
            {
                // A dashed box: a span picked out of the lanes.
                torq::Path outline, dashed;
                outline.addRectangle (box.reduced (1.5f, 2.5f));
                const float dashes[] = { 2.5f, 2.0f };
                torq::PathStrokeType (1.5f).createDashedStroke (dashed, outline, dashes, 2);
                g.fillPath (dashed);
                break;
            }

            case Tool::mute:
            {
                // A speaker with a cross beside it: sound stopped.
                const auto y = box.getCentreY();
                torq::Path speaker;
                speaker.startNewSubPath (box.getX() + 1.0f, y - 2.5f);
                speaker.lineTo (box.getX() + 4.0f, y - 2.5f);
                speaker.lineTo (box.getX() + 8.0f, box.getY() + 2.0f);
                speaker.lineTo (box.getX() + 8.0f, box.getBottom() - 2.0f);
                speaker.lineTo (box.getX() + 4.0f, y + 2.5f);
                speaker.lineTo (box.getX() + 1.0f, y + 2.5f);
                speaker.closeSubPath();
                g.fillPath (speaker);
                torq::Path cross;
                cross.startNewSubPath (box.getRight() - 5.5f, y - 2.5f);
                cross.lineTo (box.getRight() - 1.0f, y + 2.5f);
                cross.startNewSubPath (box.getRight() - 1.0f, y - 2.5f);
                cross.lineTo (box.getRight() - 5.5f, y + 2.5f);
                g.strokePath (cross, stroke);
                break;
            }
        }
    }

private:
    Tool tool;
};

TrackTools::TrackTools (torq::ApplicationCommandManager& c, MultitrackView& v, AudioEngine& e, Commands commandIds)
    : commands (c), view (v), engine (e), ids (commandIds)
{
    run = [this] (int id) { commands.invokeDirectly (id, true); };

    for (auto [tool, id] : { std::pair (Tool::select, ids.select), std::pair (Tool::draw, ids.draw), std::pair (Tool::split, ids.split),
                             std::pair (Tool::stretch, ids.stretch), std::pair (Tool::glue, ids.glue), std::pair (Tool::range, ids.range),
                             std::pair (Tool::mute, ids.mute) })
    {
        auto* b = tools.add (new ToolButton (tool, id));
        b->onClick = [this, id] { if (run) run (id); update(); };
        addAndMakeVisible (b);
    }

    for (auto* b : { &tempoButton, &barsButton, &snapButton, &tapButton })
    {
        Theme::follow (*b, torq::TextButton::buttonOnColourId, Theme::accentDeep);
        addAndMakeVisible (b);
    }

    tempoButton.setTooltip ("The session's tempo and beats in a bar (Tempo...)");
    tempoButton.onClick = [this] { if (run) run (ids.tempo); };
    barsButton.setClickingTogglesState (false);
    barsButton.setTooltip ("Count the ruler in bars and beats of the tempo, and snap to its beats (Bars and Beats)");
    barsButton.onClick = [this] { if (run) run (ids.barsAndBeats); update(); };
    snapButton.setClickingTogglesState (false);
    snapButton.setTooltip ("Snap dragged clips, edges and ranges to the grid, clip edges and markers (Snapping)");
    snapButton.onClick = [this] { if (run) run (ids.snapping); update(); };

    gridBox.addItemList (MultitrackView::gridSizeNames(), 1);
    gridBox.setTooltip ("The grid snapping uses in bars and beats; Auto follows the zoom");
    gridBox.onChange = [this]
    {
        if (const auto id = gridBox.getSelectedId(); id > 0)
        {
            view.setGridSize ((MultitrackView::GridSize) (id - 1));

            if (onGridSize)
                onGridSize (view.getGridSize());
        }
    };
    addAndMakeVisible (gridBox);

    tapButton.setTooltip ("Tap in time to set the session's tempo (Tap Tempo)");
    tapButton.onClick = [this] { if (run) run (ids.tapTempo); update(); };

    for (auto [field, start] : { std::pair (&loopStartField, true), std::pair (&loopEndField, false) })
    {
        field->setEditable (false, true, false);
        field->setJustificationType (torq::Justification::centred);
        field->setFont (torq::FontOptions (12.0f));
        Theme::follow (*field, torq::Label::backgroundColourId, Theme::inset);
        Theme::follow (*field, torq::Label::textColourId, Theme::text);
        Theme::follow (*field, torq::Label::outlineColourId, Theme::line);
        field->setTooltip (start ? "Where the loop starts; double-click to type a place (bar.beat.16th.tick in bars and beats)"
                                   : "Where the loop ends; double-click to type a place (bar.beat.16th.tick in bars and beats)");
        field->onTextChange = [this, isStart = start] { locatorTyped (isStart); };
        addAndMakeVisible (field);
    }
    update();
    startTimerHz (10);
}

TrackTools::~TrackTools() = default;

torq::Button& TrackTools::getToolButton (Tool tool)
{
    return *tools[(int) tool];
}

torq::String TrackTools::hintFor (Tool tool)
{
    switch (tool)
    {
        case Tool::select:  return "Select: click or drag clips, or drag across empty lane to select what the band crosses; drag a clip's edge to trim it";
        case Tool::draw:    return "Draw: drag along an instrument track's lane to make a note clip there (below the tracks makes a track)";
        case Tool::split:   return "Split: click a clip to cut it there";
        case Tool::stretch: return "Stretch: drag a clip's edge to stretch what it plays, audio or notes";
        case Tool::glue:    return "Glue: click a note clip to join it with the next one on its track";
        case Tool::range:   return "Range: drag across the lanes to select a time range, leaving the clips as they are";
        case Tool::mute:    return "Mute: click a clip, audio or notes, to silence it or let it be heard again";
    }

    return {};
}

torq::String TrackTools::tempoText (double tempo, int beatsPerBar)
{
    return torq::String (tempo, 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " bpm, " + torq::String (beatsPerBar) + "/4";
}

void TrackTools::timerCallback()
{
    update();
}

void TrackTools::update()
{
    const auto tool = view.getTool();

    for (int i = 0; i < tools.size(); ++i)
        tools[i]->setToggleState (i == (int) tool, torq::dontSendNotification);

    for (auto [button, name] : { std::pair (tools[(int) Tool::select], "Select"), std::pair (tools[(int) Tool::draw], "Draw"),
                                 std::pair (tools[(int) Tool::split], "Split"), std::pair (tools[(int) Tool::stretch], "Stretch"),
                                 std::pair (tools[(int) Tool::glue], "Glue"), std::pair (tools[(int) Tool::range], "Range"),
                                 std::pair (tools[(int) Tool::mute], "Mute") })
    {
        const auto keys = commands.getKeyMappings() != nullptr ? commands.getKeyMappings()->getKeyPressesAssignedToCommand (button->getComponentID().getIntValue()) : torq::Array<torq::KeyPress>();
        button->setTooltip (torq::String (name) + " tool" + (keys.isEmpty() ? torq::String() : " (" + keys[0].getTextDescription() + ")"));
    }

    const auto state = engine.session.getState();
    const auto tempo = tempoText (state->tempo, state->beatsPerBar);

    if (tempoButton.getButtonText() != tempo)
        tempoButton.setButtonText (tempo);

    barsButton.setToggleState (view.isShowingBars(), torq::dontSendNotification);
    snapButton.setToggleState (view.isSnapping(), torq::dontSendNotification);

    const auto loop = view.getLoop();

    for (auto [field, frame] : { std::pair (&loopStartField, loop.getStart()), std::pair (&loopEndField, loop.getEnd()) })
        if (! field->isBeingEdited())
            if (const auto text = loop.isEmpty() ? torq::String ("-") : locatorText (frame); field->getText() != text)
                field->setText (text, torq::dontSendNotification);
    gridBox.setSelectedId ((int) view.getGridSize() + 1, torq::dontSendNotification);
    gridBox.setEnabled (view.isShowingBars());

    if (shownTool != tool)
    {
        shownTool = tool;
        repaint();
    }
}

torq::String TrackTools::locatorText (torq::int64 frame) const
{
    const auto state = engine.session.getState();
    return view.isShowingBars() ? Metronome::positionText (state->tempoMap(), frame) : TimeFormat::format (frame, torq::jmax (1.0, state->sampleRate), state->timecode);
}

std::optional<torq::int64> TrackTools::parseLocator (const torq::String& text) const
{
    const auto state = engine.session.getState();
    return view.isShowingBars() ? Metronome::parsePosition (state->tempoMap(), text) : TimeFormat::parse (text, torq::jmax (1.0, state->sampleRate), state->timecode);
}

void TrackTools::locatorTyped (bool isStart)
{
    const auto typed = parseLocator ((isStart ? loopStartField : loopEndField).getText());
    const auto loop = engine.session.getState()->loop;   // the session's now: the view takes it up a moment later

    if (typed.has_value() && *typed >= 0)
    {
        // With no loop yet, the other end goes a bar away (four beats at the tempo there).
        const auto state = engine.session.getState();
        const auto map = state->tempoMap();
        const auto barAfter = [&map] (torq::int64 f) { return map.frameAtBeatPosition (map.beatPosition (f) + map.beatsPerBarAt (f)); };
        const auto barBefore = [&map] (torq::int64 f) { return map.frameAtBeatPosition (torq::jmax (0.0, map.beatPosition (f) - map.beatsPerBarAt (f))); };
        const auto start = isStart ? *typed : loop.isEmpty() ? barBefore (*typed) : loop.getStart();
        const auto end = isStart ? (loop.isEmpty() ? barAfter (*typed) : loop.getEnd()) : *typed;

        if (end > start)
            engine.session.setLoop ({ start, end });
    }

    update();
}

void TrackTools::paint (torq::Graphics& g)
{
    g.fillAll (Theme::base);
    g.setColour (Theme::line);
    g.fillRect (0, 0, getWidth(), 1);
    g.fillRect (tools.getLast()->getRight() + 6, 5, 1, getHeight() - 9);

    // What the tool in hand does, between the tools and the snap switch.
    const auto left = tools.getLast()->getRight() + 14;
    const auto right = snapButton.getX() - 10;

    if (right > left + 40)
    {
        g.setColour (Theme::dimText);
        g.setFont (torq::FontOptions (12.0f));
        g.drawText (hintFor (shownTool), left, 0, right - left, getHeight(), torq::Justification::centredLeft, true);
    }
}

void TrackTools::resized()
{
    auto r = getLocalBounds().reduced (4, 2);

    for (auto* b : tools)
    {
        b->setBounds (r.removeFromLeft (r.getHeight()));
        r.removeFromLeft (2);
    }

    barsButton.setBounds (r.removeFromRight (44));
    r.removeFromRight (4);
    tapButton.setBounds (r.removeFromRight (36));
    r.removeFromRight (4);
    tempoButton.setBounds (r.removeFromRight (110));
    r.removeFromRight (8);
    loopEndField.setBounds (r.removeFromRight (78));
    r.removeFromRight (2);
    loopStartField.setBounds (r.removeFromRight (78));
    r.removeFromRight (8);
    gridBox.setBounds (r.removeFromRight (104));
    r.removeFromRight (4);
    snapButton.setBounds (r.removeFromRight (44));
}
