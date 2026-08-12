#pragma once

#include "IPoller.h"

namespace poller {

PollResult pollSecureHttp(const PollTarget& target);

class HttpsPoller : public IPoller {
public:
    PollResult poll(const PollTarget& target) override;
};

class TlsPoller : public IPoller {
public:
    PollResult poll(const PollTarget& target) override;
};

}  // namespace poller
