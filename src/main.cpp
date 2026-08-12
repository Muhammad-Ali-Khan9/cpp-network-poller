#include "poller/ConfigLoader.h"
#include "poller/ConsoleReporter.h"
#include "poller/JsonlReporter.h"
#include "poller/MetricsReporter.h"
#include "poller/PollScheduler.h"
#include "poller/PollerFactory.h"

#include <csignal>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

poller::PollScheduler* g_scheduler = nullptr;

void requestStop() {
    if (g_scheduler) {
        g_scheduler->stop();
    }
}

void requestReload() {
    if (g_scheduler) {
        g_scheduler->requestReload();
    }
}

#ifdef _WIN32
BOOL WINAPI consoleHandler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_CLOSE_EVENT) {
        requestStop();
        return TRUE;
    }
    if (type == CTRL_BREAK_EVENT) {
        requestReload();
        return TRUE;
    }
    return FALSE;
}
#else
void signalHandler(int signal) {
    if (signal == SIGHUP) {
        requestReload();
        return;
    }
    requestStop();
}
#endif

struct Options {
    std::string config = "config/targets.json";
    std::string log = "logs/poller.jsonl";
    bool once = false;
    bool metrics = false;
    std::uint16_t metrics_port = 9100;
    bool help = false;
};

void printHelp() {
    std::cout
        << "cpp-poller — network health poller\n\n"
        << "Usage:\n"
        << "  cpp-poller [options] [config] [log]\n\n"
        << "Options:\n"
        << "  --config PATH       Config file (.json, .yaml, .yml, .csv)\n"
        << "  --log PATH          JSONL history path\n"
        << "  --once              Check every target once in parallel, then exit\n"
        << "  --metrics [PORT]    Prometheus HTTP /metrics (default 9100)\n"
        << "  --help              Show this help\n\n"
        << "Reload: save the config file while running. Linux also accepts SIGHUP.\n"
        << "Windows Ctrl+Break requests a reload.\n";
}

bool isPort(const std::string& text) {
    if (text.empty()) {
        return false;
    }
    for (char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

Options parseArgs(int argc, char** argv) {
    Options opt;
    std::vector<std::string> positionals;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            opt.help = true;
        } else if (arg == "--once") {
            opt.once = true;
        } else if (arg == "--metrics") {
            opt.metrics = true;
            if (i + 1 < argc && isPort(argv[i + 1])) {
                opt.metrics_port = static_cast<std::uint16_t>(std::stoi(argv[++i]));
            }
        } else if (arg.rfind("--metrics=", 0) == 0) {
            opt.metrics = true;
            opt.metrics_port = static_cast<std::uint16_t>(std::stoi(arg.substr(10)));
        } else if (arg == "--config" && i + 1 < argc) {
            opt.config = argv[++i];
        } else if (arg.rfind("--config=", 0) == 0) {
            opt.config = arg.substr(9);
        } else if (arg == "--log" && i + 1 < argc) {
            opt.log = argv[++i];
        } else if (arg.rfind("--log=", 0) == 0) {
            opt.log = arg.substr(6);
        } else if (!arg.empty() && arg[0] == '-') {
            throw std::runtime_error("unknown option: " + arg + " (try --help)");
        } else {
            positionals.push_back(arg);
        }
    }
    if (!positionals.empty()) {
        opt.config = positionals[0];
    }
    if (positionals.size() >= 2) {
        opt.log = positionals[1];
    }
    return opt;
}

void registerPollers(poller::PollScheduler& scheduler) {
    using poller::Protocol;
    scheduler.setPoller(Protocol::Tcp, poller::PollerFactory::create(Protocol::Tcp));
    scheduler.setPoller(Protocol::Http, poller::PollerFactory::create(Protocol::Http));
    scheduler.setPoller(Protocol::Https, poller::PollerFactory::create(Protocol::Https));
    scheduler.setPoller(Protocol::Icmp, poller::PollerFactory::create(Protocol::Icmp));
    scheduler.setPoller(Protocol::Dns, poller::PollerFactory::create(Protocol::Dns));
    scheduler.setPoller(Protocol::Udp, poller::PollerFactory::create(Protocol::Udp));
    scheduler.setPoller(Protocol::Tls, poller::PollerFactory::create(Protocol::Tls));
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const Options opt = parseArgs(argc, argv);
        if (opt.help) {
            printHelp();
            return 0;
        }

        poller::PollScheduler scheduler;
        g_scheduler = &scheduler;

#ifdef _WIN32
        SetConsoleCtrlHandler(consoleHandler, TRUE);
#else
        std::signal(SIGINT, signalHandler);
        std::signal(SIGTERM, signalHandler);
        std::signal(SIGHUP, signalHandler);
#endif

        registerPollers(scheduler);
        scheduler.addReporter(std::make_shared<poller::ConsoleReporter>());
        scheduler.addReporter(std::make_shared<poller::JsonlReporter>(opt.log));
        std::shared_ptr<poller::MetricsReporter> metrics;
        if (opt.metrics) {
            metrics = std::make_shared<poller::MetricsReporter>(opt.metrics_port);
            scheduler.addReporter(metrics);
        }

        for (auto& target : poller::ConfigLoader::load(opt.config)) {
            scheduler.addTarget(std::move(target));
        }
        scheduler.setConfigPath(opt.config);

        std::cout << "cpp-poller config " << opt.config << "\n"
                  << "jsonl " << opt.log << "\n";
        if (opt.metrics) {
            std::cout << "prometheus http://127.0.0.1:" << opt.metrics_port << "/metrics\n";
        }
        if (opt.once) {
            std::cout << "once mode (parallel)\n";
            return scheduler.runOnce();
        }

        std::cout << "parallel checks; save config to reload (Ctrl+C to stop)" << std::endl;
        scheduler.run();
        std::cout << "stopped\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "error: " << ex.what() << "\n";
        return 1;
    }
}
