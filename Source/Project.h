#pragma once

#include "OpenFiles.h"
#include "PreviousName.h"

/** A project (.tqproject): everything open, to come back to. The files open in the editor (each
    with its selection, cursor and zoom, and the video it goes with), which one is shown, the
    effects rack beside the editor with its effects' settings, the multitrack session (by its
    .tqsession file, which holds the tracks and their effects), and whether the editor or the
    session is in front.

    Audio isn't kept in the project file; it points to the files. Saving a project leaves the
    files you opened as they are: one with unsaved changes, or never saved, is written as a 32-bit
    float WAV into a folder beside the project ("<project> Files"), and the open file becomes that
    copy. An untitled session with tracks is saved into the same folder. Paths inside the
    project's own folder are kept relative to it, so the folder can be moved or copied whole.

    Each file's undo history is kept too, unless turned off: the audio blocks its steps share are
    written once each, as 32-bit float WAVs, into "<project> Files/History", with each step's
    markers, tags, sample rate and picture map, where the file was in its history and the step it
    was saved at. That can take a lot of room: every version of the audio the history holds. */
namespace Project
{
    inline constexpr const char* extension = "tqproject";

    /** A project file: Torqwave's, or SpectraBlade's (.sbproject). */
    inline bool isProject (const torq::File& file)  { return file.hasFileExtension (extension) || file.hasFileExtension (PreviousName::projectExtension); }

    /** One file's undo history: its steps, each as pieces of audio blocks that the steps share. */
    struct History
    {
        struct Piece
        {
            int block = 0;
            torq::int64 offset = 0, length = 0;
        };

        struct Step
        {
            int channels = 0;
            std::vector<Piece> pieces;
            Markers markers;
            double sampleRate = 44100.0;
            torq::String description;
            FileInfo info;   // its cover by `cover`
            int cover = -1;
            PictureMap picture;
            std::shared_ptr<const torq::XmlElement> rackApplied;   // the rack the step wrote in and emptied, or null
        };

        int position = 0, saved = -1, bitDepth = 24;
        std::vector<Step> steps;
        std::vector<std::shared_ptr<const AudioBlock>> blocks;              // gathered, to be written
        std::vector<std::shared_ptr<const torq::MemoryBlock>> covers;
        std::vector<torq::File> blockFiles, coverFiles;                     // written or read
    };

    struct OpenFile
    {
        torq::File file, video;
        FilePlace place;
        std::shared_ptr<History> history;   // none: opened as the file is
    };

    struct State
    {
        std::vector<OpenFile> files;
        int active = 0;                                    // in files
        bool multitrack = false;                           // the session in front, not the editor
        torq::File session;                                // none: no session
        std::shared_ptr<const torq::XmlElement> rack;      // the effects rack, as AudioEngine::createRackXml writes it
    };

    /** The folder beside a project that unsaved audio and an untitled session are written into. */
    torq::File filesFolder (const torq::File& project);

    std::unique_ptr<torq::XmlElement> toXml (const State&, const torq::File& project);

    struct Loaded
    {
        State state;
        torq::StringArray missing;   // files and a session no longer there (left out of state)
        std::vector<OpenFile> missingFiles;   // those files, each with its place (no history)
        torq::File missingSession;
        torq::String error;
    };

    Loaded fromXml (const torq::XmlElement&, const torq::File& project);

    torq::String save (const State&, const torq::File& project);
    Loaded load (const torq::File& project);

    //==============================================================================
    /** An open file to be written into the project's folder: changed since it was saved, or never saved. */
    struct Copy
    {
        int index = 0;
        AudioDocument::Snapshot snapshot;
        double sampleRate = 0.0;
        Markers markers;
        FileInfo info;
        torq::File target;
    };

    /** The open files that need writing for a project, with the names they get in its folder (their
        own name as .wav, numbered when taken; "Untitled" for one never saved). Message thread. */
    std::vector<Copy> copiesNeeded (const OpenFiles&, const torq::File& project);

    /** Writes them (any thread). progress (if given) is told how far it has got and may say stop. */
    torq::String writeCopies (const std::vector<Copy>&, torq::AudioFormatManager&, const std::function<bool (float)>& progress = {});

    /** Each open file written is now its copy, saved (unless it was edited meanwhile). Message thread. */
    void adoptCopies (OpenFiles&, const std::vector<Copy>&);

    /** Saves the session for a project if it needs it: one with changes into its own file, an untitled
        one with tracks into the project's folder. Gives the session file the project points to (none
        when there is no session), or an error. */
    std::pair<torq::File, torq::String> saveSession (AudioEngine&, const torq::File& project);

    /** A document's undo history, to keep in a project (nothing when it has no steps but its start). */
    std::shared_ptr<History> historyOf (const AudioDocument&);

    /** The folder histories are written into, and each file's within it. */
    torq::File historyFolder (const torq::File& project);

    /** Writes a history's blocks and covers into a folder (any thread). */
    torq::String writeHistory (History&, const torq::File& folder, torq::AudioFormatManager&, const std::function<bool()>& keepGoing = {});

    /** A history's steps, their audio read back from its block files (empty when one can't be read). */
    std::vector<AudioDocument::Step> readHistory (const History&, torq::AudioFormatManager&);

    /** Gives the gathered files their histories (taken by historyOf before saving, by open file), with
        where each file now is in it and the step it is saved at; a file edited meanwhile goes without. */
    void attachHistories (State&, const OpenFiles&, const std::vector<std::shared_ptr<History>>&);

    /** What is open now, as a project. activePlace: where the editor is in the file shown. */
    State gather (const OpenFiles&, const FilePlace& activePlace, const AudioEngine&, bool multitrack, const torq::File& session);

    /** Closes every open file (ask about changes first) and opens the project's, each with its video
        and place, the active one shown. Gives the active file's place and the files that couldn't be
        read. The session and rack are left to the caller (they load asynchronously). */
    struct Restored
    {
        FilePlace place;
        torq::StringArray missing;
    };

    /** preloaded (if given): each of the state's files already read, in order, used in place of
        reading it here (one with a history still comes from its history). */
    Restored restoreFiles (const State&, OpenFiles&, AudioEngine&, std::vector<AudioFileIO::Loaded>* preloaded = nullptr);
}
