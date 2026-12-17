#include "ui/job_menu.h"

namespace litch::ui {

std::vector<JobMenuItem> BuildJobMenuItems(const std::string& statusText, bool hasDebugUrl) {
    std::vector<JobMenuItem> items;
    auto jobItem = [&items](const char* label, JobAction action) {
        items.push_back(JobMenuItem{label, action, true});
    };

    if (statusText == "active" || statusText == "waiting") {
        jobItem("Pause", JobAction::Pause);
        jobItem("Delete", JobAction::Delete);
    } else if (statusText == "paused") {
        jobItem("Resume", JobAction::Resume);
        jobItem("Delete", JobAction::Delete);
    } else if (statusText == "complete") {
        jobItem("Install", JobAction::Install);
        jobItem("Move file...", JobAction::MoveFile);
        jobItem("Delete", JobAction::Delete);
    } else if (statusText == "installed") {
        jobItem("Reinstall", JobAction::Install);
        jobItem("Move file...", JobAction::MoveFile);
        jobItem("Delete", JobAction::Delete);
    } else if (statusText == "install_failed") {
        jobItem("Install", JobAction::Install);
        jobItem("Move file...", JobAction::MoveFile);
        jobItem("Delete", JobAction::Delete);
    } else if (statusText == "waiting_install") {
        jobItem("Delete", JobAction::Delete);
    } else if (statusText == "update_ready") {
        // The updater owns the file, but the job can still be discarded
        // from the list (no BGFT task is pending after a handed-off
        // refusal; if one is pending, deleting the file breaks it).
        jobItem("Delete", JobAction::Delete);
    } else if (statusText == "installing") {
        // Nothing actionable: the download is done and the single
        // install worker owns the job until it finishes.
    } else if (statusText == "failed_verify") {
        jobItem("Retry", JobAction::Retry);
        jobItem("Move file...", JobAction::MoveFile);
        jobItem("Delete", JobAction::Delete);
    } else if (statusText == "error") {
        jobItem("Retry", JobAction::Retry);
        jobItem("Delete", JobAction::Delete);
    } else if (statusText == "none") {
        // No job selected: only the global action below.
    } else {
        jobItem("Delete", JobAction::Delete);
    }

    items.push_back(JobMenuItem{"Add from Debug URL", JobAction::AddDebugUrl, hasDebugUrl});
    return items;
}

}  // namespace litch::ui
