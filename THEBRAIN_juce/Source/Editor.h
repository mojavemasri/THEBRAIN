#pragma once
#include "Config.h"
#include "VoiceView.h"
using APVTS = juce::AudioProcessorValueTreeState;

inline juce::Font mono (float h) { return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), h, juce::Font::plain)); }

struct Look : juce::LookAndFeel_V4
{
    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s) override
    {
        auto r = juce::Rectangle<int> (x, y, w, h).toFloat().withSizeKeepingCentre ((float) juce::jmin (w, h), (float) juce::jmin (w, h));
        g.setColour (s.findColour (juce::Slider::rotarySliderFillColourId));
        g.fillEllipse (r);
        const auto dot = r.getCentre().getPointOnCircumference (r.getWidth() * 0.38f, start + pos * (end - start));
        g.setColour (juce::Colours::black);
        g.fillEllipse (juce::Rectangle<float> (4, 4).withCentre (dot));
    }
    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& c, bool over, bool) override
    {
        g.setColour (over ? c.brighter (0.1f) : c);
        g.fillRect (b.getLocalBounds());
    }
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return mono (juce::jmin (15.0f, (float) h * 0.6f)); }
    juce::Font getComboBoxFont (juce::ComboBox&) override { return mono (11.0f); }
};

struct Gif : juce::Component
{
    juce::Image strip;
    int frame = 0;
    void load (const void* data, int size) { strip = juce::ImageFileFormat::loadFrom (data, (size_t) size); }
    void step() { frame = (frame + 1) % juce::jmax (1, strip.getHeight() / 160); repaint(); }
    void paint (juce::Graphics& g) override
    {
        g.drawImage (strip, 0, 0, getWidth(), getHeight(), 0, frame * 160, 200, 160);
    }
};

struct EnvelopeGraph : juce::Component
{
    APVTS& state;
    juce::Colour fill, line;
    explicit EnvelopeGraph (APVTS& s) : state (s) {}
    void paint (juce::Graphics& g) override
    {
        auto v = [this] (const char* id) { return state.getRawParameterValue (id)->load(); };
        g.fillAll (fill);
        const float w = (float) getWidth() - 12, h = (float) getHeight() - 30, base = (float) getHeight() - 8;
        // square root keeps short times visible; each stage gets up to 30% of the width
        const float a = 6 + w * 0.3f * std::sqrt (v ("attack") / 2), d = a + w * 0.3f * std::sqrt (v ("decay") / 5);
        const float held = d + w * 0.1f, r = held + w * 0.3f * std::sqrt (v ("release") / 5), s = base - h * v ("sustain");
        juce::Path p;
        p.startNewSubPath (6, base); p.lineTo (a, base - h); p.lineTo (d, s); p.lineTo (held, s); p.lineTo (r, base);
        g.setColour (line);
        g.strokePath (p, juce::PathStrokeType (1.2f));
    }
};

// Everything is placed in mockup coordinates (710 x 379); the editor scales it.
class Canvas : public juce::Component, private juce::Timer
{
public:
    Canvas (juce::AudioProcessor& proc, APVTS& s, Brain& b) : state (s), brain (b), view (b, s, proc), graph (s)
    {
        setLookAndFeel (&look);
        themes = loadConfigs (".theme.yaml");
        presets = loadConfigs (".preset.yaml");
        addAndMakeVisible (view);
        addAndMakeVisible (graph);
        live.load (BinaryData::live_jpg, BinaryData::live_jpgSize);
        left.load (BinaryData::left_jpg, BinaryData::left_jpgSize);
        centre.load (BinaryData::centre_jpg, BinaryData::centre_jpgSize);
        right.load (BinaryData::right_jpg, BinaryData::right_jpgSize);
        for (auto* gif : { &live, &left, &centre, &right }) addChildComponent (gif);

        knob ("octave", "octave", 19, 209, 24);        knob ("tune", "fine", 57, 209, 24);
        knob ("slice", "slice", 155, 209, 24, true);   knob ("multdiv", "mult", 214, 209, 24, true);
        knob ("low", "low", 155, 319, 24, true);       knob ("high", "high", 214, 319, 24, true);
        knob ("voices", "voices", 410, 206, 24, true); knob ("blur", "blur", 449, 206, 24, true);
        knob ("glide", "glide", 486, 206, 24, true);   knob ("fb", "feedback", 431, 253, 24, true);
        knob ("drive", "drive", 472, 253, 24, true);
        knob ("mix", "dry/wet", 584, 100, 48);         knob ("out", "output", 648, 100, 48);
        int i = 0;
        const char* shortNames[] { "atk", "dec", "sus", "rel", "trig" };
        for (auto* id : { "attack", "decay", "sustain", "release", "thresh" })
        {
            knob (id, shortNames[i], 568 + 27 * i, 338, 22);
            ++i;
        }

        combo ("division", { 145, 284, 68, 14 }, true); combo ("wave", { 422, 347, 84, 17 }, false);
        notchButton = toggle ("notch", { 189, 336, 21, 9 }, "notch", "notch", true);
        toggle ("xfade", { 440, 310, 48, 16 }, "On", "Off", true);
        sync = toggle ("sync", { 219, 285, 20, 10 }, "sync", "sync", true);
        freeze = toggle ("freeze", { 595, 53, 95, 24 }, "unfreeze", "freeze", false);
        toggle ("envon", { 565, 208, 63, 16 }, "envelope on", "envelope off", false);
        toggle ("sidechain", { 635, 208, 68, 16 }, "sidechain on", "sidechain off", false);
        trigger = toggle ("trigger", { 577, 244, 39, 11 }, "trigger", "trigger", false);

        for (auto* c : { (juce::Component*) &dry, (juce::Component*) &themeBox, (juce::Component*) &presetButton })
            addAndMakeVisible (c);
        dry.setClickingTogglesState (true);
        dry.onClick = [this] { view.showDry = dry.getToggleState(); applyTheme(); };
        for (size_t t = 0; t < themes.size(); ++t) themeBox.addItem (themes[t]["name"], (int) t + 1);
        themeBox.onChange = [this] { state.state.setProperty ("theme", themeBox.getText(), nullptr); applyTheme(); };
        presetButton.onClick = [this] { showPresets(); };

        view.setBounds (0, 0, 566, 165);      graph.setBounds (571, 240, 130, 93);
        live.setBounds (281, 260, 104, 80);   left.setBounds (123, 272, 105, 80);
        centre.setBounds (256, 269, 173, 97); right.setBounds (449, 248, 104, 104);
        dry.setBounds (12, 310, 83, 13);      themeBox.setBounds (2, 343, 108, 16);
        presetButton.setBounds (584, 9, 120, 29);

        themeBox.setSelectedItemIndex (0, juce::dontSendNotification);
        for (size_t t = 0; t < themes.size(); ++t)
            if (themes[t]["name"] == state.state.getProperty ("theme").toString())
                themeBox.setSelectedItemIndex ((int) t, juce::dontSendNotification);
        setSize (710, 379);
        applyTheme();
        startTimerHz (12);
    }
    ~Canvas() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour ("background"));
        juce::Path blob;    // the brain-shaped title badge
        blob.startNewSubPath (282, 170);
        for (auto [px, py] : { std::pair { 345, 170 }, { 381, 185 }, { 403, 213 }, { 382, 221 }, { 392, 238 },
                               { 357, 232 }, { 340, 249 }, { 317, 250 }, { 305, 232 }, { 266, 232 }, { 253, 214 } })
            blob.lineTo ((float) px, (float) py);
        blob.closeSubPath();
        g.setColour (colour ("logo"));
        g.fillPath (blob);

        g.setColour (colour ("logo_text"));
        text (g, "THE BRAIN", 328, 205, 21);
        text (g, "spectral\nre-synthesizer", 328, 224, 8);
        g.setColour (colour ("main"));
        text (g, "tune", 52, 188, 21);
        text (g, "view", 52, 288, 21);
        text (g, "theme", 52, 334, 9);
        text (g, "envelope", 634, 188, 21);
        if (frozen)
        {
            text (g, "BRAIN\nFREEZE!", 175, 201, 19);
            text (g, "resynth", 461, 184, 21);
            text (g, "waveform", 464, 208, 9);
        }
        else
        {
            text (g, "waveform", 464, 338, 9);
            text (g, "analyze", 193, 188, 21);
            text (g, "resynth", 461, 184, 21);
            text (g, "tempo sync", 193, 273, 9);
            text (g, "filter", 198, 312, 9);
            text (g, "crossfade", 464, 301, 9);
            text (g, "beware high frequency\nbrain activity", 333, 353, 8);
        }
    }

private:
    struct Knob : juce::Slider { juce::String name; bool analysis = false; };

    static void text (juce::Graphics& g, const juce::String& t, int cx, int cy, float size)
    {
        g.setFont (mono (size));
        g.drawFittedText (t, cx - 90, cy - 25, 180, 50, juce::Justification::centred, 2);
    }

    juce::Colour colour (const char* key) const
    {
        const auto i = (size_t) juce::jmax (0, themeBox.getSelectedItemIndex());
        return juce::Colour::fromString ("ff" + themes[i][key]);
    }

    // small knobs: name above, value below; other knobs: name below
    void knob (const char* id, const char* name, int x, int y, int d, bool hideWhenFrozen = false)
    {
        auto* k = knobs.add (new Knob());
        k->name = name;
        k->analysis = hideWhenFrozen;
        k->setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        k->setBounds (x, y, d, d);
        addAndMakeVisible (k);
        sliderLinks.add (new APVTS::SliderAttachment (state, id, *k));

        auto* param = state.getParameter (id);
        const juce::String key (id);
        k->textFromValueFunction = [param, key] (double v) -> juce::String
        {
            if (key == "low" || key == "high") return v < 1000 ? juce::String (v, 0) + " Hz" : juce::String (v / 1000, 2) + "k Hz";
            if (key == "slice") return juce::String (v, 2) + " ms";
            if (key == "tune")  return juce::String (v, 2) + " st";
            if (dynamic_cast<juce::AudioParameterFloat*> (param) != nullptr) return juce::String (v, 2);
            return param->getText (param->convertTo0to1 ((float) v), 16);
        };
        auto* name_ = labels.add (new juce::Label ({}, name));
        auto* value = labels.add (new juce::Label());
        const bool big = d > 30, envelope = y > 330;
        for (auto* l : { name_, value })
        {
            l->setJustificationType (juce::Justification::centred);
            l->setFont (mono (big ? 10.0f : envelope ? 7.0f : 8.0f));
            l->setMinimumHorizontalScale (0.8f);
            addChildComponent (l);
        }
        name_->setBounds (x - 14, (big || envelope) ? y + d + 1 : y - 13, d + 28, 12);
        if (envelope) name_->setBounds (x - 3, y + d + 1, d + 6, 12);
        value->setBounds (x - 14, y + d + 1, d + 28, 12);
        name_->setVisible (true);
        value->setVisible (! big && ! envelope);
        k->getProperties().set ("label", labels.size() - 2);
        k->onValueChange = [k, value] { value->setText (k->getTextFromValue (k->getValue()), juce::dontSendNotification); };
        k->onValueChange();
        if (big || envelope) k->setPopupDisplayEnabled (true, false, this);
        if (key == "slice" || key == "multdiv") k->onDragStart = [this] { set ("sync", 0); };
    }

    juce::TextButton* toggle (const char* id, juce::Rectangle<int> r, const char* on, const char* off, bool analysis)
    {
        auto* t = toggles.add (new juce::TextButton());
        t->getProperties().set ("on", on);
        t->getProperties().set ("off", off);
        t->getProperties().set ("analysis", analysis);
        t->setClickingTogglesState (true);
        t->setBounds (r);
        addAndMakeVisible (t);
        buttonLinks.add (new APVTS::ButtonAttachment (state, id, *t));
        return t;
    }

    void combo (const char* id, juce::Rectangle<int> r, bool analysis)
    {
        auto* c = combos.add (new juce::ComboBox());
        c->addItemList (dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (id))->choices, 1);
        c->setBounds (r);
        c->getProperties().set ("analysis", analysis);
        addAndMakeVisible (c);
        comboLinks.add (new APVTS::ComboBoxAttachment (state, id, *c));
    }

    void applyTheme()
    {
        const auto main = colour ("main"), on = colour ("on"), off = colour ("off");
        auto paintButton = [] (juce::TextButton& b, juce::Colour c)
        {
            b.setColour (juce::TextButton::buttonColourId, c);
            b.setColour (juce::TextButton::buttonOnColourId, c);
            const auto ink = c.getPerceivedBrightness() > 0.55f ? juce::Colours::black : juce::Colours::white;
            b.setColour (juce::TextButton::textColourOffId, ink);
            b.setColour (juce::TextButton::textColourOnId, ink);
        };
        for (auto* t : toggles)
        {
            const bool active = t->getToggleState();
            // notch and freeze swap colours compared with ordinary switches
            const bool lit = (t == notchButton || t == freeze) ? ! active : active;
            t->setButtonText (t->getProperties()[active ? "on" : "off"].toString());
            paintButton (*t, lit ? on : off);
        }
        dry.setButtonText (dry.getToggleState() ? "hide dry" : "show dry");
        paintButton (dry, dry.getToggleState() ? on : off);
        paintButton (presetButton, main.withAlpha (0.25f));
        presetButton.setColour (juce::TextButton::textColourOffId, main);
        for (auto* k : knobs) k->setColour (juce::Slider::rotarySliderFillColourId, main);
        for (auto* l : labels) l->setColour (juce::Label::textColourId, main);
        look.setColour (juce::ComboBox::backgroundColourId, off);
        look.setColour (juce::ComboBox::textColourId, juce::Colours::white);
        look.setColour (juce::ComboBox::outlineColourId, off);
        view.gridColour = colour ("grid_bg"); view.excluded = off;
        view.dryColour = colour ("dry");      view.waveColour = colour ("wave");
        graph.fill = colour ("grid_bg");      graph.line = main;
        sendLookAndFeelChange();
        repaint();
    }

    void showPresets()
    {
        juce::PopupMenu menu;
        for (size_t i = 0; i < presets.size(); ++i) menu.addItem ((int) i + 1, presets[i]["name"]);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetButton),
            [safe = juce::Component::SafePointer<Canvas> (this)] (int choice)
            {
                if (safe == nullptr || choice == 0) return;
                for (auto* p : safe->state.processor.getParameters())   // start from defaults
                    p->setValueNotifyingHost (p->getDefaultValue());
                const auto& preset = safe->presets[(size_t) choice - 1];
                for (const auto& key : preset.getAllKeys())
                    if (auto* p = safe->state.getParameter (key))
                    {
                        const auto v = preset[key];
                        p->setValueNotifyingHost (v.containsOnly ("-.0123456789") ? p->convertTo0to1 (v.getFloatValue())
                                                                                  : p->getValueForText (v));
                    }
            });
    }

    void set (const char* id, float value)
    {
        auto* p = state.getParameter (id);
        const float target = p->convertTo0to1 (value);
        if (std::abs (p->getValue() - target) > 1.0e-4f) p->setValueNotifyingHost (target);
    }

    void timerCallback() override
    {
        if (brain.syncedMs.load() > 0 && sync->getToggleState()) { set ("slice", brain.syncedMs.load()); set ("multdiv", 3); }

        frozen = freeze->getToggleState();
        for (auto* k : knobs)
        {
            const bool show = ! (frozen && k->analysis);
            const int label = k->getProperties()["label"];
            k->setVisible (show);
            labels[label]->setVisible (show);
            labels[label + 1]->setVisible (show && k->getWidth() <= 30 && k->getY() < 330);
        }
        for (auto* t : toggles) if (t->getProperties()["analysis"]) t->setVisible (! frozen);
        for (auto* c : combos)  if (c->getProperties()["analysis"]) c->setVisible (! frozen);
        live.setVisible (! frozen);
        for (auto* c : combos) if (! c->getProperties()["analysis"]) c->setTopLeftPosition (422, frozen ? 217 : 347);
        for (auto* gif : { &left, &centre, &right }) gif->setVisible (frozen);
        for (auto* gif : { &live, &left, &centre, &right }) gif->step();
        graph.repaint();

        juce::String now (frozen ? "f" : "-");      // restyle only when a switch changes
        for (auto* t : toggles) now << (t->getToggleState() ? '1' : '0');
        if (now != lastSwitches) { lastSwitches = now; applyTheme(); }
    }

    APVTS& state;
    Brain& brain;
    Look look;
    VoiceView view;
    EnvelopeGraph graph;
    Gif live, left, centre, right;
    bool frozen = false;
    juce::String lastSwitches;
    std::vector<juce::StringPairArray> themes, presets;
    juce::TextButton dry, presetButton { "PRESETS" };
    juce::ComboBox themeBox;
    juce::OwnedArray<Knob> knobs;
    juce::OwnedArray<juce::Label> labels;
    juce::OwnedArray<juce::TextButton> toggles;
    juce::OwnedArray<juce::ComboBox> combos;
    juce::OwnedArray<APVTS::SliderAttachment> sliderLinks;
    juce::OwnedArray<APVTS::ButtonAttachment> buttonLinks;
    juce::OwnedArray<APVTS::ComboBoxAttachment> comboLinks;
    juce::TextButton *freeze = nullptr, *sync = nullptr, *notchButton = nullptr, *trigger = nullptr;
};

class BrainEditor : public juce::AudioProcessorEditor
{
public:
    BrainEditor (juce::AudioProcessor& proc, APVTS& s, Brain& brain) : AudioProcessorEditor (proc), canvas (proc, s, brain)
    {
        addAndMakeVisible (canvas);
        setResizable (true, true);
        setResizeLimits (710, 379, 1420, 758);
        getConstrainer()->setFixedAspectRatio (710.0 / 379.0);
        setSize (994, 531);
    }
    void resized() override { canvas.setTransform (juce::AffineTransform::scale ((float) getWidth() / 710.0f)); }

private:
    Canvas canvas;
};
