#include "mss/core/logger.hpp"

#include <atomic>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <mutex>

namespace mss {

namespace {
std::atomic<int> g_log_level{static_cast<int>(LogLevel::Info)};
std::mutex g_log_mutex;

const char* level_to_string(LogLevel level) {
    switch (level) {
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        case LogLevel::Error: return "ERROR";
    }
    return "INFO ";
}
}  // namespace

void Logger::set_level(LogLevel level) {
    g_log_level.store(static_cast<int>(level), std::memory_order_relaxed);
}

LogLevel Logger::level() {
    return static_cast<LogLevel>(g_log_level.load(std::memory_order_relaxed));
}

void Logger::log(LogLevel level, std::string_view component, std::string_view message) {
    if (static_cast<int>(level) < g_log_level.load(std::memory_order_relaxed)) {
        return;
    }

    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_r(&t, &tm_buf);

    std::lock_guard<std::mutex> lock(g_log_mutex);
    std::ostream& out = (level >= LogLevel::Warn) ? std::cerr : std::cout;
    out << '[' << std::put_time(&tm_buf, "%H:%M:%S") << "] "
        << '[' << level_to_string(level) << "] "
        << '[' << component << "] "
        << message << '\n';
    out.flush();
}

}  // namespace mss
