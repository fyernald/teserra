#pragma once

// What bends and splits the picture (post.cpp, with the engine's lens effects): the rings blasts push through
// it, the shimmer over fire and the colors parting as the bearer is hurt. Only the rules here
// (lens_test.cpp).

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/post_process.hpp>

#include "view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace lantern {

namespace balance {

/// The window height the strengths here, in pixels, are given for; they grow with a taller one.
inline constexpr teserra::f32 kLensHeight = 720.0F;

/// How long a hit shows, how far red and blue part at the corners then, and how dark red they turn; they
/// close in as for a wound this far gone (woundOf).
inline constexpr teserra::f32 kHurtPulseSeconds = 0.35F;
inline constexpr teserra::f32 kHurtSplit = 7.0F;
inline constexpr teserra::f32 kHurtVignette = 0.78F;
inline constexpr teserra::f32 kHurtClose = 0.7F;

/// A blast's ring: how far it spreads, in world units, and how many pixels it pushes the picture at first.
struct RippleSize {
    teserra::f32 reach = 0.0F;
    teserra::f32 push = 0.0F;
};

/// How long a ring takes to spread and die.
inline constexpr teserra::f32 kRippleSeconds = 0.45F;
inline constexpr RippleSize kBarrelRipple{.reach = 3.5F, .push = 8.0F};
/// A big goblin's powder.
inline constexpr RippleSize kBruteRipple{.reach = 2.0F, .push = 4.0F};
/// A Goblin Chief's slam, and its fall.
inline constexpr RippleSize kChiefRipple{.reach = 6.0F, .push = 12.0F};
/// A volley of bombs: faint, as there are many. Its reach follows the bombs' radius.
inline constexpr teserra::f32 kBombRippleReach = 1.6F;
inline constexpr teserra::f32 kBombRipplePush = 3.0F;

/// The ring an EPIC card's arrival sends out from the middle: its seconds, its reach as a share of the
/// picture's height and its push.
inline constexpr teserra::f32 kArrivalRingSeconds = 0.5F;
inline constexpr teserra::f32 kArrivalRingReach = 1.0F;
inline constexpr teserra::f32 kArrivalRingPush = 10.0F;

} // namespace balance

/// How strongly a hit still shows `since` seconds after it, 1 to 0; negative is no hit.
[[nodiscard]] constexpr teserra::f32 hurtPulse(teserra::f32 since) {
    if (since < 0.0F || since >= balance::kHurtPulseSeconds) {
        return 0.0F;
    }
    const teserra::f32 left = 1.0F - (since / balance::kHurtPulseSeconds);
    return left * left;
}

/// A blast's ring in the world.
struct Ripple {
    teserra::Vec2 at{0.0F};
    teserra::f32 age = 0.0F;
    balance::RippleSize size{};
};

/// As many as the engine draws at once.
using Ripples = std::array<Ripple, teserra::scene::kMaxShockwaves>;

/// How hard `ripple` pushes now: its all at first, nothing once it is done.
[[nodiscard]] inline teserra::f32 ripplePush(const Ripple& ripple) {
    return ripple.size.push * std::max(0.0F, 1.0F - (ripple.age / balance::kRippleSeconds));
}

/// How far it has spread, in world units: fast at first, slowing as it goes.
[[nodiscard]] inline teserra::f32 rippleReach(const Ripple& ripple) {
    const teserra::f32 left = std::max(0.0F, 1.0F - (ripple.age / balance::kRippleSeconds));
    return ripple.size.reach * (1.0F - (left * left));
}

/// Starts a ring at `at`. It takes the place of the one pushing least, unless even that one pushes harder.
inline void addRipple(Ripples& ripples, teserra::Vec2 at, balance::RippleSize size) {
    Ripple* weakest = &ripples.front();
    for (Ripple& each : ripples) {
        if (ripplePush(each) < ripplePush(*weakest)) {
            weakest = &each;
        }
    }
    if (ripplePush(*weakest) <= size.push) {
        *weakest = {.at = at, .age = 0.0F, .size = size};
    }
}

inline void ageRipples(Ripples& ripples, teserra::f32 dt) {
    for (Ripple& each : ripples) {
        each.age += dt;
    }
}

/// The ring of an EPIC card's arrival `since` seconds after it, its strength at balance::kLensHeight.
[[nodiscard]] inline teserra::scene::Shockwave arrivalRing(teserra::f32 since) {
    if (since < 0.0F || since >= balance::kArrivalRingSeconds) {
        return {};
    }
    const teserra::f32 left = 1.0F - (since / balance::kArrivalRingSeconds);
    return {.center = teserra::Vec2{0.5F},
            .radius = balance::kArrivalRingReach * (1.0F - (left * left)),
            .strength = balance::kArrivalRingPush * left};
}

/// Where `at` lies in the picture, in its UVs ({0, 0} the top-left corner), for a camera at `camera` whose
/// view is `half` wide and high.
[[nodiscard]] inline teserra::Vec2 pictureUv(teserra::Vec2 at, teserra::Vec2 camera, teserra::Vec2 half) {
    return {0.5F + ((at.x - camera.x) / (2.0F * half.x)), 0.5F - ((at.y - camera.y) / (2.0F * half.y))};
}

/// The air over a fire: where it shimmers, how far around, in world units, and how many pixels it moves.
struct Heat {
    teserra::Vec2 at{0.0F};
    teserra::f32 reach = 0.0F;
    teserra::f32 push = 0.0F;
};

using Hazes = std::array<Heat, teserra::scene::kMaxHeatHazes>;

/// The fires whose shimmer shows, as the engine draws few: the strongest, then the nearest `center`, and none
/// within another's reach, where their shifts would add up. Returns how many of `picked` it set.
inline teserra::u32 pickHeat(std::span<const Heat> fires, teserra::Vec2 center, Hazes& picked) {
    const auto far = [](teserra::Vec2 from, teserra::Vec2 to) {
        return std::hypot(from.x - to.x, from.y - to.y);
    };
    teserra::u32 count = 0;
    while (count < picked.size()) {
        const Heat* best = nullptr;
        for (const Heat& each : fires) {
            const bool covered = std::any_of(picked.begin(), picked.begin() + count, [&](const Heat& other) {
                return far(each.at, other.at) < other.reach;
            });
            if (!covered && (best == nullptr || each.push > best->push ||
                             (each.push == best->push && far(each.at, center) < far(best->at, center)))) {
                best = &each;
            }
        }
        if (best == nullptr) {
            break;
        }
        picked[count++] = *best;
    }
    return count;
}

/// The size of an art pixel in a picture `height` pixels high, whose art has `texelsPerUnit` texels to a
/// world unit: the step the lens moves the picture by, in whole pixels and at least one.
[[nodiscard]] inline teserra::u32 artPixelStep(teserra::u32 height, teserra::f32 texelsPerUnit) {
    const teserra::f32 size = static_cast<teserra::f32>(height) / (kViewHeight * texelsPerUnit);
    return static_cast<teserra::u32>(std::max(1L, std::lround(size)));
}

} // namespace lantern
