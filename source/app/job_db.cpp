#include "app/job_db.h"

#include <cJSON.h>
#include <time.h>

#include "app/logger.h"
#include "platform/util_fs.h"

namespace litch::app {
namespace {

std::string GetStr(cJSON* o, const char* k) {
    cJSON* v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    return (v && cJSON_IsString(v) && v->valuestring) ? v->valuestring : "";
}

long long GetInt(cJSON* o, const char* k, long long dflt) {
    cJSON* v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    return (v && cJSON_IsNumber(v)) ? (long long)v->valuedouble : dflt;
}

}  // namespace

bool JobDb::Load(const std::string& path) {
    path_ = path;
    jobs_.clear();
    std::string data;
    if (!util::ReadFile(path, &data)) {
        return Save();  // create an empty v1 file
    }
    cJSON* root = cJSON_Parse(data.c_str());
    if (!root) {
        // Back up the corrupt file instead of overwriting it directly.
        std::string backup = path + ".corrupt";
        rename(path.c_str(), backup.c_str());
        GetLogger().Warn("jobs.json is corrupt, backed up to %s; starting empty",
                         backup.c_str());
        return Save();
    }
    cJSON* arr = cJSON_GetObjectItemCaseSensitive(root, "jobs");
    if (arr && cJSON_IsArray(arr)) {
        cJSON* item = nullptr;
        cJSON_ArrayForEach(item, arr) {
            JobRecord j;
            j.id = GetStr(item, "id");
            j.gid = GetStr(item, "gid");
            j.origin_url = GetStr(item, "origin_url");
            j.filename = GetStr(item, "filename");
            j.subdir = GetStr(item, "subdir");
            j.storage_root = GetStr(item, "storage_root");
            j.content_id = GetStr(item, "content_id");
            j.title_id = GetStr(item, "title_id");
            j.moved_path = GetStr(item, "moved_path");
            j.status = GetStr(item, "status");
            if (j.status.empty()) j.status = "waiting";
            j.task_id = GetInt(item, "task_id", 0);
            j.attempts = (int)GetInt(item, "attempts", 0);
            j.created_at = GetInt(item, "created_at", 0);
            if (!j.id.empty()) jobs_.push_back(j);
        }
    }
    cJSON_Delete(root);
    return true;
}

bool JobDb::Save() const {
    if (path_.empty()) return false;
    cJSON* root = cJSON_CreateObject();
    if (!root) return false;
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON* arr = cJSON_AddArrayToObject(root, "jobs");
    for (const auto& j : jobs_) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", j.id.c_str());
        cJSON_AddStringToObject(o, "gid", j.gid.c_str());
        cJSON_AddStringToObject(o, "origin_url", j.origin_url.c_str());
        cJSON_AddStringToObject(o, "filename", j.filename.c_str());
        if (!j.subdir.empty()) cJSON_AddStringToObject(o, "subdir", j.subdir.c_str());
        if (!j.storage_root.empty())
            cJSON_AddStringToObject(o, "storage_root", j.storage_root.c_str());
        if (!j.content_id.empty()) cJSON_AddStringToObject(o, "content_id", j.content_id.c_str());
        if (!j.title_id.empty()) cJSON_AddStringToObject(o, "title_id", j.title_id.c_str());
        if (!j.moved_path.empty()) cJSON_AddStringToObject(o, "moved_path", j.moved_path.c_str());
        cJSON_AddStringToObject(o, "status", j.status.c_str());
        if (j.task_id > 0) cJSON_AddNumberToObject(o, "task_id", (double)j.task_id);
        cJSON_AddNumberToObject(o, "attempts", j.attempts);
        cJSON_AddNumberToObject(o, "created_at", (double)j.created_at);
        cJSON_AddItemToArray(arr, o);
    }
    char* text = cJSON_Print(root);
    bool ok = false;
    if (text) {
        ok = util::WriteFileAtomic(path_, text);
        cJSON_free(text);
    }
    cJSON_Delete(root);
    return ok;
}

void JobDb::Add(JobRecord job) {
    if (job.created_at == 0) job.created_at = (long long)time(nullptr);
    if (job.status.empty()) job.status = "waiting";
    jobs_.push_back(job);
}

bool JobDb::UpdateStatus(const std::string& id, const std::string& status) {
    for (auto& j : jobs_) {
        if (j.id == id) {
            j.status = status;
            return true;
        }
    }
    return false;
}

bool JobDb::SetPkgIdentity(const std::string& id, const std::string& contentId,
                           const std::string& titleId) {
    for (auto& j : jobs_) {
        if (j.id == id) {
            if (!contentId.empty()) j.content_id = contentId;
            if (!titleId.empty()) j.title_id = titleId;
            return true;
        }
    }
    return false;
}

bool JobDb::SetMovedPath(const std::string& id, const std::string& movedPath) {
    for (auto& j : jobs_) {
        if (j.id == id) {
            j.moved_path = movedPath;
            return true;
        }
    }
    return false;
}

bool JobDb::SetStorageRoot(const std::string& id, const std::string& storageRoot) {
    for (auto& j : jobs_) {
        if (j.id == id) {
            j.storage_root = storageRoot;
            return true;
        }
    }
    return false;
}

bool JobDb::SetAttempts(const std::string& id, int attempts) {
    for (auto& j : jobs_) {
        if (j.id == id) {
            j.attempts = attempts;
            return true;
        }
    }
    return false;
}

int JobDb::AttemptsOf(const std::string& id) const {
    for (const auto& j : jobs_) {
        if (j.id == id) return j.attempts;
    }
    return -1;
}

bool JobDb::Remove(const std::string& id) {
    for (auto it = jobs_.begin(); it != jobs_.end(); ++it) {
        if (it->id == id) {
            jobs_.erase(it);
            return true;
        }
    }
    return false;
}

bool JobDb::SetTaskId(const std::string& id, long long taskId) {
    for (auto& j : jobs_) {
        if (j.id == id) {
            j.task_id = taskId;
            return true;
        }
    }
    return false;
}

bool JobDb::UpdateGid(const std::string& id, const std::string& gid) {
    for (auto& j : jobs_) {
        if (j.id == id) {
            j.gid = gid;
            return true;
        }
    }
    return false;
}

}  // namespace litch::app
