#include "poller/ConfigLoader.h"

#include "poller/MiniJson.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace poller {
namespace {

std::string trim(std::string value) {
    const auto start = value.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) {
        return {};
    }
    const auto end = value.find_last_not_of(" \t\r\n");
    return value.substr(start, end - start + 1);
}

std::string toLower(std::string value) {
    for (char& c : value) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

std::string extensionOf(const std::string& path) {
    const auto slash = path.find_last_of("\\/");
    const auto name = (slash == std::string::npos) ? path : path.substr(slash + 1);
    const auto dot = name.find_last_of('.');
    if (dot == std::string::npos) {
        return {};
    }
    return toLower(name.substr(dot));
}

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("could not open config file: " + path);
    }
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

std::string unquote(std::string value) {
    value = trim(value);
    if (value.size() >= 2 &&
        ((value.front() == '"' && value.back() == '"') || (value.front() == '\'' && value.back() == '\''))) {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

PollTarget targetFromMap(const std::map<std::string, std::string>& fields) {
    const auto require = [&](const char* key) {
        const auto it = fields.find(key);
        if (it == fields.end() || it->second.empty()) {
            throw std::runtime_error(std::string("config target missing ") + key);
        }
        return it->second;
    };
    const auto optional = [&](const char* key) -> std::string {
        const auto it = fields.find(key);
        return it == fields.end() ? std::string{} : it->second;
    };

    PollTarget target;
    target.protocol = parseProtocol(require("protocol"));
    target.name = require("name");
    target.host = require("host");
    if (!optional("port").empty()) {
        target.port = static_cast<std::uint16_t>(std::stoi(optional("port")));
    }
    if (!optional("interval_ms").empty()) {
        target.interval = std::chrono::milliseconds(std::stoll(optional("interval_ms")));
    }
    if (!optional("timeout_ms").empty()) {
        target.timeout = std::chrono::milliseconds(std::stoll(optional("timeout_ms")));
    }
    if (!optional("path").empty()) {
        target.path = optional("path");
    }
    if (!optional("retries").empty()) {
        target.retries = std::stoi(optional("retries"));
    }
    if (!optional("failure_threshold").empty()) {
        target.failure_threshold = std::stoi(optional("failure_threshold"));
    }
    if (!optional("success_threshold").empty()) {
        target.success_threshold = std::stoi(optional("success_threshold"));
    }
    if (!optional("expected_status").empty()) {
        target.expected_status = std::stoi(optional("expected_status"));
    }
    if (!optional("expected_body").empty()) {
        target.expected_body = optional("expected_body");
    }
    if (!optional("max_latency_ms").empty()) {
        target.max_latency = std::chrono::milliseconds(std::stoll(optional("max_latency_ms")));
    }
    if (!optional("cert_min_days").empty()) {
        target.cert_min_days = std::stoi(optional("cert_min_days"));
    }
    if (!optional("extra").empty()) {
        target.extra = optional("extra");
    }
    return target;
}

std::vector<PollTarget> loadCsv(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("could not open config file: " + path);
    }

    std::vector<PollTarget> targets;
    std::string line;
    int line_number = 0;

    while (std::getline(in, line)) {
        ++line_number;
        line = trim(line);
        if (line.empty() || line[0] == '#') {
            continue;
        }

        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string field;
        while (std::getline(ss, field, ',')) {
            cols.push_back(trim(field));
        }
        if (cols.size() < 6) {
            throw std::runtime_error("invalid config on line " + std::to_string(line_number) +
                                     " (need protocol,name,host,port,interval_ms,timeout_ms)");
        }

        std::map<std::string, std::string> fields;
        fields["protocol"] = cols[0];
        fields["name"] = cols[1];
        fields["host"] = cols[2];
        fields["port"] = cols[3];
        fields["interval_ms"] = cols[4];
        fields["timeout_ms"] = cols[5];
        if (cols.size() >= 7) {
            fields["path"] = cols[6];
        }
        if (cols.size() >= 8) {
            fields["retries"] = cols[7];
        }
        if (cols.size() >= 9) {
            fields["failure_threshold"] = cols[8];
        }
        if (cols.size() >= 10) {
            fields["expected_status"] = cols[9];
        }
        if (cols.size() >= 11) {
            fields["expected_body"] = cols[10];
        }
        if (cols.size() >= 12) {
            fields["max_latency_ms"] = cols[11];
        }
        if (cols.size() >= 13) {
            fields["cert_min_days"] = cols[12];
        }
        if (cols.size() >= 14) {
            fields["extra"] = cols[13];
        }
        targets.push_back(targetFromMap(fields));
    }
    return targets;
}

std::vector<PollTarget> loadJson(const std::string& path) {
    const Json root = Json::parse(readFile(path));
    const Json* list = root.get("targets");
    if (list == nullptr || list->type != Json::Type::Array) {
        throw std::runtime_error("JSON config must contain a targets array");
    }

    std::vector<PollTarget> targets;
    for (const auto& item : list->arr) {
        if (item.type != Json::Type::Object) {
            throw std::runtime_error("JSON target must be an object");
        }
        std::map<std::string, std::string> fields;
        for (const auto& kv : item.obj) {
            fields[kv.first] = kv.second.asString();
        }
        targets.push_back(targetFromMap(fields));
    }
    return targets;
}

std::vector<PollTarget> loadYaml(const std::string& path) {
    std::istringstream in(readFile(path));
    std::string line;
    bool in_targets = false;
    std::vector<std::map<std::string, std::string>> items;
    std::map<std::string, std::string> current;

    auto flush = [&]() {
        if (!current.empty()) {
            items.push_back(current);
            current.clear();
        }
    };

    while (std::getline(in, line)) {
        const auto comment = line.find('#');
        if (comment != std::string::npos) {
            line = line.substr(0, comment);
        }
        line = trim(line);
        if (line.empty()) {
            continue;
        }
        if (!in_targets) {
            if (line == "targets:" || line == "targets") {
                in_targets = true;
            }
            continue;
        }
        if (line.rfind("- ", 0) == 0 || line == "-") {
            flush();
            if (line.size() > 2) {
                line = trim(line.substr(1));
            } else {
                continue;
            }
        }
        const auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        const std::string key = trim(line.substr(0, colon));
        const std::string value = unquote(line.substr(colon + 1));
        if (!key.empty()) {
            current[key] = value;
        }
    }
    flush();

    std::vector<PollTarget> targets;
    for (const auto& fields : items) {
        targets.push_back(targetFromMap(fields));
    }
    return targets;
}

}  // namespace

std::vector<PollTarget> ConfigLoader::load(const std::string& path) {
    const std::string ext = extensionOf(path);
    std::vector<PollTarget> targets;
    if (ext == ".json") {
        targets = loadJson(path);
    } else if (ext == ".yaml" || ext == ".yml") {
        targets = loadYaml(path);
    } else {
        targets = loadCsv(path);
    }
    if (targets.empty()) {
        throw std::runtime_error("config file has no targets: " + path);
    }
    return targets;
}

}  // namespace poller
