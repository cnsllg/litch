#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "app/settings.h"
#include "app/web_parse.h"

// Embedded web control server: serves the phone pages (login,
// dashboard, settings, log) on the LAN. The phone opens the address
// shown on the TV (QR code on the Settings screen, no secret in the
// URL) and logs in with the 6-digit web code shown next to the QR; a
// successful login creates a session that lives until Litch closes.
// The code rotates every 5 minutes. Codes, cookies and URLs are never
// logged.
//
// Threading (AGENTS.md section 5/7.9): the accept loop runs on its own
// thread and never mutates Settings, job_db or the download manager.
// It reads snapshots pushed in via SetSnapshot and hands work to the
// UI thread through pending slots: settings edits
// (TakePendingSettings) and job commands (TakePendingCommands).
namespace litch::app {

// One queue row as shown on the web dashboard. originUrl is reduced to
// its host part by the caller before it reaches this struct, so no
// password suffix or signed query can leak into a page.
struct WebJobSnapshot {
    std::string id;
    std::string filename;
    std::string statusText;  // same internal words as job_db
    std::string errorText;
    std::string host;
    std::string contentId;
    std::string titleId;
    int64_t done = 0;
    int64_t total = 0;
    int speed = 0;
    std::vector<std::string> logLines;  // per-job event log (session-only)
};

struct WebConfigSnapshot {
    Settings settings;
    std::string telegramStatus;
    std::string pairCodeText;  // Telegram pairing code display text
    std::string testStatus;
    std::vector<std::string> storageTargets;  // available download disks
    std::vector<WebJobSnapshot> jobs;
    bool engineReady = false;
    bool engineFailed = false;
    bool resolving = false;
    std::string lastError;
    long long freeBytes = -1;
    std::vector<std::string> logLines;  // app log tail for the Log page
};

// A dashboard action handed to the UI thread. Executing these goes
// through the same DownloadManager/Telegram paths as the TV menu and
// Telegram commands, never on the web thread.
struct WebCommand {
    enum class Kind { AddUrl, Pause, Resume, Cancel, Install, Retry, Move, TestBot };
    Kind kind = Kind::AddUrl;
    std::string jobId;   // Pause/Resume/Cancel/Install/Retry/Move
    std::string url;     // AddUrl
    std::string destDir; // Move
};

class WebConfigServer {
public:
    WebConfigServer() = default;
    ~WebConfigServer();
    WebConfigServer(const WebConfigServer&) = delete;
    WebConfigServer& operator=(const WebConfigServer&) = delete;

    // Binds the first free port from preferredPort upward and starts
    // the accept thread. caCertPath is kept for signature parity with
    // the old bot-test path (tests now run on the poller thread).
    bool Start(int preferredPort, const std::string& caCertPath);
    void Stop();

    bool Running() const { return running_.load(); }
    std::string UrlText() const;       // "http://<ip>:<port>/" or ""
    std::string WebCodeText();         // "<code> (expires in m:ss)" for the TV

    void SetSnapshot(WebConfigSnapshot snapshot);
    std::optional<Settings> TakePendingSettings();
    std::vector<WebCommand> TakePendingCommands();

private:
    struct Session {
        long long expiryEpoch = 0;
        std::string csrf;
    };

    void AcceptLoop();
    void HandleConnection(int fd);
    bool SendAll(int fd, const std::string& data);
    void SendResponse(int fd, int statusCode, const std::string& statusText,
                      const std::string& contentType, const std::string& body,
                      const std::string& extraHeaders = "");
    void SendRedirect(int fd, const std::string& location,
                      const std::string& extraHeaders = "");

    WebConfigSnapshot SnapshotCopy();
    std::string SessionCookie(const std::string& headerBlock);
    bool ValidSession(const std::string& token, Session* out);
    std::string CreateSession();
    void DropSession(const std::string& token);
    bool CheckCsrf(const std::string& token, const std::string& csrf);

    std::string PageHead(const std::string& title, const std::string& activeTab,
                         const WebConfigSnapshot& snap);
    std::string RenderLoginPage(const std::string& banner, bool bannerOk);
    std::string RenderDashboardPage(const std::string& csrf);
    std::string RenderSettingsPage(const std::string& banner, bool bannerOk,
                                   const Settings* draft, const std::string& csrf);
    std::string RenderJobsHtml(const WebConfigSnapshot& snap, const std::string& csrf);
    std::string RenderLogPage();
    std::string RenderMessagePage(const std::string& title, const std::string& bodyHtml);
    std::string RenderStateJson(const WebConfigSnapshot& snap);
    std::string JobActionsHtml(const WebJobSnapshot& job, const std::string& csrf);

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stop_{false};
    int listenFd_ = -1;
    int port_ = 0;
    std::string localIp_;
    std::string caCertPath_;

    mutable std::mutex mutex_;
    WebConfigSnapshot snapshot_;
    std::optional<Settings> pending_;
    std::vector<WebCommand> pendingCommands_;

    mutable std::mutex sessionMutex_;
    std::map<std::string, Session> sessions_;
    WebAccessState access_;
};

}  // namespace litch::app
