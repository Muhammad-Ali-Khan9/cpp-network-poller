#include "poller/Socket.h"

#include <cstring>
#include <limits>

#ifndef _WIN32
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace poller {
namespace {

#ifdef _WIN32
class WinsockInit {
public:
    WinsockInit() {
        WSADATA data{};
        const int result = WSAStartup(MAKEWORD(2, 2), &data);
        ok_ = (result == 0);
    }

    ~WinsockInit() {
        if (ok_) {
            WSACleanup();
        }
    }

    bool ok() const { return ok_; }

private:
    bool ok_{false};
};

bool ensureWinsock(std::string& error) {
    static WinsockInit init;
    if (!init.ok()) {
        error = "WSAStartup failed";
        return false;
    }
    return true;
}

constexpr NativeSocket kInvalid = INVALID_SOCKET;

void nativeClose(NativeSocket fd) {
    if (fd != kInvalid) {
        closesocket(fd);
    }
}
#else
bool ensureWinsock(std::string&) { return true; }

constexpr NativeSocket kInvalid = -1;

void nativeClose(NativeSocket fd) {
    if (fd != kInvalid) {
        ::close(fd);
    }
}
#endif

int lastErrorCode() {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

bool wouldBlock(int code) {
#ifdef _WIN32
    return code == WSAEWOULDBLOCK || code == WSAEINPROGRESS;
#else
    return code == EINPROGRESS || code == EWOULDBLOCK || code == EAGAIN;
#endif
}

}  // namespace

Socket::Socket() : fd_(kInvalid) {}

Socket::~Socket() { close(); }

Socket::Socket(Socket&& other) noexcept : fd_(other.fd_) { other.fd_ = kInvalid; }

Socket& Socket::operator=(Socket&& other) noexcept {
    if (this != &other) {
        close();
        fd_ = other.fd_;
        other.fd_ = kInvalid;
    }
    return *this;
}

bool Socket::isValid() const { return fd_ != kInvalid; }

NativeSocket Socket::native() const { return fd_; }

bool Socket::waitReadable(std::chrono::milliseconds timeout, std::string& error) {
    return wait(false, timeout, error);
}

bool Socket::waitWritable(std::chrono::milliseconds timeout, std::string& error) {
    return wait(true, timeout, error);
}

void Socket::close() {
    nativeClose(fd_);
    fd_ = kInvalid;
}

std::string Socket::lastError() {
    return "socket error " + std::to_string(lastErrorCode());
}

bool Socket::setNonBlocking(bool enabled, std::string& error) {
#ifdef _WIN32
    u_long mode = enabled ? 1 : 0;
    if (ioctlsocket(fd_, FIONBIO, &mode) != 0) {
        error = "failed to set non-blocking: " + lastError();
        return false;
    }
#else
    int flags = fcntl(fd_, F_GETFL, 0);
    if (flags < 0) {
        error = "fcntl get failed: " + lastError();
        return false;
    }
    if (enabled) {
        flags |= O_NONBLOCK;
    } else {
        flags &= ~O_NONBLOCK;
    }
    if (fcntl(fd_, F_SETFL, flags) < 0) {
        error = "fcntl set failed: " + lastError();
        return false;
    }
#endif
    return true;
}

bool Socket::wait(bool for_write, std::chrono::milliseconds timeout, std::string& error) {
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(fd_, &fds);

    timeval tv{};
    const auto ms = timeout.count();
    tv.tv_sec = static_cast<long>(ms / 1000);
    tv.tv_usec = static_cast<long>((ms % 1000) * 1000);

#ifdef _WIN32
    const int nfds = 0;
#else
    const int nfds = fd_ + 1;
#endif

    const int ready = ::select(nfds,
                               for_write ? nullptr : &fds,
                               for_write ? &fds : nullptr,
                               nullptr,
                               &tv);
    if (ready == 0) {
        error = "timed out";
        return false;
    }
    if (ready < 0) {
        error = "select failed: " + lastError();
        return false;
    }
    return true;
}

bool Socket::connectTo(const std::string& host,
                       std::uint16_t port,
                       std::chrono::milliseconds timeout,
                       std::string& error) {
    if (!ensureWinsock(error)) {
        return false;
    }

    close();

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo* result = nullptr;
    const int lookup = getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &result);
    if (lookup != 0 || result == nullptr) {
        error = "DNS lookup failed for " + host;
        return false;
    }

    bool connected = false;
    for (addrinfo* info = result; info != nullptr; info = info->ai_next) {
        fd_ = ::socket(info->ai_family, info->ai_socktype, info->ai_protocol);
        if (!isValid()) {
            continue;
        }

        if (!setNonBlocking(true, error)) {
            close();
            continue;
        }

        const int rc = ::connect(fd_, info->ai_addr, static_cast<int>(info->ai_addrlen));
        if (rc == 0) {
            connected = true;
            break;
        }

        if (!wouldBlock(lastErrorCode())) {
            close();
            continue;
        }

        if (!wait(true, timeout, error)) {
            close();
            continue;
        }

        int so_error = 0;
        socklen_t len = sizeof(so_error);
        if (getsockopt(fd_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_error), &len) != 0 ||
            so_error != 0) {
            error = "connect failed";
            close();
            continue;
        }

        connected = true;
        break;
    }

    freeaddrinfo(result);

    if (!connected) {
        if (error.empty()) {
            error = "could not connect to " + host + ":" + std::to_string(port);
        }
        return false;
    }

    error.clear();
    return true;
}

bool Socket::sendAll(const char* data,
                     std::size_t length,
                     std::chrono::milliseconds timeout,
                     std::string& error) {
    std::size_t sent_total = 0;
    while (sent_total < length) {
        if (!wait(true, timeout, error)) {
            return false;
        }

        const int sent = ::send(fd_, data + sent_total, static_cast<int>(length - sent_total), 0);
        if (sent > 0) {
            sent_total += static_cast<std::size_t>(sent);
            continue;
        }
        if (sent < 0 && wouldBlock(lastErrorCode())) {
            continue;
        }
        error = "send failed: " + lastError();
        return false;
    }
    return true;
}

bool Socket::recvSome(std::string& out,
                      std::chrono::milliseconds timeout,
                      std::string& error,
                      std::size_t max_bytes) {
    if (!wait(false, timeout, error)) {
        return false;
    }

    out.assign(max_bytes, '\0');
    const int received = ::recv(fd_, &out[0], static_cast<int>(max_bytes), 0);
    if (received <= 0) {
        error = "recv failed: " + lastError();
        out.clear();
        return false;
    }
    out.resize(static_cast<std::size_t>(received));
    return true;
}

}  // namespace poller
