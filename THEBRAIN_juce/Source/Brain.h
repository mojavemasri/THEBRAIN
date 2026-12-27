#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

// Port of engine.py. No allocation after prepare().
class Brain
{
public:
    static constexpr int order = 11, size = 1 << order, hop = size / 16;
    static constexpr int maxVoices = 50, slots = 2 * maxVoices;

    struct Params {
        int voices = 16, wave = 1, octave = 0;   // wave: sine, triangle, saw, square, pulse
        float sliceMs = 200, multiplier = 8, blur = 0.2f, glide = 0.3f;
        float cf = 1000, bandwidth = 4, tune = 0, feedback = 0, drive = 1, mix = 0.5f;
        float attack = 0.01f, decay = 0.2f, sustain = 0.7f, release = 0.5f, threshold = 0.05f;
        bool notch = false, freeze = false, envOn = false, crossfade = false;
    } p;

    std::atomic<float> syncedMs { 0.0f };   // slice length while synced, 0 when free
    std::array<std::atomic<float>, slots> showFreq {}, showAmp {};   // read by the editor
    static constexpr int scopeSize = 2048;
    std::array<std::atomic<float>, scopeSize> scopeDry {}, scopeWet {};
    std::atomic<int> scopePos { 0 };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        double sum = 0;
        for (int i = 0; i < size; ++i)
            sum += win[i] = (float) (0.5 - 0.5 * std::cos (twoPi * i / size));
        winSum = (float) sum;
        env.setSampleRate (sr);
        keyDecay = (float) std::exp (-1.0 / (0.05 * sr));   // 50 ms fall
        keyPeak = 0;
        for (auto* s : { &feedback, &drive, &mix }) s->reset (sr, 0.02);   // 20 ms ramps
        feedback.setCurrentAndTargetValue (p.feedback);
        drive.setCurrentAndTargetValue (p.drive);
        mix.setCurrentAndTargetValue (p.mix);
        buf = {}; in = {}; out = {}; wet = {}; amp = {}; fadeFrom = {}; freq = {}; phase = {}; targetAmp = {}; targetFreq = {};
        pos = 0; sinceSlice = -1; armed = true;
        env.reset();
    }

    void noteOn()  { env.noteOn(); }
    void noteOff() { env.noteOff(); }

    float processSample (float x, float key)   // key drives the envelope; output is hop late
    {
        keyPeak = std::max (std::abs (key), keyPeak * keyDecay);
        const float y = out[pos];
        in[pos] = x;
        if (++pos == hop) { processHop(); pos = 0; }
        return y;
    }

private:
    static constexpr double twoPi = 6.283185307179586;

    static float softClip (float x, float d) { return std::tanh (d * x) / std::tanh (d); }

    void analyze()
    {
        std::fill (fft.begin(), fft.end(), 0.0f);
        for (int i = 0; i < size; ++i) fft[i] = buf[i] * win[i];
        transform.performFrequencyOnlyForwardTransform (fft.data(), true);

        const double lo = p.cf * std::pow (2.0, -p.bandwidth / 2), hi = p.cf * std::pow (2.0, p.bandwidth / 2);
        for (int k = 0; k <= size / 2; ++k)
        {
            const double f = k * sr / size;
            const bool keep = ((f >= lo && f <= hi) != p.notch) && f >= 20 && f <= 11500;
            mag[k] = keep ? fft[k] / winSum : 0.0f;
        }

        int count = 0;
        for (int k = 1; k < size / 2; ++k)
            if (mag[k] > mag[k - 1] && mag[k] > mag[k + 1]) peaks[count++] = k;

        const int n = std::min (count, p.voices);   // loudest first
        std::partial_sort (peaks.begin(), peaks.begin() + n, peaks.begin() + count,
                           [this] (int a, int b) { return mag[a] > mag[b]; });

        std::array<bool, slots> silent, taken {};
        for (int v = 0; v < slots; ++v) silent[v] = amp[v] < 1e-4f;
        targetAmp = {};

        for (int i = 0; i < n; ++i)
        {
            // parabolic interpolation: estimate the peak between bins
            const int k = peaks[i];
            const float a = std::log (fft[k - 1] + 1e-12f);
            const float b = std::log (fft[k]     + 1e-12f);
            const float c = std::log (fft[k + 1] + 1e-12f);

            float offset = 0.0f, height = b;
            if (b >= a && b >= c && a - 2 * b + c < 0.0f)
            {
                offset = 0.5f * (a - c) / (a - 2 * b + c);
                height = b - 0.25f * (a - c) * offset;
            }
            const float f = (float) ((k + offset) * sr / size);
            int best = -1;
            float bestDist = p.crossfade ? 1.0f / 120.0f : 2.0f / 12.0f;   // 10 cents or 2 semitones
            for (int v = 0; v < slots; ++v)
            {
                if (taken[v] || silent[v]) continue;
                const float d = std::abs (std::log2 (freq[v] / f));
                if (d <= bestDist) { best = v; bestDist = d; }
            }
            if (best < 0)                           // quietest free voice
                for (int v = 0; v < slots; ++v)
                    if (! taken[v] && (best < 0 || amp[v] < amp[best])) best = v;

            taken[best] = true;
            targetAmp[best] = 2.0f * std::exp (height) / winSum;
            targetFreq[best] = f;
            if (silent[best]) freq[best] = f;
        }
    }

    static float polyBlep (float t, float dt)
    {
        if (t < dt)        { const float x = t / dt;          return x + x - x * x - 1.0f; }
        if (t > 1.0f - dt) { const float x = (t - 1.0f) / dt; return x * x + x + x + 1.0f; }
        return 0.0f;
    }

    float osc (double cycles, float dt) const
    {
        const float t = (float) (cycles - std::floor (cycles));
        switch (p.wave)
        {
            case 1: return t < 0.5f ? 4.0f * t - 1.0f : 3.0f - 4.0f * t;
            case 2: return 2.0f * t - 1.0f - polyBlep (t, dt);
            case 3:
            case 4:
            {
                const float duty = p.wave == 3 ? 0.5f : 0.25f;
                const float t2 = t - duty < 0 ? t - duty + 1.0f : t - duty;
                return (t < duty ? 1.0f : -1.0f) + polyBlep (t, dt) - polyBlep (t2, dt);
            }
            default: return (float) std::sin (twoPi * t);
        }
    }

    void processHop()
    {
        std::copy (buf.begin() + hop, buf.end(), buf.begin());
        const float level = keyPeak;
        feedback.setTargetValue (p.feedback);
        drive.setTargetValue (p.drive);
        mix.setTargetValue (p.mix);
        for (int i = 0; i < hop; ++i)
        {
            // out[] still holds the dry/wet mix, so feedback comes from wet[]
            buf[size - hop + i] = softClip (in[i] + feedback.getNextValue() * wet[i], drive.getNextValue());
        }

        const int n = std::max (1, (int) std::lround (p.sliceMs * p.multiplier / 1000.0 * sr / hop));
        const bool due = sinceSlice >= n;
        if (! p.freeze && (sinceSlice < 0 || due)) { fadeFrom = amp; analyze(); sinceSlice = 0; }
        if (sinceSlice >= 0) ++sinceSlice;
        const float fade = std::min (1.0f, (float) sinceSlice / (float) n);

        const double step = hop / sr;
        const float g = p.glide > 0 ? (float) std::exp (-step / (2.0 * std::pow (p.glide, 3.0))) : 0.0f;
        const float b = p.blur >= 1 ? 1.0f
                      : p.blur > 0 ? (float) std::exp (-step / (8.0 * std::pow (p.blur, 3.0))) : 0.0f;
        const double ratio = std::pow (2.0, p.octave + p.tune / 12.0);

        wet = {};
        for (int v = 0; v < slots; ++v)
        {
            const float old = amp[v];
            if (! p.freeze)
            {
                amp[v]  = p.crossfade ? fadeFrom[v] + (targetAmp[v] - fadeFrom[v]) * fade
                                      : b * amp[v] + (1 - b) * targetAmp[v];
                freq[v] = g * freq[v] + (1 - g) * targetFreq[v];
            }
            if (amp[v] < 1e-9f) amp[v] = 0;
            if (old < 1e-6f && amp[v] < 1e-6f) continue;

            const double dt = freq[v] * ratio / sr;
            for (int i = 0; i < hop; ++i)
                wet[i] += (old + (amp[v] - old) * i / (hop - 1)) * osc (phase[v] + dt * i, (float) dt);
            phase[v] = std::fmod (phase[v] + dt * hop, 1.0);   // in cycles, 0..1
        }

        for (int v = 0; v < slots; ++v)
        {
            showFreq[v].store ((float) (freq[v] * ratio), std::memory_order_relaxed);
            showAmp[v].store (amp[v], std::memory_order_relaxed);
        }

        env.setParameters ({ p.attack, p.decay, p.sustain, p.release });
        if (armed && level > p.threshold)               { env.noteOn();  armed = false; }
        else if (! armed && level < 0.5f * p.threshold) { env.noteOff(); armed = true; }

        for (int i = 0; i < hop; ++i)
        {
            const float e = env.getNextSample();
            if (p.envOn) wet[i] *= e;
            const float m = mix.getNextValue();
            out[i] = (1 - m) * in[i] + m * wet[i];
            const int s = scopePos.load (std::memory_order_relaxed);
            scopeDry[(size_t) s].store (in[i], std::memory_order_relaxed);
            scopeWet[(size_t) s].store (wet[i], std::memory_order_relaxed);
            scopePos.store ((s + 1) % scopeSize, std::memory_order_relaxed);
        }
    }

    double sr = 48000;
    float keyPeak = 0, keyDecay = 0;
    float winSum = 1;
    int pos = 0, sinceSlice = -1;
    bool armed = true;
    juce::ADSR env;
    juce::SmoothedValue<float> feedback, drive, mix;
    juce::dsp::FFT transform { order };
    std::array<float, size> win {}, buf {};
    std::array<float, 2 * size> fft {};
    std::array<float, size / 2 + 1> mag {};
    std::array<int, size / 2 + 1> peaks {};
    std::array<float, hop> in {}, out {}, wet {};
    std::array<float, slots> fadeFrom {}, amp {}, freq {}, targetAmp {}, targetFreq {};
    std::array<double, slots> phase {};
};