#include "ui/renderer.h"

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include <algorithm>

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

// --- PNG extraction from a .pkg file + minimal PNG decoding ---
// Package icons (sce_sys/icon0.png, 512x512) are stored uncompressed
// near the start of the PFS data in practice (verified on real
// packages on console), so a signature scan of the first 8 MiB finds
// them without a full PFS parser. Direct .png files (appmeta icons)
// take the same path with the signature at offset 0.

uint32_t ReadBE32(const unsigned char* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

bool ExtractPngFromFile(const std::string& path, std::string* pngOut) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;

    const size_t kScanLimit = 8u << 20;
    std::string head;
    {
        char buf[65536];
        while (head.size() < kScanLimit) {
            size_t want = std::min(sizeof(buf), kScanLimit - head.size());
            size_t n = fread(buf, 1, want, f);
            if (n == 0) break;
            head.append(buf, n);
        }
    }
    static const unsigned char kSig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    long long chosenOffset = -1;
    long long firstOffset = -1;
    size_t pos = 0;
    while (true) {
        size_t at = head.find(reinterpret_cast<const char*>(kSig), pos, 8);
        if (at == std::string::npos) break;
        if (firstOffset < 0) firstOffset = (long long)at;
        if (at + 24 <= head.size() && memcmp(head.data() + at + 12, "IHDR", 4) == 0) {
            uint32_t w = ReadBE32(reinterpret_cast<const unsigned char*>(head.data() + at + 16));
            uint32_t h = ReadBE32(reinterpret_cast<const unsigned char*>(head.data() + at + 20));
            if (w == 512 && h == 512) {
                chosenOffset = (long long)at;
                break;
            }
        }
        pos = at + 8;
    }
    if (chosenOffset < 0) chosenOffset = firstOffset;
    if (chosenOffset < 0) {
        fclose(f);
        return false;
    }

    // Seek past the signature: it is placed into `png` manually below,
    // and the chunk walk must start at the first chunk header.
    if (fseeko(f, (off_t)chosenOffset + 8, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }
    std::string png;
    png.resize(8);
    memcpy(&png[0], kSig, 8);
    bool sawIend = false;
    while (png.size() <= kScanLimit) {
        unsigned char hdr[8];
        if (fread(hdr, 1, 8, f) != 8) break;
        uint32_t len = ReadBE32(hdr);
        if (len > kScanLimit) break;
        png.append(reinterpret_cast<const char*>(hdr), 8);
        std::string chunkData;
        chunkData.resize(len);
        if (len > 0 && fread(&chunkData[0], 1, len, f) != len) break;
        png += chunkData;
        unsigned char crc[4];
        if (fread(crc, 1, 4, f) != 4) break;
        png.append(reinterpret_cast<const char*>(crc), 4);
        if (memcmp(hdr + 4, "IEND", 4) == 0) {
            sawIend = true;
            break;
        }
    }
    fclose(f);
    if (!sawIend) return false;
    *pngOut = png;
    return true;
}

struct DecodedImage {
    int w = 0, h = 0;
    std::vector<uint32_t> px;  // 0xAARRGGBB
};

bool DecodePng(const std::string& png, DecodedImage* out) {
    if (png.size() < 8 || memcmp(png.data(), "\x89PNG\r\n\x1a\n", 8) != 0) return false;
    uint32_t width = 0, height = 0;
    int bitDepth = 0, colorType = -1, interlace = 0;
    std::string idat;
    size_t pos = 8;
    bool sawIend = false;
    while (pos + 12 <= png.size()) {
        uint32_t len = ReadBE32(reinterpret_cast<const unsigned char*>(png.data() + pos));
        const unsigned char* type = reinterpret_cast<const unsigned char*>(png.data() + pos + 4);
        if (pos + 12 + len > png.size()) return false;
        const unsigned char* data = reinterpret_cast<const unsigned char*>(png.data() + pos + 8);
        if (memcmp(type, "IHDR", 4) == 0 && len >= 13) {
            width = ReadBE32(data);
            height = ReadBE32(data + 4);
            bitDepth = data[8];
            colorType = data[9];
            interlace = data[12];
        } else if (memcmp(type, "IDAT", 4) == 0) {
            idat.append(reinterpret_cast<const char*>(data), len);
        } else if (memcmp(type, "IEND", 4) == 0) {
            sawIend = true;
            break;
        }
        pos += 12 + len;
    }
    if (!sawIend || width == 0 || height == 0 || width > 2048 || height > 2048 ||
        (uint64_t)width * height > 4000000) {
        return false;
    }
    if (bitDepth != 8 || interlace != 0 || (colorType != 2 && colorType != 6)) return false;
    const int bpp = colorType == 6 ? 4 : 3;
    const size_t stride = (size_t)width * (size_t)bpp;
    const size_t rawSize = (stride + 1) * (size_t)height;
    std::vector<uint8_t> raw(rawSize);
    uLongf destLen = (uLongf)rawSize;
    if (uncompress(raw.data(), &destLen, reinterpret_cast<const Bytef*>(idat.data()),
                   (uLong)idat.size()) != Z_OK ||
        destLen != rawSize) {
        return false;
    }
    // Unfilter scanlines.
    std::vector<uint8_t> pixels(stride * (size_t)height);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* srcRow = raw.data() + (size_t)y * (stride + 1);
        uint8_t filter = srcRow[0];
        const uint8_t* src = srcRow + 1;
        uint8_t* dst = pixels.data() + (size_t)y * stride;
        const uint8_t* prev = y > 0 ? pixels.data() + (size_t)(y - 1) * stride : nullptr;
        for (size_t x = 0; x < stride; ++x) {
            int left = x >= (size_t)bpp ? dst[x - bpp] : 0;
            int up = prev ? prev[x] : 0;
            int upLeft = (prev && x >= (size_t)bpp) ? prev[x - bpp] : 0;
            int value = src[x];
            switch (filter) {
                case 0: break;
                case 1: value += left; break;
                case 2: value += up; break;
                case 3: value += (left + up) / 2; break;
                case 4: {
                    int p = left + up - upLeft;
                    int pa = abs(p - left);
                    int pb = abs(p - up);
                    int pc = abs(p - upLeft);
                    int pred = (pa <= pb && pa <= pc) ? left : (pb <= pc ? up : upLeft);
                    value += pred;
                    break;
                }
                default: return false;
            }
            dst[x] = (uint8_t)(value & 0xFF);
        }
    }
    out->w = (int)width;
    out->h = (int)height;
    out->px.resize((size_t)width * height);
    for (size_t i = 0; i < (size_t)width * height; ++i) {
        const uint8_t* p = pixels.data() + i * (size_t)bpp;
        uint32_t a = bpp == 4 ? p[3] : 255;
        out->px[i] = (a << 24) | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2];
    }
    return true;
}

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

void Renderer::FillRectBlend(int x, int y, int w, int h, Color c, int alpha) {
    if (w <= 0 || h <= 0) return;
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    if (alpha == 0) return;
    uint32_t* fb = static_cast<uint32_t*>(buffers_[active_]);
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > kWidth ? kWidth : x + w;
    int y1 = y + h > kHeight ? kHeight : y + h;
    // x/255 approximated as (x*257)>>16 (rounded): avoids three
    // integer divisions per pixel on the full-screen dim path.
    auto blendChan = [](int s, int d, int a) -> uint32_t {
        int t = s * a + d * (255 - a);
        int v = (t * 257 + 32768) >> 16;
        return (uint32_t)(v > 255 ? 255 : v);
    };
    for (int row = y0; row < y1; ++row) {
        uint32_t* line = fb + row * kWidth;
        for (int col = x0; col < x1; ++col) {
            uint32_t cur = line[col];
            uint32_t r = blendChan(c.r, (int)((cur >> 16) & 0xFF), alpha);
            uint32_t g = blendChan(c.g, (int)((cur >> 8) & 0xFF), alpha);
            uint32_t b = blendChan(c.b, (int)(cur & 0xFF), alpha);
            line[col] = 0x80000000u | (r << 16) | (g << 8) | b;
        }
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

const Renderer::GlyphEntry* Renderer::GetGlyph(unsigned char ch, int pixelSize) {
    uint32_t key = ((uint32_t)pixelSize << 8) | (uint32_t)ch;
    auto it = glyphCache_.find(key);
    if (it != glyphCache_.end()) return &it->second;
    if (glyphCache_.size() > 8192) glyphCache_.clear();
    GlyphEntry entry;
    if (fontOk_ && face_) {
        EnsureFaceSize(pixelSize);
        FT_UInt idx = FT_Get_Char_Index(face_, ch);
        if (FT_Load_Glyph(face_, idx, FT_LOAD_DEFAULT) == 0 &&
            FT_Render_Glyph(face_->glyph, ft_render_mode_normal) == 0) {
            FT_GlyphSlot g = face_->glyph;
            FT_Bitmap& bm = g->bitmap;
            entry.w = (int)bm.width;
            entry.h = (int)bm.rows;
            entry.left = (int)g->bitmap_left;
            entry.top = (int)g->bitmap_top;
            entry.advance = (int)(g->advance.x >> 6);
            entry.alpha.reserve((size_t)entry.w * (size_t)entry.h);
            for (int row = 0; row < entry.h; ++row) {
                const unsigned char* src = bm.buffer + (size_t)row * bm.pitch;
                entry.alpha.insert(entry.alpha.end(), src, src + entry.w);
            }
        }
    }
    auto inserted = glyphCache_.emplace(key, std::move(entry));
    return &inserted.first->second;
}

int Renderer::TextWidth(const std::string& text, int pixelSize) {
    if (!fontOk_) return (int)text.size() * pixelSize / 2;
    int width = 0;
    for (unsigned char ch : text) {
        const GlyphEntry* g = GetGlyph(ch, pixelSize);
        if (g) width += g->advance;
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
        const GlyphEntry* g = GetGlyph(ch, pixelSize);
        if (!g) continue;
        const int gx = penX + g->left;
        const int gy = baseline - g->top;
        for (int row = 0; row < g->h; ++row) {
            int py = gy + row;
            if (py < 0 || py >= kHeight) continue;
            const unsigned char* src = g->alpha.data() + (size_t)row * (size_t)g->w;
            uint32_t* dst = fb + py * kWidth;
            for (int col = 0; col < g->w; ++col) {
                int px = gx + col;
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
        penX += g->advance;
    }
}

bool Renderer::DrawPkgIcon(const std::string& cacheKey, const std::string& imagePath, int x, int y,
                           int w, int h, int radius) {
    if (w <= 0 || h <= 0 || imagePath.empty()) return false;
    auto it = imageCache_.find(cacheKey);
    if (it == imageCache_.end()) {
        CachedImage entry;
        entry.failed = true;
        std::string png;
        DecodedImage decoded;
        if (ExtractPngFromFile(imagePath, &png) && DecodePng(png, &decoded)) {
            // Downscale once to at most 256px on the longest side.
            const int maxDim = 256;
            int dw = decoded.w;
            int dh = decoded.h;
            if (dw > maxDim || dh > maxDim) {
                double scale = std::min((double)maxDim / dw, (double)maxDim / dh);
                int nw = std::max(1, (int)(dw * scale));
                int nh = std::max(1, (int)(dh * scale));
                std::vector<uint32_t> small((size_t)nw * nh);
                for (int row2 = 0; row2 < nh; ++row2) {
                    int sy = row2 * decoded.h / nh;
                    for (int col2 = 0; col2 < nw; ++col2) {
                        int sx = col2 * decoded.w / nw;
                        small[(size_t)row2 * nw + col2] =
                            decoded.px[(size_t)sy * decoded.w + sx];
                    }
                }
                dw = nw;
                dh = nh;
                decoded.px = std::move(small);
            }
            entry.w = dw;
            entry.h = dh;
            entry.px = std::move(decoded.px);
            entry.failed = false;
        }
        // One log line per source (the cache makes this once per job):
        // makes a missing icon diagnosable from app.log alone.
        if (entry.failed) {
            app::GetLogger().Warn("pkg icon: no image decoded from %s (fallback tile)",
                                  imagePath.c_str());
        } else {
            app::GetLogger().Info("pkg icon: %dx%d from %s", entry.w, entry.h,
                                  imagePath.c_str());
        }
        it = imageCache_.emplace(cacheKey, std::move(entry)).first;
    }
    const CachedImage& img = it->second;
    if (img.failed || img.w <= 0 || img.h <= 0) return false;

    uint32_t* fb = static_cast<uint32_t*>(buffers_[active_]);
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;
    // Fixed-point source stepping: one add per pixel instead of a
    // division per pixel on every icon blit, every frame.
    const int colStep = (int)(((long long)img.w << 16) / w);
    const int rowStep = (int)(((long long)img.h << 16) / h);
    int rowAcc = 0;
    for (int dy = 0; dy < h; ++dy) {
        int py = y + dy;
        int sy = rowAcc >> 16;
        rowAcc += rowStep;
        if (sy >= img.h) sy = img.h - 1;
        if (py < 0 || py >= kHeight) continue;
        int colAcc = 0;
        for (int dx = 0; dx < w; ++dx) {
            int sx = colAcc >> 16;
            colAcc += colStep;
            if (sx >= img.w) sx = img.w - 1;
            int px = x + dx;
            if (px < 0 || px >= kWidth) continue;
            if (radius > 0) {
                int cx = dx < radius ? radius : (dx >= w - radius ? w - 1 - radius : -1);
                int cy = dy < radius ? radius : (dy >= h - radius ? h - 1 - radius : -1);
                if (cx >= 0 && cy >= 0) {
                    int ddx = dx - cx;
                    int ddy = dy - cy;
                    if (ddx * ddx + ddy * ddy > radius * radius) continue;
                }
            }
            uint32_t src = img.px[(size_t)sy * img.w + sx];
            if ((src >> 24) == 0) continue;
            fb[py * kWidth + px] = 0x80000000u | (src & 0xFFFFFFu);
        }
    }
    return true;
}

bool Renderer::CaptureFrame() {
    const size_t total = (size_t)kWidth * (size_t)kHeight;
    if (snapshot_.size() != total) snapshot_.resize(total);
    memcpy(snapshot_.data(), buffers_[active_], total * sizeof(uint32_t));
    return true;
}

void Renderer::RestoreFrame() {
    if (snapshot_.empty()) return;
    memcpy(buffers_[active_], snapshot_.data(), snapshot_.size() * sizeof(uint32_t));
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
