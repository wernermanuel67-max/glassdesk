#pragma once

#include <cstdint>
#include <string>

#include "mss/display/virtual_display.hpp"
#include "mss/network/protocol.hpp"

namespace mss::display {

// Windows 11 Virtual Display & Input backend (IddCx / Virtual Display Driver + Win32 SendInput).
class WinVirtualDisplay final : public IVirtualDisplay {
public:
    WinVirtualDisplay() = default;
    ~WinVirtualDisplay() override { destroy(); }

    bool create(uint32_t width, uint32_t height, uint16_t fps) override;
    void destroy() override;
    bool is_active() const override { return active_; }
    VirtualDisplayInfo info() const override { return info_; }
    void inject_input(const proto::InputEventMessage& event) override;

private:
    bool active_ = false;
    VirtualDisplayInfo info_{};
    int origin_x_ = 0;
    int origin_y_ = 0;
    std::string device_name_;
};

}  // namespace mss::display
