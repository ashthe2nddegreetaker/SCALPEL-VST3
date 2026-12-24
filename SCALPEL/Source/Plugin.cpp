#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include "Dsp.h"

using namespace scalpel;
using APVTS = juce::AudioProcessorValueTreeState;

static juce::String bandId(int b, const char* what) { return "b" + juce::String(b) + "_" + what; }

static APVTS::ParameterLayout makeLayout() {
    APVTS::ParameterLayout layout;
    auto toggle = [&](const juce::String& id, const juce::String& name, bool def) {
        layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id, 1 }, name, def));
    };
    auto value = [&](const juce::String& id, const juce::String& name, float lo, float hi, float def, float centre) {
        juce::NormalisableRange<float> range(lo, hi);
        if (centre > 0) range.setSkewForCentre(centre);
        layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { id, 1 }, name, range, def));
    };
    auto slope = [&](const juce::String& id, const juce::String& name, int def) {
        layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id, 1 }, name,
            juce::StringArray { "12 dB/oct", "24 dB/oct", "48 dB/oct", "Brickwall" }, def));
    };
    toggle("auto", "Auto", true);
    value("intensity", "Intensity", 0, 150, 100, 0);
    toggle("match", "Level match", true);
    toggle("delta", "Hear removed", false);
    toggle("bypass", "Bypass", false);
    toggle("hpOn", "High pass", true);
    value("hpFreq", "High pass freq", 20, 500, 40, 100);
    slope("hpSlope", "High pass slope", 1);
    toggle("lpOn", "Low pass", false);
    value("lpFreq", "Low pass freq", 2000, 20000, 18000, 7000);
    slope("lpSlope", "Low pass slope", 0);
    for (int b = 0; b < numBands; ++b) {
        const auto& i = bandInfo[b];
        const juce::String n = i.name;
        toggle(bandId(b, "on"), n + " on", true);
        value(bandId(b, "amt"), n + " auto amount", 0, 100, i.amount, 0);
        value(bandId(b, "gain"), n + " manual cut", 0, 18, 0, 0);
        value(bandId(b, "freq"), n + " manual freq", i.lo, i.hi, i.freq, 0);
    }
    return layout;
}

class ScalpelProcessor : public juce::AudioProcessor {
public:
    static constexpr int fftSize = 2048;
    APVTS params { *this, nullptr, "SCALPEL", makeLayout() };
    Engine engine;
    std::atomic<int> solo { -1 };
    std::array<std::atomic<float>, fftSize> scopeIn {}, scopeOut {};
    std::atomic<int> scopePos { 0 };

    ScalpelProcessor() : AudioProcessor(BusesProperties()
        .withInput("Input", juce::AudioChannelSet::stereo(), true)
        .withOutput("Output", juce::AudioChannelSet::stereo(), true)) {}

    float get(const juce::String& id) const { return params.getRawParameterValue(id)->load(); }

    Settings settings() const {
        Settings s;
        s.autoMode = get("auto") > 0.5f;      s.levelMatch = get("match") > 0.5f;
        s.delta = get("delta") > 0.5f;        s.bypass = get("bypass") > 0.5f;
        s.intensity = get("intensity");       s.solo = solo.load();
        s.hpOn = get("hpOn") > 0.5f;          s.lpOn = get("lpOn") > 0.5f;
        s.hpFreq = get("hpFreq");             s.lpFreq = get("lpFreq");
        s.hpSlope = (int) get("hpSlope");     s.lpSlope = (int) get("lpSlope");
        for (int b = 0; b < numBands; ++b)
            s.band[b] = { get(bandId(b, "on")) > 0.5f, get(bandId(b, "amt")), get(bandId(b, "gain")), get(bandId(b, "freq")) };
        return s;
    }

    void prepareToPlay(double sr, int) override { engine.prepare(sr); }
    void releaseResources() override {}

    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        const auto out = l.getMainOutputChannelSet();
        return out == l.getMainInputChannelSet()
            && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override {
        juce::ScopedNoDenormals noDenormals;
        const int n = buffer.getNumSamples();
        float* l = buffer.getWritePointer(0);
        float* r = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : nullptr;
        const auto s = settings();
        // process in small chunks so the pre-EQ signal can be kept for the analyser
        float before[256];
        for (int start = 0; start < n; start += 256) {
            const int len = juce::jmin(256, n - start);
            juce::FloatVectorOperations::copy(before, l + start, len);
            engine.process(l + start, r != nullptr ? r + start : nullptr, len, s);
            int pos = scopePos.load();
            for (int i = 0; i < len; ++i) {
                scopeIn[(size_t) pos] = before[i];
                scopeOut[(size_t) pos] = l[start + i];
                pos = (pos + 1) % fftSize;
            }
            scopePos = pos;
        }
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "SCALPEL"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    juce::AudioProcessorParameter* getBypassParameter() const override { return params.getParameter("bypass"); }

    void getStateInformation(juce::MemoryBlock& data) override {
        if (auto xml = params.copyState().createXml()) copyXmlToBinary(*xml, data);
    }
    void setStateInformation(const void* data, int size) override {
        if (auto xml = getXmlFromBinary(data, size))
            if (xml->hasTagName(params.state.getType()))
                params.replaceState(juce::ValueTree::fromXml(*xml));
    }
};

//==============================================================================
namespace colours {
    const juce::Colour bg { 0xff0a0818 }, panel { 0xff17132f }, line { 0xff37315f }, text { 0xfff4f2ff },
                       dim { 0xffaaa4cc }, cyan { 0xff7cf5ff }, pink { 0xffff5fd2 };
    const juce::Colour band[numBands] = { juce::Colour(0xff8b9cff), juce::Colour(0xffffb454), juce::Colour(0xffd7f75b),
                                          juce::Colour(0xffff8fe0), juce::Colour(0xffff7a7a), juce::Colour(0xff7cf5ff) };
}

class ScalpelEditor : public juce::AudioProcessorEditor, private juce::Timer {
    ScalpelProcessor& p;
    juce::LookAndFeel_V4 look;
    juce::TextButton autoButton, matchButton { "Level match" }, deltaButton { "Hear removed" },
                     bypassButton { "Bypass" }, hpButton { "High pass" }, lpButton { "Low pass" };
    juce::Slider intensity, hpFreq, lpFreq;
    juce::ComboBox hpSlope, lpSlope;
    juce::TextButton bandOn[numBands], soloButton[numBands];
    juce::Slider amount[numBands], gain[numBands];
    std::vector<std::unique_ptr<APVTS::SliderAttachment>> sliderLinks;
    std::vector<std::unique_ptr<APVTS::ButtonAttachment>> buttonLinks;
    std::vector<std::unique_ptr<APVTS::ComboBoxAttachment>> comboLinks;

    juce::dsp::FFT fft { 11 };
    juce::dsp::WindowingFunction<float> window { ScalpelProcessor::fftSize, juce::dsp::WindowingFunction<float>::hann };
    std::array<float, ScalpelProcessor::fftSize * 2> fftData {};
    std::array<float, 256> specIn {}, specOut {};
    int dragging = -1;

    const juce::Rectangle<float> graph { 20, 76, 1060, 336 };

    float xOf(double f) const { return graph.getX() + (float) (std::log10(f / 20.0) / 3.0) * graph.getWidth(); }
    double fOf(float x) const { return 20.0 * std::pow(1000.0, (double) ((x - graph.getX()) / graph.getWidth())); }
    float yOf(double dbGain) const { return graph.getY() + 60.0f - (float) dbGain * 13.0f; }   // +4 to -21 dB
    juce::Point<float> nodePos(int b) const { return { xOf(p.engine.freq[b].load()), yOf(-p.engine.cut[b].load()) }; }

    void setParam(const juce::String& id, float v) {
        if (auto* q = p.params.getParameter(id)) q->setValueNotifyingHost(q->convertTo0to1(v));
    }
    void gesture(const juce::String& id, bool begin) {
        if (auto* q = p.params.getParameter(id)) { if (begin) q->beginChangeGesture(); else q->endChangeGesture(); }
    }

    void addToggle(juce::TextButton& button, const juce::String& id, juce::Colour on) {
        button.setClickingTogglesState(true);
        button.setColour(juce::TextButton::buttonColourId, colours::panel);
        button.setColour(juce::TextButton::buttonOnColourId, on);
        button.setColour(juce::TextButton::textColourOnId, colours::bg);
        button.setColour(juce::TextButton::textColourOffId, colours::text);
        addAndMakeVisible(button);
        if (id.isNotEmpty())
            buttonLinks.push_back(std::make_unique<APVTS::ButtonAttachment>(p.params, id, button));
    }
    void addSlider(juce::Slider& s, const juce::String& id, juce::Colour c, const juce::String& suffix, int decimals) {
        s.setSliderStyle(juce::Slider::LinearHorizontal);
        s.setTextBoxStyle(juce::Slider::TextBoxRight, false, 62, 20);
        s.setColour(juce::Slider::trackColourId, c);
        s.setColour(juce::Slider::thumbColourId, c);
        s.setColour(juce::Slider::backgroundColourId, colours::line);
        s.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        addAndMakeVisible(s);
        sliderLinks.push_back(std::make_unique<APVTS::SliderAttachment>(p.params, id, s));
        s.textFromValueFunction = [suffix, decimals](double v) {
            return (decimals == 0 ? juce::String(juce::roundToInt(v)) : juce::String(v, decimals)) + suffix;
        };
        s.updateText();
    }

public:
    explicit ScalpelEditor(ScalpelProcessor& owner) : AudioProcessorEditor(owner), p(owner) {
        look.setColourScheme(juce::LookAndFeel_V4::getMidnightColourScheme());
        setLookAndFeel(&look);

        addToggle(bypassButton, "bypass", colours::text);
        addToggle(autoButton, "auto", colours::cyan);
        // Leaving auto keeps what auto found, as the starting point for manual work.
        autoButton.onClick = [this] {
            if (autoButton.getToggleState()) return;
            for (int b = 0; b < numBands; ++b) {
                setParam(bandId(b, "gain"), p.engine.cut[b].load());
                setParam(bandId(b, "freq"), p.engine.freq[b].load());
            }
        };
        addToggle(matchButton, "match", colours::text);
        addToggle(deltaButton, "delta", colours::pink);
        addToggle(hpButton, "hpOn", colours::cyan);
        addToggle(lpButton, "lpOn", colours::cyan);
        addSlider(intensity, "intensity", colours::pink, "%", 0);
        addSlider(hpFreq, "hpFreq", colours::cyan, " Hz", 0);
        addSlider(lpFreq, "lpFreq", colours::cyan, " Hz", 0);
        for (auto* c : { &hpSlope, &lpSlope }) {
            c->addItemList({ "12 dB/oct", "24 dB/oct", "48 dB/oct", "Brickwall" }, 1);
            addAndMakeVisible(*c);
        }
        comboLinks.push_back(std::make_unique<APVTS::ComboBoxAttachment>(p.params, "hpSlope", hpSlope));
        comboLinks.push_back(std::make_unique<APVTS::ComboBoxAttachment>(p.params, "lpSlope", lpSlope));

        for (int b = 0; b < numBands; ++b) {
            addToggle(bandOn[b], bandId(b, "on"), colours::band[b]);
            bandOn[b].setButtonText(bandInfo[b].name);
            addSlider(amount[b], bandId(b, "amt"), colours::band[b], "%", 0);
            addSlider(gain[b], bandId(b, "gain"), colours::band[b], " dB", 1);
            addToggle(soloButton[b], {}, colours::band[b]);
            soloButton[b].setButtonText("Solo area");
            soloButton[b].onClick = [this, b] {
                p.solo = soloButton[b].getToggleState() ? b : -1;
                for (int i = 0; i < numBands; ++i)
                    if (i != b) soloButton[i].setToggleState(false, juce::dontSendNotification);
            };
        }
        setSize(1100, 660);
        resized();
        timerCallback();
        startTimerHz(30);
    }

    ~ScalpelEditor() override {
        p.solo = -1;
        setLookAndFeel(nullptr);
    }

    void resized() override {
        bypassButton.setBounds(980, 20, 100, 36);
        const int cardW = 170, gap = 8;
        for (int b = 0; b < numBands; ++b) {
            const int x = 20 + b * (cardW + gap);
            bandOn[b].setBounds(x + 8, 430, cardW - 16, 30);
            amount[b].setBounds(x + 4, 496, cardW - 8, 26);
            gain[b].setBounds(x + 4, 496, cardW - 8, 26);
            soloButton[b].setBounds(x + 8, 530, cardW - 16, 28);
        }
        autoButton.setBounds(20, 574, 170, 36);
        intensity.setBounds(590, 578, 230, 28);
        matchButton.setBounds(840, 574, 115, 36);
        deltaButton.setBounds(965, 574, 115, 36);
        hpButton.setBounds(20, 618, 100, 30);
        hpFreq.setBounds(126, 620, 270, 26);
        hpSlope.setBounds(402, 618, 130, 30);
        lpButton.setBounds(568, 618, 100, 30);
        lpFreq.setBounds(674, 620, 270, 26);
        lpSlope.setBounds(950, 618, 130, 30);
    }

    void mouseDown(const juce::MouseEvent& e) override {
        dragging = -1;
        if (p.get("auto") > 0.5f) return;
        for (int b = 0; b < numBands; ++b)
            if (nodePos(b).getDistanceFrom(e.position) < 14) {
                dragging = b;
                gesture(bandId(b, "gain"), true);
                gesture(bandId(b, "freq"), true);
                break;
            }
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragging < 0) return;
        const auto& i = bandInfo[dragging];
        setParam(bandId(dragging, "freq"), juce::jlimit(i.lo, i.hi, (float) fOf(e.position.x)));
        setParam(bandId(dragging, "gain"), juce::jlimit(0.0f, 18.0f, (graph.getY() + 60.0f - e.position.y) / -13.0f));
    }
    void mouseUp(const juce::MouseEvent&) override {
        if (dragging < 0) return;
        gesture(bandId(dragging, "gain"), false);
        gesture(bandId(dragging, "freq"), false);
        dragging = -1;
    }

    void paint(juce::Graphics& g) override {
        const auto s = p.settings();
        const double sr = p.getSampleRate() > 0 ? p.getSampleRate() : 44100.0;
        g.fillAll(colours::bg);

        g.setColour(colours::text);
        g.setFont(juce::Font(juce::FontOptions(30.0f, juce::Font::bold)));
        g.drawText("SCALPEL", 20, 14, 200, 34, juce::Justification::left);
        g.setColour(colours::dim);
        g.setFont(juce::Font(juce::FontOptions(13.0f)));
        g.drawText("Auto surgical vocal EQ", 20, 48, 240, 18, juce::Justification::left);

        g.setColour(juce::Colour(0xff120f28));
        g.fillRoundedRectangle(graph, 14.0f);
        {
            juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion(graph.toNearestInt());
            for (int b = 0; b < numBands; ++b) {
                const float a = xOf(bandInfo[b].lo), z = xOf(bandInfo[b].hi);
                g.setColour(colours::band[b].withAlpha(p.solo.load() == b ? 0.25f : 0.07f));
                g.fillRect(a, graph.getY(), z - a, graph.getHeight());
                g.setColour(colours::band[b]);
                g.drawText(juce::String(bandInfo[b].name).toUpperCase(), (int) a - 10, (int) graph.getY() + 6, (int) (z - a) + 20, 16, juce::Justification::centred);
            }
            g.setColour(colours::line);
            for (int d = 0; d >= -18; d -= 6) g.drawHorizontalLine((int) yOf(d), graph.getX(), graph.getRight());

            drawSpectrum(g, specIn, colours::dim.withAlpha(0.25f));
            drawSpectrum(g, specOut, colours::pink.withAlpha(0.35f));

            // the exact response of the filters that are running
            Biquad bands[numBands];
            for (int b = 0; b < numBands; ++b)
                bands[b].set(b == 0 ? Biquad::lowShelf : Biquad::peak, sr, p.engine.freq[b].load(), bandInfo[b].q, -p.engine.cut[b].load());
            CutFilter hp, lp;
            hp.set(Biquad::highPass, sr, s.hpFreq, s.hpSlope);
            lp.set(Biquad::lowPass, sr, s.lpFreq, s.lpSlope);
            juce::Path curve;
            bool started = false;
            for (float x = graph.getX(); x <= graph.getRight(); x += 2.0f) {
                const double f = fOf(x);
                double m = 1;
                if (!s.bypass) {
                    for (auto& q : bands) m *= q.magnitude(f, sr);
                    if (s.hpOn) m *= hp.magnitude(f, sr);
                    if (s.lpOn) m *= lp.magnitude(f, sr);
                }
                const float y = juce::jmin(yOf(20.0 * std::log10(m + 1e-9)), graph.getBottom() + 10);
                if (! started) curve.startNewSubPath(x, y); else curve.lineTo(x, y);
                started = true;
            }
            g.setColour(colours::text.withAlpha(0.15f));
            g.strokePath(curve, juce::PathStrokeType(9.0f));
            g.setColour(colours::text);
            g.strokePath(curve, juce::PathStrokeType(2.2f));
            for (int b = 0; b < numBands; ++b) {
                const auto c = nodePos(b);
                g.setColour(colours::bg);
                g.fillEllipse(c.x - 9, c.y - 9, 18, 18);
                g.setColour(colours::band[b]);
                g.drawEllipse(c.x - 9, c.y - 9, 18, 18, 3.5f);
            }
            g.setColour(colours::dim);
            for (int d = 0; d >= -18; d -= 6)
                g.drawText(juce::String(d) + " dB", (int) graph.getX() + 6, (int) yOf(d) - 16, 50, 14, juce::Justification::left);
            for (auto f : { 100, 500, 1000, 5000, 10000 })
                g.drawText(f < 1000 ? juce::String(f) : juce::String(f / 1000) + "k", (int) xOf(f) - 20, (int) graph.getBottom() - 18, 40, 14, juce::Justification::centred);
        }

        for (int b = 0; b < numBands; ++b) {
            const int x = 20 + b * 178;
            g.setColour(colours::panel);
            g.fillRoundedRectangle((float) x, 422.0f, 170.0f, 142.0f, 12.0f);
            g.setColour(colours::text);
            g.setFont(juce::Font(juce::FontOptions(22.0f, juce::Font::bold)));
            const float cut = p.engine.cut[b].load();
            g.drawText((cut > 0.05f ? "-" : "") + juce::String(cut, 1) + " dB", x, 462, 170, 30, juce::Justification::centred);
        }
        g.setFont(juce::Font(juce::FontOptions(13.0f)));

        const bool warn = tooMuch(s);
        const juce::Point<float> bulb { 218, 592 };
        if (warn) {
            g.setColour(juce::Colour(0x66ff2d3d));
            g.fillEllipse(bulb.x - 16, bulb.y - 16, 32, 32);
        }
        g.setColour(juce::Colour(warn ? 0xffff2d3d : 0xff3a1420));
        g.fillEllipse(bulb.x - 9, bulb.y - 9, 18, 18);
        g.setColour(juce::Colour(0xffff8a93));
        g.drawEllipse(bulb.x - 9, bulb.y - 9, 18, 18, 1.5f);
        g.setColour(warn ? juce::Colour(0xffff8a93) : colours::dim);
        g.drawText(warn ? "Too much cut. Your vocal may sound thin."
                        : s.autoMode ? "Auto is choosing the cuts" : "Manual: drag the dots or use sliders",
                   240, 582, 270, 20, juce::Justification::left);
        g.setColour(colours::text);
        g.drawText("Intensity", 520, 582, 70, 20, juce::Justification::left);
    }

private:
    void drawSpectrum(juce::Graphics& g, const std::array<float, 256>& values, juce::Colour colour) {
        juce::Path path;
        path.startNewSubPath(graph.getX(), graph.getBottom());
        for (int i = 0; i < 256; ++i)
            path.lineTo(graph.getX() + graph.getWidth() * (float) i / 255.0f,
                        graph.getBottom() - values[(size_t) i] * graph.getHeight() * 0.85f);
        path.lineTo(graph.getRight(), graph.getBottom());
        path.closeSubPath();
        g.setColour(colour);
        g.fillPath(path);
    }

    void analyse(const std::array<std::atomic<float>, ScalpelProcessor::fftSize>& source, std::array<float, 256>& dest) {
        constexpr int size = ScalpelProcessor::fftSize;
        const int pos = p.scopePos.load();
        fftData.fill(0);
        for (int i = 0; i < size; ++i) fftData[(size_t) i] = source[(size_t) ((pos + i) % size)].load();
        window.multiplyWithWindowingTable(fftData.data(), size);
        fft.performFrequencyOnlyForwardTransform(fftData.data());
        const double sr = p.getSampleRate() > 0 ? p.getSampleRate() : 44100.0;
        for (int i = 0; i < 256; ++i) {
            const double f = 20.0 * std::pow(1000.0, i / 255.0);
            const int bin = juce::jlimit(0, size / 2, (int) (f * size / sr));
            const float level = juce::Decibels::gainToDecibels(fftData[(size_t) bin] / (size / 4.0f), -90.0f);
            const float v = juce::jlimit(0.0f, 1.0f, (level + 90.0f) / 90.0f);
            dest[(size_t) i] = juce::jmax(v, dest[(size_t) i] * 0.85f);
        }
    }

    void timerCallback() override {
        analyse(p.scopeIn, specIn);
        analyse(p.scopeOut, specOut);
        const bool isAuto = p.get("auto") > 0.5f;
        autoButton.setButtonText(isAuto ? "AUTO: ON" : "MANUAL");
        for (int b = 0; b < numBands; ++b) {
            amount[b].setVisible(isAuto);
            gain[b].setVisible(!isAuto);
        }
        repaint();
    }
};

juce::AudioProcessorEditor* ScalpelProcessor::createEditor() { return new ScalpelEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ScalpelProcessor(); }
