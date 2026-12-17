#include <teserra/assets/mount_table.hpp>

#include <teserra/core/assert.hpp>

#include "relative_path.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <memory>
#include <ranges>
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

// '\' as '/'.
[[nodiscard]] constexpr char toSlash(char character) noexcept {
    return character == '\\' ? '/' : character;
}

// `path` with '/' separators and without a trailing one; the root "/" becomes "", which gives "/<relative>"
// when a relative path is appended.
[[nodiscard]] std::string withSlashes(std::string_view path) {
    std::string normalized;
    normalized.reserve(path.size());
    std::ranges::transform(path, std::back_inserter(normalized), toSlash);
    while (!normalized.empty() && normalized.back() == '/') {
        normalized.pop_back();
    }
    return normalized;
}

// A virtual path split at its "://".
struct VirtualPath {
    std::string_view scheme;
    std::string_view relative;
};

// InvalidArgument unless `virtualPath` is "<scheme>://<relative path>" with a valid scheme and a relative
// path whose every component is a name.
[[nodiscard]] Result<VirtualPath> splitVirtualPath(std::string_view virtualPath) {
    const usize separator = virtualPath.find(kSchemeSeparator);
    if (separator == std::string_view::npos) {
        return fail(ErrorCode::InvalidArgument, Module::Assets,
                    "Virtual path '{}' has no scheme, such as 'assets://'", virtualPath);
    }
    const VirtualPath split{.scheme = virtualPath.substr(0, separator),
                            .relative = virtualPath.substr(separator + kSchemeSeparator.size())};
    if (!isValidScheme(split.scheme)) {
        return fail(ErrorCode::InvalidArgument, Module::Assets,
                    "Virtual path '{}' has an invalid scheme '{}': a scheme is a letter followed by letters, "
                    "digits, '-' or '_'",
                    virtualPath, split.scheme);
    }
    TESERRA_TRY(checkRelativePath(virtualPath, split.relative));
    return split;
}

// `error` with its message prefixed by what failed for `virtualPath`.
[[nodiscard]] Unexpected naming(Error error, std::string_view action, std::string_view virtualPath) {
    error.message = std::format("Cannot {} '{}': {}", action, virtualPath, error.message);
    return Unexpected(std::move(error));
}

} // namespace

Result<void> MountTable::mount(std::string_view scheme, std::string_view directory) {
    return addDirectory(scheme, directory, true);
}

Result<void> MountTable::mountPack(std::string_view scheme, std::string_view packPath) {
    return addPack(scheme, packPath, true);
}

Result<void> MountTable::mountOver(std::string_view scheme, std::string_view directory) {
    return addDirectory(scheme, directory, false);
}

Result<void> MountTable::mountPackOver(std::string_view scheme, std::string_view packPath) {
    return addPack(scheme, packPath, false);
}

Result<MountTable::Mount*> MountTable::mountFor(std::string_view scheme, std::string_view source,
                                                bool fresh) {
    if (!isValidScheme(scheme)) {
        return fail(
            ErrorCode::InvalidArgument, Module::Assets,
            "Cannot mount '{}' as '{}://': a scheme is a letter followed by letters, digits, '-' or '_'",
            source, scheme);
    }
    Mount* mounted = find(scheme);
    if (mounted != nullptr && fresh) {
        // The first source names what the scheme is mounted to.
        return fail(ErrorCode::AlreadyExists, Module::Assets,
                    "Cannot mount '{}://' to '{}': it is mounted to '{}'", mounted->scheme, source,
                    mounted->sources.front().path);
    }
    return mounted;
}

void MountTable::addSource(Mount* mounted, std::string_view scheme, Source source) {
    if (mounted == nullptr) {
        std::string lowercase;
        lowercase.reserve(scheme.size());
        std::ranges::transform(scheme, std::back_inserter(lowercase), toLower);
        mounted = &m_mounts.emplace_back(Mount{.scheme = std::move(lowercase), .sources = {}});
    }
    mounted->sources.push_back(std::move(source));
}

Result<void> MountTable::addDirectory(std::string_view scheme, std::string_view directory, bool fresh) {
    if (directory.empty()) {
        return fail(ErrorCode::InvalidArgument, Module::Assets, "Cannot mount '{}://' to an empty directory",
                    scheme);
    }
    TESERRA_TRY_ASSIGN(Mount* const mounted, mountFor(scheme, directory, fresh));
    addSource(mounted, scheme, Source{.path = withSlashes(directory), .pack = nullptr});
    return {};
}

Result<void> MountTable::addPack(std::string_view scheme, std::string_view packPath, bool fresh) {
    TESERRA_TRY_ASSIGN(Mount* const mounted, mountFor(scheme, packPath, fresh));
    TESERRA_TRY_ASSIGN(PackFile pack, PackFile::open(*m_fileSystem, packPath));
    addSource(mounted, scheme,
              Source{.path = std::string(packPath), .pack = std::make_unique<PackFile>(std::move(pack))});
    return {};
}

bool MountTable::unmount(std::string_view scheme) noexcept {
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
    for (const Source& source : std::views::reverse(mounted->sources)) {
        if (!source.pack) {
            return source.path;
        }
    }
    return std::nullopt;
}

Result<std::string> MountTable::resolve(std::string_view virtualPath) const {
    TESERRA_TRY_ASSIGN(const VirtualPath split, splitVirtualPath(virtualPath));
    TESERRA_TRY_ASSIGN(const Mount* const mounted, mountOf(virtualPath, split.scheme));
    const std::optional<std::string_view> mountedDirectory = directory(split.scheme);
    if (!mountedDirectory) {
        return fail(ErrorCode::Unsupported, Module::Assets,
                    "Virtual path '{}' has no file system path: '{}://' is mounted to packs only",
                    virtualPath, mounted->scheme);
    }

    std::string resolved;
    resolved.reserve(mountedDirectory->size() + 1 + split.relative.size());
    resolved.append(*mountedDirectory);
    resolved.push_back('/');
    std::ranges::transform(split.relative, std::back_inserter(resolved), toSlash);
    return resolved;
}

Result<const MountTable::Mount*> MountTable::mountOf(std::string_view virtualPath,
                                                     std::string_view scheme) const {
    const Mount* mounted = find(scheme);
    if (mounted == nullptr) {
        return fail(ErrorCode::NotFound, Module::Assets, "Virtual path '{}': nothing is mounted for '{}://'",
                    virtualPath, scheme);
    }
    return mounted;
}

Result<MountTable::Located> MountTable::locate(std::string_view virtualPath) const {
    TESERRA_TRY_ASSIGN(const VirtualPath split, splitVirtualPath(virtualPath));
    TESERRA_TRY_ASSIGN(const Mount* const mounted, mountOf(virtualPath, split.scheme));
    Located located{.source = nullptr, .relative = {}};
    located.relative.reserve(split.relative.size());
    std::ranges::transform(split.relative, std::back_inserter(located.relative), toSlash);

    // The first mounted source is the last one tried: a directory there is read without asking whether the
    // file exists, so a missing file gets the file system's error, as with a single directory.
    const Source& first = mounted->sources.front();
    for (const Source& source : std::views::reverse(mounted->sources)) {
        const bool has =
            source.pack ? source.pack->find(located.relative) != nullptr
                        : &source == &first || m_fileSystem->exists(source.path + '/' + located.relative);
        if (has) {
            located.source = &source;
            return located;
        }
    }
    return fail(ErrorCode::NotFound, Module::Assets, "Cannot find '{}': no source of '{}://' has it",
                virtualPath, mounted->scheme);
}

Result<std::vector<std::byte>> MountTable::readFile(std::string_view virtualPath) const {
    TESERRA_TRY_ASSIGN(const Located located, locate(virtualPath));
    const Source& source = *located.source;
    Result<std::vector<std::byte>> bytes = source.pack
                                               ? source.pack->readFile(located.relative)
                                               : m_fileSystem->readFile(source.path + '/' + located.relative);
    if (!bytes) {
        return naming(std::move(bytes.error()), "read", virtualPath);
    }
    return bytes;
}

Result<void> MountTable::writeFile(std::string_view virtualPath, std::span<const std::byte> bytes) const {
    TESERRA_TRY_ASSIGN(const std::string path, resolve(virtualPath));
    if (Result<void> written = m_fileSystem->writeFile(path, bytes); !written) {
        return naming(std::move(written.error()), "write", virtualPath);
    }
    return {};
}

Result<platform::FileStamp> MountTable::stamp(std::string_view virtualPath) const {
    TESERRA_TRY_ASSIGN(const Located located, locate(virtualPath));
    const Source& source = *located.source;
    Result<platform::FileStamp> stamp =
        m_fileSystem->stamp(source.pack ? source.path : source.path + '/' + located.relative);
    if (!stamp) {
        return naming(std::move(stamp.error()), "check", virtualPath);
    }
    if (source.pack) {
        // locate() found the entry. A changed pack has a later time, so its entries are seen as changed.
        stamp->size = source.pack->find(located.relative)->size;
    }
    return stamp;
}

const MountTable::Mount* MountTable::find(std::string_view scheme) const noexcept {
    const auto found = std::ranges::find_if(
        m_mounts, [&](const Mount& mounted) { return equalsIgnoringCase(mounted.scheme, scheme); });
    return found != m_mounts.end() ? &*found : nullptr;
}

MountTable::Mount* MountTable::find(std::string_view scheme) noexcept {
    // The const find() on this non-const table.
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
