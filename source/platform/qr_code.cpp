#include "platform/qr_code.h"

#include <stdint.h>
#include <string.h>

#include <algorithm>

namespace litch::platform {
namespace {

// Versions 1..6 at error-correction level M (spec tables: total
// codewords, EC codewords per block, block count, alignment centers).
struct VersionInfo {
    int totalCodewords;
    int ecPerBlock;
    int numBlocks;
    int remainderBits;
    int alignmentCenters[2];  // {first, last}; count derived from version
    int alignmentCount;
};

const VersionInfo kVersions[6] = {
    {26, 10, 1, 0, {0, 0}, 0},
    {44, 16, 1, 7, {6, 18}, 2},
    {70, 26, 1, 7, {6, 22}, 2},
    {100, 18, 2, 7, {6, 26}, 2},
    {134, 24, 2, 7, {6, 30}, 2},
    {172, 16, 4, 7, {6, 34}, 2},
};

int DataCodewords(const VersionInfo& v) { return v.totalCodewords - v.ecPerBlock * v.numBlocks; }

// --- GF(256) with primitive polynomial 0x11D, generator element 2 ---

struct GaloisTables {
    uint8_t expTable[512];
    uint8_t logTable[256];
    GaloisTables() {
        int x = 1;
        for (int i = 0; i < 255; ++i) {
            expTable[i] = (uint8_t)x;
            logTable[x] = (uint8_t)i;
            x <<= 1;
            if (x & 0x100) x ^= 0x11D;
        }
        for (int i = 255; i < 512; ++i) expTable[i] = expTable[i - 255];
    }
};

const GaloisTables& Tables() {
    static const GaloisTables tables;
    return tables;
}

uint8_t GfMultiply(uint8_t a, uint8_t b) {
    if (a == 0 || b == 0) return 0;
    const GaloisTables& t = Tables();
    return t.expTable[t.logTable[a] + t.logTable[b]];
}

// Reed-Solomon divisor (generator coefficients, degree = ec length).
std::vector<uint8_t> RsDivisor(int degree) {
    std::vector<uint8_t> result((size_t)degree, 0);
    result[(size_t)degree - 1] = 1;
    int root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            result[(size_t)j] = GfMultiply(result[(size_t)j], (uint8_t)root);
            if (j + 1 < degree) result[(size_t)j] ^= result[(size_t)(j + 1)];
        }
        root = GfMultiply((uint8_t)root, 2);
    }
    return result;
}

std::vector<uint8_t> RsRemainder(const std::vector<uint8_t>& data,
                                 const std::vector<uint8_t>& divisor) {
    std::vector<uint8_t> result(divisor.size(), 0);
    for (uint8_t b : data) {
        uint8_t factor = (uint8_t)(b ^ result[0]);
        for (size_t i = 1; i < result.size(); ++i) result[i - 1] = result[i];
        result[result.size() - 1] = 0;
        for (size_t i = 0; i < divisor.size(); ++i) {
            result[i] ^= GfMultiply(divisor[i], factor);
        }
    }
    return result;
}

// --- Bit stream building ---

struct BitBuffer {
    std::vector<bool> bits;
    void AppendBits(uint32_t value, int length) {
        for (int i = length - 1; i >= 0; --i) bits.push_back(((value >> i) & 1) != 0);
    }
};

class Matrix {
public:
    explicit Matrix(int size)
        : size_(size),
          modules_((size_t)size, std::vector<int8_t>((size_t)size, -1)),
          function_((size_t)size, std::vector<bool>((size_t)size, false)) {}

    int Size() const { return size_; }
    bool IsFunction(int x, int y) const { return function_[(size_t)y][(size_t)x]; }
    int8_t Get(int x, int y) const { return modules_[(size_t)y][(size_t)x]; }

    void SetFunction(int x, int y, int value) {
        if (x < 0 || x >= size_ || y < 0 || y >= size_) return;
        modules_[(size_t)y][(size_t)x] = (int8_t)value;
        function_[(size_t)y][(size_t)x] = true;
    }
    void SetData(int x, int y, int value) {
        if (x < 0 || x >= size_ || y < 0 || y >= size_) return;
        modules_[(size_t)y][(size_t)x] = (int8_t)value;
    }

    void DrawFunctionPatterns(const VersionInfo& info) {
        // Timing patterns.
        for (int i = 0; i < size_; ++i) {
            SetFunction(6, i, i % 2 == 0 ? 1 : 0);
            SetFunction(i, 6, i % 2 == 0 ? 1 : 0);
        }
        // Finder patterns with separators.
        DrawFinder(3, 3);
        DrawFinder(size_ - 4, 3);
        DrawFinder(3, size_ - 4);
        // Alignment patterns (skip the three corners overlapping finders).
        for (int i = 0; i < info.alignmentCount; ++i) {
            for (int j = 0; j < info.alignmentCount; ++j) {
                bool isFirstI = i == 0;
                bool isLastI = i == info.alignmentCount - 1;
                bool isFirstJ = j == 0;
                bool isLastJ = j == info.alignmentCount - 1;
                if ((isFirstI && isFirstJ) || (isFirstI && isLastJ) ||
                    (isLastI && isFirstJ)) {
                    continue;
                }
                DrawAlignment(info.alignmentCenters[j], info.alignmentCenters[i]);
            }
        }
        // Reserve format-information areas (values written per mask later).
        // Index 6 is the timing pattern crossing: format bits skip it.
        for (int i = 0; i <= 8; ++i) {
            if (i != 6) SetFunction(8, i, 0);
            if (i != 6) SetFunction(i, 8, 0);
        }
        for (int i = 0; i < 8; ++i) {
            SetFunction(size_ - 1 - i, 8, 0);
            SetFunction(8, size_ - 1 - i, 0);
        }
        SetFunction(8, size_ - 8, 1);  // dark module (drawn again by format)
    }

    void DrawFormatBits(int mask) {
        int bits = FormatBits(mask);
        auto getBit = [](int value, int i) { return (value >> i) & 1; };
        for (int i = 0; i <= 5; ++i) SetFunction(8, i, getBit(bits, i));
        SetFunction(8, 7, getBit(bits, 6));
        SetFunction(8, 8, getBit(bits, 7));
        SetFunction(7, 8, getBit(bits, 8));
        for (int i = 9; i < 15; ++i) SetFunction(14 - i, 8, getBit(bits, i));
        for (int i = 0; i < 8; ++i) SetFunction(size_ - 1 - i, 8, getBit(bits, i));
        for (int i = 8; i < 15; ++i) SetFunction(8, size_ - 15 + i, getBit(bits, i));
        SetFunction(8, size_ - 8, 1);  // dark module
    }

    static int FormatBits(int mask) {
        const int ecBits = 0;  // level M = 00
        int data = (ecBits << 3) | mask;
        int rem = data;
        for (int i = 0; i < 10; ++i) {
            rem = (rem << 1) ^ (((rem >> 9) & 1) * 0x537);
        }
        return ((data << 10) | rem) ^ 0x5412;
    }

    void ApplyMask(int mask) {
        for (int y = 0; y < size_; ++y) {
            for (int x = 0; x < size_; ++x) {
                if (function_[(size_t)y][(size_t)x]) continue;
                bool invert = false;
                switch (mask) {
                    case 0: invert = (y + x) % 2 == 0; break;
                    case 1: invert = y % 2 == 0; break;
                    case 2: invert = x % 3 == 0; break;
                    case 3: invert = (y + x) % 3 == 0; break;
                    case 4: invert = (y / 2 + x / 3) % 2 == 0; break;
                    case 5: invert = (y * x) % 2 + (y * x) % 3 == 0; break;
                    case 6: invert = ((y * x) % 2 + (y * x) % 3) % 2 == 0; break;
                    case 7: invert = ((y + x) % 2 + (y * x) % 3) % 2 == 0; break;
                }
                if (invert) {
                    modules_[(size_t)y][(size_t)x] = modules_[(size_t)y][(size_t)x] == 0 ? 1 : 0;
                }
            }
        }
    }

    int Penalty() const {
        // Rule 1: runs of >= 5 same-color modules.
        int score = 0;
        for (int y = 0; y < size_; ++y) {
            int runColor = modules_[(size_t)y][0];
            int runLen = 1;
            for (int x = 1; x < size_; ++x) {
                if (modules_[(size_t)y][(size_t)x] == runColor) {
                    ++runLen;
                } else {
                    if (runLen >= 5) score += 3 + (runLen - 5);
                    runColor = modules_[(size_t)y][(size_t)x];
                    runLen = 1;
                }
            }
            if (runLen >= 5) score += 3 + (runLen - 5);
        }
        for (int x = 0; x < size_; ++x) {
            int runColor = modules_[0][(size_t)x];
            int runLen = 1;
            for (int y = 1; y < size_; ++y) {
                if (modules_[(size_t)y][(size_t)x] == runColor) {
                    ++runLen;
                } else {
                    if (runLen >= 5) score += 3 + (runLen - 5);
                    runColor = modules_[(size_t)y][(size_t)x];
                    runLen = 1;
                }
            }
            if (runLen >= 5) score += 3 + (runLen - 5);
        }
        // Rule 2: 2x2 same-color blocks.
        for (int y = 0; y + 1 < size_; ++y) {
            for (int x = 0; x + 1 < size_; ++x) {
                int8_t c = modules_[(size_t)y][(size_t)x];
                if (c == modules_[(size_t)y][(size_t)(x + 1)] &&
                    c == modules_[(size_t)(y + 1)][(size_t)x] &&
                    c == modules_[(size_t)(y + 1)][(size_t)(x + 1)]) {
                    score += 3;
                }
            }
        }
        // Rule 3: finder-like 11-module patterns in rows/columns.
        const int8_t patA[11] = {1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0};
        const int8_t patB[11] = {0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1};
        auto matches11 = [&](int8_t c0, int8_t c1, int8_t c2, int8_t c3, int8_t c4, int8_t c5,
                             int8_t c6, int8_t c7, int8_t c8, int8_t c9, int8_t c10) {
            const int8_t seq[11] = {c0, c1, c2, c3, c4, c5, c6, c7, c8, c9, c10};
            bool a = true;
            bool b = true;
            for (int i = 0; i < 11; ++i) {
                a = a && seq[i] == patA[i];
                b = b && seq[i] == patB[i];
            }
            return a || b;
        };
        for (int y = 0; y < size_; ++y) {
            for (int x = 0; x + 11 <= size_; ++x) {
                if (matches11(modules_[(size_t)y][(size_t)x], modules_[(size_t)y][(size_t)(x + 1)],
                              modules_[(size_t)y][(size_t)(x + 2)], modules_[(size_t)y][(size_t)(x + 3)],
                              modules_[(size_t)y][(size_t)(x + 4)], modules_[(size_t)y][(size_t)(x + 5)],
                              modules_[(size_t)y][(size_t)(x + 6)], modules_[(size_t)y][(size_t)(x + 7)],
                              modules_[(size_t)y][(size_t)(x + 8)], modules_[(size_t)y][(size_t)(x + 9)],
                              modules_[(size_t)y][(size_t)(x + 10)])) {
                    score += 40;
                }
            }
        }
        for (int x = 0; x < size_; ++x) {
            for (int y = 0; y + 11 <= size_; ++y) {
                if (matches11(modules_[(size_t)y][(size_t)x], modules_[(size_t)(y + 1)][(size_t)x],
                              modules_[(size_t)(y + 2)][(size_t)x], modules_[(size_t)(y + 3)][(size_t)x],
                              modules_[(size_t)(y + 4)][(size_t)x], modules_[(size_t)(y + 5)][(size_t)x],
                              modules_[(size_t)(y + 6)][(size_t)x], modules_[(size_t)(y + 7)][(size_t)x],
                              modules_[(size_t)(y + 8)][(size_t)x], modules_[(size_t)(y + 9)][(size_t)x],
                              modules_[(size_t)(y + 10)][(size_t)x])) {
                    score += 40;
                }
            }
        }
        // Rule 4: dark-module proportion deviation from 50%.
        int dark = 0;
        for (int y = 0; y < size_; ++y) {
            for (int x = 0; x < size_; ++x) {
                if (modules_[(size_t)y][(size_t)x] == 1) ++dark;
            }
        }
        int total = size_ * size_;
        double percent = total > 0 ? (double)dark * 100.0 / (double)total : 50.0;
        double deviation = percent < 50.0 ? 50.0 - percent : percent - 50.0;
        score += (int)(deviation / 5.0) * 10;
        return score;
    }

    void PlaceData(const std::vector<bool>& bits) {
        size_t i = 0;
        for (int right = size_ - 1; right >= 1; right -= 2) {
            if (right == 6) right = 5;
            for (int vert = 0; vert < size_; ++vert) {
                for (int j = 0; j < 2; ++j) {
                    int x = right - j;
                    bool upward = ((right + 1) & 2) == 0;
                    int y = upward ? size_ - 1 - vert : vert;
                    if (!IsFunction(x, y) && i < bits.size()) {
                        SetData(x, y, bits[i++] ? 1 : 0);
                    }
                }
            }
        }
    }

    const std::vector<std::vector<int8_t>>& Modules() const { return modules_; }

private:
    void DrawFinder(int cx, int cy) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                int dist = std::max(std::abs(dx), std::abs(dy));
                SetFunction(cx + dx, cy + dy, (dist != 2 && dist != 4) ? 1 : 0);
            }
        }
    }
    void DrawAlignment(int cx, int cy) {
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                int dist = std::max(std::abs(dx), std::abs(dy));
                SetFunction(cx + dx, cy + dy, dist != 1 ? 1 : 0);
            }
        }
    }

    int size_;
    std::vector<std::vector<int8_t>> modules_;
    std::vector<std::vector<bool>> function_;
};

std::vector<uint8_t> BuildDataCodewords(const std::string& text, const VersionInfo& info) {
    BitBuffer bits;
    bits.AppendBits(0x4, 4);  // byte mode
    bits.AppendBits((uint32_t)text.size(), 8);
    for (unsigned char c : text) bits.AppendBits(c, 8);

    const int capacityBits = DataCodewords(info) * 8;
    int terminator = std::min(4, capacityBits - (int)bits.bits.size());
    if (terminator < 0) terminator = 0;
    bits.AppendBits(0, terminator);
    while (bits.bits.size() % 8 != 0) bits.bits.push_back(false);
    for (int pad = 0xEC; (int)bits.bits.size() < capacityBits; pad ^= 0xEC ^ 0x11) {
        bits.AppendBits((uint32_t)pad, 8);
    }

    std::vector<uint8_t> out;
    for (size_t i = 0; i + 8 <= bits.bits.size(); i += 8) {
        uint8_t byte = 0;
        for (int j = 0; j < 8; ++j) {
            byte = (uint8_t)((byte << 1) | (bits.bits[i + (size_t)j] ? 1 : 0));
        }
        out.push_back(byte);
    }
    return out;
}

std::vector<bool> BuildFinalBits(const std::string& text, const VersionInfo& info) {
    std::vector<uint8_t> data = BuildDataCodewords(text, info);
    const int blockDataSize = (int)data.size() / info.numBlocks;
    std::vector<std::vector<uint8_t>> dataBlocks;
    std::vector<std::vector<uint8_t>> eccBlocks;
    const std::vector<uint8_t> divisor = RsDivisor(info.ecPerBlock);
    for (int b = 0; b < info.numBlocks; ++b) {
        std::vector<uint8_t> block(data.begin() + b * blockDataSize,
                                   data.begin() + (b + 1) * blockDataSize);
        dataBlocks.push_back(block);
        eccBlocks.push_back(RsRemainder(block, divisor));
    }
    std::vector<uint8_t> combined;
    for (int i = 0; i < blockDataSize; ++i) {
        for (int b = 0; b < info.numBlocks; ++b) combined.push_back(dataBlocks[(size_t)b][(size_t)i]);
    }
    for (int i = 0; i < info.ecPerBlock; ++i) {
        for (int b = 0; b < info.numBlocks; ++b) combined.push_back(eccBlocks[(size_t)b][(size_t)i]);
    }
    std::vector<bool> bits;
    for (uint8_t byte : combined) {
        for (int i = 7; i >= 0; --i) bits.push_back(((byte >> i) & 1) != 0);
    }
    for (int i = 0; i < info.remainderBits; ++i) bits.push_back(false);
    return bits;
}

}  // namespace

bool EncodeQr(const std::string& text, QrCode* out) {
    if (!out) return false;
    for (int v = 1; v <= 6; ++v) {
        const VersionInfo& info = kVersions[v - 1];
        int neededBits = 4 + 8 + (int)text.size() * 8;
        if (neededBits > DataCodewords(info) * 8) continue;

        const int size = 4 * v + 17;
        Matrix base(size);
        base.DrawFunctionPatterns(info);
        std::vector<bool> dataBits = BuildFinalBits(text, info);
        base.PlaceData(dataBits);

        bool haveBest = false;
        int bestPenalty = 0;
        Matrix best = base;
        for (int mask = 0; mask < 8; ++mask) {
            Matrix candidate = base;
            candidate.ApplyMask(mask);
            candidate.DrawFormatBits(mask);
            if (!haveBest || candidate.Penalty() < bestPenalty) {
                bestPenalty = candidate.Penalty();
                best = candidate;
                haveBest = true;
            }
        }

        out->version = v;
        out->size = size;
        out->modules.assign((size_t)size, std::vector<bool>((size_t)size, false));
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                out->modules[(size_t)y][(size_t)x] = best.Get(x, y) == 1;
            }
        }
        return true;
    }
    return false;
}

}  // namespace litch::platform
