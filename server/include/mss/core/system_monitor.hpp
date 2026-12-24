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

class SystemMonitor {
public:
    SystemMonitor();

    // Collects fresh live PC telemetry (rate-limited GPU/CLI probes for minimal CPU overhead).
    SystemStats snapshot();
    std::string snapshot_json();

    // Executes a safe allowlisted Stream Deck / Display positioning action on CachyOS Linux.
    static bool execute_action(const std::string& action_id);
    static bool dock_virtual_monitor(const std::string& position);  // "left", "right", "above", "below"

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
};

}  // namespace mss
