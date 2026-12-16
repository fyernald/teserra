#pragma once

// The rule for the relative part of a virtual path, shared by the mount table and the pack files, so a file
// has one spelling in a directory and in a pack. Private to the assets module.

#include <teserra/core/types.hpp>

#include <string_view>

namespace teserra::assets::detail {

/// What is wrong with a relative path, if anything.
enum class RelativePathProblem : u8 {
    None,           ///< Every component is a name.
    Empty,          ///< The path names no file.
    Colon,          ///< It contains ':', which could be a drive letter or a Windows stream name.
    EmptyComponent, ///< A leading, trailing or doubled separator.
    DotComponent,   ///< A "." or ".." component.
};

/// The result of checkRelativePath(): the problem and, for DotComponent, the component.
struct RelativePathCheck {
    RelativePathProblem problem = RelativePathProblem::None;
    std::string_view component = {};
};

/// Checks that every component of `relative`, split at '/' and '\', is a name: not empty, not "." or "..",
/// and that it contains no ':'.
[[nodiscard]] constexpr RelativePathCheck checkRelativePath(std::string_view relative) noexcept {
    if (relative.empty()) {
        return {.problem = RelativePathProblem::Empty};
    }
    if (relative.find(':') != std::string_view::npos) {
        return {.problem = RelativePathProblem::Colon};
    }
    usize start = 0;
    while (start <= relative.size()) {
        const usize stop = relative.find_first_of("/\\", start);
        const usize end = stop == std::string_view::npos ? relative.size() : stop;
        const std::string_view component = relative.substr(start, end - start);
        if (component.empty()) {
            return {.problem = RelativePathProblem::EmptyComponent};
        }
        if (component == "." || component == "..") {
            return {.problem = RelativePathProblem::DotComponent, .component = component};
        }
        start = end + 1;
    }
    return {};
}

} // namespace teserra::assets::detail
