#include "mss/network/control_server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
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

std::string ControlServer::tls_fingerprint() const {
    return tls_ctx_ ? tls_ctx_->short_fingerprint() : std::string{};
}

bool ControlServer::start() {
    if (running_.load()) {
        return true;
    }

    if (config_.use_tls) {
        tls_ctx_ = std::make_unique<TlsContext>();
        const std::filesystem::path cert_dir =
            config_.cert_dir.empty() ? TlsContext::default_cert_dir() : std::filesystem::path(config_.cert_dir);
        if (!tls_ctx_->init_server(cert_dir, config_.server_name)) {
            tls_ctx_.reset();
            return false;
        }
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
    oss << (config_.use_tls ? "TLS " : "TCP ")
        << "Control-Server aktiv auf " << config_.bind_address << ':' << bound_port_.load();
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
        if (rc <= 0 || (pfd.revents & POLLIN) == 0) {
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
    SSL* ssl = nullptr;
    if (config_.use_tls && tls_ctx_) {
        ssl = SSL_new(tls_ctx_->raw_ctx());
        if (!ssl) {
            return;
        }
        SSL_set_fd(ssl, client_fd);
        if (SSL_accept(ssl) != 1) {
            Logger::log(LogLevel::Warn, "ControlServer", "TLS-Handshake fehlgeschlagen mit " + peer_ip);
            SSL_free(ssl);
            return;
        }
    }

    auto cleanup_ssl = [&]() {
        if (ssl) {
            SSL_shutdown(ssl);
            SSL_free(ssl);
            ssl = nullptr;
        }
    };

    bool handshake_done = false;
    uint8_t disconnect_reason = 0;

    while (running_.load()) {
        std::array<uint8_t, proto::kHeaderSize> raw_hdr{};
        if (!read_exact(client_fd, ssl, raw_hdr.data(), raw_hdr.size(), config_.idle_timeout_sec)) {
            break;
        }

        const auto hdr = proto::decode_header(raw_hdr);
        if (!hdr) {
            Logger::log(LogLevel::Warn, "ControlServer", "Ungültiger Frame-Header von " + peer_ip);
            break;
        }

        std::vector<uint8_t> payload(hdr->payload_length);
        if (hdr->payload_length > 0 &&
            !read_exact(client_fd, ssl, payload.data(), payload.size(), config_.idle_timeout_sec)) {
            break;
        }

        switch (hdr->type) {
            case proto::MessageType::Hello: {
                const auto hello = proto::decode_hello(payload);
                if (!hello) {
                    Logger::log(LogLevel::Warn, "ControlServer", "Ungültiges HELLO-Payload");
                    cleanup_ssl();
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
                if (!write_all(client_fd, ssl, frame.data(), frame.size())) {
                    cleanup_ssl();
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
                    cleanup_ssl();
                    return;
                }
                proto::PongMessage pong{
                    .client_timestamp_us = ping->client_timestamp_us,
                    .server_timestamp_us = proto::steady_now_us(),
                };
                const auto pong_payload = proto::encode_pong(pong);
                const auto frame = proto::make_frame(proto::MessageType::Pong, pong_payload);
                if (!write_all(client_fd, ssl, frame.data(), frame.size())) {
                    cleanup_ssl();
                    return;
                }
                break;
            }

            case proto::MessageType::ConfigUpdate: {
                const auto upd = proto::decode_config_update(payload);
                if (!upd) {
                    cleanup_ssl();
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

            case proto::MessageType::InputEvent: {
                if (const auto evt = proto::decode_input_event(payload)) {
                    if (callbacks_.on_input_event) {
                        callbacks_.on_input_event(*evt);
                    }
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
                cleanup_ssl();
                return;
            }

            default:
                Logger::log(LogLevel::Debug, "ControlServer", "Ignoriere Nachrichtentyp");
                break;
        }
    }

    if (handshake_done && callbacks_.on_client_disconnected) {
        callbacks_.on_client_disconnected(disconnect_reason);
    }
    cleanup_ssl();
}

bool ControlServer::read_exact(int fd, ssl_st* ssl, uint8_t* dst, size_t len, uint32_t timeout_sec) {
    size_t received = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_sec);

    while (received < len && running_.load()) {
        if (ssl && SSL_pending(ssl) > 0) {
            const int n = SSL_read(ssl, dst + received, static_cast<int>(len - received));
            if (n <= 0) return false;
            received += static_cast<size_t>(n);
            continue;
        }

        if (std::chrono::steady_clock::now() >= deadline) {
            Logger::log(LogLevel::Warn, "ControlServer", "Client-Heartbeat Timeout – trenne inaktive Verbindung.");
            return false;
        }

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

        if (ssl) {
            const int n = SSL_read(ssl, dst + received, static_cast<int>(len - received));
            if (n <= 0) {
                const int err = SSL_get_error(ssl, n);
                if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) continue;
                return false;
            }
            received += static_cast<size_t>(n);
        } else {
            const ssize_t n = ::recv(fd, dst + received, len - received, 0);
            if (n <= 0) {
                if (n < 0 && errno == EINTR) continue;
                return false;
            }
            received += static_cast<size_t>(n);
        }
    }
    return received == len;
}

bool ControlServer::write_all(int fd, ssl_st* ssl, const uint8_t* src, size_t len) {
    size_t sent = 0;
    while (sent < len && running_.load()) {
        if (ssl) {
            const int n = SSL_write(ssl, src + sent, static_cast<int>(len - sent));
            if (n <= 0) {
                const int err = SSL_get_error(ssl, n);
                if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) continue;
                return false;
            }
            sent += static_cast<size_t>(n);
        } else {
            const ssize_t n = ::send(fd, src + sent, len - sent, MSG_NOSIGNAL);
            if (n <= 0) {
                if (n < 0 && errno == EINTR) continue;
                return false;
            }
            sent += static_cast<size_t>(n);
        }
    }
    return sent == len;
}

}  // namespace mss::net
