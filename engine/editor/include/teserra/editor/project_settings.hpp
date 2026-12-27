#pragma once

// The project's settings in the editor (docs/architecture/editor.md#project-settings, #1032): a window over
// the panels, opened by Project on the top toolbar, with the settings of the project file that the player and
// an export read (ADR-0054). Apply writes the file as a step of the document's history (ADR-0053), so Undo
// takes it back with the scene's edits, and the next play outside the editor and the next export use it.
//
//   editor::ProjectSettingsWindow settings("project://hunt.tproject");
//   editor::addProjectSettingsAction(window, settings);
//   window.addOverlay(settings);

#include <teserra/core/result.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/panel.hpp>

#include <string>
#include <string_view>

namespace teserra::editor {

class EditorWindow;

/// The window of the project's settings.
class ProjectSettingsWindow final : public WindowPart {
public:
    /// The settings of the project file at `path`, a path of the document's files (DocumentOptions::files),
    /// such as "project://hunt.tproject". Empty for an editor without a project, where it never opens.
    explicit ProjectSettingsWindow(std::string path)
        : m_path(std::move(path)) {}

    /// The project file's path, as given.
    [[nodiscard]] std::string_view path() const noexcept { return m_path; }
    /// Opens the window on the next update, with the settings the file has then.
    void open() noexcept { m_wantOpen = !m_path.empty(); }
    /// Closes the window; what was not applied is dropped.
    void close() noexcept { m_wantOpen = false; }
    /// Whether the window is shown, or opens on the next update.
    [[nodiscard]] bool isOpen() const noexcept { return m_wantOpen; }

    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The window, a modal over the panels.
    [[nodiscard]] ecs::Entity dialog() const noexcept { return m_dialog; }
    /// The field of the game's name.
    [[nodiscard]] ecs::Entity nameField() const noexcept { return m_name; }
    /// The fields of the window's width and height in pixels.
    [[nodiscard]] ecs::Entity widthField() const noexcept { return m_width; }
    /// The field of the window's height.
    [[nodiscard]] ecs::Entity heightField() const noexcept { return m_height; }
    /// The check of whether the player can resize the window.
    [[nodiscard]] ecs::Entity resizableCheck() const noexcept { return m_resizable; }
    /// The field of the first scene, an "assets://" path.
    [[nodiscard]] ecs::Entity firstSceneField() const noexcept { return m_firstScene; }
    /// The field of the name of the game's save folder.
    [[nodiscard]] ecs::Entity saveFolderField() const noexcept { return m_saveFolder; }
    /// Apply: writes the settings to the project file.
    [[nodiscard]] ecs::Entity applyButton() const noexcept { return m_apply; }
    /// Close.
    [[nodiscard]] ecs::Entity closeButton() const noexcept { return m_close; }
    /// The line that says what Apply did or why it did not.
    [[nodiscard]] ecs::Entity statusText() const noexcept { return m_status; }

private:
    // Shows the file's settings in the fields; false (with the reason on the status line) when it does not
    // read.
    bool load(EditorContext& context);
    // Writes the fields to the file, as a step of the history.
    Result<void> apply(EditorContext& context);

    std::string m_path;
    bool m_wantOpen = false;
    bool m_shown = false;
    u64 m_loadedRevision = 0;
    ecs::Entity m_dialog{};
    ecs::Entity m_name{};
    ecs::Entity m_width{};
    ecs::Entity m_height{};
    ecs::Entity m_resizable{};
    ecs::Entity m_firstScene{};
    ecs::Entity m_saveFolder{};
    ecs::Entity m_apply{};
    ecs::Entity m_close{};
    ecs::Entity m_status{};
    ecs::EventCursor m_clickCursor;
    ecs::EventCursor m_dismissCursor;
};

/// Adds the action "project.settings", "Project", which opens `settings`, to `window`'s top toolbar (the
/// labeled one, before its right end) and to the Edit menu. It is greyed out while the game plays and when
/// the editor has no project. `settings` must outlive the action.
void addProjectSettingsAction(EditorWindow& window, ProjectSettingsWindow& settings);

} // namespace teserra::editor
