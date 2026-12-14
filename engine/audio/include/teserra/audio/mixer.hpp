#pragma once

// Smooth changes of the mix (docs/architecture/audio.md#the-mixer, #706, part of #593): decibels, fades of a
// bus, named snapshots of the buses (a muffled underwater mix) and a crossfade of two voices. The AudioMixer
// sits on top of an AudioEngine's bus volumes and voice volumes, which it ramps a little each frame with a
// smooth curve so that nothing steps (a step is a click).
//
//   AudioMixer mixer;
//   mixer.defineSnapshot("underwater", {.gains = {1.0F, 0.4F, 0.2F}});    // Master, Music, Effects
//   mixer.transitionTo("underwater", 0.5F);                               // blend into it over half a second
//   mixer.crossfade(engine, oldTrack, newTrack, 2.0F);                    // out and in at once
//   ...
//   mixer.update(engine, deltaSeconds);                                   // once a frame
//
// Main thread, like the engine.

#include <teserra/audio/audio_engine.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::audio {

/// The linear gain of `decibels`: 0 dB is 1, -6 dB about half, and -80 dB or less is 0 (silence).
[[nodiscard]] f32 decibelsToGain(f32 decibels) noexcept;
/// The decibels of a linear gain; -80 for a gain of 0.0001 or less.
[[nodiscard]] f32 gainToDecibels(f32 gain) noexcept;

/// What each bus is set to, in the order of `Bus` (Master, Music, Effects).
struct MixSnapshot {
    /// Each bus's linear gain.
    std::array<f32, kBusCount> gains{1.0F, 1.0F, 1.0F};
    /// Whether each bus is silenced.
    std::array<bool, kBusCount> muted{};
};

/// Ramps an AudioEngine's bus and voice volumes over time: fades of a bus, transitions between named
/// snapshots of the buses and crossfades of two voices, with smooth curves so nothing clicks. It sets the
/// engine only in update(), once a frame. Main thread only, like the engine.
class AudioMixer {
public:
    /// Names a snapshot; a snapshot of that name is replaced.
    void defineSnapshot(std::string name, const MixSnapshot& snapshot);
    /// Whether a snapshot of that name is defined.
    [[nodiscard]] bool hasSnapshot(std::string_view name) const;

    /// Blends every bus into the snapshot `name` over `seconds` (0 at once). A bus the snapshot unmutes is
    /// unmuted when the transition starts, and one it mutes is muted when it ends, so the fade is heard.
    /// False for a snapshot that is not defined, changing nothing.
    bool transitionTo(std::string_view name, f32 seconds);
    /// Fades one bus to a linear gain over `seconds`, from where it is now.
    void fadeBus(Bus bus, f32 gain, f32 seconds);
    /// Fades one bus to `decibels` (decibelsToGain()) over `seconds`, from where it is now.
    void fadeBusDecibels(Bus bus, f32 decibels, f32 seconds) {
        fadeBus(bus, decibelsToGain(decibels), seconds);
    }

    /// Fades `outgoing` to silence and stops it, and fades `incoming` up from silence to the volume it has
    /// now. Equal-power curves, so the two together keep about the same loudness. A stale or null handle is
    /// skipped.
    void crossfade(AudioEngine& engine, VoiceHandle outgoing, VoiceHandle incoming, f32 seconds);
    /// Fades one voice to a volume over `seconds`; `stopAtEnd` stops it when it is silent (a fade out).
    void fadeVoice(AudioEngine& engine, VoiceHandle voice, f32 volume, f32 seconds, bool stopAtEnd = false);

    /// The gain a bus is at now, as this mixer last set it (1 before the first update).
    [[nodiscard]] f32 gain(Bus bus) const noexcept { return m_buses[static_cast<usize>(bus)].current; }
    /// Whether anything is still fading.
    [[nodiscard]] bool fading() const noexcept;

    /// Moves every fade on by `deltaSeconds` and sets the bus and voice volumes of `engine`.
    void update(AudioEngine& engine, f32 deltaSeconds);

private:
    struct BusFade {
        f32 current = 1.0F;
        f32 from = 1.0F;
        f32 to = 1.0F;
        f32 seconds = 0.0F;
        f32 elapsed = 0.0F;
        bool active = false;
        // A mute that comes with the end of a transition.
        bool muteAtEnd = false;
        bool unmuteAtStart = false;
        bool pendingMute = false;
        bool changed = true; // the engine has not been told yet
    };
    struct VoiceFade {
        VoiceHandle voice{};
        f32 from = 0.0F;
        f32 to = 0.0F;
        f32 seconds = 0.0F;
        f32 elapsed = 0.0F;
        bool stopAtEnd = false;
        bool equalPower = false;
    };

    std::array<BusFade, kBusCount> m_buses{};
    std::map<std::string, MixSnapshot, std::less<>> m_snapshots;
    std::vector<VoiceFade> m_voices;
};

} // namespace teserra::audio
