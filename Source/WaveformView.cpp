#include "WaveformView.h"
#include "Surround.h"
#include "Theme.h"
#include "TimeFormat.h"

namespace
{
    constexpr int rulerHeight = 22;
    constexpr int markerLaneHeight = 18;
    constexpr int scrollBarHeight = 12;
    constexpr double minFramesPerPixel = 1.0 / 64.0;

    // The theme's colours, read as they are when painting.
    const torq::Colour& background = Theme::canvas;
    const torq::Colour& laneLine = Theme::line;
    const torq::Colour& waveColour = Theme::waveform;
    const torq::Colour& cursorColour = Theme::cursor;
    const torq::Colour markerColour (0xffff8a3d);
    const torq::Colour regionColour (0xff58a6ff);

    /** The lasso tool's pointer: a loop of rope trailing down to the point that draws, marked
        with a dot. Drawn at twice the size for Retina screens. */
    torq::MouseCursor makeLassoCursor()
    {
        constexpr int size = 24, scale = 2;
        torq::Image image (torq::Image::ARGB, size * scale, size * scale, true);
        torq::Graphics g (image);
        g.addTransform (torq::AffineTransform::scale ((float) scale));

        torq::Path rope;
        rope.addEllipse (9.0f, 3.0f, 12.0f, 8.0f);
        rope.startNewSubPath (10.5f, 9.5f);
        rope.quadraticTo (6.0f, 12.0f, 3.5f, 19.5f);

        g.setColour (torq::Colours::black);
        g.strokePath (rope, torq::PathStrokeType (3.0f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
        g.setColour (torq::Colours::white);
        g.strokePath (rope, torq::PathStrokeType (1.5f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
        g.setColour (torq::Colours::black);
        g.fillEllipse (1.5f, 17.5f, 4.0f, 4.0f);
        g.setColour (torq::Colours::white);
        g.fillEllipse (2.25f, 18.25f, 2.5f, 2.5f);

        return torq::MouseCursor (image, 3, 19, (float) scale);
    }
}

WaveformView::WaveformView (AudioEngine& e) : engine (e), lassoPointer (makeLassoCursor())
{
    addAndMakeVisible (scrollBar);
    scrollBar.addListener (this);
    scrollBar.setAutoHide (false);
    engine.document.addChangeListener (this);
    startTimerHz (30);
    setWantsKeyboardFocus (false);
}

WaveformView::~WaveformView()
{
    engine.document.removeChangeListener (this);
}

//==============================================================================
torq::Rectangle<int> WaveformView::getWaveArea() const
{
    return getLocalBounds().withTrimmedTop (rulerHeight + markerLaneHeight).withTrimmedBottom (scrollBarHeight);
}

torq::Rectangle<int> WaveformView::getMarkerLane() const
{
    return getLocalBounds().withTrimmedTop (rulerHeight).withHeight (markerLaneHeight);
}

const Markers& WaveformView::shownMarkers() const
{
    return draggedMarker >= 0 ? dragMarkers : engine.document.getMarkers();
}

int WaveformView::markerAt (torq::Point<float> p) const
{
    if (! getMarkerLane().toFloat().contains (p))
        return -1;

    const auto& markers = shownMarkers();

    // Point markers win over regions (their flags are small); among them, the nearest.
    int best = -1;
    auto bestDistance = 7.0;

    for (size_t i = 0; i < markers.size(); ++i)
    {
        if (markers[i].isRegion())
            continue;

        const auto d = std::abs (frameToX (markers[i].start) - (double) p.x);

        if (d < bestDistance)
        {
            best = (int) i;
            bestDistance = d;
        }
    }

    if (best >= 0)
        return best;

    // The shortest region under the mouse, so nested regions stay reachable.
    for (size_t i = 0; i < markers.size(); ++i)
    {
        const auto& m = markers[i];

        if (m.isRegion() && (double) p.x >= frameToX (m.start) - 3.0 && (double) p.x <= frameToX (m.getEnd()) + 3.0
            && (best < 0 || m.length < markers[(size_t) best].length))
            best = (int) i;
    }

    return best;
}

void WaveformView::drawMarkers (torq::Graphics& g)
{
    const auto lane = getMarkerLane().toFloat();
    const auto wave = getWaveArea().toFloat();

    g.setColour (Theme::raised);
    g.fillRect (lane);

    if (! engine.document.hasAudio())
        return;

    g.setFont (11.0f);
    const auto& markers = shownMarkers();

    for (size_t i = 0; i < markers.size(); ++i)
    {
        const auto& m = markers[i];
        const auto x1 = (float) frameToX (m.start);
        const auto active = (int) i == draggedMarker;

        if (m.isRegion())
        {
            const auto x2 = (float) frameToX (m.getEnd());

            if (x2 < 0.0f || x1 > (float) getWidth())
                continue;

            const auto bar = torq::Rectangle<float> (x1, lane.getY() + 2.0f, torq::jmax (2.0f, x2 - x1), lane.getHeight() - 4.0f);
            g.setColour (regionColour.withAlpha (active ? 0.75f : 0.45f));
            g.fillRoundedRectangle (bar, 2.0f);
            g.setColour (regionColour.withAlpha (0.08f));
            g.fillRect (torq::Rectangle<float> (x1, wave.getY(), x2 - x1, wave.getHeight()));
            g.setColour (regionColour.withAlpha (0.6f));
            g.drawVerticalLine ((int) x1, wave.getY(), wave.getBottom());
            g.drawVerticalLine ((int) x2, wave.getY(), wave.getBottom());
            g.setColour (Theme::textStrong);
            g.drawText (m.name, bar.reduced (4.0f, 0.0f), torq::Justification::centredLeft, true);
        }
        else
        {
            if (x1 < -100.0f || x1 > (float) getWidth())
                continue;

            torq::Path flag;
            flag.addTriangle (x1 - 5.0f, lane.getY() + 2.0f, x1 + 5.0f, lane.getY() + 2.0f, x1, lane.getBottom() - 2.0f);
            g.setColour (active ? Theme::textStrong : markerColour);
            g.fillPath (flag);

            const float dashes[] = { 4.0f, 3.0f };
            g.setColour (markerColour.withAlpha (0.7f));
            g.drawDashedLine (torq::Line<float> (x1, wave.getY(), x1, wave.getBottom()), dashes, 2);
            g.setColour (Theme::text);
            g.drawText (m.name, torq::Rectangle<float> (x1 + 7.0f, lane.getY(), 120.0f, lane.getHeight()),
                        torq::Justification::centredLeft, true);
        }
    }
}

double WaveformView::frameToX (torq::int64 frame) const
{
    return ((double) frame - viewStart) / framesPerPixel;
}

torq::int64 WaveformView::xToFrame (float x) const
{
    const auto frame = (torq::int64) std::llround (viewStart + (double) x * framesPerPixel);
    return torq::jlimit ((torq::int64) 0, engine.document.getNumFrames(), frame);
}

void WaveformView::setView (double startFrame, double fpp)
{
    const auto length = (double) engine.document.getNumFrames();
    const auto width = torq::jmax (1, getWidth());
    const auto maxFpp = torq::jmax (minFramesPerPixel, length / width);

    framesPerPixel = torq::jlimit (minFramesPerPixel, maxFpp, fpp);
    viewStart = torq::jlimit (0.0, torq::jmax (0.0, length - framesPerPixel * width), startFrame);

    scrollBar.setRangeLimits (0.0, torq::jmax (1.0, length), torq::dontSendNotification);
    scrollBar.setCurrentRange (viewStart, framesPerPixel * width, torq::dontSendNotification);
    invalidateWaveform();
}

void WaveformView::zoomAround (float x, double factor)
{
    const auto anchor = viewStart + (double) x * framesPerPixel;
    const auto fpp = framesPerPixel * factor;
    setView (anchor - (double) x * fpp, fpp);
}

void WaveformView::showFrames (torq::Range<double> frames)
{
    if (frames.getLength() > 0.0)
        setView (frames.getStart(), frames.getLength() / torq::jmax (1, getWidth()));
}

void WaveformView::zoomIn()        { zoomAround ((float) getWidth() * 0.5f, 0.5); }
void WaveformView::zoomOut()       { zoomAround ((float) getWidth() * 0.5f, 2.0); }
void WaveformView::zoomToFit()     { setView (0.0, 1.0e18); }

void WaveformView::zoomToSelection()
{
    if (! selection.isEmpty())
        setView ((double) selection.getStart(), (double) selection.getLength() / torq::jmax (1, getWidth()));
}

//==============================================================================
void WaveformView::setSelection (torq::Range<torq::int64> r)
{
    const auto length = engine.document.getNumFrames();
    r = { torq::jlimit ((torq::int64) 0, length, r.getStart()), torq::jlimit ((torq::int64) 0, length, r.getEnd()) };
    selection = r;
    cursor = r.getStart();

    if (r.isEmpty())
        band = {};

    // A drawing is the selection while its span is: any other selection replaces it.
    if (shapeLane < 0 && (r.isEmpty() || r != shapeSpan()))
        shape = {};

    repaint();

    if (onSelectionChanged != nullptr)
        onSelectionChanged();
}

void WaveformView::setCursor (torq::int64 frame)
{
    setSelection ({ frame, frame });
}

void WaveformView::showFrame (torq::int64 frame)
{
    setCursor (frame);
    const auto width = framesPerPixel * torq::jmax (1, getWidth());

    if ((double) frame < viewStart || (double) frame >= viewStart + width)
        setView ((double) frame - width * 0.1, framesPerPixel);
}

FilePlace WaveformView::getPlace() const
{
    return { selection, cursor, viewStart, framesPerPixel, band, shape };
}

void WaveformView::setPlace (const FilePlace& place)
{
    // Taken as the file's arrival, so the change it brings doesn't fit it to the window afterwards.
    lastResetCount = engine.document.getResetCount();
    lastVersion = engine.document.getVersion();

    if (place.framesPerPixel <= 0.0)
    {
        zoomToFit();
        setCursor (0);
        return;
    }

    setView (place.viewStart, place.framesPerPixel);
    setSelection (place.selection);
    band = place.selection.isEmpty() ? torq::Range<double>() : place.band;
    shape = place.selection.isEmpty() ? SpectralEdit::Shape() : place.shape;
    cursor = torq::jlimit ((torq::int64) 0, engine.document.getNumFrames(), place.cursor);
    repaint();
}

void WaveformView::selectAll()
{
    band = {};
    shape = {};
    setSelection ({ 0, engine.document.getNumFrames() });
}

//==============================================================================
void WaveformView::invalidateWaveform()
{
    waveformValid = false;
    repaint();
}

WaveformView::Lane WaveformView::getLane (int channel, int numChannels) const
{
    const auto area = getWaveArea();
    const auto laneHeight = area.getHeight() / torq::jmax (1, numChannels);
    auto lane = torq::Rectangle<int> (0, laneHeight * channel, area.getWidth(), laneHeight);

    switch (display)
    {
        case Display::waveform:    return { lane, {} };
        case Display::spectrogram: return { {}, lane };
        case Display::both:        break;
    }

    const auto wave = lane.removeFromTop (torq::roundToInt (lane.getHeight() * waveShare));
    return { wave, lane.withTrimmedTop (1) };
}

int WaveformView::dividerAt (torq::Point<float> p) const
{
    if (display != Display::both || ! engine.document.hasAudio())
        return -1;

    const auto channels = engine.document.getNumChannels();
    const auto area = getWaveArea();

    for (int ch = 0; ch < channels; ++ch)
    {
        const auto line = (float) (area.getY() + getLane (ch, channels).wave.getBottom());

        if (std::abs (p.y - line) <= 3.0f && p.x >= (float) area.getX() && p.x < (float) area.getRight())
            return ch;
    }

    return -1;
}

void WaveformView::setWaveformShare (double share)
{
    const auto s = torq::jlimit (0.1, 0.9, share);

    if (torq::exactlyEqual (s, waveShare))
        return;

    waveShare = s;

    if (display == Display::both)
        invalidateWaveform();
}

void WaveformView::setDisplay (Display d)
{
    display = d;
    invalidateWaveform();
}

void WaveformView::drawFrequencyScale (torq::Graphics& g, torq::Rectangle<int> spectrum, double sampleRate)
{
    g.setFont (10.0f);
    auto lastLabel = -100.0f;   // where the last label was drawn: a label too near it is left out (its tick stays)

    for (auto f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
    {
        if (f >= sampleRate * 0.5)
            break;

        const auto y = (float) spectrum.getY() + Spectrogram::frequencyToY (f, sampleRate, spectrum.getHeight());

        if (y < (float) spectrum.getY() + 6.0f || y > (float) spectrum.getBottom() - 4.0f)
            continue;

        g.setColour (torq::Colours::white.withAlpha (0.25f));
        g.drawHorizontalLine ((int) y, (float) spectrum.getX(), (float) spectrum.getX() + 6.0f);

        if (std::abs (y - lastLabel) < 12.0f)
            continue;

        lastLabel = y;
        g.setColour (torq::Colours::white.withAlpha (0.7f));
        g.drawText (f >= 1000.0 ? torq::String (f / 1000.0, 0) + "k" : torq::String ((int) f),
                    torq::Rectangle<float> ((float) spectrum.getX() + 8.0f, y - 6.0f, 40.0f, 12.0f),
                    torq::Justification::centredLeft, false);
    }
}

void WaveformView::renderWaveform()
{
    const auto area = getWaveArea();
    waveformImage = torq::Image (torq::Image::ARGB, torq::jmax (1, area.getWidth()), torq::jmax (1, area.getHeight()), true);
    torq::Graphics g (waveformImage);
    g.fillAll (background);
    waveformValid = true;

    const auto snapshot = engine.document.getSnapshot();
    const auto channels = snapshot->getNumChannels();

    if (snapshot->getNumFrames() == 0 || channels == 0)
        return;

    const auto width = waveformImage.getWidth();
    const auto rate = engine.document.getSampleRate();

    for (int ch = 0; ch < channels; ++ch)
    {
        const auto lane = getLane (ch, channels);

        if (ch > 0)
        {
            g.setColour (laneLine);
            g.drawHorizontalLine (torq::jmin (lane.wave.isEmpty() ? lane.spectrum.getY() : lane.wave.getY(), area.getHeight()) - 1,
                                  0.0f, (float) width);
        }

        if (! lane.spectrum.isEmpty())
        {
            g.drawImageAt (Spectrogram::render (*snapshot, ch, rate, viewStart, framesPerPixel, width, lane.spectrum.getHeight()),
                           lane.spectrum.getX(), lane.spectrum.getY());
            drawFrequencyScale (g, lane.spectrum, rate);
        }

        if (lane.wave.isEmpty())
            continue;

        const auto top = (float) lane.wave.getY();
        const auto mid = top + (float) lane.wave.getHeight() * 0.5f;
        const auto half = (float) lane.wave.getHeight() * 0.45f;
        const auto zoom = (float) verticalZoom;

        // Subtle -6 dB and -12 dB reference guide lines + crisp zero-crossing centerline.
        if (lane.wave.getHeight() >= 48)
        {
            g.setColour (Theme::overlay.withAlpha (Theme::current().light ? 0.055f : 0.045f));
            for (float gainRef : { 0.5f, 0.25f })
            {
                g.drawHorizontalLine (torq::roundToInt (mid - gainRef * half), 0.0f, (float) width);
                g.drawHorizontalLine (torq::roundToInt (mid + gainRef * half), 0.0f, (float) width);
            }
        }

        g.setColour (laneLine.withAlpha (0.85f));
        g.drawHorizontalLine ((int) mid, 0.0f, (float) width);
        g.setColour (waveColour);

        if (framesPerPixel >= 1.0)
        {
            // One min/max bar per pixel column, from the blocks' peak tables.
            for (int x = 0; x < width; ++x)
            {
                const auto a = (torq::int64) (viewStart + x * framesPerPixel);
                const auto b = torq::jmax (a + 1, (torq::int64) (viewStart + (x + 1) * framesPerPixel));

                if (a >= snapshot->getNumFrames())
                    break;

                const auto peak = snapshot->getPeak (ch, a, b);
                const auto y1 = mid - torq::jlimit (-1.0f, 1.0f, peak.getEnd() * zoom) * half;
                const auto y2 = mid - torq::jlimit (-1.0f, 1.0f, peak.getStart() * zoom) * half;
                g.drawVerticalLine (x, y1, torq::jmax (y1 + 1.0f, y2));
            }
        }
        else
        {
            // Zoomed in past one frame per pixel: draw the samples themselves.
            const auto first = (torq::int64) viewStart;
            const auto count = (int) torq::jmin ((torq::int64) (width * framesPerPixel) + 3, snapshot->getNumFrames() - first);

            if (count <= 0)
                continue;

            torq::AudioBuffer<float> samples (channels, count);
            snapshot->read (samples, 0, first, count);
            torq::Path path;

            for (int i = 0; i < count; ++i)
            {
                const auto x = (float) frameToX (first + i);
                const auto y = mid - torq::jlimit (-1.0f, 1.0f, samples.getSample (ch, i) * zoom) * half;

                if (i == 0)
                    path.startNewSubPath (x, y);
                else
                    path.lineTo (x, y);

                if (framesPerPixel < 1.0 / 8.0)
                    g.fillEllipse (x - 2.0f, y - 2.0f, 4.0f, 4.0f);
            }

            g.strokePath (path, torq::PathStrokeType (1.2f));
        }

        // Zoomed in vertically: the level the lane's edges stand for, at its top left.
        if (verticalZoom > 1.0 && lane.wave.getHeight() >= 40)
        {
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (Theme::smallText));
            g.drawText ("edge " + torq::String (edgeLevelDb (verticalZoom), 1) + " dB",
                        lane.wave.withTrimmedLeft (24).withHeight (16).withWidth (90), torq::Justification::centredLeft, false);
        }
    }
}

void WaveformView::setVerticalZoom (double zoom)
{
    zoom = torq::jlimit (1.0, maxVerticalZoom, zoom);

    if (torq::exactlyEqual (zoom, verticalZoom))
        return;

    verticalZoom = zoom;
    invalidateWaveform();
}

void WaveformView::drawRuler (torq::Graphics& g, torq::Rectangle<int> area)
{
    g.setColour (Theme::surface);
    g.fillRect (area);

    const auto rate = engine.document.getSampleRate();

    if (rate <= 0.0 || ! engine.document.hasAudio())
        return;

    // Marks about 100 px apart, in the steps the time format counts in.
    const auto secondsPerPixel = framesPerPixel / rate;
    const auto tick = TimeFormat::rulerTick (secondsPerPixel, rate);

    g.setFont (11.0f);
    const auto startSeconds = viewStart / rate;
    const auto endSeconds = startSeconds + getWidth() * secondsPerPixel;

    for (auto t = std::floor (startSeconds / tick) * tick; t <= endSeconds; t += tick)
    {
        const auto x = (float) ((t * rate - viewStart) / framesPerPixel);
        g.setColour (Theme::dimText);
        g.drawVerticalLine ((int) x, (float) area.getBottom() - 6.0f, (float) area.getBottom());
        g.setColour (Theme::text);
        g.drawText (TimeFormat::rulerLabel (t, tick, rate), torq::Rectangle<float> (x + 3.0f, (float) area.getY(), 96.0f, (float) area.getHeight() - 4.0f),
                    torq::Justification::centredLeft, false);
    }
}

void WaveformView::paint (torq::Graphics& g)
{
    if (! engine.document.hasAudio())
    {
        if (scrollBar.isVisible())
            scrollBar.setVisible (false);
        g.fillAll (background);
        drawEmpty (g, getLocalBounds());
        return;
    }

    if (! scrollBar.isVisible())
        scrollBar.setVisible (true);

    const auto area = getWaveArea();
    drawRuler (g, getLocalBounds().removeFromTop (rulerHeight));

    if (! waveformValid || waveformImage.getWidth() != area.getWidth() || waveformImage.getHeight() != area.getHeight())
        renderWaveform();

    g.drawImageAt (waveformImage, area.getX(), area.getY());
    drawMarkers (g);

    // Which channel each lane is, past mono (L R, L R C LFE Ls Rs for 5.1, or L R C LFE Lrs Rrs Lss Rss for 7.1), at its bottom left,
    // clear of the fade handles in the top corners.
    if (const auto channels = engine.document.getNumChannels(); channels > 1)
    {
        g.setFont (torq::FontOptions (11.0f, torq::Font::bold));

        for (int ch = 0; ch < channels; ++ch)
        {
            const auto lane = getLane (ch, channels);
            const auto box = (lane.wave.isEmpty() ? lane.spectrum : lane.wave).translated (area.getX(), area.getY());
            const auto text = Surround::channelName (channels, ch);

            if (box.getHeight() < 18 || text.isEmpty())
                continue;

            const auto label = torq::Rectangle<int> (box.getX() + 4, box.getBottom() - 17, 10 + 7 * text.length(), 14);
            g.setColour (Theme::base.withAlpha (0.7f));
            g.fillRoundedRectangle (label.toFloat(), 3.0f);
            g.setColour (Theme::text);
            g.drawText (text, label, torq::Justification::centred, false);
        }
    }

    if (! selection.isEmpty())
    {
        const auto x1 = (float) torq::jmax (0.0, frameToX (selection.getStart()));
        const auto x2 = (float) torq::jmin ((double) getWidth(), frameToX (selection.getEnd()));
        const auto w = torq::jmax (1.0f, x2 - x1);

        if (band.isEmpty() && shape.isEmpty())
        {
            g.setColour (Theme::accent.withAlpha (0.2f));
            g.fillRect (torq::Rectangle<float> (x1, (float) area.getY(), w, (float) area.getHeight()));
        }
        else if (! band.isEmpty())
        {
            // A spectral box: drawn on every channel's spectrogram, since edits apply to all channels.
            const auto channels = engine.document.getNumChannels();
            const auto rate = engine.document.getSampleRate();

            for (int ch = 0; ch < channels; ++ch)
            {
                const auto spectrum = getLane (ch, channels).spectrum.translated (area.getX(), area.getY());

                if (spectrum.isEmpty())
                    continue;

                const auto y1 = (float) spectrum.getY() + Spectrogram::frequencyToY (band.getEnd(), rate, spectrum.getHeight());
                const auto y2 = (float) spectrum.getY() + Spectrogram::frequencyToY (band.getStart(), rate, spectrum.getHeight());
                const torq::Rectangle<float> box (x1, y1, w, torq::jmax (1.0f, y2 - y1));
                g.setColour (torq::Colours::white.withAlpha (0.12f));
                g.fillRect (box);
                g.setColour (torq::Colours::white.withAlpha (0.9f));
                g.drawRect (box, 1.0f);

                // Its corners, which drag to resize it (so do its edges).
                for (auto corner : { box.getTopLeft(), box.getTopRight(), box.getBottomLeft(), box.getBottomRight() })
                    g.fillRect (torq::Rectangle<float> (5.0f, 5.0f).withCentre (corner));
            }
        }
    }

    drawShape (g);
    drawFades (g, area);

    g.setColour (cursorColour);
    g.drawVerticalLine ((int) frameToX (cursor), (float) area.getY(), (float) area.getBottom());

    if (engine.getPlayer().isPlaying())
    {
        g.setColour (Theme::textStrong);
        g.drawVerticalLine ((int) frameToX (engine.getPlayer().getPositionFrames()), 0.0f, (float) area.getBottom());
    }
}

//==============================================================================
torq::Rectangle<float> WaveformView::getFadeHandle (bool out) const
{
    const auto area = getWaveArea().toFloat();
    const auto length = engine.document.getNumFrames();
    const auto frames = shownFade (out).frames;
    constexpr auto size = 14.0f;
    const auto x = (float) frameToX (out ? length - frames : frames);
    const auto centre = torq::jlimit (area.getX() + size * 0.5f + 1.0f, area.getRight() - size * 0.5f - 1.0f, x);
    return { centre - size * 0.5f, area.getY() + 3.0f, size, size };
}

int WaveformView::fadeHandleAt (torq::Point<float> p) const
{
    if (! engine.document.hasAudio())
        return -1;

    // The fade out's handle wins where the two meet, since a fade in can then only shrink.
    for (auto out : { true, false })
        if (getFadeHandle (out).expanded (4.0f).contains (p))
            return out ? 1 : 0;

    return -1;
}

void WaveformView::dragFade (const torq::MouseEvent& e)
{
    const auto out = fadeDragged == 1;
    const auto length = engine.document.getNumFrames();
    const auto frame = torq::jlimit ((torq::int64) 0, length, xToFrame (e.position.x));

    // Sideways sets the length; up bends the curve to rise sooner (120 pixels from straight to the end).
    pendingFade.frames = torq::jmin (out ? length - frame : frame, fades.maxFrames (engine.document, out));
    pendingFade.curve = torq::jlimit (-1.0f, 1.0f, fadeAtDragStart.curve - (e.position.y - e.mouseDownPosition.y) / 120.0f);
    fadePending = true;

    // Put in at most 30 times a second; the timer puts in the last one.
    if (torq::Time::getMillisecondCounterHiRes() - lastFadeApplied >= 33.0)
        applyPendingFade();
}

void WaveformView::applyPendingFade()
{
    if (! fadePending || fadeDragged < 0)
        return;

    fadePending = false;
    lastFadeApplied = torq::Time::getMillisecondCounterHiRes();

    if (pendingFade != getFade (fadeDragged == 1))
        fades.set (engine.document, fadeDragged == 1, pendingFade);

    repaint();
}

void WaveformView::drawFades (torq::Graphics& g, torq::Rectangle<int> area)
{
    const auto channels = engine.document.getNumChannels();
    const auto length = engine.document.getNumFrames();
    const auto rate = engine.document.getSampleRate();

    for (auto out : { false, true })
    {
        const auto fade = shownFade (out);
        const auto handle = getFadeHandle (out);
        const auto dragging = fadeDragged == (out ? 1 : 0);

        if (fade.frames > 0)
        {
            const auto startX = (float) frameToX (out ? length - fade.frames : 0);
            const auto endX = (float) frameToX (out ? length : fade.frames);

            // The gain curve over each channel's waveform, and a shade over what it takes away.
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto lane = getLane (ch, channels).wave.translated (area.getX(), area.getY()).toFloat();
                const auto from = torq::jmax (startX, lane.getX()), to = torq::jmin (endX, lane.getRight());

                if (lane.isEmpty() || to <= from)
                    continue;

                torq::Path curve;

                for (auto x = from; ; x += 2.0f)
                {
                    const auto at = torq::jmin (x, to);
                    const auto t = (double) (at - startX) / (double) torq::jmax (1.0f, endX - startX);
                    const auto level = FileFades::level (out ? 1.0 - t : t, fade.curve);
                    const torq::Point<float> p (at, lane.getBottom() - level * lane.getHeight());

                    if (at <= from)
                        curve.startNewSubPath (p);
                    else
                        curve.lineTo (p);

                    if (at >= to)
                        break;
                }

                auto shade = curve;
                shade.lineTo (to, lane.getY());
                shade.lineTo (from, lane.getY());
                shade.closeSubPath();
                g.setColour (Theme::base.withAlpha (0.45f));
                g.fillPath (shade);
                g.setColour (Theme::accent);
                g.strokePath (curve, torq::PathStrokeType (1.5f));
            }

            g.setColour (Theme::accent.withAlpha (0.5f));
            g.drawVerticalLine (torq::roundToInt (out ? startX : endX), (float) area.getY(), (float) area.getBottom());
        }

        // The handle: an accent square holding a ramp, rising for the fade in and falling for the
        // fade out, so the two mirror each other. A white edge while it has a fade or is dragged.
        const auto active = fade.frames > 0 || dragging;
        g.setColour (Theme::accent);
        g.fillRoundedRectangle (handle, 3.0f);
        const auto inner = handle.reduced (3.0f);
        torq::Path ramp;
        ramp.addTriangle (out ? inner.getTopLeft() : inner.getTopRight(), inner.getBottomLeft(), inner.getBottomRight());
        g.setColour (torq::Colours::white.withAlpha (active ? 1.0f : 0.85f));   // on the accent in every theme
        g.fillPath (ramp);
        g.setColour (active ? Theme::textStrong : Theme::accent.brighter (0.4f));
        g.drawRoundedRectangle (handle.reduced (0.5f), 3.0f, 1.0f);

        if (dragging && rate > 0.0)
        {
            const auto text = torq::String (out ? "Fade out " : "Fade in ") + torq::String ((double) fade.frames / rate, 3) + " s, curve "
                              + (fade.curve > 0.005f ? "+" : "") + torq::String (torq::roundToInt (fade.curve * 100.0f)) + "%";
            g.setFont (torq::FontOptions (Theme::bodyText));
            const auto w = (float) torq::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), text) + 16.0f;
            const auto box = torq::Rectangle<float> (out ? handle.getX() - w - 6.0f : handle.getRight() + 6.0f, handle.getY() - 2.0f, w, 18.0f)
                                 .constrainedWithin (area.toFloat());
            g.setColour (Theme::raised.withAlpha (0.92f));
            g.fillRoundedRectangle (box, Theme::radius);
            g.setColour (Theme::text);
            g.drawText (text, box, torq::Justification::centred);
        }
    }
}

void WaveformView::resized()
{
    scrollBar.setVisible (engine.document.hasAudio());
    scrollBar.setBounds (getLocalBounds().removeFromBottom (scrollBarHeight));
    setView (viewStart, framesPerPixel);
}

void WaveformView::drawEmpty (torq::Graphics& g, torq::Rectangle<int> area)
{
    // The home screen: a welcome with buttons to start, then the recent files, sessions and
    // projects as cards with a picture of each, then where to drop a file.
    std::vector<std::pair<torq::Rectangle<int>, torq::File>> links;
    std::vector<std::pair<torq::Rectangle<int>, HomeAction>> buttons;
    torq::Array<torq::File> recent;

    if (getRecentFiles != nullptr)
        for (auto& f : getRecentFiles())
            if (recent.size() < 12)
                recent.add (f);

    constexpr int cardWidth = 216, cardHeight = 172, cardGap = 16, pictureHeight = 104;
    const auto light = Theme::current().light;
    const auto brand = Theme::wordmarkColour();

    // Subtle radial brand atmosphere behind the full-bleed Console Precision Launch Hub.
    if (! light)
    {
        g.setGradientFill (torq::ColourGradient (brand.withAlpha (0.09f), (float) area.getX() + (float) area.getWidth() * 0.16f, (float) area.getY(),
                                                 torq::Colours::transparentBlack, (float) area.getX() + (float) area.getWidth() * 0.16f,
                                                 (float) area.getY() + (float) area.getHeight() * 0.58f, true));
        g.fillRect (area);
    }

    auto page = area.reduced (torq::jlimit (20, 48, area.getWidth() / 20), 28);
    const auto across = torq::jlimit (1, 4, (page.getWidth() + cardGap) / (cardWidth + cardGap));
    const auto width = torq::jmin (page.getWidth(), torq::jmax (520, across * (cardWidth + cardGap) - cardGap));
    const auto showQuickTiles = recent.size() <= across && page.getWidth() >= 460;
    const auto quickTwoRow = page.getWidth() < 700;
    const auto quickHeight = showQuickTiles ? (quickTwoRow ? 186 : 116) : 0;
    const auto rows = recent.isEmpty() ? 0 : (recent.size() + across - 1) / across;
    const auto height = 46 + 26 + 52 + quickHeight + (rows > 0 ? 36 + rows * (cardHeight + cardGap) : 0) + 46;
    page = page.withSizeKeepingCentre (width, torq::jmin (page.getHeight(), height)).withY (torq::jmax (page.getY(), area.getCentreY() - height / 2));

    // Branded header: vertical Hot Orange accent bar + TORQ (strong) WAVE (brand orange) + offline pill.
    auto headerRow = page.removeFromTop (44);
    g.setColour (brand);
    g.fillRoundedRectangle ((float) headerRow.getX(), (float) headerRow.getCentreY() - 13.0f, 4.0f, 26.0f, 2.0f);

    const auto titleFont = torq::FontOptions (28.0f, torq::Font::bold);
    g.setFont (titleFont);
    const auto torqW = torq::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), "TORQ");
    const auto waveW = torq::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), "WAVE");
    auto brandBox = headerRow.withTrimmedLeft (14);
    g.setColour (Theme::textStrong);
    g.drawText ("TORQ", brandBox.removeFromLeft (torqW + 2), torq::Justification::centredLeft, false);
    g.setColour (brand);
    g.drawText ("WAVE", brandBox.removeFromLeft (waveW + 4), torq::Justification::centredLeft, false);

    if (brandBox.getWidth() >= 250)
    {
        const torq::String pillText (torq::CharPointer_UTF8 ("100% Offline  \xc2\xb7  Zero Telemetry  \xc2\xb7  AGPL-3.0"));
        g.setFont (torq::FontOptions (11.5f));
        const auto pw = torq::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), pillText) + 20;
        const auto pill = headerRow.removeFromRight (torq::jmin (pw, brandBox.getWidth() - 12)).withSizeKeepingCentre (torq::jmin (pw, brandBox.getWidth() - 12), 22).toFloat();
        g.setColour (Theme::surface);
        g.fillRoundedRectangle (pill, 11.0f);
        g.setColour (Theme::line);
        g.drawRoundedRectangle (pill.reduced (0.5f), 11.0f, 1.0f);
        g.setColour (Theme::dimText);
        g.drawText (pillText, pill.toNearestInt(), torq::Justification::centred, true);
    }

    g.setColour (Theme::dimText);
    g.setFont (torq::FontOptions (14.5f));
    g.drawText ("Open something you were working on, or start something new.", page.removeFromTop (26), torq::Justification::centredLeft);
    page.removeFromTop (14);

    // The buttons, each as wide as its words, styled with Hardware Console bevels.
    auto row = page.removeFromTop (34);
    std::vector<std::pair<HomeAction, const char*>> actions { { HomeAction::newFile, "New File" }, { HomeAction::open, "Open..." },
                                                              { HomeAction::newSession, "New Session" },
                                                              { HomeAction::openProject, "Open Project..." }, { HomeAction::guide, "User Guide" } };

    if (canContinueLeftOff != nullptr && canContinueLeftOff())
        actions.insert (actions.begin(), { HomeAction::continueLeftOff, "Continue Where You Left Off" });

    for (const auto& [action, label] : actions)
    {
        const auto first = (actions.front().first == action);
        g.setFont (torq::FontOptions (14.0f, first ? torq::Font::bold : torq::Font::plain));
        const auto w = torq::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), label) + 34;

        if (w > row.getWidth())
            break;

        const auto button = row.removeFromLeft (w);
        row.removeFromLeft (10);
        const auto hovered = (int) buttons.size() == hoveredButton;
        const auto bf = button.toFloat().reduced (0.5f);

        if (first)
        {
            auto baseCol = light ? Theme::accent : Theme::accent.darker (0.28f);
            if (hovered)
                baseCol = baseCol.brighter (0.09f);
            if (! light)
            {
                g.setColour (Theme::accent.withAlpha (hovered ? 0.24f : 0.16f));
                g.fillRoundedRectangle (bf.expanded (1.0f), 6.0f);
            }
            g.setGradientFill (torq::ColourGradient (baseCol.brighter (0.14f), 0.0f, bf.getY(),
                                                     baseCol.darker (0.20f), 0.0f, bf.getBottom(), false));
            g.fillRoundedRectangle (bf, 5.0f);
            g.setColour (torq::Colours::white.withAlpha (light ? 0.25f : 0.20f));
            g.drawHorizontalLine ((int) std::round (bf.getY() + 1.0f), bf.getX() + 5.0f, bf.getRight() - 5.0f);
            g.setColour (light ? Theme::accent.darker (0.12f) : Theme::accentLight.withAlpha (0.85f));
            g.drawRoundedRectangle (bf, 5.0f, 1.0f);
            g.setColour (torq::Colours::white);
        }
        else
        {
            const auto fill = hovered ? Theme::hover : Theme::raised;
            g.setGradientFill (torq::ColourGradient (fill.brighter (light ? 0.08f : 0.06f), 0.0f, bf.getY(),
                                                     fill.darker (light ? 0.05f : 0.11f), 0.0f, bf.getBottom(), false));
            g.fillRoundedRectangle (bf, 5.0f);
            g.setColour (torq::Colours::white.withAlpha (light ? 0.62f : 0.08f));
            g.drawHorizontalLine ((int) std::round (bf.getY() + 1.0f), bf.getX() + 5.0f, bf.getRight() - 5.0f);
            g.setColour (hovered ? Theme::lineStrong.brighter (0.15f) : (light ? Theme::lineStrong : Theme::line.interpolatedWith (Theme::lineStrong, 0.60f)));
            g.drawRoundedRectangle (bf, 5.0f, 1.0f);
            g.setColour (hovered ? Theme::textStrong : Theme::text);
        }

        g.drawText (label, button, torq::Justification::centred);
        buttons.emplace_back (button, action);
    }

    page.removeFromTop (20);

    // Quick Start console tiles when the full-bleed hub has generous breathing room.
    if (showQuickTiles)
    {
        auto qHdr = page.removeFromTop (20);
        g.setColour (brand);
        g.fillRoundedRectangle ((float) qHdr.getX(), (float) qHdr.getCentreY() - 5.5f, 3.0f, 11.0f, 1.5f);
        g.setFont (torq::FontOptions (11.5f, torq::Font::bold));
        g.setColour (Theme::dimText);
        g.drawText ("QUICK START", qHdr.withTrimmedLeft (9), torq::Justification::centredLeft);
        page.removeFromTop (10);

        struct QuickTile { HomeAction action; const char* tag; const char* title; const char* sub; torq::Colour tint; };
        const QuickTile tiles[] {
            { HomeAction::newSession,  "DAW",   "Multitrack Session",  "Audio, MIDI, synths & mixer",    brand },
            { HomeAction::newFile,     "EDIT",  "New Audio File",      "Waveform, spectral & mastering", Theme::waveform },
            { HomeAction::open,        "OPEN",  "Open Audio / Session","WAV, FLAC, MP3, MP4, .tqsession",Theme::accent },
            { HomeAction::openProject, "PROJ",  "Open Project",        "Workspace, rack & linked files", torq::Colour (0xffa47ae8) }
        };

        const int tCols = quickTwoRow ? 2 : 4;
        const int tRows = quickTwoRow ? 2 : 1;
        constexpr int tGap = 12;
        constexpr int tRowH = 68;
        auto tileArea = page.removeFromTop (tRows * tRowH + (tRows - 1) * tGap);
        const int tw = (tileArea.getWidth() - tGap * (tCols - 1)) / tCols;
        for (int i = 0; i < 4; ++i)
        {
            const int col = i % tCols;
            const int rowIdx = i / tCols;
            const auto tb = torq::Rectangle<int> (tileArea.getX() + col * (tw + tGap), tileArea.getY() + rowIdx * (tRowH + tGap), tw, tRowH);
            const auto tf = tb.toFloat();
            const auto hovered = (int) buttons.size() == hoveredButton;
            const auto bg = hovered ? Theme::hover : Theme::surface;
            g.setGradientFill (torq::ColourGradient (bg.brighter (light ? 0.02f : 0.04f), 0.0f, tf.getY(),
                                                     bg.darker (light ? 0.02f : 0.05f), 0.0f, tf.getBottom(), false));
            g.fillRoundedRectangle (tf, 7.0f);
            g.setColour (torq::Colours::white.withAlpha (light ? 0.65f : 0.06f));
            g.drawHorizontalLine ((int) std::round (tf.getY() + 1.0f), tf.getX() + 7.0f, tf.getRight() - 7.0f);
            g.setColour (hovered ? tiles[i].tint : Theme::line);
            g.drawRoundedRectangle (tf.reduced (0.5f), 7.0f, hovered ? 1.25f : 1.0f);

            auto in = tb.reduced (12, 10);
            auto tagR = in.removeFromTop (16).removeFromLeft (42).toFloat();
            g.setColour (tiles[i].tint.withAlpha (light ? 0.14f : 0.22f));
            g.fillRoundedRectangle (tagR, 3.0f);
            g.setColour (light ? tiles[i].tint.darker (0.20f) : tiles[i].tint.brighter (0.20f));
            g.setFont (torq::FontOptions (9.0f, torq::Font::bold));
            g.drawText (tiles[i].tag, tagR.toNearestInt(), torq::Justification::centred, false);

            in.removeFromTop (4);
            g.setColour (Theme::textStrong);
            g.setFont (torq::FontOptions (12.5f, torq::Font::bold));
            g.drawText (tiles[i].title, in.removeFromTop (17), torq::Justification::centredLeft, true);

            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (10.5f));
            g.drawText (tiles[i].sub, in.removeFromTop (15), torq::Justification::centredLeft, true);

            buttons.emplace_back (tb, tiles[i].action);
        }
        page.removeFromTop (14);
    }

    if (! recent.isEmpty())
    {
        auto recentHdr = page.removeFromTop (20);
        g.setColour (brand);
        g.fillRoundedRectangle ((float) recentHdr.getX(), (float) recentHdr.getCentreY() - 5.5f, 3.0f, 11.0f, 1.5f);
        g.setFont (torq::FontOptions (11.5f, torq::Font::bold));
        g.setColour (Theme::dimText);
        g.drawText ("RECENT", recentHdr.withTrimmedLeft (9), torq::Justification::centredLeft);
        page.removeFromTop (14);

        const auto home = torq::File::getSpecialLocation (torq::File::userHomeDirectory).getFullPathName();
        const auto today = torq::Time::getCurrentTime().formatted ("%Y-%m-%d");

        for (int i = 0; i < recent.size(); ++i)
        {
            const auto& f = recent[i];
            const auto card = torq::Rectangle<int> (page.getX() + (i % across) * (cardWidth + cardGap), page.getY() + (i / across) * (cardHeight + cardGap),
                                                    cardWidth, cardHeight);

            if (card.getBottom() > area.getBottom())
                break;

            const auto hovered = i == hoveredRecent;
            const auto cf = card.toFloat();

            // Subtle contact shadow behind each card.
            g.setColour (torq::Colours::black.withAlpha (light ? (hovered ? 0.11f : 0.06f) : (hovered ? 0.36f : 0.24f)));
            g.fillRoundedRectangle (cf.translated (0.0f, hovered ? 2.5f : 1.5f), 7.0f);

            const auto cardBg = hovered ? Theme::hover : Theme::surface;
            g.setGradientFill (torq::ColourGradient (cardBg.brighter (light ? 0.03f : 0.04f), 0.0f, cf.getY(),
                                                     cardBg.darker (light ? 0.02f : 0.05f), 0.0f, cf.getBottom(), false));
            g.fillRoundedRectangle (cf, 7.0f);
            g.setColour (torq::Colours::white.withAlpha (light ? 0.65f : 0.07f));
            g.drawHorizontalLine ((int) std::round (cf.getY() + 1.0f), cf.getX() + 7.0f, cf.getRight() - 7.0f);
            g.setColour (hovered ? Theme::accent : Theme::line);
            g.drawRoundedRectangle (cf.reduced (0.5f), 7.0f, hovered ? 1.25f : 1.0f);

            auto inside = card.reduced (8);
            const auto picture = inside.removeFromTop (pictureHeight).toFloat();

            if (homePictures != nullptr)
            {
                Home::drawPicture (g, picture, f, *homePictures);
            }
            else
            {
                g.setColour (Theme::canvas);
                g.fillRoundedRectangle (picture, Theme::radius);
            }

            g.setColour (Theme::line.withAlpha (0.65f));
            g.drawRoundedRectangle (picture.reduced (0.5f), Theme::radius, 1.0f);

            inside.removeFromTop (6);
            g.setColour (hovered ? Theme::accentLight : Theme::textStrong);
            g.setFont (torq::FontOptions (13.5f, torq::Font::bold));
            g.drawText (f.getFileNameWithoutExtension(), inside.removeFromTop (20), torq::Justification::centredLeft, true);

            const auto kind = Home::kindOf (f);
            const auto when = f.getLastModificationTime();
            const auto whenText = when.formatted ("%Y-%m-%d") == today ? "Today " + when.formatted ("%H:%M") : when.formatted ("%e %b %Y").trim();
            const auto kindLabel = kind == Home::Kind::audio ? f.getFileExtension().substring (1).toUpperCase()
                                 : kind == Home::Kind::session ? torq::String ("SESSION")
                                                               : torq::String ("PROJECT");
            const auto badgeCol = kind == Home::Kind::session ? Theme::accent
                                : kind == Home::Kind::project ? brand
                                                              : Theme::waveform;

            auto metaRow = inside.removeFromTop (18);
            g.setFont (torq::FontOptions (9.5f, torq::Font::bold));
            const auto bw = torq::jmin (64, torq::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), kindLabel) + 10);
            const auto badgeRect = metaRow.removeFromLeft (bw).reduced (0, 2).toFloat();
            g.setColour (badgeCol.withAlpha (light ? 0.14f : 0.20f));
            g.fillRoundedRectangle (badgeRect, 3.0f);
            g.setColour (badgeCol.withAlpha (light ? 0.50f : 0.55f));
            g.drawRoundedRectangle (badgeRect.reduced (0.5f), 3.0f, 0.8f);
            g.setColour (light ? badgeCol.darker (0.25f) : badgeCol.brighter (0.25f));
            g.drawText (kindLabel, badgeRect.toNearestInt(), torq::Justification::centred, false);

            metaRow.removeFromLeft (6);
            g.setFont (torq::FontOptions (11.5f));
            g.setColour (Theme::dimText);
            g.drawText (whenText, metaRow, torq::Justification::centredLeft, true);

            g.setColour (Theme::faintText);
            g.setFont (torq::FontOptions (11.5f));
            g.drawText (f.getParentDirectory().getFullPathName().replace (home, "~"), inside.removeFromTop (16), torq::Justification::centredLeft, true);
            links.emplace_back (card, f);
        }

        page.removeFromTop (rows * (cardHeight + cardGap));
    }

    page.removeFromTop (6);
    const auto dropBox = page.removeFromTop (32).toFloat();
    g.setColour (Theme::surface.withAlpha (light ? 0.70f : 0.45f));
    g.fillRoundedRectangle (dropBox, 6.0f);
    g.setColour (Theme::line.withAlpha (0.80f));
    g.drawRoundedRectangle (dropBox.reduced (0.5f), 6.0f, 1.0f);
    g.setColour (Theme::dimText);
    g.setFont (torq::FontOptions (12.0f));
    g.drawText ("Drop any WAV, FLAC, MP3, OGG, MP4, MIDI, or .tqsession file anywhere to open it.",
                dropBox.toNearestInt(), torq::Justification::centred, true);

    recentLinks = std::move (links);
    homeButtons = std::move (buttons);
}

//==============================================================================
void WaveformView::mouseDown (const torq::MouseEvent& e)
{
    if (! engine.document.hasAudio())
    {
        for (auto& [area, action] : homeButtons)
            if (area.contains (e.getPosition()) && onHomeAction != nullptr)
            {
                const auto chosen = action;   // the click may open a file, which repaints the screen
                onHomeAction (chosen);
                return;
            }

        for (auto& [area, file] : recentLinks)
            if (area.contains (e.getPosition()) && onRecentFileClicked != nullptr)
            {
                const auto chosen = file;   // the click may open it, which repaints the list
                onRecentFileClicked (chosen);
                return;
            }

        return;
    }

    if (const auto ch = dividerAt (e.position); ch >= 0)
    {
        dividerChannel = ch;
        return;
    }

    if (const auto handle = fadeHandleAt (e.position); handle >= 0 && ! e.mods.isPopupMenu())
    {
        fadeDragged = handle;
        fadeAtDragStart = getFade (handle == 1);
        return;
    }

    // Dragging along the ruler while stopped scrubs: the sound under the mouse is heard as it moves.
    if (e.position.y < (float) rulerHeight && ! e.mods.isPopupMenu() && ! engine.getPlayer().isPlaying()
        && engine.getPlayer().getMode() == DocumentPlayerProcessor::Mode::document)
    {
        const auto frame = torq::jlimit ((torq::int64) 0, engine.document.getNumFrames(), xToFrame (e.position.x));
        scrubbing = true;
        engine.getPlayer().getScrubber().start (frame);
        setCursor (frame);
        return;
    }

    if (const auto index = markerAt (e.position); index >= 0)
    {
        const auto& m = engine.document.getMarkers()[(size_t) index];

        if (e.mods.isPopupMenu())
        {
            showMarkerMenu (index);
            return;
        }

        band = {};

        if (m.isRegion())
            setSelection ({ m.start, m.getEnd() });
        else
            setCursor (m.start);

        draggedMarker = index;
        dragMarkers = engine.document.getMarkers();
        dragGrabOffset = xToFrame (e.position.x) - m.start;
        markerWasMoved = false;
        return;
    }

    if (getMarkerLane().toFloat().contains (e.position))
        return;

    if (e.mods.isPopupMenu() && onContextMenu != nullptr)
    {
        onContextMenu();
        return;
    }

    // The hand tool, or the middle button with any tool: the view is dragged along.
    if (tool == SpectralTool::hand || e.mods.isMiddleButtonDown())
    {
        panning = true;
        panFromX = e.position.x;
        panFromView = viewStart;
        setMouseCursor (torq::MouseCursor::DraggingHandCursor);
        return;
    }

    // The edges and corners of a spectral box drag to resize it (with the time or box tool).
    if ((tool == SpectralTool::time || tool == SpectralTool::box) && ! e.mods.isAltDown() && ! e.mods.isShiftDown())
    {
        int lane = -1;

        if (const auto edges = boxEdgeAt (e.position, lane); edges != 0)
        {
            boxGrabbed = edges;
            grabLane = lane;
            boxTimeAtGrab = selection;
            boxBandAtGrab = band;
            return;
        }
    }

    // A box of time and frequency in a spectrogram: a plain drag with the box tool, Option-drag
    // with the time tool (with the lasso or brush, Option draws a stroke that takes from the
    // drawing). Shift extends the time selection with either.
    if ((tool == SpectralTool::box ? ! e.mods.isAltDown() : tool == SpectralTool::time && e.mods.isAltDown()) && ! e.mods.isShiftDown())
    {
        const auto channels = engine.document.getNumChannels();
        const auto area = getWaveArea();

        for (int ch = 0; ch < channels; ++ch)
        {
            const auto spectrum = getLane (ch, channels).spectrum.translated (area.getX(), area.getY());

            if (spectrum.contains (e.position.toInt()))
            {
                bandLane = ch;
                bandAnchor = Spectrogram::yToFrequency (e.position.y - (float) spectrum.getY(), engine.document.getSampleRate(), spectrum.getHeight());
                dragAnchor = snapped (xToFrame (e.position.x));
                band = {};
                setCursor (dragAnchor);
                return;
            }
        }
    }

    bandLane = -1;
    band = {};

    // The lasso and brush draw in a spectrogram; Shift adds to what is drawn, Option takes from it.
    if (tool == SpectralTool::lasso || tool == SpectralTool::brush)
    {
        int channel = -1;
        const auto spectrum = spectrumAt (e.position, channel);

        if (channel >= 0)
        {
            const auto subtracting = e.mods.isAltDown() && ! shape.isEmpty();

            if (! e.mods.isShiftDown() && ! subtracting)
                shape = {};

            SpectralEdit::Stroke stroke;
            stroke.strength = tool == SpectralTool::brush ? brushStrength : 1.0f;
            stroke.subtract = subtracting;
            shape.strokes.push_back (std::move (stroke));

            dragAnchor = xToFrame (e.position.x);
            shapeLane = channel;
            lastDrawn = { -1.0f, -1.0f };
            drawAt (e.position, spectrum);
            return;
        }
    }

    shape = {};

    const auto frame = snapped (xToFrame (e.position.x));

    if (e.mods.isShiftDown())
    {
        // Extend from whichever edge is farther away.
        const auto anchorAtStart = std::abs (frame - selection.getStart()) > std::abs (frame - selection.getEnd());
        dragAnchor = anchorAtStart ? selection.getStart() : selection.getEnd();
        setSelection (torq::Range<torq::int64>::between (dragAnchor, frame));
    }
    else
    {
        dragAnchor = frame;
        setCursor (frame);
    }
}

void WaveformView::mouseDrag (const torq::MouseEvent& e)
{
    if (! engine.document.hasAudio())
        return;

    if (panning)
    {
        setView (panFromView - (double) (e.position.x - panFromX) * framesPerPixel, framesPerPixel);
        return;
    }

    if (fadeDragged >= 0)
    {
        dragFade (e);
        return;
    }

    if (dividerChannel >= 0)
    {
        const auto area = getWaveArea();
        const auto laneHeight = area.getHeight() / torq::jmax (1, engine.document.getNumChannels());
        const auto top = area.getY() + laneHeight * dividerChannel;
        setWaveformShare ((e.position.y - (float) top) / (float) torq::jmax (1, laneHeight));
        return;
    }

    if (scrubbing)
    {
        const auto frame = torq::jlimit ((torq::int64) 0, engine.document.getNumFrames(), xToFrame (e.position.x));
        engine.getPlayer().getScrubber().moveTo (frame);
        setCursor (frame);
        return;
    }

    if (draggedMarker >= 0)
    {
        if (! markerWasMoved && e.getDistanceFromDragStart() < 3)
            return;

        auto& m = dragMarkers[(size_t) draggedMarker];
        const auto length = engine.document.getNumFrames();
        m.start = torq::jlimit ((torq::int64) 0, length - m.length, xToFrame (e.position.x) - dragGrabOffset);
        markerWasMoved = true;

        if (m.isRegion())
            setSelection ({ m.start, m.getEnd() });
        else
            setCursor (m.start);

        return;
    }

    if (e.mouseDownPosition.y < (float) getWaveArea().getY())
        return;

    // Auto-scroll when dragging past the edges.
    if (e.position.x < 0.0f)
        setView (viewStart + e.position.x * framesPerPixel * 0.1, framesPerPixel);
    else if (e.position.x > (float) getWidth())
        setView (viewStart + (e.position.x - (float) getWidth()) * framesPerPixel * 0.1, framesPerPixel);

    if (shapeLane >= 0)
    {
        const auto area = getWaveArea();
        drawAt (e.position, getLane (shapeLane, engine.document.getNumChannels()).spectrum.translated (area.getX(), area.getY()));
        return;
    }

    const auto frame = snapped (xToFrame (e.position.x));

    // A grabbed edge or corner of the box follows the mouse; the other edges stay where they were.
    if (boxGrabbed != 0)
    {
        const auto area = getWaveArea();
        const auto spectrum = getLane (grabLane, engine.document.getNumChannels()).spectrum.translated (area.getX(), area.getY());
        const auto y = torq::jlimit ((float) spectrum.getY(), (float) spectrum.getBottom(), e.position.y);
        const auto frequency = Spectrogram::yToFrequency (y - (float) spectrum.getY(), engine.document.getSampleRate(), spectrum.getHeight());
        auto time = boxTimeAtGrab;
        auto hz = boxBandAtGrab;

        if ((boxGrabbed & boxLeft) != 0)    time = torq::Range<torq::int64>::between (frame, time.getEnd());
        if ((boxGrabbed & boxRight) != 0)   time = torq::Range<torq::int64>::between (time.getStart(), frame);
        if ((boxGrabbed & boxTop) != 0)     hz = torq::Range<double>::between (hz.getStart(), frequency);
        if ((boxGrabbed & boxBottom) != 0)  hz = torq::Range<double>::between (frequency, hz.getEnd());

        band = hz;
        setSelection (time);
        return;
    }

    if (bandLane >= 0)
    {
        const auto area = getWaveArea();
        const auto spectrum = getLane (bandLane, engine.document.getNumChannels()).spectrum.translated (area.getX(), area.getY());
        const auto y = torq::jlimit ((float) spectrum.getY(), (float) spectrum.getBottom(), e.position.y);
        const auto frequency = Spectrogram::yToFrequency (y - (float) spectrum.getY(), engine.document.getSampleRate(), spectrum.getHeight());
        band = torq::Range<double>::between (bandAnchor, frequency);
    }

    setSelection (torq::Range<torq::int64>::between (dragAnchor, frame));
}

void WaveformView::mouseUp (const torq::MouseEvent&)
{
    if (panning)
    {
        panning = false;
        setMouseCursor (tool == SpectralTool::hand ? torq::MouseCursor::DraggingHandCursor : torq::MouseCursor::NormalCursor);
        return;
    }

    if (scrubbing)
    {
        scrubbing = false;
        engine.getPlayer().getScrubber().stop();
        return;
    }

    if (boxGrabbed != 0)
    {
        boxGrabbed = 0;
        grabLane = -1;
        return;
    }

    if (shapeLane >= 0)
    {
        shapeLane = -1;
        strokeVersion = engine.document.getVersion();
        std::erase_if (shape.strokes, [] (auto& s) { return s.isEmpty(); });

        if (shape.isEmpty())
            setCursor (dragAnchor);
        else
            setSelection (shapeSpan());

        return;
    }

    if (fadeDragged >= 0)
    {
        applyPendingFade();
        fadeDragged = -1;
        repaint();
        return;
    }

    if (dividerChannel >= 0)
    {
        dividerChannel = -1;

        if (onWaveformShareChanged != nullptr)
            onWaveformShareChanged (waveShare);

        return;
    }

    if (draggedMarker < 0)
        return;

    const auto moved = std::exchange (markerWasMoved, false);
    const auto markers = std::move (dragMarkers);
    const auto name = markers[(size_t) draggedMarker].name;
    draggedMarker = -1;

    if (moved)
        engine.document.setMarkers (markers, "Move " + name);

    repaint();
}

void WaveformView::mouseMove (const torq::MouseEvent& e)
{
    if (! engine.document.hasAudio())
    {
        auto over = -1, overButton = -1;

        for (size_t i = 0; i < recentLinks.size(); ++i)
            if (recentLinks[i].first.contains (e.getPosition()))
                over = (int) i;

        for (size_t i = 0; i < homeButtons.size(); ++i)
            if (homeButtons[i].first.contains (e.getPosition()))
                overButton = (int) i;

        if (over != hoveredRecent || overButton != hoveredButton)
        {
            hoveredRecent = over;
            hoveredButton = overButton;
            repaint();
        }

        setMouseCursor (over >= 0 || overButton >= 0 ? torq::MouseCursor::PointingHandCursor : torq::MouseCursor::NormalCursor);
        return;
    }

    int channel = -1;
    const auto overSpectrum = ! spectrumAt (e.position, channel).isEmpty();
    const auto hover = tool == SpectralTool::brush && overSpectrum && ! e.mods.isAltDown() ? e.position : torq::Point<float> (-1.0f, -1.0f);

    if (hover != brushHover)
    {
        brushHover = hover;
        repaint();
    }

    int grabLaneHere = -1;
    const auto edges = (tool == SpectralTool::time || tool == SpectralTool::box) && fadeHandleAt (e.position) < 0 ? boxEdgeAt (e.position, grabLaneHere) : 0;

    if (edges != 0)
        setMouseCursor (edges == (boxLeft | boxTop) ? torq::MouseCursor::TopLeftCornerResizeCursor
                        : edges == (boxRight | boxTop) ? torq::MouseCursor::TopRightCornerResizeCursor
                        : edges == (boxLeft | boxBottom) ? torq::MouseCursor::BottomLeftCornerResizeCursor
                        : edges == (boxRight | boxBottom) ? torq::MouseCursor::BottomRightCornerResizeCursor
                        : (edges & (boxLeft | boxRight)) != 0 ? torq::MouseCursor::LeftRightResizeCursor
                                                              : torq::MouseCursor::UpDownResizeCursor);
    else if (tool == SpectralTool::hand)
        setMouseCursor (torq::MouseCursor::DraggingHandCursor);
    else if (tool == SpectralTool::lasso && overSpectrum && fadeHandleAt (e.position) < 0)
        setMouseCursor (lassoPointer);
    else
        setMouseCursor (fadeHandleAt (e.position) >= 0 ? torq::MouseCursor::UpDownLeftRightResizeCursor
                        : tool != SpectralTool::time && overSpectrum ? torq::MouseCursor::CrosshairCursor
                        : dividerAt (e.position) >= 0 ? torq::MouseCursor::UpDownResizeCursor
                        : markerAt (e.position) >= 0 ? torq::MouseCursor::DraggingHandCursor
                                                     : torq::MouseCursor::NormalCursor);
}

void WaveformView::mouseExit (const torq::MouseEvent&)
{
    if (brushHover.x >= 0.0f)
    {
        brushHover = { -1.0f, -1.0f };
        repaint();
    }
    if (hoveredRecent >= 0 || hoveredButton >= 0)
    {
        hoveredRecent = hoveredButton = -1;
        repaint();
    }
    setMouseCursor (torq::MouseCursor::NormalCursor);
}

void WaveformView::mouseDoubleClick (const torq::MouseEvent& e)
{
    if (const auto handle = fadeHandleAt (e.position); handle >= 0)
    {
        fades.set (engine.document, handle == 1, {});
        repaint();
    }
    else if (const auto index = markerAt (e.position); index >= 0)
        renameMarker (index);
    else if (engine.document.hasAudio() && e.position.y >= (float) getWaveArea().getY() && dividerAt (e.position) < 0)
        selectAll();
}

void WaveformView::renameMarker (int index)
{
    const auto& markers = engine.document.getMarkers();

    if (! torq::isPositiveAndBelow (index, (int) markers.size()))
        return;

    const auto old = markers[(size_t) index];
    auto* box = new torq::AlertWindow ("Rename", {}, torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", old.name);
    box->addButton ("Rename", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, old] (int result)
    {
        const auto name = box->getTextEditorContents ("name").trim();

        if (result != 1 || name.isEmpty() || name == old.name)
            return;

        // Find it again by value: the markers may have changed while the box was open.
        auto current = engine.document.getMarkers();

        if (auto it = std::find (current.begin(), current.end(), old); it != current.end())
        {
            it->name = name;
            engine.document.setMarkers (std::move (current), "Rename " + old.name);
        }
    }), true);
}

void WaveformView::showMarkerMenu (int index)
{
    const auto old = engine.document.getMarkers()[(size_t) index];
    torq::PopupMenu menu;
    menu.addItem ("Rename...", [this, index] { renameMarker (index); });
    menu.addItem ("Delete " + old.name, [this, old]
    {
        auto markers = engine.document.getMarkers();

        if (auto it = std::find (markers.begin(), markers.end(), old); it != markers.end())
        {
            markers.erase (it);
            engine.document.setMarkers (std::move (markers), "Delete " + old.name);
        }
    });
    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

void WaveformView::mouseWheelMove (const torq::MouseEvent& e, const torq::MouseWheelDetails& wheel)
{
    if (e.mods.isAltDown() && wheel.deltaY != 0.0f)
        setVerticalZoom (verticalZoom * std::pow (2.0, (double) wheel.deltaY * 2.0));
    else if (std::abs (wheel.deltaX) > std::abs (wheel.deltaY))
        setView (viewStart - (double) wheel.deltaX * getWidth() * framesPerPixel * 0.5, framesPerPixel);
    else if (e.mods.isShiftDown() && wheel.deltaY != 0.0f)      // Shift and the wheel: along the file, for a mouse with one wheel
        setView (viewStart - (double) wheel.deltaY * getWidth() * framesPerPixel * 0.5, framesPerPixel);
    else if (wheel.deltaY != 0.0f)
        zoomAround (e.position.x, std::pow (2.0, (double) -wheel.deltaY * 2.0));
}

void WaveformView::mouseMagnify (const torq::MouseEvent& e, float scaleFactor)
{
    if (scaleFactor > 0.0f)
        zoomAround (e.position.x, 1.0 / (double) scaleFactor);
}

void WaveformView::scrollBarMoved (torq::ScrollBar*, double newRangeStart)
{
    setView (newRangeStart, framesPerPixel);
}

//==============================================================================
namespace
{
    /** Audio, or a session or project (which take the place of what is open). */
    bool opensOnDrop (const torq::File& f, torq::AudioFormatManager& formats)
    {
        return formats.findFormatForFileExtension (f.getFileExtension()) != nullptr || f.hasFileExtension ("tqsession;tqproject;sbsession;sbproject");
    }
}

bool WaveformView::isInterestedInFileDrag (const torq::StringArray& files)
{
    for (auto& path : files)
        if (opensOnDrop (torq::File (path), engine.formatManager))
            return true;

    return false;
}

void WaveformView::filesDropped (const torq::StringArray& files, int, int)
{
    torq::Array<torq::File> audio;

    for (auto& path : files)
        if (opensOnDrop (torq::File (path), engine.formatManager))
            audio.add (torq::File (path));

    if (onFilesDropped != nullptr && ! audio.isEmpty())
        onFilesDropped (audio);
}

void WaveformView::changeListenerCallback (torq::ChangeBroadcaster*)
{
    if (engine.document.getResetCount() != lastResetCount)
    {
        // A new file: fit it to the window.
        lastResetCount = engine.document.getResetCount();
        lastVersion = engine.document.getVersion();
        zoomToFit();
        setCursor (0);
        return;
    }

    if (engine.document.getVersion() != lastVersion)
    {
        // An edit, undo or redo: keep the view, clamp the selection to the new length.
        lastVersion = engine.document.getVersion();
        const auto length = engine.document.getNumFrames();
        setView (viewStart, framesPerPixel);
        setSelection ({ torq::jmin (selection.getStart(), length), torq::jmin (selection.getEnd(), length) });
        invalidateWaveform();
    }

    // Markers (or the saved state) changed; the waveform image is still good.
    repaint();
}

void WaveformView::timerCallback()
{
    engine.document.releaseUnusedSnapshots();

    if (fadeDragged >= 0 && fadePending)
        applyPendingFade();

    auto& player = engine.getPlayer();

    if (! player.isPlaying())
        return;

    // Stop at the end of a played range (once its last frames have come through the effects), and
    // keep the playhead on screen.
    const auto pos = player.getHeardFrame();

    if (player.getStopFrame() >= 0 && pos >= player.getStopFrame())
        player.pause();

    const auto x = frameToX (pos);

    if (x > getWidth() * 0.95 || x < 0.0)
        setView ((double) pos - getWidth() * framesPerPixel * 0.05, framesPerPixel);

    repaint();
}

//==============================================================================
void WaveformView::clearSpectralSelection()
{
    band = {};
    shape = {};
    repaint();
}

void WaveformView::setSpectralTool (SpectralTool t)
{
    tool = t;
    brushHover = { -1.0f, -1.0f };
    repaint();
}

void WaveformView::setBrushRadius (float r)
{
    brushRadius = torq::jlimit (minBrushRadius, maxBrushRadius, r);
    repaint();
}

void WaveformView::setBrushStrength (float s)
{
    brushStrength = torq::jlimit (minBrushStrength, 1.0f, std::round (s / brushStrengthStep) * brushStrengthStep);
    repaint();
}

int WaveformView::boxEdgeAt (torq::Point<float> p, int& lane) const
{
    lane = -1;

    if (band.isEmpty() || selection.isEmpty())
        return 0;

    const auto channels = engine.document.getNumChannels();
    const auto area = getWaveArea();
    const auto rate = engine.document.getSampleRate();
    const auto x1 = (float) frameToX (selection.getStart()), x2 = (float) frameToX (selection.getEnd());

    for (int ch = 0; ch < channels; ++ch)
    {
        const auto spectrum = getLane (ch, channels).spectrum.translated (area.getX(), area.getY());

        if (spectrum.isEmpty() || ! spectrum.toFloat().expanded (grabReach).contains (p))
            continue;

        const auto y1 = (float) spectrum.getY() + Spectrogram::frequencyToY (band.getEnd(), rate, spectrum.getHeight());
        const auto y2 = (float) spectrum.getY() + Spectrogram::frequencyToY (band.getStart(), rate, spectrum.getHeight());

        if (p.x < x1 - grabReach || p.x > x2 + grabReach || p.y < y1 - grabReach || p.y > y2 + grabReach)
            return 0;

        int edges = 0;

        if (std::abs (p.x - x1) <= grabReach)       edges |= boxLeft;
        else if (std::abs (p.x - x2) <= grabReach)  edges |= boxRight;

        if (std::abs (p.y - y1) <= grabReach)       edges |= boxTop;
        else if (std::abs (p.y - y2) <= grabReach)  edges |= boxBottom;

        if (edges != 0)
            lane = ch;

        return edges;
    }

    return 0;
}

torq::Rectangle<int> WaveformView::spectrumAt (torq::Point<float> p, int& channel) const
{
    const auto channels = engine.document.getNumChannels();
    const auto area = getWaveArea();

    for (int ch = 0; ch < channels; ++ch)
    {
        const auto spectrum = getLane (ch, channels).spectrum.translated (area.getX(), area.getY());

        if (! spectrum.isEmpty() && spectrum.contains (p.toInt()))
        {
            channel = ch;
            return spectrum;
        }
    }

    channel = -1;
    return {};
}

double WaveformView::octavesPerPixel (torq::Rectangle<int> spectrum) const
{
    return std::log2 (0.5 * engine.document.getSampleRate() / Spectrogram::minFrequency) / torq::jmax (1, spectrum.getHeight());
}

torq::Point<double> WaveformView::toShapePoint (torq::Point<float> p, torq::Rectangle<int> spectrum) const
{
    const auto y = torq::jlimit ((float) spectrum.getY(), (float) spectrum.getBottom(), p.y) - (float) spectrum.getY();
    const auto frequency = Spectrogram::yToFrequency (y, engine.document.getSampleRate(), spectrum.getHeight());
    return { viewStart + (double) p.x * framesPerPixel, std::log2 (frequency) };
}

void WaveformView::drawAt (torq::Point<float> p, torq::Rectangle<int> spectrum)
{
    if (shape.strokes.empty())
        shape.strokes.push_back ({});

    auto& stroke = shape.strokes.back();

    if (tool == SpectralTool::lasso)
    {
        if (lastDrawn.x < 0.0f || p.getDistanceFrom (lastDrawn) >= 2.0f)
        {
            stroke.lasso.push_back (toShapePoint (p, spectrum));
            lastDrawn = p;
        }
    }
    else if (tool == SpectralTool::brush)
    {
        const auto dab = [this, spectrum, &stroke] (torq::Point<float> at)
        {
            const auto c = toShapePoint (at, spectrum);
            stroke.dabs.push_back ({ c.x, c.y, (double) brushRadius * framesPerPixel, (double) brushRadius * octavesPerPixel (spectrum) });
        };

        // Dabs a third of the radius apart along the stroke, so it paints a smooth band.
        const auto step = torq::jmax (1.0f, brushRadius / 3.0f);

        if (lastDrawn.x < 0.0f)
        {
            dab (p);
            lastDrawn = p;
        }
        else
        {
            const auto distance = p.getDistanceFrom (lastDrawn);

            if (distance >= step)
            {
                const auto steps = (int) (distance / step);

                for (int i = 1; i <= steps; ++i)
                    dab (lastDrawn + (p - lastDrawn) * ((float) i * step / distance));

                lastDrawn = lastDrawn + (p - lastDrawn) * ((float) steps * step / distance);
            }
        }

        brushHover = p;
    }

    if (! shape.isEmpty())
        setSelection (shapeSpan());
    else
        repaint();
}

bool WaveformView::canUndoStroke() const
{
    return shapeLane < 0 && ! shape.strokes.empty() && engine.document.getVersion() == strokeVersion;
}

bool WaveformView::undoStroke()
{
    if (! canUndoStroke())
        return false;

    shape.strokes.pop_back();

    if (shape.isEmpty())
    {
        shape = {};
        setCursor (selection.getStart());
    }
    else
        setSelection (shapeSpan());

    return true;
}

torq::Range<torq::int64> WaveformView::shapeSpan() const
{
    if (shape.isEmpty())
        return {};

    const auto span = shape.frames();
    const auto length = engine.document.getNumFrames();
    return { torq::jlimit ((torq::int64) 0, length, (torq::int64) std::floor (span.getStart())),
             torq::jlimit ((torq::int64) 0, length, (torq::int64) std::ceil (span.getEnd())) };
}

void WaveformView::drawShape (torq::Graphics& g)
{
    const auto channels = engine.document.getNumChannels();
    const auto rate = engine.document.getSampleRate();
    const auto wave = getWaveArea();
    const auto hasShape = std::any_of (shape.strokes.begin(), shape.strokes.end(), [] (auto& s) { return s.lasso.size() >= 2 || ! s.dabs.empty(); });

    for (int ch = 0; ch < channels; ++ch)
    {
        const auto spectrum = getLane (ch, channels).spectrum.translated (wave.getX(), wave.getY());

        if (spectrum.isEmpty())
            continue;

        torq::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (spectrum);
        const auto toScreen = [&] (torq::Point<double> p)
        {
            return torq::Point<float> ((float) ((p.x - viewStart) / framesPerPixel),
                                       (float) spectrum.getY() + Spectrogram::frequencyToY (std::exp2 (p.y), rate, spectrum.getHeight()));
        };

        if (hasShape)
        {
            // Each stroke in its order: an adding stroke a white wash as strong as it selects, a
            // taking stroke a dark one, so what it cuts away reads as cut; both edged in black and
            // white dashes that show on any colour. A lasso being drawn is only its line so far,
            // with the edge that will close it when the mouse goes up dotted faintly.
            const auto pixelsPerOctave = 1.0 / octavesPerPixel (spectrum);

            const auto dashedEdge = [&g] (const torq::Path& edge)
            {
                g.setColour (torq::Colours::black.withAlpha (0.85f));
                g.strokePath (edge, torq::PathStrokeType (1.0f));
                const float dashes[] { 4.0f, 4.0f };
                torq::Path dashed;
                torq::PathStrokeType (1.0f).createDashedStroke (dashed, edge, dashes, 2);
                g.setColour (torq::Colours::white);
                g.fillPath (dashed);
            };

            for (auto& stroke : shape.strokes)
            {
                torq::Path fill, outline;

                if (stroke.lasso.size() >= 2)
                {
                    torq::Path p;
                    p.startNewSubPath (toScreen (stroke.lasso.front()));

                    for (size_t i = 1; i < stroke.lasso.size(); ++i)
                        p.lineTo (toScreen (stroke.lasso[i]));

                    if (shapeLane >= 0 && &stroke == &shape.strokes.back() && stroke.dabs.empty())
                    {
                        dashedEdge (p);
                        torq::Path closing;
                        closing.startNewSubPath (toScreen (stroke.lasso.back()));
                        closing.lineTo (toScreen (stroke.lasso.front()));
                        const float dots[] { 1.5f, 3.5f };
                        torq::Path dotted;
                        torq::PathStrokeType (1.0f).createDashedStroke (dotted, closing, dots, 2);
                        g.setColour (torq::Colours::white.withAlpha (0.6f));
                        g.fillPath (dotted);
                        continue;
                    }

                    p.closeSubPath();
                    fill.addPath (p);
                    outline.addPath (p);
                }

                for (auto& d : stroke.dabs)
                {
                    const auto c = toScreen ({ d.frame, d.octave });
                    const auto rx = (float) (d.frameRadius / framesPerPixel), ry = (float) (d.octaveRadius * pixelsPerOctave);
                    fill.addEllipse (c.x - rx, c.y - ry, 2.0f * rx, 2.0f * ry);
                }

                fill.setUsingNonZeroWinding (true);
                g.setColour (stroke.subtract ? torq::Colours::black.withAlpha (0.45f) : torq::Colours::white.withAlpha (0.22f * stroke.strength));
                g.fillPath (fill);
                dashedEdge (outline);
            }
        }

        if (tool == SpectralTool::brush && brushHover.x >= 0.0f && spectrum.toFloat().contains (brushHover))
        {
            // The brush: its size, filled as strongly as it selects.
            const auto circle = torq::Rectangle<float> (2.0f * brushRadius, 2.0f * brushRadius).withCentre (brushHover);
            g.setColour (torq::Colours::white.withAlpha (0.3f * brushStrength));
            g.fillEllipse (circle);
            g.setColour (torq::Colours::white.withAlpha (0.8f));
            g.drawEllipse (circle, 1.0f);
        }
    }
}
