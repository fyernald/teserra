#pragma once

// Replays (docs/architecture/ecs.md#determinism, #605): the input of a run, frame by frame, with the length
// of each frame, in a small binary file. With the seed of the run and a simulation that depends on nothing
// else, playing the input back gives the same game. Independent of the window backend.
//
//   ReplayRecorder recorder{{.seed = app.seed(), .game = "Lantern Rush", .engine = "0.3.5"}};
//   recorder.recordFrame(frameTimer.delta(), events);          // each frame, with the events that came
//   write(path, serializeReplay(recorder.replay()));
//
//   Result<Replay> replay = parseReplay(bytes);
//   ReplayPlayer player{std::move(*replay)};
//   while (const ReplayFrame* frame = player.next()) { ... }   // the same frames, in order

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/event.hpp>

#include <chrono>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace teserra::platform {

/// The version of the file format that serializeReplay() writes. Version 2 adds the kind of a connected
/// gamepad (#583), version 3 the state hashes (#605), version 4 whether a service's overlay was open
/// (#934); parseReplay() still reads versions 1 to 3, whose gamepads come out as GamepadKind::Generic
/// (versions 1), whose frames have no hashes (versions 1 and 2) and no overlay.
inline constexpr u32 kReplayVersion = 4;

/// What a replay says about the run it came from.
struct ReplayHeader {
    /// The seed of the run (`App::seed()`), so the random numbers are the same.
    u64 seed = 0;
    /// The name of the game and the engine version that recorded it: a replay is only promised to repeat on
    /// the same build, and these say which one.
    std::string game;
    /// The engine version that recorded it.
    std::string engine;
    /// What each of a frame's `stateHashes` covers, in their order: the names of the components and
    /// resources hashed (scene::StateHasher::names()). Empty when the run kept no hashes.
    std::vector<std::string> stateNames{};

    /// Whether every field is equal.
    friend bool operator==(const ReplayHeader&, const ReplayHeader&) = default;
};

/// One frame of the run: how long it was and the input that came during it.
struct ReplayFrame {
    /// The frame's length: what the fixed-step accumulator and `Time` were fed.
    std::chrono::nanoseconds delta{0};
    /// The input events of the frame (see isReplayEvent()), in order.
    std::vector<Event> events;
    /// The hashes of the simulation's state at the end of the frame, one per ReplayHeader::stateNames, so a
    /// replay that drifts can say where; empty for a frame without them.
    std::vector<u64> stateHashes{};
    /// Whether a service's overlay (Steam's) was open in the frame: it stops game time and releases the held
    /// keys (App::isOverlayPaused()), which a replay does again where the recorded run did.
    bool overlayActive = false;

    /// Whether the lengths, the events, the hashes and the overlays are equal.
    friend bool operator==(const ReplayFrame&, const ReplayFrame&) = default;
};

/// A whole recorded run: what it came from and each of its frames.
struct Replay {
    /// The seed, the game and the engine of the run, and what its hashes cover.
    ReplayHeader header;
    /// Every frame of the run, in order.
    std::vector<ReplayFrame> frames;

    /// Whether the headers and every frame are equal.
    friend bool operator==(const Replay&, const Replay&) = default;
};

/// The frame count of a replay written while its run goes on (CrashReplayWriter, from version 3): the frames
/// go to the end of the file, and a last frame that the end of the file cuts short is left out.
inline constexpr u32 kOpenEndedReplay = 0xFFFFFFFFU;

/// Whether a replay keeps `event`: keys, mouse buttons, movement and scrolling, text, focus, and gamepad
/// connections, buttons and axes. Events of the window itself (a resize, a close request) belong to the
/// machine, not to the game's input, and are left out.
[[nodiscard]] bool isReplayEvent(const Event& event) noexcept;

/// The file's bytes: a magic number, the version, the header, and each frame as its length and its events in
/// fixed-size little-endian fields, the same on every platform.
[[nodiscard]] std::vector<std::byte> serializeReplay(const Replay& replay);
/// The start of a replay file: the magic number, the version, `header` and `frameCount`, which is the number
/// of frames that follow or kOpenEndedReplay. serializeReplay() is it followed by each frame.
[[nodiscard]] std::vector<std::byte> serializeReplayHeader(const ReplayHeader& header, u32 frameCount);
/// Appends one frame to `bytes`, as serializeReplay() writes it: its length, the replay events of `events`,
/// its state hashes and whether an overlay was open.
void serializeReplayFrame(std::chrono::nanoseconds delta, std::span<const Event> events,
                          std::span<const u64> stateHashes, bool overlayActive,
                          std::vector<std::byte>& bytes);
/// The replay in `bytes`. Fails with InvalidData for bytes that are not a replay, a truncated one (but for
/// the last frame of an open-ended one, kOpenEndedReplay), or one with an event or version this build does
/// not know (a replay of a newer engine).
[[nodiscard]] Result<Replay> parseReplay(std::span<const std::byte> bytes);

/// Collects the frames of a run.
class ReplayRecorder {
public:
    /// A recorder of a run with `header`, without frames yet.
    explicit ReplayRecorder(ReplayHeader header) { m_replay.header = std::move(header); }

    /// Adds a frame of length `delta` with the replay events of `events` (the others are dropped), in which a
    /// service's overlay was open if `overlayActive`.
    void recordFrame(std::chrono::nanoseconds delta, std::span<const Event> events,
                     bool overlayActive = false);
    /// Gives the last recorded frame its state hashes; does nothing before the first frame.
    void setStateHashes(std::span<const u64> hashes);
    /// Says what the frames' state hashes cover (ReplayHeader::stateNames).
    void setStateNames(std::vector<std::string> names) { m_replay.header.stateNames = std::move(names); }

    /// The run as recorded so far, for serializeReplay().
    [[nodiscard]] const Replay& replay() const noexcept { return m_replay; }
    /// How many frames were recorded.
    [[nodiscard]] usize frameCount() const noexcept { return m_replay.frames.size(); }

private:
    Replay m_replay;
};

/// Hands out the frames of a replay in order.
class ReplayPlayer {
public:
    /// A player of `replay`, at its first frame.
    explicit ReplayPlayer(Replay replay)
        : m_replay(std::move(replay)) {}

    /// The next frame, or nullptr after the last. The pointer stays valid until the player is destroyed.
    [[nodiscard]] const ReplayFrame* next() noexcept {
        return m_next < m_replay.frames.size() ? &m_replay.frames[m_next++] : nullptr;
    }
    /// Whether every frame was handed out.
    [[nodiscard]] bool finished() const noexcept { return m_next >= m_replay.frames.size(); }
    /// How many frames were handed out.
    [[nodiscard]] usize position() const noexcept { return m_next; }
    /// What the replay says about the run it came from: its seed comes before the first frame.
    [[nodiscard]] const ReplayHeader& header() const noexcept { return m_replay.header; }
    /// How many frames the replay has.
    [[nodiscard]] usize frameCount() const noexcept { return m_replay.frames.size(); }

private:
    Replay m_replay;
    usize m_next = 0;
};

} // namespace teserra::platform
