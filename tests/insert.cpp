#include <juce_audio_processors/juce_audio_processors.h>
#include <cstring>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI juce;
    const std::unique_ptr<juce::AudioProcessor> insert(createPluginFilter());
    if (argc == 2) {
        const std::unique_ptr<juce::AudioProcessorEditor> editor(insert->createEditor());
        const auto screenshot = editor->createComponentSnapshot(editor->getLocalBounds(), true, 1.5f);
        juce::FileOutputStream stream{juce::File::getCurrentWorkingDirectory().getChildFile(argv[1])};
        return stream.openedOk() && stream.setPosition(0) && stream.truncate().wasOk()
            && juce::PNGImageFormat().writeImageToStream(screenshot, stream) ? 0 : 2;
    }
    juce::XmlElement config("RAL");
    config.setAttribute("version", 1);
    config.setAttribute("origin", "https://audio.example.org");
    config.setAttribute("name", "Studio");
    config.setAttribute("quality", 256);
    config.setAttribute("session", "42");
    config.setAttribute("token", "discard-me");
    juce::MemoryBlock state;
    juce::AudioProcessor::copyXmlToBinary(config, state);
    insert->setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    insert->getStateInformation(state);
    const auto restored = juce::AudioProcessor::getXmlFromBinary(state.getData(), static_cast<int>(state.getSize()));
    if (!restored || restored->getStringAttribute("origin") != "https://audio.example.org"
        || restored->getStringAttribute("name") != "Studio" || restored->getIntAttribute("quality") != 256
        || restored->getStringAttribute("session") != "42" || restored->hasAttribute("token"))
        return 3;
    juce::MidiBuffer midi;
    for (auto rate : {44100.0, 48000.0, 192000.0}) {
        insert->prepareToPlay(rate, 1024);
        for (auto size : {0, 1, 257, 1024}) {
            juce::AudioBuffer<float> audio(2, size);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < size; ++i)
                    audio.setSample(c, i, float(i - 500) / float((c + 1) * 1024));
            juce::AudioBuffer<float> original;
            original.makeCopyOf(audio);
            insert->processBlock(audio, midi);
            for (int c = 0; c < 2 && size > 0; ++c)
                if (std::memcmp(audio.getReadPointer(c), original.getReadPointer(c),
                                static_cast<size_t>(size) * sizeof(float)) != 0)
                    return 1;
        }
        insert->releaseResources();
    }
}
