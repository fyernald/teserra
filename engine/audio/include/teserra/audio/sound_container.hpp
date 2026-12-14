#pragma once

// Sounds that pick a clip each time they play (docs/architecture/audio.md#containers-and-playlists, part of
// #593): a SoundContainer holds a few takes of one sound, such as footsteps, and picks one per play() so that
// a sound repeated often does not repeat the same take; a Playlist plays tracks one after another.
//
//   SoundContainer steps({step1, step2, step3}, {.order = PickOrder::Random, .seed = 7});
//   steps.play(engine, {.pitchVariation = 0.05F});                        // one of the three, not the last
//
//   Playlist music({calm, tense, calm2}, {.order = PickOrder::Shuffle, .params = {.bus = Bus::Music}});
//   music.start(engine);
//   ...
//   music.update(engine);                                                 // once a frame: the next track
//
// Main thread, like the engine. Picking is deterministic for a seed (teserra::Random).

#include <teserra/audio/audio_clip.hpp>
#include <teserra/audio/audio_engine.hpp>
#include <teserra/core/random.hpp>
#include <teserra/core/types.hpp>

#include <vector>

namespace teserra::audio {

/// How a SoundContainer picks the clip it plays next.
enum class PickOrder : u8 {
    /// Any clip but the one played last, evenly.
    Random,
    /// Every clip once per round in a random order, and the first of a round is never the last of the round
    /// before.
    Shuffle,
    /// The clips in the order they were added, from the first again after the last.
    Sequence,
};

/// How a SoundContainer picks.
struct SoundContainerParams {
    /// How the next clip is chosen.
    PickOrder order = PickOrder::Random;
    /// The seed of the picks: the same seed picks the same clips in the same order.
    u64 seed = 1;
};

/// A few clips of one sound that take turns: play() picks one by its PickOrder and plays it. With one clip
/// it always plays that clip; empty, it plays nothing.
class SoundContainer {
public:
    /// An empty container: it plays nothing.
    SoundContainer() = default;
    /// A container of `clips` that picks by `params`.
    explicit SoundContainer(std::vector<AudioClip> clips, const SoundContainerParams& params = {});

    /// Adds a clip, and starts a new round (startRound()) so that the round includes it.
    void add(AudioClip clip);

    /// The number of clips.
    [[nodiscard]] usize size() const noexcept { return m_clips.size(); }
    /// Whether there is no clip to play.
    [[nodiscard]] bool empty() const noexcept { return m_clips.empty(); }
    /// How the next clip is chosen.
    [[nodiscard]] PickOrder order() const noexcept { return m_order; }
    /// The clip at `index`, in the order they were added.
    [[nodiscard]] const AudioClip& clip(usize index) const;

    /// Picks the next clip and returns its index; the container must not be empty.
    usize next();
    /// Picks the next clip and plays it with `params`. A null handle when the container is empty or the
    /// engine does not play it (every voice busy, maxInstances, minInterval).
    VoiceHandle play(AudioEngine& engine, const PlayParams& params = {});
    /// Starts a new round: Sequence goes back to the first clip and Shuffle shuffles a new order. Random
    /// has no rounds.
    void startRound() noexcept;
    /// Starts the picks over as a new container of the same seed would.
    void reset();

private:
    // The index of a clip in a Random pick that is not `m_last`.
    usize pickRandom();
    // Shuffles a new round into m_round, keeping `m_last` from coming first.
    void newRound();

    std::vector<AudioClip> m_clips;
    // The order of the current Shuffle round, and how much of it was played.
    std::vector<usize> m_round;
    usize m_played = 0;
    // The index played last; kNone before the first pick.
    static constexpr usize kNone = ~usize{0};
    usize m_last = kNone;
    PickOrder m_order = PickOrder::Random;
    u64 m_seed = 1;
    Random m_random{1};
};

/// How a Playlist plays.
struct PlaylistParams {
    /// The order of the tracks; Sequence plays them as listed.
    PickOrder order = PickOrder::Sequence;
    /// After a round of every track, another round; off, the playlist stops after one.
    bool repeat = true;
    /// The seed of Random and Shuffle orders.
    u64 seed = 1;
    /// How each track plays: on the Music bus by default. `loop` is ignored, as a looping track never ends.
    PlayParams params{.bus = Bus::Music};
};

/// Tracks that play one after another: start() plays the first, and update(), once a frame, starts the next
/// when the one playing ends. The next one starts in the frame after the end, so a short gap of up to a frame
/// separates two tracks; crossfade them with an AudioMixer by calling skip() early. A track the engine does
/// not play (every voice busy, an empty clip) counts as ended, and the next update() moves on.
class Playlist {
public:
    /// An empty playlist: start() plays nothing.
    Playlist() = default;
    /// A playlist of `tracks` that plays by `params`.
    explicit Playlist(std::vector<AudioClip> tracks, const PlaylistParams& params = {});

    /// Plays the first track of a new round (startRound()), after stopping the one playing.
    void start(AudioEngine& engine);
    /// Stops the track playing; update() then starts nothing until start().
    void stop(AudioEngine& engine);
    /// Stops the track playing and plays the next one now; it ends the playlist after the last track of a
    /// round that does not repeat. `stopCurrent` false leaves the current one playing, for a crossfade.
    void skip(AudioEngine& engine, bool stopCurrent = true);
    /// Starts the next track when the one playing ended. Call it once a frame, after AudioEngine::update().
    void update(AudioEngine& engine);

    /// Whether a track is playing or about to: between start() and stop() or the end of the last round.
    [[nodiscard]] bool active() const noexcept { return m_active; }
    /// The voice of the track playing; null when none is.
    [[nodiscard]] VoiceHandle voice() const noexcept { return m_voice; }
    /// The index of the track playing or played last; the playlist must have played one.
    [[nodiscard]] usize track() const;
    /// The number of tracks.
    [[nodiscard]] usize size() const noexcept { return m_tracks.size(); }

private:
    // Plays the next track, or ends the playlist after a round that does not repeat.
    void playNext(AudioEngine& engine);

    SoundContainer m_tracks;
    PlayParams m_params;
    VoiceHandle m_voice;
    usize m_track = 0;
    // Tracks started in this round.
    usize m_inRound = 0;
    bool m_repeat = true;
    bool m_active = false;
    bool m_played = false;
};

} // namespace teserra::audio
