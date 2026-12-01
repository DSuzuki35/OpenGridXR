#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <windows.h>

namespace og {
struct WheelUltraLinkEncoder {
    std::uint32_t enabled{}, mode{}, count{};
    std::array<std::array<char,65>,8> names{};
    std::array<char,33> value{};
};
struct WheelUltraLinkFrame {
    std::uint64_t sampledTick{};
    std::array<WheelUltraLinkEncoder,3> encoders{};
};
inline bool wheel_ultralink_text(const std::string& hex,std::string& result,size_t capacity) {
    if(hex.size()%2 || hex.size()>capacity*2 || hex.find_first_not_of("0123456789abcdef")!=hex.npos)return false;
    auto nibble=[](char c){return c<='9'?c-'0':c-'a'+10;};
    result.clear();
    for(size_t i=0;i<hex.size();i+=2) {
        const auto c=static_cast<unsigned char>(16*nibble(hex[i])+nibble(hex[i+1]));
        if(c<32 || c==127)return false;
        result.push_back(char(c));
    }
    if(result.empty())return true;
    wchar_t text[64]{};
    const auto count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,result.data(),int(result.size()),text,64);
    if(!count)return false;
    for(int i=0;i<count;i++)if(text[i]>=0x80 && text[i]<=0x9f)return false;
    return true;
}
inline bool wheel_ultralink_fresh(const WheelUltraLinkFrame& frame,std::uint64_t now) {
    return frame.sampledTick && now>=frame.sampledTick && now-frame.sampledTick<=1500;
}
}
