#pragma once

// Post-processing of a scene (#435, docs/architecture/renderer.md#post-processing): renderer::PostProcess as
// a resource every Scene has, with every effect off. A game turns effects on and animates them there;
// extraction copies it into the frame.
//
//   auto& post = level.world().resource<PostProcess>();
//   post.vignette.enabled = true;
//   post.colorGrade = {.enabled = true, .saturation = 0.4F};

#include <teserra/ecs/type_key.hpp>
#include <teserra/renderer/post_process.hpp>

namespace teserra::scene {

using renderer::Bloom;
using renderer::ChromaticAberration;
using renderer::ColorGrade;
using renderer::Distortion;
using renderer::HeatHaze;
using renderer::kMaxHeatHazes;
using renderer::kMaxShockwaves;
using renderer::PostProcess;
using renderer::Shockwave;
using renderer::Vignette;

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::renderer::PostProcess, "PostProcess");
