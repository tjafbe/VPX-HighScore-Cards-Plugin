#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace hsc {

enum class LogLevel {
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3
};

using ExternalLogSink = std::function<void(LogLevel level, const char* message)>;

class Logger {
public:
    static Logger& Instance();

    void Initialize(const std::filesystem::path& log_file_path, size_t max_bytes = 2 * 1024 * 1024);
    void SetExternalSink(ExternalLogSink sink);
    void Shutdown();

    void Log(LogLevel level, std::string_view message);
    void Debug(std::string_view message) { Log(LogLevel::Debug, message); }
    void Info(std::string_view message) { Log(LogLevel::Info, message); }
    void Warn(std::string_view message) { Log(LogLevel::Warn, message); }
    void Error(std::string_view message) { Log(LogLevel::Error, message); }

private:
    Logger() = default;
    void RotateIfNeededLocked();

    std::filesystem::path log_path_;
    size_t max_bytes_ = 2 * 1024 * 1024;
    ExternalLogSink external_sink_;
};

} // namespace hsc
