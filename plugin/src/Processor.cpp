#include "Stream.hpp"
#include <juce_audio_processors/juce_audio_processors.h>
#include <cstdlib>

namespace {
std::string variable(const char* name) {
    if (const auto* value = std::getenv(name))
        return value;
    return {};
}

class Insert final : public juce::AudioProcessor {
public:
    Insert() : AudioProcessor(BusesProperties()
                   .withInput("Input", juce::AudioChannelSet::stereo(), true)
                   .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
               stream_(variable("RAL_TEST_WSS"), variable("RAL_TEST_TICKET"),
                       variable("RAL_TEST_CA")) {}

    void prepareToPlay(double rate, int) override { stream_.prepare(rate); }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layout) const override {
        const auto stereo = juce::AudioChannelSet::stereo();
        return layout.getMainInputChannelSet() == stereo && layout.getMainOutputChannelSet() == stereo;
    }

    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override {
        // RT: the insert never writes to the in-place audio buffer.
        if (audio.getNumChannels() == 2)
            stream_.capture(audio.getReadPointer(0), audio.getReadPointer(1),
                            static_cast<unsigned>(audio.getNumSamples()));
    }

    const juce::String getName() const override { return "RAL"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    bool hasEditor() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    void getStateInformation(juce::MemoryBlock& state) override { state.reset(); }
    void setStateInformation(const void*, int) override {}

private:
    ral::Stream stream_;
};
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Insert; }
