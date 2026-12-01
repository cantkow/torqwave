#pragma once

#include "AudioEngine.h"
#include "SurroundPad.h"

/** Dockable / floating 3D Spatial Renderer & ADM BWF Monitor panel (Window > Spatial Renderer).
    Displays a real-time 3D isometric room cube with the 7.1.2 bed speakers and moving 3D objects,
    monitoring format selector (Binaural, Stereo, 5.1, 7.1, 7.1.2, 7.1.4, 9.1.6), selected-track
    Bed/Object & Elevation Z / Size / Binaural Distance controls, live Atmos delivery metering
    (-18 LUFS / -1.0 dBTP), and one-click ADM BWF export & import. */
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
    void mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails&) override;

private:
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
};
