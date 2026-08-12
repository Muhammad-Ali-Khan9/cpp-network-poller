#include "poller/PollScheduler.h"

#include "poller/ConfigLoader.h"
#include "poller/HttpProtocol.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace poller {
namespace {

void applyConfirmedState(const PollTarget& target, TargetState& state, PollResult& result) {
    result.probe_ok = result.up;
    if (result.probe_ok) {
        ++state.consecutive_ok;
        state.consecutive_fail = 0;
    } else {
        ++state.consecutive_fail;
        state.consecutive_ok = 0;
    }

    result.consecutive_failures = state.consecutive_fail;
    result.consecutive_successes = state.consecutive_ok;
    result.state_changed = false;

    const int fail_needed = std::max(1, target.failure_threshold);
    const int ok_needed = std::max(1, target.success_threshold);

    if (!state.confirmed) {
        if (result.probe_ok && state.consecutive_ok >= ok_needed) {
            state.confirmed = true;
            state.up = true;
            result.state_changed = true;
        } else if (!result.probe_ok && state.consecutive_fail >= fail_needed) {
            state.confirmed = true;
            state.up = false;
            result.state_changed = true;
        }
    } else if (state.up && state.consecutive_fail >= fail_needed) {
        state.up = false;
        result.state_changed = true;
    } else if (!state.up && state.consecutive_ok >= ok_needed) {
        state.up = true;
        result.state_changed = true;
    }

    result.confirmed = state.confirmed;
    result.up = state.confirmed ? state.up : false;
}

}  // namespace

void PollScheduler::addTarget(PollTarget target) {
    std::lock_guard<std::mutex> lock(mutex_);
    targets_.push_back(std::move(target));
}

void PollScheduler::setPoller(Protocol protocol, std::unique_ptr<IPoller> poller) {
    std::lock_guard<std::mutex> lock(mutex_);
    pollers_[protocol] = std::move(poller);
}

void PollScheduler::addReporter(std::shared_ptr<IReporter> reporter) {
    std::lock_guard<std::mutex> lock(mutex_);
    reporters_.push_back(std::move(reporter));
}

void PollScheduler::setConfigPath(std::string path) {
    std::lock_guard<std::mutex> lock(mutex_);
    config_path_ = std::move(path);
    if (!config_path_.empty()) {
        config_mtime_ = std::filesystem::last_write_time(config_path_);
    }
}

void PollScheduler::requestReload() { reload_requested_ = true; }

void PollScheduler::stop() { running_ = false; }

PollResult PollScheduler::pollOne(const PollTarget& target) {
    IPoller* poller = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = pollers_.find(target.protocol);
        if (it == pollers_.end() || !it->second) {
            throw std::runtime_error(std::string("no poller registered for ") +
                                     protocolName(target.protocol));
        }
        poller = it->second.get();
    }
    return poller->poll(target);
}

PollResult PollScheduler::pollWithRetries(const PollTarget& target) {
    PollResult last;
    const int max_attempts = 1 + std::max(0, target.retries);
    for (int attempt = 1; attempt <= max_attempts && running_; ++attempt) {
        try {
            last = pollOne(target);
        } catch (const std::exception& ex) {
            last = PollResult{};
            last.target_name = target.name;
            last.host = target.host;
            last.port = target.port;
            last.protocol = target.protocol;
            last.up = false;
            last.message = ex.what();
            last.timestamp = std::chrono::system_clock::now();
        }
        last.attempts = attempt;
        if (last.up) {
            return last;
        }
        if (attempt < max_attempts && running_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    }
    return last;
}

void PollScheduler::publish(const PollResult& result) {
    std::vector<std::shared_ptr<IReporter>> reporters;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        reporters = reporters_;
    }
    for (const auto& reporter : reporters) {
        reporter->report(result);
    }
}

bool PollScheduler::maybeReload(std::vector<PollTarget>& targets,
                                std::vector<TargetState>& states,
                                std::vector<std::chrono::steady_clock::time_point>& next_due) {
    if (config_path_.empty()) {
        return false;
    }

    bool requested = reload_requested_.exchange(false);
    std::filesystem::file_time_type mtime = config_mtime_;
    try {
        mtime = std::filesystem::last_write_time(config_path_);
    } catch (const std::exception&) {
        if (!requested) {
            return false;
        }
    }

    if (!requested && mtime == config_mtime_) {
        return false;
    }

    try {
        auto loaded = ConfigLoader::load(config_path_);
        std::map<std::string, TargetState> by_name;
        for (std::size_t i = 0; i < targets.size(); ++i) {
            by_name[targets[i].name] = states[i];
        }

        targets = std::move(loaded);
        states.assign(targets.size(), {});
        next_due.assign(targets.size(), std::chrono::steady_clock::now());
        for (std::size_t i = 0; i < targets.size(); ++i) {
            const auto it = by_name.find(targets[i].name);
            if (it != by_name.end()) {
                states[i] = it->second;
            }
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            targets_ = targets;
            config_mtime_ = mtime;
        }
        std::cout << "reloaded " << targets.size() << " targets from " << config_path_ << std::endl;
        return true;
    } catch (const std::exception& ex) {
        std::cerr << "reload failed: " << ex.what() << std::endl;
        return false;
    }
}

void PollScheduler::run() {
    running_ = true;

    std::vector<PollTarget> targets;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        targets = targets_;
    }

    std::vector<std::chrono::steady_clock::time_point> next_due(targets.size());
    std::vector<TargetState> states(targets.size());
    const auto now = std::chrono::steady_clock::now();
    for (auto& due : next_due) {
        due = now;
    }

    while (running_) {
        maybeReload(targets, states, next_due);

        const auto loop_now = std::chrono::steady_clock::now();
        auto sleep_until = loop_now + std::chrono::milliseconds(250);
        std::vector<std::size_t> due;

        for (std::size_t i = 0; i < targets.size(); ++i) {
            if (loop_now >= next_due[i]) {
                due.push_back(i);
            } else if (next_due[i] < sleep_until) {
                sleep_until = next_due[i];
            }
        }

        if (!due.empty()) {
            std::vector<std::future<PollResult>> futures;
            futures.reserve(due.size());
            for (const std::size_t i : due) {
                const PollTarget target = targets[i];
                futures.push_back(std::async(std::launch::async, [this, target] {
                    PollResult result = pollWithRetries(target);
                    applyLatencySlo(target, result);
                    return result;
                }));
            }

            for (std::size_t k = 0; k < due.size(); ++k) {
                PollResult result = futures[k].get();
                applyConfirmedState(targets[due[k]], states[due[k]], result);
                publish(result);
                next_due[due[k]] = std::chrono::steady_clock::now() + targets[due[k]].interval;
                if (next_due[due[k]] < sleep_until) {
                    sleep_until = next_due[due[k]];
                }
            }
        }

        if (!running_) {
            break;
        }
        std::this_thread::sleep_until(sleep_until);
    }
}

int PollScheduler::runOnce() {
    running_ = true;

    std::vector<PollTarget> targets;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        targets = targets_;
    }

    const auto start = std::chrono::steady_clock::now();
    std::vector<std::future<PollResult>> futures;
    futures.reserve(targets.size());
    for (const auto& target : targets) {
        futures.push_back(std::async(std::launch::async, [this, target] {
            PollResult result = pollWithRetries(target);
            applyLatencySlo(target, result);
            result.probe_ok = result.up;
            result.confirmed = true;
            result.state_changed = true;
            return result;
        }));
    }

    int failures = 0;
    for (auto& future : futures) {
        PollResult result = future.get();
        if (!result.up) {
            ++failures;
        }
        publish(result);
    }

    running_ = false;
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    std::cout << "once: " << targets.size() << " targets in " << elapsed.count() << "ms, "
              << (targets.size() - static_cast<std::size_t>(failures)) << " up, " << failures << " down"
              << std::endl;
    return failures == 0 ? 0 : 1;
}

}  // namespace poller
