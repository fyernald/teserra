#include "post_chain.hpp"

#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/rhi/binding.hpp>
#include <teserra/rhi/command_args.hpp>
#include <teserra/rhi/pipeline.hpp>
#include <teserra/rhi/render_pass.hpp>
#include <teserra/rhi/sampler.hpp>
#include <teserra/rhi/shader.hpp>
#include <teserra/rhi/texture.hpp>

#include <teserra_renderer/shaders.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

namespace teserra::renderer {

namespace {

// Bloom is blurred light: it needs the range above 1 and the precision near 0 whatever the scene holds.
constexpr rhi::Format kBloomFormat = rhi::Format::Rgba16Float;

Vec2 texelSize(UVec2 size) noexcept {
    return {1.0F / static_cast<f32>(size.x), 1.0F / static_cast<f32>(size.y)};
}

template <typename T>
std::span<const std::byte> bytesOf(const T& value) noexcept {
    return std::as_bytes(std::span(&value, 1));
}

} // namespace

Result<std::unique_ptr<PostChain>> PostChain::create(rhi::Device& device) {
    // The constructor is private, so make_unique cannot reach it.
    std::unique_ptr<PostChain> chain(new PostChain(device)); // NOLINT(cppcoreguidelines-owning-memory)
    TESERRA_TRY_ASSIGN(chain->m_vertex, device.createShaderModule({.stage = rhi::ShaderStage::Vertex,
                                                                   .blob = shaders::kCompositeVert,
                                                                   .debugName = "post vertex"}));
    // In the order of Step.
    const std::array blobs{std::span(shaders::kBloomDownFrag),  std::span(shaders::kBloomUpFrag),
                           std::span(shaders::kColorGradeFrag), std::span(shaders::kVignetteFrag),
                           std::span(shaders::kLensFrag),       std::span(shaders::kColorVisionFrag),
                           std::span(shaders::kFadeFrag),       std::span(shaders::kFadePictureFrag)};
    for (usize i = 0; i < blobs.size(); ++i) {
        TESERRA_TRY_ASSIGN(
            chain->m_fragments[i],
            device.createShaderModule(
                {.stage = rhi::ShaderStage::Fragment, .blob = blobs[i], .debugName = "post fragment"}));
    }
    constexpr std::array kEntries{rhi::BindGroupLayoutEntry{
        .binding = 0, .type = rhi::BindingType::SampledTexture, .visibility = rhi::ShaderStage::Fragment}};
    TESERRA_TRY_ASSIGN(chain->m_textureLayout,
                       device.createBindGroupLayout({.entries = kEntries, .debugName = "Post"}));
    constexpr rhi::PushConstantRange kConstants{.size = sizeof(Constants),
                                                .visibility = rhi::ShaderStage::Fragment};
    const std::array groups{rhi::BindGroupLayoutHandle{}, rhi::BindGroupLayoutHandle{},
                            chain->m_textureLayout};
    TESERRA_TRY_ASSIGN(
        chain->m_sampledLayout,
        device.createPipelineLayout({.groups = groups, .pushConstants = kConstants, .debugName = "Post"}));
    TESERRA_TRY_ASSIGN(chain->m_plainLayout,
                       device.createPipelineLayout({.pushConstants = kConstants, .debugName = "Post plain"}));
    constexpr rhi::PushConstantRange kLensConstants{.size = sizeof(LensConstants),
                                                    .visibility = rhi::ShaderStage::Fragment};
    TESERRA_TRY_ASSIGN(chain->m_lensLayout,
                       device.createPipelineLayout(
                           {.groups = groups, .pushConstants = kLensConstants, .debugName = "Lens"}));
    TESERRA_TRY_ASSIGN(chain->m_nearest, device.createSampler({.minFilter = rhi::Filter::Nearest,
                                                               .magFilter = rhi::Filter::Nearest,
                                                               .mipmapMode = rhi::MipmapMode::Nearest,
                                                               .debugName = "Lens"}));
    TESERRA_TRY_ASSIGN(chain->m_sampler, device.createSampler({.minFilter = rhi::Filter::Linear,
                                                               .magFilter = rhi::Filter::Linear,
                                                               .mipmapMode = rhi::MipmapMode::Nearest,
                                                               .debugName = "Post"}));
    return chain;
}

PostChain::~PostChain() {
    for (Image& mip : m_mips) {
        destroy(mip);
    }
    destroy(m_graded);
    destroy(m_lensed);
    destroy(m_seen);
    m_device.destroy(m_fadeGroup);
    m_device.destroy(m_visionGroup);
    m_device.destroy(m_lensGroup);
    m_device.destroy(m_sceneGroup);
    for (const Pipeline& each : m_pipelines) {
        m_device.destroy(each.pipeline);
    }
    m_device.destroy(m_sampler);
    m_device.destroy(m_nearest);
    m_device.destroy(m_lensLayout);
    m_device.destroy(m_plainLayout);
    m_device.destroy(m_sampledLayout);
    m_device.destroy(m_textureLayout);
    for (const rhi::ShaderModuleHandle fragment : m_fragments) {
        m_device.destroy(fragment);
    }
    m_device.destroy(m_vertex);
}

rhi::GraphicsPipelineHandle PostChain::pipeline(Step step, rhi::Format format) {
    const auto found = std::ranges::find_if(
        m_pipelines, [&](const Pipeline& cached) { return cached.step == step && cached.format == format; });
    if (found != m_pipelines.end()) {
        return found->pipeline;
    }
    rhi::BlendState blend{};
    if (step == Step::BloomUp) {
        // Adds into what is there, keeping its alpha.
        blend = {.enabled = true,
                 .srcColor = rhi::BlendFactor::One,
                 .dstColor = rhi::BlendFactor::One,
                 .srcAlpha = rhi::BlendFactor::Zero,
                 .dstAlpha = rhi::BlendFactor::One};
    } else if (step == Step::Vignette || step == Step::Fade || step == Step::FadePicture) {
        blend = {.enabled = true,
                 .srcColor = rhi::BlendFactor::SrcAlpha,
                 .dstColor = rhi::BlendFactor::OneMinusSrcAlpha,
                 .srcAlpha = rhi::BlendFactor::Zero,
                 .dstAlpha = rhi::BlendFactor::One};
    }
    const rhi::PipelineLayoutHandle layout = step == Step::Vignette || step == Step::Fade ? m_plainLayout
                                             : step == Step::Lens                         ? m_lensLayout
                                                                                          : m_sampledLayout;
    Result<rhi::GraphicsPipelineHandle> created =
        m_device.createGraphicsPipeline({.vertexShader = m_vertex,
                                         .fragmentShader = m_fragments[static_cast<usize>(step)],
                                         .layout = layout,
                                         .colorBlend = {blend},
                                         .targets = {.colorFormats = {format}},
                                         .debugName = "post"});
    if (!created) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create a post-process pipeline: {}",
                          created.error());
    } else {
        TESERRA_LOG_DEBUG(LogCategory::Renderer, "Created a post-process pipeline");
    }
    const rhi::GraphicsPipelineHandle handle = created.value_or(rhi::GraphicsPipelineHandle{});
    m_pipelines.push_back({.step = step, .format = format, .pipeline = handle});
    return handle;
}

rhi::BindGroupHandle PostChain::createGroup(rhi::TextureHandle texture, rhi::SamplerHandle sampler) {
    const std::array entries{rhi::BindGroupEntry{.binding = 0, .texture = texture, .sampler = sampler}};
    Result<rhi::BindGroupHandle> created =
        m_device.createBindGroup({.layout = m_textureLayout, .entries = entries, .debugName = "Post"});
    if (!created) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create a post-process bind group: {}",
                          created.error());
        return {};
    }
    return *created;
}

rhi::BindGroupHandle PostChain::sceneGroup(rhi::TextureHandle texture) {
    if (texture != m_sceneTexture) {
        // The device keeps the old group until the frames that use it are done.
        m_device.destroy(m_sceneGroup);
        m_sceneTexture = texture;
        m_sceneGroup = createGroup(texture, m_sampler);
    }
    return m_sceneGroup;
}

bool PostChain::resize(Image& image, UVec2 size, rhi::Format format, const char* name) {
    if (!image.texture.isNull() && image.size == size && image.format == format) {
        return !image.group.isNull();
    }
    destroy(image);
    Result<rhi::TextureHandle> texture =
        m_device.createTexture({.format = format,
                                .width = size.x,
                                .height = size.y,
                                .usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::Sampled,
                                .debugName = name});
    if (!texture) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create a {}x{} post-process target: {}", size.x,
                          size.y, texture.error());
        return false;
    }
    image = {.texture = *texture, .group = createGroup(*texture, m_sampler), .size = size, .format = format};
    return !image.group.isNull();
}

void PostChain::destroy(Image& image) noexcept {
    m_device.destroy(image.group);
    m_device.destroy(image.texture);
    image = {};
}

void PostChain::draw(rhi::CommandList& commands, rhi::TextureHandle target, UVec2 size, rhi::LoadOp load,
                     rhi::GraphicsPipelineHandle drawPipeline, rhi::BindGroupHandle group,
                     std::span<const std::byte> constants) {
    commands.beginRenderPass(
        {.colorAttachments = {{.texture = target, .loadOp = load, .storeOp = rhi::StoreOp::Store}}});
    commands.setViewport(
        {.x = 0.0F, .y = 0.0F, .width = static_cast<f32>(size.x), .height = static_cast<f32>(size.y)});
    commands.setScissor({.x = 0, .y = 0, .width = size.x, .height = size.y});
    commands.bindPipeline(drawPipeline);
    if (!group.isNull()) {
        commands.bindGroup(rhi::kMaterialGroup, group);
    }
    commands.pushConstants(0, constants);
    commands.draw({.vertexCount = 3});
    commands.endRenderPass();
}

void PostChain::bloom(rhi::CommandList& commands, const FrameTarget& scene, const Bloom& settings) {
    const u32 wanted = std::clamp(settings.levels, 1U, kMaxBloomLevels);
    u32 levels = 0;
    for (UVec2 size = scene.size; levels < wanted; ++levels) {
        size = {std::max(size.x / 2, 1U), std::max(size.y / 2, 1U)};
        if (levels > 0 && (size.x < 2 || size.y < 2)) {
            break; // nothing left to blur
        }
        if (!resize(m_mips[levels], size, kBloomFormat, "Bloom")) {
            return;
        }
    }
    const rhi::GraphicsPipelineHandle down = pipeline(Step::BloomDown, kBloomFormat);
    const rhi::GraphicsPipelineHandle up = pipeline(Step::BloomUp, kBloomFormat);
    const rhi::GraphicsPipelineHandle apply = pipeline(Step::BloomUp, scene.format);
    const rhi::BindGroupHandle source = sceneGroup(scene.texture);
    if (down.isNull() || up.isNull() || apply.isNull() || source.isNull()) {
        return;
    }

    commands.pushDebugGroup("Bloom");
    // Down: the first step keeps only what is bright.
    for (u32 i = 0; i < levels; ++i) {
        const Vec2 texel = texelSize(i == 0 ? scene.size : m_mips[i - 1].size);
        const Constants constants{
            .first = {texel.x, texel.y, i == 0 ? 1.0F : 0.0F, 0.0F},
            .second = {std::max(settings.threshold, 0.0F), std::max(settings.knee, 0.0F), 0.0F, 0.0F}};
        draw(commands, m_mips[i].texture, m_mips[i].size, rhi::LoadOp::DontCare, down,
             i == 0 ? source : m_mips[i - 1].group, bytesOf(constants));
    }
    // Up: every level takes the blurred light of the smaller ones.
    for (u32 i = levels - 1; i > 0; --i) {
        const Vec2 texel = texelSize(m_mips[i].size);
        draw(commands, m_mips[i - 1].texture, m_mips[i - 1].size, rhi::LoadOp::Load, up, m_mips[i].group,
             bytesOf(Constants{.first = {texel.x, texel.y, 1.0F, 0.0F}}));
    }
    // Into the scene. The levels have added up, so the intensity does not depend on how many there are.
    const Vec2 texel = texelSize(m_mips[0].size);
    const Constants add{
        .first = {texel.x, texel.y, std::max(settings.intensity, 0.0F) / static_cast<f32>(levels), 0.0F}};
    draw(commands, scene.texture, scene.size, rhi::LoadOp::Load, apply, m_mips[0].group, bytesOf(add));
    commands.popDebugGroup();
}

void PostChain::lens(rhi::CommandList& commands, FrameTarget& current, const PostProcess& settings) {
    const rhi::GraphicsPipelineHandle drawPipeline = pipeline(Step::Lens, current.format);
    if (current.texture != m_lensSource) {
        // The device keeps the old group until the frames that use it are done.
        m_device.destroy(m_lensGroup);
        m_lensSource = current.texture;
        m_lensGroup = createGroup(current.texture, m_nearest);
    }
    if (!resize(m_lensed, current.size, current.format, "Lensed") || drawPipeline.isNull() ||
        m_lensGroup.isNull()) {
        return;
    }
    LensConstants constants;
    const Distortion& bent = settings.distortion;
    constants.header = {static_cast<f32>(std::max(settings.pixelStep, 1U)), bent.time,
                        settings.aberration.active() ? settings.aberration.offset : 0.0F,
                        std::max(bent.ringWidth, 0.001F)};
    if (bent.enabled) {
        const auto pack = [](const auto& source) {
            return Vec4{source.center.x, source.center.y, source.radius, source.strength};
        };
        std::ranges::transform(bent.shockwaves, constants.waves.begin(), pack);
        std::ranges::transform(bent.hazes, constants.hazes.begin(), pack);
    }
    commands.pushDebugGroup("Lens");
    draw(commands, m_lensed.texture, m_lensed.size, rhi::LoadOp::DontCare, drawPipeline, m_lensGroup,
         bytesOf(constants));
    commands.popDebugGroup();
    current.texture = m_lensed.texture;
}

void PostChain::colorVision(rhi::CommandList& commands, FrameTarget& current, const ColorVision& settings) {
    const rhi::GraphicsPipelineHandle drawPipeline = pipeline(Step::Vision, current.format);
    if (current.texture != m_visionSource) {
        // The device keeps the old group until the frames that use it are done.
        m_device.destroy(m_visionGroup);
        m_visionSource = current.texture;
        m_visionGroup = createGroup(current.texture, m_nearest);
    }
    if (!resize(m_seen, current.size, current.format, "Color vision") || drawPipeline.isNull() ||
        m_visionGroup.isNull()) {
        return;
    }
    // Row by row: the shader dots each with the color.
    const Mat3 matrix = colorVisionMatrix(settings);
    const auto row = [&](int index) {
        return Vec4{matrix[0][index], matrix[1][index], matrix[2][index], 0.0F};
    };
    const Constants constants{.first = row(0), .second = row(1), .third = row(2)};
    commands.pushDebugGroup("Color vision");
    draw(commands, m_seen.texture, m_seen.size, rhi::LoadOp::DontCare, drawPipeline, m_visionGroup,
         bytesOf(constants));
    commands.popDebugGroup();
    current.texture = m_seen.texture;
}

FrameTarget PostChain::run(rhi::CommandList& commands, const FrameTarget& scene,
                           const PostProcess& settings) {
    if (!settings.any()) {
        return scene;
    }
    TESERRA_PROFILE_SCOPE("Post process");
    commands.pushDebugGroup("Post process");
    if (settings.bloom.enabled) {
        bloom(commands, scene, settings.bloom);
    }
    FrameTarget current = scene;
    current.depthTexture = {};
    current.depthFormat = rhi::Format::Undefined;
    if (const ColorGrade& grade = settings.colorGrade; grade.enabled) {
        const rhi::GraphicsPipelineHandle drawPipeline = pipeline(Step::Grade, scene.format);
        const rhi::BindGroupHandle source = sceneGroup(scene.texture);
        if (resize(m_graded, scene.size, scene.format, "Color graded") && !drawPipeline.isNull() &&
            !source.isNull()) {
            commands.pushDebugGroup("Color grade");
            const Constants graded{
                .first = {grade.tint.r, grade.tint.g, grade.tint.b, std::exp2(grade.exposure)},
                .second = {std::max(grade.contrast, 0.0F), std::max(grade.saturation, 0.0F), 0.0F, 0.0F}};
            draw(commands, m_graded.texture, m_graded.size, rhi::LoadOp::DontCare, drawPipeline, source,
                 bytesOf(graded));
            commands.popDebugGroup();
            current.texture = m_graded.texture;
        }
    }
    if (settings.aberration.active() || settings.distortion.active()) {
        lens(commands, current, settings);
    }
    if (const Vignette& vignette = settings.vignette; vignette.enabled) {
        const rhi::GraphicsPipelineHandle drawPipeline = pipeline(Step::Vignette, current.format);
        if (!drawPipeline.isNull()) {
            commands.pushDebugGroup("Vignette");
            const Constants edges{
                .first = {vignette.color.r, vignette.color.g, vignette.color.b,
                          std::clamp(vignette.intensity, 0.0F, 1.0F)},
                .second = {std::max(vignette.radius, 0.0F), std::max(vignette.softness, 0.001F), 0.0F, 0.0F}};
            draw(commands, current.texture, current.size, rhi::LoadOp::Load, drawPipeline, {},
                 bytesOf(edges));
            commands.popDebugGroup();
        }
    }
    if (settings.colorVision.active()) {
        colorVision(commands, current, settings.colorVision);
    }
    if (settings.fade.active()) {
        screenFade(commands, current, settings.fade);
    }
    commands.popDebugGroup();
    return current;
}

void PostChain::screenFade(rhi::CommandList& commands, const FrameTarget& current, const ScreenFade& fade) {
    // A picture that is not there gives a plain fade.
    const bool fromPicture = fade.shape == ScreenFadeShape::Picture && !fade.picture.isNull();
    if (fromPicture && fade.picture != m_fadePicture) {
        // The device keeps the old group until the frames that use it are done.
        m_device.destroy(m_fadeGroup);
        m_fadePicture = fade.picture;
        m_fadeGroup = createGroup(fade.picture, m_sampler);
    }
    const rhi::GraphicsPipelineHandle drawPipeline =
        pipeline(fromPicture ? Step::FadePicture : Step::Fade, current.format);
    if (drawPipeline.isNull() || (fromPicture && m_fadeGroup.isNull())) {
        return;
    }
    const f32 aspect = static_cast<f32>(current.size.x) / static_cast<f32>(current.size.y);
    Vec4 place{fade.center, 0.0F, 0.0F};
    if (fromPicture) {
        place = {fade.pictureSrgb ? 1.0F : 0.0F, 0.0F, 0.0F, 0.0F};
    } else if (fade.shape == ScreenFadeShape::Wipe) {
        // A wipe crosses from corner to corner, whatever its angle: 1 along `place` is all of the way.
        const f32 across = (std::abs(fade.direction.x) * aspect) + std::abs(fade.direction.y);
        place = across > 0.0F
                    ? Vec4{fade.direction.x * aspect / across, -fade.direction.y / across, 0.0F, 0.0F}
                    : Vec4{1.0F, 0.0F, 0.0F, 0.0F};
    }
    const ScreenFadeShape shape = fade.shape == ScreenFadeShape::Picture ? ScreenFadeShape::Fade : fade.shape;
    const Constants cover{
        .first = {fade.color.r, fade.color.g, fade.color.b, std::clamp(fade.amount, 0.0F, 1.0F)},
        .second = {static_cast<f32>(shape), std::clamp(fade.softness, 0.001F, 1.0F),
                   fade.uncover ? 1.0F : 0.0F, aspect},
        .third = place};
    commands.pushDebugGroup("Fade");
    draw(commands, current.texture, current.size, rhi::LoadOp::Load, drawPipeline,
         fromPicture ? m_fadeGroup : rhi::BindGroupHandle{}, bytesOf(cover));
    commands.popDebugGroup();
}

} // namespace teserra::renderer
