#pragma once

// The blend state and name of each SpriteBlend, shared by the pipelines that draw sprites: the sprite pass's
// and the GPU particles'.

#include <teserra/renderer/frame_packet.hpp>
#include <teserra/rhi/pipeline.hpp>

#include <string_view>

namespace teserra::renderer {

/// The name of `blend` in messages: "alpha", "premultiplied" or "additive".
[[nodiscard]] constexpr std::string_view blendName(SpriteBlend blend) noexcept {
    switch (blend) {
        case SpriteBlend::Alpha:
            return "alpha";
        case SpriteBlend::Premultiplied:
            return "premultiplied";
        case SpriteBlend::Additive:
            return "additive";
    }
    return "unknown";
}

/// How a pipeline drawing with `blend` combines its color with the target's.
[[nodiscard]] constexpr rhi::BlendState blendState(SpriteBlend blend) noexcept {
    using rhi::BlendFactor;
    rhi::BlendState state{.enabled = true};
    switch (blend) {
        case SpriteBlend::Alpha:
            state.srcColor = BlendFactor::SrcAlpha;
            state.dstColor = BlendFactor::OneMinusSrcAlpha;
            break;
        case SpriteBlend::Premultiplied:
            state.srcColor = BlendFactor::One;
            state.dstColor = BlendFactor::OneMinusSrcAlpha;
            break;
        case SpriteBlend::Additive:
            state.srcColor = BlendFactor::SrcAlpha;
            state.dstColor = BlendFactor::One;
            break;
    }
    // Alpha accumulates coverage the same way in every mode.
    state.srcAlpha = BlendFactor::One;
    state.dstAlpha = BlendFactor::OneMinusSrcAlpha;
    return state;
}

} // namespace teserra::renderer
