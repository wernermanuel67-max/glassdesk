#include <gtest/gtest.h>

#include "mss/network/protocol.hpp"

using namespace mss::proto;

TEST(ProtocolTest, HeaderRoundTripAndValidation) {
    const auto hdr_bytes = encode_header(MessageType::Ping, 8, 0x0001);
    const auto decoded = decode_header(hdr_bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->version, kProtocolVersion);
    EXPECT_EQ(decoded->type, MessageType::Ping);
    EXPECT_EQ(decoded->flags, 0x0001);
    EXPECT_EQ(decoded->payload_length, 8u);

    // Invalid magic must fail
    auto bad_magic = hdr_bytes;
    bad_magic[0] = 'X';
    EXPECT_FALSE(decode_header(bad_magic).has_value());

    // Oversized payload must fail
    const auto huge = encode_header(MessageType::Hello, kMaxPayloadSize + 1);
    EXPECT_FALSE(decode_header(huge).has_value());
}

TEST(ProtocolTest, HelloAndHelloAckRoundTrip) {
    const HelloMessage hello{
        .width = 2160,
        .height = 1620,
        .fps = 60,
        .client_udp_port = 50000,
        .device_name = "Manus iPad 8",
    };
    const auto decoded_hello = decode_hello(encode_hello(hello));
    ASSERT_TRUE(decoded_hello.has_value());
    EXPECT_EQ(decoded_hello->width, 2160);
    EXPECT_EQ(decoded_hello->height, 1620);
    EXPECT_EQ(decoded_hello->fps, 60);
    EXPECT_EQ(decoded_hello->client_udp_port, 50000);
    EXPECT_EQ(decoded_hello->device_name, "Manus iPad 8");

    const HelloAckMessage ack{
        .status = 0,
        .width = 1620,
        .height = 1215,
        .fps = 60,
        .server_video_port = 48201,
        .server_name = "Manu-CachyOS",
    };
    const auto decoded_ack = decode_hello_ack(encode_hello_ack(ack));
    ASSERT_TRUE(decoded_ack.has_value());
    EXPECT_EQ(decoded_ack->status, 0);
    EXPECT_EQ(decoded_ack->server_video_port, 48201);
    EXPECT_EQ(decoded_ack->server_name, "Manu-CachyOS");
}

TEST(ProtocolTest, PingPongAndConfigUpdateRoundTrip) {
    const auto ping = decode_ping(encode_ping({.client_timestamp_us = 123456789ULL}));
    ASSERT_TRUE(ping.has_value());
    EXPECT_EQ(ping->client_timestamp_us, 123456789ULL);

    const auto pong = decode_pong(encode_pong({.client_timestamp_us = 111ULL, .server_timestamp_us = 222ULL}));
    ASSERT_TRUE(pong.has_value());
    EXPECT_EQ(pong->client_timestamp_us, 111ULL);
    EXPECT_EQ(pong->server_timestamp_us, 222ULL);

    const auto upd = decode_config_update(encode_config_update({1280, 960, 60, 12000}));
    ASSERT_TRUE(upd.has_value());
    EXPECT_EQ(upd->width, 1280);
    EXPECT_EQ(upd->height, 960);
    EXPECT_EQ(upd->fps, 60);
    EXPECT_EQ(upd->bitrate_kbps, 12000u);
}
