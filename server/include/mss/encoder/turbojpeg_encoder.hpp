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

    // Encodes BGRA/RGBA RawFrame into a JPEG byte buffer using SIMD libturbojpeg.
    bool encode(const capture::RawFrame& frame, std::vector<uint8_t>& out_jpeg);

private:
    void* handle_ = nullptr;
    std::atomic<int> quality_{75};
    std::mutex mutex_;
};

}  // namespace mss::encoder
