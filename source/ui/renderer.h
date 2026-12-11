#pragma once

#include <stdint.h>
#include <string>

// SceFreeType PS4 memakai subset header proto-include.h (pola sampel
// OpenOrbis _common): deklarasi fungsi terbatas + tipe lengkap via
// ftglyph.h yang di-include proto-include.h itu sendiri.
#include <proto-include.h>

#include <orbis/VideoOut.h>

// Renderer VideoOut double-buffer + teks FreeType (pola sampel OpenOrbis,
// dipakai Fase 0 hello-world dan Spike S1). Pixel format framebuffer:
// 0x80000000 | r<<16 | g<<8 | b (A8R8G8B8 seperti sampel _common).
namespace litch::ui {

struct Color {
    uint8_t r, g, b;
};

class Renderer {
public:
    ~Renderer();

    bool Init(const char* fontPath);
    void Clear(Color c);
    void FillRect(int x, int y, int w, int h, Color c);
    void DrawText(int x, int y, int pixelSize, Color fg, const std::string& text);
    int TextWidth(const std::string& text, int pixelSize);
    void Present(uint64_t frameId);

private:
    void EnsureFaceSize(int pixelSize);

    int video_ = -1;
    void* base_ = nullptr;
    void* buffers_[2] = {};
    OrbisKernelEqueue flipQueue_{};
    int active_ = 0;

    FT_Library ftLib_ = nullptr;
    FT_Face face_ = nullptr;
    int faceSize_ = 0;
    bool fontOk_ = false;
};

}  // namespace litch::ui
