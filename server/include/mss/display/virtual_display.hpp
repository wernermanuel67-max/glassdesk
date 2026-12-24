#pragma once

#include <cstdint>

#include "mss/network/protocol.hpp"

namespace mss::display {

struct VirtualDisplayInfo {
    uint32_t width = 0;
    uint32_t height = 0;
    uint16_t fps = 60;
    uint32_t pipewire_node_id = 0;
    int pipewire_fd = -1;
};

class IVirtualDisplay {
public:
    virtual ~IVirtualDisplay() = default;

    // Creates/activates a true extended virtual monitor with the requested resolution.
    virtual bool create(uint32_t width, uint32_t height, uint16_t fps) = 0;

    // Destroys/disconnects the virtual monitor cleanly.
    virtual void destroy() = 0;

    // Injects normalized pointer/touch input onto the virtual monitor.
    virtual void inject_input(const proto::InputEventMessage& event) = 0;

    virtual bool is_active() const = 0;
    virtual VirtualDisplayInfo info() const = 0;
};

}  // namespace mss::display
