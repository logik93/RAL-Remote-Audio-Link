#include <juce_audio_processors/juce_audio_processors.h>
#include <cstring>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

int main() {
    juce::ScopedJuceInitialiser_GUI juce;
    const std::unique_ptr<juce::AudioProcessor> insert(createPluginFilter());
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
