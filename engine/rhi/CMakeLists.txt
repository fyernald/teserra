teserra_add_module(rhi LAYER 2
    DEPENDS core platform
    PUBLIC_HEADERS
        include/teserra/rhi/backend/commands.hpp
        include/teserra/rhi/backend/validation.hpp
        include/teserra/rhi/binding.hpp
        include/teserra/rhi/buffer.hpp
        include/teserra/rhi/command_args.hpp
        include/teserra/rhi/command_list.hpp
        include/teserra/rhi/device.hpp
        include/teserra/rhi/format.hpp
        include/teserra/rhi/gpu_timing.hpp
        include/teserra/rhi/handles.hpp
        include/teserra/rhi/limits.hpp
        include/teserra/rhi/pipeline.hpp
        include/teserra/rhi/render_pass.hpp
        include/teserra/rhi/sampler.hpp
        include/teserra/rhi/shader.hpp
        include/teserra/rhi/shader_blob.hpp
        include/teserra/rhi/swapchain.hpp
        include/teserra/rhi/texture.hpp
    SOURCES
        src/command_list.cpp
        src/command_validation.cpp
        src/device.cpp
        src/format.cpp
        src/shader_blob.cpp
        src/validation.cpp
)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()

# Backends are layer-3 modules that implement Device. The null backend is always built (tests and headless
# runs use it); the others each have an option.
add_subdirectory(backends/null)
if(TESERRA_RHI_OPENGL)
    add_subdirectory(backends/opengl)
endif()
