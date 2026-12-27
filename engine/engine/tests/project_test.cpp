// Project files (#1025, docs/adr/0054-projects-and-the-player.md): read and written back the same, what is
// wrong named, and the App settings a project gives, with its assets folder mounted where it is.

#include <teserra/engine/project.hpp>

#include <teserra/platform/file_system.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using namespace teserra;

namespace fs = std::filesystem;

namespace {

constexpr const char* kProject = R"({"version": 1, "name": "Hunt the Wumpus", "window": {"size": [800, 600]},
    "firstScene": "assets://levels/cave.tscene", "assets": "assets", "userDataName": "hunt"})";

// A folder of its own under the system's temporary folder, removed afterwards.
struct Folder {
    Folder()
        : path(fs::temp_directory_path() /
               ("teserra-project-" +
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

TEST_CASE("Project files: read, written back the same, and what is wrong named", "[engine][project]") {
    const Result<engine::ProjectSettings> project = engine::parseProject(kProject);
    REQUIRE(project.has_value());
    CHECK(project->name == "Hunt the Wumpus");
    CHECK(project->windowSize == UVec2{800U, 600U});
    CHECK(project->firstScene == "assets://levels/cave.tscene");
    CHECK(project->userDataName == "hunt");
    const Result<engine::ProjectSettings> again = engine::parseProject(engine::writeProject(*project));
    REQUIRE(again.has_value());
    CHECK(*again == *project);

    const auto error = [](const char* text) {
        const Result<engine::ProjectSettings> read = engine::parseProject(text);
        REQUIRE_FALSE(read.has_value());
        return read.error().message;
    };
    CHECK(error("[]").find("version") != std::string::npos);
    CHECK(error(R"({"version": 1})").find("name") != std::string::npos);
    CHECK(error(R"({"version": 1, "name": "A", "window": {"size": [0, 600]}})").find("window") !=
          std::string::npos);
    CHECK(error(R"({"version": 1, "name": "A", "firstScene": "levels/cave.tscene"})").find("firstScene") !=
          std::string::npos);
    CHECK(error(R"({"version": 1, "name": "A", "assets": "../elsewhere"})").find("assets") !=
          std::string::npos);
    CHECK(error(R"({"version": 1, "name": "A", "assets": "/abs"})").find("assets") != std::string::npos);
}

TEST_CASE("Project files: the App's settings, with the assets folder mounted where it is",
          "[engine][project]") {
    Folder folder;
    folder.write("assets/levels/cave.tscene", "{}");
    platform::NativeFileSystem fileSystem;
    const Result<engine::ProjectSettings> project = engine::parseProject(kProject);
    REQUIRE(project.has_value());
    const engine::AppConfig config =
        engine::projectAppConfig(*project, folder.path.generic_string(), fileSystem);
    CHECK(config.title == "Hunt the Wumpus");
    CHECK(config.windowSize == UVec2{800U, 600U});
    CHECK(config.userDataName == "hunt");
    REQUIRE(config.mounts.size() == 1);
    CHECK(config.mounts[0].scheme == "assets");
    CHECK(config.mounts[0].directory == folder.at("assets"));

    // In an export there is no folder: the App mounts the pack beside the player.
    Folder exported;
    CHECK(engine::projectAppConfig(*project, exported.path.generic_string(), fileSystem).mounts.empty());
}
