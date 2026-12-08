#include "AudioFileIO.h"
#include "Surround.h"
#include "AudioEdits.h"
#include "Ffmpeg.h"
#include "GaplessMp3.h"
#include "M4aFormat.h"

namespace AudioFileIO
{
namespace
{
    constexpr int framesPerBlock = 1 << 20;
    constexpr int framesPerWrite = 1 << 16;

    torq::AudioFormat* formatFor (const torq::File& file, torq::AudioFormatManager& formats)
    {
        return formats.findFormatForFileExtension (file.getFileExtension());
    }
}

Loaded load (const torq::File& file, torq::AudioFormatManager& formats)
{
    std::unique_ptr<torq::AudioFormatReader> reader (formats.createReaderFor (file));

    // Formats read through ffmpeg: decoded to a temporary WAV, which is read and then deleted.
    if (reader == nullptr && file.existsAsFile())
    {
        const auto ffmpeg = Ffmpeg::find();

        if (ffmpeg == torq::File())
            return { nullptr, 0.0, 0, Ffmpeg::importExtensions().contains (file.getFileExtension().substring (1).toLowerCase())
                                          ? "Opening " + file.getFileExtension() + " files needs ffmpeg, which isn't installed."
                                          : "Unsupported or unreadable audio file.", {}, {} };

        torq::TemporaryFile wav (".wav");

        if (const auto error = Ffmpeg::decode (ffmpeg, file, wav.getFile()); error.isNotEmpty())
            return { nullptr, 0.0, 0, error, {}, {} };

        auto loaded = load (wav.getFile(), formats);
        loaded.markers = {};
        return loaded;
    }

    if (reader == nullptr)
        return { nullptr, 0.0, 0, "Unsupported or unreadable audio file.", {}, {} };

    const auto channels = (int) reader->numChannels;
    const auto total = reader->lengthInSamples;

    if (channels <= 0 || total < 0)
        return { nullptr, 0.0, 0, "The file has no audio channels.", {}, {} };

    std::vector<AudioSnapshot::Segment> segments;

    for (torq::int64 pos = 0; pos < total; pos += framesPerBlock)
    {
        const auto count = (int) torq::jmin ((torq::int64) framesPerBlock, total - pos);
        torq::AudioBuffer<float> buffer (channels, count);

        if (! reader->read (&buffer, 0, count, pos, true, true))
            return { nullptr, 0.0, 0, "Reading failed at frame " + torq::String (pos) + ".", {}, {} };

        segments.push_back ({ std::make_shared<const AudioBlock> (std::move (buffer)), 0, count });
    }

    const auto bitDepth = reader->usesFloatingPointData ? 32 : (int) reader->bitsPerSample;
    return { std::make_shared<const AudioSnapshot> (channels, std::move (segments)), reader->sampleRate, bitDepth, {},
             MarkerEdits::fromMetadata (reader->metadataValues, total), FileInfoIO::read (file, reader->metadataValues) };
}

torq::Array<int> bitDepthsFor (const torq::File& file, torq::AudioFormatManager& formats)
{
    torq::Array<int> result;

    if (auto* format = formatFor (file, formats))
    {
        // Prefer float, then the deepest integer format.
        for (auto depth : { 32, 24, 16, 8 })
            if (format->getPossibleBitDepths().contains (depth))
                result.add (depth);
    }

    return result;
}

bool canStoreInfo (const torq::File& file)
{
    return file.hasFileExtension ("wav;wave;bwf;bw64;aif;aiff;aifc;flac");
}

bool canStoreBroadcast (const torq::File& file)
{
    return file.hasFileExtension ("wav;wave;bwf;bw64");
}

bool canStoreMarkers (const torq::File& file)
{
    return file.hasFileExtension ("wav;wave;bwf;bw64;aif;aiff;aifc");
}

torq::String save (const AudioSnapshot& snapshot, double sampleRate, const torq::File& target, int bitDepth,
                   torq::AudioFormatManager& formats, const Markers& markers, const FileInfo& info)
{
    auto* format = formatFor (target, formats);

    if (format == nullptr)
        return "Unknown file type: " + target.getFileExtension();

    if (! format->getPossibleBitDepths().contains (bitDepth))
        return format->getFormatName() + " cannot store " + torq::String (bitDepth) + "-bit audio.";

    if (! format->getPossibleSampleRates().isEmpty() && ! format->getPossibleSampleRates().contains ((int) sampleRate))
        return format->getFormatName() + " cannot store " + torq::String (sampleRate) + " Hz audio.";

    torq::TemporaryFile temp (target);

    {
        std::unique_ptr<torq::OutputStream> stream = std::make_unique<torq::FileOutputStream> (temp.getFile());

        if (static_cast<torq::FileOutputStream*> (stream.get())->failedToOpen())
            return "Cannot write to " + target.getParentDirectory().getFullPathName();

        const auto isFloat = bitDepth == 32;
        auto options = torq::AudioFormatWriterOptions{}
                           .withSampleRate (sampleRate)
                           .withNumChannels (snapshot.getNumChannels())
                           .withBitsPerSample (bitDepth)
                           .withSampleFormat (isFloat ? torq::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                      : torq::AudioFormatWriterOptions::SampleFormat::integral);

        // Eight channels are 7.1 (Surround): said so, or WAV would call two of them front centre-left and centre-right.
        if (snapshot.getNumChannels() == Surround::sevenOneChannels && format->getFormatName().containsIgnoreCase ("WAV"))
            options = options.withChannelLayout (torq::AudioChannelSet::channelSetWithChannels ({
                torq::AudioChannelSet::left, torq::AudioChannelSet::right, torq::AudioChannelSet::centre, torq::AudioChannelSet::LFE,
                torq::AudioChannelSet::leftSurround, torq::AudioChannelSet::rightSurround,                // back left and right (Lrs Rrs)
                torq::AudioChannelSet::leftSurroundSide, torq::AudioChannelSet::rightSurroundSide }));   // side left and right (Lss Rss)

        if (canStoreMarkers (target))
        {
            auto metadata = MarkerEdits::toMetadata (markers);

            if (canStoreBroadcast (target))
            {
                const auto broadcast = FileInfoIO::broadcastMetadata (info);

                for (int i = 0; i < broadcast.size(); ++i)
                    metadata[broadcast.getAllKeys()[i]] = broadcast.getAllValues()[i];
            }

            options = options.withMetadataValues (metadata);
        }

        auto writer = format->createWriterFor (stream, options);

        if (writer == nullptr)
            return "Could not create a " + format->getFormatName() + " writer for these settings.";

        // TPDF dither of +-1 LSB for integer output.
        const auto lsb = isFloat ? 0.0f : 1.0f / (float) (1 << (bitDepth - 1));
        torq::Random random;
        torq::AudioBuffer<float> buffer (snapshot.getNumChannels(), framesPerWrite);

        for (torq::int64 pos = 0; pos < snapshot.getNumFrames(); pos += framesPerWrite)
        {
            const auto count = (int) torq::jmin ((torq::int64) framesPerWrite, snapshot.getNumFrames() - pos);
            snapshot.read (buffer, 0, pos, count);

            if (lsb > 0.0f)
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                {
                    auto* d = buffer.getWritePointer (ch);

                    for (int i = 0; i < count; ++i)
                        d[i] += (random.nextFloat() - random.nextFloat()) * lsb;
                }

            if (! writer->writeFromAudioSampleBuffer (buffer, 0, count))
                return "Writing failed (disk full?).";
        }
    }

    // The tags, added to the finished file: a LIST INFO chunk, an ID3 chunk or a Vorbis comment block.
    if (canStoreInfo (target))
    {
        const auto error = canStoreBroadcast (target)                 ? FileInfoIO::appendRiffInfo (temp.getFile(), info)
                         : target.hasFileExtension ("aif;aiff;aifc") ? FileInfoIO::appendAiffTags (temp.getFile(), info)
                                                                     : FileInfoIO::addFlacComments (temp.getFile(), info);

        if (error.isNotEmpty())
            return error;
    }

    if (! temp.overwriteTargetFileWithTemporary())
        return "Could not replace " + target.getFullPathName();

    return {};
}

torq::String saveRange (const AudioSnapshot& snapshot, double sampleRate, torq::int64 start, torq::int64 end, const torq::File& target,
                        int bitDepth, torq::AudioFormatManager& formats, const Markers& markers, const FileInfo& info)
{
    return save (*AudioEdits::crop (snapshot, start, end), sampleRate, target, bitDepth, formats, MarkerEdits::afterCrop (markers, start, end), info);
}

void registerFormats (torq::AudioFormatManager& formats)
{
    // All core audio codecs powered by clean-room zero-third-party TorqCore codecs:
    // WAV/BWF/RF64, AIFF/AIFC, FLAC, Ogg/Vorbis, and OS-native CoreAudio/MediaFoundation/ffmpeg.
    formats.registerFormat (new torq::WavAudioFormat(), true);
    formats.registerFormat (new torq::AiffAudioFormat(), false);
    formats.registerFormat (new torq::FlacAudioFormat(), false);
    formats.registerFormat (new torq::OggVorbisAudioFormat(), false);
   #if TORQ_APPLE
    formats.registerFormat (new torq::CoreAudioFormat(), false);
   #else
    formats.registerFormat (new GaplessMp3Format(), false);
    formats.registerFormat (new M4aFormat(), false);
   #endif
}

torq::Array<torq::File> filesIn (const torq::String& commandLine)
{
    torq::StringArray tokens;
    tokens.addTokens (commandLine, true);
    torq::Array<torq::File> files;

    for (auto token : tokens)
    {
        token = token.unquoted();

        if (torq::File::isAbsolutePath (token) && torq::File (token).existsAsFile())
            files.addIfNotAlreadyThere (torq::File (token));
    }

    return files;
}
}
