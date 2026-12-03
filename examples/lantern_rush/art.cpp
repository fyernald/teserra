#include "art.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace lantern {

using namespace teserra::prelude;
namespace renderer = teserra::renderer;
namespace scene = teserra::scene;
namespace assets = teserra::assets;
namespace audio = teserra::audio;

namespace {

struct Rgba {
    f32 r = 0.0F;
    f32 g = 0.0F;
    f32 b = 0.0F;
    f32 a = 0.0F;
};

// An image of size x size texels from `shader(x, y)` with x and y in [-1, 1] (y up), as sRGB bytes. The light
// effects are drawn large on screen with nearest filtering, so they are painted at their own resolutions.
std::vector<std::byte> paint(u32 size, const std::function<Rgba(f32 x, f32 y)>& shader) {
    std::vector<std::byte> texels(usize{size} * size * 4);
    const auto toByte = [](f32 value) {
        return static_cast<std::byte>(static_cast<u8>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F)));
    };
    for (u32 row = 0; row < size; ++row) {
        for (u32 column = 0; column < size; ++column) {
            const f32 x = ((static_cast<f32>(column) + 0.5F) / static_cast<f32>(size) * 2.0F) - 1.0F;
            const f32 y = 1.0F - ((static_cast<f32>(row) + 0.5F) / static_cast<f32>(size) * 2.0F);
            const Rgba color = shader(x, y);
            std::byte* out = &texels[((usize{row} * size) + column) * 4];
            out[0] = toByte(color.r);
            out[1] = toByte(color.g);
            out[2] = toByte(color.b);
            out[3] = toByte(color.a);
        }
    }
    return texels;
}

f32 smoothEdge(f32 distance, f32 radius) {
    return std::clamp((radius - distance) * 12.0F, 0.0F, 1.0F);
}

// A soft round glow for the lantern's light, brightest at the center.
Rgba glow(f32 x, f32 y) {
    const f32 falloff = std::max(0.0F, 1.0F - std::sqrt((x * x) + (y * y)));
    return {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = falloff * falloff};
}

// A bolt of lantern light: a bright core with a soft halo.
Rgba bolt(f32 x, f32 y) {
    const f32 d = std::sqrt((x * x) + (y * y));
    const f32 core = smoothEdge(d, 0.35F);
    const f32 halo = std::max(0.0F, 1.0F - d) * 0.6F;
    return {
        .r = 1.0F, .g = 0.85F + (0.15F * core), .b = 0.4F + (0.5F * core), .a = std::max(core, halo * halo)};
}

// An ember: a hot orange core fading to red.
Rgba ember(f32 x, f32 y) {
    const f32 d = std::sqrt((x * x) + (y * y));
    const f32 core = std::max(0.0F, 1.0F - (d / 0.8F));
    return {.r = 1.0F, .g = 0.35F + (0.55F * core), .b = 0.1F + (0.3F * core * core), .a = core};
}

// A thin bright ring for the light pulse, drawn scaled to its radius.
Rgba ring(f32 x, f32 y) {
    const f32 d = std::sqrt((x * x) + (y * y));
    const f32 band = std::max(0.0F, 1.0F - (std::abs(d - 0.92F) / 0.08F));
    return {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = band};
}

// A chiptune blip: a tone gliding from `from` to `to` Hz with a fast decay.
std::vector<f32> tone(f32 seconds, f32 from, f32 to, f32 volume, bool square) {
    constexpr u32 kRate = 22'050;
    const auto count = static_cast<usize>(seconds * kRate);
    std::vector<f32> samples(count);
    f32 phase = 0.0F;
    for (usize i = 0; i < count; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(count);
        phase += (from + ((to - from) * t)) / kRate;
        phase -= std::floor(phase);
        const f32 wave = square ? (phase < 0.5F ? 1.0F : -1.0F) : std::sin(phase * 6.2831853F);
        samples[i] = volume * (1.0F - t) * (1.0F - t) * wave;
    }
    return samples;
}

// Notes one after another, `step` seconds apart, the last held for `last` seconds: a chime or a fanfare.
std::vector<f32> notes(std::initializer_list<f32> frequencies, f32 step, f32 last, f32 volume) {
    std::vector<f32> samples;
    usize index = 0;
    for (const f32 frequency : frequencies) {
        const bool held = ++index == frequencies.size();
        const std::vector<f32> note = tone(held ? last : step, frequency, frequency, volume, false);
        samples.insert(samples.end(), note.begin(), note.end());
    }
    return samples;
}

// An eight-second loop at 120 beats a minute: a plucked bass on the beat and a soft arpeggio in eighths, over
// four chords (A minor, F, C, G), all triangle waves so it sits under the effects.
std::vector<f32> musicLoop() {
    constexpr u32 kRate = 22'050;
    constexpr f32 kBeat = 0.5F;
    std::vector<f32> samples(static_cast<usize>(16.0F * kBeat * kRate), 0.0F);
    const auto note = [](int semitonesFromA4) {
        return 440.0F * std::pow(2.0F, static_cast<f32>(semitonesFromA4) / 12.0F);
    };
    const auto pluck = [&](f32 start, f32 length, f32 frequency, f32 volume) {
        const auto first = static_cast<usize>(start * kRate);
        const auto count = static_cast<usize>(length * kRate);
        f32 phase = 0.0F;
        for (usize i = 0; i < count && first + i < samples.size(); ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(count);
            phase += frequency / kRate;
            phase -= std::floor(phase);
            const f32 triangle = phase < 0.5F ? (4.0F * phase) - 1.0F : 3.0F - (4.0F * phase);
            const f32 attack = std::min(1.0F, static_cast<f32>(i) / (0.01F * kRate));
            samples[first + i] += volume * attack * (1.0F - t) * (1.0F - t) * triangle;
        }
    };
    // Chord roots below A4 and the arpeggio's three notes, per bar of four beats.
    const std::array<int, 4> roots{-24, -28, -21, -26}; // A2, F2, C3, G2
    const std::array<std::array<int, 3>, 4> chords{
        {{0, 3, 7}, {-4, 0, 3}, {3, 7, 10}, {-2, 2, 5}}}; // Am F C G
    for (usize bar = 0; bar < 4; ++bar) {
        const f32 barStart = static_cast<f32>(bar) * 4.0F * kBeat;
        for (int beat = 0; beat < 4; ++beat) {
            pluck(barStart + (static_cast<f32>(beat) * kBeat), kBeat * 0.9F, note(roots[bar]), 0.22F);
        }
        for (int eighth = 0; eighth < 8; ++eighth) {
            const int step = eighth % 4 == 3 ? 1 : eighth % 4; // up and back: 0 1 2 1
            pluck(barStart + (static_cast<f32>(eighth) * kBeat * 0.5F), kBeat * 0.45F,
                  note(chords[bar][static_cast<usize>(step)]), 0.07F);
        }
    }
    return samples;
}

} // namespace

bool loadArt(App& app, Art& art) {
    const auto started = std::chrono::steady_clock::now();
    assets::AssetRegistry& registry = app.assets();
    teserra::rhi::Device& device = app.device();

    // The bearer: one clip per pose and facing.
    constexpr std::array<std::string_view, kPoseCount> kPoses{"idle", "walk", "hurt", "death"};
    constexpr std::array<std::string_view, kFacingCount> kFacings{"down", "left", "right", "up"};
    const auto clip = [&](std::string_view name) {
        return registry.load<renderer::AnimationClip>(std::format("assets://sprites/{}.anim.json", name));
    };
    for (usize pose = 0; pose < kPoseCount; ++pose) {
        for (usize facing = 0; facing < kFacingCount; ++facing) {
            art.bearer[pose][facing] = clip(std::format("bearer_{}_{}", kPoses[pose], kFacings[facing]));
        }
    }
    art.shade = clip("shade");
    art.brute = clip("brute");
    art.wisp = clip("wisp");
    art.lord = clip("lord");
    art.coin = clip("coin");

    // The UI's pieces and the upgrades' icons, in the order of Upgrade.
    const auto ui = [&](std::string_view name) {
        return registry.load<Texture>(std::format("assets://ui/{}.png", name));
    };
    art.panel = ui("panel");
    art.button = ui("button");
    art.buttonSelected = ui("button_selected");
    art.pause = ui("pause");
    art.pauseSelected = ui("pause_selected");
    constexpr std::array<std::string_view, 9> kIcons{"icon_damage", "icon_fire_rate", "icon_bolt",
                                                     "icon_speed",  "",               "icon_bolt",
                                                     "icon_vigor",  "icon_embers",    "icon_pulse"};
    for (usize i = 0; i < kIcons.size(); ++i) {
        if (!kIcons[i].empty()) {
            art.icons[i] = ui(kIcons[i]);
        }
    }
    // Reach picks up coins: the coin of the monster sheet (cell 16).
    const auto monsters = registry.load<renderer::SpriteSheet>("assets://sprites/monsters.sheet.json");
    if (monsters.isLoaded()) {
        art.icons[4] = monsters.get().texture();
        art.iconUvs[4] = monsters.get().uv(16);
    }

    const auto floor = registry.load<Texture>("assets://tiles/floor.png");
    art.ground = registry.load<Tileset>(
        "lantern://floor-tiles", [&] { return Tileset::grid(floor, {.cellSize = {16, 16}, .count = 4}); });

    // The light effects, in code.
    const auto effect = [&](const std::string& name, u32 size, const std::function<Rgba(f32, f32)>& shader) {
        return registry.load<Texture>("lantern://" + name, [&] {
            return Texture::create(device, {size, size}, paint(size, shader), teserra::rhi::Format::Rgba8Srgb,
                                   name);
        });
    };
    art.bolt = effect("bolt", 32, bolt);
    art.glow = effect("glow", 256, glow);
    art.ember = effect("ember", 64, ember);
    art.ring = effect("ring", 256, ring);
    art.white = effect("white", 4, [](f32, f32) { return Rgba{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}; });

    const auto soundFile = [&](std::string_view name) {
        return registry.load<AudioClip>(std::format("assets://sounds/{}.wav", name));
    };
    art.shoot = soundFile("shoot");
    art.hit = soundFile("hit");
    art.pickup = soundFile("pickup");
    art.levelUp = soundFile("level_up");
    art.hurt = soundFile("hurt");
    art.pulse = soundFile("pulse");
    const auto sound = [&](const std::string& name, const std::vector<f32>& samples) {
        return registry.load<AudioClip>("lantern://" + name,
                                        [&] { return AudioClip::create(22'050, 1, samples); });
    };
    art.music = sound("music", musicLoop());
    art.rareOffer = sound("rare-offer", notes({660.0F, 990.0F}, 0.12F, 0.35F, 0.25F));
    art.epicOffer = sound("epic-offer", notes({523.25F, 659.25F, 783.99F, 1046.5F}, 0.11F, 0.8F, 0.3F));
    art.lordRoar = sound("lord-roar", tone(1.2F, 110.0F, 55.0F, 0.3F, true));

    bool loaded = art.shade.isLoaded() && art.brute.isLoaded() && art.wisp.isLoaded() &&
                  art.lord.isLoaded() && art.coin.isLoaded() && art.ground.isLoaded() &&
                  art.bolt.isLoaded() && art.glow.isLoaded() && art.ember.isLoaded() && art.ring.isLoaded() &&
                  art.white.isLoaded() && floor.isLoaded();
    for (const Art::Image* each : {&art.panel, &art.button, &art.buttonSelected, &art.pause, &art.pauseSelected}) {
        loaded = loaded && each->isLoaded();
    }
    loaded = loaded && std::ranges::all_of(art.icons, [](const Art::Image& icon) { return icon.isLoaded(); });
    for (const auto& pose : art.bearer) {
        loaded = loaded && std::ranges::all_of(pose, [](const Art::Clip& c) { return c.isLoaded(); });
    }
    for (const Art::Sound* each : {&art.shoot, &art.hit, &art.pickup, &art.levelUp, &art.hurt, &art.pulse,
                                   &art.lordRoar, &art.music, &art.rareOffer, &art.epicOffer}) {
        loaded = loaded && each->isLoaded();
    }
    const std::chrono::duration<f64, std::milli> elapsed = std::chrono::steady_clock::now() - started;
    TESERRA_LOG_INFO(LogCategory::App, "Lantern Rush: art and sounds loaded in {:.1f} ms", elapsed.count());
    return loaded;
}

} // namespace lantern
