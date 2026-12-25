#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "mss/capture/frame_capture.hpp"
#include "mss/config/config.hpp"
#include "mss/display/virtual_display.hpp"
#include "mss/encoder/turbojpeg_encoder.hpp"
#include "mss/encoder/video_encoder.hpp"
#include "mss/network/control_server.hpp"
#include "mss/network/udp_video_streamer.hpp"

namespace mss {

using WebFrameSink = std::function<void(uint16_t width, uint16_t height, const std::vector<uint8_t>& jpeg,
                                        bool cursor_present, bool cursor_at_top)>;
using WebH264Sink = std::function<void(uint16_t width, uint16_t height, const std::vector<uint8_t>& annexb,
                                       bool is_keyframe, bool cursor_present, bool cursor_at_top)>;

// Manages the full streaming pipeline for an active client (native UDP/H.264, Safari PWA/JPEG, or Pi3/H.264):
// VirtualDisplay -> FrameCapture -> Encoder -> Streamer + Input Injection.
class StreamSession {
public:
    explicit StreamSession(ServerConfig config);
    ~StreamSession();

    bool start(const net::ClientSessionInfo& client);
    bool start_web(uint16_t width, uint16_t height, uint16_t fps, int jpeg_quality, WebFrameSink sink);
    bool start_web_h264(uint16_t width, uint16_t height, uint16_t fps, uint32_t bitrate_kbps, WebH264Sink sink);
    void stop();

    void update_config(const proto::ConfigUpdateMessage& update);
    void update_jpeg_quality(int quality);
    void request_keyframe();
    void inject_input(const proto::InputEventMessage& event);

private:
    bool start_capture(uint16_t width, uint16_t height, uint16_t fps, capture::FrameCallback on_frame);

    ServerConfig config_;
    std::mutex mutex_;
    std::unique_ptr<display::IVirtualDisplay> virtual_display_;
    std::unique_ptr<capture::IFrameCapture> capture_;
    std::unique_ptr<encoder::IVideoEncoder> encoder_;
    std::unique_ptr<encoder::TurboJpegEncoder> jpeg_encoder_;
    std::unique_ptr<net::UdpVideoStreamer> streamer_;
    bool active_ = false;
};

}  // namespace mss
