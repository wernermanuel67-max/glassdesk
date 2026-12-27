#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "mss/config/config.hpp"
#include "mss/network/protocol.hpp"

namespace mss::net {

struct WebClientRequest {
    uint64_t client_id = 0;
    std::string peer_ip;
    uint16_t width = 1620;
    uint16_t height = 1215;
    uint16_t fps = 60;
    int quality = 75;
    std::string codec = "jpeg";     // "jpeg" (Safari PWA) or "h264" (Native Pi 3 ultra-low-bandwidth)
    uint32_t bitrate_kbps = 3500;
    std::string dock_position = "right";
    std::string dock_anchor = "pc";
};

struct WebCallbacks {
    std::function<void(const WebClientRequest&)> on_client_connected;
    std::function<void(uint64_t client_id, int quality)> on_quality_changed;
    std::function<void(uint64_t client_id, const std::string& position, const std::string& anchor)> on_dock_changed;
    std::function<void(uint64_t client_id, const proto::InputEventMessage&)> on_input_event;
    std::function<void(uint64_t client_id)> on_client_disconnected;
    std::function<std::string()> on_stats_requested;
    std::function<std::string()> on_media_requested;
    std::function<std::string()> on_mixer_requested;
    std::function<std::string()> on_monitors_requested;
    std::function<bool(const std::string& preset)> on_layout_preset_requested;
    std::function<bool(const std::string& spec)> on_layout_coords_requested;
    std::function<bool(bool mute)> on_pc_mute_requested;
    std::function<std::string()> on_lan_ip_requested;
    std::function<std::string()> on_desktop_env_requested;
    std::function<std::string()> on_cover_path_requested;
    std::function<bool(double seconds)> on_seek_requested;
    std::function<bool(int percent)> on_volume_requested;
    std::function<bool(uint32_t id, int percent)> on_app_volume_requested;
    std::function<bool(uint32_t id)> on_app_mute_requested;
    std::function<std::string(const std::string& query)> on_search_results_requested;
    std::function<bool(const std::string& uri)> on_play_uri_requested;
    std::function<bool(const std::string& target, const std::string& query)> on_search_requested;
    std::function<bool(const std::string& action_id)> on_action_requested;
};

// Multi-client HTTP/1.1 + RFC 6455 WebSocket server for 1..N simultaneous iPads.
class WebServer {
public:
    WebServer(ServerConfig config, std::filesystem::path web_root, WebCallbacks callbacks = {});
    ~WebServer();

    WebServer(const WebServer&) = delete;
    WebServer& operator=(const WebServer&) = delete;

    bool start();
    void stop();

    bool is_running() const { return running_.load(); }
    uint16_t bound_port() const { return bound_port_.load(); }

    // Sends a binary JPEG frame (12B header + JPEG payload) to a specific connected iPad.
    // Non-blocking per-client frame drop prevents slow Wi-Fi on one iPad from affecting others.
    void send_jpeg_frame(uint64_t client_id, uint16_t width, uint16_t height, const std::vector<uint8_t>& jpeg_bytes);
    void send_h264_frame(uint64_t client_id, uint16_t width, uint16_t height,
                         const std::vector<uint8_t>& annexb_bytes, bool is_keyframe);
    void send_text_event(uint64_t client_id, const std::string& json);
    bool disconnect_client(uint64_t client_id);
    size_t disconnect_all_clients();

private:
    struct WsClientState {
        int fd = -1;
        std::string peer_ip;
        std::string codec = "jpeg";
        uint16_t width = 0;
        uint16_t height = 0;
        uint16_t fps = 0;
        std::mutex send_mutex;
        std::atomic<bool> frame_in_flight{false};
        std::atomic<uint64_t> frames_sent{0};
    };

    void accept_loop();
    void handle_connection(int client_fd, const std::string& peer_ip);
    void serve_http_file(int client_fd, const std::string& req_path);
    void handle_websocket(int client_fd, const std::string& peer_ip);
    void handle_audio_websocket(int client_fd, const std::string& peer_ip, bool is_ipad);
    void handle_ws_text(uint64_t client_id, const std::shared_ptr<WsClientState>& client,
                        const std::string& peer_ip, const std::string& text, bool& session_started);

    bool send_ws_frame(const std::shared_ptr<WsClientState>& client, uint8_t opcode, const uint8_t* data, size_t len);
    bool send_all(int fd, const uint8_t* data, size_t len);

    ServerConfig config_;
    std::filesystem::path web_root_;
    WebCallbacks callbacks_;

    int listen_fd_ = -1;
    std::atomic<bool> running_{false};
    std::atomic<uint16_t> bound_port_{0};
    std::thread accept_thread_;

    std::atomic<uint64_t> next_client_id_{1};
    std::atomic<bool> tv_audio_enabled_{true};
    std::atomic<bool> ipad_audio_enabled_{false};
    std::atomic<int> tv_audio_volume_{100};
    std::atomic<int> ipad_audio_volume_{100};
    std::atomic<bool> auto_mute_pc_on_tv_{false};
    std::atomic<bool> pin_required_{false};
    std::mutex clients_mutex_;
    std::string pairing_pin_;
    std::unordered_map<uint64_t, std::shared_ptr<WsClientState>> ws_clients_;
    std::unordered_set<std::string> paused_ips_;
};

}  // namespace mss::net
