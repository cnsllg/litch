// Host unit tests (PC/WSL) for the platform-independent Phase 2 modules:
// settings, job_db, logger (redact), util_fs, paths.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "app/job_db.h"
#include "app/logger.h"
#include "app/settings.h"
#include "installer/pkg_verify.h"
#include "platform/util_fs.h"
#include "resolver/mediafire_parse.h"
#include "resolver/mocha_parse.h"
#include "resolver/pixeldrain_parse.h"
#include "resolver/vikingfile_parse.h"
#include "storage/paths.h"
#include "telegram/commands.h"
#include "telegram/telegram_client.h"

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

    // MaskSecret
    CHECK(litch::app::MaskSecret("") == "(not set)");
    CHECK(litch::app::MaskSecret("abc") == "****");
    CHECK(litch::app::MaskSecret("123456789:AAsecret") == "*****cret");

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
    CHECK(!s2.auto_install && s2.delete_pkg_after_install);
    CHECK(s2.debug_url == "https://example.com/x.pkg");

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
    CHECK(litch::util::WriteFileAtomic(cfg, "{bukan json"));
    auto s3 = litch::app::LoadSettings(cfg);
    CHECK(s3.bot_token.empty());
    CHECK(ReadAll(cfg) == "{bukan json");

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
    CHECK(db2.Jobs()[1].created_at > 0);
    CHECK(db2.AttemptsOf("job-2") == 2);
    CHECK(db2.SetAttempts("job-2", 3));
    CHECK(db2.AttemptsOf("job-2") == 3);
    CHECK(db2.AttemptsOf("nope") == -1);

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
            "\"text\":\"/add https://example.com/a.pkg::secret\"}},"
            "{\"update_id\":102,\"callback_query\":{\"id\":\"cb1\","
            "\"data\":\"pause:job-1\",\"message\":{\"message_id\":10,\"chat\":{\"id\":4242}}}},"
            "{\"update_id\":103,\"edited_message\":{\"message_id\":11,\"chat\":{\"id\":4242}}}"
            "]}";
        CHECK(litch::telegram::ParseUpdatesJson(sample, &updates));
        CHECK(updates.size() == 3);
        CHECK(updates[0].updateId == 101 && updates[0].chatId == 4242 && !updates[0].isCallback);
        CHECK(updates[0].text.find("::secret") != std::string::npos);  // forwarded intact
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

        CHECK(FormatJobCard(job).find("50%") != std::string::npos);
        CHECK(FormatStatusList(jobs).find("1. a.pkg") != std::string::npos);
        CHECK(FormatStatusList({}).find("No jobs") != std::string::npos);
    }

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

    // Pixeldrain parsing (Phase 6): fixtures + error envelope + URL forms
    {
        using namespace litch::resolver;
        PixeldrainFileInfo info;
        CHECK(PixeldrainParseFileInfo(ReadAll("fixtures/pixeldrain_file_info.json"), &info,
                                      nullptr, nullptr));
        CHECK(info.id == "AbC12345" && info.name == "ExampleGame.pkg");
        CHECK(info.size == 123456789 && info.availability.empty());
        CHECK(info.hasCanDownload && info.canDownload);

        std::string title;
        std::vector<PixeldrainListEntry> files;
        CHECK(PixeldrainParseList(ReadAll("fixtures/pixeldrain_list.json"), &title, &files,
                                  nullptr, nullptr));
        CHECK(title == "Example list" && files.size() == 2);
        CHECK(files[0].id == "FileA001" && files[0].name == "a.pkg" && files[0].size == 111);
        CHECK(files[1].id == "FileB002" && files[1].size == 222);

        std::string errValue;
        std::string errMessage;
        CHECK(!PixeldrainParseFileInfo(
            "{\"success\":false,\"value\":\"not_found\",\"message\":\"gone\"}", &info,
            &errValue, &errMessage));
        CHECK(errValue == "not_found" && errMessage == "gone");
        CHECK(PixeldrainParseError(
            "{\"success\":false,\"value\":\"ip_rate_limit_reached\",\"message\":\"slow down\"}",
            &errValue, &errMessage));
        CHECK(errValue == "ip_rate_limit_reached");

        bool isList = false;
        std::string id;
        CHECK(PixeldrainExtractId("https://pixeldrain.com/u/AbC12345", &isList, &id));
        CHECK(!isList && id == "AbC12345");
        CHECK(PixeldrainExtractId("https://pixeldrain.com/l/List1234", &isList, &id));
        CHECK(isList && id == "List1234");
        CHECK(PixeldrainExtractId("https://pixeldrain.com/api/file/AbC12345/info", &isList,
                                  &id));
        CHECK(!isList && id == "AbC12345");
        CHECK(!PixeldrainExtractId("https://pixeldrain.com/d/AbC12345", &isList, &id));
        CHECK(!PixeldrainExtractId("https://example.com/u/AbC12345/x/y/z", &isList, &id) ||
              id == "AbC12345");
    }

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

    // Vikingfile parsing (Phase 6): fixture JSON link wins; plain page -> none
    {
        using namespace litch::resolver;
        std::string direct;
        CHECK(VikingExtractDirectLink(ReadAll("fixtures/vikingfile_page.html"), &direct));
        CHECK(direct == "https://cdn.vikingfile.com/download/token123/ExampleGame.pkg");
        CHECK(!VikingExtractDirectLink(
            "<html><body><div class=\"cf-turnstile\"></div>verify</body></html>", &direct));
        CHECK(VikingExtractDirectLink(
                  "<a class=\"btn download-link\" "
                  "href=\"https://vikingfile.com/download/tok/f.pkg\">Download</a>",
                  &direct));
        CHECK(direct == "https://vikingfile.com/download/tok/f.pkg");
    }

    // Mocha parsing (Phase 6 follow-up): metadata fixture + token forms +
    // download refused shape. Downloads are Turnstile-gated live, which
    // the network resolver maps to NeedsBrowser (not unit-tested here).
    {
        using namespace litch::resolver;
        MochaShareInfo info;
        std::string err;
        CHECK(MochaParseShareJson(ReadAll("fixtures/mocha_share.json"), &info, &err));
        CHECK(info.originalName == "ExampleGame.pkg");
        CHECK(info.fileSize == 123456789);
        CHECK(info.status == "ready" && info.isActive);
        CHECK(!info.passwordProtected && !info.dmcaLocked);
        CHECK(!MochaParseShareJson("{\"error\":\"Share not found\"}", &info, &err));
        CHECK(err == "Share not found");

        std::string token;
        CHECK(MochaExtractToken("https://mocha.my/share/AbC-123_xYz", &token));
        CHECK(token == "AbC-123_xYz");
        CHECK(MochaExtractToken("https://api.mocha.my/api/shares/AbC-123_xYz", &token));
        CHECK(token == "AbC-123_xYz");
        CHECK(!MochaExtractToken("https://example.com/share/AbC123", &token) ||
              token == "AbC123");
        CHECK(!MochaExtractToken("https://mocha.my/share/", &token));

        std::string dl;
        CHECK(MochaParseDownloadJson("{\"url\":\"https://edge.example/f/abc?sig=x\"}", &dl,
                                     &err));
        CHECK(dl == "https://edge.example/f/abc?sig=x");
        CHECK(!MochaParseDownloadJson("{\"error\":\"Verification required\"}", &dl, &err));
        CHECK(err == "Verification required");
    }

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
