#include <juce_audio_processors/juce_audio_processors.h>
#include "Brain.h"
#include "Editor.h"

using APVTS = juce::AudioProcessorValueTreeState;

static APVTS::ParameterLayout layout()
{
    APVTS::ParameterLayout l;
    auto num = [&] (const char* id, const char* name, float lo, float hi, float def, float skew = 1.0f) {
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name,
               juce::NormalisableRange<float> (lo, hi, 0.0f, skew), def)); };
    auto whole = [&] (const char* id, const char* name, int lo, int hi, int def) {
        l.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { id, 1 }, name, lo, hi, def)); };
    auto flag = [&] (const char* id, const char* name) {
        l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, false)); };

    num ("slice", "Slice (ms)", 10, 1000, 200, 0.4f);   l.add (std::make_unique<juce::AudioParameterChoice> ( juce::ParameterID { "multdiv", 1 }, "Multiplier", juce::StringArray { "/8", "/4", "/2", "x1", "x2","x3", "x4", "x6", "x8" }, 3));                                                        
    num ("cf", "Center (Hz)", 20, 11500, 1000, 0.3f);   num ("bw", "Bandwidth (oct)", 0.2f, 20, 4);
    flag ("notch", "Notch");                            whole ("voices", "Voices", 1, 50, 16);
    num ("blur", "Blur", 0, 1, 0.2f);                   num ("glide", "Glide", 0, 1, 0.3f);
    flag ("freeze", "Freeze");                          num ("fb", "Feedback", 0, 1, 0);
    num ("drive", "Drive", 0.1f, 4, 1);
    l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "wave", 1 }, "Waveform",
           juce::StringArray { "Sine", "Triangle", "Saw", "Square", "Pulse" }, 1));
    whole ("octave", "Octave", -2, 2, 0);               num ("tune", "Tune (semitones)", -7, 7, 0);
    num ("mix", "Dry/Wet", 0, 1, 0.5f);                 flag ("envon", "Envelope on");
    flag ("sidechain", "Trigger from sidechain");
    num ("attack", "Attack (s)", 0.001f, 2, 0.01f, 0.3f);  num ("decay", "Decay (s)", 0.01f, 5, 0.2f, 0.3f);
    num ("sustain", "Sustain", 0, 1, 0.7f);             num ("release", "Release (s)", 0.02f, 5, 0.5f, 0.3f);
    num ("thresh", "Threshold", 0.002f, 0.5f, 0.05f, 0.4f); flag ("trigger", "Trigger");
    num ("out", "Output (dB)", -24, 6, 0);
    flag ("xfade", "Crossfade");                        flag ("sync", "Tempo sync");
    l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "division", 1 }, "Sync division",
           juce::StringArray { "1/16", "1/8", "1/4", "1/2", "1 bar" }, 2));
    return l;
}

class TheBrain : public juce::AudioProcessor
{
public:
    TheBrain() : AudioProcessor (BusesProperties()
                     .withInput ("Input", juce::AudioChannelSet::stereo())
                     .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)
                     .withOutput ("Output", juce::AudioChannelSet::stereo())),
                 state (*this, nullptr, "state", layout()) {}

    void prepareToPlay (double rate, int maxBlock) override
    {
        brain.prepare (rate);
        held = false;
        lastStep = noStep;
        setLatencySamples (Brain::hop);

        const juce::dsp::ProcessSpec spec { rate, (juce::uint32) maxBlock,
                                            (juce::uint32) getMainBusNumOutputChannels() };
        limiter.prepare (spec);
        limiter.setThreshold (-1.0f);   // dB
        limiter.setRelease (100.0f);    // ms

        outGain.setGainDecibels (state.getRawParameterValue ("out")->load());
        outGain.setRampDurationSeconds (0.02);
        outGain.prepare (spec);         // starts at the saved value, no ramp
    }
    void releaseResources() override {}

    bool isBusesLayoutSupported (const BusesLayout& b) const override
    {
        const auto o = b.getMainOutputChannelSet();
        return o == b.getMainInputChannelSet()
               && (o == juce::AudioChannelSet::mono() || o == juce::AudioChannelSet::stereo());
    }

    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        auto get = [this] (const char* id) { return state.getRawParameterValue (id)->load(); };
        auto& p = brain.p;
        p.sliceMs = get ("slice");  const float factors[] { 0.125f, 0.25f, 0.5f, 1, 2, 3, 4, 6, 8 };
        p.multiplier = factors[(int) get ("multdiv")];  p.cf = get ("cf");
        p.bandwidth = get ("bw");   p.notch = get ("notch") > 0.5f;
        p.voices = (int) get ("voices");  p.blur = get ("blur");  p.glide = get ("glide");
        p.freeze = get ("freeze") > 0.5f; p.feedback = get ("fb"); p.drive = get ("drive");
        p.wave = (int) get ("wave"); p.octave = (int) get ("octave"); p.tune = get ("tune");
        p.mix = get ("mix");        p.envOn = get ("envon") > 0.5f;
        p.attack = get ("attack");  p.decay = get ("decay");  p.sustain = get ("sustain");
        p.release = get ("release"); p.threshold = get ("thresh");

        p.crossfade = get ("xfade") > 0.5f;

        // tempo sync: slice length comes from the DAW, snapped to its grid while playing
        p.synced = false;
        double ppq = 0, bpm = 120, period = 1;
        if (get ("sync") > 0.5f)
        {
            bool playing = false;
            if (auto* head = getPlayHead())
                if (auto pos = head->getPosition())
                {
                    bpm = pos->getBpm().orFallback (120.0);
                    if (auto q = pos->getPpqPosition()) { ppq = *q; playing = pos->getIsPlaying(); }
                }
            const double beats[] { 0.25, 0.5, 1.0, 2.0, 4.0 };
            p.multiplier = 1
            period = beats[(int) get ("division")] * (double) p.multiplier;   // in quarter notes
            p.sliceMs = (float) (60000.0 / bpm * period / (double) p.multiplier);
            p.synced = playing;
        }
        const double beatsPerSample = bpm / (60.0 * getSampleRate());
        if (! p.synced) lastStep = noStep;

        const bool trigger = get ("trigger") > 0.5f;
        if (trigger != held) { held = trigger; if (held) brain.noteOn(); else brain.noteOff(); }

        auto main = getBusBuffer (audio, true, 0);
        auto side = getBusBuffer (audio, true, 1);     // zero channels if not connected
        const bool useSide = get ("sidechain") > 0.5f;
        const int channels = main.getNumChannels();
        auto event = midi.begin();
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            for (; event != midi.end() && (*event).samplePosition <= i; ++event)
            {
                const auto m = (*event).getMessage();
                if (m.isNoteOn()) brain.noteOn(); else if (m.isNoteOff()) brain.noteOff();
            }
            float x = 0;
            for (int c = 0; c < channels; ++c) x += audio.getSample (c, i);
            x /= (float) channels;
            float key = x;
            if (useSide)
            {
                key = 0;
                for (int c = 0; c < side.getNumChannels(); ++c)
                    key = std::max (key, std::abs (side.getSample (c, i)));
            }
            if (p.synced)
            {
                const auto step = (long long) std::floor ((ppq + i * beatsPerSample) / period);
                if (step != lastStep) { lastStep = step; brain.sliceNow = true; }
            }
            const float y = brain.processSample (x, key);
            for (int c = 0; c < getMainBusNumOutputChannels(); ++c) audio.setSample (c, i, y);
        }

        // limiter first, then output gain
        auto output = getBusBuffer (audio, false, 0);
        juce::dsp::AudioBlock<float> block (output);
        juce::dsp::ProcessContextReplacing<float> context (block);
        limiter.process (context);
        outGain.setGainDecibels (get ("out"));
        outGain.process (context);
    }

    juce::AudioProcessorEditor* createEditor() override { return new BrainEditor (*this, state, brain); }
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "THEBRAIN"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& data) override
    {
        if (auto xml = state.copyState().createXml()) copyXmlToBinary (*xml, data);
    }
    void setStateInformation (const void* data, int bytes) override
    {
        if (auto xml = getXmlFromBinary (data, bytes))
            state.replaceState (juce::ValueTree::fromXml (*xml));
    }

private:
    APVTS state;
    Brain brain;
    juce::dsp::Limiter<float> limiter;
    juce::dsp::Gain<float> outGain;
    bool held = false;
    static constexpr long long noStep = -(1LL << 62);
    long long lastStep = noStep;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TheBrain(); }