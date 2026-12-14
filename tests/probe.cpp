#include "Stream.hpp"
#include <chrono>
#include <iostream>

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
    if (argc != 4)
        return 5;
    ral::Stream stream(argv[1], argv[2], argv[3]);
    std::array<float, 480> silence{};
    stream.prepare(48000);
    using namespace std::chrono;
    auto next = steady_clock::now();
    for (unsigned i = 0; i < 200; ++i) {
        if (i == 100)
            stream.prepare(44100);
        stream.capture(silence.data(), silence.data(), i < 100 ? 480 : 441);
        next += milliseconds(10);
        std::this_thread::sleep_until(next);
    }
}
