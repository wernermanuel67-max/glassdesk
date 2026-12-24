#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

#include "mss/config/config.hpp"
#include "mss/network/protocol.hpp"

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
    std::function<void(uint8_t reason)> on_client_disconnected;
};

class ControlServer {
public:
    explicit ControlServer(ServerConfig config, ControlCallbacks callbacks = {});
    ~ControlServer();

    ControlServer(const ControlServer&) = delete;
    ControlServer& operator=(const ControlServer&) = delete;

    // Starts listening and spawns the background accept/session loop.
    // Pass port=0 in config to bind an OS-assigned ephemeral port (useful for tests).
    bool start();
    void stop();

    bool is_running() const { return running_.load(); }
    uint16_t bound_port() const { return bound_port_.load(); }

private:
    void run_loop();
    void handle_client(int client_fd, const std::string& peer_ip);
    bool read_exact(int fd, uint8_t* dst, size_t len);
    bool write_all(int fd, const uint8_t* src, size_t len);

    ServerConfig config_;
    ControlCallbacks callbacks_;
    int listen_fd_ = -1;
    std::atomic<bool> running_{false};
    std::atomic<uint16_t> bound_port_{0};
    std::thread worker_;
};

}  // namespace mss::net
