// Accessibility options (#610, docs/guides/accessibility.md): a small stage with a hero that flashes, a view
// that shakes, a fountain, a lens effect, three colors that are easy to confuse and captions, and an options
// screen of sliders and toggles for every AccessibilitySettings field, all on one screen. What a player picks
// stays for the next run: the settings are saved console variables, kept in user://accessibility.cfg.
//
//   Mouse            drag the sliders, click the toggles and buttons
//   Tab, Up, Down    move the focus with the keyboard; Left and Right change a slider; Enter clicks
//   Esc              quit
//
//   teserra_accessibility                              until Escape or close
//   teserra_accessibility --autoplay --frames 150      smoke run: moves the options by itself, checks that
//                                                      the settings follow and saves nothing

#include <teserra/teserra.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra::prelude;
using teserra::scene::AccessibilitySettings;
using teserra::scene::CameraShake;
using teserra::scene::CaptionDirection;
using teserra::scene::CaptionQueue;
using teserra::scene::UiToggle;

namespace {

constexpr std::string_view kConfigFile = "user://accessibility.cfg";
constexpr f32 kViewHeight = 10.0F;
constexpr f32 kRowHeight = 28.0F;
constexpr f32 kPanelWidth = 400.0F;
constexpr f32 kEpsilon = 0.0005F;
// White text on the dark panel, and dark text on the light buttons: the contrast is the point of the example.
constexpr Color kLight{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
constexpr Color kDark{.r = 0.02F, .g = 0.03F, .b = 0.05F, .a = 1.0F};
constexpr std::array<std::string_view, 4> kColorblindNames = {"off", "protanopia", "deuteranopia",
                                                              "tritanopia"};

// What a row of the options screen changes.
enum class Kind : u8 {
    Slider, // a share between `low` and `high`, in a f32 of the settings
    Toggle, // a bool of the settings
    Cycle   // the color vision mode: each click goes to the next
};

struct Row {
    Kind kind = Kind::Slider;
    std::string name;
    Entity label{};
    Entity control{};
    Entity words{};        // the text on the control: the toggle's state, the color vision mode
    f32* number = nullptr; // Slider
    bool* flag = nullptr;  // Toggle
    i32* choice = nullptr; // Cycle
    f32 low = 0.0F;
    f32 high = 1.0F;
    // What the widget showed last frame, to tell the player's change from one made elsewhere (the console,
    // the saved file, a preset).
    f32 lastWidget = 0.0F;
    bool lastOn = false;
};

struct Demo {
    std::vector<Row> rows;
    Entity camera{};
    Entity hero{};
    Entity captions{};
    Entity reducedButton{};
    Entity defaultsButton{};
    bool autoplay = false;
    bool failed = false;
    f32 seconds = 0.0F;
    f32 flash = 0.0F;
    u32 frame = 0;
};

// A soft round dot, brightest at the center: the fountain's particle.
std::vector<std::byte> softDot(u32 size) {
    std::vector<std::byte> texels;
    texels.reserve(usize{size} * size * 4);
    for (u32 y = 0; y < size; ++y) {
        for (u32 x = 0; x < size; ++x) {
            const f32 half = static_cast<f32>(size) * 0.5F;
            const f32 dx = (static_cast<f32>(x) + 0.5F - half) / half;
            const f32 dy = (static_cast<f32>(y) + 0.5F - half) / half;
            const f32 falloff = std::max(0.0F, 1.0F - std::sqrt((dx * dx) + (dy * dy)));
            for (const u8 channel :
                 {u8{255}, u8{255}, u8{255}, static_cast<u8>(falloff * falloff * 255.0F)}) {
                texels.push_back(static_cast<std::byte>(channel));
            }
        }
    }
    return texels;
}

Asset<Texture> whiteTexture(App& app) {
    return app.assets().load<Texture>("accessibility://white", [&] {
        constexpr std::array<std::byte, 16> kWhite{
            std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255},
            std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255},
            std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        return Texture::create(app.device(), {2, 2}, kWhite);
    });
}

// --- The stage
// -----------------------------------------------------------------------------------------------

Entity addBox(Scene& level, const Asset<Texture>& white, Vec2 position, Vec2 size, Color tint) {
    const Entity entity = level.spawn();
    level.add<Transform>(entity, Transform{.position = {position.x, position.y, 0.0F}});
    level.add<SpriteRenderer>(entity, SpriteRenderer{.texture = white, .size = size, .tint = tint});
    return entity;
}

Entity addCaption(Scene& level, Vec2 position, std::string text, f32 size) {
    const Entity entity = level.spawn();
    level.add<Transform>(entity, Transform{.position = {position.x, position.y, 1.0F}});
    level.add<Text>(entity, Text{.text = std::move(text),
                                 .size = size,
                                 .align = TextAlign::Center,
                                 .pivot = {0.5F, 0.5F},
                                 .layer = 2});
    return entity;
}

void buildStage(Scene& level, Demo& demo, const Asset<Texture>& white, const Asset<Texture>& dot) {
    demo.camera = level.spawn();
    level.add<Transform>(demo.camera);
    level.add<Camera>(demo.camera, Camera{.projection = Orthographic{.height = kViewHeight},
                                          .clearColor = {.r = 0.07F, .g = 0.08F, .b = 0.11F, .a = 1.0F}});
    level.add<CameraShake>(demo.camera);
    // A hero that flashes white now and then, as a hit does.
    demo.hero =
        addBox(level, white, {-5.5F, 1.5F}, {1.6F, 1.6F}, {.r = 0.95F, .g = 0.6F, .b = 0.2F, .a = 1.0F});
    addCaption(level, {-5.5F, 0.0F}, "hit flash", 0.4F);
    // Red, green and blue next to each other: colors that carry no other sign are the game's problem
    // (docs/guides/accessibility.md), and the correction for colorblind players shows on them.
    constexpr std::array<std::pair<const char*, Color>, 3> kSwatches = {{
        {"red", {.r = 0.9F, .g = 0.15F, .b = 0.15F, .a = 1.0F}},
        {"green", {.r = 0.15F, .g = 0.7F, .b = 0.2F, .a = 1.0F}},
        {"blue", {.r = 0.2F, .g = 0.3F, .b = 0.95F, .a = 1.0F}},
    }};
    for (usize index = 0; index < kSwatches.size(); ++index) {
        const f32 x = -7.2F + (static_cast<f32>(index) * 1.8F);
        addBox(level, white, {x, -1.8F}, {1.5F, 1.5F}, kSwatches[index].second);
        addCaption(level, {x, -3.0F}, kSwatches[index].first, 0.35F);
    }
    // A fountain.
    const Entity fountain = level.spawn();
    level.add<Transform>(fountain, Transform{.position = {-1.5F, -3.8F, 0.0F}});
    level.add<ParticleEmitter>(fountain,
                               ParticleEmitter{.texture = dot,
                                               .rate = 120.0F,
                                               .maxParticles = 400,
                                               .lifetime = 1.8F,
                                               .lifetimeJitter = 0.3F,
                                               .speed = 6.5F,
                                               .speedJitter = 0.8F,
                                               .direction = math::radians(85.0F),
                                               .spread = math::radians(16.0F),
                                               .gravity = {0.0F, -7.0F},
                                               .startSize = 0.3F,
                                               .endSize = 0.06F,
                                               .startColor = {.r = 0.4F, .g = 0.8F, .b = 1.0F, .a = 1.0F},
                                               .endColor = {.r = 0.1F, .g = 0.3F, .b = 1.0F, .a = 0.0F}});
    addCaption(level, {-1.5F, -4.5F}, "particles", 0.35F);
    // The captions of the sounds that "play" on the stage, below the picture.
    demo.captions = addCaption(level, {-5.5F, 4.3F}, {}, 0.5F);
    // A lens effect over everything: the options screen switches it off.
    level.world().resource<PostProcess>().aberration = {.enabled = true, .offset = 6.0F};
}

// What happens on the stage by itself, in turn: a flash, a shake, a sound.
void playStage(Scene& level, Demo& demo, f32 seconds) {
    const f32 before = demo.seconds;
    demo.seconds += seconds;
    const auto crossed = [&](f32 period, f32 offset) {
        return std::floor((demo.seconds - offset) / period) > std::floor((before - offset) / period);
    };
    if (crossed(1.6F, 0.0F)) {
        demo.flash = 0.45F;
    }
    demo.flash = std::max(demo.flash - seconds, 0.0F);
    level.world().get<SpriteRenderer>(demo.hero).flash = {
        .r = 1.0F, .g = 1.0F, .b = 1.0F, .a = demo.flash / 0.45F};
    if (crossed(2.4F, 0.8F)) {
        level.world().get<CameraShake>(demo.camera).add(0.7F);
    }
    CaptionQueue& queue = level.world().resource<CaptionQueue>();
    if (crossed(3.0F, 0.4F)) {
        queue.show("Footsteps", "", CaptionDirection::Left, 1.5F);
    }
    if (crossed(3.0F, 1.9F)) {
        queue.show("Welcome, traveler.", "Elder", CaptionDirection::None, 2.0F);
    }
    std::string text;
    for (const teserra::scene::Caption& caption : queue.active()) {
        text += teserra::scene::formatCaption(caption) + "\n";
    }
    level.world().get<Text>(demo.captions).text = std::move(text);
}

// --- The options screen
// -----------------------------------------------------------------------------------------------

struct Builder {
    Scene& level;
    const Asset<Texture>& white;

    Entity rect(Entity parent, const UiRect& place) {
        const Entity entity = level.spawn();
        level.add<UiRect>(entity, place);
        if (!parent.isNull()) {
            teserra::scene::setParent(level.world(), entity, parent);
        }
        return entity;
    }
    Entity box(Entity parent, const UiRect& place, Color tint) {
        const Entity entity = rect(parent, place);
        level.add<SpriteRenderer>(entity, SpriteRenderer{.texture = white, .tint = tint});
        return entity;
    }
    Entity text(Entity parent, const UiRect& place, std::string words, f32 size, bool centered,
                Color color = kLight) {
        const Entity entity = rect(parent, place);
        level.add<Text>(entity, Text{.text = std::move(words),
                                     .size = size,
                                     .color = color,
                                     .align = centered ? TextAlign::Center : TextAlign::Left,
                                     .pivot = {centered ? 0.5F : 0.0F, 0.5F}});
        return entity;
    }
};

// The y of a row, from the top of the panel.
f32 rowY(usize index) {
    return -(44.0F + (static_cast<f32>(index) * kRowHeight));
}

Row& addRow(Builder& build, Demo& demo, Entity panel, Row row) {
    const f32 y = rowY(demo.rows.size());
    row.label = build.text(panel, UiRect::anchored({0.0F, 1.0F}, {14.0F, y}, {220.0F, 22.0F}), row.name,
                           17.0F, false);
    build.level.world().get<UiRect>(row.label).layer = 1;
    const Color track{.r = 0.2F, .g = 0.22F, .b = 0.3F, .a = 1.0F};
    const UiRect place =
        UiRect::anchored({1.0F, 1.0F}, {-14.0F, y}, {row.kind == Kind::Slider ? 140.0F : 84.0F, 20.0F});
    row.control = build.box(panel, place, track);
    build.level.world().get<UiRect>(row.control).layer = 1;
    if (row.kind == Kind::Slider) {
        // A dark track, so the orange fill stands out.
        build.level.add<UiButton>(row.control,
                                  UiButton{.normal = {.r = 0.1F, .g = 0.12F, .b = 0.2F, .a = 1.0F},
                                           .hovered = {.r = 0.16F, .g = 0.19F, .b = 0.3F, .a = 1.0F},
                                           .pressed = {.r = 0.07F, .g = 0.08F, .b = 0.14F, .a = 1.0F},
                                           .focused = {.r = 0.25F, .g = 0.28F, .b = 0.45F, .a = 1.0F}});
    } else {
        build.level.add<UiButton>(row.control);
    }
    if (row.kind == Kind::Slider) {
        build.level.add<UiSlider>(row.control, UiSlider{.value = 0.5F, .step = 0.05F});
    } else if (row.kind == Kind::Toggle) {
        build.level.add<UiToggle>(row.control);
        row.words = build.text(row.control, UiRect::filled(), "", 16.0F, true, kDark);
    } else {
        row.words = build.text(row.control, UiRect::filled(), "", 14.0F, true, kDark);
    }
    demo.rows.push_back(std::move(row));
    return demo.rows.back();
}

Entity addButton(Builder& build, Entity panel, Vec2 position, Vec2 size, std::string words) {
    const Entity button = build.box(panel, UiRect::anchored({0.0F, 0.0F}, position, size),
                                    {.r = 0.28F, .g = 0.3F, .b = 0.42F, .a = 1.0F});
    build.level.world().get<UiRect>(button).layer = 1;
    build.level.add<UiButton>(button);
    build.text(button, UiRect::filled(), std::move(words), 15.0F, true, kDark);
    return button;
}

void buildOptions(Scene& level, Demo& demo, App& app, const Asset<Texture>& white) {
    AccessibilitySettings& settings = app.accessibility();
    Builder build{level, white};
    const f32 height = 44.0F + (9.0F * kRowHeight) + 38.0F;
    UiRect place = UiRect::anchored({1.0F, 1.0F}, {-12.0F, -12.0F}, {kPanelWidth, height});
    place.blocksInput = true;
    const Entity panel = build.box({}, place, {.r = 0.04F, .g = 0.05F, .b = 0.09F, .a = 0.92F});
    const Entity title =
        build.text(panel, UiRect::anchored({0.5F, 1.0F}, {0.0F, -8.0F}, {kPanelWidth, 28.0F}),
                   "Accessibility", 22.0F, true);
    level.world().get<UiRect>(title).layer = 1;
    addRow(build, demo, panel, {.kind = Kind::Slider, .name = "Camera shake", .number = &settings.shake});
    addRow(build, demo, panel, {.kind = Kind::Slider, .name = "Flashes", .number = &settings.flash});
    addRow(build, demo, panel, {.kind = Kind::Slider, .name = "Particles", .number = &settings.particles});
    addRow(build, demo, panel, {.kind = Kind::Toggle, .name = "Lens effects", .flag = &settings.lensEffects});
    addRow(build, demo, panel, {.kind = Kind::Toggle, .name = "Captions", .flag = &settings.captions});
    addRow(build, demo, panel,
           {.kind = Kind::Slider, .name = "UI size", .number = &settings.uiScale, .low = 0.5F, .high = 2.0F});
    addRow(build, demo, panel, {.kind = Kind::Cycle, .name = "Color vision", .choice = &settings.colorblind});
    addRow(build, demo, panel,
           {.kind = Kind::Slider, .name = "Correction", .number = &settings.colorblindStrength});
    addRow(build, demo, panel,
           {.kind = Kind::Toggle, .name = "High contrast", .flag = &settings.highContrast});
    demo.reducedButton = addButton(build, panel, {14.0F, 10.0F}, {180.0F, 26.0F}, "Reduced motion");
    demo.defaultsButton = addButton(build, panel, {206.0F, 10.0F}, {180.0F, 26.0F}, "Defaults");
    // Each widget starts at what the setting is now; the saved choices come in when run() starts, and the
    // sync below moves the widgets then.
    for (Row& row : demo.rows) {
        if (row.kind == Kind::Slider) {
            row.lastWidget = std::clamp((*row.number - row.low) / (row.high - row.low), 0.0F, 1.0F);
            level.world().get<UiSlider>(row.control).value = row.lastWidget;
        } else if (row.kind == Kind::Toggle) {
            row.lastOn = *row.flag;
            level.world().get<UiToggle>(row.control).on = row.lastOn;
        }
    }
}

// The words of a row.
std::string describe(const Row& row) {
    switch (row.kind) {
        case Kind::Slider:
            return std::format("{}  {:.0f}%", row.name, *row.number * 100.0F);
        case Kind::Toggle:
            return std::format("{}  {}", row.name, *row.flag ? "on" : "off");
        case Kind::Cycle:
            return row.name;
    }
    return row.name;
}

// Moves the settings and the widgets together: what the player changed in a widget goes into the setting, and
// a setting that changed elsewhere (a preset, the saved file, the console) goes into the widget.
void syncRows(Scene& level, Demo& demo) {
    for (Row& row : demo.rows) {
        if (row.kind == Kind::Slider) {
            UiSlider& slider = level.world().get<UiSlider>(row.control);
            const f32 shown = std::clamp((*row.number - row.low) / (row.high - row.low), 0.0F, 1.0F);
            if (std::abs(slider.value - row.lastWidget) > kEpsilon) {
                *row.number = row.low + (slider.value * (row.high - row.low));
            } else if (std::abs(shown - slider.value) > kEpsilon) {
                slider.value = shown;
            }
            row.lastWidget = slider.value;
        } else if (row.kind == Kind::Toggle) {
            UiToggle& toggle = level.world().get<UiToggle>(row.control);
            if (toggle.on != row.lastOn) {
                *row.flag = toggle.on;
            } else if (*row.flag != toggle.on) {
                toggle.on = *row.flag;
            }
            row.lastOn = toggle.on;
        }
        level.world().get<Text>(row.label).text = describe(row);
        if (row.kind == Kind::Cycle) {
            const auto mode = static_cast<usize>(std::clamp(*row.choice, 0, 3));
            level.world().get<Text>(row.words).text = std::string(kColorblindNames[mode]);
        } else if (row.kind == Kind::Toggle) {
            level.world().get<Text>(row.words).text = *row.flag ? "on" : "off";
        }
    }
}

// What a click does: the colour vision button goes to the next mode, the two presets set the settings.
void handleClicks(Scene& level, Demo& demo, AccessibilitySettings& settings,
                  teserra::ecs::EventCursor& cursor) {
    level.world().resource<teserra::ecs::Events<teserra::scene::UiClicked>>().read(
        cursor, [&](const teserra::scene::UiClicked& click) {
            if (click.entity == demo.reducedButton) {
                const AccessibilitySettings preset = AccessibilitySettings::reducedMotion();
                settings.shake = preset.shake;
                settings.flash = preset.flash;
                settings.lensEffects = preset.lensEffects;
                settings.particles = preset.particles;
            } else if (click.entity == demo.defaultsButton) {
                settings = AccessibilitySettings{};
            }
            for (Row& row : demo.rows) {
                if (click.entity == row.control && row.kind == Kind::Cycle) {
                    *row.choice = (*row.choice + 1) % static_cast<i32>(kColorblindNames.size());
                }
            }
        });
}

// --- The autoplay
// -----------------------------------------------------------------------------------------------

// Does what a player would with the mouse: moves a slider, flips a toggle, and checks that the settings
// followed. A setting that did not follow fails the run.
void autoplay(Scene& level, Demo& demo, AccessibilitySettings& settings) {
    const auto check = [&](bool ok, std::string_view what) {
        if (!ok) {
            TESERRA_LOG_ERROR(LogCategory::App, "The autoplay found a setting that did not follow: {}", what);
            demo.failed = true;
        }
    };
    switch (demo.frame) {
        case 20:
            level.world().get<UiSlider>(demo.rows[0].control).value = 0.25F;
            level.world().get<UiToggle>(demo.rows[3].control).on = false;
            level.world().get<UiToggle>(demo.rows[4].control).on = true;
            level.world().get<UiSlider>(demo.rows[5].control).value = 1.0F;
            level.world().get<UiToggle>(demo.rows[8].control).on = true;
            break;
        case 40:
            check(std::abs(settings.shake - 0.25F) < 0.01F, "shake");
            check(!settings.lensEffects, "lens effects");
            check(settings.captions, "captions");
            check(std::abs(settings.uiScale - 2.0F) < 0.01F, "ui size");
            check(settings.highContrast, "high contrast");
            // A setting changed elsewhere moves its widget.
            settings.particles = 0.6F;
            break;
        case 60:
            check(std::abs(level.world().get<UiSlider>(demo.rows[2].control).value - 0.6F) < 0.01F,
                  "the particles slider");
            settings = AccessibilitySettings::reducedMotion();
            break;
        case 80:
            check(level.world().get<UiSlider>(demo.rows[0].control).value < 0.01F, "the shake slider");
            check(level.world().get<UiToggle>(demo.rows[3].control).on == false, "the lens toggle");
            settings = AccessibilitySettings{};
            break;
        case 100:
            check(level.world().get<UiToggle>(demo.rows[3].control).on, "the lens toggle after defaults");
            check(!level.world().get<UiToggle>(demo.rows[8].control).on,
                  "the contrast toggle after defaults");
            check(std::abs(level.world().get<UiSlider>(demo.rows[5].control).value - (0.5F / 1.5F)) < 0.01F,
                  "the size slider after defaults");
            break;
        default:
            break;
    }
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    Demo demo;
    for (int i = 1; i < argc; ++i) {
        demo.autoplay = demo.autoplay || std::string_view(argv[i]) == "--autoplay";
    }
    // The choices of the player stay in the user's folder; the smoke run leaves nothing behind.
    App app{{.title = "Teserra: accessibility",
             .windowSize = {1280, 720},
             .userDataName = demo.autoplay ? "" : "Accessibility",
             .consoleConfigFile = demo.autoplay ? "" : std::string(kConfigFile),
             .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    const std::vector<std::byte> texels = softDot(32);
    const Asset<Texture> white = whiteTexture(app);
    const Asset<Texture> dot = app.assets().load<Texture>("accessibility://dot", [&] {
        return Texture::create(app.device(), {32, 32}, texels, teserra::rhi::Format::Rgba8Srgb, "Dot");
    });
    if (!white.isLoaded() || !dot.isLoaded()) {
        return 1;
    }
    Scene& level = app.scenes().create("accessibility");
    buildStage(level, demo, white, dot);
    buildOptions(level, demo, app, white);
    // Starts at the keyboard's first stop, so Enter and the arrows work without the mouse.
    level.world().resource<UiFocus>().focused = demo.rows.front().control;
    teserra::ecs::EventCursor clicks{};

    const int exitCode = app.run(level, {.update = [&](App& running, f32 seconds) {
                                     ++demo.frame;
                                     if (running.input().wasPressed(Key::Escape)) {
                                         running.quit();
                                     }
                                     AccessibilitySettings& settings = running.accessibility();
                                     handleClicks(level, demo, settings, clicks);
                                     syncRows(level, demo);
                                     if (demo.autoplay) {
                                         autoplay(level, demo, settings);
                                     }
                                     playStage(level, demo, seconds);
                                 }});
    log::flush();
    return demo.failed ? 1 : exitCode;
}
