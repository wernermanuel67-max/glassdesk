#include "mss/network/udp_video_streamer.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <vector>

#include "mss/core/logger.hpp"
#include "mss/network/protocol.hpp"

namespace mss::net {

UdpVideoStreamer::~UdpVideoStreamer() {
    close();
}

bool UdpVideoStreamer::open(const std::string& target_ip, uint16_t target_port) {
    close();

    sock_fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (sock_fd_ < 0) {
        Logger::log(LogLevel::Error, "UdpVideo", "socket() fehlgeschlagen: " + std::string(std::strerror(errno)));
        return false;
    }

    int sndbuf = 1024 * 1024;  // 1 MB send buffer for smooth 60 FPS bursts
    ::setsockopt(sock_fd_, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));

    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(target_port);
    if (::inet_pton(AF_INET, target_ip.c_str(), &dest.sin_addr) != 1) {
        Logger::log(LogLevel::Error, "UdpVideo", "Ungültige Ziel-IP: " + target_ip);
        close();
        return false;
    }

    if (::connect(sock_fd_, reinterpret_cast<sockaddr*>(&dest), sizeof(dest)) < 0) {
        Logger::log(LogLevel::Error, "UdpVideo", "connect() fehlgeschlagen: " + std::string(std::strerror(errno)));
        close();
        return false;
    }

    target_ip_ = target_ip;
    target_port_ = target_port;
    next_frame_id_ = 1;
    Logger::log(LogLevel::Info, "UdpVideo", "UDP-Stream bereit für " + target_ip + ":" + std::to_string(target_port));
    return true;
}

void UdpVideoStreamer::close() {
    if (sock_fd_ >= 0) {
        ::close(sock_fd_);
        sock_fd_ = -1;
    }
}

bool UdpVideoStreamer::send_frame(const encoder::EncodedPacket& packet) {
    if (sock_fd_ < 0 || packet.annexb_data.empty()) {
        return false;
    }

    const size_t total_size = packet.annexb_data.size();
    const size_t packet_count = (total_size + kMaxChunkPayload - 1) / kMaxChunkPayload;
    if (packet_count == 0 || packet_count > 65535) {
        return false;
    }

    const uint32_t frame_id = next_frame_id_++;
    const uint16_t flags = packet.is_keyframe ? proto::kVideoFlagKeyframe : 0;

    std::vector<uint8_t> dgram(proto::kVideoHeaderSize + kMaxChunkPayload);

    for (size_t idx = 0; idx < packet_count; ++idx) {
        const size_t offset = idx * kMaxChunkPayload;
        const size_t chunk_len = std::min(kMaxChunkPayload, total_size - offset);

        const proto::VideoPacketHeader hdr{
            .frame_id = frame_id,
            .packet_index = static_cast<uint16_t>(idx),
            .packet_count = static_cast<uint16_t>(packet_count),
            .pts_us = packet.pts_us,
            .flags = flags,
            .payload_size = static_cast<uint16_t>(chunk_len),
        };
        const auto encoded_hdr = proto::encode_video_header(hdr);
        std::memcpy(dgram.data(), encoded_hdr.data(), proto::kVideoHeaderSize);
        std::memcpy(dgram.data() + proto::kVideoHeaderSize, packet.annexb_data.data() + offset, chunk_len);

        const size_t dgram_len = proto::kVideoHeaderSize + chunk_len;
        const ssize_t sent = ::send(sock_fd_, dgram.data(), dgram_len, MSG_NOSIGNAL);
        if (sent < 0) {
            return false;
        }
        packets_sent_.fetch_add(1, std::memory_order_relaxed);
        bytes_sent_.fetch_add(static_cast<uint64_t>(sent), std::memory_order_relaxed);
    }

    frames_sent_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

}  // namespace mss::net
