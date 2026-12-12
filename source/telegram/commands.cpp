#include "telegram/commands.h"

#include <stdlib.h>

#include <cJSON.h>

namespace litch::telegram {
namespace {

std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string LowerPrefix(const std::string& s, size_t n) {
    std::string out = s.substr(0, n);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return out;
}

bool StartsWithUrl(const std::string& token) {
    return LowerPrefix(token, 7) == "http://" || LowerPrefix(token, 8) == "https://";
}

std::string TrimToken(const std::string& token) {
    std::string out = Trim(token);
    if (!out.empty() && out.front() == '<') out.erase(out.begin());
    if (!out.empty() && out.back() == '>') out.pop_back();
    while (!out.empty()) {
        char c = out.back();
        if (c == '.' || c == ',' || c == ';' || c == '!' || c == '?') {
            out.pop_back();
        } else {
            break;
        }
    }
    return out;
}

std::vector<std::string> ExtractUrls(const std::string& text) {
    std::vector<std::string> urls;
    size_t i = 0;
    while (i < text.size()) {
        size_t j = text.find_first_of(" \t\r\n", i);
        if (j == std::string::npos) j = text.size();
        std::string token = TrimToken(text.substr(i, j - i));
        if (StartsWithUrl(token)) urls.push_back(token);
        i = j + 1;
    }
    return urls;
}

std::string FormatBytes(int64_t bytes) {
    if (bytes < 0) bytes = 0;
    char buf[64];
    if (bytes >= (1LL << 30)) {
        snprintf(buf, sizeof(buf), "%.2f GiB", bytes / 1073741824.0);
    } else if (bytes >= (1LL << 20)) {
        snprintf(buf, sizeof(buf), "%.1f MiB", bytes / 1048576.0);
    } else if (bytes >= (1LL << 10)) {
        snprintf(buf, sizeof(buf), "%.1f KiB", bytes / 1024.0);
    } else {
        snprintf(buf, sizeof(buf), "%lld B", (long long)bytes);
    }
    return buf;
}

const char* StatusLabel(const std::string& statusText) {
    if (statusText == "active") return "Downloading";
    if (statusText == "waiting") return "Waiting";
    if (statusText == "paused") return "Paused";
    if (statusText == "complete") return "Complete";
    if (statusText == "installing") return "Installing";
    if (statusText == "installed") return "Installed";
    if (statusText == "install_failed") return "Install failed";
    if (statusText == "cancelled") return "Cancelled";
    return "Failed";
}

std::string PrintJson(cJSON* obj) {
    char* text = cJSON_PrintUnformatted(obj);
    std::string out = text ? text : "";
    if (text) free(text);
    cJSON_Delete(obj);
    return out;
}

void AddButton(cJSON* row, const char* label, const std::string& data) {
    cJSON* btn = cJSON_CreateObject();
    cJSON_AddStringToObject(btn, "text", label);
    cJSON_AddStringToObject(btn, "callback_data", data.c_str());
    cJSON_AddItemToArray(row, btn);
}

}  // namespace

TelegramCommand ParseTelegramCommand(const std::string& text) {
    TelegramCommand cmd;
    std::string trimmed = Trim(text);
    if (trimmed.empty()) return cmd;

    if (trimmed[0] == '/') {
        size_t sp = trimmed.find_first_of(" \t\r\n");
        std::string token = sp == std::string::npos ? trimmed : trimmed.substr(0, sp);
        std::string rest = sp == std::string::npos ? "" : Trim(trimmed.substr(sp + 1));
        // "/start@BotName" form: drop the @mention suffix.
        size_t at = token.find('@');
        if (at != std::string::npos) token = token.substr(0, at);

        if (token == "/start") {
            cmd.kind = CommandKind::Start;
        } else if (token == "/help") {
            cmd.kind = CommandKind::Help;
        } else if (token == "/pair") {
            cmd.kind = CommandKind::Pair;
            cmd.arg = Trim(rest);
        } else if (token == "/add") {
            cmd.kind = CommandKind::Add;
            cmd.urls = ExtractUrls(rest);
        } else if (token == "/status") {
            cmd.kind = CommandKind::Status;
        } else if (token == "/pause" || token == "/resume" || token == "/cancel") {
            cmd.kind = token == "/pause"   ? CommandKind::Pause
                       : token == "/resume" ? CommandKind::Resume
                                            : CommandKind::Cancel;
            cmd.arg = Trim(rest);
            size_t wsp = cmd.arg.find_first_of(" \t\r\n");
            if (wsp != std::string::npos) cmd.arg = cmd.arg.substr(0, wsp);
        }
        if (cmd.kind != CommandKind::None) return cmd;
        // Unknown slash command: treat as plain text (maybe with URLs).
    }

    cmd.urls = ExtractUrls(trimmed);
    if (!cmd.urls.empty()) cmd.kind = CommandKind::Add;
    return cmd;
}

bool IsTerminalStatus(const std::string& statusText) {
    return statusText == "complete" || statusText == "error" ||
           statusText == "failed_verify" || statusText == "cancelled" ||
           statusText == "installed" || statusText == "install_failed";
}

int JobPercent(const TelegramJobInfo& job) {
    if (job.total <= 0) return 0;
    long long pct = (long long)((double)job.done * 100.0 / (double)job.total);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return (int)pct;
}

std::string BuildJobKeyboardJson(const std::string& jobId, const std::string& statusText) {
    if (IsTerminalStatus(statusText)) return "";
    cJSON* root = cJSON_CreateObject();
    cJSON* keyboard = cJSON_CreateArray();
    cJSON* row = cJSON_CreateArray();
    if (statusText == "paused") {
        AddButton(row, "Resume", "resume:" + jobId);
    } else {
        AddButton(row, "Pause", "pause:" + jobId);
    }
    AddButton(row, "Cancel", "cancel:" + jobId);
    AddButton(row, "Status", "status:" + jobId);
    cJSON_AddItemToArray(keyboard, row);
    cJSON_AddItemToObject(root, "inline_keyboard", keyboard);
    return PrintJson(root);
}

std::string FormatJobCard(const TelegramJobInfo& job) {
    std::string name = job.filename.empty() ? job.id : job.filename;
    if (job.statusText == "complete") {
        return "Download complete\n" + name + "\n" + FormatBytes(job.total);
    }
    if (job.statusText == "error" || job.statusText == "failed_verify") {
        std::string reason = job.errorText.empty() ? job.statusText : job.errorText;
        return "Download failed\n" + name + "\n" + reason;
    }
    if (job.statusText == "cancelled") {
        return "Cancelled\n" + name;
    }
    if (job.statusText == "installing") {
        return "Installing\n" + name;
    }
    if (job.statusText == "installed") {
        return "Installed\n" + name + "\n" + FormatBytes(job.total);
    }
    if (job.statusText == "install_failed") {
        std::string reason = job.errorText.empty() ? job.statusText : job.errorText;
        return "Install failed\n" + name + "\n" + reason;
    }
    char line[256];
    snprintf(line, sizeof(line), "%s %d%% (%s / %s)", StatusLabel(job.statusText),
             JobPercent(job), FormatBytes(job.done).c_str(), FormatBytes(job.total).c_str());
    std::string out = name + "\n" + line;
    if (job.statusText == "active" && job.speed > 0) {
        out += "\n" + FormatBytes(job.speed) + "/s";
    }
    return out;
}

std::string FormatFinalMessage(const TelegramJobInfo& job) {
    std::string name = job.filename.empty() ? job.id : job.filename;
    if (job.statusText == "complete") {
        return "Download complete: " + name + " (" + FormatBytes(job.total) + ")";
    }
    if (job.statusText == "cancelled") {
        return "Download cancelled: " + name;
    }
    if (job.statusText == "installed") {
        return "Download complete and installed: " + name + " (" + FormatBytes(job.total) + ")";
    }
    if (job.statusText == "install_failed") {
        std::string reason = job.errorText.empty() ? job.statusText : job.errorText;
        return "Download complete but install failed: " + name + " — " + reason;
    }
    std::string reason = job.errorText.empty() ? job.statusText : job.errorText;
    return "Download failed: " + name + " — " + reason;
}

std::string FormatStatusList(const std::vector<TelegramJobInfo>& jobs) {
    if (jobs.empty()) return "No jobs yet. Send a download link to add one.";
    std::string out = "Jobs (" + std::to_string(jobs.size()) + "):";
    for (size_t i = 0; i < jobs.size(); ++i) {
        const TelegramJobInfo& job = jobs[i];
        std::string name = job.filename.empty() ? job.id : job.filename;
        char suffix[256];
        if (job.statusText == "complete" || job.statusText == "error" ||
            job.statusText == "failed_verify" || job.statusText == "cancelled") {
            snprintf(suffix, sizeof(suffix), " — %s", StatusLabel(job.statusText));
        } else {
            snprintf(suffix, sizeof(suffix), " — %s %d%%", StatusLabel(job.statusText),
                     JobPercent(job));
        }
        std::string row = "\n" + std::to_string(i + 1) + ". " + name + suffix;
        // Telegram message limit is 4096 chars; leave headroom.
        if (out.size() + row.size() > 3500) break;
        out += row;
    }
    return out;
}

std::string FormatHelpText() {
    return "Litch download bot\n"
           "Send a download link (or several, one per line) and it will be "
           "queued on the PS4.\n\n"
           "Commands:\n"
           "/add <url> — queue a download\n"
           "/status — list jobs with progress\n"
           "/pause [no|id] — pause a job (default: the downloading one)\n"
           "/resume [no|id] — resume a paused job\n"
           "/cancel [no|id] — cancel and delete partial files\n"
           "/help — this text\n"
           "Job numbers are the ones shown by /status.";
}

int SelectJobIndex(const std::string& arg, const std::vector<TelegramJobInfo>& jobs, int mode) {
    if (jobs.empty()) return -1;
    std::string wanted = Trim(arg);
    if (!wanted.empty()) {
        bool digits = wanted.find_first_not_of("0123456789") == std::string::npos;
        if (digits) {
            long n = strtol(wanted.c_str(), nullptr, 10);
            if (n >= 1 && n <= (long)jobs.size()) return (int)n - 1;
        }
        for (size_t i = 0; i < jobs.size(); ++i) {
            if (jobs[i].id == wanted) return (int)i;
        }
        int found = -1;
        for (size_t i = 0; i < jobs.size(); ++i) {
            if (jobs[i].id.find(wanted) != std::string::npos) {
                if (found >= 0) return -1;  // ambiguous
                found = (int)i;
            }
        }
        return found;
    }
    if (mode == kSelectForPause) {
        for (size_t i = 0; i < jobs.size(); ++i) {
            if (jobs[i].statusText == "active" || jobs[i].statusText == "waiting")
                return (int)i;
        }
        return -1;
    }
    if (mode == kSelectForResume) {
        for (size_t i = 0; i < jobs.size(); ++i) {
            if (jobs[i].statusText == "paused") return (int)i;
        }
        return -1;
    }
    return (int)jobs.size() - 1;  // cancel defaults to the newest job
}

}  // namespace litch::telegram
