#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <future>
#include <vector>

#include "mss/network/control_server.hpp"
#include "mss/network/protocol.hpp"

namespace {

int connect_loopback(uint16_t port) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool send_all(int fd, const std::vector<uint8_t>& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        const ssize_t n = ::send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool recv_all(int fd, uint8_t* dst, size_t len) {
    size_t got = 0;
    while (got < len) {
        const ssize_t n = ::recv(fd, dst + got, len - got, 0);
        if (n <= 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

}  // namespace

TEST(ControlServerTest, HandshakePingAndDisconnectOverLoopback) {
    mss::ServerConfig cfg;
    cfg.bind_address = "127.0.0.1";
    cfg.control_port = 0;  // Ephemeral port
    cfg.video_port = 48201;
    cfg.server_name = "Test-CachyOS";

    std::promise<mss::net::ClientSessionInfo> connected_promise;
    auto connected_future = connected_promise.get_future();

    std::promise<uint8_t> disconnected_promise;
    auto disconnected_future = disconnected_promise.get_future();

    mss::net::ControlCallbacks cbs;
    cbs.on_client_connected = [&](const mss::net::ClientSessionInfo& info) {
        connected_promise.set_value(info);
    };
    cbs.on_client_disconnected = [&](uint8_t reason) {
        disconnected_promise.set_value(reason);
    };

    mss::net::ControlServer server(cfg, std::move(cbs));
    ASSERT_TRUE(server.start());
    ASSERT_GT(server.bound_port(), 0);

    const int client_fd = connect_loopback(server.bound_port());
    ASSERT_GE(client_fd, 0);

    // 1. Send HELLO
    const auto hello_payload = mss::proto::encode_hello({
        .width = 1620,
        .height = 1215,
        .fps = 60,
        .client_udp_port = 51000,
        .device_name = "iPad-8-Test",
    });
    ASSERT_TRUE(send_all(client_fd, mss::proto::make_frame(mss::proto::MessageType::Hello, hello_payload)));

    // Receive HELLO_ACK
    std::array<uint8_t, mss::proto::kHeaderSize> hdr_buf{};
    ASSERT_TRUE(recv_all(client_fd, hdr_buf.data(), hdr_buf.size()));
    const auto ack_hdr = mss::proto::decode_header(hdr_buf);
    ASSERT_TRUE(ack_hdr.has_value());
    EXPECT_EQ(ack_hdr->type, mss::proto::MessageType::HelloAck);

    std::vector<uint8_t> ack_payload(ack_hdr->payload_length);
    ASSERT_TRUE(recv_all(client_fd, ack_payload.data(), ack_payload.size()));
    const auto ack = mss::proto::decode_hello_ack(ack_payload);
    ASSERT_TRUE(ack.has_value());
    EXPECT_EQ(ack->status, 0);
    EXPECT_EQ(ack->width, 1620);
    EXPECT_EQ(ack->height, 1215);
    EXPECT_EQ(ack->fps, 60);
    EXPECT_EQ(ack->server_video_port, 48201);
    EXPECT_EQ(ack->server_name, "Test-CachyOS");

    ASSERT_EQ(connected_future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    const auto session = connected_future.get();
    EXPECT_EQ(session.device_name, "iPad-8-Test");
    EXPECT_EQ(session.client_udp_port, 51000);

    // 2. Send PING -> Expect PONG
    const uint64_t ts = mss::proto::steady_now_us();
    ASSERT_TRUE(send_all(client_fd, mss::proto::make_frame(mss::proto::MessageType::Ping, mss::proto::encode_ping({ts}))));

    ASSERT_TRUE(recv_all(client_fd, hdr_buf.data(), hdr_buf.size()));
    const auto pong_hdr = mss::proto::decode_header(hdr_buf);
    ASSERT_TRUE(pong_hdr.has_value());
    EXPECT_EQ(pong_hdr->type, mss::proto::MessageType::Pong);

    std::vector<uint8_t> pong_payload(pong_hdr->payload_length);
    ASSERT_TRUE(recv_all(client_fd, pong_payload.data(), pong_payload.size()));
    const auto pong = mss::proto::decode_pong(pong_payload);
    ASSERT_TRUE(pong.has_value());
    EXPECT_EQ(pong->client_timestamp_us, ts);
    EXPECT_GT(pong->server_timestamp_us, 0ULL);

    // 3. Send DISCONNECT
    ASSERT_TRUE(send_all(client_fd, mss::proto::make_frame(mss::proto::MessageType::Disconnect, mss::proto::encode_disconnect({42}))));
    ASSERT_EQ(disconnected_future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    EXPECT_EQ(disconnected_future.get(), 42);

    ::close(client_fd);
    server.stop();
}
