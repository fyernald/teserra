#include <teserra/editor/project_export.hpp>

#include <teserra/assets/pack_file.hpp>
#include <teserra/core/log.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/engine/project.hpp>
#include <teserra/platform/file_system.hpp>

#include <algorithm>
#include <filesystem>
#include <format>
#include <span>
#include <system_error>
#include <utility>

namespace teserra::editor {

namespace {

namespace fs = std::filesystem;

fs::path nativePath(std::string_view path) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(path.data()), path.size())); // NOLINT
}

std::string utf8Path(const fs::path& path) {
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}

std::string folderOf(std::string_view path) {
    const usize slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? std::string(".") : std::string(path.substr(0, slash));
}

bool leftOut(std::string_view name) noexcept {
    return name.starts_with('.') || name.ends_with(".autosave") || name.ends_with(".tmp");
}

// Every file below `directory` (a path of `fileSystem`), with paths relative to it from `prefix`.
Result<void> collect(platform::FileSystem& fileSystem, const std::string& directory,
                     const std::string& prefix, std::vector<assets::PackSource>& files) {
    TESERRA_TRY_ASSIGN(const std::vector<platform::DirectoryEntry> entries,
                       fileSystem.listDirectory(directory));
    for (const platform::DirectoryEntry& entry : entries) {
        if (leftOut(entry.name)) {
            continue;
        }
        const std::string path = directory + "/" + entry.name;
        const std::string relative = prefix.empty() ? entry.name : prefix + "/" + entry.name;
        if (entry.directory) {
            TESERRA_TRY(collect(fileSystem, path, relative, files));
            continue;
        }
        TESERRA_TRY_ASSIGN(std::vector<std::byte> bytes, fileSystem.readFile(path));
        files.push_back({.path = relative, .bytes = std::move(bytes)});
    }
    return {};
}

Result<void> copyInto(const fs::path& from, const fs::path& to) {
    std::error_code error;
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, error);
    if (error) {
        return fail(ErrorCode::IoFailure, Module::Editor, "Cannot copy '{}' to '{}': {}", utf8Path(from),
                    utf8Path(to), error.message());
    }
    return {};
}

bool isLibrary(const fs::path& path) {
    const std::string name = utf8Path(path.filename());
    return name.ends_with(".dll") || name.ends_with(".DLL") || name.ends_with(".so") ||
           name.find(".so.") != std::string::npos;
}

} // namespace

std::string programName(std::string_view name) {
    std::string made;
    for (const char character : name) {
        const bool kept = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                          (character >= '0' && character <= '9') || character == '-' || character == '_';
        made.push_back(kept ? character : '_');
    }
    const bool empty = made.find_first_not_of('_') == std::string::npos;
    return empty ? std::string("game") : made;
}

Result<ExportResult> exportProject(platform::FileSystem& fileSystem, const ExportOptions& options) {
    TESERRA_TRY_ASSIGN(const engine::ProjectSettings project,
                       engine::readProjectFile(fileSystem, options.project));
    const std::string assets = folderOf(options.project) + "/" + project.assets;
    std::vector<assets::PackSource> files;
    TESERRA_TRY(collect(fileSystem, assets, {}, files));
    TESERRA_TRY_ASSIGN(const std::vector<std::byte> pack, assets::packFiles(files));

    const fs::path output = nativePath(options.output);
    std::error_code error;
    fs::create_directories(output, error);
    if (error) {
        return fail(ErrorCode::IoFailure, Module::Editor, "Cannot make the folder '{}': {}", options.output,
                    error.message());
    }
    TESERRA_TRY(fileSystem.writeFile(utf8Path(output / "assets.tpak"), pack));
    // The project as the player reads it beside itself; its assets come from the pack.
    const std::string text = engine::writeProject(project);
    TESERRA_TRY(fileSystem.writeFile(utf8Path(output / std::string(engine::kExportedProjectFile)),
                                     std::as_bytes(std::span(text))));

    const fs::path player = nativePath(options.player);
    if (!fs::is_regular_file(player, error)) {
        return fail(ErrorCode::NotFound, Module::Editor, "The player '{}' is not there", options.player);
    }
    const fs::path program = output / (programName(project.name) + utf8Path(player.extension()));
    TESERRA_TRY(copyInto(player, program));
    for (const fs::directory_entry& beside : fs::directory_iterator(player.parent_path(), error)) {
        if (beside.is_regular_file(error) && isLibrary(beside.path())) {
            TESERRA_TRY(copyInto(beside.path(), output / beside.path().filename()));
        }
    }
    for (const std::string& notice : options.notices) {
        const fs::path from = nativePath(notice);
        TESERRA_TRY(copyInto(from, output / from.filename()));
    }
    return ExportResult{
        .executable = utf8Path(program), .packedFiles = files.size(), .packBytes = pack.size()};
}

std::string projectFilePath(const engine::ProjectSettings& project, std::string_view directory,
                            std::string_view assetPath) {
    constexpr std::string_view kScheme = "assets://";
    if (!assetPath.starts_with(kScheme)) {
        return {};
    }
    return std::format("{}/{}/{}", directory, project.assets, assetPath.substr(kScheme.size()));
}

void addExportAction(EditorWindow& window, platform::FileSystem& fileSystem, ExportOptions options) {
    const bool hasProject = !options.project.empty();
    window.actions().add({.id = "file.export",
                          .label = "Export game...",
                          .icon = Icon::Folder,
                          .run =
                              [&fileSystem, options = std::move(options)] {
                                  const Result<ExportResult> made = exportProject(fileSystem, options);
                                  if (!made) {
                                      TESERRA_LOG_ERROR(LogCategory::App, "The game was not exported: {}",
                                                        made.error());
                                      return;
                                  }
                                  TESERRA_LOG_INFO(LogCategory::App,
                                                   "The game was exported to '{}': {} files packed, {} bytes",
                                                   options.output, made->packedFiles, made->packBytes);
                              },
                          .enabled = [&window, hasProject] { return hasProject && !window.isPlaying(); }});
    for (Menu& menu : window.menus()) {
        if (menu.title != "File") {
            continue;
        }
        const auto quit = std::ranges::find(menu.items, std::string("file.quit"));
        menu.items.insert(quit, {"file.export", ""});
    }
}

} // namespace teserra::editor
