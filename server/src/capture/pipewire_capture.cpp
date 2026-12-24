#include "mss/capture/pipewire_capture.hpp"

#include <pipewire/pipewire.h>
#include <spa/buffer/meta.h>
#include <spa/param/video/format-utils.h>
#include <spa/pod/builder.h>
#include <unistd.h>

#include <cstring>
#include <sstream>

#include "mss/core/logger.hpp"
#include "mss/network/protocol.hpp"

namespace mss::capture {

namespace {

void on_stream_param_changed(void* userdata, uint32_t id, const struct spa_pod* param) {
    if (auto* self = static_cast<PipeWireCapture*>(userdata)) {
        self->handle_param_changed(id, param);
    }
}

void on_stream_process(void* userdata) {
    if (auto* self = static_cast<PipeWireCapture*>(userdata)) {
        self->handle_process();
    }
}

void on_stream_state_changed(void*, enum pw_stream_state old_state, enum pw_stream_state state, const char* err) {
    std::ostringstream oss;
    oss << "PipeWire Stream-Status: " << pw_stream_state_as_string(old_state)
        << " -> " << pw_stream_state_as_string(state);
    if (err) {
        oss << " (" << err << ")";
    }
    Logger::log(LogLevel::Info, "PipeWire", oss.str());
}

const pw_stream_events kStreamEvents = {
    .version = PW_VERSION_STREAM_EVENTS,
    .destroy = nullptr,
    .state_changed = on_stream_state_changed,
    .control_info = nullptr,
    .io_changed = nullptr,
    .param_changed = on_stream_param_changed,
    .add_buffer = nullptr,
    .remove_buffer = nullptr,
    .process = on_stream_process,
    .drained = nullptr,
    .command = nullptr,
    .trigger_done = nullptr,
};

}  // namespace

PipeWireCapture::PipeWireCapture(int pipewire_fd, uint32_t node_id, uint32_t width, uint32_t height, uint16_t fps)
    : pipewire_fd_(::dup(pipewire_fd)),
      node_id_(node_id),
      req_width_(width),
      req_height_(height),
      req_fps_(fps > 0 ? fps : 60) {}

PipeWireCapture::~PipeWireCapture() {
    stop();
    if (pipewire_fd_ >= 0) {
        ::close(pipewire_fd_);
        pipewire_fd_ = -1;
    }
}

bool PipeWireCapture::start(FrameCallback callback) {
    if (running_.load()) {
        return true;
    }
    if (pipewire_fd_ < 0) {
        Logger::log(LogLevel::Error, "PipeWire", "Ungültiger PipeWire-Dateideskriptor.");
        return false;
    }

    callback_ = std::move(callback);
    pw_init(nullptr, nullptr);

    loop_ = pw_thread_loop_new("mss-pipewire", nullptr);
    if (!loop_) {
        Logger::log(LogLevel::Error, "PipeWire", "pw_thread_loop_new fehlgeschlagen.");
        return false;
    }

    pw_thread_loop_lock(loop_);

    context_ = pw_context_new(pw_thread_loop_get_loop(loop_), nullptr, 0);
    if (!context_) {
        pw_thread_loop_unlock(loop_);
        stop();
        return false;
    }

    // pw_context_connect_fd takes ownership of the passed fd
    const int connect_fd = ::dup(pipewire_fd_);
    core_ = pw_context_connect_fd(context_, connect_fd, nullptr, 0);
    if (!core_) {
        ::close(connect_fd);
        Logger::log(LogLevel::Error, "PipeWire", "pw_context_connect_fd fehlgeschlagen.");
        pw_thread_loop_unlock(loop_);
        stop();
        return false;
    }

    pw_properties* props = pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Video",
        PW_KEY_MEDIA_CATEGORY, "Capture",
        PW_KEY_MEDIA_ROLE, "Screen",
        nullptr);

    stream_ = pw_stream_new(core_, "manu-second-screen-capture", props);
    if (!stream_) {
        Logger::log(LogLevel::Error, "PipeWire", "pw_stream_new fehlgeschlagen.");
        pw_thread_loop_unlock(loop_);
        stop();
        return false;
    }

    stream_listener_ = new spa_hook{};
    pw_stream_add_listener(stream_, stream_listener_, &kStreamEvents, this);

    // Negotiate exact virtual monitor resolution & variable framerate (0/1 min is REQUIRED by GNOME Mutter!)
    uint8_t pod_buf[1024]{};
    spa_pod_builder b = SPA_POD_BUILDER_INIT(pod_buf, sizeof(pod_buf));
    spa_rectangle def_size = SPA_RECTANGLE(req_width_, req_height_);
    spa_rectangle min_size = SPA_RECTANGLE(320, 240);
    spa_rectangle max_size = SPA_RECTANGLE(4096, 4096);
    spa_fraction def_fps = SPA_FRACTION(req_fps_, 1);
    spa_fraction min_fps = SPA_FRACTION(0, 1);
    spa_fraction max_fps = SPA_FRACTION(120, 1);

    const spa_pod* params[1];
    params[0] = reinterpret_cast<const spa_pod*>(spa_pod_builder_add_object(
        &b,
        SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
        SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
        SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
        SPA_FORMAT_VIDEO_format, SPA_POD_CHOICE_ENUM_Id(
            5,
            SPA_VIDEO_FORMAT_BGRx,
            SPA_VIDEO_FORMAT_BGRx,
            SPA_VIDEO_FORMAT_BGRA,
            SPA_VIDEO_FORMAT_RGBx,
            SPA_VIDEO_FORMAT_RGBA),
        SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&def_size, &min_size, &max_size),
        SPA_FORMAT_VIDEO_framerate, SPA_POD_CHOICE_RANGE_Fraction(&def_fps, &min_fps, &max_fps),
        SPA_FORMAT_VIDEO_maxFramerate, SPA_POD_CHOICE_RANGE_Fraction(&def_fps, &min_fps, &max_fps)));

    const int rc = pw_stream_connect(
        stream_,
        PW_DIRECTION_INPUT,
        node_id_,
        static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS),
        params,
        1);

    if (rc < 0) {
        Logger::log(LogLevel::Error, "PipeWire", "pw_stream_connect fehlgeschlagen.");
        pw_thread_loop_unlock(loop_);
        stop();
        return false;
    }

    running_.store(true);
    pw_thread_loop_unlock(loop_);

    if (pw_thread_loop_start(loop_) < 0) {
        Logger::log(LogLevel::Error, "PipeWire", "pw_thread_loop_start fehlgeschlagen.");
        stop();
        return false;
    }

    return true;
}

void PipeWireCapture::stop() {
    running_.store(false);
    if (loop_) {
        pw_thread_loop_stop(loop_);
    }
    if (stream_) {
        pw_stream_destroy(stream_);
        stream_ = nullptr;
    }
    delete stream_listener_;
    stream_listener_ = nullptr;
    if (core_) {
        pw_core_disconnect(core_);
        core_ = nullptr;
    }
    if (context_) {
        pw_context_destroy(context_);
        context_ = nullptr;
    }
    if (loop_) {
        pw_thread_loop_destroy(loop_);
        loop_ = nullptr;
    }
}

void PipeWireCapture::handle_param_changed(uint32_t id, const void* param) {
    if (!param || id != SPA_PARAM_Format) {
        return;
    }
    spa_video_info_raw info{};
    if (spa_format_video_raw_parse(static_cast<const spa_pod*>(param), &info) < 0) {
        return;
    }

    actual_width_ = info.size.width;
    actual_height_ = info.size.height;
    pixel_format_ = (info.format == SPA_VIDEO_FORMAT_RGBA || info.format == SPA_VIDEO_FORMAT_RGBx)
                        ? PixelFormat::RGBA
                        : PixelFormat::BGRA;

    std::ostringstream oss;
    oss << "PipeWire Format ausgehandelt: " << actual_width_ << "x" << actual_height_;
    Logger::log(LogLevel::Info, "PipeWire", oss.str());

    // Tell PipeWire we want CPU-mappable MemFd / MemPtr buffers + Cursor metadata
    uint8_t buf_pod[512]{};
    spa_pod_builder b = SPA_POD_BUILDER_INIT(buf_pod, sizeof(buf_pod));
    const spa_pod* params[2];
    params[0] = reinterpret_cast<const spa_pod*>(spa_pod_builder_add_object(
        &b,
        SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
        SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int((1 << SPA_DATA_MemFd) | (1 << SPA_DATA_MemPtr))));
    params[1] = reinterpret_cast<const spa_pod*>(spa_pod_builder_add_object(
        &b,
        SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
        SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Cursor),
        SPA_PARAM_META_size, SPA_POD_CHOICE_RANGE_Int(
            static_cast<int32_t>(sizeof(spa_meta_cursor)),
            static_cast<int32_t>(sizeof(spa_meta_cursor)),
            static_cast<int32_t>(sizeof(spa_meta_cursor) + 64 * 64 * 4))));
    pw_stream_update_params(stream_, params, 2);
}

void PipeWireCapture::handle_process() {
    if (!running_.load() || !stream_) {
        return;
    }

    pw_buffer* b = pw_stream_dequeue_buffer(stream_);
    if (!b) {
        return;
    }

    spa_buffer* buf = b->buffer;
    if (buf && buf->n_datas > 0 && buf->datas[0].data != nullptr && actual_width_ > 0 && actual_height_ > 0) {
        const auto& d = buf->datas[0];
        const uint32_t stride = d.chunk->stride > 0 ? static_cast<uint32_t>(d.chunk->stride) : actual_width_ * 4;
        const size_t total_bytes = static_cast<size_t>(stride) * actual_height_;

        if (d.chunk->size >= total_bytes) {
            RawFrame frame;
            frame.width = actual_width_;
            frame.height = actual_height_;
            frame.stride = stride;
            frame.format = pixel_format_;
            frame.pts_us = proto::steady_now_us();

            if (auto* mc = static_cast<spa_meta_cursor*>(
                    spa_buffer_find_meta_data(buf, SPA_META_Cursor, sizeof(spa_meta_cursor)))) {
                frame.cursor_present = spa_meta_cursor_is_valid(mc);
                frame.cursor_at_top = frame.cursor_present && mc->position.y >= 0 && mc->position.y <= 56;
            }

            // Zero-copy view directly into PipeWire's mapped buffer (saves ~8 MB memcpy per frame!)
            frame.external_ptr = static_cast<const uint8_t*>(d.data) + d.chunk->offset;

            if (callback_) {
                callback_(frame);
            }
        }
    }

    pw_stream_queue_buffer(stream_, b);
}

}  // namespace mss::capture
