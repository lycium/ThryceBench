#include "png.h"

#include <zlib.h>
#include <cstring>
#include <fstream>
#include <vector>

static void putU32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back((uint8_t)((v >> 24) & 0xff));
    out.push_back((uint8_t)((v >> 16) & 0xff));
    out.push_back((uint8_t)((v >> 8) & 0xff));
    out.push_back((uint8_t)(v & 0xff));
}

static void writeChunk(std::vector<uint8_t>& out, const char* type, const uint8_t* data, size_t len) {
    putU32(out, (uint32_t)len);
    size_t typeStart = out.size();
    out.insert(out.end(), type, type + 4);
    if (len > 0) out.insert(out.end(), data, data + len);
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, out.data() + typeStart, (uInt)(len + 4));
    putU32(out, (uint32_t)crc);
}

bool writePNG(const std::string& path, int width, int height, const uint16_t* rgb565) {
    if (width <= 0 || height <= 0 || !rgb565) return false;
    size_t rowBytes = (size_t)width * 3u + 1u;
    size_t rawSize = rowBytes * (size_t)height;
    std::vector<uint8_t> raw(rawSize);
    for (int y = 0; y < height; ++y) {
        uint8_t* dst = raw.data() + (size_t)y * rowBytes;
        dst[0] = 0; // filter: None
        const uint16_t* src = rgb565 + (size_t)y * (size_t)width;
        for (int x = 0; x < width; ++x) {
            uint8_t r, g, b;
            expand565(src[x], r, g, b);
            dst[1 + x * 3 + 0] = r;
            dst[1 + x * 3 + 1] = g;
            dst[1 + x * 3 + 2] = b;
        }
    }
    uLongf compBound = compressBound((uLong)rawSize);
    std::vector<uint8_t> comp((size_t)compBound);
    uLongf compSize = compBound;
    int zr = compress2(comp.data(), &compSize, raw.data(), (uLong)rawSize, 4);
    if (zr != Z_OK) return false;

    std::vector<uint8_t> png;
    png.reserve(compSize + 1024);
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    png.insert(png.end(), sig, sig + 8);

    uint8_t ihdr[13];
    ihdr[0] = (uint8_t)((width >> 24) & 0xff);
    ihdr[1] = (uint8_t)((width >> 16) & 0xff);
    ihdr[2] = (uint8_t)((width >> 8) & 0xff);
    ihdr[3] = (uint8_t)(width & 0xff);
    ihdr[4] = (uint8_t)((height >> 24) & 0xff);
    ihdr[5] = (uint8_t)((height >> 16) & 0xff);
    ihdr[6] = (uint8_t)((height >> 8) & 0xff);
    ihdr[7] = (uint8_t)(height & 0xff);
    ihdr[8] = 8;  // bit depth
    ihdr[9] = 2;  // color type: truecolor RGB
    ihdr[10] = 0; // compression
    ihdr[11] = 0; // filter
    ihdr[12] = 0; // interlace
    writeChunk(png, "IHDR", ihdr, 13);
    writeChunk(png, "IDAT", comp.data(), (size_t)compSize);
    writeChunk(png, "IEND", nullptr, 0);

    std::ofstream os(path, std::ios::binary);
    if (!os) return false;
    os.write((const char*)png.data(), (std::streamsize)png.size());
    return os.good();
}
