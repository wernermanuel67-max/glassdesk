#pragma once

#include <atomic>
#include <cstdint>

#include "mss/capture/frame_capture.hpp"

struct pw_thread_loop;
struct pw_context;
struct pw_core;
struct pw_stream;
struct spa_hook;

namespace mss::capture {

class PipeWireCapture final : public IFrameCapture {
public:
    PipeWireCapture(int pipewire_fd, uint32_t node_id, uint32_t width, uint32_t height, uint16_t fps);
    ~PipeWireCapture() override;

    bool start(FrameCallback callback) override;
    void stop() override;
    bool is_running() const override { return running_.load(); }

    // Internal callbacks invoked by PipeWire C hooks
    void handle_param_changed(uint32_t id, const void* param);
    void handle_process();

private:
    int pipewire_fd_ = -1;
    uint32_t node_id_ = 0;
    uint32_t req_width_ = 1620;
    uint32_t req_height_ = 1215;
    uint16_t req_fps_ = 60;

    uint32_t actual_width_ = 0;
    uint32_t actual_height_ = 0;
    PixelFormat pixel_format_ = PixelFormat::BGRA;

    FrameCallback callback_;
    std::atomic<bool> running_{false};

    pw_thread_loop* loop_ = nullptr;
    pw_context* context_ = nullptr;
    pw_core* core_ = nullptr;
    pw_stream* stream_ = nullptr;
    spa_hook* stream_listener_ = nullptr;
};

}  // namespace mss::capture
