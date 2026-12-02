#include "wheel_projection.hpp"
#include "wheel_model.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

void check(bool value, const char *message) {
    if (!value) throw std::runtime_error(message);
}

int main() {
    try {
        unsigned samples = 0;
        for (float eyeX : {-.08f, -.032f, .032f, .11f})
            for (float eyeY : {-.07f, 0.f, .09f})
                for (float eyeZ : {.25f, .45f, 1.2f}) {
                    const XrVector3f eye{eyeX, eyeY, eyeZ};
                    const float aperture[]{.025f, -.015f, .42f, .28f};
                    const XrPosef camera{{0, .25881905f, 0, .96592583f}, {2, 3, 4}};
                    XrSwapchainSubImage image{};
                    image.imageRect = {{0, 0}, {640, 640}};
                    const auto view = og::wheel_projection_view(camera, eye, aperture, image);
                    check(view.type == XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW && !view.next,
                          "valid projection view header");
                    check(view.subImage.imageRect.extent.width == 640 &&
                          view.pose.orientation.y == camera.orientation.y &&
                          view.pose.position.z == camera.position.z,
                          "preserve rotated camera pose and subimage");
                    const float left = std::tan(view.fov.angleLeft), right = std::tan(view.fov.angleRight);
                    const float up = std::tan(view.fov.angleUp), down = std::tan(view.fov.angleDown);
                    check(left < right && down < up, "ordered asymmetric FOV");
                    for (float x : {-.15f, 0.f, .15f})
                        for (float y : {-.08f, .08f})
                            for (float z : {-.06f, 0.f, .06f}) {
                                const float w = eyeZ - z;
                                const float shaderX = 2 * ((eyeZ*x-eyeX*z)/w-aperture[0])/aperture[2];
                                const float shaderY = 2 * ((eyeZ*y-eyeY*z)/w-aperture[1])/aperture[3];
                                const float projectedX = (2*(x-eyeX)/w-right-left)/(right-left);
                                const float projectedY = (2*(y-eyeY)/w-up-down)/(up-down);
                                check(std::abs(shaderX-projectedX) < .00002f &&
                                      std::abs(shaderY-projectedY) < .00002f,
                                      "projection matches existing mesh shader across model depths");
                                ++samples;
                            }
                }
        // Display-matched pixels for detailed wheels.
        {
            XrCompositionLayerProjectionView views[4]{};
            for (auto &view : views) {
                view.fov = {-std::atan(1.1f), std::atan(1.1f), std::atan(1.f), -std::atan(1.f)};
                view.subImage.imageRect.extent = {2200, 2000};
            }
            XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
            projection.views = views;
            projection.viewCount = 2;
            check(std::abs(og::wheel_projection_density(projection) - 1000.f) < .01f, "density is pixels per tangent");
            // Quad views: the narrow focus pair is the sharpest submission.
            for (unsigned i = 2; i < 4; ++i) {
                views[i].fov = {-std::atan(.25f), std::atan(.25f), std::atan(.25f), -std::atan(.25f)};
                views[i].subImage.imageRect.extent = {1500, 1500};
            }
            projection.viewCount = 4;
            check(std::abs(og::wheel_projection_density(projection) - 3000.f) < .01f, "focus views set the density");
            views[1].subImage.imageRect.extent = {0, 0};
            check(og::wheel_projection_density(projection) == 0.f, "an unusable view makes the density unknown");
            views[1].subImage.imageRect.extent = {2200, 2000};
            views[0].fov = {.3f, .3f, .3f, -.3f};
            check(og::wheel_projection_density(projection) == 0.f, "a degenerate field of view makes the density unknown");

            // A 0.31 m aperture at 0.55 m spans 0.564 tangent units.
            const float extent = .31f / .55f;
            check(og::wheel_display_pixels(2048, extent, 0) == 2048 && og::wheel_display_pixels(2048, 0, 1000) == 2048 &&
                  og::wheel_display_pixels(2048, extent, std::nanf("")) == 2048, "unknown input keeps the fixed budget");
            check(og::wheel_display_pixels(2048, extent, 940) == 1024, "a 2K-per-eye headset needs 1024 pixels");
            check(og::wheel_display_pixels(2048, extent, 1900) == 1536, "a 4K-per-eye headset needs 1536 pixels");
            check(og::wheel_display_pixels(2048, extent, 2400) == 2048 && og::wheel_display_pixels(2048, extent, 9000) == 2048,
                  "the budget never exceeds the fixed size");
            check(og::wheel_display_pixels(2048, .2f, 100) == 1024, "detailed wheels never drop below 1024");
            check(og::wheel_display_pixels(768, extent, 940) == 768 && og::wheel_display_pixels(1024, extent, 100) == 1024,
                  "ordinary wheels keep their page-derived size");
            check(og::wheel_display_pixels(4096, 1.1f, 1900) == 3072 && og::wheel_display_pixels(4096, 2.f, 1900) == 4096,
                  "larger budgets use the same classes");

            og::WheelPixelChoice choice;
            check(choice.settle(1536, 1000) == 1536, "the first request is adopted at once");
            check(choice.settle(1024, 1100) == 1536 && choice.settle(1024, 2500) == 1536,
                  "a new class must be wanted for the whole hold time");
            check(choice.settle(1024, 2600) == 1024, "a steady request is adopted");
            check(choice.settle(1536, 2700) == 1024 && choice.settle(1024, 2800) == 1024 &&
                  choice.settle(1536, 2900) == 1024 && choice.settle(1536, 4300) == 1024 && choice.settle(1536, 4400) == 1536,
                  "leaning back and forth across a boundary restarts the hold and never reallocates");
        }
        std::cout << samples << " wheel projection samples passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
