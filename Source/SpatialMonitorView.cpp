#include "SpatialMonitorView.h"
#include "Theme.h"
#include <algorithm>
#include <cmath>
#include <vector>

SpatialMonitorView::Projected SpatialMonitorView::project3D (float x, float y, float z, torq::Rectangle<float> box) const noexcept
{
    // Support full ADM Z range [-1.0, 1.0] without clobbering sub-ear negative elevations (SESS-003).
    const float zc = torq::jlimit (-1.0f, 1.0f, z) - 0.35f;

    const float cy = std::cos (camYaw);
    const float sy = std::sin (camYaw);
    const float cp = std::cos (camPitch);
    const float sp = std::sin (camPitch);

    // Yaw around world vertical Z axis (yaw = 0 looks straight toward front wall +Y).
    const float rx =  x * cy - y * sy;
    const float ry =  x * sy + y * cy;

    // Pitch downward from above (pitch = 0: eye-level front view; pitch = pi/2: pure top-down view).
    const float camRight = rx;
    const float camUp    = ry * sp + zc * 0.95f * cp;
    const float camDepth = ry * cp - zc * 0.95f * sp;   // larger = farther into screen

    // Subtle perspective foreshortening so front/rear depth reads naturally at any orbit angle.
    const float persp = 4.2f / torq::jmax (1.6f, 4.2f + camDepth * 0.55f);
    const float scale = torq::jmin (box.getWidth() * 0.34f, box.getHeight() * 0.38f) * persp;

    const float px = box.getCentreX() + camRight * scale;
    const float py = box.getCentreY() + 4.0f - camUp * scale;
    return { { px, py }, camDepth };
}

void SpatialMonitorView::setCameraAngles (float yawRadians, float pitchRadians)
{
    constexpr float twoPi = 6.283185307179586f;
    float y = std::fmod (yawRadians, twoPi);
    if (y >  3.14159265f) y -= twoPi;
    if (y < -3.14159265f) y += twoPi;
    camYaw = y;
    camPitch = torq::jlimit (0.04f, 1.54f, pitchRadians);
    repaint();
}

void SpatialMonitorView::resetCamera()
{
    setCameraAngles (defaultYaw, defaultPitch);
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
    monitorBox.addItem ("5.1.4 Spatial", 4);
    monitorBox.addItem ("7.1 Surround", 5);
    monitorBox.addItem ("7.1.2 Bed", 6);
    monitorBox.addItem ("7.1.4 Spatial", 7);
    monitorBox.addItem ("9.1.6 Spatial", 8);
    monitorBox.onChange = [this]
    {
        if (syncing) return;
        static constexpr SpatialMonitorMode modes[8] = {
            SpatialMonitorMode::binaural, SpatialMonitorMode::stereo, SpatialMonitorMode::surround51,
            SpatialMonitorMode::spatial514, SpatialMonitorMode::surround71, SpatialMonitorMode::spatial712,
            SpatialMonitorMode::spatial714, SpatialMonitorMode::spatial916
        };
        const int idx = monitorBox.getSelectedId() - 1;
        if (idx >= 0 && idx < 8)
        {
            auto next = *engine.session.getState();
            if (SessionEdits::setSpatialMonitor (next, modes[idx]))
                engine.session.apply (std::move (next), "Spatial Monitor Format");
        }
    };

    addAndMakeVisible (exportBtn);
    exportBtn.setTooltip ("Export a 24-bit ITU-R BS.2076 / BS.2088 ADM BWF (.wav) master following the published Dolby Atmos Master ADM Profile v1.1 (independent clean-room writer; not affiliated with or certified by Dolby; no proprietary Dolby SDK or <dbmd> chunk)");
    exportBtn.onClick = [this] { if (onExportAdmBwf) onExportAdmBwf(); };

    addAndMakeVisible (importBtn);
    importBtn.setTooltip ("Import an ITU-R BS.2076 / BS.2088 ADM BWF (.wav / .bw64) master into a Torqwave Spatial session with bed, objects, and 3D automation envelopes");
    importBtn.onClick = [this] { if (onImportAdmBwf) onImportAdmBwf(); };

    // Camera view presets inside 3D room corner
    addAndMakeVisible (cam3DBtn);
    cam3DBtn.setTooltip ("Reset 3D isometric perspective view");
    cam3DBtn.onClick = [this] { resetCamera(); };

    addAndMakeVisible (camTopBtn);
    camTopBtn.setTooltip ("Top-down room view");
    camTopBtn.onClick = [this] { setCameraAngles (0.0f, 1.52f); };

    addAndMakeVisible (camFrontBtn);
    camFrontBtn.setTooltip ("Front elevation view (looking toward screen)");
    camFrontBtn.onClick = [this] { setCameraAngles (0.0f, 0.08f); };

    addAndMakeVisible (camSideBtn);
    camSideBtn.setTooltip ("Side elevation view (looking from right to left)");
    camSideBtn.onClick = [this] { setCameraAngles (-1.5707963f, 0.08f); };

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
    binauralBox.setTooltip ("Session-local room distance cue for Torqwave's clean-room headphone monitor (saved in .tqsession; proprietary Dolby <dbmd> chunk is not written)");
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
    zSlider.setRange (-1.0, 1.0, 0.01);
    zSlider.setDoubleClickReturnValue (true, 0.0);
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
    if (lastTrackId == 0 || roomBounds.isEmpty())
        return;

    const auto box = roomBounds.toFloat();
    auto p = pad.getPan();

    if (shiftForZ || camPitch < 0.16f)
    {
        // When Shift is held (or in near-level Front/Side elevation views), map vertical mouse to Z height
        // and horizontal mouse along the visible horizontal axis.
        const auto pFloor = project3D (p.x, p.y, 0.0f, box).pt;
        const auto pCeil  = project3D (p.x, p.y, 1.0f, box).pt;
        const float dy = pFloor.y - pCeil.y;
        if (std::abs (dy) > 4.0f)
            p.z = torq::jlimit (-1.0f, 1.0f, (pFloor.y - pos.y) / dy);
        else
            p.z = torq::jlimit (-1.0f, 1.0f, (box.getCentreY() - pos.y) / torq::jmax (1.0f, box.getHeight() * 0.35f));

        if (! shiftForZ)
        {
            // Also move along the camera's screen-right ground axis (X in Front view, Y in Side view)
            const float scale = torq::jmin (box.getWidth() * 0.34f, box.getHeight() * 0.38f);
            const float u = (pos.x - box.getCentreX()) / torq::jmax (1.0f, scale);
            const float cy = std::cos (camYaw);
            const float sy = std::sin (camYaw);
            if (std::abs (cy) >= std::abs (sy))
                p.x = torq::jlimit (-1.0f, 1.0f, u / (cy >= 0.0f ? torq::jmax (0.25f, cy) : torq::jmin (-0.25f, cy)));
            else
                p.y = torq::jlimit (-1.0f, 1.0f, -u / (sy >= 0.0f ? torq::jmax (0.25f, sy) : torq::jmin (-0.25f, sy)));
        }

        applyTrackPan (p, shiftForZ ? "Elevation Z" : "Spatial Pan", merge);
        repaint();
        return;
    }

    // Solve 2D screen -> (x, y) on the object's current z plane using the current orbited camera basis.
    const auto p0  = project3D (0.0f, 0.0f, p.z, box).pt;
    const auto px1 = project3D (1.0f, 0.0f, p.z, box).pt - p0;
    const auto py1 = project3D (0.0f, 1.0f, p.z, box).pt - p0;
    const float det = px1.x * py1.y - px1.y * py1.x;

    if (std::abs (det) > 1.0f)
    {
        const auto d = pos - p0;
        const float nx = (d.x * py1.y - d.y * py1.x) / det;
        const float ny = (px1.x * d.y - px1.y * d.x) / det;
        p.x = torq::jlimit (-1.0f, 1.0f, nx);
        p.y = torq::jlimit (-1.0f, 1.0f, ny);
    }

    applyTrackPan (p, "Spatial Pan", merge);
    repaint();
}

void SpatialMonitorView::mouseDown (const torq::MouseEvent& e)
{
    orbitingCamera = false;
    draggingObject = false;

    if (! roomBounds.contains (e.getPosition()))
        return;

    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown())
    {
        orbitingCamera = true;
        orbitStartMouse = e.position;
        orbitStartYaw = camYaw;
        orbitStartPitch = camPitch;
        return;
    }

    draggingObject = true;
    dragRoomTo (e.position, e.mods.isShiftDown(), false);
}

void SpatialMonitorView::mouseDrag (const torq::MouseEvent& e)
{
    if (orbitingCamera)
    {
        const auto delta = e.position - orbitStartMouse;
        const float dir = reverseHorizontalOrbit ? -1.0f : 1.0f;
        setCameraAngles (orbitStartYaw + dir * delta.x * 0.011f, orbitStartPitch + delta.y * 0.009f);
        return;
    }

    if (draggingObject)
        dragRoomTo (e.position, e.mods.isShiftDown(), true);
}

void SpatialMonitorView::mouseUp (const torq::MouseEvent&)
{
    orbitingCamera = false;
    draggingObject = false;
}

void SpatialMonitorView::mouseDoubleClick (const torq::MouseEvent& e)
{
    if (roomBounds.contains (e.getPosition()))
        resetCamera();
}

void SpatialMonitorView::mouseWheelMove (const torq::MouseEvent& e, const torq::MouseWheelDetails& wheel)
{
    if (! roomBounds.contains (e.getPosition()))
        return;

    if (e.mods.isAltDown())
    {
        const float dir = reverseHorizontalOrbit ? -1.0f : 1.0f;
        setCameraAngles (camYaw + dir * wheel.deltaX * 0.45f, camPitch + wheel.deltaY * 0.35f);
        return;
    }

    if (lastTrackId == 0)
        return;

    auto p = pad.getPan();
    p.z = torq::jlimit (-1.0f, 1.0f, p.z + wheel.deltaY * 0.25f);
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
        case SpatialMonitorMode::spatial514: monId = 4; break;
        case SpatialMonitorMode::surround71: monId = 5; break;
        case SpatialMonitorMode::spatial712: monId = 6; break;
        case SpatialMonitorMode::spatial714: monId = 7; break;
        case SpatialMonitorMode::spatial916: monId = 8; break;
    }
    monitorBox.setSelectedId (monId, torq::dontSendNotification);

    const auto selId = getSelectedTrackId ? getSelectedTrackId() : (torq::uint32) 0;
    const SessionTrack* track = selId != 0 ? state->findTrack (selId) : nullptr;
    if (track == nullptr || track->isPattern)
    {
        track = nullptr;
        for (const auto& t : state->tracks)
            if (! t.isMaster && ! t.isControl() && ! t.isPattern) { track = &t; break; }
    }

    if (track != nullptr && ! track->isMaster && ! track->isControl() && ! track->isPattern)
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

    // Camera preset buttons tucked in the top-right corner of the 3D room box
    auto camRow = roomBounds.reduced (8, 6).removeFromTop (20);
    camSideBtn.setBounds (camRow.removeFromRight (40));
    camRow.removeFromRight (3);
    camFrontBtn.setBounds (camRow.removeFromRight (44));
    camRow.removeFromRight (3);
    camTopBtn.setBounds (camRow.removeFromRight (36));
    camRow.removeFromRight (3);
    cam3DBtn.setBounds (camRow.removeFromRight (32));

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

    // 1. Orbitable 3D Room Wireframe
    const auto box = roomBounds.toFloat();
    g.setColour (Theme::inset);
    g.fillRoundedRectangle (box, 6.0f);
    g.setColour (Theme::lineStrong);
    g.drawRoundedRectangle (box, 6.0f, 1.0f);

    if (box.getWidth() > 40.0f && box.getHeight() > 40.0f)
    {
        // Floor corners (z = 0) and ceiling corners (z = 1)
        const auto fFL = project3D (-1.0f,  1.0f, 0.0f, box).pt;
        const auto fFR = project3D ( 1.0f,  1.0f, 0.0f, box).pt;
        const auto fBR = project3D ( 1.0f, -1.0f, 0.0f, box).pt;
        const auto fBL = project3D (-1.0f, -1.0f, 0.0f, box).pt;
        const auto cFL = project3D (-1.0f,  1.0f, 1.0f, box).pt;
        const auto cFR = project3D ( 1.0f,  1.0f, 1.0f, box).pt;
        const auto cBR = project3D ( 1.0f, -1.0f, 1.0f, box).pt;
        const auto cBL = project3D (-1.0f, -1.0f, 1.0f, box).pt;

        // Subtle floor grid crosshairs
        g.setColour (Theme::line.withAlpha (0.35f));
        g.drawLine ({ project3D (-1.0f, 0.0f, 0.0f, box).pt, project3D (1.0f, 0.0f, 0.0f, box).pt }, 0.8f);
        g.drawLine ({ project3D (0.0f, -1.0f, 0.0f, box).pt, project3D (0.0f, 1.0f, 0.0f, box).pt }, 0.8f);

        // Front screen wall indicator
        g.setColour (Theme::brandOrange().withAlpha (0.14f));
        torq::Path screen;
        screen.startNewSubPath (fFL);
        screen.lineTo (fFR);
        screen.lineTo (cFR);
        screen.lineTo (cFL);
        screen.closeSubPath();
        g.fillPath (screen);

        // Wireframe edges
        g.setColour (Theme::lineStrong.withAlpha (0.75f));
        g.drawLine ({ fFL, fFR }, 1.3f); g.drawLine ({ fFR, fBR }, 1.0f);
        g.drawLine ({ fBR, fBL }, 1.0f); g.drawLine ({ fBL, fFL }, 1.0f);
        g.setColour (Theme::line.withAlpha (0.6f));
        g.drawLine ({ cFL, cFR }, 1.0f); g.drawLine ({ cFR, cBR }, 1.0f);
        g.drawLine ({ cBR, cBL }, 1.0f); g.drawLine ({ cBL, cFL }, 1.0f);
        g.drawLine ({ fFL, cFL }, 0.9f); g.drawLine ({ fFR, cFR }, 0.9f);
        g.drawLine ({ fBR, cBR }, 0.9f); g.drawLine ({ fBL, cBL }, 0.9f);

        // Listener head + forward nose arrow at room centre (0, 0, 0)
        const auto center = project3D (0.0f, 0.0f, 0.0f, box).pt;
        const auto nose   = project3D (0.0f, 0.22f, 0.0f, box).pt;
        g.setColour (Theme::dimText);
        g.drawEllipse (torq::Rectangle<float> (10.0f, 10.0f).withCentre (center), 1.3f);
        g.drawLine ({ center, nose }, 1.3f);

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
            const auto pt = project3D (s.x, s.y, s.z, box).pt;
            g.setColour (s.z > 0.5f ? Theme::accentLight : Theme::dimText);
            g.fillRect (torq::Rectangle<float> (5.0f, 5.0f).withCentre (pt));
            g.drawText (s.name, (int) pt.x + 5, (int) pt.y - 6, 26, 12, torq::Justification::left);
        }

        // Collect all object tracks (plus the selected Bed track if selected so you see it in 3D too),
        // then depth-sort back-to-front so closer spheres render cleanly in front of farther ones.
        struct DrawNode
        {
            float depth = 0.0f;
            torq::Point<float> floorPt;
            torq::Point<float> objPt;
            float size = 0.0f;
            float livePeak = 0.0f;
            bool selected = false;
            bool muted = false;
            bool isBed = false;
            bool showLabel = false;
            torq::String label;
        };

        std::vector<DrawNode> nodes;
        const auto state = engine.session.getState();
        int objectCount = 0;
        int objectChannels = 0;

        for (const auto& tr : state->tracks)
        {
            if (tr.isMaster || tr.isControl() || tr.isPattern)
                continue;

            const bool isObj = (tr.spatialRole == SpatialRole::object);
            if (! isObj && tr.id != lastTrackId)
                continue;

            if (isObj)
            {
                ++objectCount;
                objectChannels += tr.spatialObjectStereo ? 2 : 1;
            }

            const auto [pL, pR] = SpatialRenderer::stereoObjectPositions (tr.surroundPan);
            const int sides = (isObj && tr.spatialObjectStereo) ? 2 : 1;
            for (int s = 0; s < sides; ++s)
            {
                const auto v = (sides == 2) ? (s == 0 ? pL : pR)
                                            : SpatialRenderer::Vec3 { tr.surroundPan.x, tr.surroundPan.y, tr.surroundPan.z };
                float livePeak = 0.0f;
                for (int k = 0; k < telemetry.numObjects; ++k)
                    if (telemetry.objects[(size_t) k].trackId == tr.id && telemetry.objects[(size_t) k].isStereoRight == (s == 1))
                        livePeak = telemetry.objects[(size_t) k].peak;

                const auto floorP = project3D (v.x, v.y, 0.0f, box);
                const auto objP   = project3D (v.x, v.y, v.z, box);

                DrawNode node;
                node.depth     = objP.depth;
                node.floorPt   = floorP.pt;
                node.objPt     = objP.pt;
                node.size      = tr.surroundPan.size;
                node.livePeak  = livePeak;
                node.selected  = (tr.id == lastTrackId);
                node.muted     = tr.mute;
                node.isBed     = ! isObj;
                node.showLabel = (s == 0);
                node.label     = tr.name;
                nodes.push_back (std::move (node));
            }
        }

        std::sort (nodes.begin(), nodes.end(), [] (const DrawNode& a, const DrawNode& b) { return a.depth > b.depth; });

        for (const auto& n : nodes)
        {
            const auto baseCol = n.isBed ? Theme::accentLight : Theme::brandOrange();

            // Drop line showing height elevation
            g.setColour (baseCol.withAlpha (0.45f));
            g.drawLine ({ n.floorPt, n.objPt }, 1.2f);
            g.fillEllipse (torq::Rectangle<float> (4.0f, 4.0f).withCentre (n.floorPt));

            // Divergence size halo
            if (n.size > 0.02f)
            {
                const float r = 8.0f + n.size * 22.0f;
                g.setColour (baseCol.withAlpha (0.18f));
                g.fillEllipse (torq::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (n.objPt));
            }

            // Glowing sphere
            const float rad = (n.selected ? 7.5f : 5.5f) + torq::jmin (4.0f, n.livePeak * 5.0f);
            g.setColour (baseCol.withAlpha (n.muted ? 0.35f : 0.95f));
            g.fillEllipse (torq::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (n.objPt));
            g.setColour (torq::Colours::white.withAlpha (n.selected ? 0.95f : 0.7f));
            g.drawEllipse (torq::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (n.objPt), n.selected ? 1.4f : 1.0f);

            if (n.showLabel)
            {
                g.setColour (Theme::text);
                g.setFont (torq::FontOptions (10.5f));
                g.drawText (n.label, (int) n.objPt.x + 10, (int) n.objPt.y - 7, 110, 14, torq::Justification::left);
            }
        }

        // Top-left room header caption (leaving space for camera buttons on the right)
        g.setColour (objectChannels > 118 ? Theme::brandOrange() : Theme::dimText);
        g.setFont (torq::FontOptions (11.0f));
        auto capArea = roomBounds.reduced (10, 6).removeFromTop (18);
        capArea.removeFromRight (170);
        g.drawText (state->spatial
                        ? ("3D Spatial Room  |  7.1.2 Bed + " + torq::String (objectCount) + " Object" + (objectCount == 1 ? "" : "s")
                           + " (" + torq::String (objectChannels) + "/118 ch)")
                        : "3D Spatial Room (click '3D Spatial' above to activate ADM mixing)",
                    capArea, torq::Justification::left);

        // Subtle interaction hint at bottom-left of room viewport
        g.setColour (Theme::dimText.withAlpha (0.7f));
        g.setFont (torq::FontOptions (9.5f));
        g.drawText ("Drag: Move XY  |  Shift/Wheel: Height Z [-1..+1]  |  Right/Alt-Drag: Rotate Room  |  Double-Click: Reset View",
                    roomBounds.reduced (10, 5).removeFromBottom (14), torq::Justification::left);
    }

    // 2. Bottom Spatial Delivery Meter Bar (5.1 BS.1770-5 K-weighted momentary + oversampled dBTP)
    const auto mb = meterBounds.toFloat();
    g.setColour (Theme::inset);
    g.fillRoundedRectangle (mb, 5.0f);
    g.setColour (Theme::line);
    g.drawRoundedRectangle (mb, 5.0f, 1.0f);

    const auto state = engine.session.getState();
    const int layoutCh = telemetry.activeChannels > 0 ? telemetry.activeChannels : state->masterChannels();
    const bool foldedToStereo = layoutCh > 2 && (! engine.getSurroundOutputs() || (telemetry.hardwareChannels > 0 && telemetry.hardwareChannels <= 2));
    const torq::String outStr = foldedToStereo
        ? (torq::String (layoutCh) + " ch -> Folded 2 ch")
        : (torq::String (layoutCh) + " ch");

    const bool specOk = telemetry.momentaryLufs <= -18.0f && telemetry.truePeakDb <= -1.0f;
    const torq::String lufsStr = telemetry.momentaryLufs > -99.0f ? (torq::String (telemetry.momentaryLufs, 1) + " LKFS") : "-inf LKFS";
    const torq::String pkStr   = telemetry.truePeakDb > -99.0f ? (torq::String (telemetry.truePeakDb, 1) + " dBTP") : "-inf dBTP";

    g.setFont (torq::FontOptions (11.5f).withStyle ("Bold"));
    g.setColour (specOk ? torq::Colour (0xff34e8a8) : Theme::brandOrange());
    g.drawText ("Target: <= -18.0 LKFS / <= -1.0 dBTP (5.1 BS.1770-5)   |   Live: " + lufsStr + "   Peak: " + pkStr
                    + "   |   Out: " + outStr,
                meterBounds.reduced (10, 0), torq::Justification::centredLeft);
}
