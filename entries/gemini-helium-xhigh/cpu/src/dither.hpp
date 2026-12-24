#pragma once

#include <cstdint>
#include <vector>

namespace thryce {

class ThreadPool;

class BlueNoiseDither {
public:
    static constexpr int kTileSize = 64;

    BlueNoiseDither();

    // Converts float RGB [0..1] (width*height*3) into packed RGB565 and expanded 8-bit RGB.
    // mode: 0 = RGB565 Blue-Noise Error Diffusion, 1 = RGB565 Ordered Blue-Noise,
    //       2 = RGB565 Pure Floyd-Steinberg, 3 = 24-bit (no dithering)
    void process(const float* srcRgb, int width, int height,
                 uint16_t* dst565, uint8_t* dstRgb8,
                 int mode, float bnStrength, float errorDamping,
                 ThreadPool* pool) const;

private:
    void generateVoidAndCluster();

    std::vector<float> tile_; // kTileSize * kTileSize values in [0, 1)
};

} // namespace thryce
