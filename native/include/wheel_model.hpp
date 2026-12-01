#pragma once
#include <algorithm>
#include <array>
#include <string_view>
namespace og {
inline constexpr std::array<std::string_view,8> wheel_names{"hyper-p1","hyper-sl","gxl","gt-max","fpe2","ascher-artura","artemis","x29-plus"};
inline unsigned wheel_kind(std::string_view id) {
    auto it=std::find(wheel_names.begin(),wheel_names.end(),id);
    return it==wheel_names.end()?0:unsigned(it-wheel_names.begin()+1);
}
inline bool wheel_model_id(std::string_view id) {
    return wheel_kind(id) || (id.size()==64 && id.find_first_not_of("0123456789abcdef")==id.npos);
}
inline std::string_view wheel_driver_model(std::string_view id) {
    const auto kind=wheel_kind(id);
    return !kind?"":kind>=6?wheel_names[kind-1]:"fpe2";
}
inline unsigned wheel_pixel_count(unsigned device) {
    constexpr std::array<unsigned,9> counts{0,88,86,62,76,66,63,74,45};
    return device<counts.size()?counts[device]:0;
}
inline unsigned wheel_render_pixels(unsigned modelKind,bool driverReady,unsigned pageWidth) {
    // These detailed built-in CAD wheels have a fixed per-eye mesh budget.
    // A small dashboard page must not reduce the entire wheel's sharpness.
    // The driver expands the projected area: keep more pixels for the wheel.
    if(driverReady)return 4096;
    if(modelKind==7 || modelKind==8)return 2048;
    return std::clamp(pageWidth,256u,1024u);
}
inline unsigned wheel_render_samples(unsigned pixels,unsigned supported) {
    // 4K driver views use spatial resolution instead of four MSAA samples.
    return pixels>2048?1u:supported;
}
}
