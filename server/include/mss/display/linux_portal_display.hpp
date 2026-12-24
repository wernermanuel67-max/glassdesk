#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include "mss/display/virtual_display.hpp"

namespace sdbus {
class IConnection;
class IProxy;
}  // namespace sdbus

namespace mss::display {

// Linux (CachyOS / GNOME Wayland) virtual monitor using XDG Desktop Portal:
// org.freedesktop.portal.RemoteDesktop + org.freedesktop.portal.ScreenCast (source type = VIRTUAL).
class LinuxPortalDisplay final : public IVirtualDisplay {
public:
    LinuxPortalDisplay();
    ~LinuxPortalDisplay() override;

    bool create(uint32_t width, uint32_t height, uint16_t fps) override;
    void destroy() override;
    void inject_input(const proto::InputEventMessage& event) override;

    bool is_active() const override { return active_; }
    VirtualDisplayInfo info() const override { return info_; }

private:
    std::string load_restore_token() const;
    void save_restore_token(const std::string& token) const;
    std::filesystem::path token_file_path() const;

    std::unique_ptr<sdbus::IConnection> connection_;
    std::unique_ptr<sdbus::IProxy> portal_proxy_;
    std::string session_handle_;
    VirtualDisplayInfo info_{};
    bool active_ = false;
};

}  // namespace mss::display
