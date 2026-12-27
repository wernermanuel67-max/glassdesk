#include "mss/core/system_monitor.hpp"

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <vector>

#include "mss/core/logger.hpp"

namespace mss {

namespace {

std::string run_capture(const char* cmd) {
    FILE* pipe = ::popen(cmd, "r");
    if (!pipe) return {};
    std::string out;
    char buf[256];
    while (std::fgets(buf, sizeof(buf), pipe)) {
        out += buf;
    }
    ::pclose(pipe);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) {
        out.pop_back();
    }
    return out;
}

void spawn_detached(const std::vector<const char*>& args) {
    if (args.empty()) return;
    pid_t pid = ::fork();
    if (pid == 0) {
        ::setsid();
        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const char* a : args) argv.push_back(const_cast<char*>(a));
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n' || c == '\r' || c == '\t') out += ' ';
        else if (static_cast<unsigned char>(c) >= 0x20) out += c;
    }
    return out;
}

}  // namespace

SystemMonitor::SystemMonitor() {
    prev_net_time_ = std::chrono::steady_clock::now();
    (void)read_cpu_percent();
    double rx = 0, tx = 0;
    read_net_mbps(rx, tx);
}

double SystemMonitor::read_cpu_percent() {
    std::ifstream f("/proc/stat");
    std::string label;
    uint64_t user = 0, nice = 0, sys = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    if (!(f >> label >> user >> nice >> sys >> idle >> iowait >> irq >> softirq >> steal)) {
        return 0.0;
    }
    const uint64_t total = user + nice + sys + idle + iowait + irq + softirq + steal;
    const uint64_t idle_all = idle + iowait;

    double pct = 0.0;
    if (prev_cpu_total_ > 0 && total > prev_cpu_total_) {
        const double dt = static_cast<double>(total - prev_cpu_total_);
        const double di = static_cast<double>(idle_all - prev_cpu_idle_);
        pct = std::clamp((1.0 - di / dt) * 100.0, 0.0, 100.0);
    }
    prev_cpu_total_ = total;
    prev_cpu_idle_ = idle_all;
    return pct;
}

double SystemMonitor::read_cpu_temp_c() {
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/sys/class/hwmon", ec)) {
        std::ifstream name_f(entry.path() / "name");
        std::string name;
        if (!std::getline(name_f, name)) continue;
        if (name == "coretemp" || name == "k10temp" || name == "zenpower") {
            std::ifstream temp_f(entry.path() / "temp1_input");
            long milli_c = 0;
            if (temp_f >> milli_c) {
                return static_cast<double>(milli_c) / 1000.0;
            }
        }
    }
    return 0.0;
}

void SystemMonitor::read_ram_gb(double& used_gb, double& total_gb) {
    std::ifstream f("/proc/meminfo");
    std::string key;
    uint64_t val_kb = 0;
    std::string unit;
    uint64_t total_kb = 0, avail_kb = 0;
    while (f >> key >> val_kb) {
        std::getline(f, unit);
        if (key == "MemTotal:") total_kb = val_kb;
        else if (key == "MemAvailable:") avail_kb = val_kb;
    }
    total_gb = static_cast<double>(total_kb) / (1024.0 * 1024.0);
    used_gb = static_cast<double>(total_kb > avail_kb ? total_kb - avail_kb : 0) / (1024.0 * 1024.0);
}

void SystemMonitor::read_net_mbps(double& rx_mbps, double& tx_mbps) {
    std::ifstream f("/proc/net/dev");
    std::string line;
    std::getline(f, line);
    std::getline(f, line);
    uint64_t rx_sum = 0, tx_sum = 0;
    while (std::getline(f, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string iface = line.substr(0, colon);
        iface.erase(0, iface.find_first_not_of(" \t"));
        if (iface == "lo") continue;
        std::istringstream iss(line.substr(colon + 1));
        uint64_t rx_b = 0, dummy = 0, tx_b = 0;
        iss >> rx_b >> dummy >> dummy >> dummy >> dummy >> dummy >> dummy >> dummy >> tx_b;
        rx_sum += rx_b;
        tx_sum += tx_b;
    }

    const auto now = std::chrono::steady_clock::now();
    const double dt = std::chrono::duration<double>(now - prev_net_time_).count();
    if (prev_rx_bytes_ > 0 && dt > 0.1) {
        rx_mbps = static_cast<double>(rx_sum >= prev_rx_bytes_ ? rx_sum - prev_rx_bytes_ : 0) * 8.0 / (dt * 1e6);
        tx_mbps = static_cast<double>(tx_sum >= prev_tx_bytes_ ? tx_sum - prev_tx_bytes_ : 0) * 8.0 / (dt * 1e6);
    }
    prev_rx_bytes_ = rx_sum;
    prev_tx_bytes_ = tx_sum;
    prev_net_time_ = now;
}

void SystemMonitor::refresh_slow_probes() {
    const auto now = std::chrono::steady_clock::now();
    if (last_slow_probe_.time_since_epoch().count() != 0 &&
        std::chrono::duration<double>(now - last_slow_probe_).count() < 1.5) {
        return;
    }
    last_slow_probe_ = now;

    // GPU telemetry via nvidia-smi
    const std::string gpu_line = run_capture(
        "nvidia-smi --query-gpu=name,temperature.gpu,utilization.gpu,memory.used,memory.total "
        "--format=csv,noheader,nounits 2>/dev/null");
    if (!gpu_line.empty()) {
        std::vector<std::string> parts;
        std::istringstream iss(gpu_line);
        std::string item;
        while (std::getline(iss, item, ',')) {
            item.erase(0, item.find_first_not_of(" \t"));
            parts.push_back(item);
        }
        if (parts.size() >= 5) {
            cached_gpu_name_ = parts[0];
            try {
                cached_gpu_temp_c_ = std::stod(parts[1]);
                cached_gpu_percent_ = std::stod(parts[2]);
                cached_vram_used_ = std::stod(parts[3]);
                cached_vram_total_ = std::stod(parts[4]);
            } catch (...) {
            }
        }
    }

    // Audio volume & mute via WirePlumber
    const std::string vol_line = run_capture("wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null");
    if (vol_line.rfind("Volume:", 0) == 0) {
        cached_vol_muted_ = (vol_line.find("[MUTED]") != std::string::npos);
        try {
            const double v = std::stod(vol_line.substr(7));
            cached_vol_percent_ = static_cast<int>(std::clamp(v * 100.0 + 0.5, 0.0, 150.0));
        } catch (...) {
        }
    }
    const std::string mic_line = run_capture("wpctl get-volume @DEFAULT_AUDIO_SOURCE@ 2>/dev/null");
    if (!mic_line.empty()) {
        cached_mic_muted_ = (mic_line.find("[MUTED]") != std::string::npos);
    }

    // Current playing track (YouTube / Spotify / Firefox)
    cached_media_title_ = run_capture("playerctl metadata --format '{{title}}' 2>/dev/null");
    if (cached_media_title_.size() > 64) {
        cached_media_title_.resize(64);
        cached_media_title_ += "...";
    }
}

SystemStats SystemMonitor::snapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    refresh_slow_probes();

    SystemStats s;
    s.cpu_percent = read_cpu_percent();
    s.cpu_temp_c = read_cpu_temp_c();
    read_ram_gb(s.ram_used_gb, s.ram_total_gb);
    read_net_mbps(s.net_rx_mbps, s.net_tx_mbps);

    s.gpu_name = cached_gpu_name_;
    s.gpu_percent = cached_gpu_percent_;
    s.gpu_temp_c = cached_gpu_temp_c_;
    s.gpu_vram_used_mb = cached_vram_used_;
    s.gpu_vram_total_mb = cached_vram_total_;
    s.volume_percent = cached_vol_percent_;
    s.volume_muted = cached_vol_muted_;
    s.mic_muted = cached_mic_muted_;
    s.media_title = cached_media_title_;
    return s;
}

std::string SystemMonitor::snapshot_json() {
    const auto s = snapshot();
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1)
        << "{"
        << "\"cpu_percent\":" << s.cpu_percent << ","
        << "\"cpu_temp_c\":" << s.cpu_temp_c << ","
        << "\"ram_used_gb\":" << s.ram_used_gb << ","
        << "\"ram_total_gb\":" << s.ram_total_gb << ","
        << "\"gpu_name\":\"" << json_escape(s.gpu_name) << "\","
        << "\"gpu_percent\":" << s.gpu_percent << ","
        << "\"gpu_temp_c\":" << s.gpu_temp_c << ","
        << "\"gpu_vram_used_mb\":" << s.gpu_vram_used_mb << ","
        << "\"gpu_vram_total_mb\":" << s.gpu_vram_total_mb << ","
        << "\"net_rx_mbps\":" << s.net_rx_mbps << ","
        << "\"net_tx_mbps\":" << s.net_tx_mbps << ","
        << "\"volume_percent\":" << s.volume_percent << ","
        << "\"volume_muted\":" << (s.volume_muted ? "true" : "false") << ","
        << "\"mic_muted\":" << (s.mic_muted ? "true" : "false") << ","
        << "\"media_title\":\"" << json_escape(s.media_title) << "\""
        << "}";
    return oss.str();
}

bool SystemMonitor::execute_action(const std::string& action_id) {
    Logger::log(LogLevel::Info, "SpotifyHUD", "Aktion ausgeführt: " + action_id);
    const std::string players = run_capture("playerctl -l 2>/dev/null");
    const bool has_spotify = (players.find("spotify") != std::string::npos);

    auto run_playerctl = [&](const char* cmd, const char* arg2 = nullptr) {
        std::vector<const char*> args = {"playerctl"};
        if (has_spotify) {
            args.push_back("-p");
            args.push_back("spotify");
        }
        args.push_back(cmd);
        if (arg2) args.push_back(arg2);
        spawn_detached(args);
    };

    if (action_id == "media_play_pause" || action_id == "spotify_play_pause") {
        run_playerctl("play-pause");
        return true;
    }
    if (action_id == "media_next" || action_id == "spotify_next") {
        run_playerctl("next");
        return true;
    }
    if (action_id == "media_prev" || action_id == "spotify_prev") {
        run_playerctl("previous");
        return true;
    }
    if (action_id == "spotify_shuffle") {
        run_playerctl("shuffle", "Toggle");
        return true;
    }
    if (action_id == "spotify_loop") {
        const std::string cur = run_capture(
            has_spotify ? "playerctl -p spotify loop 2>/dev/null" : "playerctl loop 2>/dev/null");
        const char* next_loop = "Playlist";
        if (cur == "Playlist") next_loop = "Track";
        else if (cur == "Track") next_loop = "None";
        run_playerctl("loop", next_loop);
        return true;
    }
    if (action_id == "spotify_open") {
        spawn_detached({"spotify", "--minimized"});
        return true;
    }
    if (action_id == "vol_up") {
        spawn_detached({"wpctl", "set-volume", "-l", "1.0", "@DEFAULT_AUDIO_SINK@", "5%+"});
        return true;
    }
    if (action_id == "vol_down") {
        spawn_detached({"wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", "5%-"});
        return true;
    }
    if (action_id == "vol_mute") {
        spawn_detached({"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "toggle"});
        return true;
    }
    if (action_id == "mic_mute") {
        spawn_detached({"wpctl", "set-mute", "@DEFAULT_AUDIO_SOURCE@", "toggle"});
        return true;
    }
    if (action_id == "open_youtube") {
        spawn_detached({"xdg-open", "https://www.youtube.com"});
        return true;
    }
    if (action_id == "open_terminal") {
        spawn_detached({"alacritty"});
        return true;
    }
    if (action_id == "lock_screen") {
        spawn_detached({"loginctl", "lock-session"});
        return true;
    }
    if (action_id == "dock_left") return dock_virtual_monitor("left");
    if (action_id == "dock_right") return dock_virtual_monitor("right");
    if (action_id == "dock_above") return dock_virtual_monitor("above");
    if (action_id == "dock_below") return dock_virtual_monitor("below");
    return false;
}

bool SystemMonitor::set_media_position(double seconds) {
    if (seconds < 0.0 || seconds > 86400.0) return false;
    const std::string players = run_capture("playerctl -l 2>/dev/null");
    const bool has_spotify = (players.find("spotify") != std::string::npos);
    const std::string pos_str = std::to_string(static_cast<long>(seconds));
    if (has_spotify) {
        spawn_detached({"playerctl", "-p", "spotify", "position", pos_str.c_str()});
    } else {
        spawn_detached({"playerctl", "position", pos_str.c_str()});
    }
    return true;
}

bool SystemMonitor::set_volume_percent(int percent) {
    percent = std::clamp(percent, 0, 100);
    const std::string val = std::to_string(percent) + "%";
    spawn_detached({"wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", val.c_str()});
    return true;
}

bool SystemMonitor::set_pc_mute(bool mute) {
    spawn_detached({"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", mute ? "1" : "0"});
    return true;
}

std::string SystemMonitor::detect_lan_ip() {
    std::string out = run_capture("ip -4 route get 1.1.1.1 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($i==\"src\") print $(i+1)}' | head -n1");
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    if (out.empty()) out = "127.0.0.1";
    return out;
}

namespace {
std::string find_display_layout_script() {
    for (const char* p : {
             "/home/manu/.gemini/antigravity/scratch/manu-second-screen/scripts/display_layout.py",
             "./scripts/display_layout.py",
             "../scripts/display_layout.py",
             "/usr/share/glassdesk/scripts/display_layout.py"}) {
        if (std::filesystem::exists(p)) return p;
    }
    return {};
}
}  // namespace

std::string SystemMonitor::detect_desktop_env() {
    const std::string script = find_display_layout_script();
    if (!script.empty()) {
        std::string out = run_capture(("python3 \"" + script + "\" desktop 2>/dev/null").c_str());
        while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
        if (!out.empty()) return out;
    }
    const char* de = std::getenv("XDG_CURRENT_DESKTOP");
    return (de && *de) ? std::string(de) : "Linux";
}

MediaState SystemMonitor::media_snapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    MediaState m;

    const std::string players = run_capture("playerctl -l 2>/dev/null");
    const bool has_spotify = (players.find("spotify") != std::string::npos);
    const std::string pflag = has_spotify ? "-p spotify " : "";

    const std::string raw = run_capture(
        ("playerctl " + pflag +
         "metadata --format '{{playerName}}\t{{title}}\t{{artist}}\t{{album}}\t{{status}}\t{{mpris:artUrl}}\t{{mpris:length}}\t{{position}}\t{{shuffle}}\t{{loop}}' 2>/dev/null")
            .c_str());

    if (!raw.empty()) {
        std::vector<std::string> fields;
        size_t start = 0;
        while (true) {
            const auto tab = raw.find('\t', start);
            if (tab == std::string::npos) {
                fields.push_back(raw.substr(start));
                break;
            }
            fields.push_back(raw.substr(start, tab - start));
            start = tab + 1;
        }
        if (fields.size() >= 10) {
            m.player = fields[0];
            m.title = fields[1];
            m.artist = fields[2];
            m.album = fields[3];
            m.status = fields[4];
            m.art_url = fields[5];
            try { m.length_sec = std::stod(fields[6]) / 1e6; } catch (...) {}
            try { m.position_sec = std::stod(fields[7]) / 1e6; } catch (...) {}
            m.shuffle = (fields[8] == "true" || fields[8] == "On" || fields[8] == "1");
            m.loop = fields[9].empty() ? "None" : fields[9];

            if (m.art_url.rfind("file://", 0) == 0) {
                cached_local_cover_ = m.art_url.substr(7);
                m.art_url = "/api/cover?t=" + std::to_string(std::hash<std::string>{}(cached_local_cover_));
            }
        }
    }

    const std::string vol_line = run_capture("wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null");
    if (vol_line.rfind("Volume:", 0) == 0) {
        m.volume_muted = (vol_line.find("[MUTED]") != std::string::npos);
        try {
            m.volume_percent = static_cast<int>(std::clamp(std::stod(vol_line.substr(7)) * 100.0 + 0.5, 0.0, 150.0));
        } catch (...) {}
    }
    const std::string mic_line = run_capture("wpctl get-volume @DEFAULT_AUDIO_SOURCE@ 2>/dev/null");
    if (!mic_line.empty()) {
        m.mic_muted = (mic_line.find("[MUTED]") != std::string::npos);
    }

    return m;
}

std::string SystemMonitor::media_json() {
    const auto m = media_snapshot();
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1)
        << "{"
        << "\"player\":\"" << json_escape(m.player) << "\","
        << "\"title\":\"" << json_escape(m.title) << "\","
        << "\"artist\":\"" << json_escape(m.artist) << "\","
        << "\"album\":\"" << json_escape(m.album) << "\","
        << "\"status\":\"" << json_escape(m.status) << "\","
        << "\"art_url\":\"" << json_escape(m.art_url) << "\","
        << "\"length_sec\":" << m.length_sec << ","
        << "\"position_sec\":" << m.position_sec << ","
        << "\"shuffle\":" << (m.shuffle ? "true" : "false") << ","
        << "\"loop\":\"" << json_escape(m.loop) << "\","
        << "\"volume_percent\":" << m.volume_percent << ","
        << "\"volume_muted\":" << (m.volume_muted ? "true" : "false") << ","
        << "\"mic_muted\":" << (m.mic_muted ? "true" : "false")
        << "}";
    return oss.str();
}

std::string SystemMonitor::current_local_cover_path() {
    std::lock_guard<std::mutex> lock(mutex_);
    return cached_local_cover_;
}

std::string SystemMonitor::mixer_json() {
    const std::string raw = run_capture("pactl list sink-inputs 2>/dev/null");
    struct AppStream {
        uint32_t id = 0;
        std::string name;
        int volume = 100;
        bool muted = false;
    };
    std::vector<AppStream> apps;
    AppStream cur;
    bool in_block = false;

    auto flush = [&]() {
        if (in_block && cur.id > 0) {
            if (cur.name.empty()) cur.name = "App #" + std::to_string(cur.id);
            apps.push_back(cur);
        }
        cur = {};
        in_block = false;
    };

    std::istringstream iss(raw);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.rfind("Sink Input #", 0) == 0) {
            flush();
            try {
                cur.id = static_cast<uint32_t>(std::stoul(line.substr(12)));
                in_block = true;
            } catch (...) {}
        } else if (in_block) {
            if (const auto pos = line.find("Mute:"); pos != std::string::npos) {
                cur.muted = (line.find("yes", pos) != std::string::npos);
            } else if (const auto pos = line.find("Volume:"); pos != std::string::npos &&
                       line.find("Base Volume:") == std::string::npos) {
                const auto pct_pos = line.find('%', pos);
                if (pct_pos != std::string::npos) {
                    size_t start = pct_pos;
                    while (start > 0 && std::isdigit(static_cast<unsigned char>(line[start - 1]))) --start;
                    try {
                        cur.volume = std::clamp(std::stoi(line.substr(start, pct_pos - start)), 0, 150);
                    } catch (...) {}
                }
            } else if (const auto pos = line.find("application.name = \""); pos != std::string::npos) {
                const auto s = pos + 20;
                const auto e = line.find('"', s);
                if (e != std::string::npos) {
                    cur.name = line.substr(s, e - s);
                }
            }
        }
    }
    flush();

    std::ostringstream oss;
    oss << "[";
    for (size_t i = 0; i < apps.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "{\"id\":" << apps[i].id
            << ",\"name\":\"" << json_escape(apps[i].name) << "\""
            << ",\"volume\":" << apps[i].volume
            << ",\"muted\":" << (apps[i].muted ? "true" : "false") << "}";
    }
    oss << "]";
    return oss.str();
}

bool SystemMonitor::set_app_volume(uint32_t sink_input_id, int percent) {
    if (sink_input_id == 0) return false;
    percent = std::clamp(percent, 0, 150);
    const std::string id_s = std::to_string(sink_input_id);
    const std::string vol_s = std::to_string(percent) + "%";
    spawn_detached({"pactl", "set-sink-input-volume", id_s.c_str(), vol_s.c_str()});
    return true;
}

bool SystemMonitor::toggle_app_mute(uint32_t sink_input_id) {
    if (sink_input_id == 0) return false;
    const std::string id_s = std::to_string(sink_input_id);
    spawn_detached({"pactl", "set-sink-input-mute", id_s.c_str(), "toggle"});
    return true;
}

std::string SystemMonitor::search_tracks_json(const std::string& query) {
    if (query.empty() || query.size() > 200) return "[]";

    std::filesystem::path script_path = std::filesystem::current_path() / "scripts" / "media_search.py";
    std::error_code ec;
    if (!std::filesystem::exists(script_path, ec)) {
        const auto exe_dir = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
        for (const auto& cand : {exe_dir / "scripts" / "media_search.py",
                                 exe_dir / ".." / "scripts" / "media_search.py",
                                 exe_dir / ".." / ".." / "scripts" / "media_search.py"}) {
            if (std::filesystem::exists(cand, ec)) {
                script_path = cand;
                break;
            }
        }
    }
    const std::string script_str = script_path.string();

    int pipe_fds[2]{-1, -1};
    if (::pipe(pipe_fds) != 0) return "[]";

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        return "[]";
    }
    if (pid == 0) {
        ::close(pipe_fds[0]);
        ::dup2(pipe_fds[1], STDOUT_FILENO);
        ::close(pipe_fds[1]);
        ::execlp("python3", "python3",
                 script_str.c_str(),
                 query.c_str(),
                 static_cast<char*>(nullptr));
        ::_exit(127);
    }

    ::close(pipe_fds[1]);
    std::string out;
    char buf[4096];
    ssize_t n = 0;
    while ((n = ::read(pipe_fds[0], buf, sizeof(buf))) > 0) {
        out.append(buf, static_cast<size_t>(n));
    }
    ::close(pipe_fds[0]);
    int st = 0;
    ::waitpid(pid, &st, 0);
    return out.empty() ? "[]" : out;
}

bool SystemMonitor::play_uri(const std::string& uri) {
    if (uri.empty() || uri.size() > 512) return false;
    if (uri.rfind("spotify:", 0) == 0 || uri.rfind("https://open.spotify.com/", 0) == 0) {
        Logger::log(LogLevel::Info, "SpotifyHUD", "Spiele Spotify Track: " + uri);
        const std::string players = run_capture("playerctl -l 2>/dev/null");
        if (players.find("spotify") != std::string::npos) {
            spawn_detached({"gdbus", "call", "--session",
                            "--dest", "org.mpris.MediaPlayer2.spotify",
                            "--object-path", "/org/mpris/MediaPlayer2",
                            "--method", "org.mpris.MediaPlayer2.Player.OpenUri",
                            uri.c_str()});
        } else {
            // Cold-start Spotify minimized so it never blocks the main monitor, then trigger OpenUri via MPRIS.
            const std::string uri_arg = "--uri=" + uri;
            spawn_detached({"spotify", "--minimized", uri_arg.c_str()});
            std::thread([uri]() {
                for (int i = 0; i < 20; ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    if (run_capture("playerctl -l 2>/dev/null").find("spotify") != std::string::npos) {
                        spawn_detached({"gdbus", "call", "--session",
                                        "--dest", "org.mpris.MediaPlayer2.spotify",
                                        "--object-path", "/org/mpris/MediaPlayer2",
                                        "--method", "org.mpris.MediaPlayer2.Player.OpenUri",
                                        uri.c_str()});
                        break;
                    }
                }
            }).detach();
        }
        return true;
    }
    if (uri.rfind("https://www.youtube.com/watch?v=", 0) == 0) {
        Logger::log(LogLevel::Info, "SpotifyHUD", "Spiele YouTube Track: " + uri);
        spawn_detached({"xdg-open", uri.c_str()});
        return true;
    }
    return false;
}

bool SystemMonitor::search_and_play(const std::string& target, const std::string& query) {
    if (query.empty() || query.size() > 256) return false;

    // Direct Spotify URI / URL -> start playing immediately via MPRIS!
    if (query.rfind("spotify:", 0) == 0 || query.rfind("https://open.spotify.com/", 0) == 0) {
        Logger::log(LogLevel::Info, "Search", "Starte Spotify URI direkt: " + query);
        spawn_detached({"playerctl", "-p", "spotify", "open", query.c_str()});
        return true;
    }

    if (target == "youtube") {
        std::string encoded;
        for (unsigned char c : query) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') encoded += static_cast<char>(c);
            else if (c == ' ') encoded += '+';
            else {
                char hex[4];
                std::snprintf(hex, sizeof(hex), "%%%02X", c);
                encoded += hex;
            }
        }
        const std::string url = "https://www.youtube.com/results?search_query=" + encoded;
        Logger::log(LogLevel::Info, "Search", "YouTube Suche: " + query);
        spawn_detached({"xdg-open", url.c_str()});
        return true;
    }

    // Default: Spotify search URI (opens directly in Spotify desktop app)
    const std::string uri = "spotify:search:" + query;
    Logger::log(LogLevel::Info, "Search", "Spotify Suche: " + query);
    spawn_detached({"xdg-open", uri.c_str()});
    return true;
}

bool SystemMonitor::dock_virtual_monitor(const std::string& position, size_t slot_index, const std::string& anchor) {
    auto pos_to_flag = [](const std::string& p) -> std::string {
        if (p == "left") return "--left-of";
        if (p == "right") return "--right-of";
        if (p == "above") return "--above";
        if (p == "below") return "--below";
        return {};
    };
    const std::string new_flag = pos_to_flag(position);
    if (new_flag.empty()) return false;

    struct DockPref {
        std::string pos = "right";
        std::string anchor = "pc";  // "pc" or "ipad1"
    };
    static std::mutex dock_mtx;
    static std::map<size_t, DockPref> slot_prefs;
    {
        std::lock_guard<std::mutex> lock(dock_mtx);
        slot_prefs[slot_index] = DockPref{position, anchor.empty() ? "pc" : anchor};
    }

    const std::string out = run_capture("gdctl show 2>/dev/null");
    if (out.empty()) {
        const std::string script = find_display_layout_script();
        if (!script.empty()) {
            const std::string slot_s = std::to_string(slot_index);
            const std::string anc_s = anchor.empty() ? "pc" : anchor;
            Logger::log(LogLevel::Info, "DisplayDock",
                        "Positioniere Monitor (Slot " + slot_s + " -> " + position + " an " + anc_s + ") via display_layout.py");
            spawn_detached({"python3", script.c_str(), "dock", position.c_str(), slot_s.c_str(), anc_s.c_str()});
            return true;
        }
        Logger::log(LogLevel::Warn, "DisplayDock", "gdctl show lieferte keine Ausgabe.");
        return false;
    }

    struct MonEntry {
        std::string conn;
        std::string mode;
    };
    MonEntry primary_mon;
    std::vector<MonEntry> virtual_mons;
    std::string cur_conn;
    bool expecting_mode = false;

    std::istringstream iss(out);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.find("Logical monitors:") != std::string::npos) break;

        if (const auto pos = line.find("Monitor "); pos != std::string::npos) {
            std::string rest = line.substr(pos + 8);
            const auto sp = rest.find(' ');
            cur_conn = (sp == std::string::npos) ? rest : rest.substr(0, sp);
            expecting_mode = false;
            if (cur_conn.rfind("Meta-", 0) == 0) {
                virtual_mons.push_back({cur_conn, {}});
            } else if (primary_mon.conn.empty()) {
                primary_mon.conn = cur_conn;
            }
        } else if (line.find("Current mode") != std::string::npos) {
            expecting_mode = true;
        } else if (expecting_mode && !cur_conn.empty()) {
            const auto x_pos = line.find('x');
            const auto at_pos = line.find('@');
            if (x_pos != std::string::npos && at_pos != std::string::npos && at_pos > x_pos) {
                size_t start = x_pos;
                while (start > 0 && std::isdigit(static_cast<unsigned char>(line[start - 1]))) --start;
                size_t end = at_pos + 1;
                while (end < line.size() && (std::isdigit(static_cast<unsigned char>(line[end])) || line[end] == '.')) ++end;
                std::string mode = line.substr(start, end - start);
                if (cur_conn == primary_mon.conn) {
                    primary_mon.mode = mode;
                } else {
                    for (auto& vm : virtual_mons) {
                        if (vm.conn == cur_conn) vm.mode = mode;
                    }
                }
            }
            expecting_mode = false;
        }
    }

    if (primary_mon.conn.empty() || virtual_mons.empty()) {
        Logger::log(LogLevel::Warn, "DisplayDock", "Virtueller Monitor (Meta-*) ist aktuell nicht aktiv.");
        return false;
    }

    // Build atomic gdctl command preserving primary monitor AND all active virtual monitors!
    std::vector<std::string> str_args = {"gdctl", "set", "-L", "--primary", "-M", primary_mon.conn};
    if (!primary_mon.mode.empty()) {
        str_args.push_back("--mode");
        str_args.push_back(primary_mon.mode);
    }

    const char* default_sides[4] = {"right", "left", "above", "below"};
    std::lock_guard<std::mutex> lock(dock_mtx);
    for (size_t i = 0; i < virtual_mons.size(); ++i) {
        DockPref pref{default_sides[i % 4], "pc"};
        if (const auto it = slot_prefs.find(i); it != slot_prefs.end()) {
            pref = it->second;
        }
        const std::string flag = pos_to_flag(pref.pos);
        // Allow docking 2nd+ iPad relative to 1st iPad (Meta-0), e.g., iPad 1 below PC + iPad 2 right of iPad 1!
        const std::string target_conn =
            (pref.anchor == "ipad1" && i > 0) ? virtual_mons[0].conn : primary_mon.conn;

        str_args.push_back("-L");
        str_args.push_back(flag.empty() ? "--right-of" : flag);
        str_args.push_back(target_conn);
        str_args.push_back("-M");
        str_args.push_back(virtual_mons[i].conn);
        if (!virtual_mons[i].mode.empty()) {
            str_args.push_back("--mode");
            str_args.push_back(virtual_mons[i].mode);
        }
    }

    std::vector<const char*> c_args;
    c_args.reserve(str_args.size());
    for (const auto& s : str_args) c_args.push_back(s.c_str());

    Logger::log(LogLevel::Info, "DisplayDock",
                "Positioniere " + std::to_string(virtual_mons.size()) + " virtuelle(n) Monitor(e) (Slot " +
                    std::to_string(slot_index) + " -> " + position + " an " + anchor + ")");
    spawn_detached(c_args);
    return true;
}

std::string SystemMonitor::monitors_json() {
    const std::string out = run_capture("gdctl show 2>/dev/null");
    if (out.empty()) {
        const std::string script = find_display_layout_script();
        if (!script.empty()) {
            std::string json = run_capture(("python3 \"" + script + "\" monitors 2>/dev/null").c_str());
            if (!json.empty() && json.front() == '[') return json;
        }
        return "[]";
    }
    struct Mon {
        std::string conn;
        std::string product;
        std::string mode;
        int x = 0;
        int y = 0;
        int width = 1920;
        int height = 1080;
        bool primary = false;
    };
    std::vector<Mon> mons;
    bool expecting_mode = false;
    bool in_logical = false;
    int cur_x = 0, cur_y = 0;
    bool cur_primary = false;

    std::istringstream iss(out);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.find("Logical monitors:") != std::string::npos) {
            in_logical = true;
            continue;
        }
        if (!in_logical) {
            if (const auto pos = line.find("Monitor "); pos != std::string::npos) {
                std::string rest = line.substr(pos + 8);
                const auto sp = rest.find(' ');
                std::string conn = (sp == std::string::npos) ? rest : rest.substr(0, sp);
                mons.push_back({conn, "", "", 0, 0, 1920, 1080, false});
                expecting_mode = false;
            } else if (!mons.empty() && line.find("Product:") != std::string::npos) {
                const auto p = line.find("Product:");
                std::string prod = line.substr(p + 8);
                prod.erase(0, prod.find_first_not_of(" \t"));
                mons.back().product = prod;
            } else if (!mons.empty() && line.find("Current mode") != std::string::npos) {
                expecting_mode = true;
            } else if (expecting_mode && !mons.empty()) {
                const auto x_pos = line.find('x');
                const auto at_pos = line.find('@');
                if (x_pos != std::string::npos && at_pos != std::string::npos && at_pos > x_pos) {
                    size_t start = x_pos;
                    while (start > 0 && std::isdigit(static_cast<unsigned char>(line[start - 1]))) --start;
                    size_t end = at_pos + 1;
                    while (end < line.size() && (std::isdigit(static_cast<unsigned char>(line[end])) || line[end] == '.')) ++end;
                    mons.back().mode = line.substr(start, end - start);
                    try {
                        mons.back().width = std::stoi(line.substr(start, x_pos - start));
                        mons.back().height = std::stoi(line.substr(x_pos + 1, at_pos - x_pos - 1));
                    } catch (...) {}
                }
                expecting_mode = false;
            }
        } else {
            if (const auto pos = line.find("Position:"); pos != std::string::npos) {
                cur_x = 0;
                cur_y = 0;
                const auto lp = line.find('(', pos);
                const auto cm = line.find(',', pos);
                const auto rp = line.find(')', pos);
                if (lp != std::string::npos && cm != std::string::npos && rp != std::string::npos) {
                    try {
                        cur_x = std::stoi(line.substr(lp + 1, cm - lp - 1));
                        cur_y = std::stoi(line.substr(cm + 1, rp - cm - 1));
                    } catch (...) {}
                }
            } else if (line.find("Primary:") != std::string::npos) {
                cur_primary = (line.find("yes") != std::string::npos);
            } else {
                for (auto& m : mons) {
                    if (line.find(m.conn + " ") != std::string::npos ||
                        (line.size() >= m.conn.size() && line.compare(line.size() - m.conn.size(), m.conn.size(), m.conn) == 0)) {
                        m.x = cur_x;
                        m.y = cur_y;
                        m.primary = cur_primary;
                        break;
                    }
                }
            }
        }
    }

    std::ostringstream oss;
    oss << "[";
    for (size_t i = 0; i < mons.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "{\"connector\":\"" << json_escape(mons[i].conn) << "\""
            << ",\"product\":\"" << json_escape(mons[i].product) << "\""
            << ",\"mode\":\"" << json_escape(mons[i].mode) << "\""
            << ",\"x\":" << mons[i].x
            << ",\"y\":" << mons[i].y
            << ",\"width\":" << mons[i].width
            << ",\"height\":" << mons[i].height
            << ",\"primary\":" << (mons[i].primary ? "true" : "false") << "}";
    }
    oss << "]";
    return oss.str();
}

bool SystemMonitor::apply_layout_coords(const std::string& spec) {
    // Format: "HDMI-1:0,0;Meta-0:1920,0;Meta-1:0,1080"
    if (spec.empty()) return false;
    const std::string out = run_capture("gdctl show 2>/dev/null");
    if (out.empty()) {
        const std::string script = find_display_layout_script();
        if (!script.empty()) {
            spawn_detached({"python3", script.c_str(), "coords", spec.c_str()});
            return true;
        }
        return false;
    }
    std::unordered_map<std::string, std::string> modes;
    std::string primary_conn;
    std::string cur_conn;
    bool expecting_mode = false;
    std::istringstream iss(out);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.find("Logical monitors:") != std::string::npos) break;
        if (const auto pos = line.find("Monitor "); pos != std::string::npos) {
            std::string rest = line.substr(pos + 8);
            const auto sp = rest.find(' ');
            cur_conn = (sp == std::string::npos) ? rest : rest.substr(0, sp);
            expecting_mode = false;
            if (cur_conn.rfind("Meta-", 0) != 0 && primary_conn.empty()) primary_conn = cur_conn;
        } else if (line.find("Current mode") != std::string::npos) {
            expecting_mode = true;
        } else if (expecting_mode && !cur_conn.empty()) {
            const auto x_pos = line.find('x');
            const auto at_pos = line.find('@');
            if (x_pos != std::string::npos && at_pos != std::string::npos && at_pos > x_pos) {
                size_t start = x_pos;
                while (start > 0 && std::isdigit(static_cast<unsigned char>(line[start - 1]))) --start;
                size_t end = at_pos + 1;
                while (end < line.size() && (std::isdigit(static_cast<unsigned char>(line[end])) || line[end] == '.')) ++end;
                modes[cur_conn] = line.substr(start, end - start);
            }
            expecting_mode = false;
        }
    }

    struct Entry { std::string conn; int x; int y; };
    std::vector<Entry> entries;
    int min_x = 1000000, min_y = 1000000;

    std::istringstream ss(spec);
    std::string tok;
    while (std::getline(ss, tok, ';')) {
        const auto colon = tok.find(':');
        const auto comma = tok.find(',');
        if (colon == std::string::npos || comma == std::string::npos || comma <= colon) continue;
        std::string conn = tok.substr(0, colon);
        if (modes.find(conn) == modes.end()) continue;
        try {
            int x = std::stoi(tok.substr(colon + 1, comma - colon - 1));
            int y = std::stoi(tok.substr(comma + 1));
            min_x = std::min(min_x, x);
            min_y = std::min(min_y, y);
            entries.push_back({conn, x, y});
        } catch (...) {}
    }
    if (entries.empty()) return false;

    // Normalize so top-left of bounding box is (0, 0) as required by Mutter
    std::vector<std::string> str_args = {"gdctl", "set"};
    for (const auto& e : entries) {
        str_args.push_back("-L");
        str_args.push_back("--x");
        str_args.push_back(std::to_string(e.x - min_x));
        str_args.push_back("--y");
        str_args.push_back(std::to_string(e.y - min_y));
        if (e.conn == primary_conn) str_args.push_back("--primary");
        str_args.push_back("-M");
        str_args.push_back(e.conn);
        if (!modes[e.conn].empty()) {
            str_args.push_back("--mode");
            str_args.push_back(modes[e.conn]);
        }
    }

    std::vector<const char*> c_args;
    c_args.reserve(str_args.size());
    for (const auto& s : str_args) c_args.push_back(s.c_str());
    Logger::log(LogLevel::Info, "DisplayDock", "Wende Drag-&-Drop-Layout an: " + spec);
    spawn_detached(c_args);
    return true;
}

bool SystemMonitor::apply_layout_preset(const std::string& preset) {
    const std::string out = run_capture("gdctl show 2>/dev/null");
    if (out.empty()) {
        const std::string script = find_display_layout_script();
        if (!script.empty()) {
            spawn_detached({"python3", script.c_str(), "preset", preset.c_str()});
            return true;
        }
        return false;
    }
    struct Mon { std::string conn, mode; };
    Mon primary;
    std::vector<Mon> vms;
    std::string cur_conn;
    bool expecting_mode = false;

    std::istringstream iss(out);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.find("Logical monitors:") != std::string::npos) break;
        if (const auto pos = line.find("Monitor "); pos != std::string::npos) {
            std::string rest = line.substr(pos + 8);
            const auto sp = rest.find(' ');
            cur_conn = (sp == std::string::npos) ? rest : rest.substr(0, sp);
            expecting_mode = false;
            if (cur_conn.rfind("Meta-", 0) == 0) vms.push_back({cur_conn, ""});
            else if (primary.conn.empty()) primary.conn = cur_conn;
        } else if (line.find("Current mode") != std::string::npos) {
            expecting_mode = true;
        } else if (expecting_mode && !cur_conn.empty()) {
            const auto x_pos = line.find('x');
            const auto at_pos = line.find('@');
            if (x_pos != std::string::npos && at_pos != std::string::npos && at_pos > x_pos) {
                size_t start = x_pos;
                while (start > 0 && std::isdigit(static_cast<unsigned char>(line[start - 1]))) --start;
                size_t end = at_pos + 1;
                while (end < line.size() && (std::isdigit(static_cast<unsigned char>(line[end])) || line[end] == '.')) ++end;
                std::string mode = line.substr(start, end - start);
                if (cur_conn == primary.conn) primary.mode = mode;
                else for (auto& v : vms) if (v.conn == cur_conn) v.mode = mode;
            }
            expecting_mode = false;
        }
    }

    if (primary.conn.empty() || vms.empty()) return false;

    std::vector<std::string> str_args = {"gdctl", "set", "-L", "--primary", "-M", primary.conn};
    if (!primary.mode.empty()) { str_args.push_back("--mode"); str_args.push_back(primary.mode); }

    // Identify Pi TV (16:9 like 1920x1080 or 1280x720) vs iPad (4:3 like 1620x1215 or 1280x960)
    auto is_16_9 = [](const std::string& m) {
        return m.rfind("1920x1080", 0) == 0 || m.rfind("1280x720", 0) == 0 || m.rfind("1024x576", 0) == 0;
    };

    for (size_t i = 0; i < vms.size(); ++i) {
        std::string flag = "--right-of";
        if (preset == "pi_left_ipad_below") {
            flag = is_16_9(vms[i].mode) ? "--left-of" : "--below";
        } else if (preset == "pi_right_ipad_below") {
            flag = is_16_9(vms[i].mode) ? "--right-of" : "--below";
        } else if (preset == "pi_left_ipad_right") {
            flag = is_16_9(vms[i].mode) ? "--left-of" : "--right-of";
        } else if (preset == "all_left") {
            flag = "--left-of";
        } else if (preset == "all_right") {
            flag = "--right-of";
        }
        str_args.push_back("-L");
        str_args.push_back(flag);
        str_args.push_back(primary.conn);
        str_args.push_back("-M");
        str_args.push_back(vms[i].conn);
        if (!vms[i].mode.empty()) { str_args.push_back("--mode"); str_args.push_back(vms[i].mode); }
    }

    std::vector<const char*> c_args;
    for (const auto& s : str_args) c_args.push_back(s.c_str());
    spawn_detached(c_args);
    return true;
}

}  // namespace mss
