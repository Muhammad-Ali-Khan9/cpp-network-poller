#include "poller/MetricsReporter.h"

#include "poller/NetUtil.h"

#include <cstring>
#include <sstream>
#include <stdexcept>

#ifndef _WIN32
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace poller {
namespace {

#ifdef _WIN32
constexpr NativeListenSocket kInvalidListen = INVALID_SOCKET;
void closeListen(NativeListenSocket fd) {
    if (fd != kInvalidListen) {
        closesocket(fd);
    }
}
#else
constexpr NativeListenSocket kInvalidListen = -1;
void closeListen(NativeListenSocket fd) {
    if (fd != kInvalidListen) {
        ::close(fd);
    }
}
#endif

std::string promEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c == '\\' || c == '"') {
            out += '\\';
        }
        if (c == '\n') {
            out += "\\n";
        } else {
            out += c;
        }
    }
    return out;
}

std::string labels(const MetricsReporter::Sample& sample) {
    std::ostringstream out;
    out << "name=\"" << promEscape(sample.name) << "\",protocol=\"" << promEscape(sample.protocol)
        << "\",host=\"" << promEscape(sample.host) << "\"";
    return out.str();
}

}  // namespace

MetricsReporter::MetricsReporter(std::uint16_t port) : port_(port), listen_(kInvalidListen) {
    std::string error;
    if (!ensureSockets(error)) {
        throw std::runtime_error(error);
    }

    listen_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listen_ == kInvalidListen) {
        throw std::runtime_error("metrics socket failed");
    }

    int yes = 1;
    setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port_);
    if (::bind(listen_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        closeListen(listen_);
        listen_ = kInvalidListen;
        throw std::runtime_error("could not bind metrics port " + std::to_string(port_));
    }
    if (::listen(listen_, 8) != 0) {
        closeListen(listen_);
        listen_ = kInvalidListen;
        throw std::runtime_error("metrics listen failed");
    }

    thread_ = std::thread([this] { serve(); });
}

MetricsReporter::~MetricsReporter() {
    stop_ = true;
    closeListen(listen_);
    listen_ = kInvalidListen;
    if (thread_.joinable()) {
        thread_.join();
    }
}

void MetricsReporter::report(const PollResult& result) {
    std::lock_guard<std::mutex> lock(mutex_);
    Sample& sample = samples_[result.target_name];
    sample.name = result.target_name;
    sample.protocol = protocolName(result.protocol);
    sample.host = result.host;
    sample.up = result.up;
    sample.probe_ok = result.probe_ok;
    sample.latency_ms = result.latency.count();
    sample.consecutive_failures = result.consecutive_failures;
    sample.consecutive_successes = result.consecutive_successes;
    if (result.probe_ok) {
        ++sample.checks_ok;
    } else {
        ++sample.checks_fail;
    }
}

std::string MetricsReporter::scrape() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::ostringstream out;
    out << "# HELP poller_up 1 if the target's confirmed state is up\n"
        << "# TYPE poller_up gauge\n";
    for (const auto& kv : samples_) {
        out << "poller_up{" << labels(kv.second) << "} " << (kv.second.up ? 1 : 0) << "\n";
    }
    out << "# HELP poller_probe_ok 1 if the last probe succeeded\n"
        << "# TYPE poller_probe_ok gauge\n";
    for (const auto& kv : samples_) {
        out << "poller_probe_ok{" << labels(kv.second) << "} " << (kv.second.probe_ok ? 1 : 0) << "\n";
    }
    out << "# HELP poller_latency_ms Last probe latency in milliseconds\n"
        << "# TYPE poller_latency_ms gauge\n";
    for (const auto& kv : samples_) {
        out << "poller_latency_ms{" << labels(kv.second) << "} " << kv.second.latency_ms << "\n";
    }
    out << "# HELP poller_checks_total Total probe attempts by result\n"
        << "# TYPE poller_checks_total counter\n";
    for (const auto& kv : samples_) {
        out << "poller_checks_total{" << labels(kv.second) << ",result=\"ok\"} " << kv.second.checks_ok << "\n";
        out << "poller_checks_total{" << labels(kv.second) << ",result=\"fail\"} " << kv.second.checks_fail
            << "\n";
    }
    out << "# HELP poller_consecutive_failures Consecutive failed cycles\n"
        << "# TYPE poller_consecutive_failures gauge\n";
    for (const auto& kv : samples_) {
        out << "poller_consecutive_failures{" << labels(kv.second) << "} " << kv.second.consecutive_failures
            << "\n";
    }
    return out.str();
}

void MetricsReporter::serve() {
    while (!stop_) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(listen_, &fds);
        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 200000;
#ifdef _WIN32
        const int nfds = 0;
#else
        const int nfds = listen_ + 1;
#endif
        const int ready = ::select(nfds, &fds, nullptr, nullptr, &tv);
        if (ready <= 0 || stop_) {
            continue;
        }
        const NativeListenSocket client = ::accept(listen_, nullptr, nullptr);
        if (client == kInvalidListen) {
            continue;
        }
        handleClient(client);
        closeListen(client);
    }
}

void MetricsReporter::handleClient(NativeListenSocket client) const {
    char buffer[2048];
    std::string request;
    while (request.find("\r\n\r\n") == std::string::npos && request.size() < sizeof(buffer)) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(client, &fds);
        timeval tv{};
        tv.tv_sec = 2;
#ifdef _WIN32
        const int nfds = 0;
#else
        const int nfds = client + 1;
#endif
        if (::select(nfds, &fds, nullptr, nullptr, &tv) <= 0) {
            break;
        }
        const int n = ::recv(client, buffer, sizeof(buffer), 0);
        if (n <= 0) {
            break;
        }
        request.append(buffer, static_cast<std::size_t>(n));
    }

    const bool metrics = request.find("GET /metrics") != std::string::npos ||
                         request.find("GET / HTTP") != std::string::npos;
    const std::string body = metrics ? scrape() : "not found\n";
    const char* status = metrics ? "200 OK" : "404 Not Found";
    const char* type = metrics ? "text/plain; version=0.0.4; charset=utf-8" : "text/plain";

    std::ostringstream response;
    response << "HTTP/1.1 " << status << "\r\n"
             << "Content-Type: " << type << "\r\n"
             << "Content-Length: " << body.size() << "\r\n"
             << "Connection: close\r\n"
             << "\r\n"
             << body;
    const std::string wire = response.str();
    ::send(client, wire.data(), static_cast<int>(wire.size()), 0);
}

}  // namespace poller
