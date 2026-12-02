#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ovrlay {
// AGMESH1 version 8 stores both atlases block-compressed with their complete
// mip chains, filtered offline. These are the DXGI_FORMAT values it may name.
constexpr std::uint32_t kWheelBc7=98, kWheelBc7Srgb=99;

struct WheelAtlasExtension {
    std::uint32_t mipLevels, albedoFormat, materialFormat, albedoBytes, materialBytes, reserved[3];
};
static_assert(sizeof(WheelAtlasExtension)==32);

struct WheelCompressedLevel {
    unsigned width, height, pitch;
    std::size_t offset, bytes;
};

// Lays out a tightly packed BC7 mip chain. Direct3D requires block-aligned top
// level dimensions; each smaller level still occupies whole 4x4 blocks.
// Returns false unless the chain has exactly `chainBytes` bytes.
inline bool wheelCompressedLevels(unsigned width, unsigned height, unsigned mipLevels, std::size_t chainBytes,
                                  std::vector<WheelCompressedLevel>& levels) {
    levels.clear();
    if (!width || !height || width > 8192 || height > 8192 || width % 4 || height % 4 || !mipLevels || mipLevels > 14)
        return false;
    std::size_t offset = 0;
    for (unsigned level = 0; level < mipLevels; ++level) {
        const unsigned w = width >> level, h = height >> level;
        if (!w || !h) return false; // no levels beyond the 1-texel end of either axis
        const unsigned pitch = ((w + 3) / 4) * 16;
        const std::size_t bytes = std::size_t(pitch) * ((h + 3) / 4);
        levels.push_back({w, h, pitch, offset, bytes});
        offset += bytes;
    }
    return offset == chainBytes;
}
} // namespace ovrlay
