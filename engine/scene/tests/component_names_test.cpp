// Stable component names (#660): every component that a scene file saves has a name registered with
// TESERRA_COMPONENT, so a scene means the same on every compiler, and no two of them share a name.

#include <teserra/ecs/disabled.hpp>
#include <teserra/scene/animator.hpp>
#include <teserra/scene/bone_attachment.hpp>
#include <teserra/scene/camera_blend.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_shake.hpp>
#include <teserra/scene/camera_transition.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/character_controller.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/localized_text.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/parallax.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/shapes.hpp>
#include <teserra/scene/skeleton.hpp>
#include <teserra/scene/sprite_animation.hpp>
#include <teserra/scene/state_machine.hpp>
#include <teserra/scene/state_machine_file.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/text_images.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/timers.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/tween.hpp>
#include <teserra/scene/typed_text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_theme.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

// The authored components a scene file saves (the derived and the runtime ones are not: GlobalTransform,
// Children, UiResolved, UiWidgetState, Tween and Timers with their running tracks, events). The test below
// checks the list against SceneSchema::builtIn(), so a new authored component is added in both places.
template <typename... Components>
struct SavedComponents {
    static constexpr bool kAllNamed = (ecs::hasRegisteredName<Components>() && ...);

    static std::vector<std::string_view> names() { return {ecs::componentName<Components>()...}; }
};

using Saved =
    SavedComponents<Name, Transform, Parent, Skeleton, BoneAttachment, SkeletalPlayer, AnimationPlayer,
                    Animator, StateMachine, StateMachineSource, renderer::Camera, CameraFollow, CameraLimits,
                    CameraZoom, CameraShake, CameraTransition, CameraBlend, ParallaxLayer, SpriteRenderer,
                    SpriteDeform, SpriteAnimation, Collider, RigidBody2D, Collider2D, Joint2D,
                    TilemapCollider2D, CharacterController2D, Tilemap, TilemapRenderer, YSort, RenderLayers,
                    Text, TypedText, LocalizedText, ParticleEmitter, ParticleAttractor, LineRenderer,
                    PolygonRenderer, TrailRenderer, PointLight2D, LightOccluder2D, ecs::Disabled, UiRect,
                    UiContainer, UiLayoutItem, UiScroll, UiButton, UiSlider, UiProgressBar, UiNineSlice,
                    UiToggle, UiToggleGroup, UiTextInput, UiTextStates, UiTabIndex, UiTabPanel, UiDropdown,
                    UiDropdownList, UiDropdownOption, UiTooltip, UiScrollBar, UiNumberField, UiSplitter,
                    UiTextFit, UiLinks, TextImages, UiModal, UiDraggable, UiDropTarget, UiStyle>;

} // namespace

TEST_CASE("Every component a scene saves has a registered name", "[scene][components][names]") {
    static_assert(Saved::kAllNamed,
                  "a saved component needs TESERRA_COMPONENT(Type, \"Name\") in its header");
    CHECK(Saved::kAllNamed);
}

TEST_CASE("The names of the saved components are short, plain and unique", "[scene][components][names]") {
    const std::vector<std::string_view> names = Saved::names();
    const std::set<std::string_view> unique(names.begin(), names.end());
    CHECK(unique.size() == names.size());
    for (const std::string_view name : names) {
        // No namespace: a file written by one compiler reads on another, and a rename of a namespace is not a
        // format change.
        CHECK(name.find("::") == std::string_view::npos);
        CHECK_FALSE(name.empty());
    }
}

TEST_CASE("Distinct component types never share a TypeKey", "[scene][components][names]") {
    const std::vector<std::string_view> names = Saved::names();
    std::set<u64> keys;
    for (const std::string_view name : names) {
        keys.insert(ecs::typeKey(name).value);
    }
    CHECK(keys.size() == names.size());
}

TEST_CASE("Every component a scene saves is in the built-in schema, and nothing else is",
          "[scene][components][names]") {
    const SceneSchema schema = SceneSchema::builtIn();
    std::set<std::string_view> listed;
    for (const std::string_view name : Saved::names()) {
        listed.insert(name);
        CHECK(schema.find(name) != nullptr);
    }
    // The schema has the saved components and no others, except the audio ones when there is audio.
    for (const SceneSchema::Entry& entry : schema.entries()) {
        const bool audio = entry.name == "AudioSource" || entry.name == "AudioListener";
        CHECK((listed.contains(entry.name) || audio));
    }
}
