#include "Ffmpeg.h"

#if TORQ_IOS

#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace Ffmpeg
{
namespace
{
    NSString* toNSString (const torq::String& s)
    {
        return [NSString stringWithUTF8String: s.toRawUTF8()];
    }

    NSURL* fileURL (const torq::File& f)
    {
        return [NSURL fileURLWithPath: toNSString (f.getFullPathName())];
    }

    torq::String nsErrorMessage (NSError* err, const char* fallback)
    {
        if (err != nil && err.localizedDescription.length > 0)
            return torq::String::fromUTF8 (err.localizedDescription.UTF8String);
        return torq::String (fallback);
    }

    AVFileType fileTypeForExtension (const torq::String& ext)
    {
        const auto lower = ext.toLowerCase();
        if (lower == "mov") return AVFileTypeQuickTimeMovie;
        if (lower == "m4v") return AVFileTypeAppleM4V;
        return AVFileTypeMPEG4;
    }

    /** Formats a 32-bit SMPTE frame counter into HH:MM:SS:FF (or HH:MM:SS;FF for drop-frame). */
    torq::String formatTimecodeFromFrames (int64_t totalFrames, int nominalFps, bool dropFrame)
    {
        if (totalFrames < 0 || nominalFps <= 0)
            return {};

        int64_t frames = totalFrames;
        if (dropFrame && (nominalFps == 30 || nominalFps == 60))
        {
            const int drop = (nominalFps == 60) ? 4 : 2;
            const int64_t framesPer10Min = (int64_t) nominalFps * 600 - drop * 9;
            const int64_t framesPerMin = (int64_t) nominalFps * 60 - drop;
            const int64_t d = frames / framesPer10Min;
            const int64_t m = frames % framesPer10Min;
            frames += drop * 9 * d;
            if (m >= drop)
                frames += drop * ((m - drop) / framesPerMin);
        }

        const int64_t ff = frames % nominalFps;
        const int64_t totalSec = frames / nominalFps;
        const int64_t ss = totalSec % 60;
        const int64_t mm = (totalSec / 60) % 60;
        const int64_t hh = (totalSec / 3600) % 24;

        char buf[32];
        std::snprintf (buf, sizeof (buf), "%02lld:%02lld:%02lld%c%02lld",
                       (long long) hh, (long long) mm, (long long) ss,
                       dropFrame ? ';' : ':', (long long) ff);
        return torq::String (buf);
    }

    /** Reads the first SMPTE timecode sample from an AVAsset's timecode track (if present). */
    torq::String readAssetTimecode (AVAsset* asset)
    {
       #pragma clang diagnostic push
       #pragma clang diagnostic ignored "-Wdeprecated-declarations"
        NSArray<AVAssetTrack*>* tcTracks = [asset tracksWithMediaType: AVMediaTypeTimecode];
       #pragma clang diagnostic pop
        if (tcTracks.count == 0)
            return {};

        AVAssetTrack* tcTrack = tcTracks.firstObject;
        NSError* err = nil;
        AVAssetReader* reader = [AVAssetReader assetReaderWithAsset: asset error: &err];
        if (reader == nil || err != nil)
            return {};

        AVAssetReaderTrackOutput* out = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack: tcTrack outputSettings: nil];
        if (! [reader canAddOutput: out])
            return {};
        [reader addOutput: out];
        if (! [reader startReading])
            return {};

        torq::String result;
        CMSampleBufferRef sb = [out copyNextSampleBuffer];
        if (sb != nullptr)
        {
            CMFormatDescriptionRef fmt = CMSampleBufferGetFormatDescription (sb);
            CMBlockBufferRef block = CMSampleBufferGetDataBuffer (sb);
            if (fmt != nullptr && block != nullptr)
            {
                const FourCharCode subType = CMFormatDescriptionGetMediaSubType (fmt);
                const uint32_t flags = CMTimeCodeFormatDescriptionGetTimeCodeFlags (fmt);
                const bool dropFrame = (flags & kCMTimeCodeFlag_DropFrame) != 0;
                const CMTime frameDur = CMTimeCodeFormatDescriptionGetFrameDuration (fmt);
                const int fps = (frameDur.value > 0 && frameDur.timescale > 0)
                                    ? (int) std::llround ((double) frameDur.timescale / (double) frameDur.value)
                                    : 24;

                size_t len = 0;
                char* data = nullptr;
                if (CMBlockBufferGetDataPointer (block, 0, nullptr, &len, &data) == kCMBlockBufferNoErr && data != nullptr)
                {
                    if (subType == kCMTimeCodeFormatType_TimeCode32 && len >= 4)
                    {
                        uint32_t be = 0;
                        std::memcpy (&be, data, 4);
                        const int32_t frameNum = (int32_t) CFSwapInt32BigToHost (be);
                        result = formatTimecodeFromFrames (frameNum, fps, dropFrame);
                    }
                    else if (subType == kCMTimeCodeFormatType_TimeCode64 && len >= 8)
                    {
                        uint64_t be = 0;
                        std::memcpy (&be, data, 8);
                        const int64_t frameNum = (int64_t) CFSwapInt64BigToHost (be);
                        result = formatTimecodeFromFrames (frameNum, fps, dropFrame);
                    }
                }
            }
            CFRelease (sb);
        }
        [reader cancelReading];
        return result;
    }

    /** Lossless video passthrough + AAC/LPCM audio mux via AVAssetReader + AVAssetWriter. */
    torq::String replaceAudioPassthrough (const torq::File& video, const torq::File& wav, const torq::File& tempTarget,
                                          const VideoAudio& audioSpec, const std::function<bool()>& keepGoing)
    {
        AVURLAsset* videoAsset = [AVURLAsset URLAssetWithURL: fileURL (video) options: nil];
        AVURLAsset* audioAsset = [AVURLAsset URLAssetWithURL: fileURL (wav) options: nil];

       #pragma clang diagnostic push
       #pragma clang diagnostic ignored "-Wdeprecated-declarations"
        NSArray<AVAssetTrack*>* vTracks = [videoAsset tracksWithMediaType: AVMediaTypeVideo];
        NSArray<AVAssetTrack*>* aTracks = [audioAsset tracksWithMediaType: AVMediaTypeAudio];
       #pragma clang diagnostic pop

        if (vTracks.count == 0)
            return "No video track found in " + video.getFileName() + ".";
        if (aTracks.count == 0)
            return "No audio track found in the rendered WAV.";

        AVAssetTrack* vTrack = vTracks.firstObject;
        AVAssetTrack* aTrack = aTracks.firstObject;

        // Inspect source WAV sample rate & channel count for clean encoding settings.
        double sampleRate = 48000.0;
        int channels = 2;
        if (aTrack.formatDescriptions.count > 0)
        {
            CMAudioFormatDescriptionRef afd = (__bridge CMAudioFormatDescriptionRef) aTrack.formatDescriptions.firstObject;
            if (const AudioStreamBasicDescription* asbd = CMAudioFormatDescriptionGetStreamBasicDescription (afd))
            {
                if (asbd->mSampleRate > 0) sampleRate = asbd->mSampleRate;
                if (asbd->mChannelsPerFrame > 0) channels = (int) asbd->mChannelsPerFrame;
            }
        }

        NSError* err = nil;
        AVAssetReader* videoReader = [AVAssetReader assetReaderWithAsset: videoAsset error: &err];
        if (videoReader == nil || err != nil)
            return nsErrorMessage (err, "Could not open video for reading.");

        AVAssetReader* audioReader = [AVAssetReader assetReaderWithAsset: audioAsset error: &err];
        if (audioReader == nil || err != nil)
            return nsErrorMessage (err, "Could not open audio for reading.");

        // nil outputSettings keeps compressed video packets untouched (zero video re-encoding).
        AVAssetReaderTrackOutput* vOut = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack: vTrack outputSettings: nil];
        vOut.alwaysCopiesSampleData = NO;
        [videoReader addOutput: vOut];

        const auto ext = video.getFileExtension().substring (1).toLowerCase();
        NSDictionary* pcmReadSettings = @{
            AVFormatIDKey: @(kAudioFormatLinearPCM),
            AVLinearPCMBitDepthKey: @(ext == "mov" ? 24 : 16),
            AVLinearPCMIsFloatKey: @NO,
            AVLinearPCMIsBigEndianKey: @NO,
            AVLinearPCMIsNonInterleaved: @NO
        };
        AVAssetReaderTrackOutput* aOut = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack: aTrack outputSettings: pcmReadSettings];
        [audioReader addOutput: aOut];

        const AVFileType outType = fileTypeForExtension (ext);
        [[NSFileManager defaultManager] removeItemAtURL: fileURL (tempTarget) error: nil];

        AVAssetWriter* writer = [AVAssetWriter assetWriterWithURL: fileURL (tempTarget) fileType: outType error: &err];
        if (writer == nil || err != nil)
            return nsErrorMessage (err, "Could not create video writer.");
        writer.shouldOptimizeForNetworkUse = YES;

        CMFormatDescriptionRef vHint = vTrack.formatDescriptions.count > 0
                                           ? (__bridge CMFormatDescriptionRef) vTrack.formatDescriptions.firstObject
                                           : nullptr;
        AVAssetWriterInput* vIn = [AVAssetWriterInput assetWriterInputWithMediaType: AVMediaTypeVideo
                                                                     outputSettings: nil
                                                                   sourceFormatHint: vHint];
        vIn.transform = vTrack.preferredTransform;
        vIn.expectsMediaDataInRealTime = NO;

        NSDictionary* audioWriteSettings = nil;
        if (ext == "mov")
        {
            audioWriteSettings = @{
                AVFormatIDKey: @(kAudioFormatLinearPCM),
                AVSampleRateKey: @(sampleRate),
                AVNumberOfChannelsKey: @(channels),
                AVLinearPCMBitDepthKey: @24,
                AVLinearPCMIsFloatKey: @NO,
                AVLinearPCMIsBigEndianKey: @NO,
                AVLinearPCMIsNonInterleaved: @NO
            };
        }
        else
        {
            const int outChannels = std::clamp (channels, 1, 2);
            const int reqBitRate = (audioSpec.kbps > 0 ? audioSpec.kbps : 320) * 1000;
            // Apple's AAC encoder rejects bitrates above 160 kbps per channel (e.g. 320 kbps on mono).
            const int bitRate = std::min (reqBitRate, outChannels * 160000);
            AudioChannelLayout acl {};
            acl.mChannelLayoutTag = (outChannels == 1) ? kAudioChannelLayoutTag_Mono : kAudioChannelLayoutTag_Stereo;
            NSData* aclData = [NSData dataWithBytes: &acl length: sizeof (acl)];
            audioWriteSettings = @{
                AVFormatIDKey: @(kAudioFormatMPEG4AAC),
                AVSampleRateKey: @(sampleRate),
                AVNumberOfChannelsKey: @(outChannels),
                AVChannelLayoutKey: aclData,
                AVEncoderBitRateKey: @(bitRate)
            };
        }

        AVAssetWriterInput* aIn = [AVAssetWriterInput assetWriterInputWithMediaType: AVMediaTypeAudio
                                                                     outputSettings: audioWriteSettings];
        aIn.expectsMediaDataInRealTime = NO;

        if (! [writer canAddInput: vIn] || ! [writer canAddInput: aIn])
            return "Could not configure video/audio streams for " + video.getFileName() + ".";

        [writer addInput: vIn];
        [writer addInput: aIn];

        if (! [videoReader startReading])
            return nsErrorMessage (videoReader.error, "Failed to start reading video.");
        if (! [audioReader startReading])
            return nsErrorMessage (audioReader.error, "Failed to start reading audio.");
        if (! [writer startWriting])
            return nsErrorMessage (writer.error, "Failed to start writing video.");

        [writer startSessionAtSourceTime: kCMTimeZero];

        bool videoDone = false;
        bool audioDone = false;
        bool cancelled = false;

        while (! (videoDone && audioDone))
        {
            if (keepGoing != nullptr && ! keepGoing())
            {
                cancelled = true;
                break;
            }

            bool progressed = false;

            if (! videoDone && vIn.isReadyForMoreMediaData)
            {
                CMSampleBufferRef sb = [vOut copyNextSampleBuffer];
                if (sb != nullptr)
                {
                    if (! [vIn appendSampleBuffer: sb])
                    {
                        CFRelease (sb);
                        [videoReader cancelReading];
                        [audioReader cancelReading];
                        [writer cancelWriting];
                        return nsErrorMessage (writer.error, "Failed appending video frame.");
                    }
                    CFRelease (sb);
                    progressed = true;
                }
                else
                {
                    [vIn markAsFinished];
                    videoDone = true;
                    progressed = true;
                }
            }

            if (! audioDone && aIn.isReadyForMoreMediaData)
            {
                CMSampleBufferRef sb = [aOut copyNextSampleBuffer];
                if (sb != nullptr)
                {
                    if (! [aIn appendSampleBuffer: sb])
                    {
                        CFRelease (sb);
                        [videoReader cancelReading];
                        [audioReader cancelReading];
                        [writer cancelWriting];
                        return nsErrorMessage (writer.error, "Failed appending audio buffer.");
                    }
                    CFRelease (sb);
                    progressed = true;
                }
                else
                {
                    [aIn markAsFinished];
                    audioDone = true;
                    progressed = true;
                }
            }

            if (! progressed)
                torq::Thread::sleep (2);
        }

        if (cancelled)
        {
            [videoReader cancelReading];
            [audioReader cancelReading];
            [writer cancelWriting];
            return "Stopped.";
        }

        dispatch_semaphore_t sem = dispatch_semaphore_create (0);
        [writer finishWritingWithCompletionHandler: ^{ dispatch_semaphore_signal (sem); }];
        dispatch_semaphore_wait (sem, DISPATCH_TIME_FOREVER);

        if (writer.status != AVAssetWriterStatusCompleted)
            return nsErrorMessage (writer.error, "Video export did not complete.");

        return {};
    }

    /** Recut video composition using PictureMap pieces via AVMutableComposition + AVAssetExportSession. */
    torq::String replaceAudioRecut (const torq::File& video, const torq::File& wav, const torq::File& tempTarget,
                                    const PictureMap& map, double soundSeconds, const std::function<bool()>& keepGoing)
    {
        AVURLAsset* videoAsset = [AVURLAsset URLAssetWithURL: fileURL (video) options: nil];
        AVURLAsset* audioAsset = [AVURLAsset URLAssetWithURL: fileURL (wav) options: nil];

       #pragma clang diagnostic push
       #pragma clang diagnostic ignored "-Wdeprecated-declarations"
        NSArray<AVAssetTrack*>* vTracks = [videoAsset tracksWithMediaType: AVMediaTypeVideo];
        NSArray<AVAssetTrack*>* aTracks = [audioAsset tracksWithMediaType: AVMediaTypeAudio];
       #pragma clang diagnostic pop

        if (vTracks.count == 0)
            return "No video track found in " + video.getFileName() + ".";
        if (aTracks.count == 0)
            return "No audio track found in the rendered WAV.";

        AVAssetTrack* vTrack = vTracks.firstObject;
        AVAssetTrack* aTrack = aTracks.firstObject;
        const double srcDuration = CMTimeGetSeconds (videoAsset.duration);
        if (! std::isfinite (srcDuration) || srcDuration <= 0.0)
            return "The picture of " + video.getFileName() + " could not be read.";

        AVMutableComposition* comp = [AVMutableComposition composition];
        AVMutableCompositionTrack* compVideo = [comp addMutableTrackWithMediaType: AVMediaTypeVideo
                                                                 preferredTrackID: kCMPersistentTrackID_Invalid];
        compVideo.preferredTransform = vTrack.preferredTransform;

        AVMutableCompositionTrack* compAudio = [comp addMutableTrackWithMediaType: AVMediaTypeAudio
                                                                 preferredTrackID: kCMPersistentTrackID_Invalid];

        auto pieces = map.getPieces();
        if (pieces.empty())
            pieces.push_back ({ 0.0, soundSeconds, 0.0 });

        constexpr int32_t kScale = 60000;
        NSError* err = nil;
        for (size_t i = 0; i < pieces.size(); ++i)
        {
            const auto& p = pieces[i];
            const double end = std::min (soundSeconds, i + 1 < pieces.size() ? pieces[i + 1].start : soundSeconds);
            const double dur = end - p.start;
            if (dur <= 1.0e-4)
                continue;

            const CMTime destAt = CMTimeMakeWithSeconds (p.start, kScale);
            if (p.picture < 0.0 || p.picture >= srcDuration)
            {
                [compVideo insertEmptyTimeRange: CMTimeRangeMake (destAt, CMTimeMakeWithSeconds (dur, kScale))];
                continue;
            }

            const double shown = std::min (dur, srcDuration - p.picture);
            if (shown > 1.0e-4)
            {
                const CMTimeRange srcRange = CMTimeRangeMake (CMTimeMakeWithSeconds (p.picture, kScale),
                                                              CMTimeMakeWithSeconds (shown, kScale));
                [compVideo insertTimeRange: srcRange ofTrack: vTrack atTime: destAt error: &err];
            }
            if (dur - shown > 1.0e-4)
            {
                const CMTime gapAt = CMTimeMakeWithSeconds (p.start + shown, kScale);
                [compVideo insertEmptyTimeRange: CMTimeRangeMake (gapAt, CMTimeMakeWithSeconds (dur - shown, kScale))];
            }
        }

        const CMTimeRange audioRange = CMTimeRangeMake (kCMTimeZero, audioAsset.duration);
        [compAudio insertTimeRange: audioRange ofTrack: aTrack atTime: kCMTimeZero error: &err];

        const auto ext = video.getFileExtension().substring (1).toLowerCase();
        [[NSFileManager defaultManager] removeItemAtURL: fileURL (tempTarget) error: nil];

        AVAssetExportSession* exporter = [AVAssetExportSession exportSessionWithAsset: comp
                                                                           presetName: AVAssetExportPresetHighestQuality];
        if (exporter == nil)
            return "Could not create AVAssetExportSession for recut export.";

        exporter.outputURL = fileURL (tempTarget);
        exporter.outputFileType = fileTypeForExtension (ext);
        exporter.shouldOptimizeForNetworkUse = YES;

        dispatch_semaphore_t sem = dispatch_semaphore_create (0);
        [exporter exportAsynchronouslyWithCompletionHandler: ^{ dispatch_semaphore_signal (sem); }];

        while (dispatch_semaphore_wait (sem, dispatch_time (DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC)) != 0)
        {
            if (keepGoing != nullptr && ! keepGoing())
            {
                [exporter cancelExport];
                dispatch_semaphore_wait (sem, DISPATCH_TIME_FOREVER);
                return "Stopped.";
            }
        }

        if (exporter.status != AVAssetExportSessionStatusCompleted)
            return nsErrorMessage (exporter.error, "Recut video export failed.");

        return {};
    }
}

torq::File find()
{
    // On iPadOS, native AVFoundation/AudioToolbox handles video probing, audio extraction,
    // ALAC export, scene detection, and audio-into-video muxing without an external ffmpeg binary.
    return torq::File ("/avfoundation-native");
}

const torq::StringArray& importExtensions()
{
    static const torq::StringArray extensions { "aac", "mp4", "m4v", "m4b", "mov" };
    return extensions;
}

torq::String decode (const torq::File&, const torq::File& source, const torq::File& wav, const std::function<bool()>& keepGoing)
{
    @autoreleasepool
    {
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL: fileURL (source) options: nil];
       #pragma clang diagnostic push
       #pragma clang diagnostic ignored "-Wdeprecated-declarations"
        NSArray<AVAssetTrack*>* audioTracks = [asset tracksWithMediaType: AVMediaTypeAudio];
       #pragma clang diagnostic pop
        if (audioTracks.count == 0)
            return "No audio stream found in " + source.getFileName() + ".";

        AVAssetTrack* track = audioTracks.firstObject;
        double sampleRate = 48000.0;
        int channels = 2;
        if (track.formatDescriptions.count > 0)
        {
            CMAudioFormatDescriptionRef afd = (__bridge CMAudioFormatDescriptionRef) track.formatDescriptions.firstObject;
            if (const AudioStreamBasicDescription* asbd = CMAudioFormatDescriptionGetStreamBasicDescription (afd))
            {
                if (asbd->mSampleRate > 0) sampleRate = asbd->mSampleRate;
                if (asbd->mChannelsPerFrame > 0) channels = (int) asbd->mChannelsPerFrame;
            }
        }

        NSError* err = nil;
        AVAssetReader* reader = [AVAssetReader assetReaderWithAsset: asset error: &err];
        if (reader == nil || err != nil)
            return nsErrorMessage (err, "Could not open media file for audio decode.");

        NSDictionary* settings = @{
            AVFormatIDKey: @(kAudioFormatLinearPCM),
            AVSampleRateKey: @(sampleRate),
            AVNumberOfChannelsKey: @(channels),
            AVLinearPCMBitDepthKey: @32,
            AVLinearPCMIsFloatKey: @YES,
            AVLinearPCMIsBigEndianKey: @NO,
            AVLinearPCMIsNonInterleaved: @NO
        };
        AVAssetReaderTrackOutput* out = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack: track outputSettings: settings];
        if (! [reader canAddOutput: out])
            return "Unsupported audio format in " + source.getFileName() + ".";
        [reader addOutput: out];
        if (! [reader startReading])
            return nsErrorMessage (reader.error, "Failed to start audio decoding.");

        wav.deleteFile();
        torq::WavAudioFormat wavFormat;
        auto stream = wav.createOutputStream();
        if (stream == nullptr)
            return "Could not open temporary WAV for writing.";

        std::unique_ptr<torq::AudioFormatWriter> writer (
            wavFormat.createWriterFor (stream.release(), sampleRate, (unsigned int) channels, 32, {}, 0));
        if (writer == nullptr)
            return "Could not create WAV writer.";

        torq::AudioBuffer<float> deinterleaved;
        while (reader.status == AVAssetReaderStatusReading)
        {
            if (keepGoing != nullptr && ! keepGoing())
            {
                [reader cancelReading];
                return "Stopped.";
            }

            CMSampleBufferRef sb = [out copyNextSampleBuffer];
            if (sb == nullptr)
                break;

            CMBlockBufferRef bb = CMSampleBufferGetDataBuffer (sb);
            if (bb != nullptr)
            {
                const size_t totalBytes = CMBlockBufferGetDataLength (bb);
                const int numFrames = (int) (totalBytes / (sizeof (float) * (size_t) channels));
                if (numFrames > 0)
                {
                    std::vector<float> interleaved ((size_t) numFrames * (size_t) channels);
                    if (CMBlockBufferCopyDataBytes (bb, 0, totalBytes, interleaved.data()) == kCMBlockBufferNoErr)
                    {
                        deinterleaved.setSize (channels, numFrames, false, false, true);
                        for (int ch = 0; ch < channels; ++ch)
                        {
                            float* dst = deinterleaved.getWritePointer (ch);
                            for (int i = 0; i < numFrames; ++i)
                                dst[i] = interleaved[(size_t) i * (size_t) channels + (size_t) ch];
                        }
                        if (! writer->writeFromAudioSampleBuffer (deinterleaved, 0, numFrames))
                        {
                            CFRelease (sb);
                            [reader cancelReading];
                            return "Failed writing decoded audio samples.";
                        }
                    }
                }
            }
            CFRelease (sb);
        }

        if (reader.status == AVAssetReaderStatusFailed)
            return nsErrorMessage (reader.error, "Audio decoding failed.");

        writer.reset();
        return {};
    }
}

const std::vector<Target>& targets()
{
    static const std::vector<Target> list {
        { "Apple Lossless", "m4a", "alac", false, {}, 0 },
    };
    return list;
}

torq::String encode (const torq::File&, const torq::File& wav, const torq::File& target, const Target& t, int,
                     const std::function<bool()>& keepGoing, const FileInfo&)
{
    if (t.codec != "alac")
        return "iPadOS supports native WAV, AIFF, FLAC, Ogg Vorbis, AAC (.m4a), and Apple Lossless (.m4a) export.";

    @autoreleasepool
    {
        torq::TemporaryFile temp (target);
        CFURLRef srcUrl = (__bridge CFURLRef) fileURL (wav);
        CFURLRef dstUrl = (__bridge CFURLRef) fileURL (temp.getFile());

        ExtAudioFileRef srcFile = nullptr;
        if (ExtAudioFileOpenURL (srcUrl, &srcFile) != noErr || srcFile == nullptr)
            return "Could not open temporary WAV for ALAC encoding.";

        AudioStreamBasicDescription srcFmt {};
        UInt32 propSize = sizeof (srcFmt);
        if (ExtAudioFileGetProperty (srcFile, kExtAudioFileProperty_FileDataFormat, &propSize, &srcFmt) != noErr)
        {
            ExtAudioFileDispose (srcFile);
            return "Could not read WAV audio format.";
        }

        const UInt32 channels = std::max<UInt32> (1, srcFmt.mChannelsPerFrame);
        const Float64 sampleRate = srcFmt.mSampleRate > 0 ? srcFmt.mSampleRate : 48000.0;

        AudioStreamBasicDescription clientFmt {};
        clientFmt.mSampleRate = sampleRate;
        clientFmt.mFormatID = kAudioFormatLinearPCM;
        clientFmt.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
        clientFmt.mBitsPerChannel = 24;
        clientFmt.mChannelsPerFrame = channels;
        clientFmt.mFramesPerPacket = 1;
        clientFmt.mBytesPerFrame = channels * 3;
        clientFmt.mBytesPerPacket = clientFmt.mBytesPerFrame;

        AudioStreamBasicDescription alacFmt {};
        alacFmt.mSampleRate = sampleRate;
        alacFmt.mFormatID = kAudioFormatAppleLossless;
        alacFmt.mFormatFlags = kAppleLosslessFormatFlag_24BitSourceData;
        alacFmt.mChannelsPerFrame = channels;
        alacFmt.mFramesPerPacket = 4096;

        ExtAudioFileRef dstFile = nullptr;
        const OSStatus createErr = ExtAudioFileCreateWithURL (dstUrl, kAudioFileM4AType, &alacFmt, nullptr, kAudioFileFlags_EraseFile, &dstFile);
        if (createErr != noErr || dstFile == nullptr)
        {
            ExtAudioFileDispose (srcFile);
            return "Could not create Apple Lossless encoder (error " + torq::String ((int) createErr) + ").";
        }

        ExtAudioFileSetProperty (srcFile, kExtAudioFileProperty_ClientDataFormat, sizeof (clientFmt), &clientFmt);
        ExtAudioFileSetProperty (dstFile, kExtAudioFileProperty_ClientDataFormat, sizeof (clientFmt), &clientFmt);

        constexpr UInt32 kBlock = 16384;
        std::vector<uint8_t> buf ((size_t) kBlock * clientFmt.mBytesPerFrame);
        torq::String error;

        for (;;)
        {
            if (keepGoing != nullptr && ! keepGoing())
            {
                error = "Stopped.";
                break;
            }

            AudioBufferList abl {};
            abl.mNumberBuffers = 1;
            abl.mBuffers[0].mNumberChannels = channels;
            abl.mBuffers[0].mDataByteSize = (UInt32) buf.size();
            abl.mBuffers[0].mData = buf.data();

            UInt32 frames = kBlock;
            if (ExtAudioFileRead (srcFile, &frames, &abl) != noErr)
            {
                error = "Error reading WAV during ALAC export.";
                break;
            }
            if (frames == 0)
                break;

            if (ExtAudioFileWrite (dstFile, frames, &abl) != noErr)
            {
                error = "Error writing Apple Lossless output.";
                break;
            }
        }

        ExtAudioFileDispose (dstFile);
        ExtAudioFileDispose (srcFile);

        if (error.isNotEmpty())
            return error;

        if (! temp.overwriteTargetFileWithTemporary())
            return "Could not replace " + target.getFullPathName();

        return {};
    }
}

torq::String makePreview (const torq::File&, const torq::File&, const torq::File&, const std::function<bool()>&)
{
    return "Preview transcoding is not needed for MP4, M4V, and MOV on iPadOS (MKV and WebM require conversion first).";
}

Picture probePicture (const torq::File&, const torq::File& video)
{
    Picture p;
    if (! video.existsAsFile())
        return p;

    @autoreleasepool
    {
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL: fileURL (video) options: nil];
       #pragma clang diagnostic push
       #pragma clang diagnostic ignored "-Wdeprecated-declarations"
        NSArray<AVAssetTrack*>* vTracks = [asset tracksWithMediaType: AVMediaTypeVideo];
       #pragma clang diagnostic pop

        const double dur = CMTimeGetSeconds (asset.duration);
        if (std::isfinite (dur) && dur > 0.0)
            p.duration = dur;

        if (vTracks.count > 0)
        {
            AVAssetTrack* vt = vTracks.firstObject;
            const CGSize transformed = CGSizeApplyAffineTransform (vt.naturalSize, vt.preferredTransform);
            p.width = (int) std::llround (std::fabs (transformed.width));
            p.height = (int) std::llround (std::fabs (transformed.height));
            const float fps = vt.nominalFrameRate;
            if (std::isfinite (fps) && fps > 0.0f)
                p.frameRate = (double) fps;
        }

        p.timecode = readAssetTimecode (asset);
    }

    return p;
}

torq::String findSceneChanges (const torq::File&, const torq::File& video, double threshold, std::vector<double>& times,
                               const std::function<bool()>& keepGoing)
{
    times.clear();
    if (! video.existsAsFile())
        return "Video file not found.";

    @autoreleasepool
    {
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL: fileURL (video) options: nil];
       #pragma clang diagnostic push
       #pragma clang diagnostic ignored "-Wdeprecated-declarations"
        NSArray<AVAssetTrack*>* vTracks = [asset tracksWithMediaType: AVMediaTypeVideo];
       #pragma clang diagnostic pop
        if (vTracks.count == 0)
            return "No video track found in " + video.getFileName() + ".";

        NSError* err = nil;
        AVAssetReader* reader = [AVAssetReader assetReaderWithAsset: asset error: &err];
        if (reader == nil || err != nil)
            return nsErrorMessage (err, "Could not open video for scene detection.");

        // Decode luma plane directly via hardware VideoToolbox (fast, low memory).
        NSDictionary* settings = @{
            (id) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange)
        };
        AVAssetReaderTrackOutput* out = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack: vTracks.firstObject
                                                                                   outputSettings: settings];
        out.alwaysCopiesSampleData = NO;
        if (! [reader canAddOutput: out])
            return "Could not decode video frames for scene detection.";
        [reader addOutput: out];
        if (! [reader startReading])
            return nsErrorMessage (reader.error, "Failed to start video scene analysis.");

        const double clampedThresh = torq::jlimit (0.01, 0.99, threshold);
        constexpr int kSampleGridW = 64;
        constexpr int kSampleGridH = 36;
        const size_t gridCount = (size_t) (kSampleGridW * kSampleGridH);
        std::vector<uint8_t> prevY, prevUV;
        std::vector<uint8_t> currY (gridCount, 0);
        std::vector<uint8_t> currUV (gridCount * 2, 128);

        while (reader.status == AVAssetReaderStatusReading)
        {
            if (keepGoing != nullptr && ! keepGoing())
            {
                [reader cancelReading];
                return "Stopped.";
            }

            CMSampleBufferRef sb = [out copyNextSampleBuffer];
            if (sb == nullptr)
                break;

            const CMTime pts = CMSampleBufferGetPresentationTimeStamp (sb);
            CVImageBufferRef img = CMSampleBufferGetImageBuffer (sb);
            if (img != nullptr && CMTIME_IS_NUMERIC (pts))
            {
                CVPixelBufferLockBaseAddress (img, kCVPixelBufferLock_ReadOnly);
                const size_t w = CVPixelBufferGetWidthOfPlane (img, 0);
                const size_t h = CVPixelBufferGetHeightOfPlane (img, 0);
                const size_t bpr = CVPixelBufferGetBytesPerRowOfPlane (img, 0);
                const uint8_t* baseY = static_cast<const uint8_t*> (CVPixelBufferGetBaseAddressOfPlane (img, 0));

                const size_t cw = CVPixelBufferGetWidthOfPlane (img, 1);
                const size_t ch = CVPixelBufferGetHeightOfPlane (img, 1);
                const size_t cbpr = CVPixelBufferGetBytesPerRowOfPlane (img, 1);
                const uint8_t* baseUV = static_cast<const uint8_t*> (CVPixelBufferGetBaseAddressOfPlane (img, 1));

                if (baseY != nullptr && w > 0 && h > 0)
                {
                    size_t idx = 0;
                    for (int gy = 0; gy < kSampleGridH; ++gy)
                    {
                        const size_t sy = ((size_t) gy * h) / (size_t) kSampleGridH;
                        const uint8_t* rowY = baseY + sy * bpr;
                        const size_t cy = (baseUV != nullptr && ch > 0) ? (((size_t) gy * ch) / (size_t) kSampleGridH) : 0;
                        const uint8_t* rowUV = (baseUV != nullptr && ch > 0) ? (baseUV + cy * cbpr) : nullptr;
                        for (int gx = 0; gx < kSampleGridW; ++gx)
                        {
                            const size_t sx = ((size_t) gx * w) / (size_t) kSampleGridW;
                            currY[idx] = rowY[sx];
                            if (rowUV != nullptr && cw > 0)
                            {
                                const size_t cx = ((size_t) gx * cw) / (size_t) kSampleGridW;
                                currUV[idx * 2]     = rowUV[cx * 2];
                                currUV[idx * 2 + 1] = rowUV[cx * 2 + 1];
                            }
                            ++idx;
                        }
                    }

                    if (! prevY.empty())
                    {
                        uint64_t sumY = 0;
                        uint64_t sumUV = 0;
                        for (size_t i = 0; i < gridCount; ++i)
                        {
                            sumY += (uint64_t) std::abs ((int) currY[i] - (int) prevY[i]);
                            sumUV += (uint64_t) std::abs ((int) currUV[i * 2] - (int) prevUV[i * 2])
                                   + (uint64_t) std::abs ((int) currUV[i * 2 + 1] - (int) prevUV[i * 2 + 1]);
                        }

                        // Combine luma and chroma MAD (color-change cuts can keep similar average luma).
                        const double madY = (double) sumY / ((double) gridCount * 219.0);
                        const double madUV = (double) sumUV / ((double) gridCount * 2.0 * 112.0);
                        const double score = std::min (1.0, std::max (madY, madY * 0.55 + madUV * 0.85));
                        if (score >= clampedThresh)
                        {
                            const double sec = CMTimeGetSeconds (pts);
                            if (std::isfinite (sec) && sec > 0.0)
                                times.push_back (sec);
                        }
                    }
                    prevY = currY;
                    prevUV = currUV;
                }
                CVPixelBufferUnlockBaseAddress (img, kCVPixelBufferLock_ReadOnly);
            }
            CFRelease (sb);
        }

        if (reader.status == AVAssetReaderStatusFailed)
            return nsErrorMessage (reader.error, "Scene detection failed.");

        std::sort (times.begin(), times.end());
        return {};
    }
}

torq::String replaceAudio (const torq::File&, const torq::File& video, const torq::File& wav, const torq::File& target,
                           const std::function<bool()>& keepGoing, const PictureMap& map, double soundSeconds)
{
    if (target == video)
        return "The new video needs a name of its own: the original is read while it is written.";

    const auto ext = video.getFileExtension().substring (1).toLowerCase();
    if (ext != "mp4" && ext != "m4v" && ext != "mov")
        return "On iPadOS, audio replacement supports MP4, M4V, and MOV containers via AVFoundation.";

    @autoreleasepool
    {
        torq::TemporaryFile temp (target);
        const auto audioSpec = audioForVideo (video);
        const torq::String err = map.isIdentity()
                                     ? replaceAudioPassthrough (video, wav, temp.getFile(), audioSpec, keepGoing)
                                     : replaceAudioRecut (video, wav, temp.getFile(), map, soundSeconds, keepGoing);
        if (err.isNotEmpty())
            return err;

        if (! temp.overwriteTargetFileWithTemporary())
            return "Could not write " + target.getFullPathName();

        return {};
    }
}

}   // namespace Ffmpeg

#endif   // TORQ_IOS
