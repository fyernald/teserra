#include "pack_builder.hpp"

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/pack_file.hpp>

#include "utf8_path.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <system_error>
#include <utility>

namespace teserra::pack {

namespace {

namespace fs = std::filesystem;

constexpr std::array<std::string_view, 11> kCompressedExtensions{
    ".png", ".jpg", ".jpeg", ".ogg", ".mp3", ".flac", ".ttf", ".otf", ".woff", ".woff2", ".zip"};

// The names of a file's sidecar, in the order AssetRegistry reads them: "<file>.tmeta", then the name it had
// before ADR-0039 (docs/adr/0039-own-file-extensions.md).
constexpr std::array<std::string_view, 2> kSidecarSuffixes{".tmeta", ".asset.json"};

[[nodiscard]] bool endsWithIgnoringCase(std::string_view text, std::string_view suffix) noexcept {
    return text.size() >= suffix.size() &&
           std::ranges::equal(text.substr(text.size() - suffix.size()), suffix, [](char left, char right) {
               return std::tolower(static_cast<unsigned char>(left)) == right;
           });
}

[[nodiscard]] Result<std::vector<std::byte>> readBytes(const fs::path& path, std::string_view name) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return fail(ErrorCode::IoFailure, Module::Assets, "Cannot read '{}'", name);
    }
    const std::vector<char> chars((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (file.bad()) {
        return fail(ErrorCode::IoFailure, Module::Assets, "Cannot read '{}'", name);
    }
    const auto* first = reinterpret_cast<const std::byte*>(chars.data());
    return std::vector<std::byte>(first, first + chars.size());
}

// Every file below `directory` by its relative path, which is how the pack orders and names them.
[[nodiscard]] Result<std::map<std::string, std::vector<std::byte>>> readFiles(const fs::path& directory) {
    std::error_code error;
    if (!fs::is_directory(directory, error)) {
        return fail(ErrorCode::NotFound, Module::Assets, "'{}' is not a directory", utf8FromPath(directory));
    }
    std::map<std::string, std::vector<std::byte>> files;
    fs::recursive_directory_iterator iterator(directory, error);
    if (error) {
        return fail(ErrorCode::IoFailure, Module::Assets, "Cannot list '{}': {}", utf8FromPath(directory),
                    error.message());
    }
    for (const fs::recursive_directory_iterator end; iterator != end; iterator.increment(error)) {
        if (error) {
            return fail(ErrorCode::IoFailure, Module::Assets, "Cannot list '{}': {}", utf8FromPath(directory),
                        error.message());
        }
        if (!iterator->is_regular_file()) {
            continue;
        }
        std::string name = utf8FromPath(iterator->path().lexically_relative(directory));
        TESERRA_TRY_ASSIGN(std::vector<std::byte> bytes, readBytes(iterator->path(), name));
        files.emplace(std::move(name), std::move(bytes));
    }
    return files;
}

// Whether the sidecar of `name` marks the file as streamed: it is read in ranges, so it stays stored.
[[nodiscard]] Result<bool> isStreamed(const std::map<std::string, std::vector<std::byte>>& files,
                                      const std::string& name) {
    for (const std::string_view suffix : kSidecarSuffixes) {
        const std::string sidecar = name + std::string(suffix);
        const auto found = files.find(sidecar);
        if (found == files.end()) {
            continue;
        }
        TESERRA_TRY_ASSIGN(const assets::AssetImportSettings settings,
                           assets::parseImportSettings(found->second, sidecar));
        return settings.stream;
    }
    return false;
}

} // namespace

bool isCompressedFormat(std::string_view path) noexcept {
    return std::ranges::any_of(kCompressedExtensions, [&](std::string_view extension) {
        return endsWithIgnoringCase(path, extension);
    });
}

Result<std::vector<std::byte>> packDirectory(const fs::path& directory) {
    TESERRA_TRY_ASSIGN(const auto files, readFiles(directory));

    std::vector<assets::PackInput> inputs;
    inputs.reserve(files.size());
    for (const auto& [name, bytes] : files) {
        TESERRA_TRY_ASSIGN(const bool streamed, isStreamed(files, name));
        inputs.push_back({.path = name, .bytes = bytes, .compress = !streamed && !isCompressedFormat(name)});
    }
    return assets::writePack(inputs);
}

} // namespace teserra::pack
