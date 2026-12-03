#include "Instrument.h"

#include "BuiltInEffects.h"
#include "OfflineRender.h"
#include "PluginMenu.h"

namespace Instrument
{
    torq::Array<torq::PluginDescription> known (const torq::KnownPluginList& list)
    {
        torq::Array<torq::PluginDescription> instruments, scanned;

        for (auto& d : BuiltInEffects::getDescriptions())
            if (d.isInstrument)
                instruments.add (d);

        for (auto& t : list.getTypes())
            if (t.isInstrument && t.pluginFormatName != BuiltInEffects::formatName)
                scanned.add (t);

        std::stable_sort (scanned.begin(), scanned.end(), [] (const torq::PluginDescription& a, const torq::PluginDescription& b)
        {
            if (const auto byName = a.name.compareIgnoreCase (b.name); byName != 0)
                return byName < 0;

            return a.pluginFormatName.compareIgnoreCase (b.pluginFormatName) < 0;
        });

        instruments.addArray (scanned);
        return instruments;
    }

    void addMenu (torq::PopupMenu& menu, const torq::Array<torq::PluginDescription>& instruments,
                  const std::function<void (const torq::PluginDescription&)>& choose, const torq::PluginDescription* ticked)
    {
        const auto isTicked = [ticked] (const torq::PluginDescription& d)
        {
            return ticked != nullptr && ticked->createIdentifierString() == d.createIdentifierString();
        };

        torq::Array<torq::PluginDescription> scanned;

        for (auto& d : instruments)
        {
            if (d.pluginFormatName == BuiltInEffects::formatName)
                menu.addItem (title (d), true, isTicked (d), [choose, d] { choose (d); });
            else
                scanned.add (d);
        }

        if (scanned.isEmpty())
            return;

        // Flat only when few and all of one format: otherwise a format can't be told at a glance.
        const auto oneFormat = std::all_of (scanned.begin(), scanned.end(), [&scanned] (const torq::PluginDescription& d)
        {
            return d.pluginFormatName == scanned.getReference (0).pluginFormatName;
        });

        if (scanned.size() < groupFrom && oneFormat)
        {
            for (auto& d : scanned)
                menu.addItem (title (d), true, isTicked (d), [choose, d] { choose (d); });

            return;
        }

        // Formats in PluginMenu's order, each with its makers in order and their instruments by name.
        torq::StringArray formats;

        for (auto& d : scanned)
            formats.addIfNotAlreadyThere (d.pluginFormatName);

        const auto rank = [] (const torq::String& f)
        {
            return f == "AudioUnit" ? 0 : f == "VST3" ? 1 : f == "CLAP" ? 2 : f == "VST2" ? 3 : 4;
        };
        std::stable_sort (formats.begin(), formats.end(), [&rank] (const torq::String& a, const torq::String& b)
        {
            return rank (a) != rank (b) ? rank (a) < rank (b) : a.compareIgnoreCase (b) < 0;
        });

        for (auto& format : formats)
        {
            std::map<torq::String, std::vector<torq::PluginDescription>, std::function<bool (const torq::String&, const torq::String&)>> makers (
                [] (const torq::String& a, const torq::String& b) { return a.compareIgnoreCase (b) < 0; });

            for (auto& d : scanned)
                if (d.pluginFormatName == format)
                    makers[d.manufacturerName.trim().isEmpty() ? torq::String ("Unknown maker") : d.manufacturerName.trim()].push_back (d);

            const auto title = PluginMenu::formatTitle (format);
            const bool flattenSingleMaker = makers.size() == 1 && makers.begin()->first.equalsIgnoreCase (title);
            torq::PopupMenu byMaker;

            for (auto& [maker, list] : makers)
            {
                if (flattenSingleMaker)
                {
                    for (auto& d : list)
                        byMaker.addItem (d.name, true, isTicked (d), [choose, d] { choose (d); });
                }
                else
                {
                    torq::PopupMenu items;

                    for (auto& d : list)
                        items.addItem (d.name, true, isTicked (d), [choose, d] { choose (d); });

                    byMaker.addSubMenu (maker, items);
                }
            }

            menu.addSubMenu (title, byMaker);
        }
    }

    torq::String title (const torq::PluginDescription& d)
    {
        return d.name + " (" + (d.pluginFormatName == BuiltInEffects::formatName ? torq::String ("built in")
                                                                                  : PluginMenu::formatTitle (d.pluginFormatName) + ", " + d.manufacturerName.trim()) + ")";
    }

namespace
{
    constexpr int blockSize = 1024;

    /** A note's letter as semitones above C, or -1. */
    int semitoneOf (torq::torq_wchar letter)
    {
        switch (torq::CharacterFunctions::toUpperCase (letter))
        {
            case 'C': return 0;
            case 'D': return 2;
            case 'E': return 4;
            case 'F': return 5;
            case 'G': return 7;
            case 'A': return 9;
            case 'B': return 11;
            default:  return -1;
        }
    }
}

bool isValid (const Phrase& phrase)
{
    if (! (phrase.lengthSeconds > 0.0) || phrase.lengthSeconds > longestSeconds)
        return false;

    for (auto& n : phrase.notes)
        if (! torq::isPositiveAndBelow (n.pitch, 128) || ! (n.velocity >= 0.0f && n.velocity <= 1.0f)
            || ! (n.start >= 0.0) || ! (n.hold > 0.0) || ! std::isfinite (n.start) || ! std::isfinite (n.hold))
            return false;

    return true;
}

std::optional<int> parsePitch (const torq::String& given)
{
    const auto text = given.trim();

    if (text.isEmpty())
        return std::nullopt;

    if (text.containsOnly ("0123456789"))
    {
        const auto number = text.getIntValue();
        return torq::isPositiveAndBelow (number, 128) ? std::optional<int> (number) : std::nullopt;
    }

    auto rest = text;
    const auto semitone = semitoneOf (rest[0]);

    if (semitone < 0)
        return std::nullopt;

    rest = rest.substring (1);
    int accidental = 0;

    if (rest.startsWithChar ('#'))
    {
        accidental = 1;
        rest = rest.substring (1);
    }
    else if (rest.startsWithChar ('b'))
    {
        accidental = -1;
        rest = rest.substring (1);
    }

    // The octave: -1 to 9, nothing else after it.
    if (rest.isEmpty() || ! (rest.containsOnly ("0123456789") || (rest.startsWithChar ('-') && rest.substring (1).containsOnly ("0123456789") && rest.length() > 1)))
        return std::nullopt;

    const auto octave = rest.getIntValue();

    if (octave < -1 || octave > 9)
        return std::nullopt;

    const auto pitch = (octave + 1) * 12 + semitone + accidental;
    return torq::isPositiveAndBelow (pitch, 128) ? std::optional<int> (pitch) : std::nullopt;
}

std::optional<std::vector<int>> parsePitches (const torq::String& text)
{
    torq::StringArray parts;
    parts.addTokens (text, ", ", {});
    parts.removeEmptyStrings();

    if (parts.isEmpty())
        return std::nullopt;

    std::vector<int> pitches;

    for (auto& part : parts)
    {
        const auto pitch = parsePitch (part);

        if (! pitch.has_value())
            return std::nullopt;

        pitches.push_back (*pitch);
    }

    return pitches;
}

torq::String pitchName (int pitch)
{
    static const char* const names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const auto p = torq::jlimit (0, 127, pitch);
    return torq::String (names[p % 12]) + torq::String (p / 12 - 1);
}

Phrase together (const std::vector<int>& pitches, double hold, double lengthSeconds, float velocity)
{
    Phrase phrase;
    phrase.lengthSeconds = lengthSeconds;

    for (auto pitch : pitches)
        phrase.notes.push_back ({ pitch, 0.0, hold, velocity });

    return phrase;
}

Phrase inTurn (const std::vector<int>& pitches, double hold, double lengthSeconds, float velocity)
{
    Phrase phrase;
    phrase.lengthSeconds = lengthSeconds;

    for (size_t i = 0; i < pitches.size(); ++i)
        phrase.notes.push_back ({ pitches[i], hold * (double) i, hold, velocity });

    return phrase;
}

torq::MidiMessageSequence midiOf (const Phrase& phrase, double sampleRate)
{
    struct Event
    {
        torq::int64 frame;
        bool on;
        torq::MidiMessage message;
    };

    std::vector<Event> events;
    const auto frames = (torq::int64) std::ceil (phrase.lengthSeconds * sampleRate);

    for (auto& n : phrase.notes)
    {
        const auto start = (torq::int64) std::llround (n.start * sampleRate);

        if (start >= frames)
            continue;

        const auto end = torq::jmax (start + 1, (torq::int64) std::llround ((n.start + n.hold) * sampleRate));
        events.push_back ({ start, true, torq::MidiMessage::noteOn (1, n.pitch, n.velocity) });
        events.push_back ({ end, false, torq::MidiMessage::noteOff (1, n.pitch) });
    }

    std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b)
    {
        return a.frame != b.frame ? a.frame < b.frame : (! a.on && b.on);
    });

    torq::MidiMessageSequence sequence;

    for (auto& e : events)
    {
        e.message.setTimeStamp ((double) e.frame);
        sequence.addEvent (e.message);
    }

    return sequence;
}

torq::String render (torq::AudioPluginInstance& instrument, const Phrase& phrase, double sampleRate, int numChannels,
                     torq::AudioBuffer<float>& out, const std::function<bool (float)>& progress)
{
    out.setSize (0, 0);

    if (! isValid (phrase) || numChannels <= 0)
        return "The notes can't be played.";

    instrument.enableAllBuses();
    instrument.setNonRealtime (true);
    instrument.setRateAndBufferSizeDetails (sampleRate, blockSize);
    instrument.prepareToPlay (sampleRate, blockSize);

    const auto ins = instrument.getTotalNumInputChannels();
    const auto outs = instrument.getTotalNumOutputChannels();

    if (outs <= 0)
    {
        instrument.releaseResources();
        return instrument.getName() + " has no audio outputs.";
    }

    const auto latency = torq::jmax (0, instrument.getLatencySamples());
    const auto frames = (int) std::ceil (phrase.lengthSeconds * sampleRate);
    const auto total = (torq::int64) frames + latency;
    const auto sequence = midiOf (phrase, sampleRate);
    int nextEvent = 0;

    torq::AudioBuffer<float> work (torq::jmax (1, ins, outs), blockSize);
    torq::MidiBuffer midi;
    out.setSize (numChannels, frames);
    out.clear();

    for (torq::int64 pos = 0; pos < total; pos += blockSize)
    {
        const auto n = (int) torq::jmin ((torq::int64) blockSize, total - pos);
        work.clear();
        midi.clear();

        for (; nextEvent < sequence.getNumEvents(); ++nextEvent)
        {
            const auto frame = (torq::int64) sequence.getEventPointer (nextEvent)->message.getTimeStamp();

            if (frame >= pos + n)
                break;

            midi.addEvent (sequence.getEventPointer (nextEvent)->message, (int) (frame - pos));
        }

        torq::AudioBuffer<float> block (work.getArrayOfWritePointers(), work.getNumChannels(), n);
        instrument.processBlock (block, midi);

        // The output lands `latency` frames late: drop that much from the start.
        const auto skip = (int) torq::jmax ((torq::int64) 0, (torq::int64) latency - pos);
        const auto destStart = pos + skip - latency;
        const auto count = (int) torq::jmin ((torq::int64) (n - skip), (torq::int64) frames - destStart);

        if (count > 0)
            for (int ch = 0; ch < numChannels; ++ch)
                out.copyFrom (ch, (int) destStart, work, ch % outs, skip, count);

        if (progress != nullptr && ! progress ((float) ((double) (pos + n) / (double) total)))
        {
            instrument.releaseResources();
            out.setSize (0, 0);
            return "Stopped.";
        }
    }

    instrument.releaseResources();
    return {};
}

torq::String render (torq::AudioPluginFormatManager& formats, const torq::PluginDescription& description, const torq::MemoryBlock& state,
                     const Phrase& phrase, double sampleRate, int numChannels,
                     torq::AudioBuffer<float>& out, const std::function<bool (float)>& progress)
{
    out.setSize (0, 0);
    torq::String error;
    const bool isBuiltIn = description.pluginFormatName == BuiltInEffects::formatName;
    std::shared_ptr<torq::AudioPluginInstance> instrument;
    const torq::ScopeGuard destroyOnMessageThread { [&instrument, isBuiltIn]
    {
        if (instrument == nullptr || isBuiltIn || torq::MessageManager::existsAndIsCurrentThread())
            return;
        torq::MessageManager::callAsync ([doomed = std::move (instrument)] {});
    } };

    if (! OfflineRender::runOnMessageThreadForPlugin (isBuiltIn, [&]
    {
        auto created = formats.createPluginInstance (description, sampleRate, blockSize, error);
        if (created != nullptr)
        {
            if (! state.isEmpty())
                created->setStateInformation (state.getData(), (int) state.getSize());
            instrument = std::move (created);
        }
    }))
        return "Stopped.";

    if (instrument == nullptr)
        return error.isNotEmpty() ? error : description.name + " could not be created.";

    return render (*instrument, phrase, sampleRate, numChannels, out, progress);
}
}
