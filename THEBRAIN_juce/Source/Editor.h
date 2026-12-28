#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Brain.h"


// Dots are voices: left to right is pitch (log), height is loudness (dB).
class VoiceView : public juce::Component, private juce::Timer
{
public:
    VoiceView (Brain& b, juce::AudioProcessorValueTreeState& s, juce::AudioProcessor& p)
        : brain (b), state (s), processor (p)
    {
        wetDb.fill (-100.0f);
        dryDb.fill (-100.0f);
        addAndMakeVisible (dryButton);
        startTimerHz (30);
    }

    void resized() override { dryButton.setBounds (getWidth() - 110, 38, 100, 22); }

    void paint (juce::Graphics& g) override
    {
        const float w = (float) getWidth(), h = (float) getHeight();
        auto x = [w] (float f) { return w * std::log (juce::jlimit (20.0f, 20000.0f, f) / 20.0f) / std::log (1000.0f); };
        g.fillAll (juce::Colour (0xff5a1a1f));

        const float cf = *state.getRawParameterValue ("cf"), bw = *state.getRawParameterValue ("bw");
        const bool notch = *state.getRawParameterValue ("notch") > 0.5f;
        const float lo = x (cf * std::pow (2.0f, -bw / 2)), hi = x (cf * std::pow (2.0f, bw / 2));
        g.setColour (notch ? juce::Colours::white.withAlpha (0.01f) : juce::Colours::black);
        g.fillRect (lo, 0.0f, hi - lo, h);
        g.setColour (notch ? juce::Colours::black : juce::Colours::white.withAlpha (0.01f));
        g.fillRect (0.0f, 0.0f, lo, h);
        g.fillRect (hi, 0.0f, 20000.0f - hi, h);
        for (float db = -48.0f; db <= 0.0f; db += 12.0f)
        {
            const float y = juce::jmap (db, -60.0f, 0.0f, h - 6.0f, 6.0f);
            g.setColour (juce::Colours::white.withAlpha (0.15f));
            g.drawHorizontalLine ((int) y, 0.0f, w);
            g.setColour (juce::Colours::white.withAlpha (0.6f));
            g.drawText (juce::String ((int) db) + " dB", 4, (int) y, 50, 12, juce::Justification::left);
        }
        for (float f : { 100.0f, 1000.0f, 10000.0f })
        {
            g.setColour (juce::Colours::white.withAlpha (0.15f));
            g.drawVerticalLine ((int) x (f), 0.0f, h);
        }
        // live spectra, then faded voice markers on top
        if (dryButton.getToggleState())
            drawSpectrum (g, dryDb, juce::Colours::skyblue);
        drawSpectrum (g, wetDb, juce::Colours::orange);

        g.setColour (juce::Colours::orange.withAlpha (voiceAlpha));
        for (int v = 0; v < Brain::slots; ++v)
        {
            const float amp = brain.showAmp[v].load (std::memory_order_relaxed);
            if (amp < 0.001f) continue;                             // below -60 dB
            const float px = x (brain.showFreq[v].load (std::memory_order_relaxed));
            const float py = juce::jmap (20.0f * std::log10 (amp), -60.0f, 0.0f, h - 6.0f, 6.0f);
            g.drawLine (px, h, px, py, 1.5f);
            g.fillEllipse (px - 4, py - 4, 8, 8);
        }

        g.setColour (juce::Colours::grey);
        for (auto [f, label] : { std::pair { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
            g.drawText (label, (int) x (f) - 20, (int) h - 16, 40, 14, juce::Justification::centred);
    }

private:
    static constexpr int fftSize = Brain::scopeSize, bins = fftSize / 2 + 1;
    static constexpr float voiceAlpha = 0.25f;          // stems and dots: 1.0 = solid
    using Levels = std::array<float, bins>;
    using Buffer = std::array<std::atomic<float>, fftSize>;

    // turn the latest samples into a level in dB for each FFT bin
    void analyse (const Buffer& data, Levels& levels)
    {
        std::array<float, 2 * fftSize> work {};
        const int oldest = brain.scopePos.load();
        for (int i = 0; i < fftSize; ++i)
        {
            const float window = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) fftSize);
            work[(size_t) i] = window * data[(size_t) ((oldest + i) % fftSize)].load();
        }
        fft.performFrequencyOnlyForwardTransform (work.data(), true);

        for (int k = 0; k < bins; ++k)
        {
            // same scale as the dots: a full-volume sine reads 0 dB
            const float db = juce::Decibels::gainToDecibels (work[(size_t) k] * 4.0f / (float) fftSize, -100.0f);
            levels[(size_t) k] = juce::jmax (db, levels[(size_t) k] - 3.0f);   // jump up, fall gently
        }
    }

    void drawSpectrum (juce::Graphics& g, const Levels& levels, juce::Colour colour)
    {
        float alpha_ratio = 1;
        float max_level = *std::max_element (levels.begin(), levels.end());
        if (max_level <= -30.0f){
            alpha_ratio =  2 + max_level/30.0f;
        }
        if (*std::max_element (levels.begin(), levels.end()) <= -60.0f) return;
        const double rate = processor.getSampleRate();
        if (rate <= 0.0) return;

        const float w = (float) getWidth(), h = (float) getHeight();
        auto binAt = [&] (float px) { return 20.0f * std::pow (1000.0f, px / w) * (float) (fftSize / rate); };

        juce::Path line;
        for (int px = 0; px < getWidth(); ++px)
        {
            const float from = juce::jlimit (0.0f, (float) (bins - 2), binAt ((float) px));
            const float to   = juce::jlimit (0.0f, (float) (bins - 2), binAt ((float) px + 1.0f));

            // low notes: blend between two bins. High notes: take the loudest bin in the pixel.
            const int k = (int) from;
            float db = juce::jmap (from - (float) k, levels[(size_t) k], levels[(size_t) k + 1]);
            for (int j = k + 1; j <= (int) to; ++j)
                db = juce::jmax (db, levels[(size_t) j]);

            const float y = juce::jmap (juce::jlimit (-60.0f, 0.0f, db), -60.0f, 0.0f, h - 6.0f, 6.0f);
            if (px == 0) line.startNewSubPath (0.0f, y);
            else         line.lineTo ((float) px, y);
        }

        juce::Path fill (line);
        fill.lineTo (w, h);
        fill.lineTo (0.0f, h);
        fill.closeSubPath();
        g.setColour (colour.withAlpha (0.15f * alpha_ratio));
        g.fillPath (fill);
        g.setColour (colour.withAlpha (alpha_ratio));
        g.strokePath (line, juce::PathStrokeType (1.5f));
    }

    void timerCallback() override
    {
        analyse (brain.scopeWet, wetDb);
        analyse (brain.scopeDry, dryDb);
        repaint();
    }

    Brain& brain;
    juce::AudioProcessorValueTreeState& state;
    juce::AudioProcessor& processor;
    juce::dsp::FFT fft { Brain::order };
    Levels wetDb {}, dryDb {};
    juce::ToggleButton dryButton { "Show dry" };
};

// One control per parameter, so new parameters appear automatically.
class BrainEditor : public juce::AudioProcessorEditor, private juce::Timer
{
    using APVTS = juce::AudioProcessorValueTreeState;
public:
    BrainEditor (juce::AudioProcessor& proc, APVTS& s, Brain& brain)
        : AudioProcessorEditor (proc), state (s), engine (brain), view (brain, s, proc)
    {
        addAndMakeVisible (view);
        addAndMakeVisible (syncButton);
        syncButton.setClickingTogglesState (true);
        syncButton.setColour (juce::TextButton::buttonOnColourId, juce::Colours::orange);
        syncAttachment = std::make_unique<APVTS::ButtonAttachment> (s, "sync", syncButton);
        startTimerHz (20);

        for (auto* base : proc.getParameters())
        {
            auto* param = dynamic_cast<juce::RangedAudioParameter*> (base);
            if (param == nullptr) continue;
            const auto id = param->getParameterID();
            if (id == "sync") continue;          // has its own button
            auto* label = labels.add (new juce::Label ({}, param->getName (32)));
            label->setJustificationType (juce::Justification::centred);
            addAndMakeVisible (label);

            if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param))
            {
                auto* box = new juce::ComboBox();
                box->addItemList (choice->choices, 1);
                controls.add (box);
                combos.add (new APVTS::ComboBoxAttachment (s, id, *box));
                if (id == "multdiv")             // picking another multiplier ends sync
                    box->onChange = [this, box] { if (box->getSelectedItemIndex() != 3) endSync(); };
            }
            else if (dynamic_cast<juce::AudioParameterBool*> (param) != nullptr)
            {
                auto* button = new juce::ToggleButton ("On");
                controls.add (button);
                buttons.add (new APVTS::ButtonAttachment (s, id, *button));
            }
            else
            {
                auto* knob = new juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag,
                                               juce::Slider::TextBoxBelow);
                controls.add (knob);
                sliders.add (new APVTS::SliderAttachment (s, id, *knob));
                if (id == "slice")               // only the user triggers this, not our updates
                    knob->onDragStart = [this] { endSync(); };
                if (dynamic_cast<juce::AudioParameterInt*> (param) == nullptr)
                {
                    knob->textFromValueFunction = [] (double v) { return juce::String (v, 2); };
                    knob->updateText();
                }
            }
            addAndMakeVisible (controls.getLast());
        }
        setSize (900, 800); 
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff101418)); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10);
        view.setBounds (area.removeFromTop (320));
        syncButton.setBounds (view.getRight() - 110, view.getY() + 8, 100, 24);
        const int columns = 8, rows = (controls.size() + columns - 1) / columns;
        const int w = area.getWidth() / columns, h = area.getHeight() / juce::jmax (1, rows);
        for (int i = 0; i < controls.size(); ++i)
        {
            juce::Rectangle<int> cell (area.getX() + (i % columns) * w, area.getY() + (i / columns) * h, w, h);
            labels[i]->setBounds (cell.removeFromTop (20));
            auto* c = controls[i];
            if (dynamic_cast<juce::Slider*> (c) != nullptr)         c->setBounds (cell.reduced (4));
            else                                                    c->setBounds (cell.withSizeKeepingCentre (w - 16, 24));
        }
    }

private:
    void set (const char* id, float value)
    {
        auto* param = state.getParameter (id);
        const float target = param->convertTo0to1 (value);
        if (std::abs (param->getValue() - target) > 1.0e-4f)
            param->setValueNotifyingHost (target);
    }

    void endSync() { set ("sync", 0.0f); }

    void timerCallback() override        // show the synced values on the controls
    {
        const float ms = engine.syncedMs.load();
        if (ms <= 0.0f || *state.getRawParameterValue ("sync") < 0.5f) return;
        set ("slice", ms);
        set ("multdiv", 3);              // x1
    }

    APVTS& state;
    Brain& engine;
    VoiceView view;
    juce::TextButton syncButton { "Sync tempo" };
    juce::ToggleButton dryButton { "Show dry" };
    std::unique_ptr<APVTS::ButtonAttachment> syncAttachment;
    juce::OwnedArray<juce::Label> labels;
    juce::OwnedArray<juce::Component> controls;
    juce::OwnedArray<APVTS::SliderAttachment> sliders;     // destroyed before their controls
    juce::OwnedArray<APVTS::ButtonAttachment> buttons;
    juce::OwnedArray<APVTS::ComboBoxAttachment> combos;
};