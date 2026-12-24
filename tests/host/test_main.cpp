// Host unit tests (PC/WSL) for the platform-independent Phase 2 modules:
// settings, job_db, logger (redact), util_fs, paths.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cctype>
#include <set>
#include <string>

#include "app/i18n.h"
#include "app/job_db.h"
#include "app/logger.h"
#include "app/settings.h"
#include "app/updater_parse.h"
#include "app/web_parse.h"
#include "installer/pkg_verify.h"
#include "download/multipart.h"
#include "download/speed_test.h"
#include "platform/qr_code.h"
#include "platform/util_fs.h"
#include "resolver/mediafire_parse.h"
#include "resolver/rootz_parse.h"
#include "storage/paths.h"
#include "telegram/commands.h"
#include "telegram/telegram_client.h"
#include "ui/job_menu.h"

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                        \
    do {                                                                   \
        ++g_checks;                                                        \
        if (!(cond)) {                                                     \
            ++g_failures;                                                  \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
        }                                                                  \
    } while (0)

std::string ReadAll(const std::string& path) {
    std::string s;
    litch::util::ReadFile(path, &s);
    return s;
}

}  // namespace

int main() {
    char tmpl[] = "/tmp/litch-host-test-XXXXXX";
    char* dir = mkdtemp(tmpl);
    if (!dir) {
        printf("mkdtemp failed\n");
        return 2;
    }
    setenv("LITCH_DATA_ROOT", dir, 1);
    const std::string root = dir;
    printf("test root: %s\n", root.c_str());

    // paths follows the env override (host test)
    CHECK(litch::paths::DataRoot() == root);
    CHECK(litch::paths::ConfigPath() == root + "/config.json");
    CHECK(litch::paths::EnsureDirs(nullptr));
    CHECK(litch::util::FileExists(root + "/downloads"));

    // util_fs: atomic write + read back + FileSize
    CHECK(litch::util::WriteFileAtomic(root + "/a.txt", "hello"));
    CHECK(ReadAll(root + "/a.txt") == "hello");
    CHECK(litch::util::WriteFileAtomic(root + "/a.txt", "world!"));
    CHECK(ReadAll(root + "/a.txt") == "world!");
    CHECK(litch::util::FileSize(root + "/a.txt") == 6);
    CHECK(litch::util::FileSize(root + "/does-not-exist.txt") == -1);
    CHECK(litch::util::FreeSpaceBytes(root) > 0);
    CHECK(litch::util::FreeSpaceBytes(root + "/does-not-exist") == -1);

    // ToStoragePath: app-view /data path -> physical /user/data path (BGFT)
    std::string storagePath;
    CHECK(litch::util::ToStoragePath("/data/Litch/downloads/game.pkg", &storagePath) &&
          storagePath == "/user/data/Litch/downloads/game.pkg");
    CHECK(litch::util::ToStoragePath("/data/Litch/downloads/Folder a/game (2).pkg",
                                     &storagePath) &&
          storagePath == "/user/data/Litch/downloads/Folder a/game (2).pkg");
    CHECK(litch::util::ToStoragePath("/data/pkg/game.pkg", &storagePath) &&
          storagePath == "/user/data/pkg/game.pkg");
    CHECK(litch::util::ToStoragePath("/user/data/Litch/downloads/game.pkg", &storagePath) &&
          storagePath == "/user/data/Litch/downloads/game.pkg");
    CHECK(!litch::util::ToStoragePath("/mnt/usb0/game.pkg", &storagePath));
    CHECK(!litch::util::ToStoragePath("/data/", &storagePath));
    CHECK(!litch::util::ToStoragePath("/data", &storagePath));
    CHECK(!litch::util::ToStoragePath("", &storagePath));
    CHECK(!litch::util::ToStoragePath("/data/Litch/../etc/game.pkg", &storagePath));

    // MaskSecret
    CHECK(litch::app::MaskSecret("") == "(not set)");
    CHECK(litch::app::MaskSecret("abc") == "****");
    CHECK(litch::app::MaskSecret("123456789:AAsecret") == "*****cret");

    // i18n: English source lookup, Indonesian catalog, safe fallback
    {
        using namespace litch::app;
        SetLanguage(Language::English);
        CHECK(std::string(T("Queue")) == "Queue");
        CHECK(std::string(T("no such key")) == "no such key");
        SetLanguage(Language::Indonesian);
        CHECK(std::string(T("Queue")) == "Antrean");
        CHECK(std::string(T("Settings")) == "Pengaturan");
        CHECK(std::string(T("Yes")) == "Ya");
        CHECK(std::string(T("no such key")) == "no such key");  // falls back
        CHECK(TF("Failed: %s", "x") == "Gagal: x");
        CHECK(TF("%d downloading | %d paused | %d installed", 1, 2, 3) ==
              "1 mengunduh | 2 jeda | 3 terinstal");
        CHECK(TF("%s free", "1 MiB") == "1 MiB bebas");
        CHECK(LanguageCode(Language::Indonesian) == "id");
        Language parsed = Language::English;
        CHECK(ParseLanguage("id", &parsed) && parsed == Language::Indonesian);
        CHECK(!ParseLanguage("fr", &parsed));
        // Catalog hygiene: unique, non-empty keys and translations.
        int duplicates = 0;
        int empties = 0;
        std::set<std::string> seen;
        for (const auto& [en, id] : CatalogEntries()) {
            if (!seen.insert(en).second) ++duplicates;
            if (en.empty() || id.empty()) ++empties;
        }
        CHECK(duplicates == 0);
        CHECK(empties == 0);
        CHECK(!CatalogEntries().empty());
        // Every translation must keep the English printf placeholders: a
        // mismatch is undefined behaviour inside TF's vsnprintf.
        auto specifiers = [](const std::string& text) {
            std::multiset<std::string> out;
            for (size_t i = 0; i < text.size(); ++i) {
                if (text[i] != '%') continue;
                if (i + 1 < text.size() && text[i + 1] == '%') {
                    ++i;
                    continue;
                }
                size_t j = i + 1;
                while (j < text.size() && !isalpha((unsigned char)text[j])) ++j;
                if (j < text.size()) out.insert(text.substr(i, j - i + 1));
                i = j;
            }
            return out;
        };
        int placeholderMismatches = 0;
        for (const auto& [en, id] : CatalogEntries()) {
            if (specifiers(en) != specifiers(id)) {
                printf("placeholder mismatch: %s\n", en.c_str());
                ++placeholderMismatches;
            }
        }
        CHECK(placeholderMismatches == 0);
        SetLanguage(Language::English);  // later tests expect English labels
    }

    // Web control helpers (app/web_parse.h): login code lifecycle,
    // status mapping, host extraction and formatting.
    {
        litch::app::WebAccessState ac;
        CHECK(litch::app::EnsureWebAccessCode(&ac, 1000, "123456") == "123456");
        CHECK(litch::app::EnsureWebAccessCode(&ac, 1299, "999999") == "123456");
        CHECK(litch::app::WebAccessCodeText(ac, 1000) == "123456 (expires in 5:00)");
        CHECK(litch::app::CheckWebAccessCode(&ac, " 123456 ", 1100));
        CHECK(litch::app::CheckWebAccessCode(&ac, "123 456", 1100));
        CHECK(!litch::app::CheckWebAccessCode(&ac, "12345", 1100));
        CHECK(!litch::app::CheckWebAccessCode(&ac, "000000", 1100));
        CHECK(litch::app::EnsureWebAccessCode(&ac, 1301, "654321") == "654321");
        CHECK(!litch::app::CheckWebAccessCode(&ac, "123456", 1302));
        // Lockout: five wrong entries lock the current code.
        litch::app::WebAccessState locked;
        litch::app::EnsureWebAccessCode(&locked, 2000, "111111");
        for (int i = 0; i < 5; ++i) {
            CHECK(!litch::app::CheckWebAccessCode(&locked, "222222", 2001 + i));
        }
        CHECK(litch::app::WebAccessLocked(locked, 2010));
        CHECK(!litch::app::CheckWebAccessCode(&locked, "111111", 2011));
        CHECK(litch::app::WebAccessCodeText(locked, 2301).empty());
        CHECK(litch::app::WebHostLabel("https://download.example.com/f/game.pkg?sig=x") ==
              "download.example.com");
        CHECK(litch::app::WebHostLabel("https://www.mediafire.com/file/abc::secret") ==
              "www.mediafire.com");
        CHECK(litch::app::WebHostLabel("https://user:pw@host.example:8443/x.pkg") ==
              "host.example");
        CHECK(litch::app::WebHostLabel("notaurl").empty());
        CHECK(litch::app::WebStatusWordKey("active") == "Downloading");
        CHECK(std::string(litch::app::WebStatusWordClass("active")) == "info");
        CHECK(std::string(litch::app::WebStatusBarClass("active")) == "ok");
        CHECK(std::string(litch::app::WebStatusWordClass("paused")) == "warn");
        CHECK(std::string(litch::app::WebStatusBarClass("waiting")) == "info");
        CHECK(std::string(litch::app::WebStatusWordClass("installed")) == "ok");
        CHECK(std::string(litch::app::WebStatusWordClass("error")) == "bad");
        CHECK(litch::app::WebJobPercent(42, 100) == 42);
        CHECK(litch::app::WebJobPercent(1, 0) == -1);
        CHECK(litch::app::WebFormatBytes(1536) == "1536 B");
        CHECK(litch::app::WebFormatBytes(2LL * 1024 * 1024) == "2.0 MiB");
        CHECK(litch::app::WebFormatEta(0, 65, 1) == "~1m 05s");
        CHECK(litch::app::WebFormatEta(0, 65, 0).empty());
    }

    // Rootz short-link parsing (resolver/rootz_parse.h)
    {
        std::string id;
        CHECK(litch::resolver::RootzShortId("https://www.rootz.so/d/Fs0iO", &id) && id == "Fs0iO");
        CHECK(litch::resolver::RootzShortId("https://rootz.so/d/abc123?x=1", &id) && id == "abc123");
        CHECK(!litch::resolver::RootzShortId("https://www.rootz.so/", &id));
        CHECK(!litch::resolver::RootzShortId("https://www.rootz.so/d/", &id));
        CHECK(!litch::resolver::RootzShortId("https://www.rootz.so/d/a/b", &id));
        CHECK(!litch::resolver::RootzShortId("notaurl", &id));
    }

    // NormalizeBotToken: recover a token from messy pastes
    {
        const std::string tok = "123456789:AAHdqTcvCH1vGWJxfSeofSAs0K5PALDsaw";
        CHECK(litch::app::NormalizeBotToken(tok) == tok);
        CHECK(litch::app::NormalizeBotToken(
                  "Use this token to access the HTTP API:\n" + tok + "\nKeep it secret") == tok);
        CHECK(litch::app::NormalizeBotToken("`" + tok + "`") == tok);
        CHECK(litch::app::NormalizeBotToken("token: " + tok + " ok") == tok);
        // invisible characters inside the token are dropped (NBSP, zero-width)
        CHECK(litch::app::NormalizeBotToken("123456789:" + std::string("\xC2\xA0") +
                                            "AAHdqTcvCH1vGWJxfSeofSAs0K5PALDsaw") == tok);
        CHECK(litch::app::NormalizeBotToken(std::string("123456789:AAHdqTcvCH1vGWJxfSeofSAs0K5") +
                                            "\xE2\x80\x8B" + "PALDsaw") == tok);
        CHECK(litch::app::NormalizeBotToken("no token here").empty());
        CHECK(litch::app::NormalizeBotToken("123:short").empty());
        CHECK(litch::app::NormalizeBotToken("").empty());
    }

    // settings: missing file -> default created
    const std::string cfg = root + "/config.json";
    auto s0 = litch::app::LoadSettings(cfg);
    CHECK(litch::util::FileExists(cfg));
    CHECK(s0.bot_token.empty());
    CHECK(s0.max_concurrent == 3 && s0.split == 8 && s0.auto_install);
    CHECK(s0.debug_url.find("apollo-ps4") != std::string::npos);  // hardcoded default

    // settings: write values then reload
    litch::app::Settings s1;
    s1.bot_token = "123456789:AAabcdefghijklmnopqrstuvwxyz0123456789";
    s1.allowed_chat_id = 42424242;
    s1.pixeldrain_api_key = "pixkey-secret";
    s1.max_concurrent = 2;
    s1.split = 4;
    s1.download_limit_bps = 6250000;  // 50 Mbps
    s1.download_dir = root + "/downloads";
    s1.auto_install = false;
    s1.delete_pkg_after_install = true;
    s1.debug_url = "https://example.com/x.pkg";
    CHECK(litch::app::SaveSettings(s1, cfg));
    auto s2 = litch::app::LoadSettings(cfg);
    CHECK(s2.bot_token == s1.bot_token);
    CHECK(s2.allowed_chat_id == 42424242);
    CHECK(s2.pixeldrain_api_key == "pixkey-secret");
    CHECK(s2.max_concurrent == 2 && s2.split == 4);
    CHECK(s2.download_limit_bps == 6250000);
    // Speed limit helpers: conversion, clamp, presets, formatting.
    CHECK(s0.download_limit_bps == 0);
    CHECK(litch::app::DownloadLimitBpsFromMbps(50) == 6250000);
    CHECK(litch::app::DownloadLimitBpsFromMbps(12.5) == 1562500);
    CHECK(litch::app::DownloadLimitBpsFromMbps(-5) == 0);
    CHECK(litch::app::DownloadLimitBpsFromMbps(2000) == 125000000);
    CHECK(litch::app::ClampDownloadLimitBps(-1) == 0);
    CHECK(litch::app::ClampDownloadLimitBps(999999999LL) == 125000000);
    CHECK(litch::app::DownloadLimitMbpsFromBps(6250000) == 50.0);
    CHECK(litch::app::FormatDownloadLimit(0) == "Unlimited");
    CHECK(litch::app::FormatDownloadLimit(6250000) == "50 Mbps");
    CHECK(litch::app::FormatDownloadLimit(1562500) == "12.5 Mbps");
    CHECK(litch::app::FormatDownloadLimitMbps(0) == "0");
    CHECK(litch::app::FormatDownloadLimitMbps(1562500) == "12.5");
    CHECK(litch::app::DownloadLimitNextPreset(0, 1) == 1250000);
    CHECK(litch::app::DownloadLimitNextPreset(6250000, -1) == 3125000);
    CHECK(litch::app::DownloadLimitNextPreset(5250000, 1) == 6250000);   // custom 42 -> 50
    CHECK(litch::app::DownloadLimitNextPreset(5250000, -1) == 3125000);  // custom 42 -> 25
    CHECK(litch::app::DownloadLimitNextPreset(25000000, 1) == 0);         // wrap to unlimited
    CHECK(litch::app::DownloadLimitNextPreset(0, -1) == 25000000);        // wrap to 200 Mbps
    CHECK(!s2.auto_install && s2.delete_pkg_after_install);
    CHECK(s2.debug_url == "https://example.com/x.pkg");

    // storage target: validation, resolution, labels, legacy migration
    CHECK(litch::paths::IsValidStorageTarget("internal"));
    CHECK(litch::paths::IsValidStorageTarget("/mnt/usb0"));
    CHECK(litch::paths::IsValidStorageTarget("/mnt/usb7"));
    CHECK(!litch::paths::IsValidStorageTarget("/mnt/usb8"));
    CHECK(!litch::paths::IsValidStorageTarget("/mnt/usb10"));
    CHECK(!litch::paths::IsValidStorageTarget("/data/Litch/downloads"));
    CHECK(!litch::paths::IsValidStorageTarget(""));
    CHECK(litch::paths::DownloadsDirForTarget("internal") == root + "/downloads");
    CHECK(litch::paths::DownloadsDirForTarget("/mnt/usb2") == "/mnt/usb2/Litch/downloads");
    CHECK(litch::paths::DownloadsDirForTarget("bogus") == root + "/downloads");
    CHECK(litch::paths::StorageLabel("internal") == "Internal");
    CHECK(litch::paths::StorageLabel("/mnt/usb3") == "USB 3");
    CHECK(litch::paths::StorageTargetFromLegacyDir("/mnt/usb2/Litch/downloads") == "/mnt/usb2");
    CHECK(litch::paths::StorageTargetFromLegacyDir("/mnt/usb2") == "/mnt/usb2");
    CHECK(litch::paths::StorageTargetFromLegacyDir("/data/Litch/downloads") == "internal");
    CHECK(litch::paths::StorageTargetFromLegacyDir("/data/custom") == "internal");
    CHECK(litch::paths::StorageTargetFromLegacyDir("/mnt/usb9/x") == "internal");
    CHECK(litch::paths::AvailableStorageTargets() ==
          std::vector<std::string>{"internal"});  // host: no mounts

    // legacy config (only the free-form dir) migrates to its disk
    CHECK(litch::util::WriteFileAtomic(
        cfg, "{\"download\":{\"dir\":\"/mnt/usb1/Litch/downloads\",\"auto_install\":true}}"));
    auto sLegacy = litch::app::LoadSettings(cfg);
    CHECK(sLegacy.storage_target == "/mnt/usb1");
    CHECK(sLegacy.download_dir == "/mnt/usb1/Litch/downloads");
    // explicit storage_target wins over dir
    CHECK(litch::util::WriteFileAtomic(
        cfg, "{\"download\":{\"dir\":\"/data/Litch/downloads\",\"storage_target\":\"/mnt/usb4\"}}"));
    auto sExplicit = litch::app::LoadSettings(cfg);
    CHECK(sExplicit.storage_target == "/mnt/usb4");
    CHECK(sExplicit.download_dir == "/mnt/usb4/Litch/downloads");
    // invalid stored target falls back to internal
    CHECK(litch::util::WriteFileAtomic(cfg, "{\"download\":{\"storage_target\":\"/etc/passwd\"}}"));
    auto sInvalid = litch::app::LoadSettings(cfg);
    CHECK(sInvalid.storage_target == "internal");

    // ParseMountNames: stride 472, name @384 (kernel statfs layout)
    {
        std::string buf(472 * 3, '\0');
        auto putName = [&](int i, const char* n) {
            memcpy(&buf[(size_t)i * 472 + 384], n, strlen(n));
        };
        putName(0, "/user");
        putName(1, "/mnt/usb0");
        putName(2, "");
        auto names = litch::util::ParseMountNames(buf, 3);
        CHECK(names.size() == 2 && names[0] == "/user" && names[1] == "/mnt/usb0");
        CHECK(litch::util::ParseMountNames(buf, 0).empty());
        CHECK(litch::util::ParseMountNames("", 5).empty());
    }

    // Updater: version normalization/compare and release manifest parsing
    CHECK(litch::app::NormalizeVersion("v1.2.3") == "1.2.3");
    CHECK(litch::app::NormalizeVersion("1.2.3") == "1.2.3");
    CHECK(litch::app::NormalizeVersion("v1.2") == "1.2");
    CHECK(litch::app::NormalizeVersion("nightly") == "");
    CHECK(litch::app::NormalizeVersion("v1..2") == "");
    CHECK(litch::app::CompareVersions("1.0.1", "1.0.1") == 0);
    CHECK(litch::app::CompareVersions("v1.0.1", "1.0.2") == -1);
    CHECK(litch::app::CompareVersions("1.10.0", "1.9.9") == 1);
    CHECK(litch::app::CompareVersions("1.2", "1.2.0") == 0);
    CHECK(litch::app::CompareVersions("garbage", "0.0.0") == 0);
    {
        const std::string manifest =
            "{\"tag_name\":\"v9.9.9\",\"assets\":["
            "{\"name\":\"Litch-v9.9.9.pkg\",\"size\":123456,"
            "\"browser_download_url\":\"https://example.com/Litch-v9.9.9.pkg\"},"
            "{\"name\":\"Litch-v9.9.9.pkg.sha256\","
            "\"browser_download_url\":\"https://example.com/Litch-v9.9.9.pkg.sha256\"}]}";
        litch::app::ReleaseInfo info;
        std::string err;
        CHECK(litch::app::ParseLatestReleaseJson(manifest, &info, &err));
        CHECK(info.tag == "v9.9.9" && info.version == "9.9.9");
        CHECK(info.pkgName == "Litch-v9.9.9.pkg");
        CHECK(info.pkgUrl == "https://example.com/Litch-v9.9.9.pkg");
        CHECK(info.pkgSize == 123456);
        CHECK(info.sha256Url == "https://example.com/Litch-v9.9.9.pkg.sha256");
        CHECK(!litch::app::ParseLatestReleaseJson("{}", &info, &err) && !err.empty());
        CHECK(!litch::app::ParseLatestReleaseJson("not json", &info, &err));
        CHECK(!litch::app::ParseLatestReleaseJson(
                  "{\"tag_name\":\"nightly\",\"assets\":[]}", &info, &err));
    }

    // Speed test profiles + Mbps conversion (pure helpers)
    CHECK(litch::download::SpeedProfiles().size() == 4);
    CHECK(litch::download::SpeedProfiles()[0].useSplitConnections);
    CHECK(litch::download::SpeedProfiles()[1].url[0] == 'h' &&
          litch::download::SpeedProfiles()[1].url[4] == ':');  // http://
    CHECK(litch::download::SpeedProfiles()[2].fixedConnections == 1);
    CHECK(litch::download::BitsPerSecond(125000000, 2.0) == 500.0);   // 500 Mbps
    CHECK(litch::download::BitsPerSecond(12500000, 1.0) == 100.0);    // 100 Mbps
    CHECK(litch::download::BitsPerSecond(1000, 0.0) == 0.0);

    // SanitizeFilename (Phase 3)
    CHECK(litch::util::SanitizeFilename("https://x.com/a/b/Game.pkg") == "Game.pkg");
    CHECK(litch::util::SanitizeFilename("../evil/pkg file?.pkg") == "pkg file_.pkg");
    CHECK(litch::util::SanitizeFilename("") == "download");
    CHECK(litch::util::SanitizeFilename("..hidden") == "hidden");
    CHECK(litch::util::SanitizeFilename("a/b/") == "download");

    // pkg_verify: CNT magic + minimum size
    {
        std::string fakePkg = root + "/fake.pkg";
        std::string body(5000, '\0');
        body[0] = '\x7f';
        body[1] = 'C';
        body[2] = 'N';
        body[3] = 'T';
        CHECK(litch::util::WriteFileAtomic(fakePkg, body));
        std::string err;
        CHECK(litch::installer::VerifyPkgFile(fakePkg, &err));
        CHECK(litch::util::WriteFileAtomic(fakePkg, "<html>not a pkg</html>"));
        CHECK(!litch::installer::VerifyPkgFile(fakePkg, &err));
        CHECK(!err.empty());
        CHECK(!litch::installer::VerifyPkgFile(root + "/missing.pkg", &err));
    }

    // settings: corrupt JSON -> defaults, file left untouched
    CHECK(litch::util::WriteFileAtomic(cfg, "{not json"));
    auto s3 = litch::app::LoadSettings(cfg);
    CHECK(s3.bot_token.empty());
    CHECK(ReadAll(cfg) == "{not json");

    // logger: registered-secret + generic bot-token redaction
    litch::app::Logger log;
    const std::string logPath = root + "/test.log";
    CHECK(log.Init(logPath));
    log.SetSecret("supersecret123");
    log.Info("token=%s ok", "supersecret123");
    log.Info("bot 123456789:AAabcdefghijklmnopqrstuvwxyz0123456789 end");
    const std::string written = ReadAll(logPath);
    CHECK(written.find("supersecret123") == std::string::npos);
    CHECK(written.find("123456789:AAabc") == std::string::npos);
    CHECK(written.find("***") != std::string::npos);
    auto lines = log.LastLines(10);
    CHECK(lines.size() >= 2);
    CHECK(lines.back().find("***") != std::string::npos);

    // job_db: empty -> add -> save -> reload
    const std::string dbPath = root + "/jobs.json";
    litch::app::JobDb db;
    CHECK(db.Load(dbPath));
    CHECK(db.Jobs().empty());
    litch::app::JobRecord j1;
    j1.id = "job-1";
    j1.origin_url = "https://example.com/a.pkg";
    j1.filename = "a.pkg";
    db.Add(j1);
    litch::app::JobRecord j2;
    j2.id = "job-2";
    j2.gid = "0123abcd";
    j2.origin_url = "https://pixeldrain.com/api/file/xyz";
    j2.filename = "b.pkg";
    j2.subdir = "MyFolder/Sub";
    j2.status = "paused";
    j2.attempts = 2;
    db.Add(j2);
    CHECK(db.Save());
    CHECK(db.UpdateStatus("job-1", "active"));
    CHECK(db.Save());

    litch::app::JobDb db2;
    CHECK(db2.Load(dbPath));
    CHECK(db2.Jobs().size() == 2);
    CHECK(db2.Jobs()[0].status == "active");
    CHECK(db2.Jobs()[1].attempts == 2);
    CHECK(db2.Jobs()[1].subdir == "MyFolder/Sub");
    CHECK(db2.Jobs()[1].created_at > 0);
    CHECK(db2.AttemptsOf("job-2") == 2);
    CHECK(db2.SetAttempts("job-2", 3));
    CHECK(db2.AttemptsOf("job-2") == 3);
    CHECK(db2.AttemptsOf("nope") == -1);

    // PKG identity (content/title id) persists across save/reload so the
    // Queue icon survives delete-after-install.
    CHECK(db2.SetPkgIdentity("job-2", "EP0297-CUSA45390_00-0158818094014204", "CUSA45390"));
    CHECK(!db2.SetPkgIdentity("nope", "x", "y"));
    CHECK(db2.Save());
    litch::app::JobDb dbIdentity;
    CHECK(dbIdentity.Load(dbPath));
    CHECK(dbIdentity.Jobs()[1].content_id == "EP0297-CUSA45390_00-0158818094014204");
    CHECK(dbIdentity.Jobs()[1].title_id == "CUSA45390");

    // Moved file location persists across save/reload too.
    CHECK(dbIdentity.SetMovedPath("job-2", "/data/pkg/b.pkg"));
    CHECK(!dbIdentity.SetMovedPath("nope", "/data/pkg/x.pkg"));
    CHECK(dbIdentity.Save());
    litch::app::JobDb dbMoved;
    CHECK(dbMoved.Load(dbPath));
    CHECK(dbMoved.Jobs()[1].moved_path == "/data/pkg/b.pkg");

    // Per-job storage root persists across save/reload (target switches
    // must not misdirect restore of existing jobs).
    CHECK(dbMoved.SetStorageRoot("job-2", "/mnt/usb0/Litch/downloads"));
    CHECK(!dbMoved.SetStorageRoot("nope", "/mnt/usb0/Litch/downloads"));
    CHECK(dbMoved.Save());
    litch::app::JobDb dbRoot;
    CHECK(dbRoot.Load(dbPath));
    CHECK(dbRoot.Jobs()[1].storage_root == "/mnt/usb0/Litch/downloads");

    // Remove: cancelled jobs delete their record instead of lingering as
    // a terminal entry that shadows newer jobs for the same origin URL.
    CHECK(db2.Remove("job-1"));
    CHECK(db2.Jobs().size() == 1);
    CHECK(db2.Jobs()[0].id == "job-2");
    CHECK(!db2.Remove("job-1"));
    CHECK(!db2.Remove("nope"));
    CHECK(db2.Save());
    litch::app::JobDb db2Reloaded;
    CHECK(db2Reloaded.Load(dbPath));
    CHECK(db2Reloaded.Jobs().size() == 1);
    CHECK(db2Reloaded.Jobs()[0].id == "job-2");

    // job_db: corrupt file -> .corrupt backup + start empty
    CHECK(litch::util::WriteFileAtomic(dbPath, "totally broken"));
    litch::app::JobDb db3;
    CHECK(db3.Load(dbPath));
    CHECK(db3.Jobs().empty());
    CHECK(litch::util::FileExists(dbPath + ".corrupt"));

    // telegram: update parsing + envelope errors (Phase 5)
    {
        std::vector<litch::telegram::Update> updates;
        const char* sample =
            "{\"ok\":true,\"result\":["
            "{\"update_id\":101,\"message\":{\"message_id\":9,\"chat\":{\"id\":4242},"
            "\"from\":{\"id\":4242,\"username\":\"dicky\",\"first_name\":\"Dicky\"},"
            "\"text\":\"/add https://example.com/a.pkg::secret\"}},"
            "{\"update_id\":102,\"callback_query\":{\"id\":\"cb1\","
            "\"data\":\"pause:job-1\",\"from\":{\"id\":4242,\"first_name\":\"Dicky\"},"
            "\"message\":{\"message_id\":10,\"chat\":{\"id\":4242}}}},"
            "{\"update_id\":103,\"edited_message\":{\"message_id\":11,\"chat\":{\"id\":4242}}}"
            "]}";
        CHECK(litch::telegram::ParseUpdatesJson(sample, &updates));
        CHECK(updates.size() == 3);
        CHECK(updates[0].updateId == 101 && updates[0].chatId == 4242 && !updates[0].isCallback);
        CHECK(updates[0].text.find("::secret") != std::string::npos);  // forwarded intact
        CHECK(updates[0].senderUsername == "dicky");
        CHECK(updates[1].senderUsername == "Dicky");  // first_name fallback
        CHECK(updates[1].isCallback && updates[1].callbackId == "cb1");
        CHECK(updates[1].callbackData == "pause:job-1" && updates[1].callbackMessageId == 10);
        CHECK(updates[2].updateId == 103 && updates[2].text.empty());
        CHECK(!litch::telegram::ParseUpdatesJson("not json", &updates));
        CHECK(!litch::telegram::ParseUpdatesJson("{\"ok\":true}", &updates));  // no result array

        litch::telegram::ApiResult env;
        CHECK(litch::telegram::ParseApiEnvelope(
            "{\"ok\":false,\"error_code\":429,\"description\":\"Too Many Requests\","
            "\"parameters\":{\"retry_after\":17}}",
            &env));
        CHECK(!env.ok && env.errorCode == 429 && env.retryAfterSec == 17);
        CHECK(env.description == "Too Many Requests");
        CHECK(!litch::telegram::ParseApiEnvelope("<html>nope</html>", &env));
    }

    // telegram: automatic error report composition
    {
        using namespace litch::telegram;
        std::vector<std::string> logs;
        for (int i = 0; i < 200; ++i) logs.push_back("line " + std::to_string(i));
        std::string report =
            BuildErrorReportMessage("game.pkg", "install_failed", "BGFT register 0x80990088",
                                    {"Litch: 1.0.1", "Firmware: 11.00"}, logs, 600);
        CHECK(report.size() <= 600);
        CHECK(report.find("game.pkg") != std::string::npos);
        CHECK(report.find("install_failed") != std::string::npos);
        CHECK(report.find("@d_fordlalatina") != std::string::npos);
        CHECK(report.find("Firmware: 11.00") != std::string::npos);
        CHECK(report.find("line 199") != std::string::npos);   // newest kept
        CHECK(report.find("line 0\n") == std::string::npos);   // oldest dropped
        std::string small =
            BuildErrorReportMessage("a.pkg", "error", "", {}, {"only line"}, 4096);
        CHECK(small.find("only line") != std::string::npos);
        CHECK(small.find("Status: error") != std::string::npos);

        // Document caption: short, capped at Telegram's 1024 limit.
        std::string caption = BuildErrorReportCaption(
            "game.pkg", "install_failed", std::string(3000, 'x'));
        CHECK(caption.size() <= 1024);
        CHECK(caption.find("@d_fordlalatina") != std::string::npos);
        CHECK(caption.find("game.pkg") != std::string::npos);
        CHECK(caption.find("install_failed") != std::string::npos);
    }

    // telegram commands (Phase 5)
    {
        using namespace litch::telegram;
        auto c1 = ParseTelegramCommand("/add https://x.com/a.pkg::pw");
        CHECK(c1.kind == CommandKind::Add && c1.urls.size() == 1);
        CHECK(c1.urls[0] == "https://x.com/a.pkg::pw");
        auto c2 = ParseTelegramCommand("check https://a.com/1.pkg and https://b.com/2.pkg.");
        CHECK(c2.kind == CommandKind::Add && c2.urls.size() == 2);
        CHECK(c2.urls[1] == "https://b.com/2.pkg");  // trailing '.' trimmed
        auto c3 = ParseTelegramCommand("/pause 2");
        CHECK(c3.kind == CommandKind::Pause && c3.arg == "2");
        auto c4 = ParseTelegramCommand("/pair 123456");
        CHECK(c4.kind == CommandKind::Pair && c4.arg == "123456");
        auto c5 = ParseTelegramCommand("/start@LitchBot");
        CHECK(c5.kind == CommandKind::Start);
        auto c6 = ParseTelegramCommand("hello there");
        CHECK(c6.kind == CommandKind::None);
        auto c7 = ParseTelegramCommand("/status");
        CHECK(c7.kind == CommandKind::Status);
        // A link broken by spaces (file name) is rejoined when a later
        // token completes it as a .pkg link.
        auto c8 = ParseTelegramCommand(
            "/add https://eeur1.akirabox.com/uploads/A/coT5-PES 2027 CUSA18676 Monster "
            "Patch Datapack 7.05 BaseGame.pkg?access=abc");
        CHECK(c8.kind == CommandKind::Add && c8.urls.size() == 1);
        CHECK(c8.urls[0] ==
              "https://eeur1.akirabox.com/uploads/A/coT5-PES%202027%20CUSA18676%20Monster"
              "%20Patch%20Datapack%207.05%20BaseGame.pkg?access=abc");
        // No .pkg token later: ordinary words after a URL stay untouched.
        auto c9 = ParseTelegramCommand("see https://a.com/page and more");
        CHECK(c9.urls.size() == 1 && c9.urls[0] == "https://a.com/page");
        // Two complete links in one line stay separate.
        auto c10 = ParseTelegramCommand("https://a.com/1.pkg and https://b.com/2.pkg");
        CHECK(c10.urls.size() == 2);

        TelegramJobInfo job;
        job.id = "job-100-1";
        job.filename = "a.pkg";
        job.statusText = "active";
        job.done = 50;
        job.total = 100;
        job.speed = 2048;
        TelegramJobInfo paused = job;
        paused.id = "job-100-2";
        paused.statusText = "paused";
        std::vector<TelegramJobInfo> jobs{job, paused};
        CHECK(SelectJobIndex("", jobs, kSelectForPause) == 0);
        CHECK(SelectJobIndex("", jobs, kSelectForResume) == 1);
        CHECK(SelectJobIndex("", jobs, kSelectForCancel) == 1);  // newest
        CHECK(SelectJobIndex("2", jobs, kSelectForPause) == 1);
        CHECK(SelectJobIndex("job-100-1", jobs, kSelectForPause) == 0);
        CHECK(SelectJobIndex("nope", jobs, kSelectForPause) == -1);
        CHECK(SelectJobIndex("5", jobs, kSelectForPause) == -1);

        std::string kb = BuildJobKeyboardJson(job.id, "active");
        CHECK(kb.find("\"pause:job-100-1\"") != std::string::npos);
        CHECK(kb.find("\"cancel:job-100-1\"") != std::string::npos);
        CHECK(BuildJobKeyboardJson(job.id, "complete").empty());
        std::string kbPaused = BuildJobKeyboardJson(paused.id, "paused");
        CHECK(kbPaused.find("resume:job-100-2") != std::string::npos);

        CHECK(FormatJobCard(job).find("50.00%") != std::string::npos);

        // Progress card template (owner layout, adapted): key lines and
        // the system block appear only with real context values.
        TelegramJobInfo card = job;
        card.originUrl = "https://www.mediafire.com/file/abc/a.pkg";
        card.senderLabel = "dicky";
        card.createdEpoch = 1000;
        card.nowEpoch = 1433;  // 7m 13s elapsed
        card.speed = 50;       // 50 B/s -> ETA (100-50)/50 = 1s
        card.freeDiskBytes = 266870000000LL;
        card.aggregateSpeed = card.speed;
        card.uptimeSeconds = 90061;  // 1 hari 1m 1s
        card.totalDownloadedBytes = 98260000000LL;
        std::string cardText = FormatJobCard(card);
        CHECK(cardText.find("a.pkg") == 0);
        CHECK(cardText.find("@dicky") != std::string::npos);
        CHECK(cardText.find("Downloading.. (50.00%)") != std::string::npos);
        CHECK(cardText.find("7m 13s / 1s") != std::string::npos);
        CHECK(cardText.find("50B / 100B") != std::string::npos);
        CHECK(cardText.find("mediafire.com") != std::string::npos);
        CHECK(cardText.find("#MediaFire") != std::string::npos);
        CHECK(cardText.find("aria2 1.37.0") != std::string::npos);
        CHECK(cardText.find("Status System") != std::string::npos);
        CHECK(cardText.find("266.87GB") != std::string::npos);
        CHECK(cardText.find("1d 1h 1m 1s") != std::string::npos);
        CHECK(cardText.find("98.26GB") != std::string::npos);
        // No context -> system block omitted, bar still present.
        std::string bare = FormatJobCard(job);
        CHECK(bare.find("Status System") == std::string::npos);
        CHECK(bare.find("Progress") != std::string::npos);

        // waiting_install: queued behind the single install worker.
        TelegramJobInfo queued = job;
        queued.statusText = "waiting_install";
        CHECK(FormatJobCard(queued).find("Waiting for install..") != std::string::npos);
        std::string kbQueued = BuildJobKeyboardJson(queued.id, "waiting_install");
        CHECK(kbQueued.find("status:job-100-1") != std::string::npos);
        CHECK(kbQueued.find("pause:") == std::string::npos);
        CHECK(kbQueued.find("cancel:") == std::string::npos);
        std::string kbInstalling = BuildJobKeyboardJson(job.id, "installing");
        CHECK(kbInstalling.find("pause:") == std::string::npos);

        // Queue Triangle action menu: items per job status.
        {
            using litch::ui::BuildJobMenuItems;
            using litch::ui::JobAction;
            auto labels = [](const std::string& st, bool dbg) {
                std::string out;
                for (const auto& it : BuildJobMenuItems(st, dbg)) {
                    if (!out.empty()) out += ",";
                    out += it.label;
                    if (!it.enabled) out += "(off)";
                }
                return out;
            };
            CHECK(labels("active", true) == "Pause,Delete,Add from Debug URL");
            CHECK(labels("waiting", true) == "Pause,Delete,Add from Debug URL");
            CHECK(labels("paused", true) == "Resume,Delete,Add from Debug URL");
            CHECK(labels("complete", true) == "Install,Move file...,Delete,Add from Debug URL");
            CHECK(labels("installed", true) ==
                  "Reinstall,Move file...,Delete,Add from Debug URL");
            CHECK(labels("install_failed", true) ==
                  "Install,Move file...,Delete,Add from Debug URL");
            CHECK(labels("waiting_install", true) == "Delete,Add from Debug URL");
            CHECK(labels("installing", true) == "Add from Debug URL");
            CHECK(labels("error", true) == "Retry,Delete,Add from Debug URL");
            CHECK(labels("failed_verify", true) ==
                  "Retry,Move file...,Delete,Add from Debug URL");
            CHECK(labels("none", true) == "Add from Debug URL");
            CHECK(labels("active", false) == "Pause,Delete,Add from Debug URL(off)");
            CHECK(BuildJobMenuItems("paused", true)[0].action == JobAction::Resume);
            CHECK(BuildJobMenuItems("error", true)[0].action == JobAction::Retry);
        }
        CHECK(FormatStatusList(jobs).find("1. a.pkg") != std::string::npos);
        CHECK(FormatStatusList({}).find("No jobs") != std::string::npos);
    }

    // StripUrlQuery: signed-URL query strings never reach the log
    CHECK(litch::util::StripUrlQuery("https://h/p.pkg") == "https://h/p.pkg");
    CHECK(litch::util::StripUrlQuery("https://h/p.pkg?token=x&e=1") == "https://h/p.pkg?...");
    CHECK(litch::util::StripUrlQuery("https://h/p?") == "https://h/p?...");

    // RedactUrlPassword: "::password" convention + userinfo
    CHECK(litch::util::RedactUrlPassword("https://x.com/a.pkg::secret") ==
          "https://x.com/a.pkg::***");
    CHECK(litch::util::RedactUrlPassword("https://user:pw@x.com/a.pkg") ==
          "https://user:***@x.com/a.pkg");
    CHECK(litch::util::RedactUrlPassword("https://x.com/a.pkg") == "https://x.com/a.pkg");

    // Base64 round-trips (util) + known vectors
    CHECK(litch::util::Base64Encode("Man") == "TWFu");
    CHECK(litch::util::Base64Encode("Ma") == "TWE=");
    CHECK(litch::util::Base64Encode("M") == "TQ==");
    CHECK(litch::util::Base64Decode("TWFu") == "Man");
    CHECK(litch::util::Base64Decode("TWE=") == "Ma");
    CHECK(litch::util::Base64Decode("TWE") == "Ma");  // missing padding tolerated
    CHECK(litch::util::Base64Decode(litch::util::Base64Encode("https://x.y/z.pkg")) ==
          "https://x.y/z.pkg");
    CHECK(litch::util::Base64Decode("!!!not-base64!!!").empty());

    // MediaFire parsing (Phase 6): fixtures, scrambled, password, folder API
    {
        using namespace litch::resolver;
        std::string direct;
        CHECK(MediaFireExtractDirectLink(ReadAll("fixtures/mediafire_file.html"), &direct));
        CHECK(direct == "https://download1234.mediafire.com/abc123def456/ExampleGame.pkg");
        CHECK(MediaFireExtractDirectLink(ReadAll("fixtures/mediafire_scrambled.html"),
                                         &direct));
        CHECK(direct == "https://download1234.mediafire.com/abc123def456/ExampleGame.pkg");
        CHECK(!MediaFirePageNeedsPassword(ReadAll("fixtures/mediafire_file.html")));

        std::string pwHtml = ReadAll("fixtures/mediafire_password.html");
        CHECK(MediaFirePageNeedsPassword(pwHtml));
        CHECK(!MediaFireExtractDirectLink(pwHtml, &direct));

        // aria-label-only and protocol-relative variants (inline)
        CHECK(MediaFireExtractDirectLink(
                  "<a href=\"https://download9.mediafire.com/k/f.pkg\" "
                  "aria-label=\"Download file\">x</a>",
                  &direct));
        CHECK(direct == "https://download9.mediafire.com/k/f.pkg");
        CHECK(MediaFireExtractDirectLink(
                  "<a id=\"downloadButton\" href=\"//download9.mediafire.com/k/f.pkg\">x</a>",
                  &direct));
        CHECK(direct == "https://download9.mediafire.com/k/f.pkg");

        CHECK(MediaFireIsDirectCdnUrl("https://download1234.mediafire.com/a/b.pkg"));
        CHECK(!MediaFireIsDirectCdnUrl("https://www.mediafire.com/file/abc/f.pkg"));
        CHECK(MediaFireIsFolderUrl("https://www.mediafire.com/folder/abc123/MyFolder"));
        CHECK(MediaFireExtractFolderKey("https://www.mediafire.com/folder/abc123/MyFolder") ==
              "abc123");

        std::string title;
        std::string apiErr;
        CHECK(MediaFireParseFolderInfo(
            "{\"response\":{\"result\":\"success\",\"folder\":{\"name\":\"My Folder\"}}}",
            &title, &apiErr));
        CHECK(title == "My Folder");

        std::vector<MediaFireFolderFile> files;
        std::vector<MediaFireFolderEntry> folders;
        int chunkNumber = 0;
        int chunkCount = 0;
        CHECK(MediaFireParseFolderContent(
            "{\"response\":{\"result\":\"success\",\"chunk_number\":1,\"chunk_count\":2,"
            "\"folder_contents\":{\"files\":[{\"quickkey\":\"qk1\",\"filename\":\"a.pkg\","
            "\"size\":\"111\"}],\"folders\":[{\"folderkey\":\"fk9\",\"name\":\"Sub\"}]}}}",
            &files, &folders, &chunkNumber, &chunkCount, &apiErr));
        CHECK(files.size() == 1 && files[0].quickkey == "qk1" && files[0].size == 111);
        CHECK(folders.size() == 1 && folders[0].key == "fk9" && folders[0].name == "Sub");
        CHECK(chunkNumber == 1 && chunkCount == 2);
        CHECK(!MediaFireParseFolderContent(
            "{\"response\":{\"result\":\"error\",\"errortext\":\"Invalid folder key\"}}",
            &files, &folders, nullptr, nullptr, &apiErr));
        CHECK(apiErr == "Invalid folder key");
    }

    // pkg_verify header parsing (Phase 7): synthetic header at real offsets
    {
        std::string header(4096, '\0');
        header[0] = 0x7F;
        header[1] = 'C';
        header[2] = 'N';
        header[3] = 'T';
        const char* cid = "IV0000-APOL00004_00-APOLLO0000000PS4";
        memcpy(&header[0x40], cid, strlen(cid));
        const std::string pkgPath = root + "/synthetic.pkg";
        CHECK(litch::util::WriteFileAtomic(pkgPath, header));
        litch::installer::PkgInfo info;
        std::string perr;
        CHECK(litch::installer::ParsePkgHeader(pkgPath, &info, &perr));
        CHECK(info.contentId == cid);
        CHECK(info.titleId == "APOL00004");
        CHECK(info.fileSize == 4096);
        CHECK(litch::installer::VerifyPkgFile(pkgPath, &perr));
        header[1] = 'X';  // bad magic
        CHECK(litch::util::WriteFileAtomic(pkgPath, header));
        CHECK(!litch::installer::ParsePkgHeader(pkgPath, &info, &perr));
        CHECK(!litch::installer::VerifyPkgFile(pkgPath, &perr));
        CHECK(litch::util::WriteFileAtomic(pkgPath, std::string(100, '\0')));  // truncated
        CHECK(!litch::installer::ParsePkgHeader(pkgPath, &info, &perr));
    }

    // telegram install-stage formatting (Phase 7)
    {
        using namespace litch::telegram;
        TelegramJobInfo inst;
        inst.id = "job-1";
        inst.filename = "game.pkg";
        inst.statusText = "installed";
        inst.total = 2048;
        CHECK(IsTerminalStatus("installed"));
        CHECK(IsTerminalStatus("install_failed"));
        CHECK(!IsTerminalStatus("installing"));
        CHECK(FormatJobCard(inst).find("Installed") != std::string::npos);
        CHECK(FormatFinalMessage(inst).find("installed") != std::string::npos);
        TelegramJobInfo failedInst = inst;
        failedInst.statusText = "install_failed";
        failedInst.errorText = "Automatic install failed (0x00000001).";
        CHECK(FormatFinalMessage(failedInst).find("install failed") != std::string::npos);
    }

    // Bot token format validation + config JSON validation (Phase 8)
    {
        std::string good = "123456789:" + std::string(35, 'A');
        CHECK(litch::app::IsValidBotTokenFormat(good));
        CHECK(!litch::app::IsValidBotTokenFormat(""));
        CHECK(!litch::app::IsValidBotTokenFormat("123456789"));
        CHECK(!litch::app::IsValidBotTokenFormat("123456789:short"));
        CHECK(!litch::app::IsValidBotTokenFormat("1234abcde:" + std::string(35, 'A')));
        CHECK(!litch::app::IsValidBotTokenFormat("123456789:" + std::string(34, 'A') + "+"));
        CHECK(!litch::app::IsValidBotTokenFormat("123:" + std::string(35, 'A')));

        std::string err;
        CHECK(litch::app::ValidateConfigJson(
            "{\"telegram\":{\"bot_token\":\"" + good + "\"}}", &err));
        CHECK(litch::app::ValidateConfigJson("{\"telegram\":{\"bot_token\":\"\"}}", &err));
        CHECK(!litch::app::ValidateConfigJson(
            "{\"telegram\":{\"bot_token\":\"not-a-token\"}}", &err));
        CHECK(!err.empty());
        CHECK(!litch::app::ValidateConfigJson("not json", &err));
    }

    // QR encoder sanity (Phase 8): structure checks; full decode
    // verification is done out-of-band with a real QR decoder.
    {
        litch::platform::QrCode qr;
        CHECK(litch::platform::EncodeQr("HELLO WORLD", &qr));
        CHECK(qr.version == 1);
        CHECK(qr.size == 21);
        CHECK(qr.modules[0][0] && qr.modules[0][6]);   // finder top row dark
        CHECK(!qr.modules[0][7]);                      // separator light
        CHECK(qr.modules[6][0] && qr.modules[6][6]);   // finder left column
        litch::platform::QrCode qr2;
        CHECK(litch::platform::EncodeQr("http://192.168.10.40:8080/c/AbC123xYz9", &qr2));
        CHECK(qr2.size == 4 * qr2.version + 17);
        CHECK(qr2.version >= 2 && qr2.version <= 6);
        litch::platform::QrCode qr3;
        CHECK(!litch::platform::EncodeQr(std::string(200, 'A'), &qr3));
    }

    // Multipart detection (Phase 9): .partN and .NNN schemes + sort keys
    {
        litch::download::MultipartInfo mi;
        CHECK(litch::download::ParseMultipartName("game.part1.rar", &mi));
        CHECK(mi.isPart && mi.groupKey == "game.rar" && mi.partIndex == 1);
        CHECK(litch::download::ParseMultipartName("game.part01.rar", &mi));
        CHECK(mi.partIndex == 1 && mi.groupKey == "game.rar");
        CHECK(litch::download::ParseMultipartName("movie.PART12.mkv", &mi));
        CHECK(mi.partIndex == 12 && mi.groupKey == "movie.mkv");
        CHECK(litch::download::ParseMultipartName("archive.001", &mi));
        CHECK(mi.groupKey == "archive" && mi.partIndex == 1);
        CHECK(litch::download::ParseMultipartName("archive.7z.002", &mi));
        CHECK(mi.groupKey == "archive.7z" && mi.partIndex == 2);
        CHECK(!litch::download::ParseMultipartName("game.pkg", &mi));
        CHECK(!litch::download::ParseMultipartName("game.part.rar", &mi));
        CHECK(!litch::download::ParseMultipartName("game.01", &mi));
        CHECK(!litch::download::ParseMultipartName("game.0001", &mi));
        CHECK(litch::download::MultipartSortKey("game.part2.rar") <
              litch::download::MultipartSortKey("game.part10.rar"));
        CHECK(litch::download::MultipartSortKey("game.part1.rar") <
              litch::download::MultipartSortKey("other.pkg") ||
              litch::download::MultipartSortKey("game.part1.rar") >
                  litch::download::MultipartSortKey("other.pkg"));  // deterministic either way
    }

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
