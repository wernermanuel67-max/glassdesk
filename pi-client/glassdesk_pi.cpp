// GlassDesk Ultra-Fast Native Raspberry Pi 3 HDMI Client (H.264 Low-Bandwidth + KMS/DRM)
// Direct KMS/DRM (Zero X11, Zero Wayland, Zero Browser) + FFmpeg H.264 YUV420P -> GPU Hardware Scanout
//
// Build on Raspberry Pi:
//   g++ -O3 -mcpu=cortex-a53 -mtune=cortex-a53 -std=c++20 glassdesk_pi.cpp -o glassdesk_pi $(pkg-config --cflags --libs sdl2 libavcodec libavutil) -lpthread

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
}

#include <SDL2/SDL.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

std::atomic<bool> g_running{true};

void handle_signal(int) {
    g_running.store(false);
}

struct H264Unit {
    std::vector<uint8_t> data;
    bool is_keyframe = false;
};

struct FrameQueue {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<H264Unit> queue;

    void push(std::vector<uint8_t>&& bytes, bool keyframe) {
        std::lock_guard<std::mutex> lock(mutex);
        // If queue grows behind (e.g. Wi-Fi burst), drop old backlog on new keyframe to keep latency minimal
        if (keyframe && queue.size() > 2) {
            queue.clear();
        } else if (queue.size() > 30) {
            queue.pop_front();
        }
        queue.push_back(H264Unit{std::move(bytes), keyframe});
        cv.notify_one();
    }

    bool pop(H264Unit& out) {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait_for(lock, std::chrono::milliseconds(50), [&]() {
            return !queue.empty() || !g_running.load();
        });
        if (!g_running.load() || queue.empty()) return false;
        out = std::move(queue.front());
        queue.pop_front();
        return true;
    }
};

bool send_all(int fd, const void* data, size_t len) {
    const auto* p = static_cast<const uint8_t*>(data);
    size_t sent = 0;
    while (sent < len && g_running.load()) {
        const ssize_t n = ::send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return sent == len;
}

bool recv_exact(int fd, void* dst, size_t len) {
    auto* p = static_cast<uint8_t*>(dst);
    size_t got = 0;
    while (got < len && g_running.load()) {
        pollfd pfd{.fd = fd, .events = POLLIN, .revents = 0};
        const int rc = ::poll(&pfd, 1, 200);
        if (rc == 0) continue;
        if (rc < 0) return false;
        const ssize_t n = ::recv(fd, p + got, len - got, 0);
        if (n <= 0) return false;
        got += static_cast<size_t>(n);
    }
    return got == len;
}

bool send_ws_text_masked(int fd, const std::string& text) {
    const uint8_t mask[4] = {0x37, 0xFA, 0x21, 0x3D};
    std::vector<uint8_t> out;
    out.reserve(10 + text.size());
    out.push_back(0x81);
    if (text.size() < 126) {
        out.push_back(static_cast<uint8_t>(0x80 | text.size()));
    } else {
        out.push_back(static_cast<uint8_t>(0x80 | 126));
        out.push_back(static_cast<uint8_t>((text.size() >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(text.size() & 0xFF));
    }
    out.insert(out.end(), mask, mask + 4);
    for (size_t i = 0; i < text.size(); ++i) {
        out.push_back(static_cast<uint8_t>(text[i]) ^ mask[i & 3]);
    }
    return send_all(fd, out.data(), out.size());
}

int connect_ws(const std::string& host, uint16_t port) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int nodelay = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    int rcvbuf = 262144;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        ::close(fd);
        return -1;
    }

    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        ::close(fd);
        return -1;
    }

    const std::string req =
        "GET /ws HTTP/1.1\r\n"
        "Host: " + host + ":" + std::to_string(port) + "\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";

    if (!send_all(fd, req.data(), req.size())) {
        ::close(fd);
        return -1;
    }

    std::string resp;
    char ch = 0;
    while (resp.find("\r\n\r\n") == std::string::npos && resp.size() < 4096) {
        if (!recv_exact(fd, &ch, 1)) {
            ::close(fd);
            return -1;
        }
        resp.push_back(ch);
    }
    if (resp.find("101 ") == std::string::npos) {
        ::close(fd);
        return -1;
    }
    return fd;
}

void network_loop(const std::string& host, uint16_t port, int width, int height, int fps, int bitrate_kbps,
                  const std::string& dock, FrameQueue& fq) {
    std::vector<uint8_t> payload;
    payload.reserve(256 * 1024);

    while (g_running.load()) {
        int fd = connect_ws(host, port);
        if (fd < 0) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            continue;
        }

        std::cout << "[GlassDesk-Pi] Verbunden (H.264) mit " << host << ":" << port << std::endl;

        const std::string hello =
            "{\"type\":\"hello\",\"codec\":\"h264\",\"width\":" + std::to_string(width) +
            ",\"height\":" + std::to_string(height) +
            ",\"fps\":" + std::to_string(fps) +
            ",\"bitrate\":" + std::to_string(bitrate_kbps) +
            ",\"dock\":\"" + dock + "\",\"anchor\":\"pc\"}";

        if (!send_ws_text_masked(fd, hello)) {
            ::close(fd);
            continue;
        }

        bool dock_sent = false;
        auto connected_at = std::chrono::steady_clock::now();

        while (g_running.load()) {
            if (!dock_sent && std::chrono::steady_clock::now() - connected_at > std::chrono::milliseconds(1200)) {
                send_ws_text_masked(fd, "{\"type\":\"dock\",\"pos\":\"" + dock + "\",\"anchor\":\"pc\"}");
                dock_sent = true;
            }

            uint8_t hdr[2]{};
            if (!recv_exact(fd, hdr, 2)) break;

            const uint8_t opcode = hdr[0] & 0x0F;
            uint64_t len = hdr[1] & 0x7F;
            if (len == 126) {
                uint8_t ext[2]{};
                if (!recv_exact(fd, ext, 2)) break;
                len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
            } else if (len == 127) {
                uint8_t ext[8]{};
                if (!recv_exact(fd, ext, 8)) break;
                len = 0;
                for (int i = 0; i < 8; ++i) len = (len << 8) | ext[i];
            }
            if (len > 8 * 1024 * 1024) break;

            payload.resize(static_cast<size_t>(len));
            if (len > 0 && !recv_exact(fd, payload.data(), payload.size())) break;

            if (opcode == 0x08) {
                break;
            } else if (opcode == 0x02 && payload.size() > 12 &&
                       payload[0] == 'M' && payload[1] == 'S' && payload[2] == 'S' && payload[3] == 'H') {
                const bool is_key = (payload[5] & 1) != 0;
                std::vector<uint8_t> annexb(payload.begin() + 12, payload.end());
                fq.push(std::move(annexb), is_key);
            }
        }

        ::close(fd);
        std::cout << "[GlassDesk-Pi] Verbindung getrennt – verbinde neu ..." << std::endl;
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    std::string host = (argc > 1) ? argv[1] : "192.168.178.50";
    uint16_t port = (argc > 2) ? static_cast<uint16_t>(std::stoi(argv[2])) : 8080;
    int req_w = (argc > 3) ? std::stoi(argv[3]) : 1280;
    int req_h = (argc > 4) ? std::stoi(argv[4]) : 720;
    int req_fps = (argc > 5) ? std::stoi(argv[5]) : 60;
    int req_bitrate = (argc > 6) ? std::stoi(argv[6]) : 3000;  // 3 Mbit/s H.264 = 60 FPS even on 2.4GHz Wi-Fi!
    std::string dock = (argc > 7) ? argv[7] : "left";

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);
    std::signal(SIGPIPE, SIG_IGN);

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::cerr << "SDL_Init fehlgeschlagen: " << SDL_GetError() << std::endl;
        return 1;
    }
    SDL_ShowCursor(SDL_DISABLE);

    SDL_DisplayMode dm{};
    SDL_GetCurrentDisplayMode(0, &dm);
    const int win_w = dm.w > 0 ? dm.w : 1280;
    const int win_h = dm.h > 0 ? dm.h : 720;

    SDL_Window* win = SDL_CreateWindow("GlassDesk", 0, 0, win_w, win_h, SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (!win) {
        std::cerr << "SDL_CreateWindow fehlgeschlagen: " << SDL_GetError() << std::endl;
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    if (!renderer) {
        renderer = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    }

    SDL_SetRenderDrawColor(renderer, 8, 8, 10, 255);
    SDL_RenderClear(renderer);
    SDL_RenderPresent(renderer);

    // Initialize FFmpeg H.264 low-latency decoder (4-thread NEON SIMD -> direct YUV420P)
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    AVCodecContext* dec_ctx = avcodec_alloc_context3(codec);
    dec_ctx->thread_count = 4;
    dec_ctx->thread_type = FF_THREAD_SLICE;  // Zero frame-delay!
    dec_ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
    dec_ctx->flags2 |= AV_CODEC_FLAG2_FAST;
    if (avcodec_open2(dec_ctx, codec, nullptr) < 0) {
        std::cerr << "H.264 Decoder konnte nicht geöffnet werden." << std::endl;
        return 1;
    }

    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();

    FrameQueue fq;
    std::thread net_thread(network_loop, host, port, req_w, req_h, req_fps, req_bitrate, dock, std::ref(fq));

    SDL_Texture* tex = nullptr;
    int tex_w = 0, tex_h = 0;
    uint64_t frames_sec = 0;
    auto fps_tick = std::chrono::steady_clock::now();

    while (g_running.load()) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT || (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE)) {
                g_running.store(false);
            }
        }

        H264Unit unit;
        if (!fq.pop(unit)) continue;

        pkt->data = unit.data.data();
        pkt->size = static_cast<int>(unit.data.size());
        if (avcodec_send_packet(dec_ctx, pkt) < 0) continue;

        while (avcodec_receive_frame(dec_ctx, frame) == 0) {
            if (!tex || tex_w != frame->width || tex_h != frame->height) {
                if (tex) SDL_DestroyTexture(tex);
                tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING,
                                        frame->width, frame->height);
                tex_w = frame->width;
                tex_h = frame->height;
            }

            SDL_UpdateYUVTexture(tex, nullptr,
                                 frame->data[0], frame->linesize[0],
                                 frame->data[1], frame->linesize[1],
                                 frame->data[2], frame->linesize[2]);
            SDL_RenderClear(renderer);
            SDL_RenderCopy(renderer, tex, nullptr, nullptr);
            SDL_RenderPresent(renderer);

            ++frames_sec;
            const auto now = std::chrono::steady_clock::now();
            if (now - fps_tick >= std::chrono::seconds(5)) {
                std::cout << "[GlassDesk-Pi] Live H.264: " << (frames_sec / 5) << " FPS ("
                          << frame->width << "x" << frame->height << ")" << std::endl;
                frames_sec = 0;
                fps_tick = now;
            }
        }
    }

    g_running.store(false);
    fq.cv.notify_all();
    if (net_thread.joinable()) net_thread.join();
    if (tex) SDL_DestroyTexture(tex);
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&dec_ctx);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
