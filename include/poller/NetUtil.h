#pragma once

#include <cstdint>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace poller {

inline bool ensureSockets(std::string& error) {
#ifdef _WIN32
    static struct WinsockInit {
        WinsockInit() {
            WSADATA data{};
            ok = (WSAStartup(MAKEWORD(2, 2), &data) == 0);
        }
        ~WinsockInit() {
            if (ok) {
                WSACleanup();
            }
        }
        bool ok{false};
    } init;
    if (!init.ok) {
        error = "WSAStartup failed";
        return false;
    }
#else
    (void)error;
#endif
    return true;
}

inline std::string ipToString(const sockaddr* addr) {
    char buffer[INET6_ADDRSTRLEN] = {};
    if (addr->sa_family == AF_INET) {
        const auto* v4 = reinterpret_cast<const sockaddr_in*>(addr);
        inet_ntop(AF_INET, &v4->sin_addr, buffer, sizeof(buffer));
    } else if (addr->sa_family == AF_INET6) {
        const auto* v6 = reinterpret_cast<const sockaddr_in6*>(addr);
        inet_ntop(AF_INET6, &v6->sin6_addr, buffer, sizeof(buffer));
    }
    return buffer;
}

inline bool resolveAll(const std::string& host, std::vector<std::string>& ips, std::string& error) {
    if (!ensureSockets(error)) {
        return false;
    }
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || result == nullptr) {
        error = "DNS lookup failed for " + host;
        return false;
    }
    ips.clear();
    for (addrinfo* info = result; info != nullptr; info = info->ai_next) {
        const std::string ip = ipToString(info->ai_addr);
        if (!ip.empty()) {
            ips.push_back(ip);
        }
    }
    freeaddrinfo(result);
    if (ips.empty()) {
        error = "no addresses for " + host;
        return false;
    }
    return true;
}

inline bool resolveIpv4(const std::string& host, std::uint32_t& addr, std::string& dotted, std::string& error) {
    if (!ensureSockets(error)) {
        return false;
    }
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || result == nullptr) {
        error = "IPv4 DNS lookup failed for " + host;
        return false;
    }
    const auto* v4 = reinterpret_cast<sockaddr_in*>(result->ai_addr);
    addr = v4->sin_addr.s_addr;
    dotted = ipToString(result->ai_addr);
    freeaddrinfo(result);
    return true;
}

}  // namespace poller
