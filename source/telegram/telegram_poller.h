#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "app/settings.h"
#include "download/http_fetcher.h"
#include "telegram/commands.h"
#include "telegram/telegram_client.h"

namespace litch::download {
class DownloadManager;
}  // namespace litch::download

namespace litch::telegram {

// Long-polling Telegram thread (plan section 8): pairing whitelist,
// command handling, per-job progress cards. All network and download
// manager calls happen on this thread; the UI thread only reads
// StatusText()/PairCodeText()/AllowedChatId().
class TelegramPoller {
public:
    TelegramPoller() = default;
    ~TelegramPoller();
    TelegramPoller(const TelegramPoller&) = delete;
    TelegramPoller& operator=(const TelegramPoller&) = delete;

    // settings.bot_token must be non-empty. Returns false when disabled.
    bool Start(const app::Settings& settings, const std::string& caCertPath,
               const std::string& configPath, const std::string& offsetPath,
               download::DownloadManager& downloads);
    void Stop();

    bool Running() const { return running_.load(); }
    // One-shot getMe test on its own thread (own fetcher/client, never
    // the poller loop's). Result lands in TestStatusText().
    void RequestTest(const std::string& token);
    std::string TestStatusText() const;
    long long AllowedChatId() const { return allowedChatId_.load(); }
    // "@botname" / "@botname (not paired)" / "connecting..." /
    // "invalid token" / "not configured".
    std::string StatusText() const;
    // "" or "<code> (expires in m:ss)" for the Settings screen.
    std::string PairCodeText() const;

    // Queue a message for the paired chat (delivered by the poll loop;
    // dropped when no chat is paired). Safe from any thread.
    void Notify(const std::string& text);
    // Queue a file to be sent as a document with a caption; the file is
    // removed after the send attempt.
    void NotifyDocument(const std::string& filePath, const std::string& caption);

private:
    enum class State { kNotConfigured, kConnecting, kReady, kInvalidToken };

    struct TrackedJob {
        long long chatId = 0;
        long long messageId = 0;
        std::string originUrl;
        std::string filename;
        std::string senderUsername;  // who queued it, for the card User line
        std::string lastStatus;
        int lastPercent = -1;
        long long lastEditEpoch = 0;
    };

    struct PendingCard {
        std::string url;
        std::string senderUsername;
        long long chatId = 0;
        long long queuedEpoch = 0;
        long long lastTryEpoch = 0;
        std::string errorSnapshot;  // manager LastError when queued (staleness check)
    };

    void Loop();
    void HandleUpdate(const Update& update);
    void HandleMessage(const Update& update);
    void HandleCallback(const Update& update);
    void TryPair(long long chatId, const std::string& code);
    void Reply(long long chatId, const std::string& text);
    std::vector<TelegramJobInfo> CurrentJobs();
    void TickProgress();
    void SleepSeconds(int seconds);
    long long LoadOffset();
    void SaveOffset(long long offset);

    // stateMutex_ must be held.
    void EnsurePairCodeLocked(long long nowEpoch) const;

    app::Settings settings_;
    std::string configPath_;
    std::string offsetPath_;
    std::string caCertPath_;
    download::DownloadManager* downloads_ = nullptr;
    std::unique_ptr<download::HttpFetcher> fetcher_;
    std::unique_ptr<TelegramClient> client_;

    std::thread thread_;
    std::thread testThread_;
    mutable std::mutex testMutex_;
    std::string testStatus_;
    std::atomic<bool> testBusy_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> stop_{false};
    std::atomic<long long> allowedChatId_{0};

    mutable std::mutex stateMutex_;
    State state_ = State::kNotConfigured;
    std::string botUsername_;
    mutable std::string pairCode_;
    mutable long long pairExpiryEpoch_ = 0;

    // Loop thread only (HandleUpdate/TickProgress run there).
    long long offset_ = 0;
    long long startedEpoch_ = 0;  // poller start, for the card Uptime line
    std::map<std::string, TrackedJob> tracked_;
    std::deque<PendingCard> pendingCards_;
    struct Outgoing {
        std::string text;          // plain message
        std::string documentPath;  // non-empty: send as document
        std::string caption;
    };
    std::deque<Outgoing> notifications_;  // guarded by stateMutex_
};

}  // namespace litch::telegram
