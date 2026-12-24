cmake_minimum_required(VERSION 3.20)
project(manu_second_screen_server VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MSS_BUILD_TESTS "Build automated unit and integration tests" ON)

add_library(mss_core STATIC
    src/core/logger.cpp
    src/config/config.cpp
    src/network/protocol.cpp
    src/network/control_server.cpp
)

target_include_directories(mss_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_options(mss_core PRIVATE -Wall -Wextra -Wpedantic)

find_package(Threads REQUIRED)
target_link_libraries(mss_core PUBLIC Threads::Threads)

add_executable(mss_server
    src/main.cpp
)

target_link_libraries(mss_server PRIVATE mss_core)
target_compile_options(mss_server PRIVATE -Wall -Wextra -Wpedantic)

if(MSS_BUILD_TESTS)
    enable_testing()
    find_package(GTest REQUIRED)

    add_executable(mss_tests
        tests/test_config.cpp
        tests/test_protocol.cpp
        tests/test_control_server.cpp
    )

    target_link_libraries(mss_tests PRIVATE mss_core GTest::gtest_main)
    target_compile_options(mss_tests PRIVATE -Wall -Wextra -Wpedantic)

    include(GoogleTest)
    gtest_discover_tests(mss_tests)
endif()
