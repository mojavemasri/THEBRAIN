#include <juce_audio_processors/juce_audio_processors.h>
#include "Brain.h"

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

    num ("slice", "Slice (ms)", 10, 1000, 200, 0.4f);   whole ("mult", "Multiplier", 1, 8, 8);
    num ("cf", "Center (Hz)", 20, 11500, 1000, 0.3f);   num ("bw", "Bandwidth (oct)", 0.2f, 20, 4);
    flag ("notch", "Notch");                            whole ("voices", "Voices", 1, 33, 16);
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
    return l;
}
class BrainEditor : public juce::AudioProcessorEditor
{
public:
    BrainEditor (juce::AudioProcessor& proc, APVTS& s)
        : AudioProcessorEditor (proc), attachment (s, "blur", blur)
    {
        blur.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        blur.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 20);
        addAndMakeVisible (blur);
        setSize (400, 300);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black);
        g.setColour (juce::Colours::white);
        g.drawText ("BLUR", 140, 60, 120, 20, juce::Justification::centred);
    }
    void resized() override { blur.setBounds (140, 80, 120, 140); }

private:
    juce::Slider blur;
    APVTS::SliderAttachment attachment;
};
class TheBrain : public juce::AudioProcessor
{
public:
    TheBrain() : AudioProcessor (BusesProperties()
                     .withInput ("Input", juce::AudioChannelSet::stereo())
                     .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)
                     .withOutput ("Output", juce::AudioChannelSet::stereo())),
                 state (*this, nullptr, "state", layout()) {}

    void prepareToPlay (double rate, int) override
    {
        brain.prepare (rate);
        held = false;
        setLatencySamples (Brain::hop);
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
        p.sliceMs = get ("slice");  p.multiplier = get ("mult");  p.cf = get ("cf");
        p.bandwidth = get ("bw");   p.notch = get ("notch") > 0.5f;
        p.voices = (int) get ("voices");  p.blur = get ("blur");  p.glide = get ("glide");
        p.freeze = get ("freeze") > 0.5f; p.feedback = get ("fb"); p.drive = get ("drive");
        p.wave = (int) get ("wave"); p.octave = (int) get ("octave"); p.tune = get ("tune");
        p.mix = get ("mix");        p.envOn = get ("envon") > 0.5f;
        p.attack = get ("attack");  p.decay = get ("decay");  p.sustain = get ("sustain");
        p.release = get ("release"); p.threshold = get ("thresh");

        const bool trigger = get ("trigger") > 0.5f;
        if (trigger != held) { held = trigger; if (held) brain.noteOn(); else brain.noteOff(); }

        auto main = getBusBuffer (audio, true, 0);
        auto side = getBusBuffer (audio, true, 1);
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
            const float y = brain.processSample (x, key);
            for (int c = 0; c < getMainBusNumOutputChannels(); ++c) audio.setSample (c, i, y);
        }
    }

    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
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
    bool held = false;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TheBrain(); }
