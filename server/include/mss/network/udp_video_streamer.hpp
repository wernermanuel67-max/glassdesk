#pragma once

#include <atomic>
#include <cstdint>
#include <string>

#include "mss/encoder/video_encoder.hpp"

namespace mss::net {

class UdpVideoStreamer {
public:
    static constexpr size_t kMaxChunkPayload = 1200;  // Safe below 1500B Wi-Fi/Ethernet MTU

    UdpVideoStreamer() = default;
    ~UdpVideoStreamer();

    UdpVideoStreamer(const UdpVideoStreamer&) = delete;
    UdpVideoStreamer& operator=(const UdpVideoStreamer&) = delete;

    bool open(const std::string& target_ip, uint16_t target_port);
    void close();

    // Fragments and sends a single encoded H.264 Annex-B frame over UDP.
    bool send_frame(const encoder::EncodedPacket& packet);

    uint64_t frames_sent() const { return frames_sent_.load(); }
    uint64_t packets_sent() const { return packets_sent_.load(); }
    uint64_t bytes_sent() const { return bytes_sent_.load(); }

private:
    int sock_fd_ = -1;
    std::string target_ip_;
    uint16_t target_port_ = 0;
    uint32_t next_frame_id_ = 1;
    std::atomic<uint64_t> frames_sent_{0};
    std::atomic<uint64_t> packets_sent_{0};
    std::atomic<uint64_t> bytes_sent_{0};
};

}  // namespace mss::net
