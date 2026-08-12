#include "poller/PollerFactory.h"

#include "poller/DnsPoller.h"
#include "poller/HttpPoller.h"
#include "poller/HttpsPoller.h"
#include "poller/IcmpPoller.h"
#include "poller/TcpPoller.h"
#include "poller/UdpPoller.h"

#include <stdexcept>

namespace poller {

std::unique_ptr<IPoller> PollerFactory::create(Protocol protocol) {
    switch (protocol) {
        case Protocol::Tcp:
            return std::make_unique<TcpPoller>();
        case Protocol::Http:
            return std::make_unique<HttpPoller>();
        case Protocol::Https:
            return std::make_unique<HttpsPoller>();
        case Protocol::Icmp:
            return std::make_unique<IcmpPoller>();
        case Protocol::Dns:
            return std::make_unique<DnsPoller>();
        case Protocol::Udp:
            return std::make_unique<UdpPoller>();
        case Protocol::Tls:
            return std::make_unique<TlsPoller>();
    }
    throw std::invalid_argument("unsupported protocol");
}

}  // namespace poller
