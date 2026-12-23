#include <teserra/platform/input_presets.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <variant>

namespace teserra::platform {

namespace {

// The keys of the left half of a US keyboard and the key in the same place on the right half.
constexpr std::array<std::pair<Key, Key>, 27> kMirroredKeys{{
    {Key::GraveAccent, Key::Backspace},
    {Key::Digit1, Key::Digit0},
    {Key::Digit2, Key::Digit9},
    {Key::Digit3, Key::Digit8},
    {Key::Digit4, Key::Digit7},
    {Key::Digit5, Key::Digit6},
    {Key::Tab, Key::Backslash},
    {Key::Q, Key::P},
    {Key::W, Key::O},
    {Key::E, Key::I},
    {Key::R, Key::U},
    {Key::T, Key::Y},
    {Key::CapsLock, Key::Enter},
    {Key::A, Key::Semicolon},
    {Key::S, Key::L},
    {Key::D, Key::K},
    {Key::F, Key::J},
    {Key::G, Key::H},
    {Key::LeftShift, Key::RightShift},
    {Key::Z, Key::Slash},
    {Key::X, Key::Period},
    {Key::C, Key::Comma},
    {Key::V, Key::M},
    {Key::B, Key::N},
    {Key::LeftControl, Key::RightControl},
    {Key::LeftAlt, Key::RightAlt},
    {Key::LeftSuper, Key::RightSuper},
}};

// The arrows and the keys a left hand moves with instead.
constexpr std::array<std::pair<Key, Key>, 4> kArrowsToLeft{{
    {Key::Up, Key::W},
    {Key::Left, Key::A},
    {Key::Down, Key::S},
    {Key::Right, Key::D},
}};

void bindAll(InputActions& actions, ActionId id, const ActionDefinition& defaults,
             std::span<const SourceRemap> remaps) {
    const auto move = [&](const ActionSource& source) { return remapped(source, remaps); };
    for (const ActionSource& source : defaults.buttons) {
        actions.bind(id, move(source));
    }
    for (const AxisSource& axis : defaults.axes) {
        actions.bind(id, AxisSource{.negative = move(axis.negative), .positive = move(axis.positive)});
    }
    for (const Axis2DSource& direction : defaults.directions) {
        if (const auto* keys = std::get_if<Axis2DKeys>(&direction)) {
            actions.bind(id, Axis2DSource{Axis2DKeys{.left = move(keys->left),
                                                     .right = move(keys->right),
                                                     .down = move(keys->down),
                                                     .up = move(keys->up)}});
        } else {
            actions.bind(id, direction);
        }
    }
}

// The sources of an action that a press can trigger, in its definition's order: buttons, the ends of its
// axes, the four keys of its directions. A stick counts as none.
std::vector<ActionSource> pressedBy(const ActionDefinition& definition) {
    std::vector<ActionSource> sources;
    const auto add = [&](const ActionSource& source) {
        if (std::ranges::find(sources, source) == sources.end()) {
            sources.push_back(source);
        }
    };
    std::ranges::for_each(definition.buttons, add);
    for (const AxisSource& axis : definition.axes) {
        add(axis.negative);
        add(axis.positive);
    }
    for (const Axis2DSource& direction : definition.directions) {
        if (const auto* keys = std::get_if<Axis2DKeys>(&direction)) {
            add(keys->left);
            add(keys->right);
            add(keys->down);
            add(keys->up);
        }
    }
    return sources;
}

BindingPreset mirrorPreset(std::string name, bool toLeft) {
    BindingPreset preset{.name = std::move(name), .remaps = {}};
    for (const auto& [left, right] : kMirroredKeys) {
        preset.remaps.push_back(toLeft ? SourceRemap{.from = right, .to = left}
                                       : SourceRemap{.from = left, .to = right});
    }
    return preset;
}

} // namespace

ActionSource remapped(const ActionSource& source, std::span<const SourceRemap> remaps) {
    const auto found = std::ranges::find(remaps, source, &SourceRemap::from);
    return found != remaps.end() ? found->to : source;
}

void applyBindingPreset(InputActions& actions, const BindingPreset& preset) {
    for (u32 index = 0; index < actions.size(); ++index) {
        const ActionId id{.index = index};
        const ActionDefinition& defaults = actions.defaults(id); // clear() keeps the defaults
        actions.clear(id);
        bindAll(actions, id, defaults, preset.remaps);
    }
}

std::vector<BindingConflict> bindingConflicts(const InputActions& actions) {
    std::vector<std::vector<ActionSource>> sources;
    sources.reserve(actions.size());
    for (u32 index = 0; index < actions.size(); ++index) {
        sources.push_back(pressedBy(actions.definition(ActionId{.index = index})));
    }
    std::vector<BindingConflict> conflicts;
    for (u32 first = 0; first < sources.size(); ++first) {
        for (u32 second = first + 1; second < sources.size(); ++second) {
            for (const ActionSource& source : sources[first]) {
                if (std::ranges::find(sources[second], source) != sources[second].end()) {
                    conflicts.push_back({.source = source,
                                         .first = ActionId{.index = first},
                                         .second = ActionId{.index = second}});
                }
            }
        }
    }
    return conflicts;
}

BindingPreset leftHandPreset() {
    BindingPreset preset = mirrorPreset("One hand (left)", true);
    for (const auto& [arrow, key] : kArrowsToLeft) {
        preset.remaps.push_back({.from = arrow, .to = key});
    }
    return preset;
}

BindingPreset rightHandPreset() {
    return mirrorPreset("One hand (right)", false);
}

} // namespace teserra::platform
