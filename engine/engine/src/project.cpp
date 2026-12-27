#include <teserra/engine/project.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/platform/file_system.hpp>

#include <format>
#include <optional>

namespace teserra::engine {

namespace {

constexpr u32 kLargestWindow = 16384;

Unexpected invalidProject(std::string_view message) {
    return Unexpected(
        Error{.code = ErrorCode::InvalidData, .module = Module::App, .message = std::string(message)});
}

// Whether `path` is a folder below the project's: relative, with no "..", "." or empty part.
bool staysInside(std::string_view path) noexcept {
    if (path.empty() || path.front() == '/' || path.front() == '\\' ||
        path.find(':') != std::string_view::npos) {
        return false;
    }
    usize start = 0;
    while (start <= path.size()) {
        const usize end = path.find_first_of("/\\", start);
        const std::string_view part =
            path.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
        if (part.empty() || part == "." || part == "..") {
            return false;
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return true;
}

} // namespace

Result<ProjectSettings> parseProject(std::string_view json) {
    Result<assets::JsonDocument> document = assets::JsonDocument::parse(json);
    if (!document) {
        return invalidProject(std::format("A project file is JSON: {}", document.error().message));
    }
    const assets::JsonValue root = document->root();
    if (!root.isObject() || root["version"].asInt() != kProjectFileVersion) {
        return invalidProject(std::format("A project file is an object of version {}", kProjectFileVersion));
    }
    ProjectSettings project;
    const std::optional<std::string_view> name = root["name"].asString();
    if (!name || name->empty()) {
        return invalidProject("A project has a 'name'");
    }
    project.name = std::string(*name);
    if (const assets::JsonValue window = root["window"]; window.exists()) {
        if (!window.isObject()) {
            return invalidProject("'window' is an object");
        }
        if (const assets::JsonValue size = window["size"]; size.exists()) {
            std::array<i64, 2> numbers{0, 0};
            usize index = 0;
            if (size.isArray() && size.size() == 2) {
                size.forEach(
                    [&](assets::JsonValue element) { numbers[index++] = element.asInt().value_or(0); });
            }
            if (numbers[0] < 1 || numbers[1] < 1 || numbers[0] > kLargestWindow ||
                numbers[1] > kLargestWindow) {
                return invalidProject(
                    std::format("'window.size' is two whole numbers from 1 to {}", kLargestWindow));
            }
            project.windowSize = UVec2{static_cast<u32>(numbers[0]), static_cast<u32>(numbers[1])};
        }
        if (window["resizable"].exists()) {
            const std::optional<bool> resizable = window["resizable"].asBool();
            if (!resizable) {
                return invalidProject("'window.resizable' is true or false");
            }
            project.resizable = *resizable;
        }
    }
    if (root["firstScene"].exists()) {
        const std::optional<std::string_view> scene = root["firstScene"].asString();
        if (!scene || (!scene->empty() && scene->find("://") == std::string_view::npos)) {
            return invalidProject(
                "'firstScene' is the virtual path of a scene, such as \"assets://start.tscene\"");
        }
        project.firstScene = std::string(*scene);
    }
    if (root["assets"].exists()) {
        const std::optional<std::string_view> folder = root["assets"].asString();
        if (!folder || !staysInside(*folder)) {
            return invalidProject("'assets' is a folder inside the project's, such as \"assets\"");
        }
        project.assets = std::string(*folder);
    }
    if (root["userDataName"].exists()) {
        const std::optional<std::string_view> user = root["userDataName"].asString();
        if (!user) {
            return invalidProject("'userDataName' is a folder name");
        }
        project.userDataName = std::string(*user);
    }
    return project;
}

std::string writeProject(const ProjectSettings& project) {
    using Layout = assets::JsonWriter::Layout;
    assets::JsonWriter json(2);
    json.beginObject();
    json.key("version").integer(kProjectFileVersion);
    json.key("name").string(project.name);
    json.key("window").beginObject(Layout::Inline);
    json.key("size").beginArray().integer(project.windowSize.x).integer(project.windowSize.y).endArray();
    if (!project.resizable) {
        json.key("resizable").boolean(false);
    }
    json.endObject();
    if (!project.firstScene.empty()) {
        json.key("firstScene").string(project.firstScene);
    }
    json.key("assets").string(project.assets);
    if (!project.userDataName.empty()) {
        json.key("userDataName").string(project.userDataName);
    }
    json.endObject();
    return json.text() + "\n";
}

Result<ProjectSettings> readProjectFile(platform::FileSystem& fileSystem, std::string_view path) {
    TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, fileSystem.readFile(path));
    Result<ProjectSettings> project =
        parseProject(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size())); // NOLINT
    if (!project) {
        return Unexpected(Error{.code = project.error().code,
                                .module = Module::App,
                                .message = std::format("{}: {}", path, project.error().message)});
    }
    return project;
}

AppConfig projectAppConfig(const ProjectSettings& project, std::string_view directory,
                           platform::FileSystem& fileSystem, CommandLine args) {
    AppConfig config{.title = project.name,
                     .windowSize = project.windowSize,
                     .resizable = project.resizable,
                     .userDataName = project.userDataName,
                     .args = args};
    const std::string assets =
        directory.empty() ? project.assets : std::format("{}/{}", directory, project.assets);
    if (fileSystem.exists(assets)) {
        config.mounts.push_back(AssetMount{.scheme = "assets", .directory = assets});
    }
    return config;
}

} // namespace teserra::engine
