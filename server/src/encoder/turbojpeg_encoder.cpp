#include "mss/encoder/turbojpeg_encoder.hpp"

#include <turbojpeg.h>

#include <algorithm>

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

bool TurboJpegEncoder::encode_view(const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t stride,
                                   capture::PixelFormat format, std::vector<uint8_t>& out_jpeg) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!handle_ || !pixels || width == 0 || height == 0) {
        return false;
    }

    const int pf = (format == capture::PixelFormat::RGBA) ? TJPF_RGBX : TJPF_BGRX;
    const unsigned long max_size = tjBufSize(static_cast<int>(width), static_cast<int>(height), TJSAMP_420);
    if (out_jpeg.size() < max_size) {
        out_jpeg.resize(max_size);
    }

    unsigned char* dst = out_jpeg.data();
    unsigned long jpeg_size = max_size;

    const int rc = tjCompress2(
        handle_,
        pixels,
        static_cast<int>(width),
        static_cast<int>(stride),
        static_cast<int>(height),
        pf,
        &dst,
        &jpeg_size,
        TJSAMP_420,
        quality_.load(std::memory_order_relaxed),
        TJFLAG_FASTDCT | TJFLAG_NOREALLOC);

    if (rc != 0 || jpeg_size == 0) {
        return false;
    }

    out_jpeg.resize(static_cast<size_t>(jpeg_size));
    return true;
}

bool TurboJpegEncoder::encode(const capture::RawFrame& frame, std::vector<uint8_t>& out_jpeg) {
    if (frame.data.empty()) return false;
    return encode_view(frame.data.data(), frame.width, frame.height, frame.stride, frame.format, out_jpeg);
}

}  // namespace mss::encoder
