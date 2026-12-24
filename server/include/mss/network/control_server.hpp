#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "mss/config/config.hpp"
#include "mss/network/protocol.hpp"
#include "mss/network/tls_context.hpp"

struct ssl_st;

namespace mss::net {

struct ClientSessionInfo {
    std::string peer_ip;
    std::string device_name;
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t fps = 0;
    uint16_t client_udp_port = 0;
};

struct ControlCallbacks {
    std::function<void(const ClientSessionInfo&)> on_client_connected;
    std::function<void(const proto::ConfigUpdateMessage&)> on_config_updated;
    std::function<void()> on_keyframe_requested;
    std::function<void(const proto::InputEventMessage&)> on_input_event;
    std::function<void(uint8_t reason)> on_client_disconnected;
};

class ControlServer {
public:
    explicit ControlServer(ServerConfig config, ControlCallbacks callbacks = {});
    ~ControlServer();

    ControlServer(const ControlServer&) = delete;
    ControlServer& operator=(const ControlServer&) = delete;

    bool start();
    void stop();

    bool is_running() const { return running_.load(); }
    uint16_t bound_port() const { return bound_port_.load(); }
    std::string tls_fingerprint() const;

private:
    void run_loop();
    void handle_client(int client_fd, const std::string& peer_ip);
    bool read_exact(int fd, ssl_st* ssl, uint8_t* dst, size_t len, uint32_t timeout_sec);
    bool write_all(int fd, ssl_st* ssl, const uint8_t* src, size_t len);

    ServerConfig config_;
    ControlCallbacks callbacks_;
    std::unique_ptr<TlsContext> tls_ctx_;
    int listen_fd_ = -1;
    std::atomic<bool> running_{false};
    std::atomic<uint16_t> bound_port_{0};
    std::thread worker_;
};

}  // namespace mss::net
