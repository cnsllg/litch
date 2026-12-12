#include "ui/renderer.h"

#include <stdio.h>
#include <math.h>
#include <string.h>

#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>

#include "app/logger.h"

namespace litch::ui {
namespace {

constexpr int kWidth = 1920;
constexpr int kHeight = 1080;
constexpr int kNumBuffers = 2;
constexpr size_t kAlignment = 0x200000;

uint32_t Pack(Color c) {
    return 0x80000000u | ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | c.b;
}

size_t AlignUp(size_t v, size_t a) { return (v + a - 1) / a * a; }

}  // namespace

Renderer::~Renderer() {
    if (face_) FT_Done_Face(face_);
    if (ftLib_) FT_Done_FreeType(ftLib_);
    if (video_ >= 0) sceVideoOutClose(video_);
}

bool Renderer::Init(const char* fontPath) {
    auto& log = app::GetLogger();
    video_ = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (video_ < 0) {
        log.Error("renderer: sceVideoOutOpen failed (%d)", video_);
        return false;
    }
    const size_t frameSize = (size_t)kWidth * kHeight * 4;
    const size_t allocSize = AlignUp(frameSize * kNumBuffers, kAlignment);
    off_t off = 0;
    if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), allocSize,
                                      kAlignment, 3, &off) < 0) {
        log.Error("renderer: sceKernelAllocateDirectMemory failed");
        return false;
    }
    if (sceKernelMapDirectMemory(&base_, allocSize, 0x33, 0, off, kAlignment) < 0) {
        log.Error("renderer: sceKernelMapDirectMemory failed");
        return false;
    }
    uintptr_t cursor = reinterpret_cast<uintptr_t>(base_);
    for (int i = 0; i < kNumBuffers; ++i) {
        buffers_[i] = reinterpret_cast<void*>(cursor);
        cursor += frameSize;
    }
    OrbisVideoOutBufferAttribute attr;
    memset(&attr, 0, sizeof(attr));
    sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, kWidth, kHeight, kWidth);
    if (sceVideoOutRegisterBuffers(video_, 0, reinterpret_cast<void* const*>(buffers_),
                                   kNumBuffers, &attr) < 0) {
        log.Error("renderer: sceVideoOutRegisterBuffers failed");
        return false;
    }
    if (sceKernelCreateEqueue(&flipQueue_, "litch flip") == 0)
        sceVideoOutAddFlipEvent(flipQueue_, video_, 0);
    sceVideoOutSetFlipRate(video_, 0);

    // Font (PS4 FreeType system module). Font failure is not fatal: the UI still
    // draws shapes, only the text is missing.
    uint32_t mrc = sceSysmoduleLoadModule(ORBIS_SYSMODULE_FREETYPE_OL);
    int frc = FT_Init_FreeType(&ftLib_);
    if (mrc == 0 && frc == 0 && ftLib_) {
        frc = FT_New_Face(ftLib_, fontPath, 0, &face_);
        if (frc == 0 && face_) {
            fontOk_ = true;
            log.Info("renderer: font %s ready", fontPath);
        }
    }
    if (!fontOk_) {
        // Without the font every text draw is a no-op (shapes still render).
        log.Warn("renderer: font unavailable (%s) mrc=0x%x frc=%d; text will not render",
                 fontPath, mrc, frc);
    }
    return true;
}

void Renderer::EnsureFaceSize(int pixelSize) {
    if (!fontOk_ || !face_) return;
    if (pixelSize != faceSize_) {
        // SceFreeType: FT_Set_Pixel_Sizes is not declared; use
        // FT_Set_Char_Size (26.6 fixed point, 72 dpi).
        FT_Set_Char_Size(face_, 0, (FT_F26Dot6)(pixelSize << 6), 72, 72);
        faceSize_ = pixelSize;
    }
}

void Renderer::Clear(Color c) {
    uint32_t* fb = static_cast<uint32_t*>(buffers_[active_]);
    uint32_t v = Pack(c);
    uint32_t total = (uint32_t)kWidth * kHeight;
    for (uint32_t i = 0; i < total; ++i) fb[i] = v;
}

void Renderer::FillRect(int x, int y, int w, int h, Color c) {
    if (w <= 0 || h <= 0) return;
    uint32_t* fb = static_cast<uint32_t*>(buffers_[active_]);
    uint32_t v = Pack(c);
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > kWidth ? kWidth : x + w;
    int y1 = y + h > kHeight ? kHeight : y + h;
    for (int row = y0; row < y1; ++row) {
        uint32_t* line = fb + row * kWidth;
        for (int col = x0; col < x1; ++col) line[col] = v;
    }
}

void Renderer::FillRoundedRect(int x, int y, int w, int h, int radius, Color c) {
    if (w <= 0 || h <= 0) return;
    if (radius <= 0) {
        FillRect(x, y, w, h, c);
        return;
    }
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;
    for (int row = 0; row < h; ++row) {
        int edge = row < radius ? row : (h - 1 - row < radius ? h - 1 - row : radius);
        int inset = 0;
        if (edge < radius) {
            double t = (double)edge;
            double r = (double)radius;
            int dx = (int)sqrt(2.0 * r * t - t * t);
            inset = radius - dx;
        }
        FillRect(x + inset, y + row, w - 2 * inset, 1, c);
    }
}

int Renderer::TextWidth(const std::string& text, int pixelSize) {
    if (!fontOk_) return (int)text.size() * pixelSize / 2;
    EnsureFaceSize(pixelSize);
    int width = 0;
    for (unsigned char ch : text) {
        FT_UInt idx = FT_Get_Char_Index(face_, ch);
        if (FT_Load_Glyph(face_, idx, FT_LOAD_DEFAULT) != 0) continue;
        width += (int)(face_->glyph->advance.x >> 6);
    }
    return width;
}

void Renderer::DrawText(int x, int y, int pixelSize, Color fg, const std::string& text) {
    if (!fontOk_) return;
    EnsureFaceSize(pixelSize);
    uint32_t* fb = static_cast<uint32_t*>(buffers_[active_]);
    const int ascent = face_->size ? (int)(face_->size->metrics.ascender >> 6) : pixelSize;
    int baseline = y + (ascent > 0 ? ascent : pixelSize);
    int penX = x;
    for (unsigned char ch : text) {
        if (ch == '\n') {
            penX = x;
            baseline += pixelSize * 13 / 10;
            continue;
        }
        FT_UInt glyph_index = FT_Get_Char_Index(face_, ch);
        if (FT_Load_Glyph(face_, glyph_index, FT_LOAD_DEFAULT) != 0) continue;
        FT_GlyphSlot g = face_->glyph;
        if (FT_Render_Glyph(g, ft_render_mode_normal) != 0) continue;
        FT_Bitmap& bm = g->bitmap;
        int gx = penX + (int)g->bitmap_left;
        int gy = baseline - (int)g->bitmap_top;
        for (unsigned int row = 0; row < bm.rows; ++row) {
            int py = gy + (int)row;
            if (py < 0 || py >= kHeight) continue;
            const unsigned char* src = bm.buffer + (size_t)row * bm.pitch;
            uint32_t* dst = fb + py * kWidth;
            for (unsigned int col = 0; col < bm.width; ++col) {
                int px = gx + (int)col;
                if (px < 0 || px >= kWidth) continue;
                unsigned int alpha = src[col];
                if (alpha == 0) continue;
                uint32_t cur = dst[px];
                uint32_t cr = (cur >> 16) & 0xFF, cg = (cur >> 8) & 0xFF, cb = cur & 0xFF;
                uint32_t r = (fg.r * alpha + cr * (255 - alpha)) / 255;
                uint32_t gg = (fg.g * alpha + cg * (255 - alpha)) / 255;
                uint32_t b = (fg.b * alpha + cb * (255 - alpha)) / 255;
                dst[px] = 0x80000000u | (r << 16) | (gg << 8) | b;
            }
        }
        penX += (int)(g->advance.x >> 6);
    }
}

void Renderer::Present(uint64_t frameId) {
    sceVideoOutSubmitFlip(video_, active_, ORBIS_VIDEO_OUT_FLIP_VSYNC, frameId);
    for (;;) {
        OrbisVideoOutFlipStatus status;
        sceVideoOutGetFlipStatus(video_, &status);
        if (status.flipArg == frameId) break;
        OrbisKernelEvent event;
        int32_t count = 0;
        if (sceKernelWaitEqueue(flipQueue_, &event, 1, &count, 0) != 0) break;
    }
    active_ = (active_ + 1) % kNumBuffers;
}

}  // namespace litch::ui
