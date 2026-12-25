#pragma once

// The window's side of the files (docs/architecture/editor.md#files, #1022): File > New, Open, Save, Save As
// and Quit, the dialogs that pick a file, the question before unsaved changes are lost, the offer to recover
// an autosave, and the autosave's clock. The reading and writing is SceneFiles'.
//
//   editor::FilePrompts prompts(files, projectDirectory);
//   editor::addFileActions(window, prompts);
//   window.addOverlay([&](editor::EditorContext& context) { prompts.draw(context); });
//   app.run(scene, {.update = ..., .onCloseRequest = [&](engine::App& app) { return prompts.requestQuit(app);
//   }});

#include <teserra/core/types.hpp>

#include <memory>
#include <string>
#include <string_view>

namespace teserra::engine {
class App;
} // namespace teserra::engine

namespace teserra::editor {

class EditorWindow;
class SceneFiles;
struct EditorContext;

namespace detail {
class FileBrowser;
} // namespace detail

/// The file commands of the editor's window. Each one that would drop unsaved changes asks first: Save, Don't
/// save or Cancel. The questions and dialogs are drawn by draw(), so the commands only start them.
class FilePrompts {
public:
    /// The prompts of `files`, whose dialogs start in `directory`. `files` must outlive them.
    FilePrompts(SceneFiles& files, std::string directory);
    ~FilePrompts();
    FilePrompts(const FilePrompts&) = delete;
    FilePrompts& operator=(const FilePrompts&) = delete;
    FilePrompts(FilePrompts&&) = delete;
    FilePrompts& operator=(FilePrompts&&) = delete;

    /// File > New: an empty scene.
    void newScene();
    /// File > Open: picks a scene file in a dialog.
    void openScene();
    /// Opens the scene file at `path`, offering its autosave when one was written after it.
    void openScene(std::string path);
    /// File > Save: Save As for a scene without a file.
    void save();
    /// File > Save As: picks the file in a dialog.
    void saveAs();
    /// File > Quit: quits the App the window is drawn for once nothing would be lost. Does nothing before the
    /// first draw() with an App.
    void quit();
    /// For AppCallbacks::onCloseRequest: true when nothing would be lost, otherwise asks and quits `app`
    /// later.
    [[nodiscard]] bool requestQuit(engine::App& app);
    /// Offers to recover the autosave of a scene that never had a file, when there is one: at the start.
    void offerUntitledRecovery();

    /// Draws the question or dialog that is open, and counts the autosave's time. Call it every frame, with
    /// the window's context (EditorWindow::addOverlay()).
    void draw(EditorContext& context);

    /// Whether quit() can quit: an App has drawn the window.
    [[nodiscard]] bool canQuit() const noexcept { return m_app != nullptr; }
    /// Whether a question or dialog is open.
    [[nodiscard]] bool isAsking() const noexcept { return m_asking != Asking::Nothing; }
    /// The last error of a file command, shown until the next command; empty after a success.
    [[nodiscard]] std::string_view lastError() const noexcept { return m_error; }
    /// The files they work on.
    [[nodiscard]] SceneFiles& files() noexcept { return m_files; }

    /// What a question about unsaved changes can be answered with.
    enum class Answer : u8 {
        Save,
        DontSave,
        Cancel
    };
    /// Answers the open question about unsaved changes, as its buttons do. Does nothing without one.
    void answer(Answer answer);

private:
    // What waits until the unsaved changes are dealt with.
    enum class Then : u8 {
        Nothing,
        New,
        OpenDialog,
        OpenPath,
        Quit
    };
    enum class Asking : u8 {
        Nothing,
        Unsaved,
        Recover,
        OpenDialog,
        SaveDialog,
        Error
    };

    void askUnsaved(Then then);
    void proceed();
    void finishOpen(const std::string& path, bool recover);
    void report(std::string_view action, std::string_view message);
    void drawUnsaved(EditorContext& context);
    void drawRecover();
    void drawDialog(EditorContext& context);
    void drawError();

    SceneFiles& m_files;
    std::unique_ptr<detail::FileBrowser> m_browser;
    Asking m_asking = Asking::Nothing;
    Then m_then = Then::Nothing;
    std::string m_thenPath;       // the file of Then::OpenPath, or of the recovery offer
    engine::App* m_app = nullptr; // the App of the last draw()
    bool m_saveThen = false;      // the Save As dialog saves for the question, then proceeds
    std::string m_error;
};

/// Adds the file commands of `prompts` to `window`: New (Ctrl+N), Open (Ctrl+O), Save (Ctrl+S), Save As
/// (Ctrl+Shift+S) and Quit, in a File menu before the others and on the main toolbar. Quit needs the App the
/// window is drawn for. `prompts` must outlive the actions.
void addFileActions(EditorWindow& window, FilePrompts& prompts);

} // namespace teserra::editor
