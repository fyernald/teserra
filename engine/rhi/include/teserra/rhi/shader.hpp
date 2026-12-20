#pragma once

#include <teserra/core/flags.hpp>
#include <teserra/core/types.hpp>

#include <cstddef>
#include <span>
#include <string_view>

namespace teserra::rhi {

/// A programmable pipeline stage. Also used as a mask of stages, e.g. which stages see a binding.
enum class ShaderStage : u8 {
    None = 0,
    Vertex = 1U << 0U,
    Fragment = 1U << 1U,
    /// The stage of compute shader blobs (teserra_shaderc compiles .comp files). There are no compute
    /// pipelines yet, so shader modules cannot be created from them.
    Compute = 1U << 2U,
};
TESERRA_FLAGS(ShaderStage)

/// Creation parameters of a shader module: one compiled stage.
struct ShaderModuleDesc {
    /// The stage the module runs in.
    ShaderStage stage = ShaderStage::Vertex;
    /// A .tshader blob produced by teserra_shaderc (ADR-0017), of this stage; every backend refuses other
    /// blobs. Only read during creation.
    std::span<const std::byte> blob{};
    /// The name of the function the stage starts in.
    std::string_view entryPoint = "main";
    /// Shown by graphics debuggers, in validation messages and in compile errors.
    std::string_view debugName{};
};

} // namespace teserra::rhi
