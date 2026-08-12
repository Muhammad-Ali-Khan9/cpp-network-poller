#pragma once

#include "IReporter.h"

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <atomic>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using NativeListenSocket = SOCKET;
#else
using NativeListenSocket = int;
#endif

namespace poller {

class MetricsReporter : public IReporter {
public:
    explicit MetricsReporter(std::uint16_t port);
    ~MetricsReporter() override;

    MetricsReporter(const MetricsReporter&) = delete;
    MetricsReporter& operator=(const MetricsReporter&) = delete;

    void report(const PollResult& result) override;
    std::string scrape() const;

    struct Sample {
        std::string name;
        std::string protocol;
        std::string host;
        bool up{false};
        bool probe_ok{false};
        long long latency_ms{0};
        long long checks_ok{0};
        long long checks_fail{0};
        int consecutive_failures{0};
        int consecutive_successes{0};
    };

private:
    void serve();
    void handleClient(NativeListenSocket client) const;

    std::uint16_t port_;
    NativeListenSocket listen_{};
    std::atomic<bool> stop_{false};
    std::thread thread_;
    mutable std::mutex mutex_;
    std::map<std::string, Sample> samples_;
};

}  // namespace poller
