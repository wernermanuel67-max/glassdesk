#include "mss/display/linux_portal_display.hpp"

#include <sdbus-c++/sdbus-c++.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <vector>

#include "mss/core/logger.hpp"

namespace mss::display {

namespace {

constexpr const char* kPortalBus = "org.freedesktop.portal.Desktop";
constexpr const char* kPortalPath = "/org/freedesktop/portal/desktop";
constexpr const char* kRemoteDesktopIface = "org.freedesktop.portal.RemoteDesktop";
constexpr const char* kScreenCastIface = "org.freedesktop.portal.ScreenCast";
constexpr const char* kRequestIface = "org.freedesktop.portal.Request";
constexpr const char* kSessionIface = "org.freedesktop.portal.Session";

// Linux evdev button codes for RemoteDesktop.NotifyPointerButton
constexpr int32_t kBtnLeft = 0x110;
constexpr int32_t kBtnRight = 0x111;
constexpr int32_t kBtnMiddle = 0x112;

struct PortalResponse {
    bool received = false;
    uint32_t code = 2;
    std::map<std::string, sdbus::Variant> results;
};

std::string sanitize_sender(std::string sender) {
    if (!sender.empty() && sender[0] == ':') {
        sender.erase(0, 1);
    }
    std::replace(sender.begin(), sender.end(), '.', '_');
    return sender;
}

std::string make_token(const std::string& prefix) {
    static std::atomic<uint64_t> counter{1};
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return prefix + "_" + std::to_string(now & 0xFFFFF) + "_" + std::to_string(counter.fetch_add(1));
}

PortalResponse call_portal_request(
    sdbus::IConnection& conn,
    const std::string& expected_req_path,
    const std::function<void()>& invoke_fn,
    std::chrono::seconds timeout = std::chrono::seconds(60)) {

    PortalResponse resp;
    std::mutex mtx;
    std::condition_variable cv;

    auto req_proxy = sdbus::createProxy(conn, sdbus::ServiceName{kPortalBus}, sdbus::ObjectPath{expected_req_path});
    req_proxy->uponSignal(sdbus::SignalName{"Response"})
        .onInterface(sdbus::InterfaceName{kRequestIface})
        .call([&](uint32_t response_code, const std::map<std::string, sdbus::Variant>& results) {
            std::lock_guard<std::mutex> lock(mtx);
            resp.code = response_code;
            resp.results = results;
            resp.received = true;
            cv.notify_one();
        });

    invoke_fn();

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        {
            std::lock_guard<std::mutex> lock(mtx);
            if (resp.received) {
                break;
            }
        }
        conn.processPendingEvent();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    return resp;
}

}  // namespace

LinuxPortalDisplay::LinuxPortalDisplay() = default;

LinuxPortalDisplay::~LinuxPortalDisplay() {
    destroy();
}

std::filesystem::path LinuxPortalDisplay::token_file_path() const {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        return std::filesystem::path(xdg) / "manu-second-screen" / "portal_restore_token";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / ".config" / "manu-second-screen" / "portal_restore_token";
    }
    return std::filesystem::temp_directory_path() / "mss_portal_restore_token";
}

std::string LinuxPortalDisplay::load_restore_token() const {
    std::ifstream in(token_file_path());
    std::string token;
    if (in) {
        std::getline(in, token);
    }
    return token;
}

void LinuxPortalDisplay::save_restore_token(const std::string& token) const {
    if (token.empty()) return;
    const auto path = token_file_path();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    if (out) {
        out << token;
    }
}

bool LinuxPortalDisplay::create(uint32_t width, uint32_t height, uint16_t fps) {
    destroy();

    try {
        connection_ = sdbus::createSessionBusConnection();
        portal_proxy_ = sdbus::createProxy(*connection_, sdbus::ServiceName{kPortalBus}, sdbus::ObjectPath{kPortalPath});
        const std::string sender = sanitize_sender(connection_->getUniqueName());

        // 1. RemoteDesktop.CreateSession
        const std::string create_tok = make_token("create");
        const std::string session_tok = make_token("sess");
        const std::string create_req_path = "/org/freedesktop/portal/desktop/request/" + sender + "/" + create_tok;

        auto create_resp = call_portal_request(*connection_, create_req_path, [&]() {
            std::map<std::string, sdbus::Variant> opts;
            opts["handle_token"] = sdbus::Variant(create_tok);
            opts["session_handle_token"] = sdbus::Variant(session_tok);
            sdbus::ObjectPath req_handle;
            portal_proxy_->callMethod("CreateSession")
                .onInterface(kRemoteDesktopIface)
                .withArguments(opts)
                .storeResultsTo(req_handle);
        });

        if (!create_resp.received || create_resp.code != 0) {
            Logger::log(LogLevel::Error, "LinuxDisplay", "Portal CreateSession abgelehnt oder fehlgeschlagen.");
            destroy();
            return false;
        }

        const auto it_sess = create_resp.results.find("session_handle");
        if (it_sess == create_resp.results.end()) {
            Logger::log(LogLevel::Error, "LinuxDisplay", "Portal lieferte kein session_handle.");
            destroy();
            return false;
        }
        session_handle_ = it_sess->second.get<std::string>();

        // 2. RemoteDesktop.SelectDevices (Keyboard=1 | Pointer=2 | Touchscreen=4 => 7)
        // Note: xdg-desktop-portal-gnome rejects persist_mode on RemoteDesktop sessions.
        const std::string dev_tok = make_token("dev");
        const std::string dev_req_path = "/org/freedesktop/portal/desktop/request/" + sender + "/" + dev_tok;

        auto dev_resp = call_portal_request(*connection_, dev_req_path, [&]() {
            std::map<std::string, sdbus::Variant> opts;
            opts["handle_token"] = sdbus::Variant(dev_tok);
            opts["types"] = sdbus::Variant(static_cast<uint32_t>(1 | 2 | 4));
            sdbus::ObjectPath req_handle;
            portal_proxy_->callMethod("SelectDevices")
                .onInterface(kRemoteDesktopIface)
                .withArguments(sdbus::ObjectPath{session_handle_}, opts)
                .storeResultsTo(req_handle);
        });

        if (!dev_resp.received || dev_resp.code != 0) {
            Logger::log(LogLevel::Error, "LinuxDisplay", "Portal SelectDevices fehlgeschlagen.");
            destroy();
            return false;
        }

        // 3. ScreenCast.SelectSources (VIRTUAL = 4 -> echter erweiterter virtueller Monitor!)
        const std::string src_tok = make_token("src");
        const std::string src_req_path = "/org/freedesktop/portal/desktop/request/" + sender + "/" + src_tok;

        auto src_resp = call_portal_request(*connection_, src_req_path, [&]() {
            std::map<std::string, sdbus::Variant> opts;
            opts["handle_token"] = sdbus::Variant(src_tok);
            opts["types"] = sdbus::Variant(static_cast<uint32_t>(4));        // 4 = VIRTUAL
            opts["multiple"] = sdbus::Variant(false);
            opts["cursor_mode"] = sdbus::Variant(static_cast<uint32_t>(2));  // 2 = Embedded cursor
            sdbus::ObjectPath req_handle;
            portal_proxy_->callMethod("SelectSources")
                .onInterface(kScreenCastIface)
                .withArguments(sdbus::ObjectPath{session_handle_}, opts)
                .storeResultsTo(req_handle);
        });

        if (!src_resp.received || src_resp.code != 0) {
            Logger::log(LogLevel::Error, "LinuxDisplay", "Portal SelectSources(VIRTUAL) fehlgeschlagen.");
            destroy();
            return false;
        }

        // 4. RemoteDesktop.Start (zeigt beim ersten Mal den GNOME-Freigabedialog)
        Logger::log(LogLevel::Info, "LinuxDisplay",
                    "Starte virtuellen GNOME-Monitor (falls ein Dialog erscheint, bitte bestätigen)...");
        const std::string start_tok = make_token("start");
        const std::string start_req_path = "/org/freedesktop/portal/desktop/request/" + sender + "/" + start_tok;

        auto start_resp = call_portal_request(*connection_, start_req_path, [&]() {
            std::map<std::string, sdbus::Variant> opts;
            opts["handle_token"] = sdbus::Variant(start_tok);
            sdbus::ObjectPath req_handle;
            portal_proxy_->callMethod("Start")
                .onInterface(kRemoteDesktopIface)
                .withArguments(sdbus::ObjectPath{session_handle_}, std::string{}, opts)
                .storeResultsTo(req_handle);
        });

        if (!start_resp.received || start_resp.code != 0) {
            Logger::log(LogLevel::Error, "LinuxDisplay",
                        "Portal Start abgelehnt/Timeout (Code=" + std::to_string(start_resp.code) + ").");
            destroy();
            return false;
        }

        if (const auto it_tok = start_resp.results.find("restore_token"); it_tok != start_resp.results.end()) {
            save_restore_token(it_tok->second.get<std::string>());
        }

        const auto it_streams = start_resp.results.find("streams");
        if (it_streams == start_resp.results.end()) {
            Logger::log(LogLevel::Error, "LinuxDisplay", "Portal lieferte keine PipeWire-Streams.");
            destroy();
            return false;
        }

        using StreamEntry = sdbus::Struct<uint32_t, std::map<std::string, sdbus::Variant>>;
        const auto streams = it_streams->second.get<std::vector<StreamEntry>>();
        if (streams.empty()) {
            Logger::log(LogLevel::Error, "LinuxDisplay", "Stream-Liste vom Portal ist leer.");
            destroy();
            return false;
        }
        const uint32_t node_id = std::get<0>(streams.front());

        // 5. ScreenCast.OpenPipeWireRemote
        sdbus::UnixFd pw_unix_fd;
        std::map<std::string, sdbus::Variant> empty_opts;
        portal_proxy_->callMethod("OpenPipeWireRemote")
            .onInterface(kScreenCastIface)
            .withArguments(sdbus::ObjectPath{session_handle_}, empty_opts)
            .storeResultsTo(pw_unix_fd);

        const int dup_fd = ::dup(pw_unix_fd.get());
        if (dup_fd < 0) {
            Logger::log(LogLevel::Error, "LinuxDisplay", "dup(pipewire_fd) fehlgeschlagen.");
            destroy();
            return false;
        }

        info_.width = width;
        info_.height = height;
        info_.fps = fps;
        info_.pipewire_node_id = node_id;
        info_.pipewire_fd = dup_fd;
        active_ = true;

        std::ostringstream oss;
        oss << "Virtueller GNOME-Monitor aktiv! PipeWire Node=" << node_id
            << " (" << width << "x" << height << " @ " << fps << " FPS)";
        Logger::log(LogLevel::Info, "LinuxDisplay", oss.str());
        return true;

    } catch (const sdbus::Error& e) {
        Logger::log(LogLevel::Error, "LinuxDisplay",
                    "D-Bus Fehler: " + std::string(e.getName()) + " – " + e.getMessage());
        destroy();
        return false;
    }
}

void LinuxPortalDisplay::destroy() {
    active_ = false;
    if (info_.pipewire_fd >= 0) {
        ::close(info_.pipewire_fd);
        info_.pipewire_fd = -1;
    }
    if (connection_ && !session_handle_.empty()) {
        try {
            auto sess_proxy = sdbus::createProxy(
                *connection_, sdbus::ServiceName{kPortalBus}, sdbus::ObjectPath{session_handle_});
            sess_proxy->callMethod("Close").onInterface(kSessionIface);
        } catch (...) {
        }
    }
    session_handle_.clear();
    portal_proxy_.reset();
    connection_.reset();
    info_ = {};
}

void LinuxPortalDisplay::inject_input(const proto::InputEventMessage& event) {
    if (!active_ || !portal_proxy_ || session_handle_.empty()) {
        return;
    }

    const double x = (static_cast<double>(event.x_norm) / 65535.0) * static_cast<double>(info_.width);
    const double y = (static_cast<double>(event.y_norm) / 65535.0) * static_cast<double>(info_.height);
    std::map<std::string, sdbus::Variant> opts;

    auto map_button = [](uint8_t btn) -> int32_t {
        if (btn == 2) return kBtnRight;
        if (btn == 3) return kBtnMiddle;
        return kBtnLeft;
    };

    try {
        switch (event.type) {
            case proto::InputEventType::PointerMove:
                portal_proxy_->callMethod("NotifyPointerMotionAbsolute")
                    .onInterface(kRemoteDesktopIface)
                    .withArguments(sdbus::ObjectPath{session_handle_}, opts, info_.pipewire_node_id, x, y);
                break;

            case proto::InputEventType::PointerDown:
                portal_proxy_->callMethod("NotifyPointerMotionAbsolute")
                    .onInterface(kRemoteDesktopIface)
                    .withArguments(sdbus::ObjectPath{session_handle_}, opts, info_.pipewire_node_id, x, y);
                portal_proxy_->callMethod("NotifyPointerButton")
                    .onInterface(kRemoteDesktopIface)
                    .withArguments(sdbus::ObjectPath{session_handle_}, opts, map_button(event.button),
                                   static_cast<uint32_t>(1));
                break;

            case proto::InputEventType::PointerUp:
                portal_proxy_->callMethod("NotifyPointerButton")
                    .onInterface(kRemoteDesktopIface)
                    .withArguments(sdbus::ObjectPath{session_handle_}, opts, map_button(event.button),
                                   static_cast<uint32_t>(0));
                break;

            case proto::InputEventType::Scroll:
                if (event.scroll_dy != 0) {
                    portal_proxy_->callMethod("NotifyPointerAxisDiscrete")
                        .onInterface(kRemoteDesktopIface)
                        .withArguments(sdbus::ObjectPath{session_handle_}, opts, static_cast<uint32_t>(0),
                                       static_cast<int32_t>(event.scroll_dy));
                }
                if (event.scroll_dx != 0) {
                    portal_proxy_->callMethod("NotifyPointerAxisDiscrete")
                        .onInterface(kRemoteDesktopIface)
                        .withArguments(sdbus::ObjectPath{session_handle_}, opts, static_cast<uint32_t>(1),
                                       static_cast<int32_t>(event.scroll_dx));
                }
                break;

            case proto::InputEventType::KeyDown:
                if (event.keysym != 0) {
                    portal_proxy_->callMethod("NotifyKeyboardKeysym")
                        .onInterface(kRemoteDesktopIface)
                        .withArguments(sdbus::ObjectPath{session_handle_}, opts, static_cast<int32_t>(event.keysym),
                                       static_cast<uint32_t>(1));
                }
                break;

            case proto::InputEventType::KeyUp:
                if (event.keysym != 0) {
                    portal_proxy_->callMethod("NotifyKeyboardKeysym")
                        .onInterface(kRemoteDesktopIface)
                        .withArguments(sdbus::ObjectPath{session_handle_}, opts, static_cast<int32_t>(event.keysym),
                                       static_cast<uint32_t>(0));
                }
                break;
        }
    } catch (const sdbus::Error& e) {
        Logger::log(LogLevel::Debug, "LinuxDisplay", "Input-Injektion fehlgeschlagen: " + std::string(e.getMessage()));
    }
}

}  // namespace mss::display
