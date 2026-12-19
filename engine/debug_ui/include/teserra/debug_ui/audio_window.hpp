#pragma once

// The debug UI's Audio window (#775, part of #593): what the audio engine mixes. The output and how many
// voices run, the buses with their volume and mute (which can be changed here, to try a mix) and the voices
// on each, the effects of Music and Effects (filters, echo, reverb and compressor; also changeable, to try a
// mix), and a table of the playing voices with their bus, volume, pitch, priority and how far they have
// played.
//
//   AudioWindow audio;
//   debugUi.addWindow("Audio", [&] { audio.draw(app.audio()); });

#include <teserra/audio/audio_engine.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <vector>

namespace teserra::debugui {

/// How many of `voices` play into `bus`.
[[nodiscard]] u32 voicesOnBus(const std::vector<audio::VoiceInfo>& voices, audio::Bus bus) noexcept;

/// Shows an audio engine. Main thread, like the engine.
class AudioWindow {
public:
    /// Draws into the current ImGui window: the engine's output, sample rate and voices, a row for each bus
    /// (a volume slider, a mute box and its voice count), the effects of the buses that can have them and a
    /// table of the voices.
    void draw(audio::AudioEngine& engine);

    /// Whether the effects sections of the buses are open when they first show; they are closed by default
    /// (a player of the window opens and closes them as with any tree node).
    void setEffectsOpen(bool open) noexcept { m_effectsOpen = open; }

private:
    // The effects of one bus (#837), in a tree node of its own.
    void drawEffects(audio::AudioEngine& engine, audio::Bus bus) const;

    bool m_effectsOpen = false;

    std::vector<audio::VoiceInfo> m_voices; // reused
};

} // namespace teserra::debugui
