#pragma once

// The Timeline panel (docs/architecture/editor.md#timeline, #1034): the clip that the selected entity's
// AnimationPlayer plays (a `.tclip` file), one row for each animated field with its keys on a time ruler.
// Keys are added from the entity's values, moved by dragging, deleted, copied and given an easing curve; the
// ruler scrubs and Play plays the clip on the entity in the viewport without playing the game. Every change
// writes the file as a step of the document's history (Document::changeFile()), so undo takes it back.

#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/scene/property_clip_def.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::editor {

/// The clip of the selected entity, as a timeline.
class TimelinePanel final : public Panel {
public:
    /// Track rows made at most.
    static constexpr usize kMaxTracks = 32;
    /// Keys shown on a track at most.
    static constexpr usize kMaxKeys = 128;
    /// Keys snap to whole steps of this many seconds when they are dragged.
    static constexpr f32 kTimeStep = 0.01F;

    TimelinePanel();
    ~TimelinePanel() override;
    TimelinePanel(const TimelinePanel&) = delete;
    TimelinePanel& operator=(const TimelinePanel&) = delete;
    TimelinePanel(TimelinePanel&&) = delete;
    TimelinePanel& operator=(TimelinePanel&&) = delete;

    [[nodiscard]] std::string_view title() const noexcept override { return "Timeline"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Bottom; }
    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The clip shown, once a selected entity plays one that reads.
    [[nodiscard]] const scene::PropertyClipDef* clip() const noexcept { return m_def ? &*m_def : nullptr; }
    /// The clip file's virtual path; empty without a clip.
    [[nodiscard]] const std::string& clipPath() const noexcept { return m_path; }
    /// Where the playhead is, in seconds.
    [[nodiscard]] f32 time() const noexcept { return m_time; }
    /// Moves the playhead to `seconds`, showing the clip there on the entity.
    void setTime(Document& document, f32 seconds);
    /// Whether the clip plays in the viewport.
    [[nodiscard]] bool playing() const noexcept { return m_playing; }
    /// Moves a playing clip on by `seconds`, as each frame of the App does: for tests and tools that step it
    /// themselves.
    void advance(Document& document, f32 seconds);
    /// The selected track and key, if any.
    [[nodiscard]] std::optional<usize> selectedTrack() const noexcept { return m_track; }
    /// The selected key of the selected track, if any.
    [[nodiscard]] std::optional<usize> selectedKey() const noexcept { return m_key; }
    /// Selects key `key` of track `track`.
    void select(usize track, std::optional<usize> key) noexcept;

    /// Writes a key of the selected track at the playhead with the entity's value of the field now (a key at
    /// that time is replaced): set a value in the Inspector, then key it.
    void keyHere(Document& document);
    /// Deletes the selected key; a track left without keys goes too, unless it is the clip's last.
    void deleteKey(Document& document);
    /// Copies the selected key.
    void copyKey() noexcept;
    /// Pastes the copied key on the selected track at the playhead, if the field has as many floats.
    void pasteKey(Document& document);
    /// Moves the selected key to `seconds` (one step of the history with the same `gesture`, not 0).
    void moveKeyTo(Document& document, f32 seconds, u64 gesture = 0);
    /// Gives the selected key the next easing curve.
    void nextEase(Document& document);
    /// Adds a track for `target` with a key at the playhead of the entity's value of it.
    void addTrack(Document& document, std::string_view target);
    /// Makes a clip file for the selected entity that has none (`assets://<name>.tclip`, numbered if taken),
    /// with a key of its position at 0, and makes its AnimationPlayer play it, as a step of the history.
    void newClip(Document& document);

    /// The buttons of the bar.
    [[nodiscard]] ecs::Entity playButton() const noexcept { return m_play; }
    /// The button that stops the clip and goes back to its start.
    [[nodiscard]] ecs::Entity stopButton() const noexcept { return m_stop; }
    /// The button that keys the field at the playhead.
    [[nodiscard]] ecs::Entity keyButton() const noexcept { return m_keyButton; }
    /// The button that deletes the selected key.
    [[nodiscard]] ecs::Entity deleteButton() const noexcept { return m_delete; }
    /// The button that shows the selected key's easing and goes to the next.
    [[nodiscard]] ecs::Entity easeButton() const noexcept { return m_ease; }
    /// The button that shows the field a new track would animate, and goes to the next.
    [[nodiscard]] ecs::Entity targetButton() const noexcept { return m_target; }
    /// The button that adds a track for that field.
    [[nodiscard]] ecs::Entity addTrackButton() const noexcept { return m_addTrack; }
    /// The button that makes a clip for an entity without one.
    [[nodiscard]] ecs::Entity newClipButton() const noexcept { return m_newClip; }
    /// The words of the bar: the playhead's time, or what to do first.
    [[nodiscard]] ecs::Entity statusText() const noexcept { return m_status; }
    /// The ruler, which a press scrubs.
    [[nodiscard]] ecs::Entity ruler() const noexcept { return m_ruler; }
    /// The row of track `track`'s keys, if it shows.
    [[nodiscard]] ecs::Entity lane(usize track) const noexcept;
    /// The marker of key `key` of track `track`, if it shows.
    [[nodiscard]] ecs::Entity keyMarker(usize track, usize key) const noexcept;

private:
    struct Row {
        ecs::Entity row{};
        ecs::Entity label{};
        ecs::Entity lane{};
        ecs::Entity playhead{};
        std::vector<ecs::Entity> keys;
    };
    struct Saved;

    void buildBar(EditorContext& context, ecs::Entity root);
    // Follows the selection, and reads the clip again when its file changed.
    void follow(EditorContext& context);
    void readClip(Document& document);
    // Writes the clip as an edit of its file.
    void commit(Document& document, std::string label, u64 gesture = 0);
    void handleClicks(EditorContext& context);
    void handleMouse(EditorContext& context);
    void showRows(EditorContext& context);
    // The time at the UI x `x` on the lanes.
    [[nodiscard]] f32 timeAt(EditorContext& context, f32 x) const;
    [[nodiscard]] f32 span() const noexcept;
    [[nodiscard]] std::optional<ecs::Entity> entity(Document& document) const;
    // Shows the clip at the playhead on the entity, saving what it had first.
    void preview(Document& document);
    // Gives the entity back what it had before the preview, when `restore`.
    void endPreview(Document& document, bool restore);

    u64 m_entity = 0;
    std::string m_path;
    u32 m_version = 0;
    std::optional<scene::PropertyClipDef> m_def;
    std::shared_ptr<const scene::PropertyClip> m_clip;
    std::string m_error;
    f32 m_time = 0.0F;
    bool m_playing = false;
    std::optional<usize> m_track;
    std::optional<usize> m_key;
    std::optional<scene::ClipTrackDef> m_clipboard; // one key, with its field's width
    std::vector<std::string> m_targets;
    usize m_targetIndex = 0;
    std::vector<Saved> m_saved;
    bool m_previewing = false;
    u64 m_seenRevision = 0;
    bool m_scrubbing = false;
    bool m_dragging = false;
    u64 m_drags = 0;
    std::chrono::steady_clock::time_point m_lastFrame{};
    ecs::Entity m_play{};
    ecs::Entity m_stop{};
    ecs::Entity m_keyButton{};
    ecs::Entity m_delete{};
    ecs::Entity m_copy{};
    ecs::Entity m_paste{};
    ecs::Entity m_ease{};
    ecs::Entity m_loop{};
    ecs::Entity m_target{};
    ecs::Entity m_addTrack{};
    ecs::Entity m_newClip{};
    ecs::Entity m_status{};
    ecs::Entity m_rulerRow{};
    ecs::Entity m_ruler{};
    ecs::Entity m_rulerHead{};
    ecs::Entity m_rows{};
    std::vector<Row> m_rowEntities;
    ecs::EventCursor m_clickCursor;
    ecs::EventCursor m_toggleCursor;
};

} // namespace teserra::editor
