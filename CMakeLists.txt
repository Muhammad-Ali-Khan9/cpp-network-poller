cmake_minimum_required(VERSION 3.16)
project(cpp-poller LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(cpp-poller
    src/main.cpp
    src/Socket.cpp
    src/TcpPoller.cpp
    src/HttpPoller.cpp
    src/HttpsPoller.cpp
    src/IcmpPoller.cpp
    src/DnsPoller.cpp
    src/UdpPoller.cpp
    src/PollerFactory.cpp
    src/ConsoleReporter.cpp
    src/JsonlReporter.cpp
    src/MetricsReporter.cpp
    src/PollScheduler.cpp
    src/ConfigLoader.cpp
)

target_include_directories(cpp-poller PRIVATE include)

if(WIN32)
    target_link_libraries(cpp-poller PRIVATE ws2_32 winhttp iphlpapi crypt32)
else()
    find_package(OpenSSL REQUIRED)
    target_link_libraries(cpp-poller PRIVATE OpenSSL::SSL OpenSSL::Crypto)
endif()

if(MSVC)
    target_compile_options(cpp-poller PRIVATE /W4)
else()
    target_compile_options(cpp-poller PRIVATE -Wall -Wextra -Wpedantic)
endif()
