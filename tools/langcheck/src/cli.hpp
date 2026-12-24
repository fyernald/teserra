#pragma once

// The command line of teserra_langcheck (#594), which checks the language tables of a game
// (docs/architecture/ecs.md#localization) before it ships:
//
//   teserra_langcheck --reference <language> [--allow-missing <language>:<key>]... <table.tlang>...
//
// Every table must read as a Localizer table, no two tables may be the same language, and every language must
// have each key of the reference language, the one the game writes its text in first. A key that a language
// lacks on purpose (it falls back at run time) is named with --allow-missing.
//
// A text of the reference with a valid tag is one with markup (text_markup.hpp, #956). In it and in its
// translations a tag that is not valid is a problem, and a translation must have the tags of the reference,
// no others, and close what the reference closes. How often it uses a tag is its own business: word order
// differs. A text without a tag in the reference is not looked at, since a bracket may be just that.
//
// Each problem is one line on the error stream, "<table>: error: ...", which IDEs and CI logs link to the
// file; nothing is printed when the tables are complete. An --allow-missing that no longer applies is a
// warning, so it can be removed.

#include <iosfwd>
#include <span>
#include <string_view>

namespace teserra::langcheck {

inline constexpr int kExitSuccess = 0;
/// A table does not read, repeats a language, lacks keys or has broken markup.
inline constexpr int kExitIncomplete = 1;
inline constexpr int kExitUsageError = 2; ///< bad arguments, a file that cannot be read or no reference table

/// Runs the tool with `args`, without the program name. Help goes to `out`, problems to `err`. Returns the
/// process exit code.
[[nodiscard]] int run(std::span<const std::string_view> args, std::ostream& out, std::ostream& err);

} // namespace teserra::langcheck
