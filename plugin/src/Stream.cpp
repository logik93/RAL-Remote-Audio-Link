#include "Stream.hpp"
#include <ixwebsocket/IXHttpClient.h>
#include <ixwebsocket/IXNetSystem.h>
#include <nlohmann/json.hpp>
#include <opus.h>
#include <samplerate.h>
#include <ixwebsocket/IXWebSocket.h>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <random>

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

Stream::Stream() : worker_([this] { run(); }) {}

Stream::~Stream() {
    shutdown_.store(true);
    worker_.join();
}

void Stream::start(Settings settings) {
    std::lock_guard lock(control_);
    settings_ = std::move(settings);
    ++revision_;
    captureEnabled_.store(0, std::memory_order_relaxed);
    status_ = {};
    status_.phase = Status::connecting;
}

void Stream::stop() {
    std::lock_guard lock(control_);
    ++revision_;
    captureEnabled_.store(0, std::memory_order_relaxed);
    settings_ = {};
    status_.phase = Status::stopped;
    status_.listeners = 0;
    status_.rtt = -1;
}

Status Stream::status() const {
    std::lock_guard lock(control_);
    return status_;
}

bool Stream::current(uint32_t revision) const {
    std::lock_guard lock(control_);
    return !shutdown_.load() && revision == revision_;
}

void Stream::publish(uint32_t revision, Status status) {
    std::lock_guard lock(control_);
    if (revision == revision_) {
        captureEnabled_.store(status.phase == Status::live, std::memory_order_relaxed);
        status_ = std::move(status);
    }
}

float Stream::peak() const noexcept {
    return std::bit_cast<float>(peakBits_.load(std::memory_order_relaxed));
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
    float level = 0.0f;
    for (unsigned i = 0; i < count; ++i)
        level = std::max({level, std::abs(left[i]), std::abs(right[i])});
    peakBits_.store(std::bit_cast<uint32_t>(level), std::memory_order_relaxed);
    if (scratch_.rate == 0 || !captureEnabled_.load(std::memory_order_relaxed)) {
        scratch_.first += count;
        return;
    }
    for (unsigned offset = 0; offset < count;) {
        const auto size = std::min(Block::capacity, count - offset);
        scratch_.count = size;
        std::memcpy(scratch_.left.data(), left + offset, size * sizeof(float));
        std::memcpy(scratch_.right.data(), right + offset, size * sizeof(float));
        queue_.push(scratch_);
        scratch_.first += size;
        newest_.store(static_cast<uint32_t>(scratch_.first), std::memory_order_relaxed);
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

namespace {
using Json = nlohmann::json;

struct Connection {
    std::atomic<bool> ready{false}, closed{false};
    std::atomic<int> listeners{0}, rtt{-1};
    std::atomic<int64_t> pingAt{0};
};

int64_t millis() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool tokenValid(const std::string& token) {
    return token.size() == 43 &&
        token.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == std::string::npos;
}

bool originValid(const std::string& origin) {
    return origin.starts_with("https://") && origin.size() > 8 &&
        origin.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:", 8)
            == std::string::npos;
}

Json post(ix::HttpClient& client, const Settings& settings, const std::string& path, const Json& body) {
    auto request = client.createRequest();
    request->followRedirects = false;
    request->connectTimeout = 3;
    request->transferTimeout = 4;
    request->extraHeaders["Authorization"] = "Bearer " + settings.token;
    request->extraHeaders["Content-Type"] = "application/json";
    const auto response = client.post(settings.origin + path, body.dump(), request);
    if (!response || response->statusCode < 200 || response->statusCode >= 300) {
        const auto code = response ? response->statusCode : 0;
        return {{"status", code}};
    }
    const auto data = Json::parse(response->body, nullptr, false);
    return data.is_object() ? data : Json::object();
}

class PacketEncoder {
public:
    explicit PacketEncoder(Quality quality)
        : opus_(quality != Quality::pcm), bitrate_(static_cast<int>(quality) * 1000) {}

    bool reset(uint32_t inputRate) {
        rate = opus_ ? 48000 : inputRate;
        frames_ = rate / (opus_ ? 50 : 100);
        filled_ = sequence_ = 0;
        timestamp_ = 0;
        encoder_.reset();
        src_.reset();
        if (!opus_) return true;
        int error = OPUS_OK;
        encoder_.reset(opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, &error));
        if (error != OPUS_OK || !encoder_) return false;
        if (opus_encoder_ctl(encoder_.get(), OPUS_SET_BITRATE(bitrate_)) != OPUS_OK) return false;
        if (inputRate != 48000) {
            src_.reset(src_new(SRC_SINC_FASTEST, 2, &error));
            if (error || !src_) return false;
        }
        ratio_ = 48000.0 / inputRate;
        return true;
    }

    bool encode(const Block& block, ix::WebSocket& socket) {
        for (unsigned i = 0; i < block.count; ++i) {
            input_[i * 2] = block.left[i];
            input_[i * 2 + 1] = block.right[i];
        }
        if (!src_) return collect(input_.data(), block.count, socket);
        SRC_DATA data{};
        data.data_in = input_.data();
        data.data_out = converted_.data();
        data.input_frames = block.count;
        data.output_frames = static_cast<long>(converted_.size() / 2);
        data.src_ratio = ratio_;
        return src_process(src_.get(), &data) == 0 && data.input_frames_used == block.count
            && collect(converted_.data(), static_cast<unsigned>(data.output_frames_gen), socket);
    }

    unsigned codec() const { return opus_ ? 1 : 2; }
    uint32_t rate = 0;

private:
    bool collect(const float* samples, unsigned count, ix::WebSocket& socket) {
        for (unsigned offset = 0; offset < count;) {
            const auto used = std::min(frames_ - filled_, count - offset);
            std::copy_n(samples + offset * 2, used * 2, frame_.data() + filled_ * 2);
            offset += used;
            filled_ += used;
            if (filled_ == frames_) {
                if (!send(socket)) return false;
                filled_ = 0;
            }
        }
        return true;
    }

    bool send(ix::WebSocket& socket) {
        packet_.clear();
        appendBytes(packet_, 0x5241, 2);
        appendBytes(packet_, 1, 1);
        appendBytes(packet_, timestamp_ == 0, 1);
        appendBytes(packet_, sequence_++, 4);
        appendBytes(packet_, timestamp_, 8);
        appendBytes(packet_, rate, 4);
        appendBytes(packet_, 2, 1);
        appendBytes(packet_, codec(), 1);
        appendBytes(packet_, frames_, 2);
        timestamp_ += frames_;
        if (opus_) {
            std::array<unsigned char, 1275> encoded{};
            const int size = opus_encode_float(encoder_.get(), frame_.data(),
                static_cast<int>(frames_), encoded.data(), static_cast<int>(encoded.size()));
            if (size <= 0) return false;
            packet_.append(reinterpret_cast<const char*>(encoded.data()), static_cast<size_t>(size));
        } else {
            for (unsigned i = 0; i < frames_ * 2; ++i)
                appendBytes(packet_, std::bit_cast<uint32_t>(frame_[i]), 4, true);
        }
        // Keep the transport backlog below roughly 150 ms.
        const auto limit = (opus_ ? 7 : 15) * packet_.size();
        return socket.bufferedAmount() < limit && socket.sendBinary(packet_).success;
    }

    std::unique_ptr<OpusEncoder, decltype(&opus_encoder_destroy)> encoder_{nullptr, opus_encoder_destroy};
    std::unique_ptr<SRC_STATE, decltype(&src_delete)> src_{nullptr, src_delete};
    std::array<float, Block::capacity * 2> input_{};
    std::array<float, Block::capacity * 4> converted_{};
    std::array<float, 1920 * 2> frame_{};
    bool opus_;
    int bitrate_;
    double ratio_{};
    uint32_t frames_{}, filled_{}, sequence_{};
    uint64_t timestamp_{};
    std::string packet_;
};
}

void Stream::run() {
    if (!ix::initNetSystem()) return;
    const struct NetworkCleanup { ~NetworkCleanup() { ix::uninitNetSystem(); } } cleanup;
    uint32_t handled = 0;
    std::mt19937 random(std::random_device{}());
    while (!shutdown_.load()) {
        Settings config;
        uint32_t revision;
        {
            std::lock_guard lock(control_);
            revision = revision_;
            if (handled != revision && status_.phase == Status::connecting)
                config = settings_;
        }
        if (handled == revision || config.origin.empty()) {
            if (handled != revision && status().phase == Status::connecting) {
                Status error;
                error.phase = Status::error;
                error.detail = "Enter an HTTPS server address.";
                publish(revision, error);
            }
            handled = revision;
            std::this_thread::sleep_for(20ms);
            continue;
        }
        handled = revision;
        Status state;
        state.phase = Status::connecting;
        if (!originValid(config.origin) || config.ca == "NONE"
            || !tokenValid(config.ticket.empty() ? config.token : config.ticket)) {
            state.phase = Status::error;
            state.detail = "Check the HTTPS address and token.";
            publish(revision, state);
            continue;
        }

        ix::SocketTLSOptions tls;
        if (!config.ca.empty()) tls.caFile = config.ca;
        ix::HttpClient http;
        http.setTLSOptions(tls);
        unsigned delay = 500;
        while (current(revision)) {
            state.phase = Status::connecting;
            state.listeners = 0;
            state.rtt = -1;
            publish(revision, state);
            std::string ticket = config.ticket;
            int httpStatus = 0;
            if (ticket.empty()) {
                const auto response = config.session == 0
                    ? post(http, config, "/api/sessions", {{"name",config.name}})
                    : post(http, config, "/api/sessions/" + std::to_string(config.session) + "/publish-ticket", Json::object());
                httpStatus = response.value("status", 0);
                if (response.contains("id") && response["id"].is_number_unsigned()) {
                    config.session = response["id"].get<uint64_t>();
                    state.session = config.session;
                }
                if (response.contains("link") && response["link"].is_string())
                    state.link = response["link"].get<std::string>();
                if (response.contains("ticket") && response["ticket"].is_string())
                    ticket = response["ticket"].get<std::string>();
            }
            if (!current(revision)) break;
            bool rejected = httpStatus >= 400 && httpStatus < 500 && httpStatus != 429;
            if (tokenValid(ticket)) {
                Block block;
                while (queue_.pop(block)) {}
                Connection connection;
                ix::WebSocket socket;
                socket.setTLSOptions(tls);
                socket.setExtraHeaders({{"Origin", config.origin}});
                socket.setUrl("wss://" + config.origin.substr(8) + "/ws");
                socket.addSubProtocol("ral.v1");
                socket.disablePerMessageDeflate();
                socket.disableAutomaticReconnection();
                socket.setHandshakeTimeout(3);
                socket.setOnMessageCallback([&](const ix::WebSocketMessagePtr& message) {
                    using Kind = ix::WebSocketMessageType;
                    if (message->type == Kind::Open) {
                        socket.sendText(Json{{"type","auth"},{"role","publish"},{"ticket",ticket}}.dump());
                    } else if (message->type == Kind::Message && !message->binary && message->str.size() <= 4096) {
                        const auto data = Json::parse(message->str, nullptr, false);
                        if (!data.is_object() || !data.contains("type") || !data["type"].is_string()) return;
                        const auto type = data["type"].get<std::string>();
                        if (type == "ready") connection.ready.store(true);
                        if (type == "status" && data.contains("listeners") && data["listeners"].is_number_integer())
                            connection.listeners.store(std::clamp(data["listeners"].get<int>(), 0, 100));
                        if (type == "pong" && data.contains("id") && data["id"].is_number_integer()
                            && data["id"].get<int64_t>() == connection.pingAt.load())
                            connection.rtt.store(static_cast<int>(millis() - connection.pingAt.load()));
                    } else if (message->type == Kind::Close || message->type == Kind::Error) {
                        connection.closed.store(true);
                    }
                });
                socket.start();
                const auto handshakeDeadline = millis() + 7000;
                int64_t nextPing = 0, nextStatus = 0;
                uint32_t epoch = 0, generation = 0;
                uint64_t expected = 0;
                PacketEncoder encoder(config.quality);
                while (current(revision) && !connection.closed.load()) {
                    const auto now = millis();
                    if (!connection.ready.load()) {
                        if (now >= handshakeDeadline) break;
                        std::this_thread::sleep_for(2ms);
                        continue;
                    }
                    if (now >= nextStatus) {
                        state.phase = Status::live;
                        state.listeners = connection.listeners.load();
                        state.rtt = connection.rtt.load();
                        publish(revision, state);
                        nextStatus = now + 100;
                        delay = 500;
                    }
                    if (config.ticket.empty() && now >= nextPing) {
                        if (connection.pingAt.load() && connection.rtt.load() < 0 && nextPing != 0) break;
                        connection.rtt.store(-1);
                        connection.pingAt.store(now);
                        socket.sendText(Json{{"type","ping"},{"id",now}}.dump());
                        nextPing = now + 5000;
                    }
                    if (!queue_.pop(block)) {
                        std::this_thread::sleep_for(1ms);
                        continue;
                    }
                    const auto ahead = newest_.load(std::memory_order_relaxed) - static_cast<uint32_t>(block.first);
                    if (ahead < 0x80000000u && ahead > block.rate * 60 / 1000) continue;
                    if (epoch == 0 || generation != block.generation || expected != block.first) {
                        generation = block.generation;
                        if (!encoder.reset(block.rate)) break;
                        if (!socket.sendText(Json{{"type","format"},{"epoch",++epoch},{"codec",encoder.codec()},
                            {"rate",encoder.rate},{"channels",2}}.dump()).success) break;
                    }
                    expected = block.first + block.count;
                    if (!encoder.encode(block, socket)) break;
                }
                socket.stop();
            }
            if (!current(revision)) break;
            if (rejected || !config.ticket.empty()) {
                state.phase = Status::error;
                state.detail = rejected ? "Server rejected access (" + std::to_string(httpStatus) + ")."
                                        : "Test connection ended.";
                publish(revision, state);
                break;
            }
            state.phase = Status::retrying;
            publish(revision, state);
            const auto deadline = millis() + delay + random() % (delay / 4 + 1);
            while (current(revision) && millis() < deadline) std::this_thread::sleep_for(20ms);
            delay = std::min(delay * 2, 12000u);
        }
    }
}

}
