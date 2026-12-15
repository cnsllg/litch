#pragma once

#include <stdint.h>
#include <string>
#include <unordered_map>
#include <vector>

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
    // Alpha-blend rect over the current frame (modal dimming).
    void FillRectBlend(int x, int y, int w, int h, Color c, int alpha);
    // Axis-aligned filled rounded rectangle (scanline corners).
    void FillRoundedRect(int x, int y, int w, int h, int radius, Color c);
    void DrawText(int x, int y, int pixelSize, Color fg, const std::string& text);
    int TextWidth(const std::string& text, int pixelSize);
    void Present(uint64_t frameId);
    // Frame snapshot for modal overlays: capture the just-drawn frame
    // and restore it on later frames so only the overlay redraws
    // instead of the whole scene every frame.
    bool CaptureFrame();
    void RestoreFrame();
    bool HasSnapshot() const { return !snapshot_.empty(); }
    // Blit a package icon into the rect (rounded corners clipped).
    // Source may be a PNG file directly (e.g. /user/appmeta/<id>/icon0.png)
    // or a .pkg file (its first 512x512 PNG stream is extracted).
    // Decoded thumbnails are cached by cacheKey for the process
    // lifetime; returns false when no image could be loaded so the
    // caller can draw its fallback tile.
    bool DrawPkgIcon(const std::string& cacheKey, const std::string& imagePath, int x, int y,
                     int w, int h, int radius);

private:
    void EnsureFaceSize(int pixelSize);

    struct GlyphEntry {
        int w = 0, h = 0;
        int left = 0, top = 0;
        int advance = 0;
        std::vector<uint8_t> alpha;  // row-major coverage, h rows of w bytes
    };
    const GlyphEntry* GetGlyph(unsigned char ch, int pixelSize);

    struct CachedImage {
        int w = 0, h = 0;
        std::vector<uint32_t> px;  // 0xAARRGGBB
        bool failed = false;
    };

    int video_ = -1;
    void* base_ = nullptr;
    void* buffers_[2] = {};
    std::vector<uint32_t> snapshot_;
    OrbisKernelEqueue flipQueue_{};
    int active_ = 0;

    FT_Library ftLib_ = nullptr;
    FT_Face face_ = nullptr;
    int faceSize_ = 0;
    bool fontOk_ = false;

    // Glyph bitmap + advance cache keyed by (pixelSize << 8) | char.
    // Without this every frame re-renders every glyph (the main cause
    // of UI lag vs cached-texture UIs such as FPKGi+).
    std::unordered_map<uint32_t, GlyphEntry> glyphCache_;
    std::unordered_map<std::string, CachedImage> imageCache_;
};

}  // namespace litch::ui
