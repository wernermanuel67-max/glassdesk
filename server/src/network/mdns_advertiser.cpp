#include "mss/network/mdns_advertiser.hpp"

#include <avahi-client/client.h>
#include <avahi-client/publish.h>
#include <avahi-common/alternative.h>
#include <avahi-common/error.h>
#include <avahi-common/malloc.h>
#include <avahi-common/thread-watch.h>

#include <string>

#include "mss/core/logger.hpp"

namespace mss::net {

MdnsAdvertiser::~MdnsAdvertiser() {
    stop();
}

bool MdnsAdvertiser::start(const MdnsServiceInfo& info) {
    if (running_) {
        return true;
    }
    info_ = info;

    poll_ = avahi_threaded_poll_new();
    if (!poll_) {
        Logger::log(LogLevel::Warn, "mDNS", "avahi_threaded_poll_new fehlgeschlagen.");
        return false;
    }

    int err = 0;
    client_ = avahi_client_new(
        avahi_threaded_poll_get(poll_),
        AVAHI_CLIENT_NO_FAIL,
        reinterpret_cast<AvahiClientCallback>(&MdnsAdvertiser::client_callback),
        this,
        &err);

    if (!client_) {
        Logger::log(LogLevel::Warn, "mDNS",
                    "Avahi-Verbindung fehlgeschlagen (Discovery deaktiviert): " + std::string(avahi_strerror(err)));
        avahi_threaded_poll_free(poll_);
        poll_ = nullptr;
        return false;
    }

    if (avahi_threaded_poll_start(poll_) < 0) {
        Logger::log(LogLevel::Warn, "mDNS", "avahi_threaded_poll_start fehlgeschlagen.");
        avahi_client_free(client_);
        client_ = nullptr;
        avahi_threaded_poll_free(poll_);
        poll_ = nullptr;
        return false;
    }

    running_ = true;
    Logger::log(LogLevel::Info, "mDNS",
                "Veröffentliche _manuscreen._tcp als '" + info_.service_name + "' auf Port " +
                    std::to_string(info_.control_port));
    return true;
}

void MdnsAdvertiser::stop() {
    if (!running_) {
        return;
    }
    running_ = false;
    if (poll_) {
        avahi_threaded_poll_stop(poll_);
    }
    if (group_) {
        avahi_entry_group_free(group_);
        group_ = nullptr;
    }
    if (client_) {
        avahi_client_free(client_);
        client_ = nullptr;
    }
    if (poll_) {
        avahi_threaded_poll_free(poll_);
        poll_ = nullptr;
    }
    Logger::log(LogLevel::Info, "mDNS", "mDNS-Discovery gestoppt.");
}

void MdnsAdvertiser::client_callback(AvahiClient* c, int state, void* userdata) {
    auto* self = static_cast<MdnsAdvertiser*>(userdata);
    if (!self || !c) return;

    switch (static_cast<AvahiClientState>(state)) {
        case AVAHI_CLIENT_S_RUNNING:
            self->create_services(c);
            break;
        case AVAHI_CLIENT_S_COLLISION:
        case AVAHI_CLIENT_S_REGISTERING:
            if (self->group_) {
                avahi_entry_group_reset(self->group_);
            }
            break;
        case AVAHI_CLIENT_FAILURE:
            Logger::log(LogLevel::Warn, "mDNS",
                        "Avahi Client-Fehler: " + std::string(avahi_strerror(avahi_client_errno(c))));
            break;
        default:
            break;
    }
}

void MdnsAdvertiser::entry_group_callback(AvahiEntryGroup* g, int state, void* userdata) {
    auto* self = static_cast<MdnsAdvertiser*>(userdata);
    if (!self || !g) return;

    switch (static_cast<AvahiEntryGroupState>(state)) {
        case AVAHI_ENTRY_GROUP_ESTABLISHED:
            Logger::log(LogLevel::Info, "mDNS",
                        "Bonjour-Dienst aktiv: '" + self->info_.service_name + "._manuscreen._tcp'");
            break;
        case AVAHI_ENTRY_GROUP_COLLISION: {
            char* alt = avahi_alternative_service_name(self->info_.service_name.c_str());
            if (alt) {
                self->info_.service_name = alt;
                avahi_free(alt);
            }
            self->create_services(avahi_entry_group_get_client(g));
            break;
        }
        case AVAHI_ENTRY_GROUP_FAILURE:
            Logger::log(LogLevel::Warn, "mDNS",
                        "Entry-Group-Fehler: " +
                            std::string(avahi_strerror(avahi_client_errno(avahi_entry_group_get_client(g)))));
            break;
        default:
            break;
    }
}

void MdnsAdvertiser::create_services(AvahiClient* c) {
    if (!group_) {
        group_ = avahi_entry_group_new(
            c,
            reinterpret_cast<AvahiEntryGroupCallback>(&MdnsAdvertiser::entry_group_callback),
            this);
        if (!group_) {
            Logger::log(LogLevel::Warn, "mDNS", "avahi_entry_group_new fehlgeschlagen.");
            return;
        }
    }

    if (!avahi_entry_group_is_empty(group_)) {
        return;
    }

    const std::string txt_ver = "ver=1";
    const std::string txt_vport = "vport=" + std::to_string(info_.video_port);
    const std::string txt_res = "res=" + std::to_string(info_.width) + "x" + std::to_string(info_.height);
    const std::string txt_fps = "fps=" + std::to_string(info_.fps);
    const std::string txt_tls = std::string("tls=") + (info_.tls_enabled ? "1" : "0");
    const std::string txt_fp = "fp=" + info_.fingerprint;

    const int ret = avahi_entry_group_add_service(
        group_,
        AVAHI_IF_UNSPEC,
        AVAHI_PROTO_UNSPEC,
        static_cast<AvahiPublishFlags>(0),
        info_.service_name.c_str(),
        "_manuscreen._tcp",
        nullptr,
        nullptr,
        info_.control_port,
        txt_ver.c_str(),
        txt_vport.c_str(),
        txt_res.c_str(),
        txt_fps.c_str(),
        txt_tls.c_str(),
        txt_fp.c_str(),
        nullptr);

    if (ret < 0) {
        Logger::log(LogLevel::Warn, "mDNS",
                    "avahi_entry_group_add_service fehlgeschlagen: " + std::string(avahi_strerror(ret)));
        return;
    }

    if (const int commit_rc = avahi_entry_group_commit(group_); commit_rc < 0) {
        Logger::log(LogLevel::Warn, "mDNS",
                    "avahi_entry_group_commit fehlgeschlagen: " + std::string(avahi_strerror(commit_rc)));
    }
}

}  // namespace mss::net
