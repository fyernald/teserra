#include <teserra/scene/scene.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/core/random.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/camera_blend.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_shake.hpp>
#include <teserra/scene/camera_transition.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/captions.hpp>
#include <teserra/scene/character_controller.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/scene_fade.hpp>
#include <teserra/scene/scene_manager.hpp>
#include <teserra/scene/state_machine.hpp>
#include <teserra/scene/step_motion.hpp>
#if TESERRA_HAS_ASSETS
#include <teserra/scene/animator.hpp>
#include <teserra/scene/animator_file.hpp>
#include <teserra/scene/bone_attachment.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/skeleton.hpp>
#include <teserra/scene/state_machine_file.hpp>
#endif
#include <teserra/scene/timers.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/tween.hpp>
#include <teserra/scene/ui.hpp>
#if TESERRA_HAS_RENDERER
#include <teserra/scene/ui_widgets.hpp>
#endif
#if TESERRA_HAS_AUDIO
#include <teserra/scene/audio_components.hpp>
#endif
#if TESERRA_HAS_RENDERER
#include <teserra/scene/collision_debug.hpp>
#include <teserra/scene/parallax.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/physics_debug.hpp>
#include <teserra/scene/post_process.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/shapes.hpp>
#include <teserra/scene/sprite_animation.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/text_images.hpp>
#include <teserra/scene/typed_text.hpp>
#endif
#if TESERRA_HAS_RENDERER && TESERRA_HAS_ASSETS
#include <teserra/scene/localized_text.hpp>
#include <teserra/scene/skinning.hpp>
#include <teserra/scene/ui_dock.hpp>
#include <teserra/scene/ui_theme.hpp>
#endif

#include <algorithm>
#include <utility>

namespace teserra::scene {

Scene::Scene(std::string name)
    : m_name(std::move(name)) {
    m_world.insertResource<Time>();
    m_world.insertResource<Random>();                // seed 1; the App seeds it when the scene first runs
    m_world.insertResource<AccessibilitySettings>(); // the App copies its own into it
    m_world.insertResource<CaptionQueue>();
    m_world.insertResource<SceneFade>(); // the App writes it while it changes scenes
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kCaptionSystemName), captionSystem)
        .writesResource<CaptionQueue>()
        .readsResource<Time>()
        .readsResource<AccessibilitySettings>();
    m_world.insertResource<TransformHierarchyScratch>();
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kTransformSystemName), transformSystem)
        .display()
        .reads<Transform>()
        .reads<Parent>()
        .reads<StepMotion2D>()
        .readsResource<Time>()
        .writes<GlobalTransform>()
        .writes<Children>()
        .writesResource<TransformHierarchyScratch>();
    ecs::addEvents<CollisionStarted>(m_world);
    ecs::addEvents<CollisionEnded>(m_world);
    ecs::addEvents<CollisionHit>(m_world);
    ecs::addEvents<JointBroken>(m_world);
    m_world.insertResource<PhysicsWorld2D>();
    m_schedule.add(ecs::Phase::FixedUpdate, std::string(kPhysicsSystemName), physicsSystem)
        .writes<Transform>()
        .writes<RigidBody2D>()
        .writes<Joint2D>()
        .writes<CharacterController2D>()
        .writes<StepMotion2D>()
        .reads<Collider2D>()
        .reads<TilemapCollider2D>()
        .reads<Tilemap>()
#if TESERRA_HAS_RENDERER
        .reads<TilemapRenderer>()
#endif
        .reads<Parent>()
        .readsResource<Time>()
        .writesResource<PhysicsWorld2D>()
        .sendsEvents<CollisionStarted>()
        .sendsEvents<CollisionEnded>()
        .sendsEvents<CollisionHit>()
        .sendsEvents<JointBroken>();
    ecs::addEvents<TweenFinished>(m_world);
    ecs::addEvents<TimerFinished>(m_world);
    ecs::addEvents<StateChanged>(m_world);
#if TESERRA_HAS_ASSETS
    // Clips that animate fields by name: the App points the context at its schema.
    m_world.insertResource<AnimationContext>();
    m_world.insertResource<AnimatorContext>();
    m_world.insertResource<StateMachineFunctions>();
    // Before the game's Update, where its state machine system runs, so a file's new states apply this frame.
    m_schedule
        .add(ecs::Phase::PreUpdate, std::string(kStateMachineSourceSystemName), stateMachineSourceSystem)
        .writes<StateMachineSource>()
        .writes<StateMachine>()
        .readsResource<StateMachineFunctions>();
    ecs::addEvents<ClipFinished>(m_world);
    ecs::addEvents<AnimationEvent>(m_world);
    ecs::addEvents<AnimatorStateChanged>(m_world);
    m_schedule.add(ecs::Phase::Update, std::string(kAnimatorSystemName), animatorSystem)
        .writes<Animator>()
        .writes<AnimationPlayer>()
        .writes<SkeletalPlayer>()
        .readsResource<AnimatorContext>()
        .sendsEvents<AnimatorStateChanged>()
        .before(kPropertyAnimationSystemName)
        .before(kSkeletalAnimationSystemName);
    m_schedule
        .add(ecs::Phase::Update, std::string(kPropertyAnimationSystemName),
             [this](ecs::SystemContext& context) { propertyAnimationSystem(context, m_world); })
        .writes<AnimationPlayer>()
        .readsResource<AnimationContext>()
        .readsResource<Time>()
        .sendsEvents<ClipFinished>()
        .sendsEvents<AnimationEvent>();
    m_schedule.add(ecs::Phase::Update, std::string(kSkeletalAnimationSystemName), skeletalAnimationSystem)
        .writes<SkeletalPlayer>()
        .writes<Skeleton>()
        .readsResource<Time>()
        .sendsEvents<ClipFinished>()
        .sendsEvents<AnimationEvent>();
    // After the clips of Update have posed the skeletons, so skinning sees this frame's pose.
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kSkeletonSystemName), skeletonSystem)
        .display()
        .writes<Skeleton>();
    // Between this frame's joints and the transforms, so an attached entity and its children are on the bone.
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kBoneAttachmentSystemName), boneAttachmentSystem)
        .writes<BoneAttachment>()
        .reads<Parent>()
        .reads<Skeleton>()
        .writes<Transform>()
        .after(kSkeletonSystemName)
        .before(kTransformSystemName);
#endif
    // First in Update, with the tweens, so the game's own Update systems see this frame's TimerFinished
    // events.
    m_schedule.add(ecs::Phase::Update, std::string(kTimerSystemName), timerSystem)
        .writes<Timers>()
        .readsResource<Time>()
        .sendsEvents<TimerFinished>();
    // In Update and added first, so the game's own Update systems see tweened values and run after it.
#if TESERRA_HAS_RENDERER
    m_schedule.add(ecs::Phase::Update, std::string(kTweenSystemName), tweenSystem)
        .writes<Tween>()
        .writes<Transform>()
        .writes<SpriteRenderer>()
        .writes<Text>()
        .readsResource<Time>()
        .sendsEvents<TweenFinished>();
    // Dialogue text that types itself out, on real time unless the game says otherwise.
    ecs::addEvents<TypedTextFinished>(m_world);
    m_schedule.add(ecs::Phase::Update, std::string(kTypedTextSystemName), typedTextSystem)
        .writes<TypedText>()
        .writes<Text>()
        .readsResource<Time>()
        .sendsEvents<TypedTextFinished>();
#else
    m_schedule.add(ecs::Phase::Update, std::string(kTweenSystemName), tweenSystem)
        .writes<Tween>()
        .writes<Transform>()
        .readsResource<Time>()
        .sendsEvents<TweenFinished>();
#endif
    ecs::addEvents<CameraTransitionFinished>(m_world);
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kCameraTransitionSystemName), cameraTransitionSystem)
        .writes<CameraTransition>()
        .writes<CameraZoom>()
        .writes<CameraFollow>()
        .writes<Transform>()
        .readsResource<Time>()
        .sendsEvents<CameraTransitionFinished>()
        .before(kTransformSystemName);
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kCameraFollowSystemName), cameraFollowSystem)
        .writes<CameraFollow>()
        .reads<CameraTransition>()
        .reads<CameraBlend>()
        .writes<Transform>()
        .reads<StepMotion2D>()
        .reads<GlobalTransform>()
        .reads<Parent>()
        .readsResource<Time>()
        .after(kCameraTransitionSystemName)
        .before(kTransformSystemName);
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kCameraZoomSystemName), cameraZoomSystem)
        .writes<CameraZoom>()
        .readsResource<Time>()
        .after(kCameraTransitionSystemName);
    // After the follow and the zoom, so the shots are where they are going to be, and before the transforms.
    ecs::addEvents<CameraBlendFinished>(m_world);
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kCameraBlendSystemName), cameraBlendSystem)
        .writes<CameraBlend>()
        .writes<CameraZoom>()
        .writes<CameraFollow>()
        .writes<Transform>()
        .readsResource<Time>()
        .sendsEvents<CameraBlendFinished>()
        .after(kCameraTransitionSystemName)
        .after(kCameraFollowSystemName)
        .after(kCameraZoomSystemName)
        .before(kTransformSystemName);
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kCameraShakeSystemName), cameraShakeSystem)
        .writes<CameraShake>()
        .readsResource<Time>();
#if TESERRA_HAS_RENDERER && TESERRA_HAS_ASSETS
    // Texts that follow the language; the App points the context at its Localizer.
    m_world.insertResource<LocalizationContext>();
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kLocalizedTextSystemName), localizedTextSystem)
        .writes<LocalizedText>()
        .writes<Text>()
        .readsResource<LocalizationContext>()
        .before(kTransformSystemName);
#endif
    m_world.insertResource<UiScreen>();
    m_world.insertResource<UiSettings>();
    m_world.insertResource<UiPointer>();
    m_world.insertResource<UiLayoutScratch>();
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiPointerSystemName), uiPointerSystem)
        .reads<UiRect>()
        .reads<UiResolved>()
        .readsResource<UiScreen>()
        .readsResource<UiSettings>()
        .writesResource<UiPointer>();
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiScrollSystemName), uiScrollSystem)
        .reads<UiResolved>()
        .writes<UiScroll>()
        .readsResource<UiScreen>()
        .readsResource<UiPointer>()
        .after(kUiPointerSystemName);
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kUiLayoutSystemName), uiLayoutSystem)
        .display()
        .reads<UiRect>()
        .reads<UiContainer>()
        .writes<UiScroll>()
        .reads<UiLayoutItem>()
        .reads<Children>()
        .reads<Transform>()
        .reads<Parent>()
        .writes<UiResolved>()
        .readsResource<UiScreen>()
        .readsResource<UiSettings>()
        .writesResource<UiLayoutScratch>();
    m_world.insertResource<CollisionState>();
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kCollisionSystemName), collisionSystem)
        .reads<Collider>()
        .reads<GlobalTransform>()
        .readsResource<CollisionSettings>()
        .writesResource<CollisionState>()
        .sendsEvents<CollisionStarted>()
        .sendsEvents<CollisionEnded>()
        .after(kTransformSystemName);
#if TESERRA_HAS_AUDIO
    m_world.insertResource<AudioSourceVoices>();
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kAudioSystemName), audioSystem)
        .reads<AudioSource>()
        .reads<AudioListener>()
        .reads<GlobalTransform>()
        .reads<Transform>()
        .writesResource<AudioSourceVoices>()
        .writesResource<audio::Audio>()
        .after(kTransformSystemName);
#endif
#if TESERRA_HAS_RENDERER
    m_world.insertResource<UiTextFitScratch>();
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kUiTextFitSystemName), uiTextFitSystem)
        .reads<UiTextFit>()
        .reads<TextImages>()
        .writes<Text>()
        .writes<UiRect>()
        .readsResource<DefaultFont>()
        .writesResource<UiTextFitScratch>()
        .before(kUiLayoutSystemName);
    m_world.insertResource<RenderExtraction>();
    m_world.insertResource<renderer::DebugDrawList>();
    m_world.insertResource<renderer::DebugUnderlay>();
    m_world.insertResource<CollisionDebug>();
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kCollisionDebugSystemName), collisionDebugSystem)
        .display()
        .reads<Collider>()
        .reads<GlobalTransform>()
        .readsResource<CollisionDebug>()
        .readsResource<CollisionState>()
        .writesResource<renderer::DebugDrawList>()
        .after(kCollisionSystemName);
    m_world.insertResource<PhysicsDebug>();
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kPhysicsDebugSystemName), physicsDebugSystem)
        .display()
        .readsResource<PhysicsDebug>()
        .writesResource<PhysicsWorld2D>()
        .writesResource<renderer::DebugDrawList>();
    m_world.insertResource<AmbientLight>();
    m_world.insertResource<PostProcess>();
    m_world.insertResource<UiFocus>();
    m_world.insertResource<UiWidgetState>();
    m_world.insertResource<UiTooltipState>();
    m_world.insertResource<UiDragState>();
    m_world.insertResource<UiScrollDrag>();
    ecs::addEvents<UiClicked>(m_world);
    ecs::addEvents<UiValueChanged>(m_world);
    ecs::addEvents<UiToggled>(m_world);
    ecs::addEvents<UiTextChanged>(m_world);
    ecs::addEvents<UiTextSubmitted>(m_world);
    ecs::addEvents<UiModalDismissed>(m_world);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiModalSystemName), uiModalSystem)
        .writes<UiModal>()
        .writes<UiRect>()
        .reads<UiResolved>()
        .reads<UiDropdown>()
        .reads<UiMenu>()
        .reads<Parent>()
        .readsResource<UiScreen>()
        .writesResource<UiPointer>()
        .writesResource<UiFocus>()
        .sendsEvents<UiModalDismissed>()
        .readsResource<UiDragState>()
        .after(kUiPointerSystemName);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiWidgetSystemName), uiWidgetSystem)
        .readsResource<UiSettings>()
        .readsResource<Time>()
        .reads<UiResolved>()
        .reads<Parent>()
        .reads<UiContainer>()
        .writes<UiScroll>()
        .writes<UiButton>()
        .writes<UiSlider>()
        .writes<UiToggle>()
        .reads<UiToggleGroup>()
        .reads<UiTextInput>()
        .writes<SpriteRenderer>()
        .reads<UiTextStates>()
        .writes<Text>()
        .reads<UiDropdown>()
        .reads<UiDropdownOption>()
        .reads<UiMenu>()
        .reads<UiMenuItem>()
        .readsResource<UiScreen>()
        .readsResource<UiScrollDrag>()
        .writesResource<UiPointer>()
        .writesResource<UiFocus>()
        .writesResource<UiWidgetState>()
        .sendsEvents<UiClicked>()
        .sendsEvents<UiValueChanged>()
        .sendsEvents<UiToggled>()
        .reads<UiModal>()
        .reads<UiRect>()
        .reads<Parent>()
        .reads<UiDraggable>()
        .readsResource<UiDragState>()
        .after(kUiModalSystemName);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiTextInputSystemName), uiTextInputSystem)
        .writes<UiTextInput>()
        .writes<Text>()
        .writesResource<UiScreen>()
        .readsResource<UiFocus>()
        .sendsEvents<UiTextChanged>()
        .sendsEvents<UiTextSubmitted>()
        .after(kUiWidgetSystemName);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiNumberFieldSystemName), uiNumberFieldSystem)
        .writes<UiNumberField>()
        .writes<UiTextInput>()
        .writes<Text>()
        .readsResource<UiScreen>()
        .readsResource<UiPointer>()
        .readsResource<UiWidgetState>()
        .readsResource<UiSettings>()
        .writesResource<UiFocus>()
        .sendsEvents<UiValueChanged>()
        .after(kUiTextInputSystemName);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiTabSystemName), uiTabSystem)
        .reads<UiTabPanel>()
        .reads<UiToggleMark>()
        .reads<UiToggle>()
        .reads<UiToggleGroup>()
        .reads<UiTabIndex>()
        .writes<UiRect>()
        .after(kUiWidgetSystemName);
    ecs::addEvents<UiDropdownChanged>(m_world);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiDropdownSystemName), uiDropdownSystem)
        .writes<UiDropdown>()
        .reads<UiDropdownOption>()
        .reads<UiDropdownList>()
        .reads<UiResolved>()
        .writes<UiRect>()
        .writes<Text>()
        .readsResource<UiScreen>()
        .readsResource<UiPointer>()
        .writesResource<UiFocus>()
        .readsEvents<UiClicked>()
        .sendsEvents<UiDropdownChanged>()
        .after(kUiWidgetSystemName);
    ecs::addEvents<UiDragStarted>(m_world);
    ecs::addEvents<UiDropped>(m_world);
    ecs::addEvents<UiDragCancelled>(m_world);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiDragSystemName), uiDragSystem)
        .reads<UiDraggable>()
        .reads<UiDropTarget>()
        .reads<UiResolved>()
        .reads<UiButton>()
        .reads<UiModal>()
        .reads<Parent>()
        .writes<UiRect>()
        .readsResource<UiScreen>()
        .readsResource<UiSettings>()
        .readsResource<UiFocus>()
        .writesResource<UiPointer>()
        .writesResource<UiWidgetState>()
        .writesResource<UiDragState>()
        .sendsEvents<UiDragStarted>()
        .sendsEvents<UiDropped>()
        .sendsEvents<UiDragCancelled>()
        .after(kUiDropdownSystemName);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiScrollDragSystemName), uiScrollDragSystem)
        .writes<UiScroll>()
        .reads<UiRect>()
        .reads<UiResolved>()
        .reads<UiSlider>()
        .reads<UiScrollBar>()
        .reads<UiModal>()
        .reads<Parent>()
        .readsResource<UiScreen>()
        .writesResource<UiPointer>()
        .writesResource<UiWidgetState>()
        .readsResource<UiDragState>()
        .writesResource<UiScrollDrag>()
        .after(kUiDragSystemName)
        .before(kUiScrollBarSystemName);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiScrollBarSystemName), uiScrollBarSystem)
        .writes<UiScrollBar>()
        .writes<UiScroll>()
        .writes<UiRect>()
        .reads<UiResolved>()
        .readsResource<UiScreen>()
        .readsResource<UiPointer>()
        .readsResource<UiWidgetState>()
        .after(kUiWidgetSystemName);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiSplitterSystemName), uiSplitterSystem)
        .writes<UiSplitter>()
        .writes<UiRect>()
        .reads<UiContainer>()
        .reads<UiResolved>()
        .reads<Parent>()
        .readsResource<UiScreen>()
        .readsResource<UiPointer>()
        .readsResource<UiWidgetState>()
        .after(kUiWidgetSystemName);
    ecs::addEvents<UiTreeSelected>(m_world);
    ecs::addEvents<UiTreeDropped>(m_world);
    m_world.insertResource<UiTreeState>();
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiTreeSystemName), uiTreeSystem)
        .writes<UiTree>()
        .writes<UiTreeRow>()
        .reads<UiTreeArrow>()
        .reads<Children>()
        .reads<UiResolved>()
        .writes<UiRect>()
        .writes<UiContainer>()
        .writes<UiToggle>()
        .readsResource<UiScreen>()
        .readsResource<UiPointer>()
        .writesResource<UiTreeState>()
        .readsEvents<UiClicked>()
        .readsEvents<UiDropped>()
        .sendsEvents<UiTreeSelected>()
        .sendsEvents<UiTreeDropped>()
        .after(kUiDragSystemName);
    m_world.insertResource<UiMenuState>();
    ecs::addEvents<UiMenuChosen>(m_world);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiMenuSystemName), uiMenuSystem)
        .writes<UiMenu>()
        .reads<UiMenuList>()
        .reads<UiMenuItem>()
        .reads<UiContextMenu>()
        .reads<UiButton>()
        .reads<UiResolved>()
        .reads<UiModal>()
        .reads<Children>()
        .reads<Parent>()
        .writes<UiRect>()
        .writes<UiToggle>()
        .readsResource<UiScreen>()
        .readsResource<UiSettings>()
        .readsResource<UiPointer>()
        .writesResource<UiFocus>()
        .writesResource<UiMenuState>()
        .readsEvents<UiClicked>()
        .sendsEvents<UiMenuChosen>()
        .after(kUiWidgetSystemName);
    m_world.insertResource<UiLinkState>();
    ecs::addEvents<UiLinkClicked>(m_world);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiLinkSystemName), uiLinkSystem)
        .writes<UiLinks>()
        .reads<Text>()
        .reads<UiTextPadding>()
        .reads<TextImages>()
        .reads<UiRect>()
        .reads<UiResolved>()
        .reads<UiModal>()
        .reads<UiDropdown>()
        .reads<UiMenu>()
        .reads<Parent>()
        .readsResource<UiScreen>()
        .readsResource<UiDragState>()
        .readsResource<UiScrollDrag>()
        .readsResource<DefaultFont>()
        .writesResource<UiPointer>()
        .writesResource<UiLinkState>()
        .sendsEvents<UiLinkClicked>()
        .after(kUiWidgetSystemName)
        .before(kUiDropdownSystemName) // whose list closes on a press, which is then no link's
        .before(kUiMenuSystemName);
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiTooltipSystemName), uiTooltipSystem)
        .reads<UiTooltip>()
        .reads<UiModal>()
        .reads<UiResolved>()
        .reads<Parent>()
        .writes<UiRect>()
        .readsResource<UiScreen>()
        .readsResource<UiSettings>()
        .readsResource<UiPointer>()
        .readsResource<UiFocus>()
        .readsResource<Time>()
        .writesResource<UiTooltipState>()
        .readsResource<UiDragState>()
        .after(kUiDragSystemName);
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kUiProgressSystemName), uiProgressSystem)
        .writes<UiProgressBar>()
        .readsResource<Time>();
    ecs::addEvents<AnimationFinished>(m_world);
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kSpriteAnimationSystemName), spriteAnimationSystem)
        .writes<SpriteAnimation>()
        .writes<SpriteRenderer>()
        .readsResource<Time>()
        .sendsEvents<AnimationFinished>();
    m_world.insertResource<Wind>();
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kParticleSystemName), particleSystem)
        .writes<ParticleEmitter>()
        .reads<ParticleAttractor>()
        .reads<GlobalTransform>()
        .reads<Tilemap>()
        .reads<TilemapRenderer>()
        .readsResource<Time>()
        .readsResource<Wind>()
        .readsResource<AccessibilitySettings>()
        .readsResource<RenderExtraction>()
        .readsResource<CollisionState>()
        .after(kTransformSystemName)
        .after(kCollisionSystemName);
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kShapeSystemName), shapeSystem)
        .display()
        .writes<PolygonRenderer>()
        .writes<TrailRenderer>()
        .reads<GlobalTransform>()
        .readsResource<Time>()
        .after(kTransformSystemName);
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kParallaxSystemName), parallaxSystem)
        .reads<ParallaxLayer>()
        .writes<Transform>()
        .reads<Camera>()
        .reads<CameraLimits>()
        .reads<CameraZoom>()
        .readsResource<RenderExtraction>()
        .readsResource<PixelSnap>()
        .after(kCameraFollowSystemName)
        .after(kCameraZoomSystemName)
        .after(kCameraBlendSystemName)
        .before(kTransformSystemName);
    m_schedule.add(ecs::Phase::Extract, std::string(kRenderExtractionSystemName), renderExtractionSystem)
        .display()
        .reads<Camera>()
        .reads<CameraLimits>()
        .reads<CameraShake>()
        .reads<CameraZoom>()
        .reads<GlobalTransform>()
        .reads<SpriteRenderer>()
        .reads<YSort>()
        .reads<RenderLayers>()
        .reads<TilemapRenderer>()
        .reads<Text>()
        .reads<TextImages>()
        .reads<ParticleEmitter>()
        .reads<SpriteDeform>()
        .reads<PointLight2D>()
        .reads<LightOccluder2D>()
        .readsResource<AmbientLight>()
        .readsResource<PostProcess>()
        .readsResource<AccessibilitySettings>()
        .readsResource<SceneFade>()
        .reads<Parent>()
        .reads<UiRect>()
        .reads<UiResolved>()
        .reads<UiTextPadding>()
        .reads<UiNineSlice>()
        .reads<UiProgressBar>()
        .reads<UiSlider>()
        .reads<UiLinks>()
        .readsResource<UiScreen>()
        .readsResource<UiSettings>()
        .writes<Tilemap>()
        .readsResource<Time>()
        .readsResource<PixelSnap>()
        .readsResource<DefaultFont>()
        .writesResource<RenderExtraction>()
        .writesResource<renderer::DebugDrawList>()
        .writesResource<renderer::DebugUnderlay>();
    // After the render extraction, which clears the packet and adds the views the shapes are culled against.
    m_schedule.add(ecs::Phase::Extract, std::string(kShapeExtractionSystemName), shapeExtractionSystem)
        .display()
        .reads<LineRenderer>()
        .reads<PolygonRenderer>()
        .reads<TrailRenderer>()
        .reads<RenderLayers>()
        .reads<GlobalTransform>()
        .writesResource<RenderExtraction>()
        .after(kRenderExtractionSystemName);
#endif
#if TESERRA_HAS_RENDERER && TESERRA_HAS_ASSETS
    ecs::addEvents<UiDockChanged>(m_world);
    m_world.insertResource<UiDockState>();
    // After the drags and the splitters of the frame, whose drops and fractions it applies to the layouts.
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiDockSystemName), uiDockSystem)
        .writes<UiDock>()
        .reads<UiDockPanel>()
        .reads<UiDockTab>()
        .reads<UiDockClose>()
        .reads<UiDockZone>()
        .reads<UiDockBar>()
        .reads<UiSplitter>()
        .reads<Parent>()
        .reads<UiContainer>()
        .writes<UiRect>()
        .writes<UiToggle>()
        .writes<Text>()
        .readsResource<UiDragState>()
        .writesResource<UiDockState>()
        .readsEvents<UiDropped>()
        .readsEvents<UiClicked>()
        .readsEvents<UiDragStarted>()
        .sendsEvents<UiDockChanged>()
        .after(kUiDragSystemName)
        .after(kUiSplitterSystemName);
    m_world.insertResource<UiThemeSettings>(); // the App copies its theme into it
    // Before the widget system, which tints a button's sprite from the colors the theme writes.
    m_schedule.add(ecs::Phase::PreUpdate, std::string(kUiThemeSystemName), uiThemeSystem)
        .reads<UiStyle>()
        .writes<UiStyleApplied>()
        .writes<UiButton>()
        .writes<UiToggle>()
        .writes<UiSlider>()
        .writes<UiProgressBar>()
        .writes<UiNineSlice>()
        .writes<UiTextStates>()
        .writes<SpriteRenderer>()
        .writes<Text>()
        .readsResource<UiThemeSettings>()
        .readsResource<AccessibilitySettings>()
        .before(kUiWidgetSystemName);
    // Once more before the layout, for the widgets the game made in Update: they show the theme's look in
    // the frame they are made, not the default white for one frame.
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kUiThemeLateSystemName), uiThemeSystem)
        .reads<UiStyle>()
        .writes<UiStyleApplied>()
        .writes<UiButton>()
        .writes<UiToggle>()
        .writes<UiSlider>()
        .writes<UiProgressBar>()
        .writes<UiNineSlice>()
        .writes<UiTextStates>()
        .writes<SpriteRenderer>()
        .writes<Text>()
        .readsResource<UiThemeSettings>()
        .readsResource<AccessibilitySettings>()
        .before(kUiTextFitSystemName) // a style's text size changes what a text fits
        .before(kUiLayoutSystemName);
    // Then what Update changed in the widgets, so it shows in this frame: the rows of a tree, the number of a
    // field, the tint of a toggle set by the game.
    m_schedule.add(ecs::Phase::PostUpdate, std::string(kUiWidgetLateSystemName), uiWidgetLateSystem)
        .reads<UiTree>()
        .writes<UiTreeRow>()
        .reads<UiTreeArrow>()
        .reads<Children>()
        .reads<Parent>()
        .writes<UiRect>()
        .writes<UiContainer>()
        .writes<UiToggle>()
        .reads<UiToggleMark>()
        .writes<UiButton>()
        .reads<UiNumberField>()
        .reads<UiDropdown>()
        .reads<UiDropdownOption>()
        .reads<UiDropdownList>()
        .writes<UiTextInput>()
        .reads<UiTextStates>()
        .writes<SpriteRenderer>()
        .writes<Text>()
        .readsResource<UiFocus>()
        .writesResource<UiTreeState>()
        .after(kUiThemeLateSystemName)
        .before(kUiTextFitSystemName)
        .before(kUiLayoutSystemName);
    // After the render extraction, which clears the packet and adds the views the models are culled against.
    m_schedule.add(ecs::Phase::Extract, std::string(kSkinningSystemName), skinningSystem)
        .display()
        .reads<Skeleton>()
        .reads<SkinnedMeshRenderer>()
        .reads<YSort>()
        .reads<RenderLayers>()
        .reads<GlobalTransform>()
        .readsResource<AccessibilitySettings>()
        .writesResource<RenderExtraction>()
        .after(kRenderExtractionSystemName);
#endif
}

void Scene::run(ecs::Phase phase) {
    TESERRA_PROFILE_SCOPE_DYNAMIC(ecs::phaseName(phase));
    if (phase == ecs::Phase::PreUpdate) {
        ecs::updateEvents(m_world); // the frame starts: last frame's events become the previous ones
    }
    if (phase == ecs::Phase::Startup) {
        if (m_started) {
            return;
        }
        m_started = true;
    }
    m_schedule.run(phase, m_world);
}

void Scene::reset() {
#if TESERRA_HAS_AUDIO
    stopAudioSources(m_world);
#endif
    m_world.destroyAll();
    m_world.resource<Time>() = Time{};
    m_world.resource<CollisionState>() = CollisionState{};
    m_world.resource<PhysicsWorld2D>().clear();
    m_world.resource<UiPointer>() = UiPointer{};
    // Each update moves the current events to the previous ones and drops the previous ones: after two,
    // none are left.
    ecs::updateEvents(m_world);
    ecs::updateEvents(m_world);
    m_started = false;
}

void Scene::enter() {
    if (m_onEnter) {
        m_onEnter(*this);
    }
}

void Scene::exit() {
#if TESERRA_HAS_AUDIO
    stopAudioSources(m_world);
#endif
    if (m_onExit) {
        m_onExit(*this);
    }
}

Scene& SceneManager::create(std::string name) {
    TESERRA_ASSERT(find(name) == nullptr, "A scene named '{}' already exists", name);
    m_scenes.push_back(std::make_unique<Scene>(std::move(name)));
    return *m_scenes.back();
}

Scene* SceneManager::find(std::string_view name) noexcept {
    const auto found =
        std::ranges::find_if(m_scenes, [&](const auto& scene) { return scene->name() == name; });
    return found != m_scenes.end() ? found->get() : nullptr;
}

void SceneManager::switchTo(Scene& scene) {
    TESERRA_ASSERT(owns(scene), "Switching to scene '{}', which belongs to another SceneManager",
                   scene.name());
    m_pending = &scene;
}

void SceneManager::beginFrame() {
    if (m_pending == nullptr) {
        return;
    }
    Scene* const next = std::exchange(m_pending, nullptr);
    if (m_active != nullptr) {
        m_active->exit();
    }
    m_active = next;
    m_active->enter();
}

void SceneManager::destroy(Scene& scene) {
    TESERRA_ASSERT(owns(scene), "Destroying scene '{}', which belongs to another SceneManager", scene.name());
    TESERRA_ASSERT(&scene != m_active, "Destroying scene '{}', which is active", scene.name());
    TESERRA_ASSERT(&scene != m_pending, "Destroying scene '{}', which a switch is pending to", scene.name());
    if (&scene == m_active || &scene == m_pending) {
        return;
    }
    std::erase_if(m_scenes, [&](const auto& owned) { return owned.get() == &scene; });
}

bool SceneManager::owns(const Scene& scene) const noexcept {
    return std::ranges::any_of(m_scenes, [&](const auto& owned) { return owned.get() == &scene; });
}

} // namespace teserra::scene
