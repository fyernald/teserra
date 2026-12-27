#pragma once

// Where the panels of an editor's window are docked, kept in a file of the editor's own settings
// (docs/architecture/editor.md#the-window, #1022): read when the editor starts, written each time the user
// changes the layout and when the editor closes, so the window opens as it was left.
//
//   editor::LayoutFile layout(window, platform.fileSystem(), userData + "/layout.json");
//   layout.load();             // before window.build()
//   layout.saveIfChanged();    // every frame, after window.update()
//   layout.save();             // when the editor closes

#include <teserra/core/result.hpp>

#include <string>
#include <string_view>

namespace teserra::platform {
class FileSystem;
} // namespace teserra::platform

namespace teserra::editor {

class EditorWindow;

/// The file that keeps the layout of a window's dock. The window and the file system outlive it.
class LayoutFile {
public:
    /// The layout of `window`, read from and written to `path` through `files`. An empty path keeps nothing:
    /// load() reads nothing and the saves write nothing.
    LayoutFile(EditorWindow& window, platform::FileSystem& files, std::string path);

    /// Where the layout is kept.
    [[nodiscard]] std::string_view path() const noexcept { return m_path; }

    /// Docks the window's panels as the file says, before or after build(). Returns whether it did: without
    /// a file, or with one that holds no layout, the window keeps the layout it has.
    bool load();
    /// Writes the layout if the user changed it since the last call (EditorWindow::takeLayoutChanged()).
    /// Call it every frame after the window's update(). Returns whether it wrote.
    ///
    /// Errors: those of writing the file; the next change tries again.
    Result<bool> saveIfChanged();
    /// Writes the layout now, as when the editor closes.
    ///
    /// Errors: those of writing the file.
    Result<void> save();

private:
    EditorWindow& m_window;
    platform::FileSystem& m_files;
    std::string m_path;
};

} // namespace teserra::editor
