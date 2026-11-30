#pragma once

#include "Mp4File.h"

#if TORQ_WINDOWS

#include "MediaFoundation.h"

/** Reads a compressed file through one of Windows' decoders, packet by packet, from any position to
    the frame: a read that doesn't follow on from the last starts the decoder again a few packets
    before it (what the codec needs to settle) and skips to it. The packets' times give positions;
    skip and length leave out the encoder's delay and padding. Shared by the .m4a and MP3 readers. */
class PacketReader final : public torq::AudioFormatReader
{
public:
    struct Stream
    {
        std::vector<Mp4File::Packet> packets;   // in order; start and frames in the file's own rate
        torq::int64 skip = 0, length = 0;        // in the file's own rate
        int preroll = 0;                         // packets decoded before the one a read starts in
    };

    /** Takes the stream (owned, and deleted with this) and the decoder; the stream's packets are read
        from it. */
    PacketReader (torq::InputStream*, const torq::String& formatName, Stream, double fileRate,
                  std::unique_ptr<MediaFoundation::Decoder>);

    bool readSamples (int* const* destChannels, int numDestChannels, int startOffsetInDestBuffer,
                      torq::int64 startSampleInFile, int numSamples) override;

private:
    torq::int64 cachedFrames() const noexcept   { return (torq::int64) (cache.size() / numChannels); }
    bool decodeUpTo (torq::int64 position);

    Stream stream;
    std::unique_ptr<MediaFoundation::Decoder> decoder;
    int scale = 1;
    std::vector<float> cache;          // interleaved, from cacheStart, in the decoded rate
    torq::int64 cacheStart = -1;
    size_t nextPacket = 0;
    torq::MemoryBlock packet;
};

#endif
