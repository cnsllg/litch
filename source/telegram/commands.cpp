#include "telegram/commands.h"

#include "app/i18n.h"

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
    // Split into whitespace-separated tokens first: links are often broken
    // by spaces (file names) and are rejoined below.
    std::vector<std::string> tokens;
    size_t i = 0;
    while (i < text.size()) {
        size_t j = text.find_first_of(" \t\r\n", i);
        if (j == std::string::npos) j = text.size();
        if (j > i) tokens.push_back(text.substr(i, j - i));
        i = j + 1;
    }
    std::vector<std::string> urls;
    for (size_t t = 0; t < tokens.size(); ++t) {
        std::string token = TrimToken(tokens[t]);
        if (!StartsWithUrl(token)) continue;
        // A link pasted with spaces is cut at the first one. When a later
        // token completes it as a .pkg link, rejoin those tokens with
        // %20 - but only then, so plain prose after a URL is untouched.
        if (token.find(".pkg") == std::string::npos) {
            size_t pkgToken = std::string::npos;
            for (size_t k = t + 1; k < tokens.size() && k <= t + 12; ++k) {
                if (StartsWithUrl(tokens[k])) break;
                if (tokens[k].find(".pkg") != std::string::npos) {
                    pkgToken = k;
                    break;
                }
            }
            if (pkgToken != std::string::npos) {
                for (size_t k = t + 1; k <= pkgToken; ++k) token += "%20" + tokens[k];
                token = TrimToken(token);
                t = pkgToken;
            }
        }
        urls.push_back(token);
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

// Compact decimal sizes for the progress card ("3.65GB", "55.18MB/s").
std::string FormatCompactBytes(long long bytes) {
    if (bytes < 0) bytes = 0;
    char buf[64];
    if (bytes >= 1000000000LL) {
        snprintf(buf, sizeof(buf), "%.2fGB", (double)bytes / 1e9);
    } else if (bytes >= 1000000LL) {
        snprintf(buf, sizeof(buf), "%.2fMB", (double)bytes / 1e6);
    } else if (bytes >= 1000LL) {
        snprintf(buf, sizeof(buf), "%.2fKB", (double)bytes / 1e3);
    } else {
        snprintf(buf, sizeof(buf), "%lldB", bytes);
    }
    return buf;
}

// "6s" / "7m 13s" / "1d 4m 57s" (owner card template, in English).
std::string FormatCardDuration(long long secs) {
    if (secs < 0) secs = 0;
    char buf[64];
    long long d = secs / 86400;
    long long h = (secs % 86400) / 3600;
    long long m = (secs % 3600) / 60;
    long long s = secs % 60;
    if (d > 0 && h > 0) {
        snprintf(buf, sizeof(buf), "%lldd %lldh %lldm %llds", d, h, m, s);
    } else if (d > 0) {
        snprintf(buf, sizeof(buf), "%lldd %lldm %llds", d, m, s);
    } else if (h > 0) {
        snprintf(buf, sizeof(buf), "%lldh %lldm %llds", h, m, s);
    } else if (m > 0) {
        snprintf(buf, sizeof(buf), "%lldm %llds", m, s);
    } else {
        snprintf(buf, sizeof(buf), "%llds", s);
    }
    return buf;
}

std::string HostFromUrl(const std::string& url) {
    size_t p = url.find("://");
    if (p == std::string::npos) return "";
    std::string rest = url.substr(p + 3);
    size_t sep = rest.find("::");
    if (sep != std::string::npos) rest = rest.substr(0, sep);
    size_t end = rest.find_first_of("/?#");
    std::string host = end == std::string::npos ? rest : rest.substr(0, end);
    size_t at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1);
    size_t colon = host.rfind(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    return host;
}

// "#MediaFire"-style tag from a host name (special cases, else
// capitalized first domain label); "" when nothing usable remains.
std::string HostTag(const std::string& host) {
    std::string h = host;
    if (h.rfind("www.", 0) == 0) h = h.substr(4);
    std::string base = h.substr(0, h.find('.'));
    std::string clean;
    for (char c : base) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            clean += (char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        }
    }
    if (clean.empty()) return "";
    if (clean == "mediafire") return "MediaFire";
    if (clean == "github") return "GitHub";
    clean[0] = (char)(clean[0] - 'a' + 'A');
    return clean;
}

std::string ProgressBar12(double frac) {
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    int filled = (int)(frac * 12.0 + 0.5);
    std::string out = "[";
    for (int i = 0; i < filled; ++i) out += "\xE2\x96\x88";       // U+2588 full block
    for (int i = filled; i < 12; ++i) out += "\xE2\x96\xA1";      // U+25A1 white square
    out += "]";
    return out;
}

const char* StatusLabel(const std::string& statusText) {
    if (statusText == "active") return app::T("Downloading");
    if (statusText == "waiting") return app::T("Waiting");
    if (statusText == "paused") return app::T("Paused");
    if (statusText == "complete") return app::T("Complete");
    if (statusText == "installing") return app::T("Installing");
    if (statusText == "bgft") return app::T("Background install");
    if (statusText == "waiting_install") return app::T("Waiting for install");
    if (statusText == "installed") return app::T("Installed");
    if (statusText == "install_failed") return app::T("Install failed");
    if (statusText == "cancelled") return app::T("Cancelled");
    return app::T("Failed");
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
    if (statusText == "installing" || statusText == "waiting_install") {
        // Install already queued/running: pause/cancel would race the
        // install worker, so only refresh makes sense here.
        AddButton(row, app::T("Status"), "status:" + jobId);
    } else if (statusText == "bgft") {
        // System-owned task: only cancellation (unregister) makes sense.
        AddButton(row, app::T("Cancel"), "cancel:" + jobId);
        AddButton(row, app::T("Status"), "status:" + jobId);
    } else {
        if (statusText == "paused") {
            AddButton(row, app::T("Resume"), "resume:" + jobId);
        } else {
            AddButton(row, app::T("Pause"), "pause:" + jobId);
        }
        AddButton(row, app::T("Cancel"), "cancel:" + jobId);
        AddButton(row, app::T("Status"), "status:" + jobId);
    }
    cJSON_AddItemToArray(keyboard, row);
    cJSON_AddItemToObject(root, "inline_keyboard", keyboard);
    return PrintJson(root);
}

std::string FormatJobCard(const TelegramJobInfo& job) {
    std::string name = job.filename.empty() ? job.id : job.filename;
    if (job.statusText == "complete") {
        return std::string(app::T("Download complete")) + "\n" + name + "\n" + FormatBytes(job.total);
    }
    if (job.statusText == "error" || job.statusText == "failed_verify") {
        std::string reason = job.errorText.empty() ? job.statusText : job.errorText;
        return std::string(app::T("Download failed")) + "\n" + name + "\n" + reason;
    }
    if (job.statusText == "cancelled") {
        return std::string(app::T("Cancelled")) + "\n" + name;
    }
    if (job.statusText == "installing") {
        return std::string(app::T("Installing")) + "\n" + name;
    }
    if (job.statusText == "installed") {
        return std::string(app::T("Installed")) + "\n" + name + "\n" + FormatBytes(job.total);
    }
    if (job.statusText == "install_failed") {
        std::string reason = job.errorText.empty() ? job.statusText : job.errorText;
        return std::string(app::T("Install failed")) + "\n" + name + "\n" + reason;
    }
    // Progress card: owner template (Dec 2026) written in English per
    // repo language policy and adapted to the data Litch actually
    // has. Fields that cannot be measured on PS4 (CPU/RAM load, upload
    // totals, web monitor) are omitted rather than faked; the Status
    // System block only shows known values.
    const char* verb = StatusLabel(job.statusText);

    const double pct =
        job.total > 0 ? (double)job.done * 100.0 / (double)job.total : 0.0;
    const double frac = job.total > 0 ? (double)job.done / (double)job.total : 0.0;

    std::string out = name + "\n";
    auto addLine = [&out](const std::string& line) { out += line + "\n"; };

    out += std::string("🙂 ") + app::T("User") + "  ";
    if (!job.senderLabel.empty()) {
        if (job.senderLabel[0] != '@' &&
            job.senderLabel.find(' ') == std::string::npos) {
            out += "@";
        }
        out += job.senderLabel + " ";
    }
    out += "⏳Litch PS4\n";

    char line[512];
    if (job.total > 0) {
        snprintf(line, sizeof(line), "💡 %s  %s.. (%.2f%%)", app::T("Status"), verb, pct);
    } else {
        snprintf(line, sizeof(line), "💡 %s  %s..", app::T("Status"), verb);
    }
    addLine(line);
    addLine(std::string("⚡️ ") + app::T("Progress") + "  " + ProgressBar12(frac));

    long long elapsed = 0;
    if (job.nowEpoch > 0 && job.createdEpoch > 0 && job.nowEpoch >= job.createdEpoch) {
        elapsed = job.nowEpoch - job.createdEpoch;
    }
    std::string etaText = "-";
    if (job.speed > 0 && job.total > job.done) {
        etaText = FormatCardDuration((job.total - job.done) / job.speed);
    } else if (job.total > 0 && job.done >= job.total) {
        etaText = FormatCardDuration(0);
    }
    addLine(std::string("☀️ ") + app::T("Time / ETA") + "  " + FormatCardDuration(elapsed) +
            " / " + etaText);
    addLine(std::string("🌱 ") + app::T("Downloaded") + "  " + FormatCompactBytes(job.done) +
            " / " + (job.total > 0 ? FormatCompactBytes(job.total) : std::string("--")));

    const std::string host = HostFromUrl(job.originUrl);
    if (!host.empty()) addLine(std::string("⬇️ ") + app::T("Download from") + "  " + host);
    addLine(std::string("⚡️ ") + app::T("Speed") + "  " +
            (job.speed > 0 ? FormatCompactBytes(job.speed) + "/s" : std::string("-")));
    addLine(std::string("🪐 ") + app::T("Engine") + "  aria2 1.37.0");
    std::string mode = std::string("🎀 ") + app::T("Mode") + "  #Download";
    std::string tag = HostTag(host);
    if (!tag.empty()) mode += " #" + tag;
    addLine(mode);

    const bool hasSystem = job.freeDiskBytes >= 0 || job.aggregateSpeed >= 0 ||
                           job.uptimeSeconds >= 0 || job.totalDownloadedBytes >= 0;
    if (hasSystem) {
        out += std::string("\n🏠 ") + app::T("Status System") + "\n";
        if (job.freeDiskBytes >= 0) {
            addLine(std::string("🎀 ") + app::T("Free disk") + "  " +
                    FormatCompactBytes(job.freeDiskBytes));
        }
        if (job.aggregateSpeed >= 0) {
            addLine(std::string("⬇️ ") + app::T("Download") + "  " +
                    FormatCompactBytes(job.aggregateSpeed) + "/s");
        }
        if (job.uptimeSeconds >= 0) {
            addLine(std::string("☀️ ") + app::T("Uptime") + "  " +
                    FormatCardDuration(job.uptimeSeconds));
        }
        if (job.totalDownloadedBytes >= 0) {
            addLine(std::string("⬇️ ") + app::T("Total download") + "  " +
                    FormatCompactBytes(job.totalDownloadedBytes));
        }
    }
    if (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}

std::string FormatFinalMessage(const TelegramJobInfo& job) {
    std::string name = job.filename.empty() ? job.id : job.filename;
    if (job.statusText == "complete") {
        std::string text = app::TF("Download complete: %s (%s)", name.c_str(),
                                   FormatBytes(job.total).c_str());
        // A complete job can still carry an actionable note (e.g. an update
        // package that must go through /data/pkg + Package Installer).
        if (!job.errorText.empty()) text += "\n" + job.errorText;
        return text;
    }
    if (job.statusText == "cancelled") {
        return app::TF("Download cancelled: %s", name.c_str());
    }
    if (job.statusText == "installed") {
        return app::TF("Download complete and installed: %s (%s)", name.c_str(),
                       FormatBytes(job.total).c_str());
    }
    if (job.statusText == "install_failed") {
        std::string reason = job.errorText.empty() ? job.statusText : job.errorText;
        return app::TF("Download complete but install failed: %s - %s", name.c_str(),
                       reason.c_str());
    }
    std::string reason = job.errorText.empty() ? job.statusText : job.errorText;
    return app::TF("Download failed: %s - %s", name.c_str(), reason.c_str());
}

std::string FormatStatusList(const std::vector<TelegramJobInfo>& jobs) {
    if (jobs.empty()) return app::T("No jobs yet. Send a download link to add one.");
    std::string out = app::TF("Jobs (%d):", (int)jobs.size());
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
    return app::T(
        "Litch download bot\n"
        "Send a download link (or several, one per line) and it will be "
        "queued on the PS4.\n\n"
        "Commands:\n"
        "/add <url> - queue a download\n"
        "/status - list jobs with progress\n"
        "/pause [no|id] - pause a job (default: the downloading one)\n"
        "/resume [no|id] - resume a paused job\n"
        "/cancel [no|id] - cancel and delete partial files\n"
        "/help - this text\n"
        "Job numbers are the ones shown by /status.");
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

std::string BuildErrorReportMessage(const std::string& filename, const std::string& statusText,
                                    const std::string& errorText,
                                    const std::vector<std::string>& contextLines,
                                    const std::vector<std::string>& logLines,
                                    size_t maxChars) {
    const char* kMaintainer = "@d_fordlalatina";
    std::string head = "Litch error report\n";
    head += "File: " + (filename.empty() ? std::string("(unknown)") : filename) + "\n";
    head += "Status: " + statusText;
    if (!errorText.empty()) head += " - " + errorText;
    head += "\n";
    for (const auto& line : contextLines) head += line + "\n";
    head += "\n";
    std::string foot = "\n\nSend this log to " + std::string(kMaintainer) +
                       " on Telegram so the bug can be identified and fixed.";
    if (maxChars <= head.size() + foot.size() + 16) maxChars = head.size() + foot.size() + 16;

    // Newest log lines last; keep as many whole trailing lines as fit.
    std::string tail;
    bool truncated = false;
    for (auto it = logLines.rbegin(); it != logLines.rend(); ++it) {
        const std::string line = *it + "\n";
        if (head.size() + line.size() + tail.size() + foot.size() > maxChars) {
            truncated = true;
            break;
        }
        tail = line + tail;
    }
    if (truncated) tail = "...\n" + tail;
    return head + tail + foot;
}

std::string BuildErrorReportCaption(const std::string& filename, const std::string& statusText,
                                    const std::string& errorText) {
    const char* kMaintainer = "@d_fordlalatina";
    const size_t kMax = 1024;
    std::string head = "Litch error report\n" +
                       (filename.empty() ? std::string("(unknown)") : filename) + "\n" +
                       statusText + (errorText.empty() ? "" : ": " + errorText) + "\n\n";
    std::string foot = "Send this log to " + std::string(kMaintainer) +
                       " on Telegram so the bug can be identified and fixed.";
    if (head.size() + foot.size() > kMax) {
        head = head.substr(0, kMax - foot.size() - 5) + "...\n";
    }
    return head + foot;
}

}  // namespace litch::telegram
