#pragma once

// The dialog that picks a scene file to open or a name to save under: the folders and scene files of a
// directory, a field for the name, and the way up. Drawn inside an ImGui popup by FilePrompts. A platform's
// own dialog can take its place later without changing the prompts.

#include <optional>
#include <string>
#include <vector>

namespace teserra::editor::detail {

class FileBrowser {
public:
    /// The extension of the files it lists, with its dot.
    static constexpr const char* kExtension = ".tscene";

    explicit FileBrowser(std::string directory);

    /// Starts a dialog: picking a file that exists (`save` false) or a name to save under, starting from
    /// `suggested` (a path, or empty).
    void start(bool save, const std::string& suggested);
    /// Draws the dialog's content; returns the path picked, once, or an empty path when it was cancelled.
    [[nodiscard]] std::optional<std::string> draw();
    /// The directory it shows.
    [[nodiscard]] const std::string& directory() const noexcept { return m_directory; }

private:
    void list();
    [[nodiscard]] std::string picked() const;

    std::string m_directory;
    std::string m_name;
    std::vector<std::string> m_folders;
    std::vector<std::string> m_scenes;
    bool m_save = false;
};

} // namespace teserra::editor::detail
