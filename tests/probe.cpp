#include "Stream.hpp"
#include <chrono>
#include <cmath>
#include <numbers>

int main(int argc, char** argv) {
    if (argc == 1) {
        ral::Queue queue;
        ral::Block block, read;
        for (unsigned round = 0; round < 4; ++round) {
            for (unsigned i = 0; i < 127; ++i) {
                block.first = i;
                if (!queue.push(block))
                    return 1;
            }
            if (queue.push(block))
                return 2;
            for (unsigned i = 0; i < 127; ++i)
                if (!queue.pop(read) || read.first != i)
                    return 3;
            if (queue.pop(read))
                return 4;
        }
        return 0;
    }
    if (argc < 4 || argc > 5)
        return 5;
    const std::string url(argv[1]);
    if (!url.starts_with("wss://") || !url.ends_with("/ws"))
        return 6;
    ral::Stream stream;
    ral::Settings settings;
    settings.origin = "https://" + url.substr(6, url.size() - 9);
    settings.ca = argv[3];
    settings.quality = argc == 5 && std::string_view(argv[4]) == "opus"
        ? ral::Quality::opus192 : ral::Quality::pcm;
    if (argc == 5 && std::string_view(argv[4]) == "api") {
        settings.token = argv[2];
        settings.name = "Probe API";
    } else {
        settings.ticket = argv[2];
    }
    stream.start(std::move(settings));
    using namespace std::chrono;
    for (auto deadline = steady_clock::now() + seconds(5); stream.status().phase != ral::Status::live;) {
        if (steady_clock::now() > deadline || stream.status().phase == ral::Status::error)
            return 7;
        std::this_thread::sleep_for(milliseconds(10));
    }
    std::array<float, 480> wave{};
    stream.prepare(48000);
    auto next = steady_clock::now();
    for (unsigned i = 0; i < 200; ++i) {
        if (i == 100)
            stream.prepare(44100);
        const auto count = i < 100 ? 480 : 441;
        const auto rate = count * 100;
        for (int j = 0; j < count; ++j) {
            const auto sample = ((i % 100) * count + j) % rate;
            wave[j] = static_cast<float>(0.125 * std::sin(2 * std::numbers::pi * 440.0 * sample / rate));
        }
        stream.capture(wave.data(), wave.data(), static_cast<unsigned>(count));
        next += milliseconds(10);
        std::this_thread::sleep_until(next);
    }
}
