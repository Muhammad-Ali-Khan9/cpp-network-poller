#pragma once

#include "IPoller.h"

namespace poller {

class TcpPoller : public IPoller {
public:
    PollResult poll(const PollTarget& target) override;
};

}  // namespace poller
