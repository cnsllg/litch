#pragma once

#include <memory>
#include <string>

// Wrapper libaria2 (pola thread dm.cpp OrbisWeb, Spike S1):
// thread sendiri menjalankan aria2::run(RUN_ONCE); thread lain hanya
// mengirim command dan membaca snapshot. Tanpa save-session/input-file:
// resume ditangani download_manager lewat job_db + file kontrol .aria2
// (jalur session aria2 terbukti tidak andal di PS4 — lihat net_compat).
namespace litch::download {

struct EngineSnapshot {
    bool ready = false;
    bool failed = false;
    int active = 0;
    int waiting = 0;
    int stopped = 0;
};

class Aria2Engine {
public:
    Aria2Engine();
    ~Aria2Engine();

    bool Start(const std::string& downloadDir, const std::string& caCertPath,
               const std::string& logFilePath, int maxConcurrent, int split);
    void Stop();  // shutdown(force) + flush control file, lalu join thread
    EngineSnapshot Snapshot() const;

private:
    struct Impl;
    static void* ThreadMain(void* arg);
    std::unique_ptr<Impl> impl_;
};

}  // namespace litch::download
