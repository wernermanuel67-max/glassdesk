#include "mss/capture/frame_capture.hpp"

#include <chrono>
#include <cstring>

#include "mss/network/protocol.hpp"

namespace mss::capture {

TestPatternCapture::TestPatternCapture(uint32_t width, uint32_t height, uint16_t fps)
    : width_(width), height_(height), fps_(fps > 0 ? fps : 60) {}

TestPatternCapture::~TestPatternCapture() {
    stop();
}

bool TestPatternCapture::start(FrameCallback callback) {
    if (running_.load()) {
        return true;
    }
    callback_ = std::move(callback);
    running_.store(true);
    worker_ = std::thread(&TestPatternCapture::run_loop, this);
    return true;
}

void TestPatternCapture::stop() {
    if (!running_.exchange(false)) {
        return;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
}

void TestPatternCapture::run_loop() {
    RawFrame frame;
    frame.width = width_;
    frame.height = height_;
    frame.stride = width_ * 4;
    frame.format = PixelFormat::BGRA;
    frame.data.resize(static_cast<size_t>(frame.stride) * height_);

    const auto frame_interval = std::chrono::microseconds(1'000'000 / fps_);
    auto next_tick = std::chrono::steady_clock::now();
    uint32_t frame_idx = 0;

    while (running_.load()) {
        // Minimalist Apple-inspired dark gradient + moving bright indicator bar
        const uint32_t bar_x = (frame_idx * 12) % width_;
        const uint32_t bar_w = 24;

        for (uint32_t y = 0; y < height_; ++y) {
            uint8_t* row = frame.data.data() + static_cast<size_t>(y) * frame.stride;
            const uint8_t base_b = static_cast<uint8_t>(90 + (y * 110) / height_);
            const uint8_t base_g = static_cast<uint8_t>(60 + (y * 80) / height_);
            const uint8_t base_r = static_cast<uint8_t>(40 + (y * 60) / height_);

            for (uint32_t x = 0; x < width_; ++x) {
                const bool in_bar = (x >= bar_x && x < bar_x + bar_w);
                const bool on_grid = ((x % 120) == 0) || ((y % 120) == 0);
                const size_t idx = static_cast<size_t>(x) * 4;
                if (in_bar) {
                    row[idx + 0] = 255;
                    row[idx + 1] = 220;
                    row[idx + 2] = 60;
                    row[idx + 3] = 255;
                } else if (on_grid) {
                    row[idx + 0] = 200;
                    row[idx + 1] = 200;
                    row[idx + 2] = 200;
                    row[idx + 3] = 255;
                } else {
                    row[idx + 0] = base_b;
                    row[idx + 1] = base_g;
                    row[idx + 2] = base_r;
                    row[idx + 3] = 255;
                }
            }
        }

        frame.pts_us = proto::steady_now_us();
        if (callback_) {
            callback_(frame);
        }

        ++frame_idx;
        next_tick += frame_interval;
        const auto now = std::chrono::steady_clock::now();
        if (next_tick > now) {
            std::this_thread::sleep_until(next_tick);
        } else {
            next_tick = now;
        }
    }
}

}  // namespace mss::capture
