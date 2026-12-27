#include <atomic>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>

#include "mss/config/config.hpp"
#include "mss/core/logger.hpp"
#include "mss/core/stream_session.hpp"
#include "mss/core/system_monitor.hpp"
#include "mss/network/control_server.hpp"
#include "mss/network/mdns_advertiser.hpp"
#include "mss/network/web_server.hpp"

namespace {
std::atomic<bool> g_stop_requested{false};

void signal_handler(int) {
    g_stop_requested.store(true);
}

std::filesystem::path resolve_web_root(const std::string& configured, const char* argv0) {
    if (!configured.empty()) {
        return configured;
    }
    std::error_code ec;
    const auto exe_dir = std::filesystem::canonical(argv0, ec).parent_path();
    for (const auto& candidate : {
             std::filesystem::current_path() / "web",
             exe_dir / "web",
             exe_dir / ".." / "web",
             exe_dir / ".." / ".." / "web",
         }) {
        if (std::filesystem::exists(candidate / "index.html", ec)) {
            return std::filesystem::canonical(candidate, ec);
        }
    }
    return std::filesystem::current_path() / "web";
}

struct WebSessionEntry {
    std::shared_ptr<mss::StreamSession> session;
    size_t slot_index = 0;
};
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

    // 1. Native iPad App Control Server (TLS + UDP H.264)
    mss::StreamSession native_session(cfg);
    mss::net::ControlCallbacks callbacks;
    callbacks.on_client_connected = [&](const mss::net::ClientSessionInfo& info) {
        mss::Logger::log(mss::LogLevel::Info, "Main",
                         "Native iPad-App verbunden: '" + info.device_name + "' (" + info.peer_ip + ")");
        native_session.start(info);
    };
    callbacks.on_config_updated = [&](const mss::proto::ConfigUpdateMessage& upd) {
        native_session.update_config(upd);
    };
    callbacks.on_keyframe_requested = [&]() {
        native_session.request_keyframe();
    };
    callbacks.on_input_event = [&](const mss::proto::InputEventMessage& evt) {
        native_session.inject_input(evt);
    };
    callbacks.on_client_disconnected = [&](uint8_t) {
        mss::Logger::log(mss::LogLevel::Info, "Main", "Nativer Client getrennt – beende virtuellen Monitor.");
        native_session.stop();
    };

    mss::net::ControlServer server(cfg, std::move(callbacks));
    if (!server.start()) {
        return 1;
    }

    // 2. Multi-iPad PWA Web-Server (1..N gleichzeitige Zweitmonitore + Spotify HUD + Dashboard)
    mss::SystemMonitor sys_monitor;
    std::mutex sessions_mutex;
    std::unordered_map<uint64_t, WebSessionEntry> web_sessions;

    const auto web_root = resolve_web_root(cfg.web_root, argv[0]);
    mss::net::WebServer* web_ptr = nullptr;
    mss::net::WebCallbacks web_cbs;

    web_cbs.on_stats_requested = [&]() { return sys_monitor.snapshot_json(); };
    web_cbs.on_media_requested = [&]() { return sys_monitor.media_json(); };
    web_cbs.on_mixer_requested = [&]() { return sys_monitor.mixer_json(); };
    web_cbs.on_monitors_requested = []() { return mss::SystemMonitor::monitors_json(); };
    web_cbs.on_layout_preset_requested = [](const std::string& p) { return mss::SystemMonitor::apply_layout_preset(p); };
    web_cbs.on_layout_coords_requested = [](const std::string& s) { return mss::SystemMonitor::apply_layout_coords(s); };
    web_cbs.on_pc_mute_requested = [](bool mute) { return mss::SystemMonitor::set_pc_mute(mute); };
    web_cbs.on_lan_ip_requested = []() { return mss::SystemMonitor::detect_lan_ip(); };
    web_cbs.on_desktop_env_requested = []() { return mss::SystemMonitor::detect_desktop_env(); };
    web_cbs.on_cover_path_requested = [&]() { return sys_monitor.current_local_cover_path(); };
    web_cbs.on_seek_requested = [](double sec) { return mss::SystemMonitor::set_media_position(sec); };
    web_cbs.on_volume_requested = [](int pct) { return mss::SystemMonitor::set_volume_percent(pct); };
    web_cbs.on_app_volume_requested = [](uint32_t id, int pct) { return mss::SystemMonitor::set_app_volume(id, pct); };
    web_cbs.on_app_mute_requested = [](uint32_t id) { return mss::SystemMonitor::toggle_app_mute(id); };
    web_cbs.on_search_results_requested = [](const std::string& q) { return mss::SystemMonitor::search_tracks_json(q); };
    web_cbs.on_play_uri_requested = [](const std::string& uri) { return mss::SystemMonitor::play_uri(uri); };
    web_cbs.on_search_requested = [](const std::string& target, const std::string& query) {
        return mss::SystemMonitor::search_and_play(target, query);
    };
    web_cbs.on_action_requested = [](const std::string& action_id) {
        return mss::SystemMonitor::execute_action(action_id);
    };

    web_cbs.on_client_connected = [&](const mss::net::WebClientRequest& req) {
        auto sess = std::make_shared<mss::StreamSession>(cfg);
        size_t slot_idx = 0;
        {
            std::lock_guard<std::mutex> lock(sessions_mutex);
            slot_idx = web_sessions.size();
            web_sessions[req.client_id] = WebSessionEntry{sess, slot_idx};
        }

        std::ostringstream oss;
        oss << "Client #" << req.client_id << " (Slot " << slot_idx << ", " << req.codec << ") verbunden ("
            << req.peer_ip << ") -> " << req.width << "x" << req.height << " @ " << req.fps << " FPS";
        mss::Logger::log(mss::LogLevel::Info, "Main", oss.str());

        const uint64_t cid = req.client_id;
        if (req.codec == "h264") {
            sess->start_web_h264(
                req.width, req.height, req.fps, req.bitrate_kbps,
                [&web_ptr, cid, last_cursor = false, last_top = false](
                    uint16_t w, uint16_t h, const std::vector<uint8_t>& annexb, bool is_keyframe,
                    bool cursor_present, bool cursor_at_top) mutable {
                    if (!web_ptr) return;
                    if (cursor_present != last_cursor || cursor_at_top != last_top) {
                        const std::string ev =
                            std::string("{\"type\":\"cursor_state\",\"present\":") +
                            (cursor_present ? "true" : "false") + ",\"top\":" +
                            (cursor_at_top ? "true" : "false") + "}";
                        web_ptr->send_text_event(cid, ev);
                        last_cursor = cursor_present;
                        last_top = cursor_at_top;
                    }
                    web_ptr->send_h264_frame(cid, w, h, annexb, is_keyframe);
                });
        } else {
            sess->start_web(
                req.width, req.height, req.fps, req.quality,
                [&web_ptr, cid, last_cursor = false, last_top = false](
                    uint16_t w, uint16_t h, const std::vector<uint8_t>& jpeg,
                    bool cursor_present, bool cursor_at_top) mutable {
                    if (!web_ptr) return;
                    if (cursor_present != last_cursor || cursor_at_top != last_top) {
                        const std::string ev =
                            std::string("{\"type\":\"cursor_state\",\"present\":") +
                            (cursor_present ? "true" : "false") + ",\"top\":" +
                            (cursor_at_top ? "true" : "false") + "}";
                        web_ptr->send_text_event(cid, ev);
                        last_cursor = cursor_present;
                        last_top = cursor_at_top;
                    }
                    web_ptr->send_jpeg_frame(cid, w, h, jpeg);
                });
        }
    };

    web_cbs.on_quality_changed = [&](uint64_t client_id, int q) {
        std::lock_guard<std::mutex> lock(sessions_mutex);
        if (const auto it = web_sessions.find(client_id); it != web_sessions.end()) {
            it->second.session->update_jpeg_quality(q);
        }
    };

    web_cbs.on_dock_changed = [&](uint64_t client_id, const std::string& pos, const std::string& anchor) {
        size_t slot_idx = 0;
        {
            std::lock_guard<std::mutex> lock(sessions_mutex);
            if (const auto it = web_sessions.find(client_id); it != web_sessions.end()) {
                slot_idx = it->second.slot_index;
            }
        }
        mss::SystemMonitor::dock_virtual_monitor(pos, slot_idx, anchor);
    };

    web_cbs.on_input_event = [&](uint64_t client_id, const mss::proto::InputEventMessage& evt) {
        std::shared_ptr<mss::StreamSession> sess;
        {
            std::lock_guard<std::mutex> lock(sessions_mutex);
            if (const auto it = web_sessions.find(client_id); it != web_sessions.end()) {
                sess = it->second.session;
            }
        }
        if (sess) sess->inject_input(evt);
    };

    web_cbs.on_client_disconnected = [&](uint64_t client_id) {
        std::shared_ptr<mss::StreamSession> sess;
        {
            std::lock_guard<std::mutex> lock(sessions_mutex);
            if (const auto it = web_sessions.find(client_id); it != web_sessions.end()) {
                sess = it->second.session;
                web_sessions.erase(it);
            }
        }
        if (sess) {
            mss::Logger::log(mss::LogLevel::Info, "Main",
                             "iPad #" + std::to_string(client_id) + " getrennt – beende dessen virtuellen Monitor.");
            sess->stop();
        }
    };

    mss::net::WebServer web_server(cfg, web_root, std::move(web_cbs));
    web_ptr = &web_server;
    if (!web_server.start()) {
        mss::Logger::log(mss::LogLevel::Warn, "Main", "Web-Server konnte nicht gestartet werden.");
    }

    // 3. mDNS / Bonjour Discovery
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
                     "GlassDesk Server bereit (Multi-iPad aktiv, Modus: " + cfg.capture_mode +
                         ", Web-Root: " + web_root.string() + "). Beenden mit Strg+C.");
    while (!g_stop_requested.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    mdns.stop();
    web_server.stop();
    server.stop();
    native_session.stop();
    {
        std::lock_guard<std::mutex> lock(sessions_mutex);
        for (auto& [id, entry] : web_sessions) {
            if (entry.session) entry.session->stop();
        }
        web_sessions.clear();
    }
    return 0;
}
