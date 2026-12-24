// RGB565 -> PNG, deflated in parallel strips that concatenate into one zlib stream.
#pragma once
#include <zlib.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

inline void expand565(uint16_t p, uint8_t* o) {
  const unsigned r = p >> 11, g = p >> 5 & 63u, b = p & 31u;
  o[0] = uint8_t(r << 3 | r >> 2); o[1] = uint8_t(g << 2 | g >> 4); o[2] = uint8_t(b << 3 | b >> 2);
}
inline bool writePng(const std::string& path, const uint16_t* px, int w, int h) {
  const int strips = std::clamp(int(std::thread::hardware_concurrency()), 1, std::max(1, h / 16));
  struct Strip { std::vector<uint8_t> z; uLong adler = 1; uLong raw = 0; };
  std::vector<Strip> out(static_cast<size_t>(strips));
  std::vector<std::thread> threads;
  for (int s = 0; s < strips; ++s) threads.emplace_back([&, s] {
    const int y0 = h * s / strips, y1 = h * (s + 1) / strips;
    std::vector<uint8_t> raw(size_t(y1 - y0) * (size_t(w) * 3 + 1));
    uint8_t* o = raw.data();
    for (int y = y0; y < y1; ++y) { *o++ = 0; for (int x = 0; x < w; ++x, o += 3) expand565(px[size_t(y) * size_t(w) + size_t(x)], o); }
    Strip& r = out[size_t(s)];
    r.raw = uLong(raw.size()); r.adler = adler32(1, raw.data(), uInt(raw.size()));
    z_stream z{};
    if (deflateInit2(&z, 4, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY) != Z_OK) return;
    r.z.resize(deflateBound(&z, uLong(raw.size())) + 64);
    z.next_in = raw.data(); z.avail_in = uInt(raw.size()); z.next_out = r.z.data(); z.avail_out = uInt(r.z.size());
    deflate(&z, s + 1 == strips ? Z_FINISH : Z_FULL_FLUSH);
    r.z.resize(z.total_out);
    deflateEnd(&z);
  });
  for (auto& t : threads) t.join();
  std::vector<uint8_t> idat{0x78, 0x9c};
  uLong adler = 1;
  for (const Strip& s : out) { idat.insert(idat.end(), s.z.begin(), s.z.end()); adler = adler32_combine(adler, s.adler, z_off_t(s.raw)); }
  auto be = [](std::vector<uint8_t>& v, uLong x) { for (int i = 24; i >= 0; i -= 8) v.push_back(uint8_t(x >> i)); };
  be(idat, adler);
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  auto chunk = [&](const char* tag, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> c;
    be(c, uLong(body.size())); c.insert(c.end(), tag, tag + 4); c.insert(c.end(), body.begin(), body.end());
    be(c, crc32(0, c.data() + 4, uInt(c.size() - 4)));
    std::fwrite(c.data(), 1, c.size(), f);
  };
  std::fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
  std::vector<uint8_t> head;
  be(head, uLong(w)); be(head, uLong(h));
  for (uint8_t b : {8, 2, 0, 0, 0}) head.push_back(b);
  chunk("IHDR", head); chunk("IDAT", idat); chunk("IEND", {});
  return std::fclose(f) == 0;
}
