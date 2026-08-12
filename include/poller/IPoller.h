#pragma once

#include "Types.h"

namespace poller {

// Strategy: each protocol implements how a single check is performed.
class IPoller {
public:
    virtual ~IPoller() = default;
    virtual PollResult poll(const PollTarget& target) = 0;
};

}  // namespace poller
