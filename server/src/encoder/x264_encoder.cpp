#include "mss/encoder/video_encoder.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

#include <sstream>

#include "mss/core/logger.hpp"

namespace mss::encoder {

X264Encoder::~X264Encoder() {
    close();
}

bool X264Encoder::init(const EncoderConfig& config) {
    std::lock_guard<std::mutex> lock(mutex_);
    close();

    // H.264 YUV420P requires even dimensions
    config_ = config;
    config_.width &= ~1u;
    config_.height &= ~1u;
    if (config_.width < 320 || config_.height < 240) {
        Logger::log(LogLevel::Error, "X264Encoder", "Ungültige Auflösung für Encoder.");
        return false;
    }

    const AVCodec* codec = avcodec_find_encoder_by_name("libx264");
    if (!codec) {
        Logger::log(LogLevel::Error, "X264Encoder", "FFmpeg-Encoder 'libx264' nicht gefunden.");
        return false;
    }

    codec_ctx_ = avcodec_alloc_context3(codec);
    if (!codec_ctx_) {
        return false;
    }

    codec_ctx_->width = static_cast<int>(config_.width);
    codec_ctx_->height = static_cast<int>(config_.height);
    codec_ctx_->time_base = AVRational{1, static_cast<int>(config_.fps)};
    codec_ctx_->framerate = AVRational{static_cast<int>(config_.fps), 1};
    codec_ctx_->pix_fmt = AV_PIX_FMT_YUV420P;
    codec_ctx_->bit_rate = static_cast<int64_t>(config_.bitrate_kbps) * 1000;
    codec_ctx_->rc_max_rate = codec_ctx_->bit_rate;
    codec_ctx_->rc_buffer_size = static_cast<int>(codec_ctx_->bit_rate / 2);
    codec_ctx_->gop_size = static_cast<int>(config_.fps) * 2;  // Keyframe every 2 seconds (or on demand)
    codec_ctx_->max_b_frames = 0;  // Zero B-frames = minimum latency
    codec_ctx_->thread_count = config_.threads;
    codec_ctx_->thread_type = FF_THREAD_SLICE;  // Slice threading keeps 1-frame latency!

    av_opt_set(codec_ctx_->priv_data, "preset", "ultrafast", 0);
    av_opt_set(codec_ctx_->priv_data, "tune", "zerolatency", 0);
    av_opt_set(codec_ctx_->priv_data, "profile", "high", 0);
    // Repeat SPS/PPS before every IDR keyframe so UDP clients can decode immediately
    av_opt_set(codec_ctx_->priv_data, "x264-params", "repeat-headers=1:annexb=1:intra-refresh=0", 0);

    if (avcodec_open2(codec_ctx_, codec, nullptr) < 0) {
        Logger::log(LogLevel::Error, "X264Encoder", "avcodec_open2(libx264) fehlgeschlagen.");
        close();
        return false;
    }

    yuv_frame_ = av_frame_alloc();
    packet_ = av_packet_alloc();
    if (!yuv_frame_ || !packet_) {
        close();
        return false;
    }

    yuv_frame_->format = codec_ctx_->pix_fmt;
    yuv_frame_->width = codec_ctx_->width;
    yuv_frame_->height = codec_ctx_->height;
    if (av_frame_get_buffer(yuv_frame_, 32) < 0) {
        close();
        return false;
    }

    frame_pts_ = 0;
    force_keyframe_.store(true);

    std::ostringstream oss;
    oss << "libx264 initialisiert: " << config_.width << "x" << config_.height
        << " @ " << config_.fps << " FPS, " << config_.bitrate_kbps << " kbps (zerolatency)";
    Logger::log(LogLevel::Info, "X264Encoder", oss.str());
    return true;
}

bool X264Encoder::encode(const capture::RawFrame& frame, EncodedPacket& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!codec_ctx_ || !yuv_frame_ || !packet_ || frame.data.empty()) {
        return false;
    }

    const int src_fmt = (frame.format == capture::PixelFormat::RGBA) ? AV_PIX_FMT_RGBA : AV_PIX_FMT_BGRA;
    if (!sws_ctx_ || sws_src_w_ != frame.width || sws_src_h_ != frame.height || sws_src_fmt_ != src_fmt) {
        if (sws_ctx_) {
            sws_freeContext(sws_ctx_);
        }
        sws_ctx_ = sws_getContext(
            static_cast<int>(frame.width), static_cast<int>(frame.height), static_cast<AVPixelFormat>(src_fmt),
            codec_ctx_->width, codec_ctx_->height, AV_PIX_FMT_YUV420P,
            SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws_ctx_) {
            return false;
        }
        sws_src_w_ = frame.width;
        sws_src_h_ = frame.height;
        sws_src_fmt_ = src_fmt;
    }

    if (av_frame_make_writable(yuv_frame_) < 0) {
        return false;
    }

    const uint8_t* src_slices[1] = {frame.data.data()};
    const int src_strides[1] = {static_cast<int>(frame.stride)};
    sws_scale(sws_ctx_, src_slices, src_strides, 0, static_cast<int>(frame.height),
              yuv_frame_->data, yuv_frame_->linesize);

    yuv_frame_->pts = frame_pts_++;
    if (force_keyframe_.exchange(false)) {
        yuv_frame_->pict_type = AV_PICTURE_TYPE_I;
        yuv_frame_->flags |= AV_FRAME_FLAG_KEY;
    } else {
        yuv_frame_->pict_type = AV_PICTURE_TYPE_NONE;
        yuv_frame_->flags &= ~AV_FRAME_FLAG_KEY;
    }

    if (avcodec_send_frame(codec_ctx_, yuv_frame_) < 0) {
        return false;
    }

    const int recv_rc = avcodec_receive_packet(codec_ctx_, packet_);
    if (recv_rc != 0) {
        return false;
    }

    out.annexb_data.assign(packet_->data, packet_->data + packet_->size);
    out.pts_us = frame.pts_us;
    out.is_keyframe = (packet_->flags & AV_PKT_FLAG_KEY) != 0;
    av_packet_unref(packet_);
    return true;
}

void X264Encoder::request_keyframe() {
    force_keyframe_.store(true);
}

bool X264Encoder::update_bitrate(uint32_t bitrate_kbps) {
    if (bitrate_kbps < 500 || bitrate_kbps > 50000) {
        return false;
    }
    auto cfg = config_;
    cfg.bitrate_kbps = bitrate_kbps;
    return init(cfg);
}

void X264Encoder::close() {
    if (sws_ctx_) {
        sws_freeContext(sws_ctx_);
        sws_ctx_ = nullptr;
    }
    if (packet_) {
        av_packet_free(&packet_);
        packet_ = nullptr;
    }
    if (yuv_frame_) {
        av_frame_free(&yuv_frame_);
        yuv_frame_ = nullptr;
    }
    if (codec_ctx_) {
        avcodec_free_context(&codec_ctx_);
        codec_ctx_ = nullptr;
    }
    sws_src_w_ = 0;
    sws_src_h_ = 0;
    sws_src_fmt_ = -1;
}

}  // namespace mss::encoder
