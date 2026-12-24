#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

#include "mss/capture/frame_capture.hpp"

namespace mss::encoder {

class TurboJpegEncoder {
public:
    TurboJpegEncoder();
    ~TurboJpegEncoder();

    TurboJpegEncoder(const TurboJpegEncoder&) = delete;
    TurboJpegEncoder& operator=(const TurboJpegEncoder&) = delete;

    void set_quality(int quality);  // 30..95
    int quality() const { return quality_.load(); }

    // Encodes directly from a raw pixel pointer (zero extra frame copy) into a reusable JPEG buffer.
    bool encode_view(const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t stride,
                     capture::PixelFormat format, std::vector<uint8_t>& out_jpeg);

    bool encode(const capture::RawFrame& frame, std::vector<uint8_t>& out_jpeg);

private:
    void* handle_ = nullptr;
    std::atomic<int> quality_{75};
    std::mutex mutex_;
};

}  // namespace mss::encoder
