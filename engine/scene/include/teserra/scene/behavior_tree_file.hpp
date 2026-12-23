#pragma once

// Behavior trees from JSON (docs/architecture/ecs.md#behavior-trees, #681): a designer edits the tree, the
// game supplies the functions. The leaves are named in the file and looked up in a BehaviorRegistry that the
// game fills once.
//
//   {"version": 1, "root": {"type": "reactiveSelector", "children": [
//       {"type": "reactiveSequence", "children": [
//           {"type": "condition", "name": "playerNear"},
//           {"type": "action", "name": "chase"}]},
//       {"type": "cooldown", "seconds": 2, "child": {"type": "action", "name": "shout"}},
//       {"type": "action", "name": "patrol"}]}}
//
//   BehaviorRegistry registry;
//   registry.addCondition("playerNear", playerNear);
//   registry.addAction("chase", chase);
//   const Result<BehaviorTreeDef> tree = parseBehaviorTree(text, registry);
//
// Node types: sequence, selector, reactiveSequence, reactiveSelector, parallel ("policy": "allSucceed" or
// "anySucceeds"), each with "children"; utility, with "children" that are {"score": name, "node": node};
// inverter, repeater ("count", 0 or missing for ever) and cooldown ("seconds"), each with a "child"; wait
// ("seconds"); condition and action, with a "name". Needs the assets module (JSON).

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/behavior_tree.hpp>

#include <map>
#include <string>
#include <string_view>

namespace teserra::scene {

/// The "version" a tree file must have.
inline constexpr i64 kBehaviorTreeFileVersion = 1;

/// The functions a tree file may name.
class BehaviorRegistry { // NOLINT(bugprone-exception-escape): the implicit move of the maps may allocate
public:
    /// Makes `function` the action that tree files call `name`.
    void addAction(std::string name, BtAction function);
    /// Makes `function` the condition that tree files call `name`.
    void addCondition(std::string name, BtCondition function);
    /// Makes `function` the score that tree files call `name`.
    void addScore(std::string name, BtScore function);

    /// The action called `name`, or nullptr.
    [[nodiscard]] BtAction action(std::string_view name) const;
    /// The condition called `name`, or nullptr.
    [[nodiscard]] BtCondition condition(std::string_view name) const;
    /// The score called `name`, or nullptr.
    [[nodiscard]] BtScore score(std::string_view name) const;

private:
    std::map<std::string, BtAction, std::less<>> m_actions;
    std::map<std::string, BtCondition, std::less<>> m_conditions;
    std::map<std::string, BtScore, std::less<>> m_scores;
};

/// Reads a tree file. Errors, with the path of the node (`root.children[1].child`): not a JSON object of
/// version 1 with a root, an unknown node type, a missing or wrong member, a leaf name that is not in
/// `registry`, a composite without children, a parallel with more than 32, nesting deeper than 64 levels.
[[nodiscard]] Result<BehaviorTreeDef> parseBehaviorTree(std::string_view json,
                                                        const BehaviorRegistry& registry);

} // namespace teserra::scene
