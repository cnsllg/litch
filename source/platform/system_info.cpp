#include "platform/system_info.h"

#include <stdio.h>
#include <string.h>

#if defined(__PS4__)
#include <orbis/libkernel.h>
#endif

namespace litch::platform {

FirmwareInfo GetFirmwareInfo() {
    FirmwareInfo info;
#if defined(__PS4__)
    OrbisKernelSwVersion ver{};
    int32_t rc = sceKernelGetSystemSwVersion(&ver);

    std::string hex;
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(&ver);
    char pair[4];
    for (size_t i = 0; i < sizeof(ver); ++i) {
        snprintf(pair, sizeof(pair), "%02x", bytes[i]);
        hex += pair;
    }
    char raw[256];
    snprintf(raw, sizeof(raw), "rc=%d version=0x%08x raw=%s", (int)rc, (unsigned)ver.Version,
             hex.c_str());
    info.raw = raw;

    std::string v(ver.VersionString, strnlen(ver.VersionString, sizeof(ver.VersionString)));
    size_t begin = v.find_first_not_of(" \t\0", 0, 3);
    size_t end = v.find_last_not_of(" \t");
    if (begin != std::string::npos && end != std::string::npos && end >= begin) {
        v = v.substr(begin, end - begin + 1);
    } else {
        v.clear();
    }
    bool printable = true;
    for (char c : v) {
        if (c < 0x20 || c > 0x7E) printable = false;
    }
    info.version = printable ? v : "";
#endif
    return info;
}

}  // namespace litch::platform
