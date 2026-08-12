#include "poller/JsonlReporter.h"

#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace poller {
namespace {

std::string jsonEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (unsigned char c : text) {
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20) {
                    std::ostringstream hex;
                    hex << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                        << static_cast<int>(c);
                    out += hex.str();
                } else {
                    out += static_cast<char>(c);
                }
                break;
        }
    }
    return out;
}

std::string jsonBool(bool value) { return value ? "true" : "false"; }

std::string formatIso(std::chrono::system_clock::time_point tp) {
    const std::time_t t = std::chrono::system_clock::to_time_t(tp);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &t);
#else
    gmtime_r(&t, &utc);
#endif
    std::ostringstream out;
    out << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return out.str();
}

}  // namespace

JsonlReporter::JsonlReporter(std::string path) : path_(std::move(path)) {
    const std::filesystem::path file(path_);
    if (file.has_parent_path() && !file.parent_path().empty()) {
        std::filesystem::create_directories(file.parent_path());
    }
    out_.open(path_, std::ios::out | std::ios::app);
    if (!out_) {
        throw std::runtime_error("could not open jsonl log: " + path_);
    }
}

void JsonlReporter::report(const PollResult& result) {
    std::lock_guard<std::mutex> lock(mutex_);
    out_ << '{'
         << "\"ts\":\"" << formatIso(result.timestamp) << "\","
         << "\"name\":\"" << jsonEscape(result.target_name) << "\","
         << "\"protocol\":\"" << protocolName(result.protocol) << "\","
         << "\"host\":\"" << jsonEscape(result.host) << "\","
         << "\"port\":" << result.port << ","
         << "\"probe_ok\":" << jsonBool(result.probe_ok) << ","
         << "\"up\":" << jsonBool(result.up) << ","
         << "\"confirmed\":" << jsonBool(result.confirmed) << ","
         << "\"state_changed\":" << jsonBool(result.state_changed) << ","
         << "\"latency_ms\":" << result.latency.count() << ","
         << "\"attempts\":" << result.attempts << ","
         << "\"consecutive_failures\":" << result.consecutive_failures << ","
         << "\"consecutive_successes\":" << result.consecutive_successes << ","
         << "\"message\":\"" << jsonEscape(result.message) << "\""
         << "}\n";
    out_.flush();
}

}  // namespace poller
