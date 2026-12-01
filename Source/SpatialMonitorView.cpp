#include "SpatialMonitorView.h"
#include "Theme.h"
#include <cmath>

namespace
{
    // Isometric projection of room cube coordinates x in [-1, 1], y in [-1, 1] (front=+1), z in [0, 1]
    torq::Point<float> project3D (float x, float y, float z, torq::Rectangle<float> box) noexcept
    {
        const float cx = box.getCentreX();
        const float cy = box.getCentreY() + box.getHeight() * 0.14f;
        const float sx = box.getWidth() * 0.28f;
        const float sy = box.getHeight() * 0.16f;
        const float sz = box.getHeight() * 0.34f;

        // Slight studio perspective tilt looking from rear-right toward front-left
        const float px = cx + (x * 0.92f - y * 0.34f) * sx;
        const float py = cy - (y * 0.72f + x * 0.18f) * sy - torq::jlimit (-0.3f, 1.0f, z) * sz;
        return { px, py };
    }
}

SpatialMonitorView::SpatialMonitorView (AudioEngine& e, std::function<torq::uint32()> selected)
    : engine (e), getSelectedTrackId (std::move (selected))
{
    addAndMakeVisible (enableSpatialBtn);
    enableSpatialBtn.setTooltip ("Switch the session master to 3D Object-Based Spatial / ADM BWF mode (7.1.2 Bed + up to 118 dynamic objects)");
    enableSpatialBtn.onClick = [this]
    {
        if (syncing) return;
        auto next = *engine.session.getState();
        if (SessionEdits::setSpatial (next, enableSpatialBtn.getToggleState()))
            engine.session.apply (std::move (next), enableSpatialBtn.getToggleState() ? "3D Spatial Master" : "Stereo Master");
        syncFromSession();
    };

    addAndMakeVisible (monitorLabel);
    monitorLabel.setFont (torq::FontOptions (12.0f));
    monitorLabel.setColour (torq::Label::textColourId, Theme::dimText);

    addAndMakeVisible (monitorBox);
    monitorBox.addItem ("Binaural (Headphones)", 1);
    monitorBox.addItem ("Stereo Fold-Down", 2);
    monitorBox.addItem ("5.1 Surround", 3);
    monitorBox.addItem ("7.1 Surround", 4);
    monitorBox.addItem ("7.1.2 Bed", 5);
    monitorBox.addItem ("7.1.4 Spatial", 6);
    monitorBox.addItem ("9.1.6 Spatial", 7);
    monitorBox.onChange = [this]
    {
        if (syncing) return;
        static constexpr SpatialMonitorMode modes[7] = {
            SpatialMonitorMode::binaural, SpatialMonitorMode::stereo, SpatialMonitorMode::surround51,
            SpatialMonitorMode::surround71, SpatialMonitorMode::spatial712, SpatialMonitorMode::spatial714,
            SpatialMonitorMode::spatial916
        };
        const int idx = monitorBox.getSelectedId() - 1;
        if (idx >= 0 && idx < 7)
        {
            auto next = *engine.session.getState();
            if (SessionEdits::setSpatialMonitor (next, modes[idx]))
                engine.session.apply (std::move (next), "Spatial Monitor Format");
        }
    };

    addAndMakeVisible (exportBtn);
    exportBtn.setTooltip ("Export a 48 kHz / 24-bit ITU-R BS.2076 ADM BWF (.wav) master for Dolby Atmos Renderer, Pro Tools, Logic Pro, Nuendo, or Apple Music");
    exportBtn.onClick = [this] { if (onExportAdmBwf) onExportAdmBwf(); };

    addAndMakeVisible (importBtn);
    importBtn.setTooltip ("Import a pro ADM BWF (.wav) master into a Torqwave Spatial session with bed, objects, and 3D automation envelopes");
    importBtn.onClick = [this] { if (onImportAdmBwf) onImportAdmBwf(); };

    addAndMakeVisible (trackTitle);
    trackTitle.setFont (torq::FontOptions (13.0f).withStyle ("Bold"));
    trackTitle.setColour (torq::Label::textColourId, Theme::text);

    addAndMakeVisible (roleBox);
    roleBox.addItem ("7.1.2 Bed", 1);
    roleBox.addItem ("3D Object", 2);
    roleBox.setTooltip ("Route this track into the shared 7.1.2 Bed or as a discrete dynamic 3D Object");
    roleBox.onChange = [this]
    {
        if (syncing || lastTrackId == 0) return;
        const auto role = roleBox.getSelectedId() == 2 ? SpatialRole::object : SpatialRole::bed;
        auto next = *engine.session.getState();
        if (SessionEdits::setTrackSpatialRole (next, lastTrackId, role))
            engine.session.apply (std::move (next), role == SpatialRole::object ? "Track to 3D Object" : "Track to 7.1.2 Bed");
        syncFromSession();
    };

    addAndMakeVisible (binauralBox);
    binauralBox.addItem ("Binaural: Off", 1);
    binauralBox.addItem ("Binaural: Near", 2);
    binauralBox.addItem ("Binaural: Mid", 3);
    binauralBox.addItem ("Binaural: Far", 4);
    binauralBox.setTooltip ("Headphone virtualization room distance cue (stored in ADM metadata)");
    binauralBox.onChange = [this]
    {
        if (syncing || lastTrackId == 0) return;
        static constexpr BinauralMode modes[4] = { BinauralMode::off, BinauralMode::nearField, BinauralMode::mid, BinauralMode::farField };
        const int idx = binauralBox.getSelectedId() - 1;
        if (idx >= 0 && idx < 4)
        {
            auto next = *engine.session.getState();
            if (SessionEdits::setTrackBinauralMode (next, lastTrackId, modes[idx]))
                engine.session.apply (std::move (next), "Binaural Distance");
        }
    };

    addAndMakeVisible (stereoObjBtn);
    stereoObjBtn.setTooltip ("Export stereo object tracks as a linked L/R object pair (checked) or a single mono object");
    stereoObjBtn.onClick = [this]
    {
        if (syncing || lastTrackId == 0) return;
        auto next = *engine.session.getState();
        if (SessionEdits::setTrackSpatialObjectStereo (next, lastTrackId, stereoObjBtn.getToggleState()))
            engine.session.apply (std::move (next), "Object Stereo Pair");
    };

    addAndMakeVisible (pad);
    pad.setSevenOne (true);
    pad.setSpatialMode (true);
    pad.onChange = [this] (const SurroundPan& p, bool dragging)
    {
        applyTrackPan (p, "Spatial Pan", dragging);
    };

    addAndMakeVisible (zLabel);
    zLabel.setFont (torq::FontOptions (11.5f));
    zLabel.setColour (torq::Label::textColourId, Theme::dimText);

    addAndMakeVisible (zSlider);
    zSlider.setSliderStyle (torq::Slider::LinearHorizontal);
    zSlider.setTextBoxStyle (torq::Slider::TextBoxRight, false, 48, 20);
    zSlider.setRange (0.0, 1.0, 0.01);
    zSlider.onValueChange = [this]
    {
        if (syncing || lastTrackId == 0) return;
        auto p = pad.getPan();
        p.z = (float) zSlider.getValue();
        applyTrackPan (p, "Elevation Z");
    };

    addAndMakeVisible (sizeLabel);
    sizeLabel.setFont (torq::FontOptions (11.5f));
    sizeLabel.setColour (torq::Label::textColourId, Theme::dimText);

    addAndMakeVisible (sizeSlider);
    sizeSlider.setSliderStyle (torq::Slider::LinearHorizontal);
    sizeSlider.setTextBoxStyle (torq::Slider::TextBoxRight, false, 48, 20);
    sizeSlider.setRange (0.0, 1.0, 0.01);
    sizeSlider.onValueChange = [this]
    {
        if (syncing || lastTrackId == 0) return;
        auto p = pad.getPan();
        p.size = (float) sizeSlider.getValue();
        applyTrackPan (p, "Object Size");
    };

    syncFromSession();
    startTimerHz (24);
}

SpatialMonitorView::~SpatialMonitorView()
{
    stopTimer();
}

void SpatialMonitorView::applyTrackPan (const SurroundPan& p, const torq::String& desc, bool merge)
{
    if (lastTrackId == 0) return;
    auto next = *engine.session.getState();
    if (SessionEdits::setSurroundPan (next, lastTrackId, p))
        engine.session.apply (std::move (next), desc, merge);
    pad.setPan (p);
    zSlider.setValue (p.z, torq::dontSendNotification);
    sizeSlider.setValue (p.size, torq::dontSendNotification);
}

void SpatialMonitorView::dragRoomTo (torq::Point<float> pos, bool shiftForZ, bool merge)
{
    if (lastTrackId == 0 || ! roomBounds.toFloat().contains (pos))
        return;

    const auto box = roomBounds.toFloat();
    const float nx = torq::jlimit (-1.0f, 1.0f, ((pos.x - box.getCentreX()) / torq::jmax (1.0f, box.getWidth() * 0.34f)));
    const float ny = torq::jlimit (-1.0f, 1.0f, ((box.getCentreY() - pos.y) / torq::jmax (1.0f, box.getHeight() * 0.28f)));
    const float nz = torq::jlimit (0.0f, 1.0f, (box.getBottom() - 28.0f - pos.y) / torq::jmax (1.0f, box.getHeight() * 0.65f));

    auto p = pad.getPan();
    if (shiftForZ)
        p.z = nz;
    else
    {
        p.x = nx;
        p.y = ny;
    }
    applyTrackPan (p, shiftForZ ? "Elevation Z" : "Spatial Pan", merge);
    repaint();
}

void SpatialMonitorView::mouseDown (const torq::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() && roomBounds.contains (e.getPosition()))
        dragRoomTo (e.position, e.mods.isShiftDown(), false);
}

void SpatialMonitorView::mouseDrag (const torq::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() && roomBounds.contains (e.getMouseDownPosition()))
        dragRoomTo (e.position, e.mods.isShiftDown(), true);
}

void SpatialMonitorView::mouseWheelMove (const torq::MouseEvent& e, const torq::MouseWheelDetails& wheel)
{
    if (lastTrackId == 0 || ! roomBounds.contains (e.getPosition()))
        return;

    auto p = pad.getPan();
    p.z = torq::jlimit (0.0f, 1.0f, p.z + wheel.deltaY * 0.25f);
    applyTrackPan (p, "Elevation Z", true);
    repaint();
}

void SpatialMonitorView::refresh()
{
    syncFromSession();
    repaint();
}

void SpatialMonitorView::syncFromSession()
{
    syncing = true;
    const auto state = engine.session.getState();
    enableSpatialBtn.setToggleState (state->spatial, torq::dontSendNotification);

    int monId = 1;
    switch (state->spatialMonitor)
    {
        case SpatialMonitorMode::binaural:   monId = 1; break;
        case SpatialMonitorMode::stereo:     monId = 2; break;
        case SpatialMonitorMode::surround51: monId = 3; break;
        case SpatialMonitorMode::surround71: monId = 4; break;
        case SpatialMonitorMode::spatial712: monId = 5; break;
        case SpatialMonitorMode::spatial714: monId = 6; break;
        case SpatialMonitorMode::spatial916: monId = 7; break;
    }
    monitorBox.setSelectedId (monId, torq::dontSendNotification);

    const auto selId = getSelectedTrackId ? getSelectedTrackId() : (torq::uint32) 0;
    const SessionTrack* track = selId != 0 ? state->findTrack (selId) : nullptr;
    if (track == nullptr)
    {
        for (const auto& t : state->tracks)
            if (! t.isMaster && ! t.isControl()) { track = &t; break; }
    }

    if (track != nullptr && ! track->isMaster && ! track->isControl())
    {
        lastTrackId = track->id;
        trackTitle.setText (track->name + (track->spatialRole == SpatialRole::object ? "  [3D Object]" : "  [7.1.2 Bed]"), torq::dontSendNotification);
        roleBox.setEnabled (true);
        binauralBox.setEnabled (true);
        stereoObjBtn.setEnabled (track->spatialRole == SpatialRole::object);
        pad.setEnabled (true);
        zSlider.setEnabled (true);
        sizeSlider.setEnabled (true);

        roleBox.setSelectedId (track->spatialRole == SpatialRole::object ? 2 : 1, torq::dontSendNotification);
        binauralBox.setSelectedId ((int) track->binauralMode + 1, torq::dontSendNotification);
        stereoObjBtn.setToggleState (track->spatialObjectStereo, torq::dontSendNotification);
        pad.setPan (track->surroundPan);
        zSlider.setValue (track->surroundPan.z, torq::dontSendNotification);
        sizeSlider.setValue (track->surroundPan.size, torq::dontSendNotification);
    }
    else
    {
        lastTrackId = 0;
        trackTitle.setText ("No track selected", torq::dontSendNotification);
        roleBox.setEnabled (false);
        binauralBox.setEnabled (false);
        stereoObjBtn.setEnabled (false);
        pad.setEnabled (false);
        zSlider.setEnabled (false);
        sizeSlider.setEnabled (false);
    }

    syncing = false;
}

void SpatialMonitorView::timerCallback()
{
    telemetry = engine.getSpatialTelemetry().read();
    syncFromSession();
    repaint();
}

void SpatialMonitorView::resized()
{
    auto area = getLocalBounds().reduced (10);

    // Top control bar
    auto top = area.removeFromTop (28);
    enableSpatialBtn.setBounds (top.removeFromLeft (200));
    top.removeFromLeft (8);
    monitorLabel.setBounds (top.removeFromLeft (56));
    monitorBox.setBounds (top.removeFromLeft (165));
    top.removeFromLeft (10);
    importBtn.setBounds (top.removeFromRight (126));
    top.removeFromRight (6);
    exportBtn.setBounds (top.removeFromRight (130));

    area.removeFromTop (8);
    meterBounds = area.removeFromBottom (34);
    area.removeFromBottom (8);

    // Right inspector column
    auto right = area.removeFromRight (torq::jlimit (220, 280, area.getWidth() / 3));
    area.removeFromRight (10);
    roomBounds = area;

    trackTitle.setBounds (right.removeFromTop (22));
    right.removeFromTop (6);
    auto row1 = right.removeFromTop (24);
    roleBox.setBounds (row1.removeFromLeft (row1.getWidth() / 2 - 3));
    row1.removeFromLeft (6);
    binauralBox.setBounds (row1);
    right.removeFromTop (4);
    stereoObjBtn.setBounds (right.removeFromTop (22));
    right.removeFromTop (6);

    auto zRow = right.removeFromBottom (24);
    zLabel.setBounds (zRow.removeFromLeft (78));
    zSlider.setBounds (zRow);
    right.removeFromBottom (4);
    auto szRow = right.removeFromBottom (24);
    sizeLabel.setBounds (szRow.removeFromLeft (78));
    sizeSlider.setBounds (szRow);
    right.removeFromBottom (6);

    pad.setBounds (right);
}

void SpatialMonitorView::paint (torq::Graphics& g)
{
    g.fillAll (Theme::base);

    // 1. 3D Isometric Room Wireframe
    const auto box = roomBounds.toFloat();
    g.setColour (Theme::inset);
    g.fillRoundedRectangle (box, 6.0f);
    g.setColour (Theme::lineStrong);
    g.drawRoundedRectangle (box, 6.0f, 1.0f);

    if (box.getWidth() > 40.0f && box.getHeight() > 40.0f)
    {
        // Floor corners (z = 0) and ceiling corners (z = 1)
        const auto fFL = project3D (-1.0f,  1.0f, 0.0f, box);
        const auto fFR = project3D ( 1.0f,  1.0f, 0.0f, box);
        const auto fBR = project3D ( 1.0f, -1.0f, 0.0f, box);
        const auto fBL = project3D (-1.0f, -1.0f, 0.0f, box);
        const auto cFL = project3D (-1.0f,  1.0f, 1.0f, box);
        const auto cFR = project3D ( 1.0f,  1.0f, 1.0f, box);
        const auto cBR = project3D ( 1.0f, -1.0f, 1.0f, box);
        const auto cBL = project3D (-1.0f, -1.0f, 1.0f, box);

        // Wireframe edges
        g.setColour (Theme::lineStrong.withAlpha (0.7f));
        g.drawLine ({ fFL, fFR }, 1.2f); g.drawLine ({ fFR, fBR }, 1.0f);
        g.drawLine ({ fBR, fBL }, 1.0f); g.drawLine ({ fBL, fFL }, 1.0f);
        g.setColour (Theme::line.withAlpha (0.6f));
        g.drawLine ({ cFL, cFR }, 1.0f); g.drawLine ({ cFR, cBR }, 1.0f);
        g.drawLine ({ cBR, cBL }, 1.0f); g.drawLine ({ cBL, cFL }, 1.0f);
        g.drawLine ({ fFL, cFL }, 0.9f); g.drawLine ({ fFR, cFR }, 0.9f);
        g.drawLine ({ fBR, cBR }, 0.9f); g.drawLine ({ fBL, cBL }, 0.9f);

        // Front screen wall indicator
        g.setColour (Theme::brandOrange().withAlpha (0.14f));
        torq::Path screen;
        screen.startNewSubPath (fFL);
        screen.lineTo (fFR);
        screen.lineTo (cFR);
        screen.lineTo (cFL);
        screen.closeSubPath();
        g.fillPath (screen);

        // Listener head at room centre (0, 0, 0)
        const auto center = project3D (0.0f, 0.0f, 0.0f, box);
        g.setColour (Theme::dimText);
        g.drawEllipse (torq::Rectangle<float> (10.0f, 10.0f).withCentre (center), 1.3f);

        // 7.1.2 Speaker nodes
        struct Spk { const char* name; float x, y, z; };
        static constexpr Spk bed712[9] = {
            { "L", -1.0f, 1.0f, 0.0f }, { "C", 0.0f, 1.0f, 0.0f }, { "R", 1.0f, 1.0f, 0.0f },
            { "Lss", -1.0f, 0.0f, 0.0f }, { "Rss", 1.0f, 0.0f, 0.0f },
            { "Lrs", -1.0f, -1.0f, 0.0f }, { "Rrs", 1.0f, -1.0f, 0.0f },
            { "Ltm", -1.0f, 0.0f, 1.0f }, { "Rtm", 1.0f, 0.0f, 1.0f }
        };
        g.setFont (torq::FontOptions (9.5f));
        for (const auto& s : bed712)
        {
            const auto pt = project3D (s.x, s.y, s.z, box);
            g.setColour (s.z > 0.5f ? Theme::accentLight : Theme::dimText);
            g.fillRect (torq::Rectangle<float> (5.0f, 5.0f).withCentre (pt));
            g.drawText (s.name, (int) pt.x + 5, (int) pt.y - 6, 26, 12, torq::Justification::left);
        }

        // Draw all object tracks from session (with live peak glow when telemetry matches)
        const auto state = engine.session.getState();
        int objectCount = 0;
        for (const auto& tr : state->tracks)
        {
            if (tr.isMaster || tr.isControl() || tr.spatialRole != SpatialRole::object)
                continue;
            ++objectCount;

            const auto [pL, pR] = SpatialRenderer::stereoObjectPositions (tr.surroundPan);
            const int sides = tr.spatialObjectStereo ? 2 : 1;
            for (int s = 0; s < sides; ++s)
            {
                const auto v = (sides == 2) ? (s == 0 ? pL : pR) : SpatialRenderer::Vec3 { tr.surroundPan.x, tr.surroundPan.y, tr.surroundPan.z };
                float livePeak = 0.0f;
                for (int k = 0; k < telemetry.numObjects; ++k)
                    if (telemetry.objects[(size_t) k].trackId == tr.id && telemetry.objects[(size_t) k].isStereoRight == (s == 1))
                        livePeak = telemetry.objects[(size_t) k].peak;

                const auto floorPt = project3D (v.x, v.y, 0.0f, box);
                const auto objPt   = project3D (v.x, v.y, v.z, box);

                // Drop line showing height elevation
                g.setColour (Theme::brandOrange().withAlpha (0.45f));
                g.drawLine ({ floorPt, objPt }, 1.2f);
                g.fillEllipse (torq::Rectangle<float> (4.0f, 4.0f).withCentre (floorPt));

                // Divergence size halo
                if (tr.surroundPan.size > 0.02f)
                {
                    const float r = 8.0f + tr.surroundPan.size * 22.0f;
                    g.setColour (Theme::brandOrange().withAlpha (0.18f));
                    g.fillEllipse (torq::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (objPt));
                }

                // Glowing object sphere
                const float rad = (tr.id == lastTrackId ? 7.5f : 5.5f) + torq::jmin (4.0f, livePeak * 5.0f);
                g.setColour (Theme::brandOrange().withAlpha (tr.mute ? 0.35f : 0.95f));
                g.fillEllipse (torq::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (objPt));
                g.setColour (torq::Colours::white.withAlpha (0.85f));
                g.drawEllipse (torq::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (objPt), 1.0f);

                if (s == 0)
                {
                    g.setColour (Theme::text);
                    g.setFont (torq::FontOptions (10.5f));
                    g.drawText (tr.name, (int) objPt.x + 10, (int) objPt.y - 7, 110, 14, torq::Justification::left);
                }
            }
        }

        // Top-left room header caption
        g.setColour (Theme::dimText);
        g.setFont (torq::FontOptions (11.0f));
        g.drawText (state->spatial
                        ? ("3D Spatial Room  |  7.1.2 Bed + " + torq::String (objectCount) + " Object Track" + (objectCount == 1 ? "" : "s"))
                        : "3D Spatial Room (click '3D Spatial' above to activate ADM mixing)",
                    roomBounds.reduced (10, 6).removeFromTop (16), torq::Justification::left);
    }

    // 2. Bottom Atmos Delivery Meter Bar
    const auto mb = meterBounds.toFloat();
    g.setColour (Theme::inset);
    g.fillRoundedRectangle (mb, 5.0f);
    g.setColour (Theme::line);
    g.drawRoundedRectangle (mb, 5.0f, 1.0f);

    const bool specOk = telemetry.momentaryLufs <= -18.0f && telemetry.truePeakDb <= -1.0f;
    const torq::String lufsStr = telemetry.momentaryLufs > -69.0f ? (torq::String (telemetry.momentaryLufs, 1) + " LUFS") : "-inf LUFS";
    const torq::String pkStr   = telemetry.truePeakDb > -99.0f ? (torq::String (telemetry.truePeakDb, 1) + " dBFS") : "-inf dBFS";

    g.setFont (torq::FontOptions (12.0f).withStyle ("Bold"));
    g.setColour (specOk ? torq::Colour (0xff34e8a8) : Theme::brandOrange());
    g.drawText ("Atmos Spec Target (<= -18 LUFS / <= -1 dBTP)   |   Live: " + lufsStr + "   Peak: " + pkStr
                    + "   |   Out: " + torq::String (telemetry.activeChannels) + " ch",
                meterBounds.reduced (10, 0), torq::Justification::centredLeft);
}
