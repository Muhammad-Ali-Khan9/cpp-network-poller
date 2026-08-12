#pragma once

#include "IPoller.h"

namespace poller {

class IcmpPoller : public IPoller {
public:
    PollResult poll(const PollTarget& target) override;
};

}  // namespace poller
