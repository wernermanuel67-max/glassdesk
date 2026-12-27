#pragma once

#include <atomic>
#include <cstdint>
#include <thread>

#include "mss/capture/capture_source.hpp"

namespace mss::capture {

// Hardware-accelerated Windows 11 DXGI Desktop Duplication capture source (IDXGIOutputDuplication).
class DxgiCapture final : public ICaptureSource {
public:
    DxgiCapture() = default;
    ~DxgiCapture() override { stop(); }

    bool start(uint32_t output_index, uint16_t fps, FrameCallback on_frame);
    bool start(uint16_t width, uint16_t height, uint16_t fps, FrameCallback on_frame) override;
    void stop() override;
    bool is_running() const override { return running_.load(); }

private:
    void capture_loop(uint32_t output_index, uint16_t fps, FrameCallback on_frame);

    std::atomic<bool> running_{false};
    std::thread worker_;
};

}  // namespace mss::capture
