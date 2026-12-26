#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Brain.h"

// Dots are voices: left to right is pitch (log), height is loudness (dB).
class VoiceView : public juce::Component, private juce::Timer
{
public:
    VoiceView (Brain& b, juce::AudioProcessorValueTreeState& s) : brain (b), state (s) { startTimerHz (30); }

    void paint (juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat().reduced (20.0f);
        const float w = (float) getWidth(), h = (float) getHeight();
        auto x = [w] (float f) { return w * std::log (juce::jlimit (20.0f, 20000.0f, f) / 20.0f) / std::log (1000.0f); };
        g.fillAll (juce::Colour (0xff101418));

        const float cf = *state.getRawParameterValue ("cf"), bw = *state.getRawParameterValue ("bw");
        const bool notch = *state.getRawParameterValue ("notch") > 0.5f;
        const float lo = x (cf * std::pow (2.0f, -bw / 2)), hi = x (cf * std::pow (2.0f, bw / 2));
        g.setColour ((notch ? juce::Colours::red : juce::Colours::teal).withAlpha (0.25f));
        g.fillRect (lo, 0.0f, hi - lo, h);
        g.setColour (juce::Colours::orange);
        for (int v = 0; v < Brain::slots; ++v)
        {
            juce::Path curve;
            const float amp = brain.showAmp[v].load (std::memory_order_relaxed);
            if (amp < 0.001f) continue;                             // below -60 dB
            const float px = x (brain.showFreq[v].load (std::memory_order_relaxed));
            const float py = juce::jmap (20.0f * std::log10 (amp), -60.0f, 0.0f, h - 6.0f, 6.0f);
            // g.drawLine (px, h, px, py, 1.5f);
            g.setColour (juce::Colour (0xcca8c7bf));
            curve.startNewSubPath(px, h);
            curve.quadraticTo(px - 10, h, px, py);
            g.setColour (juce::Colours::orange);
            g.fillEllipse (px - 4, py - 4, 8, 8);
        }

        g.setColour (juce::Colours::grey);
        for (auto [f, label] : { std::pair { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
            g.drawText (label, (int) x (f) - 20, (int) h - 16, 40, 14, juce::Justification::centred);
    }

private:
    void timerCallback() override { repaint(); }
    Brain& brain;
    juce::AudioProcessorValueTreeState& state;
};

// One control per parameter, so new parameters appear automatically.
class BrainEditor : public juce::AudioProcessorEditor
{
    using APVTS = juce::AudioProcessorValueTreeState;
public:
    BrainEditor (juce::AudioProcessor& proc, APVTS& s, Brain& brain)
        : AudioProcessorEditor (proc), view (brain, s)
    {
        addAndMakeVisible (view);
        for (auto* base : proc.getParameters())
        {
            auto* param = dynamic_cast<juce::RangedAudioParameter*> (base);
            if (param == nullptr) continue;
            const auto id = param->getParameterID();
            auto* label = labels.add (new juce::Label ({}, param->getName (32)));
            label->setJustificationType (juce::Justification::centred);
            addAndMakeVisible (label);

            if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param))
            {
                auto* box = new juce::ComboBox();
                box->addItemList (choice->choices, 1);
                controls.add (box);
                combos.add (new APVTS::ComboBoxAttachment (s, id, *box));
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
                knob->setNumDecimalPlacesToDisplay (2);
            }
            addAndMakeVisible (controls.getLast());
        }
        setSize (900, 700);
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff1c2228)); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10);
        view.setBounds (area.removeFromTop (220));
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
    VoiceView view;
    juce::OwnedArray<juce::Label> labels;
    juce::OwnedArray<juce::Component> controls;
    juce::OwnedArray<APVTS::SliderAttachment> sliders;     // destroyed before their controls
    juce::OwnedArray<APVTS::ButtonAttachment> buttons;
    juce::OwnedArray<APVTS::ComboBoxAttachment> combos;
};
