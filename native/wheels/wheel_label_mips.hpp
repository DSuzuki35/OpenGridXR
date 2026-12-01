#pragma once
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace ovrlay {
struct WheelLabelMip { unsigned width{},height{};std::vector<std::uint8_t> pixels; };

// Text stores linear ink coverage, not sRGB colour. Tile boundaries must stay
// aligned at every level so unrelated encoder names cannot bleed together.
inline std::vector<WheelLabelMip> wheelLabelMips(const std::vector<std::uint8_t>& base,
        unsigned width,unsigned height,unsigned columns,unsigned rows) {
    if(!columns || !rows || !width || !height || width%columns || height%rows ||
        base.size()!=size_t(width)*height)throw std::invalid_argument("Invalid label atlas");
    std::vector<WheelLabelMip> levels;
    while(width%(2*columns)==0 && height%(2*rows)==0) {
        const auto& input=levels.empty()?base:levels.back().pixels;
        WheelLabelMip next{width/2,height/2,std::vector<std::uint8_t>(size_t(width/2)*(height/2))};
        for(unsigned y=0;y<next.height;y++)for(unsigned x=0;x<next.width;x++) {
            const size_t i=size_t(2*y)*width+2*x;
            next.pixels[size_t(y)*next.width+x]=std::uint8_t((unsigned(input[i])+input[i+1]+input[i+width]+input[i+width+1]+2)/4);
        }
        width=next.width;height=next.height;levels.push_back(std::move(next));
    }
    return levels;
}
}
