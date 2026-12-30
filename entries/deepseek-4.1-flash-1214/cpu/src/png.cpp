#include "png.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <zlib.h>

namespace {

void put32(std::vector<uint8_t>& out, uint32_t v) {
  out.push_back(uint8_t(v >> 24));
  out.push_back(uint8_t(v >> 16));
  out.push_back(uint8_t(v >> 8));
  out.push_back(uint8_t(v));
}

void chunk(std::vector<uint8_t>& out, const char tag[4], const uint8_t* data, size_t len) {
  put32(out, uint32_t(len));
  size_t start = out.size();
  out.insert(out.end(), tag, tag + 4);
  if (len) out.insert(out.end(), data, data + len);
  uLong c = crc32(0L, Z_NULL, 0);
  c = crc32(c, out.data() + start, uInt(out.size() - start));
  put32(out, uint32_t(c));
}

inline int paeth(int a, int b, int c) {
  int p = a + b - c;
  int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
  if (pa <= pb && pa <= pc) return a;
  if (pb <= pc) return b;
  return c;
}

}  // namespace

bool writePng565(const std::string& path, const uint16_t* rgb565, int width, int height) {
  if (width <= 0 || height <= 0 || !rgb565) return false;
  const int bpp = 3;
  const size_t rowBytes = size_t(width) * 3;
  std::vector<uint8_t> raw;
  raw.reserve(size_t(height) * (rowBytes + 1));
  std::vector<uint8_t> rgb(rowBytes), cand(rowBytes), bestRow(rowBytes), prev(rowBytes, 0);

  for (int y = 0; y < height; ++y) {
    const uint16_t* src = rgb565 + size_t(y) * size_t(width);
    for (int x = 0; x < width; ++x) {
      uint16_t p = src[x];
      uint8_t r5 = uint8_t((p >> 11) & 31), g6 = uint8_t((p >> 5) & 63), b5 = uint8_t(p & 31);
      rgb[size_t(x) * 3 + 0] = uint8_t((r5 << 3) | (r5 >> 2));
      rgb[size_t(x) * 3 + 1] = uint8_t((g6 << 2) | (g6 >> 4));
      rgb[size_t(x) * 3 + 2] = uint8_t((b5 << 3) | (b5 >> 2));
    }
    long bestScore = -1;
    int bestFilter = 0;
    for (int f = 0; f < 5; ++f) {
      long score = 0;
      for (size_t i = 0; i < rowBytes; ++i) {
        int cur = rgb[i];
        int a = i >= size_t(bpp) ? rgb[i - bpp] : 0;
        int b = prev[i];
        int c = i >= size_t(bpp) ? prev[i - bpp] : 0;
        int val = 0;
        if (f == 0) val = cur;
        else if (f == 1) val = cur - a;
        else if (f == 2) val = cur - b;
        else if (f == 3) val = cur - ((a + b) >> 1);
        else val = cur - paeth(a, b, c);
        uint8_t bv = uint8_t(int8_t(val));
        cand[i] = bv;
        score += std::abs(int(int8_t(bv)));
      }
      if (bestScore < 0 || score < bestScore) {
        bestScore = score;
        bestFilter = f;
        bestRow = cand;
      }
    }
    raw.push_back(uint8_t(bestFilter));
    raw.insert(raw.end(), bestRow.begin(), bestRow.end());
    prev = rgb;
  }

  uLongf compBound = compressBound(uLong(raw.size()));
  std::vector<uint8_t> comp(compBound);
  if (compress2(comp.data(), &compBound, raw.data(), uLong(raw.size()), 6) != Z_OK) return false;
  comp.resize(compBound);

  std::vector<uint8_t> out;
  out.reserve(comp.size() + 128);
  static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
  out.insert(out.end(), sig, sig + 8);
  std::vector<uint8_t> ihdr;
  put32(ihdr, uint32_t(width));
  put32(ihdr, uint32_t(height));
  ihdr.push_back(8);
  ihdr.push_back(2);
  ihdr.push_back(0);
  ihdr.push_back(0);
  ihdr.push_back(0);
  chunk(out, "IHDR", ihdr.data(), ihdr.size());
  chunk(out, "IDAT", comp.data(), comp.size());
  chunk(out, "IEND", nullptr, 0);

  FILE* fp = std::fopen(path.c_str(), "wb");
  if (!fp) return false;
  bool ok = std::fwrite(out.data(), 1, out.size(), fp) == out.size();
  std::fclose(fp);
  return ok;
}
