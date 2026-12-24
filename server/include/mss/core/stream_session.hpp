#pragma once

#include <memory>
#include <mutex>

#include "mss/capture/frame_capture.hpp"
#include "mss/config/config.hpp"
#include "mss/display/virtual_display.hpp"
#include "mss/encoder/video_encoder.hpp"
#include "mss/network/control_server.hpp"
#include "mss/network/udp_video_streamer.hpp"

namespace mss {

// Manages the full streaming pipeline for an active iPad connection:
// VirtualDisplay -> FrameCapture -> H.264 Encoder -> UDP Video Streamer + Input Injection.
class StreamSession {
public:
    explicit StreamSession(ServerConfig config);
    ~StreamSession();

    bool start(const net::ClientSessionInfo& client);
    void stop();

    void update_config(const proto::ConfigUpdateMessage& update);
    void request_keyframe();
    void inject_input(const proto::InputEventMessage& event);

private:
    ServerConfig config_;
    std::mutex mutex_;
    std::unique_ptr<display::IVirtualDisplay> virtual_display_;
    std::unique_ptr<capture::IFrameCapture> capture_;
    std::unique_ptr<encoder::IVideoEncoder> encoder_;
    std::unique_ptr<net::UdpVideoStreamer> streamer_;
    bool active_ = false;
};

}  // namespace mss
