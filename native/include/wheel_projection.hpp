#pragma once
#include <openxr/openxr.h>
#include <algorithm>
#include <cmath>

namespace og {
inline const XrCompositionLayerProjection *wheel_projection_source(const XrFrameEndInfo &info) {
    for (uint32_t i = 0; info.layers && i < info.layerCount; ++i) {
        const auto *layer = info.layers[i];
        if (!layer || layer->type != XR_TYPE_COMPOSITION_LAYER_PROJECTION) continue;
        const auto *projection = reinterpret_cast<const XrCompositionLayerProjection *>(layer);
        if (projection->views && (projection->viewCount == 2 || projection->viewCount == 4))
            return projection;
    }
    return nullptr;
}
// Pixels per unit tangent of the sharpest view in the game's submission, or 0
// when a view carries no usable rectangle or field of view. With quad views
// this is the focus view, which is where a wheel that is looked at appears.
inline float wheel_projection_density(const XrCompositionLayerProjection &projection) {
    float density = 0;
    for (uint32_t i = 0; projection.views && i < projection.viewCount; ++i) {
        const auto &view = projection.views[i];
        const float width = std::tan(view.fov.angleRight) - std::tan(view.fov.angleLeft);
        const float height = std::tan(view.fov.angleUp) - std::tan(view.fov.angleDown);
        const auto extent = view.subImage.imageRect.extent;
        if (!(width > .01f) || !(height > .01f) || !(width < 100.f) || !(height < 100.f) ||
            extent.width <= 0 || extent.height <= 0)
            return 0;
        density = std::max(density, std::max(float(extent.width) / width, float(extent.height) / height));
    }
    return density;
}
// The mesh shader projects onto the wheel's local Z=0 aperture. Express that
// same off-axis camera as an OpenXR projection view, keeping its eye position
// but using the wheel orientation as the camera basis.
inline XrCompositionLayerProjectionView wheel_projection_view(
    const XrPosef &cameraPose, XrVector3f eyeLocal, const float *aperture,
    const XrSwapchainSubImage &image) {
    XrCompositionLayerProjectionView view{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
    view.subImage = image;
    view.pose = cameraPose;
    view.fov = {std::atan((aperture[0] - aperture[2] * .5f - eyeLocal.x) / eyeLocal.z),
                std::atan((aperture[0] + aperture[2] * .5f - eyeLocal.x) / eyeLocal.z),
                std::atan((aperture[1] + aperture[3] * .5f - eyeLocal.y) / eyeLocal.z),
                std::atan((aperture[1] - aperture[3] * .5f - eyeLocal.y) / eyeLocal.z)};
    return view;
}
} // namespace og
