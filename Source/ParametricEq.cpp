#include "ParametricEq.h"
#include "Theme.h"
#include "EqDrawing.h"

namespace
{
    constexpr int rowHeight = 28, labelWidth = 60;
    constexpr const char* typeNames[] = { "Bell", "Low Shelf", "High Shelf", "High-Pass", "Low-Pass" };

    bool isPass (const Equalizer::Band& band)
    {
        return band.type == Equalizer::BandType::highPass || band.type == Equalizer::BandType::lowPass;
    }

}

ParametricEq::Settings ParametricEq::defaultSettings()
{
    using Equalizer::BandType;
    constexpr auto shelfQ = 0.7071067811865476;
    Settings s;
    s[0].band = { BandType::lowShelf, 100.0, 0.0, shelfQ };
    s[1].band = { BandType::peak, 400.0, 0.0, 1.0 };
    s[2].band = { BandType::peak, 1000.0, 0.0, 1.0 };
    s[3].band = { BandType::peak, 3000.0, 0.0, 1.0 };
    s[4].band = { BandType::highShelf, 8000.0, 0.0, shelfQ };
    return s;
}

ParametricEq::ParametricEq (const Settings& initial, double rate)
    : settings (initial), sampleRate (rate)
{
    // A band can go up to just under Nyquist at a low rate, and never past 20 kHz.
    const auto topHz = torq::jmin (maxHz, sampleRate * 0.45);

    for (int i = 0; i < numBands; ++i)
    {
        auto row = std::make_unique<Row>();
        auto& band = settings[(size_t) i].band;
        band.frequency = torq::jlimit (minHz, topHz, band.frequency);

        row->on.setButtonText (torq::String (i + 1));
        row->on.setColour (torq::ToggleButton::tickColourId, bandColour (i));
        row->on.setToggleState (settings[(size_t) i].on, torq::dontSendNotification);

        for (int t = 0; t < (int) std::size (typeNames); ++t)
            row->type.addItem (typeNames[t], t + 1);

        row->type.setSelectedItemIndex ((int) band.type, torq::dontSendNotification);
        row->channel.addItemList (Equalizer::channelNames(), 1);
        row->channel.setSelectedItemIndex ((int) band.channel, torq::dontSendNotification);

        row->frequency.setSliderStyle (torq::Slider::LinearHorizontal);
        row->frequency.setTextBoxStyle (torq::Slider::TextBoxRight, false, 70, 20);
        row->frequency.setRange (minHz, topHz, 0.1);
        row->frequency.setSkewFactorFromMidPoint (std::sqrt (minHz * topHz));
        row->frequency.setTextValueSuffix (" Hz");
        row->frequency.setValue (band.frequency, torq::dontSendNotification);

        row->gain.setSliderStyle (torq::Slider::LinearHorizontal);
        row->gain.setTextBoxStyle (torq::Slider::TextBoxRight, false, 60, 20);
        row->gain.setRange (-rangeDb, rangeDb, 0.1);
        row->gain.setTextValueSuffix (" dB");
        row->gain.setValue (band.gainDb, torq::dontSendNotification);
        row->gain.setEnabled (! isPass (band));

        row->q.setSliderStyle (torq::Slider::LinearHorizontal);
        row->q.setTextBoxStyle (torq::Slider::TextBoxRight, false, 50, 20);
        row->q.setRange (0.1, 20.0);  // no step, so a Q of 0.7071 stays as it is
        row->q.setNumDecimalPlacesToDisplay (2);
        row->q.setSkewFactorFromMidPoint (1.0);
        row->q.setValue (band.q, torq::dontSendNotification);

        row->on.onClick = [this, i] { readRow (i); };
        row->type.onChange = [this, i] { readRow (i); };
        row->channel.onChange = [this, i] { readRow (i); };
        row->frequency.onValueChange = [this, i] { readRow (i); };
        row->gain.onValueChange = [this, i] { readRow (i); };
        row->q.onValueChange = [this, i] { readRow (i); };

        for (torq::Component* c : { (torq::Component*) &row->on, (torq::Component*) &row->type, (torq::Component*) &row->channel,
                                    (torq::Component*) &row->frequency, (torq::Component*) &row->gain, (torq::Component*) &row->q })
            addAndMakeVisible (c);

        rows[(size_t) i] = std::move (row);
    }

    linearPhase.setTooltip ("The bands as one symmetric impulse: the same curve with no phase turned, " + torq::String (Equalizer::LinearPhase::latency)
                            + " frames late when played live (" + torq::String (1000.0 * Equalizer::LinearPhase::latency / sampleRate, 0) + " ms at this rate)");
    linearPhase.onClick = [this]
    {
        if (onChange)
            onChange();
    };
    addAndMakeVisible (linearPhase);

    spectrumLabel.setFont (torq::FontOptions (11.5f));
    spectrumLabel.setColour (torq::Label::textColourId, Theme::dimText);
    addAndMakeVisible (spectrumLabel);

    spectrumStyleBox.addItem ("Heatmap + Curve", 1);
    spectrumStyleBox.addItem ("Heatmap", 2);
    spectrumStyleBox.addItem ("Curve", 3);
    spectrumStyleBox.addItem ("Off", 4);
    spectrumStyleBox.setSelectedId (1, torq::dontSendNotification);
    spectrumStyleBox.onChange = [this]
    {
        const int idx = torq::jlimit (0, 3, spectrumStyleBox.getSelectedId() - 1);
        spectrumStyle = (EqDrawing::SpectrumStyle) idx;
        repaint();
    };
    addAndMakeVisible (spectrumStyleBox);

    setSize (720, 296 + numBands * rowHeight);
    startTimerHz (30);
}

void ParametricEq::setSpectrumStyle (EqDrawing::SpectrumStyle style)
{
    spectrumStyle = style;
    spectrumStyleBox.setSelectedId ((int) style + 1, torq::dontSendNotification);
    repaint();
}

torq::Colour ParametricEq::bandColour (int index)
{
    return EqDrawing::bandColour (index);
}

void ParametricEq::takeSpectrum (const std::vector<float>& levels, double rate)
{
    spectrum.take (levels, rate);
}

void ParametricEq::timerCallback()
{
    if (isShowing() && spectrum.read (readOutput, recent))
        repaint (getCurveArea().toNearestInt());
}

void ParametricEq::setLinearPhase (bool on)
{
    linearPhase.setToggleState (on, torq::dontSendNotification);
}

void ParametricEq::setSettings (const Settings& s)
{
    settings = s;

    for (int i = 0; i < numBands; ++i)
    {
        auto& row = *rows[(size_t) i];
        const auto& setting = settings[(size_t) i];
        row.on.setToggleState (setting.on, torq::dontSendNotification);
        row.type.setSelectedItemIndex ((int) setting.band.type, torq::dontSendNotification);
        row.channel.setSelectedItemIndex ((int) setting.band.channel, torq::dontSendNotification);
        row.frequency.setValue (setting.band.frequency, torq::dontSendNotification);
        row.gain.setValue (setting.band.gainDb, torq::dontSendNotification);
        row.gain.setEnabled (! isPass (setting.band));
        row.q.setValue (setting.band.q, torq::dontSendNotification);
    }

    repaint();
}

void ParametricEq::readRow (int index)
{
    auto& row = *rows[(size_t) index];
    auto& setting = settings[(size_t) index];
    setting.on = row.on.getToggleState();
    setting.band.type = (Equalizer::BandType) torq::jmax (0, row.type.getSelectedItemIndex());
    setting.band.channel = (Equalizer::Channel) torq::jmax (0, row.channel.getSelectedItemIndex());
    setting.band.frequency = row.frequency.getValue();
    // The slider steps from its bottom end, so 0 dB comes back as about 1e-15; the step is 0.1 dB.
    setting.band.gainDb = std::round (row.gain.getValue() * 10.0) / 10.0;
    setting.band.q = row.q.getValue();

    // A pass ignores the gain, so its slider is greyed out.
    row.gain.setEnabled (! isPass (setting.band));

    repaint();

    if (onChange)
        onChange();
}

std::vector<Equalizer::Band> ParametricEq::getActiveBands() const
{
    std::vector<Equalizer::Band> active;

    for (auto& s : settings)
        if (s.on && ! Equalizer::isFlat (s.band))
            active.push_back (s.band);

    return active;
}

double ParametricEq::responseDb (double frequency) const
{
    double total = 0.0;

    for (auto& band : getActiveBands())
        total += Equalizer::responseDb (band, sampleRate, frequency);

    return total;
}

torq::Rectangle<float> ParametricEq::getCurveArea() const
{
    auto well = getLocalBounds().removeFromTop (getHeight() - numBands * rowHeight - 34).reduced (8).toFloat();
    return well.withTrimmedTop (EqDrawing::headerHeight);
}

float ParametricEq::xForFrequency (double frequency) const
{
    return EqDrawing::xForFrequency (getCurveArea(), frequency);
}

double ParametricEq::frequencyForX (float x) const
{
    return EqDrawing::frequencyForX (getCurveArea(), x);
}

float ParametricEq::yForDb (double db) const
{
    const auto area = getCurveArea();
    return area.getCentreY() - (float) (torq::jlimit (-rangeDb, rangeDb, db) / rangeDb) * area.getHeight() / 2.0f;
}

double ParametricEq::dbForY (float y) const
{
    const auto area = getCurveArea();
    return (double) ((area.getCentreY() - y) / (area.getHeight() / 2.0f)) * rangeDb;
}

torq::Point<float> ParametricEq::pointFor (int index) const
{
    const auto frequency = settings[(size_t) index].band.frequency;
    return { xForFrequency (frequency), yForDb (responseDb (frequency)) };
}

int ParametricEq::bandAt (torq::Point<float> p) const
{
    auto nearest = -1;
    auto best = grabRadius;

    for (int i = 0; i < numBands; ++i)
    {
        if (! settings[(size_t) i].on)
            continue;

        const auto d = pointFor (i).getDistanceFrom (p);

        if (d <= best)
        {
            best = d;
            nearest = i;
        }
    }

    return nearest;
}

int ParametricEq::offBandAt (torq::Point<float> p) const
{
    auto nearest = -1;
    auto best = grabRadius;

    for (int i = 0; i < numBands; ++i)
    {
        if (settings[(size_t) i].on)
            continue;

        const auto d = torq::Point<float> (xForFrequency (settings[(size_t) i].band.frequency), yForDb (0.0)).getDistanceFrom (p);

        if (d <= best)
        {
            best = d;
            nearest = i;
        }
    }

    return nearest;
}

void ParametricEq::mouseMove (const torq::MouseEvent& e)
{
    const auto on = bandAt (e.position);
    const auto now = on >= 0 ? on : offBandAt (e.position);
    setMouseCursor (on >= 0 ? torq::MouseCursor::DraggingHandCursor : torq::MouseCursor::NormalCursor);

    const auto inArea = getCurveArea().contains (e.position);
    const auto nextHover = inArea ? std::optional<torq::Point<float>> (e.position) : std::nullopt;
    const bool moved = nextHover != hoverPos;
    hoverPos = nextHover;

    if (now != hovered || moved)
    {
        hovered = now;
        repaint();
    }
}

void ParametricEq::mouseExit (const torq::MouseEvent&)
{
    setMouseCursor (torq::MouseCursor::NormalCursor);
    if (hovered >= 0 || hoverPos.has_value())
    {
        hovered = -1;
        hoverPos.reset();
        repaint();
    }
}

void ParametricEq::mouseDown (const torq::MouseEvent& e)
{
    dragging = bandAt (e.position);

    if (dragging >= 0 && dragging != selected)
    {
        selected = dragging;
        repaint();
    }
}

void ParametricEq::mouseDoubleClick (const torq::MouseEvent& e)
{
    dragging = -1;

    // A handle: that band off. A ring: that band on. Elsewhere on the drawing: the first band off, there.
    if (const auto on = bandAt (e.position); on >= 0)
    {
        rows[(size_t) on]->on.setToggleState (false, torq::sendNotificationSync);
        return;
    }

    auto index = offBandAt (e.position);
    const auto placing = index < 0;

    if (placing)
    {
        if (! getCurveArea().contains (e.position))
            return;

        for (int i = 0; i < numBands && index < 0; ++i)
            if (! settings[(size_t) i].on)
                index = i;

        if (index < 0)
            return;
    }

    auto& row = *rows[(size_t) index];
    row.on.setToggleState (true, torq::sendNotificationSync);
    selected = index;

    if (placing)
    {
        // Set where it was double-clicked, as a drag there would.
        dragging = index;
        mouseDrag (e);
        dragging = -1;
    }

    repaint();
}

void ParametricEq::mouseDrag (const torq::MouseEvent& e)
{
    if (dragging < 0)
        return;

    auto& row = *rows[(size_t) dragging];
    const auto& band = settings[(size_t) dragging].band;
    const auto frequency = torq::jlimit (row.frequency.getMinimum(), row.frequency.getMaximum(), frequencyForX (e.position.x));
    row.frequency.setValue (frequency, torq::sendNotificationSync);

    if (isPass (band))
        return;

    // The gain that puts the curve under the mouse at this frequency, given the other bands: a bell
    // makes all its gain at its frequency, a shelf half of it.
    double others = 0.0;

    for (int i = 0; i < numBands; ++i)
        if (i != dragging && settings[(size_t) i].on && ! Equalizer::isFlat (settings[(size_t) i].band))
            others += Equalizer::responseDb (settings[(size_t) i].band, sampleRate, frequency);

    const auto share = band.type == Equalizer::BandType::peak ? 1.0 : 0.5;
    row.gain.setValue (torq::jlimit (-rangeDb, rangeDb, (dbForY (e.position.y) - others) / share), torq::sendNotificationSync);
}

void ParametricEq::mouseUp (const torq::MouseEvent&)
{
    dragging = -1;
}

void ParametricEq::mouseWheelMove (const torq::MouseEvent& e, const torq::MouseWheelDetails& wheel)
{
    const auto index = bandAt (e.position);

    if (index < 0 || torq::exactlyEqual (wheel.deltaY, 0.0f))
    {
        Component::mouseWheelMove (e, wheel);
        return;
    }

    // Up narrows the band (a higher Q), down widens it, by a tenth a step.
    auto& q = rows[(size_t) index]->q;
    q.setValue (torq::jlimit (q.getMinimum(), q.getMaximum(), q.getValue() * (wheel.deltaY > 0.0f ? 1.1 : 1.0 / 1.1)), torq::sendNotificationSync);
}

torq::Path ParametricEq::responsePath (int band) const
{
    const auto area = getCurveArea();
    const auto nyquist = sampleRate / 2.0;
    torq::Path path;
    auto started = false;

    for (auto x = area.getX(); x <= area.getRight(); x += 1.0f)
    {
        const auto hz = frequencyForX (x);

        if (hz >= nyquist)
            break;

        const auto db = band < 0 ? responseDb (hz) : Equalizer::responseDb (settings[(size_t) band].band, sampleRate, hz);
        const auto y = yForDb (db);
        // Path::isEmpty() stays true after a move alone, so a flag marks the start.
        started ? path.lineTo (x, y) : path.startNewSubPath (x, y);
        started = true;
    }

    return path;
}

void ParametricEq::paintReadout (torq::Graphics& g, int band) const
{
    const auto& b = settings[(size_t) band].band;
    const auto hz = b.frequency >= 1000.0 ? torq::String (b.frequency / 1000.0, 2) + " kHz" : torq::String (b.frequency, 0) + " Hz";
    auto text = torq::String (typeNames[(int) b.type]) + "  " + hz;

    if (! isPass (b))
        text << "  " << (b.gainDb > 0.0 ? "+" : "") << torq::String (b.gainDb, 1) << " dB";

    text << "  Q " << torq::String (b.q, 2);

    if (b.channel != Equalizer::Channel::all)
        text << "  " << Equalizer::channelNames()[(int) b.channel];

    if (! settings[(size_t) band].on)
        text = "Off: double-click to switch on";

    const auto at = settings[(size_t) band].on ? pointFor (band) : torq::Point<float> (xForFrequency (b.frequency), yForDb (0.0));
    EqDrawing::paintReadout (g, getCurveArea(), at, text, bandColour (band));
}

void ParametricEq::paint (torq::Graphics& g)
{
    const auto area = getCurveArea();
    g.fillAll (Theme::base);

    // The rows' colours: a strip by each, and the band picked out shaded across its row.
    for (int i = 0; i < numBands; ++i)
    {
        const auto rowArea = rows[(size_t) i]->on.getBounds().getUnion (rows[(size_t) i]->q.getBounds()).toFloat().expanded (4.0f, 1.0f);

        if (i == selected)
        {
            g.setColour (bandColour (i).withAlpha (0.12f));
            g.fillRoundedRectangle (rowArea, 4.0f);
        }

        g.setColour (bandColour (i).withAlpha (settings[(size_t) i].on ? 1.0f : 0.3f));
        g.fillRoundedRectangle (rowArea.withWidth (3.0f), 1.5f);
    }

    // The drawing: dual musical octave/mix-band header + well with thermal heatmap + frosted histogram behind curves.
    const auto well = area.withTop (area.getY() - EqDrawing::headerHeight);
    EqDrawing::paintWell (g, well);
    {
        torq::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (well.toNearestInt());
        EqDrawing::paintSpectrumHeader (g, well.withHeight (EqDrawing::headerHeight));
    }
    {
        torq::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (area.toNearestInt());
        EqDrawing::paintSpectrum (g, area, spectrum, spectrumStyle);
    }

    EqDrawing::paintGrid (g, area, rangeDb);
    g.setColour (Theme::lineStrong.withAlpha (0.65f));
    g.drawRoundedRectangle (well, 6.0f, 1.0f);

    torq::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (area.toNearestInt());
    const auto zero = yForDb (0.0);

    // Each band's own response, shaded from the 0 dB line in its colour; the one picked out or under
    // the mouse more strongly.
    for (int i = 0; i < numBands; ++i)
    {
        if (! settings[(size_t) i].on || Equalizer::isFlat (settings[(size_t) i].band))
            continue;

        const auto line = responsePath (i);
        auto shade = line;
        shade.lineTo (shade.getCurrentPosition().x, zero);
        shade.lineTo (area.getX(), zero);
        shade.closeSubPath();
        const auto strong = i == selected || i == hovered;
        g.setColour (bandColour (i).withAlpha (strong ? 0.30f : 0.14f));
        g.fillPath (shade);
        g.setColour (bandColour (i).withAlpha (strong ? 0.9f : 0.45f));
        g.strokePath (line, torq::PathStrokeType (strong ? 1.5f : 1.0f));
    }

    // All of them together, glowing, and the handles: numbered discs, rings for the bands switched off.
    EqDrawing::paintGlow (g, responsePath (-1));

    for (int i = 0; i < numBands; ++i)
    {
        const auto strong = i == selected || i == hovered;

        if (settings[(size_t) i].on)
        {
            EqDrawing::paintHandle (g, pointFor (i), i, strong, i == selected);
            EqDrawing::paintChannelTag (g, pointFor (i), i, settings[(size_t) i].band.channel);
        }
        else
        {
            EqDrawing::paintOffRing (g, { xForFrequency (settings[(size_t) i].band.frequency), zero }, i, strong);
        }
    }

    const auto shown = dragging >= 0 ? dragging : hovered;

    if (shown >= 0)
    {
        paintReadout (g, shown);
    }
    else if (hoverPos.has_value() && area.contains (*hoverPos))
    {
        const auto hz = frequencyForX (hoverPos->x);
        const auto hzStr = hz >= 1000.0 ? torq::String (hz / 1000.0, 2) + " kHz" : torq::String (hz, 0) + " Hz";
        const auto note = EqDrawing::noteNameForFrequency (hz);
        torq::String text = hzStr + (note.isNotEmpty() ? " (" + note + ")" : torq::String());

        if (! spectrum.levels.empty() && spectrum.rate > 0.0)
            text << "   " << torq::String (Analysis::levelAt (spectrum.levels, hz, spectrum.rate), 1) << " dB";

        g.setColour (Theme::overlay.withAlpha (0.28f));
        g.drawVerticalLine ((int) hoverPos->x, area.getY(), area.getBottom());
        g.setFont (torq::FontOptions (10.5f));
        g.setColour (Theme::textStrong.withAlpha (0.9f));
        g.drawText (text, area.reduced (8.0f, 4.0f).removeFromTop (15.0f), torq::Justification::centredRight);
    }
}

void ParametricEq::resized()
{
    auto controls = getLocalBounds().removeFromBottom (numBands * rowHeight + 34).reduced (8, 4);
    auto topBar = controls.removeFromTop (26);
    linearPhase.setBounds (topBar.removeFromLeft (130));
    spectrumStyleBox.setBounds (topBar.removeFromRight (146).reduced (0, 2));
    topBar.removeFromRight (6);
    spectrumLabel.setBounds (topBar.removeFromRight (64));

    for (auto& row : rows)
    {
        auto line = controls.removeFromTop (rowHeight).reduced (0, 3);
        row->on.setBounds (line.removeFromLeft (40));
        row->type.setBounds (line.removeFromLeft (100));
        line.removeFromLeft (4);
        row->channel.setBounds (line.removeFromLeft (78));
        line.removeFromLeft (6);
        const auto third = line.getWidth() / 3;
        row->frequency.setBounds (line.removeFromLeft (third + labelWidth / 2));
        row->gain.setBounds (line.removeFromLeft (third));
        row->q.setBounds (line);
    }
}
