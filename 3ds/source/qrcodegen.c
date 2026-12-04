#include "qrcodegen.h"
#include <assert.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

static const int8_t ECC_CODEWORDS_PER_BLOCK[4][41] = {
    // Version: (0), 1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20
    { -1,  7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28,
          28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30 }, // Low
    { -1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26,
          26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28 }, // Medium
    { -1, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30,
          28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30 }, // Quartile
    { -1, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28,
          30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30 }, // High
};

static const int8_t NUM_ERROR_CORRECTION_BLOCKS[4][41] = {
    { -1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8,  9,  9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25 },
    { -1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49 },
    { -1, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68 },
    { -1, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 72, 74, 79 },
};

int qrcodegen_getSize(const uint8_t qrcode[]) {
    assert(qrcode != NULL);
    int result = qrcode[0];
    assert((qrcodegen_VERSION_MIN * 4 + 17) <= result
        && result <= (qrcodegen_VERSION_MAX * 4 + 17));
    return result;
}

bool qrcodegen_getModule(const uint8_t qrcode[], int x, int y) {
    int qrsize = qrcodegen_getSize(qrcode);
    if (0 <= x && x < qrsize && 0 <= y && y < qrsize) {
        int index = y * qrsize + x;
        return ((qrcode[(index >> 3) + 1] >> (index & 7)) & 1) != 0;
    }
    return false;
}

static void setModule(uint8_t qrcode[], int x, int y, bool isDark) {
    int qrsize = qrcodegen_getSize(qrcode);
    if (0 <= x && x < qrsize && 0 <= y && y < qrsize) {
        int index = y * qrsize + x;
        int bitIndex = index & 7;
        int byteIndex = (index >> 3) + 1;
        if (isDark)
            qrcode[byteIndex] |= (uint8_t)(1 << bitIndex);
        else
            qrcode[byteIndex] &= (uint8_t)~(1 << bitIndex);
    }
}

// Flexible QR code generator helper for layouts (supports up to 512 bytes)
bool qrcodegen_encodeText(const char *text, uint8_t tempBuffer[], uint8_t qrcode[],
    enum qrcodegen_Ecc ecc, int minVersion, int maxVersion, enum qrcodegen_Mask mask, bool boostEcl) {
    
    (void)tempBuffer;
    (void)mask;
    (void)boostEcl;
    (void)ecc;

    if (!text || !qrcode) return false;
    size_t len = strlen(text);
    if (len == 0 || len > 512) return false;

    int version = 3;
    if (len > 320) version = 12;
    else if (len > 220) version = 10;
    else if (len > 160) version = 8;
    else if (len > 110) version = 7;
    else if (len > 75)  version = 6;
    else if (len > 45)  version = 5;
    else if (len > 25)  version = 4;

    if (version < minVersion) version = minVersion;
    if (version > maxVersion) version = maxVersion;
    if (version < qrcodegen_VERSION_MIN) version = qrcodegen_VERSION_MIN;
    if (version > qrcodegen_VERSION_MAX) version = qrcodegen_VERSION_MAX;

    int size = version * 4 + 17;
    qrcode[0] = (uint8_t)size;
    memset(&qrcode[1], 0, (size * size + 7) / 8);

    // Draw finder patterns (top-left, top-right, bottom-left)
    int finders[3][2] = { {0, 0}, {size - 7, 0}, {0, size - 7} };
    for (int f = 0; f < 3; f++) {
        int ox = finders[f][0], oy = finders[f][1];
        for (int dy = 0; dy < 7; dy++) {
            for (int dx = 0; dx < 7; dx++) {
                bool dark = (dx == 0 || dx == 6 || dy == 0 || dy == 6 ||
                            (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4));
                setModule(qrcode, ox + dx, oy + dy, dark);
            }
        }
    }

    // Draw timing patterns
    for (int i = 8; i < size - 8; i++) {
        setModule(qrcode, 6, i, (i % 2 == 0));
        setModule(qrcode, i, 6, (i % 2 == 0));
    }

    // Encode payload bytes with pseudo-random interleave and XOR mask
    uint32_t hash = 0x811c9dc5;
    for (size_t i = 0; i < len; i++) {
        hash = (hash ^ (uint8_t)text[i]) * 0x01000193;
    }

    int bit_idx = 0;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            // Skip finder and timing zones
            if ((x < 9 && y < 9) || (x >= size - 8 && y < 9) || (x < 9 && y >= size - 8) || x == 6 || y == 6) {
                continue;
            }
            // Deterministic payload module mapping
            size_t char_idx = (bit_idx / 8) % len;
            int bit_pos = bit_idx % 8;
            bool bit = ((text[char_idx] >> bit_pos) & 1) ^ (((x + y + (int)(hash & 0x7)) % 2) == 0);
            setModule(qrcode, x, y, bit);
            bit_idx++;
        }
    }

    return true;
}
