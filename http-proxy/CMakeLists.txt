cmake_minimum_required(VERSION 3.22)
project(http_proxy VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(ENABLE_ASAN "Enable AddressSanitizer" OFF)

find_package(Threads REQUIRED)

add_executable(http_proxy
        src/main.cpp
        src/core/Config.cpp
        src/core/Logger.cpp
        src/core/SignalHandler.cpp
        src/core/ProxyServer.cpp
        src/net/Socket.cpp
        src/net/EventLoop.cpp
        src/net/DnsResolver.cpp
        src/net/UpstreamSession.cpp
        src/net/ClientSession.cpp
        src/http/HttpParser.cpp
        src/http/HttpBuilder.cpp
        src/cache/CacheEntry.cpp
        src/cache/CacheManager.cpp
        src/cache/CacheGCWorker.cpp
)

target_include_directories(http_proxy PRIVATE src)

target_compile_options(http_proxy PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Werror
)

if(ENABLE_TSAN)
    target_compile_options(http_proxy PRIVATE -fsanitize=thread -g -O1)
    target_link_options(http_proxy PRIVATE -fsanitize=thread)
elseif(ENABLE_ASAN)
    target_compile_options(http_proxy PRIVATE -fsanitize=address,undefined -g -O1)
    target_link_options(http_proxy PRIVATE -fsanitize=address,undefined)
endif()

target_link_libraries(http_proxy PRIVATE Threads::Threads)