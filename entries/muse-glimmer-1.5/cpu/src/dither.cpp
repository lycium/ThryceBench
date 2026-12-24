#include "dither.h"
#include "vec.h"
#include <thread>
#include <algorithm>

namespace {
inline uint16_t quantize565(float r, float g, float b){
    int ri = (int)std::floor(clampf(r,0.0f,1.0f)*31.0f+0.5f);
    int gi = (int)std::floor(clampf(g,0.0f,1.0f)*63.0f+0.5f);
    int bi = (int)std::floor(clampf(b,0.0f,1.0f)*31.0f+0.5f);
    return (uint16_t)((ri<<11)|(gi<<5)|bi);
}
void ditherBand(const float* rgb, int w, int y0, int y1, uint16_t* out){
    std::vector<float> err((size_t)w*3, 0.0f); // error for current row only (next row handled via carry buffer)
    std::vector<float> next((size_t)w*3, 0.0f);
    for(int y=y0;y<y1;y++){
        for(int x=0;x<w;x++){
            size_t idx=((size_t)y*w+x)*3;
            float r = clampf(rgb[idx]*255.0f + err[(size_t)x*3+0], 0.0f, 255.0f);
            float g = clampf(rgb[idx+1]*255.0f + err[(size_t)x*3+1], 0.0f, 255.0f);
            float b = clampf(rgb[idx+2]*255.0f + err[(size_t)x*3+2], 0.0f, 255.0f);
            int ri=(int)std::floor(r/255.0f*31.0f+0.5f);
            int gi=(int)std::floor(g/255.0f*63.0f+0.5f);
            int bi=(int)std::floor(b/255.0f*31.0f+0.5f);
            out[(size_t)y*w+x]=(uint16_t)((ri<<11)|(gi<<5)|bi);
            float qr=ri*255.0f/31.0f, qg=gi*255.0f/63.0f, qb=bi*255.0f/31.0f;
            float er=r-qr, eg=g-qg, eb=b-qb;
            if(x+1<w){
                err[(size_t)(x+1)*3+0]+=er*7.0f/16.0f;
                err[(size_t)(x+1)*3+1]+=eg*7.0f/16.0f;
                err[(size_t)(x+1)*3+2]+=eb*7.0f/16.0f;
            }
            if(y+1<y1){
                next[(size_t)x*3+0]+=er*5.0f/16.0f;
                next[(size_t)x*3+1]+=eg*5.0f/16.0f;
                next[(size_t)x*3+2]+=eb*5.0f/16.0f;
                if(x>0){
                    next[(size_t)(x-1)*3+0]+=er*3.0f/16.0f;
                    next[(size_t)(x-1)*3+1]+=eg*3.0f/16.0f;
                    next[(size_t)(x-1)*3+2]+=eb*3.0f/16.0f;
                }
                if(x+1<w){
                    next[(size_t)(x+1)*3+0]+=er*1.0f/16.0f;
                    next[(size_t)(x+1)*3+1]+=eg*1.0f/16.0f;
                    next[(size_t)(x+1)*3+2]+=eb*1.0f/16.0f;
                }
            }
        }
        err.swap(next);
        std::fill(next.begin(), next.end(), 0.0f);
    }
}
} // namespace

void ditherRGB565(const float* rgb, int w, int h, uint16_t* out){
    if(w<=0||h<=0) return;
    unsigned nthreads = std::thread::hardware_concurrency();
    if(nthreads==0) nthreads=1;
    if(nthreads>8) nthreads=8;
    if((int)nthreads>h) nthreads=(unsigned)h;
    if(nthreads<=1){ ditherBand(rgb,w,0,h,out); return; }
    std::vector<std::thread> pool;
    int bandH = (h + (int)nthreads - 1) / (int)nthreads;
    for(unsigned t=0;t<nthreads;t++){
        int y0=(int)t*bandH, y1=std::min(h, y0+bandH);
        if(y0>=y1) break;
        pool.emplace_back([&,y0,y1](){ ditherBand(rgb,w,y0,y1,out); });
    }
    for(auto& th: pool) th.join();
}

void expandRGB565(const uint16_t* in, int w, int h, uint8_t* out){
    for(int i=0;i<w*h;i++){
        uint16_t v=in[i];
        int r=(v>>11)&31, g=(v>>5)&63, b=v&31;
        out[i*3+0]=(uint8_t)((r<<3)|(r>>2));
        out[i*3+1]=(uint8_t)((g<<2)|(g>>4));
        out[i*3+2]=(uint8_t)((b<<3)|(b>>2));
    }
}
