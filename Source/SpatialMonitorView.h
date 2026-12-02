#pragma once

#include "AudioEngine.h"
#include "SurroundPad.h"

/** Dockable / floating 3D Spatial Renderer & ADM BWF Monitor panel (Window > Spatial Monitor).
    Displays a real-time orbitable 3D room cube with the 7.1.2 bed speakers and moving 3D objects,
    camera presets (3D, Top, Front, Side) plus free Right/Alt-drag orbit, monitoring format selector
    (Binaural, Stereo, 5.1, 5.1.4, 7.1, 7.1.2, 7.1.4, 9.1.6), selected-track Bed/Object & Elevation Z / Size /
    session-local Binaural Distance controls, live 5.1 BS.1770-5 loudness & true-peak metering
    (-18.0 LKFS / -1.0 dBTP target), and one-click ADM BWF export & import. */
class SpatialMonitorView final : public torq::Component,
                                 private torq::Timer
{
public:
    SpatialMonitorView (AudioEngine& engine, std::function<torq::uint32()> selectedTrackId);
    ~SpatialMonitorView() override;

    std::function<void()> onExportAdmBwf;
    std::function<void()> onImportAdmBwf;

    void refresh();
    void paint (torq::Graphics&) override;
    void resized() override;
    void mouseDown (const torq::MouseEvent&) override;
    void mouseDrag (const torq::MouseEvent&) override;
    void mouseUp (const torq::MouseEvent&) override;
    void mouseDoubleClick (const torq::MouseEvent&) override;
    void mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails&) override;

    /** Orbit camera angles in radians (yaw: horizontal rotation around Z; pitch: tilt above floor). */
    void setCameraAngles (float yawRadians, float pitchRadians);
    void resetCamera();
    float getCameraYaw() const noexcept   { return camYaw; }
    float getCameraPitch() const noexcept { return camPitch; }

    /** When false (default), dragging left rotates the room left; when true, reverses left/right rotation. */
    void setReverseHorizontalOrbit (bool reverse) noexcept { reverseHorizontalOrbit = reverse; }
    bool isReverseHorizontalOrbit() const noexcept         { return reverseHorizontalOrbit; }

private:
    static constexpr float defaultYaw   = -0.38f;
    static constexpr float defaultPitch =  0.48f;

    struct Projected
    {
        torq::Point<float> pt;
        float depth = 0.0f;
    };

    Projected project3D (float x, float y, float z, torq::Rectangle<float> box) const noexcept;
    void timerCallback() override;
    void syncFromSession();
    void applyTrackPan (const SurroundPan& p, const torq::String& desc, bool merge = false);
    void dragRoomTo (torq::Point<float> pos, bool shiftForZ, bool merge);

    AudioEngine& engine;
    std::function<torq::uint32()> getSelectedTrackId;
    SpatialRenderer::Telemetry::Snapshot telemetry {};

    torq::ToggleButton enableSpatialBtn { "3D Spatial (7.1.2 + Objects)" };
    torq::Label monitorLabel { {}, "Monitor:" };
    torq::ComboBox monitorBox;
    torq::TextButton exportBtn { "Export ADM BWF..." };
    torq::TextButton importBtn { "Import ADM BWF..." };

    // 3D Room camera preset buttons (top-right inside room viewport)
    torq::TextButton cam3DBtn    { "3D" };
    torq::TextButton camTopBtn   { "Top" };
    torq::TextButton camFrontBtn { "Front" };
    torq::TextButton camSideBtn  { "Side" };

    torq::Label trackTitle;
    torq::ComboBox roleBox;
    torq::ComboBox binauralBox;
    torq::ToggleButton stereoObjBtn { "Stereo Object Pair" };
    SurroundPad pad;
    torq::Label zLabel { {}, "Elevation Z" };
    torq::Slider zSlider;
    torq::Label sizeLabel { {}, "Object Size" };
    torq::Slider sizeSlider;

    torq::Rectangle<int> roomBounds;
    torq::Rectangle<int> meterBounds;
    torq::uint32 lastTrackId = 0;
    bool syncing = false;

    float camYaw = defaultYaw;
    float camPitch = defaultPitch;
    bool reverseHorizontalOrbit = false;
    bool orbitingCamera = false;
    bool draggingObject = false;
    torq::Point<float> orbitStartMouse;
    float orbitStartYaw = defaultYaw;
    float orbitStartPitch = defaultPitch;
};
