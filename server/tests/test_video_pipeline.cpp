#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <vector>

#include "mss/capture/frame_capture.hpp"
#include "mss/encoder/video_encoder.hpp"
#include "mss/network/mdns_advertiser.hpp"
#include "mss/network/protocol.hpp"
#include "mss/network/udp_video_streamer.hpp"

TEST(VideoPipelineTest, X264EncodesKeyframeAndStreamsOverLoopbackUdp) {
    // 1. Bind a local UDP receiver socket on an ephemeral port
    int recv_fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(recv_fd, 0);

    timeval tv{};
    tv.tv_sec = 2;
    ::setsockopt(recv_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    sockaddr_in bind_addr{};
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = 0;
    ::inet_pton(AF_INET, "127.0.0.1", &bind_addr.sin_addr);
    ASSERT_EQ(::bind(recv_fd, reinterpret_cast<sockaddr*>(&bind_addr), sizeof(bind_addr)), 0);

    sockaddr_in bound{};
    socklen_t bound_len = sizeof(bound);
    ASSERT_EQ(::getsockname(recv_fd, reinterpret_cast<sockaddr*>(&bound), &bound_len), 0);
    const uint16_t recv_port = ntohs(bound.sin_port);

    // 2. Initialize libx264 encoder & UDP streamer
    mss::encoder::X264Encoder encoder;
    ASSERT_TRUE(encoder.init({.width = 640, .height = 480, .fps = 60, .bitrate_kbps = 4000, .threads = 2}));

    mss::net::UdpVideoStreamer streamer;
    ASSERT_TRUE(streamer.open("127.0.0.1", recv_port));

    // 3. Encode a synthetic BGRA frame (forces IDR keyframe on first frame)
    mss::capture::RawFrame raw;
    raw.width = 640;
    raw.height = 480;
    raw.stride = 640 * 4;
    raw.format = mss::capture::PixelFormat::BGRA;
    raw.pts_us = mss::proto::steady_now_us();
    raw.data.resize(static_cast<size_t>(raw.stride) * raw.height, 0x7F);

    mss::encoder::EncodedPacket encoded;
    ASSERT_TRUE(encoder.encode(raw, encoded));
    EXPECT_TRUE(encoded.is_keyframe);
    ASSERT_GT(encoded.annexb_data.size(), 16u);
    // Verify H.264 Annex-B start code (0x00 0x00 0x00 0x01 or 0x00 0x00 0x01)
    const bool has_start_code =
        (encoded.annexb_data[0] == 0 && encoded.annexb_data[1] == 0 &&
         (encoded.annexb_data[2] == 1 || (encoded.annexb_data[2] == 0 && encoded.annexb_data[3] == 1)));
    EXPECT_TRUE(has_start_code);

    // 4. Stream over UDP and verify all fragments arrive intact
    ASSERT_TRUE(streamer.send_frame(encoded));
    EXPECT_EQ(streamer.frames_sent(), 1u);

    std::vector<uint8_t> dgram(2048);
    size_t reassembled_bytes = 0;
    uint16_t expected_packets = 1;
    for (uint16_t i = 0; i < expected_packets; ++i) {
        const ssize_t n = ::recv(recv_fd, dgram.data(), dgram.size(), 0);
        ASSERT_GT(n, static_cast<ssize_t>(mss::proto::kVideoHeaderSize));
        const auto hdr = mss::proto::decode_video_header(std::span<const uint8_t>(dgram.data(), static_cast<size_t>(n)));
        ASSERT_TRUE(hdr.has_value());
        EXPECT_EQ(hdr->frame_id, 1u);
        EXPECT_EQ(hdr->flags & mss::proto::kVideoFlagKeyframe, mss::proto::kVideoFlagKeyframe);
        expected_packets = hdr->packet_count;
        reassembled_bytes += hdr->payload_size;
    }

    EXPECT_EQ(reassembled_bytes, encoded.annexb_data.size());
    ::close(recv_fd);
}

TEST(MdnsTest, StartAndStopCleanly) {
    mss::net::MdnsAdvertiser mdns;
    // On systems with avahi-daemon active this returns true; either way it must not crash.
    (void)mdns.start({
        .service_name = "MSS-GTest",
        .control_port = 48299,
        .video_port = 48300,
        .width = 1620,
        .height = 1215,
        .fps = 60,
        .tls_enabled = true,
        .fingerprint = "AA:BB:CC:DD",
    });
    mdns.stop();
    EXPECT_FALSE(mdns.is_running());
}
