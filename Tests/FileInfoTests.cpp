#include <torq/TorqHeader.h>
#include "../Source/FileInfo.h"
#include "../Source/AudioFileIO.h"
#include "../Source/AudioEdits.h"
#include "../Source/LossyFiles.h"
#include "../Source/Ffmpeg.h"
#include "TestUtils.h"
#include "FileInfoTests.h"

namespace
{
    using TestUtils::check;

    FileInfo sampleInfo()
    {
        FileInfo info;
        info.title = torq::String::fromUTF8 ("Caf\xc3\xa9 at Dawn \xe2\x98\x95");
        info.artist = "The Testers";
        info.album = "Measured Things";
        info.genre = "Ambient";
        info.year = "2026";
        info.track = "3/12";
        info.comment = torq::String::fromUTF8 ("Recorded in one take. \xc3\x9c" "bung.");
        return info;
    }

    bool sameTags (const FileInfo& a, const FileInfo& b)
    {
        return a.title == b.title && a.artist == b.artist && a.album == b.album && a.genre == b.genre && a.year == b.year
            && a.track == b.track && a.comment == b.comment;
    }

    bool contains (const torq::File& file, const char* text)
    {
        torq::MemoryBlock data;
        file.loadFileAsData (data);
        const auto* begin = (const char*) data.getData();
        const auto* end = begin + data.getSize();
        return std::search (begin, end, text, text + std::strlen (text)) != end;
    }

    /** The tags ffmpeg finds in a file (its ffmetadata output), as key=value lines; empty without ffmpeg. */
    torq::StringPairArray ffmpegTags (const torq::File& ffmpeg, const torq::File& file)
    {
        torq::StringPairArray tags;

        if (ffmpeg == torq::File())
            return tags;

        torq::TemporaryFile out (".txt");
        torq::ChildProcess p;

        if (! p.start (torq::StringArray { ffmpeg.getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", file.getFullPathName(),
                                           "-f", "ffmetadata", out.getFile().getFullPathName() }))
            return tags;

        p.readAllProcessOutput();

        for (const auto& line : torq::StringArray::fromLines (out.getFile().loadFileAsString()))
        {
            if (line.startsWithChar ('['))   // chapters (the markers) follow the file's own tags
                break;

            if (line.containsChar ('=') && ! line.startsWithChar (';'))
                tags.set (line.upToFirstOccurrenceOf ("=", false, false).toLowerCase(), line.fromFirstOccurrenceOf ("=", false, false));
        }

        // FFmpeg 9+ reports language-tagged ID3v2 COMM frames as "comment-eng" rather than "comment".
        if (tags["comment"].isEmpty() && tags["comment-eng"].isNotEmpty())
            tags.set ("comment", tags["comment-eng"]);

        return tags;
    }

    /** A test image encoded as JPEG or PNG: a gradient with a circle, width by height. */
    std::shared_ptr<const torq::MemoryBlock> coverImage (bool png, int width, int height)
    {
        torq::Image image (png ? torq::Image::ARGB : torq::Image::RGB, width, height, true);
        torq::Graphics g (image);
        g.setGradientFill (torq::ColourGradient (torq::Colours::darkblue, 0.0f, 0.0f, torq::Colours::orange, (float) width, (float) height, false));
        g.fillAll();
        g.setColour (torq::Colours::white.withAlpha (0.8f));
        g.fillEllipse (image.getBounds().toFloat().reduced ((float) width / 4.0f));
        torq::MemoryOutputStream out;
        torq::JPEGImageFormat jpeg;
        torq::PNGImageFormat pngFormat;
        jpeg.setQuality (0.85f);

        if (png)
            pngFormat.writeImageToStream (image, out);
        else
            jpeg.writeImageToStream (image, out);

        return std::make_shared<const torq::MemoryBlock> (out.getData(), out.getDataSize());
    }

    /** The picture ffmpeg finds in a file (its attached picture, copied out as it is), or empty. */
    torq::MemoryBlock ffmpegCover (const torq::File& ffmpeg, const torq::File& file, bool png)
    {
        torq::TemporaryFile out (png ? ".png" : ".jpg");
        torq::ChildProcess p;
        p.start (torq::StringArray { ffmpeg.getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", file.getFullPathName(), "-an",
                                     "-map", "0:v:0", "-c", "copy", "-f", "image2", out.getFile().getFullPathName() });
        p.readAllProcessOutput();
        torq::MemoryBlock data;
        out.getFile().loadFileAsData (data);
        return data;
    }

    bool ffmpegAgrees (const torq::StringPairArray& tags, const FileInfo& info)
    {
        return tags["title"] == info.title && tags["artist"] == info.artist && tags["album"] == info.album && tags["genre"] == info.genre
            && tags["date"] == info.year && tags["track"] == info.track && tags["comment"] == info.comment;
    }
}

void runFileInfoTests()
{
    torq::AudioFormatManager formats;
    AudioFileIO::registerFormats (formats);
    torq::TemporaryFile folderTemp;
    const auto folder = folderTemp.getFile();
    folder.createDirectory();
    const auto ffmpeg = Ffmpeg::find();

    const auto rate = 48000.0;
    torq::AudioBuffer<float> audio (2, 48000);
    torq::Random random (3);

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < audio.getNumSamples(); ++i)
            audio.setSample (ch, i, 0.3f * (random.nextFloat() * 2.0f - 1.0f));

    const auto snapshot = AudioEdits::fromBuffer (torq::AudioBuffer<float> (audio));
    auto info = sampleInfo();
    info.description = "Interview, take 2";
    info.originator = "Torqwave";
    info.originatorReference = "SB-0001";
    info.originationDate = "2026-11-05";
    info.originationTime = "14:30:00";
    info.timeReference = 2'592'000'000;   // 15:00 at 48 kHz

    // WAV: the tags in LIST INFO and the broadcast details in bext, beside markers, the audio untouched.
    {
        const auto file = folder.getChildFile ("tagged.wav");
        Markers markers { { 1000, 1000, "Start", 1 }, { 2000, 6000, "Region", 2 } };
        const auto error = AudioFileIO::save (*snapshot, rate, file, 32, formats, markers, info);
        const auto loaded = AudioFileIO::load (file, formats);
        torq::AudioBuffer<float> back (2, 48000);

        if (loaded.snapshot != nullptr)
            loaded.snapshot->read (back, 0, 0, 48000);

        auto identical = loaded.snapshot != nullptr && loaded.snapshot->getNumFrames() == 48000;

        for (int ch = 0; identical && ch < 2; ++ch)
            identical = std::memcmp (back.getReadPointer (ch), audio.getReadPointer (ch), 48000 * sizeof (float)) == 0;

        check (error.isEmpty() && loaded.error.isEmpty() && loaded.info == info && loaded.markers.size() == 2 && identical,
               "file info: a WAV keeps every field (Unicode too) and its markers, and its audio bit for bit");
        check (contains (file, "bext") && contains (file, "INFO") && contains (file, "IPRD"),
               "file info: the WAV has a bext chunk and a LIST INFO chunk");

        if (ffmpeg != torq::File())
        {
            const auto tags = ffmpegTags (ffmpeg, file);
            // ffmpeg 7+ shows bext's description and date over INFO's comment and year; ffmpeg 6 keeps INFO's when LIST INFO follows bext.
            check (tags["title"] == info.title && tags["artist"] == info.artist && tags["album"] == info.album && tags["genre"] == info.genre
                       && tags["track"] == info.track
                       && (tags["comment"] == info.description || tags["comment"] == info.comment)
                       && (tags["date"] == info.originationDate || tags["date"] == info.year)
                       && tags["encoded_by"] == info.originator && tags["originator_reference"] == info.originatorReference
                       && tags["time_reference"] == torq::String (info.timeReference),
                   "file info: ffmpeg reads the same tags and broadcast details from the WAV (bext's description and date over INFO's comment and year)");
        }

        const auto plain = folder.getChildFile ("plain.wav");
        AudioFileIO::save (*snapshot, rate, plain, 24, formats);
        check (! contains (plain, "INFO") && ! contains (plain, "bext") && AudioFileIO::load (plain, formats).info.isEmpty(),
               "file info: a WAV saved with no info has neither chunk");
    }

    // AIFF and FLAC: the tags (not the broadcast details), the audio as it is saved without them.
    for (const auto* name : { "tagged.aif", "tagged16.aiff", "tagged.flac" })
    {
        const auto file = folder.getChildFile (name);
        const auto plainFile = folder.getChildFile (torq::String ("plain-") + name);
        const auto bits = file.getFileName().contains ("16") ? 16 : 24;
        const auto step = 1.0f / (float) (1 << (bits - 1));
        const auto error = AudioFileIO::save (*snapshot, rate, file, bits, formats, {}, info);
        const auto plainError = AudioFileIO::save (*snapshot, rate, plainFile, bits, formats);
        const auto loaded = AudioFileIO::load (file, formats);
        const auto plain = AudioFileIO::load (plainFile, formats);
        auto identical = loaded.snapshot != nullptr && plain.snapshot != nullptr && loaded.snapshot->getNumFrames() == 48000
                         && plain.snapshot->getNumFrames() == 48000;
        torq::AudioBuffer<float> a (2, 48000), b (2, 48000);

        if (identical)
        {
            loaded.snapshot->read (a, 0, 0, 48000);
            plain.snapshot->read (b, 0, 0, 48000);
        }

        // Saving dithers (randomly, by up to a step each way), so the audio is compared to the source within 2 steps.
        auto worst = 0.0f;

        for (int ch = 0; identical && ch < 2; ++ch)
            for (int i = 0; i < 48000; ++i)
                worst = torq::jmax (worst, std::abs (a.getSample (ch, i) - audio.getSample (ch, i)));

        const auto kind = torq::String (bits) + "-bit " + (file.hasFileExtension ("flac") ? "FLAC" : "AIFF");
        check (error.isEmpty() && plainError.isEmpty() && loaded.error.isEmpty() && sameTags (loaded.info, info) && ! loaded.info.hasBroadcast()
                   && plain.info.isEmpty() && identical && worst <= 2.0f * step && file.getSize() > plainFile.getSize(),
               "file info: " + kind + " keeps the tags (Unicode too) and reads back at its length, the audio within 2 steps ("
                   + torq::String (worst / step, 2) + "); saved with no info, it has none");

        // Tagging a copy of the file saved without info leaves its audio bit for bit.
        const auto copy = folder.getChildFile (torq::String ("copy-") + name);
        plainFile.copyFileTo (copy);
        const auto tagError = file.hasFileExtension ("flac") ? FileInfoIO::addFlacComments (copy, info) : FileInfoIO::appendAiffTags (copy, info);
        const auto tagged = AudioFileIO::load (copy, formats);
        auto same = tagError.isEmpty() && tagged.snapshot != nullptr && tagged.snapshot->getNumFrames() == 48000 && sameTags (tagged.info, info);
        torq::AudioBuffer<float> c (2, 48000);

        if (same)
            tagged.snapshot->read (c, 0, 0, 48000);

        for (int ch = 0; same && ch < 2; ++ch)
            same = std::memcmp (c.getReadPointer (ch), b.getReadPointer (ch), 48000 * sizeof (float)) == 0;

        check (same, "file info: tagging a " + kind + " file leaves its audio bit for bit");

        if (ffmpeg != torq::File())
        {
            const auto tags = ffmpegTags (ffmpeg, file);
            const auto trackOk = file.hasFileExtension ("flac") ? tags["track"] == "3" && tags["tracktotal"] == "12" : tags["track"] == info.track;
            torq::ChildProcess decode;
            decode.start (torq::StringArray { ffmpeg.getFullPathName(), "-nostdin", "-v", "error", "-i", file.getFullPathName(), "-f", "null", "-" });
            const auto complaints = decode.readAllProcessOutput().trim();
            const bool tagsOk = tags["title"] == info.title && tags["artist"] == info.artist && tags["album"] == info.album && tags["genre"] == info.genre
                                && tags["date"] == info.year && tags["comment"] == info.comment && trackOk && complaints.isEmpty();
            torq::String diff;
            if (! tagsOk)
            {
                if (tags["title"] != info.title) diff << " title=" << tags["title"];
                if (tags["artist"] != info.artist) diff << " artist=" << tags["artist"];
                if (tags["album"] != info.album) diff << " album=" << tags["album"];
                if (tags["genre"] != info.genre) diff << " genre=" << tags["genre"];
                if (tags["date"] != info.year) diff << " date=" << tags["date"];
                if (tags["comment"] != info.comment) diff << " comment=" << tags["comment"];
            }
            check (tagsOk,
                   "file info: ffmpeg reads the same tags from the " + kind + " (track \"" + tags["track"] + "\", total \"" + tags["tracktotal"]
                       + "\") and decodes it without a complaint" + (complaints.isEmpty() ? torq::String() : ": " + complaints) + diff);
        }
    }

    {
        const auto flac = folder.getChildFile ("tagged.flac");
        auto changed = sampleInfo();
        changed.title = "Second Title";
        changed.track = "7";
        changed.comment = {};
        const auto again = FileInfoIO::addFlacComments (flac, changed);
        const auto reloaded = AudioFileIO::load (flac, formats);
        torq::MemoryBlock data;
        flac.loadFileAsData (data);
        int comments = 0;
        const auto* bytes = (const torq::uint8*) data.getData();

        for (size_t p = 4; p + 4 <= data.getSize();)
        {
            comments += (bytes[p] & 0x7f) == 4 ? 1 : 0;

            if ((bytes[p] & 0x80) != 0)
                break;

            p += 4 + (size_t) ((bytes[p + 1] << 16) | (bytes[p + 2] << 8) | bytes[p + 3]);
        }

        check (again.isEmpty() && comments == 1 && reloaded.info.title == "Second Title" && reloaded.info.track == "7" && reloaded.info.comment.isEmpty()
                   && reloaded.snapshot != nullptr && reloaded.snapshot->getNumFrames() == 48000,
               "file info: tagging a FLAC file again replaces its Vorbis comment (one block left) and keeps its audio");

        const auto riff = folder.getChildFile ("x.wav"), aiff = folder.getChildFile ("x.aiff"), mp3 = folder.getChildFile ("x.mp3");
        check (AudioFileIO::canStoreInfo (riff) && AudioFileIO::canStoreInfo (aiff) && AudioFileIO::canStoreInfo (flac) && ! AudioFileIO::canStoreInfo (mp3)
                   && AudioFileIO::canStoreBroadcast (riff) && ! AudioFileIO::canStoreBroadcast (aiff) && ! AudioFileIO::canStoreBroadcast (flac),
               "file info: Save keeps the tags in WAV, AIFF and FLAC, and the broadcast details in WAV only");
    }

    // AIFF files written by another program: the NAME, AUTH and ANNO chunks, and an ID3 chunk in a
    // 32-bit float AIFF-C file (ffmpeg writes ID3v2.4).
    if (ffmpeg != torq::File())
    {
        const auto run = [&ffmpeg, &folder] (const torq::StringArray& options, const torq::File& out)
        {
            torq::StringArray args { ffmpeg.getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", folder.getChildFile ("plain.wav").getFullPathName() };
            args.addArray (options);
            args.add (out.getFullPathName());
            torq::ChildProcess p;
            p.start (args);
            p.readAllProcessOutput();
        };

        const auto aiff = folder.getChildFile ("old-style.aiff");
        run ({ "-metadata", "title=Old Title", "-metadata", "author=Old Artist", "-metadata", "comment=Old note", "-c:a", "pcm_s16be" }, aiff);
        const auto old = AudioFileIO::load (aiff, formats);

        const auto aifc = folder.getChildFile ("id3.aifc");
        auto args = FileInfoIO::ffmpegArguments (info);
        args.addArray ({ "-c:a", "pcm_f32be", "-write_id3v2", "1", "-f", "aiff" });
        run (args, aifc);
        FileInfo fromId3;
        FileInfoIO::readAiff (aifc, fromId3);

        check (contains (aiff, "NAME") && contains (aiff, "AUTH") && ! contains (aiff, "ID3 ") && old.info.title == "Old Title"
                   && old.info.artist == "Old Artist" && old.info.comment == "Old note" && contains (aifc, "AIFC") && contains (aifc, "ID3 ")
                   && sameTags (fromId3, info),
               "file info: an AIFF file's NAME, AUTH and ANNO chunks are read, and the ID3 chunk in an AIFF-C file (both as ffmpeg writes them)");
    }

    // MP3: an ID3v2.3 tag ahead of LAME's tag frame.
    {
        const auto file = folder.getChildFile ("tagged.mp3");
        const auto error = LossyFiles::write (*snapshot, rate, file, {}, {}, info);
        const auto loaded = AudioFileIO::load (file, formats);
        check (error.isEmpty() && contains (file, "ID3") && sameTags (loaded.info, info) && ! loaded.info.hasBroadcast()
                   && loaded.snapshot != nullptr && loaded.snapshot->getNumFrames() == 48000,
               "file info: an MP3 keeps the tags in ID3v2, and still reads back at its exact length ("
                   + torq::String (loaded.snapshot != nullptr ? loaded.snapshot->getNumFrames() : -1) + " frames)");

        if (ffmpeg != torq::File())
            check (ffmpegAgrees (ffmpegTags (ffmpeg, file), info), "file info: ffmpeg reads the same tags from the MP3");

        const auto plain = folder.getChildFile ("plain.mp3");
        LossyFiles::write (*snapshot, rate, plain, {});
        check (! contains (plain, "ID3"), "file info: an MP3 with no info has no ID3 tag");
    }

    // ID3v2.4, as other programs write it: UTF-8 text and TDRC.
    {
        torq::MemoryOutputStream frames;
        const auto frame = [&frames] (const char* id, const torq::String& text)
        {
            frames.write (id, 4);
            const auto size = (int) text.getNumBytesAsUTF8() + 1;

            for (int shift : { 21, 14, 7, 0 })
                frames.writeByte ((char) ((size >> shift) & 0x7f));

            frames.writeShort (0);
            frames.writeByte (3);
            frames.write (text.toRawUTF8(), text.getNumBytesAsUTF8());
        };
        frame ("TIT2", torq::String::fromUTF8 ("Gr\xc3\xbc\xc3\x9f" "e"));
        frame ("TDRC", "2024-05-01");
        frame ("TCON", "(17)Rock");

        torq::MemoryOutputStream tag;
        tag.write ("ID3\x04\x00\x00", 6);
        const auto size = (int) frames.getDataSize();

        for (int shift : { 21, 14, 7, 0 })
            tag.writeByte ((char) ((size >> shift) & 0x7f));

        tag << frames.getMemoryBlock();
        const auto file = folder.getChildFile ("v24.mp3");
        file.replaceWithData (tag.getData(), tag.getDataSize());
        FileInfo read;
        FileInfoIO::readId3v2 (file, read);
        check (read.title == torq::String::fromUTF8 ("Gr\xc3\xbc\xc3\x9f" "e") && read.year == "2024-05-01" && read.genre == "Rock",
               "file info: ID3v2.4 tags are read (UTF-8, TDRC, a genre with its old number)");
    }

    // AAC: the tags in moov/udta/meta/ilst, in the room kept for them.
    {
        const auto file = folder.getChildFile ("tagged.m4a");
        const auto error = LossyFiles::write (*snapshot, rate, file, { LossyFiles::Kind::aac, 256 }, {}, info);
        const auto loaded = AudioFileIO::load (file, formats);
        check (error.isEmpty() && sameTags (loaded.info, info) && loaded.snapshot != nullptr && loaded.snapshot->getNumFrames() == 48000,
               "file info: an .m4a keeps the tags, and still reads back at its exact length");

        if (ffmpeg != torq::File())
            check (ffmpegAgrees (ffmpegTags (ffmpeg, file), info), "file info: ffmpeg reads the same tags from the .m4a");

        auto wordy = info;
        wordy.comment = torq::String::repeatedString ("A long comment. ", 250).trim();
        const auto longFile = folder.getChildFile ("long.m4a");
        const auto longError = LossyFiles::write (*snapshot, rate, longFile, { LossyFiles::Kind::aac, 128 }, {}, wordy);
        const auto longLoaded = AudioFileIO::load (longFile, formats);
        check (longError.isEmpty() && longLoaded.info.comment == wordy.comment && longLoaded.snapshot != nullptr
                   && longLoaded.snapshot->getNumFrames() == 48000,
               "file info: a 4,000-character comment fits in an .m4a too");
    }

    // Through ffmpeg: tags written into an export, and read from a file it opens.
    if (ffmpeg != torq::File())
    {
        const auto wav = folder.getChildFile ("plain.wav");
        const auto opus = folder.getChildFile ("tagged.opus");
        const auto error = Ffmpeg::encode (ffmpeg, wav, opus, Ffmpeg::targets()[0], 128, {}, info);
        const auto loaded = AudioFileIO::load (opus, formats);
        check (error.isEmpty() && sameTags (loaded.info, info),
               "file info: an Opus export through ffmpeg carries the tags, and they are read back when it is opened");
    }

    // FLAC files written by another program: their Vorbis comments are read.
    if (ffmpeg != torq::File())
    {
        const auto flac = folder.getChildFile ("tagged.flac");
        torq::StringArray command { ffmpeg.getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", folder.getChildFile ("plain.wav").getFullPathName() };
        command.addArray (FileInfoIO::ffmpegArguments (info));
        command.addArray ({ "-c:a", "flac", flac.getFullPathName() });
        torq::ChildProcess p;
        p.start (command);
        p.readAllProcessOutput();
        const auto loaded = AudioFileIO::load (flac, formats);
        check (loaded.error.isEmpty() && sameTags (loaded.info, info), "file info: a FLAC file's Vorbis comments are read");
    }

    // Cover art: a JPEG or PNG front cover in every format that keeps tags.
    {
        const auto jpeg = coverImage (false, 600, 600), png = coverImage (true, 320, 200);
        int checkedByFfmpeg = 0;
        torq::StringArray notByFfmpeg;
        auto allKept = true;
        torq::String lengths;

        for (const auto* name : { "cover.wav", "cover.aiff", "cover.flac", "cover.mp3", "cover.m4a" })
        {
            const auto file = folder.getChildFile (name);
            const auto usePng = file.hasFileExtension ("flac;m4a");
            auto withCover = file.hasFileExtension ("wav") ? info : sampleInfo();
            withCover.cover = usePng ? png : jpeg;
            const auto error = file.hasFileExtension ("mp3") ? LossyFiles::write (*snapshot, rate, file, {}, {}, withCover)
                             : file.hasFileExtension ("m4a") ? LossyFiles::write (*snapshot, rate, file, { LossyFiles::Kind::aac, 192 }, {}, withCover)
                                                             : AudioFileIO::save (*snapshot, rate, file, 24, formats, {}, withCover);
            const auto loaded = AudioFileIO::load (file, formats);
            const auto kept = error.isEmpty() && loaded.info == withCover && loaded.snapshot != nullptr && loaded.snapshot->getNumFrames() == 48000;
            allKept = allKept && kept;
            lengths << (lengths.isEmpty() ? "" : ", ") << file.getFileExtension().substring (1) << " "
                    << (loaded.snapshot != nullptr ? loaded.snapshot->getNumFrames() : -1);

            if (! kept)
                torq::Logger::writeToLog ("cover not kept in " + file.getFileName() + ": " + error + " " + loaded.error);

            if (ffmpeg != torq::File())
            {
                if (ffmpegCover (ffmpeg, file, usePng) == *withCover.cover)
                    ++checkedByFfmpeg;
                else
                    notByFfmpeg.add (file.getFileExtension().substring (1));
            }
        }

        check (allKept, "file info: a front cover (600 x 600 JPEG, " + torq::File::descriptionOfSizeInBytes ((torq::int64) jpeg->getSize())
                            + "; 320 x 200 PNG, " + torq::File::descriptionOfSizeInBytes ((torq::int64) png->getSize())
                            + ") is kept byte for byte in WAV, AIFF, FLAC, MP3 and .m4a files, beside the tags, each still read at its length (" + lengths + ")");

        if (ffmpeg != torq::File())
            check (notByFfmpeg.isEmpty(), "file info: ffmpeg finds the same picture, byte for byte, in " + torq::String (checkedByFfmpeg) + " of 5 formats"
                                              + (notByFfmpeg.isEmpty() ? torq::String() : " (not in " + notByFfmpeg.joinIntoString (", ") + ")"));

        // Covers ffmpeg attaches to files are read.
        if (ffmpeg != torq::File())
        {
            const auto image = folder.getChildFile ("cover-in.jpg");
            image.replaceWithData (jpeg->getData(), jpeg->getSize());
            torq::StringArray found;

            for (const auto* name : { "ff-cover.mp3", "ff-cover.m4a", "ff-cover.flac" })
            {
                const auto out = folder.getChildFile (name);
                const torq::String codec = out.hasFileExtension ("mp3") ? "libmp3lame" : out.hasFileExtension ("m4a") ? "aac" : "flac";
                torq::ChildProcess p;
                p.start (torq::StringArray { ffmpeg.getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", folder.getChildFile ("plain.wav").getFullPathName(),
                                             "-i", image.getFullPathName(), "-map", "0:a", "-map", "1", "-c:a", codec, "-c:v", "copy",
                                             "-disposition:v", "attached_pic", out.getFullPathName() });
                p.readAllProcessOutput();
                const auto loaded = AudioFileIO::load (out, formats);

                if (loaded.info.hasCover() && *loaded.info.cover == *jpeg)
                    found.add (out.getFileExtension().substring (1));
            }

            check (found.size() == 3, "file info: the covers ffmpeg attaches to MP3, .m4a and FLAC files are read, byte for byte (found in: "
                                          + found.joinIntoString (", ") + ")");
        }

        // A large cover (random pixels, so it doesn't compress) in an .m4a: room is kept for it before the audio.
        {
            torq::Image noisy (torq::Image::RGB, 1200, 1200, false);
            torq::Random r (9);

            for (int y = 0; y < noisy.getHeight(); ++y)
                for (int x = 0; x < noisy.getWidth(); ++x)
                    noisy.setPixelAt (x, y, torq::Colour ((torq::uint32) r.nextInt() | 0xff000000u));

            torq::MemoryOutputStream out;
            torq::JPEGImageFormat format;
            format.setQuality (0.85f);
            format.writeImageToStream (noisy, out);
            auto big = sampleInfo();
            big.cover = std::make_shared<const torq::MemoryBlock> (out.getData(), out.getDataSize());
            const auto file = folder.getChildFile ("big-cover.m4a"), plainM4a = folder.getChildFile ("plain-cover.m4a");
            const auto error = LossyFiles::write (*snapshot, rate, file, { LossyFiles::Kind::aac, 192 }, {}, big);
            LossyFiles::write (*snapshot, rate, plainM4a, { LossyFiles::Kind::aac, 192 }, {}, sampleInfo());
            const auto loaded = AudioFileIO::load (file, formats);
            const auto spare = file.getSize() - plainM4a.getSize() - (torq::int64) big.cover->getSize();
            check (error.isEmpty() && loaded.info == big && loaded.snapshot != nullptr && loaded.snapshot->getNumFrames() == 48000,
                   "file info: a " + torq::File::descriptionOfSizeInBytes ((torq::int64) big.cover->getSize()) + " cover fits in an .m4a, kept byte for byte at its length ("
                       + torq::String (spare) + " bytes more than the cover left free beside it)");
        }

        // A cover alone; replacing and removing it; what isn't an image.
        FileInfo coverOnly;
        coverOnly.cover = jpeg;
        const auto bare = folder.getChildFile ("cover-only.wav");
        AudioFileIO::save (*snapshot, rate, bare, 16, formats, {}, coverOnly);
        const auto bareLoaded = AudioFileIO::load (bare, formats);

        const auto flac = folder.getChildFile ("cover.flac");
        auto swapped = sampleInfo();
        swapped.cover = jpeg;
        FileInfoIO::addFlacComments (flac, swapped);
        FileInfo afterSwap;
        FileInfoIO::readFlac (flac, afterSwap);
        const auto pictures = [&flac]
        {
            torq::MemoryBlock data;
            flac.loadFileAsData (data);
            int count = 0;
            const auto* b = (const torq::uint8*) data.getData();

            for (size_t at = 4; at + 4 <= data.getSize();)
            {
                count += (b[at] & 0x7f) == 6 ? 1 : 0;

                if ((b[at] & 0x80) != 0)
                    break;

                at += 4 + (size_t) ((b[at + 1] << 16) | (b[at + 2] << 8) | b[at + 3]);
            }

            return count;
        };
        const auto oneAfterSwap = pictures();
        FileInfoIO::addFlacComments (flac, sampleInfo());
        FileInfo afterRemove;
        FileInfoIO::readFlac (flac, afterRemove);

        const char gif[] = "GIF89a\x01\x00\x01\x00";
        torq::MemoryBlock huge (FileInfo::maxCoverBytes + 1);
        static_cast<torq::uint8*> (huge.getData())[0] = 0xff;
        static_cast<torq::uint8*> (huge.getData())[1] = 0xd8;
        static_cast<torq::uint8*> (huge.getData())[2] = 0xff;

        check (bareLoaded.info == coverOnly && ! contains (bare, "INFO") && contains (bare, "id3 ")
                   && afterSwap.hasCover() && *afterSwap.cover == *jpeg && oneAfterSwap == 1 && ! afterRemove.hasCover() && pictures() == 0
                   && ! FileInfoIO::isCoverImage (gif, sizeof (gif) - 1) && ! FileInfoIO::isCoverImage (huge.getData(), huge.getSize())
                   && FileInfoIO::isCoverImage (jpeg->getData(), jpeg->getSize()),
               "file info: a cover alone goes in a WAV's id3 chunk with no INFO chunk; a FLAC file's cover is replaced (one PICTURE block) "
               "and removed; a GIF or an image over 8 MB is not a cover");
    }

    // The document: the info as an undo step, carried through other edits.
    {
        AudioDocument doc;
        doc.reset (snapshot, rate, {}, 32, {}, sampleInfo());
        auto changed = doc.getInfo();
        changed.title = "Renamed";
        doc.setInfo (changed, "File Info");
        const auto afterSet = doc.getInfo().title == "Renamed" && doc.isDirty() && doc.getUndoDescription() == "File Info";
        doc.apply (AudioEdits::fromBuffer (torq::AudioBuffer<float> (2, 100)), "Crop");
        const auto carried = doc.getInfo().title == "Renamed";
        doc.undo();
        doc.undo();
        check (afterSet && carried && doc.getInfo() == sampleInfo() && ! doc.isDirty(),
               "file info: changing it is an undo step, other edits carry it on, and undo brings back the old info");
    }

    folder.deleteRecursively();
}
