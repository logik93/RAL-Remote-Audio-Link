#include "Stream.hpp"
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numbers>

namespace ral {
using namespace std::chrono_literals;

bool Queue::push(const Block& block) noexcept {
    // RT: fixed storage; release makes the payload visible to the consumer.
    const auto write = write_.load(std::memory_order_relaxed);
    const auto next = (write + 1) & mask;
    if (next == read_.load(std::memory_order_acquire))
        return false;
    blocks_[write] = block;
    write_.store(next, std::memory_order_release);
    return true;
}

bool Queue::pop(Block& block) noexcept {
    const auto read = read_.load(std::memory_order_relaxed);
    if (read == write_.load(std::memory_order_acquire))
        return false;
    block = blocks_[read];
    read_.store((read + 1) & mask, std::memory_order_release);
    return true;
}

Stream::Stream(std::string url, std::string ticket, std::string ca) {
    if (url.starts_with("wss://") && !ticket.empty()
        && ticket.size() <= 128
        && ticket.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")
            == std::string::npos) {
        worker_ = std::thread([this, url = std::move(url), ticket = std::move(ticket),
                                ca = std::move(ca)] {
            run(url, ticket, ca);
        });
    }
}

Stream::~Stream() {
    stop_.store(true);
    if (worker_.joinable())
        worker_.join();
}

void Stream::prepare(double rate) noexcept {
    // JUCE calls this while processing is suspended. Only the producer owns scratch_.
    scratch_.rate = rate == 44100 || rate == 48000 || rate == 88200
        || rate == 96000 || rate == 176400 || rate == 192000 ? uint32_t(rate) : 0;
    ++scratch_.generation;
    scratch_.first = 0;
}

void Stream::capture(const float* left, const float* right, unsigned count) noexcept {
    // RT: only bounded copies per chunk and lock-free SPSC publication.
    if (scratch_.rate == 0)
        return;
    for (unsigned offset = 0; offset < count;) {
        const auto size = std::min(Block::capacity, count - offset);
        scratch_.count = size;
        std::memcpy(scratch_.left.data(), left + offset, size * sizeof(float));
        std::memcpy(scratch_.right.data(), right + offset, size * sizeof(float));
        queue_.push(scratch_);
        scratch_.first += size;
        offset += size;
    }
}

namespace {
void appendBytes(std::string& out, uint64_t value, unsigned bytes, bool little = false) {
    for (unsigned i = 0; i < bytes; ++i) {
        const auto shift = 8 * (little ? i : bytes - 1 - i);
        out.push_back(static_cast<char>((value >> shift) & 255));
    }
}
}

void Stream::run(const std::string& url,
                 const std::string& ticket, const std::string& ca) {
    if (!ix::initNetSystem())
        return;
    const struct NetworkCleanup {
        ~NetworkCleanup() { ix::uninitNetSystem(); }
    } cleanup;
    std::atomic<bool> ready{false}, disconnected{false};
    ix::WebSocket socket;
    ix::SocketTLSOptions tls;
    if (!ca.empty())
        tls.caFile = ca;
    // IX interprets NONE as an instruction to skip peer verification.
    if (tls.caFile == "NONE")
        return;
    socket.setTLSOptions(tls);
    const auto authority = url.substr(6, url.find_first_of("/?#", 6) - 6);
    if (authority.empty() || authority.find_first_of("\r\n@") != std::string::npos)
        return;
    const auto origin = authority.ends_with(":443")
        ? authority.substr(0, authority.size() - 4) : authority;
    socket.setExtraHeaders({{"Origin", "https://" + origin}});
    socket.setUrl(url);
    socket.addSubProtocol("ral.v1");
    socket.disablePerMessageDeflate();
    socket.disableAutomaticReconnection();
    socket.setHandshakeTimeout(3);
    socket.setOnMessageCallback([&](const ix::WebSocketMessagePtr& message) {
        if (message->type == ix::WebSocketMessageType::Open)
            socket.sendText("{\"type\":\"auth\",\"role\":\"publish\",\"ticket\":\"" + ticket + "\"}");
        if (message->type == ix::WebSocketMessageType::Message && !message->binary
            && message->str == "{\"type\":\"ready\"}")
            ready.store(true);
        if (message->type == ix::WebSocketMessageType::Close
            || message->type == ix::WebSocketMessageType::Error)
            disconnected.store(true);
    });
    socket.start();

    Block block;
    uint32_t generation = 0, epoch = 0, seq = 0, filled = 0;
    uint64_t base = 0, expected = 0, timestamp = 0;
    bool discontinuity = true;
    std::string packet;
    packet.reserve(16384);
    while (!stop_.load() && !disconnected.load()) {
        if (!queue_.pop(block)) {
            std::this_thread::sleep_for(1ms);
            continue;
        }
        if (!ready.load())
            continue;
        if (generation != block.generation || epoch == 0) {
            generation = block.generation;
            base = expected = block.first;
            seq = filled = 0;
            discontinuity = true;
            if (!socket.sendText("{\"type\":\"format\",\"epoch\":" + std::to_string(++epoch)
                + ",\"codec\":2,\"rate\":" + std::to_string(block.rate)
                + ",\"channels\":2}").success)
                break;
        }
        if (block.first != expected) {
            filled = 0;
            discontinuity = true;
        }
        expected = block.first + block.count;
        const auto frames = block.rate / 100;
        for (unsigned i = 0; i < block.count; ++i) {
            const auto sample = block.first + i - base;
            if (filled == 0) {
                timestamp = sample;
                packet.clear();
                appendBytes(packet, 0x5241, 2);
                appendBytes(packet, 1, 1);
                appendBytes(packet, discontinuity, 1);
                appendBytes(packet, seq, 4);
                appendBytes(packet, timestamp, 8);
                appendBytes(packet, block.rate, 4);
                appendBytes(packet, 2, 1);
                appendBytes(packet, 2, 1);
                appendBytes(packet, frames, 2);
            }
            const auto phase = 2 * std::numbers::pi * 440.0
                * static_cast<double>(sample % block.rate) / block.rate;
            const auto bits = std::bit_cast<uint32_t>(static_cast<float>(0.125 * std::sin(phase)));
            appendBytes(packet, bits, 4, true);
            appendBytes(packet, bits, 4, true);
            if (++filled == frames) {
                if (socket.bufferedAmount() >= 15 * packet.size() || !socket.sendBinary(packet).success) {
                    disconnected.store(true);
                    break;
                }
                ++seq;
                discontinuity = false;
                filled = 0;
            }
        }
    }
    socket.stop();
}

}
