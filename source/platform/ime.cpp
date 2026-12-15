#include <stdint.h>  // must come before the orbis headers (rtc.h uses it without including it)

#include "platform/ime.h"

#include <stdio.h>
#include <string.h>

#include <orbis/ImeDialog.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>

#include "app/logger.h"

namespace litch::platform {
namespace {

// libSceImeDialog reads/writes UTF-16 code units regardless of the
// toolchain wchar_t width (musl wchar_t is 32-bit here: feeding it
// 32-bit units made the console show only the first character of the
// title and the prefilled text, proven on console Dec 2026). Convert
// explicitly to/from uint16_t instead of relying on wchar_t.
void Utf8ToWide16(const char* src, uint16_t* dst, size_t cap) {
    size_t out = 0;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(src ? src : "");
    while (*p && out + 1 < cap) {
        uint32_t cp = 0;
        size_t len = 0;
        if (*p < 0x80) { cp = *p; len = 1; }
        else if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) { cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F); len = 2; }
        else if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
            cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); len = 3;
        } else { cp = '?'; len = 1; }
        p += len;
        if (cp <= 0xFFFF) {
            dst[out++] = (uint16_t)cp;
        } else if (out + 2 < cap) {
            cp -= 0x10000;
            dst[out++] = (uint16_t)(0xD800 | (cp >> 10));
            dst[out++] = (uint16_t)(0xDC00 | (cp & 0x3FF));
        } else {
            dst[out++] = (uint16_t)'?';
        }
    }
    dst[out] = 0;
}

void Wide16ToUtf8(const uint16_t* src, char* dst, size_t cap) {
    size_t out = 0;
    for (size_t i = 0; src[i] && out + 4 < cap; ++i) {
        uint32_t cp = src[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && src[i + 1] >= 0xDC00 && src[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (src[i + 1] - 0xDC00);
            ++i;
        }
        if (cp < 0x80) {
            dst[out++] = (char)cp;
        } else if (cp < 0x800) {
            dst[out++] = (char)(0xC0 | (cp >> 6));
            dst[out++] = (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            dst[out++] = (char)(0xE0 | (cp >> 12));
            dst[out++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            dst[out++] = (char)(0x80 | (cp & 0x3F));
        } else {
            dst[out++] = (char)(0xF0 | (cp >> 18));
            dst[out++] = (char)(0x80 | ((cp >> 12) & 0x3F));
            dst[out++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            dst[out++] = (char)(0x80 | (cp & 0x3F));
        }
    }
    dst[out] = '\0';
}

}  // namespace

bool ShowTextInput(const char* title, char* buffer, size_t bufferSize) {
    if (!buffer || bufferSize < 2) return false;

    auto& log = app::GetLogger();
    int32_t userId = -1;
    int32_t grc = sceUserServiceGetInitialUser(&userId);
    if (grc != 0 || userId < 0) {
        // Pad::Init() already initialized UserService in this process; a second
        // init may fail, so do not bail out here — just fetch the user again.
        OrbisUserServiceInitializeParams uparam;
        uparam.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
        int32_t irc = sceUserServiceInitialize(&uparam);
        grc = sceUserServiceGetInitialUser(&userId);
        log.Info("ime: UserServiceInit=%d GetInitialUser=%d id=%d", irc, grc, userId);
    }
    if (grc != 0 || userId < 0) {
        log.Error("ime: could not get user id (rc=%d)", grc);
        return false;
    }

    static uint16_t wideBuffer[512];
    static uint16_t titleBuffer[128];
    Utf8ToWide16(buffer, wideBuffer, 512);
    Utf8ToWide16(title, titleBuffer, 128);

    OrbisImeDialogSetting setting;
    memset(&setting, 0, sizeof(setting));
    setting.userId = (uint32_t)userId;
    setting.type = ORBIS_TYPE_BASIC_LATIN;
    setting.supportedLanguages =
        (1ULL << ORBIS_IME_KEYBOARD_TYPE_ENGLISH_US) |
        (1ULL << ORBIS_IME_KEYBOARD_TYPE_ENGLISH_GB);
    setting.enterLabel = ORBIS_BUTTON_LABEL_GO;
    setting.inputMethod = ORBIS__DEFAULT;
    setting.maxTextLength = 511;
    setting.inputTextBuffer = reinterpret_cast<wchar_t*>(wideBuffer);
    // The IME panel anchors at (posx,posy): CENTER at (0,0) puts the panel
    // in the top-left corner (proven on console). Center of screen instead:
    // (960,540) with CENTER/CENTER. (BOTTOM at y=1080 was rejected by Init
    // with 0x80BC0019 — the anchor must stay strictly inside the screen.)
    setting.posx = 960.0f;
    setting.posy = 540.0f;
    setting.horizontalAlignment = ORBIS_H_CENTER;
    setting.verticalAlignment = ORBIS_V_CENTER;
    setting.title = reinterpret_cast<const wchar_t*>(titleBuffer);

    uint32_t mod1 = sceSysmoduleLoadModule(ORBIS_SYSMODULE_IME_DIALOG);
    uint32_t mod2 = sceSysmoduleLoadModule(ORBIS_SYSMODULE_LIBIME);
    log.Info("ime: loadModule IME_DIALOG=0x%08X LIBIME=0x%08X", mod1, mod2);

    // The extended param must be a valid struct (nullptr was suspected to crash in libSceImeDialog).
    OrbisImeSettingsExtended extended;
    memset(&extended, 0, sizeof(extended));
    log.Info("ime: opening dialog user=%d type=%d maxLen=%u", userId, (int)setting.type,
             setting.maxTextLength);
    int32_t rc = sceImeDialogInit(&setting, &extended);
    if (rc != 0 && (uint32_t)rc == 0x80BC0001u) {
        // Already initialized: a previous abort left the dialog
        // initialized. Terminate the stale instance and retry once.
        int32_t trc = sceImeDialogTerm();
        log.Warn("ime: Init already-initialized, Term rc=%d, retrying", trc);
        rc = sceImeDialogInit(&setting, &extended);
    }
    log.Info("ime: sceImeDialogInit rc=%d", rc);
    if (rc != 0) {
        return false;
    }
    int waits = 0;
    while (sceImeDialogGetStatus() == ORBIS_DIALOG_STATUS_RUNNING && waits < 1200) {
        sceKernelUsleep(50000);
        ++waits;
    }
    if (waits >= 1200) {
        log.Error("ime: dialog did not finish within 60s, aborting");
        sceImeDialogAbort();
        // Term before the dialog actually stops leaves it initialized
        // (every later Init then fails 0x80BC0001): wait for the stop.
        for (int i = 0; i < 40 && sceImeDialogGetStatus() == ORBIS_DIALOG_STATUS_RUNNING; ++i) {
            sceKernelUsleep(50000);
        }
        int32_t trc = sceImeDialogTerm();
        log.Warn("ime: abort cleanup Term rc=%d status=%d", trc,
                 (int)sceImeDialogGetStatus());
        return false;
    }
    OrbisDialogResult result;
    memset(&result, 0, sizeof(result));
    grc = sceImeDialogGetResult(&result);
    log.Info("ime: dialog finished GetResult=%d endstatus=%d", grc, (int)result.endstatus);
    int32_t trc = sceImeDialogTerm();
    if (trc != 0) log.Warn("ime: Term rc=%d", trc);
    if (grc != 0 || result.endstatus != ORBIS_DIALOG_OK) {
        return false;
    }
    Wide16ToUtf8(wideBuffer, buffer, bufferSize);
    return true;
}

}  // namespace litch::platform
