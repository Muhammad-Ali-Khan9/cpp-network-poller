#include "poller/IcmpPoller.h"

#include "poller/HttpProtocol.h"
#include "poller/NetUtil.h"

#include <chrono>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <ipexport.h>
#include <icmpapi.h>
#include <iphlpapi.h>
#else
#include <errno.h>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace poller {
namespace {

#ifndef _WIN32
std::uint16_t icmpChecksum(const void* data, int length) {
    auto* words = static_cast<const std::uint16_t*>(data);
    unsigned int sum = 0;
    while (length > 1) {
        sum += *words++;
        length -= 2;
    }
    if (length == 1) {
        std::uint16_t leftover = 0;
        *reinterpret_cast<std::uint8_t*>(&leftover) = *reinterpret_cast<const std::uint8_t*>(words);
        sum += leftover;
    }
    sum = (sum >> 16) + (sum & 0xFFFF);
    sum += (sum >> 16);
    return static_cast<std::uint16_t>(~sum);
}
#endif

}  // namespace

PollResult IcmpPoller::poll(const PollTarget& target) {
    PollResult result = baseResult(target);
    const auto start = std::chrono::steady_clock::now();

    auto finish = [&](bool ok, const std::string& message) {
        result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        result.up = ok;
        result.message = message;
        return result;
    };

    std::uint32_t addr = 0;
    std::string dotted;
    std::string error;
    if (!resolveIpv4(target.host, addr, dotted, error)) {
        return finish(false, error);
    }

#ifdef _WIN32
    HANDLE icmp = IcmpCreateFile();
    if (icmp == INVALID_HANDLE_VALUE) {
        return finish(false, "IcmpCreateFile failed");
    }

    char payload[] = "cpp-poller";
    constexpr DWORD reply_size = sizeof(ICMP_ECHO_REPLY) + sizeof(payload) + 8;
    unsigned char reply[reply_size];
    const DWORD timeout_ms = static_cast<DWORD>(target.timeout.count());
    const DWORD count = IcmpSendEcho(icmp, addr, payload, sizeof(payload), nullptr, reply, reply_size, timeout_ms);
    IcmpCloseHandle(icmp);

    if (count == 0) {
        return finish(false, "icmp timeout or unreachable");
    }
    const auto* echo = reinterpret_cast<ICMP_ECHO_REPLY*>(reply);
    if (echo->Status != IP_SUCCESS) {
        return finish(false, "icmp status " + std::to_string(echo->Status));
    }
    result.latency = std::chrono::milliseconds(echo->RoundTripTime);
    result.up = true;
    result.message = "icmp reply from " + dotted;
    return result;
#else
    const int fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    if (fd < 0) {
        return finish(false, "icmp socket failed (need permissions?)");
    }

    icmphdr packet{};
    packet.type = ICMP_ECHO;
    packet.code = 0;
    packet.un.echo.id = static_cast<std::uint16_t>(::getpid() & 0xFFFF);
    packet.un.echo.sequence = 1;
    packet.checksum = icmpChecksum(&packet, sizeof(packet));

    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_addr.s_addr = addr;
    if (::sendto(fd, &packet, sizeof(packet), 0, reinterpret_cast<sockaddr*>(&dest), sizeof(dest)) < 0) {
        ::close(fd);
        return finish(false, "icmp send failed");
    }

    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    timeval tv{};
    tv.tv_sec = static_cast<long>(target.timeout.count() / 1000);
    tv.tv_usec = static_cast<long>((target.timeout.count() % 1000) * 1000);
    const int ready = ::select(fd + 1, &fds, nullptr, nullptr, &tv);
    if (ready <= 0) {
        ::close(fd);
        return finish(false, ready == 0 ? "icmp timed out" : "icmp select failed");
    }
    char buffer[256];
    if (::recvfrom(fd, buffer, sizeof(buffer), 0, nullptr, nullptr) <= 0) {
        ::close(fd);
        return finish(false, "icmp recv failed");
    }
    ::close(fd);
    return finish(true, "icmp reply from " + dotted);
#endif
}

}  // namespace poller
