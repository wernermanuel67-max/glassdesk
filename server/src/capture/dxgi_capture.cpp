#include "mss/capture/dxgi_capture.hpp"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <chrono>
#include <cstring>

#include "mss/core/logger.hpp"

namespace mss::capture {

using Microsoft::WRL::ComPtr;

bool DxgiCapture::start(uint16_t /*width*/, uint16_t /*height*/, uint16_t fps, FrameCallback on_frame) {
    return start(1, fps, std::move(on_frame));
}

bool DxgiCapture::start(uint32_t output_index, uint16_t fps, FrameCallback on_frame) {
    stop();
    running_.store(true);
    worker_ = std::thread(&DxgiCapture::capture_loop, this, output_index, fps, std::move(on_frame));
    return true;
}

void DxgiCapture::stop() {
    if (!running_.exchange(false)) return;
    if (worker_.joinable()) worker_.join();
}

void DxgiCapture::capture_loop(uint32_t output_index, uint16_t fps, FrameCallback on_frame) {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level{};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                 &device, &level, &context))) {
        Logger::log(LogLevel::Error, "DxgiCapture", "D3D11CreateDevice fehlgeschlagen.");
        running_.store(false);
        return;
    }

    ComPtr<IDXGIDevice> dxgi_device;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIOutput> output;
    ComPtr<IDXGIOutput1> output1;
    ComPtr<IDXGIOutputDuplication> dupl;

    if (FAILED(device.As(&dxgi_device)) || FAILED(dxgi_device->GetAdapter(&adapter)) ||
        FAILED(adapter->EnumOutputs(output_index, &output)) || FAILED(output.As(&output1)) ||
        FAILED(output1->DuplicateOutput(device.Get(), &dupl))) {
        Logger::log(LogLevel::Error, "DxgiCapture",
                    "IDXGIOutput1::DuplicateOutput fehlgeschlagen (Output #" + std::to_string(output_index) + ").");
        running_.store(false);
        return;
    }

    DXGI_OUTDUPL_DESC desc{};
    dupl->GetDesc(&desc);
    const uint16_t width = static_cast<uint16_t>(desc.ModeDesc.Width);
    const uint16_t height = static_cast<uint16_t>(desc.ModeDesc.Height);

    D3D11_TEXTURE2D_DESC stage_desc{};
    stage_desc.Width = width;
    stage_desc.Height = height;
    stage_desc.MipLevels = 1;
    stage_desc.ArraySize = 1;
    stage_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    stage_desc.SampleDesc.Count = 1;
    stage_desc.Usage = D3D11_USAGE_STAGING;
    stage_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&stage_desc, nullptr, &staging))) {
        running_.store(false);
        return;
    }

    CapturedFrame frame;
    frame.width = width;
    frame.height = height;
    frame.stride = static_cast<uint32_t>(width) * 4;
    frame.bgra.resize(static_cast<size_t>(frame.stride) * height);

    const UINT timeout_ms = static_cast<UINT>(1000 / std::max<uint16_t>(1, fps));
    Logger::log(LogLevel::Info, "DxgiCapture",
                "DXGI Desktop Duplication aktiv: " + std::to_string(width) + "x" + std::to_string(height));

    while (running_.load()) {
        DXGI_OUTDUPL_FRAME_INFO fi{};
        ComPtr<IDXGIResource> res;
        const HRESULT hr = dupl->AcquireNextFrame(timeout_ms, &fi, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) continue;
        if (FAILED(hr)) break;

        ComPtr<ID3D11Texture2D> tex;
        if (SUCCEEDED(res.As(&tex))) {
            context->CopyResource(staging.Get(), tex.Get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
                for (uint16_t y = 0; y < height; ++y) {
                    std::memcpy(frame.bgra.data() + static_cast<size_t>(y) * frame.stride,
                                static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                                frame.stride);
                }
                context->Unmap(staging.Get(), 0);
                frame.timestamp_us = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
                if (on_frame) on_frame(frame);
            }
        }
        dupl->ReleaseFrame();
    }
    running_.store(false);
}

}  // namespace mss::capture

#endif  // _WIN32
