#pragma once

#include <chrono>
#include <cstdint>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using NativeSocket = SOCKET;
#else
using NativeSocket = int;
#endif

namespace poller {

// RAII TCP socket with timed connect / send / recv.
class Socket {
public:
    Socket();
    ~Socket();

    Socket(Socket&& other) noexcept;
    Socket& operator=(Socket&& other) noexcept;

    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    bool connectTo(const std::string& host,
                   std::uint16_t port,
                   std::chrono::milliseconds timeout,
                   std::string& error);

    bool sendAll(const char* data,
                 std::size_t length,
                 std::chrono::milliseconds timeout,
                 std::string& error);

    bool recvSome(std::string& out,
                  std::chrono::milliseconds timeout,
                  std::string& error,
                  std::size_t max_bytes = 4096);

    void close();
    bool isValid() const;
    NativeSocket native() const;
    bool waitReadable(std::chrono::milliseconds timeout, std::string& error);
    bool waitWritable(std::chrono::milliseconds timeout, std::string& error);

private:
    bool wait(bool for_write, std::chrono::milliseconds timeout, std::string& error);
    bool setNonBlocking(bool enabled, std::string& error);
    static std::string lastError();

    NativeSocket fd_;
};

}  // namespace poller
