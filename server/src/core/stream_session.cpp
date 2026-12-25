#include "mss/core/stream_session.hpp"

#include <sstream>

#include "mss/capture/pipewire_capture.hpp"
#include "mss/core/logger.hpp"
#include "mss/display/linux_portal_display.hpp"

namespace mss {

StreamSession::StreamSession(ServerConfig config) : config_(std::move(config)) {}

StreamSession::~StreamSession() {
    stop();
}

bool StreamSession::start_capture(uint16_t width, uint16_t height, uint16_t fps, capture::FrameCallback on_frame) {
    bool use_test_pattern = (config_.capture_mode == "test");

    if (!use_test_pattern) {
        virtual_display_ = std::make_unique<display::LinuxPortalDisplay>();
        if (virtual_display_->create(width, height, fps)) {
            const auto dinfo = virtual_display_->info();
            capture_ = std::make_unique<capture::PipeWireCapture>(
                dinfo.pipewire_fd, dinfo.pipewire_node_id, width, height, fps);
        } else {
            Logger::log(LogLevel::Warn, "StreamSession",
                        "Virtueller GNOME-Monitor nicht verfügbar – falle auf Testbild-Stream zurück.");
            virtual_display_.reset();
            use_test_pattern = true;
        }
    }

    if (use_test_pattern) {
        capture_ = std::make_unique<capture::TestPatternCapture>(width, height, fps);
    }

    if (!capture_->start(std::move(on_frame))) {
        Logger::log(LogLevel::Error, "StreamSession", "Frame-Capture konnte nicht gestartet werden.");
        return false;
    }

    std::ostringstream oss;
    oss << "Capture aktiv (" << (use_test_pattern ? "Testbild" : "Virtueller GNOME-Monitor / PipeWire")
        << "): " << width << "x" << height << " @ " << fps << " FPS";
    Logger::log(LogLevel::Info, "StreamSession", oss.str());
    return true;
}

bool StreamSession::start(const net::ClientSessionInfo& client) {
    std::lock_guard<std::mutex> lock(mutex_);
    stop();

    encoder_ = std::make_unique<encoder::X264Encoder>();
    encoder::EncoderConfig enc_cfg{
        .width = client.width,
        .height = client.height,
        .fps = client.fps,
        .bitrate_kbps = config_.bitrate_kbps,
        .threads = 4,
    };
    if (!encoder_->init(enc_cfg)) {
        Logger::log(LogLevel::Error, "StreamSession", "H.264 Encoder konnte nicht gestartet werden.");
        return false;
    }

    streamer_ = std::make_unique<net::UdpVideoStreamer>();
    if (!streamer_->open(client.peer_ip, client.client_udp_port)) {
        Logger::log(LogLevel::Error, "StreamSession", "UDP-Streamer konnte nicht geöffnet werden.");
        return false;
    }

    auto on_frame = [this](const capture::RawFrame& frame) {
        encoder::EncodedPacket pkt;
        if (encoder_ && encoder_->encode(frame, pkt) && streamer_) {
            streamer_->send_frame(pkt);
        }
    };

    if (!start_capture(client.width, client.height, client.fps, std::move(on_frame))) {
        stop();
        return false;
    }

    active_ = true;
    return true;
}

bool StreamSession::start_web(uint16_t width, uint16_t height, uint16_t fps, int jpeg_quality, WebFrameSink sink) {
    std::lock_guard<std::mutex> lock(mutex_);
    stop();

    jpeg_encoder_ = std::make_unique<encoder::TurboJpegEncoder>();
    jpeg_encoder_->set_quality(jpeg_quality);

    auto on_frame = [this, sink = std::move(sink), jpeg_buf = std::vector<uint8_t>{}](
                        const capture::RawFrame& frame) mutable {
        if (jpeg_encoder_ && frame.has_pixels() &&
            jpeg_encoder_->encode_view(frame.pixels(), frame.width, frame.height, frame.stride, frame.format,
                                       jpeg_buf)) {
            sink(static_cast<uint16_t>(frame.width), static_cast<uint16_t>(frame.height), jpeg_buf,
                 frame.cursor_present, frame.cursor_at_top);
        }
    };

    if (!start_capture(width, height, fps, std::move(on_frame))) {
        stop();
        return false;
    }

    active_ = true;
    return true;
}

bool StreamSession::start_web_h264(uint16_t width, uint16_t height, uint16_t fps, uint32_t bitrate_kbps,
                                   WebH264Sink sink) {
    std::lock_guard<std::mutex> lock(mutex_);
    stop();

    encoder_ = std::make_unique<encoder::X264Encoder>();
    encoder::EncoderConfig enc_cfg{
        .width = width,
        .height = height,
        .fps = fps,
        .bitrate_kbps = bitrate_kbps > 0 ? bitrate_kbps : 3500u,
        .threads = 4,
    };
    if (!encoder_->init(enc_cfg)) {
        Logger::log(LogLevel::Error, "StreamSession", "H.264 Encoder für WebSocket-Client fehlgeschlagen.");
        return false;
    }

    auto on_frame = [this, sink = std::move(sink)](const capture::RawFrame& frame) {
        encoder::EncodedPacket pkt;
        if (encoder_ && encoder_->encode(frame, pkt)) {
            sink(static_cast<uint16_t>(frame.width), static_cast<uint16_t>(frame.height),
                 pkt.annexb_data, pkt.is_keyframe, frame.cursor_present, frame.cursor_at_top);
        }
    };

    if (!start_capture(width, height, fps, std::move(on_frame))) {
        stop();
        return false;
    }

    active_ = true;
    return true;
}

void StreamSession::stop() {
    active_ = false;
    if (capture_) {
        capture_->stop();
        capture_.reset();
    }
    if (virtual_display_) {
        virtual_display_->destroy();
        virtual_display_.reset();
    }
    if (streamer_) {
        streamer_->close();
        streamer_.reset();
    }
    if (encoder_) {
        encoder_->close();
        encoder_.reset();
    }
    jpeg_encoder_.reset();
}

void StreamSession::update_config(const proto::ConfigUpdateMessage& update) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (encoder_ && update.bitrate_kbps >= 500 && update.bitrate_kbps <= 50000) {
        config_.bitrate_kbps = update.bitrate_kbps;
        encoder_->update_bitrate(update.bitrate_kbps);
    }
}

void StreamSession::update_jpeg_quality(int quality) {
    if (jpeg_encoder_) {
        jpeg_encoder_->set_quality(quality);
    }
}

void StreamSession::request_keyframe() {
    if (encoder_) {
        encoder_->request_keyframe();
    }
}

void StreamSession::inject_input(const proto::InputEventMessage& event) {
    if (virtual_display_) {
        virtual_display_->inject_input(event);
    }
}

}  // namespace mss
