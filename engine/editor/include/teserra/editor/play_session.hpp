#pragma once

// Playing the scene of a document in the editor (docs/architecture/editor.md#play, #1024): a copy of it runs
// with the systems of the game, and stopping throws the copy away. Headless, like the document: a tool shows
// the scene of shown() and runs it while running(), such as in the App's game view.
//
//   editor::PlaySession session(document, addGameSystems);  // the function the game adds its systems with
//   session.play();                                         // from the Play button
//   // each frame, in the App's update callback:
//   session.update();
//   app.setGameView({..., .scene = &session.shown().scene(), .running = session.running(),
//                    .singleStep = session.stepping()});

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/scene/scene.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace teserra::editor {

/// What a PlaySession does.
enum class PlayState : u8 {
    /// Nothing plays: the document is edited.
    Stopped,
    /// The copy of the scene runs.
    Playing,
    /// The copy stands still, or runs the one frame of PlaySession::step().
    Paused,
};

/// Plays the scene of a document: a copy, made from the document as it is now with nothing written to disk,
/// so that whatever the game or the user does to it leaves the document, its history and its selection alone.
class PlaySession {
public:
    /// Plays the scene of `document`, which must outlive the session. `setup` adds the systems, events and
    /// resources of the game to the scene before its entities are read, as the game does for a level; it runs
    /// for each play. Entities it makes are not kept: what the scene holds comes from the document, and a
    /// Startup system can add to it. Without `setup` only the engine's systems run.
    explicit PlaySession(Document& document, std::function<void(scene::Scene&)> setup = {});

    PlaySession(const PlaySession&) = delete;
    PlaySession& operator=(const PlaySession&) = delete;
    PlaySession(PlaySession&&) = delete;
    PlaySession& operator=(PlaySession&&) = delete;
    /// Ends the play at once: the App must not show its scene any more.
    ~PlaySession();

    /// Starts playing a new copy of the scene, or goes on after pause(). An error, a scene that cannot be
    /// written or read, leaves the session stopped.
    Result<void> play();
    /// Holds the copy where it is until play(), step() or stop(). Nothing when stopped.
    void pause() noexcept;
    /// Runs one frame of the copy and holds it again; one that plays is paused after that frame. Nothing when
    /// stopped.
    void step() noexcept;
    /// Ends the play: the copy is emptied, which stops its sounds, and shown() is the document again. The
    /// emptied scene itself is kept for this frame and the next, as the App may still use it in its frame.
    void stop();
    /// To be called once per frame, from the App's update callback, before or after the calls above: ends a
    /// step() whose frame has run, and lets go of the copies stopped before this frame.
    void update();

    /// The slowest and the fastest speed of setSpeed().
    static constexpr f32 kMinSpeed = 0.1F;
    /// The fastest speed of setSpeed().
    static constexpr f32 kMaxSpeed = 4.0F;
    /// How fast the game runs: its time scale (scene::Time::timeScale()), 1 for real time. Kept from one play
    /// to the next; the document's scene and the editor's window always run in real time.
    [[nodiscard]] f32 speed() const noexcept { return m_speed; }
    /// Sets speed(), kept between kMinSpeed and kMaxSpeed; a game that plays changes speed from its next
    /// frame.
    void setSpeed(f32 speed) noexcept;

    /// Whether the scene is stopped, playing or paused.
    [[nodiscard]] PlayState state() const noexcept { return m_state; }
    /// Whether the systems of the copy run in the next frame: it plays, or a step is to be made. For
    /// engine::GameView::running.
    [[nodiscard]] bool running() const noexcept { return m_state == PlayState::Playing || m_stepping; }

    /// Whether the next frame of the copy is the one of a step(). For engine::GameView::singleStep, which
    /// makes it one fixed step long.
    [[nodiscard]] bool stepping() const noexcept { return m_stepping; }

    /// What a tool shows and edits now: the copy while it plays or is paused, and the document otherwise. The
    /// copy is a document of its own, with the same stable ids and the selection the play started with, so
    /// the same panels work on it; its edits are lost when it stops, and it has no path, so it is not saved
    /// over the file.
    [[nodiscard]] Document& shown() noexcept;

private:
    struct Copy;

    Document& m_document;
    std::function<void(scene::Scene&)> m_setup;
    std::unique_ptr<Copy> m_copy;
    std::vector<std::unique_ptr<Copy>> m_stopped;
    PlayState m_state = PlayState::Stopped;
    f32 m_speed = 1.0F;
    bool m_stepping = false;
    // The frame of the copy in which step() was called: the step has run once the copy is past it.
    u64 m_stepFrame = 0;
};

/// The speed after `speed` in the toolbar's steps (0.1, 0.25, 0.5, 1, 2, 3 and 4 times): the next faster one,
/// or kMaxSpeed.
[[nodiscard]] f32 fasterSpeed(f32 speed) noexcept;
/// The next slower speed of those steps, or kMinSpeed.
[[nodiscard]] f32 slowerSpeed(f32 speed) noexcept;
/// "0.5x": how the toolbar shows `speed`.
[[nodiscard]] std::string speedText(f32 speed);

} // namespace teserra::editor
