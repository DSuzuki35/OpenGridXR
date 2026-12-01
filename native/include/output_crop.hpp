#pragma once
#include "core.hpp"
#include "settings.hpp"
#include <algorithm>
#include <cmath>
namespace og {
// Match steadyXR's post-reserve edge trim, aspect fit and full-source placement.
// Call with an unshifted reserved projection; headset projection is untouched.
inline void applyOutputCrop(vrst::Warp& warp, const Config& config) {
    const auto edge = [](double value) { return std::isfinite(value) ? std::clamp(value, 0., 45.) / 100 : 0.; };
    double left = edge(config.outputCrop.left), right = 1 - edge(config.outputCrop.right);
    double top = edge(config.outputCrop.top), bottom = 1 - edge(config.outputCrop.bottom);
    const auto projection = warp.output;
    const double sourceAspect = (projection.right - projection.left) / (projection.up - projection.down);
    const double aspect = double(config.width) / config.height;
    double width = right - left, height = bottom - top;
    if (width * sourceAspect / height > aspect) width = height * aspect / sourceAspect;
    else height = width * sourceAspect / aspect;
    const auto& reserve = config.reserve;
    const double bx = reserve.left + reserve.right > 0 ? reserve.left / (reserve.left + reserve.right) : .5;
    const double by = reserve.top + reserve.bottom > 0 ? reserve.top / (reserve.top + reserve.bottom) : .5;
    left += (right - left - width) * bx; right = left + width;
    top += (bottom - top - height) * by; bottom = top + height;
    auto place = [](double& low, double& high, double value, double first, double last) {
        const double offset = std::clamp(value, -100., 100.) / 100;
        const double keep = 1 - (first + last) / 100;
        const double slack = offset < 0 ? low + first / (100 * keep) : 1 + last / (100 * keep) - high;
        const double shift = offset * std::max(0., slack);
        low += shift; high += shift;
    };
    place(left, right, config.offsetX, reserve.left, reserve.right);
    place(top, bottom, config.offsetY, reserve.top, reserve.bottom);
    const double x = projection.right - projection.left, y = projection.down - projection.up;
    warp.output = {projection.left + x * left, projection.left + x * right,
                    projection.up + y * top, projection.up + y * bottom};
}
}
