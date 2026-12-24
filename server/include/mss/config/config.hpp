#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "mss/core/logger.hpp"

namespace mss {

struct ServerConfig {
    std::string bind_address = "0.0.0.0";
    uint16_t control_port = 48200;
    uint16_t video_port = 48201;
    uint16_t web_port = 8080;
    std::string web_root;  // empty => auto-detect ./web or ../web

    // Default resolution tailored for iPad 8th Gen (4:3 aspect ratio, CPU-friendly on i7-4770)
    uint16_t width = 1620;
    uint16_t height = 1215;
    uint16_t fps = 60;
    uint32_t bitrate_kbps = 8000;

    std::string server_name = "Manu-PC";
    bool use_tls = true;
    bool use_mdns = true;
    std::string cert_dir;            // empty => default ~/.config/manu-second-screen
    std::string capture_mode = "portal";  // "portal" (real virtual monitor) or "test" (animated test pattern)
    uint32_t idle_timeout_sec = 15;
    LogLevel log_level = LogLevel::Info;
    bool show_help = false;
};

struct ConfigParseResult {
    std::optional<ServerConfig> config;
    std::string error;
};

ConfigParseResult parse_cli_args(int argc, const char* const* argv);
std::string format_cli_help(const char* program_name);

}  // namespace mss
