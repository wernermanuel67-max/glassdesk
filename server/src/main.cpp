#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <sstream>
#include <thread>

#include "mss/config/config.hpp"
#include "mss/core/logger.hpp"
#include "mss/core/stream_session.hpp"
#include "mss/network/control_server.hpp"
#include "mss/network/mdns_advertiser.hpp"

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

    mss::StreamSession session(cfg);

    mss::net::ControlCallbacks callbacks;
    callbacks.on_client_connected = [&](const mss::net::ClientSessionInfo& info) {
        std::ostringstream oss;
        oss << "iPad verbunden: '" << info.device_name << "' (" << info.peer_ip
            << ") -> " << info.width << "x" << info.height << " @ " << info.fps << " FPS";
        mss::Logger::log(mss::LogLevel::Info, "Main", oss.str());
        session.start(info);
    };
    callbacks.on_config_updated = [&](const mss::proto::ConfigUpdateMessage& upd) {
        session.update_config(upd);
    };
    callbacks.on_keyframe_requested = [&]() {
        session.request_keyframe();
    };
    callbacks.on_input_event = [&](const mss::proto::InputEventMessage& evt) {
        session.inject_input(evt);
    };
    callbacks.on_client_disconnected = [&](uint8_t reason) {
        mss::Logger::log(mss::LogLevel::Info, "Main",
                         "iPad getrennt (Grund=" + std::to_string(reason) + ") – beende virtuellen Monitor.");
        session.stop();
    };

    mss::net::ControlServer server(cfg, std::move(callbacks));
    if (!server.start()) {
        return 1;
    }

    mss::net::MdnsAdvertiser mdns;
    if (cfg.use_mdns) {
        mdns.start(mss::net::MdnsServiceInfo{
            .service_name = cfg.server_name,
            .control_port = server.bound_port(),
            .video_port = cfg.video_port,
            .width = cfg.width,
            .height = cfg.height,
            .fps = cfg.fps,
            .tls_enabled = cfg.use_tls,
            .fingerprint = server.tls_fingerprint(),
        });
    }

    mss::Logger::log(mss::LogLevel::Info, "Main",
                     "Manu Second Screen Server bereit (Modus: " + cfg.capture_mode + "). Beenden mit Strg+C.");
    while (!g_stop_requested.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    mdns.stop();
    server.stop();
    session.stop();
    return 0;
}
