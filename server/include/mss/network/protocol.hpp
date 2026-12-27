#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace mss::proto {

inline constexpr std::array<uint8_t, 4> kMagic = {'M', 'S', 'S', '1'};
inline constexpr uint8_t kProtocolVersion = 1;
inline constexpr size_t kHeaderSize = 12;
inline constexpr uint32_t kMaxPayloadSize = 65536;

enum class MessageType : uint8_t {
    Hello = 0x01,
    HelloAck = 0x02,
    Ping = 0x03,
    Pong = 0x04,
    ConfigUpdate = 0x05,
    KeyframeReq = 0x06,
    InputEvent = 0x07,
    Disconnect = 0x0F,
};

struct FrameHeader {
    uint8_t version = kProtocolVersion;
    MessageType type = MessageType::Hello;
    uint16_t flags = 0;
    uint32_t payload_length = 0;
};

struct HelloMessage {
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t fps = 0;
    uint16_t client_udp_port = 0;
    std::string device_name;
};

struct HelloAckMessage {
    uint8_t status = 0;  // 0 = OK
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t fps = 0;
    uint16_t server_video_port = 0;
    std::string server_name;
};

struct PingMessage {
    uint64_t client_timestamp_us = 0;
};

struct PongMessage {
    uint64_t client_timestamp_us = 0;
    uint64_t server_timestamp_us = 0;
};

struct ConfigUpdateMessage {
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t fps = 0;
    uint32_t bitrate_kbps = 0;
};

struct DisconnectMessage {
    uint8_t reason_code = 0;
};

enum class InputEventType : uint8_t {
    PointerMove = 0,
    PointerDown = 1,
    PointerUp = 2,
    Scroll = 3,
    KeyDown = 4,
    KeyUp = 5,
};

struct InputEventMessage {
    InputEventType type = InputEventType::PointerMove;
    uint8_t button = 1;       // 1=Left, 2=Right, 3=Middle
    uint16_t x_norm = 0;      // 0..65535 normalized screen coordinate
    uint16_t y_norm = 0;      // 0..65535 normalized screen coordinate
    int16_t scroll_dx = 0;
    int16_t scroll_dy = 0;
    uint32_t keysym = 0;      // X11 keysym for KeyDown / KeyUp
};

// UDP Video Packet Header (24 bytes, Big-Endian)
inline constexpr std::array<uint8_t, 4> kVideoMagic = {'M', 'S', 'S', 'V'};
inline constexpr size_t kVideoHeaderSize = 24;
inline constexpr uint16_t kVideoFlagKeyframe = 0x0001;

struct VideoPacketHeader {
    uint32_t frame_id = 0;
    uint16_t packet_index = 0;
    uint16_t packet_count = 0;
    uint64_t pts_us = 0;
    uint16_t flags = 0;
    uint16_t payload_size = 0;
};

// Frame header encoding/decoding
std::array<uint8_t, kHeaderSize> encode_header(MessageType type, uint32_t payload_length, uint16_t flags = 0);
std::optional<FrameHeader> decode_header(std::span<const uint8_t> bytes);

// Complete frame builder (header + payload)
std::vector<uint8_t> make_frame(MessageType type, std::span<const uint8_t> payload, uint16_t flags = 0);

// Structured payload encoders/decoders
std::vector<uint8_t> encode_hello(const HelloMessage& msg);
std::optional<HelloMessage> decode_hello(std::span<const uint8_t> payload);

std::vector<uint8_t> encode_hello_ack(const HelloAckMessage& msg);
std::optional<HelloAckMessage> decode_hello_ack(std::span<const uint8_t> payload);

std::vector<uint8_t> encode_ping(const PingMessage& msg);
std::optional<PingMessage> decode_ping(std::span<const uint8_t> payload);

std::vector<uint8_t> encode_pong(const PongMessage& msg);
std::optional<PongMessage> decode_pong(std::span<const uint8_t> payload);

std::vector<uint8_t> encode_config_update(const ConfigUpdateMessage& msg);
std::optional<ConfigUpdateMessage> decode_config_update(std::span<const uint8_t> payload);

std::vector<uint8_t> encode_disconnect(const DisconnectMessage& msg);
std::optional<DisconnectMessage> decode_disconnect(std::span<const uint8_t> payload);

std::vector<uint8_t> encode_input_event(const InputEventMessage& msg);
std::optional<InputEventMessage> decode_input_event(std::span<const uint8_t> payload);

std::array<uint8_t, kVideoHeaderSize> encode_video_header(const VideoPacketHeader& hdr);
std::optional<VideoPacketHeader> decode_video_header(std::span<const uint8_t> bytes);

uint64_t steady_now_us();

}  // namespace mss::proto
