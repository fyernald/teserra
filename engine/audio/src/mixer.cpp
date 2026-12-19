#include <teserra/audio/mixer.hpp>

#include <teserra/core/assert.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace teserra::audio {

f32 decibelsToGain(f32 decibels) noexcept {
    return decibels <= -80.0F ? 0.0F : std::pow(10.0F, decibels / 20.0F);
}

f32 gainToDecibels(f32 gain) noexcept {
    return gain <= 0.0001F ? -80.0F : 20.0F * std::log10(gain);
}

namespace {

// A curve from 0 to 1 that starts and ends flat: no step in the level, so no click.
f32 smooth(f32 t) noexcept {
    const f32 x = std::clamp(t, 0.0F, 1.0F);
    return x * x * (3.0F - (2.0F * x));
}

} // namespace

void AudioMixer::defineSnapshot(std::string name, const MixSnapshot& snapshot) {
    m_snapshots.insert_or_assign(std::move(name), snapshot);
}

bool AudioMixer::hasSnapshot(std::string_view name) const {
    return m_snapshots.find(name) != m_snapshots.end();
}

void AudioMixer::fadeBus(Bus bus, f32 gain, f32 seconds) {
    BusFade& fade = m_buses[static_cast<usize>(bus)];
    fade.from = fade.current;
    fade.to = std::max(gain, 0.0F);
    fade.seconds = std::max(seconds, 0.0F);
    fade.elapsed = 0.0F;
    fade.active = true;
    fade.muteAtEnd = false;
    fade.unmuteAtStart = false;
}

void AudioMixer::fadeBusLowPass(Bus bus, f32 hz, f32 seconds) {
    TESERRA_ASSERT(bus != Bus::Master, "Master has no filter: sweep Music and Effects");
    FilterFade& fade = m_filters[static_cast<usize>(bus)];
    fade.from = fade.current;
    fade.offAtEnd = hz <= 0.0F;
    fade.to = fade.offAtEnd ? kOpenCutoffHz : std::clamp(hz, 20.0F, kOpenCutoffHz);
    fade.seconds = std::max(seconds, 0.0F);
    fade.elapsed = 0.0F;
    // Opening a filter that is not on changes nothing: no node, no sweep.
    fade.active = !(fade.offAtEnd && fade.from >= kOpenCutoffHz);
}

void AudioMixer::fadeBusReverb(Bus bus, f32 wet, f32 seconds) {
    TESERRA_ASSERT(bus != Bus::Master, "Master has no reverb: fade the reverb of Music and Effects");
    ReverbFade& fade = m_reverbs[static_cast<usize>(bus)];
    fade.from = fade.current;
    fade.to = std::clamp(wet, 0.0F, 1.0F);
    fade.seconds = std::max(seconds, 0.0F);
    fade.elapsed = 0.0F;
    // A bus with no reverb that is asked for none changes nothing: no node, no fade.
    fade.active = fade.from > 0.0F || fade.to > 0.0F;
}

bool AudioMixer::transitionTo(std::string_view name, f32 seconds) {
    const auto found = m_snapshots.find(name);
    if (found == m_snapshots.end()) {
        return false;
    }
    const MixSnapshot& snapshot = found->second;
    for (usize index = 0; index < kBusCount; ++index) {
        fadeBus(static_cast<Bus>(index), snapshot.gains[index], seconds);
        BusFade& fade = m_buses[index];
        fade.muteAtEnd = snapshot.muted[index];
        fade.unmuteAtStart = !snapshot.muted[index];
        if (static_cast<Bus>(index) != Bus::Master) {
            fadeBusLowPass(static_cast<Bus>(index), snapshot.lowPass[index], seconds);
            fadeBusReverb(static_cast<Bus>(index), snapshot.reverb[index], seconds);
        }
    }
    return true;
}

void AudioMixer::fadeVoice(AudioEngine& engine, VoiceHandle voice, f32 volume, f32 seconds, bool stopAtEnd) {
    if (!engine.isPlaying(voice)) {
        return;
    }
    VoiceFade fade;
    fade.voice = voice;
    fade.from = engine.volume(voice);
    fade.to = std::max(volume, 0.0F);
    fade.seconds = std::max(seconds, 0.0F);
    fade.stopAtEnd = stopAtEnd;
    // One fade of a voice at a time: the newest replaces the one that was going.
    std::erase_if(m_voices, [&](const VoiceFade& other) { return other.voice == voice; });
    m_voices.push_back(fade);
}

void AudioMixer::crossfade(AudioEngine& engine, VoiceHandle outgoing, VoiceHandle incoming, f32 seconds) {
    if (engine.isPlaying(incoming)) {
        const f32 target = engine.volume(incoming);
        engine.setVolume(incoming, 0.0F);
        fadeInEqualPower(engine, incoming, target, seconds);
    }
    fadeOutEqualPower(engine, outgoing, seconds);
}

VoiceHandle AudioMixer::crossfadeTo(AudioEngine& engine, VoiceHandle outgoing, const AudioClip& clip,
                                    PlayParams params, f32 seconds) {
    const f32 target = params.volume;
    params.volume = 0.0F;
    params.volumeVariation = 0.0F;
    const VoiceHandle incoming = engine.play(clip, params);
    if (incoming.isNull()) {
        return incoming; // the old voice goes on: better than silence
    }
    fadeInEqualPower(engine, incoming, target, seconds);
    fadeOutEqualPower(engine, outgoing, seconds);
    return incoming;
}

void AudioMixer::fadeInEqualPower(AudioEngine& engine, VoiceHandle voice, f32 volume, f32 seconds) {
    if (!engine.isPlaying(voice)) {
        return;
    }
    fadeVoice(engine, voice, volume, seconds);
    m_voices.back().from = 0.0F;
    m_voices.back().equalPower = true;
}

void AudioMixer::fadeOutEqualPower(AudioEngine& engine, VoiceHandle voice, f32 seconds) {
    if (!engine.isPlaying(voice)) {
        return;
    }
    fadeVoice(engine, voice, 0.0F, seconds, true);
    m_voices.back().equalPower = true;
}

bool AudioMixer::fading() const noexcept {
    return !m_voices.empty() ||
           std::ranges::any_of(m_buses, [](const BusFade& fade) { return fade.active; }) ||
           std::ranges::any_of(m_filters, [](const FilterFade& fade) { return fade.active; }) ||
           std::ranges::any_of(m_reverbs, [](const ReverbFade& fade) { return fade.active; });
}

void AudioMixer::update(AudioEngine& engine, f32 deltaSeconds) {
    const f32 dt = std::max(deltaSeconds, 0.0F);
    for (usize index = 0; index < kBusCount; ++index) {
        BusFade& fade = m_buses[index];
        const Bus bus = static_cast<Bus>(index);
        if (fade.active) {
            if (fade.unmuteAtStart && engine.isBusMuted(bus)) {
                engine.setBusMuted(bus, false);
            }
            fade.unmuteAtStart = false;
            fade.elapsed += dt;
            const f32 t = fade.seconds > 0.0F ? fade.elapsed / fade.seconds : 1.0F;
            fade.current = fade.from + ((fade.to - fade.from) * smooth(t));
            if (t >= 1.0F) {
                fade.current = fade.to;
                fade.active = false;
                if (fade.muteAtEnd) {
                    engine.setBusMuted(bus, true);
                    fade.muteAtEnd = false;
                }
            }
            fade.changed = true;
        }
        if (fade.changed) {
            engine.setBusVolume(bus, fade.current);
            fade.changed = false;
        }
    }
    for (usize index = 1; index < kBusCount; ++index) { // Master has no filter
        FilterFade& fade = m_filters[index];
        if (!fade.active) {
            continue;
        }
        const Bus bus = static_cast<Bus>(index);
        fade.elapsed += dt;
        const f32 t = fade.seconds > 0.0F ? fade.elapsed / fade.seconds : 1.0F;
        // Evenly in pitch: the logarithm of the cutoff moves along the smooth curve.
        fade.current = std::exp(std::lerp(std::log(fade.from), std::log(fade.to), smooth(t)));
        if (t >= 1.0F) {
            fade.current = fade.to;
            fade.active = false;
        }
        engine.setBusLowPass(bus, fade.active || !fade.offAtEnd ? fade.current : 0.0F);
    }
    for (usize index = 1; index < kBusCount; ++index) { // Master has no reverb
        ReverbFade& fade = m_reverbs[index];
        if (!fade.active) {
            continue;
        }
        const Bus bus = static_cast<Bus>(index);
        fade.elapsed += dt;
        const f32 t = fade.seconds > 0.0F ? fade.elapsed / fade.seconds : 1.0F;
        fade.current = fade.from + ((fade.to - fade.from) * smooth(t));
        if (t >= 1.0F) {
            fade.current = fade.to;
            fade.active = false;
        }
        engine.setBusReverb(bus, engine.busReverbRoomSize(bus), engine.busReverbDamping(bus), fade.current);
    }
    for (VoiceFade& fade : m_voices) {
        if (!engine.isPlaying(fade.voice)) {
            fade.seconds = -1.0F; // gone: drop the fade below
            continue;
        }
        fade.elapsed += dt;
        const f32 t = fade.seconds > 0.0F ? std::clamp(fade.elapsed / fade.seconds, 0.0F, 1.0F) : 1.0F;
        f32 level = 0.0F;
        if (fade.equalPower) {
            // Equal power: the gains of two crossfaded voices keep their squares adding to one.
            const f32 angle = t * 0.5F * std::numbers::pi_v<f32>;
            const bool rising = fade.to > fade.from;
            level = rising ? fade.to * std::sin(angle) : fade.from * std::cos(angle);
            if (!rising && t >= 1.0F) {
                level = fade.to;
            }
        } else {
            level = fade.from + ((fade.to - fade.from) * smooth(t));
        }
        engine.setVolume(fade.voice, level);
        if (t >= 1.0F) {
            if (fade.stopAtEnd) {
                engine.stop(fade.voice);
            }
            fade.seconds = -1.0F;
        }
    }
    std::erase_if(m_voices, [](const VoiceFade& fade) { return fade.seconds < 0.0F; });
}

} // namespace teserra::audio
