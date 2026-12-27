#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

namespace mss {

struct SystemStats {
    double cpu_percent = 0.0;
    double cpu_temp_c = 0.0;
    double ram_used_gb = 0.0;
    double ram_total_gb = 0.0;
    std::string gpu_name = "GPU";
    double gpu_percent = 0.0;
    double gpu_temp_c = 0.0;
    double gpu_vram_used_mb = 0.0;
    double gpu_vram_total_mb = 0.0;
    double net_rx_mbps = 0.0;
    double net_tx_mbps = 0.0;
    int volume_percent = 0;
    bool volume_muted = false;
    bool mic_muted = false;
    std::string media_title;
};

struct MediaState {
    std::string player;
    std::string title;
    std::string artist;
    std::string album;
    std::string status = "Stopped";  // Playing, Paused, Stopped
    std::string art_url;
    double length_sec = 0.0;
    double position_sec = 0.0;
    bool shuffle = false;
    std::string loop = "None";  // None, Track, Playlist
    int volume_percent = 0;
    bool volume_muted = false;
    bool mic_muted = false;
};

class SystemMonitor {
public:
    SystemMonitor();

    // Collects fresh live PC telemetry (rate-limited GPU/CLI probes for minimal CPU overhead).
    SystemStats snapshot();
    std::string snapshot_json();

    // Fast live Spotify/MPRIS HUD state + local cover file lookup.
    MediaState media_snapshot();
    std::string media_json();
    std::string current_local_cover_path();

    // App-Mixer (PipeWire / PulseAudio sink-inputs) & in-app search/playback
    std::string mixer_json();
    static bool set_app_volume(uint32_t sink_input_id, int percent);
    static bool toggle_app_mute(uint32_t sink_input_id);
    static std::string search_tracks_json(const std::string& query);
    static bool play_uri(const std::string& uri);
    static bool search_and_play(const std::string& target, const std::string& query);

    // Executes a safe allowlisted action on CachyOS Linux.
    static bool execute_action(const std::string& action_id);
    static bool set_media_position(double seconds);
    static bool set_volume_percent(int percent);
    static bool set_pc_mute(bool mute);
    static std::string detect_lan_ip();
    static std::string detect_desktop_env();
    // Positions virtual monitor `slot_index` (0 = Meta-0, 1 = Meta-1, ...) relative to anchor ("pc" or "ipad1").
    static bool dock_virtual_monitor(const std::string& position, size_t slot_index = 0,
                                     const std::string& anchor = "pc");
    // Returns JSON of all active monitors (name, mode, x, y, width, height, primary).
    static std::string monitors_json();
    static bool apply_layout_preset(const std::string& preset);
    // Applies explicit drag-and-drop coordinates ("HDMI-1:0,0;Meta-0:1920,0") via gdctl.
    static bool apply_layout_coords(const std::string& spec);

private:
    double read_cpu_percent();
    double read_cpu_temp_c();
    void read_ram_gb(double& used_gb, double& total_gb);
    void read_net_mbps(double& rx_mbps, double& tx_mbps);
    void refresh_slow_probes();

    std::mutex mutex_;
    uint64_t prev_cpu_total_ = 0;
    uint64_t prev_cpu_idle_ = 0;
    uint64_t prev_rx_bytes_ = 0;
    uint64_t prev_tx_bytes_ = 0;
    std::chrono::steady_clock::time_point prev_net_time_{};
    std::chrono::steady_clock::time_point last_slow_probe_{};

    std::string cached_gpu_name_ = "NVIDIA GeForce GT 1030";
    double cached_gpu_percent_ = 0.0;
    double cached_gpu_temp_c_ = 0.0;
    double cached_vram_used_ = 0.0;
    double cached_vram_total_ = 0.0;
    int cached_vol_percent_ = 0;
    bool cached_vol_muted_ = false;
    bool cached_mic_muted_ = false;
    std::string cached_media_title_;
    std::string cached_local_cover_;
};

}  // namespace mss
