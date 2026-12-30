#pragma once
// banal/core/Logging.hpp — leveled logger (console + optional sink).
// Spec 03 (logging). No external deps so the core builds standalone.
#include <banal/core/Base.hpp>
#include <string>
#include <functional>
#include <mutex>

namespace banal {

enum class LogLevel { Trace = 0, Debug, Info, Warn, Error, Count };

// Human-readable name for a log level (used by the RPC logs.get command).
inline const char* LogLevelToString(LogLevel level) {
    switch (level) {
        case LogLevel::Trace: return "trace";
        case LogLevel::Debug: return "debug";
        case LogLevel::Info: return "info";
        case LogLevel::Warn: return "warn";
        case LogLevel::Error: return "error";
        case LogLevel::Count: return "count";
    }
    return "unknown";
}

class Logger {
public:
    static Logger& Get();

    void SetLevel(LogLevel level) { m_level = level; }
    LogLevel GetLevel() const { return m_level; }

    // Read the current sink (used to restore it after temporarily swapping,
    // e.g. the RPC log capture). Returns an empty function if none is set.
    std::function<void(LogLevel, const std::string&)> GetSink() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_sink;
    }

    // Route a formatted message elsewhere (e.g. to a file, the RPC log sink,
    // or the null backend used by tests).
    void SetSink(std::function<void(LogLevel, const std::string&)> sink) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_sink = std::move(sink);
    }

    void Log(LogLevel level, const std::string& message);
    void Trace(const std::string& message) { Log(LogLevel::Trace, message); }
    void Debug(const std::string& message) { Log(LogLevel::Debug, message); }
    void Info(const std::string& message) { Log(LogLevel::Info, message); }
    void Warn(const std::string& message) { Log(LogLevel::Warn, message); }
    void Error(const std::string& message) { Log(LogLevel::Error, message); }

    static const char* ToString(LogLevel level);

private:
    Logger() = default;
    LogLevel m_level = LogLevel::Info;
    mutable std::mutex m_mutex;
    std::function<void(LogLevel, const std::string&)> m_sink;
};

} // namespace banal

// Convenience free-function wrappers used throughout the engine.
namespace banal {
void bs_trace(const std::string& msg);
void bs_debug(const std::string& msg);
void bs_info(const std::string& msg);
void bs_warn(const std::string& msg);
void bs_error(const std::string& msg);
} // namespace banal
