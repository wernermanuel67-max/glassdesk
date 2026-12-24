#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>
#include <vector>

namespace mss::capture {

enum class PixelFormat {
    BGRA,
    RGBA,
};

struct RawFrame {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    PixelFormat format = PixelFormat::BGRA;
    uint64_t pts_us = 0;
    bool cursor_present = false;
    bool cursor_at_top = false;
    const uint8_t* external_ptr = nullptr;  // Zero-copy view when non-null (valid only during callback)
    std::vector<uint8_t> data;

    const uint8_t* pixels() const { return external_ptr ? external_ptr : data.data(); }
    bool has_pixels() const { return external_ptr != nullptr || !data.empty(); }
};

using FrameCallback = std::function<void(const RawFrame&)>;

class IFrameCapture {
public:
    virtual ~IFrameCapture() = default;
    virtual bool start(FrameCallback callback) = 0;
    virtual void stop() = 0;
    virtual bool is_running() const = 0;
};

// Generates a smooth animated 60 FPS BGRA test pattern for end-to-end streaming verification.
class TestPatternCapture final : public IFrameCapture {
public:
    TestPatternCapture(uint32_t width, uint32_t height, uint16_t fps);
    ~TestPatternCapture() override;

    bool start(FrameCallback callback) override;
    void stop() override;
    bool is_running() const override { return running_.load(); }

private:
    void run_loop();

    uint32_t width_;
    uint32_t height_;
    uint16_t fps_;
    FrameCallback callback_;
    std::atomic<bool> running_{false};
    std::thread worker_;
};

}  // namespace mss::capture
