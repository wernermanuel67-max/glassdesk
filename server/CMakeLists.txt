cmake_minimum_required(VERSION 3.20)
project(manu_second_screen_server VERSION 0.7.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MSS_BUILD_TESTS "Build automated unit and integration tests" ON)

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(PkgConfig REQUIRED)

pkg_check_modules(AVAHI REQUIRED IMPORTED_TARGET avahi-client)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavutil libswscale)
pkg_check_modules(TURBOJPEG REQUIRED IMPORTED_TARGET libturbojpeg)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(SDBUS REQUIRED IMPORTED_TARGET sdbus-c++)

add_library(mss_core STATIC
    src/core/logger.cpp
    src/core/stream_session.cpp
    src/core/system_monitor.cpp
    src/config/config.cpp
    src/network/protocol.cpp
    src/network/tls_context.cpp
    src/network/mdns_advertiser.cpp
    src/network/control_server.cpp
    src/network/udp_video_streamer.cpp
    src/network/web_server.cpp
    src/capture/test_pattern_capture.cpp
    src/capture/pipewire_capture.cpp
    src/encoder/x264_encoder.cpp
    src/encoder/turbojpeg_encoder.cpp
    src/display/linux/linux_portal_display.cpp
)

target_include_directories(mss_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_options(mss_core PRIVATE -Wall -Wextra -Wpedantic)

target_link_libraries(mss_core
    PUBLIC
        Threads::Threads
        OpenSSL::SSL
        OpenSSL::Crypto
        PkgConfig::AVAHI
        PkgConfig::FFMPEG
        PkgConfig::TURBOJPEG
        PkgConfig::PIPEWIRE
        PkgConfig::SDBUS
)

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
        tests/test_video_pipeline.cpp
        tests/test_web_server.cpp
    )

    target_link_libraries(mss_tests PRIVATE mss_core GTest::gtest_main)
    target_compile_options(mss_tests PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_definitions(mss_tests PRIVATE MSS_PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")

    include(GoogleTest)
    gtest_discover_tests(mss_tests)
endif()
