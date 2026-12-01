#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace ovrlay {
enum class WheelAtlasKind { AlbedoAO, NormalRoughMetal, TangentRoughMetal };

struct WheelMipLevel {
    unsigned width, height;
    std::vector<std::uint8_t> pixels;
};

namespace wheel_mip_detail {
using Normal = std::array<float, 3>;

inline std::uint8_t byte(float value) {
    return static_cast<std::uint8_t>(std::clamp(value, 0.f, 255.f) + .5f);
}

inline Normal decodeNormal(unsigned r, unsigned g) {
    float x = (2.f / 255.f) * r - 1.f;
    float y = (2.f / 255.f) * g - 1.f;
    const float z = 1.f - std::abs(x) - std::abs(y);
    const float fold = std::max(-z, 0.f);
    x += x >= 0.f ? -fold : fold;
    y += y >= 0.f ? -fold : fold;
    const float inverseLength = 1.f / std::sqrt(x*x + y*y + z*z);
    return {x * inverseLength, y * inverseLength, z * inverseLength};
}

inline void encodeNormal(const Normal& sum, float weight, std::uint8_t* output) {
    const float lengthSquared = sum[0]*sum[0] + sum[1]*sum[1] + sum[2]*sum[2];
    // Opposing normals can cancel to below the angular precision of the input.
    // Use a deterministic forward normal at this singularity.
    if (lengthSquared <= .0001f * weight * weight) {
        output[0] = output[1] = 128;
        return;
    }
    // Octahedral projection uses L1 normalization. The preceding Euclidean
    // normalization of the weighted mean cancels out of this division.
    const float scale = 1.f / (std::abs(sum[0]) + std::abs(sum[1]) + std::abs(sum[2]));
    float x = sum[0] * scale, y = sum[1] * scale;
    if (sum[2] < 0.f) {
        const float oldX = x;
        x = std::copysign(1.f - std::abs(y), oldX);
        y = std::copysign(1.f - std::abs(oldX), y);
    }
    output[0] = byte((x + 1.f) * 127.5f);
    output[1] = byte((y + 1.f) * 127.5f);
}

struct ColorTables {
    std::array<float,256> linear{};
    std::array<std::uint8_t,65536> srgb{};
    ColorTables() {
        for (unsigned i=0; i<linear.size(); ++i) {
            const float v = i / 255.f;
            linear[i] = v <= .04045f ? v / 12.92f : std::pow((v + .055f)/1.055f, 2.4f);
        }
        for (unsigned i=0; i<srgb.size(); ++i) {
            const float v = i / 65535.f;
            srgb[i] = byte(255.f * (v <= .0031308f ? 12.92f*v : 1.055f*std::pow(v,1.f/2.4f)-.055f));
        }
    }
};

struct Span {
    unsigned first, count;
    std::array<float,3> weights;
};

inline std::vector<Span> spans(unsigned source, unsigned target) {
    std::vector<Span> result(target);
    for (unsigned i=0; i<target; ++i) {
        const unsigned begin=i*source, end=begin+source;
        auto& span=result[i];
        span.first=begin/target;
        span.count=(end+target-1)/target-span.first;
        for (unsigned s=0; s<span.count; ++s) {
            const unsigned start=(span.first+s)*target;
            span.weights[s]=float(std::min(end,start+target)-std::max(begin,start))/source;
        }
    }
    return result;
}
} // namespace wheel_mip_detail

// Returns levels after the caller-owned base image. D3D floors each halved
// dimension, down to 1. Fractional area weights include every source texel on
// odd sides (5 -> 2 splits the middle texel between the two output pixels).
inline std::vector<WheelMipLevel> wheelMaterialMips(const std::vector<std::uint8_t>& base,
        unsigned width, unsigned height, WheelAtlasKind kind) {
    using namespace wheel_mip_detail;
    if (!width || !height || width>4096 || height>4096 ||
            base.size()!=std::size_t(width)*height*4)
        throw std::invalid_argument("Invalid wheel atlas dimensions or payload");
    static const ColorTables colors;
    const bool material = kind!=WheelAtlasKind::AlbedoAO;
    const bool tangent = kind==WheelAtlasKind::TangentRoughMetal;
    std::vector<WheelMipLevel> levels;
    levels.reserve(12); // 4096 down to 1
    while (width>1 || height>1) {
        const auto& source = levels.empty() ? base : levels.back().pixels;
        const unsigned w=std::max(1u,width/2), h=std::max(1u,height/2);
        const auto xs=spans(width,w), ys=spans(height,h);
        WheelMipLevel next{w,h,std::vector<std::uint8_t>(std::size_t(w)*h*4)};
        for (unsigned y=0; y<h; ++y) for (unsigned x=0; x<w; ++x) {
            const auto& rows=ys[y];
            const auto& cols=xs[x];
            Normal normal{};
            std::array<float,4> channels{};
            for (unsigned dy=0; dy<rows.count; ++dy) for (unsigned dx=0; dx<cols.count; ++dx) {
                const float weight=rows.weights[dy]*cols.weights[dx];
                const auto* pixel=&source[(std::size_t(rows.first+dy)*width+cols.first+dx)*4];
                if (material) {
                    auto n=decodeNormal(pixel[0],pixel[1]);
                    if(tangent) {
                        n[0]=pixel[0]/127.5f-1;n[1]=pixel[1]/127.5f-1;
                        n[2]=std::sqrt(std::max(0.f,1-n[0]*n[0]-n[1]*n[1]));
                        const float length=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
                        for(auto& v:n)v/=std::max(length,1e-8f);
                    }
                    for (unsigned c=0; c<3; ++c) normal[c]+=weight*n[c];
                    channels[2]+=weight*pixel[2]; // glTF perceptual roughness
                } else {
                    for (unsigned c=0; c<3; ++c) channels[c]+=weight*colors.linear[pixel[c]];
                }
                channels[3]+=weight*pixel[3]; // linear AO or metalness
            }
            auto* dest=&next.pixels[(std::size_t(y)*w+x)*4];
            if (material) {
                if(tangent) {
                    const float length=std::sqrt(normal[0]*normal[0]+normal[1]*normal[1]+normal[2]*normal[2]);
                    dest[0]=byte((normal[0]/std::max(length,1e-8f)+1)*127.5f);
                    dest[1]=byte((normal[1]/std::max(length,1e-8f)+1)*127.5f);
                } else encodeNormal(normal,1.f,dest);
                dest[2]=byte(channels[2]);
            } else {
                for (unsigned c=0; c<3; ++c)
                    dest[c]=colors.srgb[static_cast<unsigned>(std::clamp(channels[c],0.f,1.f)*65535.f+.5f)];
            }
            dest[3]=byte(channels[3]);
        }
        levels.push_back(std::move(next));
        width=w; height=h;
    }
    return levels;
}
} // namespace ovrlay
