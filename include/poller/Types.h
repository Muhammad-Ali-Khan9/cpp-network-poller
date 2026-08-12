#pragma once

#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace poller {

enum class Protocol { Tcp, Http, Https, Icmp, Dns, Udp, Tls };

struct PollTarget {
    std::string name;
    Protocol protocol{Protocol::Tcp};
    std::string host;
    std::uint16_t port{0};
    std::chrono::milliseconds interval{5000};
    std::chrono::milliseconds timeout{3000};
    std::string path{"/"};
    int retries{2};
    int failure_threshold{3};
    int success_threshold{1};
    int expected_status{0};
    std::string expected_body;
    std::chrono::milliseconds max_latency{0};
    int cert_min_days{0};
    std::string extra;
};

struct PollResult {
    std::string target_name;
    std::string host;
    std::uint16_t port{0};
    Protocol protocol{Protocol::Tcp};
    bool probe_ok{false};
    bool up{false};
    bool confirmed{false};
    bool state_changed{false};
    std::chrono::milliseconds latency{0};
    std::string message;
    std::chrono::system_clock::time_point timestamp{};
    int attempts{1};
    int consecutive_failures{0};
    int consecutive_successes{0};
};

inline const char* protocolName(Protocol protocol) {
    switch (protocol) {
        case Protocol::Tcp:
            return "tcp";
        case Protocol::Http:
            return "http";
        case Protocol::Https:
            return "https";
        case Protocol::Icmp:
            return "icmp";
        case Protocol::Dns:
            return "dns";
        case Protocol::Udp:
            return "udp";
        case Protocol::Tls:
            return "tls";
    }
    return "unknown";
}

inline Protocol parseProtocol(const std::string& text) {
    if (text == "tcp") {
        return Protocol::Tcp;
    }
    if (text == "http") {
        return Protocol::Http;
    }
    if (text == "https") {
        return Protocol::Https;
    }
    if (text == "icmp") {
        return Protocol::Icmp;
    }
    if (text == "dns") {
        return Protocol::Dns;
    }
    if (text == "udp") {
        return Protocol::Udp;
    }
    if (text == "tls") {
        return Protocol::Tls;
    }
    throw std::runtime_error("unknown protocol: " + text);
}

}  // namespace poller
