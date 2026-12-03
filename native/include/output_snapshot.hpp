#pragma once
#include "channel.hpp"
#include <d3d11.h>
#include <filesystem>
#include <string>
#include <string_view>
namespace og {
inline bool snapshotId(std::string_view id) {
    if (id.empty() || id.size() > 16 || id.front() == '0') return false;
    uint64_t value{};
    for (auto c : id) { if (c < '0' || c > '9') return false; value = value * 10 + c - '0'; }
    return value <= 9007199254740991ULL;
}
bool snapshotError(const std::filesystem::path&, const std::string& id, const std::string& error);
bool writeSnapshot(ID3D11Device*, ID3D11DeviceContext*, ID3D11Texture2D*, const SharedFrame&,
                   const std::filesystem::path&, const std::string& id, const std::string& game);
}
