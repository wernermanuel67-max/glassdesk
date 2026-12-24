#include "mss/encoder/turbojpeg_encoder.hpp"

#include <turbojpeg.h>

#include <algorithm>
#include <cstring>

#include "mss/core/logger.hpp"

namespace mss::encoder {

TurboJpegEncoder::TurboJpegEncoder() {
    handle_ = tjInitCompress();
    if (!handle_) {
        Logger::log(LogLevel::Error, "TurboJPEG", "tjInitCompress fehlgeschlagen.");
    }
}

TurboJpegEncoder::~TurboJpegEncoder() {
    if (handle_) {
        tjDestroy(handle_);
        handle_ = nullptr;
    }
}

void TurboJpegEncoder::set_quality(int quality) {
    quality_.store(std::clamp(quality, 30, 95), std::memory_order_relaxed);
}

bool TurboJpegEncoder::encode(const capture::RawFrame& frame, std::vector<uint8_t>& out_jpeg) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!handle_ || frame.data.empty() || frame.width == 0 || frame.height == 0) {
        return false;
    }

    const int pf = (frame.format == capture::PixelFormat::RGBA) ? TJPF_RGBX : TJPF_BGRX;
    unsigned char* jpeg_buf = nullptr;
    unsigned long jpeg_size = 0;

    const int rc = tjCompress2(
        handle_,
        frame.data.data(),
        static_cast<int>(frame.width),
        static_cast<int>(frame.stride),
        static_cast<int>(frame.height),
        pf,
        &jpeg_buf,
        &jpeg_size,
        TJSAMP_420,
        quality_.load(std::memory_order_relaxed),
        TJFLAG_FASTDCT);

    if (rc != 0 || !jpeg_buf || jpeg_size == 0) {
        if (jpeg_buf) tjFree(jpeg_buf);
        return false;
    }

    out_jpeg.assign(jpeg_buf, jpeg_buf + jpeg_size);
    tjFree(jpeg_buf);
    return true;
}

}  // namespace mss::encoder
