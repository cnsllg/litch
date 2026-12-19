#pragma once

#include <string>
#include <vector>

// Queue job action menu (opened with Triangle): the pure
// status -> items mapping, split out of ui_main.cpp so host tests can
// cover it without the renderer/FreeType stack.
namespace litch::ui {

enum class JobAction {
    Pause,
    Resume,
    Install,
    MoveFile,
    Delete,
    Retry,
    AddDebugUrl,
    BgftUrl,  // register Debug URL as a BGFT HTTP task (system download)
};

struct JobMenuItem {
    std::string label;
    JobAction action = JobAction::Pause;
    bool enabled = true;
};

// Menu items for a job status. "none" (no job selected) yields only
// the Add from Debug URL item. AddDebugUrl is always the last item
// and is enabled only when a debug URL is configured. Delete is
// omitted while an install is actually running (an in-flight BGFT
// task cannot be cancelled from here).
std::vector<JobMenuItem> BuildJobMenuItems(const std::string& statusText, bool hasDebugUrl);

}  // namespace litch::ui
