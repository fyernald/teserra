#include <teserra/assets/mount_table.hpp>

#include <teserra/core/assert.hpp>

#include "mount_source.hpp"
#include "relative_path.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace teserra::assets {

namespace {

constexpr std::string_view kSchemeSeparator = "://";

[[nodiscard]] constexpr char toLower(char character) noexcept {
    return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
}

[[nodiscard]] constexpr bool isLetter(char character) noexcept {
    const char lower = toLower(character);
    return lower >= 'a' && lower <= 'z';
}

// A letter followed by letters, digits, '-' or '_', in either case.
[[nodiscard]] constexpr bool isValidScheme(std::string_view scheme) noexcept {
    if (scheme.empty() || !isLetter(scheme.front())) {
        return false;
    }
    return std::ranges::all_of(scheme, [](char character) {
        return isLetter(character) || (character >= '0' && character <= '9') || character == '-' ||
               character == '_';
    });
}

// InvalidArgument unless every component of `relative` (split at '/' and '\') is a name: not empty, not
// "." or "..", without ':'.
[[nodiscard]] Result<void> checkRelativePath(std::string_view virtualPath, std::string_view relative) {
    const detail::RelativePathCheck check = detail::checkRelativePath(relative);
    switch (check.problem) {
        case detail::RelativePathProblem::None:
            return {};
        case detail::RelativePathProblem::Empty:
            return fail(ErrorCode::InvalidArgument, Module::Assets, "Virtual path '{}' names no file",
                        virtualPath);
        case detail::RelativePathProblem::Colon:
            return fail(
                ErrorCode::InvalidArgument, Module::Assets,
                "Virtual path '{}' contains ':' after its scheme; drive letters and absolute paths are "
                "not allowed",
                virtualPath);
        case detail::RelativePathProblem::EmptyComponent:
            return fail(ErrorCode::InvalidArgument, Module::Assets,
                        "Virtual path '{}' has an empty component (a leading, trailing or doubled '/')",
                        virtualPath);
        case detail::RelativePathProblem::DotComponent:
            return fail(ErrorCode::InvalidArgument, Module::Assets,
                        "Virtual path '{}' has a '{}' component; virtual paths cannot leave their mount and "
                        "have one spelling per file",
                        virtualPath, check.component);
    }
    TESERRA_UNREACHABLE();
}

[[nodiscard]] bool equalsIgnoringCase(std::string_view lowercase, std::string_view text) noexcept {
    return std::ranges::equal(lowercase, text, [](char left, char right) { return left == toLower(right); });
}

// `directory` as a mount's directory source keeps it: '\\' becomes '/' and a trailing separator is dropped,
// since
// "<directory>/<relative>" needs none; the root "/" becomes "", which gives "/<relative>".
[[nodiscard]] std::string normalizedDirectory(std::string_view directory) {
    std::string normalized;
    normalized.reserve(directory.size());
    std::ranges::transform(directory, std::back_inserter(normalized),
                           [](char character) { return character == '\\' ? '/' : character; });
    while (!normalized.empty() && normalized.back() == '/') {
        normalized.pop_back();
    }
    return normalized;
}

[[nodiscard]] Result<void> checkScheme(std::string_view scheme) {
    if (!isValidScheme(scheme)) {
        return fail(ErrorCode::InvalidArgument, Module::Assets,
                    "Cannot mount scheme '{}': a scheme is a letter followed by letters, digits, '-' or '_'",
                    scheme);
    }
    return {};
}

[[nodiscard]] std::string lowercase(std::string_view text) {
    std::string lower;
    lower.reserve(text.size());
    std::ranges::transform(text, std::back_inserter(lower), toLower);
    return lower;
}

// `error` with its message prefixed by what was being done to `virtualPath`.
[[nodiscard]] Error withContext(Error error, std::string_view action, std::string_view virtualPath) {
    error.message = std::format("Cannot {} '{}': {}", action, virtualPath, error.message);
    return error;
}

// The answer of the source asked first that has the file, from the last source added to the first. An error
// other than NotFound stops the search; when no source has the file, the error is the one of the source added
// first, so a single source answers with its own error. Errors name `virtualPath` and `action`.
template <typename T, typename Ask>
[[nodiscard]] Result<T> askSources(std::span<const std::unique_ptr<detail::MountSource>> sources,
                                   std::string_view action, std::string_view virtualPath, const Ask& ask) {
    std::optional<Error> missing;
    for (const auto& source : std::views::reverse(sources)) {
        Result<T> answer = ask(*source);
        if (answer) {
            return answer;
        }
        if (answer.error().code != ErrorCode::NotFound) {
            return Unexpected(withContext(std::move(answer.error()), action, virtualPath));
        }
        missing = std::move(answer.error());
    }
    TESERRA_ASSERT(missing.has_value(), "A mount point has at least one source");
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
    return Unexpected(withContext(std::move(*missing), action, virtualPath));
}

} // namespace

MountTable::MountTable(platform::FileSystem& fileSystem) noexcept
    : m_fileSystem(&fileSystem) {
}

MountTable::~MountTable() = default;
MountTable::MountTable(MountTable&&) noexcept = default;
MountTable& MountTable::operator=(MountTable&&) noexcept = default;

Result<void> MountTable::mount(std::string_view scheme, std::string_view directory) {
    const std::lock_guard lock(m_lock.mutex);
    TESERRA_TRY(checkScheme(scheme));
    if (directory.empty()) {
        return fail(ErrorCode::InvalidArgument, Module::Assets, "Cannot mount '{}://' to an empty directory",
                    scheme);
    }
    if (const std::optional<std::string_view> mounted = this->directory(scheme); mounted.has_value()) {
        return fail(ErrorCode::AlreadyExists, Module::Assets,
                    "Cannot mount '{}://' to '{}': it is mounted to '{}'", scheme, directory, *mounted);
    }
    if (isMounted(scheme)) {
        return fail(ErrorCode::AlreadyExists, Module::Assets,
                    "Cannot mount '{}://' to '{}': it is mounted already", scheme, directory);
    }

    Mount& added = m_mounts.emplace_back(Mount{.scheme = lowercase(scheme), .sources = {}});
    added.sources.push_back(
        std::make_unique<detail::DirectorySource>(*m_fileSystem, normalizedDirectory(directory)));
    return {};
}

Result<void> MountTable::mountPack(std::string_view scheme, std::string_view packPath) {
    const std::lock_guard lock(m_lock.mutex);
    TESERRA_TRY(checkScheme(scheme));
    if (isMounted(scheme)) {
        return fail(ErrorCode::AlreadyExists, Module::Assets,
                    "Cannot mount '{}://' to the pack '{}': it is mounted already", scheme, packPath);
    }
    // The stamp first: a write before the pack is opened makes the source open it again.
    TESERRA_TRY_ASSIGN(const platform::FileStamp opened, m_fileSystem->stamp(packPath));
    TESERRA_TRY_ASSIGN(PackFile pack, PackFile::open(*m_fileSystem, packPath));

    Mount& added = m_mounts.emplace_back(Mount{.scheme = lowercase(scheme), .sources = {}});
    added.sources.push_back(
        std::make_unique<detail::PackSource>(*m_fileSystem, std::string(packPath), opened, std::move(pack)));
    return {};
}

Result<void> MountTable::overlay(std::string_view scheme, std::string_view directory) {
    const std::lock_guard lock(m_lock.mutex);
    Mount* mounted = find(scheme);
    if (mounted == nullptr) {
        return fail(ErrorCode::NotFound, Module::Assets, "Cannot add '{}' over '{}://': nothing is mounted",
                    directory, scheme);
    }
    if (directory.empty()) {
        return fail(ErrorCode::InvalidArgument, Module::Assets, "Cannot add an empty directory over '{}://'",
                    scheme);
    }
    mounted->sources.push_back(
        std::make_unique<detail::DirectorySource>(*m_fileSystem, normalizedDirectory(directory)));
    return {};
}

bool MountTable::unmount(std::string_view scheme) noexcept {
    const std::lock_guard lock(m_lock.mutex);
    const auto found = std::ranges::find_if(
        m_mounts, [&](const Mount& mounted) { return equalsIgnoringCase(mounted.scheme, scheme); });
    if (found == m_mounts.end()) {
        return false;
    }
    m_mounts.erase(found);
    return true;
}

bool MountTable::isMounted(std::string_view scheme) const noexcept {
    return find(scheme) != nullptr;
}

std::optional<std::string_view> MountTable::directory(std::string_view scheme) const noexcept {
    const Mount* mounted = find(scheme);
    if (mounted == nullptr) {
        return std::nullopt;
    }
    for (const auto& source : std::views::reverse(mounted->sources)) {
        if (const std::optional<std::string_view> directory = source->directory(); directory.has_value()) {
            return directory;
        }
    }
    return std::nullopt;
}

Result<MountTable::Location> MountTable::locate(std::string_view virtualPath) const {
    const usize separator = virtualPath.find(kSchemeSeparator);
    if (separator == std::string_view::npos) {
        return fail(ErrorCode::InvalidArgument, Module::Assets,
                    "Virtual path '{}' has no scheme, such as 'assets://'", virtualPath);
    }
    const std::string_view scheme = virtualPath.substr(0, separator);
    if (!isValidScheme(scheme)) {
        return fail(ErrorCode::InvalidArgument, Module::Assets,
                    "Virtual path '{}' has an invalid scheme '{}': a scheme is a letter followed by letters, "
                    "digits, '-' or '_'",
                    virtualPath, scheme);
    }
    const std::string_view relative = virtualPath.substr(separator + kSchemeSeparator.size());
    TESERRA_TRY(checkRelativePath(virtualPath, relative));

    const Mount* mounted = find(scheme);
    if (mounted == nullptr) {
        return fail(ErrorCode::NotFound, Module::Assets, "Virtual path '{}': nothing is mounted for '{}://'",
                    virtualPath, scheme);
    }

    std::string normalized;
    normalized.reserve(relative.size());
    std::ranges::transform(relative, std::back_inserter(normalized),
                           [](char character) { return character == '\\' ? '/' : character; });
    return Location{.mount = mounted, .relative = std::move(normalized)};
}

Result<std::string> MountTable::resolve(std::string_view virtualPath) const {
    const std::shared_lock lock(m_lock.mutex);
    TESERRA_TRY_ASSIGN(const Location location, locate(virtualPath));

    // The directory source asked first that has the file; the one that is written to when none has.
    std::optional<std::string> writable;
    for (const auto& source : std::views::reverse(location.mount->sources)) {
        std::optional<std::string> path = source->pathOf(location.relative);
        if (!path.has_value()) {
            continue;
        }
        if (m_fileSystem->exists(*path)) {
            return std::move(*path);
        }
        if (!writable.has_value()) {
            writable = std::move(path);
        }
    }
    if (!writable.has_value()) {
        return fail(ErrorCode::NotFound, Module::Assets,
                    "Virtual path '{}': '{}://' is mounted to a pack, which has no file system paths",
                    virtualPath, location.mount->scheme);
    }
    return std::move(*writable);
}

Result<std::vector<std::byte>> MountTable::readFile(std::string_view virtualPath) const {
    const std::shared_lock lock(m_lock.mutex);
    TESERRA_TRY_ASSIGN(const Location location, locate(virtualPath));
    return askSources<std::vector<std::byte>>(
        location.mount->sources, "read", virtualPath,
        [&](detail::MountSource& source) { return source.read(location.relative); });
}

Result<std::unique_ptr<platform::FileReader>> MountTable::openRead(std::string_view virtualPath) const {
    const std::shared_lock lock(m_lock.mutex);
    TESERRA_TRY_ASSIGN(const Location location, locate(virtualPath));
    return askSources<std::unique_ptr<platform::FileReader>>(
        location.mount->sources, "open", virtualPath,
        [&](detail::MountSource& source) { return source.openRead(location.relative); });
}

Result<void> MountTable::writeFile(std::string_view virtualPath, std::span<const std::byte> bytes) const {
    const std::shared_lock lock(m_lock.mutex);
    TESERRA_TRY_ASSIGN(const Location location, locate(virtualPath));
    // Writes go to the directory source asked first, never into a pack.
    for (const auto& source : std::views::reverse(location.mount->sources)) {
        const std::optional<std::string> path = source->pathOf(location.relative);
        if (!path.has_value()) {
            continue;
        }
        Result<void> written = m_fileSystem->writeFile(*path, bytes);
        if (!written) {
            return Unexpected(withContext(std::move(written.error()), "write", virtualPath));
        }
        return {};
    }
    return fail(ErrorCode::NotFound, Module::Assets,
                "Cannot write '{}': '{}://' is mounted to a pack, which cannot be written to", virtualPath,
                location.mount->scheme);
}

Result<platform::FileStamp> MountTable::stamp(std::string_view virtualPath) const {
    const std::shared_lock lock(m_lock.mutex);
    TESERRA_TRY_ASSIGN(const Location location, locate(virtualPath));
    return askSources<platform::FileStamp>(
        location.mount->sources, "check", virtualPath,
        [&](detail::MountSource& source) { return source.stamp(location.relative); });
}

const MountTable::Mount* MountTable::find(std::string_view scheme) const noexcept {
    const auto found = std::ranges::find_if(
        m_mounts, [&](const Mount& mounted) { return equalsIgnoringCase(mounted.scheme, scheme); });
    return found != m_mounts.end() ? &*found : nullptr;
}

MountTable::Mount* MountTable::find(std::string_view scheme) noexcept {
    return const_cast<Mount*>(std::as_const(*this).find(scheme));
}

Result<std::string> resolveRelativePath(std::string_view base, std::string_view relative) {
    if (relative.find("://") != std::string_view::npos) {
        return std::string(relative);
    }
    const usize schemeEnd = base.find("://");
    const usize rootLength = schemeEnd == std::string_view::npos ? 0 : schemeEnd + 3;
    std::vector<std::string_view> parts;
    const auto split = [&](std::string_view path) -> Result<void> {
        while (!path.empty()) {
            const usize slash = path.find_first_of("/\\");
            const std::string_view part = path.substr(0, slash);
            path = slash == std::string_view::npos ? std::string_view{} : path.substr(slash + 1);
            if (part.empty() || part == ".") {
                continue;
            }
            if (part == "..") {
                if (parts.empty()) {
                    return fail(ErrorCode::InvalidData, Module::Assets,
                                "Path '{}' from '{}' leaves the root of the mount point", relative, base);
                }
                parts.pop_back();
                continue;
            }
            parts.push_back(part);
        }
        return {};
    };
    const std::string_view baseFile = base.substr(rootLength);
    const usize lastSlash = baseFile.find_last_of("/\\");
    TESERRA_TRY(
        split(lastSlash == std::string_view::npos ? std::string_view{} : baseFile.substr(0, lastSlash)));
    TESERRA_TRY(split(relative));
    std::string resolved(base.substr(0, rootLength));
    for (usize i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            resolved += '/';
        }
        resolved += parts[i];
    }
    return resolved;
}

} // namespace teserra::assets
