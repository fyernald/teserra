// Transitions (#752, docs/architecture/ecs.md#scene-fade): two scenes, and App::transitionTo() that fades the
// picture to a color, switches scenes while it is covered and fades back in. The fade counts real time, so it
// goes on while the game is paused.
//
//   Space or Enter   go to the other scene with a fade to black
//   W                the same with a fade to white
//   Q, E, R          the same with a wipe, an iris (a circle that closes) and a dissolve
//   T                the same with the shape of a picture (#1002): the hand of a clock
//   L                go to the planets, behind a loading screen (#985): a loader of the example computes
//   their
//                    pictures on the registry's loading thread, and a bar shows the progress
//   Esc              quit
//
//   teserra_transitions                                  until Escape or close
//   teserra_transitions --autoplay --frames 400          smoke run: changes scenes by itself

#include <teserra/teserra.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra::prelude;
using teserra::scene::FadeShape;

namespace {

constexpr u32 kPlanets = 8;
constexpr u32 kPlanetTexels = 512;

// 0 to 1 for a point of a grid, the same for the same numbers.
f32 gridValue(i32 x, i32 y, u32 seed) {
    u32 hash = (static_cast<u32>(x) * 374761393U) + (static_cast<u32>(y) * 668265263U) + (seed * 2246822519U);
    hash = (hash ^ (hash >> 13U)) * 1274126177U;
    return static_cast<f32>((hash ^ (hash >> 16U)) & 0xFFFFU) / 65535.0F;
}

// Smooth noise, 0 to 1.
f32 noise(Vec2 at, u32 seed) {
    const Vec2 cell{std::floor(at.x), std::floor(at.y)};
    const Vec2 part = at - cell;
    const Vec2 ease{part.x * part.x * (3.0F - (2.0F * part.x)), part.y * part.y * (3.0F - (2.0F * part.y))};
    const i32 x = static_cast<i32>(cell.x);
    const i32 y = static_cast<i32>(cell.y);
    return std::lerp(std::lerp(gridValue(x, y, seed), gridValue(x + 1, y, seed), ease.x),
                     std::lerp(gridValue(x, y + 1, seed), gridValue(x + 1, y + 1, seed), ease.x), ease.y);
}

// The picture of a transition: grays that grow clockwise from the top, black where the screen is covered
// first.
Asset<Texture> makeClockPicture(App& app) {
    constexpr u32 kSize = 256;
    std::vector<std::byte> texels;
    texels.reserve(usize{kSize} * kSize * 4);
    for (u32 y = 0; y < kSize; ++y) {
        for (u32 x = 0; x < kSize; ++x) {
            const f32 right = static_cast<f32>(x) + 0.5F - (kSize * 0.5F);
            const f32 up = (kSize * 0.5F) - static_cast<f32>(y) - 0.5F;
            const f32 turn = std::atan2(right, up) / (2.0F * std::numbers::pi_v<f32>);
            const std::byte gray{static_cast<u8>((turn < 0.0F ? turn + 1.0F : turn) * 255.0F)};
            texels.insert(texels.end(), {gray, gray, gray, std::byte{255}});
        }
    }
    return app.assets().load<Texture>("game://clock", [&] {
        return Texture::create(app.device(), {kSize, kSize}, texels, teserra::rhi::Format::Rgba8Unorm);
    });
}

// The texels of a planet: seven octaves of noise bent around a ball that is lit from the top left.
std::vector<std::byte> paintPlanet(u32 seed) {
    std::vector<std::byte> texels;
    texels.reserve(usize{kPlanetTexels} * kPlanetTexels * 4);
    const Vec3 sea{0.08F + (0.4F * gridValue(1, 0, seed)), 0.2F, 0.35F + (0.4F * gridValue(2, 0, seed))};
    const Vec3 land{0.4F + (0.5F * gridValue(3, 0, seed)), 0.65F, 0.25F + (0.4F * gridValue(4, 0, seed))};
    for (u32 row = 0; row < kPlanetTexels; ++row) {
        for (u32 column = 0; column < kPlanetTexels; ++column) {
            const f32 x = ((static_cast<f32>(column) + 0.5F) / kPlanetTexels * 2.0F) - 1.0F;
            const f32 y = 1.0F - ((static_cast<f32>(row) + 0.5F) / kPlanetTexels * 2.0F);
            const f32 radius = std::sqrt((x * x) + (y * y));
            const f32 z = std::sqrt(std::max(0.0F, 1.0F - (radius * radius)));
            f32 height = 0.0F;
            f32 weight = 0.5F;
            Vec2 at = Vec2{x, y} * (3.0F / (0.6F + (0.4F * z)));
            for (u32 octave = 0; octave < 7; ++octave) {
                height += weight * noise(at + Vec2{40.0F}, seed + octave);
                weight *= 0.5F;
                at = at * 2.0F;
            }
            const f32 light = std::clamp((-0.5F * x) + (0.5F * y) + (0.7F * z), 0.05F, 1.0F);
            const Vec3 color = (height > 0.5F ? land * (0.4F + height) : sea * (0.7F + height)) * light;
            const f32 edge = std::clamp((1.0F - radius) * kPlanetTexels * 0.5F, 0.0F, 1.0F);
            for (const f32 channel : {color.x, color.y, color.z, edge}) {
                texels.push_back(static_cast<std::byte>(std::clamp(channel, 0.0F, 1.0F) * 255.0F));
            }
        }
    }
    return texels;
}

// Makes a Texture of a .planet file, which holds a seed. Painting takes a while, so it is in prepare(), which
// runs on the loading thread for loadAsync(); only the upload is left for the main thread.
class PlanetLoader final : public teserra::assets::AssetLoader<Texture> {
public:
    explicit PlanetLoader(teserra::rhi::Device& device) noexcept
        : m_device(&device) {}

    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }

    [[nodiscard]] teserra::Result<teserra::assets::PreparedAsset>
    prepare(const teserra::assets::AssetPrepareContext& /*context*/,
            std::span<const std::byte> bytes) const override {
        return teserra::assets::PreparedAsset::make(paintPlanet(seedOf(bytes)));
    }

    [[nodiscard]] teserra::Result<Texture> load(teserra::assets::AssetLoadContext& context,
                                                std::span<const std::byte> bytes) override {
        const auto* const painted = context.prepared<std::vector<std::byte>>();
        return Texture::create(*m_device, UVec2{kPlanetTexels},
                               painted != nullptr ? *painted : paintPlanet(seedOf(bytes)),
                               teserra::rhi::Format::Rgba8Srgb, context.path());
    }

private:
    static u32 seedOf(std::span<const std::byte> bytes) {
        std::string text;
        for (const std::byte byte : bytes) {
            text.push_back(static_cast<char>(byte));
        }
        u32 seed = 0;
        std::from_chars(text.data(), text.data() + text.size(), seed);
        return seed;
    }

    static constexpr std::array<std::string_view, 1> kExtensions{"planet"};
    teserra::rhi::Device* m_device;
};

// A scene of one color with its name in the middle.
Scene& makeScene(App& app, std::string_view name, Color background, Color text) {
    Scene& level = app.scenes().create(std::string(name));
    const Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}, .clearColor = background});
    const Entity label = level.spawn();
    level.add<Transform>(label);
    level.add<Text>(label, Text{.text = std::string(name),
                                .size = 2.0F,
                                .color = text,
                                .align = TextAlign::Center,
                                .pivot = {0.5F, 0.5F}});
    const Entity hint = level.spawn();
    level.add<Transform>(hint, Transform{.position = {0.0F, -4.0F, 0.0F}});
    level.add<Text>(
        hint,
        Text{.text =
                 "Space: black   W: white   Q: wipe   E: iris   R: dissolve   T: clock   L: loading screen",
             .size = 0.4F,
             .color = text,
             .align = TextAlign::Center,
             .pivot = {0.5F, 0.5F}});
    return level;
}

// The loading screen: a word and a bar, which the update fills.
Entity addLoadingBar(App& app, Scene& loading) {
    // The bar is a sprite of one white texel: its tint is the back, and the fill is drawn over it.
    const Asset<Texture> white = app.assets().load<Texture>("game://white", [&] {
        constexpr std::array kWhite{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        return Texture::create(app.device(), UVec2{1}, kWhite);
    });
    const Entity camera = loading.spawn();
    loading.add<Transform>(camera);
    loading.add<Camera>(camera, Camera{.clearColor = {.r = 0.02F, .g = 0.02F, .b = 0.05F, .a = 1.0F}});
    const Entity bar = loading.spawn();
    loading.add<UiRect>(bar, UiRect::anchored({0.5F, 0.5F}, {0.0F, 0.0F}, {600.0F, 24.0F}));
    loading.add<SpriteRenderer>(
        bar, SpriteRenderer{.texture = white, .tint = {.r = 0.1F, .g = 0.1F, .b = 0.18F, .a = 1.0F}});
    loading.add<UiProgressBar>(
        bar,
        UiProgressBar{.value = 0.0F, .fill = {.r = 0.35F, .g = 0.6F, .b = 1.0F, .a = 1.0F}, .trail = 0.0F});
    const Entity word = loading.spawn();
    loading.add<UiRect>(word, UiRect::anchored({0.5F, 0.5F}, {0.0F, 60.0F}, {600.0F, 50.0F}));
    loading.add<Text>(
        word, Text{.text = "Loading", .size = 36.0F, .align = TextAlign::Center, .pivot = {0.5F, 0.5F}});
    return bar;
}

// The planets in two rows.
void addPlanets(Scene& space, std::span<const Asset<Texture>> planets) {
    for (u32 i = 0; i < planets.size(); ++i) {
        const Entity planet = space.spawn();
        space.add<Transform>(planet, Transform{.position = {-5.1F + (3.4F * static_cast<f32>(i % 4)),
                                                            i < 4 ? 2.4F : -1.6F, 0.0F}});
        space.add<SpriteRenderer>(planet, SpriteRenderer{.texture = planets[i], .size = Vec2{3.0F}});
    }
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    bool autoplay = false;
    for (int i = 1; i < argc; ++i) {
        autoplay = autoplay || std::string_view(argv[i]) == "--autoplay";
    }
    App app{{.title = "Teserra: transitions", .windowSize = {1280, 720}, .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    Scene& day = makeScene(app, "Day", {.r = 0.45F, .g = 0.65F, .b = 0.95F, .a = 1.0F},
                           {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F});
    Scene& night = makeScene(app, "Night", {.r = 0.04F, .g = 0.05F, .b = 0.14F, .a = 1.0F},
                             {.r = 1.0F, .g = 0.85F, .b = 0.4F, .a = 1.0F});

    Scene& space = makeScene(app, "", {.r = 0.01F, .g = 0.01F, .b = 0.03F, .a = 1.0F},
                             {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F});
    Scene& loading = app.scenes().create("Loading");
    const Entity bar = addLoadingBar(app, loading);
    app.assets().registerLoader<Texture>(std::make_unique<PlanetLoader>(app.device()));
    std::vector<Asset<Texture>> planets; // kept: a load whose handles are gone is cancelled

    const Asset<Texture> clock = makeClockPicture(app);

    u32 frame = 0;
    u32 shapesShown = 0; // by --autoplay, one after the other
    const int exitCode = app.run(
        day, {.update = [&](App& running, f32) {
            ++frame;
            const Input& input = running.input();
            if (input.wasPressed(Key::Escape)) {
                running.quit();
            }
            const bool toBlack = input.wasPressed(Key::Space) || input.wasPressed(Key::Enter) ||
                                 (autoplay && frame < 150 && frame % 50 == 20);
            const bool shaped = input.wasPressed(Key::Q) || input.wasPressed(Key::E) ||
                                input.wasPressed(Key::R) || input.wasPressed(Key::T) ||
                                (autoplay && frame > 150 && frame % 50 == 0);
            FadeShape shape = FadeShape::Fade;
            if (shaped) {
                shape = input.wasPressed(Key::Q)   ? FadeShape::Wipe
                        : input.wasPressed(Key::E) ? FadeShape::Iris
                        : input.wasPressed(Key::R) ? FadeShape::Dissolve
                        : input.wasPressed(Key::T) ? FadeShape::Picture
                                                   : static_cast<FadeShape>(1 + (shapesShown % 4));
            }
            const bool toWhite = input.wasPressed(Key::W) || (autoplay && frame < 150 && frame % 50 == 45);
            if (running.scenes().active() == &loading) {
                loading.world().get<UiProgressBar>(bar).value = running.assets().loadProgress().fraction();
            }
            const bool toPlanets = input.wasPressed(Key::L) || (autoplay && frame == 5);
            if (toPlanets && !running.isTransitioning() && running.scenes().active() != &space) {
                if (planets.empty()) {
                    for (u32 i = 1; i <= kPlanets; ++i) {
                        planets.push_back(running.assets().loadAsync<Texture>(
                            std::format("assets://planets/{}.planet", i)));
                    }
                    addPlanets(space, planets);
                }
                // The second time nothing is loading, so the loading screen is skipped.
                static_cast<void>(running.transitionTo(space, {.seconds = 0.6F, .loadingScreen = &loading}));
            } else if (toBlack || toWhite || shaped) {
                Scene& other = running.scenes().active() == &day ? night : day;
                const Color color = toWhite ? Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}
                                            : Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
                // Refused while a fade runs: the keys do nothing until it is done.
                const bool started =
                    running.transitionTo(other, {.seconds = 0.8F,
                                                 .color = color,
                                                 .shape = shape,
                                                 .softness = shape == FadeShape::Picture ? 0.02F : 0.1F,
                                                 .picture = clock});
                shapesShown += started && shaped ? 1U : 0U;
            }
        }});
    log::flush();
    return exitCode;
}
