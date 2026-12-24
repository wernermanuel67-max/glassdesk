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

    bool use_test_pattern = (config_.capture_mode == "test");

    if (!use_test_pattern) {
        virtual_display_ = std::make_unique<display::LinuxPortalDisplay>();
        if (virtual_display_->create(client.width, client.height, client.fps)) {
            const auto dinfo = virtual_display_->info();
            capture_ = std::make_unique<capture::PipeWireCapture>(
                dinfo.pipewire_fd, dinfo.pipewire_node_id, client.width, client.height, client.fps);
        } else {
            Logger::log(LogLevel::Warn, "StreamSession",
                        "Virtueller GNOME-Monitor nicht verfügbar – falle auf Testbild-Stream zurück.");
            virtual_display_.reset();
            use_test_pattern = true;
        }
    }

    if (use_test_pattern) {
        capture_ = std::make_unique<capture::TestPatternCapture>(client.width, client.height, client.fps);
    }

    auto on_frame = [this](const capture::RawFrame& frame) {
        encoder::EncodedPacket pkt;
        if (encoder_ && encoder_->encode(frame, pkt) && streamer_) {
            streamer_->send_frame(pkt);
        }
    };

    if (!capture_->start(std::move(on_frame))) {
        Logger::log(LogLevel::Error, "StreamSession", "Frame-Capture konnte nicht gestartet werden.");
        stop();
        return false;
    }

    active_ = true;
    std::ostringstream oss;
    oss << "Stream aktiv (" << (use_test_pattern ? "Testbild" : "Virtueller Monitor / PipeWire")
        << "): " << client.width << "x" << client.height << " @ " << client.fps
        << " FPS -> " << client.peer_ip << ":" << client.client_udp_port;
    Logger::log(LogLevel::Info, "StreamSession", oss.str());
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
}

void StreamSession::update_config(const proto::ConfigUpdateMessage& update) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (encoder_ && update.bitrate_kbps >= 500 && update.bitrate_kbps <= 50000) {
        config_.bitrate_kbps = update.bitrate_kbps;
        encoder_->update_bitrate(update.bitrate_kbps);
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
