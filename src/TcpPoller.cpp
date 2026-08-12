#include "poller/TcpPoller.h"

#include "poller/HttpProtocol.h"
#include "poller/Socket.h"

#include <chrono>

namespace poller {

PollResult TcpPoller::poll(const PollTarget& target) {
    PollResult result = baseResult(target);

    Socket socket;
    std::string error;
    const auto start = std::chrono::steady_clock::now();
    const bool ok = socket.connectTo(target.host, target.port, target.timeout, error);
    result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    result.up = ok;
    result.message = ok ? "tcp connect succeeded" : error;
    return result;
}

}  // namespace poller
