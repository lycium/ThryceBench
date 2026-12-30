#include "png.h"
#include <zlib.h>
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace th {

namespace {

void be32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

struct CrcTable {
  uint32_t t[256];
  CrcTable() {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[i] = c;
    }
  }
};
void writeChunk(FILE* f, const char* type, const uint8_t* data, size_t n) {
  uint8_t len[4];
  be32(len, (uint32_t)n);
  fwrite(len, 1, 4, f);
  static const CrcTable ct;
  uint32_t c = 0xFFFFFFFFu;
  for (int i = 0; i < 4; i++) c = ct.t[(c ^ (uint8_t)type[i]) & 255] ^ (c >> 8);
  for (size_t i = 0; i < n; i++) c = ct.t[(c ^ data[i]) & 255] ^ (c >> 8);
  c ^= 0xFFFFFFFFu;
  fwrite(type, 1, 4, f);
  if (n) fwrite(data, 1, n, f);
  uint8_t crcb[4];
  be32(crcb, c);
  fwrite(crcb, 1, 4, f);
}

int paeth(int a, int b, int c) {
  int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
  return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

bool writeRGB(FILE* f, const uint8_t* rgb, int w, int h) {
  fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
  uint8_t ihdr[13];
  be32(ihdr, (uint32_t)w);
  be32(ihdr + 4, (uint32_t)h);
  ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
  writeChunk(f, "IHDR", ihdr, 13);

  const int bpp = 3, stride = w * 3;
  std::vector<uint8_t> filt((size_t)h * (stride + 1));
  std::vector<uint8_t> cand(stride);
  for (int y = 0; y < h; y++) {
    const uint8_t* row = rgb + (size_t)y * stride;
    const uint8_t* prev = y > 0 ? rgb + (size_t)(y - 1) * stride : nullptr;
    uint8_t* out = filt.data() + (size_t)y * (stride + 1);
    int bestF = 0; long bestScore = 0x7FFFFFFFFFFFFFFFL;
    for (int ft = 0; ft < 5; ft++) {
      long score = 0;
      for (int x = 0; x < stride; x++) {
        int a = x >= bpp ? row[x - bpp] : 0, b = prev ? prev[x] : 0, c = (prev && x >= bpp) ? prev[x - bpp] : 0;
        int v;
        switch (ft) {
        case 1: v = row[x] - a; break;
        case 2: v = row[x] - b; break;
        case 3: v = row[x] - (a + b) / 2; break;
        case 4: v = row[x] - paeth(a, b, c); break;
        default: v = row[x]; break;
        }
        int sv = v > 127 ? v - 256 : v;
        score += std::abs(sv);
        cand[x] = (uint8_t)v;
      }
      if (score < bestScore) { bestScore = score; bestF = ft; std::memcpy(out + 1, cand.data(), stride); }
    }
    out[0] = (uint8_t)bestF;
  }
  uLongf clen = compressBound((uLong)filt.size());
  std::vector<uint8_t> comp(clen);
  if (compress2(comp.data(), &clen, filt.data(), (uLong)filt.size(), 6) != Z_OK) return false;
  writeChunk(f, "IDAT", comp.data(), clen);
  writeChunk(f, "IEND", nullptr, 0);
  return true;
}

} // namespace

bool writePngRGBA8(const uint8_t* rgba, int w, int h, const std::string& path) {
  std::vector<uint8_t> rgb((size_t)w * h * 3);
  for (size_t i = 0; i < (size_t)w * h; i++) {
    rgb[i * 3] = rgba[i * 4];
    rgb[i * 3 + 1] = rgba[i * 4 + 1];
    rgb[i * 3 + 2] = rgba[i * 4 + 2];
  }
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return false;
  bool ok = writeRGB(f, rgb.data(), w, h);
  fclose(f);
  return ok;
}

bool writePng565(const uint16_t* rgb565, int w, int h, const std::string& path) {
  std::vector<uint8_t> rgb((size_t)w * h * 3);
  for (size_t i = 0; i < (size_t)w * h; i++) {
    uint16_t v = rgb565[i];
    uint32_t r5 = (v >> 11) & 31, g6 = (v >> 5) & 63, b5 = v & 31;
    rgb[i * 3] = (uint8_t)((r5 << 3) | (r5 >> 2));      // exact 565->8888 replication
    rgb[i * 3 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
    rgb[i * 3 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
  }
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return false;
  bool ok = writeRGB(f, rgb.data(), w, h);
  fclose(f);
  return ok;
}

bool writePngFloat(const float* rgb, int w, int h, const std::string& path) {
  std::vector<uint16_t> v((size_t)w * h);
  for (size_t i = 0; i < (size_t)w * h; i++) {
    auto q5 = [](float c) { int x = (int)(c * 31.f + 0.5f); return (uint16_t)(x < 0 ? 0 : (x > 31 ? 31 : x)); };
    auto q6 = [](float c) { int x = (int)(c * 63.f + 0.5f); return (uint16_t)(x < 0 ? 0 : (x > 63 ? 63 : x)); };
    v[i] = (uint16_t)((q5(rgb[i * 3]) << 11) | (q6(rgb[i * 3 + 1]) << 5) | q5(rgb[i * 3 + 2]));
  }
  return writePng565(v.data(), w, h, path);
}

} // namespace th
