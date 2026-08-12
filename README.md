# C++ - Poller

A C++17 object-oriented network poller. It checks hosts in **parallel**, prints **UP** / **DOWN** when confirmed state changes, and can expose **Prometheus** metrics.

It is a health monitor, not an `epoll` event loop.

## Features

| Check | What “UP” means |
|---|---|
| `tcp` | TCP connect to `host:port` succeeded |
| `http` | HTTP GET matched status/body rules |
| `https` | TLS + HTTP GET, optional cert lifetime |
| `tls` | TLS handshake and certificate not expiring soon |
| `icmp` | ICMP echo (ping) reply |
| `dns` | Hostname resolved (optional expected IP) |
| `udp` | UDP reply (DNS query if port 53) |

Also built in:

- Parallel checks (slow HTTPS does not block ICMP/DNS)
- `--once` for CI (one parallel pass, non-zero exit if anything is down)
- JSON, YAML, or CSV config
- Reload config by saving the file (no restart)
- Prometheus `/metrics`
- Retries, alert-on-change console, JSONL history
- Exact HTTP status / body substring, latency SLO, TLS cert expiry

## Build with g++ (Windows / MSYS2)

```powershell
mkdir build
g++ -std=c++17 -O2 -I include src/*.cpp -lws2_32 -lwinhttp -liphlpapi -lcrypt32 -o build/cpp-poller.exe
```

If `g++` is not on PATH:

```powershell
$env:PATH = "D:\msys64\ucrt64\bin;" + $env:PATH
mkdir build
g++ -std=c++17 -O2 -I include src/*.cpp -lws2_32 -lwinhttp -liphlpapi -lcrypt32 -o build/cpp-poller.exe
```

| Flag | Needed for |
|---|---|
| `-lws2_32` | TCP, HTTP, DNS, UDP, Prometheus HTTP |
| `-lwinhttp` | HTTPS and TLS |
| `-liphlpapi` | ICMP ping |
| `-lcrypt32` | TLS certificate expiry |

```powershell
make
```

## Build with g++ (Linux)

```bash
mkdir -p build
g++ -std=c++17 -O2 -I include src/*.cpp -lssl -lcrypto -o build/cpp-poller
```

## Run

Default config is `config/targets.json`.

```powershell
.\build\cpp-poller.exe --help
```

### Continuous monitor (JSON)

```powershell
.\build\cpp-poller.exe --config config\targets.json
.\build\cpp-poller.exe --config config\targets.json --log logs\poller.jsonl
```

### YAML or CSV

```powershell
.\build\cpp-poller.exe --config config\targets.yaml
.\build\cpp-poller.exe --config config\targets.csv
```

Positional args still work: `cpp-poller.exe config\targets.json logs\poller.jsonl`

### CI / one-shot (`--once`)

Checks every target **once, in parallel**, prints every result, then exits `0` if all are up or `1` if any are down.

```powershell
.\build\cpp-poller.exe --once --config config\targets.json
.\build\cpp-poller.exe --once --config config\targets.yaml
```

Linux:

```bash
./build/cpp-poller --once --config config/targets.json
echo $?
```

### Prometheus metrics

```powershell
.\build\cpp-poller.exe --config config\targets.json --metrics 9100
```

Then scrape:

```powershell
curl http://127.0.0.1:9100/metrics
```

Example series: `poller_up`, `poller_probe_ok`, `poller_latency_ms`, `poller_checks_total`, `poller_consecutive_failures`.

Point Prometheus at `127.0.0.1:9100`. Combine with `--once` if you only want a single pass; the metrics server stops when the process exits.

### Reload without restart

Leave the poller running and save `config/targets.json` (or `.yaml` / `.csv`). It reloads targets and prints `reloaded N targets`.

- Linux: `kill -HUP <pid>` also reloads
- Windows: Ctrl+Break requests a reload

Ctrl+C stops.

## Config

Same fields in JSON, YAML, and CSV.

| Field | Meaning |
|---|---|
| `protocol` | `tcp`, `http`, `https`, `tls`, `icmp`, `dns`, `udp` |
| `name` | Label in console, log, and metrics |
| `host` | Hostname or IP |
| `port` | Port (`0` for icmp/dns) |
| `interval_ms` | Time between checks |
| `timeout_ms` | Per-attempt timeout |
| `path` | HTTP/HTTPS/TLS path |
| `retries` | Extra attempts in the same cycle (`2` = 3 tries) |
| `failure_threshold` | Failed cycles before confirmed DOWN |
| `expected_status` | Exact HTTP code (omit = 200–399) |
| `expected_body` | Substring that must appear in the body |
| `max_latency_ms` | SLO; omit/`0` disables |
| `cert_min_days` | Cert must remain valid at least this many days |
| `extra` | DNS expected IP substring; UDP DNS name if port 53 |

JSON (`config/targets.json`):

```json
{
  "targets": [
    {
      "protocol": "https",
      "name": "google",
      "host": "google.com",
      "port": 443,
      "interval_ms": 5000,
      "timeout_ms": 4000,
      "path": "/",
      "expected_status": 200,
      "max_latency_ms": 2000,
      "cert_min_days": 7
    }
  ]
}
```

YAML (`config/targets.yaml`):

```yaml
targets:
  - protocol: http
    name: my-api
    host: 127.0.0.1
    port: 8080
    path: /health
    expected_status: 200
    expected_body: ok
    max_latency_ms: 500
```

CSV is still supported; do not put commas inside fields. See `config/targets.csv`.

## How checks work

**ICMP** — IPv4 ping. **DNS** — `getaddrinfo`. **UDP** — send and wait for a reply (DNS A query on port 53). **TCP** — connect only. **HTTP/HTTPS** — `GET path` with optional exact status and body. **TLS** — handshake plus certificate lifetime (default 7 days if `cert_min_days` omitted). **Latency SLO** — a successful probe slower than `max_latency_ms` is DOWN.

## Parallelism, retries, alerts

Due targets run on separate threads, so a 1.4s HTTPS check no longer delays ping/DNS.

1. Each cycle retries `1 + retries` times until one attempt succeeds.
2. Confirmed DOWN needs `failure_threshold` failed cycles (not used by `--once`; one failed cycle fails CI).
3. Console prints state changes only (except `--once`, which prints every result).
4. JSONL records every cycle.

## Project layout

```text
include/poller/     interfaces, JSON parser, types
src/                pollers, scheduler, reporters, main
config/             targets.json, targets.yaml, targets.csv
logs/               poller.jsonl (created at runtime)
```

New check types implement `IPoller`. New outputs implement `IReporter`.
