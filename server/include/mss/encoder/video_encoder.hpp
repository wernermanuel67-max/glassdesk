#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

#include "mss/capture/frame_capture.hpp"

struct AVCodecContext;
struct AVFrame;
struct AVPacket;
struct SwsContext;

namespace mss::encoder {

struct EncodedPacket {
    std::vector<uint8_t> annexb_data;
    uint64_t pts_us = 0;
    bool is_keyframe = false;
};

struct EncoderConfig {
    uint32_t width = 1620;
    uint32_t height = 1215;
    uint16_t fps = 60;
    uint32_t bitrate_kbps = 8000;
    int threads = 4;  // Optimal for Intel i7-4770 (4C/8T)
};

class IVideoEncoder {
public:
    virtual ~IVideoEncoder() = default;
    virtual bool init(const EncoderConfig& config) = 0;
    virtual bool encode(const capture::RawFrame& frame, EncodedPacket& out) = 0;
    virtual void request_keyframe() = 0;
    virtual bool update_bitrate(uint32_t bitrate_kbps) = 0;
    virtual void close() = 0;
};

class X264Encoder final : public IVideoEncoder {
public:
    X264Encoder() = default;
    ~X264Encoder() override;

    X264Encoder(const X264Encoder&) = delete;
    X264Encoder& operator=(const X264Encoder&) = delete;

    bool init(const EncoderConfig& config) override;
    bool encode(const capture::RawFrame& frame, EncodedPacket& out) override;
    void request_keyframe() override;
    bool update_bitrate(uint32_t bitrate_kbps) override;
    void close() override;

private:
    EncoderConfig config_{};
    AVCodecContext* codec_ctx_ = nullptr;
    AVFrame* yuv_frame_ = nullptr;
    AVPacket* packet_ = nullptr;
    SwsContext* sws_ctx_ = nullptr;
    uint32_t sws_src_w_ = 0;
    uint32_t sws_src_h_ = 0;
    int sws_src_fmt_ = -1;
    int64_t frame_pts_ = 0;
    std::atomic<bool> force_keyframe_{true};
    std::mutex mutex_;
};

}  // namespace mss::encoder
