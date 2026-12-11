#include "art.hpp"

#include <teserra/scene/tiled.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <initializer_list>
#include <optional>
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

constexpr u32 kGlowTexels = 16;
/// The Goblin Chief's pool of dark, large on screen: fine enough that its bands stay round.
constexpr u32 kShadeTexels = 192;
constexpr u32 kCardGlowTexels = 64;
constexpr u32 kRingTexels = 128;

// The effects are pixel art (#468): flat bands with an ordered dither between them, never a gradient.
// The 4 x 4 Bayer threshold of the texel at (x, y), in [0, 1).
f32 dither(f32 x, f32 y, u32 size) {
    constexpr std::array<u8, 16> kBayer{0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    const auto texel = [size](f32 at) {
        return static_cast<u32>(std::max(0.0F, (at + 1.0F) * 0.5F * static_cast<f32>(size)));
    };
    return (static_cast<f32>(kBayer[((texel(y) % 4) * 4) + (texel(x) % 4)]) + 0.5F) / 16.0F;
}

// A round glow in three bands, brightest at the center.
Rgba glow(f32 x, f32 y, u32 size) {
    const f32 falloff = std::clamp((1.0F - std::sqrt((x * x) + (y * y))) * 1.6F, 0.0F, 1.0F);
    const f32 band = std::floor((falloff * 3.0F) + dither(x, y, size)) / 3.0F;
    return {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = std::min(band, 1.0F)};
}

// The shockwave's ring, drawn scaled to its radius: a hard rim and two dithered bands trailing inward.
Rgba ring(f32 x, f32 y) {
    const f32 d = std::sqrt((x * x) + (y * y));
    f32 alpha = 0.0F;
    if (d > 0.93F && d <= 1.0F) {
        alpha = 1.0F;
    } else if (d > 0.86F && d <= 0.93F) {
        alpha = dither(x, y, kRingTexels) < 0.5F ? 0.8F : 0.0F;
    } else if (d > 0.76F && d <= 0.86F) {
        alpha = dither(x, y, kRingTexels) < 0.2F ? 0.7F : 0.0F;
    }
    return {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = alpha};
}

// The light behind an EPIC card (#491): twelve rays that thin out toward the rim, in dithered bands.
constexpr u32 kRaysTexels = 160;
Rgba rays(f32 x, f32 y) {
    const f32 d = std::sqrt((x * x) + (y * y));
    const f32 beam = std::clamp((std::cos(std::atan2(y, x) * 12.0F) - 0.3F) * 2.0F, 0.0F, 1.0F);
    const f32 fade = std::clamp((1.0F - d) * 1.5F, 0.0F, 1.0F);
    const f32 band = std::floor((beam * fade * 3.0F) + dither(x, y, kRaysTexels)) / 3.0F;
    return {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = std::min(band, 1.0F)};
}

constexpr u32 kZapTexels = 16;
constexpr u32 kAuraTexels = 96;

// A piece of lightning from the left edge to the right one, both at mid height so pieces join: a white core
// in a yellow halo, `flip` mirroring its jag.
Rgba zap(f32 x, f32 y, f32 flip) {
    constexpr f32 kTexel = 2.0F / static_cast<f32>(kZapTexels);
    const f32 up = x < -0.25F ? (x + 1.0F) / 0.75F : 1.0F - ((x + 0.25F) / 0.6F * 2.0F);
    const f32 center = flip * 0.4F * (x < 0.35F ? up : -1.0F + ((x - 0.35F) / 0.65F));
    const f32 away = std::abs(y - center);
    if (away < kTexel) {
        return {.r = 1.0F, .g = 1.0F, .b = 0.9F, .a = 1.0F};
    }
    return {.r = 1.0F, .g = 0.8F, .b = 0.2F, .a = away < 2.5F * kTexel ? 0.65F : 0.0F};
}

// The aura's circle: a hard rim, a broken ring inside it and a faint floor.
Rgba aura(f32 x, f32 y) {
    const f32 d = std::sqrt((x * x) + (y * y));
    f32 alpha = 0.0F;
    if (d > 0.96F && d <= 1.0F) {
        alpha = 1.0F;
    } else if (d > 0.89F && d <= 0.93F) {
        alpha = std::sin(std::atan2(y, x) * 18.0F) > 0.0F ? 0.8F : 0.0F;
    } else if (d <= 0.96F) {
        alpha = dither(x, y, kAuraTexels) < (0.25F * d * d) ? 0.6F : 0.06F;
    }
    return {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = alpha};
}

// A leaf on a slant: a pointed oval with a darker vein, in a few texels.
constexpr u32 kLeafTexels = 8;
Rgba leaf(f32 x, f32 y) {
    const f32 along = (x + y) * 0.7071F;
    const f32 across = (x - y) * 0.7071F;
    if (std::abs(across) > 0.55F * (1.0F - (along * along))) {
        return {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};
    }
    const f32 shade = std::abs(across) < 0.15F ? 0.6F : (across > 0.0F ? 1.0F : 0.82F);
    return {.r = shade, .g = shade, .b = shade, .a = 1.0F};
}

// Icons the art pack has none for, drawn as pixel art in code: 16 rows of 16 letters, each a color.
using PixelArt = std::array<std::string_view, 16>;
constexpr u32 kIconTexels = 64;

Rgba pixelArt(const PixelArt& rows, f32 x, f32 y) {
    const auto column = static_cast<usize>(std::clamp((x + 1.0F) * 8.0F, 0.0F, 15.0F));
    const auto row = static_cast<usize>(std::clamp((1.0F - y) * 8.0F, 0.0F, 15.0F));
    switch (rows[row][column]) {
        case 'k': // iron
            return {.r = 0.2F, .g = 0.2F, .b = 0.27F, .a = 1.0F};
        case 'o': // outline
            return {.r = 0.09F, .g = 0.1F, .b = 0.18F, .a = 1.0F};
        case 'b':
            return {.r = 0.2F, .g = 0.45F, .b = 0.85F, .a = 1.0F};
        case 'c':
            return {.r = 0.5F, .g = 0.8F, .b = 1.0F, .a = 1.0F};
        case 'w':
            return {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
        case 'r':
            return {.r = 0.85F, .g = 0.18F, .b = 0.12F, .a = 1.0F};
        case 'y':
            return {.r = 1.0F, .g = 0.72F, .b = 0.15F, .a = 1.0F};
        case 'g':
            return {.r = 0.42F, .g = 0.45F, .b = 0.52F, .a = 1.0F};
        default:
            return {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};
    }
}

constexpr bool isIcon(const PixelArt& rows) {
    return std::ranges::all_of(rows, [](std::string_view row) { return row.size() == 16; });
}

// Two of the bearer, one behind the other.
constexpr PixelArt kCloneIcon{
    "................", "...oooo.........", "..occcco........", "..ocwcco........",
    "..occcco.oooo...", "...oooo.obbbbo..", "..occccoobwbbo..", ".occccccobbbbo..",
    ".occccccooooooo.", ".occccccobbbbbbo", ".occcccobbbbbbbo", ".occcccobbbbbbbo",
    "..ooooo.obbbbbbo", "........obbbbbbo", ".........oooooo.", "................",
};

static_assert(isIcon(kCloneIcon));

// An iron ball with a burning fuse.
constexpr PixelArt kBombIcon{
    "................", "...........y.y..", "............r...", "...........yoy..",
    "..........o.....", "........ooo.....", "....ooookko.....", "...okkkkkkkko...",
    "..okwwkkkkkko...", "..okwkkkkkkko...", "..okkkkkkkkkko..", "..okkkkkkkkkko..",
    "...okkkkkkkko...", "....okkkkkoo....", ".....ooooo......", "................",
};
static_assert(isIcon(kBombIcon));

// A flame over two footprints.
constexpr PixelArt kTrailIcon{
    "................", ".......r........", "......rr........", "......ryr.......",
    ".....ryyr..r....", ".....ryyyrrr....", "....rryyyyr.....", "....ryywyyr.....",
    "....ryywwyr.....", ".....ryyyr......", "......rrr.......", "................",
    ".gg.....gg......", "gggg...gggg.....", ".gg.....gg......", "................",
};
static_assert(isIcon(kTrailIcon));

// A kite shield with a boss at its middle.
constexpr PixelArt kShieldIcon{
    "................", "..oooooooooooo..", ".obbbbbbbbbbbbo.", ".obcccbbbbbbbbo.",
    ".obcwcbbyybbbbo.", ".obccbbbyybbbbo.", ".obbbbbbbbbbbbo.", ".obbbbbbbbbbbbo.",
    "..obbbbbbbbbbo..", "..obbbbbbbbbbo..", "...obbbbbbbbo...", "....obbbbbbo....",
    ".....obbbbo.....", "......obbo......", ".......oo.......", "................",
};
static_assert(isIcon(kShieldIcon));

// Two orbs circling a spark.
constexpr PixelArt kOrbitIcon{
    "................", ".....oooooo.....", "....occcccco....", "....ocwccbco....",
    ".....oooooo.....", "..oo........oo..", ".occo..oo..occo.", ".ocwo.oyyo.ocbo.",
    ".occo.oyyo.occo.", "..oo...oo...oo..", "................", ".....oooooo.....",
    "....occcccco....", "....ocwccbco....", ".....oooooo.....", "................",
};
static_assert(isIcon(kOrbitIcon));

// Three sparks, each with a tail.
constexpr PixelArt kSwarmIcon{
    "................", "...........oo...", "..........oyyo..", "...oo.....oyyo..",
    "..oyyo.....oo...", "..oyyo..........", "...oo.....oo....", "..........oyyo..",
    ".......oo.oyyo..", "......oyyo.oo...", "......oyyo......", ".......oo.......",
    "................", "................", "................", "................",
};
static_assert(isIcon(kSwarmIcon));

// A friendly ghost.
constexpr PixelArt kGhostIcon{
    "................", ".....oooooo.....", "...oowwwwwwoo...", "..owwwwwwwwwwo..",
    "..owwwwwwwwwwo..", ".owwkkwwwwkkwwo.", ".owwkkwwwwkkwwo.", ".owwwwwwwwwwwwo.",
    ".owwwwwkkwwwwwo.", ".owwwwwwwwwwwwo.", ".owwwwwwwwwwwwo.", ".owwwwwwwwwwwwo.",
    ".owcwwcwwcwwcwo.", ".owowwowwowwowo.", "..o.oo.oo.oo.o..", "................",
};
static_assert(isIcon(kGhostIcon));

// A rune stone (#494): its glyph glows while it can answer, and is dark once used.
constexpr PixelArt kRuneStone{
    "................", "......oooo......", ".....oggggo.....", "....oggccggo....",
    "...oggcwwcggo...", "...ogcggggcgo...", "...ogggccgggo...", "...oggcwwcggo...",
    "...ogggccgggo...", "...ogcgccgcgo...", "...oggcggcggo...", "...oggggggggo...",
    "..oggggggggggo..", "..ogkggggggkgo..", "..oooooooooooo..", "................",
};
static_assert(isIcon(kRuneStone));

constexpr PixelArt kRuneStoneDark{
    "................", "......oooo......", ".....oggggo.....", "....oggkkggo....",
    "...oggkkkkggo...", "...ogkggggkgo...", "...ogggkkgggo...", "...oggkkkkggo...",
    "...ogggkkgggo...", "...ogkgkkgkgo...", "...oggkggkggo...", "...oggggggggo...",
    "..oggggggggggo..", "..ogkggggggkgo..", "..oooooooooooo..", "................",
};
static_assert(isIcon(kRuneStoneDark));

// The map's marks (#495): the bearer, the chief, a chest and a mine.
constexpr PixelArt kMapBearerMark{
    "................", ".....oooooo.....", "...ooccccccoo...", "..occccccccccco.",
    "..occcwwwwcccco.", ".occcwwwwwwcccco", ".occcwwwwwwcccco", ".occcwwwwwwcccco",
    ".occcwwwwwwcccco", "..occcwwwwcccco.", "..occccccccccco.", "...ooccccccoo...",
    ".....oooooo.....", "................", "................", "................",
};
static_assert(isIcon(kMapBearerMark));

constexpr PixelArt kMapChiefMark{
    "................", "....oooooooo....", "..oorrrrrrrroo..", ".orrrrrrrrrrrro.",
    ".orrrrrrrrrrrro.", "orrooorrrrooorro", "orrooorrrrooorro", "orrrrrrooorrrrro",
    ".orrrrrooorrrro.", "..orrrrrrrrrro..", "...orwrwrwrwo...", "...orwrwrwrwo...",
    "....oooooooo....", "................", "................", "................",
};
static_assert(isIcon(kMapChiefMark));

constexpr PixelArt kMapChestMark{
    "................", "................", "...oooooooooo...", "..oyyyyyyyyyyo..",
    ".oyyyyyyyyyyyyo.", ".oyyyyyyyyyyyyo.", ".okkkkkkkkkkkko.", ".oyyyyowwoyyyyo.",
    ".oyyyyowwoyyyyo.", ".oyyyyyooyyyyyo.", ".oyyyyyyyyyyyyo.", ".okkkkkkkkkkkko.",
    ".oooooooooooooo.", "................", "................", "................",
};
static_assert(isIcon(kMapChestMark));

constexpr PixelArt kMapMineMark{
    "................", "....oooooooo....", "..oowwwwwwwwoo..", ".owwwoookkowwwo.",
    ".owwo..okko.owo.", ".oo....okko..oo.", ".......okko.....", "......okko......",
    "......okko......", ".....okko.......", ".....okko.......", "....okko........",
    "....okko........", "...okko.........", "...oooo.........", "................",
};
static_assert(isIcon(kMapMineMark));

// One cell of the trail wall (#497): stacked stones with a lit top.
constexpr PixelArt kWallStone{
    "..oooooooooooo..", ".owwwwwwwwwwwwo.", "owggggggggggggwo", "oggggggggggggggo",
    "okkkkkkkkkkkkkko", "oggggggkggggggko", "oggggggkggggggko", "okkkkkkkkkkkkkko",
    "oggkggggggkggggo", "oggkggggggkggggo", "okkkkkkkkkkkkkko", "oggggggkggggggko",
    "oggggggkggggggko", "okkkkkkkkkkkkkko", "okggggggggggggko", ".oooooooooooooo.",
};
static_assert(isIcon(kWallStone));

// The edge marker (#471): a plump arrowhead pointing right, white with a dark rim to take any tint.
constexpr u32 kArrowTexels = 12;
Rgba arrow(f32 x, f32 y) {
    // The share of the arrowhead's half height left at x, from the back to the tip.
    const auto inside = [](f32 px, f32 py) { return px >= -0.8F && std::abs(py) <= 0.45F * (1.0F - px); };
    if (!inside(x, y)) {
        return {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};
    }
    constexpr f32 kTexel = 2.0F / static_cast<f32>(kArrowTexels);
    const bool rim =
        !inside(x - kTexel, y) || !inside(x + kTexel, y) || !inside(x, y - kTexel) || !inside(x, y + kTexel);
    const f32 shade = rim ? 0.05F : 1.0F;
    return {.r = shade, .g = shade, .b = shade, .a = 1.0F};
}

// A raindrop's streak: one column of texels, fading toward its top.
constexpr u32 kRainTexels = 16;
Rgba raindrop(f32 x, f32 y) {
    constexpr f32 kTexel = 2.0F / static_cast<f32>(kRainTexels);
    if (x < 0.0F || x > kTexel) {
        return {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};
    }
    return {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = y < 0.0F ? 1.0F : 0.45F};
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

// A heartbeat (#512): a low thump and, a moment after, a softer one.
std::vector<f32> heartbeat() {
    constexpr u32 kRate = 22'050;
    constexpr f32 kSeconds = 0.5F;
    const auto count = static_cast<usize>(kSeconds * kRate);
    std::vector<f32> samples(count, 0.0F);
    const auto thump = [&](f32 start, f32 volume) {
        const auto from = static_cast<usize>(start * kRate);
        const usize length = kRate / 8;
        f32 phase = 0.0F;
        for (usize i = 0; i < length && from + i < count; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(length);
            phase += (62.0F - (24.0F * t)) / kRate;
            phase -= std::floor(phase);
            samples[from + i] +=
                volume * std::min(1.0F, t * 40.0F) * (1.0F - t) * (1.0F - t) * std::sin(phase * 6.2831853F);
        }
    };
    thump(0.0F, 0.9F);
    thump(0.19F, 0.6F);
    return samples;
}

// The bass under an EPIC card's arrival (#491): a deep sine falling away, with its octave so that small
// speakers carry it too, and a short thump of noise at the start.
std::vector<f32> bassHit() {
    constexpr u32 kRate = 22'050;
    constexpr f32 kSeconds = 1.1F;
    constexpr usize kThump = kRate / 20;
    const auto count = static_cast<usize>(kSeconds * kRate);
    std::vector<f32> samples(count);
    f32 phase = 0.0F;
    u32 noise = 0x2545F491U;
    for (usize i = 0; i < count; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(count);
        phase += (100.0F - (62.0F * std::sqrt(t))) / kRate;
        phase -= std::floor(phase);
        const f32 wave = (0.62F * std::sin(phase * 6.2831853F)) + (0.2F * std::sin(phase * 12.5663706F));
        const f32 envelope = std::min(1.0F, t * 80.0F) * (1.0F - t) * (1.0F - t);
        noise ^= noise << 13U;
        noise ^= noise >> 17U;
        noise ^= noise << 5U;
        const f32 grit = i < kThump ? (static_cast<f32>(noise % 2001U) / 1000.0F - 1.0F) *
                                          (1.0F - (static_cast<f32>(i) / kThump)) * 0.18F
                                    : 0.0F;
        samples[i] = (wave * envelope) + grit;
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

    const auto clip = [&](std::string_view name) {
        return registry.load<renderer::AnimationClip>(
            std::format("assets://tiny_swords/sprites/{}.anim.json", name));
    };
    constexpr std::array<std::string_view, kFacingCount> kFacings{"right", "left"};
    constexpr std::array<std::string_view, kShotCount> kShots{"up", "upside", "side", "downside", "down"};
    // In the order of EnemyKind: the shade is the torch goblin, the wisp the TNT one, the brute the barrel;
    // the shield goblin is the torch goblin in a tint, with a shield of its own, the chief's clone is the
    // chief, the spitter is the TNT goblin in a tint, and the splitter is the barrel goblin in a tint.
    constexpr std::array<std::string_view, kEnemyKindCount> kEnemies{"torch", "tnt",   "barrel", "chief",
                                                                     "torch", "chief", "tnt",    "barrel"};
    constexpr std::array<std::string_view, kActionCount> kActions{"idle", "run", "attack"};
    for (usize facing = 0; facing < kFacingCount; ++facing) {
        art.knightIdle[facing] = clip(std::format("knight_idle_{}", kFacings[facing]));
        art.knightRun[facing] = clip(std::format("knight_run_{}", kFacings[facing]));
        for (usize shot = 0; shot < kShotCount; ++shot) {
            art.knightShoot[shot][facing] =
                clip(std::format("knight_shoot_{}_{}", kShots[shot], kFacings[facing]));
        }
        for (usize kind = 0; kind < kEnemyKindCount; ++kind) {
            for (usize action = 0; action < kActionCount; ++action) {
                art.enemies[kind][action][facing] =
                    clip(std::format("{}_{}_{}", kEnemies[kind], kActions[action], kFacings[facing]));
            }
        }
    }
    art.knightDeath = clip("knight_death");
    art.fire = clip("fire");
    art.boom = clip("boom");
    art.skull = clip("skull");
    art.foam = clip("foam");
    art.tree = clip("tree");
    art.sheepIdle = clip("sheep_idle");
    art.sheepBounce = clip("sheep_bounce");
    for (usize i = 0; i < art.rocks.size(); ++i) {
        art.rocks[i] = clip(std::format("rock{}", i + 1));
    }

    const auto effects =
        registry.load<renderer::SpriteSheet>("assets://tiny_swords/sprites/effects.sheet.json");
    art.world = registry.load<renderer::SpriteSheet>("assets://tiny_swords/sprites/world.sheet.json");
    const auto still = [&](std::string_view name, Still& out) {
        if (!effects.isLoaded()) {
            return false;
        }
        const std::optional<usize> region = effects.get().find(name);
        if (!region) {
            TESERRA_LOG_ERROR(LogCategory::App, "Lantern Rush: effects sheet has no '{}'", name);
            return false;
        }
        out = {.texture = effects.get().texture(),
               .uv = effects.get().uv(*region),
               .size = effects.get().worldSize(*region)};
        return true;
    };
    const bool stills = still("arrow", art.arrow) && still("gold", art.gold);

    art.map = registry.load<assets::TiledMap>("assets://tiny_swords/maps/arena.tmj");
    if (!art.map.isLoaded() || art.map.get().tilesets.empty()) {
        return false;
    }
    art.ground = registry.load<Tileset>("lantern://terrain", [&] {
        return scene::tilesetFromTiled(art.map.get().tilesets.front(), registry, kTexelsPerUnit);
    });

    const auto ui = [&](std::string_view name) {
        return registry.load<Texture>(std::format("assets://tiny_swords/ui/{}.png", name));
    };
    art.panel = ui("panel");
    art.button = ui("button");
    art.buttonSelected = ui("button_selected");
    art.buttonPressed = ui("button_pressed");
    art.ribbonBlue = ui("ribbon_blue");
    art.ribbonRed = ui("ribbon_red");
    art.ribbonYellow = ui("ribbon_yellow");
    art.pause = ui("pause");
    art.pauseSelected = ui("pause_selected");
    art.chest = ui("chest");
    art.bossChest = ui("chest_boss");
    // In the order of Item.
    // The last ones are painted in code below.
    constexpr std::array<std::string_view, 5> kItemNames{"meat", "magnet", "bracelet", "boots", "quiver"};
    for (usize i = 0; i < kItemNames.size(); ++i) {
        art.items[i] = ui(std::format("item_{}", kItemNames[i]));
    }
    // In the order of Upgrade.
    constexpr std::array<std::string_view, 19> kIcons{
        "damage", "fire_rate", "bolt",      "speed", "reach", "pierce", "vigor",
        "embers", "pulse",     "venom",     "frost", "blaze", "storm",  "strike",
        "aura",   "ricochet",  "knockback", "leech", "might"}; // the rest are painted in code below
    for (usize i = 0; i < kIcons.size(); ++i) {
        art.icons[i] = ui(std::format("icon_{}", kIcons[i]));
    }

    // The light effects, in code.
    const auto effect = [&](const std::string& name, u32 size, const std::function<Rgba(f32, f32)>& shader) {
        return registry.load<Texture>("lantern://" + name, [&] {
            return Texture::create(device, {size, size}, paint(size, shader), teserra::rhi::Format::Rgba8Srgb,
                                   name);
        });
    };
    art.glow = effect("glow", kGlowTexels, [](f32 x, f32 y) { return glow(x, y, kGlowTexels); });
    art.shade = effect("shade", kShadeTexels, [](f32 x, f32 y) { return glow(x, y, kShadeTexels); });
    art.cardGlow =
        effect("card-glow", kCardGlowTexels, [](f32 x, f32 y) { return glow(x, y, kCardGlowTexels); });
    art.ring = effect("ring", kRingTexels, ring);
    art.rays = effect("rays", kRaysTexels, rays);
    art.rune = effect("rune", kIconTexels, [](f32 x, f32 y) { return pixelArt(kRuneStone, x, y); });
    art.runeDark =
        effect("rune-dark", kIconTexels, [](f32 x, f32 y) { return pixelArt(kRuneStoneDark, x, y); });
    art.wall = effect("wall", kIconTexels, [](f32 x, f32 y) { return pixelArt(kWallStone, x, y); });
    art.mapBearer =
        effect("map-bearer", kIconTexels, [](f32 x, f32 y) { return pixelArt(kMapBearerMark, x, y); });
    art.mapChief =
        effect("map-chief", kIconTexels, [](f32 x, f32 y) { return pixelArt(kMapChiefMark, x, y); });
    art.mapChest =
        effect("map-chest", kIconTexels, [](f32 x, f32 y) { return pixelArt(kMapChestMark, x, y); });
    art.mapMine = effect("map-mine", kIconTexels, [](f32 x, f32 y) { return pixelArt(kMapMineMark, x, y); });
    art.items[static_cast<usize>(Item::Clone)] =
        effect("item-clone", kIconTexels, [](f32 x, f32 y) { return pixelArt(kCloneIcon, x, y); });
    art.icons[static_cast<usize>(Upgrade::Bomb)] =
        effect("icon-bomb", kIconTexels, [](f32 x, f32 y) { return pixelArt(kBombIcon, x, y); });
    art.icons[static_cast<usize>(Upgrade::BurnTrail)] =
        effect("icon-trail", kIconTexels, [](f32 x, f32 y) { return pixelArt(kTrailIcon, x, y); });
    art.ghost = effect("ghost", kIconTexels, [](f32 x, f32 y) { return pixelArt(kGhostIcon, x, y); });
    art.icons[static_cast<usize>(Upgrade::Ghost)] = art.ghost;
    art.icons[static_cast<usize>(Upgrade::Shield)] =
        effect("icon-shield", kIconTexels, [](f32 x, f32 y) { return pixelArt(kShieldIcon, x, y); });
    art.icons[static_cast<usize>(Upgrade::Orbit)] =
        effect("icon-orbit", kIconTexels, [](f32 x, f32 y) { return pixelArt(kOrbitIcon, x, y); });
    art.icons[static_cast<usize>(Upgrade::Swarm)] =
        effect("icon-swarm", kIconTexels, [](f32 x, f32 y) { return pixelArt(kSwarmIcon, x, y); });
    const auto material = [&](const std::string& name) {
        const auto loaded =
            registry.load<renderer::Material>("assets://materials/" + name + ".material.json");
        return loaded.isLoaded() ? registry.load<renderer::MaterialInstance>(
                                       "lantern://" + name,
                                       [&] { return renderer::MaterialInstance::create(device, loaded); })
                                 : teserra::assets::Asset<renderer::MaterialInstance>{};
    };
    art.cardFlame = material("card_flame");
    art.fog = material("fog");
    art.glint = material("glint");
    art.clouds = material("clouds");
    art.crumble = material("crumble");
    art.shine = material("shine");
    const auto sway = registry.load<renderer::Material>("assets://materials/sway.material.json");
    for (usize i = 0; i < kPlants.size() && sway.isLoaded() && art.world.isLoaded(); ++i) {
        const std::optional<usize> region = art.world.get().find(std::format("{}_00", kPlants[i]));
        if (!region) {
            TESERRA_LOG_ERROR(LogCategory::App, "Lantern Rush: the world sheet has no '{}'", kPlants[i]);
            return false;
        }
        art.sway[i] =
            registry.load<renderer::MaterialInstance>(std::format("lantern://sway-{}", kPlants[i]), [&] {
                return renderer::MaterialInstance::create(device, sway);
            });
        const renderer::UvRect uv = art.world.get().uv(*region);
        if (!art.sway[i].isLoaded() ||
            !art.sway[i].edit().set("region", teserra::Vec4{uv.min.x, uv.min.y, uv.max.x, uv.max.y})) {
            return false;
        }
    }
    art.leaf = effect("leaf", kLeafTexels, leaf);
    art.white = effect("white", 4, [](f32, f32) { return Rgba{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}; });
    art.zap[0] = effect("zap-a", kZapTexels, [](f32 x, f32 y) { return zap(x, y, 1.0F); });
    art.zap[1] = effect("zap-b", kZapTexels, [](f32 x, f32 y) { return zap(x, y, -1.0F); });
    art.aura = effect("aura", kAuraTexels, aura);
    art.marker = effect("marker", kArrowTexels, arrow);
    art.raindrop = effect("raindrop", kRainTexels, raindrop);

    // The effects from files (art_source/make_sounds.py): their variants, then volume, priority, how many at
    // once, how soon again and the pitch's variation.
    const auto cue = [&](std::initializer_list<std::string_view> names, f32 volume, u8 priority, u32 most,
                         f32 interval, f32 pitch) {
        Art::Cue made{
            .volume = volume, .priority = priority, .most = most, .interval = interval, .pitch = pitch};
        for (const std::string_view name : names) {
            made.variants[made.count++] =
                registry.load<AudioClip>(std::format("assets://sounds/{}.ogg", name));
        }
        return made;
    };
    art.shoot = cue({"shoot_1", "shoot_2"}, 0.45F, 80, 2, 0.06F, 0.05F);
    art.hit = cue({"hit_1", "hit_2", "hit_3"}, 0.35F, 90, 2, 0.05F, 0.05F);
    art.death = cue({"death_1", "death_2", "death_3"}, 0.55F, 100, 2, 0.07F, 0.05F);
    art.blast = cue({"blast"}, 0.8F, 160, 3, 0.1F, 0.05F);
    art.pickup = cue({"pickup_1", "pickup_2"}, 0.3F, 60, 2, 0.07F, 0.03F);
    art.hurt = cue({"hurt_1", "hurt_2"}, 0.9F, 225, 1, 0.2F, 0.05F);
    art.pulse = cue({"pulse"}, 0.4F, 140, 1, 0.2F, 0.04F);
    art.step = cue({"step_1", "step_2", "step_3", "step_4", "step_5"}, 0.22F, 40, 1, 0.1F, 0.05F);
    art.rustle = cue({"rustle"}, 0.35F, 50, 2, 0.2F, 0.05F);
    art.levelUp = cue({"level_up"}, 0.7F, 235, 1, 0.0F, 0.0F);
    art.rareOffer = cue({"rare_offer"}, 0.75F, 240, 1, 0.0F, 0.0F);
    art.epicOffer = cue({"epic_offer"}, 0.9F, 250, 1, 0.0F, 0.0F);
    art.item = cue({"item"}, 0.7F, 200, 1, 0.1F, 0.03F);
    art.chestOpen = cue({"chest"}, 0.7F, 200, 1, 0.1F, 0.05F);
    art.latch = cue({"latch"}, 0.6F, 205, 1, 0.1F, 0.05F);
    art.dash = cue({"dash"}, 0.8F, 190, 1, 0.1F, 0.05F);
    art.card = cue({"card"}, 0.7F, 210, 1, 0.0F, 0.0F);
    for (Art::Cue* each : {&art.shoot, &art.hit, &art.death, &art.blast, &art.hurt, &art.step, &art.rustle,
                           &art.dash, &art.chestOpen, &art.latch, &art.item}) {
        each->tones = true;
    }
    const auto sound = [&](const std::string& name, const std::vector<f32>& samples) {
        return registry.load<AudioClip>("lantern://" + name,
                                        [&] { return AudioClip::create(22'050, 1, samples); });
    };
    art.music = sound("music", musicLoop());
    art.epicBass = {.variants = {sound("epic-bass", bassHit())}, .count = 1, .volume = 0.9F, .priority = 252};
    art.lordRoar = {.variants = {sound("lord-roar", tone(1.2F, 110.0F, 55.0F, 0.3F, true))},
                    .count = 1,
                    .volume = 0.8F,
                    .priority = 230};
    art.heartbeat = {.variants = {sound("heartbeat", heartbeat())},
                     .count = 1,
                     .volume = 0.7F,
                     .priority = 100,
                     .most = 1};

    art.font = registry.load<renderer::Font>("assets://fonts/ZeroCool.tfont");

    bool loaded = stills && art.world.isLoaded() && art.ground.isLoaded() && art.font.isLoaded();
    const auto ready = [](const auto& asset) { return asset.isLoaded(); };
    for (const Art::Clip* each : {&art.knightDeath, &art.fire, &art.boom, &art.skull, &art.foam, &art.tree,
                                  &art.sheepIdle, &art.sheepBounce}) {
        loaded = loaded && ready(*each);
    }
    loaded = loaded && std::ranges::all_of(art.knightIdle, ready) &&
             std::ranges::all_of(art.knightRun, ready) && std::ranges::all_of(art.rocks, ready);
    for (const auto& shot : art.knightShoot) {
        loaded = loaded && std::ranges::all_of(shot, ready);
    }
    for (const auto& kind : art.enemies) {
        for (const auto& action : kind) {
            loaded = loaded && std::ranges::all_of(action, ready);
        }
    }
    for (const Art::Image* each :
         {&art.glow,         &art.shade,          &art.cardGlow,      &art.ring,       &art.rays,
          &art.rune,         &art.runeDark,       &art.wall,          &art.mapBearer,  &art.mapChief,
          &art.mapChest,     &art.mapMine,        &art.leaf,          &art.white,      &art.aura,
          &art.marker,       &art.raindrop,       &art.zap[0],        &art.zap[1],     &art.panel,
          &art.button,       &art.buttonSelected, &art.buttonPressed, &art.ribbonBlue, &art.ribbonRed,
          &art.ribbonYellow, &art.pause,          &art.pauseSelected}) {
        loaded = loaded && ready(*each);
    }
    loaded = loaded && std::ranges::all_of(art.icons, ready) && std::ranges::all_of(art.items, ready) &&
             ready(art.chest) && ready(art.bossChest) && ready(art.cardFlame) && ready(art.fog);
    loaded = loaded && ready(art.glint) && ready(art.clouds) && ready(art.crumble) && ready(art.shine) &&
             std::ranges::all_of(art.sway, ready);
    loaded = loaded && ready(art.music);
    for (const Art::Cue* each :
         {&art.shoot,     &art.hit,       &art.death,    &art.blast,     &art.pickup,
          &art.hurt,      &art.pulse,     &art.step,     &art.rustle,    &art.levelUp,
          &art.rareOffer, &art.epicOffer, &art.item,     &art.chestOpen, &art.latch,
          &art.dash,      &art.card,      &art.lordRoar, &art.epicBass,  &art.heartbeat}) {
        loaded = loaded &&
                 std::ranges::all_of(each->variants.begin(), each->variants.begin() + each->count, ready);
    }
    const std::chrono::duration<f64, std::milli> elapsed = std::chrono::steady_clock::now() - started;
    TESERRA_LOG_INFO(LogCategory::App, "Lantern Rush: art and sounds loaded in {:.1f} ms", elapsed.count());
    return loaded;
}

} // namespace lantern
