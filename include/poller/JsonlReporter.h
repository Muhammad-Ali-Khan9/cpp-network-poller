#pragma once

#include "IReporter.h"

#include <fstream>
#include <mutex>
#include <string>

namespace poller {

class JsonlReporter : public IReporter {
public:
    explicit JsonlReporter(std::string path);
    void report(const PollResult& result) override;

private:
    std::string path_;
    std::ofstream out_;
    std::mutex mutex_;
};

}  // namespace poller
