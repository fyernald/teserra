// Text (#381, ADR-0031): the engine's default font, an MSDF atlas compiled at build time, drawn by Text
// components. Sizes from small to large, alignment, word wrap, words colored, sized and moved by markup, an
// image in a line, links, an outline, a counter that changes every frame, and a camera that zooms in and out
// to show that the glyphs stay sharp at any scale.
//
//   Space            pause or resume the zoom
//   O                turn the outline of the default font on or off
//   Mouse            the links at the bottom do the same two things
//   Esc              quit
//
//   teserra_text                                  until Escape or close
//   teserra_text --frames 120 --hidden-window     smoke run

#include <teserra/teserra.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <vector>

using namespace teserra::prelude;

namespace {

struct Counter {}; // the text that shows the frame time
struct Zooming {   // the camera
    bool paused = false;
};

} // namespace

TESERRA_COMPONENT(Counter, "Counter");
TESERRA_COMPONENT(Zooming, "Zooming");

namespace {

Entity addText(Scene& level, Vec3 position, Text text) {
    const Entity entity = level.spawn();
    level.add<Transform>(entity, Transform{.position = position});
    level.add<Text>(entity, std::move(text));
    return entity;
}

constexpr u32 kCoinSize = 64;

// A gold disk with a darker ring, its edge smooth.
std::vector<std::byte> drawCoin() {
    std::vector<std::byte> texels;
    texels.reserve(usize{kCoinSize} * kCoinSize * 4);
    constexpr f32 kRadius = static_cast<f32>(kCoinSize) * 0.5F;
    for (u32 y = 0; y < kCoinSize; ++y) {
        for (u32 x = 0; x < kCoinSize; ++x) {
            const f32 distance =
                std::hypot(static_cast<f32>(x) + 0.5F - kRadius, static_cast<f32>(y) + 0.5F - kRadius);
            const bool ring = distance > kRadius * 0.62F && distance < kRadius * 0.76F;
            const f32 alpha = std::clamp(kRadius - distance, 0.0F, 1.0F);
            for (const f32 channel :
                 {ring ? 190.0F : 255.0F, ring ? 120.0F : 200.0F, 40.0F, alpha * 255.0F}) {
                texels.push_back(static_cast<std::byte>(channel));
            }
        }
    }
    return texels;
}

void zoomCamera(SystemContext& ctx) {
    const Time& time = ctx.resource<const Time>();
    for (auto [entity, camera, zooming] : ctx.view<Camera, const Zooming>()) {
        if (zooming.paused) {
            continue;
        }
        // Between 4 and 16 world units tall: glyphs from about 4x their atlas size down to a quarter of it.
        const auto t = static_cast<f32>(time.elapsedSeconds());
        std::get<Orthographic>(camera.projection).height = 10.0F + (6.0F * std::sin(t * 0.6F));
    }
}

void showFrameTime(SystemContext& ctx) {
    const f32 ms = ctx.resource<const Time>().deltaSeconds() * 1000.0F;
    for (auto [entity, text, counter] : ctx.view<Text, const Counter>()) {
        text.text = std::format("Frame: {:5.2f} ms", ms); // reuses the string's memory
    }
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    App app{{.title = "Teserra: text", .windowSize = {1280, 720}, .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    Scene& level = app.scenes().create("text");

    const Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F},
                                     .clearColor = {.r = 0.08F, .g = 0.09F, .b = 0.12F, .a = 1.0F}});
    level.add<Zooming>(camera);

    const Color gold{.r = 1.0F, .g = 0.75F, .b = 0.2F, .a = 1.0F};
    addText(level, {0.0F, 4.2F, 0.0F},
            Text{.text = "Teserra text",
                 .size = 1.2F,
                 .color = gold,
                 .align = TextAlign::Center,
                 .pivot = {0.5F, 0.0F}});
    f32 y = 2.6F;
    for (const f32 size : {0.15F, 0.25F, 0.4F, 0.6F, 0.9F}) {
        addText(level, {-8.0F, y, 0.0F},
                Text{.text = std::format("{:.2f} units per em: The quick brown fox jumps over the lazy dog",
                                         size),
                     .size = size});
        y -= size * 1.4F + 0.15F;
    }
    addText(level, {4.0F, 2.6F, 0.0F},
            Text{.text =
                     "Lines wrap at a width, here 3.5 units, and align left, center or right: this paragraph "
                     "is centered. Accents work too: café, naïve, Ångström.",
                 .size = 0.3F,
                 .color = {.r = 0.7F, .g = 0.85F, .b = 1.0F, .a = 1.0F},
                 .align = TextAlign::Center,
                 .wrapWidth = 3.5F});
    const Entity markup =
        addText(level, {-8.0F, -2.2F, 0.0F},
                Text{.text = "Markup: [color=gold]gold[/color], [color=#ff6040]any "
                             "[color=cyan]nested[/color] hex[/color], [size=1.6]sizes[/size], "
                             "[wave]waves[/wave], [shake]shakes[/shake], "
                             "[rainbow]rainbows[/rainbow], an image [img=coin], and [[ is a bracket.",
                     .size = 0.4F,
                     .markup = true});
    const std::vector<std::byte> coinTexels = drawCoin();
    level.add<teserra::scene::TextImages>(
        markup, teserra::scene::TextImages{
                    {{.name = "coin", .texture = app.assets().load<Texture>("text://coin", [&] {
                          return Texture::create(app.device(), {kCoinSize, kCoinSize}, coinTexels,
                                                 teserra::rhi::Format::Rgba8Srgb, "Coin");
                      })}}});
    const Entity counter =
        addText(level, {-8.0F, -4.0F, 0.0F}, Text{.text = "Frame:", .size = 0.35F, .layer = 10});
    level.add<Counter>(counter);
    addText(level, {8.0F, -4.0F, 0.0F},
            Text{.text = "Space: pause zoom   O: outline",
                 .size = 0.3F,
                 .align = TextAlign::Right,
                 .pivot = {1.0F, 0.0F}});

    // Links work in UI texts: UiLinks makes them clickable, UiTextFit gives the rect the size of the words.
    const Entity links = level.spawn();
    level.add<UiRect>(links, UiRect::anchored({0.5F, 0.0F}, {0.0F, 24.0F}, {}));
    level.add<Text>(links, Text{.text = "Links: [color=cyan][url=zoom]pause the zoom[/url][/color] or "
                                        "[color=cyan][url=outline]outline the letters[/url][/color]",
                                .size = 24.0F,
                                .markup = true});
    level.add<teserra::scene::UiTextFit>(links);
    level.add<teserra::scene::UiLinks>(links);

    level.systems()
        .add(Phase::Update, "zoom_camera", zoomCamera)
        .writes<Camera>()
        .reads<Zooming>()
        .readsResource<Time>();
    level.systems()
        .add(Phase::Update, "show_frame_time", showFrameTime)
        .writes<Text>()
        .reads<Counter>()
        .readsResource<Time>();

    bool outline = false;
    teserra::ecs::EventCursor linkCursor;
    const int exitCode = app.run(
        level, {.update = [&](App& running, f32) {
            const Input& input = running.input();
            if (input.wasPressed(Key::Escape)) {
                running.quit();
            }
            bool toggleZoom = input.wasPressed(Key::Space);
            bool toggleOutline = input.wasPressed(Key::O);
            level.world().resource<teserra::ecs::Events<teserra::scene::UiLinkClicked>>().read(
                linkCursor, [&](const teserra::scene::UiLinkClicked& link) {
                    toggleZoom = toggleZoom || link.id == "zoom";
                    toggleOutline = toggleOutline || link.id == "outline";
                });
            if (toggleZoom) {
                Zooming& zooming = level.world().get<Zooming>(camera);
                zooming.paused = !zooming.paused;
            }
            const Asset<Font>& font = running.defaultFont();
            if (toggleOutline && font.isLoaded()) {
                outline = !outline;
                font.edit().setOutline({.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}, outline ? 0.25F : 0.0F);
            }
        }});
    log::flush();
    return exitCode;
}
