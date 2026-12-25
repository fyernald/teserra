#pragma once

// The files of a document (docs/architecture/editor.md#files, #1022): opening a scene file, saving it and
// saving it under another name, and an autosave that keeps the unsaved work of the last minute next to the
// file, so a crash or a power cut loses at most that. No ImGui: the window's prompts (file_prompts.hpp) ask
// the questions and call this.
//
//   editor::SceneFiles files(document, platform.fileSystem(), {.untitledPath = userData +
//   "/untitled.tscene.autosave"}); if (files.hasRecovery(path)) { /* ask */ files.recover(path); } else {
//   files.open(path); } files.autosave(deltaSeconds); // every frame files.save();

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <string>
#include <string_view>

namespace teserra::platform {
class FileSystem;
} // namespace teserra::platform

namespace teserra::editor {

class Document;

/// When and where the unsaved work of a document is written.
struct AutosaveOptions {
    /// Seconds of real time between two autosaves of a scene that keeps changing: the most work a crash
    /// loses.
    f64 intervalSeconds = 60.0;
    /// Where a scene that has no file yet is autosaved; empty: it is not.
    std::string untitledPath{};
};

/// The autosave of the scene file at `scenePath`: `<scenePath>.autosave` next to it, or the options'
/// untitledPath for a scene without a file (an empty path).
[[nodiscard]] std::string autosavePath(std::string_view scenePath, const AutosaveOptions& options);

/// Reads and writes the file of a document through a file system, with its autosave. The document and the
/// file system must outlive it.
class SceneFiles {
public:
    /// The files of `document`, read and written through `files`, autosaved as `options` say.
    SceneFiles(Document& document, platform::FileSystem& files, AutosaveOptions options = {});

    /// The document whose files these are.
    [[nodiscard]] Document& document() noexcept { return m_document; }
    /// What autosaves and where.
    [[nodiscard]] const AutosaveOptions& options() const noexcept { return m_options; }

    /// Replaces the document with the scene in the file at `path`. An autosave of that file, which
    /// recover() would read, stays where it is.
    ///
    /// Errors: those of reading the file and of the scene file's text; the document is then empty, with
    /// that path.
    Result<void> open(std::string path);
    /// Replaces the document with an empty scene without a file: File > New.
    void newScene();
    /// Writes the document to its file and forgets its autosave.
    ///
    /// Errors: InvalidArgument (the document has no file yet: saveAs()), and those of writing the file.
    Result<void> save();
    /// Writes the document to `path`, its file from now on, and forgets the autosave of the file it had.
    ///
    /// Errors: as save(); on an error the document keeps its old file.
    Result<void> saveAs(std::string path);

    /// Whether the file at `scenePath` (empty: a scene without a file) has an autosave written after it: work
    /// that was not saved before the editor stopped.
    [[nodiscard]] bool hasRecovery(std::string_view scenePath);
    /// Replaces the document with the autosave of `scenePath`, which stays its file. The document is modified
    /// until it is saved.
    ///
    /// Errors: as open().
    Result<void> recover(std::string scenePath);
    /// Removes the autosave of `scenePath`, if there is one: the work in it is not wanted.
    void discardRecovery(std::string_view scenePath);

    /// Counts `deltaSeconds` of real time, and once the interval has passed since the last autosave writes
    /// the document to its autosave if it changed since. Call it every frame. Returns whether it wrote.
    ///
    /// Errors: those of writing the autosave (the next call tries again).
    Result<bool> autosave(f64 deltaSeconds);
    /// Writes the autosave now if the document has unsaved changes it does not hold yet.
    ///
    /// Errors: as autosave().
    Result<bool> autosaveNow();

private:
    Result<void> write(std::string_view path, std::string_view text);

    Document& m_document;
    platform::FileSystem& m_files;
    AutosaveOptions m_options;
    f64 m_sinceAutosave = 0.0;
    u64 m_autosaved = 0; // the document's revision in its autosave; 0: none written
};

} // namespace teserra::editor
