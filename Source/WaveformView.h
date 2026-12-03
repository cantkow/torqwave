#pragma once

#include "AudioEngine.h"
#include "OpenFiles.h"
#include "FileFades.h"
#include "Spectrogram.h"
#include "SpectralEdit.h"
#include "Home.h"

/** The editor view: time ruler, marker lane, one lane per channel, selection, cursor and playhead.
    Drag to select, shift-click to extend, wheel or pinch to zoom, horizontal scroll to pan.
    Each channel shows its waveform, its spectrogram, or both. With the time tool a drag selects
    time, and Option-drag in a spectrogram selects a box of time and frequency for spectral edits;
    with the box tool a plain drag in a spectrogram selects the box (Option-drag, time), and with
    either the box's edges and corners drag to resize it; with the lasso or brush tool, a plain drag
    in a spectrogram draws an outline or paints (Shift adds to what is drawn).
    In the marker lane, click a marker to jump to it (a region selects its range), drag to move it,
    double-click to rename, right-click for more. Dropping a file opens it. */
class WaveformView final : public torq::Component,
                           public torq::FileDragAndDropTarget,
                           private torq::ChangeListener,
                           private torq::ScrollBar::Listener,
                           private torq::Timer
{
public:
    explicit WaveformView (AudioEngine& engine);
    ~WaveformView() override;

    std::function<void (const torq::Array<torq::File>&)> onFilesDropped;   // every audio file dropped, in order
    std::function<void()> onSelectionChanged;
    std::function<void()> onContextMenu;   // a right-click on the audio; the selection stays as it was

    /** Where an end of the selection put by the mouse lands (a click, the two ends of a drag, a
        Shift-click's): the nearest zero crossing, say. Not for the drawings. nullptr: where the
        mouse is. */
    std::function<torq::int64 (torq::int64)> snapSelectionFrame;

    enum class Display { waveform, spectrogram, both };
    void setDisplay (Display);
    Display getDisplay() const                          { return display; }

    /** In the Both display, the share of each channel's height the waveform takes, the spectrogram
        having the rest: 0.1 to 0.9, 0.35 to start. Dragging the line between them changes it. */
    void setWaveformShare (double);
    double getWaveformShare() const                     { return waveShare; }
    std::function<void (double)> onWaveformShareChanged;   // when a drag of the line ends

    /** Where the channels are drawn, under the ruler and the markers. */
    torq::Rectangle<int> getWaveArea() const;

    /** The frequency range (Hz) of a box selected in the spectrogram; empty when the selection
        covers all frequencies. */
    torq::Range<double> getSpectralBand() const         { return band; }

    /** What a drag in a spectrogram does: the time tool selects time (Option-drag, a box of time
        and frequency), the box tool selects a box of time and frequency (Option-drag, time), the
        lasso draws an outline, the brush paints; Shift adds a stroke to the drawing, Option draws a
        stroke that takes from it. The drawing is the selection: its span in time is the time
        selection, and any other change of selection clears it. */
    /** hand: a drag moves the view left and right, selecting nothing (so does a drag with the
        middle button, whatever the tool). */
    enum class SpectralTool { time, box, lasso, brush, hand };
    void setSpectralTool (SpectralTool);
    SpectralTool getSpectralTool() const                { return tool; }

    /** The brush's radius on screen, 3 to 60 pixels. */
    void setBrushRadius (float);
    float getBrushRadius() const                        { return brushRadius; }
    static constexpr float minBrushRadius = 3.0f, maxBrushRadius = 60.0f;

    /** How much the brush selects, 0.1 to 1 (1 to start): a stroke's strength (SpectralEdit::Stroke). */
    void setBrushStrength (float);
    float getBrushStrength() const                      { return brushStrength; }
    static constexpr float minBrushStrength = 0.1f, brushStrengthStep = 0.1f;

    const SpectralEdit::Shape& getSpectralShape() const { return shape; }

    /** Drops the drawing and the band, keeping the time selection: after what was inside them has
        been removed or healed, so Space plays the selection as it now sounds, not the emptied inside. */
    void clearSpectralSelection();

    /** Takes back the last stroke of the drawing (Undo while a drawing is being made): true if it did.
        There is nothing to take back once the file has changed since the stroke was drawn. */
    bool undoStroke();
    bool canUndoStroke() const;

    /** Empty when there is no selection. */
    torq::Range<torq::int64> getSelection() const       { return selection; }
    torq::int64 getCursor() const                       { return cursor; }
    torq::Range<double> getVisibleFrames() const        { return { viewStart, viewStart + framesPerPixel * torq::jmax (1, getWidth()) }; }
    /** Makes the view show these frames of the file, from its left edge to its right (as far as
        the zoom's limits and the file's ends allow). */
    void showFrames (torq::Range<double>);
    void setSelection (torq::Range<torq::int64>);
    void setCursor (torq::int64 frame);
    void selectAll();

    /** Where the view is in the file (selection, cursor, zoom, spectral band), to be put back
        with setPlace when the file is shown again. */
    FilePlace getPlace() const;

    /** The fade handles at the top corners of the waveform: drag one sideways to set its fade's
        length and up or down to bend its curve; double-click it to take the fade away. */
    torq::Rectangle<float> getFadeHandle (bool out) const;
    FileFades::Fade getFade (bool out) const          { return fades.get (engine.document, out); }

    /** Puts a kept place back in the file now open, in place of fitting it to the window as a new
        file is; a place with no zoom fits it. */
    void setPlace (const FilePlace&);

    /** Moves the cursor to a frame and scrolls it into view (a tenth of the way in) when it is
        out of view, keeping the zoom. */
    void showFrame (torq::int64 frame);

    void zoomIn();
    void zoomOut();
    void zoomToFit();
    void zoomToSelection();

    /** How much taller the waveform is drawn than full scale fills: 1 (full scale reaches the
        lane's edges) to 64, peaks beyond the edges clipped there. Option-scrolling changes it too. */
    void setVerticalZoom (double);
    double getVerticalZoom() const                      { return verticalZoom; }
    void zoomInVertically()                             { setVerticalZoom (verticalZoom * 2.0); }
    void zoomOutVertically()                            { setVerticalZoom (verticalZoom * 0.5); }
    static constexpr double maxVerticalZoom = 64.0;

    /** The level a lane's edges stand for at a vertical zoom, in dBFS (0 at 1x, -6.02 at 2x). */
    static double edgeLevelDb (double zoom)             { return torq::Decibels::gainToDecibels (1.0 / zoom, -200.0); }

    void paint (torq::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override   { invalidateWaveform(); repaint(); }   // a new theme: draw the audio again in its colours
    void mouseDown (const torq::MouseEvent&) override;
    void mouseDrag (const torq::MouseEvent&) override;
    void mouseUp (const torq::MouseEvent&) override;
    void mouseMove (const torq::MouseEvent&) override;
    void mouseExit (const torq::MouseEvent&) override;
    void mouseDoubleClick (const torq::MouseEvent&) override;
    void mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails&) override;
    void mouseMagnify (const torq::MouseEvent&, float scaleFactor) override;

    bool isInterestedInFileDrag (const torq::StringArray& files) override;
    void filesDropped (const torq::StringArray& files, int x, int y) override;

    /** With no audio open, the view is the home screen: buttons to start, and these files (the
        recent ones) as cards, each opened with a click. */
    std::function<torq::Array<torq::File>()> getRecentFiles;   // those known to be there, newest first
    std::function<void (const torq::File&)> onRecentFileClicked;

    /** The home screen's buttons, in order. */
    enum class HomeAction { newFile, open, newSession, openProject, guide, continueLeftOff };
    std::function<void (HomeAction)> onHomeAction;

    /** Whether there is something from last time to continue from: the home screen then starts
        with a Continue Where You Left Off button. */
    std::function<bool()> canContinueLeftOff;

    /** Where the cards' pictures come from; without one they show only their kind. */
    void setHomePictures (Home::Pictures* p)      { homePictures = p; repaint(); }

    /** Where the empty view drew each recent file, for clicks (and the tests). */
    const std::vector<std::pair<torq::Rectangle<int>, torq::File>>& getRecentLinks() const noexcept  { return recentLinks; }

private:
    void drawEmpty (torq::Graphics&, torq::Rectangle<int> area);
    std::vector<std::pair<torq::Rectangle<int>, torq::File>> recentLinks;
    std::vector<std::pair<torq::Rectangle<int>, HomeAction>> homeButtons;
    int hoveredRecent = -1, hoveredButton = -1;
    Home::Pictures* homePictures = nullptr;

    void changeListenerCallback (torq::ChangeBroadcaster*) override;
    void scrollBarMoved (torq::ScrollBar*, double newRangeStart) override;
    void timerCallback() override;

    torq::Rectangle<int> getMarkerLane() const;

    /** A channel's waveform and spectrogram areas (either may be empty), relative to the wave area. */
    struct Lane { torq::Rectangle<int> wave, spectrum; };
    Lane getLane (int channel, int numChannels) const;
    int dividerAt (torq::Point<float>) const;   // the channel whose waveform/spectrogram line is there, or -1
    void drawFrequencyScale (torq::Graphics&, torq::Rectangle<int> spectrum, double sampleRate);
    const Markers& shownMarkers() const;
    int markerAt (torq::Point<float>) const;
    void drawMarkers (torq::Graphics&);
    void renameMarker (int index);
    void showMarkerMenu (int index);
    double frameToX (torq::int64 frame) const;
    torq::int64 xToFrame (float x) const;
    torq::int64 snapped (torq::int64 frame) const    { return snapSelectionFrame != nullptr ? snapSelectionFrame (frame) : frame; }
    void setView (double startFrame, double framesPerPixel);
    void zoomAround (float x, double factor);
    void invalidateWaveform();
    void renderWaveform();
    void drawRuler (torq::Graphics&, torq::Rectangle<int>);

    AudioEngine& engine;
    torq::ScrollBar scrollBar { false };

    double viewStart = 0.0;          // first visible frame
    double framesPerPixel = 1.0;
    torq::Range<torq::int64> selection;
    torq::int64 cursor = 0;
    torq::int64 dragAnchor = 0;
    Display display = Display::waveform;
    torq::Range<double> band;
    SpectralTool tool = SpectralTool::time;
    SpectralEdit::Shape shape;
    float brushRadius = 12.0f, brushStrength = 1.0f;
    int shapeLane = -1;                       // channel whose spectrogram a lasso or brush drag started in
    torq::uint32 strokeVersion = 0;           // the file's version when the last stroke was drawn
    torq::Point<float> lastDrawn, brushHover { -1.0f, -1.0f };
    const torq::MouseCursor lassoPointer;         // the lasso tool's pointer over a spectrogram
    torq::Point<double> toShapePoint (torq::Point<float>, torq::Rectangle<int> spectrum) const;   // (frame, octave)
    double octavesPerPixel (torq::Rectangle<int> spectrum) const;
    void drawAt (torq::Point<float>, torq::Rectangle<int> spectrum);
    torq::Range<torq::int64> shapeSpan() const;
    torq::Rectangle<int> spectrumAt (torq::Point<float>, int& channel) const;   // a spectrogram (in view coordinates) under a point
    void drawShape (torq::Graphics&);   // the drawing, on every channel's spectrogram, and the brush under the mouse
    double bandAnchor = 0.0;
    int bandLane = -1;               // channel whose spectrogram an Option-drag started in

    // Resizing the spectral box by an edge or a corner: the edges under a point (within grabReach
    // pixels, as a mask of boxLeft, boxRight, boxTop and boxBottom; 0 none) and the lane they are
    // on; while one is dragged, which, where, and the box as it was grabbed.
    enum { boxLeft = 1, boxRight = 2, boxTop = 4, boxBottom = 8 };
    static constexpr float grabReach = 6.0f;
    int boxEdgeAt (torq::Point<float>, int& lane) const;
    int boxGrabbed = 0, grabLane = -1;
    torq::Range<torq::int64> boxTimeAtGrab;
    torq::Range<double> boxBandAtGrab;
    double waveShare = 0.35;
    int dividerChannel = -1;         // channel whose waveform/spectrogram line is being dragged
    torq::uint32 lastVersion = 0;
    int lastResetCount = 0;

    // A fade handle being dragged (0 the fade in, 1 the fade out), and the fade waiting to be put in.
    FileFades::Draft fades;
    int fadeDragged = -1;
    FileFades::Fade fadeAtDragStart, pendingFade;
    bool fadePending = false;
    double lastFadeApplied = 0.0;
    int fadeHandleAt (torq::Point<float>) const;
    void dragFade (const torq::MouseEvent&);
    void applyPendingFade();
    void drawFades (torq::Graphics&, torq::Rectangle<int> area);

    /** The fade as drawn: the one under the mouse while its handle is dragged, ahead of the document. */
    FileFades::Fade shownFade (bool out) const
    {
        return fadeDragged == (out ? 1 : 0) && fadePending ? pendingFade : getFade (out);
    }

    // A marker being dragged: the document's markers with that one moved, shown until mouse-up.
    int draggedMarker = -1;
    bool scrubbing = false;   // dragging along the ruler, heard (Scrubber)
    bool panning = false;     // dragging the view along: the hand tool, or the middle button
    float panFromX = 0.0f;
    double panFromView = 0.0;
    torq::int64 dragGrabOffset = 0;
    Markers dragMarkers;
    bool markerWasMoved = false;

    torq::Image waveformImage;
    double verticalZoom = 1.0;
    bool waveformValid = false;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveformView)
};
