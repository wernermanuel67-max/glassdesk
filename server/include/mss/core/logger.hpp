#pragma once

#include <string_view>

namespace mss {

enum class LogLevel {
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3,
};

class Logger {
public:
    static void set_level(LogLevel level);
    static LogLevel level();
    static void log(LogLevel level, std::string_view component, std::string_view message);
};

}  // namespace mss
