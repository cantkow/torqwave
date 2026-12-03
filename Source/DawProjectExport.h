#pragma once

#include "Session.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

/** Clean-room DAWproject (.dawproject v1.0) open-standard project exporter.
    Writes XSD-conformant metadata.xml and project.xml inside a PKZIP archive,
    packaging embedded audio files, MIDI note/CC clips, mixer routing, automation,
    markers, tempo maps, built-in EQ/Compressor/Limiter/NoiseGate devices, and
    third-party VST3/VST2/CLAP/AU plug-in state presets. */
namespace DawProjectExport
{
    struct Options
    {
        bool embedAudio = true;               // embed clip audio inside audio/ in the .dawproject ZIP
        torq::String title;                   // optional title for metadata.xml (defaults to target file stem)
        torq::String appVersion;              // optional Torqwave version string for <Application>
    };

    struct Report
    {
        int audioTracksExported = 0;
        int instrumentTracksExported = 0;
        int busesExported = 0;
        int foldersExported = 0;
        int vcasExported = 0;
        int audioClipsExported = 0;
        int noteClipsExported = 0;
        int audioFilesEmbedded = 0;
        int builtInDevicesExported = 0;
        int pluginsExported = 0;
        int automationLanesExported = 0;
        int markersExported = 0;
        torq::StringArray warnings;

        torq::String summaryText() const;
    };

    struct Result
    {
        torq::String error;
        Report report;
        bool ok() const noexcept { return error.isEmpty(); }
    };

    using TrackEffectsProvider = std::function<std::unique_ptr<torq::XmlElement> (torq::uint32 trackId)>;

    /** Build a complete .dawproject ZIP archive in memory (useful for tests and exportFile). */
    Result buildArchiveBytes (const SessionState& state,
                              const TrackEffectsProvider& trackEffects,
                              torq::AudioFormatManager& formats,
                              const Options& options,
                              std::vector<uint8_t>& zipBytesOut);

    /** Export a Torqwave SessionState + TrackEffects directly to a .dawproject file on disk. */
    Result exportFile (const SessionState& state,
                       const TrackEffectsProvider& trackEffects,
                       torq::AudioFormatManager& formats,
                       const torq::File& targetFile,
                       const Options& options = {});
}
