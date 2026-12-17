#include "download/speed_test.h"

#include <chrono>
#include <memory>

#include "app/logger.h"
#include "download/http_fetcher.h"

namespace litch::download {
namespace {

int ClampConnections(int n) { return n < 1 ? 1 : (n > 16 ? 16 : n); }

}  // namespace

SpeedTester::SpeedTester(std::string caCertPath) : caCertPath_(std::move(caCertPath)) {
    snap_.results.assign(SpeedProfiles().size(), SpeedResult());
    for (size_t i = 0; i < snap_.results.size(); ++i) {
        snap_.results[i].profileIndex = (int)i;
    }
}

SpeedTester::~SpeedTester() { Stop(); }

bool SpeedTester::Running() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snap_.running;
}

SpeedSnapshot SpeedTester::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snap_;
}

bool SpeedTester::Start(int profileIndex, int splitConnections) {
    const auto& profiles = SpeedProfiles();
    if (profileIndex < 0 || profileIndex >= (int)profiles.size()) return false;
    if (thread_.joinable()) thread_.join();  // previous run already finished
    const SpeedProfile& p = profiles[(size_t)profileIndex];
    const int connections =
        ClampConnections(p.useSplitConnections ? splitConnections : p.fixedConnections);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (snap_.running) return false;
        std::vector<SpeedResult> keep = snap_.results;
        snap_ = SpeedSnapshot();
        snap_.results = std::move(keep);
        snap_.running = true;
        snap_.profileIndex = profileIndex;
        snap_.connections = connections;
        snap_.durationSec = (double)p.durationSec;
    }
    stop_.store(false, std::memory_order_relaxed);
    thread_ = std::thread(
        [this, profileIndex, url = std::string(p.url), connections, dur = p.durationSec]() {
            WorkerLoop(profileIndex, url, connections, dur);
        });
    app::GetLogger().Info("speedtest: start profile=%d connections=%d duration=%ds url=%s",
                          profileIndex, connections, p.durationSec, p.url);
    return true;
}

void SpeedTester::Stop() {
    stop_.store(true, std::memory_order_relaxed);
    if (thread_.joinable()) thread_.join();
}

void SpeedTester::WorkerLoop(int profileIndex, std::string url, int connections,
                             int durationSec) {
    std::vector<std::unique_ptr<std::atomic<uint64_t>>> counters;
    counters.reserve((size_t)connections);
    for (int i = 0; i < connections; ++i) {
        counters.push_back(std::make_unique<std::atomic<uint64_t>>(0));
    }
    std::vector<std::string> errors((size_t)connections);
    std::atomic<int> finished{0};

    const auto started = std::chrono::steady_clock::now();
    std::vector<std::thread> workers;
    workers.reserve((size_t)connections);
    for (int i = 0; i < connections; ++i) {
        app::GetLogger().Info("speedtest: spawning connection %d/%d", i + 1, connections);
        workers.emplace_back([this, i, &url, &counters, &errors, &finished, durationSec]() {
            HttpFetcher fetcher(caCertPath_);
            std::string err;
            fetcher.StreamDiscard(url, durationSec, &stop_, counters[(size_t)i].get(), &err);
            errors[(size_t)i] = err;
            finished.fetch_add(1, std::memory_order_relaxed);
        });
        // Stagger parallel TLS handshakes: simultaneous first-touch
        // handshakes on the PS4 OpenSSL/curl build race (transient
        // rc=77/35/27 failures, and one intermittent CE-34878-0
        // crash, observed Dec 2026). 200 ms spacing keeps handshakes
        // effectively serial while transfers still overlap.
        if (i + 1 < connections) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    }

    double peak = 0;
    while (finished.load(std::memory_order_relaxed) < connections) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        uint64_t total = 0;
        for (const auto& c : counters) total += c->load(std::memory_order_relaxed);
        const double elapsed = std::chrono::duration<double>(
                                   std::chrono::steady_clock::now() - started)
                                   .count();
        const double mbps = BitsPerSecond(total, elapsed);
        if (elapsed >= 1.0 && mbps > peak) peak = mbps;
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.bytes = total;
        snap_.elapsedSec = elapsed;
        snap_.mbps = mbps;
        snap_.peakMbps = peak;
    }
    for (auto& t : workers) t.join();

    uint64_t total = 0;
    for (const auto& c : counters) total += c->load(std::memory_order_relaxed);
    const double elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

    SpeedResult result;
    result.profileIndex = profileIndex;
    result.bytes = total;
    result.seconds = elapsed;
    result.connections = connections;
    result.mbps = BitsPerSecond(total, elapsed);
    result.ok = total > 0;
    if (!result.ok) {
        for (const auto& e : errors) {
            if (!e.empty()) {
                result.error = e;
                break;
            }
        }
        if (result.error.empty()) result.error = "No data received";
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (result.profileIndex >= 0 &&
            result.profileIndex < (int)snap_.results.size()) {
            snap_.results[(size_t)result.profileIndex] = result;
        }
        snap_.running = false;
        snap_.bytes = total;
        snap_.elapsedSec = elapsed;
        snap_.mbps = result.mbps;
        snap_.error = result.error;
    }
    app::GetLogger().Info(
        "speedtest: done profile=%d connections=%d bytes=%llu seconds=%.1f mbps=%.1f peak=%.1f "
        "stopped=%d error=%s",
        profileIndex, connections, (unsigned long long)total, elapsed, result.mbps, peak,
        stop_.load(std::memory_order_relaxed) ? 1 : 0, result.error.c_str());
}

}  // namespace litch::download
