#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <sstream>
#include <thread>

#include "mss/config/config.hpp"
#include "mss/core/logger.hpp"
#include "mss/network/control_server.hpp"

namespace {
std::atomic<bool> g_stop_requested{false};

void signal_handler(int) {
    g_stop_requested.store(true);
}
}  // namespace

int main(int argc, char* argv[]) {
    const auto parsed = mss::parse_cli_args(argc, argv);
    if (!parsed.config) {
        std::cerr << "Fehler: " << parsed.error << "\n\n"
                  << mss::format_cli_help(argv[0]);
        return 1;
    }

    const auto& cfg = *parsed.config;
    if (cfg.show_help) {
        std::cout << mss::format_cli_help(argv[0]);
        return 0;
    }

    mss::Logger::set_level(cfg.log_level);

    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
    std::signal(SIGPIPE, SIG_IGN);

    mss::net::ControlCallbacks callbacks;
    callbacks.on_client_connected = [](const mss::net::ClientSessionInfo& info) {
        std::ostringstream oss;
        oss << "Client akzeptiert: '" << info.device_name << "' (" << info.peer_ip
            << ") -> " << info.width << "x" << info.height << " @ " << info.fps
            << " FPS (Client-UDP-Port " << info.client_udp_port << ")";
        mss::Logger::log(mss::LogLevel::Info, "Session", oss.str());
    };
    callbacks.on_config_updated = [](const mss::proto::ConfigUpdateMessage& upd) {
        std::ostringstream oss;
        oss << "Konfigurations-Update: " << upd.width << "x" << upd.height
            << " @ " << upd.fps << " FPS, " << upd.bitrate_kbps << " kbps";
        mss::Logger::log(mss::LogLevel::Info, "Session", oss.str());
    };
    callbacks.on_client_disconnected = [](uint8_t reason) {
        mss::Logger::log(mss::LogLevel::Info, "Session", "Client getrennt (Grund=" + std::to_string(reason) + ")");
    };

    mss::net::ControlServer server(cfg, std::move(callbacks));
    if (!server.start()) {
        return 1;
    }

    mss::Logger::log(mss::LogLevel::Info, "Main", "Manu Second Screen Server bereit. Beenden mit Strg+C.");
    while (!g_stop_requested.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    server.stop();
    return 0;
}
