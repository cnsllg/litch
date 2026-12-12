#include "app/logger.h"

#include <cstdarg>
#include <cstring>

namespace litch::app {
namespace {

constexpr size_t kRingCapacity = 200;

bool IsTokenChar(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
}

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

}  // namespace

Logger& GetLogger() {
    static Logger logger;
    return logger;
}

bool Logger::Init(const std::string& logFilePath) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_) return true;
    file_ = fopen(logFilePath.c_str(), "a");
    return file_ != nullptr;
}

void Logger::SetSecret(const std::string& secret) {
    if (secret.size() < 4) return;
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& s : secrets_) {
        if (s == secret) return;
    }
    secrets_.push_back(secret);
}

std::string Logger::Redact(const std::string& s) const {
    std::string out = s;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& secret : secrets_) {
            size_t pos = 0;
            while ((pos = out.find(secret, pos)) != std::string::npos) {
                out.replace(pos, secret.size(), "***");
                pos += 3;
            }
        }
    }
    // Generic bot-token pattern redaction: 8-11 digits ':' 30+ token chars.
    std::string result;
    result.reserve(out.size());
    size_t i = 0;
    while (i < out.size()) {
        size_t j = i;
        while (j < out.size() && IsDigit(out[j])) ++j;
        size_t ndigits = j - i;
        bool matched = false;
        if (ndigits >= 8 && ndigits <= 11 && j < out.size() && out[j] == ':') {
            size_t k = j + 1;
            while (k < out.size() && IsTokenChar(out[k])) ++k;
            if (k - (j + 1) >= 30) {
                result += "***";
                i = k;
                matched = true;
            }
        }
        if (!matched) {
            result += out[i];
            ++i;
        }
    }
    return result;
}

void Logger::Emit(const char* level, const char* fmt, va_list ap) {
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    std::string line = std::string("[") + level + "] " + Redact(buf);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ring_.push_back(line);
        while (ring_.size() > kRingCapacity) ring_.pop_front();
        if (file_) {
            fputs(line.c_str(), file_);
            fputc('\n', file_);
            fflush(file_);
        }
    }
    printf("%s\n", line.c_str());
}

void Logger::Info(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Emit("INFO", fmt, ap);
    va_end(ap);
}

void Logger::Warn(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Emit("WARN", fmt, ap);
    va_end(ap);
}

void Logger::Error(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Emit("ERROR", fmt, ap);
    va_end(ap);
}

std::vector<std::string> Logger::LastLines(size_t maxLines) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> out;
    size_t begin = ring_.size() > maxLines ? ring_.size() - maxLines : 0;
    for (size_t i = begin; i < ring_.size(); ++i) out.push_back(ring_[i]);
    return out;
}

}  // namespace litch::app
