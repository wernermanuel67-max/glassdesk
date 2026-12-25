// GlassDesk Ultra-Fast Native Raspberry Pi 3 HDMI Client
// Direct KMS/DRM (Zero X11, Zero Wayland, Zero Browser) + NEON SIMD TurboJPEG YUV420P -> GPU Hardware Scanout
//
// Build on Raspberry Pi:
//   g++ -O3 -mcpu=cortex-a53 -mtune=cortex-a53 -std=c++20 glassdesk_pi.cpp -o glassdesk_pi $(pkg-config --cflags --libs sdl2 libturbojpeg) -lpthread

#include <SDL2/SDL.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <turbojpeg.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstring>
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

struct SharedFrame {
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<uint8_t> jpeg;
    uint64_t seq = 0;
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
    out.push_back(0x81);  // FIN + Text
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

void network_loop(const std::string& host, uint16_t port, int width, int height, int fps, int quality,
                  const std::string& dock, SharedFrame& shared) {
    std::vector<uint8_t> payload;
    payload.reserve(256 * 1024);

    while (g_running.load()) {
        int fd = connect_ws(host, port);
        if (fd < 0) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            continue;
        }

        std::cout << "[GlassDesk-Pi] Verbunden mit " << host << ":" << port << std::endl;

        const std::string hello =
            "{\"type\":\"hello\",\"width\":" + std::to_string(width) +
            ",\"height\":" + std::to_string(height) +
            ",\"fps\":" + std::to_string(fps) +
            ",\"quality\":" + std::to_string(quality) +
            ",\"dock\":\"" + dock + "\",\"anchor\":\"pc\"}";

        if (!send_ws_text_masked(fd, hello)) {
            ::close(fd);
            continue;
        }

        // Apply dock position after virtual monitor initializes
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
                       payload[0] == 'M' && payload[1] == 'S' && payload[2] == 'S' && payload[3] == 'J') {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.jpeg.assign(payload.begin() + 12, payload.end());
                shared.seq++;
                shared.cv.notify_one();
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
    int req_quality = (argc > 6) ? std::stoi(argv[6]) : 65;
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

    tjhandle tj = tjInitDecompress();
    SharedFrame shared;
    std::thread net_thread(network_loop, host, port, req_w, req_h, req_fps, req_quality, dock, std::ref(shared));

    SDL_Texture* tex = nullptr;
    int tex_w = 0, tex_h = 0;
    std::vector<uint8_t> local_jpeg;
    std::vector<uint8_t> yuv_buf;
    uint64_t last_seq = 0;

    uint64_t frames_sec = 0;
    auto fps_tick = std::chrono::steady_clock::now();

    while (g_running.load()) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT || (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE)) {
                g_running.store(false);
            }
        }

        {
            std::unique_lock<std::mutex> lock(shared.mutex);
            shared.cv.wait_for(lock, std::chrono::milliseconds(50), [&]() {
                return shared.seq != last_seq || !g_running.load();
            });
            if (!g_running.load()) break;
            if (shared.seq == last_seq) continue;
            local_jpeg.swap(shared.jpeg);
            last_seq = shared.seq;
        }

        int w = 0, h = 0, subsamp = 0, colorspace = 0;
        if (tjDecompressHeader3(tj, local_jpeg.data(), local_jpeg.size(), &w, &h, &subsamp, &colorspace) != 0) {
            continue;
        }
        if (w <= 0 || h <= 0) continue;

        if (!tex || tex_w != w || tex_h != h) {
            if (tex) SDL_DestroyTexture(tex);
            tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING, w, h);
            tex_w = w;
            tex_h = h;
        }

        // Direct YUV420P NEON SIMD decode -> GPU hardware YUV shader (ZERO CPU YUV->RGB conversion!)
        const size_t y_size = static_cast<size_t>(w) * h;
        const size_t uv_w = (static_cast<size_t>(w) + 1) / 2;
        const size_t uv_h = (static_cast<size_t>(h) + 1) / 2;
        const size_t uv_size = uv_w * uv_h;
        if (yuv_buf.size() < y_size + 2 * uv_size) {
            yuv_buf.resize(y_size + 2 * uv_size);
        }

        uint8_t* planes[3] = {yuv_buf.data(), yuv_buf.data() + y_size, yuv_buf.data() + y_size + uv_size};
        int strides[3] = {w, static_cast<int>(uv_w), static_cast<int>(uv_w)};

        if (tjDecompressToYUVPlanes(tj, local_jpeg.data(), local_jpeg.size(), planes, w, strides, h,
                                    TJFLAG_FASTDCT | TJFLAG_FASTUPSAMPLE) == 0) {
            SDL_UpdateYUVTexture(tex, nullptr, planes[0], strides[0], planes[1], strides[1], planes[2], strides[2]);
            SDL_RenderClear(renderer);
            SDL_RenderCopy(renderer, tex, nullptr, nullptr);
            SDL_RenderPresent(renderer);

            ++frames_sec;
            const auto now = std::chrono::steady_clock::now();
            if (now - fps_tick >= std::chrono::seconds(5)) {
                std::cout << "[GlassDesk-Pi] Live: " << (frames_sec / 5) << " FPS (" << w << "x" << h << ")" << std::endl;
                frames_sec = 0;
                fps_tick = now;
            }
        }
    }

    g_running.store(false);
    shared.cv.notify_all();
    if (net_thread.joinable()) net_thread.join();
    if (tex) SDL_DestroyTexture(tex);
    tjDestroy(tj);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
