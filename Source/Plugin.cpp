#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include "Engine.h"

using APVTS = juce::AudioProcessorValueTreeState;
static const char* knobId[9]   = { "sweet","humanize","drift","vibrato","transition","formant","modern","mix","output" };
static const char* knobName[9] = { "SWEET TUNING","HUMANIZE","PITCH DRIFT","VIBRATO","TRANSITION","FORMANT","MODERN TUNE","MIX","OUTPUT" };
static const float knobDef[9]  = { 65, 80, 45, 70, 60, 75, 30, 85, 0 };
static const juce::Colour gold(0xffe8b84a);

class Processor : public juce::AudioProcessor {
public:
    APVTS state { *this, nullptr, "STATE", layout() };
    std::atomic<float> inPeak { 0 }, outPeak { 0 };

    Processor() : AudioProcessor(BusesProperties()
        .withInput("Input", juce::AudioChannelSet::stereo(), true)
        .withOutput("Output", juce::AudioChannelSet::stereo(), true)) {}

    static APVTS::ParameterLayout layout() {
        APVTS::ParameterLayout l;
        for (int i = 0; i < 9; ++i)
            l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { knobId[i], 1 }, knobName[i],
                juce::NormalisableRange<float>(i == 8 ? -24.f : 0.f, i == 8 ? 12.f : 100.f, i == 8 ? 0.1f : 1.f), knobDef[i]));
        l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { "key", 1 }, "Key",
            juce::StringArray { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" }, 0));
        l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { "scale", 1 }, "Scale",
            juce::StringArray { "Chromatic","Major","Minor","Harmonic Minor" }, 0));
        l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { "mode", 1 }, "Mode",
            juce::StringArray { "Adoration","Ballad","Bolero" }, 0));
        l.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { "power", 1 }, "Power", true));
        l.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { "bypass", 1 }, "Bypass", false));
        return l;
    }
    float v(const char* id) const { return state.getRawParameterValue(id)->load(); }

    void prepareToPlay(double sr, int) override {
        engine.prepare(sr); setLatencySamples(engine.getLatency());
        blend.reset(sr, 0.02); gain.reset(sr, 0.02);
        blend.setCurrentAndTargetValue(v("mix") / 100.f); gain.setCurrentAndTargetValue(1.f);
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& b) const override {
        auto i = b.getMainInputChannelSet(), o = b.getMainOutputChannelSet();
        return (o == juce::AudioChannelSet::mono() || o == juce::AudioChannelSet::stereo())
            && (i == o || i == juce::AudioChannelSet::mono());
    }
    void processBlock(juce::AudioBuffer<float>& buf, juce::MidiBuffer&) override {
        juce::ScopedNoDenormals noDenormals;
        auto& p = engine.p;
        p.sweet = v("sweet") / 100; p.humanize = v("humanize") / 100; p.drift = v("drift") / 100;
        p.vibrato = v("vibrato") / 100; p.transition = v("transition") / 100;
        p.formant = v("formant") / 100; p.modern = v("modern") / 100;
        p.key = (int) v("key"); p.scale = (int) v("scale"); p.mode = (int) v("mode");
        const bool active = v("power") > 0.5f && v("bypass") < 0.5f;
        blend.setTargetValue(active ? v("mix") / 100.f : 0.f);
        gain.setTargetValue(active ? juce::Decibels::decibelsToGain(v("output")) : 1.f);
        const int ins = getTotalNumInputChannels(), outs = getTotalNumOutputChannels();
        float ip = 0, op = 0;
        for (int n = 0; n < buf.getNumSamples(); ++n) {
            float x = buf.getSample(0, n);
            if (ins > 1) x = 0.5f * (x + buf.getSample(1, n));
            float dry; const float wet = engine.process(x, dry);
            const float m = blend.getNextValue();
            const float y = (dry + (wet - dry) * m) * gain.getNextValue();
            ip = juce::jmax(ip, std::abs(x)); op = juce::jmax(op, std::abs(y));
            for (int c = 0; c < outs; ++c) buf.setSample(c, n, y);
        }
        inPeak = juce::jmax(inPeak.load(), ip); outPeak = juce::jmax(outPeak.load(), op);
    }
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "VOX TUNER R.R."; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.1; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& d) override {
        if (auto xml = state.copyState().createXml()) copyXmlToBinary(*xml, d);
    }
    void setStateInformation(const void* d, int size) override {
        if (auto xml = getXmlFromBinary(d, size)) state.replaceState(juce::ValueTree::fromXml(*xml));
    }
private:
    Engine engine;
    juce::SmoothedValue<float> blend, gain;
};

struct Look : juce::LookAndFeel_V4 {
    Look() {
        setColour(juce::Slider::textBoxTextColourId, juce::Colours::white);
        setColour(juce::TextButton::buttonColourId, juce::Colour(0xff26262a));
        setColour(juce::TextButton::buttonOnColourId, gold);
        setColour(juce::TextButton::textColourOnId, juce::Colours::black);
        setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff26262a));
    }
    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override {
        auto c = juce::Rectangle<float>((float) x, (float) y, (float) w, (float) h).getCentre();
        const float r = juce::jmin(w, h) * 0.5f - 4, a = a0 + pos * (a1 - a0);
        juce::Path arc; arc.addCentredArc(c.x, c.y, r, r, 0, a0, a, true);
        g.setColour(gold); g.strokePath(arc, juce::PathStrokeType(3.f));
        g.setGradientFill({ juce::Colour(0xffb8b2a8), c.x, c.y - r, juce::Colour(0xff35332f), c.x, c.y + r, false });
        g.fillEllipse(c.x - r + 6, c.y - r + 6, (r - 6) * 2, (r - 6) * 2);
        g.setColour(gold);
        g.drawLine({ c.getPointOnCircumference(r * 0.3f, a), c.getPointOnCircumference(r - 8, a) }, 3.f);
    }
};

// Panel de tamano fijo; el editor lo escala al redimensionar
class Panel : public juce::Component, private juce::Timer {
public:
    explicit Panel(Processor& pr) : proc(pr) {
        setLookAndFeel(&look);
        for (int i = 0; i < 9; ++i) {
            auto& k = knob[i];
            k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 20);
            addAndMakeVisible(k);
            knobLink[i] = std::make_unique<APVTS::SliderAttachment>(proc.state, knobId[i], k);
            k.textFromValueFunction = [i](double x) { return i == 8 ? juce::String(x, 1) + " dB" : juce::String((int) x) + " %"; };
            k.updateText();
            k.setDoubleClickReturnValue(true, knobDef[i]);
            k.setBounds(i < 5 ? 100 + i * 104 : 152 + (i - 5) * 104, i < 5 ? 110 : 250, 100, 100);
        }
        const char* names[5] = { "POWER","BYPASS","ADORATION","BALLAD","BOLERO" };
        for (int i = 0; i < 5; ++i) {
            button[i].setButtonText(names[i]);
            button[i].setBounds(24 + i * 136 + (i > 1 ? 8 : 0), 440, 122, 44);
            addAndMakeVisible(button[i]);
        }
        for (int i = 0; i < 2; ++i) {
            button[i].setClickingTogglesState(true);
            toggle[i] = std::make_unique<APVTS::ButtonAttachment>(proc.state, i ? "bypass" : "power", button[i]);
        }
        for (int i = 0; i < 3; ++i) button[2 + i].onClick = [this, i] {
            auto* m = proc.state.getParameter("mode");
            m->setValueNotifyingHost(m->convertTo0to1((float) i));
        };
        const char* ids[2] = { "key", "scale" };
        for (int i = 0; i < 2; ++i) {
            box[i].addItemList(proc.state.getParameter(ids[i])->getAllValueStrings(), 1);
            addAndMakeVisible(box[i]);
            boxLink[i] = std::make_unique<APVTS::ComboBoxAttachment>(proc.state, ids[i], box[i]);
        }
        box[0].setBounds(230, 385, 100, 30); box[1].setBounds(420, 385, 180, 30);
        setSize(720, 500);
        startTimerHz(30);
    }
    ~Panel() override { setLookAndFeel(nullptr); }

    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xff151517));
        g.setColour(gold); g.drawRoundedRectangle(6, 6, 708, 488, 10, 1.5f);
        g.setFont(juce::Font(juce::FontOptions(36.f, juce::Font::bold)));
        g.drawText("VOX TUNER R.R.", 0, 14, 720, 40, juce::Justification::centred);
        g.setFont(juce::Font(juce::FontOptions(13.f)));
        g.drawText("HUMAN VOCAL TUNING", 0, 54, 720, 20, juce::Justification::centred);
        g.setColour(juce::Colours::white);
        for (int i = 0; i < 9; ++i)
            g.drawText(knobName[i], knob[i].getX(), knob[i].getY() - 18, 100, 16, juce::Justification::centred);
        g.drawText("KEY", 180, 385, 45, 30, juce::Justification::centred);
        g.drawText("SCALE", 355, 385, 60, 30, juce::Justification::centred);
        meter(g, 24, "INPUT", inLevel); meter(g, 660, "OUTPUT", outLevel);
    }
private:
    void meter(juce::Graphics& g, int x, const char* name, float level) {
        g.setColour(juce::Colours::white);
        g.drawText(name, x - 12, 90, 60, 18, juce::Justification::centred);
        const float db = juce::Decibels::gainToDecibels(level, -48.f);
        for (int i = 0; i < 24; ++i) {
            const float at = -48.f + i * 2.f;
            auto c = i > 20 ? juce::Colours::red : i > 15 ? juce::Colours::yellow : juce::Colours::limegreen;
            g.setColour(db > at ? c : c.withAlpha(0.15f));
            g.fillRect(x + 6, 346 - i * 10, 24, 7);
        }
    }
    void timerCallback() override {
        inLevel = juce::jmax(proc.inPeak.exchange(0), inLevel * 0.85f);
        outLevel = juce::jmax(proc.outPeak.exchange(0), outLevel * 0.85f);
        for (int i = 0; i < 3; ++i) button[2 + i].setToggleState((int) proc.v("mode") == i, juce::dontSendNotification);
        repaint();
    }
    Processor& proc; Look look;
    float inLevel = 0, outLevel = 0;
    juce::Slider knob[9]; juce::TextButton button[5]; juce::ComboBox box[2];
    std::unique_ptr<APVTS::SliderAttachment> knobLink[9];
    std::unique_ptr<APVTS::ButtonAttachment> toggle[2];
    std::unique_ptr<APVTS::ComboBoxAttachment> boxLink[2];
};

class Editor : public juce::AudioProcessorEditor {
public:
    explicit Editor(Processor& p) : AudioProcessorEditor(p), proc(p), panel(p) {
        addAndMakeVisible(panel);
        const int w = proc.state.state.getProperty("width", 720);
        setResizable(true, true);
        setResizeLimits(540, 375, 1440, 1000);
        getConstrainer()->setFixedAspectRatio(1.44);
        setSize(w, juce::roundToInt(w / 1.44));
    }
    void resized() override {
        panel.setTransform(juce::AffineTransform::scale(getWidth() / 720.f));
        proc.state.state.setProperty("width", getWidth(), nullptr);
    }
private:
    Processor& proc; Panel panel;
};

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
