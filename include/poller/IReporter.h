#pragma once

#include "Types.h"

namespace poller {

// Observer: receives every poll result (console, file, metrics, ...).
class IReporter {
public:
    virtual ~IReporter() = default;
    virtual void report(const PollResult& result) = 0;
};

}  // namespace poller
