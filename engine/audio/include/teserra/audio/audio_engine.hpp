#pragma once
// Plays clips: voices mixed by miniaudio on its audio thread, into the sound device or offline
// (docs/architecture/audio.md, ADR-0027).

#include <teserra/audio/audio_clip.hpp>
#include <teserra/core/handle.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <memory>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

namespace teserra::audio {

/// A voice: one clip playing (AudioEngine::play()). Stale once the voice ends or is stopped.
using VoiceHandle = Handle<struct VoiceTag>;

/// Where the mix goes.
enum class Output : u8 {
    /// The system's default sound device; AudioEngine::create() fails without one.
    Device,
    /// Nowhere until AudioEngine::render() pulls it: for tests, tools and machines without sound.
    Offline,
};

/// Creation parameters of an AudioEngine.
struct AudioEngineConfig {
    /// The sound device, or an offline mix that render() pulls.
    Output output = Output::Device;
    /// The mix's sample rate; the device converts it if it runs at another.
    u32 sampleRate = 48'000;
    /// The mix's channels: 1 (mono) or 2 (stereo).
    u32 channels = 2;
    /// Voices that can play at once; beyond it, play() takes the place of a less important voice or fails.
    u32 maxVoices = 32;
    /// The seed of the pitch and volume variations (PlayParams), so a run can be repeated.
    u32 seed = 0x2545F491U;
    /// How far ahead a voice of a clip streamed from disk decodes, in milliseconds (50 to 10000): the most
    /// time the disk may stall without a gap, and the memory of each such voice (a second of 48 kHz stereo
    /// is 384 KB). The streaming thread tops the buffers up four times per this time.
    u32 streamBufferMilliseconds = 500;
};

/// A volume group that voices play into: Music and Effects feed Master, so players can turn the music down
/// without the effects (AudioEngine::setBusVolume()).
enum class Bus : u8 {
    /// Everything: Music, Effects and the voices played on Master directly.
    Master,
    /// Music and ambience, under Master.
    Music,
    /// Sound effects, the default of PlayParams::bus, under Master.
    Effects,
};

/// The number of buses.
inline constexpr usize kBusCount = 3;

/// How a voice plays its clip (AudioEngine::play()).
struct PlayParams {
    /// Linear gain: 1 plays the clip as it is, 0.5 at half its amplitude.
    f32 volume = 1.0F;
    /// Speed and pitch together: 2 plays twice as fast and an octave higher. Greater than 0.
    f32 pitch = 1.0F;
    /// Stereo balance from -1 (left only) to 1 (right only); 0 leaves the clip centered.
    f32 pan = 0.0F;
    /// Starts over at the end instead of ending.
    bool loop = false;
    /// The bus the voice plays into.
    Bus bus = Bus::Effects;
    /// Positional: panned and attenuated by `position` relative to the listener (setListenerPosition()),
    /// on top of `pan`. Off, the voice plays as it is wherever the listener is.
    bool spatial = false;
    /// A spatial voice's position in world units (Y up, listener facing -Z: +X is to the right).
    Vec3 position{};
    /// A spatial voice plays at full volume up to minDistance from the listener, fades linearly, and is
    /// silent from maxDistance on.
    f32 minDistance = 1.0F;
    /// The distance from the listener at which a spatial voice is silent; greater than minDistance.
    f32 maxDistance = 20.0F;
    /// How much the voice matters. When every voice is busy, a new one stops the least important, oldest
    /// voice and takes its place, if its own priority is higher; otherwise it is not played.
    u8 priority = 128;
    /// The most voices of this clip playing at once, 0 for no limit; beyond it the new one is not played.
    u32 maxInstances = 0;
    /// The shortest time in seconds between two starts of this clip, 0 for none; sooner, the new one is not
    /// played.
    f32 minInterval = 0.0F;
    /// Each start varies the pitch and the volume by up to this share either way (0.1: 90% to 110%), so a
    /// sound repeated often does not tick like a clock.
    f32 pitchVariation = 0.0F;
    /// Each start varies the volume by up to this share either way, as pitchVariation does the pitch.
    f32 volumeVariation = 0.0F;
};

/// What a playing voice is doing (AudioEngine::voices()), for a debug view.
struct VoiceInfo {
    /// The voice's handle.
    VoiceHandle handle{};
    /// The bus it plays into.
    Bus bus = Bus::Effects;
    /// Its volume, with what its start varied it by.
    f32 volume = 1.0F;
    /// Its pitch, with what its start varied it by.
    f32 pitch = 1.0F;
    /// Its priority (PlayParams::priority).
    u8 priority = 0;
    /// Whether it starts over at the end.
    bool loop = false;
    /// Whether it is positional.
    bool spatial = false;
    /// Seconds it has played.
    f32 seconds = 0.0F;
    /// The length of its clip in seconds; 0 when the length is not known.
    f32 length = 0.0F;
};

/// The settings of a bus's compressor (#833, part of #593), for AudioEngine::setBusCompressor().
struct CompressorSettings {
    /// The level over which the sound is turned down, in dB (0 is full scale).
    f32 thresholdDb = -18.0F;
    /// How much of the part over the threshold is cut: 4 is 4 : 1. 1 or less is off.
    f32 ratio = 1.0F;
    /// How long the reduction takes to come in, in seconds.
    f32 attackSeconds = 0.01F;
    /// How long it takes to let go, in seconds.
    f32 releaseSeconds = 0.1F;
    /// A gain added after the reduction, in dB.
    f32 makeupDb = 0.0F;

    /// Whether every setting is the same.
    friend constexpr bool operator==(const CompressorSettings&, const CompressorSettings&) = default;
};

/// Mixes voices into the sound device, or offline for render(). miniaudio does the mixing, resampling and
/// panning on its own audio thread; every function here is for the thread that created the engine (the App's
/// main thread) only, not for jobs (play() and update() assert it). Systems reach it through the audio::Audio
/// resource, which they declare with writesResource<audio::Audio>(), so two of them never run at once.
///
///     auto engine = audio::AudioEngine::create({});                 // the default device
///     audio::VoiceHandle voice = engine->play(clip, {.volume = 0.5F, .loop = true});
///     engine->update();                                             // once per frame
///     engine->stop(voice);
///
/// Starting a voice allocates a little (miniaudio's node for it, a decoder for a streamed clip, and the
/// buffer of a clip streamed from disk); a playing voice does not. Clips streamed from disk are read and
/// decoded on the engine's own streaming thread, a buffer ahead of the mix (ADR-0040); an offline mix reads
/// them while it renders, on the thread that calls render().
class AudioEngine {
public:
    /// Opens the default sound device, or prepares an offline mix. DeviceFailure when there is no device
    /// or it cannot be opened; InvalidArgument for a bad config.
    [[nodiscard]] static Result<std::unique_ptr<AudioEngine>> create(const AudioEngineConfig& config);
    /// Stops every voice and closes the device.
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;
    AudioEngine(AudioEngine&&) = delete;
    AudioEngine& operator=(AudioEngine&&) = delete;

    /// Where the mix goes, as created.
    [[nodiscard]] Output output() const noexcept { return m_output; }
    /// The mix's sample rate in frames per second.
    [[nodiscard]] u32 sampleRate() const noexcept { return m_sampleRate; }
    /// The mix's channels: 1 (mono) or 2 (stereo).
    [[nodiscard]] u32 channels() const noexcept { return m_channels; }
    /// Voices that can play at once (AudioEngineConfig::maxVoices).
    [[nodiscard]] u32 maxVoices() const noexcept;
    /// Voices that have not been reclaimed: playing, or ended since the last update().
    [[nodiscard]] u32 voiceCount() const noexcept;
    /// The voices that are playing, the oldest first (#775): for a debug view. It allocates, so call it for
    /// a window, not every frame of a game.
    [[nodiscard]] std::vector<VoiceInfo> voices() const;

    /// Starts a voice of `clip` with `params`. The voice shares the clip's samples, so `clip` may be
    /// released while it plays. Returns a null handle when the clip is empty, when `params` holds it back
    /// (maxInstances, minInterval), or when every voice is busy with sounds at least as important (a warning
    /// is logged once until a voice is free again).
    VoiceHandle play(const AudioClip& clip, const PlayParams& params = {});
    /// Stops a voice at once; nothing for a stale or null handle.
    void stop(VoiceHandle voice);
    /// Stops every voice.
    void stopAll();
    /// Whether the voice is still playing: false once it reached the end of a clip it does not loop, after
    /// stop(), and for stale or null handles.
    [[nodiscard]] bool isPlaying(VoiceHandle voice) const;
    /// A voice's volume, with what its start varied it by; 0 for a stale or null handle.
    [[nodiscard]] f32 volume(VoiceHandle voice) const;
    /// A voice's pitch, with what its start varied it by; 0 for a stale or null handle.
    [[nodiscard]] f32 pitch(VoiceHandle voice) const;
    /// Sets a voice's linear gain (PlayParams::volume); nothing for a stale or null handle.
    void setVolume(VoiceHandle voice, f32 volume);
    /// Sets a voice's speed and pitch (PlayParams::pitch), greater than 0; nothing for a stale or null
    /// handle.
    void setPitch(VoiceHandle voice, f32 pitch);
    /// Sets a voice's stereo balance from -1 to 1 (PlayParams::pan); nothing for a stale or null handle.
    void setPan(VoiceHandle voice, f32 pan);
    /// Makes a voice start over at the end, or end there (PlayParams::loop); nothing for a stale or null
    /// handle.
    void setLooping(VoiceHandle voice, bool loop);
    /// Makes a voice positional or not (PlayParams::spatial); nothing for a stale or null handle.
    void setSpatial(VoiceHandle voice, bool spatial);
    /// Moves a spatial voice (PlayParams::position); nothing for a stale or null handle.
    void setPosition(VoiceHandle voice, Vec3 position);
    /// Sets where a spatial voice starts to fade and where it is silent (PlayParams::minDistance and
    /// maxDistance); nothing for a stale or null handle.
    void setDistances(VoiceHandle voice, f32 minDistance, f32 maxDistance);

    /// Where spatial voices are heard from (default the origin). The listener faces -Z with +Y up, so in 2D
    /// a voice at a greater x than the listener is on the right.
    void setListenerPosition(Vec3 position);
    /// Where spatial voices are heard from.
    [[nodiscard]] Vec3 listenerPosition() const noexcept { return m_listener; }

    /// A bus's linear gain (default 1), applied to every voice of the bus; Master's applies to everything.
    void setBusVolume(Bus bus, f32 volume);
    /// A bus's linear gain, as last set.
    [[nodiscard]] f32 busVolume(Bus bus) const noexcept;
    /// Silences a bus without losing its volume.
    void setBusMuted(Bus bus, bool muted);
    /// Whether a bus is silenced (setBusMuted()).
    [[nodiscard]] bool isBusMuted(Bus bus) const noexcept;
    /// A low-pass filter on a bus (#773, part of #593): only sound below `cutoffHz` passes, which muffles it,
    /// as under water or behind a wall. 0 turns it off and takes it out of the signal path. The cutoff is
    /// kept from 20 Hz to 45 % of the sample rate and can change while the bus plays. Music and Effects only:
    /// Master has no filter (asserted), so a mix that is all muffled sets both.
    void setBusLowPass(Bus bus, f32 cutoffHz);
    /// A bus's low-pass cutoff in Hz, as last set (and kept in range); 0 for off.
    [[nodiscard]] f32 busLowPass(Bus bus) const noexcept;
    /// A high-pass filter on a bus: only sound above `cutoffHz` passes, which thins it, as through a radio.
    /// Otherwise like setBusLowPass().
    void setBusHighPass(Bus bus, f32 cutoffHz);
    /// A bus's high-pass cutoff in Hz, as last set (and kept in range); 0 for off.
    [[nodiscard]] f32 busHighPass(Bus bus) const noexcept;
    /// An echo on a bus (part of #593): the bus's sound comes back after `delaySeconds`, `decay` as loud each
    /// time (0.5: half, so a quarter after two repeats), `wet` is the share of the echo added to the dry
    /// sound. A `delaySeconds` of 0 or less, or a `wet` of 0, turns it off and takes it out of the signal
    /// path. The delay is kept from 1 ms to 2 s, `decay` from 0 to 0.95 (an echo that grows would never end)
    /// and `wet` from 0 to 1. The echo goes on after the voices that made it ended. Changing the delay while
    /// the bus plays restarts the echo (its tail is cut); `decay` and `wet` change smoothly. Music and
    /// Effects only: Master has no echo (asserted).
    void setBusEcho(Bus bus, f32 delaySeconds, f32 decay, f32 wet = 0.5F);
    /// A bus's echo delay in seconds, as last set (and kept in range); 0 for off.
    [[nodiscard]] f32 busEchoDelay(Bus bus) const noexcept;
    /// A bus's echo decay, as last set (and kept in range).
    [[nodiscard]] f32 busEchoDecay(Bus bus) const noexcept;
    /// A bus's echo share, as last set (and kept in range).
    [[nodiscard]] f32 busEchoWet(Bus bus) const noexcept;
    /// A reverb on a bus (#831, part of #593): the bus's sound gets the diffuse tail of a room. `roomSize`
    /// (0 to 1) sets how long the tail lasts, from a small room to a hall, `damping` (0 to 1) how fast its
    /// high frequencies die (a bare room at 0, one with carpets and curtains at 1) and `wet` (0 to 1) the
    /// share of the reverb added to the dry sound, which is not changed. A `wet` of 0 turns it off and takes
    /// it out of the signal path. Values out of range are kept in it, and all three can change while the bus
    /// plays. The tail goes on after the voices that made it ended and always dies away. It comes after the
    /// echo and before the filters. Music and Effects only: Master has no reverb (asserted).
    void setBusReverb(Bus bus, f32 roomSize, f32 damping, f32 wet = 0.3F);
    /// A bus's reverb room size, as last set (and kept in range).
    [[nodiscard]] f32 busReverbRoomSize(Bus bus) const noexcept;
    /// A bus's reverb damping, as last set (and kept in range).
    [[nodiscard]] f32 busReverbDamping(Bus bus) const noexcept;
    /// A bus's reverb share, as last set (and kept in range); 0 for off.
    [[nodiscard]] f32 busReverbWet(Bus bus) const noexcept;
    /// A compressor on a bus (#833, part of #593): sound over `thresholdDb` is turned down, so that a loud
    /// explosion does not drown a voice. A `ratio` of 4 lets 4 dB over the threshold through as 1 dB; a
    /// `ratio` of 1 or less is off and takes the compressor out of the signal path. The reduction follows
    /// the loudest channel of each frame, the same on all channels, with an `attackSeconds` to come in and
    /// a `releaseSeconds` to let go, and `makeupDb` is added afterwards to bring the quieter result back
    /// up. Values out of range are kept in it (threshold -60 to 0 dB, ratio up to 20, attack 0 to 1 s,
    /// release 1 ms to 5 s, makeup -24 to 24 dB), and all can change while the bus plays. It comes before
    /// the echo, so the echo and the reverb are not compressed. Music and Effects only: Master has no
    /// compressor (asserted).
    void setBusCompressor(Bus bus, const CompressorSettings& settings);
    /// A bus's compressor settings, as last set (and kept in range); a ratio of 1 for off.
    [[nodiscard]] CompressorSettings busCompressor(Bus bus) const noexcept;

    /// Frames of silence mixed in place of voices streamed from disk because their buffer was empty: the disk
    /// was slower than the music. 0 on a healthy machine; for a debug view and tests.
    [[nodiscard]] u64 streamUnderrunFrames() const noexcept;

    /// Reclaims the voices that ended, which makes their handles stale. Call it once per frame.
    void update();

    /// Mixes the next `frames.size() / channels()` frames into `frames`, interleaved. Offline output only
    /// (asserted); `frames` holds whole frames (asserted). Voices streamed from disk are read as it mixes, in
    /// steps of a quarter of their buffer, so they keep up at a pitch up to 2.
    void render(std::span<f32> frames);

private:
    struct Impl;

    AudioEngine(std::unique_ptr<Impl> impl, const AudioEngineConfig& config) noexcept;

    std::unique_ptr<Impl> m_impl;
    Output m_output;
    u32 m_sampleRate;
    u32 m_channels;
    Vec3 m_listener{};
    // The thread that created the engine, the only one that may play and update voices (asserted).
    std::thread::id m_owner = std::this_thread::get_id();
};

/// The App's audio engine for scene systems: the App puts it in every scene's world as a resource.
///
///     schedule.add(Phase::Update, "coins", [](ecs::SystemContext& ctx) {
///         ctx.resource<audio::Audio>().engine->play(coinClip);
///     }).writesResource<audio::Audio>();
struct Audio {
    /// The App's engine; null in a world without audio, such as a test's.
    AudioEngine* engine = nullptr;
};

/// The name of a bus: "Master", "Music" or "Effects".
[[nodiscard]] std::string_view busName(Bus bus) noexcept;

} // namespace teserra::audio
