#include "Stream.hpp"
#include <juce_audio_processors/juce_audio_processors.h>
#include <cstdlib>

namespace {
class Insert final : public juce::AudioProcessor {
public:
    Insert() : AudioProcessor(BusesProperties()
                   .withInput("Input", juce::AudioChannelSet::stereo(), true)
                   .withOutput("Output", juce::AudioChannelSet::stereo(), true)) {
        bypass_ = new juce::AudioParameterBool(juce::ParameterID{"bypass", 1}, "Bypass", false);
        addParameter(bypass_);
    }

    void prepareToPlay(double rate, int) override { stream_.prepare(rate); }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layout) const override {
        const auto stereo = juce::AudioChannelSet::stereo();
        return layout.getMainInputChannelSet() == stereo && layout.getMainOutputChannelSet() == stereo;
    }

    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override {
        // RT: the insert never writes to the in-place audio buffer.
        if (!bypass_->get() && audio.getNumChannels() == 2)
            stream_.capture(audio.getReadPointer(0), audio.getReadPointer(1),
                            static_cast<unsigned>(audio.getNumSamples()));
    }

    juce::AudioProcessorParameter* getBypassParameter() const override { return bypass_; }

    const juce::String getName() const override { return "RAL"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    ral::Settings settings() const {
        std::lock_guard lock(settingsLock_);
        return settings_;
    }

    void updateSettings(ral::Settings config, bool connect) {
        {
            std::lock_guard lock(settingsLock_);
            if (settings_.origin != config.origin || settings_.name != config.name)
                config.session = 0;
            settings_ = config;
        }
        if (connect) stream_.start(std::move(config));
    }

    ral::Status streamStatus() {
        auto status = stream_.status();
        if (status.session != 0) {
            std::lock_guard lock(settingsLock_);
            settings_.session = status.session;
        }
        return status;
    }

    void stop() { stream_.stop(); }
    float peak() const noexcept { return stream_.peak(); }

    void getStateInformation(juce::MemoryBlock& state) override {
        streamStatus();
        const auto config = settings();
        juce::XmlElement xml("RAL");
        xml.setAttribute("version", 1);
        xml.setAttribute("bypass", bypass_->get());
        xml.setAttribute("origin", juce::String(config.origin));
        xml.setAttribute("name", juce::String(config.name));
        xml.setAttribute("quality", static_cast<int>(config.quality));
        xml.setAttribute("session", juce::String(static_cast<juce::int64>(config.session)));
        copyXmlToBinary(xml, state);
    }

    void setStateInformation(const void* data, int bytes) override {
        auto xml = getXmlFromBinary(data, bytes);
        if (!xml || !xml->hasTagName("RAL") || xml->getIntAttribute("version") != 1)
            return;
        stream_.stop();
        getBypassParameter()->setValue(xml->getBoolAttribute("bypass") ? 1.0f : 0.0f);
        std::lock_guard lock(settingsLock_);
        settings_.origin = xml->getStringAttribute("origin").toStdString();
        settings_.name = xml->getStringAttribute("name").toStdString();
        const int quality = xml->getIntAttribute("quality", 192);
        settings_.quality = static_cast<ral::Quality>(
            quality == 0 || quality == 128 || quality == 256 ? quality : 192);
        settings_.session = static_cast<uint64_t>(std::max<juce::int64>(
            0, xml->getStringAttribute("session").getLargeIntValue()));
        settings_.token.clear();
    }

private:
    static_assert(std::atomic<float>::is_always_lock_free);
    juce::AudioParameterBool* bypass_ = nullptr;
    mutable std::mutex settingsLock_;
    ral::Settings settings_;
    ral::Stream stream_;
};

class Editor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit Editor(Insert& insert) : AudioProcessorEditor(insert), insert_(insert) {
        const auto config = insert_.settings();
        setOpaque(true);
        setResizable(true, true);
        setResizeLimits(460, 416, 740, 530);
        setSize(510, 430);

        setupField(origin_, originLabel_, "HTTPS server", "https://audio.example.org", config.origin);
        setupField(token_, tokenLabel_, "API token", "Paste a token from the RAL panel", config.token);
        token_.setPasswordCharacter(juce::juce_wchar(0x2022));
        setupField(name_, nameLabel_, "Session name", "Studio session", config.name);
        name_.setInputRestrictions(100);
        quality_.addItem("Opus / 128 kb/s", 128);
        quality_.addItem("Opus / 192 kb/s", 192);
        quality_.addItem("Opus / 256 kb/s", 256);
        quality_.addItem("PCM / Float32", 1);
        quality_.setSelectedId(config.quality == ral::Quality::pcm ? 1 : static_cast<int>(config.quality),
                               juce::dontSendNotification);
        quality_.setTooltip("Format sent to listeners");
        quality_.setColour(juce::ComboBox::backgroundColourId, input);
        quality_.setColour(juce::ComboBox::outlineColourId, border);
        quality_.setColour(juce::ComboBox::textColourId, ink);
        addAndMakeVisible(quality_);
        setupLabel(status_);
        start_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff15435d));
        start_.setColour(juce::TextButton::textColourOffId, accent);
        copy_.setColour(juce::TextButton::buttonColourId, input);
        copy_.setColour(juce::TextButton::textColourOffId, ink);
        addAndMakeVisible(start_);
        addAndMakeVisible(copy_);
        copy_.setEnabled(false);

        const auto save = [this] { insert_.updateSettings(readSettings(), false); };
        origin_.onTextChange = save;
        token_.onTextChange = save;
        name_.onTextChange = save;
        quality_.onChange = save;
        start_.onClick = [this] {
            if (active_) insert_.stop();
            else insert_.updateSettings(readSettings(), true);
            timerCallback();
        };
        copy_.onClick = [this] {
            const auto link = insert_.streamStatus().link;
            if (!link.empty()) juce::SystemClipboard::copyTextToClipboard(juce::String(link));
        };
        startTimerHz(20);
        timerCallback();
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(background);
        g.setColour(accent);
        g.setFont(juce::Font(juce::FontOptions(33.0f).withStyle("Bold")));
        g.drawText("RAL", 23, 14, 79, 45, juce::Justification::centredLeft);
        g.setColour(ink);
        g.setFont(juce::Font(juce::FontOptions(16.0f)));
        g.drawText("Remote Audio Link", 106, 19, getWidth()-132, 31, juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff9389ff));
        g.drawText("wavelogik", getWidth()-142, 19, 118, 31, juce::Justification::centredRight);
        g.setColour(border);
        g.drawHorizontalLine(68, 23.0f, static_cast<float>(getWidth()-23));
        const auto meter = juce::Rectangle<float>(24.0f, static_cast<float>(getHeight()-29),
                                                  static_cast<float>(getWidth()-48), 6.0f);
        g.setColour(muted);
        g.setFont(juce::Font(juce::FontOptions(11.0f)));
        g.drawText("INPUT LEVEL", 24, getHeight()-47, getWidth()-48, 14, juce::Justification::centredLeft);
        g.setColour(input);
        g.fillRoundedRectangle(meter, 3.0f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff887bff), meter.getX(), meter.getY(),
                                               accent, meter.getRight(), meter.getY(), false));
        g.fillRoundedRectangle(meter.withWidth(meter.getWidth()*meter_), 3.0f);
    }

    void resized() override {
        auto area = getLocalBounds().reduced(24, 0).withTrimmedTop(80);
        for (auto [label, field] : {std::pair{&originLabel_, &origin_},
                                   std::pair{&tokenLabel_, &token_},
                                   std::pair{&nameLabel_, &name_}}) {
            label->setBounds(area.removeFromTop(20));
            field->setBounds(area.removeFromTop(34));
            area.removeFromTop(8);
        }
        quality_.setBounds(area.removeFromTop(33));
        area.removeFromTop(10);
        auto buttons = area.removeFromTop(34);
        start_.setBounds(buttons.removeFromLeft(buttons.getWidth()/2));
        buttons.removeFromLeft(8);
        copy_.setBounds(buttons);
        status_.setBounds(area.removeFromTop(29));
    }

private:
    ral::Settings readSettings() const {
        auto result = insert_.settings();
        auto origin = origin_.getText().trim();
        if (origin.endsWithChar('/')) origin = origin.dropLastCharacters(1);
        if (origin.endsWith(":443")) origin = origin.dropLastCharacters(4);
        result.origin = origin.toStdString();
        result.token = token_.getText().trim().toStdString();
        result.name = name_.getText().trim().toStdString();
        if (result.name.empty()) result.name = "Studio session";
        result.quality = quality_.getSelectedId() == 1 ? ral::Quality::pcm
            : static_cast<ral::Quality>(quality_.getSelectedId());
        return result;
    }

    void setupLabel(juce::Label& label) {
        label.setColour(juce::Label::textColourId, muted);
        label.setFont(juce::Font(juce::FontOptions(13.0f)));
        addAndMakeVisible(label);
    }

    void setupField(juce::TextEditor& field, juce::Label& label,
                    const juce::String& text, const juce::String& placeholder,
                    const std::string& value) {
        setupLabel(label);
        label.setText(text, juce::dontSendNotification);
        field.setTitle(text);
        field.setText(juce::String(value), false);
        field.setTextToShowWhenEmpty(placeholder, muted);
        field.setColour(juce::TextEditor::backgroundColourId, input);
        field.setColour(juce::TextEditor::textColourId, ink);
        field.setColour(juce::TextEditor::outlineColourId, border);
        field.setColour(juce::TextEditor::focusedOutlineColourId, accent);
        field.setIndents(8, 5);
        addAndMakeVisible(field);
    }

    void timerCallback() override {
        const auto state = insert_.streamStatus();
        using Phase = ral::Status;
        active_ = state.phase == Phase::connecting || state.phase == Phase::live || state.phase == Phase::retrying;
        const juce::String text = state.phase == Phase::live ? "Live" :
            state.phase == Phase::connecting ? "Connecting" :
            state.phase == Phase::retrying ? "Reconnecting" :
            state.phase == Phase::error ? juce::String(state.detail) : "Stopped";
        const auto detail = state.phase == Phase::live
            ? "   /   " + juce::String(state.listeners) + " listening   /   RTT " +
                (state.rtt < 0 ? juce::String("-") : juce::String(state.rtt) + " ms")
            : juce::String();
        status_.setText(text + detail, juce::dontSendNotification);
        start_.setButtonText(active_ ? "Stop streaming" : "Start streaming");
        copy_.setEnabled(!state.link.empty());
        origin_.setEnabled(!active_);
        name_.setEnabled(!active_);
        token_.setEnabled(!active_);
        quality_.setEnabled(!active_);
        const float db = juce::Decibels::gainToDecibels(insert_.peak(), -60.0f);
        meter_ = std::max(meter_ * .87f, std::clamp((db+60.0f)/60.0f, 0.0f, 1.0f));
        repaint(24, getHeight()-30, getWidth()-48, 9);
    }

    const juce::Colour background{0xff090a14}, input{0xff1d2039}, border{0xff35395c},
                       ink{0xffe9eaf6}, muted{0xffa6adcc}, accent{0xff16e6ff};
    Insert& insert_;
    juce::Label originLabel_, tokenLabel_, nameLabel_, status_;
    juce::TextEditor origin_, token_, name_;
    juce::ComboBox quality_;
    juce::TextButton start_{"Start streaming"}, copy_{"Copy listener link"};
    bool active_ = false;
    float meter_ = 0.0f;
};

juce::AudioProcessorEditor* Insert::createEditor() { return new Editor(*this); }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Insert; }
