#pragma once

#include <teserra/core/types.hpp>

#include <optional>
#include <string_view>

namespace teserra::rhi {

/// Texel filtering within one mip level.
enum class Filter : u8 {
    Nearest,
    Linear,
};

/// Filtering between mip levels.
enum class MipmapMode : u8 {
    Nearest,
    Linear,
};

/// What sampling outside the 0..1 texture coordinate range reads.
enum class AddressMode : u8 {
    Repeat,
    MirroredRepeat,
    ClampToEdge,
};

/// Comparison of a new value with a stored one: depth tests, shadow samplers.
enum class CompareOp : u8 {
    Never,
    Less,
    Equal,
    LessOrEqual,
    Greater,
    NotEqual,
    GreaterOrEqual,
    Always,
};

/// Creation parameters of a sampler.
struct SamplerDesc {
    /// How texels are mixed when the texture is shrunk.
    Filter minFilter = Filter::Linear;
    /// How texels are mixed when the texture is enlarged.
    Filter magFilter = Filter::Linear;
    /// Whether mip levels are mixed or the nearest one is used.
    MipmapMode mipmapMode = MipmapMode::Linear;
    /// What happens to coordinates outside 0 to 1 along U.
    AddressMode addressU = AddressMode::ClampToEdge;
    /// What happens to coordinates outside 0 to 1 along V.
    AddressMode addressV = AddressMode::ClampToEdge;
    /// What happens to coordinates outside 0 to 1 along W.
    AddressMode addressW = AddressMode::ClampToEdge;
    /// 1 disables anisotropic filtering; values above DeviceLimits::maxSamplerAnisotropy are clamped.
    f32 maxAnisotropy = 1.0F;
    /// Makes a comparison sampler for shadow maps (future use).
    std::optional<CompareOp> compare{};
    /// Shown by graphics debuggers and in validation messages.
    std::string_view debugName{};
};

} // namespace teserra::rhi
