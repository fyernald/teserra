#include "art.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace lantern {

using namespace teserra::prelude;
namespace renderer = teserra::renderer;
namespace scene = teserra::scene;
namespace assets = teserra::assets;
namespace audio = teserra::audio;

namespace {

constexpr u32 kSize = 32; // texels per side of every sprite image

struct Rgba {
    f32 r = 0.0F;
    f32 g = 0.0F;
    f32 b = 0.0F;
    f32 a = 0.0F;
};

// An image of kSize x kSize texels from `paint(x, y)` with x and y in [-1, 1] (y up), as sRGB bytes.
std::vector<std::byte> paint(const std::function<Rgba(f32 x, f32 y)>& shader) {
    std::vector<std::byte> texels(usize{kSize} * kSize * 4);
    const auto toByte = [](f32 value) {
        return static_cast<std::byte>(static_cast<u8>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F)));
    };
    for (u32 row = 0; row < kSize; ++row) {
        for (u32 column = 0; column < kSize; ++column) {
            const f32 x = ((static_cast<f32>(column) + 0.5F) / kSize * 2.0F) - 1.0F;
            const f32 y = 1.0F - ((static_cast<f32>(row) + 0.5F) / kSize * 2.0F);
            const Rgba color = shader(x, y);
            std::byte* out = &texels[((usize{row} * kSize) + column) * 4];
            out[0] = toByte(color.r);
            out[1] = toByte(color.g);
            out[2] = toByte(color.b);
            out[3] = toByte(color.a);
        }
    }
    return texels;
}

constexpr u32 kFrames = 4; // frames in an animation strip

// kFrames images of kSize x kSize side by side, from `shader(x, y, phase)` with phase in [0, 1) by frame.
std::vector<std::byte> paintStrip(const std::function<Rgba(f32 x, f32 y, f32 phase)>& shader) {
    const u32 width = kSize * kFrames;
    std::vector<std::byte> texels(usize{width} * kSize * 4);
    const auto toByte = [](f32 value) {
        return static_cast<std::byte>(static_cast<u8>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F)));
    };
    for (u32 row = 0; row < kSize; ++row) {
        for (u32 column = 0; column < width; ++column) {
            const u32 frame = column / kSize; // which image of the strip
            const f32 phase = static_cast<f32>(frame) / static_cast<f32>(kFrames);
            const f32 x = ((static_cast<f32>(column % kSize) + 0.5F) / kSize * 2.0F) - 1.0F;
            const f32 y = 1.0F - ((static_cast<f32>(row) + 0.5F) / kSize * 2.0F);
            const Rgba color = shader(x, y, phase);
            std::byte* out = &texels[((usize{row} * width) + column) * 4];
            out[0] = toByte(color.r);
            out[1] = toByte(color.g);
            out[2] = toByte(color.b);
            out[3] = toByte(color.a);
        }
    }
    return texels;
}

constexpr f32 kTau = 6.2831853F;

f32 smoothEdge(f32 distance, f32 radius) {
    return std::clamp((radius - distance) * 12.0F, 0.0F, 1.0F);
}

// The lantern bearer: a pale hooded figure seen from above, ringed in gold, the lantern burning at its
// center.
Rgba bearer(f32 x, f32 y, f32 phase = 0.0F) {
    const f32 d = std::sqrt((x * x) + (y * y));
    const f32 body = smoothEdge(d, 0.8F);
    const f32 ring = smoothEdge(std::abs(d - 0.68F), 0.08F);
    const f32 flame = std::max(0.0F, 1.0F - (d / (0.4F * (1.0F + (0.18F * std::sin(phase * kTau))))));
    return {.r = 0.75F + (0.25F * std::max(ring, flame)),
            .g = 0.7F + (0.2F * flame) - (0.05F * ring),
            .b = 0.8F - (0.5F * std::max(ring, flame)),
            .a = body};
}

// A soft round glow for the lantern's light, brightest at the center.
Rgba glow(f32 x, f32 y) {
    const f32 falloff = std::max(0.0F, 1.0F - std::sqrt((x * x) + (y * y)));
    return {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = falloff * falloff};
}

// A shade: a dark wisp with two pale eyes; brutes are larger and redder.
Rgba shade(f32 x, f32 y, bool brute, f32 phase = 0.0F) {
    const f32 wobble = 0.08F * std::sin((std::atan2(y, x) * 5.0F) + (phase * kTau));
    const f32 d = std::sqrt((x * x) + (y * y));
    const f32 body = smoothEdge(d, 0.7F + wobble);
    const f32 eyeLeft =
        smoothEdge(std::sqrt(((x + 0.25F) * (x + 0.25F)) + ((y - 0.15F) * (y - 0.15F))), 0.12F);
    const f32 eyeRight =
        smoothEdge(std::sqrt(((x - 0.25F) * (x - 0.25F)) + ((y - 0.15F) * (y - 0.15F))), 0.12F);
    const f32 eyes = std::max(eyeLeft, eyeRight);
    const Rgba skin =
        brute ? Rgba{.r = 0.45F, .g = 0.1F, .b = 0.15F} : Rgba{.r = 0.18F, .g = 0.12F, .b = 0.3F};
    return {
        .r = skin.r + (0.8F * eyes), .g = skin.g + (0.85F * eyes), .b = skin.b + (0.6F * eyes), .a = body};
}

// A swift wisp: a pale teardrop trailing downward, with dark eyes.
Rgba wisp(f32 x, f32 y, f32 phase = 0.0F) {
    x -= 0.12F * std::sin(phase * kTau) * std::max(0.0F, 0.15F - y); // the tail sways
    const f32 stretched =
        std::sqrt((x * x * 2.2F) + ((y - 0.15F) * (y - 0.15F) * (y < 0.15F ? 0.35F : 1.0F)));
    const f32 body = smoothEdge(stretched, 0.6F);
    const f32 eyeLeft =
        smoothEdge(std::sqrt(((x + 0.15F) * (x + 0.15F)) + ((y - 0.25F) * (y - 0.25F))), 0.08F);
    const f32 eyeRight =
        smoothEdge(std::sqrt(((x - 0.15F) * (x - 0.15F)) + ((y - 0.25F) * (y - 0.25F))), 0.08F);
    const f32 eyes = std::max(eyeLeft, eyeRight);
    return {
        .r = 0.6F - (0.5F * eyes), .g = 0.85F - (0.7F * eyes), .b = 0.95F - (0.7F * eyes), .a = body * 0.9F};
}

// The Shade Lord: a large spiked darkness with burning red eyes and a pale crown of points.
Rgba lord(f32 x, f32 y) {
    const f32 angle = std::atan2(y, x);
    const f32 d = std::sqrt((x * x) + (y * y));
    const f32 spikes = 0.12F * std::max(0.0F, std::sin(angle * 9.0F));
    const f32 body = smoothEdge(d, 0.72F + spikes);
    const f32 crown = y > 0.3F ? smoothEdge(std::abs(d - 0.62F), 0.05F) : 0.0F;
    const f32 eyeLeft =
        smoothEdge(std::sqrt(((x + 0.22F) * (x + 0.22F)) + ((y - 0.05F) * (y - 0.05F))), 0.1F);
    const f32 eyeRight =
        smoothEdge(std::sqrt(((x - 0.22F) * (x - 0.22F)) + ((y - 0.05F) * (y - 0.05F))), 0.1F);
    const f32 eyes = std::max(eyeLeft, eyeRight);
    return {.r = 0.12F + (0.88F * eyes) + (0.7F * crown),
            .g = 0.05F + (0.15F * eyes) + (0.65F * crown),
            .b = 0.18F + (0.05F * eyes) + (0.4F * crown),
            .a = body};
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

// An XP spark: a small cyan diamond.
Rgba spark(f32 x, f32 y, f32 phase = 0.0F) {
    const f32 diamond = std::abs(x) + std::abs(y);
    const f32 alpha = smoothEdge(diamond, 0.7F * (0.8F + (0.2F * std::cos(phase * kTau))));
    return {.r = 0.4F, .g = 0.95F, .b = 1.0F - (0.3F * diamond), .a = alpha};
}

// Two ground tiles side by side (64 x 32): mossy stone and darker stone, with a little speckle.
std::vector<std::byte> groundTiles() {
    std::vector<std::byte> texels(usize{kSize} * 2 * kSize * 4);
    u32 seed = 99;
    for (u32 row = 0; row < kSize; ++row) {
        for (u32 column = 0; column < kSize * 2; ++column) {
            seed = (seed * 1103515245U) + 12345U;
            const f32 noise = static_cast<f32>((seed >> 16U) & 0xFFU) / 255.0F;
            const bool dark = column >= kSize;
            const bool seam = (row % kSize == 0) || (column % kSize == 0);
            f32 value = (dark ? 0.045F : 0.075F) + (noise * 0.03F) - (seam ? 0.04F : 0.0F);
            std::byte* out = &texels[((usize{row} * kSize * 2) + column) * 4];
            out[0] = static_cast<std::byte>(static_cast<u8>(value * 255.0F));
            value += dark ? 0.0F : 0.02F;
            out[1] = static_cast<std::byte>(static_cast<u8>(value * 255.0F));
            out[2] = static_cast<std::byte>(static_cast<u8>((value + 0.02F) * 255.0F));
            out[3] = std::byte{255};
        }
    }
    return texels;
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
    assets::AssetRegistry& registry = app.assets();
    teserra::rhi::Device& device = app.device();
    const auto texture = [&](const std::string& name, const std::function<Rgba(f32, f32)>& shader) {
        const std::vector<std::byte> texels = paint(shader);
        return registry.load<Texture>("lantern://" + name, [&] {
            return Texture::create(device, {kSize, kSize}, texels, teserra::rhi::Format::Rgba8Srgb, name);
        });
    };
    art.bearer = texture("bearer", [](f32 x, f32 y) { return bearer(x, y); });
    art.shade = texture("shade", [](f32 x, f32 y) { return shade(x, y, false); });
    art.brute = texture("brute", [](f32 x, f32 y) { return shade(x, y, true); });
    art.wisp = texture("wisp", [](f32 x, f32 y) { return wisp(x, y); });
    art.lord = texture("lord", lord);
    art.bolt = texture("bolt", bolt);
    art.spark = texture("spark", [](f32 x, f32 y) { return spark(x, y); });
    const auto strip = [&](const std::string& name, const std::function<Rgba(f32, f32, f32)>& shader) {
        const std::vector<std::byte> texels = paintStrip(shader);
        const Asset<Texture> stripTexture = registry.load<Texture>("lantern://" + name, [&] {
            return Texture::create(device, {kSize * kFrames, kSize}, texels, teserra::rhi::Format::Rgba8Srgb,
                                   name);
        });
        return registry.load<SpriteSheet>("lantern://" + name + ".sheet", [&] {
            return SpriteSheet::grid(stripTexture, {.cellSize = {kSize, kSize}, .count = kFrames});
        });
    };
    art.shadeFrames =
        strip("shade-frames", [](f32 x, f32 y, f32 phase) { return shade(x, y, false, phase); });
    art.bruteFrames = strip("brute-frames", [](f32 x, f32 y, f32 phase) { return shade(x, y, true, phase); });
    art.wispFrames = strip("wisp-frames", [](f32 x, f32 y, f32 phase) { return wisp(x, y, phase); });
    art.bearerFrames = strip("bearer-frames", [](f32 x, f32 y, f32 phase) { return bearer(x, y, phase); });
    art.sparkFrames = strip("spark-frames", [](f32 x, f32 y, f32 phase) { return spark(x, y, phase); });
    art.glow = texture("glow", glow);
    art.ember = texture("ember", ember);
    art.ring = texture("ring", ring);

    const std::vector<std::byte> tiles = groundTiles();
    const Asset<Texture> groundTexture = registry.load<Texture>("lantern://ground", [&] {
        return Texture::create(device, {kSize * 2, kSize}, tiles, teserra::rhi::Format::Rgba8Srgb, "Ground");
    });
    art.ground = registry.load<Tileset>("lantern://ground-tiles", [&] {
        return Tileset::grid(groundTexture, {.cellSize = {kSize, kSize}, .count = 2});
    });

    const auto sound = [&](const std::string& name, const std::vector<f32>& samples) {
        return registry.load<AudioClip>("lantern://" + name,
                                        [&] { return AudioClip::create(22'050, 1, samples); });
    };
    art.shoot = sound("shoot", tone(0.08F, 880.0F, 440.0F, 0.08F, true));
    art.hit = sound("hit", tone(0.1F, 300.0F, 120.0F, 0.15F, true));
    art.pickup = sound("pickup", tone(0.07F, 1200.0F, 1800.0F, 0.1F, false));
    art.levelUp = sound("level-up", tone(0.4F, 440.0F, 1320.0F, 0.2F, false));
    art.hurt = sound("hurt", tone(0.25F, 260.0F, 60.0F, 0.25F, true));
    art.pulse = sound("pulse", tone(0.35F, 220.0F, 660.0F, 0.15F, false));
    art.music = sound("music", musicLoop());
    art.lordRoar = sound("lord-roar", tone(1.2F, 110.0F, 55.0F, 0.3F, true));
    return art.bearer.isLoaded() && art.shade.isLoaded() && art.brute.isLoaded() && art.wisp.isLoaded() &&
           art.lord.isLoaded() && art.bolt.isLoaded() && art.spark.isLoaded() && art.shadeFrames.isLoaded() &&
           art.bruteFrames.isLoaded() && art.wispFrames.isLoaded() && art.bearerFrames.isLoaded() &&
           art.sparkFrames.isLoaded() && art.glow.isLoaded() && art.ember.isLoaded() && art.ring.isLoaded() &&
           art.ground.isLoaded() && art.shoot.isLoaded() && art.hit.isLoaded() && art.pickup.isLoaded() &&
           art.levelUp.isLoaded() && art.hurt.isLoaded() && art.pulse.isLoaded() && art.lordRoar.isLoaded() &&
           art.music.isLoaded();
}

} // namespace lantern
