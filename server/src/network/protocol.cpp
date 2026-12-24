#include "mss/network/protocol.hpp"

#include <chrono>
#include <cstring>

namespace mss::proto {

namespace {

void write_u16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void write_u32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void write_u64(std::vector<uint8_t>& buf, uint64_t v) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        buf.push_back(static_cast<uint8_t>((v >> shift) & 0xFF));
    }
}

uint16_t read_u16(std::span<const uint8_t> b, size_t off) {
    return static_cast<uint16_t>((static_cast<uint16_t>(b[off]) << 8) | b[off + 1]);
}

uint32_t read_u32(std::span<const uint8_t> b, size_t off) {
    return (static_cast<uint32_t>(b[off]) << 24) |
           (static_cast<uint32_t>(b[off + 1]) << 16) |
           (static_cast<uint32_t>(b[off + 2]) << 8) |
           static_cast<uint32_t>(b[off + 3]);
}

uint64_t read_u64(std::span<const uint8_t> b, size_t off) {
    uint64_t v = 0;
    for (size_t i = 0; i < 8; ++i) {
        v = (v << 8) | b[off + i];
    }
    return v;
}

bool is_valid_message_type(uint8_t raw) {
    switch (static_cast<MessageType>(raw)) {
        case MessageType::Hello:
        case MessageType::HelloAck:
        case MessageType::Ping:
        case MessageType::Pong:
        case MessageType::ConfigUpdate:
        case MessageType::KeyframeReq:
        case MessageType::InputEvent:
        case MessageType::Disconnect:
            return true;
    }
    return false;
}

}  // namespace

std::array<uint8_t, kHeaderSize> encode_header(MessageType type, uint32_t payload_length, uint16_t flags) {
    std::array<uint8_t, kHeaderSize> hdr{};
    std::memcpy(hdr.data(), kMagic.data(), kMagic.size());
    hdr[4] = kProtocolVersion;
    hdr[5] = static_cast<uint8_t>(type);
    hdr[6] = static_cast<uint8_t>((flags >> 8) & 0xFF);
    hdr[7] = static_cast<uint8_t>(flags & 0xFF);
    hdr[8] = static_cast<uint8_t>((payload_length >> 24) & 0xFF);
    hdr[9] = static_cast<uint8_t>((payload_length >> 16) & 0xFF);
    hdr[10] = static_cast<uint8_t>((payload_length >> 8) & 0xFF);
    hdr[11] = static_cast<uint8_t>(payload_length & 0xFF);
    return hdr;
}

std::optional<FrameHeader> decode_header(std::span<const uint8_t> bytes) {
    if (bytes.size() < kHeaderSize) {
        return std::nullopt;
    }
    if (std::memcmp(bytes.data(), kMagic.data(), kMagic.size()) != 0) {
        return std::nullopt;
    }
    const uint8_t version = bytes[4];
    if (version != kProtocolVersion) {
        return std::nullopt;
    }
    if (!is_valid_message_type(bytes[5])) {
        return std::nullopt;
    }
    const uint16_t flags = read_u16(bytes, 6);
    const uint32_t payload_len = read_u32(bytes, 8);
    if (payload_len > kMaxPayloadSize) {
        return std::nullopt;
    }
    return FrameHeader{
        .version = version,
        .type = static_cast<MessageType>(bytes[5]),
        .flags = flags,
        .payload_length = payload_len,
    };
}

std::vector<uint8_t> make_frame(MessageType type, std::span<const uint8_t> payload, uint16_t flags) {
    const auto hdr = encode_header(type, static_cast<uint32_t>(payload.size()), flags);
    std::vector<uint8_t> frame;
    frame.reserve(kHeaderSize + payload.size());
    frame.insert(frame.end(), hdr.begin(), hdr.end());
    frame.insert(frame.end(), payload.begin(), payload.end());
    return frame;
}

std::vector<uint8_t> encode_hello(const HelloMessage& msg) {
    std::vector<uint8_t> buf;
    buf.reserve(8 + msg.device_name.size());
    write_u16(buf, msg.width);
    write_u16(buf, msg.height);
    write_u16(buf, msg.fps);
    write_u16(buf, msg.client_udp_port);
    buf.insert(buf.end(), msg.device_name.begin(), msg.device_name.end());
    return buf;
}

std::optional<HelloMessage> decode_hello(std::span<const uint8_t> payload) {
    if (payload.size() < 8) {
        return std::nullopt;
    }
    HelloMessage msg;
    msg.width = read_u16(payload, 0);
    msg.height = read_u16(payload, 2);
    msg.fps = read_u16(payload, 4);
    msg.client_udp_port = read_u16(payload, 6);
    msg.device_name.assign(reinterpret_cast<const char*>(payload.data() + 8), payload.size() - 8);
    return msg;
}

std::vector<uint8_t> encode_hello_ack(const HelloAckMessage& msg) {
    std::vector<uint8_t> buf;
    buf.reserve(9 + msg.server_name.size());
    buf.push_back(msg.status);
    write_u16(buf, msg.width);
    write_u16(buf, msg.height);
    write_u16(buf, msg.fps);
    write_u16(buf, msg.server_video_port);
    buf.insert(buf.end(), msg.server_name.begin(), msg.server_name.end());
    return buf;
}

std::optional<HelloAckMessage> decode_hello_ack(std::span<const uint8_t> payload) {
    if (payload.size() < 9) {
        return std::nullopt;
    }
    HelloAckMessage msg;
    msg.status = payload[0];
    msg.width = read_u16(payload, 1);
    msg.height = read_u16(payload, 3);
    msg.fps = read_u16(payload, 5);
    msg.server_video_port = read_u16(payload, 7);
    msg.server_name.assign(reinterpret_cast<const char*>(payload.data() + 9), payload.size() - 9);
    return msg;
}

std::vector<uint8_t> encode_ping(const PingMessage& msg) {
    std::vector<uint8_t> buf;
    buf.reserve(8);
    write_u64(buf, msg.client_timestamp_us);
    return buf;
}

std::optional<PingMessage> decode_ping(std::span<const uint8_t> payload) {
    if (payload.size() != 8) {
        return std::nullopt;
    }
    return PingMessage{.client_timestamp_us = read_u64(payload, 0)};
}

std::vector<uint8_t> encode_pong(const PongMessage& msg) {
    std::vector<uint8_t> buf;
    buf.reserve(16);
    write_u64(buf, msg.client_timestamp_us);
    write_u64(buf, msg.server_timestamp_us);
    return buf;
}

std::optional<PongMessage> decode_pong(std::span<const uint8_t> payload) {
    if (payload.size() != 16) {
        return std::nullopt;
    }
    return PongMessage{
        .client_timestamp_us = read_u64(payload, 0),
        .server_timestamp_us = read_u64(payload, 8),
    };
}

std::vector<uint8_t> encode_config_update(const ConfigUpdateMessage& msg) {
    std::vector<uint8_t> buf;
    buf.reserve(10);
    write_u16(buf, msg.width);
    write_u16(buf, msg.height);
    write_u16(buf, msg.fps);
    write_u32(buf, msg.bitrate_kbps);
    return buf;
}

std::optional<ConfigUpdateMessage> decode_config_update(std::span<const uint8_t> payload) {
    if (payload.size() != 10) {
        return std::nullopt;
    }
    return ConfigUpdateMessage{
        .width = read_u16(payload, 0),
        .height = read_u16(payload, 2),
        .fps = read_u16(payload, 4),
        .bitrate_kbps = read_u32(payload, 6),
    };
}

std::vector<uint8_t> encode_disconnect(const DisconnectMessage& msg) {
    return {msg.reason_code};
}

std::optional<DisconnectMessage> decode_disconnect(std::span<const uint8_t> payload) {
    if (payload.size() != 1) {
        return std::nullopt;
    }
    return DisconnectMessage{.reason_code = payload[0]};
}

std::vector<uint8_t> encode_input_event(const InputEventMessage& msg) {
    std::vector<uint8_t> buf;
    buf.reserve(10);
    buf.push_back(static_cast<uint8_t>(msg.type));
    buf.push_back(msg.button);
    write_u16(buf, msg.x_norm);
    write_u16(buf, msg.y_norm);
    write_u16(buf, static_cast<uint16_t>(msg.scroll_dx));
    write_u16(buf, static_cast<uint16_t>(msg.scroll_dy));
    return buf;
}

std::optional<InputEventMessage> decode_input_event(std::span<const uint8_t> payload) {
    if (payload.size() != 10) {
        return std::nullopt;
    }
    if (payload[0] > static_cast<uint8_t>(InputEventType::Scroll)) {
        return std::nullopt;
    }
    return InputEventMessage{
        .type = static_cast<InputEventType>(payload[0]),
        .button = payload[1],
        .x_norm = read_u16(payload, 2),
        .y_norm = read_u16(payload, 4),
        .scroll_dx = static_cast<int16_t>(read_u16(payload, 6)),
        .scroll_dy = static_cast<int16_t>(read_u16(payload, 8)),
    };
}

std::array<uint8_t, kVideoHeaderSize> encode_video_header(const VideoPacketHeader& hdr) {
    std::array<uint8_t, kVideoHeaderSize> out{};
    std::memcpy(out.data(), kVideoMagic.data(), kVideoMagic.size());
    out[4] = static_cast<uint8_t>((hdr.frame_id >> 24) & 0xFF);
    out[5] = static_cast<uint8_t>((hdr.frame_id >> 16) & 0xFF);
    out[6] = static_cast<uint8_t>((hdr.frame_id >> 8) & 0xFF);
    out[7] = static_cast<uint8_t>(hdr.frame_id & 0xFF);
    out[8] = static_cast<uint8_t>((hdr.packet_index >> 8) & 0xFF);
    out[9] = static_cast<uint8_t>(hdr.packet_index & 0xFF);
    out[10] = static_cast<uint8_t>((hdr.packet_count >> 8) & 0xFF);
    out[11] = static_cast<uint8_t>(hdr.packet_count & 0xFF);
    for (int i = 0; i < 8; ++i) {
        out[12 + i] = static_cast<uint8_t>((hdr.pts_us >> (56 - i * 8)) & 0xFF);
    }
    out[20] = static_cast<uint8_t>((hdr.flags >> 8) & 0xFF);
    out[21] = static_cast<uint8_t>(hdr.flags & 0xFF);
    out[22] = static_cast<uint8_t>((hdr.payload_size >> 8) & 0xFF);
    out[23] = static_cast<uint8_t>(hdr.payload_size & 0xFF);
    return out;
}

std::optional<VideoPacketHeader> decode_video_header(std::span<const uint8_t> bytes) {
    if (bytes.size() < kVideoHeaderSize) {
        return std::nullopt;
    }
    if (std::memcmp(bytes.data(), kVideoMagic.data(), kVideoMagic.size()) != 0) {
        return std::nullopt;
    }
    return VideoPacketHeader{
        .frame_id = read_u32(bytes, 4),
        .packet_index = read_u16(bytes, 8),
        .packet_count = read_u16(bytes, 10),
        .pts_us = read_u64(bytes, 12),
        .flags = read_u16(bytes, 20),
        .payload_size = read_u16(bytes, 22),
    };
}

uint64_t steady_now_us() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

}  // namespace mss::proto
