#pragma once

#include <cstdarg>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include <stdio.h>

// Logger aplikasi: file log (append) + ring buffer untuk layar Log.
// Secret terdaftar selalu di-redact sebelum ditulis/ditampilkan, dan
// pola token bot Telegram (angka:token panjang) juga di-redact generik.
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

// Instance global aplikasi.
Logger& GetLogger();

}  // namespace litch::app
