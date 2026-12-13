#include "telegram/telegram_client.h"

#include <cJSON.h>

// Pure response parsing for the Telegram client, split into its own
// translation unit so host tests can link it without libcurl (the
// network methods in telegram_client.cpp stay PS4-build only).

namespace litch::telegram {
namespace {

long long JsonNumber(const cJSON* obj, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (item && cJSON_IsNumber(item)) ? (long long)item->valuedouble : 0;
}

std::string JsonString(const cJSON* obj, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (item && cJSON_IsString(item) && item->valuestring) ? item->valuestring : "";
}

bool ParseMessageFields(const cJSON* message, Update* update) {
    if (!message || !cJSON_IsObject(message)) return false;
    update->messageId = JsonNumber(message, "message_id");
    const cJSON* chat = cJSON_GetObjectItemCaseSensitive(message, "chat");
    if (chat && cJSON_IsObject(chat)) update->chatId = JsonNumber(chat, "id");
    const cJSON* from = cJSON_GetObjectItemCaseSensitive(message, "from");
    if (from && cJSON_IsObject(from)) {
        std::string username = JsonString(from, "username");
        update->senderUsername =
            !username.empty() ? username : JsonString(from, "first_name");
    }
    return true;
}

}  // namespace

bool ParseApiEnvelope(const std::string& json, ApiResult* out) {
    cJSON* root = cJSON_Parse(json.c_str());
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON* okItem = cJSON_GetObjectItemCaseSensitive(root, "ok");
    if (!okItem || !cJSON_IsBool(okItem)) {
        cJSON_Delete(root);
        return false;
    }
    out->ok = cJSON_IsTrue(okItem);
    out->errorCode = JsonNumber(root, "error_code");
    out->description = JsonString(root, "description");
    const cJSON* params = cJSON_GetObjectItemCaseSensitive(root, "parameters");
    if (params && cJSON_IsObject(params)) {
        out->retryAfterSec = JsonNumber(params, "retry_after");
    }
    cJSON_Delete(root);
    return true;
}

bool ParseUpdatesJson(const std::string& json, std::vector<Update>* out) {
    if (!out) return false;
    out->clear();
    cJSON* root = cJSON_Parse(json.c_str());
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON* result = cJSON_GetObjectItemCaseSensitive(root, "result");
    if (!result || !cJSON_IsArray(result)) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON* item = nullptr;
    cJSON_ArrayForEach(item, result) {
        Update update;
        update.updateId = JsonNumber(item, "update_id");

        const cJSON* message = cJSON_GetObjectItemCaseSensitive(item, "message");
        if (message && ParseMessageFields(message, &update)) {
            update.text = JsonString(message, "text");
        }

        const cJSON* callback = cJSON_GetObjectItemCaseSensitive(item, "callback_query");
        if (callback && cJSON_IsObject(callback)) {
            update.isCallback = true;
            const cJSON* from = cJSON_GetObjectItemCaseSensitive(callback, "from");
            if (from && cJSON_IsObject(from) && update.senderUsername.empty()) {
                std::string username = JsonString(from, "username");
                update.senderUsername =
                    !username.empty() ? username : JsonString(from, "first_name");
            }
            update.callbackId = JsonString(callback, "id");
            update.callbackData = JsonString(callback, "data");
            const cJSON* cbMessage = cJSON_GetObjectItemCaseSensitive(callback, "message");
            if (cbMessage && ParseMessageFields(cbMessage, &update)) {
                update.callbackMessageId = update.messageId;
            }
        }
        out->push_back(update);
    }
    cJSON_Delete(root);
    return true;
}

}  // namespace litch::telegram
