#pragma once

#include "IPoller.h"
#include "IReporter.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace poller {

struct TargetState {
    bool confirmed{false};
    bool up{false};
    int consecutive_ok{0};
    int consecutive_fail{0};
};

class PollScheduler {
public:
    void addTarget(PollTarget target);
    void setPoller(Protocol protocol, std::unique_ptr<IPoller> poller);
    void addReporter(std::shared_ptr<IReporter> reporter);
    void setConfigPath(std::string path);
    void requestReload();

    void run();
    int runOnce();
    void stop();

private:
    PollResult pollOne(const PollTarget& target);
    PollResult pollWithRetries(const PollTarget& target);
    void publish(const PollResult& result);
    bool maybeReload(std::vector<PollTarget>& targets,
                     std::vector<TargetState>& states,
                     std::vector<std::chrono::steady_clock::time_point>& next_due);

    std::vector<PollTarget> targets_;
    std::map<Protocol, std::unique_ptr<IPoller>> pollers_;
    std::vector<std::shared_ptr<IReporter>> reporters_;
    std::atomic<bool> running_{false};
    std::atomic<bool> reload_requested_{false};
    std::mutex mutex_;
    std::string config_path_;
    std::filesystem::file_time_type config_mtime_{};
};

}  // namespace poller
