// Character (#589, docs/architecture/ecs.md#skeletons): a knight from a glTF model that idles, runs and
// attacks through an Animator of skeletal clips, with crossfades between them, a sword on its hand
// (BoneAttachment) and the clips' frame events: a footstep in the run and the moment the blow lands, which
// makes the training dummy flash when it is in reach.
//
//   A, D or the arrow keys   run
//   J or Space               attack
//   Esc                      quit
//
//   teserra_character                                 until Escape or close
//   teserra_character --autoplay --frames 240         smoke run: runs, turns and attacks by itself
//
// The knight is assets/knight.gltf, made by art_source/make_knight.py; any glTF character with a skin and
// animations called idle, run and attack can take its place.

#include <teserra/scene/animator.hpp>
#include <teserra/scene/bone_attachment.hpp>
#include <teserra/scene/skeleton.hpp>
#include <teserra/scene/skinning.hpp>
#include <teserra/teserra.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <string>
#include <string_view>

using namespace teserra::prelude;
using teserra::Result;
using teserra::assets::Asset;
using teserra::assets::GltfModel;
using teserra::scene::AnimationEvent;
using teserra::scene::Animator;
using teserra::scene::AnimatorDef;
using teserra::scene::BoneAttachment;
using teserra::scene::CompareOp;
using teserra::scene::kAnyAnimatorState;
using teserra::scene::setParent;
using teserra::scene::SkeletalClip;
using teserra::scene::SkeletalPlayer;
using teserra::scene::Skeleton;
using teserra::scene::SkinnedMeshRenderer;

namespace {

constexpr std::string_view kModelPath = "assets://knight.gltf";
constexpr f32 kRunSpeed = 3.2F;       // world units a second
constexpr f32 kArenaHalfWidth = 7.0F; // the knight stays within it
constexpr f32 kSwordLength = 1.0F;
constexpr Vec2 kDummySize{0.7F, 1.5F};
constexpr f32 kHitSlack = 0.15F;           // how far past the dummy's edge the tip may be and still land
constexpr f32 kFlashFadePerSecond = 4.0F;  // a hit flash fades out in a quarter of a second
constexpr Vec2 kStandingPivot{0.5F, 1.0F}; // a box whose position is the middle of its bottom edge
constexpr Vec2 kHangingPivot{0.5F, 0.0F};  // a box whose position is the middle of its top edge
constexpr Color kWhite{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};

// What the example keeps between frames.
struct Arena {
    Entity knight{};
    Entity sword{};
    Entity dummy{};
    Entity status{};
    teserra::ecs::EventCursor events{};
    f32 facing = 1.0F; // +1 right, -1 left: the knight's x scale
    u32 footsteps = 0;
    u32 hits = 0;
    bool autoplay = false;
    f32 clock = 0.0F;
};

// The animator: idle and run blend into each other by speed, and an attack from either plays to its end.
Result<std::shared_ptr<const AnimatorDef>> knightAnimator(const Asset<GltfModel>& model) {
    TESERRA_TRY_ASSIGN(SkeletalClip idle, SkeletalClip::make(model, "idle", true));
    TESERRA_TRY_ASSIGN(SkeletalClip run, SkeletalClip::make(model, "run", true));
    TESERRA_TRY_ASSIGN(SkeletalClip attack, SkeletalClip::make(model, "attack", false));
    auto def = std::make_shared<AnimatorDef>();
    const u32 idleState = def->addState("idle", std::make_shared<const SkeletalClip>(std::move(idle)));
    const u32 runState = def->addState("run", std::make_shared<const SkeletalClip>(std::move(run)));
    const u32 attackState = def->addState("attack", std::make_shared<const SkeletalClip>(std::move(attack)));
    def->addTransition(idleState, runState, {{"speed", CompareOp::Greater, 0.1F}}, {.blendSeconds = 0.15F});
    def->addTransition(runState, idleState, {{"speed", CompareOp::AtMost, 0.1F}}, {.blendSeconds = 0.2F});
    def->addTransition(kAnyAnimatorState, attackState, {{"attack", CompareOp::Equal, true, /*consume=*/true}},
                       {.blendSeconds = 0.06F});
    def->addTransition(attackState, idleState, {}, {.blendSeconds = 0.15F, .waitForEnd = true});
    return std::shared_ptr<const AnimatorDef>(std::move(def));
}

// A plain box of `size`, a sprite of the white texture.
struct Box {
    Vec3 position{0.0F};
    Vec2 size{1.0F};
    Vec2 pivot = kStandingPivot;
    Color tint = kWhite;
    i16 layer = 0;
};

Entity addBox(Scene& level, const Asset<teserra::renderer::Texture>& white, const Box& box) {
    const Entity entity = level.spawn();
    level.add<Transform>(entity, Transform{.position = box.position});
    level.add<SpriteRenderer>(
        entity,
        SpriteRenderer{
            .texture = white, .size = box.size, .pivot = box.pivot, .tint = box.tint, .layer = box.layer});
    return entity;
}

// What the player (or the autoplay script) asks for this frame: a run direction and an attack.
struct Wish {
    f32 run = 0.0F;
    bool attack = false;
};

Wish read(const Input& input, Arena& arena) {
    Wish wish;
    if (arena.autoplay) {
        // Run right, attack the dummy, run left and turn back: every state and both directions.
        const f32 phase = std::fmod(arena.clock, 4.0F);
        wish.run = phase < 1.0F ? 1.0F : (phase > 2.2F && phase < 3.0F ? -1.0F : 0.0F);
        wish.attack = phase >= 1.2F && phase < 1.25F;
        return wish;
    }
    if (input.isDown(Key::D) || input.isDown(Key::Right)) {
        wish.run += 1.0F;
    }
    if (input.isDown(Key::A) || input.isDown(Key::Left)) {
        wish.run -= 1.0F;
    }
    wish.attack = input.wasPressed(Key::J) || input.wasPressed(Key::Space);
    return wish;
}

// Moves the knight and tells its animator how fast it runs and when it attacks; an attack roots it.
void steer(Scene& level, Arena& arena, const Wish& wish, f32 seconds) {
    Animator& animator = level.world().get<Animator>(arena.knight);
    Transform& transform = level.world().get<Transform>(arena.knight);
    const bool attacking = animator.stateName() == "attack";
    const f32 run = attacking ? 0.0F : wish.run;
    if (run != 0.0F) {
        arena.facing = run > 0.0F ? 1.0F : -1.0F;
    }
    transform.scale.x = arena.facing;
    transform.position.x =
        std::clamp(transform.position.x + (run * kRunSpeed * seconds), -kArenaHalfWidth, kArenaHalfWidth);
    animator.parameters.set("speed", std::abs(run) * kRunSpeed);
    if (wish.attack && !attacking) {
        animator.parameters.set("attack", true);
    }
}

// The clips' frame events: footsteps are counted, and a blow that reaches the dummy makes it flash.
void handleEvents(Scene& level, Arena& arena) {
    level.world().resource<teserra::ecs::Events<AnimationEvent>>().read(
        arena.events, [&](const AnimationEvent& event) {
            if (event.entity != arena.knight) {
                return;
            }
            if (event.name == "footstep") {
                ++arena.footsteps;
            } else if (event.name == "hit") {
                // The tip of the sword, where the bone attachment put it (last frame's pose, close enough).
                const Vec4 tip = level.world().get<GlobalTransform>(arena.sword).matrix *
                                 Vec4{0.0F, kSwordLength, 0.0F, 1.0F};
                const Vec3 dummy = level.world().get<Transform>(arena.dummy).position;
                if (std::abs(tip.x - dummy.x) < (kDummySize.x * 0.5F) + kHitSlack &&
                    tip.y < dummy.y + kDummySize.y) {
                    ++arena.hits;
                    level.world().get<SpriteRenderer>(arena.dummy).flash = kWhite;
                }
            }
        });
}

void fadeFlash(Scene& level, const Arena& arena, f32 seconds) {
    Color& flash = level.world().get<SpriteRenderer>(arena.dummy).flash;
    flash.a = std::max(0.0F, flash.a - (kFlashFadePerSecond * seconds));
}

void showStatus(Scene& level, const Arena& arena) {
    level.world().get<Text>(arena.status).text =
        std::format("{:<7} footsteps {}   hits {}\nA D: run   J: attack   Esc: quit",
                    level.world().get<Animator>(arena.knight).stateName(), arena.footsteps, arena.hits);
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    App app{{.title = "Teserra: character", .windowSize = {1280, 720}, .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    Arena arena;
    for (int i = 1; i < argc; ++i) {
        arena.autoplay = arena.autoplay || std::string_view(argv[i]) == "--autoplay";
    }

    const Asset<GltfModel> model = app.assets().load<GltfModel>(std::string(kModelPath));
    if (!model.isLoaded()) {
        TESERRA_LOG_ERROR(LogCategory::App, "The knight could not be loaded from {}", kModelPath);
        return 1;
    }
    Result<std::shared_ptr<const AnimatorDef>> animator = knightAnimator(model);
    if (!animator) {
        TESERRA_LOG_ERROR(LogCategory::App, "The knight's animations are not usable: {}", animator.error());
        return 1;
    }

    Scene& level = app.scenes().create("character");
    const std::vector<Asset<teserra::renderer::Texture>> partTextures =
        teserra::scene::gltfPartTextures(model.get(), kModelPath, app.assets(), app.device());
    // The knight's parts have no images, so each has the white texture: the ground, the dummy and the sword
    // are boxes of it too.
    const Asset<teserra::renderer::Texture>& white = partTextures.front();

    arena.knight = level.spawn();
    level.add<Transform>(arena.knight, Transform{.position = {-1.5F, 0.0F, 0.0F}});
    level.add<Skeleton>(arena.knight, Skeleton{.model = model});
    level.add<SkeletalPlayer>(arena.knight);
    level.add<Animator>(arena.knight, Animator{.def = std::move(*animator)});
    level.add<SkinnedMeshRenderer>(arena.knight, SkinnedMeshRenderer{.textures = partTextures, .layer = 10});

    // The sword: a child of the knight on the joint of its front hand, over the knight's parts. Its blade
    // runs along the box's +y, which the offset turns forward and down from the hand, so it hangs in guard at
    // rest and lies level at the moment of the blow.
    arena.sword = addBox(level, white,
                         {.size = {0.09F, kSwordLength},
                          .tint = {.r = 0.85F, .g = 0.87F, .b = 0.92F, .a = 1.0F},
                          .layer = 11});
    setParent(level.world(), arena.sword, arena.knight);
    Transform grip;
    grip.setRotation2D(math::radians(-135.0F));
    level.add<BoneAttachment>(arena.sword, BoneAttachment{.bone = "hand.front", .offset = grip});
    const Entity crossGuard = addBox(level, white,
                                     {.position = {0.0F, 0.06F, 0.0F},
                                      .size = {0.32F, 0.06F},
                                      .tint = {.r = 0.45F, .g = 0.32F, .b = 0.12F, .a = 1.0F},
                                      .layer = 12});
    setParent(level.world(), crossGuard, arena.sword);

    // The ground under everything, and the training dummy standing on it.
    addBox(level, white,
           {.size = {2.0F * (kArenaHalfWidth + 6.0F), 3.0F},
            .pivot = kHangingPivot,
            .tint = {.r = 0.16F, .g = 0.24F, .b = 0.14F, .a = 1.0F}});
    arena.dummy = addBox(level, white,
                         {.position = {3.0F, 0.0F, 0.0F},
                          .size = kDummySize,
                          .tint = {.r = 0.55F, .g = 0.4F, .b = 0.22F, .a = 1.0F},
                          .layer = 5});

    const Entity camera = level.spawn();
    level.add<Transform>(camera, Transform{.position = {0.0F, 1.6F, 0.0F}});
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 6.0F},
                                     .clearColor = {.r = 0.42F, .g = 0.6F, .b = 0.78F, .a = 1.0F}});
    level.add<CameraFollow>(camera, CameraFollow{.target = arena.knight, .offset = {0.0F, 1.6F}});

    arena.status = level.spawn();
    level.add<Transform>(arena.status, Transform{.position = {-5.1F, 2.7F, 0.0F}});
    setParent(level.world(), arena.status, camera);
    level.add<Text>(arena.status, Text{.text = {}, .size = 0.28F});

    const auto update = [&](App& running, f32 seconds) {
        const Input& input = running.input();
        arena.clock += seconds;
        if (input.wasPressed(Key::Escape)) {
            running.quit();
        }
        steer(level, arena, read(input, arena), seconds);
        handleEvents(level, arena);
        fadeFlash(level, arena, seconds);
        showStatus(level, arena);
    };
    const int exitCode = app.run(level, {.update = update});
    log::flush();
    return exitCode;
}
