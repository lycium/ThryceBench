#include "png.hpp"

#include <zlib.h>

#include <cstdio>
#include <vector>

namespace thryce {

namespace {

void putBE32(uint8_t* dst, uint32_t v) {
    dst[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    dst[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[3] = static_cast<uint8_t>(v & 0xFFu);
}

bool writeChunk(FILE* fp, const char type[4], const uint8_t* data, uint32_t len) {
    uint8_t hdr[8];
    putBE32(hdr, len);
    hdr[4] = static_cast<uint8_t>(type[0]);
    hdr[5] = static_cast<uint8_t>(type[1]);
    hdr[6] = static_cast<uint8_t>(type[2]);
    hdr[7] = static_cast<uint8_t>(type[3]);
    if (std::fwrite(hdr, 1, 8, fp) != 8) return false;
    if (len > 0 && std::fwrite(data, 1, len, fp) != len) return false;

    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, hdr + 4, 4);
    if (len > 0) crc = crc32(crc, data, len);
    uint8_t tail[4];
    putBE32(tail, static_cast<uint32_t>(crc));
    return std::fwrite(tail, 1, 4, fp) == 4;
}

} // namespace

bool writePngRGB(const std::string& path, int width, int height, const uint8_t* rgb, int zlibLevel) {
    if (width <= 0 || height <= 0 || !rgb) return false;
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;

    static const uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (std::fwrite(kSig, 1, 8, fp) != 8) {
        std::fclose(fp);
        return false;
    }

    uint8_t ihdr[13];
    putBE32(ihdr + 0, static_cast<uint32_t>(width));
    putBE32(ihdr + 4, static_cast<uint32_t>(height));
    ihdr[8] = 8;  // bit depth
    ihdr[9] = 2;  // truecolor RGB
    ihdr[10] = 0; // deflate
    ihdr[11] = 0; // adaptive filter
    ihdr[12] = 0; // non-interlaced
    if (!writeChunk(fp, "IHDR", ihdr, 13)) {
        std::fclose(fp);
        return false;
    }

    // Build filtered scanlines using fast Sub filter (great compression on RGB565 dithered gradients)
    const size_t rowBytes = static_cast<size_t>(width) * 3;
    const size_t rawSize = static_cast<size_t>(height) * (rowBytes + 1);
    std::vector<uint8_t> raw(rawSize);
    for (int y = 0; y < height; ++y) {
        const uint8_t* src = rgb + static_cast<size_t>(y) * rowBytes;
        uint8_t* dst = raw.data() + static_cast<size_t>(y) * (rowBytes + 1);
        dst[0] = 1; // Sub filter
        dst[1] = src[0];
        dst[2] = src[1];
        dst[3] = src[2];
        for (size_t i = 3; i < rowBytes; ++i) {
            dst[1 + i] = static_cast<uint8_t>(src[i] - src[i - 3]);
        }
    }

    uLongf compBound = compressBound(static_cast<uLong>(rawSize));
    std::vector<uint8_t> comp(compBound);
    int zrc = compress2(comp.data(), &compBound, raw.data(), static_cast<uLong>(rawSize), zlibLevel);
    if (zrc != Z_OK || !writeChunk(fp, "IDAT", comp.data(), static_cast<uint32_t>(compBound))) {
        std::fclose(fp);
        return false;
    }

    bool ok = writeChunk(fp, "IEND", nullptr, 0);
    std::fclose(fp);
    return ok;
}

} // namespace thryce
