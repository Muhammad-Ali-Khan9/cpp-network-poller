#pragma once

#include "IReporter.h"

namespace poller {

class ConsoleReporter : public IReporter {
public:
    void report(const PollResult& result) override;
};

}  // namespace poller
