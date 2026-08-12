CXX ?= g++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Wpedantic -O2 -I include
LDFLAGS ?=
ifeq ($(OS),Windows_NT)
  LDFLAGS += -lws2_32 -lwinhttp -liphlpapi -lcrypt32
  EXE := build/cpp-poller.exe
else
  LDFLAGS += -lssl -lcrypto
  EXE := build/cpp-poller
endif

SRCS := src/main.cpp src/Socket.cpp src/TcpPoller.cpp src/HttpPoller.cpp \
        src/HttpsPoller.cpp src/IcmpPoller.cpp src/DnsPoller.cpp src/UdpPoller.cpp \
        src/PollerFactory.cpp src/ConsoleReporter.cpp src/JsonlReporter.cpp \
        src/MetricsReporter.cpp src/PollScheduler.cpp src/ConfigLoader.cpp

.PHONY: all clean run

all: $(EXE)

$(EXE): $(SRCS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(SRCS) $(LDFLAGS) -o $@

run: $(EXE)
	$(EXE) --config config/targets.json --log logs/poller.jsonl

clean:
	rm -rf build
