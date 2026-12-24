#pragma once

#include <stdint.h>
#include <string>
#include <vector>

#include "app/settings.h"
#include "app/updater.h"
#include "download/speed_test.h"
#include "ui/job_menu.h"

namespace litch::platform {
class Pad;
}

namespace litch::ui {

class Renderer;

struct UiJob {
    std::string id;
    std::string filename;
    std::string statusText;
    std::string errorText;
    int64_t done = 0;
    int64_t total = 0;
    int speed = 0;
    std::string originUrl;
    std::string path;
    std::string subdir;
    std::string contentId;
    std::string titleId;
    std::string iconSourcePath;
    std::vector<std::string> logLines;  // per-job event log (detail panel)
};

struct UiModel {
    const app::Settings* settings = nullptr;
    std::vector<UiJob> jobs;
    std::vector<std::string> logLines;
    long long freeBytes = -1;
    bool engineReady = false;
    bool engineFailed = false;
    bool resolving = false;
    std::string lastError;
    std::string telegramStatus;  // "@bot" / "(not paired)" suffix / "invalid token" / ...
    std::string pairCodeText;    // "123456 (expires in 4:12)" while unpaired, else ""
    std::string telegramTestStatus;  // last getMe test result for Settings
    std::string noticeText;          // transient Settings feedback line
    std::string webUrlText;          // "http://<ip>:<port>/" when web control runs
    std::string webCodeText;         // "<code> (expires in m:ss)" for the QR login
    std::vector<std::string> storageTargets;  // available download disks
                                              // ("internal", "/mnt/usbN"...)
    litch::download::SpeedSnapshot speed;     // speed test state (Speed tab)
    litch::app::UpdateStatus update;           // auto updater state (startup dialog)
    std::vector<std::string> qrRows; // QR modules as '#'/' ' rows (empty = no QR)
    uint64_t frame = 0;
};

struct UiActions {
    bool exit = false;
    // Queue action menu (Triangle): set when the user confirms an
    // item; menuJobId is the job the menu was opened for (empty for
    // the global AddDebugUrl action).
    bool menuChosen = false;
    JobAction menuAction = JobAction::Pause;
    std::string menuJobId;
    // Settings tab (Phase 8): Left/Right adjust (-1/+1), Cross activates
    // the selected field (see Ui::SelectedSettingsField).
    int settingsAdjust = 0;
    bool settingsActivate = false;
    // Speed tab: Cross runs the selected profile, or stops the
    // running test.
    bool speedRun = false;
    bool speedStop = false;
    int speedProfile = 0;
    // Startup update dialog: 1 = user chose Download, 2 = Later
    // (0 = no dialog interaction this frame).
    int updateDialogChoice = 0;
    // Background-install disclaimer: 1 = enable, 2 = cancel.
    int bgWarningChoice = 0;
};

// Selectable Settings fields in display order (display-only rows such
// as Chat ID / pairing code are not fields).
// Must match the display order in Ui::Draw exactly: Up/Down navigation
// walks this enum by ±1, so a mismatch makes the selection skip rows.
enum SettingsField {
    kFieldToken = 0,
    kFieldTest,
    kFieldConcurrent,
    kFieldSplit,
    kFieldSpeedLimit,
    kFieldStorage,
    kFieldAutoInstall,
    kFieldDeletePkg,
    kFieldBackground,
    kFieldLanguage,
    kFieldDebugUrl,
    kFieldCount,
};

// Main screen with three tabs (Queue/Settings/Log).
// Queue: job list + progress (Phase 3). Settings: config summary +
// debug URL (full form in Phase 8). Log: app log lines.
class Ui {
public:
    explicit Ui(Renderer& renderer) : renderer_(renderer) {}

    UiActions HandleInput(const platform::Pad& pad);
    void Draw(const UiModel& model);
    // Shutdown screen: wordmark + progress bar. Drawn between the real
    // shutdown stages so the exit never looks frozen.
    void DrawClosing(int step, int total);
    int SelectedSettingsField() const { return settingsField_; }

private:
    // Menu items for the currently open action menu, built from the
    // last drawn frame's snapshot (HandleInput runs before Jobs()).
    std::vector<JobMenuItem> CurrentMenuItems() const;
    // Draws the Triangle action menu overlay. With dimBackground the
    // full-screen dim is blended first (first frame); on later frames
    // the captured snapshot already contains it.
    void DrawActionMenu(const UiModel& model, bool dimBackground);
    // Startup update dialog (Apollo pattern). Same snapshot trick as
    // the action menu so the scene is not re-blended every frame.
    void DrawUpdateDialog(const UiModel& model, bool dimBackground);
    // Background-install disclaimer modal (same snapshot trick).
    void DrawBgWarning(bool dimBackground);

    Renderer& renderer_;
    int tab_ = 0;      // 0 Queue, 1 Settings, 2 Speed, 3 Log
    int selected_ = 0; // index of the selected job in Queue
    int settingsField_ = 0;  // SettingsField index on the Settings tab
    int speedIndex_ = 0;     // selected Speed profile
    bool lastSpeedRunning_ = false;  // running state from the last Draw()

    // Queue action menu state (opened with Triangle).
    bool menuOpen_ = false;
    int menuIndex_ = 0;  // index into CurrentMenuItems()
    std::string menuJobId_;
    std::vector<UiJob> lastJobs_;  // snapshot from the last Draw()
    bool lastHasDebugUrl_ = false;

    // Startup update dialog: 0 closed, 1 "download?" prompt,
    // 2 "downloaded" notice. Shown once each per session.
    int updateDialogKind_ = 0;
    bool updatePromptShown_ = false;
    bool updateDoneShown_ = false;
    bool updateSnapshotTaken_ = false;

    // Background-install disclaimer (opened when enabling the mode).
    bool bgWarningOpen_ = false;
    bool bgSnapshotTaken_ = false;
    bool lastBackgroundInstall_ = false;  // from the last Draw()
    bool snapshotTaken_ = false;  // renderer frame snapshot is valid for the open menu
};

}  // namespace litch::ui
