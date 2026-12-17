#include "telegram/telegram_client.h"

#include <stdlib.h>

#include <cJSON.h>

#include "app/logger.h"
#include "download/http_fetcher.h"

namespace litch::telegram {
namespace {

std::string PrintJson(cJSON* obj) {
    char* text = cJSON_PrintUnformatted(obj);
    std::string out = text ? text : "";
    if (text) free(text);
    cJSON_Delete(obj);
    return out;
}

long long JsonNumber(const cJSON* obj, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (item && cJSON_IsNumber(item)) ? (long long)item->valuedouble : 0;
}

std::string JsonString(const cJSON* obj, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (item && cJSON_IsString(item) && item->valuestring) ? item->valuestring : "";
}

void ApplyEnvelope(const std::string& body, ApiResult* out) {
    if (!ParseApiEnvelope(body, out)) {
        out->ok = false;
        out->errorCode = out->httpCode;
        return;
    }
    // Transport-level HTTP errors without a Telegram envelope body keep
    // the HTTP code as the error code (callers branch on 401/409/429).
    if (!out->ok && out->errorCode == 0) out->errorCode = out->httpCode;
}

}  // namespace

TelegramClient::TelegramClient(download::HttpFetcher& fetcher, std::string botToken)
    : fetcher_(fetcher), botToken_(std::move(botToken)) {}

std::string TelegramClient::UrlFor(const std::string& method) const {
    return "https://api.telegram.org/bot" + botToken_ + "/" + method;
}

ApiResult TelegramClient::Call(const std::string& method, const std::string& jsonBody,
                               int timeoutSec) {
    ApiResult out;
    download::FetchResult fr = fetcher_.PostJson(UrlFor(method), jsonBody, timeoutSec);
    out.httpCode = fr.httpCode;
    out.body = fr.body;
    ApplyEnvelope(fr.body, &out);
    if (out.body.empty()) {
        out.ok = false;
        out.errorCode = fr.httpCode;
        out.description = fr.error;
    }
    // Successful long-polls repeat every few seconds for the whole
    // session; logging each one floods app.log. Log successes for
    // one-shot methods, failures always.
    if (out.ok && method == "getUpdates") {
        // quiet
    } else if (out.ok) {
        app::GetLogger().Info("telegram: %s http=%ld ok=1", method.c_str(), out.httpCode);
    } else {
        app::GetLogger().Warn("telegram: %s http=%ld err=%s", method.c_str(), out.httpCode,
                              out.description.c_str());
    }
    return out;
}

bool TelegramClient::GetMe(std::string* usernameOut, ApiResult* raw) {
    ApiResult result = Call("getMe", "{}", 20);
    if (raw) *raw = result;
    if (!result.ok) return false;
    cJSON* root = cJSON_Parse(result.body.c_str());
    if (!root) return false;
    const cJSON* res = cJSON_GetObjectItemCaseSensitive(root, "result");
    std::string username = res ? JsonString(res, "username") : "";
    cJSON_Delete(root);
    if (usernameOut) *usernameOut = username;
    return true;
}

bool TelegramClient::GetUpdates(long long offset, int serverTimeoutSec,
                                std::vector<Update>* updatesOut, ApiResult* raw) {
    cJSON* body = cJSON_CreateObject();
    cJSON_AddNumberToObject(body, "offset", (double)offset);
    cJSON_AddNumberToObject(body, "timeout", serverTimeoutSec);
    cJSON_AddNumberToObject(body, "limit", 100);
    cJSON* allowed = cJSON_CreateArray();
    cJSON_AddItemToArray(allowed, cJSON_CreateString("message"));
    cJSON_AddItemToArray(allowed, cJSON_CreateString("callback_query"));
    cJSON_AddItemToObject(body, "allowed_updates", allowed);
    // Curl timeout must outlast the server-side long-poll hold.
    ApiResult result = Call("getUpdates", PrintJson(body), serverTimeoutSec + 10);
    if (raw) *raw = result;
    if (!result.ok) return false;
    return ParseUpdatesJson(result.body, updatesOut);
}

bool TelegramClient::SendMessage(long long chatId, const std::string& text,
                                 const std::string& replyMarkupJson, long long* messageIdOut,
                                 ApiResult* raw) {
    cJSON* body = cJSON_CreateObject();
    cJSON_AddNumberToObject(body, "chat_id", (double)chatId);
    cJSON_AddStringToObject(body, "text", text.c_str());
    cJSON_AddBoolToObject(body, "disable_web_page_preview", 1);
    if (!replyMarkupJson.empty()) {
        cJSON* markup = cJSON_Parse(replyMarkupJson.c_str());
        if (markup) cJSON_AddItemToObject(body, "reply_markup", markup);
    }
    ApiResult result = Call("sendMessage", PrintJson(body), 20);
    if (raw) *raw = result;
    if (!result.ok) return false;
    if (messageIdOut) {
        cJSON* root = cJSON_Parse(result.body.c_str());
        const cJSON* res = root ? cJSON_GetObjectItemCaseSensitive(root, "result") : nullptr;
        *messageIdOut = res ? JsonNumber(res, "message_id") : 0;
        cJSON_Delete(root);
    }
    return true;
}

bool TelegramClient::SendDocument(long long chatId, const std::string& filePath,
                                  const std::string& caption, ApiResult* raw) {
    const std::vector<std::pair<std::string, std::string>> fields = {
        {"chat_id", std::to_string(chatId)},
        {"caption", caption},
        {"disable_content_type_detection", "true"},
    };
    download::FetchResult res = fetcher_.PostFile(UrlFor("sendDocument"), "document", filePath,
                                                  "text/plain", fields, 180);
    ApiResult result;
    result.body = res.body;
    if (!ParseApiEnvelope(res.body, &result)) {
        result.ok = false;
        result.httpCode = res.httpCode;
        result.description = res.error.empty() ? "sendDocument failed" : res.error;
    }
    if (result.httpCode == 0) result.httpCode = res.httpCode;
    if (result.ok) {
        app::GetLogger().Info("telegram: sendDocument http=%ld ok=1", result.httpCode);
    } else {
        std::string body = result.body.size() > 300 ? result.body.substr(0, 300) : result.body;
        app::GetLogger().Warn("telegram: sendDocument http=%ld err=%s body=%s", result.httpCode,
                              result.description.c_str(), body.c_str());
    }
    if (raw) *raw = result;
    return result.ok;
}

bool TelegramClient::EditMessageText(long long chatId, long long messageId,
                                     const std::string& text,
                                     const std::string& replyMarkupJson, ApiResult* raw) {
    cJSON* body = cJSON_CreateObject();
    cJSON_AddNumberToObject(body, "chat_id", (double)chatId);
    cJSON_AddNumberToObject(body, "message_id", (double)messageId);
    cJSON_AddStringToObject(body, "text", text.c_str());
    cJSON_AddBoolToObject(body, "disable_web_page_preview", 1);
    if (!replyMarkupJson.empty()) {
        cJSON* markup = cJSON_Parse(replyMarkupJson.c_str());
        if (markup) cJSON_AddItemToObject(body, "reply_markup", markup);
    }
    ApiResult result = Call("editMessageText", PrintJson(body), 20);
    if (raw) *raw = result;
    // Telegram answers "message is not modified" with a 400 when the text
    // and keyboard are unchanged; that is success for our purposes.
    if (!result.ok && result.errorCode == 400 &&
        result.description.find("not modified") != std::string::npos) {
        return true;
    }
    return result.ok;
}

bool TelegramClient::AnswerCallbackQuery(const std::string& callbackId, const std::string& text,
                                         ApiResult* raw) {
    cJSON* body = cJSON_CreateObject();
    cJSON_AddStringToObject(body, "callback_query_id", callbackId.c_str());
    cJSON_AddStringToObject(body, "text", text.c_str());
    ApiResult result = Call("answerCallbackQuery", PrintJson(body), 20);
    if (raw) *raw = result;
    return result.ok;
}

// ParseApiEnvelope / ParseUpdatesJson live in telegram_parse.cpp
// (host-testable without libcurl).

}  // namespace litch::telegram
