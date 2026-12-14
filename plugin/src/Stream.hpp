#pragma once

#include <array>
#include <atomic>
#include <cstdint>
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

class Stream {
public:
    Stream(std::string url, std::string ticket, std::string ca);
    ~Stream();
    void prepare(double rate) noexcept;
    void capture(const float* left, const float* right, unsigned count) noexcept;

private:
    void run(const std::string& url,
             const std::string& ticket, const std::string& ca);
    Queue queue_;
    Block scratch_;
    std::atomic<bool> stop_{false};
    std::thread worker_;
};

}
