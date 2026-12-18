#pragma once

#include "tq/AudioBuffer.h"
#include "tq/AudioFormats.h"
#include "tq/Math.h"
#include "tq/Midi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace tq
{
    //==========================================================================
    /** Clean-room 4-point cubic Lagrange resampler. */
    class LagrangeInterpolator
    {
    public:
        void reset() noexcept
        {
            history.fill (0.0f);
            subSamplePos = 0.0;
        }

        int process (double speedRatio, const float* inSamples, float* outSamples, int numOutSamples) noexcept
        {
            if (numOutSamples <= 0 || ! inSamples || ! outSamples || speedRatio <= 0.0)
                return 0;

            int inUsed = 0;
            double pos = subSamplePos;
            for (int i = 0; i < numOutSamples; ++i)
            {
                const int idx = static_cast<int> (pos);
                const float alpha = static_cast<float> (pos - static_cast<double> (idx));

                auto sampleAt = [&] (int k) noexcept -> float {
                    const int rel = k - 1;
                    if (rel < 0)
                    {
                        const int hIdx = 4 + rel;
                        return (hIdx >= 0 && hIdx < 4) ? history[static_cast<size_t> (hIdx)] : 0.0f;
                    }
                    return inSamples[rel];
                };

                const float y0 = sampleAt (idx - 1);
                const float y1 = sampleAt (idx);
                const float y2 = sampleAt (idx + 1);
                const float y3 = sampleAt (idx + 2);

                const float c0 = y1;
                const float c1 = y2 - (1.0f / 3.0f) * y0 - 0.5f * y1 - (1.0f / 6.0f) * y3;
                const float c2 = 0.5f * (y0 + y2) - y1;
                const float c3 = (1.0f / 6.0f) * (y3 - y0) + 0.5f * (y1 - y2);

                outSamples[i] = ((c3 * alpha + c2) * alpha + c1) * alpha + c0;
                pos += speedRatio;
            }

            inUsed = static_cast<int> (pos);
            subSamplePos = pos - static_cast<double> (inUsed);

            // Update 4-sample tail history
            for (int k = 0; k < 4; ++k)
            {
                const int src = inUsed - 4 + k;
                history[static_cast<size_t> (k)] = (src >= 0) ? inSamples[src] : 0.0f;
            }
            return inUsed;
        }

        int process (double speedRatio, const float* inSamples, float* outSamples,
                     int numOutputSamples, int available, int wrap) noexcept
        {
            if (numOutputSamples <= 0 || available <= 0 || inSamples == nullptr || outSamples == nullptr)
                return 0;

            double pos = subSamplePos;
            auto getS = [&] (int idx) noexcept -> float
            {
                if (wrap > 0)
                {
                    int w = idx % wrap;
                    if (w < 0) w += wrap;
                    return (w < available) ? inSamples[w] : 0.0f;
                }
                if (idx >= 0 && idx < available) return inSamples[idx];
                if (idx < 0)
                {
                    const int h = 4 + idx;
                    return (h >= 0 && h < 4) ? history[static_cast<size_t> (h)] : 0.0f;
                }
                return 0.0f;
            };

            for (int i = 0; i < numOutputSamples; ++i)
            {
                const int idx = static_cast<int> (std::floor (pos));
                const float alpha = static_cast<float> (pos - static_cast<double> (idx));
                const float ym1 = getS (idx - 1);
                const float y0  = getS (idx);
                const float y1  = getS (idx + 1);
                const float y2  = getS (idx + 2);
                const float c0 = y0;
                const float c1 = y1 - (1.0f / 3.0f) * ym1 - 0.5f * y0 - (1.0f / 6.0f) * y2;
                const float c2 = 0.5f * (ym1 + y1) - y0;
                const float c3 = (1.0f / 6.0f) * (y2 - ym1) + 0.5f * (y0 - y1);
                outSamples[i] = ((c3 * alpha + c2) * alpha + c1) * alpha + c0;
                pos += speedRatio;
            }

            const int inUsed = static_cast<int> (pos);
            subSamplePos = pos - static_cast<double> (inUsed);
            for (int k = 0; k < 4; ++k)
                history[static_cast<size_t> (k)] = getS (inUsed - 4 + k);
            return inUsed;
        }

    private:
        std::array<float, 4> history {};
        double subSamplePos = 0.0;
    };

    //==========================================================================
    /** Clean-room linear or multiplicative parameter smoother. */
    template <typename T, bool Multiplicative = false>
    class SmoothedValue
    {
    public:
        explicit SmoothedValue (T initial = T (0)) noexcept : current (initial), target (initial) {}

        void reset (double sampleRate, double rampLengthInSeconds) noexcept
        {
            stepsToTarget = max (0, roundToInt (static_cast<float> (sampleRate * rampLengthInSeconds)));
            countdown = 0;
            current = target;
        }

        void reset (int numSteps) noexcept
        {
            stepsToTarget = max (0, numSteps);
            countdown = 0;
            current = target;
        }

        void setCurrentAndTargetValue (T v) noexcept
        {
            current = target = v;
            countdown = 0;
        }

        void setTargetValue (T v) noexcept
        {
            if (approximatelyEqual (static_cast<double> (v), static_cast<double> (target), 1e-12))
                return;
            target = v;
            if (stepsToTarget <= 0)
            {
                current = target;
                countdown = 0;
                return;
            }
            countdown = stepsToTarget;
            if constexpr (Multiplicative)
                step = static_cast<T> (std::pow (static_cast<double> (target) / max (1e-12, static_cast<double> (current)),
                                                 1.0 / static_cast<double> (countdown)));
            else
                step = (target - current) / static_cast<T> (countdown);
        }

        [[nodiscard]] T getNextValue() noexcept
        {
            if (countdown <= 0) return target;
            --countdown;
            if (countdown == 0) { current = target; return current; }
            if constexpr (Multiplicative) current *= step;
            else                          current += step;
            return current;
        }

        [[nodiscard]] T getCurrentValue() const noexcept { return current; }
        [[nodiscard]] T getTargetValue() const noexcept  { return target; }
        [[nodiscard]] bool isSmoothing() const noexcept    { return countdown > 0; }

    private:
        T current {}, target {}, step {};
        int stepsToTarget = 0, countdown = 0;
    };

    //==========================================================================
    /** Clean-room Schroeder/Moorer stereo algorithmic reverb (8 parallel combs + 4 series allpasses). */
    class SchroederReverb
    {
    public:
        struct Parameters
        {
            float roomSize   = 0.5f;
            float damping    = 0.5f;
            float wetLevel   = 0.33f;
            float dryLevel   = 0.4f;
            float width      = 1.0f;
            float freezeMode = 0.0f;
        };

        SchroederReverb() { setSampleRate (44100.0); }

        void setSampleRate (double sr)
        {
            const double scale = max (8000.0, sr) / 44100.0;
            static constexpr int kCombs[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
            static constexpr int kAps[4]   = { 556, 441, 341, 225 };
            for (int c = 0; c < 2; ++c)
            {
                const int spread = c * 23;
                for (int i = 0; i < 8; ++i)
                    combs[c][i].resize (max (16, static_cast<int> ((kCombs[i] + spread) * scale)));
                for (int i = 0; i < 4; ++i)
                    allpasses[c][i].resize (max (8, static_cast<int> ((kAps[i] + spread) * scale)));
            }
            reset();
            setParameters (params);
        }

        void setParameters (const Parameters& p) noexcept
        {
            params = p;
            const bool frozen = (p.freezeMode >= 0.5f);
            feedback = frozen ? 1.0f : (p.roomSize * 0.28f + 0.7f);
            damp1    = frozen ? 0.0f : (p.damping * 0.4f);
            damp2    = 1.0f - damp1;
            wet1     = p.wetLevel * 3.0f * (p.width * 0.5f + 0.5f);
            wet2     = p.wetLevel * 3.0f * ((1.0f - p.width) * 0.5f);
            dry      = p.dryLevel * 2.0f;
            gain     = frozen ? 0.0f : 0.015f;
        }

        void reset() noexcept
        {
            for (int c = 0; c < 2; ++c)
            {
                for (auto& cb : combs[c]) cb.clear();
                for (auto& ap : allpasses[c]) ap.clear();
            }
        }

        void processStereo (float* left, float* right, int numSamples) noexcept
        {
            for (int i = 0; i < numSamples; ++i)
            {
                const float in = (left[i] + right[i]) * gain;
                float outL = 0.0f, outR = 0.0f;
                for (int k = 0; k < 8; ++k)
                {
                    outL += combs[0][k].process (in, damp1, damp2, feedback);
                    outR += combs[1][k].process (in, damp1, damp2, feedback);
                }
                for (int k = 0; k < 4; ++k)
                {
                    outL = allpasses[0][k].process (outL);
                    outR = allpasses[1][k].process (outR);
                }
                left[i]  = outL * wet1 + outR * wet2 + left[i] * dry;
                right[i] = outR * wet1 + outL * wet2 + right[i] * dry;
            }
        }

        void processMono (float* samples, int numSamples) noexcept
        {
            for (int i = 0; i < numSamples; ++i)
            {
                const float in = samples[i] * gain;
                float out = 0.0f;
                for (int k = 0; k < 8; ++k) out += combs[0][k].process (in, damp1, damp2, feedback);
                for (int k = 0; k < 4; ++k) out = allpasses[0][k].process (out);
                samples[i] = out * (wet1 + wet2) + samples[i] * dry;
            }
        }

    private:
        struct Comb
        {
            std::vector<float> buf;
            size_t idx = 0;
            float last = 0.0f;
            void resize (int n) { buf.assign (static_cast<size_t> (n), 0.0f); idx = 0; last = 0.0f; }
            void clear() { std::fill (buf.begin(), buf.end(), 0.0f); last = 0.0f; }
            float process (float input, float d1, float d2, float fb) noexcept
            {
                const float out = buf[idx];
                last = out * d2 + last * d1;
                buf[idx] = input + last * fb;
                if (++idx >= buf.size()) idx = 0;
                return out;
            }
        };

        struct Allpass
        {
            std::vector<float> buf;
            size_t idx = 0;
            void resize (int n) { buf.assign (static_cast<size_t> (n), 0.0f); idx = 0; }
            void clear() { std::fill (buf.begin(), buf.end(), 0.0f); }
            float process (float input) noexcept
            {
                const float buffered = buf[idx];
                const float out = -input + buffered;
                buf[idx] = input + buffered * 0.5f;
                if (++idx >= buf.size()) idx = 0;
                return out;
            }
        };

        Parameters params;
        float feedback = 0.84f, damp1 = 0.2f, damp2 = 0.8f, wet1 = 1.0f, wet2 = 0.0f, dry = 0.8f, gain = 0.015f;
        std::array<std::array<Comb, 8>, 2> combs;
        std::array<std::array<Allpass, 4>, 2> allpasses;
    };

    //==========================================================================
    /** Clean-room thread-safe live MIDI timestamp collector (message/MIDI thread -> audio block). */
    class MidiMessageCollector
    {
    public:
        void reset (double sampleRate)
        {
            std::lock_guard<std::mutex> lk (mu);
            rate = max (1.0, sampleRate);
            pending.clear();
            lastCallbackTime = 0.0;
            hasCallbackTime = false;
        }

        void addMessageToQueue (const MidiMessage& msg)
        {
            std::lock_guard<std::mutex> lk (mu);
            pending.push_back (msg);
        }

        void removeNextBlockOfMessages (MidiBuffer& dest, int numSamples)
        {
            std::lock_guard<std::mutex> lk (mu);
            if (numSamples <= 0) return;
            const double blockSeconds = static_cast<double> (numSamples) / rate;
            if (pending.empty())
            {
                if (hasCallbackTime)
                    lastCallbackTime += blockSeconds;
                return;
            }

            const int maxOffset = max (0, numSamples - 1);
            const double maxSpanOffset = static_cast<double> (maxOffset) / rate;
            double earliest = pending.front().getTimeStamp();
            double latest = earliest;
            for (const auto& m : pending)
            {
                const double ts = m.getTimeStamp();
                if (std::isfinite (ts))
                {
                    if (! std::isfinite (earliest) || ts < earliest) earliest = ts;
                    if (! std::isfinite (latest) || ts > latest) latest = ts;
                }
            }

            if (std::isfinite (earliest))
            {
                // Keep 0-based timestamps inside the first block intact, while anchoring high
                // uptime timestamps and re-anchoring after idle gaps or clock drift so events in
                // the same block keep their relative offsets instead of collapsing to an edge.
                if (! hasCallbackTime)
                {
                    lastCallbackTime = (earliest >= 0.0 && latest <= maxSpanOffset) ? 0.0 : earliest;
                    hasCallbackTime = true;
                }
                else if (earliest > lastCallbackTime + maxSpanOffset || latest < lastCallbackTime
                         || (latest > earliest && (latest > lastCallbackTime + maxSpanOffset || earliest < lastCallbackTime)))
                {
                    lastCallbackTime = earliest;
                }
            }

            for (const auto& m : pending)
            {
                const double raw = (m.getTimeStamp() - lastCallbackTime) * rate;
                const int sampleOffset = (! std::isfinite (raw) || raw <= 0.0) ? 0
                                       : raw >= static_cast<double> (maxOffset) ? maxOffset
                                       : static_cast<int> (std::llround (raw));
                dest.addEvent (m, sampleOffset);
            }
            pending.clear();
            lastCallbackTime += blockSeconds;
        }

    private:
        std::mutex mu;
        double rate = 48000.0;
        double lastCallbackTime = 0.0;
        bool hasCallbackTime = false;
        std::vector<MidiMessage> pending;
    };
}
