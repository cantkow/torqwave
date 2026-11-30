#pragma once

#include <torq/TorqHeader.h>

/** The strip under an open panel's file list for auditioning audio files before opening them: a
    Preview checkbox (play each file as it is selected), a Play/Stop button for the selected file,
    and a line describing it (format, rate, channels, depth, length). The sound itself is played
    by the caller's functions, so the panel needs nothing from the engine. */
class AuditionPreview final : public torq::FilePreviewComponent,
                              private torq::Timer
{
public:
    struct Player
    {
        std::function<bool (const torq::File&)> play;   // from the start; false when it can't; an empty File stops
        std::function<bool()> isPlaying;
    };

    AuditionPreview (torq::AudioFormatManager&, Player, bool previewOn);
    ~AuditionPreview() override;

    void selectedFileChanged (const torq::File&) override;

    bool isPreviewOn() const                      { return previewToggle.getToggleState(); }
    void setPreviewOn (bool);   // as if clicked: plays or stops the selected file, calls onPreviewChanged

    /** Plays the selected file, or stops it when it is playing (the Play/Stop button). */
    void playOrStop();

    torq::String getDescription() const           { return description.getText(); }
    torq::File getSelectedFile() const            { return selected; }

    std::function<void (bool)> onPreviewChanged;

    /** A file's format, rate, channels, depth and length ("WAV, 48 kHz, stereo, 24-bit, 0:03.5"),
        or empty when it isn't audio the formats can read. */
    static torq::String describe (torq::AudioFormatManager&, const torq::File&);

    void resized() override;

private:
    void timerCallback() override;
    void updateButton();

    torq::AudioFormatManager& formats;
    Player player;
    torq::File selected;
    bool readable = false;

    torq::ToggleButton previewToggle { "Preview" };
    torq::TextButton playButton { "Play" };
    torq::Label description;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AuditionPreview)
};
