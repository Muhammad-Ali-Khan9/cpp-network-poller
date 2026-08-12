#pragma once

#include "Types.h"

#include <sstream>
#include <string>

namespace poller {

inline PollResult baseResult(const PollTarget& target) {
    PollResult result;
    result.target_name = target.name;
    result.host = target.host;
    result.port = target.port;
    result.protocol = target.protocol;
    result.timestamp = std::chrono::system_clock::now();
    return result;
}

inline std::string httpPath(const PollTarget& target) {
    if (target.path.empty()) {
        return "/";
    }
    return target.path.front() == '/' ? target.path : ("/" + target.path);
}

inline std::string buildHttpGet(const PollTarget& target) {
    std::ostringstream request;
    request << "GET " << httpPath(target) << " HTTP/1.0\r\n"
            << "Host: " << target.host << "\r\n"
            << "User-Agent: cpp-poller/1.0\r\n"
            << "Connection: close\r\n"
            << "\r\n";
    return request.str();
}

inline int parseHttpStatus(const std::string& response) {
    const auto first_space = response.find(' ');
    if (first_space == std::string::npos) {
        return -1;
    }
    const auto second_space = response.find(' ', first_space + 1);
    const auto code = response.substr(
        first_space + 1,
        (second_space == std::string::npos ? std::string::npos : second_space - first_space - 1));
    try {
        return std::stoi(code);
    } catch (...) {
        return -1;
    }
}

inline std::string httpBody(const std::string& response) {
    const auto pos = response.find("\r\n\r\n");
    if (pos == std::string::npos) {
        const auto alt = response.find("\n\n");
        if (alt == std::string::npos) {
            return {};
        }
        return response.substr(alt + 2);
    }
    return response.substr(pos + 4);
}

inline const char* httpKind(Protocol protocol) {
    return protocol == Protocol::Https || protocol == Protocol::Tls ? "HTTPS" : "HTTP";
}

inline void applyHttpExpectations(PollResult& result,
                                  const PollTarget& target,
                                  int status,
                                  const std::string& body) {
    const char* kind = httpKind(result.protocol);
    if (status < 0) {
        result.up = false;
        result.message = "invalid HTTP response";
        return;
    }

    const bool status_ok = target.expected_status > 0 ? (status == target.expected_status)
                                                      : (status >= 200 && status < 400);
    if (!status_ok) {
        result.up = false;
        result.message = std::string(kind) + " " + std::to_string(status);
        if (target.expected_status > 0) {
            result.message += " (expected " + std::to_string(target.expected_status) + ")";
        }
        return;
    }

    if (!target.expected_body.empty() && body.find(target.expected_body) == std::string::npos) {
        result.up = false;
        result.message = std::string(kind) + " " + std::to_string(status) + " missing \"" +
                         target.expected_body + "\"";
        return;
    }

    result.up = true;
    result.message = std::string(kind) + " " + std::to_string(status);
    if (!target.expected_body.empty()) {
        result.message += " body ok";
    }
}

inline int effectiveCertMinDays(const PollTarget& target) {
    if (target.protocol == Protocol::Tls && target.cert_min_days <= 0) {
        return 7;
    }
    return target.cert_min_days;
}

inline void applyCertDays(PollResult& result, int days_left, int min_days) {
    if (days_left < 0) {
        result.up = false;
        result.message = "TLS certificate expired";
        return;
    }
    if (min_days > 0 && days_left < min_days) {
        result.up = false;
        result.message = "TLS certificate expires in " + std::to_string(days_left) +
                         " days (need >= " + std::to_string(min_days) + ")";
        return;
    }
    result.message += "; cert " + std::to_string(days_left) + "d";
}

inline void applyLatencySlo(const PollTarget& target, PollResult& result) {
    if (target.max_latency.count() <= 0 || !result.up) {
        return;
    }
    if (result.latency > target.max_latency) {
        result.up = false;
        result.message += " (latency " + std::to_string(result.latency.count()) + "ms exceeds SLO " +
                          std::to_string(target.max_latency.count()) + "ms)";
    }
}

}  // namespace poller
