#include "poller/HttpPoller.h"

#include "poller/HttpProtocol.h"
#include "poller/Socket.h"

#include <chrono>

namespace poller {

PollResult HttpPoller::poll(const PollTarget& target) {
    PollResult result = baseResult(target);
    const auto start = std::chrono::steady_clock::now();

    auto finish = [&](bool ok, const std::string& message) {
        result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        if (!ok) {
            result.up = false;
            result.message = message;
        }
        return result;
    };

    Socket socket;
    std::string error;
    if (!socket.connectTo(target.host, target.port, target.timeout, error)) {
        return finish(false, error);
    }

    const std::string request = buildHttpGet(target);
    if (!socket.sendAll(request.c_str(), request.size(), target.timeout, error)) {
        return finish(false, error);
    }

    std::string response;
    if (!socket.recvSome(response, target.timeout, error)) {
        return finish(false, error);
    }
    while (response.size() < 65536) {
        std::string chunk;
        std::string ignored;
        if (!socket.recvSome(chunk, std::chrono::milliseconds(200), ignored)) {
            break;
        }
        response += chunk;
    }

    result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    applyHttpExpectations(result, target, parseHttpStatus(response), httpBody(response));
    return result;
}

}  // namespace poller
