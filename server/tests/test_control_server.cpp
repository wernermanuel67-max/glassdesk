#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/ssl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <filesystem>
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

bool send_all(int fd, SSL* ssl, const std::vector<uint8_t>& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        const ssize_t n = ssl
                              ? SSL_write(ssl, data.data() + sent, static_cast<int>(data.size() - sent))
                              : ::send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool recv_all(int fd, SSL* ssl, uint8_t* dst, size_t len) {
    size_t got = 0;
    while (got < len) {
        const ssize_t n = ssl
                              ? SSL_read(ssl, dst + got, static_cast<int>(len - got))
                              : ::recv(fd, dst + got, len - got, 0);
        if (n <= 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

}  // namespace

TEST(ControlServerTest, TlsHandshakePingInputAndDisconnectOverLoopback) {
    const auto temp_cert_dir = std::filesystem::temp_directory_path() / "mss_gtest_certs";
    std::filesystem::remove_all(temp_cert_dir);

    mss::ServerConfig cfg;
    cfg.bind_address = "127.0.0.1";
    cfg.control_port = 0;  // Ephemeral port
    cfg.video_port = 48201;
    cfg.server_name = "Test-CachyOS-TLS";
    cfg.use_tls = true;
    cfg.cert_dir = temp_cert_dir.string();

    std::promise<mss::net::ClientSessionInfo> connected_promise;
    auto connected_future = connected_promise.get_future();

    std::promise<mss::proto::InputEventMessage> input_promise;
    auto input_future = input_promise.get_future();

    std::promise<uint8_t> disconnected_promise;
    auto disconnected_future = disconnected_promise.get_future();

    mss::net::ControlCallbacks cbs;
    cbs.on_client_connected = [&](const mss::net::ClientSessionInfo& info) {
        connected_promise.set_value(info);
    };
    cbs.on_input_event = [&](const mss::proto::InputEventMessage& evt) {
        input_promise.set_value(evt);
    };
    cbs.on_client_disconnected = [&](uint8_t reason) {
        disconnected_promise.set_value(reason);
    };

    mss::net::ControlServer server(cfg, std::move(cbs));
    ASSERT_TRUE(server.start());
    ASSERT_GT(server.bound_port(), 0);
    EXPECT_FALSE(server.tls_fingerprint().empty());

    const int client_fd = connect_loopback(server.bound_port());
    ASSERT_GE(client_fd, 0);

    SSL_CTX* client_ctx = SSL_CTX_new(TLS_client_method());
    ASSERT_NE(client_ctx, nullptr);
    SSL* ssl = SSL_new(client_ctx);
    ASSERT_NE(ssl, nullptr);
    SSL_set_fd(ssl, client_fd);
    ASSERT_EQ(SSL_connect(ssl), 1);

    // 1. HELLO -> HELLO_ACK
    const auto hello_payload = mss::proto::encode_hello({
        .width = 1620,
        .height = 1215,
        .fps = 60,
        .client_udp_port = 51000,
        .device_name = "iPad-8-TLS",
    });
    ASSERT_TRUE(send_all(client_fd, ssl, mss::proto::make_frame(mss::proto::MessageType::Hello, hello_payload)));

    std::array<uint8_t, mss::proto::kHeaderSize> hdr_buf{};
    ASSERT_TRUE(recv_all(client_fd, ssl, hdr_buf.data(), hdr_buf.size()));
    const auto ack_hdr = mss::proto::decode_header(hdr_buf);
    ASSERT_TRUE(ack_hdr.has_value());
    EXPECT_EQ(ack_hdr->type, mss::proto::MessageType::HelloAck);

    std::vector<uint8_t> ack_payload(ack_hdr->payload_length);
    ASSERT_TRUE(recv_all(client_fd, ssl, ack_payload.data(), ack_payload.size()));
    const auto ack = mss::proto::decode_hello_ack(ack_payload);
    ASSERT_TRUE(ack.has_value());
    EXPECT_EQ(ack->server_name, "Test-CachyOS-TLS");

    ASSERT_EQ(connected_future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    EXPECT_EQ(connected_future.get().device_name, "iPad-8-TLS");

    // 2. PING -> PONG
    const uint64_t ts = mss::proto::steady_now_us();
    ASSERT_TRUE(send_all(client_fd, ssl,
                         mss::proto::make_frame(mss::proto::MessageType::Ping, mss::proto::encode_ping({ts}))));
    ASSERT_TRUE(recv_all(client_fd, ssl, hdr_buf.data(), hdr_buf.size()));
    const auto pong_hdr = mss::proto::decode_header(hdr_buf);
    ASSERT_TRUE(pong_hdr.has_value());
    EXPECT_EQ(pong_hdr->type, mss::proto::MessageType::Pong);
    std::vector<uint8_t> pong_payload(pong_hdr->payload_length);
    ASSERT_TRUE(recv_all(client_fd, ssl, pong_payload.data(), pong_payload.size()));
    const auto pong = mss::proto::decode_pong(pong_payload);
    ASSERT_TRUE(pong.has_value());
    EXPECT_EQ(pong->client_timestamp_us, ts);

    // 3. INPUT_EVENT
    const auto input_payload = mss::proto::encode_input_event({
        .type = mss::proto::InputEventType::PointerDown,
        .button = 1,
        .x_norm = 32768,
        .y_norm = 16384,
        .scroll_dx = 0,
        .scroll_dy = 0,
    });
    ASSERT_TRUE(send_all(client_fd, ssl, mss::proto::make_frame(mss::proto::MessageType::InputEvent, input_payload)));
    ASSERT_EQ(input_future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    const auto received_input = input_future.get();
    EXPECT_EQ(received_input.x_norm, 32768);
    EXPECT_EQ(received_input.y_norm, 16384);

    // 4. DISCONNECT
    ASSERT_TRUE(send_all(client_fd, ssl,
                         mss::proto::make_frame(mss::proto::MessageType::Disconnect, mss::proto::encode_disconnect({7}))));
    ASSERT_EQ(disconnected_future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    EXPECT_EQ(disconnected_future.get(), 7);

    SSL_shutdown(ssl);
    SSL_free(ssl);
    SSL_CTX_free(client_ctx);
    ::close(client_fd);
    server.stop();
    std::filesystem::remove_all(temp_cert_dir);
}
