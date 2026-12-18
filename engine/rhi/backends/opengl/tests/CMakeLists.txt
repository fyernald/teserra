teserra_add_test(rhi_opengl
    SOURCES
        gl_debug_test.cpp
        opengl_binding_test.cpp
        opengl_buffer_test.cpp
        opengl_compute_test.cpp
        opengl_device_test.cpp
        opengl_draw_test.cpp
        opengl_gpu_test.cpp
        opengl_pipeline_test.cpp
        opengl_push_constants_test.cpp
        opengl_sampler_test.cpp
        opengl_shader_test.cpp
        opengl_swapchain_test.cpp
        opengl_texture_test.cpp
    DEPENDS rhi_opengl platform
    # The fake driver and the GPU test call GL themselves.
    LIBRARIES teserra_glad
)
# Some tests use the backend's private headers (the debug-message mapping, formats, the device).
target_include_directories(teserra_rhi_opengl_tests PRIVATE ../src)

# The public header compiles on its own and keeps GL and glad out (ADR-0009).
teserra_add_header_check(rhi_opengl)

# Shaders of the GPU tests, compiled and embedded: <rhi_opengl_tests/shaders.hpp> declares
# teserra::test::shaders::kBindingSetsVert, kBindingSetsFrag, kComputeArgumentsComp, kComputeScaleComp,
# kInstanceIndexVert, kInstanceIndexFrag, kPushConstantsVert, kPushConstantsFrag, kSampledVert, kSampledFrag,
# kStorageFrag, kVertexColorVert and kVertexColorFrag.
teserra_add_shaders(teserra_rhi_opengl_tests EMBED
    NAMESPACE teserra::test::shaders
    HEADER rhi_opengl_tests/shaders.hpp
    SOURCES
        shaders/binding_sets.vert
        shaders/binding_sets.frag
        shaders/compute_arguments.comp
        shaders/compute_scale.comp
        shaders/instance_index.vert
        shaders/instance_index.frag
        shaders/push_constants.vert
        shaders/push_constants.frag
        shaders/sampled.vert
        shaders/sampled.frag
        shaders/storage.frag
        shaders/vertex_color.vert
        shaders/vertex_color.frag
)
