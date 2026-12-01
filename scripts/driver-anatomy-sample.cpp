#include "../native/wheels/driver_fit.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

using namespace ovrlay;

int main(int argc, char** argv) {
    if (argc != 3 && argc != 7) return 2;
    DriverFit fit{};
    if (argc == 7) {
        const std::array<float*, 4> parameters{&fit.seatHeight, &fit.seatDistance, &fit.shoulderWidth, &fit.torsoLean};
        for (unsigned i = 0; i < parameters.size(); ++i) {
            char* end{};
            const float value = std::strtof(argv[i + 3], &end);
            if (end == argv[i + 3] || *end || !std::isfinite(value)) return 2;
            *parameters[i] = value;
        }
    }
    std::ifstream driver(argv[1], std::ios::binary);
    char magic[8]{};
    std::array<std::uint32_t, 7> header{};
    driver.read(magic, sizeof(magic));
    driver.read(reinterpret_cast<char*>(header.data()), sizeof(header));
    const auto [version, vertices, indices, joints, frames, width, height] = header;
    if (!driver || std::string(magic, 7) != "AGDRVR1" || (version != 5 && version != 6) || frames != 241 ||
        !vertices || vertices > 200000 || !joints || joints > 128) return 3;
    const auto metadataOffset = 36ull + vertices * 68ull + indices * 4ull +
                                frames * joints * 48ull + frames * 96ull;
    driver.seekg(static_cast<std::streamoff>(metadataOffset));
    driver_fit::Metadata metadata{};
    driver.read(reinterpret_cast<char*>(&metadata), sizeof(metadata));
    driver.seekg(joints * 4, std::ios::cur);
    driver_fit::Frame landmarks[241];
    driver.read(reinterpret_cast<char*>(landmarks), sizeof(landmarks));
    if (!driver) return 4;

    const DriverMount mount{};
    const auto plan = driver_fit::prepare(landmarks, metadata, fit, mount, metadata.width);
    if (!plan.valid) return 5;
    std::ofstream output(argv[2], std::ios::binary);
    // Keep the sampled role count explicit when reproducing version 5 and 6 assets.
    constexpr std::array<char, 8> sampleMagic{'A', 'G', 'D', 'P', 'O', 'S', 'E', '2'};
    constexpr std::array<std::uint32_t, 2> sampleHeader{961, driver_fit::roleCount};
    output.write(sampleMagic.data(), sampleMagic.size());
    output.write(reinterpret_cast<const char*>(sampleHeader.data()), sizeof(sampleHeader));
    const std::array<float, 8> appliedFit{plan.fit.seatHeight, plan.fit.seatDistance, plan.fit.shoulderWidth, plan.fit.torsoLean,
                                          plan.correction.x, plan.correction.y, plan.correction.z, plan.limited ? 1.f : 0.f};
    output.write(reinterpret_cast<const char*>(appliedFit.data()), sizeof(appliedFit));
    for (unsigned sample = 0; sample <= 960; ++sample) {
        const float angle = (sample * .75f - 360.f) * .01745329252f;
        const auto frame = driver_fit::sample(landmarks, sample * .25f);
        const auto wheel = driver_fit::steering(mount, angle);
        const auto inverseWheel = driver_fit::inverseRigid(wheel);
        const auto pose = driver_fit::solve(frame, metadata, plan, inverseWheel,
                                            driver_fit::gripRotation(angle), metadata.width);
        // The renderer stores this pose in rotating wheel space. Return it to
        // stationary cockpit space for direct comparisons with anatomy and CAD.
        for (const auto& transform : pose.transforms) {
            const auto cockpit = driver_fit::multiply(wheel, transform);
            output.write(reinterpret_cast<const char*>(cockpit.v), sizeof(cockpit.v));
        }
        for (unsigned side = 0; side < 2; ++side) {
            const driver_fit::Vec points[]{wheel.point(pose.shoulders[side]), wheel.point(pose.elbows[side]),
                                           wheel.point(pose.wrists[side])};
            output.write(reinterpret_cast<const char*>(points), sizeof(points));
        }
    }
    if (!output) return 6;
    std::cout << "Sampled 961 native poses. Global seat correction (m) "
              << plan.correction.x << " " << plan.correction.y << " " << plan.correction.z << "\n";
}
