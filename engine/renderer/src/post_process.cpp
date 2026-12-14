#include <teserra/renderer/post_process.hpp>

#include <algorithm>

namespace teserra::renderer {

namespace {

// A matrix from its rows; Mat3 is column major.
Mat3 fromRows(const Vec3& first, const Vec3& second, const Vec3& third) noexcept {
    return {Vec3{first.x, second.x, third.x}, Vec3{first.y, second.y, third.y},
            Vec3{first.z, second.z, third.z}};
}

// What someone with the deficiency sees, in linear RGB (Machado, Oliveira and Fernandes, 2009, severity 1).
Mat3 simulation(ColorVisionKind kind) noexcept {
    switch (kind) {
        case ColorVisionKind::Protanopia:
            return fromRows({0.152286F, 1.052583F, -0.204868F}, {0.114503F, 0.786281F, 0.099216F},
                            {-0.003882F, -0.048116F, 1.051998F});
        case ColorVisionKind::Tritanopia:
            return fromRows({1.255528F, -0.076749F, -0.178779F}, {-0.078411F, 0.930809F, 0.147602F},
                            {0.004733F, 0.691367F, 0.303900F});
        case ColorVisionKind::Deuteranopia:
            break;
    }
    return fromRows({0.367322F, 0.860646F, -0.227968F}, {0.280085F, 0.672501F, 0.047413F},
                    {-0.011820F, 0.042940F, 0.968881F});
}

// Where the error of the simulation goes: into the channels that the viewer still has.
Mat3 errorShift(ColorVisionKind kind) noexcept {
    if (kind == ColorVisionKind::Tritanopia) {
        return fromRows({1.0F, 0.0F, 0.7F}, {0.0F, 1.0F, 0.7F}, {0.0F, 0.0F, 0.0F});
    }
    return fromRows({0.0F, 0.0F, 0.0F}, {0.7F, 1.0F, 0.0F}, {0.7F, 0.0F, 1.0F});
}

} // namespace

Mat3 colorVisionMatrix(const ColorVision& vision) noexcept {
    const Mat3 identity{1.0F};
    if (!vision.active()) {
        return identity;
    }
    const Mat3 seen = simulation(vision.kind);
    // The correction c + shift * (c - seen * c) as one matrix.
    const Mat3 full = vision.correct ? identity + (errorShift(vision.kind) * (identity - seen)) : seen;
    const f32 strength = std::min(vision.strength, 1.0F);
    return (identity * (1.0F - strength)) + (full * strength);
}

} // namespace teserra::renderer
