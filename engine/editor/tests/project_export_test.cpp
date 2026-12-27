// Exports of projects (#1025): an export holds the game's program, the project file, the assets packed and
// the notices, with no loose assets, and a player started from it finds its scene in the pack; File > Export
// game.

#include <teserra/editor/project_export.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/assets/pack_file.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/engine/project.hpp>
#include <teserra/platform/file_system.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::editor;

namespace fs = std::filesystem;

namespace {

constexpr const char* kProject = R"({"version": 1, "name": "Hunt the Wumpus", "window": {"size": [800, 600]},
    "firstScene": "assets://levels/cave.tscene", "assets": "assets", "userDataName": "hunt"})";

// A folder of its own under the system's temporary folder, removed afterwards.
struct Folder {
    Folder()
        : path(fs::temp_directory_path() /
               ("teserra-export-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(path);
    }
    ~Folder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    Folder(Folder&&) = delete;
    Folder& operator=(Folder&&) = delete;

    void write(const std::string& relative, const std::string& text) const {
        const fs::path file = path / relative;
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }
    [[nodiscard]] std::string at(const std::string& relative) const {
        return (path / relative).generic_string();
    }

    fs::path path;
};

} // namespace

TEST_CASE("exportProject: the program, the project, the packed assets and the notices, and no loose assets",
          "[editor][project]") {
    Folder project;
    project.write("hunt.tproject", kProject);
    project.write("assets/levels/cave.tscene", R"({"version": 1, "entities": []})");
    project.write("assets/sprites/hero.png", "not really a picture");
    project.write("assets/.hidden", "x");
    project.write("assets/levels/cave.tscene.autosave", "{}");
    Folder tools;
    tools.write("teserra_player", "a program");
    tools.write("libsomething.so", "a library");
    tools.write("notes.txt", "not shipped");
    tools.write("LICENSE", "the licence");
    Folder output;

    platform::NativeFileSystem fileSystem;
    const Result<ExportResult> made = exportProject(fileSystem, {.project = project.at("hunt.tproject"),
                                                                 .player = tools.at("teserra_player"),
                                                                 .output = output.at("game"),
                                                                 .notices = {tools.at("LICENSE")}});
    REQUIRE(made.has_value());
    CHECK(made->packedFiles == 2);
    CHECK(made->executable == output.at("game/Hunt_the_Wumpus"));
    CHECK(fs::is_regular_file(output.path / "game" / "Hunt_the_Wumpus"));
    CHECK(fs::is_regular_file(output.path / "game" / "libsomething.so"));
    CHECK(fs::is_regular_file(output.path / "game" / "LICENSE"));
    CHECK_FALSE(fs::exists(output.path / "game" / "notes.txt"));
    CHECK_FALSE(fs::exists(output.path / "game" / "assets")); // no loose assets
    CHECK_FALSE(fs::exists(output.path / "game" / "teserra_editor_app"));

    // The player in that folder reads the project beside it, and finds the first scene in the pack.
    const Result<engine::ProjectSettings> shipped =
        engine::readProjectFile(fileSystem, output.at("game/game.tproject"));
    REQUIRE(shipped.has_value());
    CHECK(shipped->name == "Hunt the Wumpus");
    {
        // The pack stays open while it is mounted, which Windows does not let a new export replace.
        assets::MountTable mounts(fileSystem);
        REQUIRE(mounts.mountPack("assets", output.at("game/assets.tpak")).has_value());
        const Result<std::vector<std::byte>> scene = mounts.readFile(shipped->firstScene);
        REQUIRE(scene.has_value());
        CHECK_FALSE(mounts.readFile("assets://.hidden").has_value());
        CHECK_FALSE(mounts.readFile("assets://levels/cave.tscene.autosave").has_value());
    }

    // Exported again: the files are replaced.
    REQUIRE(exportProject(fileSystem, {.project = project.at("hunt.tproject"),
                                       .player = tools.at("teserra_player"),
                                       .output = output.at("game")})
                .has_value());
    CHECK(programName("") == "game");
    CHECK(programName("Ünal's game") == "__nal_s_game");
}

TEST_CASE("Projects in the editor: asset paths to files, and the export in the File menu",
          "[editor][project]") {
    const Result<engine::ProjectSettings> project = engine::parseProject(kProject);
    REQUIRE(project.has_value());
    CHECK(projectFilePath(*project, "/home/me/hunt", "assets://levels/cave.tscene") ==
          "/home/me/hunt/assets/levels/cave.tscene");
    CHECK(projectFilePath(*project, "/home/me/hunt", "engine://fonts/body.ttf").empty());

    teserra::test::MemoryFileSystem disk;
    EditorWindow window;
    window.menus().push_back({.title = "File", .items = {"file.save", "", "file.quit"}});
    addExportAction(window, disk, {.project = "/game/hunt.tproject", .output = "/game/export"});
    CHECK(window.menus().front().items ==
          std::vector<std::string>{"file.save", "", "file.export", "", "file.quit"});
    CHECK(window.actions().canRun("file.export"));
    // Run with no project file there: it logs why and writes nothing.
    const teserra::test::LogCapture log;
    CHECK(window.actions().run("file.export"));
    CHECK_FALSE(disk.exists("/game/export/assets.tpak"));
    REQUIRE(log.records().size() == 1);
    CHECK(log.records()[0].level == LogLevel::Error);
    CHECK(log.records()[0].message.starts_with("The game was not exported"));

    EditorWindow withoutProject;
    addExportAction(withoutProject, disk, {});
    CHECK_FALSE(withoutProject.actions().canRun("file.export"));
}
