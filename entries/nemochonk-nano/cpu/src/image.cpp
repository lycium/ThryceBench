#include "image.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <thread>

namespace thryce {
namespace {

unsigned workerCount(int width, int height, unsigned requested) {
    if (requested == 0u) {
        requested = std::thread::hardware_concurrency();
    }
    if (requested == 0u) {
        requested = 1u;
    }
    const size_t pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
    const unsigned useful = static_cast<unsigned>(std::max<size_t>(1, pixels / 4096));
    return std::max(1u, std::min(requested, std::min(useful, static_cast<unsigned>(std::max(1, height)))));
}

uint16_t pack565(float r, float g, float b) {
    const int red = static_cast<int>(clamp01(r) * 31.0f + 0.5f);
    const int green = static_cast<int>(clamp01(g) * 63.0f + 0.5f);
    const int blue = static_cast<int>(clamp01(b) * 31.0f + 0.5f);
    return static_cast<uint16_t>((red << 11) | (green << 5) | blue);
}

void append32(std::vector<uint8_t>& bytes, uint32_t value) {
    bytes.push_back(static_cast<uint8_t>((value >> 24) & 0xffu));
    bytes.push_back(static_cast<uint8_t>((value >> 16) & 0xffu));
    bytes.push_back(static_cast<uint8_t>((value >> 8) & 0xffu));
    bytes.push_back(static_cast<uint8_t>(value & 0xffu));
}

void writeChunk(std::ofstream& out, const char type[4], const std::vector<uint8_t>& data) {
    std::array<uint8_t, 4> length{};
    const uint32_t size = static_cast<uint32_t>(data.size());
    length[0] = static_cast<uint8_t>((size >> 24) & 0xffu);
    length[1] = static_cast<uint8_t>((size >> 16) & 0xffu);
    length[2] = static_cast<uint8_t>((size >> 8) & 0xffu);
    length[3] = static_cast<uint8_t>(size & 0xffu);
    out.write(reinterpret_cast<const char*>(length.data()), 4);
    out.write(type, 4);
    if (!data.empty()) {
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, reinterpret_cast<const Bytef*>(type), 4);
    if (!data.empty()) {
        crc = crc32(crc, data.data(), static_cast<uInt>(data.size()));
    }
    std::array<uint8_t, 4> checksum{};
    checksum[0] = static_cast<uint8_t>((crc >> 24) & 0xffu);
    checksum[1] = static_cast<uint8_t>((crc >> 16) & 0xffu);
    checksum[2] = static_cast<uint8_t>((crc >> 8) & 0xffu);
    checksum[3] = static_cast<uint8_t>(crc & 0xffu);
    out.write(reinterpret_cast<const char*>(checksum.data()), 4);
}

} // namespace

std::vector<uint16_t> ditherRGB565(const std::vector<Vec3>& image, int width, int height,
                                   unsigned threadCount) {
    if (width <= 0 || height <= 0 || image.size() != static_cast<size_t>(width) * static_cast<size_t>(height)) {
        return {};
    }
    std::vector<uint16_t> result(image.size());
    const unsigned workers = workerCount(width, height, threadCount);
    auto processBand = [&](unsigned band) {
        const int begin = static_cast<int>((static_cast<uint64_t>(height) * band) / workers);
        const int end = static_cast<int>((static_cast<uint64_t>(height) * (band + 1u)) / workers);
        std::vector<Vec3> current(static_cast<size_t>(width));
        std::vector<Vec3> next(static_cast<size_t>(width));
        for (int y = begin; y < end; ++y) {
            std::fill(next.begin(), next.end(), Vec3{});
            const bool reverse = (y & 1) != 0;
            const int step = reverse ? -1 : 1;
            const int start = reverse ? width - 1 : 0;
            const int finish = reverse ? -1 : width;
            for (int x = start; x != finish; x += step) {
                const size_t index = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
                const Vec3 value = clamp01(image[index] + current[static_cast<size_t>(x)]);
                const int red = static_cast<int>(value.x * 31.0f + 0.5f);
                const int green = static_cast<int>(value.y * 63.0f + 0.5f);
                const int blue = static_cast<int>(value.z * 31.0f + 0.5f);
                result[index] = pack565(value.x, value.y, value.z);
                const Vec3 error = value - Vec3{static_cast<float>(red) / 31.0f,
                                                static_cast<float>(green) / 63.0f,
                                                static_cast<float>(blue) / 31.0f};
                const int horizontal = x + step;
                if (horizontal >= 0 && horizontal < width) {
                    current[static_cast<size_t>(horizontal)] += error * (7.0f / 16.0f);
                }
                const int left = x - 1;
                const int right = x + 1;
                if (left >= 0 && left < width) {
                    next[static_cast<size_t>(left)] += error * (reverse ? 1.0f / 16.0f : 3.0f / 16.0f);
                }
                next[static_cast<size_t>(x)] += error * (5.0f / 16.0f);
                if (right >= 0 && right < width) {
                    next[static_cast<size_t>(right)] += error * (reverse ? 3.0f / 16.0f : 1.0f / 16.0f);
                }
            }
            current.swap(next);
        }
    };

    if (workers == 1u) {
        processBand(0);
    } else {
        std::vector<std::thread> threads;
        threads.reserve(workers);
        for (unsigned band = 0; band < workers; ++band) {
            threads.emplace_back(processBand, band);
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
    }
    return result;
}

bool writePNG(const std::string& path, int width, int height, const std::vector<uint16_t>& pixels) {
    if (width <= 0 || height <= 0 || pixels.size() != static_cast<size_t>(width) * static_cast<size_t>(height)) {
        return false;
    }
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(height) * (1u + static_cast<size_t>(width) * 3u));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0); // PNG filter: None
        for (int x = 0; x < width; ++x) {
            const uint16_t pixel = pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
            const int red = (pixel >> 11) & 31;
            const int green = (pixel >> 5) & 63;
            const int blue = pixel & 31;
            raw.push_back(static_cast<uint8_t>((red << 3) | (red >> 2)));
            raw.push_back(static_cast<uint8_t>((green << 2) | (green >> 4)));
            raw.push_back(static_cast<uint8_t>((blue << 3) | (blue >> 2)));
        }
    }

    uLongf compressedSize = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> compressed(compressedSize);
    const int compression = compress2(compressed.data(), &compressedSize, raw.data(),
                                      static_cast<uLong>(raw.size()), Z_BEST_SPEED);
    if (compression != Z_OK) {
        return false;
    }
    compressed.resize(compressedSize);

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    static constexpr std::array<uint8_t, 8> signature{137, 80, 78, 71, 13, 10, 26, 10};
    out.write(reinterpret_cast<const char*>(signature.data()), 8);
    std::vector<uint8_t> ihdr;
    append32(ihdr, static_cast<uint32_t>(width));
    append32(ihdr, static_cast<uint32_t>(height));
    ihdr.push_back(8); // bit depth
    ihdr.push_back(2); // truecolor RGB
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    writeChunk(out, "IHDR", ihdr);
    writeChunk(out, "IDAT", compressed);
    writeChunk(out, "IEND", {});
    out.flush();
    return static_cast<bool>(out);
}

} // namespace thryce
