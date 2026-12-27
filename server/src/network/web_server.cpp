#include "mss/network/web_server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/tcp.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <sstream>

#include "mss/core/logger.hpp"

#include <random>

namespace mss::net {

namespace {

std::string base64_encode(const uint8_t* data, size_t len) {
    std::string out(((len + 2) / 3) * 4, '\0');
    const int written = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), data, static_cast<int>(len));
    if (written > 0) out.resize(static_cast<size_t>(written));
    return out;
}

std::string compute_ws_accept(const std::string& client_key) {
    static constexpr const char* kGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    const std::string combined = client_key + kGuid;
    unsigned char digest[SHA_DIGEST_LENGTH]{};
    SHA1(reinterpret_cast<const unsigned char*>(combined.data()), combined.size(), digest);
    return base64_encode(digest, SHA_DIGEST_LENGTH);
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) ++start;
    return s.substr(start);
}

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string url_decode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '+') {
            out += ' ';
        } else if (in[i] == '%' && i + 2 < in.size()) {
            const std::string hex = in.substr(i + 1, 2);
            try {
                out += static_cast<char>(std::stoi(hex, nullptr, 16));
                i += 2;
            } catch (...) {
                out += in[i];
            }
        } else {
            out += in[i];
        }
    }
    return out;
}

std::string query_param(const std::string& path, const std::string& key) {
    const auto qpos = path.find('?');
    if (qpos == std::string::npos) return {};
    const std::string qs = path.substr(qpos + 1);
    const std::string prefix = key + "=";
    size_t start = 0;
    while (start < qs.size()) {
        const auto amp = qs.find('&', start);
        const std::string part = (amp == std::string::npos) ? qs.substr(start) : qs.substr(start, amp - start);
        if (part.rfind(prefix, 0) == 0) {
            return url_decode(part.substr(prefix.size()));
        }
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    return {};
}

std::string mime_type_for(const std::filesystem::path& p) {
    const auto ext = p.extension().string();
    if (ext == ".html") return "text/html; charset=utf-8";
    if (ext == ".js") return "application/javascript; charset=utf-8";
    if (ext == ".css") return "text/css; charset=utf-8";
    if (ext == ".webmanifest" || ext == ".json") return "application/manifest+json; charset=utf-8";
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".png") return "image/png";
    return "application/octet-stream";
}

// Minimal, safe JSON field extractors for our simple flat control messages
std::string json_get_string(const std::string& json, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    auto pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return {};
    auto end = json.find('"', pos + 1);
    if (end == std::string::npos) return {};
    return json.substr(pos + 1, end - pos - 1);
}

double json_get_number(const std::string& json, const std::string& key, double fallback) {
    const std::string needle = "\"" + key + "\"";
    auto pos = json.find(needle);
    if (pos == std::string::npos) return fallback;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return fallback;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    try {
        return std::stod(json.substr(pos));
    } catch (...) {
        return fallback;
    }
}

std::string generate_pin_4() {
    std::random_device rd;
    std::uniform_int_distribution<int> dist(1000, 9999);
    return std::to_string(dist(rd));
}

}  // namespace

WebServer::WebServer(ServerConfig config, std::filesystem::path web_root, WebCallbacks callbacks)
    : config_(std::move(config)),
      web_root_(std::move(web_root)),
      callbacks_(std::move(callbacks)),
      pairing_pin_(generate_pin_4()) {}

WebServer::~WebServer() {
    stop();
}

bool WebServer::start() {
    if (running_.load()) return true;

    listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) {
        Logger::log(LogLevel::Error, "WebServer", "socket() fehlgeschlagen.");
        return false;
    }

    int opt = 1;
    ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(config_.web_port);
    if (::inet_pton(AF_INET, config_.bind_address.c_str(), &addr.sin_addr) != 1) {
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        Logger::log(LogLevel::Error, "WebServer", "bind() fehlgeschlagen: " + std::string(std::strerror(errno)));
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    sockaddr_in bound{};
    socklen_t bound_len = sizeof(bound);
    if (::getsockname(listen_fd_, reinterpret_cast<sockaddr*>(&bound), &bound_len) == 0) {
        bound_port_.store(ntohs(bound.sin_port));
    }

    if (::listen(listen_fd_, 16) < 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    running_.store(true);
    accept_thread_ = std::thread(&WebServer::accept_loop, this);

    Logger::log(LogLevel::Info, "WebServer",
                "iPad Web-App (PWA) aktiv auf http://" + config_.bind_address + ":" +
                    std::to_string(bound_port_.load()));
    return true;
}

void WebServer::stop() {
    if (!running_.exchange(false)) return;
    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        for (auto& [id, client] : ws_clients_) {
            if (client && client->fd >= 0) {
                ::shutdown(client->fd, SHUT_RDWR);
            }
        }
    }
    if (listen_fd_ >= 0) {
        ::shutdown(listen_fd_, SHUT_RDWR);
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
    if (accept_thread_.joinable()) {
        accept_thread_.join();
    }
}

void WebServer::accept_loop() {
    while (running_.load()) {
        pollfd pfd{};
        pfd.fd = listen_fd_;
        pfd.events = POLLIN;
        if (::poll(&pfd, 1, 50) <= 0 || (pfd.revents & POLLIN) == 0) {
            continue;
        }

        sockaddr_in peer{};
        socklen_t peer_len = sizeof(peer);
        const int client_fd = ::accept(listen_fd_, reinterpret_cast<sockaddr*>(&peer), &peer_len);
        if (client_fd < 0) continue;

        int nodelay = 1;
        ::setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
        int tos = IPTOS_LOWDELAY;
        ::setsockopt(client_fd, IPPROTO_IP, IP_TOS, &tos, sizeof(tos));
        int sndbuf = 65536;
        ::setsockopt(client_fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));
#ifdef TCP_NOTSENT_LOWAT
        int lowat = 16384;
        ::setsockopt(client_fd, IPPROTO_TCP, TCP_NOTSENT_LOWAT, &lowat, sizeof(lowat));
#endif
#ifdef TCP_QUICKACK
        int quickack = 1;
        ::setsockopt(client_fd, IPPROTO_TCP, TCP_QUICKACK, &quickack, sizeof(quickack));
#endif

        char ip_buf[INET_ADDRSTRLEN]{};
        ::inet_ntop(AF_INET, &peer.sin_addr, ip_buf, sizeof(ip_buf));
        std::string peer_ip = ip_buf;

        std::thread([this, client_fd, peer_ip]() {
            handle_connection(client_fd, peer_ip);
            ::close(client_fd);
        }).detach();
    }
}

void WebServer::handle_connection(int client_fd, const std::string& peer_ip) {
    std::string request;
    char buf[4096];
    while (request.find("\r\n\r\n") == std::string::npos && request.size() < 16384 && running_.load()) {
        pollfd pfd{.fd = client_fd, .events = POLLIN, .revents = 0};
        if (::poll(&pfd, 1, 2000) <= 0) return;
        const ssize_t n = ::recv(client_fd, buf, sizeof(buf), 0);
        if (n <= 0) return;
        request.append(buf, static_cast<size_t>(n));
    }

    std::istringstream iss(request);
    std::string method, path, version;
    iss >> method >> path >> version;
    if (method != "GET" && method != "POST") {
        const std::string resp = "HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }

    // REST API for Live PC-Dashboard (/api/stats) and Stream Deck (/api/action?id=...)
    if (path == "/api/stats") {
        const std::string body = callbacks_.on_stats_requested ? callbacks_.on_stats_requested() : "{}";
        std::ostringstream oss;
        oss << "HTTP/1.1 200 OK\r\n"
            << "Content-Type: application/json; charset=utf-8\r\n"
            << "Content-Length: " << body.size() << "\r\n"
            << "Cache-Control: no-store\r\n"
            << "Connection: close\r\n\r\n"
            << body;
        const std::string resp = oss.str();
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path == "/api/media") {
        const std::string body = callbacks_.on_media_requested ? callbacks_.on_media_requested() : "{}";
        std::ostringstream oss;
        oss << "HTTP/1.1 200 OK\r\n"
            << "Content-Type: application/json; charset=utf-8\r\n"
            << "Content-Length: " << body.size() << "\r\n"
            << "Cache-Control: no-store\r\n"
            << "Connection: close\r\n\r\n"
            << body;
        const std::string resp = oss.str();
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/cover", 0) == 0) {
        const std::string cover_path = callbacks_.on_cover_path_requested ? callbacks_.on_cover_path_requested() : "";
        std::ifstream f(cover_path, std::ios::binary);
        if (!cover_path.empty() && f) {
            std::string img((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            std::ostringstream oss;
            oss << "HTTP/1.1 200 OK\r\n"
                << "Content-Type: image/png\r\n"
                << "Content-Length: " << img.size() << "\r\n"
                << "Cache-Control: no-cache\r\n"
                << "Connection: close\r\n\r\n";
            const std::string hdr = oss.str();
            send_all(client_fd, reinterpret_cast<const uint8_t*>(hdr.data()), hdr.size());
            send_all(client_fd, reinterpret_cast<const uint8_t*>(img.data()), img.size());
        } else {
            const std::string resp = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        }
        return;
    }
    if (path.rfind("/api/seek?pos=", 0) == 0) {
        bool ok = false;
        try {
            const double sec = std::stod(path.substr(14));
            ok = callbacks_.on_seek_requested ? callbacks_.on_seek_requested(sec) : false;
        } catch (...) {}
        const std::string body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/volume?val=", 0) == 0) {
        bool ok = false;
        try {
            const int pct = std::stoi(path.substr(16));
            ok = callbacks_.on_volume_requested ? callbacks_.on_volume_requested(pct) : false;
        } catch (...) {}
        const std::string body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path == "/api/devices") {
        const std::string mons = callbacks_.on_monitors_requested ? callbacks_.on_monitors_requested() : "[]";
        std::ostringstream clients_ss;
        std::ostringstream paused_ss;
        size_t ws_count = 0;
        {
            std::lock_guard<std::mutex> lock(clients_mutex_);
            ws_count = ws_clients_.size();
            clients_ss << "[";
            bool first = true;
            for (const auto& [cid, st] : ws_clients_) {
                if (!first) clients_ss << ",";
                first = false;
                const std::string label = (st->codec == "h264") ? "Pi 3 TV" : "iPad / Web";
                clients_ss << "{\"id\":" << cid
                           << ",\"ip\":\"" << st->peer_ip << "\""
                           << ",\"label\":\"" << label << "\""
                           << ",\"codec\":\"" << st->codec << "\""
                           << ",\"width\":" << st->width
                           << ",\"height\":" << st->height
                           << ",\"fps\":" << st->fps << "}";
            }
            clients_ss << "]";

            paused_ss << "[";
            bool pfirst = true;
            for (const auto& ip : paused_ips_) {
                if (!pfirst) paused_ss << ",";
                pfirst = false;
                paused_ss << "\"" << ip << "\"";
            }
            paused_ss << "]";
        }
        std::string pin_copy;
        {
            std::lock_guard<std::mutex> lock(clients_mutex_);
            pin_copy = pairing_pin_;
        }
        const std::string lan_ip = callbacks_.on_lan_ip_requested ? callbacks_.on_lan_ip_requested() : "127.0.0.1";
        const std::string desktop_env = callbacks_.on_desktop_env_requested ? callbacks_.on_desktop_env_requested() : "Linux";
        std::ostringstream body_ss;
        body_ss << "{\"monitors\":" << mons
                << ",\"clients\":" << clients_ss.str()
                << ",\"paused_ips\":" << paused_ss.str()
                << ",\"connected_clients\":" << ws_count
                << ",\"desktop\":\"" << desktop_env << "\""
                << ",\"lan_ip\":\"" << lan_ip << "\""
                << ",\"port\":" << bound_port_.load()
                << ",\"tv_audio\":" << (tv_audio_enabled_.load() ? "true" : "false")
                << ",\"ipad_audio\":" << (ipad_audio_enabled_.load() ? "true" : "false")
                << ",\"tv_volume\":" << tv_audio_volume_.load()
                << ",\"ipad_volume\":" << ipad_audio_volume_.load()
                << ",\"auto_mute_pc\":" << (auto_mute_pc_on_tv_.load() ? "true" : "false")
                << ",\"pin_required\":" << (pin_required_.load() ? "true" : "false")
                << ",\"pin\":\"" << pin_copy << "\"}";
        const std::string body = body_ss.str();
        std::ostringstream oss;
        oss << "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
            << "Content-Length: " << body.size() << "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n"
            << body;
        const std::string resp = oss.str();
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/disconnect", 0) == 0) {
        bool ok = false;
        const std::string all = query_param(path, "all");
        const std::string id_str = query_param(path, "id");
        if (all == "1" || all == "true") {
            ok = disconnect_all_clients() > 0;
        } else if (!id_str.empty()) {
            try {
                ok = disconnect_client(std::stoull(id_str));
            } catch (...) {}
        }
        const std::string body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/allow", 0) == 0) {
        const std::string all = query_param(path, "all");
        const std::string ip = query_param(path, "ip");
        {
            std::lock_guard<std::mutex> lock(clients_mutex_);
            if (all == "1" || all == "true") {
                paused_ips_.clear();
            } else if (!ip.empty()) {
                paused_ips_.erase(ip);
            }
        }
        Logger::log(LogLevel::Info, "WebServer",
                    ip.empty() ? "Alle pausierten Geräte wieder freigegeben."
                               : ("Gerät wieder freigegeben: " + ip));
        const std::string body = "{\"ok\":true}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/tv-audio?", 0) == 0) {
        const std::string on = query_param(path, "on");
        const bool enabled = (on == "1" || on == "true");
        tv_audio_enabled_.store(enabled);
        if (auto_mute_pc_on_tv_.load() && callbacks_.on_pc_mute_requested) {
            callbacks_.on_pc_mute_requested(enabled);
        }
        Logger::log(LogLevel::Info, "AudioStream",
                    std::string("TV-Audio (HDMI Pi 3): ") + (enabled ? "AN" : "AUS"));
        const std::string body = std::string("{\"tv_audio\":") + (enabled ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/audio-gain?", 0) == 0) {
        const std::string target = query_param(path, "target");
        int val = 100;
        try { val = std::clamp(std::stoi(query_param(path, "val")), 0, 150); } catch (...) {}
        if (target == "ipad") ipad_audio_volume_.store(val);
        else tv_audio_volume_.store(val);
        const std::string body = "{\"ok\":true,\"val\":" + std::to_string(val) + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/auto-mute?", 0) == 0) {
        const std::string on = query_param(path, "on");
        const bool enabled = (on == "1" || on == "true");
        auto_mute_pc_on_tv_.store(enabled);
        if (enabled && tv_audio_enabled_.load() && callbacks_.on_pc_mute_requested) {
            callbacks_.on_pc_mute_requested(true);
        }
        const std::string body = std::string("{\"auto_mute_pc\":") + (enabled ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/pin", 0) == 0) {
        const std::string en = query_param(path, "enabled");
        const std::string regen = query_param(path, "regen");
        if (!en.empty()) pin_required_.store(en == "1" || en == "true");
        std::string pin_copy;
        {
            std::lock_guard<std::mutex> lock(clients_mutex_);
            if (regen == "1" || regen == "true") pairing_pin_ = generate_pin_4();
            pin_copy = pairing_pin_;
        }
        Logger::log(LogLevel::Info, "Security",
                    std::string("Pairing-PIN ") + (pin_required_.load() ? ("AKTIV (" + pin_copy + ")") : "AUS"));
        const std::string body = std::string("{\"pin_required\":") + (pin_required_.load() ? "true" : "false") +
                                 ",\"pin\":\"" + pin_copy + "\"}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/layout-coords?", 0) == 0) {
        const std::string spec = query_param(path, "spec");
        const bool ok = callbacks_.on_layout_coords_requested ? callbacks_.on_layout_coords_requested(spec) : false;
        const std::string body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/ipad-audio?", 0) == 0) {
        const std::string on = query_param(path, "on");
        const bool enabled = (on == "1" || on == "true");
        ipad_audio_enabled_.store(enabled);
        Logger::log(LogLevel::Info, "AudioStream",
                    std::string("iPad-Audio: ") + (enabled ? "AN" : "AUS"));
        // Notify connected iPad / Web clients immediately
        std::vector<uint64_t> web_ids;
        {
            std::lock_guard<std::mutex> lock(clients_mutex_);
            for (const auto& [cid, st] : ws_clients_) {
                if (st && st->codec != "h264") web_ids.push_back(cid);
            }
        }
        const std::string msg = std::string("{\"type\":\"ipad_audio\",\"enabled\":") + (enabled ? "true" : "false") + "}";
        for (const auto cid : web_ids) {
            send_text_event(cid, msg);
        }
        const std::string body = std::string("{\"ipad_audio\":") + (enabled ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/layout?", 0) == 0) {
        const std::string preset = query_param(path, "preset");
        const bool ok = callbacks_.on_layout_preset_requested ? callbacks_.on_layout_preset_requested(preset) : false;
        const std::string body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path == "/api/mixer") {
        const std::string body = callbacks_.on_mixer_requested ? callbacks_.on_mixer_requested() : "[]";
        std::ostringstream oss;
        oss << "HTTP/1.1 200 OK\r\n"
            << "Content-Type: application/json; charset=utf-8\r\n"
            << "Content-Length: " << body.size() << "\r\n"
            << "Cache-Control: no-store\r\n"
            << "Connection: close\r\n\r\n"
            << body;
        const std::string resp = oss.str();
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/mixer-vol?", 0) == 0) {
        bool ok = false;
        try {
            const uint32_t id = static_cast<uint32_t>(std::stoul(query_param(path, "id")));
            const int val = std::stoi(query_param(path, "val"));
            ok = callbacks_.on_app_volume_requested ? callbacks_.on_app_volume_requested(id, val) : false;
        } catch (...) {}
        const std::string body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/mixer-mute?", 0) == 0) {
        bool ok = false;
        try {
            const uint32_t id = static_cast<uint32_t>(std::stoul(query_param(path, "id")));
            ok = callbacks_.on_app_mute_requested ? callbacks_.on_app_mute_requested(id) : false;
        } catch (...) {}
        const std::string body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/search-results?", 0) == 0) {
        const std::string q = query_param(path, "q");
        const std::string body = callbacks_.on_search_results_requested ? callbacks_.on_search_results_requested(q) : "[]";
        std::ostringstream oss;
        oss << "HTTP/1.1 200 OK\r\n"
            << "Content-Type: application/json; charset=utf-8\r\n"
            << "Content-Length: " << body.size() << "\r\n"
            << "Cache-Control: no-store\r\n"
            << "Connection: close\r\n\r\n"
            << body;
        const std::string resp = oss.str();
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/play?", 0) == 0) {
        const std::string uri = query_param(path, "uri");
        const bool ok = callbacks_.on_play_uri_requested ? callbacks_.on_play_uri_requested(uri) : false;
        const std::string body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/search?", 0) == 0) {
        const std::string target = query_param(path, "target");
        const std::string q = query_param(path, "q");
        const bool ok = callbacks_.on_search_requested ? callbacks_.on_search_requested(target, q) : false;
        const std::string body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }
    if (path.rfind("/api/action?id=", 0) == 0) {
        const std::string action_id = path.substr(15);
        const bool ok = callbacks_.on_action_requested ? callbacks_.on_action_requested(action_id) : false;
        const std::string body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
        std::ostringstream oss;
        oss << "HTTP/1.1 " << (ok ? "200 OK" : "400 Bad Request") << "\r\n"
            << "Content-Type: application/json; charset=utf-8\r\n"
            << "Content-Length: " << body.size() << "\r\n"
            << "Cache-Control: no-store\r\n"
            << "Connection: close\r\n\r\n"
            << body;
        const std::string resp = oss.str();
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }

    std::string ws_key;
    bool is_ws_upgrade = false;
    std::string line;
    std::getline(iss, line);
    while (std::getline(iss, line)) {
        line = trim(line);
        if (line.empty()) break;
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string k = to_lower(trim(line.substr(0, colon)));
        const std::string v = trim(line.substr(colon + 1));
        if (k == "upgrade" && to_lower(v) == "websocket") is_ws_upgrade = true;
        if (k == "sec-websocket-key") ws_key = v;
    }

    const bool is_audio_ws = (path == "/ws-audio" || path.rfind("/ws-audio?", 0) == 0);
    if (is_ws_upgrade && !ws_key.empty() && (path == "/ws" || is_audio_ws)) {
        if (path == "/ws") {
            std::lock_guard<std::mutex> lock(clients_mutex_);
            if (paused_ips_.count(peer_ip) > 0) {
                const std::string resp = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
                return;
            }
        }
        const std::string accept_key = compute_ws_accept(ws_key);
        const std::string resp =
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: " + accept_key + "\r\n\r\n";
        if (!send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size())) {
            return;
        }
        if (is_audio_ws) {
            const bool is_ipad = (query_param(path, "target") == "ipad");
            handle_audio_websocket(client_fd, peer_ip, is_ipad);
        } else {
            handle_websocket(client_fd, peer_ip);
        }
        return;
    }

    serve_http_file(client_fd, path);
}

void WebServer::serve_http_file(int client_fd, const std::string& req_path) {
    std::string clean = req_path;
    if (const auto q = clean.find('?'); q != std::string::npos) clean.resize(q);
    if (clean == "/" || clean.empty()) clean = "/index.html";

    // Block path traversal
    if (clean.find("..") != std::string::npos) {
        const std::string resp = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }

    const auto file_path = web_root_ / clean.substr(1);
    std::ifstream file(file_path, std::ios::binary);
    if (!file) {
        const std::string body = "404 Not Found";
        const std::string resp = "HTTP/1.1 404 Not Found\r\nContent-Length: " + std::to_string(body.size()) +
                                 "\r\nConnection: close\r\n\r\n" + body;
        send_all(client_fd, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
        return;
    }

    std::string body((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::ostringstream oss;
    oss << "HTTP/1.1 200 OK\r\n"
        << "Content-Type: " << mime_type_for(file_path) << "\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Cache-Control: no-store\r\n"
        << "Connection: close\r\n\r\n";
    const std::string header = oss.str();
    send_all(client_fd, reinterpret_cast<const uint8_t*>(header.data()), header.size());
    send_all(client_fd, reinterpret_cast<const uint8_t*>(body.data()), body.size());
}

void WebServer::handle_websocket(int client_fd, const std::string& peer_ip) {
    const uint64_t client_id = next_client_id_.fetch_add(1);
    auto client = std::make_shared<WsClientState>();
    client->fd = client_fd;
    client->peer_ip = peer_ip;

    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        ws_clients_[client_id] = client;
    }
    Logger::log(LogLevel::Info, "WebServer",
                "WebSocket #" + std::to_string(client_id) + " verbunden von " + peer_ip);

    auto read_exact = [&](uint8_t* dst, size_t len) -> bool {
        size_t got = 0;
        while (got < len && running_.load()) {
            pollfd pfd{.fd = client_fd, .events = POLLIN, .revents = 0};
            const int rc = ::poll(&pfd, 1, 100);
            if (rc == 0) continue;
            if (rc < 0) return false;
            const ssize_t n = ::recv(client_fd, dst + got, len - got, 0);
            if (n <= 0) return false;
            got += static_cast<size_t>(n);
        }
        return got == len;
    };

    bool session_started = false;
    while (running_.load()) {
        uint8_t hdr[2]{};
        if (!read_exact(hdr, 2)) break;

        const uint8_t opcode = hdr[0] & 0x0F;
        const bool masked = (hdr[1] & 0x80) != 0;
        uint64_t payload_len = hdr[1] & 0x7F;

        if (payload_len == 126) {
            uint8_t ext[2]{};
            if (!read_exact(ext, 2)) break;
            payload_len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
        } else if (payload_len == 127) {
            uint8_t ext[8]{};
            if (!read_exact(ext, 8)) break;
            payload_len = 0;
            for (int i = 0; i < 8; ++i) payload_len = (payload_len << 8) | ext[i];
        }
        if (payload_len > 65536) break;

        uint8_t mask[4]{};
        if (masked && !read_exact(mask, 4)) break;

        std::vector<uint8_t> payload(static_cast<size_t>(payload_len));
        if (payload_len > 0 && !read_exact(payload.data(), payload.size())) break;

        if (masked) {
            for (size_t i = 0; i < payload.size(); ++i) payload[i] ^= mask[i & 3];
        }

        if (opcode == 0x08) {  // Close
            break;
        } else if (opcode == 0x09) {  // Ping -> Pong
            send_ws_frame(client, 0x0A, payload.data(), payload.size());
        } else if (opcode == 0x01) {  // Text JSON
            std::string text(reinterpret_cast<const char*>(payload.data()), payload.size());
            handle_ws_text(client_id, client, peer_ip, text, session_started);
        }
    }

    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        ws_clients_.erase(client_id);
    }
    if (session_started && callbacks_.on_client_disconnected) {
        callbacks_.on_client_disconnected(client_id);
    }
    Logger::log(LogLevel::Info, "WebServer",
                "WebSocket #" + std::to_string(client_id) + " getrennt: " + peer_ip);
}

void WebServer::handle_audio_websocket(int client_fd, const std::string& peer_ip, bool is_ipad) {
    Logger::log(LogLevel::Info, "AudioStream",
                std::string(is_ipad ? "iPad-Audio-Stream" : "TV-Audio-Stream") + " gestartet für " + peer_ip);

    int pipe_fds[2]{-1, -1};
    if (::pipe(pipe_fds) != 0) {
        Logger::log(LogLevel::Error, "AudioStream", "pipe() fehlgeschlagen.");
        return;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        return;
    }
    if (pid == 0) {
        ::close(pipe_fds[0]);
        ::dup2(pipe_fds[1], STDOUT_FILENO);
        ::close(pipe_fds[1]);
        ::execlp("parec", "parec",
                 "--format=s16le",
                 "--rate=48000",
                 "--channels=2",
                 "--latency-msec=20",
                 "--device=@DEFAULT_MONITOR@",
                 static_cast<char*>(nullptr));
        ::_exit(127);
    }

    ::close(pipe_fds[1]);
    // 20 ms of 48kHz stereo 16-bit PCM = 960 * 4 = 3840 bytes
    constexpr size_t kChunkBytes = 3840;
    std::vector<uint8_t> pcm(kChunkBytes);

    while (running_.load()) {
        // Check if client closed WebSocket
        pollfd pfds[2] = {
            {.fd = pipe_fds[0], .events = POLLIN, .revents = 0},
            {.fd = client_fd, .events = POLLIN, .revents = 0},
        };
        const int rc = ::poll(pfds, 2, 100);
        if (rc < 0) break;
        if (rc == 0) continue;

        if (pfds[1].revents & (POLLHUP | POLLERR | POLLNVAL)) break;
        if (pfds[1].revents & POLLIN) {
            uint8_t sink[64];
            const ssize_t cn = ::recv(client_fd, sink, sizeof(sink), MSG_DONTWAIT);
            if (cn <= 0) break;
        }

        if (pfds[0].revents & POLLIN) {
            size_t got = 0;
            while (got < kChunkBytes && running_.load()) {
                const ssize_t n = ::read(pipe_fds[0], pcm.data() + got, kChunkBytes - got);
                if (n <= 0) break;
                got += static_cast<size_t>(n);
            }
            if (got < kChunkBytes) break;

            // If the target's audio toggle is OFF in Control App, skip without dropping the connection
            const bool enabled = is_ipad ? ipad_audio_enabled_.load(std::memory_order_relaxed)
                                         : tv_audio_enabled_.load(std::memory_order_relaxed);
            if (!enabled) {
                continue;
            }

            // Apply per-target software volume gain (0..150%) directly to S16_LE PCM samples
            const int vol_pct = is_ipad ? ipad_audio_volume_.load(std::memory_order_relaxed)
                                        : tv_audio_volume_.load(std::memory_order_relaxed);
            if (vol_pct != 100) {
                const float gain = static_cast<float>(vol_pct) / 100.0f;
                auto* samples = reinterpret_cast<int16_t*>(pcm.data());
                const size_t n_samples = got / sizeof(int16_t);
                for (size_t i = 0; i < n_samples; ++i) {
                    const float scaled = static_cast<float>(samples[i]) * gain;
                    samples[i] = static_cast<int16_t>(std::clamp(scaled, -32768.0f, 32767.0f));
                }
            }

            // Send directly as binary WebSocket frame (single thread owns client_fd)
            uint8_t hdr[4] = {
                0x82,  // FIN + Binary
                126,
                static_cast<uint8_t>((got >> 8) & 0xFF),
                static_cast<uint8_t>(got & 0xFF),
            };
            if (!send_all(client_fd, hdr, sizeof(hdr)) || !send_all(client_fd, pcm.data(), got)) {
                break;
            }
        }
        if (pfds[0].revents & (POLLHUP | POLLERR)) break;
    }

    ::close(pipe_fds[0]);
    ::kill(pid, SIGTERM);
    int status = 0;
    ::waitpid(pid, &status, 0);
    Logger::log(LogLevel::Info, "AudioStream", "Audio-Stream beendet für " + peer_ip);
}

void WebServer::handle_ws_text(uint64_t client_id, const std::shared_ptr<WsClientState>& client,
                               const std::string& peer_ip, const std::string& text, bool& session_started) {
    const std::string type = json_get_string(text, "type");
    if (type == "hello") {
        const uint16_t w = static_cast<uint16_t>(std::clamp(json_get_number(text, "width", config_.width), 320.0, 4096.0));
        const uint16_t h = static_cast<uint16_t>(std::clamp(json_get_number(text, "height", config_.height), 240.0, 4096.0));
        const uint16_t fps = static_cast<uint16_t>(std::clamp(json_get_number(text, "fps", config_.fps), 15.0, 120.0));
        const int quality = static_cast<int>(std::clamp(json_get_number(text, "quality", 75.0), 30.0, 95.0));
        std::string codec = json_get_string(text, "codec");
        if (codec != "h264") codec = "jpeg";

        if (pin_required_.load() && codec != "h264") {
            const std::string supplied_pin = json_get_string(text, "pin");
            std::string expected_pin;
            {
                std::lock_guard<std::mutex> lock(clients_mutex_);
                expected_pin = pairing_pin_;
            }
            if (supplied_pin != expected_pin) {
                const std::string err = "{\"type\":\"auth_error\",\"reason\":\"invalid_pin\"}";
                send_ws_frame(client, 0x01, reinterpret_cast<const uint8_t*>(err.data()), err.size());
                ::shutdown(client->fd, SHUT_RDWR);
                Logger::log(LogLevel::Warn, "Security", "Verbindung von " + peer_ip + " abgelehnt (falsche PIN).");
                return;
            }
        }
        const uint32_t bitrate = static_cast<uint32_t>(std::clamp(json_get_number(text, "bitrate", 3500.0), 500.0, 25000.0));
        std::string dock = json_get_string(text, "dock");
        if (dock.empty()) dock = "right";
        std::string anchor = json_get_string(text, "anchor");
        if (anchor.empty()) anchor = "pc";

        {
            std::lock_guard<std::mutex> lock(clients_mutex_);
            client->width = w;
            client->height = h;
            client->fps = fps;
            client->codec = codec;
        }

        std::ostringstream ack;
        ack << "{\"type\":\"hello_ack\",\"server\":\"" << config_.server_name
            << "\",\"client_id\":" << client_id
            << ",\"width\":" << w << ",\"height\":" << h
            << ",\"fps\":" << fps << ",\"codec\":\"" << codec
            << "\",\"ipad_audio\":" << (ipad_audio_enabled_.load() ? "true" : "false")
            << ",\"mode\":\"" << config_.capture_mode << "\"}";
        const std::string ack_str = ack.str();
        send_ws_frame(client, 0x01, reinterpret_cast<const uint8_t*>(ack_str.data()), ack_str.size());

        session_started = true;
        if (callbacks_.on_client_connected) {
            auto req = WebClientRequest{
                .client_id = client_id,
                .peer_ip = peer_ip,
                .width = w,
                .height = h,
                .fps = fps,
                .quality = quality,
                .codec = codec,
                .bitrate_kbps = bitrate,
                .dock_position = dock,
                .dock_anchor = anchor,
            };
            std::thread([cb = callbacks_.on_client_connected, req]() { cb(req); }).detach();
        }
    } else if (type == "ping") {
        const double t = json_get_number(text, "t", 0.0);
        std::ostringstream pong;
        pong << "{\"type\":\"pong\",\"t\":" << static_cast<uint64_t>(t) << "}";
        const std::string pong_str = pong.str();
        send_ws_frame(client, 0x01, reinterpret_cast<const uint8_t*>(pong_str.data()), pong_str.size());
    } else if (type == "quality") {
        const int q = static_cast<int>(std::clamp(json_get_number(text, "quality", 75.0), 30.0, 95.0));
        if (callbacks_.on_quality_changed) {
            callbacks_.on_quality_changed(client_id, q);
        }
    } else if (type == "dock") {
        const std::string pos = json_get_string(text, "pos");
        std::string anchor = json_get_string(text, "anchor");
        if (anchor.empty()) anchor = "pc";
        if (!pos.empty() && callbacks_.on_dock_changed) {
            callbacks_.on_dock_changed(client_id, pos, anchor);
        }
    } else if (type == "input") {
        const std::string kind = json_get_string(text, "kind");
        proto::InputEventMessage evt{};
        if (kind == "down") evt.type = proto::InputEventType::PointerDown;
        else if (kind == "up") evt.type = proto::InputEventType::PointerUp;
        else if (kind == "scroll") evt.type = proto::InputEventType::Scroll;
        else if (kind == "keydown") evt.type = proto::InputEventType::KeyDown;
        else if (kind == "keyup") evt.type = proto::InputEventType::KeyUp;
        else evt.type = proto::InputEventType::PointerMove;

        evt.button = static_cast<uint8_t>(std::clamp(json_get_number(text, "btn", 1.0), 1.0, 3.0));
        const double nx = std::clamp(json_get_number(text, "x", 0.0), 0.0, 1.0);
        const double ny = std::clamp(json_get_number(text, "y", 0.0), 0.0, 1.0);
        evt.x_norm = static_cast<uint16_t>(nx * 65535.0);
        evt.y_norm = static_cast<uint16_t>(ny * 65535.0);
        evt.scroll_dx = static_cast<int16_t>(json_get_number(text, "dx", 0.0));
        evt.scroll_dy = static_cast<int16_t>(json_get_number(text, "dy", 0.0));
        evt.keysym = static_cast<uint32_t>(std::max(0.0, json_get_number(text, "keysym", 0.0)));

        if (callbacks_.on_input_event) {
            callbacks_.on_input_event(client_id, evt);
        }
    } else if (type == "disconnect") {
        ::shutdown(client->fd, SHUT_RDWR);
    }
}

void WebServer::send_jpeg_frame(uint64_t client_id, uint16_t width, uint16_t height,
                                const std::vector<uint8_t>& jpeg_bytes) {
    if (jpeg_bytes.empty()) return;

    std::shared_ptr<WsClientState> client;
    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        const auto it = ws_clients_.find(client_id);
        if (it == ws_clients_.end()) return;
        client = it->second;
    }
    if (!client || client->frame_in_flight.exchange(true)) {
        return;  // Drop frame cleanly for this client without affecting other iPads
    }

    {
        std::lock_guard<std::mutex> lock(client->send_mutex);
        const int fd = client->fd;
        if (fd >= 0) {
            uint8_t mssj_hdr[12] = {
                'M', 'S', 'S', 'J', 0, 0,
                static_cast<uint8_t>((width >> 8) & 0xFF),
                static_cast<uint8_t>(width & 0xFF),
                static_cast<uint8_t>((height >> 8) & 0xFF),
                static_cast<uint8_t>(height & 0xFF),
                0, 0,
            };

            uint8_t ws_hdr[10]{};
            size_t ws_hdr_len = 0;
            ws_hdr[ws_hdr_len++] = static_cast<uint8_t>(0x80 | 0x02);  // FIN + Binary
            const size_t total_payload = sizeof(mssj_hdr) + jpeg_bytes.size();
            if (total_payload < 126) {
                ws_hdr[ws_hdr_len++] = static_cast<uint8_t>(total_payload);
            } else if (total_payload <= 65535) {
                ws_hdr[ws_hdr_len++] = 126;
                ws_hdr[ws_hdr_len++] = static_cast<uint8_t>((total_payload >> 8) & 0xFF);
                ws_hdr[ws_hdr_len++] = static_cast<uint8_t>(total_payload & 0xFF);
            } else {
                ws_hdr[ws_hdr_len++] = 127;
                for (int i = 7; i >= 0; --i) {
                    ws_hdr[ws_hdr_len++] = static_cast<uint8_t>((total_payload >> (i * 8)) & 0xFF);
                }
            }

            iovec iov[3] = {
                {ws_hdr, ws_hdr_len},
                {mssj_hdr, sizeof(mssj_hdr)},
                {const_cast<uint8_t*>(jpeg_bytes.data()), jpeg_bytes.size()},
            };
            msghdr msg{};
            msg.msg_iov = iov;
            msg.msg_iovlen = 3;

            const size_t expected_total = ws_hdr_len + total_payload;
            const ssize_t first_sent = ::sendmsg(fd, &msg, MSG_NOSIGNAL);
            bool ok = (first_sent == static_cast<ssize_t>(expected_total));
            if (first_sent > 0 && !ok) {
                size_t remaining_skip = static_cast<size_t>(first_sent);
                ok = true;
                for (int k = 0; k < 3 && ok; ++k) {
                    if (remaining_skip >= iov[k].iov_len) {
                        remaining_skip -= iov[k].iov_len;
                    } else {
                        const uint8_t* ptr = static_cast<const uint8_t*>(iov[k].iov_base) + remaining_skip;
                        ok = send_all(fd, ptr, iov[k].iov_len - remaining_skip);
                        remaining_skip = 0;
                    }
                }
            }

            if (ok && client->frames_sent.fetch_add(1) == 0) {
                Logger::log(LogLevel::Info, "WebServer",
                            "Client #" + std::to_string(client_id) + " erster Video-Frame gesendet (" +
                                std::to_string(jpeg_bytes.size() / 1024) + " KB)");
            }
        }
    }

    client->frame_in_flight.store(false);
}

void WebServer::send_h264_frame(uint64_t client_id, uint16_t width, uint16_t height,
                                const std::vector<uint8_t>& annexb_bytes, bool is_keyframe) {
    if (annexb_bytes.empty()) return;

    std::shared_ptr<WsClientState> client;
    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        const auto it = ws_clients_.find(client_id);
        if (it == ws_clients_.end()) return;
        client = it->second;
    }
    if (!client) return;

    // For H.264 over TCP we must preserve P-frame reference chain (never silently drop mid-GOP)
    std::lock_guard<std::mutex> lock(client->send_mutex);
    const int fd = client->fd;
    if (fd < 0) return;

    uint8_t mssh_hdr[12] = {
        'M', 'S', 'S', 'H',
        0, static_cast<uint8_t>(is_keyframe ? 1 : 0),
        static_cast<uint8_t>((width >> 8) & 0xFF),
        static_cast<uint8_t>(width & 0xFF),
        static_cast<uint8_t>((height >> 8) & 0xFF),
        static_cast<uint8_t>(height & 0xFF),
        0, 0,
    };

    uint8_t ws_hdr[10]{};
    size_t ws_hdr_len = 0;
    ws_hdr[ws_hdr_len++] = static_cast<uint8_t>(0x80 | 0x02);  // FIN + Binary
    const size_t total_payload = sizeof(mssh_hdr) + annexb_bytes.size();
    if (total_payload < 126) {
        ws_hdr[ws_hdr_len++] = static_cast<uint8_t>(total_payload);
    } else if (total_payload <= 65535) {
        ws_hdr[ws_hdr_len++] = 126;
        ws_hdr[ws_hdr_len++] = static_cast<uint8_t>((total_payload >> 8) & 0xFF);
        ws_hdr[ws_hdr_len++] = static_cast<uint8_t>(total_payload & 0xFF);
    } else {
        ws_hdr[ws_hdr_len++] = 127;
        for (int i = 7; i >= 0; --i) {
            ws_hdr[ws_hdr_len++] = static_cast<uint8_t>((total_payload >> (i * 8)) & 0xFF);
        }
    }

    iovec iov[3] = {
        {ws_hdr, ws_hdr_len},
        {mssh_hdr, sizeof(mssh_hdr)},
        {const_cast<uint8_t*>(annexb_bytes.data()), annexb_bytes.size()},
    };
    msghdr msg{};
    msg.msg_iov = iov;
    msg.msg_iovlen = 3;

    const size_t expected_total = ws_hdr_len + total_payload;
    const ssize_t first_sent = ::sendmsg(fd, &msg, MSG_NOSIGNAL);
    bool ok = (first_sent == static_cast<ssize_t>(expected_total));
    if (first_sent > 0 && !ok) {
        size_t remaining_skip = static_cast<size_t>(first_sent);
        ok = true;
        for (int k = 0; k < 3 && ok; ++k) {
            if (remaining_skip >= iov[k].iov_len) {
                remaining_skip -= iov[k].iov_len;
            } else {
                const uint8_t* ptr = static_cast<const uint8_t*>(iov[k].iov_base) + remaining_skip;
                ok = send_all(fd, ptr, iov[k].iov_len - remaining_skip);
                remaining_skip = 0;
            }
        }
    }

    if (ok && client->frames_sent.fetch_add(1) == 0) {
        Logger::log(LogLevel::Info, "WebServer",
                    "Client #" + std::to_string(client_id) + " erster H.264-Frame gesendet (" +
                        std::to_string(annexb_bytes.size() / 1024) + " KB)");
    }
}

void WebServer::send_text_event(uint64_t client_id, const std::string& json) {
    if (json.empty()) return;
    std::shared_ptr<WsClientState> client;
    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        const auto it = ws_clients_.find(client_id);
        if (it == ws_clients_.end()) return;
        client = it->second;
    }
    if (client) {
        send_ws_frame(client, 0x01, reinterpret_cast<const uint8_t*>(json.data()), json.size());
    }
}

bool WebServer::disconnect_client(uint64_t client_id) {
    std::shared_ptr<WsClientState> client;
    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        const auto it = ws_clients_.find(client_id);
        if (it == ws_clients_.end()) return false;
        client = it->second;
        if (client->codec == "h264" && !client->peer_ip.empty()) {
            paused_ips_.insert(client->peer_ip);
        }
    }
    if (!client) return false;
    const std::string bye = "{\"type\":\"server_disconnect\"}";
    send_ws_frame(client, 0x01, reinterpret_cast<const uint8_t*>(bye.data()), bye.size());
    send_ws_frame(client, 0x08, nullptr, 0);
    if (client->fd >= 0) {
        ::shutdown(client->fd, SHUT_RDWR);
    }
    Logger::log(LogLevel::Info, "WebServer",
                "Client #" + std::to_string(client_id) + " (" + client->peer_ip + ") manuell getrennt.");
    return true;
}

size_t WebServer::disconnect_all_clients() {
    std::vector<uint64_t> ids;
    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        ids.reserve(ws_clients_.size());
        for (const auto& [cid, _] : ws_clients_) {
            ids.push_back(cid);
        }
    }
    size_t count = 0;
    for (const auto cid : ids) {
        if (disconnect_client(cid)) ++count;
    }
    return count;
}

bool WebServer::send_ws_frame(const std::shared_ptr<WsClientState>& client, uint8_t opcode, const uint8_t* data,
                              size_t len) {
    if (!client || client->fd < 0) return false;
    std::lock_guard<std::mutex> lock(client->send_mutex);
    std::vector<uint8_t> hdr;
    hdr.reserve(10);
    hdr.push_back(static_cast<uint8_t>(0x80 | (opcode & 0x0F)));
    if (len < 126) {
        hdr.push_back(static_cast<uint8_t>(len));
    } else if (len <= 65535) {
        hdr.push_back(126);
        hdr.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        hdr.push_back(static_cast<uint8_t>(len & 0xFF));
    } else {
        hdr.push_back(127);
        for (int i = 7; i >= 0; --i) hdr.push_back(static_cast<uint8_t>((len >> (i * 8)) & 0xFF));
    }
    if (!send_all(client->fd, hdr.data(), hdr.size())) return false;
    return len == 0 || send_all(client->fd, data, len);
}

bool WebServer::send_all(int fd, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len && running_.load()) {
        const ssize_t n = ::send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return sent == len;
}

}  // namespace mss::net
