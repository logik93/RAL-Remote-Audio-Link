#pragma once
#include <charconv>
#include <string_view>

namespace ral {
inline bool tokenValid(std::string_view token) {
    return token.size() == 43 &&
        token.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == std::string_view::npos;
}

inline bool originValid(std::string_view origin) {
    const bool tls = origin.starts_with("https://");
    if (!tls && !origin.starts_with("http://")) return false;
    origin.remove_prefix(tls ? 8 : 7);
    auto number = [](std::string_view s, unsigned max, unsigned& value) {
        if (s.empty() || (s.size() > 1 && s.front() == '0')) return false;
        const auto end = s.data() + s.size();
        const auto parsed = std::from_chars(s.data(), end, value);
        return parsed.ec == std::errc{} && parsed.ptr == end && value <= max;
    };
    if (auto colon = origin.find(':'); colon != origin.npos) {
        unsigned port{};
        if (!number(origin.substr(colon + 1), 65535, port) || port == 0) return false;
        origin = origin.substr(0, colon);
    }
    if (tls) return !origin.empty() && origin.size() <= 253 &&
        origin.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") == origin.npos;

    // HTTP tokens must never be sent to a DNS name or a public IP address.
    unsigned ip[4]{};
    for (int i = 0; i < 4; ++i) {
        const auto dot = origin.find('.');
        if ((dot == origin.npos) != (i == 3) || !number(origin.substr(0, dot), 255, ip[i])) return false;
        if (i < 3) origin.remove_prefix(dot + 1);
    }
    return ip[0] == 127 || ip[0] == 10 ||
           (ip[0] == 192 && ip[1] == 168) ||
           (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31);
}
}
