#include "telegram/telegram_poller.h"

#include <stdio.h>
#include <time.h>

#include <algorithm>
#include <cstdlib>
#include <random>
#include <unordered_map>
#include <utility>

#include "app/i18n.h"
#include "app/logger.h"
#include "app/updater_parse.h"
#include "download/download_manager.h"
#include "download/http_fetcher.h"
#include "platform/system_info.h"
#include "platform/util_fs.h"
#include "storage/paths.h"
#include "telegram/commands.h"
#include "telegram/telegram_client.h"

namespace litch::telegram {
namespace {

long long NowEpoch() { return (long long)time(nullptr); }

// Host part of a URL for display in replies (never echoes credentials
// or the "::password" suffix back).
std::string HostLabel(const std::string& url) {
    size_t p = url.find("://");
    if (p == std::string::npos) return "(link)";
    std::string rest = url.substr(p + 3);
    size_t sep = rest.find("::");
    if (sep != std::string::npos) rest = rest.substr(0, sep);
    size_t end = rest.find_first_of("/?#");
    std::string host = end == std::string::npos ? rest : rest.substr(0, end);
    size_t at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1);
    size_t colon = host.rfind(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    return host.empty() ? "(link)" : host;
}

std::string Trimmed(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string FormatBytesLL(long long bytes) {
    if (bytes < 0) bytes = 0;
    char buf[64];
    if (bytes >= (1LL << 30)) {
        snprintf(buf, sizeof(buf), "%.2f GiB", bytes / 1073741824.0);
    } else if (bytes >= (1LL << 20)) {
        snprintf(buf, sizeof(buf), "%.1f MiB", bytes / 1048576.0);
    } else if (bytes >= (1LL << 10)) {
        snprintf(buf, sizeof(buf), "%.1f KiB", bytes / 1024.0);
    } else {
        snprintf(buf, sizeof(buf), "%lld B", bytes);
    }
    return buf;
}

std::vector<TelegramJobInfo> ToInfos(const std::vector<download::JobView>& views) {
    std::vector<TelegramJobInfo> out;
    out.reserve(views.size());
    for (const auto& v : views) {
        TelegramJobInfo info;
        info.id = v.id;
        info.originUrl = v.originUrl;
        info.filename = v.filename;
        info.statusText = v.statusText;
        info.errorText = v.errorText;
        info.done = v.done;
        info.total = v.total;
        info.speed = v.speed;
        info.createdEpoch = v.createdEpoch;
        info.subdir = v.subdir;
        out.push_back(info);
    }
    return out;
}

}  // namespace

TelegramPoller::~TelegramPoller() { Stop(); }

bool TelegramPoller::Start(const app::Settings& settings, const std::string& caCertPath,
                           const std::string& configPath, const std::string& offsetPath,
                           download::DownloadManager& downloads) {
    if (running_.load() || settings.bot_token.empty()) return false;
    settings_ = settings;
    configPath_ = configPath;
    offsetPath_ = offsetPath;
    caCertPath_ = caCertPath;
    downloads_ = &downloads;
    allowedChatId_.store(settings.allowed_chat_id);
    fetcher_ = std::make_unique<download::HttpFetcher>(caCertPath);
    client_ = std::make_unique<TelegramClient>(*fetcher_, settings.bot_token);
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_ = State::kConnecting;
        botUsername_.clear();
        if (allowedChatId_.load() == 0) EnsurePairCodeLocked(NowEpoch());
    }
    offset_ = LoadOffset();
    startedEpoch_ = NowEpoch();
    stop_.store(false);
    running_.store(true);
    thread_ = std::thread([this]() { Loop(); });
    return true;
}

void TelegramPoller::Stop() {
    stop_.store(true);
    if (thread_.joinable()) thread_.join();
    if (testThread_.joinable()) {
        if (testBusy_.load()) {
            app::GetLogger().Warn("telegram: getMe test still running, thread detached");
            testThread_.detach();
        } else {
            testThread_.join();
        }
    }
    running_.store(false);
}

void TelegramPoller::Notify(const std::string& text) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    notifications_.push_back({text, "", ""});
}

void TelegramPoller::NotifyDocument(const std::string& filePath, const std::string& caption) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    notifications_.push_back({"", filePath, caption});
}

void TelegramPoller::RequestTest(const std::string& token) {
    if (testBusy_.load()) return;
    if (token.empty()) {
        std::lock_guard<std::mutex> lock(testMutex_);
        testStatus_ = "no bot token configured";
        return;
    }
    if (testThread_.joinable()) testThread_.join();  // previous test finished
    {
        std::lock_guard<std::mutex> lock(testMutex_);
        testStatus_ = "testing...";
    }
    testBusy_.store(true);
    const std::string caCertPath = caCertPath_;
    testThread_ = std::thread([this, token, caCertPath]() {
        download::HttpFetcher fetcher(caCertPath);
        TelegramClient client(fetcher, token);
        std::string username;
        ApiResult raw;
        bool ok = client.GetMe(&username, &raw);
        std::string status;
        if (ok) {
            status = "@" + username + " OK";
        } else if (raw.description.empty()) {
            status = "failed (HTTP " + std::to_string(raw.httpCode) + ")";
        } else {
            status = "failed: " + raw.description;
        }
        {
            std::lock_guard<std::mutex> lock(testMutex_);
            testStatus_ = status;
        }
        app::GetLogger().Info("telegram: getMe test -> %s", status.c_str());
        testBusy_.store(false);
    });
}

std::string TelegramPoller::TestStatusText() const {
    std::lock_guard<std::mutex> lock(testMutex_);
    return testStatus_;
}

std::string TelegramPoller::StatusText() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    switch (state_) {
        case State::kNotConfigured: return "not configured";
        case State::kInvalidToken: return "invalid token";
        case State::kConnecting: return "connecting...";
        case State::kReady: break;
    }
    if (botUsername_.empty()) return "connecting...";
    std::string out = "@" + botUsername_;
    if (allowedChatId_.load() == 0) out += " (not paired)";
    return out;
}

std::string TelegramPoller::PairCodeText() const {
    if (allowedChatId_.load() != 0) return "";
    const long long now = NowEpoch();
    std::lock_guard<std::mutex> lock(stateMutex_);
    EnsurePairCodeLocked(now);
    if (pairCode_.empty()) return "";
    long long remain = pairExpiryEpoch_ - now;
    if (remain < 0) remain = 0;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s (expires in %lld:%02lld)", pairCode_.c_str(), remain / 60,
             remain % 60);
    return buf;
}

void TelegramPoller::EnsurePairCodeLocked(long long nowEpoch) const {
    if (!pairCode_.empty() && nowEpoch <= pairExpiryEpoch_) return;
    static std::mt19937 rng = []() {
        uint32_t seed = (uint32_t)NowEpoch() * 2654435761u ^ 0x9E3779B9u;
        try {
            std::random_device rd;
            seed ^= rd() ^ (rd() << 16);
        } catch (...) {
            // Fall back to the time-based seed above.
        }
        return std::mt19937(seed);
    }();
    std::uniform_int_distribution<int> dist(0, 999999);
    char buf[16];
    snprintf(buf, sizeof(buf), "%06d", dist(rng));
    pairCode_ = buf;
    pairExpiryEpoch_ = nowEpoch + 300;  // plan section 8.1: <=5 minutes
}

long long TelegramPoller::LoadOffset() {
    std::string text;
    if (!util::ReadFile(offsetPath_, &text)) return 0;
    try {
        long long value = std::stoll(Trimmed(text));
        return value > 0 ? value : 0;
    } catch (...) {
        return 0;
    }
}

void TelegramPoller::SaveOffset(long long offset) {
    if (!util::WriteFileAtomic(offsetPath_, std::to_string(offset) + "\n")) {
        app::GetLogger().Warn("telegram: failed to save offset %lld", offset);
    }
}

void TelegramPoller::SleepSeconds(int seconds) {
    for (int slept = 0; slept < seconds * 4 && !stop_.load(); ++slept) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
}

void TelegramPoller::Reply(long long chatId, const std::string& text) {
    ApiResult raw;
    if (!client_->SendMessage(chatId, text, "", nullptr, &raw)) {
        app::GetLogger().Warn("telegram: sendMessage failed: %s", raw.description.c_str());
    }
}

std::vector<TelegramJobInfo> TelegramPoller::CurrentJobs() {
    if (!downloads_) return {};
    std::vector<TelegramJobInfo> jobs = ToInfos(downloads_->Jobs());
    // Progress-card system context, identical for every job snapshot.
    const long long now = NowEpoch();
    long long totalDownloaded = 0;
    long long aggregateSpeed = 0;
    for (const auto& j : jobs) {
        if (j.done > 0) totalDownloaded += j.done;
        if (j.speed > 0) aggregateSpeed += j.speed;
    }
    const long long freeBytes = util::FreeSpaceBytes(paths::DataRoot());
    for (auto& j : jobs) {
        j.nowEpoch = now;
        j.freeDiskBytes = freeBytes;
        j.totalDownloadedBytes = totalDownloaded;
        j.aggregateSpeed = aggregateSpeed;
        j.uptimeSeconds = startedEpoch_ > 0 ? now - startedEpoch_ : -1;
    }
    return jobs;
}

void TelegramPoller::Loop() {
    auto& log = app::GetLogger();
    int backoffSec = 2;
    while (!stop_.load()) {
        // Deliver queued app notifications (updater events) to the
        // paired chat; nothing to send while unpaired.
        {
            std::deque<Outgoing> pending;
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                pending.swap(notifications_);
            }
            const long long chat = allowedChatId_.load();
            for (const auto& msg : pending) {
                if (chat != 0 && client_) {
                    if (msg.documentPath.empty()) {
                        Reply(chat, msg.text);
                    } else if (!client_->SendDocument(chat, msg.documentPath, msg.caption)) {
                        // Document upload failed: at least deliver the
                        // caption so the user knows what happened.
                        Reply(chat, msg.caption);
                    }
                }
                if (!msg.documentPath.empty()) remove(msg.documentPath.c_str());
            }
        }
        bool ready = false;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            ready = state_ == State::kReady;
        }
        if (!ready) {
            std::string username;
            ApiResult raw;
            if (client_->GetMe(&username, &raw)) {
                {
                    std::lock_guard<std::mutex> lock(stateMutex_);
                    botUsername_ = username;
                    state_ = State::kReady;
                }
                backoffSec = 2;
                log.Info("telegram: connected as @%s", username.c_str());
            } else if (raw.errorCode == 401 || raw.httpCode == 401) {
                {
                    std::lock_guard<std::mutex> lock(stateMutex_);
                    state_ = State::kInvalidToken;
                }
                log.Error("telegram: 401 Unauthorized - bot token rejected; poller stopping");
                break;
            } else {
                log.Warn("telegram: getMe failed: %s (retry in %ds)", raw.description.c_str(),
                         backoffSec);
                SleepSeconds(backoffSec);
                backoffSec = std::min(backoffSec * 2, 60);
                continue;
            }
        }

        std::vector<Update> updates;
        ApiResult raw;
        // 5s server hold: the loop wakes often enough for progress ticks.
        if (!client_->GetUpdates(offset_, 5, &updates, &raw)) {
            if (raw.errorCode == 401 || raw.httpCode == 401) {
                {
                    std::lock_guard<std::mutex> lock(stateMutex_);
                    state_ = State::kInvalidToken;
                }
                log.Error("telegram: 401 Unauthorized - bot token rejected; poller stopping");
                break;
            }
            if (raw.errorCode == 409) {
                log.Warn("telegram: 409 conflict (this token is being polled elsewhere); "
                         "backing off 30s");
                SleepSeconds(30);
                continue;
            }
            if (raw.errorCode == 429) {
                long long wait = raw.retryAfterSec > 0 ? raw.retryAfterSec : 10;
                log.Warn("telegram: rate limited; retry in %llds", wait);
                SleepSeconds((int)std::min<long long>(wait, 300));
                continue;
            }
            log.Warn("telegram: getUpdates failed: %s (retry in %ds)", raw.description.c_str(),
                     backoffSec);
            SleepSeconds(backoffSec);
            backoffSec = std::min(backoffSec * 2, 60);
            continue;
        }
        backoffSec = 2;

        for (const auto& update : updates) {
            if (stop_.load()) break;
            if (update.updateId < offset_) continue;  // already processed
            HandleUpdate(update);
            offset_ = update.updateId + 1;
            SaveOffset(offset_);
        }
        TickProgress();
    }
    running_.store(false);
}

void TelegramPoller::HandleUpdate(const Update& update) {
    const long long allowed = allowedChatId_.load();
    if (update.isCallback) {
        if (allowed == 0 || update.chatId != allowed) return;  // silent
        HandleCallback(update);
        return;
    }
    if (update.text.empty()) return;

    TelegramCommand cmd = ParseTelegramCommand(update.text);
    if (allowed == 0) {
        if (cmd.kind == CommandKind::Pair) {
            TryPair(update.chatId, cmd.arg);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            EnsurePairCodeLocked(NowEpoch());
        }
        Reply(update.chatId,
              app::T("This bot is not paired with a console yet.\n"
                     "A 6-digit pairing code is shown on the TV (Settings tab).\n"
                     "Send: /pair <code> within 5 minutes."));
        return;
    }
    if (update.chatId != allowed) return;  // silent: strangers get no response
    HandleMessage(update);
}

void TelegramPoller::TryPair(long long chatId, const std::string& code) {
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        const long long now = NowEpoch();
        EnsurePairCodeLocked(now);
        ok = !pairCode_.empty() && now <= pairExpiryEpoch_ && code == pairCode_;
        if (ok) {
            pairCode_.clear();
            pairExpiryEpoch_ = 0;
        }
    }
    if (!ok) {
        // The attempted code is never logged.
        app::GetLogger().Info("telegram: pairing attempt failed from chat %lld", chatId);
        Reply(chatId,
              app::T("Incorrect or expired pairing code. Look at the TV screen "
                     "(Settings tab) for the current code, then send /pair <code>."));
        return;
    }
    allowedChatId_.store(chatId);
    settings_.allowed_chat_id = chatId;
    if (!app::SaveSettings(settings_, configPath_)) {
        app::GetLogger().Warn("telegram: pairing saved in memory but config save failed");
    }
    app::GetLogger().Info("telegram: paired chat %lld", chatId);
    Reply(chatId, app::T("Paired! Send a download link, or /help for commands."));
}

void TelegramPoller::HandleMessage(const Update& update) {
    TelegramCommand cmd = ParseTelegramCommand(update.text);
    const long long chatId = update.chatId;
    switch (cmd.kind) {
        case CommandKind::Start:
            Reply(chatId, app::TF("Paired with this console.\n%s", FormatHelpText().c_str()));
            return;
        case CommandKind::Help:
            Reply(chatId, FormatHelpText());
            return;
        case CommandKind::Pair:
            Reply(chatId, app::T("Already paired with this chat."));
            return;
        case CommandKind::Status:
            Reply(chatId, FormatStatusList(CurrentJobs()));
            return;
        case CommandKind::Pause:
        case CommandKind::Resume:
        case CommandKind::Cancel: {
            const int mode = cmd.kind == CommandKind::Pause     ? kSelectForPause
                             : cmd.kind == CommandKind::Resume ? kSelectForResume
                                                               : kSelectForCancel;
            std::vector<TelegramJobInfo> jobs = CurrentJobs();
            int idx = SelectJobIndex(cmd.arg, jobs, mode);
            if (idx < 0) {
                Reply(chatId, app::T("Job not found. Send /status to list jobs."));
                return;
            }
            const TelegramJobInfo& job = jobs[(size_t)idx];
            std::string name = job.filename.empty() ? job.id : job.filename;
            bool ok = false;
            std::string verb;
            std::string doneWord;
            if (mode == kSelectForPause) {
                ok = downloads_->PauseJob(job.id);
                verb = app::T("pause");
                doneWord = app::T("Paused");
            } else if (mode == kSelectForResume) {
                ok = downloads_->ResumeJob(job.id);
                verb = app::T("resume");
                doneWord = app::T("Resumed");
            } else {
                ok = downloads_->CancelJob(job.id);
                verb = app::T("cancel");
                doneWord = app::T("Cancelled");
                if (ok) tracked_.erase(job.id);
            }
            Reply(chatId, ok ? app::TF("%s: %s", doneWord.c_str(), name.c_str())
                             : app::TF("Could not %s %s.", verb.c_str(), name.c_str()));
            return;
        }
        case CommandKind::Add: {
            if (cmd.urls.empty()) {
                Reply(chatId,
                      app::T("No link found. Send a URL like https://example.com/file.pkg"));
                return;
            }
            std::string reply;
            for (const std::string& url : cmd.urls) {
                bool added = downloads_->AddUrl(url);
                PendingCard pending;
                pending.url = url;
                pending.senderUsername = update.senderUsername;
                pending.chatId = chatId;
                pending.queuedEpoch = NowEpoch();
                pending.errorSnapshot = downloads_->LastError();
                pendingCards_.push_back(pending);
                reply += added ? app::TF("Queued: %s", HostLabel(url).c_str()) + "\n"
                               : app::TF("Already queued or downloading: %s",
                                         HostLabel(url).c_str()) +
                                     "\n";
            }
            Reply(chatId, Trimmed(reply));
            TickProgress();  // associate a card right away when the job exists
            return;
        }
        case CommandKind::None:
            Reply(chatId, app::T("Send a download link, or /help for commands."));
            return;
    }
}

void TelegramPoller::HandleCallback(const Update& update) {
    size_t colon = update.callbackData.find(':');
    if (colon == std::string::npos) {
        client_->AnswerCallbackQuery(update.callbackId, app::T("Unknown action"));
        return;
    }
    const std::string action = update.callbackData.substr(0, colon);
    const std::string jobId = update.callbackData.substr(colon + 1);

    std::vector<TelegramJobInfo> jobs = CurrentJobs();
    const TelegramJobInfo* job = nullptr;
    for (const auto& candidate : jobs) {
        if (candidate.id == jobId) job = &candidate;
    }
    if (!job) {
        client_->AnswerCallbackQuery(update.callbackId, app::T("Job no longer exists"));
        return;
    }

    std::string toast;
    if (action == "pause") {
        toast = downloads_->PauseJob(jobId) ? app::T("Paused") : app::T("Could not pause");
    } else if (action == "resume") {
        toast = downloads_->ResumeJob(jobId) ? app::T("Resumed") : app::T("Could not resume");
    } else if (action == "cancel") {
        bool ok = downloads_->CancelJob(jobId);
        if (ok) tracked_.erase(jobId);
        toast = ok ? app::T("Cancelled") : app::T("Could not cancel");
    } else if (action == "status") {
        toast = FormatJobCard(*job);
        if (toast.size() > 180) {
            toast.resize(177);
            toast += "...";
        }
    } else {
        toast = app::T("Unknown action");
    }
    client_->AnswerCallbackQuery(update.callbackId, toast);
}

void TelegramPoller::TickProgress() {
    if (!client_ || !downloads_) return;
    std::vector<TelegramJobInfo> jobs = CurrentJobs();
    std::unordered_map<std::string, const TelegramJobInfo*> byId;
    for (const auto& job : jobs) byId[job.id] = &job;
    const long long now = NowEpoch();

    // Associate queued links (from /add) with their jobs and open cards.
    for (auto it = pendingCards_.begin(); it != pendingCards_.end();) {
        if (now - it->queuedEpoch > 180) {
            // Surface the resolver's own message (e.g. NeedsBrowser
            // instructions) when the manager's last error changed since
            // this link was queued; otherwise the generic text.
            std::string lastError = downloads_ ? downloads_->LastError() : "";
            std::string text;
            if (!lastError.empty() && lastError != it->errorSnapshot) {
                text = lastError;
            } else {
                text = app::TF("Could not resolve the link from %s. Check the link and try again.",
                               HostLabel(it->url).c_str());
            }
            if (text.size() > 900) text.resize(900);
            Reply(it->chatId, text);
            app::GetLogger().Warn("telegram: queued link from %s did not become a job",
                                  HostLabel(it->url).c_str());
            it = pendingCards_.erase(it);
            continue;
        }
        if (now - it->lastTryEpoch < 10) {
            ++it;
            continue;
        }
        const TelegramJobInfo* found = nullptr;
        for (const auto& job : jobs) {
            if (job.originUrl == it->url && tracked_.find(job.id) == tracked_.end()) {
                found = &job;
                break;
            }
        }
        if (!found && now - it->queuedEpoch >= 3) {
            // Folder/list links expand to per-file jobs whose origin URLs
            // are the file pages, not the folder URL: associate the first
            // still-untracked job created after this link was queued.
            for (const auto& job : jobs) {
                if (tracked_.find(job.id) == tracked_.end() &&
                    job.createdEpoch >= it->queuedEpoch - 2) {
                    found = &job;
                    break;
                }
            }
        }
        if (!found && now - it->queuedEpoch >= 3) {
            // The resolver finished with an error before any job existed
            // (e.g. HTTP 403): surface it right away instead of waiting
            // for the 180 s timeout.
            std::string lastError = downloads_ ? downloads_->LastError() : "";
            if (!lastError.empty() && lastError != it->errorSnapshot) {
                std::string text = lastError;
                if (text.size() > 900) text.resize(900);
                Reply(it->chatId, text);
                // Same log-document report as job failures: a resolve
                // failure never creates a job, so the UI-side report
                // loop cannot see it.
                const std::string host = HostLabel(it->url);
                const platform::FirmwareInfo fw = platform::GetFirmwareInfo();
                std::vector<std::string> context;
                context.push_back(std::string("Litch: ") + app::AppVersion());
                context.push_back("Firmware: " +
                                  (fw.version.empty() ? std::string("(unknown)") : fw.version) +
                                  " swver " + fw.raw);
                context.push_back("Origin: " + host);
                std::vector<std::string> tail;
                for (const auto& l : app::GetLogger().LastLines(200)) {
                    // Drop the Telegram long-poll noise (see main.cpp).
                    if (l.find("api.telegram.org") != std::string::npos) continue;
                    if (l.find("curl: cleanup detached") != std::string::npos) continue;
                    tail.push_back(l);
                }
                const std::string content = BuildErrorReportMessage(
                    host, "resolve_failed", lastError, context, tail, 200000);
                const std::string reportPath =
                    paths::LogsDir() + "/error-report-resolve-" + std::to_string(now) + ".log";
                if (util::WriteFileAtomic(reportPath, content)) {
                    NotifyDocument(reportPath, BuildErrorReportCaption(host, "resolve_failed",
                                                                       lastError));
                }
                app::GetLogger().Warn("telegram: queued link from %s failed to resolve",
                                      host.c_str());
                it = pendingCards_.erase(it);
                continue;
            }
        }
        if (!found) {
            ++it;
            continue;
        }
        it->lastTryEpoch = now;
        TelegramJobInfo jobCopy = *found;
        jobCopy.senderLabel = it->senderUsername;
        // With auto-install on, "complete" is only an intermediate state:
        // the installing/installed transition carries the final word.
        const bool finalState = IsTerminalStatus(jobCopy.statusText) &&
                                !(jobCopy.statusText == "complete" && settings_.auto_install);
        if (finalState) {
            // Fast job: the card itself is the final notification.
            client_->SendMessage(it->chatId, FormatJobCard(jobCopy), "", nullptr);
            it = pendingCards_.erase(it);
            continue;
        }
        // Folder batch summary: sibling jobs created for the same queued
        // link (folder expansion creates them all in one resolve pass).
        std::string folderSummary;
        {
            int siblingCount = 0;
            long long totalSize = 0;
            std::string folderName;
            for (const auto& j : jobs) {
                if (j.createdEpoch >= it->queuedEpoch - 2) {
                    ++siblingCount;
                    if (j.total > 0) totalSize += j.total;
                    if (folderName.empty() && !j.subdir.empty()) folderName = j.subdir;
                }
            }
            if (siblingCount >= 2) {
                folderSummary = "Folder download: " + std::to_string(siblingCount) + " files";
                if (totalSize > 0) folderSummary += " (" + FormatBytesLL(totalSize) + " total)";
                if (!folderName.empty()) folderSummary += "\nSaving to downloads/" + folderName;
                folderSummary += "\nFirst file card follows; /status lists all.";
            }
        }
        long long messageId = 0;
        if (client_->SendMessage(it->chatId, FormatJobCard(jobCopy),
                                 BuildJobKeyboardJson(jobCopy.id, jobCopy.statusText),
                                 &messageId)) {
            TrackedJob tracked;
            tracked.chatId = it->chatId;
            tracked.messageId = messageId;
            tracked.originUrl = jobCopy.originUrl;
            tracked.filename = jobCopy.filename;
            tracked.senderUsername = it->senderUsername;
            tracked.lastStatus = jobCopy.statusText;
            tracked.lastPercent = JobPercent(jobCopy);
            tracked.lastEditEpoch = now;
            tracked_[jobCopy.id] = tracked;
            if (!folderSummary.empty()) Reply(it->chatId, folderSummary);
            it = pendingCards_.erase(it);
        } else {
            ++it;  // retry on a later tick (rate-limit friendly)
        }
    }

    // Refresh / finalize open cards.
    for (auto it = tracked_.begin(); it != tracked_.end();) {
        TrackedJob& tracked = it->second;
        auto foundIt = byId.find(it->first);
        if (foundIt == byId.end()) {
            // Job vanished (cancelled via UI): one final notice, then drop.
            Reply(tracked.chatId, "Download cancelled: " + tracked.filename);
            it = tracked_.erase(it);
            continue;
        }
        const TelegramJobInfo& job = *foundIt->second;
        if (!job.filename.empty()) tracked.filename = job.filename;
        TelegramJobInfo cardJob = job;
        cardJob.senderLabel = tracked.senderUsername;

        if (IsTerminalStatus(job.statusText) &&
            !(job.statusText == "complete" && settings_.auto_install)) {
            ApiResult raw;
            client_->EditMessageText(tracked.chatId, tracked.messageId, FormatJobCard(cardJob),
                                     "", &raw);
            Reply(tracked.chatId, FormatFinalMessage(job));
            it = tracked_.erase(it);
            continue;
        }

        const int pct = JobPercent(job);
        const bool statusChanged = job.statusText != tracked.lastStatus;
        const bool due = now - tracked.lastEditEpoch >= 8;
        const bool pctChanged = std::abs(pct - tracked.lastPercent) >= 2;
        const bool stale = now - tracked.lastEditEpoch >= 30;
        if (statusChanged || (due && (pctChanged || stale))) {
            ApiResult raw;
            bool ok = client_->EditMessageText(
                tracked.chatId, tracked.messageId, FormatJobCard(cardJob),
                BuildJobKeyboardJson(job.id, job.statusText), &raw);
            if (ok || raw.errorCode == 429) {
                tracked.lastEditEpoch = now;
                tracked.lastStatus = job.statusText;
                tracked.lastPercent = pct;
            }
        }
        ++it;
    }
}

}  // namespace litch::telegram
