#pragma once

#include <cstdint>
#include <string>

struct AvahiThreadedPoll;
struct AvahiClient;
struct AvahiEntryGroup;

namespace mss::net {

struct MdnsServiceInfo {
    std::string service_name = "Manu-PC";
    uint16_t control_port = 48200;
    uint16_t video_port = 48201;
    uint16_t width = 1620;
    uint16_t height = 1215;
    uint16_t fps = 60;
    bool tls_enabled = true;
    std::string fingerprint;
};

class MdnsAdvertiser {
public:
    MdnsAdvertiser() = default;
    ~MdnsAdvertiser();

    MdnsAdvertiser(const MdnsAdvertiser&) = delete;
    MdnsAdvertiser& operator=(const MdnsAdvertiser&) = delete;

    // Publishes _manuscreen._tcp via Avahi. Returns false if Avahi daemon is unreachable.
    bool start(const MdnsServiceInfo& info);
    void stop();
    bool is_running() const { return running_; }

private:
    static void client_callback(AvahiClient* c, int state, void* userdata);
    static void entry_group_callback(AvahiEntryGroup* g, int state, void* userdata);
    void create_services(AvahiClient* c);

    MdnsServiceInfo info_;
    AvahiThreadedPoll* poll_ = nullptr;
    AvahiClient* client_ = nullptr;
    AvahiEntryGroup* group_ = nullptr;
    bool running_ = false;
};

}  // namespace mss::net
