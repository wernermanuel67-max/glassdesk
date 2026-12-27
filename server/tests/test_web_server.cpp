#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <filesystem>
#include <future>
#include <string>
#include <vector>

#include "mss/capture/frame_capture.hpp"
#include "mss/encoder/turbojpeg_encoder.hpp"
#include "mss/network/web_server.hpp"

namespace {

int connect_tcp(uint16_t port) {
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

}  // namespace

TEST(WebServerTest, TurboJpegEncodesValidJpeg) {
    mss::encoder::TurboJpegEncoder enc;
    enc.set_quality(75);

    mss::capture::RawFrame frame;
    frame.width = 320;
    frame.height = 240;
    frame.stride = 320 * 4;
    frame.format = mss::capture::PixelFormat::BGRA;
    frame.data.resize(static_cast<size_t>(frame.stride) * frame.height, 0x80);

    std::vector<uint8_t> jpeg;
    ASSERT_TRUE(enc.encode(frame, jpeg));
    ASSERT_GT(jpeg.size(), 100u);
    EXPECT_EQ(jpeg[0], 0xFF);
    EXPECT_EQ(jpeg[1], 0xD8);  // JPEG SOI marker
    EXPECT_EQ(jpeg[jpeg.size() - 2], 0xFF);
    EXPECT_EQ(jpeg[jpeg.size() - 1], 0xD9);  // JPEG EOI marker
}

TEST(WebServerTest, ServesHttpAndWebSocketHandshake) {
    const auto web_root = std::filesystem::path(MSS_PROJECT_ROOT) / "web";
    ASSERT_TRUE(std::filesystem::exists(web_root / "index.html"));

    mss::ServerConfig cfg;
    cfg.bind_address = "127.0.0.1";
    cfg.web_port = 0;  // Ephemeral port
    cfg.server_name = "Test-WebPC";

    std::promise<mss::net::WebClientRequest> connected_promise;
    auto connected_future = connected_promise.get_future();

    mss::net::WebCallbacks cbs;
    cbs.on_client_connected = [&](const mss::net::WebClientRequest& req) {
        connected_promise.set_value(req);
    };

    mss::net::WebServer server(cfg, web_root, std::move(cbs));
    ASSERT_TRUE(server.start());
    ASSERT_GT(server.bound_port(), 0);

    // 1. HTTP GET /
    {
        int fd = connect_tcp(server.bound_port());
        ASSERT_GE(fd, 0);
        const std::string req = "GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n";
        ASSERT_EQ(::send(fd, req.data(), req.size(), 0), static_cast<ssize_t>(req.size()));
        std::string resp;
        char buf[1024];
        ssize_t n = 0;
        while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
            resp.append(buf, static_cast<size_t>(n));
        }
        ::close(fd);
        EXPECT_NE(resp.find("200 OK"), std::string::npos);
        EXPECT_NE(resp.find("GlassDesk"), std::string::npos);
    }

    // 2. WebSocket Upgrade + hello -> hello_ack
    {
        int fd = connect_tcp(server.bound_port());
        ASSERT_GE(fd, 0);
        const std::string upgrade =
            "GET /ws HTTP/1.1\r\n"
            "Host: localhost\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n";
        ASSERT_EQ(::send(fd, upgrade.data(), upgrade.size(), 0), static_cast<ssize_t>(upgrade.size()));

        char buf[1024]{};
        const ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
        ASSERT_GT(n, 0);
        const std::string resp(buf, static_cast<size_t>(n));
        EXPECT_NE(resp.find("101 Switching Protocols"), std::string::npos);
        EXPECT_NE(resp.find("s3pPLMBiTxaQ9kYGzzhZRbK+xOo="), std::string::npos);

        // Send masked text frame: {"type":"hello","width":1280,"height":960,"fps":60,"quality":75}
        const std::string payload = R"({"type":"hello","width":1280,"height":960,"fps":60,"quality":75})";
        std::vector<uint8_t> frame;
        frame.push_back(0x81);  // FIN + Text
        frame.push_back(static_cast<uint8_t>(0x80 | payload.size()));  // Masked
        const uint8_t mask[4] = {0x12, 0x34, 0x56, 0x78};
        frame.insert(frame.end(), mask, mask + 4);
        for (size_t i = 0; i < payload.size(); ++i) {
            frame.push_back(static_cast<uint8_t>(payload[i]) ^ mask[i & 3]);
        }
        ASSERT_EQ(::send(fd, frame.data(), frame.size(), 0), static_cast<ssize_t>(frame.size()));

        ASSERT_EQ(connected_future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
        const auto client = connected_future.get();
        EXPECT_GT(client.client_id, 0u);
        EXPECT_EQ(client.width, 1280);
        EXPECT_EQ(client.height, 960);
        EXPECT_EQ(client.fps, 60);

        ::close(fd);
    }

    server.stop();
}

TEST(WebServerTest, SupportsMultipleSimultaneousWebSocketClients) {
    const auto web_root = std::filesystem::path(MSS_PROJECT_ROOT) / "web";
    mss::ServerConfig cfg;
    cfg.bind_address = "127.0.0.1";
    cfg.web_port = 0;

    std::mutex mtx;
    std::vector<uint64_t> ids;
    std::promise<void> both_connected;
    auto both_future = both_connected.get_future();

    mss::net::WebCallbacks cbs;
    cbs.on_client_connected = [&](const mss::net::WebClientRequest& req) {
        std::lock_guard<std::mutex> lock(mtx);
        ids.push_back(req.client_id);
        if (ids.size() == 2) {
            both_connected.set_value();
        }
    };

    mss::net::WebServer server(cfg, web_root, std::move(cbs));
    ASSERT_TRUE(server.start());

    auto open_ws_and_hello = [&](const std::string& dock) -> int {
        int fd = connect_tcp(server.bound_port());
        if (fd < 0) return -1;
        const std::string upgrade =
            "GET /ws HTTP/1.1\r\n"
            "Host: localhost\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n";
        if (::send(fd, upgrade.data(), upgrade.size(), 0) <= 0) {
            ::close(fd);
            return -1;
        }
        char buf[512]{};
        if (::recv(fd, buf, sizeof(buf) - 1, 0) <= 0) {
            ::close(fd);
            return -1;
        }
        const std::string payload = R"({"type":"hello","width":1280,"height":960,"fps":60,"quality":75,"dock":")" + dock + R"("})";
        std::vector<uint8_t> frame;
        frame.push_back(0x81);
        frame.push_back(static_cast<uint8_t>(0x80 | payload.size()));
        const uint8_t mask[4] = {0x11, 0x22, 0x33, 0x44};
        frame.insert(frame.end(), mask, mask + 4);
        for (size_t i = 0; i < payload.size(); ++i) {
            frame.push_back(static_cast<uint8_t>(payload[i]) ^ mask[i & 3]);
        }
        ::send(fd, frame.data(), frame.size(), 0);
        return fd;
    };

    int fd1 = open_ws_and_hello("right");
    int fd2 = open_ws_and_hello("left");
    ASSERT_GE(fd1, 0);
    ASSERT_GE(fd2, 0);

    ASSERT_EQ(both_future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    EXPECT_EQ(ids.size(), 2u);
    EXPECT_NE(ids[0], ids[1]);

    ::close(fd1);
    ::close(fd2);
    server.stop();
}

TEST(WebServerTest, ControlApiAudioGainAndPinEndpoints) {
    mss::ServerConfig cfg;
    cfg.bind_address = "127.0.0.1";
    cfg.web_port = 0;

    mss::net::WebCallbacks cbs;
    cbs.on_lan_ip_requested = []() { return std::string("192.168.178.50"); };
    cbs.on_monitors_requested = []() { return std::string(R"([{"connector":"HDMI-1","x":0,"y":0,"width":1920,"height":1080,"primary":true}])"); };

    mss::net::WebServer server(cfg, "/tmp", std::move(cbs));
    ASSERT_TRUE(server.start());
    const uint16_t port = server.bound_port();
    ASSERT_GT(port, 0);

    auto http_req = [&](const std::string& method, const std::string& path) -> std::string {
        int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return {};
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            ::close(fd);
            return {};
        }
        const std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
        ::send(fd, req.data(), req.size(), 0);
        std::string resp;
        char buf[1024];
        ssize_t n;
        while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) resp.append(buf, static_cast<size_t>(n));
        ::close(fd);
        return resp;
    };

    EXPECT_NE(http_req("POST", "/api/pin?enabled=1").find("\"pin_required\":true"), std::string::npos);
    EXPECT_NE(http_req("POST", "/api/audio-gain?target=tv&val=125").find("\"val\":125"), std::string::npos);
    EXPECT_NE(http_req("POST", "/api/ipad-audio?on=1").find("\"ipad_audio\":true"), std::string::npos);

    const std::string dev = http_req("GET", "/api/devices");
    EXPECT_NE(dev.find("\"lan_ip\":\"192.168.178.50\""), std::string::npos);
    EXPECT_NE(dev.find("\"pin_required\":true"), std::string::npos);
    EXPECT_NE(dev.find("\"tv_volume\":125"), std::string::npos);
    EXPECT_NE(dev.find("\"ipad_audio\":true"), std::string::npos);

    server.stop();
}
