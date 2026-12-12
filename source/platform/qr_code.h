#pragma once

#include <string>
#include <vector>

// Minimal QR encoder for short URLs (the web-config address shown on
// the Settings screen so a phone can scan it). Byte mode, error
// correction level M, versions 1..6 — enough for
// "http://<ipv4>:8080/c/<10-char token>" (~40 chars) with headroom.
// The matrix has no quiet zone; the caller adds its own border.
namespace litch::platform {

struct QrCode {
    int version = 0;
    int size = 0;  // modules per side (4*version + 17)
    std::vector<std::vector<bool>> modules;  // [row][col], true = dark
};

// Returns false when the text does not fit versions 1..6 at level M.
bool EncodeQr(const std::string& text, QrCode* out);

}  // namespace litch::platform
