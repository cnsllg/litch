#pragma once

#include <string>
#include <vector>

#include <stdint.h>

// Command parsing and message formatting for the Telegram poller
// (plan section 8.2). Pure functions over plain data so they are
// host-testable without the download engine.
namespace litch::telegram {

enum class CommandKind {
    None,
    Start,
    Help,
    Pair,
    Add,    // urls filled (also used for bare-URL messages)
    Status,
    Pause,
    Resume,
    Cancel,
};

struct TelegramCommand {
    CommandKind kind = CommandKind::None;
    std::string arg;                 // /pair code, or /pause|resume|cancel job ref
    std::vector<std::string> urls;   // /add and bare-URL messages (each becomes a job)
};

// Parse one chat message. URLs keep any "::password" suffix intact for
// the resolver (never logged; see util::RedactUrlPassword).
TelegramCommand ParseTelegramCommand(const std::string& text);

// Plain job snapshot for formatting (converted from download JobView).
struct TelegramJobInfo {
    std::string id;
    std::string originUrl;
    std::string filename;
    std::string statusText;  // waiting|active|paused|complete|error|failed_verify|cancelled
    std::string errorText;
    int64_t done = 0;
    int64_t total = 0;
    int speed = 0;
    long long createdEpoch = 0;
    std::string subdir;  // shared folder for folder jobs (Phase 9)

    // Progress-card context (filled by the poller; -1/empty = unknown,
    // the corresponding card line is then omitted).
    std::string senderLabel;          // who queued it ("User" line)
    long long nowEpoch = 0;
    long long freeDiskBytes = -1;     // Status System: Free disk
    long long totalDownloadedBytes = -1;
    long long aggregateSpeed = -1;    // bytes/s summed over all jobs
    long long uptimeSeconds = -1;
};

bool IsTerminalStatus(const std::string& statusText);
int JobPercent(const TelegramJobInfo& job);

// "pause:<jobId>" style inline keyboard JSON for a job card. Empty
// string for terminal jobs (no buttons make sense there).
std::string BuildJobKeyboardJson(const std::string& jobId, const std::string& statusText);

std::string FormatJobCard(const TelegramJobInfo& job);
std::string FormatFinalMessage(const TelegramJobInfo& job);
std::string FormatStatusList(const std::vector<TelegramJobInfo>& jobs);
std::string FormatHelpText();

// Automatic error report (sent to the paired chat when a download or
// install fails): a short caption naming the job/status plus the tail
// of app.log, truncated to maxChars (Telegram's 4096-char message
// limit), and instructions to forward it to the maintainer handle.
std::string BuildErrorReportMessage(const std::string& filename, const std::string& statusText,
                                    const std::string& errorText,
                                    const std::vector<std::string>& contextLines,
                                    const std::vector<std::string>& logLines,
                                    size_t maxChars);

// Short caption for the error-report document (Telegram caps
// captions at 1024 chars): what failed plus the forward-to-maintainer
// instructions.
std::string BuildErrorReportCaption(const std::string& filename, const std::string& statusText,
                                    const std::string& errorText);

enum JobSelectMode { kSelectForPause = 0, kSelectForResume = 1, kSelectForCancel = 2 };

// Resolve a /pause|/resume|/cancel argument to a job index:
// empty -> sensible default for the mode; digits -> 1-based index into
// jobs (same numbering as /status); otherwise exact id or unique
// id-substring match. Returns -1 when nothing matches.
int SelectJobIndex(const std::string& arg, const std::vector<TelegramJobInfo>& jobs, int mode);

}  // namespace litch::telegram
