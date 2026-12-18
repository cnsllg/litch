#pragma once

#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "app/settings.h"

// Embedded web configuration server (Phase 8): serves a small HTML
// form on the LAN so the phone can configure Litch by scanning the QR
// code shown on the TV (Settings tab). Access requires the per-launch
// config token embedded in the URL path; it is generated at Start and
// only ever displayed on the console screen — never logged.
//
// Threading: the accept loop runs on its own thread. Settings edits
// are handed to the UI thread through a pending slot
// (TakePendingSettings) so the Settings struct stays owned by the UI
// thread; the server thread only ever reads snapshots pushed in via
// SetSnapshot.
namespace litch::app {

struct WebConfigSnapshot {
    Settings settings;
    std::string telegramStatus;
    std::string pairCodeText;
    std::string testStatus;
    std::vector<std::string> storageTargets;  // available download disks
};

class WebConfigServer {
public:
    WebConfigServer() = default;
    ~WebConfigServer();
    WebConfigServer(const WebConfigServer&) = delete;
    WebConfigServer& operator=(const WebConfigServer&) = delete;

    // Binds the first free port from preferredPort upward, generates
    // the config token, and starts the accept thread.
    bool Start(int preferredPort, const std::string& caCertPath);
    void Stop();

    bool Running() const { return running_.load(); }
    std::string UrlText() const;       // "http://<ip>:<port>/c/<token>" or ""
    std::string ConfigToken() const;   // for the Settings screen text line

    void SetSnapshot(WebConfigSnapshot snapshot);
    std::optional<Settings> TakePendingSettings();

private:
    void AcceptLoop();
    void HandleConnection(int fd);
    bool SendAll(int fd, const std::string& data);
    void SendResponse(int fd, int statusCode, const std::string& statusText,
                      const std::string& contentType, const std::string& body);
    // draft (optional): values to render instead of the snapshot ones
    // (a rejected save keeps what the user typed for the other fields).
    std::string RenderFormPage(const std::string& banner, bool bannerOk,
                               const Settings* draft = nullptr);
    std::string RenderMessagePage(const std::string& title, const std::string& bodyHtml);
    std::string RunBotTest(const std::string& token);

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stop_{false};
    int listenFd_ = -1;
    int port_ = 0;
    std::string configToken_;
    std::string localIp_;
    std::string caCertPath_;

    mutable std::mutex mutex_;
    WebConfigSnapshot snapshot_;
    std::optional<Settings> pending_;
};

}  // namespace litch::app
