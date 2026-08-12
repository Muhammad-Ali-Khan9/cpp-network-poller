#include "poller/DnsPoller.h"

#include "poller/HttpProtocol.h"
#include "poller/NetUtil.h"

#include <chrono>
#include <sstream>

namespace poller {

PollResult DnsPoller::poll(const PollTarget& target) {
    PollResult result = baseResult(target);
    const auto start = std::chrono::steady_clock::now();

    std::vector<std::string> ips;
    std::string error;
    const bool ok = resolveAll(target.host, ips, error);
    result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);

    if (!ok) {
        result.up = false;
        result.message = error;
        return result;
    }

    if (!target.extra.empty()) {
        bool matched = false;
        for (const auto& ip : ips) {
            if (ip.find(target.extra) != std::string::npos) {
                matched = true;
                break;
            }
        }
        if (!matched) {
            result.up = false;
            result.message = "resolved " + ips.front() + " (expected " + target.extra + ")";
            return result;
        }
    }

    std::ostringstream message;
    message << "resolved";
    const std::size_t show = ips.size() < 3 ? ips.size() : 3;
    for (std::size_t i = 0; i < show; ++i) {
        message << (i == 0 ? " " : ", ") << ips[i];
    }
    if (ips.size() > show) {
        message << ", +" << (ips.size() - show);
    }

    result.up = true;
    result.message = message.str();
    return result;
}

}  // namespace poller
