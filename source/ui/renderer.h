#pragma once

#include <stdint.h>
#include <string>

// PS4 SceFreeType uses the proto-include.h subset header (OpenOrbis
// _common sample pattern): limited function declarations + full types via
// ftglyph.h, which proto-include.h itself includes.
#include <proto-include.h>

#include <orbis/VideoOut.h>

// Double-buffered VideoOut renderer + FreeType text (OpenOrbis sample pattern,
// used by the Phase 0 hello-world and Spike S1). Framebuffer pixel format:
// 0x80000000 | r<<16 | g<<8 | b (A8R8G8B8 like the _common sample).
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
    // Axis-aligned filled rounded rectangle (scanline corners).
    void FillRoundedRect(int x, int y, int w, int h, int radius, Color c);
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
