#pragma once

// Saving Variables through user:// (docs/architecture/ecs.md#variables, #682): a SaveData file
// `{"version": 1, "variables": {"gold": 12, "metElder": true, "name": "Ada", "speed": 1.5}}`. Types come from
// the JSON type: a boolean, an integer (i32), another number (f32), a string; a float with no fraction may
// come back as an integer, which Variables::number() and the conditions treat the same. Needs the assets
// module.

#include <teserra/assets/save_data.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/variables.hpp>

namespace teserra::scene {

/// The "version" a variables file must have.
inline constexpr i64 kVariablesFileVersion = 1;

/// Writes every variable into the file, replacing it.
[[nodiscard]] Result<void> saveVariables(const Variables& variables, const assets::SaveData& file);

/// What loadVariables() found.
struct VariablesLoad {
    /// Whether a readable file of this version was read; false for a first run, a corrupt file (kept as
    /// `.bad` by SaveData) and a file of another version, which leave `variables` as they were.
    bool loaded = false;
    /// Members that were not a boolean, a number or a string and were left out.
    u32 skipped = 0;
};

/// Reads the file into `variables`, replacing the ones that have the same name.
VariablesLoad loadVariables(Variables& variables, const assets::SaveData& file);

} // namespace teserra::scene
