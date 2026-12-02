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
// A detailed wheel is drawn into its own layer, which the headset compositor
// then resamples without mipmaps. Pixels beyond what the headset shows at the
// wheel's distance cost GPU time twice (4x MSAA, resolve, copy) and return as
// shimmer on fine bevels and print. `tangentExtent` is the layer's extent
// divided by the eye distance; `pixelsPerTangent` is the density of the
// sharpest view the game submits (0 when unknown). The 1.4 reserve covers
// the resampling and a compositor that shows more than the game renders.
// Never exceeds, and for unknown input returns, the fixed `legacyPixels`.
inline unsigned wheel_display_pixels(unsigned legacyPixels,float tangentExtent,float pixelsPerTangent) {
    if(!(tangentExtent>0.f) || !(pixelsPerTangent>0.f) || !(tangentExtent<100.f) || !(pixelsPerTangent<1e6f))return legacyPixels;
    const float wanted=tangentExtent*pixelsPerTangent*1.4f;
    for(unsigned size:{1024u,1536u,2048u,3072u}) {
        if(size>=legacyPixels)break;
        if(wanted<=float(size))return size;
    }
    return legacyPixels;
}
// Swapchains and multisampled targets are recreated when the size class
// changes, so a class must be wanted continuously before it is adopted.
struct WheelPixelChoice {
    unsigned current{},pending{};
    unsigned long long pendingSince{};
    unsigned settle(unsigned wanted,unsigned long long nowMs,unsigned long long holdMs=1500) {
        if(!current || wanted==current) {current=wanted;pending=0;return current;}
        if(wanted!=pending) {pending=wanted;pendingSince=nowMs;return current;}
        if(nowMs-pendingSince>=holdMs) {current=wanted;pending=0;}
        return current;
    }
};
inline unsigned wheel_render_samples(unsigned pixels,unsigned supported) {
    // 4K driver views use spatial resolution instead of four MSAA samples.
    return pixels>2048?1u:supported;
}
}
