#include "SoundLibraryPreview.h"
#include "AudioFileIO.h"
#include "Surround.h"
#include "Theme.h"

using Player = SoundLibraryPreview::Player;

Player::Player()
{
    AudioFileIO::registerFormats (formats);
    readAhead.startThread (torq::Thread::Priority::normal);
}

Player::~Player()
{
    unload();
    readAhead.stopThread (2000);
}

bool Player::load (const torq::File& f)
{
    std::unique_ptr<torq::AudioFormatReader> opened (formats.createReaderFor (f));

    if (opened == nullptr)
    {
        unload();
        return false;
    }

    const auto rate = opened->sampleRate;
    const auto channels = (int) opened->numChannels;
    const auto frames = opened->lengthInSamples;
    auto buffered = std::make_unique<torq::BufferingAudioReader> (opened.release(), readAhead, (int) torq::jmax (8192.0, 2.0 * rate));
    buffered->setReadTimeout (readTimeout);

    const torq::ScopedLock sl (lock);
    playing = false;
    reader = std::move (buffered);
    file = f;
    fileChannels = channels;
    fileRate = rate;
    length = frames;
    range = {};
    position = 0;
    flush = true;
    scratch.setSize (torq::jmax (2, channels), torq::jmax (scratch.getNumSamples(), 4096), false, false, true);

    if (deviceRate > 0.0)
        resampler.setResamplingRatio (rate / deviceRate);

    return true;
}

void Player::unload()
{
    const torq::ScopedLock sl (lock);
    playing = false;
    reader.reset();
    file = torq::File();
    fileRate = 0.0;
    flush = true;
    length = 0;
    position = 0;
    range = {};
}

torq::File Player::getFile() const
{
    const torq::ScopedLock sl (lock);
    return file;
}

void Player::setRange (torq::Range<torq::int64> r)
{
    const torq::ScopedLock sl (lock);
    range = r.getIntersectionWith ({ 0, length.load() });
}

torq::Range<torq::int64> Player::getRange() const
{
    const torq::ScopedLock sl (lock);
    return range;
}

void Player::setPosition (torq::int64 frame)
{
    position = torq::jlimit ((torq::int64) 0, length.load(), frame);
}

void Player::play()
{
    const auto r = getRange();
    const auto part = r.isEmpty() ? torq::Range<torq::int64> (0, length.load()) : r;
    const auto at = position.load();

    if (at < part.getStart() || at >= part.getEnd())
        position = part.getStart();

    playing = length.load() > 0;
}

void Player::playFrom (torq::int64 frame)
{
    setPosition (frame);
    playing = length.load() > 0 && frame < length.load();
}

void Player::setGainDb (float db) noexcept
{
    gainDb = db;
    gain = torq::Decibels::decibelsToGain (db, -100.0f);
}

void Player::setReadTimeout (int milliseconds)
{
    const torq::ScopedLock sl (lock);
    readTimeout = milliseconds;

    if (auto* b = dynamic_cast<torq::BufferingAudioReader*> (reader.get()))
        b->setReadTimeout (milliseconds);
}

void Player::prepareToPlay (int samplesPerBlockExpected, double sampleRate)
{
    deviceRate = sampleRate;
    {
        const torq::ScopedLock sl (lock);
        scratch.setSize (torq::jmax (2, fileChannels), torq::jmax (4096, samplesPerBlockExpected * 4), false, false, true);
    }

    if (fileRate > 0.0)
        resampler.setResamplingRatio (fileRate / sampleRate);

    resampler.prepareToPlay (samplesPerBlockExpected, sampleRate);
}

void Player::releaseResources()
{
    resampler.releaseResources();
}

void Player::getNextAudioBlock (const torq::AudioSourceChannelInfo& info)
{
    // At the device's rate the sound's own samples, untouched; otherwise through the resampler.
    if (flush.exchange (false))
        resampler.flushBuffers();

    if (fileRate <= 0.0 || torq::approximatelyEqual (fileRate.load(), deviceRate.load()))
        source.getNextAudioBlock (info);
    else
        resampler.getNextAudioBlock (info);
}

void Player::Source::getNextAudioBlock (const torq::AudioSourceChannelInfo& info)
{
    auto& p = player;
    info.clearActiveBufferRegion();
    const torq::ScopedTryLock sl (p.lock);

    if (! sl.isLocked() || p.reader == nullptr || ! p.playing)
        return;

    const auto part = p.range.isEmpty() ? torq::Range<torq::int64> (0, p.length.load()) : p.range;
    const auto g = p.gain.load();
    auto& out = *info.buffer;
    int done = 0;

    while (done < info.numSamples && p.playing)
    {
        auto at = p.position.load();

        // Before the part, from its start; past its end, from its start again when looping.
        if (at >= part.getEnd() && ! p.looping)
        {
            p.playing = false;
            p.position = part.getEnd();
            break;
        }

        if (at < part.getStart() || at >= part.getEnd())
            at = part.getStart();

        const auto n = (int) torq::jmin ((torq::int64) (info.numSamples - done), part.getEnd() - at, (torq::int64) p.scratch.getNumSamples());
        p.reader->read (p.scratch.getArrayOfWritePointers(), p.fileChannels, at, n);
        const auto dest = info.startSample + done;

        // Into two channels: mono to both, 5.1 and 7.1 folded down, otherwise the first two.
        if (p.fileChannels == 1)
        {
            for (int ch = 0; ch < torq::jmin (2, out.getNumChannels()); ++ch)
                out.copyFrom (ch, dest, p.scratch.getReadPointer (0), n, g);
        }
        else if ((p.fileChannels == 6 || p.fileChannels == 8) && out.getNumChannels() >= 2)
        {
            Surround::foldDown (p.scratch.getArrayOfReadPointers(), p.fileChannels, out.getWritePointer (0, dest), out.getWritePointer (1, dest), n);
            out.applyGain (dest, n, g);
        }
        else
        {
            for (int ch = 0; ch < torq::jmin (2, out.getNumChannels(), p.fileChannels); ++ch)
                out.copyFrom (ch, dest, p.scratch.getReadPointer (ch), n, g);
        }

        p.position = at + n;
        done += n;
    }
}

torq::File SoundLibraryPreview::writePart (const torq::File& sound, torq::Range<torq::int64> part, const torq::File& folder)
{
    torq::AudioFormatManager fm;
    AudioFileIO::registerFormats (fm);
    std::unique_ptr<torq::AudioFormatReader> reader (fm.createReaderFor (sound));

    if (reader == nullptr)
        return {};

    part = part.getIntersectionWith ({ 0, reader->lengthInSamples });

    if (part.isEmpty() || ! folder.createDirectory())
        return {};

    const auto seconds = [&reader] (torq::int64 frame) { return torq::String ((double) frame / reader->sampleRate, 3); };
    const auto target = folder.getChildFile (torq::File::createLegalFileName (sound.getFileNameWithoutExtension() + " " + seconds (part.getStart())
                                                                              + "-" + seconds (part.getEnd()) + " s") + ".wav");

    // The same part again: the file already written, when it still holds it.
    if (target.existsAsFile())
        if (std::unique_ptr<torq::AudioFormatReader> there (fm.createReaderFor (target));
            there != nullptr && there->lengthInSamples == part.getLength() && there->numChannels == reader->numChannels)
            return target;

    const auto temp = target.getSiblingFile (target.getFileNameWithoutExtension() + ".partial");
    {
        torq::WavAudioFormat wav;
        std::unique_ptr<torq::OutputStream> out (temp.createOutputStream());

        if (out == nullptr)
            return {};

        const auto bits = reader->usesFloatingPointData ? 32 : (int) reader->bitsPerSample;
        auto writer = wav.createWriterFor (out, torq::AudioFormatWriterOptions().withSampleRate (reader->sampleRate)
                                                    .withNumChannels ((int) reader->numChannels).withBitsPerSample (bits)
                                                    .withSampleFormat (reader->usesFloatingPointData ? torq::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                                                                   : torq::AudioFormatWriterOptions::SampleFormat::integral));

        if (writer == nullptr || ! writer->writeFromAudioReader (*reader, part.getStart(), part.getLength()))
        {
            writer.reset();
            temp.deleteFile();
            return {};
        }
    }

    return temp.moveFileTo (target) ? target : torq::File();
}

SoundLibraryPreview::SoundLibraryPreview (const torq::File& parts) : partsFolder (parts)
{
    AudioFileIO::registerFormats (formats);
    thumbnail.addChangeListener (this);

    playButton.onClick = [this] { togglePlay(); };
    loopButton.onClick = [this] { player.setLooping (loopButton.getToggleState()); };
    addAndMakeVisible (playButton);
    addAndMakeVisible (loopButton);
    autoButton.setToggleState (true, torq::dontSendNotification);
    addAndMakeVisible (autoButton);

    volume.setRange (-40.0, 6.0, 0.5);
    volume.setValue (0.0, torq::dontSendNotification);
    volume.setTextValueSuffix (" dB");
    volume.setTextBoxStyle (torq::Slider::TextBoxRight, false, 64, 20);
    volume.onValueChange = [this] { player.setGainDb ((float) volume.getValue()); };
    volume.setTooltip ("Preview volume");
    addAndMakeVisible (volume);

    Theme::follow (time, torq::Label::textColourId, Theme::dimText);
    time.setJustificationType (torq::Justification::centredRight);
    addAndMakeVisible (time);
    updateButtons();
}

SoundLibraryPreview::~SoundLibraryPreview()
{
    thumbnail.removeChangeListener (this);
    player.unload();
}

void SoundLibraryPreview::show (const torq::File& f)
{
    selection = {};

    if (f == torq::File() || ! player.load (f))
    {
        player.unload();
        thumbnail.clear();
    }
    else
    {
        thumbnail.setSource (new torq::FileInputSource (f));

        if (autoButton.getToggleState())
            player.play();
    }

    updateButtons();
    repaint();
}

void SoundLibraryPreview::togglePlay()
{
    if (player.isPlaying())
        player.stop();
    else
        player.play();

    updateButtons();
}

void SoundLibraryPreview::setPlayOnSelect (bool on)
{
    autoButton.setToggleState (on, torq::dontSendNotification);
}

void SoundLibraryPreview::setSelection (torq::Range<torq::int64> r)
{
    selection = r.getIntersectionWith ({ 0, player.getLength() });
    player.setRange (selection);
    repaint();
}

torq::int64 SoundLibraryPreview::frameAt (float x) const
{
    if (wave.getWidth() <= 0)
        return 0;

    const auto proportion = torq::jlimit (0.0, 1.0, (double) (x - (float) wave.getX()) / (double) wave.getWidth());
    return (torq::int64) std::llround (proportion * (double) player.getLength());
}

float SoundLibraryPreview::xOf (torq::int64 frame) const
{
    const auto total = torq::jmax ((torq::int64) 1, player.getLength());
    return (float) wave.getX() + (float) wave.getWidth() * (float) ((double) frame / (double) total);
}

void SoundLibraryPreview::mouseDown (const torq::MouseEvent& e)
{
    gesture = Gesture::none;
    moved = false;

    if (! wave.contains (e.getPosition()) || player.getLength() == 0)
        return;

    const auto frame = frameAt (e.position.x);

    if (e.position.y < (float) (wave.getY() + scrubStripHeight))
    {
        gesture = Gesture::scrub;

        if (! selection.isEmpty() && ! selection.contains (frame))
            setSelection ({});

        player.playFrom (frame);
    }
    else if (! selection.isEmpty() && selection.contains (frame))
    {
        gesture = Gesture::dragPart;
    }
    else
    {
        gesture = Gesture::select;
        anchor = frame;
    }

    updateButtons();
}

void SoundLibraryPreview::mouseDrag (const torq::MouseEvent& e)
{
    const auto frame = frameAt (e.position.x);

    switch (gesture)
    {
        case Gesture::scrub:
            player.setPosition (frame);

            if (! player.isPlaying())
                player.playFrom (frame);

            break;

        case Gesture::select:
            if (moved || e.getDistanceFromDragStart() > 3)
            {
                moved = true;
                setSelection ({ torq::jmin (anchor, frame), torq::jmax (anchor, frame) });
            }

            break;

        case Gesture::dragPart:
            if (! moved && e.getDistanceFromDragStart() >= 6)
            {
                moved = true;
                const auto part = writePart (player.getFile(), selection, partsFolder);

                if (part != torq::File() && onDragOut != nullptr)
                    onDragOut ({ part.getFullPathName() });
            }

            break;

        case Gesture::none:
            break;
    }

    updateButtons();
    repaint();
}

void SoundLibraryPreview::mouseUp (const torq::MouseEvent& e)
{
    // A click (no drag) plays from there, dropping the selection; in the selection, from there within it.
    if ((gesture == Gesture::select || gesture == Gesture::dragPart) && ! moved)
    {
        const auto frame = frameAt (e.position.x);

        if (gesture == Gesture::select)
            setSelection ({});

        player.playFrom (frame);
    }

    gesture = Gesture::none;
    updateButtons();
    repaint();
}

void SoundLibraryPreview::timerCallback()
{
    updateButtons();
    repaint (wave.expanded (2));
}

void SoundLibraryPreview::updateButtons()
{
    const auto playing = player.isPlaying();
    playButton.setButtonText (playing ? "Stop" : "Play");
    playButton.setEnabled (player.getLength() > 0);

    const auto rate = torq::jmax (1.0, player.getSampleRate());
    const auto clock = [rate] (torq::int64 frame)
    {
        const auto s = (double) frame / rate;
        const auto m = (int) (s / 60.0);
        return torq::String (m) + ":" + torq::String (s - 60.0 * m, 2).paddedLeft ('0', 5);
    };
    time.setText (player.getLength() > 0 ? clock (player.getPosition()) + " / " + clock (player.getLength()) : torq::String(),
                  torq::dontSendNotification);

    if (playing && ! isTimerRunning())
        startTimerHz (30);
    else if (! playing && isTimerRunning())
        stopTimer();
}

void SoundLibraryPreview::paint (torq::Graphics& g)
{
    g.fillAll (Theme::surface);
    g.setColour (Theme::inset);
    g.fillRect (wave);

    if (player.getLength() == 0)
    {
        g.setColour (Theme::dimText);
        g.setFont (13.0f);
        g.drawText ("Select a sound to preview it", wave, torq::Justification::centred);
        return;
    }

    // The scrub strip, the selected part, the whole waveform, then the playhead.
    g.setColour (Theme::surface.brighter (0.08f));
    g.fillRect (wave.withHeight (scrubStripHeight));

    if (! selection.isEmpty())
    {
        g.setColour (Theme::selection.withAlpha (0.55f));
        g.fillRect (torq::Rectangle<float>::leftTopRightBottom (xOf (selection.getStart()), (float) wave.getY(), xOf (selection.getEnd()),
                                                                (float) wave.getBottom()));
    }

    g.setColour (Theme::accent);
    thumbnail.drawChannels (g, wave.withTrimmedTop (scrubStripHeight).reduced (0, 2), 0.0, thumbnail.getTotalLength(), 1.0f);

    g.setColour (Theme::textStrong);
    g.fillRect (torq::Rectangle<float> (xOf (player.getPosition()) - 0.75f, (float) wave.getY(), 1.5f, (float) wave.getHeight()));
}

void SoundLibraryPreview::resized()
{
    auto r = getLocalBounds().reduced (4);
    auto controls = r.removeFromBottom (26);
    playButton.setBounds (controls.removeFromLeft (64));
    controls.removeFromLeft (6);
    loopButton.setBounds (controls.removeFromLeft (64));
    autoButton.setBounds (controls.removeFromLeft (120));
    time.setBounds (controls.removeFromRight (150));
    volume.setBounds (controls.removeFromRight (220));
    r.removeFromBottom (4);
    wave = r;
}
