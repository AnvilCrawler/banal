#include <banal/core/Logging.hpp>
#include <cstdio>
#include <chrono>
#include <ctime>

namespace banal {

Logger& Logger::Get() {
    static Logger instance;
    return instance;
}

const char* Logger::ToString(LogLevel level) {
    switch (level) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        case LogLevel::Error: return "ERROR";
        default:              return "?????";
    }
}

void Logger::Log(LogLevel level, const std::string& message) {
    if (static_cast<int>(level) < static_cast<int>(m_level)) return;

    auto now = std::chrono::system_clock::now();
    auto time_t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &time_t);
#else
    localtime_r(&time_t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm);

    std::string line = std::string("[") + buf + "] [" + ToString(level) + "] " + message;

    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_sink) {
        m_sink(level, line);
    } else {
        FILE* out = (level == LogLevel::Error) ? stderr : stdout;
        std::fputs(line.c_str(), out);
        std::fputc('\n', out);
    }
}

namespace {
Logger& g_logger = Logger::Get();
} // namespace

void bs_trace(const std::string& msg) { g_logger.Trace(msg); }
void bs_debug(const std::string& msg) { g_logger.Debug(msg); }
void bs_info(const std::string& msg) { g_logger.Info(msg); }
void bs_warn(const std::string& msg) { g_logger.Warn(msg); }
void bs_error(const std::string& msg) { g_logger.Error(msg); }

} // namespace banal
