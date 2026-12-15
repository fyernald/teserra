#include <teserra/audio/sound_container.hpp>

#include <teserra/core/assert.hpp>

#include <numeric>
#include <span>
#include <utility>

namespace teserra::audio {

SoundContainer::SoundContainer(std::vector<AudioClip> clips, const SoundContainerParams& params)
    : m_clips(std::move(clips)), m_order(params.order), m_seed(params.seed), m_random(params.seed) {
}

void SoundContainer::add(AudioClip clip) {
    m_clips.push_back(std::move(clip));
    startRound();
}

const AudioClip& SoundContainer::clip(usize index) const {
    TESERRA_ASSERT(index < m_clips.size(), "Clip {} of a SoundContainer of {}", index, m_clips.size());
    return m_clips[index];
}

usize SoundContainer::next() {
    TESERRA_ASSERT(!m_clips.empty(), "Cannot pick a clip from an empty SoundContainer");
    usize index = 0;
    switch (m_order) {
        case PickOrder::Random:
            index = pickRandom();
            break;
        case PickOrder::Shuffle:
            if (m_played >= m_round.size()) {
                newRound();
            }
            index = m_round[m_played++];
            break;
        case PickOrder::Sequence:
            if (m_played >= m_clips.size()) {
                m_played = 0;
            }
            index = m_played++;
            break;
    }
    m_last = index;
    return index;
}

VoiceHandle SoundContainer::play(AudioEngine& engine, const PlayParams& params) {
    if (m_clips.empty()) {
        return {};
    }
    return engine.play(m_clips[next()], params);
}

void SoundContainer::startRound() noexcept {
    m_round.clear();
    m_played = 0;
}

void SoundContainer::reset() {
    m_random = Random{m_seed};
    m_last = kNone;
    startRound();
}

usize SoundContainer::pickRandom() {
    const usize count = m_clips.size();
    if (m_last == kNone || count == 1) {
        return static_cast<usize>(m_random.range(0, static_cast<i32>(count) - 1));
    }
    // One of the others: pick among count - 1 and step over the last one.
    const auto pick = static_cast<usize>(m_random.range(0, static_cast<i32>(count) - 2));
    return pick >= m_last ? pick + 1 : pick;
}

void SoundContainer::newRound() {
    m_round.resize(m_clips.size());
    std::iota(m_round.begin(), m_round.end(), usize{0});
    m_random.shuffle(std::span<usize>{m_round});
    if (m_round.size() > 1 && m_round.front() == m_last) {
        const auto other = static_cast<usize>(m_random.range(1, static_cast<i32>(m_round.size()) - 1));
        std::swap(m_round.front(), m_round[other]);
    }
    m_played = 0;
}

Playlist::Playlist(std::vector<AudioClip> tracks, const PlaylistParams& params)
    : m_tracks(std::move(tracks), {.order = params.order, .seed = params.seed}),
      m_params(params.params),
      m_repeat(params.repeat) {
    m_params.loop = false;
}

void Playlist::start(AudioEngine& engine) {
    engine.stop(m_voice);
    m_voice = {};
    m_tracks.startRound();
    m_inRound = 0;
    m_active = !m_tracks.empty();
    if (m_active) {
        playNext(engine);
    }
}

void Playlist::stop(AudioEngine& engine) {
    engine.stop(m_voice);
    m_voice = {};
    m_active = false;
}

void Playlist::skip(AudioEngine& engine, bool stopCurrent) {
    if (!m_active) {
        return;
    }
    if (stopCurrent) {
        engine.stop(m_voice);
    }
    playNext(engine);
}

void Playlist::update(AudioEngine& engine) {
    if (m_active && !engine.isPlaying(m_voice)) {
        playNext(engine);
    }
}

usize Playlist::track() const {
    TESERRA_ASSERT(m_played, "The Playlist has not played a track yet");
    return m_track;
}

void Playlist::playNext(AudioEngine& engine) {
    if (m_inRound == m_tracks.size()) {
        if (!m_repeat) {
            m_voice = {};
            m_active = false;
            return;
        }
        m_inRound = 0;
    }
    m_track = m_tracks.next();
    ++m_inRound;
    m_played = true;
    m_voice = engine.play(m_tracks.clip(m_track), m_params);
}

} // namespace teserra::audio
