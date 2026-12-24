#include "mss/network/control_server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <sstream>
#include <vector>

#include "mss/core/logger.hpp"

namespace mss::net {

ControlServer::ControlServer(ServerConfig config, ControlCallbacks callbacks)
    : config_(std::move(config)), callbacks_(std::move(callbacks)) {}

ControlServer::~ControlServer() {
    stop();
}

bool ControlServer::start() {
    if (running_.load()) {
        return true;
    }

    listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) {
        Logger::log(LogLevel::Error, "ControlServer", "socket() fehlgeschlagen: " + std::string(std::strerror(errno)));
        return false;
    }

    int opt = 1;
    ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(config_.control_port);
    if (::inet_pton(AF_INET, config_.bind_address.c_str(), &addr.sin_addr) != 1) {
        Logger::log(LogLevel::Error, "ControlServer", "Ungültige Bind-Adresse: " + config_.bind_address);
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        Logger::log(LogLevel::Error, "ControlServer", "bind() fehlgeschlagen: " + std::string(std::strerror(errno)));
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    sockaddr_in bound{};
    socklen_t bound_len = sizeof(bound);
    if (::getsockname(listen_fd_, reinterpret_cast<sockaddr*>(&bound), &bound_len) == 0) {
        bound_port_.store(ntohs(bound.sin_port));
    }

    if (::listen(listen_fd_, 4) < 0) {
        Logger::log(LogLevel::Error, "ControlServer", "listen() fehlgeschlagen: " + std::string(std::strerror(errno)));
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    running_.store(true);
    worker_ = std::thread(&ControlServer::run_loop, this);

    std::ostringstream oss;
    oss << "TCP Control-Server aktiv auf " << config_.bind_address << ':' << bound_port_.load();
    Logger::log(LogLevel::Info, "ControlServer", oss.str());
    return true;
}

void ControlServer::stop() {
    if (!running_.exchange(false)) {
        return;
    }
    if (listen_fd_ >= 0) {
        ::shutdown(listen_fd_, SHUT_RDWR);
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    Logger::log(LogLevel::Info, "ControlServer", "Control-Server gestoppt.");
}

void ControlServer::run_loop() {
    while (running_.load()) {
        pollfd pfd{};
        pfd.fd = listen_fd_;
        pfd.events = POLLIN;

        const int rc = ::poll(&pfd, 1, 50);
        if (rc <= 0) {
            continue;
        }
        if ((pfd.revents & POLLIN) == 0) {
            continue;
        }

        sockaddr_in peer{};
        socklen_t peer_len = sizeof(peer);
        const int client_fd = ::accept(listen_fd_, reinterpret_cast<sockaddr*>(&peer), &peer_len);
        if (client_fd < 0) {
            if (running_.load() && errno != EINTR) {
                Logger::log(LogLevel::Warn, "ControlServer", "accept() Fehler: " + std::string(std::strerror(errno)));
            }
            continue;
        }

        int nodelay = 1;
        ::setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));

        char ip_buf[INET_ADDRSTRLEN]{};
        ::inet_ntop(AF_INET, &peer.sin_addr, ip_buf, sizeof(ip_buf));
        std::string peer_ip = ip_buf;

        Logger::log(LogLevel::Info, "ControlServer", "Verbindung von " + peer_ip);
        handle_client(client_fd, peer_ip);
        ::close(client_fd);
        Logger::log(LogLevel::Info, "ControlServer", "Verbindung getrennt: " + peer_ip);
    }
}

void ControlServer::handle_client(int client_fd, const std::string& peer_ip) {
    bool handshake_done = false;
    uint8_t disconnect_reason = 0;

    while (running_.load()) {
        std::array<uint8_t, proto::kHeaderSize> raw_hdr{};
        if (!read_exact(client_fd, raw_hdr.data(), raw_hdr.size())) {
            break;
        }

        const auto hdr = proto::decode_header(raw_hdr);
        if (!hdr) {
            Logger::log(LogLevel::Warn, "ControlServer", "Ungültiger Frame-Header von " + peer_ip);
            break;
        }

        std::vector<uint8_t> payload(hdr->payload_length);
        if (hdr->payload_length > 0 && !read_exact(client_fd, payload.data(), payload.size())) {
            break;
        }

        switch (hdr->type) {
            case proto::MessageType::Hello: {
                const auto hello = proto::decode_hello(payload);
                if (!hello) {
                    Logger::log(LogLevel::Warn, "ControlServer", "Ungültiges HELLO-Payload");
                    return;
                }

                const uint16_t negotiated_w = (hello->width >= 320 && hello->width <= 4096) ? hello->width : config_.width;
                const uint16_t negotiated_h = (hello->height >= 240 && hello->height <= 4096) ? hello->height : config_.height;
                const uint16_t negotiated_fps = (hello->fps >= 15 && hello->fps <= 120) ? hello->fps : config_.fps;

                proto::HelloAckMessage ack{
                    .status = 0,
                    .width = negotiated_w,
                    .height = negotiated_h,
                    .fps = negotiated_fps,
                    .server_video_port = config_.video_port,
                    .server_name = config_.server_name,
                };
                const auto ack_payload = proto::encode_hello_ack(ack);
                const auto frame = proto::make_frame(proto::MessageType::HelloAck, ack_payload);
                if (!write_all(client_fd, frame.data(), frame.size())) {
                    return;
                }

                handshake_done = true;
                if (callbacks_.on_client_connected) {
                    callbacks_.on_client_connected(ClientSessionInfo{
                        .peer_ip = peer_ip,
                        .device_name = hello->device_name,
                        .width = negotiated_w,
                        .height = negotiated_h,
                        .fps = negotiated_fps,
                        .client_udp_port = hello->client_udp_port,
                    });
                }
                break;
            }

            case proto::MessageType::Ping: {
                const auto ping = proto::decode_ping(payload);
                if (!ping) {
                    return;
                }
                proto::PongMessage pong{
                    .client_timestamp_us = ping->client_timestamp_us,
                    .server_timestamp_us = proto::steady_now_us(),
                };
                const auto pong_payload = proto::encode_pong(pong);
                const auto frame = proto::make_frame(proto::MessageType::Pong, pong_payload);
                if (!write_all(client_fd, frame.data(), frame.size())) {
                    return;
                }
                break;
            }

            case proto::MessageType::ConfigUpdate: {
                const auto upd = proto::decode_config_update(payload);
                if (!upd) {
                    return;
                }
                if (callbacks_.on_config_updated) {
                    callbacks_.on_config_updated(*upd);
                }
                break;
            }

            case proto::MessageType::KeyframeReq: {
                if (callbacks_.on_keyframe_requested) {
                    callbacks_.on_keyframe_requested();
                }
                break;
            }

            case proto::MessageType::Disconnect: {
                if (const auto disc = proto::decode_disconnect(payload)) {
                    disconnect_reason = disc->reason_code;
                }
                if (handshake_done && callbacks_.on_client_disconnected) {
                    callbacks_.on_client_disconnected(disconnect_reason);
                }
                return;
            }

            default:
                Logger::log(LogLevel::Debug, "ControlServer", "Ignoriere unbekannten/nicht-serverseitigen Nachrichtentyp");
                break;
        }
    }

    if (handshake_done && callbacks_.on_client_disconnected) {
        callbacks_.on_client_disconnected(disconnect_reason);
    }
}

bool ControlServer::read_exact(int fd, uint8_t* dst, size_t len) {
    size_t received = 0;
    while (received < len && running_.load()) {
        pollfd pfd{};
        pfd.fd = fd;
        pfd.events = POLLIN;
        const int rc = ::poll(&pfd, 1, 50);
        if (rc == 0) {
            continue;
        }
        if (rc < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            const ssize_t n = ::recv(fd, dst + received, len - received, 0);
            if (n <= 0) return false;
            received += static_cast<size_t>(n);
            continue;
        }

        const ssize_t n = ::recv(fd, dst + received, len - received, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        received += static_cast<size_t>(n);
    }
    return received == len;
}

bool ControlServer::write_all(int fd, const uint8_t* src, size_t len) {
    size_t sent = 0;
    while (sent < len && running_.load()) {
        const ssize_t n = ::send(fd, src + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return sent == len;
}

}  // namespace mss::net
