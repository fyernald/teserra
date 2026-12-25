#pragma once

// What the dialog that picks a scene file to open or a name to save under shows: the folders and scene files
// of a directory, the name, and the way up. FilePrompts builds the dialog from it. A platform's own dialog
// can take its place later without changing the prompts.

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
    /// Goes into the folder `folder` of the directory.
    void enter(const std::string& folder);
    /// Goes to the directory's parent, if it has one.
    void up();
    /// The path picked: the directory and the name, with the extension added when saving.
    [[nodiscard]] std::string picked() const;
    /// Whether the dialog can finish: a name to save under, or the name of a scene file to open.
    [[nodiscard]] bool usable() const;

    /// The directory it shows.
    [[nodiscard]] const std::string& directory() const noexcept { return m_directory; }
    /// The folders of the directory, sorted.
    [[nodiscard]] const std::vector<std::string>& folders() const noexcept { return m_folders; }
    /// The scene files of the directory, sorted.
    [[nodiscard]] const std::vector<std::string>& scenes() const noexcept { return m_scenes; }
    /// The file's name.
    [[nodiscard]] std::string& name() noexcept { return m_name; }
    /// Whether it picks a name to save under.
    [[nodiscard]] bool saving() const noexcept { return m_save; }

private:
    void list();

    std::string m_directory;
    std::string m_name;
    std::vector<std::string> m_folders;
    std::vector<std::string> m_scenes;
    bool m_save = false;
};

} // namespace teserra::editor::detail
