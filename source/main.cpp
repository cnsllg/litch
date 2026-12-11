// Litch — Fase 0 hello-world.
//
// Tujuan Fase 0: membuktikan toolchain OpenOrbis dapat membangun fpkg
// yang terinstall & terbuka di konsol. Aplikasi ini hanya menggambar
// pola bergerak lewat VideoOut dan keluar saat tombol Options ditekan
// (atau ditutup paksa lewat tombol PS). Renderer/queue/settings penuh
// adalah Fase 2+, bukan di sini.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>

namespace {

constexpr int kWidth = 1920;
constexpr int kHeight = 1080;
constexpr int kNumBuffers = 2;
constexpr size_t kAlignment = 0x200000;

uint32_t PackColor(uint8_t r, uint8_t g, uint8_t b) {
    return 0x80000000u | (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

size_t AlignUp(size_t value, size_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

struct Renderer {
    int video = -1;
    void* base = nullptr;
    size_t alloc_size = 0;
    off_t direct_off = 0;
    void* buffers[kNumBuffers] = {};
    OrbisKernelEqueue flip_queue = {};
    int active = 0;

    bool Init() {
        video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
        if (video < 0) {
            printf("Litch: sceVideoOutOpen gagal (%d)\n", video);
            return false;
        }

        const size_t frame_size = static_cast<size_t>(kWidth) * kHeight * 4;
        alloc_size = AlignUp(frame_size * kNumBuffers, kAlignment);
        int rc = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(),
                                                alloc_size, kAlignment, 3, &direct_off);
        if (rc < 0) {
            printf("Litch: sceKernelAllocateDirectMemory gagal (%d)\n", rc);
            return false;
        }
        rc = sceKernelMapDirectMemory(&base, alloc_size, 0x33, 0, direct_off, kAlignment);
        if (rc < 0) {
            printf("Litch: sceKernelMapDirectMemory gagal (%d)\n", rc);
            return false;
        }

        uintptr_t cursor = reinterpret_cast<uintptr_t>(base);
        for (int i = 0; i < kNumBuffers; ++i) {
            buffers[i] = reinterpret_cast<void*>(cursor);
            cursor += frame_size;
        }

        OrbisVideoOutBufferAttribute attr;
        memset(&attr, 0, sizeof(attr));
        sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, kWidth, kHeight, kWidth);
        rc = sceVideoOutRegisterBuffers(video, 0, reinterpret_cast<void* const*>(buffers),
                                        kNumBuffers, &attr);
        if (rc < 0) {
            printf("Litch: sceVideoOutRegisterBuffers gagal (%d)\n", rc);
            return false;
        }

        rc = sceKernelCreateEqueue(&flip_queue, "litch flip");
        if (rc == 0) {
            sceVideoOutAddFlipEvent(flip_queue, video, 0);
        }
        sceVideoOutSetFlipRate(video, 0);
        return true;
    }

    void Draw(uint64_t frame) {
        uint32_t* fb = static_cast<uint32_t*>(buffers[active]);
        const uint32_t bg = PackColor(0x14, 0x1B, 0x2A);
        const uint32_t total = static_cast<uint32_t>(kWidth) * kHeight;
        for (uint32_t i = 0; i < total; ++i) fb[i] = bg;

        auto rect = [&](int x, int y, int w, int h, uint32_t color) {
            for (int row = y; row < y + h; ++row) {
                uint32_t* line = fb + row * kWidth + x;
                for (int col = 0; col < w; ++col) line[col] = color;
            }
        };

        // Garis judul statis + palang hijau bergerak: bukti render loop jalan.
        rect(160, 200, 1600, 12, PackColor(0xEC, 0xF2, 0xF5));
        rect(160, 228, 640, 8, PackColor(0x2E, 0xCC, 0x71));
        const int bar_w = 480;
        const int bar_x = static_cast<int>(frame * 8 % (kWidth - 320 - bar_w)) + 160;
        rect(bar_x, 500, bar_w, 80, PackColor(0x2E, 0xCC, 0x71));
        rect(160, 620, 1600, 4, PackColor(0x3A, 0x4A, 0x5F));
    }

    void FlipAndWait(int64_t frame_id) {
        sceVideoOutSubmitFlip(video, active, ORBIS_VIDEO_OUT_FLIP_VSYNC, frame_id);
        for (;;) {
            OrbisVideoOutFlipStatus status;
            sceVideoOutGetFlipStatus(video, &status);
            if (status.flipArg == frame_id) break;
            OrbisKernelEvent event;
            int32_t count = 0;
            if (sceKernelWaitEqueue(flip_queue, &event, 1, &count, 0) != 0) break;
        }
        active = (active + 1) % kNumBuffers;
    }
};

int OpenPad() {
    if (scePadInit() != 0) return -1;
    OrbisUserServiceInitializeParams param;
    param.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    if (sceUserServiceInitialize(&param) != 0) return -1;
    int32_t user_id = -1;
    if (sceUserServiceGetInitialUser(&user_id) != 0) return -1;
    return scePadOpen(user_id, 0, 0, nullptr);
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    printf("Litch Fase 0 hello-world: mulai.\n");

    Renderer renderer;
    if (!renderer.Init()) {
        printf("Litch: inisialisasi renderer gagal, keluar.\n");
        return -1;
    }

    const int pad = OpenPad();
    if (pad < 0) {
        printf("Litch: pad tidak tersedia; tetap tampil, Options tidak akan berfungsi.\n");
    }

    printf("Litch: tampil. Tekan Options untuk keluar (atau tombol PS).\n");
    for (uint64_t frame = 0;; ++frame) {
        if (pad >= 0) {
            OrbisPadData pad_data;
            if (scePadReadState(pad, &pad_data) == 0 &&
                (pad_data.buttons & ORBIS_PAD_BUTTON_OPTIONS)) {
                break;
            }
        }
        renderer.Draw(frame);
        renderer.FlipAndWait(static_cast<int64_t>(frame));
    }

    printf("Litch: keluar bersih.\n");
    return 0;
}
