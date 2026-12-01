#include "EffectPreview.h"
#include "Generator.h"

std::optional<EffectPreview::Request> EffectPreview::ofStep (const Sequences::Step& step, double sampleRate, bool wholeRange)
{
    if (Sequences::problem (step, sampleRate).isNotEmpty())
        return std::nullopt;

    torq::String key = step.kind;

    for (const auto& [id, value] : step.values)
        key << " " << id << "=" << torq::String (value, 9);

    return Request { key,
                     [step] (const AudioDocument::Snapshot& audio, torq::int64 start, torq::int64 end, double rate, const std::function<bool (float)>& progress)
                     {
                         const auto r = Sequences::apply (step, audio, start, end, rate, {}, nullptr, progress);
                         return Rendered { r.snapshot, r.start, r.end, r.error };
                     },
                     wholeRange };
}

EffectPreview::Request EffectPreview::generated (const torq::String& key, torq::int64 at, std::function<torq::AudioBuffer<float>()> makeAudio)
{
    Request request;
    request.key = key;
    request.generates = true;
    request.render = [at, make = std::move (makeAudio)] (const AudioDocument::Snapshot& audio, torq::int64, torq::int64, double rate,
                                                    const std::function<bool (float)>& progress)
    {
        Rendered r;
        const auto made = make();
        const auto most = torq::jmin (made.getNumSamples(), (int) std::llround (longestSeconds * rate));

        if (! progress (0.5f))
            return r;

        if (most <= 0 || audio == nullptr)
        {
            r.error = "nothing to play";
            return r;
        }

        // Only the first part goes in: the rest would only make the preview slower.
        torq::AudioBuffer<float> part (made.getNumChannels(), most);

        for (int ch = 0; ch < made.getNumChannels(); ++ch)
            part.copyFrom (ch, 0, made, ch, 0, most);

        r.start = torq::jlimit ((torq::int64) 0, audio->getNumFrames(), at);
        r.end = r.start + most;
        r.snapshot = Generator::insert (*audio, r.start, part);

        if (most < made.getNumSamples())
            r.note = "Playing the first " + torq::String ((int) longestSeconds) + " s";

        return r;
    };

    return request;
}

torq::Range<torq::int64> EffectPreview::partOf (torq::Range<torq::int64> range, double sampleRate, bool wholeRange)
{
    if (wholeRange)
        return range;

    const auto most = (torq::int64) std::llround (longestSeconds * sampleRate);
    return range.withLength (torq::jmin (range.getLength(), most));
}

EffectPreview::EffectPreview() = default;

EffectPreview::~EffectPreview()
{
    cancel();
    pool.removeAllJobs (true, 60000);
}

void EffectPreview::render (const Request& request, AudioDocument::Snapshot audio, torq::Range<torq::int64> range, double sampleRate,
                            std::function<void (const Rendered&)> done)
{
    const auto mine = ++state->newest;
    const auto part = partOf (range, sampleRate, request.wholeRange);

    pool.removeAllJobs (false, 0);   // drops one waiting; one under way stops at its next progress check

    pool.addJob ([s = state, mine, process = request.render, whole = std::move (audio), part, sampleRate, then = std::move (done)]
    {
        const auto current = [s, mine] { return s->newest.load() == mine; };

        if (! current())
            return;

        auto result = process (whole, part.getStart(), part.getEnd(), sampleRate, [current] (float) { return current(); });

        torq::MessageManager::callAsync ([s, mine, rendered = std::move (result), then]
        {
            if (s->newest.load() != mine)
                return;

            s->answered = mine;
            then (rendered);
        });
    });
}

void EffectPreview::cancel()
{
    state->answered = ++state->newest;
    pool.removeAllJobs (false, 0);
}
