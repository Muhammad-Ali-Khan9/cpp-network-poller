#pragma once

#include "Types.h"

#include <string>
#include <vector>

namespace poller {

class ConfigLoader {
public:
    static std::vector<PollTarget> load(const std::string& path);
};

}  // namespace poller
