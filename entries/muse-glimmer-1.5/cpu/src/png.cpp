#include "png.h"
#include <zlib.h>
#include <fstream>
#include <vector>
#include <cstring>

namespace {
uint32_t crc32_png(const uint8_t* data, size_t len){
    uLong c = crc32(0L, Z_NULL, 0);
    c = crc32(c, data, (uInt)len);
    return (uint32_t)c;
}
void putBE32(std::vector<uint8_t>& v, uint32_t x){
    v.push_back((uint8_t)(x>>24)); v.push_back((uint8_t)(x>>16));
    v.push_back((uint8_t)(x>>8));  v.push_back((uint8_t)x);
}
void writeChunk(std::ofstream& f, const char* type, const uint8_t* data, size_t len){
    std::vector<uint8_t> hdr; putBE32(hdr,(uint32_t)len);
    f.write((const char*)hdr.data(),4);
    std::vector<uint8_t> td; td.insert(td.end(), type, type+4);
    if(len) td.insert(td.end(), data, data+len);
    f.write((const char*)td.data(), (std::streamsize)td.size());
    uint32_t crc = crc32_png(td.data(), td.size());
    std::vector<uint8_t> cb; putBE32(cb,crc);
    f.write((const char*)cb.data(),4);
}
} // namespace

bool writePNG(const std::string& path, const uint8_t* rgb, int w, int h){
    if(w<=0||h<=0) return false;
    std::vector<uint8_t> raw; raw.reserve((size_t)h*(1+w*3));
    for(int y=0;y<h;y++){
        raw.push_back(0); // filter none
        raw.insert(raw.end(), rgb+(size_t)y*w*3, rgb+(size_t)(y+1)*w*3);
    }
    uLong bound = compressBound((uLong)raw.size());
    std::vector<uint8_t> comp(bound);
    if(compress2(comp.data(), &bound, raw.data(), (uLong)raw.size(), 9)!=Z_OK) return false;
    comp.resize((size_t)bound);
    std::ofstream f(path, std::ios::binary);
    if(!f) return false;
    static const uint8_t sig[8]={137,80,78,71,13,10,26,10};
    f.write((const char*)sig,8);
    std::vector<uint8_t> ihdr; putBE32(ihdr,(uint32_t)w); putBE32(ihdr,(uint32_t)h);
    ihdr.push_back(8); ihdr.push_back(2); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    writeChunk(f,"IHDR",ihdr.data(),ihdr.size());
    writeChunk(f,"IDAT",comp.data(),comp.size());
    writeChunk(f,"IEND",nullptr,0);
    return (bool)f;
}
