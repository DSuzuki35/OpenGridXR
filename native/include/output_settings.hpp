#pragma once
#include "settings.hpp"
namespace og {
inline void applyOutputSettings(const Config& saved, Config& output) {
    // Capture geometry belongs to the running XR session. Explicit Apply Output
    // only changes the consumer; render scale, headset crop and extra FOV stay put.
    output.width = saved.width; output.height = saved.height; output.fps = saved.fps;
    output.eye = saved.eye;
    output.outputWindowMode = saved.outputWindowMode;
    output.outputIdleMode = saved.outputIdleMode; output.outputOutsideMode = saved.outputOutsideMode;
    output.outputCockpitOnly = saved.outputCockpitOnly;
    output.outputSteadyFraming = saved.outputSteadyFraming;
    output.outputCrop = saved.outputCrop;
    output.reserve = saved.reserve; output.offsetX = saved.offsetX; output.offsetY = saved.offsetY;
    output.smoothing = saved.smoothing; output.separateSmoothing = saved.separateSmoothing;
    output.horizontalSmoothing = saved.horizontalSmoothing; output.verticalSmoothing = saved.verticalSmoothing;
    output.stabilize = saved.stabilize; output.horizon = saved.horizon;
    output.adaptiveHorizon = saved.adaptiveHorizon; output.pitchLock = saved.pitchLock;
    output.mirror = saved.mirror; output.mirrorLimit = saved.mirrorLimit;
    output.mirrorSoftness = saved.mirrorSoftness; output.mirrorStretch = saved.mirrorStretch;
}
}
