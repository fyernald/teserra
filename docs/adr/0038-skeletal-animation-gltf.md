# ADR-0038: 2D skeletal animation imported from glTF 2.0, skinned on the CPU

- **Status:** Proposed
- **Date:** 2026-12-16
- **Related:** #589 (animation tracks, events and state machines), #695, #696, #697 (property clips, clip files, the Animator), [ADR-0024 coordinate conventions](0024-coordinate-conventions.md), [ADR-0025 JSON](0025-json-yyjson.md), [ecs.md](../architecture/ecs.md#property-animation), [renderer.md](../architecture/renderer.md#3d-readiness-checklist)

## Context

#589 is done except two-dimensional skeletal animation and the character demo. Property clips with easing and events, clip files that reload and the Animator with parameters, triggers and crossfades are in (#695, #696, #697), so a character can already switch between idle, run and attack; what it cannot do is bend. A skeleton gives a character bones that a clip rotates and moves, and parts that follow the bones: whole images parented to a bone (cutout animation), or meshes whose vertices are weighted to several bones, so an arm bends at the elbow.

#589 leaves two decisions open: which exchange format the engine imports, and the clip format. This ADR decides the first and how skeletal clips fit next to property clips, so the work can be broken down.

What the solution must do:

- Import skeletons, the parts that follow them and their animations from a tool that artists use and that runs on Windows and Linux, with no license cost for a game that uses the engine.
- Play skeletal clips through the existing Animator, with its parameters, transitions, crossfades and frame events, so a character's state machine does not care whether its clips are property clips or skeletal ones.
- Draw a posed character with the sprite material, sorted with the other sprites, and with no allocation in a steady frame (#589's acceptance criteria).
- Leave a path to 3D skinned meshes without a second importer (the renderer's 3D readiness checklist).

## Decision (proposed)

### Exchange format: glTF 2.0

- **glTF 2.0**, the open Khronos format, as `.glb` (one binary file) and as `.gltf` with its buffers and images in separate files. Blender exports both, and any other tool that writes glTF skins works the same way.
- **No conversion of coordinates:** glTF is right-handed with +Y up and +Z toward the viewer, the engine's world convention ([ADR-0024](0024-coordinate-conventions.md)). A 2D character is modelled in the x-y plane; z is kept as it is.
- **The engine reads glTF itself**, with the existing JSON view ([ADR-0025](0025-json-yyjson.md)) for the JSON part, as it reads Tiled maps. The subset a 2D character needs is small: nodes, one skin, triangle meshes with positions, texture coordinates, joints and weights, the base color texture of a material, and animations of the joints' translation, rotation and scale with step or linear interpolation. Everything else fails the load with an Error that names it (morph targets, cubic spline keys, sparse accessors, more than four joints per vertex, a second skin), or is ignored where it does not change the result (cameras, lights, normals).
- **Buffers and images** come from the `.glb`'s binary chunk or from files next to the `.gltf`, read through the mount points, so a model loads from a pack like any asset. Buffers and images embedded as base64 `data:` URIs, which Blender writes only when asked, are read too, with the base64 decoder that #588's Tiled loader uses, moved where both loaders share it.

### What a model is

- **`assets::GltfModel`**, the model as glTF describes it, like `assets::TiledMap` is the map as Tiled describes it: the skin's joints (name, parent, rest translation, rotation and scale, inverse bind matrix), the parts to draw, and the animations.
- **Parts** are skinned meshes, whose vertices carry up to four joints and weights, and rigid meshes, which glTF stores as a mesh node parented to a joint. A rigid mesh becomes a part whose vertices are weighted 1 to that joint, moved into the skin's bind space when the model is read. So cutout characters (an image on a quad per bone) and bending meshes use one representation and one draw path.
- **A part draws with its material's base color texture and factor.** An image is a virtual path resolved against the model's file, or, in a `.glb`, the image's bytes with its MIME type, which the scene layer turns into a texture.
- **Animations** keep glTF's keys per joint channel (times and values, step or linear), with the clip's duration. Frame events, which glTF does not have, are read from an animation's `extras.events` (`[{"t": 0.2, "name": "footstep"}]`), the place exporters put custom data, and a game can add events in code as for a property clip.

### Playing and posing

- **The pose lives in a component, not in entities:** a `Skeleton` component holds the model and the local transform of each joint, and the skeleton system works out each joint's model matrix from it in one pass in joint order. A bone is not an entity, because a character with forty bones would be forty entities that the transform system, the scene file and the editor would have to keep apart from the game's own entities. A game that needs a bone's place (a sword in the hand) asks the `Skeleton` for it, and a `BoneAttachment` component makes an entity follow a named bone.
- **Skeletal clips play through the Animator:** an Animator state names a property clip, a skeletal clip, or both. A skeletal clip samples each channel at the player's time (linear keys interpolate, rotations by spherical interpolation, step keys hold), and a crossfade blends the two clips' poses joint by joint, with the same timing, speed and events as a property clip.
- **No allocation in a steady frame:** the pose, the model matrices and the skinned vertices are sized when the model is set and reused every frame.

### Drawing

- **Skinning on the CPU:** each frame the skinning system writes each part's vertices, moved by their joints' matrices, as world-space sprite vertices of the model's entity, in the order of the parts in the file. A 2D character has hundreds of vertices, not tens of thousands, so this costs little and needs no new shader, vertex layout or RHI feature on OpenGL now and Vulkan later.
- **A triangle path in the sprite pass:** the frame packet gains skinned mesh draw items, indexed triangles of sprite vertices with a texture, drawn with the sprite material and sorted with sprites and tilemap chunks by their entity's z. The sprite batcher stays a quad batcher.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| **Spine JSON** | The best editor for 2D skeletons, with slots, draw-order keys and mesh deformation built for 2D, but Spine's runtimes license requires every studio that ships them to own a Spine editor license, and a reader of our own for Spine's data would stand on its terms too. An MIT engine should not put that cost on its users. |
| **DragonBones JSON** | Free and made for 2D, with a documented format, but its editor has not been updated for years and runs only on Windows and macOS. |
| **An own skeleton format** | Fits the engine exactly, but no tool writes it; the engine would need an editor of its own before a character could be made. |
| **cgltf (a single-header glTF reader)** | Widely used and complete, but a second JSON parser next to yyjson for a subset that is a few hundred lines on the existing JSON view, with the same checks and messages as the Tiled loader. Worth revisiting when 3D needs the whole of glTF. |
| **Bones as entities animated by property clips** | Reuses the transform system and the property clips as they are, but a character becomes dozens of entities, a property clip animates only its own entity and has no quaternion keys, and a pose blended joint by joint would go through the general field path for every bone every frame. |
| **Skinning in the vertex shader** | The way 3D does it, and right for 3D (v2), but it needs a joint buffer, a second vertex layout and pipeline, and draws a 2D character no faster than the CPU path does at its size. |

## Consequences

**Positive**
- Characters are made in Blender, free on every desktop system, and any other glTF tool; the same importer grows into 3D models later.
- Cutout and bending characters share one model, one clip type and one draw path, and their state machines are the Animator's.
- No new dependency, shader or RHI feature.

**Negative / costs**
- glTF knows nothing of 2D: there are no slots or draw-order keys, so parts draw in the file's order, and a part that must change places during a clip (a hand in front of the body, then behind) needs two parts, each scaled to nothing while the other shows.
- An importer of our own to keep correct against the glTF specification, for the subset it reads.
- CPU skinning costs time per vertex per frame; many large meshes would need the shader path sooner.

**Follow-up work**
- The break-down of #589's skeletal part: the glTF reader (`GltfModel`, `.glb` and `.gltf` with external or base64 buffers) with tests; the `Skeleton` component, skeletal clips and their sampling; the Animator's skeletal states and pose blending; the triangle path of the sprite pass and CPU skinning; `BoneAttachment`; the character demo with idle, run and attack.
- ecs.md and renderer.md describe the result; assets.md lists the glTF subset.

## Revisit if

- A game needs draw order that changes during a clip, or artists cannot work without slots (then a small extras convention, or an importer for a 2D format next to glTF).
- Skinning takes a noticeable share of a frame on the reference machines (then the shader path, which 3D needs anyway).
- 3D models arrive (then decide whether the own reader grows or cgltf replaces it).
