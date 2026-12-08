#pragma once

#include "AudioDocument.h"

namespace AudioFileIO
{
    /** The audio file types Finder offers to open with the app: keep in step with DOCUMENT_EXTENSIONS
        in CMakeLists.txt, which also names sessions (.tqsession). */
   #if TORQ_APPLE
    inline const torq::StringArray openedFromFinder { "wav", "aif", "aiff", "aifc", "flac", "ogg", "mp3", "m4a", "caf" };
   #elif TORQ_WINDOWS
    // M4A through Windows' own decoders (M4aFormat); AIFC and CAF, read by Core Audio on the Mac, open
    // through ffmpeg here (Ffmpeg::importExtensions).
    inline const torq::StringArray openedFromFinder { "wav", "aif", "aiff", "flac", "ogg", "mp3", "m4a" };
   #elif TORQ_LINUX
    // M4A through ffmpeg (M4aFormat); AIFC and CAF through ffmpeg too (Ffmpeg::importExtensions).
    inline const torq::StringArray openedFromFinder { "wav", "aif", "aiff", "flac", "ogg", "mp3", "m4a" };
   #else
    // AIFC, M4A and CAF are read by Core Audio on the Mac; elsewhere they open through ffmpeg (Ffmpeg::importExtensions).
    inline const torq::StringArray openedFromFinder { "wav", "aif", "aiff", "flac", "ogg", "mp3" };
   #endif

    /** Registers the audio formats the app reads and writes: JUCE's, with MP3 read gaplessly where
        Core Audio doesn't (GaplessMp3Format) and, on the Mac, Core Audio's MP3 reads giving the same
        samples from anywhere in the file as from its start. Use this rather than registerBasicFormats. */
    void registerFormats (torq::AudioFormatManager&);

    /** The files in a command line or an open-files request: each token, quoted or not, naming an
        existing file by its full path. Anything else (options, missing files) is left out. */
    torq::Array<torq::File> filesIn (const torq::String& commandLine);

    struct Loaded
    {
        AudioDocument::Snapshot snapshot;
        double sampleRate = 0.0;
        int bitDepth = 0;              // 32 means 32-bit float
        torq::String error;
        Markers markers;               // WAV cue points and regions, AIFF markers
        FileInfo info;                 // WAV INFO and bext, AIFF and MP3 ID3v2, MPEG-4 tags, Vorbis comments
    };

    /** Reads the whole file into memory, in blocks of a few seconds each. */
    Loaded load (const torq::File&, torq::AudioFormatManager&);

    /** Bit depths offered when saving to this file type (32 = float), best first. */
    torq::Array<int> bitDepthsFor (const torq::File&, torq::AudioFormatManager&);

    /** True for the file types that can hold markers (WAV, and AIFF without regions). */
    bool canStoreMarkers (const torq::File&);

    /** True for the file types Save keeps the tags in (WAV, AIFF, FLAC). */
    bool canStoreInfo (const torq::File&);

    /** True for the file types Save keeps the broadcast-wave details in (WAV). */
    bool canStoreBroadcast (const torq::File&);

    /** Writes the snapshot (and markers, where the format holds them) through a temporary file,
        then replaces the target. Integer formats get TPDF dither. Returns an error message, or
        empty on success. */
    torq::String save (const AudioSnapshot&, double sampleRate, const torq::File& target, int bitDepth,
                       torq::AudioFormatManager&, const Markers& = {}, const FileInfo& = {});

    /** Saves only [start, end), with the markers in it moved so start becomes frame 0, as Crop keeps them. */
    torq::String saveRange (const AudioSnapshot&, double sampleRate, torq::int64 start, torq::int64 end, const torq::File& target,
                            int bitDepth, torq::AudioFormatManager&, const Markers& = {}, const FileInfo& = {});
}
