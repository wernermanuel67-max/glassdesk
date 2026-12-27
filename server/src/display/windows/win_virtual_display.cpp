#include "mss/display/win_virtual_display.hpp"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstring>

#include "mss/core/logger.hpp"

namespace mss::display {

bool WinVirtualDisplay::create(uint32_t width, uint32_t height, uint16_t fps) {
    destroy();

    // Locate an attached indirect/virtual display (IddCx / Virtual Display Driver) or secondary output.
    DISPLAY_DEVICEA dd{};
    dd.cb = sizeof(dd);
    int found_index = -1;
    std::string chosen_name;

    for (DWORD i = 0; EnumDisplayDevicesA(nullptr, i, &dd, 0); ++i) {
        if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
        if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) continue;
        chosen_name = dd.DeviceName;
        found_index = static_cast<int>(i);
        // Prefer an IddCx / Virtual Display adapter if multiple secondary monitors exist
        std::string desc = dd.DeviceString;
        if (desc.find("Indirect") != std::string::npos || desc.find("Virtual") != std::string::npos ||
            desc.find("Idd") != std::string::npos || desc.find("GlassDesk") != std::string::npos) {
            break;
        }
    }

    if (chosen_name.empty()) {
        Logger::log(LogLevel::Warn, "WinDisplay",
                    "Kein virtueller IddCx-Monitor gefunden. Bitte windows/install-windows.ps1 ausführen.");
        return false;
    }

    DEVMODEA dm{};
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsA(chosen_name.c_str(), ENUM_CURRENT_SETTINGS, &dm)) {
        Logger::log(LogLevel::Error, "WinDisplay", "EnumDisplaySettingsA fehlgeschlagen für " + chosen_name);
        return false;
    }

    // Apply requested resolution/refresh rate if supported by the IddCx driver
    DEVMODEA req = dm;
    req.dmPelsWidth = width;
    req.dmPelsHeight = height;
    req.dmDisplayFrequency = fps;
    req.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
    if (ChangeDisplaySettingsExA(chosen_name.c_str(), &req, nullptr, CDS_UPDATEREGISTRY, nullptr) ==
        DISP_CHANGE_SUCCESSFUL) {
        dm = req;
    }

    device_name_ = chosen_name;
    origin_x_ = dm.dmPosition.x;
    origin_y_ = dm.dmPosition.y;
    info_.pipewire_node_id = static_cast<uint32_t>(std::max(0, found_index));
    info_.width = dm.dmPelsWidth;
    info_.height = dm.dmPelsHeight;
    info_.fps = static_cast<uint16_t>(dm.dmDisplayFrequency > 0 ? dm.dmDisplayFrequency : fps);
    active_ = true;

    Logger::log(LogLevel::Info, "WinDisplay",
                "Windows-Monitor aktiv: " + device_name_ + " (" + std::to_string(info_.width) + "x" +
                    std::to_string(info_.height) + " @ " + std::to_string(info_.fps) + " Hz)");
    return true;
}

void WinVirtualDisplay::destroy() {
    active_ = false;
    device_name_.clear();
    info_ = {};
}

void WinVirtualDisplay::inject_input(const proto::InputEventMessage& event) {
    if (!active_) return;

    const int v_left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int v_top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int v_width = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    const int v_height = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));

    const double px = origin_x_ + (static_cast<double>(event.x_norm) / 65535.0) * static_cast<double>(info_.width);
    const double py = origin_y_ + (static_cast<double>(event.y_norm) / 65535.0) * static_cast<double>(info_.height);

    const LONG abs_x = static_cast<LONG>(((px - v_left) * 65535.0) / static_cast<double>(v_width));
    const LONG abs_y = static_cast<LONG>(((py - v_top) * 65535.0) / static_cast<double>(v_height));

    INPUT input{};
    switch (event.type) {
        case proto::InputEventType::PointerMove:
            input.type = INPUT_MOUSE;
            input.mi.dx = abs_x;
            input.mi.dy = abs_y;
            input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
            SendInput(1, &input, sizeof(INPUT));
            break;

        case proto::InputEventType::PointerDown:
            input.type = INPUT_MOUSE;
            input.mi.dx = abs_x;
            input.mi.dy = abs_y;
            input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK |
                               (event.button == 2 ? MOUSEEVENTF_RIGHTDOWN
                                                  : (event.button == 3 ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_LEFTDOWN));
            SendInput(1, &input, sizeof(INPUT));
            break;

        case proto::InputEventType::PointerUp:
            input.type = INPUT_MOUSE;
            input.mi.dwFlags = (event.button == 2 ? MOUSEEVENTF_RIGHTUP
                                                  : (event.button == 3 ? MOUSEEVENTF_MIDDLEUP : MOUSEEVENTF_LEFTUP));
            SendInput(1, &input, sizeof(INPUT));
            break;

        case proto::InputEventType::Scroll:
            if (event.scroll_dy != 0) {
                input.type = INPUT_MOUSE;
                input.mi.dwFlags = MOUSEEVENTF_WHEEL;
                input.mi.mouseData = static_cast<DWORD>(event.scroll_dy * WHEEL_DELTA);
                SendInput(1, &input, sizeof(INPUT));
            }
            if (event.scroll_dx != 0) {
                input.type = INPUT_MOUSE;
                input.mi.dwFlags = MOUSEEVENTF_HWHEEL;
                input.mi.mouseData = static_cast<DWORD>(event.scroll_dx * WHEEL_DELTA);
                SendInput(1, &input, sizeof(INPUT));
            }
            break;

        case proto::InputEventType::KeyDown:
        case proto::InputEventType::KeyUp: {
            const bool is_up = (event.type == proto::InputEventType::KeyUp);
            input.type = INPUT_KEYBOARD;
            if (event.keysym >= 0x20 && event.keysym <= 0x7E) {
                input.ki.wScan = static_cast<WORD>(event.keysym);
                input.ki.dwFlags = KEYEVENTF_UNICODE | (is_up ? KEYEVENTF_KEYUP : 0);
                SendInput(1, &input, sizeof(INPUT));
            } else {
                WORD vk = 0;
                if (event.keysym == 0xff08) vk = VK_BACK;
                else if (event.keysym == 0xff09) vk = VK_TAB;
                else if (event.keysym == 0xff0d) vk = VK_RETURN;
                else if (event.keysym == 0xff1b) vk = VK_ESCAPE;
                else if (event.keysym == 0xffff) vk = VK_DELETE;
                else if (event.keysym == 0xff51) vk = VK_LEFT;
                else if (event.keysym == 0xff52) vk = VK_UP;
                else if (event.keysym == 0xff53) vk = VK_RIGHT;
                else if (event.keysym == 0xff54) vk = VK_DOWN;
                if (vk != 0) {
                    input.ki.wVk = vk;
                    input.ki.dwFlags = is_up ? KEYEVENTF_KEYUP : 0;
                    SendInput(1, &input, sizeof(INPUT));
                }
            }
            break;
        }
    }
}

}  // namespace mss::display

#endif  // _WIN32
