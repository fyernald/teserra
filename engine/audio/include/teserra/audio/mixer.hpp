#pragma once

// Smooth changes of the mix (docs/architecture/audio.md#the-mixer, #706, part of #593): decibels, fades of a
// bus, named snapshots of the buses (a muffled underwater mix) and a crossfade of two voices. The AudioMixer
// sits on top of an AudioEngine's bus volumes and voice volumes, which it ramps a little each frame with a
// smooth curve so that nothing steps (a step is a click).
//
//   AudioMixer mixer;
//   mixer.defineSnapshot("underwater", {.gains = {1.0F, 0.4F, 0.2F}});    // Master, Music, Effects
//   mixer.transitionTo("underwater", 0.5F);                               // blend into it over half a second
//   track = mixer.crossfadeTo(engine, track, night, {.loop = true, .bus = Bus::Music}, 2.0F); // out and in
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
    /// Each bus's low-pass cutoff in Hz, 0 for no filter (#777); Master has none, so its entry is not used.
    std::array<f32, kBusCount> lowPass{};
    /// Each bus's reverb share, 0 for none (#835); Master has none, so its entry is not used. The room size
    /// and the damping are the engine's own (AudioEngine::setBusReverb()).
    std::array<f32, kBusCount> reverb{};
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
    /// Sweeps a bus's low-pass cutoff to `hz` over `seconds` (#777), from where it is now, evenly in pitch
    /// (a logarithmic curve) so the muffling closes at one pace. 0 opens the filter up to `kOpenCutoffHz` and
    /// then turns it off. Not for Master, which has no filter (asserted).
    void fadeBusLowPass(Bus bus, f32 hz, f32 seconds);
    /// The cutoff of a bus's low-pass as this mixer last set it: `kOpenCutoffHz` while there is no filter.
    [[nodiscard]] f32 lowPass(Bus bus) const noexcept { return m_filters[static_cast<usize>(bus)].current; }
    /// Fades a bus's reverb share to `wet` over `seconds` (#835), from where this mixer last set it (0 before
    /// the first fade), along the smooth curve; 0 turns the reverb off at the end. The room size and the
    /// damping are the engine's: set them first with `engine.setBusReverb(bus, room, damping, 0.0F)`, which
    /// keeps them while the reverb is off. Not for Master, which has no reverb (asserted).
    void fadeBusReverb(Bus bus, f32 wet, f32 seconds);
    /// The reverb share of a bus as this mixer last set it; 0 while there is none.
    [[nodiscard]] f32 reverb(Bus bus) const noexcept { return m_reverbs[static_cast<usize>(bus)].current; }
    /// The cutoff a filter sweeps from when a bus has none: above what people hear, so opening a filter ends
    /// where it started.
    static constexpr f32 kOpenCutoffHz = 20'000.0F;

    /// Fades `outgoing` to silence and stops it, and fades `incoming` up from silence to the volume it has
    /// now. Equal-power curves, so the two together keep about the same loudness. A stale or null handle is
    /// skipped. A voice started just before can play a moment at its full volume before this silences it;
    /// crossfadeTo() starts the new voice silent instead.
    void crossfade(AudioEngine& engine, VoiceHandle outgoing, VoiceHandle incoming, f32 seconds);
    /// Starts `clip` with `params` at volume 0 and crossfades `outgoing` into it: the new voice rises to
    /// `params.volume` (without `volumeVariation`) while `outgoing` fades out and stops, with the curves of
    /// crossfade(). Since it starts silent, no sample of it is heard before the fade. A null `outgoing` fades
    /// the new voice in alone. Returns the new voice; when the engine does not play it (an empty clip, every
    /// voice busy), a null handle, and `outgoing` keeps playing as it was.
    VoiceHandle crossfadeTo(AudioEngine& engine, VoiceHandle outgoing, const AudioClip& clip,
                            PlayParams params, f32 seconds);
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

    // A low-pass sweep of a bus (#777): the cutoff in Hz, kOpenCutoffHz for none.
    struct FilterFade {
        f32 current = kOpenCutoffHz;
        f32 from = kOpenCutoffHz;
        f32 to = kOpenCutoffHz;
        f32 seconds = 0.0F;
        f32 elapsed = 0.0F;
        bool active = false;
        bool offAtEnd = false;
    };

    // A fade of a bus's reverb share (#835).
    struct ReverbFade {
        f32 current = 0.0F;
        f32 from = 0.0F;
        f32 to = 0.0F;
        f32 seconds = 0.0F;
        f32 elapsed = 0.0F;
        bool active = false;
    };

    // The halves of a crossfade: a voice up from its volume now (0 for one that comes in) and one out to
    // silence and stopped, both on equal-power curves.
    void fadeInEqualPower(AudioEngine& engine, VoiceHandle voice, f32 volume, f32 seconds);
    void fadeOutEqualPower(AudioEngine& engine, VoiceHandle voice, f32 seconds);

    std::array<BusFade, kBusCount> m_buses{};
    std::array<FilterFade, kBusCount> m_filters{};
    std::array<ReverbFade, kBusCount> m_reverbs{};
    std::map<std::string, MixSnapshot, std::less<>> m_snapshots;
    std::vector<VoiceFade> m_voices;
};

} // namespace teserra::audio
