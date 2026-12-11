#pragma once

#include <cstdarg>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include <stdio.h>

// App logger: log file (append) + ring buffer for the Log screen.
// Registered secrets are always redacted before writing/display, and
// the Telegram bot token shape (digits:long-token) is also redacted generically.
namespace litch::app {

class Logger {
public:
    bool Init(const std::string& logFilePath);
    void SetSecret(const std::string& secret);

    void Info(const char* fmt, ...);
    void Warn(const char* fmt, ...);
    void Error(const char* fmt, ...);

    std::vector<std::string> LastLines(size_t maxLines) const;
    std::string Redact(const std::string& s) const;

private:
    void Emit(const char* level, const char* fmt, va_list ap);

    FILE* file_ = nullptr;
    mutable std::mutex mutex_;
    std::deque<std::string> ring_;
    std::vector<std::string> secrets_;
};

// Global application instance.
Logger& GetLogger();

}  // namespace litch::app
