#pragma once

#include <string>
#include <vector>

namespace litch::download {
class HttpFetcher;
}

// Telegram Bot API client (plan section 8): thin REST wrapper over
// HttpFetcher with JSON bodies via cJSON. Request URLs embed the bot
// token, so nothing here logs URLs or bodies -- method names and HTTP
// codes only (the logger also redacts the registered token secret).
namespace litch::telegram {

struct Update {
    long long updateId = 0;
    long long chatId = 0;
    long long messageId = 0;
    std::string text;            // message text (empty for callbacks)
    bool isCallback = false;
    std::string senderUsername;  // message/callback sender (@username or first name)
    std::string callbackId;      // callback_query id (answer target)
    std::string callbackData;    // e.g. "pause:<jobId>"
    long long callbackMessageId = 0;
};

struct ApiResult {
    bool ok = false;
    long httpCode = 0;
    long long errorCode = 0;  // Telegram error_code (401/409/429...)
    long long retryAfterSec = 0;
    std::string description;
    std::string body;
};

class TelegramClient {
public:
    TelegramClient(download::HttpFetcher& fetcher, std::string botToken);
    TelegramClient(const TelegramClient&) = delete;
    TelegramClient& operator=(const TelegramClient&) = delete;

    // One API call with a prebuilt JSON body ("{}" for bodiless methods).
    ApiResult Call(const std::string& method, const std::string& jsonBody, int timeoutSec = 30);

    bool GetMe(std::string* usernameOut, ApiResult* raw = nullptr);
    bool GetUpdates(long long offset, int serverTimeoutSec,
                    std::vector<Update>* updatesOut, ApiResult* raw = nullptr);
    bool SendMessage(long long chatId, const std::string& text,
                     const std::string& replyMarkupJson, long long* messageIdOut,
                     ApiResult* raw = nullptr);
    // Upload a local file as a document with a caption (Telegram caps
    // the caption at 1024 chars; callers truncate).
    bool SendDocument(long long chatId, const std::string& filePath, const std::string& caption,
                      ApiResult* raw = nullptr);
    bool EditMessageText(long long chatId, long long messageId, const std::string& text,
                         const std::string& replyMarkupJson, ApiResult* raw = nullptr);
    bool AnswerCallbackQuery(const std::string& callbackId, const std::string& text,
                             ApiResult* raw = nullptr);

private:
    std::string UrlFor(const std::string& method) const;

    download::HttpFetcher& fetcher_;
    std::string botToken_;
};

// Parse a getUpdates response envelope into updates (every result item is
// returned, also ones without message/callback, so callers can advance
// the offset past them). False on malformed JSON / missing result array.
bool ParseUpdatesJson(const std::string& json, std::vector<Update>* out);

// Fill ok/errorCode/description/retryAfterSec from a response envelope.
// Returns false when the body is not a Telegram envelope at all.
bool ParseApiEnvelope(const std::string& json, ApiResult* out);

}  // namespace litch::telegram
