#pragma once

// Binding presets (docs/architecture/platform-abstraction.md#binding-presets, #610): a named table that
// moves the sources of every action, applied over the actions' defaults. The one-handed layouts move the keys
// of one half of the keyboard to the keys in the same place on the other half, so a player who plays with
// one hand reaches every action.
//
//     platform::applyBindingPreset(app.actions(), platform::leftHandPreset());
//     for (const platform::BindingConflict& conflict : platform::bindingConflicts(app.actions())) {
//         warn(conflict);   // two actions now share a key
//     }
//     (void)engine::saveInputBindings(app.actions(), file);   // saved like any rebinding

#include <teserra/core/types.hpp>
#include <teserra/platform/input_actions.hpp>

#include <span>
#include <string>
#include <vector>

namespace teserra::platform {

/// One move of a binding preset: every `from` source of an action becomes `to`.
struct SourceRemap {
    /// The source the action was defined with.
    ActionSource from;
    /// The source it gets instead.
    ActionSource to;

    /// Remaps are equal when they move the same source to the same one.
    friend bool operator==(const SourceRemap&, const SourceRemap&) = default;
};

/// A named set of remaps. Each source is looked up once in the table, so a table may swap two sources.
struct BindingPreset {
    /// What a settings screen shows: "One hand (left)".
    std::string name;
    /// The moves, looked up in order.
    std::vector<SourceRemap> remaps;
};

/// `source` moved by the first remap of `remaps` whose `from` it is; itself when none is.
[[nodiscard]] ActionSource remapped(const ActionSource& source, std::span<const SourceRemap> remaps);

/// Gives every action of `actions` the sources it was defined with (InputActions::defaults(): those given to
/// addButton(), addAxis() or addAxis2D()), each moved by `preset`; sources bound later are dropped, as by a
/// reset. A source two sources move to is bound once. Applying another preset starts from the defaults
/// again, so presets do not stack; InputActions::resetAllToDefaults() undoes one. Behaviors (hold, toggle)
/// stay as they are.
void applyBindingPreset(InputActions& actions, const BindingPreset& preset);

/// Two actions that one source triggers: a button source, or one end of an axis or a direction.
struct BindingConflict {
    /// The source both actions have.
    ActionSource source;
    /// The action defined first.
    ActionId first;
    /// The action defined later.
    ActionId second;

    /// Conflicts are equal when they name the same source and actions.
    friend bool operator==(const BindingConflict&, const BindingConflict&) = default;
};

/// Every pair of actions that share a source, ordered by the first action, then the second, then the
/// source's place in the first action, so a settings screen can warn about them. A gamepad stick is a source
/// of its own; its halves (AxisHalf) are not compared with it.
[[nodiscard]] std::vector<BindingConflict> bindingConflicts(const InputActions& actions);

/// The keyboard of one-handed play with the left hand: each key of the right half of a US keyboard that has
/// one in the same place on the left half becomes it (J becomes F, O becomes W, 8 becomes 3, Enter becomes
/// Caps Lock, the right Shift, Control and Alt the left ones), and the arrows become W, A, S and D. Keys of
/// the left half, mouse buttons and gamepad sources stay.
[[nodiscard]] BindingPreset leftHandPreset();

/// The keyboard of one-handed play with the right hand: each key of the left half that has one in the same
/// place on the right half becomes it (F becomes J, W becomes O, so W, A, S and D become O, K, L and the
/// semicolon), and the left Shift, Control and Alt the right ones. Space, Escape, the arrows, mouse buttons
/// and gamepad sources stay.
[[nodiscard]] BindingPreset rightHandPreset();

} // namespace teserra::platform
