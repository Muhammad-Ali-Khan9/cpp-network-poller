#include "poller/UdpPoller.h"

#include "poller/HttpProtocol.h"
#include "poller/NetUtil.h"
#include "poller/Socket.h"

#include <chrono>
#include <sstream>
#include <string>

#ifndef _WIN32
#include <sys/select.h>
#include <unistd.h>
#endif

namespace poller {
namespace {

#ifdef _WIN32
constexpr NativeSocket kInvalid = INVALID_SOCKET;
void nativeClose(NativeSocket fd) {
    if (fd != kInvalid) {
        closesocket(fd);
    }
}
#else
constexpr NativeSocket kInvalid = -1;
void nativeClose(NativeSocket fd) {
    if (fd != kInvalid) {
        ::close(fd);
    }
}
#endif

std::string buildDnsQuery(const std::string& qname) {
    std::string packet;
    packet.push_back('\x12');
    packet.push_back('\x34');
    packet.push_back('\x01');
    packet.push_back('\x00');
    packet.push_back('\x00');
    packet.push_back('\x01');
    packet.append(6, '\x00');

    std::size_t start = 0;
    while (start < qname.size()) {
        const auto dot = qname.find('.', start);
        const auto end = (dot == std::string::npos) ? qname.size() : dot;
        const auto len = static_cast<unsigned char>(end - start);
        packet.push_back(static_cast<char>(len));
        packet.append(qname, start, end - start);
        if (dot == std::string::npos) {
            break;
        }
        start = dot + 1;
    }
    packet.push_back('\x00');
    packet.push_back('\x00');
    packet.push_back('\x01');
    packet.push_back('\x00');
    packet.push_back('\x01');
    return packet;
}

std::string udpPayload(const PollTarget& target) {
    if (!target.extra.empty()) {
        if (target.port == 53) {
            return buildDnsQuery(target.extra);
        }
        return target.extra;
    }
    if (target.port == 53) {
        return buildDnsQuery("example.com");
    }
    return "ping";
}

}  // namespace

PollResult UdpPoller::poll(const PollTarget& target) {
    PollResult result = baseResult(target);
    const auto start = std::chrono::steady_clock::now();

    auto finish = [&](bool ok, const std::string& message) {
        result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        result.up = ok;
        result.message = message;
        return result;
    };

    std::string error;
    if (!ensureSockets(error)) {
        return finish(false, error);
    }
    if (target.port == 0) {
        return finish(false, "udp target needs a port");
    }

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    addrinfo* resolved = nullptr;
    if (getaddrinfo(target.host.c_str(), std::to_string(target.port).c_str(), &hints, &resolved) != 0 ||
        resolved == nullptr) {
        return finish(false, "DNS lookup failed for " + target.host);
    }

    NativeSocket fd = kInvalid;
    addrinfo* chosen = nullptr;
    for (addrinfo* info = resolved; info != nullptr; info = info->ai_next) {
        fd = ::socket(info->ai_family, info->ai_socktype, info->ai_protocol);
        if (fd != kInvalid) {
            chosen = info;
            break;
        }
    }
    if (fd == kInvalid || chosen == nullptr) {
        freeaddrinfo(resolved);
        return finish(false, "udp socket failed");
    }

    const std::string payload = udpPayload(target);
    const int sent = ::sendto(fd,
                              payload.data(),
                              static_cast<int>(payload.size()),
                              0,
                              chosen->ai_addr,
                              static_cast<int>(chosen->ai_addrlen));
    if (sent < 0) {
        nativeClose(fd);
        freeaddrinfo(resolved);
        return finish(false, "udp send failed");
    }

    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    timeval tv{};
    tv.tv_sec = static_cast<long>(target.timeout.count() / 1000);
    tv.tv_usec = static_cast<long>((target.timeout.count() % 1000) * 1000);
#ifdef _WIN32
    const int nfds = 0;
#else
    const int nfds = fd + 1;
#endif
    const int ready = ::select(nfds, &fds, nullptr, nullptr, &tv);
    if (ready == 0) {
        nativeClose(fd);
        freeaddrinfo(resolved);
        return finish(false, "udp timed out waiting for reply");
    }
    if (ready < 0) {
        nativeClose(fd);
        freeaddrinfo(resolved);
        return finish(false, "udp select failed");
    }

    char buffer[2048];
    const int received = ::recvfrom(fd, buffer, sizeof(buffer), 0, nullptr, nullptr);
    nativeClose(fd);
    freeaddrinfo(resolved);
    if (received <= 0) {
        return finish(false, "udp recv failed");
    }

    std::ostringstream message;
    message << "udp reply " << received << " bytes";
    if (target.port == 53 && received >= 4) {
        message << " (dns)";
    }
    return finish(true, message.str());
}

}  // namespace poller
