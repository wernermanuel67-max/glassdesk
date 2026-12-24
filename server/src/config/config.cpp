#include "mss/config/config.hpp"

#include <charconv>
#include <sstream>
#include <string_view>

namespace mss {

namespace {

template <typename T>
bool parse_uint(std::string_view sv, T& out) {
    if (sv.empty()) {
        return false;
    }
    T val{};
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
        return false;
    }
    out = val;
    return true;
}

}  // namespace

ConfigParseResult parse_cli_args(int argc, const char* const* argv) {
    ServerConfig cfg;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];

        auto require_value = [&](std::string_view flag) -> std::optional<std::string_view> {
            if (i + 1 >= argc) {
                return std::nullopt;
            }
            (void)flag;
            return std::string_view(argv[++i]);
        };

        if (arg == "-h" || arg == "--help") {
            cfg.show_help = true;
            return {cfg, {}};
        } else if (arg == "--bind") {
            auto val = require_value(arg);
            if (!val) return {std::nullopt, "Fehlender Wert für --bind"};
            cfg.bind_address = std::string(*val);
        } else if (arg == "--port") {
            auto val = require_value(arg);
            if (!val || !parse_uint(*val, cfg.control_port) || cfg.control_port == 0) {
                return {std::nullopt, "Ungültiger Wert für --port (1-65535)"};
            }
        } else if (arg == "--video-port") {
            auto val = require_value(arg);
            if (!val || !parse_uint(*val, cfg.video_port) || cfg.video_port == 0) {
                return {std::nullopt, "Ungültiger Wert für --video-port (1-65535)"};
            }
        } else if (arg == "--web-port") {
            auto val = require_value(arg);
            if (!val || !parse_uint(*val, cfg.web_port) || cfg.web_port == 0) {
                return {std::nullopt, "Ungültiger Wert für --web-port (1-65535)"};
            }
        } else if (arg == "--web-root") {
            auto val = require_value(arg);
            if (!val || val->empty()) {
                return {std::nullopt, "Fehlender Wert für --web-root"};
            }
            cfg.web_root = std::string(*val);
        } else if (arg == "--width") {
            auto val = require_value(arg);
            if (!val || !parse_uint(*val, cfg.width) || cfg.width < 320 || cfg.width > 4096) {
                return {std::nullopt, "Ungültiger Wert für --width (320-4096)"};
            }
        } else if (arg == "--height") {
            auto val = require_value(arg);
            if (!val || !parse_uint(*val, cfg.height) || cfg.height < 240 || cfg.height > 4096) {
                return {std::nullopt, "Ungültiger Wert für --height (240-4096)"};
            }
        } else if (arg == "--fps") {
            auto val = require_value(arg);
            if (!val || !parse_uint(*val, cfg.fps) || cfg.fps < 15 || cfg.fps > 120) {
                return {std::nullopt, "Ungültiger Wert für --fps (15-120)"};
            }
        } else if (arg == "--bitrate") {
            auto val = require_value(arg);
            if (!val || !parse_uint(*val, cfg.bitrate_kbps) || cfg.bitrate_kbps < 500 || cfg.bitrate_kbps > 50000) {
                return {std::nullopt, "Ungültiger Wert für --bitrate (500-50000 kbps)"};
            }
        } else if (arg == "--name") {
            auto val = require_value(arg);
            if (!val || val->empty() || val->size() > 64) {
                return {std::nullopt, "Ungültiger Wert für --name (1-64 Zeichen)"};
            }
            cfg.server_name = std::string(*val);
        } else if (arg == "--no-tls") {
            cfg.use_tls = false;
        } else if (arg == "--no-mdns") {
            cfg.use_mdns = false;
        } else if (arg == "--cert-dir") {
            auto val = require_value(arg);
            if (!val || val->empty()) {
                return {std::nullopt, "Fehlender Wert für --cert-dir"};
            }
            cfg.cert_dir = std::string(*val);
        } else if (arg == "--mode") {
            auto val = require_value(arg);
            if (!val || (*val != "portal" && *val != "test")) {
                return {std::nullopt, "Ungültiger Wert für --mode ('portal' oder 'test')"};
            }
            cfg.capture_mode = std::string(*val);
        } else if (arg == "--debug") {
            cfg.log_level = LogLevel::Debug;
        } else {
            return {std::nullopt, "Unbekannte Option: " + std::string(arg)};
        }
    }

    return {cfg, {}};
}

std::string format_cli_help(const char* program_name) {
    std::ostringstream oss;
    oss << "Manu Second Screen Server (CachyOS / Linux)\n"
        << "Verwendung: " << program_name << " [Optionen]\n\n"
        << "Optionen:\n"
        << "  --bind <IP>         Bind-Adresse (Standard: 0.0.0.0)\n"
        << "  --port <Port>       TCP Control-Port (Standard: 48200)\n"
        << "  --video-port <Port> UDP Video-Port (Standard: 48201)\n"
        << "  --web-port <Port>   iPad Web-App (PWA) HTTP/WS-Port (Standard: 8080)\n"
        << "  --web-root <Pfad>   Ordner der Web-App (Standard: automatisch)\n"
        << "  --width <px>        Virtuelle Breite (Standard: 1620)\n"
        << "  --height <px>       Virtuelle Höhe (Standard: 1215)\n"
        << "  --fps <Hz>          Ziel-FPS (Standard: 60)\n"
        << "  --bitrate <kbps>    Ziel-Bitrate in kbps (Standard: 8000)\n"
        << "  --name <Name>       Anzeigename des PCs (Standard: Manu-PC)\n"
        << "  --mode <Modus>      'portal' (echter virtueller Monitor) oder 'test' (Testbild)\n"
        << "  --no-tls            TLS deaktivieren (nur für lokales Debugging)\n"
        << "  --no-mdns           mDNS/Bonjour-Ankündigung deaktivieren\n"
        << "  --cert-dir <Pfad>   Ordner für TLS-Zertifikat/Key\n"
        << "  --debug             Ausführliche Debug-Logs aktivieren\n"
        << "  -h, --help          Diese Hilfe anzeigen\n";
    return oss.str();
}

}  // namespace mss
