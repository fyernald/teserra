#pragma once

// The debug UI's Audio window (#775, part of #593): what the audio engine mixes. The output and how many
// voices run, the buses with their volume and mute (which can be changed here, to try a mix) and the voices
// on each, and a table of the playing voices with their bus, volume, pitch, priority and how far they have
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
    /// (a volume slider, a mute box and its voice count) and a table of the voices.
    void draw(audio::AudioEngine& engine);

private:
    std::vector<audio::VoiceInfo> m_voices; // reused
};

} // namespace teserra::debugui
