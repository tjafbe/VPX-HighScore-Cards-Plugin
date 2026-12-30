#include "hsc/logger.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>

namespace hsc {

namespace {
std::mutex g_log_mutex;

const char* LevelToTag(LogLevel level) {
    switch (level) {
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        case LogLevel::Error: return "ERROR";
    }
    return "INFO ";
}

std::string CurrentTimestamp() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
    const std::time_t tt = system_clock::to_time_t(now);
    std::tm tm_local{};
#ifdef _WIN32
    localtime_s(&tm_local, &tt);
#else
    localtime_r(&tt, &tm_local);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tm_local, "%Y-%m-%d %H:%M:%S")
        << '.' << std::setw(3) << std::setfill('0') << ms.count();
    return oss.str();
}
} // namespace

Logger& Logger::Instance() {
    static Logger instance;
    return instance;
}

void Logger::Initialize(const std::filesystem::path& log_file_path, size_t max_bytes) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    log_path_ = log_file_path;
    max_bytes_ = max_bytes > 0 ? max_bytes : (2 * 1024 * 1024);
    if (!log_path_.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(log_path_.parent_path(), ec);
    }
}

void Logger::SetExternalSink(ExternalLogSink sink) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    external_sink_ = std::move(sink);
}

void Logger::Shutdown() {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    external_sink_ = nullptr;
}

void Logger::RotateIfNeededLocked() {
    if (log_path_.empty()) {
        return;
    }
    std::error_code ec;
    const auto sz = std::filesystem::file_size(log_path_, ec);
    if (ec || sz < max_bytes_) {
        return;
    }
    std::filesystem::path backup = log_path_;
    backup += L".1";
    std::filesystem::remove(backup, ec);
    std::filesystem::rename(log_path_, backup, ec);
}

void Logger::Log(LogLevel level, std::string_view message) {
    ExternalLogSink sink_copy;
    std::string msg_str(message);

    {
        std::lock_guard<std::mutex> lock(g_log_mutex);
        sink_copy = external_sink_;
        if (!log_path_.empty()) {
            RotateIfNeededLocked();
            std::ofstream ofs(log_path_, std::ios::out | std::ios::app);
            if (ofs) {
                ofs << '[' << CurrentTimestamp() << "] [" << LevelToTag(level) << "] " << msg_str << '\n';
                ofs.flush();
            }
        }
    }

    if (sink_copy) {
        sink_copy(level, msg_str.c_str());
    }
}

} // namespace hsc
