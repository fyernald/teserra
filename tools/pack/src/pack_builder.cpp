#include "pack_builder.hpp"

#include <teserra/assets/pack_file.hpp>

#include "utf8_path.hpp"

#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

namespace teserra::pack {

namespace {

namespace fs = std::filesystem;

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
[[nodiscard]] Result<std::vector<assets::PackSource>> readFiles(const fs::path& directory) {
    std::error_code error;
    if (!fs::is_directory(directory, error)) {
        return fail(ErrorCode::NotFound, Module::Assets, "'{}' is not a directory", utf8FromPath(directory));
    }
    std::vector<assets::PackSource> files;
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
        files.push_back({.path = std::move(name), .bytes = std::move(bytes)});
    }
    return files;
}

} // namespace

bool isCompressedFormat(std::string_view path) noexcept {
    return assets::isCompressedFormat(path);
}

Result<std::vector<std::byte>> packDirectory(const fs::path& directory) {
    TESERRA_TRY_ASSIGN(const std::vector<assets::PackSource> files, readFiles(directory));
    return assets::packFiles(files);
}

} // namespace teserra::pack
