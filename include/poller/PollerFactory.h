#pragma once

#include "IPoller.h"

#include <memory>

namespace poller {

class PollerFactory {
public:
    static std::unique_ptr<IPoller> create(Protocol protocol);
};

}  // namespace poller
