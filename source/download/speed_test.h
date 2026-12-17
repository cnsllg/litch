#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Download speed test (Speed tab): measures this console's practical
// throughput against a generated-payload endpoint, discarding every
// byte (nothing is written to disk). Three profiles isolate the
// likely ceilings reported by users (~100-200 Mbps on 500 Mbps
// links): HTTPS-many (the real Litch path: TLS + parallel
// connections), HTTP-many (TLS cost isolated), HTTPS-single
// (per-connection ceiling). The endpoint generates up to 2 GB per
// stream; runs stop by duration, so real transfers stay well below
// that. Results are session-only and logged to app.log.

namespace litch::download {

struct SpeedProfile {
    const char* label;
    const char* url;
    int durationSec;
    bool useSplitConnections;  // true: settings.split; false: fixedConnections
    int fixedConnections;
};

inline const std::vector<SpeedProfile>& SpeedProfiles() {
    static const std::vector<SpeedProfile> profiles = {
        {"HTTPS - many connections", "https://speed.cloudflare.com/__down?bytes=2000000000", 15,
         true, 0},
        {"HTTP - many connections", "http://speed.cloudflare.com/__down?bytes=2000000000", 15, true,
         0},
        {"HTTPS - single connection", "https://speed.cloudflare.com/__down?bytes=2000000000", 10,
         false, 1},
    };
    return profiles;
}

// Megabits per second for a byte count over an elapsed time.
inline double BitsPerSecond(uint64_t bytes, double seconds) {
    return seconds > 0 ? (double)bytes * 8.0 / seconds / 1000000.0 : 0.0;
}

struct SpeedResult {
    int profileIndex = -1;
    bool ok = false;
    double mbps = 0;
    uint64_t bytes = 0;
    double seconds = 0;
    int connections = 0;
    std::string error;
};

struct SpeedSnapshot {
    bool running = false;
    int profileIndex = -1;
    int connections = 0;
    double mbps = 0;       // cumulative since start
    double peakMbps = 0;   // best cumulative reading after the first second
    uint64_t bytes = 0;
    double elapsedSec = 0;
    double durationSec = 0;
    std::string error;
    std::vector<SpeedResult> results;  // one per profile (ok=false until run)
};

class SpeedTester {
public:
    explicit SpeedTester(std::string caCertPath);
    ~SpeedTester();

    SpeedTester(const SpeedTester&) = delete;
    SpeedTester& operator=(const SpeedTester&) = delete;

    // Starts the profile on the worker thread. splitConnections
    // feeds the "many connections" profiles (the user's Split
    // setting). Returns false when a test is already running or the
    // profile index is invalid.
    bool Start(int profileIndex, int splitConnections);
    void Stop();  // abort the running test (if any) and join
    bool Running() const;
    SpeedSnapshot Snapshot() const;

private:
    void WorkerLoop(int profileIndex, std::string url, int connections, int durationSec);

    std::string caCertPath_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    mutable std::mutex mutex_;
    SpeedSnapshot snap_;
};

}  // namespace litch::download
