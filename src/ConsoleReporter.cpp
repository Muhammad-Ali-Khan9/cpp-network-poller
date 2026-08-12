#include "poller/ConsoleReporter.h"

#include <ctime>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace poller {
namespace {

std::mutex& consoleMutex() {
    static std::mutex mutex;
    return mutex;
}

void enableAnsi() {
#ifdef _WIN32
    static bool done = false;
    if (done) {
        return;
    }
    HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (handle != INVALID_HANDLE_VALUE && GetConsoleMode(handle, &mode)) {
        SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
    done = true;
#endif
}

std::string formatTime(std::chrono::system_clock::time_point tp) {
    const std::time_t t = std::chrono::system_clock::to_time_t(tp);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    std::ostringstream out;
    out << std::put_time(&local, "%H:%M:%S");
    return out.str();
}

}  // namespace

void ConsoleReporter::report(const PollResult& result) {
    if (!result.state_changed) {
        return;
    }

    enableAnsi();
    std::lock_guard<std::mutex> lock(consoleMutex());

    const char* color = result.up ? "\x1b[32m" : "\x1b[31m";
    const char* reset = "\x1b[0m";

    std::cout << "[" << formatTime(result.timestamp) << "] "
              << color << (result.up ? "UP  " : "DOWN") << reset << " "
              << std::left << std::setw(16) << result.target_name << " "
              << protocolName(result.protocol) << "://" << result.host;
    if (result.port != 0) {
        std::cout << ":" << result.port;
    }
    std::cout << "  " << result.latency.count() << "ms"
              << "  " << result.message;
    if (result.attempts > 1) {
        std::cout << "  attempts=" << result.attempts;
    }
    if (!result.up && result.consecutive_failures > 0) {
        std::cout << "  fails=" << result.consecutive_failures;
    }
    std::cout << std::endl;
}

}  // namespace poller
