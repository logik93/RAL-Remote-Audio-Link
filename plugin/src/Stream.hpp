#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace ral {

struct Block {
    static constexpr unsigned capacity = 256;
    std::array<float, capacity> left{}, right{};
    uint64_t first{};
    uint32_t rate{}, generation{}, count{};
};

class Queue {
public:
    bool push(const Block& block) noexcept;
    bool pop(Block& block) noexcept;

private:
    static constexpr uint32_t mask = 127;
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    alignas(64) std::atomic<uint32_t> write_{0};
    alignas(64) std::atomic<uint32_t> read_{0};
    std::array<Block, mask + 1> blocks_{};
};

enum class Quality : uint32_t { pcm = 0, opus128 = 128, opus192 = 192, opus256 = 256 };

struct Settings {
    std::string origin;
    std::string token;
    std::string name;
    std::string ca;
    std::string ticket; // Test probe can use an already issued ticket.
    Quality quality = Quality::opus192;
    uint64_t session = 0;
};

struct Status {
    enum Phase { stopped, connecting, live, retrying, error } phase = stopped;
    std::string link;
    std::string detail;
    uint64_t session = 0;
    int listeners = 0;
    int rtt = -1;
};

class Stream {
public:
    Stream();
    ~Stream();
    void start(Settings settings);
    void stop();
    Status status() const;
    float peak() const noexcept;
    void prepare(double rate) noexcept;
    void capture(const float* left, const float* right, unsigned count) noexcept;

private:
    void run();
    bool current(uint32_t revision) const;
    void publish(uint32_t revision, Status status);

    Queue queue_;
    Block scratch_;
    std::atomic<uint32_t> peakBits_{0}, captureEnabled_{0}, newest_{0};
    std::atomic<bool> shutdown_{false};
    mutable std::mutex control_;
    Settings settings_;
    Status status_;
    uint32_t revision_ = 0;
    std::thread worker_;
};

}
