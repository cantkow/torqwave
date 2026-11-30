#pragma once

#include <torq/TorqHeader.h>
#include "Markers.h"
#include "FileInfo.h"
#include "PictureMap.h"

//==============================================================================
/** Immutable multichannel audio. Edits never change a block; they make new snapshots
    that reference ranges of existing blocks, so undo and copy cost almost nothing. */
class AudioBlock
{
public:
    explicit AudioBlock (torq::AudioBuffer<float>&& samples);

    int getNumChannels() const noexcept           { return data.getNumChannels(); }
    torq::int64 getNumFrames() const noexcept     { return data.getNumSamples(); }
    const float* getChannel (int ch) const        { return data.getReadPointer (ch); }

    /** Min/max of one channel over frames [start, end), using precomputed peaks where possible. */
    torq::Range<float> getPeak (int channel, torq::int64 start, torq::int64 end) const;

    static constexpr int framesPerPeak = 256;

private:
    torq::AudioBuffer<float> data;
    std::vector<std::vector<torq::Range<float>>> peaks;   // [channel][chunk]
};

//==============================================================================
/** One state of the document: an ordered list of block ranges. */
class AudioSnapshot
{
public:
    struct Segment
    {
        std::shared_ptr<const AudioBlock> block;
        torq::int64 offset = 0;   // first frame used in the block
        torq::int64 length = 0;   // frames used
    };

    AudioSnapshot (int numChannels, std::vector<Segment> segments);

    int getNumChannels() const noexcept           { return numChannels; }
    torq::int64 getNumFrames() const noexcept     { return totalFrames; }
    const std::vector<Segment>& getSegments() const noexcept { return segments; }

    /** Copies frames [start, start + numFrames) into dest at destStart. Frames past the end read as silence. */
    void read (torq::AudioBuffer<float>& dest, int destStart, torq::int64 start, int numFrames) const;

    torq::Range<float> getPeak (int channel, torq::int64 start, torq::int64 end) const;

    /** The segments covering [start, end), trimmed to it. */
    std::vector<Segment> slice (torq::int64 start, torq::int64 end) const;

private:
    int findSegment (torq::int64 frame) const;

    int numChannels;
    std::vector<Segment> segments;
    std::vector<torq::int64> starts;   // document frame where each segment begins
    torq::int64 totalFrames = 0;
};

//==============================================================================
/** The open audio file: current snapshot and markers, sample rate, undo history and dirty state.
    Edit methods must be called on the message thread. getSnapshot() may be called from any thread. */
class AudioDocument final : public torq::ChangeBroadcaster
{
public:
    AudioDocument();

    using Snapshot = std::shared_ptr<const AudioSnapshot>;

    /** Replaces everything (new file); clears undo history. */
    void reset (Snapshot initial, double sampleRate, const torq::File& file, int sourceBitDepth, Markers = {}, FileInfo = {});

    Snapshot getSnapshot() const;
    torq::uint32 getVersion() const noexcept      { return version.load(); }

    /** Message thread only. */
    const Markers& getMarkers() const noexcept    { return history[(size_t) position].markers; }

    /** The file's title, artist and so on, and its broadcast details. Message thread only. */
    const FileInfo& getInfo() const noexcept      { return history[(size_t) position].info; }

    /** Increments each time a different file (or a new empty document) is loaded. */
    int getResetCount() const noexcept            { return resetCount; }

    bool hasAudio() const                         { return getSnapshot()->getNumFrames() > 0; }
    double getSampleRate() const noexcept         { return sampleRate.load(); }
    int getNumChannels() const                    { return getSnapshot()->getNumChannels(); }
    torq::int64 getNumFrames() const              { return getSnapshot()->getNumFrames(); }
    torq::File getFile() const                    { return file; }
    int getSourceBitDepth() const noexcept        { return sourceBitDepth; }

    /** The video the sound goes with: the file itself when opened from a video, or one attached
        (Video::isVideoFile). Kept through Save As; not an undo step. Message thread only. */
    torq::File getVideo() const                   { return video; }
    void setVideo (const torq::File&);

    /** Which part of the video goes with each stretch of the sound, as edits that change the length
        have left it (undone and redone with them). Message thread only. */
    const PictureMap& getPictureMap() const noexcept   { return history[(size_t) position].picture; }

    /** The effects rack a step wrote into the audio and emptied (AudioEngine::createRackXml()), kept
        so undoing that step can bring the rack back; null for every other step or a step that is
        not there. Set on the step the document is at. Message thread only. */
    std::shared_ptr<const torq::XmlElement> getRackAppliedAt (int step) const;
    void setRackApplied (std::shared_ptr<const torq::XmlElement>);

    //==============================================================================
    /** Applies a new state as one undoable step. The first form keeps the markers as they are
        (for edits that do not move audio in time). */
    void apply (Snapshot next, const torq::String& description);
    void apply (Snapshot next, const torq::String& description, Markers);

    /** Replaces the audio with a version at another sample rate, as one undoable step. */
    void applyNewRate (Snapshot next, double newSampleRate, Markers, const torq::String& description);

    /** Changes only the markers, as one undoable step. */
    void setMarkers (Markers, const torq::String& description);

    /** Changes only the file info, as one undoable step. */
    void setInfo (FileInfo, const torq::String& description);

    bool canUndo() const noexcept                 { return position > 0; }
    bool canRedo() const noexcept                 { return position + 1 < (int) history.size(); }
    torq::String getUndoDescription() const;
    torq::String getRedoDescription() const;
    void undo();
    void redo();

    /** The undo steps, oldest first: the first is where the file started (no description), and
        getPosition() is the one it is at. Steps after it can be redone. */
    torq::StringArray getHistory() const;
    int getPosition() const noexcept              { return position; }

    /** Goes back or forward to a step in getHistory(), as that many undos or redos would. */
    void goTo (int step);

    bool isDirty() const noexcept                 { return position != savedPosition; }

    /** The step the file was last saved at (-1: none that can be reached). */
    int getSavedPosition() const noexcept         { return savedPosition; }

    /** An undo step, as getSteps() gives them and restoreHistory() takes them. */
    struct Step
    {
        Snapshot snapshot;
        Markers markers;
        double sampleRate = 44100.0;
        torq::String description;
        FileInfo info;
        PictureMap picture;
        std::shared_ptr<const torq::XmlElement> rackApplied;
    };

    /** Every undo step, oldest first (getPosition() is the one it is at). Message thread only. */
    std::vector<Step> getSteps() const;

    /** Replaces everything with these steps, at position, saved at savedPosition (-1: none), as a
        file read from `file` (counted as a new file). Message thread only. */
    void restoreHistory (std::vector<Step>, int position, int savedPosition, const torq::File& file, int sourceBitDepth);
    void markSaved (const torq::File& savedAs, int bitDepth);

    /** Trades everything with another document (its audio, undo history, markers, file, video and saved
        point), as switching between open files does; counted as a new file by both. The audio
        leaving this one is held until the audio thread lets go of it. Message thread only. */
    void swapWith (AudioDocument& other);

    /** Frees snapshots dropped from history once the audio thread has let go of them. */
    void releaseUnusedSnapshots();

private:
    struct Entry
    {
        Snapshot snapshot;
        Markers markers;
        double sampleRate;
        torq::String description;
        FileInfo info {};
        PictureMap picture {};
        std::shared_ptr<const torq::XmlElement> rackApplied {};
    };

    void setCurrent (const Entry&);
    void push (Entry, bool keepInfo = true, bool sameTime = false);
    void retire (Snapshot);

    mutable torq::SpinLock lock;
    Snapshot current;
    std::atomic<torq::uint32> version { 0 };

    std::vector<Entry> history;
    int position = 0;
    int savedPosition = 0;
    std::vector<Snapshot> pendingRelease;

    std::atomic<double> sampleRate { 44100.0 };
    torq::File file, video;
    int sourceBitDepth = 24;
    int resetCount = 0;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioDocument)
};
