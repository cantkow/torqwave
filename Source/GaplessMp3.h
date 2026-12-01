#pragma once

#include <torq/TorqHeader.h>

/** MP3 read from its first sample to its last, as the encoder was given it. LAME (and ffmpeg's
    libmp3lame) writes the encoder's delay and padding into the tag in the first frame. */
class GaplessMp3Format final : public torq::AudioFormat
{
public:
    GaplessMp3Format() : torq::AudioFormat ("MP3 file", ".mp3") {}

    /** The samples a decoder of this kind adds in front of the encoder's delay (LAME's documented 528 + 1). */
    static constexpr int decoderDelay = 529;

    struct Gap
    {
        int delay = 0, padding = 0;
    };

    /** The encoder's delay and padding from the LAME tag of the MP3 data at the stream's position, which
        is left where it was. Nothing when the first frame holds no such tag. */
    static std::optional<Gap> readGap (torq::InputStream&);

    torq::Array<int> getPossibleSampleRates() override { return { 8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000 }; }
    torq::Array<int> getPossibleBitDepths() override { return { 16, 32 }; }
    bool canDoStereo() override { return true; }
    bool canDoMono() override   { return true; }
    bool isCompressed() override { return true; }

    torq::AudioFormatReader* createReaderFor (torq::InputStream*, bool deleteStreamIfOpeningFails) override;

    std::unique_ptr<torq::AudioFormatWriter> createWriterFor (std::unique_ptr<torq::OutputStream>&,
                                                              const torq::AudioFormatWriterOptions&) override
    {
        return nullptr;
    }
};
