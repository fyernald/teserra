#pragma once

// The window's side of the files (docs/architecture/editor.md#files, #1022): File > New, Open, Save, Save As
// and Quit, the dialogs that pick a file, the question before unsaved changes are lost, the offer to recover
// an autosave, and the autosave's clock. The reading and writing is SceneFiles'.
//
//   editor::FilePrompts prompts(files, projectDirectory);
//   editor::addFileActions(window, prompts);
//   window.addOverlay(prompts);
//   app.run(scene, {.update = ..., .onCloseRequest = [&](engine::App& app) { return prompts.requestQuit(app);
//   }});

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/panel.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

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
/// save or Cancel. The questions and dialogs are a modal of the window, which update() shows, so the commands
/// only start them.
class FilePrompts final : public WindowPart {
public:
    /// The prompts of `files`, whose dialogs start in `directory`. `files` must outlive them.
    FilePrompts(SceneFiles& files, std::string directory);
    ~FilePrompts() override;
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
    /// File > Quit: quits the App the window is updated with once nothing would be lost. Does nothing before
    /// the first update() with an App.
    void quit();
    /// For AppCallbacks::onCloseRequest: true when nothing would be lost, otherwise asks and quits `app`
    /// later.
    [[nodiscard]] bool requestQuit(engine::App& app);
    /// Offers to recover the autosave of a scene that never had a file, when there is one: at the start.
    void offerUntitledRecovery();

    /// Makes the modal of the questions and dialogs, hidden (EditorWindow::addOverlay()).
    void build(EditorContext& context, ecs::Entity root) override;
    /// Shows the question or dialog that is open, acts on its buttons, and counts the autosave's time.
    void update(EditorContext& context) override;

    /// Whether quit() can quit: an App has updated the window.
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

    /// The modal of the questions and dialogs; it shows while one is open.
    [[nodiscard]] ecs::Entity dialog() const noexcept { return m_dialog; }
    /// Button `index` of the open question or dialog, from the left: Save, Don't save, Cancel; or Recover
    /// and the other choice; or Open or Save, then Cancel; or OK. Null past the last one.
    [[nodiscard]] ecs::Entity dialogButton(usize index) const noexcept;
    /// The field of the file's name in the dialog that opens or saves a file; null in a question.
    [[nodiscard]] ecs::Entity nameField() const noexcept { return m_nameField; }
    /// The rows of the folders, then the scene files, of the dialog that opens or saves a file.
    [[nodiscard]] const std::vector<ecs::Entity>& fileRows() const noexcept { return m_fileRows; }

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
    // Makes the modal's contents for what is asked now.
    void show(EditorContext& context);
    // Acts on a press of the modal's button `index`, or on its cancel.
    void press(usize index);
    void cancel();
    // Finishes the dialog that opens or saves a file with the path it picked.
    void finishDialog(const std::string& picked);

    SceneFiles& m_files;
    std::unique_ptr<detail::FileBrowser> m_browser;
    Asking m_asking = Asking::Nothing;
    Then m_then = Then::Nothing;
    std::string m_thenPath;       // the file of Then::OpenPath, or of the recovery offer
    engine::App* m_app = nullptr; // the App of the last update()
    bool m_saveThen = false;      // the Save As dialog saves for the question, then proceeds
    std::string m_error;
    ecs::Entity m_dialog{};
    ecs::Entity m_body{};
    std::vector<ecs::Entity> m_buttons;
    ecs::Entity m_nameField{};
    std::vector<ecs::Entity> m_fileRows;
    Asking m_shown = Asking::Nothing; // what the modal's contents were made for
    std::string m_shownDirectory;
    ecs::EventCursor m_clickCursor;
    ecs::EventCursor m_dismissCursor;
    ecs::EventCursor m_submitCursor;
};

/// Adds the file commands of `prompts` to `window`: New (Ctrl+N), Open (Ctrl+O), Save (Ctrl+S), Save As
/// (Ctrl+Shift+S) and Quit, in a File menu before the others and on the main toolbar. Quit needs the App the
/// window is updated with. `prompts` must outlive the actions.
void addFileActions(EditorWindow& window, FilePrompts& prompts);

} // namespace teserra::editor
